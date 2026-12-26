#include "RedFactionImportedLevelActor.h"

#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionMissionOrder.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionAuthoredCharacters, Log, All);

// What a level file gives single characters: a death pose, a route from the
// start and something in a hand. Skins are the business of the character.

namespace RedFactionAuthoredCharactersPrivate
{
    // The option of the editor that lets somebody walk from the start.
    constexpr uint8 WaypointModeOption = 2;

    bool IsNamed(const FString& Value)
    {
        return !Value.IsEmpty() && !Value.Equals(TEXT("none"), ESearchCase::IgnoreCase);
    }
}

bool ARedFactionImportedLevelActor::IsAuthoredBody(const FRedFactionLevelEntity& Entity)
{
    return RedFactionAuthoredCharactersPrivate::IsNamed(Entity.CorpsePose);
}

bool ARedFactionImportedLevelActor::PlaceAuthoredBody(const FRedFactionLevelEntity& Entity)
{
    if (ARedFactionBrowserCharacter* Former = FindPlacedBody(Entity.EntityUid)) Former->Destroy();
    PlacedBodies.Remove(Entity.EntityUid);
    FString Error;
    ARedFactionBrowserCharacter* Body = ARedFactionBrowserCharacter::SpawnAuthoredBody(*this, Entity, Error);
    if (!Body)
    {
        UE_LOG(LogRedFactionAuthoredCharacters, Warning, TEXT("The body uid=%lld was not laid down: %s"),
            static_cast<long long>(Entity.EntityUid), *Error);
        return false;
    }
    PlacedBodies.Add(Entity.EntityUid, Body);
    // The entity itself is gone from the start; When_Dead counts it as dead.
    FImportedEntityCommonObject& Common = ImportedEntityCommonObjects.FindOrAdd(Entity.EntityUid);
    Common = FImportedEntityCommonObject();
    Common.LevelGeneration = GetImportedLevelGeneration();
    Common.bRetired = true;
    EnsureImportedVisibilityGeneration();
    const bool* Inactive = MissionCommonInactiveOverrides.Find(Entity.EntityUid);
    if (Inactive ? *Inactive : Entity.bInitialInactive) Body->SetPlacedBodyInactive(true);
    return true;
}

ARedFactionBrowserCharacter* ARedFactionImportedLevelActor::FindPlacedBody(const int64 Uid) const
{
    const TWeakObjectPtr<ARedFactionBrowserCharacter>* Body = PlacedBodies.Find(Uid);
    return Body ? Body->Get() : nullptr;
}

void ARedFactionImportedLevelActor::ClearPlacedBodies()
{
    const auto Bodies = MoveTemp(PlacedBodies);
    PlacedBodies.Reset();
    for (const auto& Body : Bodies)
        if (Body.Value.IsValid() && !Body.Value->IsActorBeingDestroyed()) Body.Value->Destroy();
}

void ARedFactionImportedLevelActor::EquipAuthoredCharacter(const FRedFactionLevelEntity& Entity, ARedFactionBrowserCharacter& Character)
{
    using namespace RedFactionAuthoredCharactersPrivate;
    StartAuthoredRoute(Entity.EntityUid, Character);
    for (const bool bRight : {false, true})
    {
        const FString& Item = bRight ? Entity.RightHandHolding : Entity.LeftHandHolding;
        if (!IsNamed(Item)) continue;
        if (ClutterModelsByClass.IsEmpty())
        {
            TArray<FRedFactionClutterClassDefinition> Definitions;
            FString Error;
            URedFactionImportLibrary::LoadVirtualClutterTable(this, TEXT("clutter.tbl"), Definitions, Error);
            for (const FRedFactionClutterClassDefinition& Definition : Definitions)
                ClutterModelsByClass.Add(Definition.ClassName.ToLower(), Definition.MeshFilename);
        }
        if (const FString* Model = ClutterModelsByClass.Find(Item.ToLower())) Character.HoldAuthoredItem(bRight, *Model);
        else UE_LOG(LogRedFactionAuthoredCharacters, Warning, TEXT("Nobody knows the held item '%s'."), *Item);
    }
}

bool ARedFactionImportedLevelActor::StartAuthoredRoute(const int64 Uid, ARedFactionBrowserCharacter& Character) const
{
    const FRedFactionLevelEntity* Entity = ImportedLevel.Entities.FindByPredicate(
        [Uid](const FRedFactionLevelEntity& Row) { return Row.EntityUid == Uid; });
    // Everybody else with a list only stands there until an event sends them.
    if (!Entity || Entity->RawAIModeOption != RedFactionAuthoredCharactersPrivate::WaypointModeOption) return false;
    FRedFactionMissionOrder Route;
    if (!FillImportedWaypoints(Entity->WaypointListName, Entity->WaypointMethod, Route)) return false;
    Route.bRun = Entity->bRunsWaypoints;
    Character.StartAuthoredRoute(MoveTemp(Route));
    return true;
}
