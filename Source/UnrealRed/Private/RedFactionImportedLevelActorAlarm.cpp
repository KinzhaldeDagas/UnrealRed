#include "RedFactionImportedLevelActor.h"
#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "RedFactionNativeMissionImportLease.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionOriginalAIAlarm.h"
#include "RedFactionInstallSubsystem.h"

namespace RedFactionImportedAlarmPrivate
{
    URedFactionNativeMissionGlobalsSubsystem* Find(const ARedFactionImportedLevelActor* Level)
    {
        auto* Instance = Level ? Level->GetGameInstance() : nullptr;
        return Instance ? Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr;
    }
}
bool ARedFactionImportedLevelActor::BeginNativeMissionImport(FString& OutError)
{
    auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    if (!Globals) { OutError = TEXT("The native mission globals GameInstance owner is unavailable."); return false; }
    const auto Prior = NativeMissionImportLease;
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const auto Pending = MakeShared<FRedFactionNativeMissionImportLease>();
    if (!Globals->BeginNormalLevelImport(this, Publication, *Pending, OutError)) return false;
    if (NativeMissionImportLease.Get() != Prior.Get() || GetImportedRuntimeGeometryPublicationEpoch() != Publication)
    { OutError = TEXT("The native mission import source was superseded before lease assignment."); return false; }
    NativeMissionImportLease = Pending;
    return true;
}
bool ARedFactionImportedLevelActor::PublishNativeMissionImport(int64 Generation, FString& OutError)
{
    auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    const auto Captured = NativeMissionImportLease;
    if (!Globals || !Captured)
    { OutError = TEXT("The imported content has no pre-IO native mission source lease."); return false; }
    if (!Globals->PublishNormalLevelImport(this, *Captured, Generation, OutError)) return false;
    if (NativeMissionImportLease.Get() != Captured.Get())
    { OutError = TEXT("The native mission source lease changed during publication."); return false; }
    return true;
}
void ARedFactionImportedLevelActor::RetireNativeMissionImport()
{
    NativeMissionImportLease.Reset();
    if (auto* Globals = RedFactionImportedAlarmPrivate::Find(this)) Globals->RetireLevel(this);
}
bool ARedFactionImportedLevelActor::TryReadNativeAlarm(bool& OutActive) const
{
    OutActive = false;
    const auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    return Globals && Globals->TryReadNativeAlarm(this, OutActive);
}
bool ARedFactionImportedLevelActor::TryReadNativeUndercover(bool& OutUndercover) const
{
    OutUndercover = false;
    const auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    return Globals && Globals->TryReadNativeUndercover(this, OutUndercover);
}
void ARedFactionImportedLevelActor::TickNativeMissionGlobals()
{
    if (auto* Globals = RedFactionImportedAlarmPrivate::Find(this))
    {
        FString Error;
        Globals->TickNativeAlarm(this, Error);
    }
}


bool ARedFactionImportedLevelActor::TryReadNativeAISeconds(float& OutSeconds) const
{
    OutSeconds = 0.0f;
    const auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    return Globals && Globals->TryReadNativeAISeconds(this, OutSeconds);
}

bool ARedFactionImportedLevelActor::TryReadNativeAISecondsTruncated(int32& OutSeconds) const
{
    OutSeconds = 0;
    const auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    return Globals && Globals->TryReadNativeAISecondsTruncated(this, OutSeconds);
}

bool ARedFactionImportedLevelActor::IsNativeMissionImportSourceCurrent() const
{
    const auto Captured = NativeMissionImportLease;
    const TWeakObjectPtr<UWorld> World = GetWorld();
    const TWeakObjectPtr<UGameInstance> Instance = GetGameInstance();
    auto* Install = Instance.IsValid() ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const auto LocalCurrent = [&]()
    {
        return Captured && NativeMissionImportLease.Get() == Captured.Get() &&
            World.IsValid() && !World->bIsTearingDown && GetWorld() == World.Get() &&
            Instance.IsValid() && GetGameInstance() == Instance.Get() && World->GetGameInstance() == Instance.Get() &&
            Install && Instance->GetSubsystem<URedFactionInstallSubsystem>() == Install &&
            !IsActorBeingDestroyed();
    };
    if (!LocalCurrent() || !Captured->SourceIdentity.IsValid()) return false;
    const FRedFactionVirtualFileSourceIdentity Current{Install->GetResolvedInstallRoot(),
        Install->GetVirtualFileSourceGeneration(), reinterpret_cast<UPTRINT>(Install)};
    return LocalCurrent() && Captured->SourceIdentity.Matches(Current) && LocalCurrent();
}

bool ARedFactionImportedLevelActor::CaptureNativeAIImportedBirthLease(
    TSharedPtr<const FRedFactionNativeMissionImportLease>& OutLease, FString& OutError) const
{
    const auto Captured = NativeMissionImportLease;
    const auto* World = GetWorld();
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    const auto Current = [&]()
    {
        return Captured && Captured->ConstructorClock && NativeMissionImportLease.Get() == Captured.Get() &&
            IsValid(World) && !World->bIsTearingDown && GetWorld() == World && !IsActorBeingDestroyed() &&
            HasAuthority() && GetNetMode() != NM_Client && IsImportedRuntimeGeometryPublished() &&
            Generation > 0 && GetImportedLevelGeneration() == Generation &&
            GetImportedRuntimeGeometryPublicationEpoch() == Publication && Captured->PublicationEpoch == Publication;
    };
    if (!Current() || !Globals || !Globals->IsNativeMissionImportLeaseCurrent(this, *Captured) || !Current())
    { OutError = TEXT("The authored AI birth has no current published native import source lease."); return false; }
    OutLease = Captured;
    OutError.Reset(); return true;
}

bool ARedFactionImportedLevelActor::TryReadImportedAIConstructorSecondsTruncated(
    const TSharedPtr<const FRedFactionNativeMissionImportLease>& ExpectedLease, int32& OutSeconds, FString& OutError) const
{
    const auto Current = [&]()
    {
        return ExpectedLease && NativeMissionImportLease.Get() == ExpectedLease.Get() &&
            !IsActorBeingDestroyed() && HasAuthority() && GetNetMode() != NM_Client;
    };
    const auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    if (!Current() || !Globals || !Globals->TryReadImportedAIConstructorSecondsTruncated(this,
        *ExpectedLease, OutSeconds, OutError) || !Current())
    {
        if (OutError.IsEmpty()) OutError = TEXT("The authored AI constructor import lease changed before its timestamp could be read.");
        return false;
    }
    return true;
}

//FDA40/FDB00 perform local effects.4FB290/4FB3C0 separately forward type46
//through the generic base-event graph in BOTH directions.
bool ARedFactionImportedLevelActor::ApplyImportedMissionAlarm(
    const FRedFactionLevelEvent& Event, const bool bEnable, FString& OutEffectsDiagnostic)
{
    OutEffectsDiagnostic.Reset();
    const TWeakObjectPtr<UWorld> World = GetWorld();
    const TWeakObjectPtr<UGameInstance> Instance = GetGameInstance();
    const auto ImportLease = NativeMissionImportLease;
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const auto Current = [&]()
    {
        return HasAuthority() && GetNetMode() != NM_Client && !IsActorBeingDestroyed() && World.IsValid() && !World->bIsTearingDown &&
            GetWorld() == World.Get() && Instance.IsValid() && GetGameInstance() == Instance.Get() &&
            NativeMissionImportLease.Get() == ImportLease.Get() && ImportLease &&
            IsNativeMissionImportSourceCurrent() && NativeMissionImportLease.Get() == ImportLease.Get() &&
            IsImportedRuntimeGeometryPublished() && GetImportedLevelGeneration() == Generation &&
            GetImportedRuntimeGeometryPublicationEpoch() == Publication;
    };
    const auto Incomplete = [&](const FString& Error)
    {
        if (!OutEffectsDiagnostic.IsEmpty()) OutEffectsDiagnostic += TEXT("; ");
        OutEffectsDiagnostic += Error;
    };
    if (!Current()) return false;
    if (bEnable)
    {
        for (const int64 Uid : Event.TargetUids)
        {
            if (!Current()) return false;
            if (auto* Character = ResolveRuntimeCharacterForImportedEntity(Uid))
            {
                const auto Result = Character->ApplyDecodedOriginalAIAlarmActivation();
                if (!Current() || !Result.IsCurrent()) return false;
                if (!Result.AreEffectsComplete())
                    Incomplete(FString::Printf(TEXT("target_uid=%lld: %s"), Uid, *Result.Diagnostic));
            }
        }
    }
    if (!Current()) return false;
    auto* Globals = RedFactionImportedAlarmPrivate::Find(this);
    FString Error;
    const bool bComplete = Globals && (bEnable ? Globals->EnableNativeAlarm(this, Error) : Globals->DisableNativeAlarm(this, Error));
    if (!Current()) return false;
    if (!bComplete) Incomplete(Error.IsEmpty() ? TEXT("Native Alarm shared globals owner is unavailable.") : Error);
    return true; // handled/current; OutEffectsDiagnostic separately reports incomplete effects.
}

bool ARedFactionImportedLevelActor::TryReadNativeAIDifficulty(int32& OutDifficulty) const
{
    auto* Instance = GetGameInstance();
    const auto* Globals = Instance ? Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr;
    return Globals && Globals->TryReadNativeAIDifficulty(this, OutDifficulty);
}
bool ARedFactionImportedLevelActor::TryReadNativeAIAcquisitionCadence(int32& OutMilliseconds) const
{
    auto* Instance = GetGameInstance();
    const auto* Globals = Instance ? Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr;
    return Globals && Globals->TryReadNativeAIAcquisitionCadence(this, OutMilliseconds);
}
bool ARedFactionImportedLevelActor::TryReadNativeAIIgnorePlayerByte(uint8& OutByte) const
{
    auto* Instance = GetGameInstance();
    const auto* Globals = Instance ? Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr;
    return Globals && Globals->TryReadNativeAIIgnorePlayerByte(this, OutByte);
}
