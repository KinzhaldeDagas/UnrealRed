#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundAttenuation.h"

class UAudioComponent;
class USoundWaveProcedural;
struct FRedFactionVirtualFileSourceIdentity;
struct FRedFactionEntitySpeechResourceSnapshot;

struct FRedFactionGlobalSoundDefinition
{
    FString FileName;
    float MinimumDistance = 0.0f;
    float Volume = 1.0f;
    float Rolloff = 1.0f;
};

class UNREALRED_API FRedFactionGlobalSoundRuntime
{
public:
    static constexpr int32 RetailAmbientVoiceSlotCount = 25;
    static constexpr float RetailAmbientAdmissionGain = 0.1f;

    static bool ParseDefinitions(
        const FString& Text,
        TArray<FRedFactionGlobalSoundDefinition>& OutDefinitions,
        FString& OutError);

    static bool LoadDefinitions(
        UObject* WorldContextObject,
        TArray<FRedFactionGlobalSoundDefinition>& OutDefinitions,
        FString& OutError);

    static bool ParseLoopingMetadata(const FString& Text, TMap<FString,bool>& OutSounds, FString& OutError);
    static bool ResolveLoopingMetadata(UObject* WorldContextObject, const FString& FileName, bool& bOutLooping, FString& OutError);

    static bool DecodeWaveToPcm16(
        const TArray<uint8>& WaveBytes,
        TArray<uint8>& OutPcm16,
        int32& OutChannelCount,
        int32& OutSampleRate,
        FString& OutError);

    static bool CreateStreamedSoundWave(
        UObject* WorldContextObject,
        const FString& FileName,
        USoundWaveProcedural*& OutSoundWave,
        FString& OutError,
        bool bLooping = false,
        UObject* SoundOuter = nullptr);

    static bool CreateFinitePcm16SoundWave(
        UObject* SoundOuter,
        const TArray<uint8>& Pcm16,
        int32 ChannelCount,
        int32 SampleRate,
        USoundWaveProcedural*& OutSoundWave,
        FString& OutError);

    static float ComputeRetailMaximumAudibleDistance(
        float MinimumDistance,
        float Volume,
        float Rolloff = 1.0f);

    static float ComputeRetailPositionedGain(
        float MinimumDistance,
        float Volume,
        float Rolloff,
        float ListenerDistance,
        float SourceGain = 1.0f);

    static bool ShouldAdmitRetailAmbientVoice(
        float MinimumDistance,
        float Volume,
        float Rolloff,
        float ListenerDistance,
        float SourceGain);

    static int32 TryReserveRetailAmbientFrontendSlot(
        float& InOutDelayRemainingSeconds,
        float DeltaSeconds,
        bool& bInOutAdmissionPending,
        int32& InOutActiveSlotCount);

    static FSoundAttenuationSettings BuildRetailPositionedAttenuation(
        float MinimumDistance,
        float Volume,
        float Rolloff = 1.0f);

    static void ConfigureRetailPositionedAudioComponent(
        UAudioComponent* AudioComponent,
        float MinimumDistance,
        float Volume,
        float Rolloff = 1.0f);

    // RF 0x568050: heard at the same loudness wherever the listener stands.
    static bool Play2DEvent(UObject* WorldContextObject, int32 EventIndex, FString& OutError);

    // Unattenuated and looping until the caller stops it. Null without an audio device.
    static UAudioComponent* Start2DLoop(UObject* WorldContextObject, int32 EventIndex, float VolumeMultiplier, FString& OutError);

    static bool PlayPositionedEvent(
        UObject* WorldContextObject,
        int32 EventIndex,
        const FVector& WorldLocation,
        FString& OutError);

    // Submission of a positional presentation from the exact retained source.
    // Failure does not reverse an already accepted native gameplay receipt.
    static bool PlayPositionedEventFromSource(
        UObject* WorldContextObject,
        int32 EventIndex,
        const FVector& WorldLocation,
        const FRedFactionVirtualFileSourceIdentity& ExpectedSource,
        FString& OutError);

    // LogicalEvent is a token in the held registered payload, not a raw RF ID.
    static bool PlayPositionedRegisteredEventFromSource(
        UObject* WorldContextObject,
        const FRedFactionEntitySpeechResourceSnapshot& Registered,
        int32 LogicalEvent,
        const FVector& WorldLocation,
        FString& OutError,
        TFunctionRef<bool()> IsReceiptCurrent);
};
