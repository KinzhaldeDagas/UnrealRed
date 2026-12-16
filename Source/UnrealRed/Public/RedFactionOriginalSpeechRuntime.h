#pragma once

#include "CoreMinimal.h"

enum class ERedFactionSpeechAccess : uint8 { Ready, Unavailable };
enum class ERedFactionSpeechOutcome : uint8 { Skipped, NativeCompleted, Unavailable, OwnerChanged };

struct FRedFactionSpeechEntityToken
{
    uint64 BodyLifetime = 0;
    uint64 BodySource = 0;
    bool IsValid() const { return BodyLifetime != 0 && BodySource != 0; }
    bool operator==(const FRedFactionSpeechEntityToken& Other) const
    { return BodyLifetime == Other.BodyLifetime && BodySource == Other.BodySource; }
};

struct FRedFactionSpeechCadenceToken
{
    FRedFactionSpeechEntityToken Entity;
    uint64 Directive = 0;
    int32 NativeMode = 0;
};

struct FRedFactionSpeechCadenceState
{
    FRedFactionSpeechEntityToken Entity;
    int32 Deadline = -1; // AI+4E4, explicitly Arm(now,0) once at AI birth.
    bool bInitialized = false;
    uint64 Revision = 0;
};

struct FRedFactionEntitySpeechState
{
    FRedFactionSpeechEntityToken Entity;
    // These are host handle tokens preserving native -1. They are not RF
    // backend handles or active body-action instance serials.
    int64 VoiceHandle = -1; // Entity+1400, retained after audio completion.
    int64 NativeBodyActionHandle = -1; // Entity+1404, selected slot re-read.
    float RemainingSeconds = 0.0f; // Entity+1408, binary32 stored countdown.
    int32 ActionDeadline = -1; // Entity+140C, constructor Reset(), not Arm(0).
    bool bInitialized = false;
    uint64 Revision = 0;
};

struct FRedFactionSpeechCadenceRequest
{
    FRedFactionSpeechCadenceToken Token;
    uint32 EntityFlags2 = 0;
    bool bHumanoid = false;
    bool bDead = false;
    int32 NativePersonaIndex = -1;
    bool bSelectedWeaponAvailable = false;
    int32 NativeSelectedWeaponIndex = -1; // AI+4 / Entity+2A4, shared439220 ID.
    bool bFleeMotionAvailable = false;
    FVector3f FleeMotionRF = FVector3f::ZeroVector; // Actual AI+500, not UE velocity.
};

struct FRedFactionSpeechReplacementRequest
{
    FRedFactionSpeechEntityToken Entity;
    bool bDead = false;
    bool bAdmitsBodyActions = false; // Native40D280 model pointer and modeltag2.
    bool bSplitScreen = false;
};

struct FRedFactionSpeechSoundSet
{
    // Only a proved missing persona/Foley set admits Ready with no sound.
    // A present set declaring zero variants remains a provider gap.
    bool bNativeMissing = false;
    int32 DeclaredVariantCount = 0;
    TArray<int32> NativeSoundLogicalEvents;
};

struct FRedFactionSpeechActionHandles
{
    int64 Long41 = -1;
    int64 Short42 = -1;
};

enum ERedFactionSpeechEffect : uint32
{
    RedFactionSpeechVoiceStopped = 1u << 0,
    RedFactionSpeechActionDeadlineWritten = 1u << 1,
    RedFactionSpeechCountdownWritten = 1u << 2,
    RedFactionSpeechVoiceStartAttempted = 1u << 3,
    RedFactionSpeechVoiceHandleWritten = 1u << 4,
    RedFactionSpeechCadenceDeadlineWritten = 1u << 5,
    RedFactionSpeechBodyActionRequested = 1u << 6,
    RedFactionSpeechBodyActionHandleWritten = 1u << 7,
    RedFactionSpeechVoicePoseUpdated = 1u << 8
};

struct FRedFactionSpeechResult
{
    ERedFactionSpeechOutcome Outcome = ERedFactionSpeechOutcome::Unavailable;
    uint32 CommittedEffects = 0;
    int32 NativeSoundLogicalEventID = -1;
    int32 RequestedAction = -1;
};

class UNREALRED_API IRedFactionOriginalSpeechBackend
{
public:
    virtual ~IRedFactionOriginalSpeechBackend() = default;
    // Current predicates are read-only: no IO, source synchronization or callbacks.
    // Entity lifetime/source admission must not depend on resource readiness.
    virtual ERedFactionSpeechAccess CaptureEntityToken(FRedFactionSpeechEntityToken&) = 0;
    virtual bool IsEntityCurrent(const FRedFactionSpeechEntityToken&) const = 0;
    virtual ERedFactionSpeechAccess ReadCadenceRequest(FRedFactionSpeechCadenceRequest&) = 0;
    virtual bool IsCadenceCurrent(const FRedFactionSpeechCadenceToken&) const = 0;
    virtual ERedFactionSpeechAccess ReadReplacementRequest(FRedFactionSpeechReplacementRequest&) = 0;
    virtual ERedFactionSpeechAccess ReadNowMilliseconds(int32&) = 0;
    virtual ERedFactionSpeechAccess ReadPersonaSoundSet(const FRedFactionSpeechCadenceRequest&,
        FRedFactionSpeechSoundSet&) = 0;
    virtual uint32 RawRandom() = 0;
    virtual ERedFactionSpeechAccess IsVoicePlaying(int64 ExpectedVoice, bool&) = 0;
    virtual ERedFactionSpeechAccess StopVoice(int64 ExpectedVoice) = 0;
    // Logical sound IDs index the immutable host source snapshot. -1 is the
    // native invalid event and completes with duration0; it is not a cache miss.
    virtual ERedFactionSpeechAccess QuerySoundDuration(int32 NativeSoundLogicalEventID, float&) = 0;
    // Read current Entity+7D4-equivalent pose here and start positional gain1.
    // Ready with OutVoice=-1 is a completed native play failure.
    virtual ERedFactionSpeechAccess StartPositionalVoice(int32 NativeSoundLogicalEventID, int64& OutVoice) = 0;
    virtual void DiscardUnpublishedVoice(int64 ExactVoice) = 0;
    virtual ERedFactionSpeechAccess ReadSpeechActionHandles(FRedFactionSpeechActionHandles&) = 0;
    virtual ERedFactionSpeechAccess QueryActionDuration(int64 NativeAnimationHandle, float&) = 0;
    // Native return is ignored. Ready includes a represented native denial;
    // Unavailable does not invent a new native gate for later known phases.
    virtual ERedFactionSpeechAccess RequestBodyAction(int32 NativeAction, float Mix,
        int32 NativeArg3, int32 NativeArg4) = 0;
    virtual ERedFactionSpeechAccess ReadSelectedActionHandle(int32 NativeAction, int64&) = 0;
    virtual ERedFactionSpeechAccess UpdateVoicePose(int64 ExpectedVoice) = 0;
};

class UNREALRED_API FRedFactionOriginalSpeechRuntime
{
public:
    static FRedFactionSpeechResult InitializeEntity(FRedFactionEntitySpeechState&,
        IRedFactionOriginalSpeechBackend&);
    static FRedFactionSpeechResult InitializeCadence(FRedFactionSpeechCadenceState&,
        const FRedFactionEntitySpeechState&, int32 NativeNow);
    static FRedFactionSpeechResult TickCadence(FRedFactionSpeechCadenceState&,
        FRedFactionEntitySpeechState&, IRedFactionOriginalSpeechBackend&);
    static FRedFactionSpeechResult ReplaceVoice(FRedFactionEntitySpeechState&, int32 NativeSoundLogicalEventID,
        bool bNativeArg3, IRedFactionOriginalSpeechBackend&);
    static FRedFactionSpeechResult StopVoice(FRedFactionEntitySpeechState&,
        IRedFactionOriginalSpeechBackend&);
    static FRedFactionSpeechResult TickBodyActions(FRedFactionEntitySpeechState&, float NativeDeltaSeconds,
        IRedFactionOriginalSpeechBackend&);
    static FRedFactionSpeechResult UpdateVoicePose(FRedFactionEntitySpeechState&,
        IRedFactionOriginalSpeechBackend&);
};
