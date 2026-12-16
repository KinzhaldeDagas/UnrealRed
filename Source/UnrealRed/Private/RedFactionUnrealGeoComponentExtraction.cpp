#include "RedFactionUnrealGeoComponentExtraction.h"

#include "Algo/IsSorted.h"

namespace
{
    EUnrealGeoDestructionPipeline ResolveTrianglePipeline(
        const FRedFactionMeshSection& Section,
        const int32 TriangleIndex,
        const int32 TriangleCount)
    {
        return Section.TriangleUnrealGeoPipelines.Num() == TriangleCount
            ? Section.TriangleUnrealGeoPipelines[TriangleIndex]
            : EUnrealGeoDestructionPipeline::Unspecified;
    }

    int32 ResolveTriangleOperationSequence(
        const FRedFactionMeshSection& Section,
        const int32 TriangleIndex,
        const int32 TriangleCount)
    {
        return Section.TriangleUnrealGeoOperationSequences.Num() == TriangleCount
            ? Section.TriangleUnrealGeoOperationSequences[TriangleIndex]
            : INDEX_NONE;
    }

    ERedFactionSurfaceProvenance ResolveTriangleProvenance(
        const FRedFactionMeshSection& Section,
        const int32 TriangleIndex,
        const int32 TriangleCount)
    {
        return Section.TriangleProvenance.Num() == TriangleCount
            ? Section.TriangleProvenance[TriangleIndex]
            : ERedFactionSurfaceProvenance::OriginalWorld;
    }

    bool DoesTriangleMatchPolygonLineage(
        const FRedFactionMeshSection& Section,
        const int32 TriangleIndex,
        const FUnrealGeoTopologyPolygon& Polygon)
    {
        const int32 TriangleCount = Section.Indices.Num() / 3;
        if (TriangleIndex < 0 || TriangleIndex >= TriangleCount ||
            ResolveTriangleProvenance(Section, TriangleIndex, TriangleCount) !=
                Polygon.Provenance ||
            (Section.TrianglePortalValues.Num() == TriangleCount
                ? Section.TrianglePortalValues[TriangleIndex]
                : 0) != Polygon.PortalValue ||
            (Section.TriangleSourceFaceFlags.Num() == TriangleCount
                ? Section.TriangleSourceFaceFlags[TriangleIndex]
                : 0) != Polygon.RfFaceFlags ||
            ResolveTrianglePipeline(Section, TriangleIndex, TriangleCount) !=
                Polygon.Pipeline ||
            ResolveTriangleOperationSequence(
                Section,
                TriangleIndex,
                TriangleCount) != Polygon.SourceOperationSequence)
        {
            return false;
        }
        return Polygon.SourceFaceIndex == INDEX_NONE ||
            (Section.TriangleSourceFaceIndices.Num() == TriangleCount &&
                Section.TriangleSourceFaceIndices[TriangleIndex] ==
                    Polygon.SourceFaceIndex);
    }

    struct FExtractionVertexAttributes
    {
        FVector Normal = FVector::ZeroVector;
        FVector2D Uv = FVector2D::ZeroVector;
        FLinearColor Color = FLinearColor::White;
    };

    bool GatherTopologyPolygonPositions(
        const FUnrealGeoTopologySnapshot& Snapshot,
        const FUnrealGeoTopologyPolygon& Polygon,
        TArray<FVector>& OutPositions)
    {
        OutPositions.Reset(Polygon.HalfEdgeCount);
        int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
        for (int32 EdgeOffset = 0;
             EdgeOffset < Polygon.HalfEdgeCount;
             ++EdgeOffset)
        {
            if (!Snapshot.HalfEdges.IsValidIndex(HalfEdgeIndex))
            {
                OutPositions.Reset();
                return false;
            }
            const FUnrealGeoTopologyHalfEdge& HalfEdge =
                Snapshot.HalfEdges[HalfEdgeIndex];
            if (!Snapshot.Vertices.IsValidIndex(
                    HalfEdge.OriginVertexIndex))
            {
                OutPositions.Reset();
                return false;
            }
            OutPositions.Add(
                Snapshot.Vertices[HalfEdge.OriginVertexIndex].Position);
            HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
        }
        return OutPositions.Num() >= 3 &&
            HalfEdgeIndex == Polygon.FirstHalfEdgeIndex;
    }

    bool ResolveExtractionVertexAttributes(
        const FRedFactionMeshSection& Section,
        const TArray<int32>& CandidateTriangleIndices,
        const FVector& Position,
        FExtractionVertexAttributes& OutAttributes)
    {
        const bool bHasVertexColors =
            Section.VertexColors.Num() == Section.Positions.Num();
        constexpr double PositionToleranceSquared = 0.011 * 0.011;
        int32 BestSourceVertexIndex = INDEX_NONE;
        double BestDistanceSquared = TNumericLimits<double>::Max();
        for (const int32 TriangleIndex : CandidateTriangleIndices)
        {
            const int32 BaseIndex = TriangleIndex * 3;
            if (!Section.Indices.IsValidIndex(BaseIndex + 2))
            {
                return false;
            }
            for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
            {
                const int32 SourceVertexIndex =
                    Section.Indices[BaseIndex + CornerIndex];
                if (!Section.Positions.IsValidIndex(SourceVertexIndex))
                {
                    return false;
                }
                const double DistanceSquared = FVector::DistSquared(
                    Position,
                    Section.Positions[SourceVertexIndex]);
                if (DistanceSquared <= PositionToleranceSquared &&
                    (DistanceSquared < BestDistanceSquared ||
                        (DistanceSquared == BestDistanceSquared &&
                            SourceVertexIndex < BestSourceVertexIndex)))
                {
                    BestDistanceSquared = DistanceSquared;
                    BestSourceVertexIndex = SourceVertexIndex;
                }
            }
        }
        if (BestSourceVertexIndex != INDEX_NONE)
        {
            OutAttributes.Normal =
                Section.Normals[BestSourceVertexIndex].GetSafeNormal();
            OutAttributes.Uv = Section.UV0[BestSourceVertexIndex];
            OutAttributes.Color = bHasVertexColors
                ? Section.VertexColors[BestSourceVertexIndex]
                : FLinearColor::White;
            return !OutAttributes.Normal.IsNearlyZero();
        }

        // Topology seam normalization may insert a snapped point on a source
        // triangle edge. Interpolate the RF render attributes at that exact
        // BRep point instead of dropping the edge or inventing projection UVs.
        for (const int32 TriangleIndex : CandidateTriangleIndices)
        {
            const int32 BaseIndex = TriangleIndex * 3;
            const int32 Index0 = Section.Indices[BaseIndex + 0];
            const int32 Index1 = Section.Indices[BaseIndex + 1];
            const int32 Index2 = Section.Indices[BaseIndex + 2];
            const FVector& A = Section.Positions[Index0];
            const FVector& B = Section.Positions[Index1];
            const FVector& C = Section.Positions[Index2];
            const FVector Edge0 = B - A;
            const FVector Edge1 = C - A;
            const FVector Offset = Position - A;
            const double Dot00 = FVector::DotProduct(Edge0, Edge0);
            const double Dot01 = FVector::DotProduct(Edge0, Edge1);
            const double Dot11 = FVector::DotProduct(Edge1, Edge1);
            const double Dot20 = FVector::DotProduct(Offset, Edge0);
            const double Dot21 = FVector::DotProduct(Offset, Edge1);
            const double Denominator = (Dot00 * Dot11) - (Dot01 * Dot01);
            if (FMath::Abs(Denominator) <= UE_DOUBLE_SMALL_NUMBER)
            {
                continue;
            }
            const double Weight1 =
                ((Dot11 * Dot20) - (Dot01 * Dot21)) / Denominator;
            const double Weight2 =
                ((Dot00 * Dot21) - (Dot01 * Dot20)) / Denominator;
            const double Weight0 = 1.0 - Weight1 - Weight2;
            const FVector TriangleNormal =
                FVector::CrossProduct(Edge0, Edge1).GetSafeNormal();
            const double PlaneDistance = FMath::Abs(
                FVector::DotProduct(TriangleNormal, Offset));
            if (PlaneDistance > 0.011 ||
                Weight0 < -0.001 ||
                Weight1 < -0.001 ||
                Weight2 < -0.001 ||
                Weight0 > 1.001 ||
                Weight1 > 1.001 ||
                Weight2 > 1.001)
            {
                continue;
            }

            OutAttributes.Normal = (
                Section.Normals[Index0] * Weight0 +
                Section.Normals[Index1] * Weight1 +
                Section.Normals[Index2] * Weight2).GetSafeNormal();
            OutAttributes.Uv =
                Section.UV0[Index0] * Weight0 +
                Section.UV0[Index1] * Weight1 +
                Section.UV0[Index2] * Weight2;
            OutAttributes.Color = bHasVertexColors
                ? Section.VertexColors[Index0] * Weight0 +
                    Section.VertexColors[Index1] * Weight1 +
                    Section.VertexColors[Index2] * Weight2
                : FLinearColor::White;
            return !OutAttributes.Normal.IsNearlyZero();
        }
        return false;
    }

    bool BuildTopologyPolygonFan(
        const TArray<FVector>& Positions,
        const FVector& PolygonNormal,
        TArray<FIntVector>& OutTriangles)
    {
        OutTriangles.Reset();
        if (Positions.Num() < 3 || PolygonNormal.IsNearlyZero())
        {
            return false;
        }
        for (int32 AnchorIndex = 0;
             AnchorIndex < Positions.Num();
             ++AnchorIndex)
        {
            TArray<FIntVector> CandidateTriangles;
            CandidateTriangles.Reserve(Positions.Num() - 2);
            bool bValidFan = true;
            for (int32 Offset = 1; Offset + 1 < Positions.Num(); ++Offset)
            {
                const int32 Index1 =
                    (AnchorIndex + Offset) % Positions.Num();
                const int32 Index2 =
                    (AnchorIndex + Offset + 1) % Positions.Num();
                const FVector AreaVector = FVector::CrossProduct(
                    Positions[Index1] - Positions[AnchorIndex],
                    Positions[Index2] - Positions[AnchorIndex]);
                if (AreaVector.SizeSquared() <= UE_DOUBLE_SMALL_NUMBER ||
                    FVector::DotProduct(AreaVector, PolygonNormal) <= 0.0)
                {
                    bValidFan = false;
                    break;
                }
                CandidateTriangles.Emplace(
                    AnchorIndex,
                    Index1,
                    Index2);
            }
            if (bValidFan)
            {
                OutTriangles = MoveTemp(CandidateTriangles);
                return true;
            }
        }
        return false;
    }
}

bool BuildRedFactionUnrealGeoDetachedSolidPayload(
    const TArray<FRedFactionMeshSection>& Sections,
    const FUnrealGeoTopologySnapshot& Snapshot,
    const FUnrealGeoTopologyComponent& Component,
    FUnrealGeoExtractedSolidPayload& OutPayload,
    FString& OutError)
{
    OutPayload = FUnrealGeoExtractedSolidPayload();

    TArray<FUnrealGeoTopologyComponent> AuthenticatedComponents;
    if (!BuildRedFactionUnrealGeoTopologyComponents(
            Snapshot,
            AuthenticatedComponents,
            OutError))
    {
        return false;
    }
    const FUnrealGeoTopologyComponent* AuthenticatedComponent =
        AuthenticatedComponents.FindByPredicate(
            [&Component](const FUnrealGeoTopologyComponent& Candidate)
            {
                return Candidate.MinimumStablePolygonId ==
                        Component.MinimumStablePolygonId &&
                    Candidate.PolygonIndices == Component.PolygonIndices;
            });
    if (!AuthenticatedComponent ||
        !AuthenticatedComponent->bClosed ||
        AuthenticatedComponent->SignedVolumeCubicCentimeters <= 0.0)
    {
        OutError = TEXT("UnrealGeo extraction requires one authenticated, closed, outward topology component.");
        return false;
    }

    TMap<int32, TSet<int32>> SelectedTrianglesBySection;
    TMap<int32, TArray<int32>> SourceTrianglesByPolygon;
    for (const int32 PolygonIndex : AuthenticatedComponent->PolygonIndices)
    {
        if (!Snapshot.Polygons.IsValidIndex(PolygonIndex))
        {
            OutError = TEXT("UnrealGeo extraction component references an invalid polygon.");
            return false;
        }
        const FUnrealGeoTopologyPolygon& Polygon =
            Snapshot.Polygons[PolygonIndex];
        if (!Sections.IsValidIndex(Polygon.SourceSectionIndex))
        {
            OutError = TEXT("UnrealGeo extraction polygon references an invalid mesh section.");
            return false;
        }
        const FRedFactionMeshSection& Section =
            Sections[Polygon.SourceSectionIndex];
        const int32 TriangleCount = Section.Indices.Num() / 3;
        TSet<int32>& SelectedTriangles =
            SelectedTrianglesBySection.FindOrAdd(Polygon.SourceSectionIndex);
        TArray<int32>& PolygonSourceTriangles =
            SourceTrianglesByPolygon.Add(PolygonIndex);
        if (Polygon.bRecoveredSourceLoop)
        {
            if (Polygon.SourceFaceIndex == INDEX_NONE ||
                Section.TriangleSourceFaceIndices.Num() != TriangleCount)
            {
                OutError = TEXT("UnrealGeo extraction cannot recover source-face triangle ownership.");
                return false;
            }
            int32 MatchingTriangleCount = 0;
            for (int32 TriangleIndex = 0;
                 TriangleIndex < TriangleCount;
                 ++TriangleIndex)
            {
                if (DoesTriangleMatchPolygonLineage(
                        Section,
                        TriangleIndex,
                        Polygon))
                {
                    SelectedTriangles.Add(TriangleIndex);
                    PolygonSourceTriangles.Add(TriangleIndex);
                    ++MatchingTriangleCount;
                }
            }
            if (MatchingTriangleCount == 0)
            {
                OutError = TEXT("UnrealGeo extraction recovered polygon has no source triangles.");
                return false;
            }
        }
        else
        {
            if (!DoesTriangleMatchPolygonLineage(
                    Section,
                    Polygon.SourceTriangleIndex,
                    Polygon))
            {
                OutError = TEXT("UnrealGeo extraction fallback polygon lost its exact source triangle.");
                return false;
            }
            SelectedTriangles.Add(Polygon.SourceTriangleIndex);
            PolygonSourceTriangles.Add(Polygon.SourceTriangleIndex);
        }
    }

    TArray<int32> SourceSectionIndices;
    SelectedTrianglesBySection.GenerateKeyArray(SourceSectionIndices);
    SourceSectionIndices.Sort();
    for (const int32 SourceSectionIndex : SourceSectionIndices)
    {
        const FRedFactionMeshSection& SourceSection =
            Sections[SourceSectionIndex];
        const bool bHasVertexColors =
            SourceSection.VertexColors.Num() == SourceSection.Positions.Num();
        if (SourceSection.TextureName.TrimStartAndEnd().IsEmpty() ||
            SourceSection.Normals.Num() != SourceSection.Positions.Num() ||
            SourceSection.UV0.Num() != SourceSection.Positions.Num() ||
            (!SourceSection.VertexColors.IsEmpty() && !bHasVertexColors))
        {
            OutError = TEXT("UnrealGeo extraction source section has incomplete RF render attributes.");
            return false;
        }

        FUnrealGeoExtractedSolidPayload::FSourceSectionTriangles&
            SourceSelection =
                OutPayload.SourceSectionTriangles.AddDefaulted_GetRef();
        SourceSelection.SourceSectionIndex = SourceSectionIndex;
        SourceSelection.TriangleIndices =
            SelectedTrianglesBySection.FindChecked(SourceSectionIndex).Array();
        SourceSelection.TriangleIndices.Sort();
    }

    FBox SourceBounds(EForceInit::ForceInit);
    TArray<FVector> PolygonPositions;
    TArray<FExtractionVertexAttributes> PolygonAttributes;
    TArray<FIntVector> PolygonTriangles;
    for (const int32 PolygonIndex : AuthenticatedComponent->PolygonIndices)
    {
        const FUnrealGeoTopologyPolygon& Polygon =
            Snapshot.Polygons[PolygonIndex];
        const FRedFactionMeshSection& SourceSection =
            Sections[Polygon.SourceSectionIndex];
        const bool bHasVertexColors =
            SourceSection.VertexColors.Num() == SourceSection.Positions.Num();
        const TArray<int32>* PolygonSourceTriangles =
            SourceTrianglesByPolygon.Find(PolygonIndex);
        if (!PolygonSourceTriangles ||
            PolygonSourceTriangles->IsEmpty() ||
            !GatherTopologyPolygonPositions(
                Snapshot,
                Polygon,
                PolygonPositions) ||
            !BuildTopologyPolygonFan(
                PolygonPositions,
                Polygon.Normal.GetSafeNormal(),
                PolygonTriangles))
        {
            OutError = TEXT("UnrealGeo extraction could not triangulate an authenticated topology polygon.");
            OutPayload = FUnrealGeoExtractedSolidPayload();
            return false;
        }

        PolygonAttributes.SetNum(PolygonPositions.Num());
        for (int32 VertexIndex = 0;
             VertexIndex < PolygonPositions.Num();
             ++VertexIndex)
        {
            if (!ResolveExtractionVertexAttributes(
                    SourceSection,
                    *PolygonSourceTriangles,
                    PolygonPositions[VertexIndex],
                    PolygonAttributes[VertexIndex]))
            {
                OutError = TEXT("UnrealGeo extraction could not recover RF attributes at a topology vertex.");
                OutPayload = FUnrealGeoExtractedSolidPayload();
                return false;
            }
            const FVector TopologyNormal = Polygon.Normal.GetSafeNormal();
            if (FVector::DotProduct(
                    PolygonAttributes[VertexIndex].Normal,
                    TopologyNormal) <= 0.5)
            {
                // Imported world render triangles can intentionally use UE's
                // opposite front-face winding while retaining RF's solid-side
                // normal. The authenticated BRep winding owns dynamic debris.
                PolygonAttributes[VertexIndex].Normal = TopologyNormal;
            }
            SourceBounds += PolygonPositions[VertexIndex];
        }

        int32 PayloadSectionIndex = OutPayload.MeshSections.IndexOfByPredicate(
            [&SourceSection, bHasVertexColors](
                const FUnrealGeoDebrisMeshSection& PayloadSection)
            {
                return PayloadSection.TextureName.Equals(
                        SourceSection.TextureName,
                        ESearchCase::IgnoreCase) &&
                    PayloadSection.bUseVertexColorsAsSurfaceShading ==
                        SourceSection.bUseVertexColorsAsSurfaceShading &&
                    !PayloadSection.VertexColors.IsEmpty() ==
                        bHasVertexColors;
            });
        if (PayloadSectionIndex == INDEX_NONE)
        {
            FUnrealGeoDebrisMeshSection& PayloadSection =
                OutPayload.MeshSections.AddDefaulted_GetRef();
            PayloadSection.TextureName = SourceSection.TextureName;
            PayloadSection.bUseVertexColorsAsSurfaceShading =
                SourceSection.bUseVertexColorsAsSurfaceShading;
            PayloadSectionIndex = OutPayload.MeshSections.Num() - 1;
        }
        FUnrealGeoDebrisMeshSection& PayloadSection =
            OutPayload.MeshSections[PayloadSectionIndex];
        for (const FIntVector& Triangle : PolygonTriangles)
        {
            const int32 LoopVertexIndices[] = {
                Triangle.X,
                Triangle.Y,
                Triangle.Z,
            };
            const FVector PayloadTriangleNormal = FVector::CrossProduct(
                PolygonPositions[Triangle.Y] -
                    PolygonPositions[Triangle.X],
                PolygonPositions[Triangle.Z] -
                    PolygonPositions[Triangle.X]).GetSafeNormal();
            const int32 PayloadBaseVertex = PayloadSection.Positions.Num();
            for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
            {
                const int32 LoopVertexIndex =
                    LoopVertexIndices[CornerIndex];
                PayloadSection.Positions.Add(
                    PolygonPositions[LoopVertexIndex]);
                const FVector SourceNormal =
                    PolygonAttributes[LoopVertexIndex].Normal;
                PayloadSection.Normals.Add(
                    FVector::DotProduct(
                            SourceNormal,
                            PayloadTriangleNormal) > 0.5
                        ? SourceNormal
                        : PayloadTriangleNormal);
                PayloadSection.UV0.Add(
                    PolygonAttributes[LoopVertexIndex].Uv);
                if (bHasVertexColors)
                {
                    PayloadSection.VertexColors.Add(
                        PolygonAttributes[LoopVertexIndex].Color);
                }
                PayloadSection.Indices.Add(PayloadBaseVertex + CornerIndex);
            }
        }
    }

    if (!SourceBounds.IsValid || OutPayload.MeshSections.IsEmpty())
    {
        OutError = TEXT("UnrealGeo extraction produced no source geometry.");
        OutPayload = FUnrealGeoExtractedSolidPayload();
        return false;
    }
    OutPayload.SourceLocalCenter = SourceBounds.GetCenter();
    for (FUnrealGeoDebrisMeshSection& PayloadSection :
         OutPayload.MeshSections)
    {
        for (FVector& Position : PayloadSection.Positions)
        {
            Position -= OutPayload.SourceLocalCenter;
        }
        for (int32 TriangleBaseIndex = 0;
             TriangleBaseIndex < PayloadSection.Indices.Num();
             TriangleBaseIndex += 3)
        {
            const int32 AIndex = PayloadSection.Indices[TriangleBaseIndex + 0];
            const int32 BIndex = PayloadSection.Indices[TriangleBaseIndex + 1];
            const int32 CIndex = PayloadSection.Indices[TriangleBaseIndex + 2];
            const auto QuantizeForAuthentication = [](const FVector& Position)
            {
                return FVector(
                    static_cast<double>(FMath::RoundToInt64(Position.X * 100.0)) / 100.0,
                    static_cast<double>(FMath::RoundToInt64(Position.Y * 100.0)) / 100.0,
                    static_cast<double>(FMath::RoundToInt64(Position.Z * 100.0)) / 100.0);
            };
            const FVector A = QuantizeForAuthentication(
                PayloadSection.Positions[AIndex]);
            const FVector B = QuantizeForAuthentication(
                PayloadSection.Positions[BIndex]);
            const FVector C = QuantizeForAuthentication(
                PayloadSection.Positions[CIndex]);
            const FVector AuthenticatedNormal = FVector::CrossProduct(
                B - A,
                C - A).GetSafeNormal();
            if (AuthenticatedNormal.IsNearlyZero())
            {
                continue;
            }
            const int32 CornerIndices[] = {AIndex, BIndex, CIndex};
            for (const int32 CornerIndex : CornerIndices)
            {
                if (FVector::DotProduct(
                        PayloadSection.Normals[CornerIndex].GetSafeNormal(),
                        AuthenticatedNormal) <= 0.5)
                {
                    PayloadSection.Normals[CornerIndex] =
                        AuthenticatedNormal;
                }
            }
        }
    }

    if (!ValidateRedFactionUnrealGeoDetachedSolidGeometry(
            OutPayload.MeshSections,
            OutPayload.ValidatedGeometry,
            OutError,
            false))
    {
        OutPayload = FUnrealGeoExtractedSolidPayload();
        return false;
    }
    if (!OutPayload.ValidatedGeometry.LocalBounds.GetCenter().IsNearlyZero(0.05))
    {
        OutError = TEXT("UnrealGeo extracted payload did not remain centered after topology welding.");
        OutPayload = FUnrealGeoExtractedSolidPayload();
        return false;
    }
    OutError.Reset();
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
    void AppendExtractionTestFace(
        FRedFactionMeshSection& Section,
        const FVector& A,
        const FVector& B,
        const FVector& C,
        const FVector& D,
        const FVector& Normal,
        const int32 SourceFaceIndex,
        const FLinearColor& Color)
    {
        const int32 BaseVertex = Section.Positions.Num();
        Section.Positions.Append({A, B, C, D});
        Section.Normals.Append({Normal, Normal, Normal, Normal});
        Section.UV0.Append({
            FVector2D(0.0, 0.0),
            FVector2D(1.0, 0.0),
            FVector2D(1.0, 1.0),
            FVector2D(0.0, 1.0),
        });
        Section.VertexColors.Append({Color, Color, Color, Color});
        Section.Indices.Append({
            BaseVertex + 0,
            BaseVertex + 1,
            BaseVertex + 2,
            BaseVertex + 0,
            BaseVertex + 2,
            BaseVertex + 3,
        });
        Section.TriangleSourceFaceIndices.Append({
            SourceFaceIndex,
            SourceFaceIndex,
        });
        Section.TriangleSourceNormals.Append({Normal, Normal});
        Section.TrianglePortalValues.Append({0, 0});
        Section.TriangleProvenance.Append({
            ERedFactionSurfaceProvenance::OriginalWorld,
            ERedFactionSurfaceProvenance::OriginalWorld,
        });
    }

    FRedFactionMeshSection BuildExtractionTestCube(
        const FVector& Center,
        const int32 FirstSourceFaceIndex,
        const FString& TextureName,
        const FLinearColor& Color)
    {
        const FVector Minimum = Center - FVector(10.0);
        const FVector Maximum = Center + FVector(10.0);
        FRedFactionMeshSection Section;
        Section.TextureName = TextureName;
        Section.SourceRoomIndex = 5;
        Section.SourceRoomId = 50;
        Section.bUseVertexColorsAsSurfaceShading = true;
        AppendExtractionTestFace(
            Section,
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector::ForwardVector,
            FirstSourceFaceIndex + 0,
            Color);
        AppendExtractionTestFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            -FVector::ForwardVector,
            FirstSourceFaceIndex + 1,
            Color);
        AppendExtractionTestFace(
            Section,
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector::RightVector,
            FirstSourceFaceIndex + 2,
            Color);
        AppendExtractionTestFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            -FVector::RightVector,
            FirstSourceFaceIndex + 3,
            Color);
        AppendExtractionTestFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector::UpVector,
            FirstSourceFaceIndex + 4,
            Color);
        AppendExtractionTestFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            -FVector::UpVector,
            FirstSourceFaceIndex + 5,
            Color);
        return Section;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FUnrealGeoComponentExtractionContractTest,
    "UnrealRed.UnrealGeo.Chaos.ComponentExtractionContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealGeoComponentExtractionContractTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);

    const TArray<FRedFactionMeshSection> Sections = {
        BuildExtractionTestCube(
            FVector(-50.0, 0.0, 0.0),
            100,
            TEXT("rck_left_component.tga"),
            FLinearColor::Red),
        BuildExtractionTestCube(
            FVector(50.0, 0.0, 0.0),
            200,
            TEXT("rck_right_component.tga"),
            FLinearColor::Green),
    };
    FString Error;
    FUnrealGeoTopologySnapshot Snapshot;
    if (!TestTrue(
            TEXT("The extraction fixture builds a validated topology"),
            BuildRedFactionUnrealGeoTopologySnapshot(
                Sections,
                100.0f,
                1,
                Snapshot,
                Error)))
    {
        AddError(Error);
        return false;
    }
    TArray<FUnrealGeoTopologyComponent> Components;
    if (!TestTrue(
            TEXT("The extraction fixture resolves two components"),
            BuildRedFactionUnrealGeoTopologyComponents(
                Snapshot,
                Components,
                Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("The extraction fixture has two solids"), Components.Num(), 2);

    TMap<int32, int64> GeometryHashByCenterX;
    for (const FUnrealGeoTopologyComponent& Component : Components)
    {
        FUnrealGeoExtractedSolidPayload Payload;
        if (!TestTrue(
                TEXT("An authenticated closed component becomes an exact payload"),
                BuildRedFactionUnrealGeoDetachedSolidPayload(
                    Sections,
                    Snapshot,
                    Component,
                    Payload,
                    Error)))
        {
            AddError(Error);
            continue;
        }
        TestEqual(TEXT("One RF source material remains one payload section"), Payload.MeshSections.Num(), 1);
        TestEqual(TEXT("A cube payload retains twelve triangles"), Payload.ValidatedGeometry.TriangleCount, 12);
        TestEqual(TEXT("A cube payload retains thirty-six corner vertices"), Payload.MeshSections[0].Positions.Num(), 36);
        TestEqual(TEXT("A cube payload retains one source-section removal entry"), Payload.SourceSectionTriangles.Num(), 1);
        if (Payload.SourceSectionTriangles.Num() == 1)
        {
            TestEqual(
                TEXT("A cube removal entry retains all twelve exact source triangles"),
                Payload.SourceSectionTriangles[0].TriangleIndices.Num(),
                12);
            TestTrue(
                TEXT("A cube removal entry remains sorted"),
                Algo::IsSorted(Payload.SourceSectionTriangles[0].TriangleIndices));
        }
        TestTrue(TEXT("The payload remains centered after welding"), Payload.ValidatedGeometry.LocalBounds.GetCenter().IsNearlyZero(0.001));
        TestTrue(TEXT("The payload keeps the exact cube extent"), Payload.ValidatedGeometry.LocalBounds.GetExtent().Equals(FVector(10.0), 0.001));
        TestTrue(TEXT("The payload keeps positive cube volume"), FMath::IsNearlyEqual(Payload.ValidatedGeometry.SignedVolumeCubicCentimeters, 8000.0, 0.001));
        TestTrue(TEXT("The payload keeps source vertex shading"), Payload.MeshSections[0].bUseVertexColorsAsSurfaceShading);
        TestEqual(TEXT("The payload keeps every source vertex color"), Payload.MeshSections[0].VertexColors.Num(), 36);
        TestEqual(TEXT("The payload keeps every source UV"), Payload.MeshSections[0].UV0.Num(), 36);
        const int32 CenterX = FMath::RoundToInt(Payload.SourceLocalCenter.X);
        GeometryHashByCenterX.Add(CenterX, Payload.ValidatedGeometry.GeometryHash);
        const FString ExpectedTexture = CenterX < 0
            ? TEXT("rck_left_component.tga")
            : TEXT("rck_right_component.tga");
        TestEqual(TEXT("The extracted component keeps its RF texture"), Payload.MeshSections[0].TextureName, ExpectedTexture);

        FUnrealGeoExtractedSolidPayload RepeatedPayload;
        TestTrue(
            TEXT("Repeated extraction succeeds"),
            BuildRedFactionUnrealGeoDetachedSolidPayload(
                Sections,
                Snapshot,
                Component,
                RepeatedPayload,
                Error));
        TestEqual(
            TEXT("Repeated extraction preserves the exact geometry hash"),
            RepeatedPayload.ValidatedGeometry.GeometryHash,
            Payload.ValidatedGeometry.GeometryHash);
    }
    TestEqual(TEXT("Both source centers produce payloads"), GeometryHashByCenterX.Num(), 2);

    if (Components.Num() == 2)
    {
        FUnrealGeoTopologyComponent ForgedComponent = Components[0];
        ForgedComponent.PolygonIndices.Append(Components[1].PolygonIndices);
        ForgedComponent.PolygonIndices.Sort();
        FUnrealGeoExtractedSolidPayload ForgedPayload;
        TestFalse(
            TEXT("A caller cannot forge two disconnected solids into one payload"),
            BuildRedFactionUnrealGeoDetachedSolidPayload(
                Sections,
                Snapshot,
                ForgedComponent,
                ForgedPayload,
                Error));
    }

    TArray<FRedFactionMeshSection> OpenSections = {Sections[0]};
    OpenSections[0].Indices.SetNum(30);
    OpenSections[0].TriangleSourceFaceIndices.SetNum(10);
    OpenSections[0].TriangleSourceNormals.SetNum(10);
    OpenSections[0].TrianglePortalValues.SetNum(10);
    OpenSections[0].TriangleProvenance.SetNum(10);
    FUnrealGeoTopologySnapshot OpenSnapshot;
    TestTrue(
        TEXT("The open extraction fixture still builds diagnostic topology"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            OpenSections,
            100.0f,
            1,
            OpenSnapshot,
            Error));
    TArray<FUnrealGeoTopologyComponent> OpenComponents;
    TestTrue(
        TEXT("The open extraction fixture can be classified"),
        BuildRedFactionUnrealGeoTopologyComponents(
            OpenSnapshot,
            OpenComponents,
            Error));
    if (OpenComponents.Num() == 1)
    {
        FUnrealGeoExtractedSolidPayload OpenPayload;
        TestFalse(
            TEXT("An open source component cannot become persistent debris"),
            BuildRedFactionUnrealGeoDetachedSolidPayload(
                OpenSections,
                OpenSnapshot,
                OpenComponents[0],
                OpenPayload,
                Error));
    }
    else
    {
        AddError(TEXT("The open cube fixture did not remain one connected component."));
    }
    return !HasAnyErrors();
}
#endif
