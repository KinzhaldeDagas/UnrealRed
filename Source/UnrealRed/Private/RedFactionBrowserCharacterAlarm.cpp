#include "RedFactionBrowserCharacter.h"
#include "RedFactionOriginalAIAlarm.h"
#include "RedFactionImportedLevelActor.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionOriginalAIRoute.h"
#include "RedFactionOriginalFacing.h"
#include "RedFactionOriginalFacingPhase.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionVirtualFileSourceIdentity.h"

FRedFactionOriginalAIAlarmResult ARedFactionBrowserCharacter::ApplyDecodedOriginalAIAlarmActivation()
{
    FRedFactionOriginalAIAlarmResult Result;
    if (!HasAuthority() || GetNetMode() == NM_Client || AIPipeline != ERedFactionAIPipeline::Original ||
        !bPreviewEnemy || !bPreviewEnemyHasOriginalSourceEntity)
    {
        Result.Unavailable(TEXT("Native Alarm body/AI ownership is unavailable."));
        return Result;
    }
    //FDA40 does not gate on life/death or whether the target is already active.
    FOriginalAICanonicalWriteLease Lease(*this);
    const auto RequireCurrent = [&]()
    {
        if (Lease.Current(*this)) return true;
        Result.OwnerChanged(TEXT("Native Alarm body/source changed during activation."));
        return false;
    };
    if (!RequireCurrent()) return Result;
    if (!SetMissionInactive(false))
        Result.Unavailable(TEXT("Native reactivation committed visibility but its idle provider is unavailable."));
    if (!RequireCurrent()) return Result;
    Result.Unavailable(TEXT("4BC930 child emitters, ambient voice gain, held clutter, model-kind3 mix and common8000 physics effects remain unrepresented."));

    FString Error;
    if (!ArmDecodedOriginalAIAlarmDeadline(Error)) Result.Unavailable(Error);
    if (!RequireCurrent()) return Result;
    const bool bModeComplete = ApplyDecodedOriginalAIModeWrite(10, -1, -1, Error);
    if (!Lease.AcceptModeWrite(*this))
    {
        Result.OwnerChanged(TEXT("Native Alarm mode write was superseded."));
        return Result;
    }
    if (!bModeComplete) Result.Unavailable(Error);
    //FDA40 ignores native helper returns. Missing host clock effects do not
    //erase completed prefixes or suppress the independent secondary write.
    const bool bSecondaryComplete = ApplyDecodedOriginalAISecondaryState(12, Error);
    if (!Lease.AcceptSecondaryWrite(*this))
    {
        Result.OwnerChanged(TEXT("Native Alarm secondary write was superseded."));
        return Result;
    }
    if (!bSecondaryComplete) Result.Unavailable(Error);
    if (!RefreshDecodedOriginalAIAlarmMovement(Error)) Result.Unavailable(Error);
    if (!RequireCurrent()) return Result;
    if (CharacterMetadata.bNativeWalkClass)
        Result.Unavailable(TEXT("4355A0 region13EC and physics-reference85C ownership remain unrepresented."));
    return Result;
}

bool ARedFactionBrowserCharacter::TickDecodedOriginalAIAlarm(const float DeltaSeconds)
{
    if (AIPipeline != ERedFactionAIPipeline::Original || !bPreviewEnemyHasOriginalSourceEntity ||
        PreviewEnemyOriginalNumericAIMode != 10) return false;
    (void)DeltaSeconds;
    FOriginalAICanonicalWriteLease Lease(*this);
    const auto Incomplete = [&](const FString& Diagnostic, const bool bProbeCommitted = false)
    {
        //Provider unavailability does not revoke this unchanged local value
        //owner. Quarantine/latch metadata must survive until source recovery.
        if (!Lease.LocalCurrent(*this)) return true;
        if (bProbeCommitted)
        {
            bOriginalAIAlarmOperationInterrupted = true;
            OriginalAIAlarmInterruptedDirective = Lease.Directive;
        }
        if (OriginalAIAlarmLastDiagnostic != Diagnostic)
        {
            OriginalAIAlarmLastDiagnostic = Diagnostic;
            UE_LOG(LogTemp, Warning, TEXT("Original AI mode10 incomplete source_uid=%lld: %s"),
                PreviewEnemySourceEntityUid, *Diagnostic);
        }
        //Explicit host quarantine. This is not a native no-route result.
        if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
        return true;
    };
    if (!HasAuthority() || GetNetMode() == NM_Client || IsCombatDead() || bMissionInactive || bPreviewWorldPaused || !Lease.Current(*this))
        return true;
    if (bOriginalAIAlarmOperationInterrupted && OriginalAIAlarmInterruptedDirective == Lease.Directive)
        return Incomplete(OriginalAIAlarmLastDiagnostic);
    bOriginalAIAlarmOperationInterrupted = false;

    const auto* Instance = GetGameInstance();
    auto* Common = URedFactionBurnWorldSubsystem::Find(this);
    if (!Instance || !Common || !Lease.Current(*this))
        return Incomplete(TEXT("Native player/common-lifetime ownership is unavailable."));
    // Explicit host player-ownership adapter: local entries0/1 stand for RF's
    // local-player entries; entry0 supplies681E38. This is not nearest-player AI.
    if (Instance->GetLocalPlayers().Num() == 0 && GetNetMode() != NM_Standalone)
        return Incomplete(TEXT("Native global-player ownership is unavailable for a host without local player entries."));
    auto* Player = Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
    //Pin query-only registry identity before the first source callback. A
    //reborn actor at the same address cannot be adopted after that callback.
    uint64 PlayerIdentity = 0;
    const uint64 PlayerSelectedLife = Player ? Player->NativeSelectedWeaponLifeSerial : 0;
    const bool bPlayerIdentityAvailable = !Player || Common->CaptureCommonBodyIdentity(Player, PlayerIdentity);
    if (!Lease.Current(*this)) return true;
    if (!bPlayerIdentityAvailable || (Player && !PlayerIdentity))
        return Incomplete(TEXT("Native global-player lifetime is unavailable."));
    bool bAnyPlayerResolved = false;
    const int32 EntryCount = Instance->GetLocalPlayers().Num() > 1 ? 2 : 1;
    for (int32 Index = 0; Index < EntryCount; ++Index)
    {
        auto* Entry = Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, Index));
        if (!Lease.Current(*this)) return true;
        if (!Entry) continue;
        uint64 Identity = 0;
        if (!Common->CaptureCommonBodyIdentity(Entry, Identity) || !Identity)
            return Incomplete(TEXT("Native local-player common identity is unavailable."));
        if (!Lease.Current(*this)) return true;
        bAnyPlayerResolved = true;
    }
    FString Error;
    if (!bAnyPlayerResolved || !Player)
    {
        //402840 / null681E38 restore without first touching either deadline.
        int32 RestoredMode = PreviewEnemyOriginalNumericAIMode;
        if (!RestoreDecodedOriginalAISavedStateWithoutRoute(Lease, RestoredMode, Error,
                [&]() { return Lease.Current(*this); }) && Lease.Current(*this))
            return Incomplete(Error);
        return true;
    }
    const TWeakObjectPtr<ARedFactionBrowserCharacter> PlayerOwner = Player;
    const auto PlayerCurrent = [&]()
    {
        if (!Lease.Current(*this) || PlayerOwner.Get() != Player || !IsValid(Player) ||
            Player->IsActorBeingDestroyed() || Player->GetWorld() != Lease.World.Get() ||
            Player->NativeSelectedWeaponLifeSerial != PlayerSelectedLife ||
            UGameplayStatics::GetPlayerPawn(this, 0) != Player) return false;
        ARedFactionBrowserCharacter* Resolved = nullptr;
        int32 Type = INDEX_NONE;
        return Common == URedFactionBurnWorldSubsystem::Find(this) &&
            Common->ResolveCommonBodyIdentity(PlayerIdentity, Resolved, Type) &&
            Resolved == Player && Type == 0 && Lease.Current(*this);
    };
    if (!PlayerCurrent()) return true;
    //Common+200's known construction value is represented. Actual attached-use
    //transition writers/classification and vehicle physical operands are pending.
    if (Player->NativeAttachedUseCommonIdentity != 0)
        return Incomplete(TEXT("Native attached-use vehicle classification/physical owner is unavailable."));
    const auto ReadDestination = [&](FVector3f& Out, uint64* OutPhysicalAttempt = nullptr)
    {
        if (!PlayerCurrent()) return false;
        const auto Point = Player->CaptureDecodedOriginalAICommonPositionRF(Out, OutPhysicalAttempt);
        return Point.Status == RedFactionOriginalFacing::EStatus::Ready && PlayerCurrent();
    };
    bool bProbeElapsed = false;
    if (!ReadDecodedOriginalAIMode10ProbeDeadline(bProbeElapsed, Error)) return Incomplete(Error);
    if (!PlayerCurrent()) return true;
    if (bProbeElapsed)
    {
        if (!ArmDecodedOriginalAIMode10ProbeDeadline(500, Error)) return Incomplete(Error);
        if (!Lease.LocalCurrent(*this)) return true;
        //The known500ms prefix has committed. Install the host interruption
        //frontier BEFORE any source/player callback can fail. Only a fully
        //evaluated probe clears it; recovery must not skip an unfinished phase.
        bOriginalAIAlarmOperationInterrupted = true;
        OriginalAIAlarmInterruptedDirective = Lease.Directive;
        OriginalAIAlarmLastDiagnostic = TEXT("Native mode10 probe was interrupted after its500ms arm.");
        if (!PlayerCurrent()) return Incomplete(OriginalAIAlarmLastDiagnostic);
        const int32 OwnerCode = NativeCommonFriendlinessCode;
        const int32 PlayerCode = Player->NativeCommonFriendlinessCode;
        if (OwnerCode < 0 || OwnerCode > 3 || PlayerCode < 0 || PlayerCode > 3)
            return Incomplete(TEXT("Native friendliness matrix operands are outside their recovered domain."), true);
        bool bAdmitted = FRedFactionOriginalAIFriendlinessAdmission::IsAdmitted(OwnerCode, PlayerCode, false);
        if (!bAdmitted && !TryReadDecodedOriginalTargetAdmissionOverride(Player, bAdmitted, Error))
            return Incomplete(Error, true);
        if (!PlayerCurrent()) return true;
        if (bAdmitted)
        {
            FVector3f PlayerPoint; uint64 PlayerAttempt = 0;
            if (!ReadDestination(PlayerPoint, &PlayerAttempt))
                return Incomplete(TEXT("Native mode10 candidate COMMON position is unavailable."), true);
            const auto PlayerFacingOwner = Player->NativeFacingOwner;
            const auto PlayerSource = Player->LoadedVisualMeshSourceIdentity;
            const FString PlayerClass = Player->CharacterMetadata.NativeEntityClassName;
            const auto PlayerMesh = Player->LoadedVisualMeshAsset;
            const TWeakObjectPtr<URedFactionInstallSubsystem> Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
            TSharedPtr<RedFactionOriginalFacing::FState> Cell;
            const auto CellStatus = CaptureDecodedOriginalAIFacingCell(Cell, Error);
            if (CellStatus != RedFactionOriginalFacing::EStatus::Ready)
                return Incomplete(Error, true);
            const auto FacingOwner = NativeFacingOwner;
            const auto FacingSource = LoadedVisualMeshSourceIdentity;
            const FString FacingClass = CharacterMetadata.NativeEntityClassName;
            const auto FacingMesh = LoadedVisualMeshAsset;
            RedFactionOriginalFacing::FViewSnapshot View;
            const auto Captured = CaptureDecodedOriginalAIFacingView(View);
            if (Captured.Status != RedFactionOriginalFacing::EStatus::Ready)
                return Incomplete(Captured.Diagnostic, true);
            uint64 FinalAttempt = 0; bool ActivePhase = false;
            const bool PhaseKnown = GetNativeFacingPhysicalPhase(Lease.World.Get(), FinalAttempt, ActivePhase);
            if (!Cell || Cell->Identity != View.Identity || Cell->Revision != View.Revision ||
                NativeFacingOwner.Get() != FacingOwner.Get() ||
                !FacingSource || !LoadedVisualMeshSourceIdentity || !FacingSource->Matches(*LoadedVisualMeshSourceIdentity) ||
                CharacterMetadata.NativeEntityClassName != FacingClass || !FacingMesh || !LoadedVisualMeshAsset ||
                LoadedVisualMeshAsset->LogicalFileName != FacingMesh->LogicalFileName || !PlayerOwner.IsValid() ||
                Player->NativeFacingOwner.Get() != PlayerFacingOwner.Get() ||
                !Common->IsCommonBodyIdentityCurrent(this, Cell->Identity) ||
                !Common->IsCommonBodyIdentityCurrent(Player, PlayerIdentity) ||
                !Install.IsValid() || !PlayerSource || !Player->LoadedVisualMeshSourceIdentity ||
                !PlayerSource->Matches(*Player->LoadedVisualMeshSourceIdentity) ||
                PlayerSource->SubsystemIdentity != reinterpret_cast<UPTRINT>(Install.Get()) ||
                PlayerSource->Generation != Install->GetVirtualFileSourceGeneration() ||
                Player->CharacterMetadata.NativeEntityClassName != PlayerClass ||
                !PlayerMesh || !Player->LoadedVisualMeshAsset ||
                Player->LoadedVisualMeshAsset->LogicalFileName != PlayerMesh->LogicalFileName ||
                PreviewEnemyOriginalDirectiveRevision != Lease.Directive ||
                PreviewEnemyOriginalModeValuesRevision != Lease.ValuesRevision ||
                OriginalAIPanicLifeSerial != Lease.Life || NativeSelectedWeaponLifeSerial != Lease.SelectedLife)
                return Incomplete(TEXT("Native mode10 view/body changed before its facing comparison."), true);
            if (!PhaseKnown || ActivePhase || PlayerAttempt != View.PhysicalAttempt || FinalAttempt != View.PhysicalAttempt)
                return Incomplete(TEXT("Native mode10 points/view belong to different physical phase observations."), true);
            bool Facing = false;
            const auto Tested = RedFactionOriginalFacing::TestFacing(*Cell, PlayerPoint, Facing);
            if (Tested.Status != RedFactionOriginalFacing::EStatus::Ready)
                return Incomplete(Tested.Diagnostic, true);
            if (Facing)
            {
                //Facing is now an actual retained-view consumer. The separate
                //4D0650 filtered object/model trace is still unavailable.
                return Incomplete(TEXT("Native mode10 filtered object/model trace4D0650 is unavailable after admitted facing."), true);
            }
            //A known false4024E0 skips the model trace and completes this probe.
            bOriginalAIAlarmOperationInterrupted = false;
        }
        else
        {
            FVector3f PlayerPoint, OwnerPoint;
            if (!ReadDestination(PlayerPoint))
                return Incomplete(TEXT("Native nonfriendly candidate COMMON position is unavailable."), true);
            const auto Point = CaptureDecodedOriginalAICommonPositionRF(OwnerPoint);
            if (Point.Status != RedFactionOriginalFacing::EStatus::Ready)
                return Incomplete(Point.Diagnostic, true);
            const float X = PlayerPoint.X - OwnerPoint.X, Y = PlayerPoint.Y - OwnerPoint.Y, Z = PlayerPoint.Z - OwnerPoint.Z;
            const double Squared = static_cast<double>(X)*X + static_cast<double>(Y)*Y + static_cast<double>(Z)*Z;
            if (!FMath::IsFinite(Squared)) return Incomplete(TEXT("Native common-position distance is unavailable."), true);
            if (Squared < 4.0)
            {
                if (!ResetDecodedOriginalAIRoute(Lease, Error)) return Incomplete(Error);
                int32 RestoredMode = PreviewEnemyOriginalNumericAIMode;
                if (!RestoreDecodedOriginalAISavedStateWithoutRoute(Lease, RestoredMode, Error, PlayerCurrent) &&
                    Lease.Current(*this)) return Incomplete(Error);
                return true;
            }
            bOriginalAIAlarmOperationInterrupted = false;
        }
    }
    if (!PlayerCurrent()) return true;
    if (PreviewEnemyOriginalSecondaryNumericState != 1)
    {
        bool bRetryElapsed = false;
        if (!ReadDecodedOriginalAIAlarmDeadline(bRetryElapsed, Error)) return Incomplete(Error);
        if (!PlayerCurrent()) return true;
        if (bRetryElapsed)
        {
            FVector3f Destination, Unused;
            if (!ReadDestination(Destination)) return Incomplete(TEXT("Native directed destination common position is unavailable."));
            const auto Admission = RunDecodedOriginalAIDirectedRoute(false, Destination, ReadDestination, Lease, Unused, Error);
            if (!PlayerCurrent()) return true;
            if (Admission == ERedFactionOriginalAIRouteResult::OwnerChanged) return true;
            if (Admission == ERedFactionOriginalAIRouteResult::NoRoute)
            {
                if (!Lease.LocalCurrent(*this)) return true;
                bOriginalAIAlarmOperationInterrupted = true;
                OriginalAIAlarmInterruptedDirective = Lease.Directive;
                OriginalAIAlarmLastDiagnostic = TEXT("Native mode10 retry was interrupted before its arm/reset completed.");
                const bool bArmed = ArmDecodedOriginalAIAlarmRetryDeadline(1000, Error);
                if (!PlayerCurrent()) return Incomplete(OriginalAIAlarmLastDiagnostic);
                FString ResetError;
                const bool bReset = ResetDecodedOriginalAIRoute(Lease, ResetError);
                if (!bArmed || !bReset) return Incomplete(bArmed ? ResetError : Error);
                if (!Lease.LocalCurrent(*this)) return true;
                bOriginalAIAlarmOperationInterrupted = false;
            }
            else if (Admission == ERedFactionOriginalAIRouteResult::Following)
            {
                if (!Error.IsEmpty()) Incomplete(Error);
                if (!PlayerCurrent()) return true;
                const bool bComplete = ApplyDecodedOriginalAISecondaryState(1, Error); //second write after434150
                if (!Lease.AcceptSecondaryWrite(*this) || !PlayerCurrent()) return true;
                if (!bComplete) Incomplete(Error); //known state1 still admits independent update
            }
            else return Incomplete(Error.IsEmpty() ? TEXT("Native directed admission provider is unavailable.") : Error);
        }
    }
    if (!PlayerCurrent()) return true;
    if (PreviewEnemyOriginalSecondaryNumericState == 1)
    {
        FVector3f Destination, RawTarget;
        if (!ReadDestination(Destination)) return Incomplete(TEXT("Native current directed target is unavailable."));
        const auto Status = RunDecodedOriginalAIDirectedRoute(true, Destination, ReadDestination, Lease, RawTarget, Error);
        if (!PlayerCurrent()) return true;
        if (Status == ERedFactionOriginalAIRouteResult::Unavailable ||
            Status == ERedFactionOriginalAIRouteResult::Unsupported || !Error.IsEmpty())
            return Incomplete(Error.IsEmpty() ? TEXT("Native directed movement provider is unavailable.") : Error);
    }
    return true; //native mode10 consumed; never fall through generic host navigation.
}
