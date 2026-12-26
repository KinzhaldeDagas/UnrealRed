#include "RedFactionImportedLevelActor.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGlassPhysics.h"
#include "RedFactionGlassShardActor.h"
#include "RedFactionMaterialPhysics.h"
#include "RedFactionWeaponImpactDecalActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionImportedLevelGlass, Log, All);

namespace
{
    constexpr uint64 GlassFnvOffsetBasis = 1469598103934665603ull;
    constexpr uint64 GlassFnvPrime = 1099511628211ull;
    constexpr double GlassPositionQuantizationScale = 10.0;
    constexpr float GlassFallbackPlaneToleranceCentimeters = 0.75f;
    constexpr float GlassFallbackNormalAlignment = 0.995f;
    constexpr double GlassNetworkPresentationFreshnessSeconds = 3.0;
    constexpr double GlassNetworkClockSkewToleranceSeconds = 0.25;

    double ResolveGlassServerWorldTimeSeconds(const UWorld* World)
    {
        if (!World)
        {
            return -1.0;
        }
        if (const AGameStateBase* GameState = World->GetGameState())
        {
            return GameState->GetServerWorldTimeSeconds();
        }
        return World->GetTimeSeconds();
    }

    bool IsGlassPresentationFresh(
        const double ServerWorldTimeSecondsAtBreak,
        const double CurrentServerWorldTimeSeconds)
    {
        if (!FMath::IsFinite(ServerWorldTimeSecondsAtBreak) ||
            !FMath::IsFinite(CurrentServerWorldTimeSeconds) ||
            ServerWorldTimeSecondsAtBreak < 0.0 ||
            CurrentServerWorldTimeSeconds < 0.0)
        {
            return false;
        }
        const double AgeSeconds =
            CurrentServerWorldTimeSeconds - ServerWorldTimeSecondsAtBreak;
        return AgeSeconds >= -GlassNetworkClockSkewToleranceSeconds &&
            AgeSeconds <= GlassNetworkPresentationFreshnessSeconds;
    }

    struct FQuantizedGlassPosition
    {
        int64 X = 0;
        int64 Y = 0;
        int64 Z = 0;

        bool operator<(const FQuantizedGlassPosition& Other) const
        {
            if (X != Other.X)
            {
                return X < Other.X;
            }
            if (Y != Other.Y)
            {
                return Y < Other.Y;
            }
            return Z < Other.Z;
        }
    };

    FQuantizedGlassPosition QuantizeGlassPosition(const FVector& Position)
    {
        FQuantizedGlassPosition Result;
        Result.X = FMath::RoundToInt64(Position.X * GlassPositionQuantizationScale);
        Result.Y = FMath::RoundToInt64(Position.Y * GlassPositionQuantizationScale);
        Result.Z = FMath::RoundToInt64(Position.Z * GlassPositionQuantizationScale);
        return Result;
    }

    void HashGlassInt64(uint64& InOutHash, const int64 Value)
    {
        uint64 Bits = static_cast<uint64>(Value);
        for (int32 ByteIndex = 0; ByteIndex < 8; ++ByteIndex)
        {
            InOutHash ^= Bits & 0xffull;
            InOutHash *= GlassFnvPrime;
            Bits >>= 8;
        }
    }

    uint64 HashGlassPosition(const FVector& Position)
    {
        const FQuantizedGlassPosition Quantized = QuantizeGlassPosition(Position);
        uint64 Hash = GlassFnvOffsetBasis;
        HashGlassInt64(Hash, Quantized.X);
        HashGlassInt64(Hash, Quantized.Y);
        HashGlassInt64(Hash, Quantized.Z);
        return Hash;
    }

    int64 HashGlassTriangle(
        const FVector& A,
        const FVector& B,
        const FVector& C)
    {
        TArray<FQuantizedGlassPosition, TInlineAllocator<3>> Vertices;
        Vertices.Add(QuantizeGlassPosition(A));
        Vertices.Add(QuantizeGlassPosition(B));
        Vertices.Add(QuantizeGlassPosition(C));
        Vertices.Sort();
        uint64 Hash = GlassFnvOffsetBasis;
        for (const FQuantizedGlassPosition& Vertex : Vertices)
        {
            HashGlassInt64(Hash, Vertex.X);
            HashGlassInt64(Hash, Vertex.Y);
            HashGlassInt64(Hash, Vertex.Z);
        }
        return static_cast<int64>(Hash);
    }

    uint64 HashGlassEdge(const FVector& A, const FVector& B)
    {
        uint64 AHash = HashGlassPosition(A);
        uint64 BHash = HashGlassPosition(B);
        if (AHash > BHash)
        {
            Swap(AHash, BHash);
        }
        uint64 Hash = GlassFnvOffsetBasis;
        HashGlassInt64(Hash, static_cast<int64>(AHash));
        HashGlassInt64(Hash, static_cast<int64>(BHash));
        return Hash;
    }

    bool ResolveSectionTriangle(
        const FRedFactionMeshSection& Section,
        const int32 TriangleIndex,
        int32& OutI0,
        int32& OutI1,
        int32& OutI2)
    {
        const int32 IndexOffset = TriangleIndex * 3;
        if (!Section.Indices.IsValidIndex(IndexOffset + 2))
        {
            return false;
        }
        OutI0 = Section.Indices[IndexOffset];
        OutI1 = Section.Indices[IndexOffset + 1];
        OutI2 = Section.Indices[IndexOffset + 2];
        return Section.Positions.IsValidIndex(OutI0) &&
            Section.Positions.IsValidIndex(OutI1) &&
            Section.Positions.IsValidIndex(OutI2);
    }

    int32 FindClosestGlassTriangle(
        const FRedFactionMeshSection& Section,
        const FVector& LocalImpactPoint)
    {
        if (LocalImpactPoint.ContainsNaN()) return INDEX_NONE;
        int32 ClosestTriangleIndex = INDEX_NONE;
        // Collision hits can outlive a synchronous pane removal (pellets,
        // piercing contacts and direct-plus-radial impacts). Never redirect
        // such a hit onto an unrelated surviving pane in the same section.
        double ClosestDistanceSquared = FMath::Square(double(GlassFallbackPlaneToleranceCentimeters));
        const int32 TriangleCount = Section.Indices.Num() / 3;
        for (int32 TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
        {
            int32 I0 = INDEX_NONE;
            int32 I1 = INDEX_NONE;
            int32 I2 = INDEX_NONE;
            if (!ResolveSectionTriangle(Section, TriangleIndex, I0, I1, I2))
            {
                continue;
            }
            const FVector ClosestPoint = FMath::ClosestPointOnTriangleToPoint(
                LocalImpactPoint,
                Section.Positions[I0],
                Section.Positions[I1],
                Section.Positions[I2]);
            const double DistanceSquared = FVector::DistSquared(
                LocalImpactPoint,
                ClosestPoint);
            if (DistanceSquared < ClosestDistanceSquared)
            {
                ClosestDistanceSquared = DistanceSquared;
                ClosestTriangleIndex = TriangleIndex;
            }
        }
        return ClosestTriangleIndex;
    }

    bool ResolveGlassBlastContact(
        const FRedFactionMeshSection& Section,
        const int32 TriangleIndex,
        const FTransform& LevelTransform,
        const FVector& WorldOrigin,
        const double RadiusSquared,
        FVector& OutClosestPoint,
        FVector& OutNormal,
        double& OutDistanceSquared)
    {
        int32 I0 = INDEX_NONE;
        int32 I1 = INDEX_NONE;
        int32 I2 = INDEX_NONE;
        if (!ResolveSectionTriangle(
                Section,
                TriangleIndex,
                I0,
                I1,
                I2))
        {
            return false;
        }

        const FVector WorldA = LevelTransform.TransformPosition(
            Section.Positions[I0]);
        const FVector WorldB = LevelTransform.TransformPosition(
            Section.Positions[I1]);
        const FVector WorldC = LevelTransform.TransformPosition(
            Section.Positions[I2]);
        OutClosestPoint = FMath::ClosestPointOnTriangleToPoint(
            WorldOrigin,
            WorldA,
            WorldB,
            WorldC);
        OutDistanceSquared = FVector::DistSquared(
            WorldOrigin,
            OutClosestPoint);
        if (OutDistanceSquared > RadiusSquared)
        {
            return false;
        }
        OutNormal = FVector::CrossProduct(
            WorldB - WorldA,
            WorldC - WorldA).GetSafeNormal();
        return true;
    }

    void GatherConnectedCoplanarGlassTriangles(
        const FRedFactionMeshSection& Section,
        const int32 SeedTriangleIndex,
        TBitArray<>& OutRemovedTriangles)
    {
        const int32 TriangleCount = Section.Indices.Num() / 3;
        OutRemovedTriangles.Init(false, TriangleCount);
        int32 SeedI0 = INDEX_NONE;
        int32 SeedI1 = INDEX_NONE;
        int32 SeedI2 = INDEX_NONE;
        if (!ResolveSectionTriangle(
                Section,
                SeedTriangleIndex,
                SeedI0,
                SeedI1,
                SeedI2))
        {
            return;
        }

        const FVector SeedNormal = FVector::CrossProduct(
            Section.Positions[SeedI1] - Section.Positions[SeedI0],
            Section.Positions[SeedI2] - Section.Positions[SeedI0]).GetSafeNormal();
        if (SeedNormal.IsNearlyZero())
        {
            OutRemovedTriangles[SeedTriangleIndex] = true;
            return;
        }
        const double SeedPlaneW = FVector::DotProduct(
            SeedNormal,
            Section.Positions[SeedI0]);

        TBitArray<> CandidateTriangles(false, TriangleCount);
        TMultiMap<uint64, int32> TrianglesByEdge;
        for (int32 TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
        {
            int32 I0 = INDEX_NONE;
            int32 I1 = INDEX_NONE;
            int32 I2 = INDEX_NONE;
            if (!ResolveSectionTriangle(Section, TriangleIndex, I0, I1, I2))
            {
                continue;
            }
            const FVector TriangleNormal = FVector::CrossProduct(
                Section.Positions[I1] - Section.Positions[I0],
                Section.Positions[I2] - Section.Positions[I0]).GetSafeNormal();
            const float NormalAlignment = FMath::Abs(FVector::DotProduct(
                SeedNormal,
                TriangleNormal));
            const double PlaneDistance = FMath::Abs(
                FVector::DotProduct(SeedNormal, Section.Positions[I0]) -
                SeedPlaneW);
            if (NormalAlignment < GlassFallbackNormalAlignment ||
                PlaneDistance > GlassFallbackPlaneToleranceCentimeters)
            {
                continue;
            }
            CandidateTriangles[TriangleIndex] = true;
            TrianglesByEdge.Add(
                HashGlassEdge(Section.Positions[I0], Section.Positions[I1]),
                TriangleIndex);
            TrianglesByEdge.Add(
                HashGlassEdge(Section.Positions[I1], Section.Positions[I2]),
                TriangleIndex);
            TrianglesByEdge.Add(
                HashGlassEdge(Section.Positions[I2], Section.Positions[I0]),
                TriangleIndex);
        }

        TArray<int32> PendingTriangles = {SeedTriangleIndex};
        while (!PendingTriangles.IsEmpty())
        {
            const int32 TriangleIndex = PendingTriangles.Pop(EAllowShrinking::No);
            if (!CandidateTriangles.IsValidIndex(TriangleIndex) ||
                !CandidateTriangles[TriangleIndex] ||
                OutRemovedTriangles[TriangleIndex])
            {
                continue;
            }
            OutRemovedTriangles[TriangleIndex] = true;
            int32 I0 = INDEX_NONE;
            int32 I1 = INDEX_NONE;
            int32 I2 = INDEX_NONE;
            if (!ResolveSectionTriangle(Section, TriangleIndex, I0, I1, I2))
            {
                continue;
            }
            const uint64 EdgeHashes[3] = {
                HashGlassEdge(Section.Positions[I0], Section.Positions[I1]),
                HashGlassEdge(Section.Positions[I1], Section.Positions[I2]),
                HashGlassEdge(Section.Positions[I2], Section.Positions[I0])};
            for (const uint64 EdgeHash : EdgeHashes)
            {
                TArray<int32, TInlineAllocator<8>> AdjacentTriangles;
                TrianglesByEdge.MultiFind(EdgeHash, AdjacentTriangles);
                for (const int32 AdjacentTriangle : AdjacentTriangles)
                {
                    if (!OutRemovedTriangles[AdjacentTriangle])
                    {
                        PendingTriangles.Add(AdjacentTriangle);
                    }
                }
            }
        }
    }

    template <typename ElementType>
    void FilterGlassTriangleMetadata(
        TArray<ElementType>& Values,
        const TBitArray<>& RemovedTriangles)
    {
        if (Values.IsEmpty())
        {
            return;
        }
        if (Values.Num() != RemovedTriangles.Num())
        {
            Values.Reset();
            return;
        }
        TArray<ElementType> RemainingValues;
        RemainingValues.Reserve(
            Values.Num() - RemovedTriangles.CountSetBits());
        for (int32 TriangleIndex = 0;
             TriangleIndex < Values.Num();
             ++TriangleIndex)
        {
            if (!RemovedTriangles[TriangleIndex])
            {
                RemainingValues.Add(MoveTemp(Values[TriangleIndex]));
            }
        }
        Values = MoveTemp(RemainingValues);
    }

    void CaptureRemovedGlassTriangle(
        const FRedFactionMeshSection& Section,
        const int32 TriangleIndex,
        const FTransform& LevelTransform,
        FRedFactionGlassTriangle& OutTriangle)
    {
        int32 I0 = INDEX_NONE;
        int32 I1 = INDEX_NONE;
        int32 I2 = INDEX_NONE;
        ResolveSectionTriangle(Section, TriangleIndex, I0, I1, I2);
        const int32 Indices[3] = {I0, I1, I2};
        for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
        {
            const int32 VertexIndex = Indices[CornerIndex];
            OutTriangle.WorldPositions[CornerIndex] =
                LevelTransform.TransformPosition(Section.Positions[VertexIndex]);
            OutTriangle.UV0[CornerIndex] = Section.UV0.IsValidIndex(VertexIndex)
                ? Section.UV0[VertexIndex]
                : FVector2D::ZeroVector;
            OutTriangle.VertexColors[CornerIndex] =
                Section.VertexColors.IsValidIndex(VertexIndex)
                ? Section.VertexColors[VertexIndex]
                : FLinearColor::White;
        }
        OutTriangle.TextureName = Section.TextureName;
    }

    void RemoveGlassTrianglesFromSection(
        FRedFactionMeshSection& Section,
        const TBitArray<>& RemovedTriangles)
    {
        const int32 TriangleCount = Section.Indices.Num() / 3;
        const bool bAllTrianglesDoubleSided =
            Section.TriangleFlags.IsEmpty() &&
            Section.DoubleSidedTriangleCount == TriangleCount;
        TArray<int32> RemainingIndices;
        RemainingIndices.Reserve(
            Section.Indices.Num() - RemovedTriangles.CountSetBits() * 3);
        for (int32 TriangleIndex = 0;
             TriangleIndex < TriangleCount;
             ++TriangleIndex)
        {
            if (RemovedTriangles[TriangleIndex])
            {
                continue;
            }
            const int32 IndexOffset = TriangleIndex * 3;
            RemainingIndices.Add(Section.Indices[IndexOffset]);
            RemainingIndices.Add(Section.Indices[IndexOffset + 1]);
            RemainingIndices.Add(Section.Indices[IndexOffset + 2]);
        }
        Section.Indices = MoveTemp(RemainingIndices);
        FilterGlassTriangleMetadata(Section.TriangleFlags, RemovedTriangles);
        FilterGlassTriangleMetadata(
            Section.TriangleSourceFaceIndices,
            RemovedTriangles);
        FilterGlassTriangleMetadata(
            Section.TriangleSourceNormals,
            RemovedTriangles);
        FilterGlassTriangleMetadata(
            Section.TrianglePortalValues,
            RemovedTriangles);
        FilterGlassTriangleMetadata(
            Section.TriangleSourceFaceFlags,
            RemovedTriangles);
        FilterGlassTriangleMetadata(
            Section.TriangleProvenance,
            RemovedTriangles);
        FilterGlassTriangleMetadata(
            Section.TriangleUnrealGeoPipelines,
            RemovedTriangles);
        FilterGlassTriangleMetadata(
            Section.TriangleUnrealGeoOperationSequences,
            RemovedTriangles);
        FilterGlassTriangleMetadata(Section.TrianglePlanes, RemovedTriangles);

        Section.DoubleSidedTriangleCount = 0;
        if (!Section.TriangleFlags.IsEmpty())
        {
            constexpr int32 V3dTriangleDoubleSidedFlag = 0x20;
            for (const int32 TriangleFlags : Section.TriangleFlags)
            {
                Section.DoubleSidedTriangleCount +=
                    (TriangleFlags & V3dTriangleDoubleSidedFlag) != 0 ? 1 : 0;
            }
        }
        else if (bAllTrianglesDoubleSided)
        {
            Section.DoubleSidedTriangleCount = Section.Indices.Num() / 3;
        }
        Section.SamePositionVertexOffsets.Reset();
        Section.OriginalVertexIndexMap.Reset();
        Section.MorphVertexMap.Reset();
    }

    int32 ResolveLastGlassSequence(
        const TArray<FRedFactionGlassBreakRecord>& Records)
    {
        int32 LastSequence = INDEX_NONE;
        for (const FRedFactionGlassBreakRecord& Record : Records)
        {
            LastSequence = FMath::Max(LastSequence, Record.Sequence);
        }
        return LastSequence;
    }
}

void ARedFactionImportedLevelActor::SetGlassPipeline(
    const ERedFactionGlassPipeline NewGlassPipeline)
{
    const ERedFactionGlassPipeline ResolvedPipeline =
        ResolveRedFactionGlassPipeline(NewGlassPipeline);
    if (GlassPipeline == ResolvedPipeline)
    {
        return;
    }
    GlassPipeline = ResolvedPipeline;
    if (HasAuthority())
    {
        ForceNetUpdate();
    }
}

void ARedFactionImportedLevelActor::OnRep_GlassPipeline()
{
    GlassPipeline = ResolveRedFactionGlassPipeline(GlassPipeline);
    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGlassPipelineSubsystem* Subsystem =
                GameInstance->GetSubsystem<URedFactionGlassPipelineSubsystem>())
        {
            Subsystem->SetGlassPipeline(GlassPipeline);
        }
    }
}

bool ARedFactionImportedLevelActor::ApplyGlassImpact(
    const FHitResult& ImpactResult,
    const FVector& WorldImpulseDirection,
    const float ImpulseStrength,
    FString& OutError)
{
    if (!HasAuthority())
    {
        OutError = TEXT("Glass impacts must be applied by authority.");
        return false;
    }
    if (ImpactResult.ImpactPoint.ContainsNaN() || ImpactResult.ImpactNormal.ContainsNaN() ||
        WorldImpulseDirection.ContainsNaN() || !FMath::IsFinite(ImpulseStrength))
    {
        OutError = TEXT("Glass impact position, normal, direction and strength must be finite.");
        return false;
    }
    if (!IsImportedLevelReadyForNetworkGameplay() ||
        ImportedBaseMeshSections.IsEmpty())
    {
        OutError = TEXT("Glass impacts require a ready imported level.");
        return false;
    }
    const UPrimitiveComponent* HitComponent = ImpactResult.GetComponent();
    if (!HitComponent || HitComponent != ProceduralMeshComponent ||
        ImpactResult.FaceIndex == INDEX_NONE)
    {
        OutError = TEXT("The impact does not identify an imported level collision face.");
        return false;
    }

    int32 SectionIndex = INDEX_NONE;
    // Not the engine's face lookup, which also counts non-colliding sections.
    ResolveImpactMeshSectionIndex(ImpactResult, SectionIndex);
    if (!ImportedMeshSections.IsValidIndex(SectionIndex) ||
        !IsRedFactionGlassTextureName(
            ImportedMeshSections[SectionIndex].TextureName))
    {
        OutError = TEXT("The imported collision face is not RF Glass material id 9.");
        return false;
    }

    const FRedFactionMeshSection& HitSection = ImportedMeshSections[SectionIndex];
    const FVector LocalImpactPoint = GetActorTransform().InverseTransformPosition(
        ImpactResult.ImpactPoint);
    const int32 HitTriangleIndex = FindClosestGlassTriangle(
        HitSection,
        LocalImpactPoint);
    if (HitTriangleIndex == INDEX_NONE)
    {
        OutError = TEXT("The glass pane at the impact is already absent or outside the source contact tolerance.");
        return false;
    }

    FRedFactionGlassBreakRecord Record;
    Record.LevelGeneration = AppliedImportedLevelDescriptor.Generation;
    Record.Sequence = NextGlassBreakSequence;
    Record.Pipeline = ResolveRedFactionGlassPipeline(GlassPipeline);
    Record.UnrealGeoOperationCountAtBreak = UnrealGeoOperationHistory.Num();
    Record.ServerWorldTimeSecondsAtBreak =
        ResolveGlassServerWorldTimeSeconds(GetWorld());
    Record.SourceSectionIndex = SectionIndex;
    Record.SourceRoomIndex = HitSection.SourceRoomIndex;
    Record.SourceRoomId = HitSection.SourceRoomId;
    const int32 HitTriangleCount = HitSection.Indices.Num() / 3;
    Record.SourceFaceIndex =
        HitSection.TriangleSourceFaceIndices.Num() == HitTriangleCount
        ? HitSection.TriangleSourceFaceIndices[HitTriangleIndex]
        : INDEX_NONE;
    Record.TextureName = HitSection.TextureName;
    Record.WorldImpactPoint = ImpactResult.ImpactPoint;
    Record.WorldImpactNormal = ImpactResult.ImpactNormal.GetSafeNormal();
    if (Record.WorldImpactNormal.IsNearlyZero())
    {
        Record.WorldImpactNormal = FVector::UpVector;
    }
    Record.WorldImpulseDirection = WorldImpulseDirection.GetSafeNormal();
    if (Record.WorldImpulseDirection.IsNearlyZero())
    {
        Record.WorldImpulseDirection = -Record.WorldImpactNormal;
    }
    Record.bUseDirectionalShardLaunch = true;
    Record.ImpulseStrength = FMath::IsFinite(ImpulseStrength)
        ? FMath::Max(ImpulseStrength, 0.0f)
        : 0.0f;

    if (Record.SourceFaceIndex == INDEX_NONE)
    {
        TBitArray<> ConnectedTriangles;
        GatherConnectedCoplanarGlassTriangles(
            HitSection,
            HitTriangleIndex,
            ConnectedTriangles);
        for (TConstSetBitIterator<> It(ConnectedTriangles); It; ++It)
        {
            int32 I0 = INDEX_NONE;
            int32 I1 = INDEX_NONE;
            int32 I2 = INDEX_NONE;
            if (ResolveSectionTriangle(HitSection, It.GetIndex(), I0, I1, I2))
            {
                Record.TriangleHashes.Add(HashGlassTriangle(
                    HitSection.Positions[I0],
                    HitSection.Positions[I1],
                    HitSection.Positions[I2]));
            }
        }
        Record.TriangleHashes.Sort();
    }

    if (!ApplyGlassBreakRecord(Record, false, true, OutError))
    {
        return false;
    }

    GlassBreakHistory.Add(Record);
    ++NextGlassBreakSequence;
    LastObservedGlassBreakSequence = Record.Sequence;
    ForceNetUpdate();
    UE_LOG(
        LogRedFactionImportedLevelGlass,
        Log,
        TEXT("Broke RF glass pane sequence=%d pipeline=%s room=%d face=%d triangles=%d texture=%s."),
        Record.Sequence,
        *URedFactionGlassPipelineSubsystem::DescribeGlassPipeline(Record.Pipeline),
        Record.SourceRoomIndex,
        Record.SourceFaceIndex,
        Record.RemovedTriangleCount,
        *Record.TextureName);
    OutError.Reset();
    return true;
}

int32 ARedFactionImportedLevelActor::ApplyGlassRadialDamage(
    const FVector& WorldOrigin,
    const float Radius,
    const float ImpulseStrength,
    const int32 MaximumPaneCount,
    FString& OutError)
{
    if (!HasAuthority())
    {
        OutError = TEXT("Radial glass damage must be applied by authority.");
        return 0;
    }
    if (!IsImportedLevelReadyForNetworkGameplay() ||
        ImportedBaseMeshSections.IsEmpty())
    {
        OutError = TEXT("Radial glass damage requires a ready imported level.");
        return 0;
    }
    if (WorldOrigin.ContainsNaN() ||
        !FMath::IsFinite(Radius) ||
        Radius <= KINDA_SMALL_NUMBER ||
        MaximumPaneCount <= 0)
    {
        OutError = TEXT("Radial glass damage requires a finite origin, positive radius, and positive pane limit.");
        return 0;
    }
    OutError.Reset();
    const int32 RadialEventSequence = NextGlassBreakSequence;
    MulticastReactivateOriginalGlassShards(
        WorldOrigin,
        Radius,
        RadialEventSequence);

    struct FGlassRadialCandidate
    {
        FRedFactionGlassBreakRecord Record;
        FString Identity;
        double DistanceSquared = TNumericLimits<double>::Max();
    };

    const FTransform LevelTransform = GetActorTransform();
    const double RadiusSquared = FMath::Square(static_cast<double>(Radius));
    TArray<FGlassRadialCandidate> Candidates;
    TMap<FString, int32> CandidateIndexByIdentity;
    for (int32 SectionIndex = 0;
         SectionIndex < ImportedMeshSections.Num();
         ++SectionIndex)
    {
        const FRedFactionMeshSection& Section =
            ImportedMeshSections[SectionIndex];
        if (!IsRedFactionGlassTextureName(Section.TextureName))
        {
            continue;
        }

        const int32 TriangleCount = Section.Indices.Num() / 3;
        const bool bHasSourceFaceIdentity =
            Section.TriangleSourceFaceIndices.Num() == TriangleCount;
        for (int32 TriangleIndex = 0;
             TriangleIndex < TriangleCount;
             ++TriangleIndex)
        {
            FVector ClosestPoint = FVector::ZeroVector;
            FVector WorldNormal = FVector::ZeroVector;
            double DistanceSquared = 0.0;
            if (!ResolveGlassBlastContact(
                    Section,
                    TriangleIndex,
                    LevelTransform,
                    WorldOrigin,
                    RadiusSquared,
                    ClosestPoint,
                    WorldNormal,
                    DistanceSquared))
            {
                continue;
            }

            FGlassRadialCandidate Candidate;
            Candidate.DistanceSquared = DistanceSquared;
            Candidate.Record.LevelGeneration =
                AppliedImportedLevelDescriptor.Generation;
            Candidate.Record.Pipeline = ResolveRedFactionGlassPipeline(
                GlassPipeline);
            Candidate.Record.UnrealGeoOperationCountAtBreak =
                UnrealGeoOperationHistory.Num();
            Candidate.Record.ServerWorldTimeSecondsAtBreak =
                ResolveGlassServerWorldTimeSeconds(GetWorld());
            Candidate.Record.SourceSectionIndex = SectionIndex;
            Candidate.Record.SourceRoomIndex = Section.SourceRoomIndex;
            Candidate.Record.SourceRoomId = Section.SourceRoomId;
            Candidate.Record.SourceFaceIndex = bHasSourceFaceIdentity
                ? Section.TriangleSourceFaceIndices[TriangleIndex]
                : INDEX_NONE;
            Candidate.Record.TextureName = Section.TextureName;
            Candidate.Record.WorldImpactPoint = ClosestPoint;
            Candidate.Record.WorldImpactNormal = WorldNormal;
            if (Candidate.Record.WorldImpactNormal.IsNearlyZero())
            {
                Candidate.Record.WorldImpactNormal = FVector::UpVector;
            }
            Candidate.Record.WorldImpulseDirection =
                (ClosestPoint - WorldOrigin).GetSafeNormal();
            if (Candidate.Record.WorldImpulseDirection.IsNearlyZero())
            {
                Candidate.Record.WorldImpulseDirection =
                    Candidate.Record.WorldImpactNormal;
            }
            Candidate.Record.bUseDirectionalShardLaunch = false;
            Candidate.Record.ImpulseStrength =
                FMath::IsFinite(ImpulseStrength)
                    ? FMath::Max(ImpulseStrength, 0.0f)
                    : 0.0f;

            if (Candidate.Record.SourceFaceIndex != INDEX_NONE)
            {
                Candidate.Identity = FString::Printf(
                    TEXT("F|%s|%d|%d|%d"),
                    *Section.TextureName.ToLower(),
                    Section.SourceRoomIndex,
                    Section.SourceRoomId,
                    Candidate.Record.SourceFaceIndex);
            }
            else
            {
                TBitArray<> ConnectedTriangles;
                GatherConnectedCoplanarGlassTriangles(
                    Section,
                    TriangleIndex,
                    ConnectedTriangles);
                for (TConstSetBitIterator<> It(ConnectedTriangles); It; ++It)
                {
                    int32 ConnectedI0 = INDEX_NONE;
                    int32 ConnectedI1 = INDEX_NONE;
                    int32 ConnectedI2 = INDEX_NONE;
                    if (ResolveSectionTriangle(
                            Section,
                            It.GetIndex(),
                            ConnectedI0,
                            ConnectedI1,
                            ConnectedI2))
                    {
                        Candidate.Record.TriangleHashes.Add(HashGlassTriangle(
                            Section.Positions[ConnectedI0],
                            Section.Positions[ConnectedI1],
                            Section.Positions[ConnectedI2]));
                    }
                }
                Candidate.Record.TriangleHashes.Sort();
                Candidate.Identity = FString::Printf(
                    TEXT("H|%d|"),
                    SectionIndex);
                for (const int64 TriangleHash :
                     Candidate.Record.TriangleHashes)
                {
                    Candidate.Identity += FString::Printf(
                        TEXT("%lld,"),
                        static_cast<long long>(TriangleHash));
                }
            }

            if (Candidate.Identity.IsEmpty())
            {
                continue;
            }
            if (const int32* ExistingIndex =
                    CandidateIndexByIdentity.Find(Candidate.Identity))
            {
                if (Candidates[*ExistingIndex].DistanceSquared <=
                    Candidate.DistanceSquared)
                {
                    continue;
                }
                Candidates[*ExistingIndex] = MoveTemp(Candidate);
                continue;
            }
            const FString CandidateIdentity = Candidate.Identity;
            const int32 NewCandidateIndex = Candidates.Add(
                MoveTemp(Candidate));
            CandidateIndexByIdentity.Add(
                CandidateIdentity,
                NewCandidateIndex);
        }
    }

    Candidates.Sort([](
        const FGlassRadialCandidate& A,
        const FGlassRadialCandidate& B)
    {
        if (A.DistanceSquared != B.DistanceSquared)
        {
            return A.DistanceSquared < B.DistanceSquared;
        }
        return A.Identity.Compare(B.Identity, ESearchCase::CaseSensitive) < 0;
    });

    const int32 PaneLimit = FMath::Min(
        MaximumPaneCount,
        256);
    int32 BrokenPaneCount = 0;
    for (int32 CandidateIndex = 0;
         CandidateIndex < Candidates.Num() &&
             BrokenPaneCount < PaneLimit;
         ++CandidateIndex)
    {
        FRedFactionGlassBreakRecord Record =
            MoveTemp(Candidates[CandidateIndex].Record);
        Record.Sequence = NextGlassBreakSequence;
        FString BreakError;
        if (!ApplyGlassBreakRecord(Record, false, true, BreakError))
        {
            if (!BreakError.Contains(TEXT("already absent")))
            {
                OutError = FString::Printf(
                    TEXT("Radial glass break stopped after %d panes: %s"),
                    BrokenPaneCount,
                    *BreakError);
                break;
            }
            continue;
        }

        GlassBreakHistory.Add(Record);
        ++NextGlassBreakSequence;
        LastObservedGlassBreakSequence = Record.Sequence;
        ++BrokenPaneCount;
    }

    if (BrokenPaneCount > 0)
    {
        ForceNetUpdate();
        UE_LOG(
            LogRedFactionImportedLevelGlass,
            Log,
            TEXT("RF glass radial event broke %d authored panes pipeline=%s radius=%.2f origin=%s."),
            BrokenPaneCount,
            *URedFactionGlassPipelineSubsystem::DescribeGlassPipeline(
                GlassPipeline),
            Radius,
            *WorldOrigin.ToString());
    }
    return BrokenPaneCount;
}

void ARedFactionImportedLevelActor::MulticastStrikeGlassPieces_Implementation(
    const FVector Start,
    const FVector End,
    const float ImpulseStrength)
{
    if (auto* Glass = URedFactionGlassPhysicsSubsystem::Find(this))
    {
        Glass->Shoot(Start, End, ImpulseStrength);
    }
}

void ARedFactionImportedLevelActor::MulticastReactivateOriginalGlassShards_Implementation(
    const FVector WorldOrigin,
    const float RadiusCentimeters,
    const int32 RadialEventSequence)
{
    if (GetNetMode() == NM_DedicatedServer)
    {
        return;
    }
    if (auto* Glass = URedFactionGlassPhysicsSubsystem::Find(this))
    {
        Glass->Blast(WorldOrigin, RadiusCentimeters, 3200.0f);
    }
    ARedFactionGlassShardActor::ReactivateOriginalShardsForRadialDamage(
        this,
        WorldOrigin,
        RadiusCentimeters,
        RadialEventSequence,
        RadialEventSequence);
}

bool ARedFactionImportedLevelActor::ApplyGlassBreakRecord(
    FRedFactionGlassBreakRecord& InOutRecord,
    const bool bReplay,
    const bool bPresentShards,
    FString& OutError)
{
    if (InOutRecord.SourceFaceIndex == INDEX_NONE &&
        InOutRecord.TriangleHashes.IsEmpty())
    {
        OutError = TEXT("Glass break record has neither a source face nor stable triangle hashes.");
        return false;
    }
    if (!IsRedFactionGlassTextureName(InOutRecord.TextureName))
    {
        OutError = FString::Printf(
            TEXT("Glass break record texture %s is not RF Glass material id 9."),
            *InOutRecord.TextureName);
        return false;
    }

    TMap<int32, TBitArray<>> RemovedTrianglesBySection;
    if (InOutRecord.SourceFaceIndex != INDEX_NONE)
    {
        for (int32 SectionIndex = 0;
             SectionIndex < ImportedMeshSections.Num();
             ++SectionIndex)
        {
            const FRedFactionMeshSection& Section =
                ImportedMeshSections[SectionIndex];
            const int32 TriangleCount = Section.Indices.Num() / 3;
            if (!Section.TextureName.Equals(
                    InOutRecord.TextureName,
                    ESearchCase::IgnoreCase) ||
                Section.SourceRoomIndex != InOutRecord.SourceRoomIndex ||
                Section.SourceRoomId != InOutRecord.SourceRoomId ||
                Section.TriangleSourceFaceIndices.Num() != TriangleCount)
            {
                continue;
            }
            TBitArray<> RemovedTriangles(false, TriangleCount);
            for (int32 TriangleIndex = 0;
                 TriangleIndex < TriangleCount;
                 ++TriangleIndex)
            {
                RemovedTriangles[TriangleIndex] =
                    Section.TriangleSourceFaceIndices[TriangleIndex] ==
                    InOutRecord.SourceFaceIndex;
            }
            if (RemovedTriangles.CountSetBits() > 0)
            {
                RemovedTrianglesBySection.Add(
                    SectionIndex,
                    MoveTemp(RemovedTriangles));
            }
        }
    }
    else if (ImportedMeshSections.IsValidIndex(
                 InOutRecord.SourceSectionIndex))
    {
        const FRedFactionMeshSection& Section =
            ImportedMeshSections[InOutRecord.SourceSectionIndex];
        const int32 TriangleCount = Section.Indices.Num() / 3;
        TSet<int64> RequiredHashes;
        RequiredHashes.Append(InOutRecord.TriangleHashes);
        TBitArray<> RemovedTriangles(false, TriangleCount);
        for (int32 TriangleIndex = 0;
             TriangleIndex < TriangleCount;
             ++TriangleIndex)
        {
            int32 I0 = INDEX_NONE;
            int32 I1 = INDEX_NONE;
            int32 I2 = INDEX_NONE;
            if (ResolveSectionTriangle(
                    Section,
                    TriangleIndex,
                    I0,
                    I1,
                    I2) &&
                RequiredHashes.Contains(HashGlassTriangle(
                    Section.Positions[I0],
                    Section.Positions[I1],
                    Section.Positions[I2])))
            {
                RemovedTriangles[TriangleIndex] = true;
            }
        }
        if (RemovedTriangles.CountSetBits() > 0)
        {
            RemovedTrianglesBySection.Add(
                InOutRecord.SourceSectionIndex,
                MoveTemp(RemovedTriangles));
        }
    }

    int32 RemovedTriangleCount = 0;
    TArray<FRedFactionGlassTriangle> RemovedGlassTriangles;
    TArray<int32> DirtySectionIndices;
    TMap<int32, FRedFactionMeshSection> PreviousSections;
    const FTransform LevelTransform = GetActorTransform();
    for (const TPair<int32, TBitArray<>>& RemovedPair :
         RemovedTrianglesBySection)
    {
        if (!ImportedMeshSections.IsValidIndex(RemovedPair.Key))
        {
            continue;
        }
        FRedFactionMeshSection& Section = ImportedMeshSections[RemovedPair.Key];
        PreviousSections.Add(RemovedPair.Key, Section);
        for (TConstSetBitIterator<> It(RemovedPair.Value); It; ++It)
        {
            FRedFactionGlassTriangle& Triangle =
                RemovedGlassTriangles.AddDefaulted_GetRef();
            CaptureRemovedGlassTriangle(
                Section,
                It.GetIndex(),
                LevelTransform,
                Triangle);
            ++RemovedTriangleCount;
        }
        RemoveGlassTrianglesFromSection(Section, RemovedPair.Value);
        DirtySectionIndices.Add(RemovedPair.Key);
    }

    if (RemovedTriangleCount <= 0)
    {
        OutError = FString::Printf(
            TEXT("Glass pane room=%d face=%d is already absent or no longer matches its stable geometry."),
            InOutRecord.SourceRoomIndex,
            InOutRecord.SourceFaceIndex);
        return false;
    }

    FUnrealGeoTopologySnapshot StagedTopologySnapshot;
    const int64 StagedTopologyGeneration = FMath::Max<int64>(
        UnrealGeoTopologySnapshot.Generation + 1,
        1);
    if (!BuildRedFactionUnrealGeoTopologySnapshot(
            ImportedMeshSections,
            UnrealGeoChunkSize,
            StagedTopologyGeneration,
            StagedTopologySnapshot,
            OutError))
    {
        for (TPair<int32, FRedFactionMeshSection>& PreviousPair : PreviousSections)
        {
            ImportedMeshSections[PreviousPair.Key] = MoveTemp(PreviousPair.Value);
        }
        OutError = FString::Printf(
            TEXT("Glass source-face removal failed topology validation: %s"),
            *OutError);
        return false;
    }

    // Replay metadata admits the staged result before any live collision,
    // topology or decal state is changed. A rejected record must preserve
    // this helper's pre-call state even without an enclosing replay rollback.
    if (bReplay &&
        ((InOutRecord.RemovedTriangleCount > 0 &&
                InOutRecord.RemovedTriangleCount != RemovedTriangleCount) ||
            (InOutRecord.TopologyGeneration > 0 &&
                InOutRecord.TopologyGeneration != StagedTopologySnapshot.Generation) ||
            (InOutRecord.TopologySchemaVersion ==
                    RedFactionUnrealGeoTopologySchemaVersion &&
                InOutRecord.TopologyHash > 0 &&
                InOutRecord.TopologyHash != StagedTopologySnapshot.TopologyHash)))
    {
        for (TPair<int32, FRedFactionMeshSection>& PreviousPair : PreviousSections)
        {
            ImportedMeshSections[PreviousPair.Key] = MoveTemp(PreviousPair.Value);
        }
        OutError = FString::Printf(
            TEXT("Glass replay sequence %d produced triangles/topology %d/%lld/%lld; expected %d/%lld/%lld."),
            InOutRecord.Sequence,
            RemovedTriangleCount,
            StagedTopologySnapshot.Generation,
            StagedTopologySnapshot.TopologyHash,
            InOutRecord.RemovedTriangleCount,
            InOutRecord.TopologyGeneration,
            InOutRecord.TopologyHash);
        return false;
    }

    FString MeshRebuildError;
    if (!RebuildImportedMeshSections(DirtySectionIndices, MeshRebuildError))
    {
        for (TPair<int32, FRedFactionMeshSection>& PreviousPair : PreviousSections)
        {
            ImportedMeshSections[PreviousPair.Key] = MoveTemp(PreviousPair.Value);
        }
        FString RestoreError;
        RebuildImportedMeshSections(DirtySectionIndices, RestoreError);
        OutError = FString::Printf(
            TEXT("Glass source-face removal failed localized mesh rebuild: %s%s"),
            *MeshRebuildError,
            RestoreError.IsEmpty()
                ? TEXT("")
                : *FString::Printf(TEXT(" (restore: %s)"), *RestoreError));
        return false;
    }

    UnrealGeoTopologySnapshot = MoveTemp(StagedTopologySnapshot);
    ARedFactionWeaponImpactDecalActor::DestroyOwnedDecalsInsideCutters(
        this,
        {InOutRecord.WorldImpactPoint},
        1.0f);
    if (!bReplay)
    {
        InOutRecord.RemovedTriangleCount = RemovedTriangleCount;
        InOutRecord.TopologySchemaVersion =
            RedFactionUnrealGeoTopologySchemaVersion;
        InOutRecord.TopologyGeneration = UnrealGeoTopologySnapshot.Generation;
        InOutRecord.TopologyHash = UnrealGeoTopologySnapshot.TopologyHash;
    }

    if (bPresentShards && GetNetMode() != NM_DedicatedServer &&
        (!bReplay || (PendingGlassPresentationSequences.Contains(InOutRecord.Sequence) &&
            InOutRecord.Sequence > LastObservedGlassBreakSequence)))
    {
        if (bReplay)
        {
            // Transient effects cannot roll back with geometry: in particular
            // a played smash sound cannot be unplayed. Consume before invoking
            // presentation callbacks and keep this receipt across replay retry.
            PendingGlassPresentationSequences.Remove(InOutRecord.Sequence);
            LastObservedGlassBreakSequence = FMath::Max(LastObservedGlassBreakSequence, InOutRecord.Sequence);
        }
        const int32 Bucket = InOutRecord.SourceRoomIndex != INDEX_NONE
            ? InOutRecord.SourceRoomIndex
            : InOutRecord.SourceSectionIndex;
        if (ResolveRedFactionGlassPipeline(InOutRecord.Pipeline) ==
            ERedFactionGlassPipeline::Original)
        {
            ARedFactionGlassShardActor::SpawnOriginalPaneFragments(
                this,
                this,
                RemovedGlassTriangles,
                InOutRecord.WorldImpactPoint,
                InOutRecord.WorldImpulseDirection,
                InOutRecord.bUseDirectionalShardLaunch,
                Bucket,
                InOutRecord.Sequence);
        }
        else
        {
            auto* Glass = URedFactionGlassPhysicsSubsystem::Find(this);
            if (!Glass || !Glass->BreakPane(this, RemovedGlassTriangles, InOutRecord.WorldImpactPoint,
                    InOutRecord.WorldImpulseDirection, InOutRecord.ImpulseStrength,
                    !InOutRecord.bUseDirectionalShardLaunch, Bucket, InOutRecord.Sequence))
            {
                ARedFactionGlassShardActor::SpawnUnrealFragments(
                    this,
                    this,
                    RemovedGlassTriangles,
                    InOutRecord.WorldImpactPoint,
                    InOutRecord.WorldImpulseDirection,
                    InOutRecord.ImpulseStrength,
                    Bucket,
                    InOutRecord.Sequence);
            }
        }
    }

    OutError.Reset();
    return true;
}

bool ARedFactionImportedLevelActor::ApplyGlassBreaksForUnrealGeoPrefix(
    const int32 CompletedUnrealGeoOperationCount,
    FString& OutError)
{
    TArray<FRedFactionGlassBreakRecord> OrderedRecords = GlassBreakHistory;
    OrderedRecords.StableSort([](
        const FRedFactionGlassBreakRecord& A,
        const FRedFactionGlassBreakRecord& B)
    {
        return A.Sequence < B.Sequence;
    });
    for (const FRedFactionGlassBreakRecord& SavedRecord : OrderedRecords)
    {
        if (SavedRecord.Sequence <= LastReplayedGlassBreakSequence)
        {
            continue;
        }
        if (SavedRecord.UnrealGeoOperationCountAtBreak <
            CompletedUnrealGeoOperationCount)
        {
            OutError = FString::Printf(
                TEXT("Glass replay missed sequence %d at UnrealGeo prefix %d."),
                SavedRecord.Sequence,
                SavedRecord.UnrealGeoOperationCountAtBreak);
            return false;
        }
        if (SavedRecord.UnrealGeoOperationCountAtBreak !=
            CompletedUnrealGeoOperationCount)
        {
            break;
        }
        if (SavedRecord.Sequence != LastReplayedGlassBreakSequence + 1)
        {
            OutError = FString::Printf(
                TEXT("Glass replay sequence is not contiguous: expected %d, received %d."),
                LastReplayedGlassBreakSequence + 1,
                SavedRecord.Sequence);
            return false;
        }
        if (SavedRecord.LevelGeneration > 0 &&
            AppliedImportedLevelDescriptor.Generation > 0 &&
            SavedRecord.LevelGeneration !=
                AppliedImportedLevelDescriptor.Generation)
        {
            OutError = FString::Printf(
                TEXT("Glass replay sequence %d belongs to level generation %lld, not %lld."),
                SavedRecord.Sequence,
                static_cast<long long>(SavedRecord.LevelGeneration),
                static_cast<long long>(
                    AppliedImportedLevelDescriptor.Generation));
            return false;
        }

        FRedFactionGlassBreakRecord ReplayRecord = SavedRecord;
        const bool bPresentReplicatedBreak = GetNetMode() == NM_Client &&
            PendingGlassPresentationSequences.Contains(SavedRecord.Sequence);
        if (!ApplyGlassBreakRecord(
                ReplayRecord,
                true,
                bPresentReplicatedBreak,
                OutError))
        {
            return false;
        }
        LastReplayedGlassBreakSequence = SavedRecord.Sequence;
    }
    OutError.Reset();
    return true;
}

void ARedFactionImportedLevelActor::OnRep_GlassBreakHistory()
{
    StageReplicatedGlassBreakHistoryPayload(GlassBreakHistory);
    FString ReplayError;
    if (!ApplyReplicatedGlassBreakHistory(ReplayError) &&
        !ReplayError.IsEmpty())
    {
        UE_LOG(
            LogRedFactionImportedLevelGlass,
            Error,
            TEXT("Unable to apply replicated glass history on %s: %s"),
            *GetNameSafe(this),
            *ReplayError);
    }
}

void ARedFactionImportedLevelActor::StageReplicatedGlassBreakHistoryPayload(
    const TArray<FRedFactionGlassBreakRecord>& ReceivedRecords)
{
    PendingReplicatedGlassBreakHistory = ReceivedRecords;
    bPendingReplicatedGlassBreakHistory = true;
    const double CurrentServerWorldTimeSeconds =
        ResolveGlassServerWorldTimeSeconds(GetWorld());
    for (const FRedFactionGlassBreakRecord& Record : ReceivedRecords)
    {
        if (Record.Sequence > LastObservedGlassBreakSequence &&
            IsGlassPresentationFresh(
                Record.ServerWorldTimeSecondsAtBreak,
                CurrentServerWorldTimeSeconds))
        {
            PendingGlassPresentationSequences.Add(Record.Sequence);
        }
    }
}

bool ARedFactionImportedLevelActor::ApplyReplicatedGlassBreakHistory(
    FString& OutError)
{
    if (GetNetMode() != NM_Client)
    {
        OutError.Reset();
        return true;
    }
    if (!bPendingReplicatedGlassBreakHistory)
    {
        OutError.Reset();
        return true;
    }
    if (!CanApplyReplicatedImportedLevelOverlays() ||
        ImportedBaseMeshSections.IsEmpty())
    {
        OutError.Reset();
        return false;
    }

    GlassBreakHistory = PendingReplicatedGlassBreakHistory;
    if (bPendingReplicatedUnrealGeoHistory)
    {
        ApplyReplicatedUnrealGeoHistory();
        if (bPendingReplicatedUnrealGeoHistory ||
            bPendingReplicatedGlassBreakHistory)
        {
            OutError = TEXT("Glass replay is waiting for the authoritative UnrealGeo prefix.");
            return false;
        }
        OutError.Reset();
        return true;
    }

    const TArray<FUnrealGeoOperationRecord> CurrentOperations =
        UnrealGeoOperationHistory;
    bool bReplaySucceeded = false;
    {
        TGuardValue<bool> ReplicationGuard(
            bApplyingReplicatedUnrealGeoHistory,
            true);
        bReplaySucceeded = ReplayUnrealGeoOperations(
            CurrentOperations,
            OutError);
    }
    if (!bReplaySucceeded)
    {
        bPendingReplicatedGlassBreakHistory = true;
        return false;
    }

    LastSuccessfullyAppliedClientUnrealGeoOperationHistory =
        UnrealGeoOperationHistory;
    LastObservedGlassBreakSequence = ResolveLastGlassSequence(
        GlassBreakHistory);
    NextGlassBreakSequence = LastObservedGlassBreakSequence + 1;
    PendingReplicatedGlassBreakHistory.Reset();
    PendingGlassPresentationSequences.Reset();
    bPendingReplicatedGlassBreakHistory = false;
    OutError.Reset();
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionGlassStableTriangleIdentityTest,
    "UnrealRed.Glass.StableTriangleIdentity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGlassStableTriangleIdentityTest::RunTest(
    const FString& Parameters)
{
    const FVector A(10.01, 20.02, 30.03);
    const FVector B(40.04, 50.05, 60.06);
    const FVector C(70.07, 80.08, 90.09);
    TestEqual(
        TEXT("Triangle identity is independent of winding"),
        HashGlassTriangle(A, B, C),
        HashGlassTriangle(C, A, B));
    TestNotEqual(
        TEXT("Different source geometry does not alias in the stable identity fixture"),
        HashGlassTriangle(A, B, C),
        HashGlassTriangle(A, B, FVector(70.07, 80.08, 91.09)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionGlassSourceFaceRemovalTest,
    "UnrealRed.Glass.SourceFaceRemoval",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGlassSourceFaceRemovalTest::RunTest(
    const FString& Parameters)
{
    FRedFactionMeshSection Section;
    Section.TextureName = TEXT("gls_window.tga");
    Section.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(100.0, 0.0, 0.0),
        FVector(100.0, 0.0, 100.0),
        FVector(0.0, 0.0, 100.0),
        FVector(200.0, 0.0, 0.0),
        FVector(300.0, 0.0, 0.0),
        FVector(300.0, 0.0, 100.0),
        FVector(200.0, 0.0, 100.0)};
    Section.Indices = {
        0, 1, 2, 0, 2, 3,
        4, 5, 6, 4, 6, 7};
    Section.TriangleSourceFaceIndices = {10, 10, 11, 11};
    Section.TriangleSourceNormals.Init(FVector::RightVector, 4);
    Section.TrianglePortalValues = {0, 0, 0, 0};
    Section.TriangleSourceFaceFlags = {4, 4, 4, 4};
    Section.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::OriginalWorld,
        4);
    Section.DoubleSidedTriangleCount = 4;

    TBitArray<> RemovedTriangles(false, 4);
    RemovedTriangles[0] = true;
    RemovedTriangles[1] = true;
    RemoveGlassTrianglesFromSection(Section, RemovedTriangles);
    TestEqual(
        TEXT("Breaking one pane removes only its two source triangles"),
        Section.Indices.Num() / 3,
        2);
    TestEqual(
        TEXT("The neighboring pane retains its exact source-face identity"),
        Section.TriangleSourceFaceIndices,
        TArray<int32>({11, 11}));
    TestEqual(
        TEXT("Triangle-aligned provenance remains aligned after removal"),
        Section.TriangleProvenance.Num(),
        2);
    TestEqual(
        TEXT("All-double-sided state follows the retained source shape"),
        Section.DoubleSidedTriangleCount,
        2);

    FRedFactionMeshSection FallbackSection;
    FallbackSection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(100.0, 0.0, 0.0),
        FVector(100.0, 0.0, 100.0),
        FVector(0.0, 0.0, 100.0),
        FVector(250.0, 0.0, 0.0),
        FVector(350.0, 0.0, 0.0),
        FVector(350.0, 0.0, 100.0)};
    FallbackSection.Indices = {
        0, 1, 2, 0, 2, 3,
        4, 5, 6};
    TBitArray<> ConnectedTriangles;
    GatherConnectedCoplanarGlassTriangles(
        FallbackSection,
        0,
        ConnectedTriangles);
    TestEqual(
        TEXT("Legacy fallback selects the connected coplanar pane"),
        ConnectedTriangles.CountSetBits(),
        2);
    return TestFalse(
        TEXT("Legacy fallback does not circularly over-cut a disconnected pane"),
        ConnectedTriangles[2]);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionGlassRadialPaneSelectionTest,
    "UnrealRed.Glass.RadialPaneSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGlassRadialPaneSelectionTest::RunTest(
    const FString& Parameters)
{
    FRedFactionMeshSection Section;
    Section.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(1000.0, 0.0, 0.0),
        FVector(0.0, 0.0, 1000.0),
        FVector(500.0, 0.0, 500.0),
        FVector(600.0, 0.0, 500.0),
        FVector(500.0, 0.0, 600.0)};
    Section.Indices = {0, 1, 2, 3, 4, 5};

    FVector ClosestPoint = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    double DistanceSquared = 0.0;
    TestTrue(
        TEXT("Blast selection uses closest source geometry rather than a pane centroid"),
        ResolveGlassBlastContact(
            Section,
            0,
            FTransform::Identity,
            FVector(5.0, 10.0, 5.0),
            FMath::Square(20.0),
            ClosestPoint,
            Normal,
            DistanceSquared));
    TestEqual(
        TEXT("Blast contact remains on the authored pane"),
        ClosestPoint,
        FVector(5.0, 0.0, 5.0));
    TestTrue(
        TEXT("A newly replicated break is eligible for client presentation"),
        IsGlassPresentationFresh(100.0, 102.5));
    TestFalse(
        TEXT("A late join does not replay stale historical shard bursts"),
        IsGlassPresentationFresh(100.0, 110.0));
    return TestFalse(
        TEXT("The same radius does not select a disconnected pane"),
        ResolveGlassBlastContact(
            Section,
            1,
            FTransform::Identity,
            FVector(5.0, 10.0, 5.0),
            FMath::Square(20.0),
            ClosestPoint,
            Normal,
            DistanceSquared));
}
#endif
