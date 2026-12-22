#!/usr/bin/env python3
"""Scores kits by ear-like measures, for tuning the drum maker without listening to hundreds of files.

    pip install torch transformers librosa soundfile numpy
    AtdTool kit sounds/dog.wav kits/dog 0.7        (one folder per sound, named after its file)
    python tools/score_kits.py kits sounds real

`real` holds real drum samples named <type>_<anything>.wav: kick, snare, clap, closed hat, open hat, tom,
perc, crash; ten or more of each. Uses CLAP, a model that relates sounds to each other and to text. Prints:
  drum    how sure it is that a pad is a drum at all, and not a dog, rain, a voice... (0..1)
  type    how often a pad is most like real samples of its own type (first the same for the real samples
          themselves: that's the most to hope for)
  source  how often the sound a pad was made from is among the 5 it resembles most
  variety how much a pad differs from the same pad in the other kits, compared with how much real samples
          of that type differ from each other (1 = as much): by CLAP, and by spectrogram
"""
import glob
import os
import sys

import librosa
import numpy as np
import torch
from transformers import ClapModel, ClapProcessor

TYPES = ["kick", "snare", "clap", "closed hat", "open hat", "tom", "perc", "crash"]
DRUMS = ["a kick drum", "a snare drum", "a hand clap drum machine sample", "a closed hi-hat", "an open hi-hat", "a tom drum",
         "a rimshot or woodblock", "a crash cymbal"]
OTHERS = ["a dog barking", "a rooster", "rain", "a baby crying", "a door creaking", "a vacuum cleaner", "people laughing", "coughing",
          "typing on a keyboard", "church bells", "a car horn", "ocean waves", "a cat", "water", "a siren", "birds", "footsteps",
          "a person speaking", "a synthesizer beep", "static noise"]

model = ClapModel.from_pretrained("laion/clap-htsat-unfused").eval()
processor = ClapProcessor.from_pretrained("laion/clap-htsat-unfused")


def unit(output):
    e = output if torch.is_tensor(output) else output.pooler_output
    return (e / e.norm(dim=-1, keepdim=True)).numpy()


@torch.no_grad()
def embed(files):
    parts = []
    for i in range(0, len(files), 16):
        audio = []
        for f in files[i:i + 16]:
            x, _ = librosa.load(f, sr=48000, mono=True)
            audio.append(np.pad(x / (np.abs(x).max() + 1e-9) * 0.7, 4800).astype(np.float32))
        parts.append(unit(model.get_audio_features(**processor(audio=audio, sampling_rate=48000, return_tensors="pt", padding=True))))
    return np.concatenate(parts)


def picture(file):
    """Its loudness in 32 bands over the first 0.3 s, in dB below its loudest."""
    x, _ = librosa.load(file, sr=44100, mono=True)
    m = librosa.feature.melspectrogram(y=np.pad(x[:13230], (0, max(0, 13230 - len(x)))), sr=44100, n_fft=1024, hop_length=441, n_mels=32, fmin=30)
    return np.maximum(10 * np.log10(m / m.max() + 1e-9), -50).ravel()


def spread(vectors, distance):
    return np.mean([distance(a, b) for i, a in enumerate(vectors) for b in vectors[:i]])


def cosine(a, b):
    return 1 - a @ b


def rms(a, b):
    return np.sqrt(np.mean((a - b) ** 2))


def nearest_type(e, real, types, skip=None):
    s = real @ e
    if skip is not None:
        s[skip] = -1
    return max(TYPES, key=lambda t: np.sort(s[types == t])[-4:].mean())


kits, sounds, real_folder = sys.argv[1:4]
with torch.no_grad():
    text = unit(model.get_text_features(**processor(text=[f"{d} one-shot sample" for d in DRUMS] + OTHERS, return_tensors="pt", padding=True)))
real_files = sorted(glob.glob(f"{real_folder}/*.wav"))
real, types = embed(real_files), np.array([os.path.basename(f).split("_")[0] for f in real_files])
print(f"real samples: type {np.mean([nearest_type(real[i], real, types, i) == types[i] for i in range(len(real))]):.2f}")

sources = sorted(glob.glob(f"{sounds}/*.wav"))
names = [os.path.splitext(os.path.basename(f))[0] for f in sources]
files = [f for f in sorted(glob.glob(f"{kits}/*/*.wav")) if os.path.basename(os.path.dirname(f)) in names]
e, pad = embed(files), np.array([os.path.splitext(os.path.basename(f))[0].lower() for f in files])
own = np.array([names.index(os.path.basename(os.path.dirname(f))) for f in files])

p = np.exp((e @ text.T) * float(model.logit_scale_a.exp()))
drum = p[:, :len(DRUMS)].sum(1) / p.sum(1)
right = np.array([nearest_type(x, real, types) == t for x, t in zip(e, pad)])
like = e @ embed(sources).T
for t in TYPES:
    like[pad == t] -= like[pad == t].mean(0)  # what every pad of this type has in common
like -= like.mean(1, keepdims=True)
source = (like > like[np.arange(len(own)), own][:, None]).sum(1) < 5

pictures, real_pictures = np.array([picture(f) for f in files]), np.array([picture(f) for f in real_files])
variety = np.array([[spread(e[pad == t], cosine) / spread(real[types == t], cosine), spread(pictures[pad == t], rms) / spread(real_pictures[types == t], rms)] for t in TYPES])
for t, v in zip(TYPES, variety):
    print(f"{t:11s} drum {drum[pad == t].mean():.2f}  type {right[pad == t].mean():.2f}  source {source[pad == t].mean():.2f}  variety {v[0]:.2f} {v[1]:.2f}")
print(f"{'all':11s} drum {drum.mean():.2f}  type {right.mean():.2f}  source {source.mean():.2f} (by chance: {5 / len(names):.2f})  variety {variety[:, 0].mean():.2f} {variety[:, 1].mean():.2f}")
