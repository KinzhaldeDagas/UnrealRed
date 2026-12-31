#pragma once
#include "AGRAssets.h"
#include "AGRCore.h"
#include "DynamicMesh/DynamicMesh3.h"

class UStaticMesh;

namespace AGRMesh
{
using UE::Geometry::FDynamicMesh3;

// The relief of one material slot.
struct FRelief
{
	const agr::Result* Maps = nullptr; // null leaves the slot as it was
	const agr::Field* Height = nullptr; // the layer to move or to protect
	bool bRepeats = true;
	bool bLateral = false;
};

struct FJob
{
	TArray<FRelief> Slots;
	double TargetErrorCm = .1, MinEdgeCm = 1, SeamFalloffCm = 4;
	int32 MaxTriangles = 400000;
	bool bMove = false;        // new vertices follow the height, otherwise they only carry weights for Nanite
	bool bLockOpenEdges = true, bOcclusion = true;
};

struct FOutcome
{
	int32 Triangles = 0, OpenEdgesBefore = 0, OpenEdgesAfter = 0;
	double MaxErrorCm = 0;
	bool bBudgetHit = false;
	double FrozenShare = 0; // of the area, held back by seams
	double Seconds = 0;
};

// Slots of the result are the source's materials in the order its sections use them.
bool Load(const UStaticMesh& Source, FDynamicMesh3& Out, TArray<int32>& SlotToMaterial, FString& Error);
// Real size of one repeat along u and v per slot, in mm, and how far its UVs reach. Zero without usable UVs.
struct FScale { FVector2f TileMm = FVector2f::ZeroVector; FVector2f Reach = FVector2f::ZeroVector; };
TArray<FScale> Measure(const FDynamicMesh3& Mesh, int32 NumSlots);
FOutcome Rebuild(FDynamicMesh3& Mesh, const FJob& Job);
FDynamicMesh3 Simplify(const FDynamicMesh3& Mesh, double ErrorCm);
double SampleMm(const FRelief& Relief, const agr::Field& Field, FVector2f UV);
} // namespace AGRMesh
