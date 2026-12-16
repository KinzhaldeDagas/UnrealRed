#pragma once

#include "CoreMinimal.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionNativeEmitterPool.h"

// Stable logical-body identities are supplied by the world adapter. Zero is
// anonymous/unresolved; an actor reused for respawn receives a new identity.
using FRedFactionBurnBodyId = uint64;

// The world adapter owns this immutable source/body lease. It is deliberately
// opaque here; a host availability continuation is not an RF async operation.
struct FRedFactionBurnInitializationContext;

enum class ERedFactionBurnInitializationPhase : uint8
{
    Context, Subject, Bones, Definitions, Presentation, Emitters, Voice,
    Duration, Notify, Commit, Complete
};

struct FRedFactionBurnEmitterInitializationResult
{
    ERedFactionEmitterInitializationStatus Status = ERedFactionEmitterInitializationStatus::Unavailable;
    bool bCreateAttemptCompleted = false;
    // False with a completed attempt is a known native NULL factory result.
    // The shared factory reports NULL before initialization; pending is separate.
    bool bEmitterPresent = false;
    FString Diagnostic;
};

struct FRedFactionBurnSubject
{
    bool bIsEntity = true;
    bool bAlive = true;
    bool bInactive = false;
    bool bHasModel = false;
    bool bNanoShieldActive = false;
    bool bIgnoreFire = false;
    bool bPlayerFlag = false;
    bool bPlayerRecord = false;
    bool bUseVehicle = false;
    bool bAttachedVehicle = false;
    int32 ClassModelKind = 1;
    int32 Friendliness = 1;
    FString ClassName;
    float ClassMaximumLife = 0.0f;
    float ClassMaximumArmor = 0.0f;
    float CurrentLife = 0.0f;
    float CurrentArmor = 0.0f;
    FVector CommonPosition = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
    FTransform ModelToWorld = FTransform::Identity;
};

struct FRedFactionBurnRecord
{
    FRedFactionBurnBodyId Owner = 0;
    FRedFactionBurnBodyId IgnitionSource = 0;
    // Native control state is owned only by the shared pool. Definitions are
    // immutable constructor inputs after the Definitions frontier is admitted.
    FRedFactionNativeEmitterRef EmitterRefs[4];
    FRedFactionWeaponParticleEmitterDefinition EmitterDefinitions[4];
    int32 Bones[4] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};
    int32 VoiceHandle = INDEX_NONE;
    float VoiceGain = 1.0f;
    float FadeAge = 0.0f;
    uint8 SmokeStartAlpha = 0;
    uint64 Serial = 0;
    bool bReserved = false;
    bool bActive = false;
    bool bFading = false;
    bool bFlamesDisabled = false;
    uint8 EmitterMask = 0;
    uint8 CompletedCreateMask = 0;
    uint8 CreateFrontier = 0;
    ERedFactionBurnInitializationPhase InitializationPhase = ERedFactionBurnInitializationPhase::Context;
    TSharedPtr<const FRedFactionBurnInitializationContext> InitializationContext;
    FRedFactionBurnSubject InitializationSubject;
    float InitializationDurationSeconds = 0.0f;
    bool bInitializationSubjectCaptured = false;
    bool bInitializationInProgress = false;
    bool bAutomaticIgnition = false;
    bool bInitializationRunPanic = false;
    FString InitializationDiagnostic;
    int32 Next = INDEX_NONE;
    int32 Previous = INDEX_NONE;
};

// Engine/resource operations are explicit seams. The native pool owns mutable
// controls; this authority record retains logical references without a renderer.
class IRedFactionBurnBackend
{
public:
    virtual ~IRedFactionBurnBackend() = default;
    virtual bool Resolve(FRedFactionBurnBodyId, FRedFactionBurnSubject&) = 0;
    virtual bool FindPrimaryBone(FRedFactionBurnBodyId, const TCHAR*, int32&) = 0;
    virtual bool GetBoneModelPosition(FRedFactionBurnBodyId, int32, FVector&) = 0;
    virtual void EnumerateEntities(TArray<FRedFactionBurnBodyId>&) = 0;
    virtual float RandomRange(float, float) = 0;
    virtual int32 RandomThree() = 0;
    virtual bool LoadDefinitions(FRedFactionWeaponParticleEmitterDefinition&,
        FRedFactionWeaponParticleEmitterDefinition&, FString&) = 0;
    virtual ERedFactionEmitterInitializationStatus CaptureInitializationContext(
        FRedFactionBurnBodyId, TSharedPtr<const FRedFactionBurnInitializationContext>&,
        FString&) = 0;
    virtual ERedFactionEmitterInitializationStatus CheckInitializationContext(
        const FRedFactionBurnRecord&, FString&) = 0;
    virtual void BeginPresentation(int32, FRedFactionBurnRecord&,
        const FRedFactionBurnSubject&) = 0;
    virtual FRedFactionBurnEmitterInitializationResult InitializeEmitter(int32, int32, FRedFactionBurnRecord&,
        const FRedFactionBurnSubject&) = 0;
    virtual void ProcessEmitter(int32, int32, FRedFactionBurnRecord&,
        const FRedFactionBurnSubject&, const FVector&, float) = 0;
    // Pure local pool access. Neither call resolves a UObject or resource.
    virtual bool CaptureEmitterControl(const FRedFactionBurnRecord&, int32,
        FRedFactionWeaponParticleEmitterState&, uint64& OutRevision) const = 0;
    virtual bool CommitEmitterControl(const FRedFactionBurnRecord&, int32,
        uint64 ExpectedRevision, const FRedFactionWeaponParticleEmitterState&) = 0;
    // Destroy every old reserved/present ref using its retained pool identity.
    // Runtime revokes the record before this call, including during slot reuse.
    virtual void ReleaseEmitters(const FRedFactionBurnRecord& OldRecord) = 0;
    virtual void ReleasePresentation(int32, uint64, bool) = 0;
    virtual int32 BeginVoice(const FRedFactionBurnSubject&) = 0;
    virtual void UpdateVoice(int32, const FRedFactionBurnSubject&, float) = 0;
    virtual void StopVoice(int32) = 0;
    virtual void Damage(FRedFactionBurnBodyId, float,
        FRedFactionBurnBodyId, bool) = 0;
    virtual void SelectPostDamageDeathSlot(FRedFactionBurnBodyId, int32) = 0;
    virtual void Ignited(FRedFactionBurnBodyId, bool, float NativeDurationSeconds) = 0;
    virtual void SpreadArmorReaction(FRedFactionBurnBodyId,
        FRedFactionBurnBodyId, float NativeDurationSeconds) = 0;
};

class UNREALRED_API FRedFactionBurnRuntime
{
public:
    static constexpr int32 Capacity = 8;
    static constexpr int64 ClockPeriod = 1072800000;
    static constexpr int64 ClockHalfPeriod = 536400000;

    FRedFactionBurnRuntime();
    bool IgniteExplicit(FRedFactionBurnBodyId, FRedFactionBurnBodyId,
        IRedFactionBurnBackend&, FString&);
    bool OnFireDamage(FRedFactionBurnBodyId, FRedFactionBurnBodyId,
        bool bSpread, bool bForced, IRedFactionBurnBackend&, FString&);
    bool Transfer(FRedFactionBurnBodyId, FRedFactionBurnBodyId,
        IRedFactionBurnBackend&, FString* OutError = nullptr);
    void Remove(FRedFactionBurnBodyId, IRedFactionBurnBackend&, bool bReset = false);
    void Reset(IRedFactionBurnBackend&);
    // Accept the native raw millisecond value, including exact Period; do not
    // modulo-normalize the clock or the stored 32-bit pulse deadline.
    void Tick(float DeltaSeconds, int64 NowMilliseconds, IRedFactionBurnBackend&);
    // Find exposes completed native-shaped allocations only. Get additionally
    // exposes owned pending reservations for the backend's operation CAS.
    int32 Find(FRedFactionBurnBodyId) const;
    const FRedFactionBurnRecord* Get(int32) const;
    FRedFactionBurnBodyId GetIgnitionSource(FRedFactionBurnBodyId) const;
    int64 GetPulseDeadline() const { return PulseDeadline; }

private:
    FRedFactionBurnRecord Records[Capacity];
    int32 FreeHead = INDEX_NONE;
    int32 ActiveHead = INDEX_NONE;
    int32 PulseDeadline = -1;
    uint64 NextSerial = 1;
    bool bResetting = false;
    bool bTickInProgress = false;
    uint64 ResetEpoch = 0;
    void Unlink(int32&, int32);
    void Append(int32&, int32);
    void Release(int32, IRedFactionBurnBackend&, bool);
    bool BindBones(FRedFactionBurnBodyId, int32*, IRedFactionBurnBackend&,
        const TFunction<bool()>& IsCurrent = {});
    bool Allocate(FRedFactionBurnBodyId, FRedFactionBurnBodyId,
        bool bAutomatic, bool bRunPanic, const FRedFactionBurnSubject* OriginalSubject,
        IRedFactionBurnBackend&, FString&,
        const TSharedPtr<const FRedFactionBurnInitializationContext>& OriginalContext = {});
    int32 FindOwned(FRedFactionBurnBodyId) const;
    bool ContinueInitialization(int32, IRedFactionBurnBackend&, FString&);
    bool StillCurrent(int32, uint64) const;
    bool Fade(int32, bool, IRedFactionBurnBackend&);
};
