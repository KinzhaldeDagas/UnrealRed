#include "RedFactionImportedLevelActor.h"
#include "RedFactionOriginalAIRoute.h"
#include "RedFactionOriginalAIGoto.h"
#include "RedFactionNativeConstructorRoom.h"
#include "RedFactionPushRegion.h"
#include "RedFactionNativeMissionImportLease.h"
#include "RedFactionNativeGeometryShapeSweep.h"
#include "RedFactionNativeGeometryScene.h"
#include "RedFactionNativeGeometryWorldContacts.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionMovingGeometryActor.h"
#include "Components/PrimitiveComponent.h"

TSharedPtr<FRedFactionOriginalAINavigationScene> ARedFactionImportedLevelActor::GetOriginalAINavigationScene(
    FString& OutError) const
{
    if (!IsImportedRuntimeGeometryPublished())
    {
        OutError = TEXT("Original AI navigation requires the published imported level.");
        return nullptr;
    }
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Epoch = GetImportedRuntimeGeometryPublicationEpoch();
    if (OriginalAINavigationScene.IsValid() && OriginalAINavigationScene->IsInitialized() && OriginalAINavigationGeneration == Generation &&
        OriginalAINavigationPublicationEpoch == Epoch)
    {
        OutError.Reset();
        return OriginalAINavigationScene;
    }
    auto NewScene = MakeShared<FRedFactionOriginalAINavigationScene>();
    if (!NewScene->Initialize(MakeArrayView(ImportedLevel.NavigationPoints), OutError))
    {
        OriginalAINavigationScene.Reset();
        return nullptr;
    }
    OriginalAINavigationScene = MoveTemp(NewScene);
    OriginalAINavigationGeneration = Generation;
    OriginalAINavigationPublicationEpoch = Epoch;
    OutError.Reset();
    return OriginalAINavigationScene;
}

bool ARedFactionImportedLevelActor::IsImportedRuntimeGeometryPublished() const
{
    // The retained owner may only reconcile a published, committed generation.
    // In particular a failed replay must not expose a partial result as current.
    if (!bRuntimeGeometryPublished || !bImportedLevelReadyForNetworkGameplay ||
        RuntimeGeometryLevelGeneration <= 0 ||
        RuntimeGeometryLevelGeneration != GetImportedLevelGeneration() ||
        !CanApplyReplicatedImportedLevelOverlays() ||
        bReplayingUnrealGeoOperations || bApplyingReplicatedUnrealGeoHistory ||
        (GetNetMode() == NM_Client &&
            (bPendingReplicatedUnrealGeoHistory || bPendingReplicatedGlassBreakHistory)) ||
        IsActorBeingDestroyed())
    {
        return false;
    }
    // Raw RF planes and contact response assume a positive uniform frame.
    // Reject unsupported scaling instead of inventing a normal rescaling rule.
    const FVector Scale = GetActorTransform().GetScale3D();
    if (Scale.ContainsNaN() || Scale.X <= 0.0 ||
        Scale.X != Scale.Y || Scale.X != Scale.Z)
    {
        return false;
    }
    return true;
}

bool ARedFactionImportedLevelActor::EnsureImportedRuntimeGeometry() const
{
    if (!IsImportedRuntimeGeometryPublished()) return false;
    FString Error;
    return RuntimeGeometry.Refresh(ImportedLevel, UnrealGeoTopologySnapshot, Error);
}

bool ARedFactionImportedLevelActor::FindImportedGeometryRoom(
    const FVector& WorldPoint, int32& OutRoom) const
{
    OutRoom = INDEX_NONE;
    if (WorldPoint.ContainsNaN() || !EnsureImportedRuntimeGeometry()) return false;
    OutRoom = RuntimeGeometry.FindRoom(GetActorTransform().InverseTransformPosition(WorldPoint));
    return true;
}

bool ARedFactionImportedLevelActor::ResolveImportedGeometryRoom(
    int32 PriorRoom, const FVector& PreviousWorldPoint,
    const FVector& WorldPoint, int32& OutRoom) const
{
    OutRoom = INDEX_NONE;
    if (PreviousWorldPoint.ContainsNaN() || WorldPoint.ContainsNaN() ||
        !EnsureImportedRuntimeGeometry()) return false;
    const FTransform Transform = GetActorTransform();
    OutRoom = RuntimeGeometry.ResolveRoom(PriorRoom,
        Transform.InverseTransformPosition(PreviousWorldPoint),
        Transform.InverseTransformPosition(WorldPoint));
    return true;
}

bool ARedFactionImportedLevelActor::TraceImportedParticleGeometry(
    int32& InOutRoomIndex, const FVector& WorldStart, const FVector& WorldEnd,
    bool bLiquidEligible, FRedFactionRuntimeGeometryHit& OutHit) const
{
    OutHit = FRedFactionRuntimeGeometryHit();
    if (WorldStart.ContainsNaN() || WorldEnd.ContainsNaN() ||
        !EnsureImportedRuntimeGeometry()) return false;
    const FTransform Transform = GetActorTransform();
    if (!RuntimeGeometry.TraceParticle(InOutRoomIndex,
            Transform.InverseTransformPosition(WorldStart),
            Transform.InverseTransformPosition(WorldEnd), bLiquidEligible, OutHit)) return false;
    OutHit.Normal = Transform.TransformVectorNoScale(OutHit.Normal);
    return true;
}

bool ARedFactionImportedLevelActor::QueryImportedAISphereClearance(
    const FVector& WorldStart, const FVector& WorldEnd,
    const float WorldRadiusCM, bool& OutClear) const
{
    OutClear = false;
    if (WorldStart.ContainsNaN() || WorldEnd.ContainsNaN() ||
        !FMath::IsFinite(WorldRadiusCM) || !EnsureImportedRuntimeGeometry()) return false;
    const FTransform Transform = GetActorTransform();
    // EnsureImportedRuntimeGeometry admits only a positive uniform frame.
    const float LocalRadiusCM = static_cast<float>(WorldRadiusCM / Transform.GetScale3D().X);
    return RuntimeGeometry.IsAISphereClear(Transform.InverseTransformPosition(WorldStart),
        Transform.InverseTransformPosition(WorldEnd), LocalRadiusCM, OutClear);
}

bool ARedFactionImportedLevelActor::TraceImportedWeaponDropSphere(
    const FVector& WorldStart, const FVector& WorldEnd, const float WorldRadiusCM,
    FRedFactionRuntimeGeometrySphereContact& OutContact) const
{
    OutContact = FRedFactionRuntimeGeometrySphereContact();
    if (WorldStart.ContainsNaN() || WorldEnd.ContainsNaN() ||
        !FMath::IsFinite(WorldRadiusCM) || !EnsureImportedRuntimeGeometry()) return false;
    const FTransform Transform = GetActorTransform();
    const float LocalRadiusCM = static_cast<float>(WorldRadiusCM / Transform.GetScale3D().X);
    if (!RuntimeGeometry.TraceWeaponDropSphere(Transform.InverseTransformPosition(WorldStart),
        Transform.InverseTransformPosition(WorldEnd), LocalRadiusCM, OutContact)) return false;
    if (OutContact.HitCount > 0)
    {
        OutContact.Position = Transform.TransformPosition(OutContact.Position);
        OutContact.Normal = Transform.TransformVectorNoScale(OutContact.Normal);
    }
    return true;
}

bool ARedFactionImportedLevelActor::ResolveWeaponDropSupportFromHostFloor(
    const UPrimitiveComponent* FloorComponent, bool& OutHasSupportObject) const
{
    OutHasSupportObject = false;
    if (!IsImportedRuntimeGeometryPublished() || !IsValid(FloorComponent) ||
        FloorComponent->GetWorld() != GetWorld()) return false;
    if (FloorComponent == ProceduralMeshComponent.Get() ||
        FloorComponent == LiquidCollisionComponent.Get()) return true;
    const AActor* FloorActor = FloorComponent->GetOwner();
    if (!IsValid(FloorActor) || FloorActor->IsActorBeingDestroyed()) return false;
    // 4D9960 distinguishes world solid from a resolved common support object.
    // Full native ground/body physics remains a separate owner; only retained,
    // current common identities can supply this host movement-floor snapshot.
    for (const auto& Entry : ImportedClutterCommonObjects)
    {
        const auto& Common = Entry.Value;
        if (Common.Actor.Get() == FloorActor && Common.LevelGeneration == GetImportedLevelGeneration() &&
            !Common.bRetired && !Common.bPendingRemoval)
        {
            OutHasSupportObject = true;
            return true;
        }
    }
    for (const auto& Entry : ImportedEntityCommonObjects)
    {
        const auto& Common = Entry.Value;
        if (Common.Character.Get() == FloorActor && Common.LevelGeneration == GetImportedLevelGeneration() &&
            !Common.bRetired && !Common.bPendingRemoval && !Common.bSuspended)
        {
            OutHasSupportObject = true;
            return true;
        }
    }
    return false;
}

bool ARedFactionImportedLevelActor::QueryImportedNativePickupObstruction(
    const FVector& WorldStart, const FVector& WorldEnd, bool& OutObstructed, FString& OutError) const
{
    OutObstructed = false;
    if (WorldStart.ContainsNaN() || WorldEnd.ContainsNaN() || !IsImportedRuntimeGeometryPublished())
    { OutError = TEXT("Native pickup LOS requires finite points and published level geometry."); return false; }
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform Frame = GetActorTransform();
    const auto* Moving = MovingGeometryActor.Get();
    const auto Current = [this, Generation, Publication, Frame, Moving]()
    {
        return IsImportedRuntimeGeometryPublished() && GetImportedLevelGeneration() == Generation &&
            GetImportedRuntimeGeometryPublicationEpoch() == Publication && GetActorTransform().Equals(Frame, 0.0) &&
            MovingGeometryActor.Get() == Moving;
    };
    bool bHit = false;
    if (Moving)
    {
        if (!IsValid(Moving) || !Moving->GetActorTransform().Equals(Frame, 0.0) ||
            !Moving->QueryNativePickupSegmentObstruction(WorldStart, WorldEnd, Generation, bHit, OutError) || !Current()) return false;
        if (bHit) { OutObstructed = true; OutError.Reset(); return true; }
    }
    else if (!ImportedLevel.MovingSolids.IsEmpty())
    { OutError = TEXT("Native pickup LOS has authored type9 solids without a current provider."); return false; }
    if (!EnsureImportedRuntimeGeometry() || !Current() ||
        !RuntimeGeometry.QueryPickupSegmentObstruction(Frame.InverseTransformPosition(WorldStart),
            Frame.InverseTransformPosition(WorldEnd), bHit) || !Current())
    { OutError = TEXT("The committed native world pickup query provider is unavailable."); return false; }
    OutObstructed = bHit;
    OutError.Reset();
    return true;
}

bool ARedFactionImportedLevelActor::QueryImportedNativeRoomAtWorldPoint(const FVector& Point,int32& OutRoom) const
{
    OutRoom=INDEX_NONE;
    if(Point.ContainsNaN() || !EnsureImportedRuntimeGeometry())return false;
    const int64 Gen=GetImportedLevelGeneration();const uint64 Pub=GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform Frame=GetActorTransform();const FVector P=Frame.InverseTransformPosition(Point)/100.0;
    int32 Room=INDEX_NONE;
    if(!RuntimeGeometry.QueryNativeRoomRF(FVector3f(P.X,P.Z,-P.Y),Room) || !IsImportedRuntimeGeometryPublished() ||
        GetImportedLevelGeneration()!=Gen || GetImportedRuntimeGeometryPublicationEpoch()!=Pub || !GetActorTransform().Equals(Frame,0.0))return false;
    OutRoom=Room;return true;
}

bool ARedFactionImportedLevelActor::QueryImportedOriginalAIAcquisitionGeometry(
    const FVector& WorldStart, const FVector& WorldEnd, int32& OutStartRoom, int32& OutEndRoom,
    bool& OutObstructed, FString& OutError) const
{
    OutStartRoom = OutEndRoom = INDEX_NONE;
    OutObstructed = false;
    if (WorldStart.ContainsNaN() || WorldEnd.ContainsNaN() || !EnsureImportedRuntimeGeometry())
    { OutError = TEXT("Original acquisition requires current geometry and finite host pose endpoints."); return false; }
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform Frame = GetActorTransform();
    const auto Current = [&]() { return IsImportedRuntimeGeometryPublished() &&
        GetImportedLevelGeneration() == Generation && GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
        GetActorTransform().Equals(Frame, 0.0); };
    const auto Raw = [&](const FVector& World)
    {
        const FVector Local = Frame.InverseTransformPosition(World) / 100.0;
        return FVector3f(Local.X, Local.Z, -Local.Y);
    };
    const FVector3f Start = Raw(WorldStart), End = Raw(WorldEnd);
    int32 StartRoom = INDEX_NONE, EndRoom = INDEX_NONE;
    bool Blocked = false;
    // Point ownership uses the native BSP/room query, without a nearest-room
    // fallback. Known NULL is a value, not missing geometry or ROOM+352.
    if (!RuntimeGeometry.QueryNativeRoomRF(Start, StartRoom) || !Current() ||
        !RuntimeGeometry.QueryNativeRoomRF(End, EndRoom) || !Current() ||
        !QueryImportedNativeAISightObstructionRF(Start, End, Blocked, OutError) || !Current())
    {
        if (OutError.IsEmpty()) OutError = TEXT("Native acquisition room/sight provider changed or is unavailable.");
        return false;
    }
    OutStartRoom = StartRoom; OutEndRoom = EndRoom; OutObstructed = Blocked;
    OutError.Reset(); return true;
}

bool ARedFactionImportedLevelActor::QueryImportedNativeMode12CoverRF(
    const FVector3f& Start, const FVector3f& End, bool& Blocked, FString& Error) const
{
    return QueryNativeAIObstructionRF(Start, End, 17, Blocked, Error);
}

bool ARedFactionImportedLevelActor::QueryImportedNativeAISightObstructionRF(
    const FVector3f& Start, const FVector3f& End, bool& Blocked, FString& Error) const
{
    return QueryNativeAIObstructionRF(Start, End, 3, Blocked, Error);
}

bool ARedFactionImportedLevelActor::QueryImportedProbeGeometryRF(
    const FVector3f& Start, const FVector3f& End, uint32 Mask, bool& Blocked, FString& Error) const
{
    if (Mask != 0x21 && Mask != 0x27) return false;
    return QueryNativeAIObstructionRF(Start, End, Mask, Blocked, Error);
}

bool ARedFactionImportedLevelActor::QueryNativeAIObstructionRF(
    const FVector3f& RawStart, const FVector3f& RawEnd, uint32 Mask, bool& OutObstructed, FString& OutError) const
{
    OutObstructed = false;
    if (RawStart.ContainsNaN() || RawEnd.ContainsNaN() || (RawEnd - RawStart).ContainsNaN() ||
        !IsImportedRuntimeGeometryPublished())
    { OutError = TEXT("Native sight requires finite RF points and published level geometry."); return false; }
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform Frame = GetActorTransform();
    const auto* Moving = MovingGeometryActor.Get();
    const auto Current = [this, Generation, Publication, Frame, Moving]()
    {
        return IsImportedRuntimeGeometryPublished() && GetImportedLevelGeneration() == Generation &&
            GetImportedRuntimeGeometryPublicationEpoch() == Publication && GetActorTransform().Equals(Frame, 0.0) &&
            MovingGeometryActor.Get() == Moving;
    };
    bool bHit = false;
    if (Moving)
    {
        if (!IsValid(Moving) || !Moving->GetActorTransform().Equals(Frame, 0.0) ||
            !(Mask != 3 ? Moving->QueryNativeMode12CoverRF(RawStart, RawEnd, Generation, bHit, OutError, Mask) :
                Moving->QueryNativeAISightSegmentObstructionRF(RawStart, RawEnd, Generation, bHit, OutError)) || !Current())
            return false;
        if (bHit) { OutObstructed = true; OutError.Reset(); return true; }
    }
    else if (!ImportedLevel.MovingSolids.IsEmpty())
    { OutError = TEXT("Native sight has authored type9 solids without a current provider."); return false; }
    if (!EnsureImportedRuntimeGeometry() || !Current()) return false;
    if (Mask != 3)
    {
        TSharedPtr<const FRedFactionNativeGeometryScene> Scene;
        if (!RuntimeGeometry.CaptureNativeScene(Scene) || !Current() ||
            !QueryRedFactionMode12Cover(Scene, RawStart, RawEnd, bHit, OutError, Mask) || !Current()) return false;
    }
    else if (!RuntimeGeometry.QueryNativeAISightSegmentObstructionRF(RawStart, RawEnd, bHit) || !Current())
    { OutError = TEXT("The committed native world sight query provider is unavailable."); return false; }
    OutObstructed = bHit;
    OutError.Reset();
    return true;
}

//4B7E00(type0,NULL initial room) ->517060(priorNULL) ->532BA0.
//The query is an owned constructor value: later GeoMod cannot retroactively
//change a committed4BC210 cache or resurrect a rejected native allocation.
bool ARedFactionImportedLevelActor::CaptureNativeConstructorRoomReceipt(
    const int32 SerializedOrdinal, const FRedFactionLevelEntity& SourceEntity,
    TSharedPtr<const FRedFactionNativeConstructorRoomReceipt>& OutReceipt, FString& OutError) const
{
    const auto Import = CaptureNativeMissionImportLease();
    const TWeakObjectPtr<UWorld> World = GetWorld();
    auto* Instance = World.IsValid() ? World->GetGameInstance() : nullptr;
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const int64 TopologyGeneration = GetUnrealGeoTopologyGeneration(), TopologyHash = GetUnrealGeoTopologyHash();
    FVector3f Raw;
    const auto Current = [&]()
    {
        const UWorld* ActualWorld = GetWorld();
        return World.IsValid() && !World->bIsTearingDown && ActualWorld == World.Get() &&
            !IsActorBeingDestroyed() && IsImportedRuntimeGeometryPublished() &&
            GetImportedLevelGeneration() == Generation && GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            GetUnrealGeoTopologyGeneration() == TopologyGeneration && GetUnrealGeoTopologyHash() == TopologyHash &&
            Import && CaptureNativeMissionImportLease().Get() == Import.Get() && Install.IsValid() &&
            Import->SourceIdentity.SubsystemIdentity == reinterpret_cast<UPTRINT>(Install.Get()) &&
            Import->SourceIdentity.Generation == Install->GetVirtualFileSourceGeneration();
    };
    if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current() ||
        !ImportedLevel.Entities.IsValidIndex(SerializedOrdinal) || SourceEntity.EntityUid == 0 ||
        ImportedLevel.Entities[SerializedOrdinal].EntityUid != SourceEntity.EntityUid ||
        ImportedLevel.Entities[SerializedOrdinal].ClassName != SourceEntity.ClassName ||
        ImportedLevel.Entities[SerializedOrdinal].ScriptName != SourceEntity.ScriptName ||
        !TryDecodeRedFactionGotoRawPosition(SourceEntity.Position, Raw))
    { OutError = TEXT("The native constructor room query has no current exact serialized source row."); return false; }
    FVector3f RowRaw;
    if (!TryDecodeRedFactionGotoRawPosition(ImportedLevel.Entities[SerializedOrdinal].Position, RowRaw) ||
        FMemory::Memcmp(&Raw, &RowRaw, sizeof(Raw)) != 0)
    { OutError = TEXT("The native constructor room point does not match its serialized row."); return false; }
    auto Receipt = MakeShared<FRedFactionNativeConstructorRoomReceipt>();
    Receipt->World = World; Receipt->Level = const_cast<ARedFactionImportedLevelActor*>(this);
    Receipt->Install = Install; Receipt->ImportLease = Import; Receipt->SourceIdentity = Import->SourceIdentity;
    Receipt->Generation = Generation; Receipt->PublicationEpoch = Publication;
    Receipt->SourceOrdinal = SerializedOrdinal; Receipt->SourceUid = SourceEntity.EntityUid;
    Receipt->ClassName = SourceEntity.ClassName; Receipt->ScriptName = SourceEntity.ScriptName;
    Receipt->LogicalLevelFileName = ImportedLevel.LogicalFileName; Receipt->InitialPositionRF = Raw;
    Receipt->TopologyGenerationAtQuery = TopologyGeneration; Receipt->TopologyHashAtQuery = TopologyHash;
    const auto* Game = World->GetGameState<ARedFactionMultiplayerGameState>();
    if (Instance && Instance->GetLocalPlayers().Num() <= 1)
    {
        if (Game && Game->IsLocalMultiplayerSession()) { Receipt->bNativeMultiplayerKnown = true; Receipt->NativeMultiplayerMode = 1; }
        else if (GetNetMode() == NM_Standalone) { Receipt->bNativeMultiplayerKnown = true; Receipt->NativeMultiplayerMode = 0; }
    }
    //A ready retained world scene proves the world-solid provider exists;
    //an empty room array is not evidence of a NULL world-solid pointer.
    TSharedPtr<const FRedFactionNativeGeometryScene> Scene;
    if (!EnsureImportedRuntimeGeometry() || !Current() || !RuntimeGeometry.CaptureNativeScene(Scene) || !Scene ||
        !RuntimeGeometry.QueryNativeRoomRF(Raw, Receipt->RoomIndex) || !Current())
    { OutError = TEXT("The native raw room query is unavailable or outside its supported arithmetic domain."); return false; }
    Receipt->bWorldSolidPresenceKnown = true; Receipt->bNativeWorldSolidPresent = true; Receipt->bRoomKnown = true;
    if (Receipt->RoomIndex == INDEX_NONE && !Receipt->bNativeMultiplayerKnown)
    { OutError = TEXT("A native NULL-room constructor result requires its actual multiplayer mode."); return false; }
    Receipt->bNativeRejected = Receipt->RoomIndex == INDEX_NONE && Receipt->NativeMultiplayerMode == 0;
    if (!IsNativeConstructorRoomReceiptCurrent(*Receipt) || !Current())
    { OutError = TEXT("The native constructor room source changed before receipt publication."); return false; }
    OutReceipt = MoveTemp(Receipt); OutError.Reset(); return true;
}

bool ARedFactionImportedLevelActor::IsNativeConstructorRoomReceiptCurrent(
    const FRedFactionNativeConstructorRoomReceipt& R) const
{
    const auto World = R.World;
    const auto Import = R.ImportLease;
    const auto Install = R.Install;
    const auto Pure = [&]()
    {
        return World.IsValid() && !World->bIsTearingDown && R.Level.Get() == this &&
            !IsActorBeingDestroyed() && GetImportedLevelGeneration() == R.Generation &&
            GetImportedRuntimeGeometryPublicationEpoch() == R.PublicationEpoch &&
            CaptureNativeMissionImportLease().Get() == Import.Get() && Import &&
            R.SourceIdentity.Matches(Import->SourceIdentity) && Install.IsValid() &&
            R.SourceIdentity.SubsystemIdentity == reinterpret_cast<UPTRINT>(Install.Get()) &&
            R.SourceIdentity.Generation == Install->GetVirtualFileSourceGeneration() &&
            ImportedLevel.LogicalFileName == R.LogicalLevelFileName &&
            ImportedLevel.Entities.IsValidIndex(R.SourceOrdinal) &&
            ImportedLevel.Entities[R.SourceOrdinal].EntityUid == R.SourceUid &&
            ImportedLevel.Entities[R.SourceOrdinal].ClassName == R.ClassName &&
            ImportedLevel.Entities[R.SourceOrdinal].ScriptName == R.ScriptName &&
            R.bWorldSolidPresenceKnown && R.bRoomKnown;
    };
    if (!Pure()) return false;
    const UWorld* ActualWorld = GetWorld();
    if (ActualWorld != World.Get() || !IsImportedRuntimeGeometryPublished() || !IsNativeMissionImportSourceCurrent() || !Pure()) return false;
    FVector3f CurrentPoint;
    return TryDecodeRedFactionGotoRawPosition(ImportedLevel.Entities[R.SourceOrdinal].Position, CurrentPoint) &&
        FMemory::Memcmp(&CurrentPoint, &R.InitialPositionRF, sizeof(CurrentPoint)) == 0 && Pure();
}

ERedFactionNativeGeometrySweepStatus ARedFactionImportedLevelActor::QueryImportedNativeShapeRF(
    const FRedFactionNativeGeometryShapeSweepInput& Input,
    FRedFactionNativeGeometryShapeSweepResult& InOutResult, FString& OutError) const
{
    using EStatus = ERedFactionNativeGeometrySweepStatus;
    const auto Import = CaptureNativeMissionImportLease();
    const TWeakObjectPtr<UWorld> ExpectedWorld = GetWorld();
    auto* Instance = ExpectedWorld.IsValid() ? ExpectedWorld->GetGameInstance() : nullptr;
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const int64 TopologyGeneration = GetUnrealGeoTopologyGeneration(), TopologyHash = GetUnrealGeoTopologyHash();
    const FTransform Frame = GetActorTransform();
    auto* const MovingRaw = MovingGeometryActor.Get();
    const TWeakObjectPtr<ARedFactionMovingGeometryActor> Moving = MovingRaw;
    const uint64 MovingRevision = Moving.IsValid() ? Moving->GetNativeQueryRevision() : 0;
    const auto Current = [&]()
    {
        const UWorld* ActualWorld = GetWorld();
        return ExpectedWorld.IsValid() && !ExpectedWorld->bIsTearingDown && ActualWorld == ExpectedWorld.Get() &&
            !IsActorBeingDestroyed() && IsImportedRuntimeGeometryPublished() &&
            GetImportedLevelGeneration() == Generation && GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            GetUnrealGeoTopologyGeneration() == TopologyGeneration && GetUnrealGeoTopologyHash() == TopologyHash &&
            GetActorTransform().Equals(Frame, 0.0) && CaptureNativeMissionImportLease().Get() == Import.Get() &&
            MovingGeometryActor.Get() == MovingRaw &&
            (!MovingRaw || (Moving.IsValid() && Moving.Get() == MovingRaw && !Moving->IsActorBeingDestroyed() &&
                Moving->GetNativeQueryRevision() == MovingRevision)) &&
            Import && Install.IsValid() && Import->SourceIdentity.SubsystemIdentity == reinterpret_cast<UPTRINT>(Install.Get()) &&
            Import->SourceIdentity.Generation == Install->GetVirtualFileSourceGeneration();
    };
    if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current())
    { OutError = TEXT("The native shape query has no current source/world cohort."); return EStatus::Unavailable; }
    if (Input.Spheres.IsEmpty())
    {
        FRedFactionNativeGeometryFaceCache EmptyCache;
        FRedFactionNativeGeometryShapeSweepResult Pending = InOutResult;
        TArray<FRedFactionNativeGeometryMoverSweepFrame> NoMovers;
        const auto Status = TraceRedFactionNativeGeometryShape(Input, MakeArrayView(NoMovers), nullptr, EmptyCache, Pending, OutError);
        ClearRedFactionNativeGeometryFaceCache(EmptyCache);
        if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current()) return EStatus::OwnerChanged;
        if (Status == EStatus::Ready) InOutResult = MoveTemp(Pending);
        return Status;
    }
    TArray<FRedFactionNativeGeometryMoverSweepFrame> Movers;
    if (Moving.IsValid())
    {
        if (!Moving->GetActorTransform().Equals(Frame, 0.0) || !Moving->CaptureNativeShapeSweepFramesRF(Generation, Movers, OutError) || !Current())
            return EStatus::Unavailable;
    }
    else if (!ImportedLevel.MovingSolids.IsEmpty())
    { OutError = TEXT("Native shape query has type9 source instances without a current provider."); return EStatus::Unavailable; }
    TSharedPtr<const FRedFactionNativeGeometryScene> World;
    if (!EnsureImportedRuntimeGeometry() || !Current() || !RuntimeGeometry.CaptureNativeScene(World) || !Current())
    { OutError = TEXT("The current native world shape-query snapshot is unavailable."); return EStatus::Unavailable; }
    FRedFactionNativeGeometryFaceCache Cache;
    FRedFactionNativeGeometryShapeSweepResult Pending = InOutResult;
    const auto Status = TraceRedFactionNativeGeometryShape(Input, MakeArrayView(Movers), World, Cache, Pending, OutError);
    //The native helper clears its request cache; all ownership paths also
    //release the strong snapshot faces on a rejected/failed host query.
    ClearRedFactionNativeGeometryFaceCache(Cache);
    if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current())
    { OutError = TEXT("The native shape query changed source or topology before publication."); return EStatus::OwnerChanged; }
    if (Status != EStatus::Ready) return Status;
    InOutResult = MoveTemp(Pending); OutError.Reset(); return EStatus::Ready;
}

ERedFactionNativeGeometrySweepStatus ARedFactionImportedLevelActor::QueryImportedNativeWorldContactsRF(
    const FRedFactionNativeGeometryWorldContactInput& Input,
    FRedFactionNativeGeometryWorldContactResult& InOutResult, FString& OutError) const
{
    using EStatus = ERedFactionNativeGeometrySweepStatus;
    const auto Import = CaptureNativeMissionImportLease();
    const TWeakObjectPtr<UWorld> ExpectedWorld = GetWorld();
    auto* Instance = ExpectedWorld.IsValid() ? ExpectedWorld->GetGameInstance() : nullptr;
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const int64 Generation = GetImportedLevelGeneration();
    const uint64 Publication = GetImportedRuntimeGeometryPublicationEpoch();
    const int64 TopologyGeneration = GetUnrealGeoTopologyGeneration(), TopologyHash = GetUnrealGeoTopologyHash();
    const FTransform Frame = GetActorTransform();
    auto* const MovingRaw = MovingGeometryActor.Get();
    const TWeakObjectPtr<ARedFactionMovingGeometryActor> Moving = MovingRaw;
    const uint64 MovingRevision = Moving.IsValid() ? Moving->GetNativeQueryRevision() : 0;
    const auto Current = [&]()
    {
        const UWorld* ActualWorld = GetWorld();
        return ExpectedWorld.IsValid() && !ExpectedWorld->bIsTearingDown && ActualWorld == ExpectedWorld.Get() &&
            !IsActorBeingDestroyed() && IsImportedRuntimeGeometryPublished() &&
            GetImportedLevelGeneration() == Generation && GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            GetUnrealGeoTopologyGeneration() == TopologyGeneration && GetUnrealGeoTopologyHash() == TopologyHash &&
            GetActorTransform().Equals(Frame, 0.0) && CaptureNativeMissionImportLease().Get() == Import.Get() &&
            MovingGeometryActor.Get() == MovingRaw &&
            (!MovingRaw || (Moving.IsValid() && Moving.Get() == MovingRaw && !Moving->IsActorBeingDestroyed() &&
                Moving->GetNativeQueryRevision() == MovingRevision)) &&
            Import && Install.IsValid() && Import->SourceIdentity.SubsystemIdentity == reinterpret_cast<UPTRINT>(Install.Get()) &&
            Import->SourceIdentity.Generation == Install->GetVirtualFileSourceGeneration();
    };
    if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current())
    { OutError = TEXT("The continuous native contact query has no current source/world cohort."); return EStatus::Unavailable; }
    FRedFactionNativeGeometryWorldContactResult Pending = InOutResult;
    FRedFactionNativeGeometryFaceCache Cache;
    //The leaf's known-clear424&10 gate does not consume solid/mover resources.
    if ((Input.PhysicsFlagsKnownMask & 0x10u) && !(Input.PhysicsFlags424 & 0x10u))
    {
        const TArray<FRedFactionNativeGeometryWorldContactMover> NoMovers;
        const FRedFactionNativeGeometryWorldContactSolid NoWorld;
        const auto Status = TraceRedFactionNativeGeometryWorldContacts(Input, MakeArrayView(NoMovers), NoWorld, Cache, Pending, OutError);
        if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current()) return EStatus::OwnerChanged;
        if (Status == EStatus::Ready) InOutResult = MoveTemp(Pending);
        return Status;
    }
    TArray<FRedFactionNativeGeometryWorldContactMover> Movers;
    if (Moving.IsValid())
    {
        if (!Moving->GetActorTransform().Equals(Frame, 0.0) ||
            !Moving->CaptureNativeWorldContactFramesRF(Generation, Movers, OutError) || !Current())
            return EStatus::Unavailable;
    }
    else if (!ImportedLevel.MovingSolids.IsEmpty())
    { OutError = TEXT("Continuous native contacts have type9 source instances without a current cohort."); return EStatus::Unavailable; }
    if (Input.bSourceKnown && Input.Spheres.IsEmpty() && Movers.IsEmpty())
    {
        //An independently captured empty mover cohort and zero runtime
        //spheres perform no static-solid query or cache build in4D36F0.
        const FRedFactionNativeGeometryWorldContactSolid NoWorld;
        const auto Status = TraceRedFactionNativeGeometryWorldContacts(Input, MakeArrayView(Movers), NoWorld, Cache, Pending, OutError);
        if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current()) return EStatus::OwnerChanged;
        if (Status == EStatus::Ready) InOutResult = MoveTemp(Pending);
        return Status;
    }
    FRedFactionNativeGeometryWorldContactSolid World;
    if (!EnsureImportedRuntimeGeometry() || !Current() || !RuntimeGeometry.CaptureNativeScene(World.Scene) || !Current())
    { OutError = TEXT("The continuous native world snapshot is unavailable."); return EStatus::Unavailable; }
    //Native bitmap handles/material cache and face pointers have independent
    //owners. Missing metadata remains unknown even when geometry completes.
    const auto Status = TraceRedFactionNativeGeometryWorldContacts(Input, MakeArrayView(Movers), World, Cache, Pending, OutError);
    ClearRedFactionNativeGeometryFaceCache(Cache);
    if (!Current() || !IsNativeMissionImportSourceCurrent() || !Current())
    { OutError = TEXT("The continuous contact source/topology changed before publication."); return EStatus::OwnerChanged; }
    //4D36F0's stored-bounds prefix can complete before a later missing operand.
    //Only the original source/pose owner may observe that prefix.
    if (Status == EStatus::Ready || Pending.bBoundsChanged) InOutResult = MoveTemp(Pending);
    return Status;
}

ERedFactionNativePushRegionStatus ARedFactionImportedLevelActor::QueryImportedNativePushRegionFlag40RF(
    const FVector3f& PointRF,bool& OutContains,FString& OutError) const
{
    const auto HeldImport=CaptureNativeMissionImportLease();
    const TWeakObjectPtr<UWorld> HeldWorld=GetWorld();
    auto* Instance=HeldWorld.IsValid()?HeldWorld->GetGameInstance():nullptr;
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install=Instance?Instance->GetSubsystem<URedFactionInstallSubsystem>():nullptr;
    const int64 HeldGeneration=GetImportedLevelGeneration();
    const uint64 HeldPublication=GetImportedRuntimeGeometryPublicationEpoch();
    const int64 HeldRevision=RuntimeMissionStatePayload.StateRevision;
    const auto Pure=[&]()
    {
        return HeldWorld.IsValid() && !HeldWorld->bIsTearingDown && GetWorld()==HeldWorld.Get() &&
            !IsActorBeingDestroyed() && GetImportedLevelGeneration()==HeldGeneration &&
            GetImportedRuntimeGeometryPublicationEpoch()==HeldPublication &&
            RuntimeMissionStatePayload.StateRevision==HeldRevision && HeldImport &&
            CaptureNativeMissionImportLease().Get()==HeldImport.Get() && Install.IsValid() &&
            HeldImport->SourceIdentity.SubsystemIdentity==reinterpret_cast<UPTRINT>(Install.Get()) &&
            HeldImport->SourceIdentity.Generation==Install->GetVirtualFileSourceGeneration();
    };
    const auto Ready=[&]()
    {return IsImportedRuntimeGeometryPublished() && IsRuntimePushRegionStateReady() && ValidateRuntimeMissionStates();};
    if (!Pure()) {OutError=TEXT("The native push-region source owner is not current.");return ERedFactionNativePushRegionStatus::OwnerChanged;}
    const bool Available=Ready() && IsNativeMissionImportSourceCurrent();
    if (!Pure()) {OutError=TEXT("The native push-region source/revision changed during admission.");return ERedFactionNativePushRegionStatus::OwnerChanged;}
    if (!Available) {OutError=TEXT("The native push-region runtime state is unavailable.");return ERedFactionNativePushRegionStatus::Unavailable;}
    //Source callbacks may change readiness without replacing the source owner.
    const bool CurrentReady=Ready();
    if (!Pure())return ERedFactionNativePushRegionStatus::OwnerChanged;
    if (!CurrentReady) {OutError=TEXT("The native push-region state lost readiness.");return ERedFactionNativePushRegionStatus::Unavailable;}
    bool Pending=false;
    const auto Status=QueryRedFactionPushRegionFlag40RF(MakeArrayView(ImportedLevel.PushRegions),PointRF,Pending,OutError);
    const bool AfterReady=Ready();
    if (!Pure()) {OutError=TEXT("The native push-region owner changed before publication.");return ERedFactionNativePushRegionStatus::OwnerChanged;}
    if (!AfterReady) {OutError=TEXT("The native push-region state is no longer available.");return ERedFactionNativePushRegionStatus::Unavailable;}
    if (Status==ERedFactionNativePushRegionStatus::Ready)OutContains=Pending;
    return Status;
}
