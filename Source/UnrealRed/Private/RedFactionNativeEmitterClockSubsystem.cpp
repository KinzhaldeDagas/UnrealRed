#include "RedFactionNativeEmitterClockSubsystem.h"
#include "RedFactionNativeGameClock.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace RedFactionNativeEmitterClockPrivate
{
    uint64 NextDomain = 1;
    bool bDomainExhausted = false;

    uint64 AllocateDomain()
    {
        if (bDomainExhausted || !NextDomain) return 0;
        const uint64 Result = NextDomain;
        if (NextDomain == MAX_uint64) bDomainExhausted = true;
        else ++NextDomain;
        return Result;
    }

    void AdvanceRevision(uint64& Revision)
    {
        if (++Revision == 0) ++Revision;
    }

    struct FResolvedOwner
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<UGameInstance> Instance;
        TWeakObjectPtr<URedFactionNativeEmitterClockSubsystem> Subsystem;
    };

    bool Resolve(const UObject* Context, FResolvedOwner& Out)
    {
        if (!IsInGameThread() || !IsValid(Context)) return false;
        UWorld* World = Context->GetWorld();
        UGameInstance* Instance = IsValid(World) && !World->bIsTearingDown
            ? World->GetGameInstance() : nullptr;
        auto* Subsystem = IsValid(Instance)
            ? Instance->GetSubsystem<URedFactionNativeEmitterClockSubsystem>() : nullptr;
        const UWorld* PrimaryWorld = IsValid(Instance) ? Instance->GetWorld() : nullptr;
        const UWorld* FinalContextWorld = IsValid(Context) ? Context->GetWorld() : nullptr;
        const UGameInstance* FinalInstance = IsValid(World) ? World->GetGameInstance() : nullptr;
        if (!IsValid(Context) || !IsValid(World) || World->bIsTearingDown ||
            !IsValid(Instance) || !IsValid(Subsystem) || PrimaryWorld != World ||
            FinalContextWorld != World || FinalInstance != Instance ||
            Subsystem->GetGameInstance() != Instance) return false;
        Out.World = World;
        Out.Instance = Instance;
        Out.Subsystem = Subsystem;
        return true;
    }
}

struct URedFactionNativeEmitterClockSubsystem::FImpl
{
    FRedFactionNativeGameClockState Clock;
    TWeakObjectPtr<UGameInstance> Instance;
    TWeakObjectPtr<UWorld> InFlightWorld;
    uint64 Domain = 0;
    uint64 LastHostFrame = 0;
    uint64 InFlightHostFrame = 0;
    float EffectiveDeltaSeconds = 0.0f;
    bool bAlive = true;
    bool bContinuityKnown = true;
    bool bHasHostFrame = false;
    bool bEffectiveDeltaKnown = false;
    bool bAdvancing = false;
};

URedFactionNativeEmitterClockSubsystem::URedFactionNativeEmitterClockSubsystem() = default;
URedFactionNativeEmitterClockSubsystem::URedFactionNativeEmitterClockSubsystem(FVTableHelper& Helper)
    : Super(Helper) {}
URedFactionNativeEmitterClockSubsystem::~URedFactionNativeEmitterClockSubsystem() = default;

void URedFactionNativeEmitterClockSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    RedFactionNativeEmitterClockPrivate::AdvanceRevision(LifetimeSerial);
    const uint64 ExpectedLifetime = LifetimeSerial;
    const auto Retired = MoveTemp(Impl);
    if (Retired) Retired->bAlive = false;
    Super::Initialize(Collection);
    UGameInstance* Instance = GetGameInstance();
    if (LifetimeSerial != ExpectedLifetime || Impl || !IsInGameThread() || !IsValid(Instance)) return;
    auto Created = MakeShared<FImpl>();
    Created->Instance = Instance;
    Created->Domain = RedFactionNativeEmitterClockPrivate::AllocateDomain();
    if (!Created->Domain) return;
    Impl = MoveTemp(Created);
}

void URedFactionNativeEmitterClockSubsystem::Deinitialize()
{
    RedFactionNativeEmitterClockPrivate::AdvanceRevision(LifetimeSerial);
    const auto Retired = MoveTemp(Impl);
    if (Retired) Retired->bAlive = false;
    Super::Deinitialize();
}

bool URedFactionNativeEmitterClockSubsystem::AdvanceHostFrame(UWorld* World,
    const uint64 HostFrame, const float EffectiveDeltaSeconds,
    const int32 GamePauseDepth, const int32 FramePauseDepth, FString& OutError,
    const TFunction<bool(int32&, int32&)>& CapturePauseInputs)
{
    const auto Held = Impl;
    const uint64 ExpectedLifetime = LifetimeSerial;
    if (!IsInGameThread() || !Held || !Held->bAlive || !Held->Domain ||
        !IsValid(World) || World->bIsTearingDown)
    { OutError = TEXT("The native emitter clock producer is unavailable."); return false; }
    const UGameInstance* WorldInstance = World->GetGameInstance();
    if (Impl.Get() != Held.Get() || LifetimeSerial != ExpectedLifetime || !Held->bAlive ||
        WorldInstance != Held->Instance.Get())
    { OutError = TEXT("A foreign World cannot advance this native emitter clock."); return false; }
    if (Held->bAdvancing)
    {
        if (World == Held->InFlightWorld.Get() && HostFrame > Held->InFlightHostFrame)
        {
            Held->bContinuityKnown = false;
            RedFactionNativeEmitterClockPrivate::AdvanceRevision(Held->Clock.Revision);
        }
        OutError = TEXT("A native emitter clock producer is already in flight.");
        return false;
    }
    TGuardValue<bool> AdvancingGuard(Held->bAdvancing, true);
    Held->InFlightWorld = World;
    Held->InFlightHostFrame = HostFrame;
    const uint64 ExpectedRevision = Held->Clock.Revision;
    const uint64 ExpectedDomain = Held->Domain;
    UGameInstance* Instance = GetGameInstance();
    if (Instance != WorldInstance)
    { OutError = TEXT("The native emitter clock GameInstance was replaced."); return false; }
    const UWorld* PrimaryWorld = IsValid(Instance) ? Instance->GetWorld() : nullptr;
    const UGameInstance* FinalWorldInstance = IsValid(World) ? World->GetGameInstance() : nullptr;
    if (Impl.Get() != Held.Get() || LifetimeSerial != ExpectedLifetime || !Held->bAlive ||
        Held->Clock.Revision != ExpectedRevision || Held->Domain != ExpectedDomain || !Held->bContinuityKnown ||
        !IsValid(World) || World->bIsTearingDown || !IsValid(Instance) ||
        Held->Instance.Get() != Instance || WorldInstance != Instance ||
        FinalWorldInstance != Instance || PrimaryWorld != World)
    { OutError = TEXT("The native emitter clock producer lifetime or continuity changed."); return false; }
    if (Held->bHasHostFrame && HostFrame <= Held->LastHostFrame)
    {
        if (HostFrame == Held->LastHostFrame) { OutError.Reset(); return true; }
        OutError = TEXT("A stale host frame cannot advance the native emitter clock.");
        return false;
    }
    int32 CurrentGamePauseDepth = GamePauseDepth;
    int32 CurrentFramePauseDepth = FramePauseDepth;
    if (CapturePauseInputs)
    {
        // Read the current host pause binding after the callback-capable
        // World/GameInstance admission queries, as native 55EE80 does at step.
        const bool bInputsReady = CapturePauseInputs(CurrentGamePauseDepth, CurrentFramePauseDepth);
        if (Impl.Get() != Held.Get() || LifetimeSerial != ExpectedLifetime || !Held->bAlive ||
            Held->Clock.Revision != ExpectedRevision || Held->Domain != ExpectedDomain || !Held->bContinuityKnown ||
            !IsValid(World) || World->bIsTearingDown || !IsValid(Instance) ||
            Held->Instance.Get() != Instance ||
            !Held->bAdvancing || Held->InFlightWorld.Get() != World ||
            Held->InFlightHostFrame != HostFrame)
        { OutError = TEXT("The native emitter clock pause sampler was superseded."); return false; }
        if (!bInputsReady)
        {
            Held->bContinuityKnown = false;
            RedFactionNativeEmitterClockPrivate::AdvanceRevision(Held->Clock.Revision);
            OutError = TEXT("The admitted native emitter clock pause inputs are unavailable.");
            return false;
        }
    }
    auto Candidate = Held->Clock;
    if (!FRedFactionNativeGameClock::TryAdvanceEffectiveDelta(Candidate,
        EffectiveDeltaSeconds, CurrentGamePauseDepth, CurrentFramePauseDepth))
    {
        // Skipping an unknown increment loses the process clock's continuity.
        // Later valid frames cannot silently revive the old raw counter.
        Held->bContinuityKnown = false;
        RedFactionNativeEmitterClockPrivate::AdvanceRevision(Held->Clock.Revision);
        OutError = TEXT("The native emitter clock increment is outside the supported signed-millisecond domain.");
        return false;
    }
    Held->Clock = Candidate;
    Held->LastHostFrame = HostFrame;
    Held->bHasHostFrame = true;
    if (CurrentFramePauseDepth == 0)
    {
        Held->EffectiveDeltaSeconds = EffectiveDeltaSeconds;
        Held->bEffectiveDeltaKnown = true;
    }
    if (!FRedFactionNativeGameClock::IsValidRawNow(Candidate.GameMilliseconds) ||
        !FRedFactionNativeGameClock::IsValidRawNow(Candidate.UnpausedMilliseconds))
    {
        Held->bContinuityKnown = false;
        OutError = TEXT("The native emitter clock advanced outside the supported raw-time domain.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool URedFactionNativeEmitterClockSubsystem::TryCaptureForWorld(const UWorld* World,
    FRedFactionNativeEmitterClockSample& OutSample, FString& OutError) const
{
    const auto Held = Impl;
    const uint64 ExpectedLifetime = LifetimeSerial;
    if (!IsInGameThread() || !Held || !Held->bAlive || Held->bAdvancing || !Held->bContinuityKnown ||
        !Held->Domain || !IsValid(World) || World->bIsTearingDown)
    { OutError = TEXT("The native emitter clock is unavailable."); return false; }
    const uint64 ExpectedRevision = Held->Clock.Revision;
    FRedFactionNativeEmitterClockSample Candidate;
    Candidate.Domain = Held->Domain;
    Candidate.Revision = ExpectedRevision;
    Candidate.GameMilliseconds = Held->Clock.GameMilliseconds;
    Candidate.EffectiveDeltaSeconds = Held->EffectiveDeltaSeconds;
    Candidate.bEffectiveDeltaKnown = Held->bEffectiveDeltaKnown;
    UGameInstance* Instance = GetGameInstance();
    const UGameInstance* WorldInstance = IsValid(World) ? World->GetGameInstance() : nullptr;
    if (!IsValid(Instance) || Instance != Held->Instance.Get() || WorldInstance != Instance)
    { OutError = TEXT("The native emitter clock query has a foreign World."); return false; }
    const UWorld* PrimaryWorld = Instance->GetWorld();
    if (Impl.Get() != Held.Get() || LifetimeSerial != ExpectedLifetime || !Held->bAlive ||
        Held->bAdvancing || !Held->bContinuityKnown || Held->Domain != Candidate.Domain ||
        Held->Clock.Revision != ExpectedRevision || Held->Instance.Get() != Instance ||
        !IsValid(Instance) || !IsValid(World) || World->bIsTearingDown ||
        PrimaryWorld != World || WorldInstance != Instance ||
        !FRedFactionNativeGameClock::IsValidRawNow(Candidate.GameMilliseconds))
    { OutError = TEXT("The native emitter clock query was superseded."); return false; }
    OutSample = Candidate;
    OutError.Reset();
    return true;
}

bool URedFactionNativeEmitterClockSubsystem::IsDomainCurrentForWorld(
    const UWorld* World, const uint64 Domain) const
{
    FRedFactionNativeEmitterClockSample Sample;
    FString Error;
    return Domain != 0 && TryCaptureForWorld(World, Sample, Error) && Sample.Domain == Domain;
}

bool TryCaptureRedFactionNativeEmitterClock(const UObject* Context,
    FRedFactionNativeEmitterClockSample& OutSample, FString& OutError)
{
    using namespace RedFactionNativeEmitterClockPrivate;
    FResolvedOwner Resolved;
    if (!Resolve(Context, Resolved))
    { OutError = TEXT("The native emitter clock has no current primary World/GameInstance."); return false; }
    auto* Subsystem = Resolved.Subsystem.Get();
    const auto Held = Subsystem->Impl;
    const uint64 ExpectedLifetime = Subsystem->LifetimeSerial;
    if (!Held || !Held->bAlive || Held->bAdvancing || !Held->bContinuityKnown || !Held->Domain)
    { OutError = TEXT("The native emitter clock continuity is unavailable."); return false; }
    FRedFactionNativeEmitterClockSample Candidate;
    Candidate.Domain = Held->Domain;
    Candidate.Revision = Held->Clock.Revision;
    Candidate.GameMilliseconds = Held->Clock.GameMilliseconds;
    Candidate.EffectiveDeltaSeconds = Held->EffectiveDeltaSeconds;
    Candidate.bEffectiveDeltaKnown = Held->bEffectiveDeltaKnown;
    const UWorld* PrimaryWorld = Resolved.Instance.IsValid() ? Resolved.Instance->GetWorld() : nullptr;
    const UWorld* FinalContextWorld = IsValid(Context) ? Context->GetWorld() : nullptr;
    const UGameInstance* FinalInstance = Resolved.World.IsValid() ? Resolved.World->GetGameInstance() : nullptr;
    if (!IsValid(Context) || !Resolved.World.IsValid() || Resolved.World->bIsTearingDown ||
        !Resolved.Instance.IsValid() || !Resolved.Subsystem.IsValid() ||
        PrimaryWorld != Resolved.World.Get() || FinalContextWorld != Resolved.World.Get() ||
        FinalInstance != Resolved.Instance.Get() || Subsystem->Impl.Get() != Held.Get() ||
        Subsystem->LifetimeSerial != ExpectedLifetime || !Held->bAlive || Held->bAdvancing || !Held->bContinuityKnown ||
        Held->Instance.Get() != Resolved.Instance.Get() || Held->Domain != Candidate.Domain ||
        Held->Clock.Revision != Candidate.Revision ||
        !FRedFactionNativeGameClock::IsValidRawNow(Candidate.GameMilliseconds))
    { OutError = TEXT("The native emitter clock query was superseded."); return false; }
    OutSample = Candidate;
    OutError.Reset();
    return true;
}

bool IsRedFactionNativeEmitterClockDomainCurrent(const UObject* Context, const uint64 Domain)
{
    using namespace RedFactionNativeEmitterClockPrivate;
    FResolvedOwner Resolved;
    if (!Domain || !Resolve(Context, Resolved)) return false;
    auto* Subsystem = Resolved.Subsystem.Get();
    const auto Held = Subsystem->Impl;
    const uint64 ExpectedLifetime = Subsystem->LifetimeSerial;
    if (!Held || !Held->bAlive || Held->bAdvancing || !Held->bContinuityKnown || Held->Domain != Domain) return false;
    const UWorld* PrimaryWorld = Resolved.Instance.IsValid() ? Resolved.Instance->GetWorld() : nullptr;
    const UWorld* FinalContextWorld = IsValid(Context) ? Context->GetWorld() : nullptr;
    const UGameInstance* FinalInstance = Resolved.World.IsValid() ? Resolved.World->GetGameInstance() : nullptr;
    return IsValid(Context) && Resolved.World.IsValid() && !Resolved.World->bIsTearingDown &&
        Resolved.Instance.IsValid() && Resolved.Subsystem.IsValid() &&
        PrimaryWorld == Resolved.World.Get() && FinalContextWorld == Resolved.World.Get() &&
        FinalInstance == Resolved.Instance.Get() && Subsystem->Impl.Get() == Held.Get() &&
        Subsystem->LifetimeSerial == ExpectedLifetime && Held->bAlive && !Held->bAdvancing && Held->bContinuityKnown &&
        Held->Instance.Get() == Resolved.Instance.Get() && Held->Domain == Domain &&
        FRedFactionNativeGameClock::IsValidRawNow(Held->Clock.GameMilliseconds);
}
