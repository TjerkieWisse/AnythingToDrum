// Voice memos and videos on macOS, through AVFoundation: whatever QuickTime Player can open.

#include "MediaReader.h"

#import <AVFoundation/AVFoundation.h>

namespace atd
{
juce::String detail::decodeWithSystem (const juce::File& file, double maxSeconds, Decoded& d)
{
    @autoreleasepool
    {
        NSURL* url = [NSURL fileURLWithPath: [NSString stringWithUTF8String: file.getFullPathName().toRawUTF8()]];
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL: url options: nil];
       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wdeprecated-declarations"
        AVAssetTrack* track = [[asset tracksWithMediaType: AVMediaTypeAudio] firstObject];
       #pragma clang diagnostic pop
        if (track == nil)
            return "There's no sound in this file";

        NSError* error = nil;
        AVAssetReader* reader = [[AVAssetReader alloc] initWithAsset: asset error: &error];
        if (reader == nil)
            return "Your Mac can't open this kind of file";
        NSDictionary* settings = @{ AVFormatIDKey: @(kAudioFormatLinearPCM), AVLinearPCMBitDepthKey: @32, AVLinearPCMIsFloatKey: @YES,
                                    AVLinearPCMIsBigEndianKey: @NO, AVLinearPCMIsNonInterleaved: @NO, AVSampleRateKey: @44100.0 };
        AVAssetReaderTrackOutput* output = [[AVAssetReaderTrackOutput alloc] initWithTrack: track outputSettings: settings];
        reader.timeRange = CMTimeRangeMake (kCMTimeZero, CMTimeMakeWithSeconds (maxSeconds + 1.0, 44100));

        juce::String problem;
        if ([reader canAddOutput: output])
        {
            [reader addOutput: output];
            if ([reader startReading])
            {
                while (CMSampleBufferRef buffer = [output copyNextSampleBuffer])
                {
                    if (const auto* format = CMAudioFormatDescriptionGetStreamBasicDescription (CMSampleBufferGetFormatDescription (buffer)))
                    {
                        d.channels = (int) format->mChannelsPerFrame;
                        d.rate = format->mSampleRate;
                    }
                    if (CMBlockBufferRef block = CMSampleBufferGetDataBuffer (buffer))
                    {
                        const size_t bytes = CMBlockBufferGetDataLength (block), at = d.samples.size();
                        d.samples.resize (at + bytes / sizeof (float));
                        CMBlockBufferCopyDataBytes (block, 0, (bytes / sizeof (float)) * sizeof (float), d.samples.data() + at);
                    }
                    CFRelease (buffer);
                }
            }
            if (reader.status == AVAssetReaderStatusFailed || d.samples.empty())
                problem = "Your Mac can't read the sound in this file";
        }
        else
        {
            problem = "Your Mac can't read the sound in this file";
        }
        d.fileSeconds = CMTimeGetSeconds (asset.duration);
        if (! std::isfinite (d.fileSeconds)) d.fileSeconds = 0.0;
       #if ! __has_feature(objc_arc)
        [output release];
        [reader release];
       #endif
        return problem;
    }
}
} // namespace atd
