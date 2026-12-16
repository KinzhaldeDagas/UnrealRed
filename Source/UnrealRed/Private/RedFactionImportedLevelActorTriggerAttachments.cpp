#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionWeaponPickupActor.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "ProceduralMeshComponent.h"

namespace
{
FTransform CommonActorPose(const AActor* Actor)
{
    FVector Position = Actor->GetActorLocation();
    if (const auto* Character = Cast<ARedFactionBrowserCharacter>(Actor))
        Position -= FVector::UpVector * Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    return FTransform(Actor->GetActorQuat(), Position);
}
}

bool ARedFactionImportedLevelActor::IsImportedTriggerRetired(const int32 Index) const
{
    const auto* Attachment = ImportedTriggerAttachments.Find(Index);
    return TriggerAttachmentGeneration == GetImportedLevelGeneration() && Attachment && Attachment->bRetired;
}

FRedFactionLevelTrigger ARedFactionImportedLevelActor::GetRuntimeImportedTrigger(const int32 Index) const
{
    if (!ImportedLevel.Triggers.IsValidIndex(Index)) return FRedFactionLevelTrigger();
    auto Trigger = ImportedLevel.Triggers[Index];
    if (TriggerAttachmentGeneration == GetImportedLevelGeneration())
        if (const auto* Attachment = ImportedTriggerAttachments.Find(Index); Attachment && Attachment->bHasPose)
        {
            Trigger.Position = Attachment->Pose.GetLocation();
            Trigger.Orientation.Rotation = Attachment->Pose.Rotator();
        }
    return Trigger;
}

void ARedFactionImportedLevelActor::ApplyImportedTriggerAttachmentVolumes(const int32 Index)
{
    const int64 Generation = GetImportedLevelGeneration();
    const auto Trigger = GetRuntimeImportedTrigger(Index);
    const bool bRetired = IsImportedTriggerRetired(Index);
    // A component transform can synchronously dispatch mission overlap links.
    // Copy component ownership before invoking it; never retain a map/array
    // reference across that callback boundary.
    TArray<TWeakObjectPtr<UBoxComponent>> Volumes;
    for (auto& Interaction : SceneInteractions)
        if (Interaction.SourceTriggerIndex == Index)
        {
            if (bRetired)
            {
                if (RuntimeTriggerInsideTimes.IsValidIndex(Index)) RuntimeTriggerInsideTimes[Index].Reset();
                Interaction.MissionTriggerOverlapCounts.Reset();
            }
            if (SceneInteractionVolumes.IsValidIndex(Interaction.VolumeIndex))
                Volumes.Add(SceneInteractionVolumes[Interaction.VolumeIndex]);
        }
    for (const auto& WeakVolume : Volumes)
    {
        if (Generation != GetImportedLevelGeneration() || IsActorBeingDestroyed()) return;
        if (auto* Volume = WeakVolume.Get())
        {
            if (bRetired) Volume->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            else Volume->SetWorldLocationAndRotation(Trigger.Position,
                Trigger.bUseBoxVolume ? Trigger.Orientation.Rotation : FRotator::ZeroRotator);
        }
    }
}

void ARedFactionImportedLevelActor::InitializeImportedTriggerAttachments()
{
    const int64 Generation = GetImportedLevelGeneration();
    if (!HasAuthority() || GetNetMode() != NM_Standalone || Generation <= 0 ||
        ImportedEntityInitializationGeneration != Generation || TriggerAttachmentGeneration == Generation) return;
    TGuardValue<bool> BindingGuard(bInitializingTriggerAttachments, true);
    ImportedTriggerAttachments.Reset();
    TriggerAttachmentGeneration = Generation;
    for (int32 Index = 0; Index < ImportedLevel.Triggers.Num(); ++Index)
    {
        const int64 Uid = ImportedLevel.Triggers[Index].AttachedToUid;
        if (Uid == -1) continue;
        auto& Attachment = ImportedTriggerAttachments.Add(Index);
        Attachment.OwnerUid = Uid;
        // RF47D68A resolves the authored UID once and stores the full runtime
        // handle. Missing owners must not bind to a later spawn with that UID.
        if (const auto* Common = ImportedEntityCommonObjects.Find(Uid);
            Common && Common->LevelGeneration == Generation && !Common->bRetired)
            Attachment.Owner = Common->Character;
        else if (const auto* Clutter = ImportedClutterCommonObjects.Find(Uid);
            Clutter && Clutter->LevelGeneration == Generation && !Clutter->bRetired)
            Attachment.Owner = Clutter->Actor;
        else
        {
            for (ARedFactionWeaponPickupActor* Pickup : SpawnedWeaponPickups)
                if (IsValid(Pickup) && Pickup->GetSourceItemUid() == Uid) { Attachment.Owner = Pickup; break; }
            if (!Attachment.Owner.IsValid() && MovingGeometryActor && MovingGeometryActor->GetLevelGeneration() == Generation)
                Attachment.OwnerComponent = MovingGeometryActor->FindSolid(Uid);
        }
        if (auto* Owner = Attachment.Owner.Get())
        {
            Attachment.Pose = CommonActorPose(Owner);
            Attachment.bHasPose = true;
        }
        else if (auto* Component = Attachment.OwnerComponent.Get())
        {
            Attachment.Pose = FTransform(Component->GetComponentQuat(), Component->GetComponentLocation());
            Attachment.bHasPose = true;
        }
    }
    TArray<int32> Indices; ImportedTriggerAttachments.GetKeys(Indices); Indices.Sort();
    for (const int32 Index : Indices)
    {
        if (Generation != GetImportedLevelGeneration()) return;
        ApplyImportedTriggerAttachmentVolumes(Index);
        for (auto& Interaction : SceneInteractions)
            if (Interaction.SourceTriggerIndex == Index && SceneInteractionVolumes.IsValidIndex(Interaction.VolumeIndex))
                if (auto* Volume = SceneInteractionVolumes[Interaction.VolumeIndex].Get())
                {
                    TArray<AActor*> Occupants; Volume->GetOverlappingActors(Occupants);
                    Interaction.MissionTriggerOverlapCounts.Reset();
                    for (AActor* Occupant : Occupants) Interaction.MissionTriggerOverlapCounts.Add(Occupant, 1);
                }
        ForwardEnabledTriggerScanIndices.Add(Index);
    }
}

void ARedFactionImportedLevelActor::UpdateImportedTriggerAttachments(const int32 OnlyTriggerIndex)
{
    const int64 Generation = GetImportedLevelGeneration();
    if (bImportedWorldPaused || !HasAuthority() || GetNetMode() != NM_Standalone ||
        Generation != TriggerAttachmentGeneration) return;
    TArray<int32> Indices;
    if (OnlyTriggerIndex != INDEX_NONE) Indices.Add(OnlyTriggerIndex);
    else { ImportedTriggerAttachments.GetKeys(Indices); Indices.Sort(); }
    for (const int32 Index : Indices)
    {
        if (Generation != GetImportedLevelGeneration() || IsActorBeingDestroyed()) return;
        if (AirlockGeneration == Generation && ImportedAirlocks.IsValidIndex(Index) &&
            ImportedAirlocks[Index].SkipAttachmentFrame == GFrameCounter) continue;
        auto* Attachment = ImportedTriggerAttachments.Find(Index);
        if (!Attachment || Attachment->bRetired || !ImportedLevel.Triggers.IsValidIndex(Index)) continue;
        if (Attachment->bPendingRemoval)
        {
            Attachment->bRetired = true;
            ForwardEnabledTriggerScanIndices.Remove(Index);
            MissionCommonInactiveOverrides.Remove(ImportedLevel.Triggers[Index].TriggerUid);
            MissionCommonProtectionOverrides.Remove(ImportedLevel.Triggers[Index].TriggerUid);
            ApplyImportedTriggerAttachmentVolumes(Index);
            continue;
        }
        AActor* Owner = Attachment->Owner.Get();
        USceneComponent* Component = Attachment->OwnerComponent.Get();
        if ((!IsValid(Owner) || Owner->IsActorBeingDestroyed()) && !IsValid(Component)) continue;
        bool bRemoving = false;
        if (const auto* Common = ImportedEntityCommonObjects.Find(Attachment->OwnerUid))
        {
            if (Common->LevelGeneration != Generation || Common->Character.Get() != Owner || Common->bRetired) continue;
            if (Common->bSuspended) continue;
            bRemoving = Common->bPendingRemoval;
        }
        else if (const auto* ClutterCommon = ImportedClutterCommonObjects.Find(Attachment->OwnerUid))
        {
            if (ClutterCommon->LevelGeneration != Generation || ClutterCommon->Actor.Get() != Owner || ClutterCommon->bRetired) continue;
            bRemoving = ClutterCommon->bPendingRemoval;
        }
        EnableImportedTriggerByUid(ImportedLevel.Triggers[Index].TriggerUid,
            !IsImportedCommonInactive(Attachment->OwnerUid));
        // Trigger inactivity freezes only pose following. The owner's inactive
        // bit still drives enable/disable and pending deletion still propagates.
        if (!IsImportedCommonInactive(ImportedLevel.Triggers[Index].TriggerUid))
        {
            Attachment->Pose = Component ? FTransform(Component->GetComponentQuat(), Component->GetComponentLocation()) : CommonActorPose(Owner);
            Attachment->bHasPose = true;
        }
        Attachment->bPendingRemoval = bRemoving;
        ApplyImportedTriggerAttachmentVolumes(Index);
    }
}
