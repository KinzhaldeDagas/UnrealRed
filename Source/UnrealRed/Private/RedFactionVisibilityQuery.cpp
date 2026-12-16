#include "RedFactionVisibilityQuery.h"

bool IsRedFactionVisibilitySegmentObstructed(const TArray<FRedFactionMeshSection>& Sections,
    const FTransform& GeometryTransform, const FVector& WorldStart, const FVector& WorldEnd)
{
    const FVector Start = GeometryTransform.InverseTransformPosition(WorldStart);
    const FVector End = GeometryTransform.InverseTransformPosition(WorldEnd);
    if (Start.ContainsNaN() || End.ContainsNaN()) return false;
    const FVector Delta = End - Start;
    for (const auto& Section : Sections)
    {
        if (Section.bUnrealGeoDebrisSurface) continue;
        for (int32 I = 0; I + 2 < Section.Indices.Num(); I += 3)
        {
            const int32 Triangle = I / 3;
            const uint32 Flags = Section.TriangleSourceFaceFlags.IsValidIndex(Triangle)
                ? uint32(Section.TriangleSourceFaceFlags[Triangle]) : 0;
            const int32 Portal = Section.TrianglePortalValues.IsValidIndex(Triangle)
                ? Section.TrianglePortalValues[Triangle] : 0;
            if ((Flags & (0x40 | 0x04 | 0x2000 | 0x01)) || int16(Portal) > 0) continue;
            const int32 I0 = Section.Indices[I], I1 = Section.Indices[I + 1], I2 = Section.Indices[I + 2];
            if (!Section.Positions.IsValidIndex(I0) || !Section.Positions.IsValidIndex(I1) ||
                !Section.Positions.IsValidIndex(I2)) continue;
            const FVector& A = Section.Positions[I0];
            const FVector AB = Section.Positions[I1] - A, AC = Section.Positions[I2] - A;
            // UE winding is reversed during import. Retain the decoded face
            // normal for RF's front-to-back plane admission (0x569600).
            FVector Normal = Section.TriangleSourceNormals.IsValidIndex(Triangle)
                ? Section.TriangleSourceNormals[Triangle] : FVector::ZeroVector;
            if (Normal.IsNearlyZero() && Section.Normals.IsValidIndex(I0)) Normal = Section.Normals[I0];
            if (Normal.IsNearlyZero()) Normal = FVector::CrossProduct(AC, AB);
            const double Distance = FVector::DotProduct(Start - A, Normal);
            const double Approach = -FVector::DotProduct(Delta, Normal);
            if (!FMath::IsFinite(Distance) || !FMath::IsFinite(Approach) ||
                Distance < 0 || Approach <= 0 || Distance > Approach) continue;
            const FVector Point = Start + Delta * (Distance / Approach) - A;
            const double BB = AB.SizeSquared(), CC = AC.SizeSquared(), BC = FVector::DotProduct(AB, AC);
            const double Denominator = BB * CC - BC * BC;
            if (Denominator <= 0 || !FMath::IsFinite(Denominator)) continue;
            const double PB = FVector::DotProduct(Point, AB), PC = FVector::DotProduct(Point, AC);
            const double U = (CC * PB - BC * PC) / Denominator;
            const double V = (BB * PC - BC * PB) / Denominator;
            if (U >= 0 && V >= 0 && U + V <= 1) return true;
        }
    }
    return false;
}
