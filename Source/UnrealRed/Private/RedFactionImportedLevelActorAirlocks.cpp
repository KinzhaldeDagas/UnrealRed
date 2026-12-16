#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

namespace
{
FVector AirlockCommonPosition(const AActor* Actor)
{
    FVector Position=Actor->GetActorLocation();
    if (const auto* Character=Cast<ARedFactionBrowserCharacter>(Actor))
        Position-=FVector::UpVector*Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    return Position;
}
}

void ARedFactionImportedLevelActor::InitializeImportedAirlocks()
{
    AirlockGeneration=GetImportedLevelGeneration();
    ImportedAirlocks.SetNum(ImportedLevel.Triggers.Num());
    for (auto& Pending:ImportedAirlocks) Pending=FImportedAirlockPending();
    InitializeRedFactionRoomPressure(ImportedLevel,ImportedRoomPressurized);
}

bool ARedFactionImportedLevelActor::AdmitImportedAirlockQuery(int32 TriggerIndex, AActor* Activator,
    bool bExplicitUse, bool& bOutDelayed)
{
    bOutDelayed=false;
    if (GetNetMode()!=NM_Standalone) return true; // RF multiplayer bypasses the airlock branch.
    if (AirlockGeneration!=GetImportedLevelGeneration() || !ImportedAirlocks.IsValidIndex(TriggerIndex)) return false;
    const auto& Trigger=ImportedLevel.Triggers[TriggerIndex];
    if (Trigger.AirlockRoomUid==-1) return true;
    const int32 AirlockRoomIndex=ImportedLevel.Rooms.IndexOfByPredicate([&](const auto& Room){return Room.RoomId==Trigger.AirlockRoomUid;});
    if (AirlockRoomIndex==INDEX_NONE) return true; // Native unresolved room uses ordinary commit.
    // Only the FIRST other trigger sharing this room participates, and only its
    // first resolvable mover. A pending sibling with no mover does not block.
    for (int32 Index=0;Index<ImportedLevel.Triggers.Num();++Index)
    {
        if (Index==TriggerIndex || IsImportedTriggerRetired(Index) ||
            ImportedLevel.Triggers[Index].AirlockRoomUid!=Trigger.AirlockRoomUid) continue;
        if (MovingGeometryActor && MovingGeometryActor->GetLevelGeneration()==AirlockGeneration)
            for (int32 Link:ImportedLevel.Triggers[Index].LinkedIds)
                if (const auto* Mover=MovingGeometryActor->FindMover(int64(uint32(Link))))
                {
                    if (Mover->IsActive() || ImportedAirlocks[Index].Cycle.IsArmed()) return false;
                    break;
                }
        break;
    }
    auto& Pending=ImportedAirlocks[TriggerIndex];
    if (Pending.Cycle.IsArmed()) return false;
    const auto* Player=UGameplayStatics::GetPlayerPawn(this,0);
    if (!Player) return false; // A standalone player owner is required for RF's global-player room query.
    const FVector PlayerPosition=AirlockCommonPosition(Player);
    int32 PlayerRoom=INDEX_NONE;
    if (!FindImportedGeometryRoom(PlayerPosition,PlayerRoom)) return false;
    int32 MoverRoom=INDEX_NONE;
    if (PlayerRoom==AirlockRoomIndex && MovingGeometryActor && MovingGeometryActor->GetLevelGeneration()==AirlockGeneration)
        for (int32 Link:Trigger.LinkedIds)
            if (const auto* Mover=MovingGeometryActor->FindMover(int64(uint32(Link))))
            {
                const FVector P(Mover->RawPosition);
                const FVector World=MovingGeometryActor->GetActorTransform().TransformPosition(FVector(P.X,-P.Z,P.Y)*100.0);
                if (!FindImportedGeometryRoom(World,MoverRoom)) return false;
                if (MoverRoom!=INDEX_NONE) break;
            }
    bool bSinglePortal=false;
    const int32 Adjacent=ResolveRedFactionAirlockAdjacentRoom(ImportedLevel,AirlockRoomIndex,PlayerRoom,MoverRoom,bSinglePortal);
    const bool bCycle=bSinglePortal || (ImportedLevel.Rooms.IsValidIndex(Adjacent) &&
        ImportedLevel.Rooms[Adjacent].bOutsideRoom==ImportedRoomPressurized[AirlockRoomIndex]);
    if (!bCycle) return true;
    Pending.Cycle.Arm(static_cast<int64>(ImportedTriggerClockMilliseconds));
    Pending.Activator=Activator; Pending.bExplicitUse=bExplicitUse;
    bOutDelayed=true;
    FString Error;
    FRedFactionGlobalSoundRuntime::PlayPositionedEvent(this,31,PlayerPosition,Error);
    return true;
}

bool ARedFactionImportedLevelActor::ShouldSuppressAirlockMovers(int32 TriggerIndex) const
{
    // 5041E0 tests direct Load_Level links whose destination differs (case
    // insensitive) from the current logical name; it does not recurse events.
    for (int32 Link:ImportedLevel.Triggers[TriggerIndex].LinkedIds)
        if (const auto* Event=ImportedLevel.Events.FindByPredicate([Link](const auto& E){return E.EventUid==int64(uint32(Link));});
            Event && Event->Kind==ERedFactionLevelEventKind::LoadLevel &&
            !Event->RawStringParameter0.Equals(ImportedLevel.LogicalFileName,ESearchCase::IgnoreCase)) return true;
    return false;
}

void ARedFactionImportedLevelActor::UpdateImportedAirlocks(const int32 OnlyTriggerIndex)
{
    const int64 Generation=GetImportedLevelGeneration();
    if (!HasAuthority() || GetNetMode()!=NM_Standalone || bImportedWorldPaused || AirlockGeneration!=Generation) return;
    const int64 Now=static_cast<int64>(ImportedTriggerClockMilliseconds);
    if (OnlyTriggerIndex != INDEX_NONE && !ImportedAirlocks.IsValidIndex(OnlyTriggerIndex)) return;
    const int32 First = OnlyTriggerIndex == INDEX_NONE ? 0 : OnlyTriggerIndex;
    const int32 End = OnlyTriggerIndex == INDEX_NONE ? ImportedAirlocks.Num() : OnlyTriggerIndex+1;
    for (int32 Index=First;Index<End;++Index)
    {
        if (IsImportedTriggerRetired(Index)) continue;
        auto& Pending=ImportedAirlocks[Index];
        const int64 Before=Pending.Cycle.PressureDeadline;
        const bool bReady=Pending.Cycle.Step(Now);
        if (Before<0 && Pending.Cycle.PressureDeadline>=0) Pending.SkipAttachmentFrame=GFrameCounter;
        if (!bReady) continue;
        const int32 RoomUid=ImportedLevel.Triggers[Index].AirlockRoomUid;
        const int32 AirlockRoomIndex=ImportedLevel.Rooms.IndexOfByPredicate([RoomUid](const auto& R){return R.RoomId==RoomUid;});
        if (ImportedRoomPressurized.IsValidIndex(AirlockRoomIndex)) ImportedRoomPressurized[AirlockRoomIndex]=!ImportedRoomPressurized[AirlockRoomIndex];
        const int32 Interaction=SceneInteractions.IndexOfByPredicate([Index](const auto& I){return I.SourceTriggerIndex==Index;});
        // RF attempts commit after changing room pressure, without rerunning
        // geometry, InsideTime, life, forward-disable or cooldown admission.
        ActivateImportedTriggerMissionLinks(Interaction,Pending.Activator.Get(),Pending.bExplicitUse,false,true,ShouldSuppressAirlockMovers(Index));
        if (Generation!=GetImportedLevelGeneration() || IsActorBeingDestroyed()) return;
        ImportedAirlocks[Index]=FImportedAirlockPending();
    }
}
