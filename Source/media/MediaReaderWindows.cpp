// Voice memos and videos on Windows, through Media Foundation: whatever the Media Player app can open.

#include "MediaReader.h"

#if JUCE_WINDOWS

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl/client.h>

namespace atd
{
namespace
{
using Microsoft::WRL::ComPtr;

// COM and Media Foundation for as long as one file is being read.
struct Session
{
    Session()
    {
        com = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
        ready = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE));
    }
    ~Session()
    {
        if (ready) MFShutdown();
        if (SUCCEEDED (com)) CoUninitialize();
    }
    HRESULT com;
    bool ready = false;
};
} // namespace

juce::String detail::decodeWithSystem (const juce::File& file, double maxSeconds, Decoded& d)
{
    const Session session;
    if (! session.ready)
        return "Windows' media features aren't available (on Windows N, install the Media Feature Pack)";

    ComPtr<IMFSourceReader> reader;
    if (FAILED (MFCreateSourceReaderFromURL (file.getFullPathName().toWideCharPointer(), nullptr, &reader)))
        return "Windows can't open this kind of file";

    const auto audio = (DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED (reader->SetStreamSelection (audio, TRUE)))
        return "There's no sound in this file";

    ComPtr<IMFMediaType> wanted, actual;
    if (FAILED (MFCreateMediaType (&wanted))
        || FAILED (wanted->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio))
        || FAILED (wanted->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_Float))
        || FAILED (reader->SetCurrentMediaType (audio, nullptr, wanted.Get()))
        || FAILED (reader->GetCurrentMediaType (audio, &actual)))
        return "Windows can't read the sound in this file";

    const auto readFormat = [&d] (IMFMediaType* type)
    {
        UINT32 channels = 0, rate = 0;
        type->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &channels);
        type->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        d.channels = (int) channels;
        d.rate = (double) rate;
    };
    readFormat (actual.Get());
    if (d.channels < 1 || d.rate <= 0.0)
        return "Windows can't read the sound in this file";

    PROPVARIANT duration;
    PropVariantInit (&duration);
    if (SUCCEEDED (reader->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &duration)))
        d.fileSeconds = (double) duration.uhVal.QuadPart / 1.0e7;
    PropVariantClear (&duration);

    const auto limit = (size_t) ((maxSeconds + 1.0) * d.rate) * (size_t) d.channels;
    while (d.samples.size() < limit)
    {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        if (FAILED (reader->ReadSample (audio, 0, nullptr, &flags, nullptr, &sample)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            break;
        if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0)
        {
            // Some phone recordings only say what they really are once decoding starts. Audio read in
            // the old format can't be joined to it.
            ComPtr<IMFMediaType> now;
            const int channels = d.channels;
            const double rate = d.rate;
            if (SUCCEEDED (reader->GetCurrentMediaType (audio, &now))) readFormat (now.Get());
            if (d.channels != channels || d.rate != rate) d.samples.clear();
        }
        ComPtr<IMFMediaBuffer> buffer;
        if (sample == nullptr || FAILED (sample->ConvertToContiguousBuffer (&buffer)))
            continue;
        BYTE* data = nullptr;
        DWORD bytes = 0;
        if (SUCCEEDED (buffer->Lock (&data, nullptr, &bytes)))
        {
            const auto* floats = reinterpret_cast<const float*> (data);
            d.samples.insert (d.samples.end(), floats, floats + bytes / sizeof (float));
            buffer->Unlock();
        }
    }
    return d.samples.empty() ? juce::String ("There's no sound in this file") : juce::String();
}
} // namespace atd
#endif
