#include "RedFactionFinitePcmGenerator.h"

bool FRedFactionFinitePcm16Data::Create(const TArray<uint8>& Pcm16,const int32 InChannels,
    const int32 InRate,TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe>& Out,FString& OutError)
{
    Out.Reset();
    const int64 BytesPerFrame=static_cast<int64>(InChannels)*2;
    if (InChannels<=0 || InRate<=0 || Pcm16.IsEmpty() || BytesPerFrame<=0 ||
        BytesPerFrame>MAX_int32 || Pcm16.Num()%BytesPerFrame!=0)
    {
        OutError=TEXT("Finite PCM16 audio requires a positive sample rate, channels and complete nonempty frames.");
        return false;
    }
    Out=TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe>(
        new FRedFactionFinitePcm16Data(Pcm16,InChannels,InRate));
    OutError.Reset();
    return true;
}

FRedFactionFinitePcm16Data::FRedFactionFinitePcm16Data(const TArray<uint8>& InPcm16,
    const int32 InChannels,const int32 InRate)
    : Samples(InPcm16),Channels(InChannels),Rate(InRate),
      Frames(static_cast<int32>(InPcm16.Num()/(static_cast<int64>(InChannels)*sizeof(int16))))
{
}

float FRedFactionFinitePcm16Data::ReadSample(const int32 Frame,const int32 Channel) const
{
    const int32 ByteIndex=static_cast<int32>((static_cast<int64>(Frame)*Channels+Channel)*sizeof(int16));
    const uint32 Bits=static_cast<uint32>(Samples[ByteIndex]) |
        (static_cast<uint32>(Samples[ByteIndex+1])<<8);
    const int32 Signed=Bits<0x8000u ? static_cast<int32>(Bits) : static_cast<int32>(Bits)-0x10000;
    return static_cast<float>(Signed)/32768.0f;
}

FRedFactionFinitePcmGenerator::FRedFactionFinitePcmGenerator(
    const TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe>& InData)
    : Data(InData),bTerminalFrameDelivered(!InData.IsValid())
{
}

int32 FRedFactionFinitePcmGenerator::GetDesiredNumSamplesToRenderPerCallback() const
{
    if (!Data.IsValid()) return 1024;
    const int32 Channels=Data->GetChannels();
    const int32 Frames=FMath::Min(1024,MAX_int32/Channels);
    return Frames*Channels;
}

int32 FRedFactionFinitePcmGenerator::OnGenerateAudio(float* OutAudio,const int32 NumSamples)
{
    if (!OutAudio || NumSamples<=0) return 0;
    // UE's actual mixer uses GetNextBuffer(...,require=false). Its short
    // return path does not clear unwritten memory, so clear it here as well.
    FMemory::Memzero(OutAudio,static_cast<SIZE_T>(NumSamples)*sizeof(float));
    if (!Data.IsValid() || bTerminalFrameDelivered) return 0;
    const int32 Channels=Data->GetChannels();
    const int32 RequestedFrames=NumSamples/Channels;
    if (RequestedFrames==0) return 0;
    const int32 RealFrames=FMath::Min(RequestedFrames,Data->GetFrameCount()-FrameCursor);
    for (int32 Frame=0;Frame<RealFrames;++Frame)
        for (int32 Channel=0;Channel<Channels;++Channel)
            OutAudio[Frame*Channels+Channel]=Data->ReadSample(FrameCursor+Frame,Channel);
    FrameCursor+=RealFrames;
    int32 WrittenFrames=RealFrames;
    if (FrameCursor==Data->GetFrameCount() && WrittenFrames<RequestedFrames)
    {
        // A single terminal silent frame is a UE interpolation requirement,
        // not RF PCM payload/duration data. It gives ReadSourceFrame a next
        // frame after the last real sample. Exact-boundary clips deliver it
        // on the next callback. The mixer drains this final nonempty buffer
        // before its normal OnDone/OnAudioFinishedNative completion path.
        ++WrittenFrames;
        bTerminalFrameDelivered=true;
    }
    return WrittenFrames*Channels;
}
