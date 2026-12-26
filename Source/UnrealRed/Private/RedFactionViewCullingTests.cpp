#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "RedFactionImportedLevelActor.h"
#include "RedFactionPoseUpload.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionViewCullingTest, "UnrealRed.Graphics.ViewCulling",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionViewCullingTest::RunTest(const FString& Parameters)
{
    const auto Near = [](const FVector& Center)
    {
        return URedFactionPoseUploadSubsystem::IsNearView(FVector::ZeroVector, FVector::ForwardVector, 90.0f, Center, 100.0f);
    };
    TestTrue(TEXT("Ahead is drawn however far"), Near(FVector(20000, 0, 0)));
    TestTrue(TEXT("Just past the edge is still drawn"), Near(FVector(3000, 4500, 0)));
    TestFalse(TEXT("Behind is not"), Near(FVector(-5000, 0, 0)));
    TestTrue(TEXT("Unless it is close enough to cast a shadow into view"), Near(FVector(-800, 0, 0)));

    // Five rooms in a row, doors between them, and a sky.
    FRedFactionLevelGeometry Level;
    for (int32 Index = 0; Index < 6; ++Index)
    {
        FRedFactionRoomGeometry& Room = Level.Rooms.AddDefaulted_GetRef();
        Room.RoomIndex = Index;
        Room.BoundsMin = FVector(Index * 2000.0, 0, 0);
        Room.BoundsMax = FVector(Index * 2000.0 + 1000.0, 1000, 1000);
        Room.bSkyRoom = Index == 5;
        if (Index > 0 && Index < 5)
        {
            FRedFactionRoomPortal& Door = Level.RoomPortals.AddDefaulted_GetRef();
            Door.RoomA = Index - 1;
            Door.RoomB = Index;
        }
    }
    const auto Lit = [&Level](const TArray<int32>& Seen, const TArray<FSphere>& Holes)
    {
        TBitArray<> Bits(false, Level.Rooms.Num());
        for (const int32 Room : Seen) Bits[Room] = true;
        const TBitArray<> Result = ARedFactionImportedLevelActor::ResolveRoomsLitForView(Level, Bits, Seen[0], Holes);
        FString Text;
        for (int32 Room = 0; Room < Result.Num(); ++Room) Text += Result[Room] ? TEXT("1") : TEXT("0");
        return Text;
    };
    TestEqual(TEXT("The room itself, next door and the sky"), Lit({0}, {}), FString(TEXT("110001")));
    TestEqual(TEXT("Everything seen through doors"), Lit({0, 1, 2}, {}), FString(TEXT("111001")));
    const FSphere Here(FVector(500, 500, 500), 100.0), Far(FVector(6500, 500, 500), 100.0), Elsewhere(FVector(4500, 500, 500), 100.0);
    TestEqual(TEXT("A hole may lead to the other holes"), Lit({0}, {Here, Far}), FString(TEXT("111111")));
    TestEqual(TEXT("Holes out of sight change nothing"), Lit({0}, {Elsewhere}), FString(TEXT("110001")));
    return true;
}

#endif
