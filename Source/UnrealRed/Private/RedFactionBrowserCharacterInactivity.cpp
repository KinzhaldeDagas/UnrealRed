#include "RedFactionBrowserCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionBurnWorldSubsystem.h"

void ARedFactionBrowserCharacter::CaptureDecodedBurnPlayerBodyRegistration()
{
    if (bRuntimeMemoryReleased || bMultiplayerCorpsePresentation || IsActorBeingDestroyed()) return;
    const bool bPlayerFlag = bNativeBurnPlayerFlag || IsPlayerControlled() || GetPlayerState() != nullptr;
    bool bPlayerRecord = bNativeBurnPlayerRecord;
    // 4DE76F..784 binds+1430 only to the matching local-player entry. Keep
    // that body association through unpossession;42ADC3 clears it on death.
    if (!IsCombatDead())
    {
        const auto* PlayerController = Cast<APlayerController>(Controller);
        bPlayerRecord |= PlayerController && PlayerController->GetLocalPlayer() != nullptr;
    }
    SetDecodedBurnPlayerBodyRegistration(bPlayerFlag, bPlayerRecord);
}

void ARedFactionBrowserCharacter::OnRep_Controller()
{
    Super::OnRep_Controller();
    CaptureDecodedBurnPlayerBodyRegistration();
}

void ARedFactionBrowserCharacter::OnRep_PlayerState()
{
    Super::OnRep_PlayerState();
    CaptureDecodedBurnPlayerBodyRegistration();
}

void ARedFactionBrowserCharacter::PawnClientRestart()
{
    Super::PawnClientRestart();
    CaptureDecodedBurnPlayerBodyRegistration();
}

void ARedFactionBrowserCharacter::SetActorHiddenInGame(const bool bNewHidden)
{
    bRequestedActorHidden = bNewHidden;
    Super::SetActorHiddenInGame(bNewHidden || bMissionInactive);
    RefreshDeathCollision();
}

void ARedFactionBrowserCharacter::RefreshDeathCollision()
{
    // A body that is replaced by its corpse, or that has finished falling, must
    // not leave its standing capsule behind as an invisible post.
    const bool bReplacedByCorpse = bCombatDead && (bDeathPresentationHidden || bDeathPresentationFinalized) &&
        !bMultiplayerCorpsePresentation;
    if (bReplacedByCorpse != bDeathCollisionRemoved && (bReplacedByCorpse || !bMultiplayerCorpsePresentation))
    {
        if (bReplacedByCorpse && !bRequestedActorCollision) return;
        bDeathCollisionRemoved = bReplacedByCorpse;
        SetCharacterCollisionEnabled(!bReplacedByCorpse);
    }
}

void ARedFactionBrowserCharacter::SetCharacterCollisionEnabled(const bool bEnabled)
{
    bRequestedActorCollision = bEnabled;
    SetActorEnableCollision(bEnabled && !bMissionInactive && !bRuntimeMemoryReleased);
}

void ARedFactionBrowserCharacter::SetPreviewWorldPaused(const bool bPaused)
{
    bRequestedPreviewWorldPaused = bPaused;
    SetPreviewActivitySuppressed(bPaused || bMissionInactive || ImportedAIStartupSuppressionOwner.IsValid());
}

void ARedFactionBrowserCharacter::PossessedBy(AController* NewController)
{
    Super::PossessedBy(NewController);
    CaptureDecodedBurnPlayerBodyRegistration();
    if (bRequestedPreviewWorldPaused || bMissionInactive || ImportedAIStartupSuppressionOwner.IsValid()) SetPreviewActivitySuppressed(true);
}

bool ARedFactionBrowserCharacter::SetMissionInactive(const bool bInactive)
{
    if (bRuntimeMemoryReleased || IsActorBeingDestroyed()) return false;
    const ERedFactionAIPipeline RequestPipeline = AIPipeline;
    const bool bNativeOriginal = RequestPipeline == ERedFactionAIPipeline::Original && bPreviewEnemyHasOriginalSourceEntity;
    const TWeakObjectPtr<UWorld> World = GetWorld();
    const uint64 Life = OriginalAIPanicLifeSerial;
    const uint64 SelectedLife = NativeSelectedWeaponLifeSerial;
    const uint64 Directive = PreviewEnemyOriginalDirectiveRevision;
    const int64 SourceUid = PreviewEnemySourceEntityUid;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> SourceLevel = GetDecodedBurnLevelActor();
    const bool bHadSourceLevel = SourceLevel.IsValid();
    const int64 Generation = bHadSourceLevel ? SourceLevel->GetImportedLevelGeneration() : INDEX_NONE;
    const uint64 Publication = bHadSourceLevel ? SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const bool bPublished = bHadSourceLevel && SourceLevel->IsImportedRuntimeGeometryPublished();
    const auto LocalCurrent = [this, bNativeOriginal, RequestPipeline, World, Life, SelectedLife, Directive, SourceUid,
        SourceLevel, bHadSourceLevel, Generation, Publication, bPublished]()
    {
        return !bRuntimeMemoryReleased && !IsActorBeingDestroyed() && AIPipeline == RequestPipeline && (!bNativeOriginal ||
            (World.IsValid() && !World->bIsTearingDown && GetWorld() == World.Get() &&
                AIPipeline == ERedFactionAIPipeline::Original && bPreviewEnemyHasOriginalSourceEntity &&
                PreviewEnemySourceEntityUid == SourceUid && OriginalAIPanicLifeSerial == Life &&
                NativeSelectedWeaponLifeSerial == SelectedLife && PreviewEnemyOriginalDirectiveRevision == Directive &&
                GetDecodedBurnLevelActor() == SourceLevel.Get() && (!bHadSourceLevel ||
                    (SourceLevel.IsValid() && SourceLevel->GetWorld() == World.Get() &&
                        SourceLevel->GetImportedLevelGeneration() == Generation &&
                        SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
                        SourceLevel->IsImportedRuntimeGeometryPublished() == bPublished))));
    };
    if (!LocalCurrent()) return false;
    if (bInactive && !bMissionInactive)
    {
        bRequestedActorCollision = GetActorEnableCollision();
        bRequestedActorHidden = IsHidden();
    }
    bMissionInactive = bInactive;
    Super::SetActorHiddenInGame(bRequestedActorHidden || bInactive);
    if (!LocalCurrent()) return false;
    SetActorEnableCollision(bRequestedActorCollision && !bInactive);
    if (!LocalCurrent()) return false;
    SetPreviewActivitySuppressed(bRequestedPreviewWorldPaused || bInactive || ImportedAIStartupSuppressionOwner.IsValid());
    if (!LocalCurrent()) return false;
    if (bInactive)
    {
        if (auto* Burn = URedFactionBurnWorldSubsystem::Find(this)) Burn->RemoveBody(this, false);
        if (!LocalCurrent()) return false;
        // 0x4BC7D0 calls equipped-weapon stop0x422A40 even on repeated hide.
        StopActiveContinuousWeaponFire(true);
        if (!LocalCurrent()) return false;
        ClearPreviewEnemyWeaponBurst();
        return LocalCurrent();
    }
    //4BC930 calls437370 on every reactivation, even if already active.
    // Visibility effects above remain committed when the shared RNG is absent.
    FString Error;
    if (!RefreshDecodedOriginalAIIdleVariantCooldown(Error))
    {
        UE_LOG(LogTemp, Verbose, TEXT("Native reactivation idle refresh is unavailable for %s: %s"), *GetName(), *Error);
        return false;
    }
    return LocalCurrent();
}
