#include "RedFactionFinitePcmSoundWave.h"

#include "RedFactionFinitePcmGenerator.h"

URedFactionFinitePcmSoundWave::URedFactionFinitePcmSoundWave(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
}

bool URedFactionFinitePcmSoundWave::InitializePcm16(const TArray<uint8>& Pcm16,
    const int32 Channels,const int32 Rate,FString& OutError)
{
    if (Data.IsValid())
    {
        OutError=TEXT("A finite PCM sound wave cannot replace its published immutable samples.");
        return false;
    }
    TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe> Prepared;
    if (!FRedFactionFinitePcm16Data::Create(Pcm16,Channels,Rate,Prepared,OutError)) return false;
    NumChannels=Channels;
    SetSampleRate(static_cast<uint32>(Rate));
    SampleByteSize=sizeof(int16);
    SoundGroup=SOUNDGROUP_Effects;
    bLooping=false;
    Duration=static_cast<float>(static_cast<double>(Prepared->GetFrameCount())/Rate);
    Data=MoveTemp(Prepared);
    OutError.Reset();
    return true;
}

ISoundGeneratorPtr URedFactionFinitePcmSoundWave::CreateSoundGenerator(const FSoundGeneratorInitParams& InParams)
{
    // As with the existing queued wave, this is a non-seekable fresh play.
    // The payload source rate remains the wave rate; InitParams.SampleRate
    // is the device rate and the mixer owns that resampling ratio.
    (void)InParams;
    return MakeShared<FRedFactionFinitePcmGenerator,ESPMode::ThreadSafe>(Data);
}
