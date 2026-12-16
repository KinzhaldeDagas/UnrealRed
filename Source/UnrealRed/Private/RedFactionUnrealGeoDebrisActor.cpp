#include "RedFactionUnrealGeoDebrisActor.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionPBRMaterialLibrary.h"
#include "RedFactionUnrealGeoProjection.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionUnrealGeoDebris, Log, All);

namespace
{
    FVector ConvertRfImpactChunkVectorToUnreal(const FVector& RfVector)
    {
        return FVector(RfVector.X, -RfVector.Z, RfVector.Y);
    }

    bool ShouldDeactivateRfDebris(
        const float CurrentRestitution,
        const FVector& LinearVelocityCentimeters,
        const FVector& AngularVelocityDegrees)
    {
        const FVector AngularVelocityRadians =
            AngularVelocityDegrees * (PI / 180.0);
        return CurrentRestitution < RedFactionDebrisMinimumRestitution ||
            (LinearVelocityCentimeters.SizeSquared() <
                    FMath::Square(RedFactionDebrisSleepLinearSpeedCentimeters) &&
                AngularVelocityRadians.SizeSquared() <
                    FMath::Square(RedFactionDebrisSleepAngularSpeedRadians));
    }

    bool ValidateUnrealGeoDebrisState(const FUnrealGeoDebrisState& State, FString& OutError)
    {
        const bool bPipelineIsValid =
            State.Pipeline == EUnrealGeoDestructionPipeline::Unspecified ||
            State.Pipeline == EUnrealGeoDestructionPipeline::Original ||
            State.Pipeline == EUnrealGeoDestructionPipeline::Unreal;
        const bool bGeometryKindIsValid =
            State.GeometryKind == EUnrealGeoDebrisGeometryKind::LegacySynthetic ||
            State.GeometryKind == EUnrealGeoDebrisGeometryKind::RfImpactChunk ||
            State.GeometryKind == EUnrealGeoDebrisGeometryKind::DetachedClosedSolid;
        const bool bHasSourcePolygon = State.SourcePolygon.Num() > 0;
        const bool bRfImpactChunk =
            State.GeometryKind == EUnrealGeoDebrisGeometryKind::RfImpactChunk;
        const bool bDetachedClosedSolid =
            State.GeometryKind == EUnrealGeoDebrisGeometryKind::DetachedClosedSolid;
        if (State.DebrisId < 0 ||
            State.OperationSequence < 0 ||
            !bPipelineIsValid ||
            !bGeometryKindIsValid ||
            !IsRedFactionMaterialIdValid(State.PhysicsMaterialId) ||
            !FMath::IsFinite(State.CurrentRestitution) ||
            State.CurrentRestitution < 0.0f ||
            State.CurrentRestitution > 1.0f ||
            State.WorldLocation.ContainsNaN() ||
            State.WorldRotation.ContainsNaN() ||
            State.HalfExtent.ContainsNaN() ||
            State.HalfExtent.GetMin() <= 0.0 ||
            State.LinearVelocity.ContainsNaN() ||
            State.AngularVelocityDegrees.ContainsNaN() ||
            !FMath::IsFinite(State.MassKg) ||
            State.MassKg <= 0.0f ||
            (bHasSourcePolygon &&
                (State.SourcePolygon.Num() > 64 ||
                    State.SourcePolygon.ContainsByPredicate([](const FVector& Position)
                    {
                        return Position.ContainsNaN() ||
                            !FMath::IsFinite(Position.X) ||
                            !FMath::IsFinite(Position.Y) ||
                            !FMath::IsFinite(Position.Z);
                    }))))
        {
            OutError = TEXT("UnrealGeo debris state is invalid.");
            return false;
        }

        if (bRfImpactChunk &&
            (State.bRepresentsDetachedClosedSolid ||
                State.bStructuralCollapse ||
                bHasSourcePolygon ||
                !FMath::IsNearlyZero(State.SourceThickness) ||
                State.GeometryHash != 0 ||
                !State.MeshSections.IsEmpty() ||
                State.TextureName.IsEmpty() ||
                State.TextureWidth <= 0 ||
                State.TextureHeight <= 0 ||
                !FMath::IsFinite(State.RfImpactChunkSize) ||
                State.RfImpactChunkSize < 5.0f ||
                State.RfImpactChunkSize > 25.0f ||
                !FMath::IsFinite(State.TransientLifetimeSeconds) ||
                State.TransientLifetimeSeconds < 1.0f ||
                State.TransientLifetimeSeconds > 4.0f))
        {
            OutError = TEXT("RF impact-chunk state violates the decoded size, lifetime, texture, or ownership contract.");
            return false;
        }
        if (State.bStructuralCollapse &&
            (!bDetachedClosedSolid ||
                State.Pipeline != EUnrealGeoDestructionPipeline::Unreal))
        {
            OutError = TEXT("Structural-collapse debris requires exact Unreal-pipeline detached-solid geometry.");
            return false;
        }
        if (bDetachedClosedSolid)
        {
            if (!State.bRepresentsDetachedClosedSolid ||
                State.PhysicsMaterialId != ERedFactionMaterialId::Rock)
            {
                OutError = TEXT("Detached GeoMod solids require RF Rock material id 1.");
                return false;
            }
            if (bHasSourcePolygon ||
                !FMath::IsNearlyZero(State.SourceThickness) ||
                !FMath::IsNearlyZero(State.RfImpactChunkSize) ||
                !FMath::IsNearlyZero(State.TransientLifetimeSeconds) ||
                State.GeometryHash <= 0)
            {
                OutError = TEXT("Detached GeoMod debris has conflicting legacy, transient, or hash state.");
                return false;
            }

            FUnrealGeoValidatedDetachedSolid ValidatedGeometry;
            if (!ValidateRedFactionUnrealGeoDetachedSolidGeometry(
                    State.MeshSections,
                    ValidatedGeometry,
                    OutError))
            {
                return false;
            }
            if (State.GeometryHash != ValidatedGeometry.GeometryHash)
            {
                OutError = TEXT("Detached GeoMod debris geometry hash does not match its mesh payload.");
                return false;
            }
            if (!ValidatedGeometry.LocalBounds.GetCenter().IsNearlyZero(0.05) ||
                !State.HalfExtent.Equals(
                    ValidatedGeometry.LocalBounds.GetExtent(),
                    0.05))
            {
                OutError = TEXT("Detached GeoMod debris must be centered locally with exact payload bounds.");
                return false;
            }
        }
        if (State.GeometryKind == EUnrealGeoDebrisGeometryKind::LegacySynthetic)
        {
            OutError = TEXT("Legacy synthetic UnrealGeo debris is no longer constructible.");
            return false;
        }

        OutError.Reset();
        return true;
    }

    bool BuildRfImpactChunkMeshData(
        const FUnrealGeoDebrisState& State,
        FRedFactionMeshSection& OutSection,
        TArray<FVector>& OutConvexCorners)
    {
        if (State.GeometryKind != EUnrealGeoDebrisGeometryKind::RfImpactChunk ||
            State.TextureName.IsEmpty() ||
            State.RfImpactChunkSize < 5.0f ||
            State.RfImpactChunkSize > 25.0f)
        {
            return false;
        }

        // RF 0x4C4C30 builds eight sign-stable corners. Every coordinate
        // magnitude is independently sampled from 0.2*size through 1.8*size.
        const float MinimumMagnitude = State.RfImpactChunkSize * 0.2f;
        const float MaximumMagnitude = State.RfImpactChunkSize * 1.8f;
        FRandomStream ShapeRandom(HashCombineFast(
            HashCombineFast(GetTypeHash(State.OperationSequence), GetTypeHash(State.DebrisId)),
            0x4c4c30));
        TArray<FVector> RfCorners;
        RfCorners.Reserve(8);
        OutConvexCorners.Reset(8);
        for (int32 CornerIndex = 0; CornerIndex < 8; ++CornerIndex)
        {
            const FVector RfCorner(
                (CornerIndex & 1) != 0
                    ? ShapeRandom.FRandRange(MinimumMagnitude, MaximumMagnitude)
                    : -ShapeRandom.FRandRange(MinimumMagnitude, MaximumMagnitude),
                (CornerIndex & 2) != 0
                    ? ShapeRandom.FRandRange(MinimumMagnitude, MaximumMagnitude)
                    : -ShapeRandom.FRandRange(MinimumMagnitude, MaximumMagnitude),
                (CornerIndex & 4) != 0
                    ? ShapeRandom.FRandRange(MinimumMagnitude, MaximumMagnitude)
                    : -ShapeRandom.FRandRange(MinimumMagnitude, MaximumMagnitude));
            RfCorners.Add(RfCorner);
            OutConvexCorners.Add(ConvertRfImpactChunkVectorToUnreal(RfCorner));
        }

        OutSection = FRedFactionMeshSection();
        OutSection.TextureName = State.TextureName;
        OutSection.bUseVertexColorsAsSurfaceShading = true;
        OutSection.bUnrealGeoDebrisSurface = true;
        // Exact corner triplets written by RF 0x4C4C30. Their membership is
        // authoritative. Convert RF positions/normals through (X,-Z,Y) before
        // emission and collision. RF's renderer does not expose UE's one-sided
        // procedural front-face contract, so reverse a triplet when required
        // for an outward UE face. UV selection intentionally retains the
        // converted normal from RF's original triplet order. ProceduralMesh uses
        // independent visual vertices for flat shading; Chaos receives the same
        // converted eight-corner convex hull.
        static constexpr int32 RfTriangleCorners[] = {
            0, 2, 6, 0, 6, 4,
            0, 3, 2, 0, 1, 3,
            0, 1, 5, 0, 5, 4,
            7, 3, 1, 7, 1, 5,
            7, 4, 6, 7, 5, 4,
            7, 2, 3, 7, 6, 2,
        };
        OutSection.Positions.Reserve(UE_ARRAY_COUNT(RfTriangleCorners));
        OutSection.Normals.Reserve(UE_ARRAY_COUNT(RfTriangleCorners));
        OutSection.UV0.Reserve(UE_ARRAY_COUNT(RfTriangleCorners));
        OutSection.VertexColors.Reserve(UE_ARRAY_COUNT(RfTriangleCorners));
        OutSection.Indices.Reserve(UE_ARRAY_COUNT(RfTriangleCorners));
        for (int32 TriangleBaseIndex = 0;
             TriangleBaseIndex < UE_ARRAY_COUNT(RfTriangleCorners);
             TriangleBaseIndex += 3)
        {
            const int32 AIndex = RfTriangleCorners[TriangleBaseIndex + 0];
            int32 BIndex = RfTriangleCorners[TriangleBaseIndex + 1];
            int32 CIndex = RfTriangleCorners[TriangleBaseIndex + 2];
            const int32 CommonPositiveBits = AIndex & BIndex & CIndex;
            const int32 CommonNegativeBits = (~(AIndex | BIndex | CIndex)) & 7;
            const int32 FaceBit = CommonPositiveBits | CommonNegativeBits;
            FVector ExpectedRfOutwardAxis = FVector::ZeroVector;
            if (FaceBit == 1)
            {
                ExpectedRfOutwardAxis = FVector::ForwardVector;
            }
            else if (FaceBit == 2)
            {
                ExpectedRfOutwardAxis = FVector::RightVector;
            }
            else if (FaceBit == 4)
            {
                ExpectedRfOutwardAxis = FVector::UpVector;
            }
            else
            {
                return false;
            }
            if (CommonNegativeBits != 0)
            {
                ExpectedRfOutwardAxis *= -1.0f;
            }

            const FVector RfFaceNormal = FVector::CrossProduct(
                RfCorners[BIndex] - RfCorners[AIndex],
                RfCorners[CIndex] - RfCorners[AIndex]).GetSafeNormal();
            const FVector RfProjectionNormal =
                ConvertRfImpactChunkVectorToUnreal(RfFaceNormal).GetSafeNormal();
            if (RfProjectionNormal.IsNearlyZero())
            {
                return false;
            }
            const FVector ExpectedOutwardAxis =
                ConvertRfImpactChunkVectorToUnreal(ExpectedRfOutwardAxis);
            const FVector& A = OutConvexCorners[AIndex];
            if (FVector::DotProduct(RfProjectionNormal, ExpectedOutwardAxis) < 0.0)
            {
                Swap(BIndex, CIndex);
            }
            const FVector& B = OutConvexCorners[BIndex];
            const FVector& C = OutConvexCorners[CIndex];
            const FVector TriangleNormal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
            if (TriangleNormal.IsNearlyZero())
            {
                return false;
            }
            const float Shade = FMath::Clamp(0.76f + TriangleNormal.Z * 0.14f, 0.58f, 0.92f);
            const FLinearColor Color(Shade, Shade * 0.97f, Shade * 0.91f, 1.0f);
            const FVector TrianglePositions[] = {A, B, C};
            for (const FVector& Position : TrianglePositions)
            {
                OutSection.Indices.Add(OutSection.Positions.Num());
                OutSection.Positions.Add(Position);
                OutSection.Normals.Add(TriangleNormal);
                OutSection.UV0.Add(BuildRedFactionGeomodDominantAxisUv(
                    Position,
                    RfProjectionNormal,
                    State.TextureWidth,
                    State.TextureHeight));
                OutSection.VertexColors.Add(Color);
            }
        }

        OutSection.UV1.Init(FVector2D::ZeroVector, OutSection.Positions.Num());
        OutSection.DoubleSidedTriangleCount = 0;
        return OutSection.Indices.Num() == UE_ARRAY_COUNT(RfTriangleCorners);
    }

    bool BuildUnrealGeoShardMeshData(
        const FUnrealGeoDebrisState& State,
        TArray<FRedFactionMeshSection>& OutSections,
        TArray<TArray<FVector>>& OutConvexHulls)
    {
        OutSections.Reset();
        OutConvexHulls.Reset();
        if (State.GeometryKind == EUnrealGeoDebrisGeometryKind::RfImpactChunk)
        {
            FRedFactionMeshSection& Section = OutSections.AddDefaulted_GetRef();
            TArray<FVector> ImpactChunkCorners;
            if (!BuildRfImpactChunkMeshData(
                    State,
                    Section,
                    ImpactChunkCorners))
            {
                OutSections.Reset();
                OutConvexHulls.Reset();
                return false;
            }
            OutConvexHulls.Add(MoveTemp(ImpactChunkCorners));
            return true;
        }
        if (State.GeometryKind != EUnrealGeoDebrisGeometryKind::DetachedClosedSolid)
        {
            return false;
        }

        FUnrealGeoValidatedDetachedSolid ValidatedGeometry;
        FString ValidationError;
        if (!ValidateRedFactionUnrealGeoDetachedSolidGeometry(
                State.MeshSections,
                ValidatedGeometry,
                ValidationError) ||
            ValidatedGeometry.GeometryHash != State.GeometryHash)
        {
            return false;
        }

        OutSections.Reserve(State.MeshSections.Num());
        for (const FUnrealGeoDebrisMeshSection& PayloadSection : State.MeshSections)
        {
            FRedFactionMeshSection& Section = OutSections.AddDefaulted_GetRef();
            Section.TextureName = PayloadSection.TextureName;
            Section.Positions = PayloadSection.Positions;
            Section.Indices = PayloadSection.Indices;
            Section.Normals = PayloadSection.Normals;
            Section.UV0 = PayloadSection.UV0;
            Section.UV1.Init(FVector2D::ZeroVector, PayloadSection.Positions.Num());
            Section.VertexColors = PayloadSection.VertexColors;
            Section.bUseVertexColorsAsSurfaceShading =
                PayloadSection.bUseVertexColorsAsSurfaceShading;
            Section.bUnrealGeoDebrisSurface = true;
        }
        OutConvexHulls = MoveTemp(ValidatedGeometry.ConvexCollisionHulls);
        return !OutSections.IsEmpty() &&
            !OutConvexHulls.IsEmpty() &&
            !OutConvexHulls.ContainsByPredicate(
                [](const TArray<FVector>& Hull)
                {
                    return Hull.Num() < 4;
                });
    }

#if WITH_DEV_AUTOMATION_TESTS
    FUnrealGeoDebrisMeshSection BuildDetachedTetrahedronTestSection()
    {
        static const FVector Corners[] = {
            FVector(10.0, 10.0, 10.0),
            FVector(10.0, -10.0, -10.0),
            FVector(-10.0, 10.0, -10.0),
            FVector(-10.0, -10.0, 10.0),
        };
        static constexpr int32 Faces[][3] = {
            {0, 1, 2},
            {0, 3, 1},
            {0, 2, 3},
            {1, 3, 2},
        };

        FUnrealGeoDebrisMeshSection Section;
        Section.TextureName = TEXT("rck_detached_actor_test.tga");
        Section.bUseVertexColorsAsSurfaceShading = true;
        for (const auto& Face : Faces)
        {
            FVector A = Corners[Face[0]];
            FVector B = Corners[Face[1]];
            FVector C = Corners[Face[2]];
            FVector Normal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
            const FVector FaceCenter = (A + B + C) / 3.0;
            if (FVector::DotProduct(Normal, FaceCenter) < 0.0)
            {
                Swap(B, C);
                Normal *= -1.0;
            }

            const int32 BaseVertex = Section.Positions.Num();
            Section.Positions.Append({A, B, C});
            Section.Normals.Append({Normal, Normal, Normal});
            Section.UV0.Append({
                FVector2D(0.0, 0.0),
                FVector2D(1.0, 0.0),
                FVector2D(0.0, 1.0),
            });
            Section.VertexColors.Append({
                FLinearColor::White,
                FLinearColor::White,
                FLinearColor::White,
            });
            Section.Indices.Append({BaseVertex, BaseVertex + 1, BaseVertex + 2});
        }
        return Section;
    }
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FUnrealGeoChaosShardStateTest,
    "UnrealRed.UnrealGeo.Chaos.RfImpactChunkState",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealGeoChaosShardStateTest::RunTest(const FString& Parameters)
{
    FUnrealGeoDebrisState State;
    State.DebrisId = 12;
    State.OperationSequence = 4;
    State.Pipeline = EUnrealGeoDestructionPipeline::Original;
    State.GeometryKind = EUnrealGeoDebrisGeometryKind::RfImpactChunk;
    State.RfImpactChunkSize = 20.0f;
    State.TransientLifetimeSeconds = 2.5f;
    State.HalfExtent = FVector(State.RfImpactChunkSize * 1.8f);
    State.TextureName = TEXT("rock01.tga");
    State.MassKg = 7.5f;
    State.TextureWidth = 64;
    State.TextureHeight = 128;

    FString ValidationError;
    TestTrue(TEXT("A decoded RF impact-chunk descriptor is accepted"), ValidateUnrealGeoDebrisState(State, ValidationError));
    TestEqual(
        TEXT("An impact chunk retains its immutable destruction pipeline"),
        State.Pipeline,
        EUnrealGeoDestructionPipeline::Original);
    TestEqual(
        TEXT("Transient impact chunks retain an explicit Default material id"),
        State.PhysicsMaterialId,
        ERedFactionMaterialId::Default);
    TestEqual(
        TEXT("Default material initializes the RF restitution scalar"),
        State.CurrentRestitution,
        0.5f);
    TestTrue(
        TEXT("RF impact-chunk vectors convert to UE through (X,-Z,Y)"),
        ConvertRfImpactChunkVectorToUnreal(FVector(1.0, 2.0, 3.0)).Equals(
            FVector(1.0, -3.0, 2.0),
            1.0e-6));

    const FVector ProjectionPosition(100.0, -300.0, 200.0); // RF (1,2,3)
    struct FProjectionFixture
    {
        FVector UnrealNormal;
        FVector2D ExpectedUv;
    };
    const FProjectionFixture ProjectionFixtures[] = {
        {FVector(1.0, 0.0, 0.0), FVector2D(1.5, 0.5)},
        {FVector(-1.0, 0.0, 0.0), FVector2D(1.0, 0.75)},
        {FVector(0.0, 0.0, 1.0), FVector2D(0.5, 0.75)},
        {FVector(0.0, 0.0, -1.0), FVector2D(1.5, 0.25)},
        {FVector(0.0, -1.0, 0.0), FVector2D(1.0, 0.25)},
        {FVector(0.0, 1.0, 0.0), FVector2D(0.5, 0.5)},
    };
    for (const FProjectionFixture& Fixture : ProjectionFixtures)
    {
        TestTrue(
            TEXT("RF generated UV projection preserves the decoded signed-axis table"),
            BuildRedFactionGeomodDominantAxisUv(
                ProjectionPosition,
                Fixture.UnrealNormal,
                State.TextureWidth,
                State.TextureHeight).Equals(Fixture.ExpectedUv, 1.0e-6));
    }
    TestTrue(
        TEXT("Equal normal magnitudes use RF Z tie priority"),
        BuildRedFactionGeomodDominantAxisUv(
            ProjectionPosition,
            FVector(1.0, -1.0, 1.0),
            State.TextureWidth,
            State.TextureHeight).Equals(FVector2D(1.0, 0.25), 1.0e-6));
    const FVector2D ProjectionUv0 = BuildRedFactionGeomodDominantAxisUv(
        ProjectionPosition,
        FVector::ForwardVector,
        State.TextureWidth,
        State.TextureHeight);
    const FVector2D ProjectionUv1 = BuildRedFactionGeomodDominantAxisUv(
        ProjectionPosition + FVector(0.0, -100.0, 0.0),
        FVector::ForwardVector,
        State.TextureWidth,
        State.TextureHeight);
    TestTrue(
        TEXT("One RF-unit selected-axis delta uses numerator 32 divided by texture width"),
        FMath::IsNearlyEqual(
            ProjectionUv1.X - ProjectionUv0.X,
            32.0 / static_cast<double>(State.TextureWidth),
            1.0e-6));

    TArray<FRedFactionMeshSection> ShardSections;
    TArray<TArray<FVector>> ConvexHulls;
    if (!TestTrue(
            TEXT("A valid decoded RF impact chunk emits visual and collision geometry"),
            BuildUnrealGeoShardMeshData(State, ShardSections, ConvexHulls)) ||
        !TestEqual(TEXT("An RF impact chunk emits one collision hull"), ConvexHulls.Num(), 1) ||
        !TestEqual(TEXT("An RF impact chunk emits one material section"), ShardSections.Num(), 1))
    {
        return false;
    }
    const TArray<FVector>& ConvexCorners = ConvexHulls[0];
    const FRedFactionMeshSection& ShardSection = ShardSections[0];
    TestEqual(TEXT("RF uses eight impact-chunk collision corners"), ConvexCorners.Num(), 8);
    TestEqual(TEXT("Flat RF triangles use independent procedural vertices"), ShardSection.Positions.Num(), 36);
    TestEqual(TEXT("RF impact chunks have twelve visual triangles"), ShardSection.Indices.Num() / 3, 12);
    TestEqual(TEXT("Impact-chunk normals remain vertex aligned"), ShardSection.Normals.Num(), ShardSection.Positions.Num());
    TestEqual(TEXT("Impact-chunk UVs remain vertex aligned"), ShardSection.UV0.Num(), ShardSection.Positions.Num());
    TestEqual(TEXT("Impact-chunk colors remain vertex aligned"), ShardSection.VertexColors.Num(), ShardSection.Positions.Num());
    TestEqual(TEXT("Impact chunks use the generated RF material"), ShardSection.TextureName, State.TextureName);
    TestTrue(TEXT("Impact chunks use dynamically lit UnrealGeo surface shading"), ShardSection.bUseVertexColorsAsSurfaceShading);

    static const FVector ExpectedOutwardAxes[] = {
        -FVector::ForwardVector, -FVector::ForwardVector,
        FVector::RightVector, FVector::RightVector,
        -FVector::UpVector, -FVector::UpVector,
        FVector::ForwardVector, FVector::ForwardVector,
        -FVector::RightVector, -FVector::RightVector,
        FVector::UpVector, FVector::UpVector,
    };
    for (int32 TriangleIndex = 0;
         TriangleIndex < UE_ARRAY_COUNT(ExpectedOutwardAxes);
         ++TriangleIndex)
    {
        TestTrue(
            TEXT("RF impact-chunk winding is converted to an outward UE face"),
            FVector::DotProduct(
                ShardSection.Normals[TriangleIndex * 3],
                ExpectedOutwardAxes[TriangleIndex]) > 0.0);
    }

    // Independently reconstruct RF's original triplets from the converted
    // collision hull. This oracle deliberately does not use the emitted UE
    // normal: RF projection keeps the original face-normal sign even when UE
    // needs the visual winding reversed.
    static constexpr int32 ExpectedRfTriangleCorners[] = {
        0, 2, 6, 0, 6, 4,
        0, 3, 2, 0, 1, 3,
        0, 1, 5, 0, 5, 4,
        7, 3, 1, 7, 1, 5,
        7, 4, 6, 7, 5, 4,
        7, 2, 3, 7, 6, 2,
    };
    const auto ConvertUnrealImpactChunkVectorToRf = [](const FVector& UnrealVector)
    {
        return FVector(UnrealVector.X, UnrealVector.Z, -UnrealVector.Y);
    };
    bool bObservedReversedProceduralWinding = false;
    bool bObservedProjectionThatDiffersFromEmittedNormal = false;
    for (int32 TriangleBaseIndex = 0;
         TriangleBaseIndex < UE_ARRAY_COUNT(ExpectedRfTriangleCorners);
         TriangleBaseIndex += 3)
    {
        const FVector RfA = ConvertUnrealImpactChunkVectorToRf(
            ConvexCorners[ExpectedRfTriangleCorners[TriangleBaseIndex + 0]]);
        const FVector RfB = ConvertUnrealImpactChunkVectorToRf(
            ConvexCorners[ExpectedRfTriangleCorners[TriangleBaseIndex + 1]]);
        const FVector RfC = ConvertUnrealImpactChunkVectorToRf(
            ConvexCorners[ExpectedRfTriangleCorners[TriangleBaseIndex + 2]]);
        const FVector ExpectedProjectionNormal = ConvertRfImpactChunkVectorToUnreal(
            FVector::CrossProduct(RfB - RfA, RfC - RfA).GetSafeNormal());
        const FVector& EmittedNormal = ShardSection.Normals[TriangleBaseIndex];
        const bool bWindingWasReversed =
            FVector::DotProduct(ExpectedProjectionNormal, EmittedNormal) < 0.0;
        bObservedReversedProceduralWinding |= bWindingWasReversed;
        for (int32 VertexOffset = 0; VertexOffset < 3; ++VertexOffset)
        {
            const int32 VertexIndex = TriangleBaseIndex + VertexOffset;
            const FVector2D ExpectedUv = BuildRedFactionGeomodDominantAxisUv(
                ShardSection.Positions[VertexIndex],
                ExpectedProjectionNormal,
                State.TextureWidth,
                State.TextureHeight);
            TestTrue(
                TEXT("Impact-chunk UVs retain RF's converted original face normal"),
                ShardSection.UV0[VertexIndex].Equals(ExpectedUv, 1.0e-6));
            if (bWindingWasReversed)
            {
                const FVector2D EmittedNormalUv = BuildRedFactionGeomodDominantAxisUv(
                    ShardSection.Positions[VertexIndex],
                    EmittedNormal,
                    State.TextureWidth,
                    State.TextureHeight);
                bObservedProjectionThatDiffersFromEmittedNormal |=
                    !ExpectedUv.Equals(EmittedNormalUv, 1.0e-6);
            }
        }
    }
    TestTrue(
        TEXT("The decoded RF table exercises UE procedural winding correction"),
        bObservedReversedProceduralWinding);
    TestTrue(
        TEXT("The RF UV oracle distinguishes original face normal from corrected UE winding"),
        bObservedProjectionThatDiffersFromEmittedNormal);

    const float MinimumMagnitude = State.RfImpactChunkSize * 0.2f;
    const float MaximumMagnitude = State.RfImpactChunkSize * 1.8f;
    for (int32 CornerIndex = 0; CornerIndex < ConvexCorners.Num(); ++CornerIndex)
    {
        const FVector& Corner = ConvexCorners[CornerIndex];
        TestTrue(
            TEXT("Every UE corner X coordinate keeps the RF X sign"),
            ((CornerIndex & 1) != 0) == (Corner.X > 0.0));
        TestTrue(
            TEXT("Every UE corner Y coordinate is negative RF Z"),
            ((CornerIndex & 4) == 0) == (Corner.Y > 0.0));
        TestTrue(
            TEXT("Every UE corner Z coordinate keeps the RF Y sign"),
            ((CornerIndex & 2) != 0) == (Corner.Z > 0.0));
        TestTrue(
            TEXT("Every RF corner magnitude follows the decoded 0.2x through 1.8x range"),
            FMath::Abs(Corner.X) >= MinimumMagnitude &&
                FMath::Abs(Corner.X) <= MaximumMagnitude &&
                FMath::Abs(Corner.Y) >= MinimumMagnitude &&
                FMath::Abs(Corner.Y) <= MaximumMagnitude &&
                FMath::Abs(Corner.Z) >= MinimumMagnitude &&
                FMath::Abs(Corner.Z) <= MaximumMagnitude);
    }

    TArray<FRedFactionMeshSection> RepeatedShardSections;
    TArray<TArray<FVector>> RepeatedConvexHulls;
    BuildUnrealGeoShardMeshData(State, RepeatedShardSections, RepeatedConvexHulls);
    TestTrue(TEXT("RF impact-chunk generation is deterministic"), RepeatedConvexHulls == ConvexHulls);
    TestTrue(
        TEXT("RF impact-chunk indices are deterministic"),
        RepeatedShardSections.Num() == 1 &&
            RepeatedShardSections[0].Indices == ShardSection.Indices);

    FUnrealGeoDebrisState InvalidImpactChunk = State;
    InvalidImpactChunk.SourcePolygon = {
        FVector(-30.0, -20.0, 0.0),
        FVector(45.0, -10.0, 0.0),
        FVector(10.0, 35.0, 0.0)
    };
    TestFalse(
        TEXT("RF impact chunks reject the old receiving-polygon extrusion payload"),
        ValidateUnrealGeoDebrisState(InvalidImpactChunk, ValidationError));
    InvalidImpactChunk = State;
    InvalidImpactChunk.TransientLifetimeSeconds = 4.01f;
    TestFalse(
        TEXT("RF impact chunks reject lifetimes beyond the decoded four-second maximum"),
        ValidateUnrealGeoDebrisState(InvalidImpactChunk, ValidationError));
    InvalidImpactChunk = State;
    InvalidImpactChunk.TextureName.Reset();
    TestFalse(
        TEXT("RF impact chunks require a resolved non-empty texture identity"),
        ValidateUnrealGeoDebrisState(InvalidImpactChunk, ValidationError));
    InvalidImpactChunk = State;
    InvalidImpactChunk.PhysicsMaterialId =
        static_cast<ERedFactionMaterialId>(RedFactionMaterialCount);
    TestFalse(
        TEXT("Debris rejects material ids outside RF's fixed ten-entry table"),
        ValidateUnrealGeoDebrisState(InvalidImpactChunk, ValidationError));
    InvalidImpactChunk = State;
    InvalidImpactChunk.CurrentRestitution = 1.01f;
    TestFalse(
        TEXT("Debris rejects restitution state outside the Chaos-safe RF range"),
        ValidateUnrealGeoDebrisState(InvalidImpactChunk, ValidationError));

    FUnrealGeoDebrisState UnsupportedDetachedSolid = State;
    UnsupportedDetachedSolid.GeometryKind = EUnrealGeoDebrisGeometryKind::DetachedClosedSolid;
    UnsupportedDetachedSolid.bRepresentsDetachedClosedSolid = true;
    UnsupportedDetachedSolid.RfImpactChunkSize = 0.0f;
    UnsupportedDetachedSolid.TransientLifetimeSeconds = 0.0f;
    TestFalse(
        TEXT("Detached solids reject any material other than RF Rock id 1"),
        ValidateUnrealGeoDebrisState(UnsupportedDetachedSolid, ValidationError));
    TestTrue(
        TEXT("Detached-solid material rejection names the Rock requirement"),
        ValidationError.Contains(TEXT("Rock")));
    UnsupportedDetachedSolid.PhysicsMaterialId = ERedFactionMaterialId::Rock;
    UnsupportedDetachedSolid.CurrentRestitution =
        GetRedFactionMaterialPhysics(ERedFactionMaterialId::Rock).Elasticity;
    TestFalse(
        TEXT("Detached debris fails closed until an actual connected-solid payload exists"),
        ValidateUnrealGeoDebrisState(UnsupportedDetachedSolid, ValidationError));

    FUnrealGeoDebrisState DetachedSolid = UnsupportedDetachedSolid;
    DetachedSolid.MeshSections = {BuildDetachedTetrahedronTestSection()};
    FUnrealGeoValidatedDetachedSolid ValidatedDetachedGeometry;
    if (!TestTrue(
            TEXT("The actor fixture supplies a valid exact detached tetrahedron"),
            ValidateRedFactionUnrealGeoDetachedSolidGeometry(
                DetachedSolid.MeshSections,
                ValidatedDetachedGeometry,
                ValidationError)))
    {
        AddError(ValidationError);
        return false;
    }
    DetachedSolid.GeometryHash = ValidatedDetachedGeometry.GeometryHash;
    DetachedSolid.HalfExtent = ValidatedDetachedGeometry.LocalBounds.GetExtent();
    DetachedSolid.TextureName.Reset();
    DetachedSolid.TextureWidth = 0;
    DetachedSolid.TextureHeight = 0;
    TestTrue(
        TEXT("A hashed connected closed Rock payload is accepted"),
        ValidateUnrealGeoDebrisState(DetachedSolid, ValidationError));

    FUnrealGeoDebrisState StructuralCollapse = DetachedSolid;
    StructuralCollapse.Pipeline = EUnrealGeoDestructionPipeline::Unreal;
    StructuralCollapse.bStructuralCollapse = true;
    TestTrue(
        TEXT("Unreal structural collapse accepts the same exact closed mesh payload"),
        ValidateUnrealGeoDebrisState(StructuralCollapse, ValidationError));
    StructuralCollapse.Pipeline = EUnrealGeoDestructionPipeline::Original;
    TestFalse(
        TEXT("Original debris cannot silently opt into Unreal structural collapse"),
        ValidateUnrealGeoDebrisState(StructuralCollapse, ValidationError));

    TArray<FRedFactionMeshSection> DetachedSections;
    TArray<TArray<FVector>> DetachedConvexHulls;
    if (!TestTrue(
            TEXT("Detached debris renders its exact saved section payload"),
            BuildUnrealGeoShardMeshData(
                DetachedSolid,
                DetachedSections,
                DetachedConvexHulls)) ||
        !TestEqual(
            TEXT("The tetrahedron retains one exact collision hull"),
            DetachedConvexHulls.Num(),
            1) ||
        !TestEqual(
            TEXT("The tetrahedron retains its RF material section"),
            DetachedSections.Num(),
            1))
    {
        return false;
    }
    TestEqual(TEXT("The tetrahedron retains four visual faces"), DetachedSections[0].Indices.Num() / 3, 4);
    TestEqual(TEXT("The tetrahedron collision hull retains four exact corners"), DetachedConvexHulls[0].Num(), 4);
    TestEqual(
        TEXT("Detached debris retains the payload RF texture"),
        DetachedSections[0].TextureName,
        DetachedSolid.MeshSections[0].TextureName);

    DetachedSolid.GeometryHash += 1;
    TestFalse(
        TEXT("A detached-solid hash mismatch is rejected"),
        ValidateUnrealGeoDebrisState(DetachedSolid, ValidationError));

    TestFalse(
        TEXT("Fast RF debris remains active above the sleep velocity threshold"),
        ShouldDeactivateRfDebris(
            0.5f,
            FVector(51.0f, 0.0f, 0.0f),
            FVector::ZeroVector));
    TestTrue(
        TEXT("Slow linear and angular motion deactivates RF debris"),
        ShouldDeactivateRfDebris(
            0.5f,
            FVector(49.0f, 0.0f, 0.0f),
            FVector::ZeroVector));
    TestTrue(
        TEXT("Restitution below 0.05 independently deactivates RF debris"),
        ShouldDeactivateRfDebris(
            0.049f,
            FVector(500.0f, 0.0f, 0.0f),
            FVector(0.0f, 0.0f, 500.0f)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealGeoDebrisGraphicsPipelineTransitionTest,
    "UnrealRed.Graphics.UnrealGeoDebrisMaterialOnlyPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealGeoDebrisGraphicsPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    URedFactionImportLibrary::ResetRuntimePreviewCaches();

    struct FScopedUnrealGeoDebrisGraphicsWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionUnrealGeoDebrisActor* DebrisActor = nullptr;

        ~FScopedUnrealGeoDebrisGraphicsWorld()
        {
            if (IsValid(DebrisActor))
            {
                DebrisActor->Destroy();
            }
            URedFactionImportLibrary::ResetRuntimePreviewCaches();
            if (GameInstance)
            {
                GameInstance->Shutdown();
            }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;

    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(
        FName(*FString::Printf(
            TEXT("UnrealGeoDebrisGraphics_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("The UnrealGeo-debris fixture has a game world"),
            Fixture.World))
    {
        return false;
    }

    URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
        Fixture.GameInstance->GetSubsystem<
            URedFactionGraphicsPipelineSubsystem>();
    if (!TestNotNull(TEXT("The UnrealGeo-debris fixture has a graphics subsystem"),
            GraphicsSubsystem))
    {
        return false;
    }
    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();

    TStrongObjectPtr<URedFactionPBRMaterialLibrary> PublishedLibrary(
        LoadObject<URedFactionPBRMaterialLibrary>(
            nullptr,
            TEXT("/Game/RedFaction/PBR/Data/DA_RFPBRMaterialLibrary.DA_RFPBRMaterialLibrary"),
            nullptr,
            LOAD_NoRedirects));
    if (!TestNotNull(TEXT("The UnrealGeo-debris fixture loads the PBR library"),
            PublishedLibrary.Get()) ||
        !TestTrue(TEXT("The PBR library exposes a generated debris material"),
            PublishedLibrary->Entries.Num() > 0))
    {
        return false;
    }
    const FRedFactionPBRMaterialLibraryEntry& PublishedEntry =
        PublishedLibrary->Entries[0];
    UTexture2D* SyntheticRetailTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(TEXT("The debris fixture primes the retail texture"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                PublishedEntry.LogicalName,
                SyntheticRetailTexture,
                PrimeError)))
    {
        AddError(PrimeError);
        return false;
    }

    FUnrealGeoDebrisState DebrisState;
    DebrisState.DebrisId = 91;
    DebrisState.OperationSequence = 17;
    DebrisState.Pipeline = EUnrealGeoDestructionPipeline::Unreal;
    DebrisState.GeometryKind = EUnrealGeoDebrisGeometryKind::RfImpactChunk;
    DebrisState.RfImpactChunkSize = 20.0f;
    DebrisState.TransientLifetimeSeconds = 2.5f;
    DebrisState.HalfExtent = FVector(
        DebrisState.RfImpactChunkSize * 1.8f);
    DebrisState.TextureName = PublishedEntry.LogicalName;
    DebrisState.MassKg = 7.5f;
    DebrisState.TextureWidth = 64;
    DebrisState.TextureHeight = 128;
    DebrisState.LinearVelocity = FVector(140.0f, -45.0f, 35.0f);
    DebrisState.AngularVelocityDegrees = FVector(20.0f, 30.0f, -40.0f);

    Fixture.DebrisActor =
        Fixture.World->SpawnActor<ARedFactionUnrealGeoDebrisActor>();
    FString ConfigureError;
    if (!TestNotNull(TEXT("The fixture spawns an UnrealGeo-debris actor"),
            Fixture.DebrisActor) ||
        !TestTrue(TEXT("The UnrealGeo debris configures in Original graphics"),
            Fixture.DebrisActor->ConfigureShard(
                DebrisState,
                ConfigureError)))
    {
        AddError(ConfigureError);
        return false;
    }
    if (!Fixture.DebrisActor->HasActorBegunPlay())
    {
        Fixture.DebrisActor->DispatchBeginPlay();
    }

    UProceduralMeshComponent* MeshComponent =
        Fixture.DebrisActor->DebrisMeshComponent;
    const FProcMeshSection* OriginalSection =
        MeshComponent ? MeshComponent->GetProcMeshSection(0) : nullptr;
    UMaterialInstanceDynamic* OriginalMaterial = MeshComponent
        ? Cast<UMaterialInstanceDynamic>(MeshComponent->GetMaterial(0))
        : nullptr;
    const int32 OriginalVertexCount = OriginalSection
        ? OriginalSection->ProcVertexBuffer.Num()
        : 0;
    const int32 OriginalIndexCount = OriginalSection
        ? OriginalSection->ProcIndexBuffer.Num()
        : 0;
    const int32 OriginalConvexCount =
        MeshComponent && MeshComponent->ProcMeshBodySetup
            ? MeshComponent->ProcMeshBodySetup->AggGeom.ConvexElems.Num()
            : 0;
    const FPhysicsActorHandle OriginalPhysicsActor = MeshComponent
        ? MeshComponent->BodyInstance.GetPhysicsActor()
        : FPhysicsActorHandle();
    const FVector OriginalLinearVelocity = MeshComponent
        ? MeshComponent->GetPhysicsLinearVelocity()
        : FVector::ZeroVector;
    const FVector OriginalAngularVelocity = MeshComponent
        ? MeshComponent->GetPhysicsAngularVelocityInDegrees()
        : FVector::ZeroVector;
    TestNotNull(TEXT("Original UnrealGeo debris has a material"),
        OriginalMaterial);
    TestTrue(TEXT("Original UnrealGeo debris uses the retail texture"),
        OriginalMaterial &&
            OriginalMaterial->K2_GetTextureParameterValue(
                TEXT("PreviewTexture")) == SyntheticRetailTexture);
    TestTrue(TEXT("Original UnrealGeo debris has a live Chaos body"),
        OriginalPhysicsActor != nullptr);

    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Unreal);

    const FProcMeshSection* UnrealSection =
        MeshComponent->GetProcMeshSection(0);
    UMaterialInstanceDynamic* UnrealMaterial =
        Cast<UMaterialInstanceDynamic>(MeshComponent->GetMaterial(0));
    TestTrue(TEXT("Unreal replaces the debris material"),
        UnrealMaterial && UnrealMaterial != OriginalMaterial);
    TestTrue(TEXT("Unreal enables generated PBR on debris"),
        UnrealMaterial && FMath::IsNearlyEqual(
            UnrealMaterial->K2_GetScalarParameterValue(
                TEXT("PreviewPBREnabled")),
            1.0f));
    TestTrue(TEXT("Unreal binds the generated debris normal map"),
        UnrealMaterial &&
            UnrealMaterial->K2_GetTextureParameterValue(
                TEXT("PreviewPBRNormalTexture")) != nullptr);
    TestTrue(TEXT("The material-only switch preserves debris geometry"),
        UnrealSection &&
            UnrealSection->ProcVertexBuffer.Num() == OriginalVertexCount &&
            UnrealSection->ProcIndexBuffer.Num() == OriginalIndexCount);
    TestEqual(TEXT("The material-only switch preserves debris collision"),
        MeshComponent->ProcMeshBodySetup
            ? MeshComponent->ProcMeshBodySetup->AggGeom.ConvexElems.Num()
            : 0,
        OriginalConvexCount);
    TestTrue(TEXT("The material-only switch preserves the debris Chaos actor"),
        MeshComponent->BodyInstance.GetPhysicsActor() == OriginalPhysicsActor);
    TestTrue(TEXT("The material-only switch preserves debris linear velocity"),
        MeshComponent->GetPhysicsLinearVelocity().Equals(
            OriginalLinearVelocity,
            0.01f));
    TestTrue(TEXT("The material-only switch preserves debris angular velocity"),
        MeshComponent->GetPhysicsAngularVelocityInDegrees().Equals(
            OriginalAngularVelocity,
            0.01f));
    TestTrue(TEXT("Unreal enables dynamic shadows on moving debris"),
        MeshComponent->CastShadow != 0);

    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);
    TestTrue(TEXT("Returning to Original restores the debris material"),
        MeshComponent->GetMaterial(0) == OriginalMaterial);
    TestTrue(TEXT("The round trip preserves the debris Chaos actor"),
        MeshComponent->BodyInstance.GetPhysicsActor() == OriginalPhysicsActor);
    TestFalse(TEXT("Original restores its debris shadow policy"),
        MeshComponent->CastShadow != 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealGeoDebrisRuntimeMemoryReleaseTest,
    "UnrealRed.Memory.UnrealGeoDebris.ImmediateRuntimeRelease",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealGeoDebrisRuntimeMemoryReleaseTest::RunTest(
    const FString& Parameters)
{
    ARedFactionUnrealGeoDebrisActor* Actor =
        NewObject<ARedFactionUnrealGeoDebrisActor>();
    if (!TestNotNull(TEXT("The debris teardown fixture exists"), Actor) ||
        !TestNotNull(
            TEXT("The debris teardown fixture owns its procedural mesh"),
            Actor->DebrisMeshComponent.Get()))
    {
        return false;
    }

    Actor->DebrisState.SourcePolygon.Reserve(32);
    Actor->DebrisState.SourcePolygon.Add(FVector::ZeroVector);
    Actor->DebrisState.MeshSections.Reserve(4);
    Actor->DebrisState.MeshSections.AddDefaulted();
    Actor->DebrisState.TextureName = FString::ChrN(256, TCHAR('t'));
    Actor->DebrisState.PhysicsMaterialId = ERedFactionMaterialId::Rock;
    Actor->DebrisState.CurrentRestitution = 0.4f;
    Actor->bShardConfigured = true;
    Actor->ApplyRfPhysicsMaterial();

    const TArray<FVector> Positions = {
        FVector::ZeroVector,
        FVector(100.0, 0.0, 0.0),
        FVector(0.0, 100.0, 0.0)};
    const TArray<int32> Triangles = {0, 1, 2};
    const TArray<FVector> Normals = {
        FVector::UpVector,
        FVector::UpVector,
        FVector::UpVector};
    const TArray<FVector2D> Uv0 = {
        FVector2D::ZeroVector,
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0)};
    const TArray<FLinearColor> Colors = {
        FLinearColor::White,
        FLinearColor::White,
        FLinearColor::White};
    const TArray<FProcMeshTangent> Tangents;
    Actor->DebrisMeshComponent->CreateMeshSection_LinearColor(
        0,
        Positions,
        Triangles,
        Normals,
        Uv0,
        Colors,
        Tangents,
        false);

    TestTrue(
        TEXT("The fixture owns serialized polygon capacity"),
        Actor->DebrisState.SourcePolygon.GetAllocatedSize() > 0);
    TestEqual(
        TEXT("The fixture owns one debris mesh section"),
        Actor->DebrisMeshComponent->GetNumSections(),
        1);
    if (TestNotNull(
            TEXT("The fixture owns an RF Chaos physical material"),
            Actor->RfPhysicsMaterial.Get()))
    {
        TestEqual(
            TEXT("RF Rock friction reaches Chaos"),
            Actor->RfPhysicsMaterial->Friction,
            0.5f);
        TestEqual(
            TEXT("Mutable RF restitution reaches Chaos"),
            Actor->RfPhysicsMaterial->Restitution,
            0.4f);
        TestEqual(
            TEXT("RF density converts from kg/m3 to g/cm3"),
            Actor->RfPhysicsMaterial->Density,
            2.5f);
        TestEqual(
            TEXT("RF contact friction uses average combine"),
            Actor->RfPhysicsMaterial->FrictionCombineMode,
            EFrictionCombineMode::Average);
        TestEqual(
            TEXT("RF contact restitution uses multiply combine"),
            Actor->RfPhysicsMaterial->RestitutionCombineMode,
            EFrictionCombineMode::Multiply);
    }

    FUnrealGeoDebrisState RuntimeCaptureState = Actor->DebrisState;
    const FUnrealGeoDebrisMeshSection* RuntimePayloadAddress =
        RuntimeCaptureState.MeshSections.GetData();
    Actor->DebrisState.CurrentRestitution = 0.32f;
    TestTrue(
        TEXT("Mutable runtime fields capture into a matching persistent state"),
        Actor->CaptureShardRuntimeState(RuntimeCaptureState));
    TestEqual(
        TEXT("Runtime capture updates mutable restitution"),
        RuntimeCaptureState.CurrentRestitution,
        0.32f);
    TestTrue(
        TEXT("Runtime capture preserves the immutable mesh allocation"),
        RuntimeCaptureState.MeshSections.GetData() == RuntimePayloadAddress);

    FUnrealGeoDebrisState MismatchedRuntimeState = RuntimeCaptureState;
    MismatchedRuntimeState.GeometryHash = 17;
    TestFalse(
        TEXT("Runtime capture rejects a mismatched geometry identity"),
        Actor->CaptureShardRuntimeState(MismatchedRuntimeState));

    const auto VerifyReleased = [this, Actor]()
    {
        TestEqual(
            TEXT("Serialized debris polygon capacity releases immediately"),
            Actor->DebrisState.SourcePolygon.GetAllocatedSize(),
            SIZE_T{0});
        TestTrue(
            TEXT("Serialized debris texture identity releases immediately"),
            Actor->DebrisState.TextureName.IsEmpty());
        TestEqual(
            TEXT("Serialized detached mesh sections release immediately"),
            Actor->DebrisState.MeshSections.GetAllocatedSize(),
            SIZE_T{0});
        TestEqual(
            TEXT("Debris mesh sections release immediately"),
            Actor->DebrisMeshComponent->GetNumSections(),
            0);
        TestEqual(
            TEXT("Debris collision disables during teardown"),
            Actor->DebrisMeshComponent->GetCollisionEnabled(),
            ECollisionEnabled::NoCollision);
        TestFalse(
            TEXT("The debris actor leaves configured runtime state"),
            Actor->bShardConfigured);
        TestNull(
            TEXT("The RF Chaos physical material releases immediately"),
            Actor->RfPhysicsMaterial.Get());
    };

    Actor->bShardPaused = true;
    Actor->bWasSleepingBeforePause = false;
    Actor->PausedLinearVelocity = FVector(25.0, 0.0, 0.0);
    Actor->GraphicsPipelineChangedHandle =
        FDelegateHandle(FDelegateHandle::GenerateNewHandle);
    Actor->EndPlay(EEndPlayReason::RemovedFromWorld);

    TestFalse(
        TEXT("Streaming removal invalidates the debris graphics delegate handle"),
        Actor->GraphicsPipelineChangedHandle.IsValid());
    TestTrue(
        TEXT("Streaming removal preserves serialized debris geometry"),
        Actor->DebrisState.SourcePolygon.GetAllocatedSize() > 0);
    TestEqual(
        TEXT("Streaming removal preserves debris presentation"),
        Actor->DebrisMeshComponent->GetNumSections(),
        1);
    TestTrue(
        TEXT("Streaming removal preserves configured debris state"),
        Actor->bShardConfigured);
    TestTrue(
        TEXT("Streaming removal schedules debris physics restoration on re-entry"),
        Actor->bPendingWorldReentryRestore);
    TestFalse(
        TEXT("Pausing awake debris does not serialize it as sleeping"),
        Actor->DebrisState.bSleeping);
    TestEqual(
        TEXT("Streaming removal captures paused debris velocity"),
        Actor->DebrisState.LinearVelocity,
        FVector(25.0, 0.0, 0.0));
    TestNotNull(
        TEXT("Streaming removal preserves the RF Chaos physical material"),
        Actor->RfPhysicsMaterial.Get());

    Actor->EndPlay(EEndPlayReason::Quit);
    VerifyReleased();
    Actor->ReleaseRuntimeMemory();
    VerifyReleased();
    return !HasAnyErrors();
}
#endif

ARedFactionUnrealGeoDebrisActor::ARedFactionUnrealGeoDebrisActor()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = true;
    SetReplicateMovement(true);
    SetNetUpdateFrequency(20.0f);
    SetMinNetUpdateFrequency(5.0f);

    DebrisMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("UnrealGeoDebrisMesh"));
    SetRootComponent(DebrisMeshComponent);
    DebrisMeshComponent->SetMobility(EComponentMobility::Movable);
    DebrisMeshComponent->SetCastShadow(true);
    DebrisMeshComponent->SetCanEverAffectNavigation(false);
    DebrisMeshComponent->SetGenerateOverlapEvents(false);
    DebrisMeshComponent->bUseAsyncCooking = false;
    DebrisMeshComponent->bUseComplexAsSimpleCollision = false;
}

void ARedFactionUnrealGeoDebrisActor::BeginPlay()
{
    Super::BeginPlay();

    if (DebrisMeshComponent)
    {
        DebrisMeshComponent->OnComponentHit.AddUniqueDynamic(
            this,
            &ARedFactionUnrealGeoDebrisActor::HandleDebrisHit);
    }

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionUnrealGeoDebrisActor::HandleGraphicsPipelineChanged);
        }
    }

    if (bPendingWorldReentryRestore && bShardConfigured)
    {
        SetActorLocationAndRotation(
            DebrisState.WorldLocation,
            DebrisState.WorldRotation,
            false,
            nullptr,
            ETeleportType::TeleportPhysics);

        FString BuildError;
        if (BuildShardGeometry(BuildError))
        {
            ApplyShardMotion();
            if (bShardPaused)
            {
                DebrisMeshComponent->SetSimulatePhysics(false);
            }
            bPendingWorldReentryRestore = false;
        }
        else
        {
            UE_LOG(
                LogRedFactionUnrealGeoDebris,
                Error,
                TEXT("Failed to restore shard %d after world reentry: %s"),
                DebrisState.DebrisId,
                *BuildError);
        }
    }
    else
    {
        RefreshGraphicsPipelineVisual();
    }
}

void ARedFactionUnrealGeoDebrisActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }

    if (EndPlayReason == EEndPlayReason::RemovedFromWorld)
    {
        if (bShardConfigured)
        {
            CaptureShardRuntimeFields(DebrisState);
        }
        bPendingWorldReentryRestore = bShardConfigured;
    }
    else
    {
        ReleaseRuntimeMemory();
    }
    Super::EndPlay(EndPlayReason);
}

void ARedFactionUnrealGeoDebrisActor::Destroyed()
{
    ReleaseRuntimeMemory();
    Super::Destroyed();
}

void ARedFactionUnrealGeoDebrisActor::ReleaseRuntimeMemory()
{
    if (DebrisMeshComponent)
    {
        DebrisMeshComponent->SetSimulatePhysics(false);
        DebrisMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        DebrisMeshComponent->SetGenerateOverlapEvents(false);
        DebrisMeshComponent->ClearCollisionConvexMeshes();
        DebrisMeshComponent->ClearAllMeshSections();
        DebrisMeshComponent->EmptyOverrideMaterials();
        DebrisMeshComponent->SetPhysMaterialOverride(nullptr);
    }

    RfPhysicsMaterial = nullptr;
    DebrisState = FUnrealGeoDebrisState();
    bShardConfigured = false;
    bShardPaused = false;
    bWasSleepingBeforePause = false;
    bPendingWorldReentryRestore = false;
    PausedLinearVelocity = FVector::ZeroVector;
    PausedAngularVelocityDegrees = FVector::ZeroVector;
}

void ARedFactionUnrealGeoDebrisActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME(ARedFactionUnrealGeoDebrisActor, DebrisState);
}

bool ARedFactionUnrealGeoDebrisActor::ConfigureShard(const FUnrealGeoDebrisState& InState, FString& OutError)
{
    if (!ValidateUnrealGeoDebrisState(InState, OutError))
    {
        return false;
    }

    DebrisState = InState;
    SetActorLocationAndRotation(DebrisState.WorldLocation, DebrisState.WorldRotation, false, nullptr, ETeleportType::TeleportPhysics);
    if (!BuildShardGeometry(OutError))
    {
        return false;
    }

    ApplyShardMotion();
    bShardConfigured = true;
    ForceNetUpdate();
    OutError.Reset();
    return true;
}

FUnrealGeoDebrisState ARedFactionUnrealGeoDebrisActor::CaptureShardState() const
{
    FUnrealGeoDebrisState CapturedState = DebrisState;
    CaptureShardRuntimeFields(CapturedState);
    return CapturedState;
}

bool ARedFactionUnrealGeoDebrisActor::CaptureShardRuntimeState(
    FUnrealGeoDebrisState& InOutState) const
{
    if (!bShardConfigured ||
        InOutState.DebrisId != DebrisState.DebrisId ||
        InOutState.OperationSequence != DebrisState.OperationSequence ||
        InOutState.Pipeline != DebrisState.Pipeline ||
        InOutState.GeometryKind != DebrisState.GeometryKind ||
        InOutState.GeometryHash != DebrisState.GeometryHash)
    {
        return false;
    }

    CaptureShardRuntimeFields(InOutState);
    return true;
}

void ARedFactionUnrealGeoDebrisActor::CaptureShardRuntimeFields(
    FUnrealGeoDebrisState& InOutState) const
{
    InOutState.CurrentRestitution = DebrisState.CurrentRestitution;
    InOutState.WorldLocation = GetActorLocation();
    InOutState.WorldRotation = GetActorRotation();
    if (DebrisMeshComponent)
    {
        InOutState.LinearVelocity = bShardPaused
            ? PausedLinearVelocity
            : DebrisMeshComponent->GetPhysicsLinearVelocity();
        InOutState.AngularVelocityDegrees = bShardPaused
            ? PausedAngularVelocityDegrees
            : DebrisMeshComponent->GetPhysicsAngularVelocityInDegrees();
        InOutState.bSleeping = bShardPaused
            ? bWasSleepingBeforePause
            : !DebrisMeshComponent->IsAnyRigidBodyAwake();
    }
}

void ARedFactionUnrealGeoDebrisActor::SetShardPaused(const bool bPaused)
{
    if (!DebrisMeshComponent || bShardPaused == bPaused)
    {
        return;
    }

    if (bPaused)
    {
        bWasSleepingBeforePause =
            !DebrisMeshComponent->IsAnyRigidBodyAwake();
        PausedLinearVelocity = DebrisMeshComponent->GetPhysicsLinearVelocity();
        PausedAngularVelocityDegrees = DebrisMeshComponent->GetPhysicsAngularVelocityInDegrees();
        DebrisMeshComponent->SetSimulatePhysics(false);
        bShardPaused = true;
        return;
    }

    bShardPaused = false;
    DebrisMeshComponent->SetSimulatePhysics(true);
    DebrisMeshComponent->SetPhysicsLinearVelocity(PausedLinearVelocity);
    DebrisMeshComponent->SetPhysicsAngularVelocityInDegrees(PausedAngularVelocityDegrees);
    if (bWasSleepingBeforePause)
    {
        DebrisMeshComponent->PutRigidBodyToSleep();
    }
}

void ARedFactionUnrealGeoDebrisActor::RefreshGraphicsPipelineVisual()
{
    RefreshGraphicsPipelineVisual(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

void ARedFactionUnrealGeoDebrisActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (!bShardConfigured)
    {
        return;
    }

    TArray<FRedFactionMeshSection> Sections;
    TArray<TArray<FVector>> IgnoredConvexHulls;
    FString RefreshError;
    if (!ValidateUnrealGeoDebrisState(DebrisState, RefreshError) ||
        !BuildUnrealGeoShardMeshData(
            DebrisState,
            Sections,
            IgnoredConvexHulls) ||
        !URedFactionImportLibrary::RefreshProceduralMeshMaterials(
            this,
            DebrisMeshComponent,
            Sections,
            RefreshError,
            GraphicsPipeline))
    {
        if (RefreshError.IsEmpty())
        {
            RefreshError = TEXT(
                "The authoritative debris payload did not produce render sections.");
        }
        UE_LOG(
            LogRedFactionUnrealGeoDebris,
            Warning,
            TEXT("Failed to rebind shard %d for the %s graphics pipeline without disturbing Chaos state: %s"),
            DebrisState.DebrisId,
            *URedFactionGraphicsPipelineSubsystem::DescribeGraphicsPipeline(
                GraphicsPipeline),
            *RefreshError);
    }
}

void ARedFactionUnrealGeoDebrisActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    RefreshGraphicsPipelineVisual(NewPipeline);
}

void ARedFactionUnrealGeoDebrisActor::OnRep_DebrisState()
{
    FString BuildError;
    SetActorLocationAndRotation(DebrisState.WorldLocation, DebrisState.WorldRotation, false, nullptr, ETeleportType::TeleportPhysics);
    if (!BuildShardGeometry(BuildError))
    {
        UE_LOG(LogRedFactionUnrealGeoDebris, Error, TEXT("Failed to build replicated shard %d: %s"), DebrisState.DebrisId, *BuildError);
        return;
    }

    ApplyShardMotion();
    bShardConfigured = true;
}

bool ARedFactionUnrealGeoDebrisActor::BuildShardGeometry(FString& OutError)
{
    if (!DebrisMeshComponent)
    {
        OutError = TEXT("UnrealGeo debris procedural mesh component is unavailable.");
        return false;
    }

    if (!ValidateUnrealGeoDebrisState(DebrisState, OutError))
    {
        return false;
    }

    TArray<FRedFactionMeshSection> Sections;
    TArray<TArray<FVector>> ConvexHulls;
    if (!BuildUnrealGeoShardMeshData(DebrisState, Sections, ConvexHulls))
    {
        OutError = TEXT("UnrealGeo debris has no supported authoritative geometry payload.");
        return false;
    }

    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            DebrisMeshComponent,
            Sections,
            false,
            OutError))
    {
        return false;
    }

    DebrisMeshComponent->bUseComplexAsSimpleCollision = false;
    DebrisMeshComponent->ClearCollisionConvexMeshes();
    for (const TArray<FVector>& ConvexHull : ConvexHulls)
    {
        DebrisMeshComponent->AddCollisionConvexMesh(ConvexHull);
    }
    DebrisMeshComponent->SetCollisionProfileName(TEXT("PhysicsActor"));
    DebrisMeshComponent->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    DebrisMeshComponent->SetNotifyRigidBodyCollision(true);
    DebrisMeshComponent->SetEnableGravity(true);
    DebrisMeshComponent->SetLinearDamping(0.0f);
    DebrisMeshComponent->SetAngularDamping(0.0f);
    DebrisMeshComponent->SetPhysicsMaxAngularVelocityInDegrees(
        FMath::RadiansToDegrees(RedFactionDebrisMaximumAngularSpeedRadians));
    ApplyRfPhysicsMaterial();
    DebrisMeshComponent->SetSimulatePhysics(true);
    DebrisMeshComponent->SetMassOverrideInKg(NAME_None, FMath::Max(DebrisState.MassKg, 0.1f), true);
    OutError.Reset();
    return true;
}

void ARedFactionUnrealGeoDebrisActor::ApplyShardMotion()
{
    if (!DebrisMeshComponent)
    {
        return;
    }

    DebrisMeshComponent->SetPhysicsLinearVelocity(DebrisState.LinearVelocity);
    DebrisMeshComponent->SetPhysicsAngularVelocityInDegrees(DebrisState.AngularVelocityDegrees);
    if (DebrisState.bSleeping)
    {
        DebrisMeshComponent->PutRigidBodyToSleep();
    }
    else
    {
        DebrisMeshComponent->WakeAllRigidBodies();
    }
}

void ARedFactionUnrealGeoDebrisActor::HandleDebrisHit(
    UPrimitiveComponent* HitComponent,
    AActor* OtherActor,
    UPrimitiveComponent* OtherComponent,
    const FVector NormalImpulse,
    const FHitResult& Hit)
{
    static_cast<void>(OtherActor);
    static_cast<void>(OtherComponent);
    static_cast<void>(Hit);

    if (!HasAuthority() ||
        !DebrisMeshComponent ||
        HitComponent != DebrisMeshComponent ||
        NormalImpulse.IsNearlyZero())
    {
        return;
    }

    DebrisState.CurrentRestitution = FMath::Clamp(
        DebrisState.CurrentRestitution * RedFactionDebrisRestitutionDecay,
        0.0f,
        1.0f);
    ApplyRfPhysicsMaterial();

    const bool bShouldSleep = ShouldDeactivateRfDebris(
        DebrisState.CurrentRestitution,
        DebrisMeshComponent->GetPhysicsLinearVelocity(),
        DebrisMeshComponent->GetPhysicsAngularVelocityInDegrees());
    if (bShouldSleep)
    {
        DebrisMeshComponent->SetPhysicsLinearVelocity(FVector::ZeroVector);
        DebrisMeshComponent->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
        DebrisMeshComponent->PutRigidBodyToSleep();
    }

    // DebrisState is replicated as one descriptor. Capture motion with the
    // changed restitution so OnRep never applies an old spawn transform.
    CaptureShardRuntimeFields(DebrisState);
    DebrisState.bSleeping = bShouldSleep;
    ForceNetUpdate();
}

void ARedFactionUnrealGeoDebrisActor::ApplyRfPhysicsMaterial()
{
    if (!DebrisMeshComponent ||
        !IsRedFactionMaterialIdValid(DebrisState.PhysicsMaterialId))
    {
        return;
    }

    if (!RfPhysicsMaterial)
    {
        RfPhysicsMaterial = NewObject<UPhysicalMaterial>(this);
    }
    if (!RfPhysicsMaterial)
    {
        return;
    }

    const FRedFactionMaterialPhysics& Material =
        GetRedFactionMaterialPhysics(DebrisState.PhysicsMaterialId);
    RfPhysicsMaterial->Friction = FMath::Max(Material.Friction, 0.0f);
    RfPhysicsMaterial->Restitution = FMath::Clamp(
        DebrisState.CurrentRestitution,
        0.0f,
        1.0f);
    RfPhysicsMaterial->Density = FMath::Max(
        Material.DensityKilogramsPerCubicMeter / 1000.0f,
        0.001f);
    RfPhysicsMaterial->bOverrideFrictionCombineMode = true;
    RfPhysicsMaterial->FrictionCombineMode = EFrictionCombineMode::Average;
    RfPhysicsMaterial->bOverrideRestitutionCombineMode = true;
    RfPhysicsMaterial->RestitutionCombineMode = EFrictionCombineMode::Multiply;
    RfPhysicsMaterial->SleepLinearVelocityThreshold =
        RedFactionDebrisSleepLinearSpeedCentimeters;
    RfPhysicsMaterial->SleepAngularVelocityThreshold =
        FMath::RadiansToDegrees(RedFactionDebrisSleepAngularSpeedRadians);
    DebrisMeshComponent->SetPhysMaterialOverride(RfPhysicsMaterial);
}
