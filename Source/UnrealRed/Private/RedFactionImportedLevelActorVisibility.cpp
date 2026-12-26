#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionVisibilityQuery.h"
#include "RedFactionWeaponPickupActor.h"
#include "Kismet/GameplayStatics.h"
#include "Components/CapsuleComponent.h"
#include "ProceduralMeshComponent.h"

void ARedFactionImportedLevelActor::EnsureImportedVisibilityGeneration()
{
    if (MissionVisibilityGeneration == GetImportedLevelGeneration()) return;
    ResetImportedMissionVisibility();
    MissionVisibilityGeneration = GetImportedLevelGeneration();
}

void ARedFactionImportedLevelActor::SetImportedActorInactive(AActor* Actor, const bool bInactive)
{
    if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) return;
    if (auto* Character = Cast<ARedFactionBrowserCharacter>(Actor)) Character->SetMissionInactive(bInactive);
    else if (auto* Clutter = Cast<ARedFactionImportedMeshActor>(Actor)) Clutter->SetMissionInactive(bInactive);
    else if (auto* Pickup = Cast<ARedFactionWeaponPickupActor>(Actor)) Pickup->SetMissionInactive(bInactive);
    else return;
    MissionInactiveActors.AddUnique(Actor);
}

void ARedFactionImportedLevelActor::SetImportedCommonInactive(const int64 Uid, const bool bInactive)
{
    if (!IsImportedProtectionCommonUid(Uid)) return;
    // Missing entity/clutter hosts are not fabricated from authored UIDs.
    if (ImportedLevel.Entities.ContainsByPredicate([Uid](const auto& E) { return E.EntityUid == Uid; }) &&
        !ImportedEntityCommonObjects.Contains(Uid) && !ImportedClutterCommonObjects.Contains(Uid)) return;
    if (ImportedLevel.Clutters.ContainsByPredicate([Uid](const auto& C) { return C.ClutterUid == Uid; }) &&
        !ImportedClutterCommonObjects.Contains(Uid)) return;
    if (ImportedLevel.Items.ContainsByPredicate([Uid](const auto& I) { return I.ItemUid == Uid; }) &&
        !SpawnedWeaponPickups.ContainsByPredicate([Uid](const auto& P) {
            return IsValid(P) && !P->IsActorBeingDestroyed() && P->GetSourceItemUid() == Uid;
        })) return;
    MissionCommonInactiveOverrides.Add(Uid, bInactive);
    if (auto* Body = FindPlacedBody(Uid)) Body->SetPlacedBodyInactive(bInactive);
    SetImportedActorInactive(ResolveRuntimeCharacterForImportedEntity(Uid), bInactive);
    for (ARedFactionImportedMeshActor* Clutter : SpawnedClutterActors)
        if (IsValid(Clutter) && Clutter->GetSourceClutterUid() == Uid) SetImportedActorInactive(Clutter, bInactive);
    for (ARedFactionWeaponPickupActor* Pickup : SpawnedWeaponPickups)
        if (IsValid(Pickup) && Pickup->GetSourceItemUid() == Uid) SetImportedActorInactive(Pickup, bInactive);
    if (MovingGeometryActor) MovingGeometryActor->SetSolidMissionInactive(Uid, bInactive);
}

bool ARedFactionImportedLevelActor::IsImportedCommonInactive(const int64 Uid) const
{
    if (!IsImportedProtectionCommonUid(Uid)) return false;
    if (const auto* Body = FindPlacedBody(Uid)) return Body->IsMissionInactive();
    if (const auto* Common = ImportedEntityCommonObjects.Find(Uid))
    {
        if (Common->LevelGeneration == GetImportedLevelGeneration() && Common->bSuspended)
            if (const bool* Override = MissionCommonInactiveOverrides.Find(Uid)) return *Override;
        if (Common->LevelGeneration == GetImportedLevelGeneration() && Common->Character.IsValid())
            return Common->Character->IsMissionInactive();
    }
    for (const ARedFactionImportedMeshActor* Clutter : SpawnedClutterActors)
        if (IsValid(Clutter) && Clutter->GetSourceClutterUid() == Uid) return Clutter->IsMissionInactive();
    for (const ARedFactionWeaponPickupActor* Pickup : SpawnedWeaponPickups)
        if (IsValid(Pickup) && !Pickup->IsActorBeingDestroyed() && Pickup->GetSourceItemUid() == Uid) return Pickup->IsMissionInactive();
    if (ImportedLevel.Items.ContainsByPredicate([Uid](const auto& I) { return I.ItemUid == Uid; })) return false;
    return MissionCommonInactiveOverrides.FindRef(Uid);
}

void ARedFactionImportedLevelActor::ResetImportedMissionVisibility()
{
    const auto Actors = MoveTemp(MissionInactiveActors);
    MissionInactiveActors.Reset();
    for (const auto& WeakActor : Actors)
    {
        if (auto* Character = Cast<ARedFactionBrowserCharacter>(WeakActor.Get())) Character->SetMissionInactive(false);
        else if (auto* Clutter = Cast<ARedFactionImportedMeshActor>(WeakActor.Get())) Clutter->SetMissionInactive(false);
    }
    if (MovingGeometryActor)
        for (const auto& Entry : MissionCommonInactiveOverrides)
            if (Entry.Value) MovingGeometryActor->SetSolidMissionInactive(Entry.Key, false);
    UnHideRuntimeByUid.Reset();
    MissionCommonInactiveOverrides.Reset();
    MissionVisibilityGeneration = INDEX_NONE;
}

bool ARedFactionImportedLevelActor::QueueImportedUnHide(const FRedFactionLevelEvent& Event, const bool bShow)
{
    if (!HasAuthority() || GetNetMode() != NM_Standalone || GetImportedLevelGeneration() <= 0) return false;
    EnsureImportedVisibilityGeneration();
    auto& State = UnHideRuntimeByUid.FindOrAdd(Event.EventUid);
    if (!State)
    {
        State = MakeShared<FRedFactionUnHideRuntime>();
        // Events are created with the imported generation at game-clock zero.
        // Authored delay and input arrival do not rearm this initial deadline.
        State->Initialize(0);
    }
    if (bShow) State->RequestShow(); else State->RequestHide();
    return true;
}

bool ARedFactionImportedLevelActor::IsImportedVisibilitySegmentObstructed(const FVector& Start, const FVector& End) const
{
    if (MovingGeometryActor && MovingGeometryActor->IsVisibilitySegmentObstructed(Start, End)) return true;
    return IsRedFactionVisibilitySegmentObstructed(ImportedMeshSections,
        ProceduralMeshComponent ? ProceduralMeshComponent->GetComponentTransform() : GetActorTransform(), Start, End);
}

void ARedFactionImportedLevelActor::UpdateImportedUnHide()
{
    if (bImportedWorldPaused || !HasAuthority() || GetNetMode() != NM_Standalone) return;
    EnsureImportedVisibilityGeneration();
    if (ImportedEntityInitializationGeneration != GetImportedLevelGeneration()) return;
    const int64 Generation = GetImportedLevelGeneration();
    for (int32 Index = 0; Index < ImportedLevel.Events.Num(); ++Index)
    {
        const auto Event = ImportedLevel.Events[Index];
        if (Event.Kind != ERedFactionLevelEventKind::UnHide) continue;
        const auto State = UnHideRuntimeByUid.FindRef(Event.EventUid);
        if (!State) continue;
        // Shared ownership and copied links survive synchronous level cleanup;
        // each callback checks generation before touching another target.
        State->Step(int64(MissionProtectionClockMilliseconds), false, Event.TargetUids,
            [this, Generation](const int64 Uid)
            {
                if (GetImportedLevelGeneration() != Generation || IsActorBeingDestroyed()) return true;
                // Security cameras have an entity record but no character.
                const auto* Source = ImportedClutterCommonObjects.Contains(Uid) ? nullptr :
                    ImportedLevel.Entities.FindByPredicate([Uid](const auto& E) { return E.EntityUid == Uid; });
                auto* Character = Source ? ResolveRuntimeCharacterForImportedEntity(Uid) : nullptr;
                if (Source && !Character) Character = FindPlacedBody(Uid);
                if (Source && !Character)
                {
                    // Streaming suspension retains a logical common object.
                    // Its last body can supply admission, but the override is
                    // applied to presentation only when registration resumes.
                    const auto* Common = ImportedEntityCommonObjects.Find(Uid);
                    if (Common && Common->LevelGeneration == Generation && Common->bSuspended && !Common->bRetired)
                    {
                        Character = Common->Character.Get();
                        if (!Character) return false;
                    }
                }
                if (Source && !Character) return true;
                auto* Player = UGameplayStatics::GetPlayerCharacter(this, 0);
                const bool bAdmitted = FRedFactionUnHideRuntime::CanReactivate(Player != nullptr, Source ? 0 : 1,
                    !Character ? 0 : Character->IsPlacedByLevel() ? Source->FriendlinessCode : Character->GetOriginalAIFriendlinessCode(),
                    Source ? Source->ClassName : FString(),
                    []() { return false; }, // RF sequence owner is absent in the current standalone runtime.
                    [this, Player, Character]()
                    {
                        FVector Eye; FRotator View;
                        Player->GetActorEyesViewPoint(Eye, View);
                        const FVector Foot = Character->GetActorLocation() -
                            FVector::UpVector * Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
                        return IsImportedVisibilitySegmentObstructed(Eye, Foot);
                    });
                if (bAdmitted) SetImportedCommonInactive(Uid, false);
                return bAdmitted;
            },
            [this, Generation](const int64 Uid)
            {
                if (GetImportedLevelGeneration() == Generation && !IsActorBeingDestroyed())
                    SetImportedCommonInactive(Uid, true);
            });
        if (GetImportedLevelGeneration() != Generation || IsActorBeingDestroyed()) return;
    }
}
