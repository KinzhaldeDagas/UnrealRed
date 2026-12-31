#include "RedFactionGlobalSoundRuntime.h"

#include "RedFactionGameSettings.h"
#include "Sound/SoundClass.h"

#include "Components/AudioComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionFinitePcmSoundWave.h"
#include "RedFactionVirtualFileSourceIdentity.h"
#include "RedFactionEntitySpeechResources.h"
#include "RedFactionUnrealAudio.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/StrongObjectPtr.h"
#include "TimerManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    constexpr float RfUnitsToUnrealCentimeters = 100.0f;
    constexpr float RetailMinimumAudibleAbsoluteGain = 0.05f;
    constexpr int32 RetailAttenuationCurveSampleCount = 64;
    constexpr float RetailAttenuationPreCutoffAlpha = 0.9999f;

    struct FRedFactionGlobalSoundDefinitionCache
    {
        FRedFactionVirtualFileSourceIdentity SourceIdentity;
        TArray<FRedFactionGlobalSoundDefinition> Definitions;
    };

    FRedFactionGlobalSoundDefinitionCache GRedFactionGlobalSoundDefinitionCache;

    struct FRedFactionSoundLoopMetadataCache
    {
        FRedFactionVirtualFileSourceIdentity SourceIdentity;
        TMap<FString,bool> Sounds;
        bool bLoaded = false;
    };
    FRedFactionSoundLoopMetadataCache GSoundLoopMetadata;
    uint64 GSoundLoopMetadataRequestSerial = 0;

    FString SoundMetadataKey(FString FileName)
    {
        FileName.ReplaceInline(TEXT("\\"),TEXT("/"));
        return FPaths::GetCleanFilename(FileName).ToLower();
    }

    uint16 ReadWaveUint16(const uint8* Bytes)
    {
        return static_cast<uint16>(Bytes[0]) |
            (static_cast<uint16>(Bytes[1]) << 8);
    }

    uint32 ReadWaveUint32(const uint8* Bytes)
    {
        return static_cast<uint32>(Bytes[0]) |
            (static_cast<uint32>(Bytes[1]) << 8) |
            (static_cast<uint32>(Bytes[2]) << 16) |
            (static_cast<uint32>(Bytes[3]) << 24);
    }

    int16 ReadWaveInt16(const uint8* Bytes)
    {
        return static_cast<int16>(ReadWaveUint16(Bytes));
    }

    void WritePcm16Sample(
        TArray<uint8>& PcmBytes,
        const uint64 SampleIndex,
        const int16 Sample)
    {
        const int32 ByteIndex = static_cast<int32>(SampleIndex * sizeof(int16));
        const uint16 SampleBits = static_cast<uint16>(Sample);
        PcmBytes[ByteIndex] = static_cast<uint8>(SampleBits & 0xFFu);
        PcmBytes[ByteIndex + 1] = static_cast<uint8>(SampleBits >> 8);
    }

    bool DecodeMicrosoftAdpcmWave(
        const uint8* FormatData,
        const uint32 FormatSize,
        const uint8* AdpcmData,
        const uint32 AdpcmDataSize,
        const uint32 FactSampleCount,
        const int32 ChannelCount,
        TArray<uint8>& OutPcm16,
        FString& OutError)
    {
        if (!FormatData || FormatSize < 22 || !AdpcmData || AdpcmDataSize == 0)
        {
            OutError = TEXT("The Microsoft ADPCM WAVE is missing its extended format or sample data.");
            return false;
        }

        const uint16 ExtraFormatSize = ReadWaveUint16(FormatData + 16);
        const uint16 BlockAlign = ReadWaveUint16(FormatData + 12);
        const uint16 BitsPerSample = ReadWaveUint16(FormatData + 14);
        const uint16 SamplesPerBlock = ReadWaveUint16(FormatData + 18);
        const uint16 CoefficientCount = ReadWaveUint16(FormatData + 20);
        const uint64 CoefficientBytes =
            static_cast<uint64>(CoefficientCount) * 2u * sizeof(int16);
        const uint32 HeaderBytes = static_cast<uint32>(ChannelCount) * 7u;
        const uint32 EncodedBytesPerBlock = BlockAlign > HeaderBytes
            ? static_cast<uint32>(BlockAlign) - HeaderBytes
            : 0u;
        const uint32 EncodedNibblesPerBlock = EncodedBytesPerBlock * 2u;
        const uint32 ComputedSamplesPerBlock = ChannelCount > 0
            ? 2u + EncodedNibblesPerBlock / static_cast<uint32>(ChannelCount)
            : 0u;
        if ((ChannelCount != 1 && ChannelCount != 2) ||
            BitsPerSample != 4 ||
            BlockAlign <= HeaderBytes ||
            SamplesPerBlock < 2 ||
            CoefficientCount == 0 ||
            static_cast<uint64>(22) + CoefficientBytes > FormatSize ||
            static_cast<uint64>(4) + CoefficientBytes > ExtraFormatSize ||
            static_cast<uint64>(18) + ExtraFormatSize > FormatSize ||
            EncodedNibblesPerBlock % static_cast<uint32>(ChannelCount) != 0 ||
            SamplesPerBlock != ComputedSamplesPerBlock ||
            AdpcmDataSize % BlockAlign != 0)
        {
            OutError = TEXT("The Microsoft ADPCM WAVE uses an invalid or unsupported block contract.");
            return false;
        }

        const uint32 BlockCount = AdpcmDataSize / BlockAlign;
        const uint64 MaximumFrameCount =
            static_cast<uint64>(BlockCount) * SamplesPerBlock;
        const uint64 FrameCount = FactSampleCount > 0
            ? FactSampleCount
            : MaximumFrameCount;
        const uint64 PcmByteCount =
            FrameCount * static_cast<uint64>(ChannelCount) * sizeof(int16);
        if (FrameCount == 0 ||
            FrameCount > MaximumFrameCount ||
            PcmByteCount > MAX_int32)
        {
            OutError = TEXT("The Microsoft ADPCM WAVE has an invalid decoded sample count.");
            return false;
        }

        static constexpr int32 AdaptationTable[16] = {
            230, 230, 230, 230, 307, 409, 512, 614,
            768, 614, 512, 409, 307, 230, 230, 230};
        struct FAdpcmChannelState
        {
            int32 Coefficient1 = 0;
            int32 Coefficient2 = 0;
            int32 Delta = 16;
            int32 Sample1 = 0;
            int32 Sample2 = 0;
        };

        OutPcm16.SetNumUninitialized(static_cast<int32>(PcmByteCount));
        uint64 OutputFrame = 0;
        for (uint32 BlockIndex = 0;
             BlockIndex < BlockCount && OutputFrame < FrameCount;
             ++BlockIndex)
        {
            const uint8* Block =
                AdpcmData + static_cast<uint64>(BlockIndex) * BlockAlign;
            FAdpcmChannelState States[2];
            uint32 Cursor = 0;
            for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
            {
                const uint8 Predictor = Block[Cursor++];
                if (Predictor >= CoefficientCount)
                {
                    OutPcm16.Reset();
                    OutError = TEXT("The Microsoft ADPCM WAVE references an invalid predictor coefficient.");
                    return false;
                }
                const uint8* Coefficient = FormatData + 22 + Predictor * 4;
                States[Channel].Coefficient1 = ReadWaveInt16(Coefficient);
                States[Channel].Coefficient2 = ReadWaveInt16(Coefficient + 2);
            }
            for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
            {
                States[Channel].Delta =
                    FMath::Max<int32>(ReadWaveInt16(Block + Cursor), 16);
                Cursor += 2;
            }
            for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
            {
                States[Channel].Sample1 = ReadWaveInt16(Block + Cursor);
                Cursor += 2;
            }
            for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
            {
                States[Channel].Sample2 = ReadWaveInt16(Block + Cursor);
                Cursor += 2;
            }

            const uint32 FramesThisBlock = static_cast<uint32>(
                FMath::Min<uint64>(SamplesPerBlock, FrameCount - OutputFrame));
            const uint64 NibblesNeeded = FramesThisBlock > 2
                ? static_cast<uint64>(FramesThisBlock - 2) * ChannelCount
                : 0u;
            const uint64 EncodedBytesNeeded = (NibblesNeeded + 1u) / 2u;
            if (static_cast<uint64>(Cursor) + EncodedBytesNeeded > BlockAlign)
            {
                OutPcm16.Reset();
                OutError = TEXT("A Microsoft ADPCM block does not contain its declared samples.");
                return false;
            }

            for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
            {
                WritePcm16Sample(
                    OutPcm16,
                    OutputFrame * ChannelCount + Channel,
                    static_cast<int16>(States[Channel].Sample2));
                if (FramesThisBlock > 1)
                {
                    WritePcm16Sample(
                        OutPcm16,
                        (OutputFrame + 1) * ChannelCount + Channel,
                        static_cast<int16>(States[Channel].Sample1));
                }
            }

            for (uint32 FrameInBlock = 2;
                 FrameInBlock < FramesThisBlock;
                 ++FrameInBlock)
            {
                for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
                {
                    const uint32 NibbleIndex =
                        (FrameInBlock - 2) * ChannelCount + Channel;
                    const uint8 PackedNibbles = Block[Cursor + NibbleIndex / 2];
                    const uint8 UnsignedNibble = (NibbleIndex & 1u) == 0u
                        ? PackedNibbles >> 4
                        : PackedNibbles & 0x0Fu;
                    const int32 SignedNibble = UnsignedNibble < 8
                        ? UnsignedNibble
                        : static_cast<int32>(UnsignedNibble) - 16;
                    FAdpcmChannelState& State = States[Channel];
                    const int64 PredictionNumerator =
                        static_cast<int64>(State.Sample1) * State.Coefficient1 +
                        static_cast<int64>(State.Sample2) * State.Coefficient2;
                    const int64 DecodedSample =
                        PredictionNumerator / 256 +
                        static_cast<int64>(SignedNibble) * State.Delta;
                    const int32 ClampedSample = static_cast<int32>(FMath::Clamp<int64>(
                        DecodedSample,
                        static_cast<int64>(MIN_int16),
                        static_cast<int64>(MAX_int16)));
                    State.Sample2 = State.Sample1;
                    State.Sample1 = ClampedSample;
                    State.Delta = FMath::Max(
                        AdaptationTable[UnsignedNibble] * State.Delta / 256,
                        16);
                    WritePcm16Sample(
                        OutPcm16,
                        (OutputFrame + FrameInBlock) * ChannelCount + Channel,
                        static_cast<int16>(ClampedSample));
                }
            }
            OutputFrame += FramesThisBlock;
        }

        if (OutputFrame != FrameCount)
        {
            OutPcm16.Reset();
            OutError = TEXT("The Microsoft ADPCM WAVE ended before its declared sample count.");
            return false;
        }
        OutError.Reset();
        return true;
    }

    bool DecodeWaveBytesToPcm16(
        const TArray<uint8>& WaveBytes,
        TArray<uint8>& OutPcm16,
        int32& OutChannelCount,
        int32& OutSampleRate,
        FString& OutError)
    {
        OutPcm16.Reset();
        OutChannelCount = 0;
        OutSampleRate = 0;
        if (WaveBytes.Num() < 12 ||
            FMemory::Memcmp(WaveBytes.GetData(), "RIFF", 4) != 0 ||
            FMemory::Memcmp(WaveBytes.GetData() + 8, "WAVE", 4) != 0)
        {
            OutError = TEXT("The audio is not a RIFF WAVE file.");
            return false;
        }

        const uint64 RiffEnd = static_cast<uint64>(ReadWaveUint32(
            WaveBytes.GetData() + 4)) + 8u;
        if (RiffEnd < 12 || RiffEnd > static_cast<uint64>(WaveBytes.Num()))
        {
            OutError = TEXT("The WAVE RIFF container exceeds the file bounds.");
            return false;
        }

        uint16 FormatTag = 0;
        uint16 ChannelCount = 0;
        uint16 BitsPerSample = 0;
        uint32 SampleRate = 0;
        const uint8* FormatData = nullptr;
        uint32 FormatSize = 0;
        const uint8* PcmData = nullptr;
        uint32 PcmDataSize = 0;
        uint32 FactSampleCount = 0;
        uint64 Cursor = 12;
        while (Cursor + 8 <= RiffEnd)
        {
            const uint8* ChunkHeader = WaveBytes.GetData() + Cursor;
            const uint32 ChunkSize = ReadWaveUint32(ChunkHeader + 4);
            const uint64 ChunkDataOffset = Cursor + 8;
            const uint64 ChunkEnd = ChunkDataOffset + ChunkSize;
            const uint64 PaddedChunkEnd = ChunkEnd + (ChunkSize & 1u);
            if (ChunkEnd > RiffEnd || PaddedChunkEnd > RiffEnd)
            {
                OutError = TEXT("A WAVE chunk exceeds the RIFF container bounds.");
                return false;
            }

            if (FMemory::Memcmp(ChunkHeader, "fmt ", 4) == 0 && ChunkSize >= 16)
            {
                const uint8* FormatBytes = WaveBytes.GetData() + ChunkDataOffset;
                FormatData = FormatBytes;
                FormatSize = ChunkSize;
                FormatTag = ReadWaveUint16(FormatBytes);
                ChannelCount = ReadWaveUint16(FormatBytes + 2);
                SampleRate = ReadWaveUint32(FormatBytes + 4);
                BitsPerSample = ReadWaveUint16(FormatBytes + 14);
            }
            else if (FMemory::Memcmp(ChunkHeader, "data", 4) == 0)
            {
                PcmData = WaveBytes.GetData() + ChunkDataOffset;
                PcmDataSize = ChunkSize;
            }
            else if (FMemory::Memcmp(ChunkHeader, "fact", 4) == 0 &&
                ChunkSize >= sizeof(uint32))
            {
                FactSampleCount = ReadWaveUint32(
                    WaveBytes.GetData() + ChunkDataOffset);
            }
            Cursor = PaddedChunkEnd;
        }

        if (Cursor != RiffEnd ||
            !FormatData ||
            (ChannelCount != 1 && ChannelCount != 2) ||
            SampleRate == 0 ||
            SampleRate > MAX_int32 ||
            !PcmData ||
            PcmDataSize == 0 ||
            (FormatTag != 1 && FormatTag != 2))
        {
            OutError = TEXT("The WAVE must contain PCM or Microsoft ADPCM mono/stereo audio.");
            return false;
        }

        if (FormatTag == 2)
        {
            if (!DecodeMicrosoftAdpcmWave(
                    FormatData,
                    FormatSize,
                    PcmData,
                    PcmDataSize,
                    FactSampleCount,
                    ChannelCount,
                    OutPcm16,
                    OutError))
            {
                return false;
            }
            OutChannelCount = ChannelCount;
            OutSampleRate = static_cast<int32>(SampleRate);
            return true;
        }
        if (BitsPerSample != 8 && BitsPerSample != 16)
        {
            OutError = TEXT("The PCM WAVE must use 8-bit or 16-bit samples.");
            return false;
        }

        const uint32 BytesPerFrame =
            static_cast<uint32>(ChannelCount) * BitsPerSample / 8u;
        const uint64 OutputByteCount = BitsPerSample == 8
            ? static_cast<uint64>(PcmDataSize) * sizeof(int16)
            : PcmDataSize;
        if (BytesPerFrame == 0 ||
            PcmDataSize % BytesPerFrame != 0 ||
            OutputByteCount > MAX_int32)
        {
            OutError = TEXT("The PCM WAVE sample data is not aligned to complete frames.");
            return false;
        }
        if (BitsPerSample == 16)
        {
            OutPcm16.Append(PcmData, static_cast<int32>(PcmDataSize));
        }
        else
        {
            OutPcm16.SetNumUninitialized(static_cast<int32>(PcmDataSize) * 2);
            for (uint32 SampleIndex = 0; SampleIndex < PcmDataSize; ++SampleIndex)
            {
                const int16 Sample = static_cast<int16>(
                    (static_cast<int32>(PcmData[SampleIndex]) - 128) << 8);
                OutPcm16[SampleIndex * 2] = static_cast<uint8>(Sample & 0xFF);
                OutPcm16[SampleIndex * 2 + 1] =
                    static_cast<uint8>((Sample >> 8) & 0xFF);
            }
        }

        OutChannelCount = ChannelCount;
        OutSampleRate = static_cast<int32>(SampleRate);
        OutError.Reset();
        return true;
    }
}

bool FRedFactionGlobalSoundRuntime::ParseDefinitions(
    const FString& Text,
    TArray<FRedFactionGlobalSoundDefinition>& OutDefinitions,
    FString& OutError)
{
    OutDefinitions.Reset();
    TArray<FString> Lines;
    Text.ParseIntoArrayLines(Lines, false);
    bool bInsideSounds = false;
    bool bFoundSoundsSection = false;
    for (FString Line : Lines)
    {
        const int32 CommentIndex = Line.Find(TEXT("//"));
        if (CommentIndex != INDEX_NONE)
        {
            Line.LeftInline(CommentIndex, EAllowShrinking::No);
        }
        Line.TrimStartAndEndInline();
        if (Line.Equals(TEXT("#Sounds Start"), ESearchCase::IgnoreCase))
        {
            bInsideSounds = true;
            bFoundSoundsSection = true;
            continue;
        }
        if (Line.Equals(TEXT("#Sounds End"), ESearchCase::IgnoreCase))
        {
            break;
        }
        if (!bInsideSounds || !Line.StartsWith(TEXT("\"")))
        {
            continue;
        }

        const int32 ClosingQuote = Line.Find(
            TEXT("\""),
            ESearchCase::CaseSensitive,
            ESearchDir::FromStart,
            1);
        TArray<FString> NumericTokens;
        if (ClosingQuote != INDEX_NONE)
        {
            Line.Mid(ClosingQuote + 1).ParseIntoArrayWS(NumericTokens);
        }
        if (ClosingQuote <= 1 || NumericTokens.Num() < 3)
        {
            OutError = FString::Printf(
                TEXT("sounds.tbl row %d does not match RF.exe's filename/float/float/float contract."),
                OutDefinitions.Num());
            OutDefinitions.Reset();
            return false;
        }

        FRedFactionGlobalSoundDefinition& Definition =
            OutDefinitions.AddDefaulted_GetRef();
        Definition.FileName = Line.Mid(1, ClosingQuote - 1);
        if (!LexTryParseString(Definition.MinimumDistance, *NumericTokens[0]) ||
            !LexTryParseString(Definition.Volume, *NumericTokens[1]) ||
            !LexTryParseString(Definition.Rolloff, *NumericTokens[2]) ||
            Definition.FileName.IsEmpty() ||
            !FMath::IsFinite(Definition.MinimumDistance) ||
            !FMath::IsFinite(Definition.Volume) ||
            !FMath::IsFinite(Definition.Rolloff) ||
            Definition.MinimumDistance < 0.0f ||
            Definition.Volume < 0.0f ||
            Definition.Rolloff < 0.0f)
        {
            OutError = FString::Printf(
                TEXT("sounds.tbl row %d contains invalid fields."),
                OutDefinitions.Num() - 1);
            OutDefinitions.Reset();
            return false;
        }
    }

    if (!bFoundSoundsSection || OutDefinitions.IsEmpty())
    {
        OutError = TEXT("sounds.tbl does not contain a populated #Sounds section.");
        OutDefinitions.Reset();
        return false;
    }
    OutError.Reset();
    return true;
}

bool FRedFactionGlobalSoundRuntime::LoadDefinitions(
    UObject* WorldContextObject,
    TArray<FRedFactionGlobalSoundDefinition>& OutDefinitions,
    FString& OutError)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    URedFactionInstallSubsystem* InstallSubsystem = GameInstance
        ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>()
        : nullptr;
    if (!InstallSubsystem)
    {
        OutError = TEXT("The Red Faction global-sound runtime is unavailable.");
        return false;
    }

    const FRedFactionVirtualFileSourceIdentity SourceIdentity {
        InstallSubsystem->GetResolvedInstallRoot(),
        InstallSubsystem->SynchronizeVirtualFileSourceGeneration(),
        reinterpret_cast<UPTRINT>(InstallSubsystem),
    };
    if (IsRedFactionVirtualFileCacheCurrent(
            !GRedFactionGlobalSoundDefinitionCache.Definitions.IsEmpty(),
            GRedFactionGlobalSoundDefinitionCache.SourceIdentity,
            SourceIdentity))
    {
        OutDefinitions = GRedFactionGlobalSoundDefinitionCache.Definitions;
        OutError.Reset();
        return true;
    }

    GRedFactionGlobalSoundDefinitionCache = FRedFactionGlobalSoundDefinitionCache();
    TArray<uint8> Bytes;
    if (!InstallSubsystem->ReadVirtualFileBytesCached(
            TEXT("sounds.tbl"), true, Bytes, OutError))
    {
        return false;
    }
    TArray<ANSICHAR> TextBytes;
    TextBytes.SetNumUninitialized(Bytes.Num() + 1);
    if (!Bytes.IsEmpty())
    {
        FMemory::Memcpy(TextBytes.GetData(), Bytes.GetData(), Bytes.Num());
    }
    TextBytes.Last() = '\0';

    TArray<FRedFactionGlobalSoundDefinition> Definitions;
    if (!ParseDefinitions(
            ANSI_TO_TCHAR(TextBytes.GetData()), Definitions, OutError))
    {
        return false;
    }

    const FRedFactionVirtualFileSourceIdentity PublishedSourceIdentity {
        InstallSubsystem->GetResolvedInstallRoot(),
        InstallSubsystem->SynchronizeVirtualFileSourceGeneration(),
        reinterpret_cast<UPTRINT>(InstallSubsystem),
    };
    if (!SourceIdentity.Matches(PublishedSourceIdentity))
    {
        OutError = TEXT("The Red Faction virtual-file source changed while global sounds were loading.");
        return false;
    }

    FRedFactionGlobalSoundDefinitionCache CandidateCache;
    CandidateCache.SourceIdentity = SourceIdentity;
    CandidateCache.Definitions = Definitions;
    GRedFactionGlobalSoundDefinitionCache = MoveTemp(CandidateCache);
    OutDefinitions = MoveTemp(Definitions);
    OutError.Reset();
    return true;
}

bool FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(
    const TArray<uint8>& WaveBytes,
    TArray<uint8>& OutPcm16,
    int32& OutChannelCount,
    int32& OutSampleRate,
    FString& OutError)
{
    return DecodeWaveBytesToPcm16(
        WaveBytes,
        OutPcm16,
        OutChannelCount,
        OutSampleRate,
        OutError);
}

bool FRedFactionGlobalSoundRuntime::ParseLoopingMetadata(const FString& Text, TMap<FString,bool>& OutSounds, FString& OutError)
{
    OutSounds.Reset(); FRedFactionTableDocument Document;
    if (!URedFactionImportLibrary::ParseTableText(TEXT("bluebeard.bty"),Text,Document,OutError)) return false;
    TMap<FString,bool> Candidate; FString Current; bool bLooping=false; int32 Count=0;
    const auto Commit = [&]()
    {
        if (Current.IsEmpty()) return true;
        if (const bool* Existing=Candidate.Find(Current); Existing && *Existing!=bLooping)
        { OutError=TEXT("Conflicting loop flags for a sound basename in bluebeard.bty."); return false; }
        Candidate.Add(Current,bLooping); return true;
    };
    for (const auto& Section:Document.Sections) for (const auto& Entry:Section.Entries)
    {
        if (Entry.Name.Equals(TEXT("$Sound"),ESearchCase::IgnoreCase))
        {
            if (!Commit()) return false;
            if (++Count>4096 || Entry.Value.Len()<3 || !Entry.Value.StartsWith(TEXT("\"")) || !Entry.Value.EndsWith(TEXT("\"")))
            { OutError=TEXT("Invalid or over-capacity bluebeard.bty sound record."); return false; }
            Current=SoundMetadataKey(Entry.Value.Mid(1,Entry.Value.Len()-2)); bLooping=false;
            if (Current.IsEmpty()) { OutError=TEXT("Empty sound filename in bluebeard.bty."); return false; }
        }
        else if (Entry.Name.Equals(TEXT("+Looping Sound"),ESearchCase::IgnoreCase))
        {
            if (Current.IsEmpty()) { OutError=TEXT("Loop marker precedes sound record."); return false; }
            bLooping=true;
        }
    }
    if (!Commit()) return false;
    if (Candidate.IsEmpty()) { OutError=TEXT("No sound records in bluebeard.bty."); return false; }
    OutSounds=MoveTemp(Candidate); OutError.Reset(); return true;
}

bool FRedFactionGlobalSoundRuntime::ResolveLoopingMetadata(UObject* Context, const FString& FileName, bool& bOutLooping, FString& OutError)
{
    const FString RequestedFileName = FileName;
    bOutLooping = false;
    const TWeakObjectPtr<UObject> HeldContext(Context);
    const TWeakObjectPtr<UWorld> HeldWorld(IsValid(Context) ? Context->GetWorld() : nullptr);
    const TWeakObjectPtr<UGameInstance> HeldInstance(HeldWorld.IsValid() ? HeldWorld->GetGameInstance() : nullptr);
    const TWeakObjectPtr<URedFactionInstallSubsystem> HeldInstall(HeldInstance.IsValid()
        ? HeldInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr);
    const auto SameContext = [&]()
    {
        return HeldContext.IsValid() && HeldWorld.IsValid() && !HeldWorld->bIsTearingDown && HeldInstance.IsValid() && HeldInstall.IsValid() &&
            HeldContext->GetWorld() == HeldWorld.Get() && HeldWorld->GetGameInstance() == HeldInstance.Get() &&
            HeldInstance->GetSubsystem<URedFactionInstallSubsystem>() == HeldInstall.Get();
    };
    if (!SameContext()) { OutError = TEXT("Sound metadata requires the selected install runtime."); return false; }
    const uint64 RequestSerial = ++GSoundLoopMetadataRequestSerial;
    const FRedFactionVirtualFileSourceIdentity Identity{HeldInstall->GetResolvedInstallRoot(),
        HeldInstall->SynchronizeVirtualFileSourceGeneration(), reinterpret_cast<UPTRINT>(HeldInstall.Get())};
    const auto Current = [&]()
    {
        if (GSoundLoopMetadataRequestSerial != RequestSerial || !SameContext()) return false;
        const FRedFactionVirtualFileSourceIdentity Published{HeldInstall->GetResolvedInstallRoot(),
            HeldInstall->GetVirtualFileSourceGeneration(), reinterpret_cast<UPTRINT>(HeldInstall.Get())};
        return Identity.Matches(Published) && GSoundLoopMetadataRequestSerial == RequestSerial && SameContext();
    };
    const auto Changed = [&]()
    {
        OutError = TEXT("Sound metadata context or source changed while loading.");
        return false;
    };
    if (!Current()) return Changed();
    if (!IsRedFactionVirtualFileCacheCurrent(GSoundLoopMetadata.bLoaded, GSoundLoopMetadata.SourceIdentity, Identity))
    {
        // 5FA520 may fail to open the optional table; 5FA340 then returns no
        // record and 5C0220 uses 664940's loop flag0. A failed index/read/parse
        // does not prove that absence, so retain those failures separately.
        TArray<FRedFactionVirtualFileLocation> Locations;
        const bool bIndexed = HeldInstall->EnumerateVirtualFiles(Locations, OutError);
        if (!Current()) return Changed();
        if (!bIndexed) return false;
        bool bHasMetadata = false;
        for (const auto& Location : Locations)
            if (Location.LogicalFileName.Equals(TEXT("bluebeard.bty"), ESearchCase::IgnoreCase))
            { bHasMetadata = true; break; }
        TMap<FString,bool> Candidate;
        if (bHasMetadata)
        {
            TArray<uint8> Bytes;
            const bool bRead = HeldInstall->ReadVirtualFileBytesCached(TEXT("bluebeard.bty"), true, Bytes, OutError);
            if (!Current()) return Changed();
            if (!bRead) return false;
            Bytes.Add(0);
            const bool bParsed = ParseLoopingMetadata(ANSI_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Bytes.GetData())), Candidate, OutError);
            if (!Current()) return Changed();
            if (!bParsed) return false;
        }
        if (!Current()) return Changed();
        GSoundLoopMetadata.SourceIdentity = Identity;
        GSoundLoopMetadata.Sounds = MoveTemp(Candidate);
        GSoundLoopMetadata.bLoaded = true;
    }
    // RF's missing-record fallback at0x664940 has loop flags=0. The sorted
    // metadata comparator0x5FA4A0 ignores Windows directories and case.
    bOutLooping=GSoundLoopMetadata.Sounds.FindRef(SoundMetadataKey(RequestedFileName));
    OutError.Reset(); return true;
}

bool FRedFactionGlobalSoundRuntime::CreateFinitePcm16SoundWave(UObject* SoundOuter,
    const TArray<uint8>& Pcm16,const int32 ChannelCount,const int32 SampleRate,
    USoundWaveProcedural*& OutSoundWave,FString& OutError)
{
    OutSoundWave=nullptr;
    if (!IsValid(SoundOuter))
    {
        OutError=TEXT("Finite PCM audio requires a live sound owner.");
        return false;
    }
    TStrongObjectPtr<URedFactionFinitePcmSoundWave> Prepared(NewObject<URedFactionFinitePcmSoundWave>(SoundOuter));
    if (!Prepared.IsValid())
    {
        OutError=TEXT("Unable to allocate a finite PCM sound wave.");
        return false;
    }
    if (!Prepared->InitializePcm16(Pcm16,ChannelCount,SampleRate,OutError)) return false;
    OutSoundWave=Prepared.Get();
    OutError.Reset();
    return true;
}

bool FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(
    UObject* WorldContextObject,
    const FString& FileName,
    USoundWaveProcedural*& OutSoundWave,
    FString& OutError,
    const bool bLooping,
    UObject* SoundOuter)
{
    OutSoundWave = nullptr;
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    URedFactionInstallSubsystem* InstallSubsystem = GameInstance
        ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>()
        : nullptr;
    if (!InstallSubsystem || FileName.IsEmpty())
    {
        OutError = TEXT("The streamed Red Faction sound or install runtime is unavailable.");
        return false;
    }

    TArray<uint8> WaveBytes;
    if (!InstallSubsystem->ReadVirtualFileBytesCached(
            FileName, true, WaveBytes, OutError))
    {
        return false;
    }
    TArray<uint8> Pcm16;
    int32 ChannelCount = 0;
    int32 SampleRate = 0;
    if (!DecodeWaveToPcm16(
            WaveBytes, Pcm16, ChannelCount, SampleRate, OutError))
    {
        const FString DecodeError = OutError;
        OutError = FString::Printf(
            TEXT("Unable to decode streamed audio %s: %s"),
            *FileName,
            *DecodeError);
        return false;
    }

    // The game's music has its own volume.
    FRedFactionVirtualFileLocation Source;
    FString SourceError;
    USoundClass* const MusicClass = InstallSubsystem->ResolveVirtualFileLocation(FileName, Source, SourceError) &&
            FRedFactionGameSettings::ResolveSoundGroup(Source.SourceArchivePath) == ERedFactionSoundGroup::Music
        ? FRedFactionGameSettings::GetSoundClass(ERedFactionSoundGroup::Music) : nullptr;
    if (!bLooping)
    {
        const bool bCreated = CreateFinitePcm16SoundWave(SoundOuter ? SoundOuter : WorldContextObject,
            Pcm16,ChannelCount,SampleRate,OutSoundWave,OutError);
        if (bCreated && OutSoundWave && MusicClass) OutSoundWave->SoundClassObject = MusicClass;
        return bCreated;
    }

    USoundWaveProcedural* SoundWave = NewObject<USoundWaveProcedural>(
        SoundOuter ? SoundOuter : WorldContextObject);
    if (!SoundWave)
    {
        OutError = TEXT("Unable to allocate a procedural Red Faction sound wave.");
        return false;
    }
    SoundWave->NumChannels = ChannelCount;
    SoundWave->SetSampleRate(static_cast<uint32>(SampleRate));
    SoundWave->SampleByteSize = sizeof(int16);
    SoundWave->SoundGroup = SOUNDGROUP_Effects;
    SoundWave->bLooping = bLooping;
    if (MusicClass) SoundWave->SoundClassObject = MusicClass;
    const int32 BytesPerFrame = sizeof(int16) * ChannelCount;
    SoundWave->Duration = bLooping
        ? INDEFINITELY_LOOPING_DURATION
        : static_cast<float>(Pcm16.Num()) /
            static_cast<float>(FMath::Max(BytesPerFrame * SampleRate, 1));
    if (bLooping)
    {
        const TSharedRef<TArray<uint8>, ESPMode::ThreadSafe> LoopPcm =
            MakeShared<TArray<uint8>, ESPMode::ThreadSafe>(Pcm16);
        SoundWave->OnSoundWaveProceduralUnderflow.BindLambda(
            [LoopPcm](USoundWaveProcedural* UnderflowWave, int32)
            {
                if (UnderflowWave && !LoopPcm->IsEmpty())
                {
                    UnderflowWave->QueueAudio(
                        LoopPcm->GetData(), LoopPcm->Num());
                }
            });
    }
    SoundWave->QueueAudio(Pcm16.GetData(), Pcm16.Num());
    OutSoundWave = SoundWave;
    OutError.Reset();
    return true;
}

float FRedFactionGlobalSoundRuntime::ComputeRetailMaximumAudibleDistance(
    const float MinimumDistance,
    const float Volume,
    const float Rolloff)
{
    const float NormalizedMinimumDistance =
        FMath::IsFinite(MinimumDistance) && MinimumDistance > 0.0f
        ? MinimumDistance
        : 1.0f;
    if (!FMath::IsFinite(Volume) ||
        !FMath::IsFinite(Rolloff) ||
        Volume <= 0.0f ||
        Rolloff <= 0.0f)
    {
        return NormalizedMinimumDistance;
    }

    const float MaximumDistance = NormalizedMinimumDistance *
        (Volume / (Rolloff * RetailMinimumAudibleAbsoluteGain) +
            1.0f - 1.0f / Rolloff);
    return FMath::Max(MaximumDistance, NormalizedMinimumDistance);
}

float FRedFactionGlobalSoundRuntime::ComputeRetailPositionedGain(
    const float MinimumDistance,
    const float Volume,
    const float Rolloff,
    const float ListenerDistance,
    const float SourceGain)
{
    const float NormalizedMinimumDistance =
        FMath::IsFinite(MinimumDistance) && MinimumDistance > 0.0f
        ? MinimumDistance
        : 1.0f;
    if (!FMath::IsFinite(ListenerDistance) ||
        !FMath::IsFinite(SourceGain) ||
        !FMath::IsFinite(Rolloff) ||
        SourceGain <= 0.0f ||
        Rolloff <= 0.0f)
    {
        return 0.0f;
    }

    const float MaximumDistance = ComputeRetailMaximumAudibleDistance(
        NormalizedMinimumDistance,
        Volume,
        Rolloff);
    if (ListenerDistance > MaximumDistance)
    {
        return 0.0f;
    }
    if (ListenerDistance <= NormalizedMinimumDistance)
    {
        return SourceGain;
    }

    const float Denominator =
        ((ListenerDistance / NormalizedMinimumDistance) - 1.0f) *
            Rolloff + 1.0f;
    return Denominator > UE_SMALL_NUMBER
        ? FMath::Clamp(SourceGain / Denominator, 0.0f, SourceGain)
        : SourceGain;
}

bool FRedFactionGlobalSoundRuntime::ShouldAdmitRetailAmbientVoice(
    const float MinimumDistance,
    const float Volume,
    const float Rolloff,
    const float ListenerDistance,
    const float SourceGain)
{
    return ComputeRetailPositionedGain(
        MinimumDistance,
        Volume,
        Rolloff,
        ListenerDistance,
        SourceGain) >= RetailAmbientAdmissionGain;
}

int32 FRedFactionGlobalSoundRuntime::TryReserveRetailAmbientFrontendSlot(
    float& InOutDelayRemainingSeconds,
    const float DeltaSeconds,
    bool& bInOutAdmissionPending,
    int32& InOutActiveSlotCount)
{
    if (!bInOutAdmissionPending)
    {
        return INDEX_NONE;
    }
    const float SafeDeltaSeconds =
        FMath::IsFinite(DeltaSeconds) ? FMath::Max(DeltaSeconds, 0.0f) : 0.0f;
    if (!FMath::IsFinite(InOutDelayRemainingSeconds))
    {
        InOutDelayRemainingSeconds = 0.0f;
    }
    if (InOutDelayRemainingSeconds > 0.0f)
    {
        InOutDelayRemainingSeconds = FMath::Max(
            InOutDelayRemainingSeconds - SafeDeltaSeconds,
            0.0f);
        if (InOutDelayRemainingSeconds > 0.0f)
        {
            return INDEX_NONE;
        }
    }
    // RF resets the embedded timer after this one reservation attempt,
    // regardless of whether the fixed frontend pool has room.
    bInOutAdmissionPending = false;
    if (InOutActiveSlotCount < 0 ||
        InOutActiveSlotCount >= RetailAmbientVoiceSlotCount)
    {
        return INDEX_NONE;
    }

    return InOutActiveSlotCount++;
}

FSoundAttenuationSettings FRedFactionGlobalSoundRuntime::BuildRetailPositionedAttenuation(
    const float MinimumDistance,
    const float Volume,
    const float Rolloff)
{
    const float NormalizedMinimumDistance =
        FMath::IsFinite(MinimumDistance) && MinimumDistance > 0.0f
        ? MinimumDistance
        : 1.0f;
    const float NormalizedVolume =
        FMath::IsFinite(Volume) ? FMath::Max(Volume, 0.0f) : 0.0f;
    const float NormalizedRolloff =
        FMath::IsFinite(Rolloff) && Rolloff > 0.0f ? Rolloff : 1.0f;
    const float MaximumDistance = ComputeRetailMaximumAudibleDistance(
        NormalizedMinimumDistance,
        NormalizedVolume,
        NormalizedRolloff);

    FSoundAttenuationSettings Settings;
    Settings.bAttenuate = NormalizedVolume > 0.0f;
    Settings.bSpatialize = true;
    Settings.DistanceAlgorithm = EAttenuationDistanceModel::Custom;
    Settings.AttenuationShape = EAttenuationShape::Sphere;
    Settings.AttenuationShapeExtents = FVector(
        NormalizedMinimumDistance * RfUnitsToUnrealCentimeters,
        0.0f,
        0.0f);
    Settings.FalloffDistance = FMath::Max(
        (MaximumDistance - NormalizedMinimumDistance) *
            RfUnitsToUnrealCentimeters,
        1.0f);

    FRichCurve* Curve = Settings.CustomAttenuationCurve.GetRichCurve();
    Curve->Reset();
    for (int32 SampleIndex = 0;
         SampleIndex <= RetailAttenuationCurveSampleCount;
         ++SampleIndex)
    {
        const float Alpha = RetailAttenuationPreCutoffAlpha *
            static_cast<float>(SampleIndex) /
            static_cast<float>(RetailAttenuationCurveSampleCount);
        const float Distance = FMath::Lerp(
            NormalizedMinimumDistance,
            MaximumDistance,
            Alpha);
        const float Gain = ComputeRetailPositionedGain(
            NormalizedMinimumDistance,
            NormalizedVolume,
            NormalizedRolloff,
            Distance);
        const FKeyHandle KeyHandle = Curve->AddKey(Alpha, Gain);
        Curve->SetKeyInterpMode(KeyHandle, RCIM_Linear);
    }
    const FKeyHandle CutoffKey = Curve->AddKey(1.0f, 0.0f);
    Curve->SetKeyInterpMode(CutoffKey, RCIM_Constant);
    if (FRedFactionUnrealAudio::IsActive()) FRedFactionUnrealAudio::Dress(Settings, true);
    return Settings;
}

void FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(
    UAudioComponent* AudioComponent,
    const float MinimumDistance,
    const float Volume,
    const float Rolloff)
{
    if (!AudioComponent)
    {
        return;
    }

    AudioComponent->bAllowSpatialization = true;
    AudioComponent->bOverrideAttenuation = true;
    AudioComponent->SetAttenuationOverrides(
        BuildRetailPositionedAttenuation(
            MinimumDistance,
            Volume,
            Rolloff));
}

namespace RedFactionSourceBoundSoundPrivate
{
    bool IsSourceCurrent(UObject* Context, const FRedFactionVirtualFileSourceIdentity& Expected)
    {
        const TWeakObjectPtr<UObject> HeldContext(Context);
        const TWeakObjectPtr<UWorld> HeldWorld(IsValid(Context) ? Context->GetWorld() : nullptr);
        const TWeakObjectPtr<UGameInstance> HeldInstance(HeldWorld.IsValid() ? HeldWorld->GetGameInstance() : nullptr);
        const TWeakObjectPtr<URedFactionInstallSubsystem> HeldInstall(HeldInstance.IsValid()
            ? HeldInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr);
        const auto SameContext = [&]()
        {
            return HeldContext.IsValid() && HeldWorld.IsValid() && !HeldWorld->bIsTearingDown && HeldInstance.IsValid() && HeldInstall.IsValid() &&
                HeldContext->GetWorld() == HeldWorld.Get() && HeldWorld->GetGameInstance() == HeldInstance.Get() &&
                HeldInstance->GetSubsystem<URedFactionInstallSubsystem>() == HeldInstall.Get();
        };
        if (!SameContext()) return false;
        const FRedFactionVirtualFileSourceIdentity Current{
            HeldInstall->GetResolvedInstallRoot(), HeldInstall->GetVirtualFileSourceGeneration(),
            reinterpret_cast<UPTRINT>(HeldInstall.Get())};
        return Expected.Matches(Current) && SameContext();
    }

    bool PlayPositionedEvent(
        UObject* Context, const int32 EventIndex, const FVector& Position,
        const FRedFactionVirtualFileSourceIdentity* Expected, FString& Error,
        const FRedFactionEntitySpeechResourceSnapshot* Prepared,
        TFunctionRef<bool()> IsReceiptCurrent)
    {
        const FRedFactionVirtualFileSourceIdentity Source = Expected ? *Expected : FRedFactionVirtualFileSourceIdentity();
        const FVector CapturedPosition = Position;
        const TWeakObjectPtr<UObject> HeldContext(Context);
        const TWeakObjectPtr<UWorld> HeldWorld(IsValid(Context) ? Context->GetWorld() : nullptr);
        const auto Current = [&]()
        {
            const auto SameContext = [&]()
            {
                return HeldContext.IsValid() && HeldWorld.IsValid() && !HeldWorld->bIsTearingDown &&
                    HeldContext->GetWorld() == HeldWorld.Get();
            };
            return SameContext() && IsReceiptCurrent() && SameContext() &&
                (!Expected || IsSourceCurrent(HeldContext.Get(), Source)) &&
                SameContext() && IsReceiptCurrent() && SameContext() &&
                (!Expected || IsSourceCurrent(HeldContext.Get(), Source)) && SameContext();
        };
        const auto Changed = [&]()
        {
            Error = TEXT("The positional sound context or retained source changed during preparation.");
            return false;
        };
        if (!Current()) return Changed();
        if (HeldWorld->GetNetMode() == NM_DedicatedServer)
        {
            // Preserve the compatibility API's established presentation policy.
            // The native source-bound API never reports an unsubmitted voice.
            if (Expected)
            {
                Error = TEXT("Native positional audio has no dedicated-server presentation backend.");
                return false;
            }
            Error.Reset();
            return true;
        }
        FRedFactionGlobalSoundDefinition Definition;
        if (Expected)
        {
            FRedFactionEntitySpeechResourceSnapshot Registered = Prepared ? *Prepared : FRedFactionEntitySpeechResourceSnapshot();
            int32 LogicalEvent = Prepared ? EventIndex : INDEX_NONE;
            const bool bRegistered = Prepared || CaptureRedFactionNativeGlobalSoundEvent(
                Context, EventIndex, Registered, LogicalEvent, Error);
            if (!Current()) return Changed();
            if (!bRegistered) return false;
            if (!Registered.SourceIdentity.Matches(Source) || !Registered.Payload.IsValid()) return Changed();
            const auto* Event = Registered.Payload->GetEvent(LogicalEvent);
            if (!Event)
            {
                Error = TEXT("The native global event has no registered sound resource.");
                return false;
            }
            // Native registration is filename-only and retains the first
            // tuple's parameters; a raw table row can name an earlier tuple.
            Definition.FileName = Event->FileName;
            Definition.MinimumDistance = Event->MinimumDistance;
            Definition.Volume = Event->Volume;
            Definition.Rolloff = Event->Rolloff;
        }
        else
        {
            TArray<FRedFactionGlobalSoundDefinition> Definitions;
            const bool bDefinitionsReady = FRedFactionGlobalSoundRuntime::LoadDefinitions(Context, Definitions, Error);
            if (!Current()) return Changed();
            if (!bDefinitionsReady || !Definitions.IsValidIndex(EventIndex))
            {
                if (Error.IsEmpty()) Error = FString::Printf(TEXT("sounds.tbl does not contain global event %d."), EventIndex);
                return false;
            }
            Definition = Definitions[EventIndex];
        }
        bool bLooping = false;
        if (Expected)
        {
            const bool bMetadataReady = FRedFactionGlobalSoundRuntime::ResolveLoopingMetadata(
                Context, Definition.FileName, bLooping, Error);
            if (!Current()) return Changed();
            if (!bMetadataReady) return false;
        }
        USoundWaveProcedural* Wave = nullptr;
        const bool bWaveReady = FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(
            Context, Definition.FileName, Wave, Error, bLooping,
            Expected ? static_cast<UObject*>(HeldWorld.Get()) : Context);
        // Receipt/source checks may reenter game code and collect unreferenced
        // UObjects. Retain the returned wave before invoking either callback.
        const TStrongObjectPtr<USoundWaveProcedural> HeldWave(Wave);
        if (!Current()) return Changed();
        if (!bWaveReady || !IsValid(Wave)) return false;
        const TStrongObjectPtr<USoundAttenuation> Attenuation(NewObject<USoundAttenuation>(Wave));
        if (!Current()) return Changed();
        if (!Attenuation.IsValid())
        {
            Error = TEXT("Unable to allocate Red Faction global-sound attenuation.");
            return false;
        }
        Attenuation->Attenuation = FRedFactionGlobalSoundRuntime::BuildRetailPositionedAttenuation(
            Definition.MinimumDistance, Definition.Volume, Definition.Rolloff);
        const TWeakObjectPtr<UAudioComponent> Voice(UGameplayStatics::SpawnSoundAtLocation(
            Context, Wave, FRedFactionUnrealAudio::ClearOfWall(Context, CapturedPosition), FRotator::ZeroRotator,
            FMath::Clamp(Definition.Volume, 0.0f, 1.0f), 1.0f, 0.0f,
            Attenuation.Get(), nullptr, true));
        if (!Current())
        {
            if (Voice.IsValid()) Voice->Stop();
            return Changed();
        }
        if (!Voice.IsValid())
        {
            // The engine makes no voice for a short sound nobody is near enough to hear.
            // The source-bound calls still say that no voice was made, but it is no error.
            if (HeldWorld.IsValid() && HeldWorld->GetAudioDeviceRaw()) { Error.Reset(); return !Expected; }
            Error = FString::Printf(TEXT("Unable to spawn sounds.tbl event %d (%s)."), EventIndex, *Definition.FileName);
            return false;
        }
        if (Expected && bLooping)
        {
            const auto Handle = MakeShared<FTimerHandle>();
            HeldWorld->GetTimerManager().SetTimer(*Handle, FTimerDelegate::CreateLambda(
                [HeldWorld, Voice, Source, Handle]()
                {
                    if (!HeldWorld.IsValid()) return;
                    if (!Voice.IsValid() || !Voice->IsPlaying() || !IsSourceCurrent(HeldWorld.Get(), Source))
                    {
                        if (HeldWorld.IsValid()) HeldWorld->GetTimerManager().ClearTimer(*Handle);
                        if (Voice.IsValid()) Voice->Stop();
                    }
                }), 0.05f, true);
            if (!Current())
            {
                if (HeldWorld.IsValid()) HeldWorld->GetTimerManager().ClearTimer(*Handle);
                if (Voice.IsValid()) Voice->Stop();
                return Changed();
            }
        }
        Error.Reset();
        return true;
    }
}

bool FRedFactionGlobalSoundRuntime::Play2DEvent(
    UObject* WorldContextObject, const int32 EventIndex, FString& OutError)
{
    const UWorld* World = IsValid(WorldContextObject) ? WorldContextObject->GetWorld() : nullptr;
    if (!World)
    {
        OutError = TEXT("A Red Faction sound event needs a world.");
        return false;
    }
    if (World->GetNetMode() == NM_DedicatedServer) { OutError.Reset(); return true; }
    TArray<FRedFactionGlobalSoundDefinition> Definitions;
    if (!LoadDefinitions(WorldContextObject, Definitions, OutError)) return false;
    if (!Definitions.IsValidIndex(EventIndex) || Definitions[EventIndex].FileName.IsEmpty())
    {
        OutError = FString::Printf(TEXT("sounds.tbl has no event %d."), EventIndex);
        return false;
    }
    USoundWaveProcedural* Wave = nullptr;
    if (!CreateStreamedSoundWave(WorldContextObject, Definitions[EventIndex].FileName, Wave, OutError)) return false;
    UGameplayStatics::PlaySound2D(WorldContextObject, Wave, FMath::Clamp(Definitions[EventIndex].Volume, 0.0f, 1.0f));
    return true;
}

UAudioComponent* FRedFactionGlobalSoundRuntime::Start2DLoop(
    UObject* WorldContextObject, const int32 EventIndex, const float VolumeMultiplier, FString& OutError)
{
    TArray<FRedFactionGlobalSoundDefinition> Definitions;
    if (!LoadDefinitions(WorldContextObject, Definitions, OutError)) return nullptr;
    if (!Definitions.IsValidIndex(EventIndex) || Definitions[EventIndex].FileName.IsEmpty())
    {
        OutError = FString::Printf(TEXT("sounds.tbl has no event %d."), EventIndex);
        return nullptr;
    }
    USoundWaveProcedural* Wave = nullptr;
    if (!CreateStreamedSoundWave(WorldContextObject, Definitions[EventIndex].FileName, Wave, OutError, true)) return nullptr;
    UAudioComponent* Voice = UGameplayStatics::CreateSound2D(WorldContextObject, Wave,
        FMath::Clamp(Definitions[EventIndex].Volume, 0.0f, 1.0f), 1.0f, 0.0f, nullptr, false, false);
    if (!Voice) return nullptr;
    Voice->SetVolumeMultiplier(FMath::Clamp(Definitions[EventIndex].Volume, 0.0f, 1.0f) * VolumeMultiplier);
    Voice->Play();
    return Voice;
}

bool FRedFactionGlobalSoundRuntime::PlayPositionedEvent(
    UObject* WorldContextObject, const int32 EventIndex, const FVector& WorldLocation, FString& OutError)
{
    const auto Current = []() { return true; };
    return RedFactionSourceBoundSoundPrivate::PlayPositionedEvent(
        WorldContextObject, EventIndex, WorldLocation, nullptr, OutError, nullptr, Current);
}

bool FRedFactionGlobalSoundRuntime::PlayPositionedEventFromSource(
    UObject* WorldContextObject, const int32 EventIndex, const FVector& WorldLocation,
    const FRedFactionVirtualFileSourceIdentity& ExpectedSource, FString& OutError)
{
    const auto Current = []() { return true; };
    return RedFactionSourceBoundSoundPrivate::PlayPositionedEvent(
        WorldContextObject, EventIndex, WorldLocation, &ExpectedSource, OutError, nullptr, Current);
}


bool FRedFactionGlobalSoundRuntime::PlayPositionedRegisteredEventFromSource(
    UObject* WorldContextObject, const FRedFactionEntitySpeechResourceSnapshot& Registered,
    const int32 LogicalEvent, const FVector& WorldLocation, FString& OutError,
    TFunctionRef<bool()> IsReceiptCurrent)
{
    const auto Held = Registered;
    return RedFactionSourceBoundSoundPrivate::PlayPositionedEvent(
        WorldContextObject, LogicalEvent, WorldLocation, &Held.SourceIdentity,
        OutError, &Held, IsReceiptCurrent);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWaveCodecDecodeTest,
    "UnrealRed.Audio.WaveCodecDecode",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWaveCodecDecodeTest::RunTest(const FString& Parameters)
{
    const auto AppendFourCc = [](TArray<uint8>& Bytes, const ANSICHAR* FourCc)
    {
        Bytes.Append(reinterpret_cast<const uint8*>(FourCc), 4);
    };
    const auto AppendUint16 = [](TArray<uint8>& Bytes, const uint16 Value)
    {
        Bytes.Add(static_cast<uint8>(Value & 0xFFu));
        Bytes.Add(static_cast<uint8>(Value >> 8));
    };
    const auto AppendInt16 = [&AppendUint16](TArray<uint8>& Bytes, const int16 Value)
    {
        AppendUint16(Bytes, static_cast<uint16>(Value));
    };
    const auto AppendUint32 = [](TArray<uint8>& Bytes, const uint32 Value)
    {
        Bytes.Add(static_cast<uint8>(Value & 0xFFu));
        Bytes.Add(static_cast<uint8>((Value >> 8) & 0xFFu));
        Bytes.Add(static_cast<uint8>((Value >> 16) & 0xFFu));
        Bytes.Add(static_cast<uint8>(Value >> 24));
    };
    const auto ReadPcmSample = [](const TArray<uint8>& Bytes, const int32 SampleIndex)
    {
        return static_cast<int16>(
            static_cast<uint16>(Bytes[SampleIndex * 2]) |
            (static_cast<uint16>(Bytes[SampleIndex * 2 + 1]) << 8));
    };

    TArray<uint8> AdpcmWave;
    AppendFourCc(AdpcmWave, "RIFF");
    AppendUint32(AdpcmWave, 74);
    AppendFourCc(AdpcmWave, "WAVE");
    AppendFourCc(AdpcmWave, "fmt ");
    AppendUint32(AdpcmWave, 26);
    AppendUint16(AdpcmWave, 2);
    AppendUint16(AdpcmWave, 2);
    AppendUint32(AdpcmWave, 8000);
    AppendUint32(AdpcmWave, 32000);
    AppendUint16(AdpcmWave, 16);
    AppendUint16(AdpcmWave, 4);
    AppendUint16(AdpcmWave, 8);
    AppendUint16(AdpcmWave, 4);
    AppendUint16(AdpcmWave, 1);
    AppendInt16(AdpcmWave, 256);
    AppendInt16(AdpcmWave, 0);
    AppendFourCc(AdpcmWave, "fact");
    AppendUint32(AdpcmWave, 4);
    AppendUint32(AdpcmWave, 4);
    AppendFourCc(AdpcmWave, "data");
    AppendUint32(AdpcmWave, 16);
    AdpcmWave.Add(0);
    AdpcmWave.Add(0);
    AppendInt16(AdpcmWave, 16);
    AppendInt16(AdpcmWave, 32);
    AppendInt16(AdpcmWave, 1000);
    AppendInt16(AdpcmWave, -1000);
    AppendInt16(AdpcmWave, 900);
    AppendInt16(AdpcmWave, -900);
    AdpcmWave.Add(0x1F);
    AdpcmWave.Add(0x02);

    TArray<uint8> Pcm16;
    int32 ChannelCount = 0;
    int32 SampleRate = 0;
    FString Error;
    if (!TestTrue(
            TEXT("Microsoft ADPCM stereo fixture decodes"),
            FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(
                AdpcmWave,
                Pcm16,
                ChannelCount,
                SampleRate,
                Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("ADPCM channel count is retained"), ChannelCount, 2);
    TestEqual(TEXT("ADPCM sample rate is retained"), SampleRate, 8000);
    TestEqual(TEXT("ADPCM emits four stereo PCM frames"), Pcm16.Num(), 16);
    const int16 ExpectedAdpcmSamples[] = {
        900, -900,
        1000, -1000,
        1016, -1032,
        1016, -976};
    for (int32 SampleIndex = 0;
         SampleIndex < UE_ARRAY_COUNT(ExpectedAdpcmSamples);
         ++SampleIndex)
    {
        TestEqual(
            *FString::Printf(TEXT("ADPCM sample %d matches"), SampleIndex),
            ReadPcmSample(Pcm16, SampleIndex),
            ExpectedAdpcmSamples[SampleIndex]);
    }

    TArray<uint8> PcmWave;
    AppendFourCc(PcmWave, "RIFF");
    AppendUint32(PcmWave, 38);
    AppendFourCc(PcmWave, "WAVE");
    AppendFourCc(PcmWave, "fmt ");
    AppendUint32(PcmWave, 16);
    AppendUint16(PcmWave, 1);
    AppendUint16(PcmWave, 1);
    AppendUint32(PcmWave, 8000);
    AppendUint32(PcmWave, 8000);
    AppendUint16(PcmWave, 1);
    AppendUint16(PcmWave, 8);
    AppendFourCc(PcmWave, "data");
    AppendUint32(PcmWave, 2);
    PcmWave.Add(0);
    PcmWave.Add(128);
    TestTrue(
        TEXT("PCM regression fixture decodes"),
        FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(
            PcmWave,
            Pcm16,
            ChannelCount,
            SampleRate,
            Error));
    TestEqual(TEXT("Eight-bit PCM expands to signed PCM16"), Pcm16.Num(), 4);
    TestEqual(
        TEXT("Unsigned PCM zero maps to negative full scale"),
        ReadPcmSample(Pcm16, 0),
        static_cast<int16>(MIN_int16));
    TestEqual(TEXT("Unsigned PCM midpoint maps to silence"), ReadPcmSample(Pcm16, 1), static_cast<int16>(0));

    TArray<uint8> InvalidPredictorWave = AdpcmWave;
    InvalidPredictorWave[InvalidPredictorWave.Num() - 16] = 1;
    TestFalse(
        TEXT("An out-of-range ADPCM predictor fails closed"),
        FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(
            InvalidPredictorWave,
            Pcm16,
            ChannelCount,
            SampleRate,
            Error));

    TArray<uint8> TruncatedWave = AdpcmWave;
    TruncatedWave.Pop(EAllowShrinking::No);
    return TestFalse(
        TEXT("A truncated RIFF payload fails closed"),
        FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(
            TruncatedWave,
            Pcm16,
            ChannelCount,
            SampleRate,
            Error));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRespawnGlobalSoundDefinitionTest,
    "UnrealRed.Respawn.GlobalSoundDefinitions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRespawnGlobalSoundDefinitionTest::RunTest(
    const FString& Parameters)
{
    const FString Fixture =
        TEXT("#Sounds Start\n\"powerup_respawn.wav\" 1.0 .70 1.0\n")
        TEXT("\"player_respawn.wav\" 2.0 .80 1.0\n#Sounds End\n");
    TArray<FRedFactionGlobalSoundDefinition> Definitions;
    FString Error;
    if (!TestTrue(
            TEXT("RF sounds rows parse by stable event order"),
            FRedFactionGlobalSoundRuntime::ParseDefinitions(
                Fixture, Definitions, Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Two ordered sound events are retained"), Definitions.Num(), 2);
    TestEqual(TEXT("Event filename is retained"), Definitions[1].FileName, FString(TEXT("player_respawn.wav")));
    TestEqual(TEXT("Event minimum distance is retained"), Definitions[1].MinimumDistance, 2.0f);
    TestEqual(TEXT("Event volume is retained"), Definitions[1].Volume, 0.8f);
    return TestEqual(TEXT("Event rolloff is retained"), Definitions[1].Rolloff, 1.0f);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRetailSoundSpatializationTest,
    "UnrealRed.Audio.RetailSoundSpatialization",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRetailSoundSpatializationTest::RunTest(
    const FString& Parameters)
{
    constexpr float MinimumDistance = 10.0f;
    constexpr float Volume = 0.8f;
    constexpr float Rolloff = 1.0f;
    constexpr float ExpectedMaximumDistance = 160.0f;
    TestTrue(
        TEXT("RF rolloff-one maximum distance reaches absolute five-percent gain"),
        FMath::IsNearlyEqual(
            FRedFactionGlobalSoundRuntime::ComputeRetailMaximumAudibleDistance(
                MinimumDistance,
                Volume,
                Rolloff),
            ExpectedMaximumDistance));
    TestTrue(
        TEXT("RF positioned gain is unity through minimum distance"),
        FMath::IsNearlyEqual(
            FRedFactionGlobalSoundRuntime::ComputeRetailPositionedGain(
                MinimumDistance,
                Volume,
                Rolloff,
                MinimumDistance),
            1.0f));
    TestTrue(
        TEXT("RF rolloff-one gain is minimum over listener distance"),
        FMath::IsNearlyEqual(
            FRedFactionGlobalSoundRuntime::ComputeRetailPositionedGain(
                MinimumDistance,
                Volume,
                Rolloff,
                20.0f),
            0.5f));
    TestTrue(
        TEXT("RF maximum distance leaves five-percent absolute gain at the boundary"),
        FMath::IsNearlyEqual(
            Volume * FRedFactionGlobalSoundRuntime::ComputeRetailPositionedGain(
                MinimumDistance,
                Volume,
                Rolloff,
                ExpectedMaximumDistance),
            0.05f));
    TestEqual(
        TEXT("RF hard cutoff returns silence beyond maximum distance"),
        FRedFactionGlobalSoundRuntime::ComputeRetailPositionedGain(
            MinimumDistance,
            Volume,
            Rolloff,
            ExpectedMaximumDistance + 0.01f),
        0.0f);
    TestEqual(
        TEXT("RF ambient frontend capacity is fixed at 25"),
        FRedFactionGlobalSoundRuntime::RetailAmbientVoiceSlotCount,
        25);
    TestTrue(
        TEXT("Ambient gain exactly at 0.1 is admitted"),
        FRedFactionGlobalSoundRuntime::ShouldAdmitRetailAmbientVoice(
            MinimumDistance,
            Volume,
            Rolloff,
            80.0f,
            Volume));
    TestFalse(
        TEXT("Ambient gain immediately below 0.1 is rejected"),
        FRedFactionGlobalSoundRuntime::ShouldAdmitRetailAmbientVoice(
            MinimumDistance,
            Volume,
            Rolloff,
            80.01f,
            Volume));

    float AdmissionDelaySeconds = 0.5f;
    bool bAdmissionPending = true;
    int32 ActiveAmbientSlotCount = 24;
    TestEqual(
        TEXT("An unelapsed ambient startup timer reserves no frontend slot"),
        FRedFactionGlobalSoundRuntime::TryReserveRetailAmbientFrontendSlot(
            AdmissionDelaySeconds,
            0.25f,
            bAdmissionPending,
            ActiveAmbientSlotCount),
        INDEX_NONE);
    TestTrue(
        TEXT("The ambient startup timer retains its remaining time"),
        FMath::IsNearlyEqual(AdmissionDelaySeconds, 0.25f));
    TestTrue(
        TEXT("An unelapsed ambient startup timer remains armed"),
        bAdmissionPending);
    TestEqual(
        TEXT("The exact timer boundary reserves the next frontend slot"),
        FRedFactionGlobalSoundRuntime::TryReserveRetailAmbientFrontendSlot(
            AdmissionDelaySeconds,
            0.25f,
            bAdmissionPending,
            ActiveAmbientSlotCount),
        24);
    TestFalse(
        TEXT("The ambient startup timer disarms after its reservation attempt"),
        bAdmissionPending);
    TestEqual(
        TEXT("Ambient frontend reservation reaches the retail cap"),
        ActiveAmbientSlotCount,
        25);
    float ImmediateAdmissionDelaySeconds = 0.0f;
    bool bImmediateAdmissionPending = true;
    TestEqual(
        TEXT("The twenty-sixth ambient record cannot exceed the frontend cap"),
        FRedFactionGlobalSoundRuntime::TryReserveRetailAmbientFrontendSlot(
            ImmediateAdmissionDelaySeconds,
            1.0f,
            bImmediateAdmissionPending,
            ActiveAmbientSlotCount),
        INDEX_NONE);
    TestFalse(
        TEXT("A full-pool ambient reservation failure still disarms admission"),
        bImmediateAdmissionPending);
    TestEqual(
        TEXT("A failed over-cap reservation leaves the slot count stable"),
        ActiveAmbientSlotCount,
        25);
    TestEqual(
        TEXT("A disarmed ambient record does not retry frontend reservation"),
        FRedFactionGlobalSoundRuntime::TryReserveRetailAmbientFrontendSlot(
            ImmediateAdmissionDelaySeconds,
            1.0f,
            bImmediateAdmissionPending,
            ActiveAmbientSlotCount),
        INDEX_NONE);

    const FSoundAttenuationSettings Settings =
        FRedFactionGlobalSoundRuntime::BuildRetailPositionedAttenuation(
            MinimumDistance,
            Volume,
            Rolloff);
    TestTrue(
        TEXT("Unreal RF sound attenuation uses a spatial custom curve"),
        Settings.bAttenuate &&
        Settings.bSpatialize &&
        Settings.DistanceAlgorithm == EAttenuationDistanceModel::Custom);
    TestTrue(
        TEXT("Unreal RF sound attenuation preserves the authored minimum radius"),
        FMath::IsNearlyEqual(
            Settings.AttenuationShapeExtents.X,
            MinimumDistance * RfUnitsToUnrealCentimeters));
    TestTrue(
        TEXT("Unreal RF sound attenuation ends at the decoded hard maximum"),
        FMath::IsNearlyEqual(
            Settings.GetMaxDimension(),
            ExpectedMaximumDistance * RfUnitsToUnrealCentimeters));
    TestTrue(
        TEXT("Unreal RF curve follows the decoded mid-distance gain"),
        FMath::IsNearlyEqual(
            Settings.Evaluate(
                FTransform::Identity,
                FVector(20.0f * RfUnitsToUnrealCentimeters, 0.0f, 0.0f)),
            0.5f,
            0.01f));
    return TestEqual(
        TEXT("Unreal RF custom curve is silent at the hard maximum"),
        Settings.Evaluate(
            FTransform::Identity,
            FVector(
                ExpectedMaximumDistance * RfUnitsToUnrealCentimeters,
                0.0f,
                0.0f)),
        0.0f);
}
#endif
