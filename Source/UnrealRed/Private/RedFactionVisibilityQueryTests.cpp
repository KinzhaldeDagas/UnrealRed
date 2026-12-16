#include "RedFactionVisibilityQuery.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionVisibilityQueryTest,
    "UnrealRed.Mission.UnHide.Geometry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionVisibilityQueryTest::RunTest(const FString& Parameters)
{
    TArray<FRedFactionMeshSection> Sections;
    auto& Face = Sections.AddDefaulted_GetRef();
    Face.Positions = {FVector(-10,-10,0), FVector(10,-10,0), FVector(0,10,0)};
    Face.Indices = {0,2,1}; // UE winding opposite RF's stored plane normal
    Face.TriangleSourceNormals = {FVector::UpVector};
    Face.TriangleSourceFaceFlags = {0}; Face.TrianglePortalValues = {0};
    auto Query = [&]() { return IsRedFactionVisibilitySegmentObstructed(
        Sections, FTransform::Identity, FVector(0,0,10), FVector(0,0,-10)); };
    TestTrue(TEXT("Opaque source face obstructs front-to-back segment"), Query());
    TestFalse(TEXT("RF plane test rejects back-to-front crossing"),
        IsRedFactionVisibilitySegmentObstructed(Sections,FTransform::Identity,FVector(0,0,-10),FVector(0,0,10)));
    TestFalse(TEXT("Plane crossing outside polygon does not obstruct"),
        IsRedFactionVisibilitySegmentObstructed(Sections,FTransform::Identity,FVector(30,0,10),FVector(30,0,-10)));
    TestFalse(TEXT("Coplanar zero-length segment is not an obstruction"),
        IsRedFactionVisibilitySegmentObstructed(Sections,FTransform::Identity,FVector::ZeroVector,FVector::ZeroVector));
    TestTrue(TEXT("Endpoint on front-facing face is admitted"),
        IsRedFactionVisibilitySegmentObstructed(Sections,FTransform::Identity,FVector(0,0,10),FVector::ZeroVector));
    TestFalse(TEXT("Segment ending before the face is clear"),
        IsRedFactionVisibilitySegmentObstructed(Sections,FTransform::Identity,FVector(0,0,10),FVector(0,0,1)));
    for (int32 Flag : {0x01,0x04,0x40,0x2000})
    {
        Face.TriangleSourceFaceFlags[0] = Flag;
        TestFalse(TEXT("Mask3 excludes invisible/see-through/liquid/flag1 face"), Query());
    }
    Face.TriangleSourceFaceFlags[0] = 0x08;
    TestTrue(TEXT("Unrelated terrain flag does not imply transparency"), Query());
    Face.TriangleSourceFaceFlags[0] = 0;
    Face.TrianglePortalValues[0] = 1;
    TestFalse(TEXT("Positive signed portal marker is excluded"), Query());
    Face.TrianglePortalValues[0] = -1;
    TestTrue(TEXT("Negative portal marker is a solid face"), Query());
    Face.TrianglePortalValues[0] = 0x8000;
    TestTrue(TEXT("Portal admission uses the signed16 source value"), Query());
    Face.TrianglePortalValues[0] = 0;
    const FTransform Transform(FRotator(20,35,10),FVector(400,-700,200),FVector(2,3,4));
    TestTrue(TEXT("Current transformed geometry supplies its own coordinates"),
        IsRedFactionVisibilitySegmentObstructed(Sections,Transform,
            Transform.TransformPosition(FVector(0,0,10)),Transform.TransformPosition(FVector(0,0,-10))));
    Face.Indices.Reset();
    TestFalse(TEXT("Removed current surface opens the segment"), Query());
    Face.Indices = {0,2,1}; Face.bUnrealGeoInteriorSurface = true;
    TestTrue(TEXT("Current generated wall can obstruct after geometry editing"), Query());
    Face.bUnrealGeoDebrisSurface = true;
    TestFalse(TEXT("Detached debris is not world/type9 solid geometry"), Query());
    Face.bUnrealGeoDebrisSurface = false;
    Face.Indices = {0,2,99};
    TestFalse(TEXT("Malformed triangle does not index outside vertex storage"), Query());
    return !HasAnyErrors();
}
#endif
