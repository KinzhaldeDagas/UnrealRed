#include "RedFactionImportedLevelActor.h"

#include "Components/LocalLightComponent.h"
#include "HAL/IConsoleManager.h"

// Unreal keeps every lamp of a level lit, and each one costs time even behind
// a wall. A lamp that cannot reach any room in the player's view changes
// nothing in the picture, so it is left out until it can.
namespace
{
    TAutoConsoleVariable<int32> CVarLampsInViewOnly(
        TEXT("RF.LampsInViewOnly"), 1,
        TEXT("1: lamps that cannot reach a room in the player's view are not drawn (Unreal look). 0: draw all."));

    // Door frames and wall relief stick out of their room a little.
    constexpr double RoomSlackCentimeters = 50.0;
    // Keeps lamps from switching back and forth when the player looks around.
    constexpr double LingerSeconds = 1.0;
}

TBitArray<> ARedFactionImportedLevelActor::ResolveRoomsLitForView(
    const FRedFactionLevelGeometry& Level, const TBitArray<>& Seen, const int32 ViewRoom,
    TConstArrayView<FSphere> Holes)
{
    const int32 Count = Level.Rooms.Num();
    TBitArray<> Lit(false, Count);
    for (int32 Room = 0; Room < Count; ++Room)
    {
        Lit[Room] = Level.Rooms[Room].bSkyRoom || (Seen.IsValidIndex(Room) && Seen[Room]);
    }
    const auto AddNeighbours = [&Level, &Lit](const TBitArray<>& Of)
    {
        for (const FRedFactionRoomPortal& Portal : Level.RoomPortals)
        {
            if (!Of.IsValidIndex(Portal.RoomA) || !Of.IsValidIndex(Portal.RoomB)) continue;
            if (Of[Portal.RoomA]) Lit[Portal.RoomB] = true;
            if (Of[Portal.RoomB]) Lit[Portal.RoomA] = true;
        }
    };
    // What lies next door shows in shiny surfaces.
    TBitArray<> Own(false, Count);
    if (Own.IsValidIndex(ViewRoom))
    {
        Own[ViewRoom] = true;
        AddNeighbours(Own);
    }
    // The level's own doorways know nothing of holes blown into its walls. One
    // hole can lead to the next, so seeing any room with a hole counts for all.
    TBitArray<> Holed(false, Count);
    bool bHoleSeen = false;
    if (!Holes.IsEmpty())
    {
        for (int32 Room = 0; Room < Count; ++Room)
        {
            const FBox Box = FBox(Level.Rooms[Room].BoundsMin, Level.Rooms[Room].BoundsMax).ExpandBy(RoomSlackCentimeters);
            for (const FSphere& Hole : Holes)
            {
                if (!FMath::SphereAABBIntersection(Hole, Box)) continue;
                Holed[Room] = true;
                bHoleSeen |= Lit[Room];
                break;
            }
        }
    }
    if (bHoleSeen)
    {
        Lit.CombineWithBitwiseOR(Holed, EBitwiseOperatorFlags::MaxSize);
        AddNeighbours(Holed);
    }
    return Lit;
}

void ARedFactionImportedLevelActor::PresentLampsForView(const TBitArray<>* Seen, const int32 ViewRoom)
{
    const FRedFactionLevelGeometry& Level = ImportedLevel;
    const bool bAll = !Seen || GraphicsPipeline != ERedFactionGraphicsPipeline::Unreal ||
        CVarLampsInViewOnly.GetValueOnGameThread() == 0;
    if (bAll) NoteSkyRoomsInView(nullptr);
    if (bAll && !bLampsLeftOut) return;

    TArray<FBox, TInlineAllocator<32>> Reach;
    if (!bAll)
    {
        const FTransform& ToWorld = GetActorTransform();
        TArray<FSphere> Holes;
        for (const FUnrealGeoOperationRecord& Operation : UnrealGeoOperationHistory)
        {
            for (const FVector& Origin : Operation.WorldOrigins)
            {
                // Cutters are not round; their corners reach past the radius.
                Holes.Emplace(ToWorld.InverseTransformPosition(Origin), Operation.Radius * 2.0);
            }
        }
        const TBitArray<> Lit = ResolveRoomsLitForView(Level, *Seen, ViewRoom, Holes);
        NoteSkyRoomsInView(&Lit);
        for (TConstSetBitIterator<> Room(Lit); Room; ++Room)
        {
            const FRedFactionRoomGeometry& Geometry = Level.Rooms[Room.GetIndex()];
            Reach.Add(FBox(Geometry.BoundsMin, Geometry.BoundsMax).TransformBy(ToWorld).ExpandBy(RoomSlackCentimeters));
        }
    }

    const double Now = GetWorld()->GetRealTimeSeconds();
    bLampsLeftOut = false;
    for (auto& Pair : RuntimeLightPresentationByIndex)
    {
        AActor* Lamp = Pair.Value.LightActor.Get();
        if (!Lamp) continue;
        Lamp->ForEachComponent<ULocalLightComponent>(false, [&](ULocalLightComponent* Light)
        {
            const FSphere Sphere(Light->GetComponentLocation(), Light->AttenuationRadius);
            bool bWanted = bAll;
            for (int32 Index = 0; !bWanted && Index < Reach.Num(); ++Index)
            {
                bWanted = FMath::SphereAABBIntersection(Sphere, Reach[Index]);
            }
            if (bWanted && !bAll)
            {
                Pair.Value.LastInReachSeconds = Now;
            }
            bWanted |= Light->bAffectsWorld && Now - Pair.Value.LastInReachSeconds < LingerSeconds;
            bLampsLeftOut |= !bWanted;
            if (bWanted == static_cast<bool>(Light->bAffectsWorld)) return;
            Light->bAffectsWorld = bWanted;
            // Called right before the picture is drawn: a lamp that is needed
            // again is there in the same frame.
            if (Light->IsRegistered()) Light->RecreateRenderState_Concurrent();
        });
    }
}
