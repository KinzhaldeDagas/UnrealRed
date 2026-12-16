#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundGenerator.h"

// Owns a copy of decoded little-endian interleaved PCM16. Publication is
// const/thread-safe and no mutable alias to its owned samples is exposed.
class FRedFactionFinitePcm16Data final
{
public:
    static bool Create(const TArray<uint8>& Pcm16,int32 InChannels,int32 InRate,
        TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe>& Out,FString& OutError);

    int32 GetChannels() const { return Channels; }
    int32 GetSampleRate() const { return Rate; }
    int32 GetFrameCount() const { return Frames; }

private:
    FRedFactionFinitePcm16Data(const TArray<uint8>& InPcm16,int32 InChannels,int32 InRate);
    float ReadSample(int32 Frame,int32 Channel) const;

    const TArray<uint8> Samples;
    const int32 Channels;
    const int32 Rate;
    const int32 Frames;
    friend class FRedFactionFinitePcmGenerator;
};

class FRedFactionFinitePcmGenerator final : public ISoundGenerator
{
public:
    explicit FRedFactionFinitePcmGenerator(
        const TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe>& InData);

    virtual int32 OnGenerateAudio(float* OutAudio,int32 NumSamples) override;
    virtual int32 GetDesiredNumSamplesToRenderPerCallback() const override;
    virtual bool IsFinished() const override { return bTerminalFrameDelivered; }

private:
    const TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe> Data;
    int32 FrameCursor=0;
    bool bTerminalFrameDelivered=false;
};
