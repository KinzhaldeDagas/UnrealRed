#include "AGRMesh.h"
#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "MatrixTypes.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "MeshSimplification.h"
#include "ProjectionTargets.h"
#include "StaticMeshAttributes.h"
#include <queue>

using namespace UE::Geometry;

namespace AGRMesh
{
constexpr double CosSmooth = .985; // normals within 10 degrees do not tear

double SampleMm(const FRelief& Relief, const agr::Field& F, FVector2f UV)
{
	double X = double(UV.X) * F.W - .5, Y = double(UV.Y) * F.H - .5;
	const auto Fix = [&](int64 I, int32 N) { return Relief.bRepeats ? int32(((I % N) + N) % N) : int32(FMath::Clamp<int64>(I, 0, N - 1)); };
	const int64 Ix = FMath::FloorToInt64(X), Iy = FMath::FloorToInt64(Y);
	const double U = X - Ix, V = Y - Iy;
	const int32 X0 = Fix(Ix, F.W), X1 = Fix(Ix + 1, F.W), Y0 = Fix(Iy, F.H), Y1 = Fix(Iy + 1, F.H);
	return (F.At(X0, Y0) * (1 - U) + F.At(X1, Y0) * U) * (1 - V) + (F.At(X0, Y1) * (1 - U) + F.At(X1, Y1) * U) * V;
}

bool Load(const UStaticMesh& Source, FDynamicMesh3& Out, TArray<int32>& SlotToMaterial, FString& Error)
{
	const FMeshDescription* Description = Source.GetMeshDescription(0);
	if (!Description || Description->Triangles().Num() == 0)
	{
		Error = TEXT("the mesh has no editable source geometry");
		return false;
	}
	TArray<int32> GroupToSlot;
	SlotToMaterial.Reset();
	for (int32 Section = 0; Section < Description->PolygonGroups().Num(); Section++)
	{
		const int32 Material = Source.GetSectionInfoMap().Get(0, Section).MaterialIndex;
		GroupToSlot.Add(SlotToMaterial.AddUnique(Material));
	}
	FMeshDescriptionToDynamicMesh Convert;
	Convert.bUseCompactedPolygonGroupIDValues = true;
	Convert.SetPolygonGroupToMaterialIndexMap(GroupToSlot);
	Convert.Convert(Description, Out);
	if (!Out.HasAttributes() || !Out.Attributes()->PrimaryUV() || Out.Attributes()->PrimaryUV()->ElementCount() == 0)
	{
		Error = TEXT("the mesh has no texture coordinates");
		return false;
	}
	if (!Out.Attributes()->HasMaterialID())
	{
		Out.Attributes()->EnableMaterialID();
		for (int32 T : Out.TriangleIndicesItr())
			Out.Attributes()->GetMaterialID()->SetValue(T, 0);
	}
	const FMeshBuildSettings& Build = Source.GetSourceModel(0).BuildSettings;
	if (!Build.BuildScale3D.Equals(FVector::OneVector))
		MeshTransforms::Scale(Out, Build.BuildScale3D, FVector3d::Zero(), true);
	// Old exporters split every corner. Welded positions are what keeps moved faces together.
	FMergeCoincidentMeshEdges Weld(&Out);
	Weld.MergeVertexTolerance = FMath::Max(1e-4, Out.GetBounds().MaxDim() * 1e-6);
	Weld.MergeSearchTolerance = Weld.MergeVertexTolerance * 2;
	Weld.OnlyUniquePairs = false;
	Weld.Apply();
	FDynamicMeshNormalOverlay* Normals = Out.Attributes()->PrimaryNormals();
	bool bNormals = !Build.bRecomputeNormals;
	for (int32 T : Out.TriangleIndicesItr())
	{
		if (!bNormals) break;
		if (!Normals->IsSetTriangle(T)) { bNormals = false; break; }
		FVector3f A, B, C;
		Normals->GetTriElements(T, A, B, C);
		bNormals = A.SquaredLength() > .5f && B.SquaredLength() > .5f && C.SquaredLength() > .5f;
	}
	if (!bNormals)
	{
		FMeshNormals::InitializeOverlayTopologyFromOpeningAngle(&Out, Normals, 45);
		FMeshNormals::QuickRecomputeOverlayNormals(Out);
	}
	return true;
}

TArray<FScale> Measure(const FDynamicMesh3& Mesh, int32 NumSlots)
{
	struct FSum { double U = 0, V = 0, Area = 0; FVector2f Lo = FVector2f(1e9f), Hi = FVector2f(-1e9f); };
	TArray<FSum> Sums;
	Sums.SetNum(NumSlots);
	const auto* UVs = Mesh.Attributes()->PrimaryUV();
	const auto* Ids = Mesh.Attributes()->GetMaterialID();
	for (int32 T : Mesh.TriangleIndicesItr())
	{
		const int32 Slot = Ids->GetValue(T);
		if (!Sums.IsValidIndex(Slot) || !UVs->IsSetTriangle(T)) continue;
		FVector3d P[3];
		FVector2f Q[3];
		Mesh.GetTriVertices(T, P[0], P[1], P[2]);
		UVs->GetTriElements(T, Q[0], Q[1], Q[2]);
		const FVector2d A(Q[1] - Q[0]), B(Q[2] - Q[0]);
		const double Det = A.X * B.Y - A.Y * B.X, Area = Mesh.GetTriArea(T);
		if (FMath::Abs(Det) < 1e-12 || Area < 1e-8) continue;
		const FVector3d E = P[1] - P[0], F = P[2] - P[0];
		FSum& S = Sums[Slot];
		S.U += Area * ((E * B.Y - F * A.Y) / Det).Length();
		S.V += Area * ((F * A.X - E * B.X) / Det).Length();
		S.Area += Area;
		for (const FVector2f& X : Q)
		{
			S.Lo = FVector2f(FMath::Min(S.Lo.X, X.X), FMath::Min(S.Lo.Y, X.Y));
			S.Hi = FVector2f(FMath::Max(S.Hi.X, X.X), FMath::Max(S.Hi.Y, X.Y));
		}
	}
	TArray<FScale> Out;
	for (const FSum& S : Sums)
	{
		FScale& R = Out.AddDefaulted_GetRef();
		if (S.Area > 0)
		{
			R.TileMm = FVector2f(float(S.U / S.Area * 10), float(S.V / S.Area * 10));
			R.Reach = S.Hi - S.Lo;
		}
	}
	return Out;
}

namespace
{
struct FView
{
	const FDynamicMesh3& Mesh;
	const FJob& Job;
	const FDynamicMeshUVOverlay* UVs;
	const FDynamicMeshNormalOverlay* Normals;
	const FDynamicMeshMaterialAttribute* Ids;
	FView(const FDynamicMesh3& M, const FJob& J) : Mesh(M), Job(J), UVs(M.Attributes()->PrimaryUV()), Normals(M.Attributes()->PrimaryNormals()), Ids(M.Attributes()->GetMaterialID()) {}

	const FRelief* Relief(int32 T) const
	{
		const int32 Slot = Ids->GetValue(T);
		return Job.Slots.IsValidIndex(Slot) && Job.Slots[Slot].Height && UVs->IsSetTriangle(T) ? &Job.Slots[Slot] : nullptr;
	}
	double HeightCm(int32 T, const FVector3d& Bary) const
	{
		const FRelief* R = Relief(T);
		if (!R) return 0;
		FVector2f A, B, C;
		UVs->GetTriElements(T, A, B, C);
		return .1 * SampleMm(*R, *R->Height, A * float(Bary.X) + B * float(Bary.Y) + C * float(Bary.Z));
	}
	FVector3d Corner(int32 T, int32 V) const
	{
		const FIndex3i Tri = Mesh.GetTriangle(T);
		return FVector3d(Tri.A == V, Tri.B == V, Tri.C == V);
	}
	// Does the relief break along this edge: split normals, another slot, or jumping heights.
	bool Tears(int32 E) const
	{
		const FIndex2i T = Mesh.GetEdgeT(E), V = Mesh.GetEdgeV(E);
		if (T.B < 0) return Job.bLockOpenEdges;
		const FRelief *A = Relief(T.A), *B = Relief(T.B);
		if (!A && !B) return false;
		if (!A != !B) return true;
		for (int32 K : {V.A, V.B})
			if (Normals->GetElementAtVertex(T.A, K).Dot(Normals->GetElementAtVertex(T.B, K)) < CosSmooth) return true;
		if (Ids->GetValue(T.A) == Ids->GetValue(T.B) && !UVs->IsSeamEdge(E)) return false;
		const double Range = .1 * FMath::Max(A->Maps->MaxMm - A->Maps->MinMm, B->Maps->MaxMm - B->Maps->MinMm);
		for (int32 I = 0; I <= 8; I++)
		{
			const double S = I / 8.;
			const double Ha = HeightCm(T.A, Corner(T.A, V.A) * (1 - S) + Corner(T.A, V.B) * S);
			const double Hb = HeightCm(T.B, Corner(T.B, V.A) * (1 - S) + Corner(T.B, V.B) * S);
			if (FMath::Abs(Ha - Hb) > .04 * Range) return true;
		}
		return false;
	}
};

TArray<double> SeamDistance(const FView& View)
{
	const FDynamicMesh3& M = View.Mesh;
	TArray<double> D;
	D.Init(TNumericLimits<double>::Max(), M.MaxVertexID());
	using FItem = TPair<double, int32>;
	auto Later = [](const FItem& A, const FItem& B) { return A.Key > B.Key; };
	std::priority_queue<FItem, std::vector<FItem>, decltype(Later)> Queue(Later);
	for (int32 E : M.EdgeIndicesItr())
	{
		if (!(View.Job.bMove ? M.IsBoundaryEdge(E) && View.Job.bLockOpenEdges : View.Tears(E))) continue;
		const FIndex2i V = M.GetEdgeV(E);
		for (int32 K : {V.A, V.B})
			if (D[K] > 0) { D[K] = 0; Queue.push(FItem(0., K)); }
	}
	const double Far = 2 * View.Job.SeamFalloffCm;
	while (!Queue.empty())
	{
		const FItem Top = Queue.top();
		Queue.pop();
		if (Top.Key > D[Top.Value] || Top.Key > Far) continue;
		for (int32 N : M.VtxVerticesItr(Top.Value))
		{
			const double Next = Top.Key + Distance(M.GetVertex(Top.Value), M.GetVertex(N));
			if (Next < D[N]) { D[N] = Next; Queue.push(FItem(Next, N)); }
		}
	}
	return D;
}

double Weight(double Distance, double Falloff)
{
	return Falloff <= 0 ? (Distance > 0 ? 1 : 0) : FMath::SmoothStep(0., Falloff, Distance);
}

// Largest gap between the height and the flat triangle that stands for it, in cm.
double Error(const FView& View, int32 T, double TexelCm, double Longest)
{
	const int32 N = FMath::Clamp(FMath::CeilToInt32(Longest / FMath::Max(2 * TexelCm, .01)), 2, 12);
	const double A = View.HeightCm(T, FVector3d(1, 0, 0)), B = View.HeightCm(T, FVector3d(0, 1, 0)), C = View.HeightCm(T, FVector3d(0, 0, 1));
	double Worst = 0;
	for (int32 I = 0; I <= N; I++)
		for (int32 J = 0; J <= N - I; J++)
		{
			const FVector3d P(double(I) / N, double(J) / N, double(N - I - J) / N);
			Worst = FMath::Max(Worst, FMath::Abs(View.HeightCm(T, P) - (A * P.X + B * P.Y + C * P.Z)));
		}
	return Worst;
}

// Splits longest edges until every triangle is close enough. Splitting an edge
// splits both its triangles, so no gap can open.
void Refine(FDynamicMesh3& Mesh, const FJob& Job, FOutcome& Out)
{
	for (int32 Pass = 0; Pass < 40; Pass++)
	{
		const FView View(Mesh, Job);
		const TArray<double> Seam = Job.bMove ? TArray<double>() : SeamDistance(View);
		TArray<TPair<double, int32>> Wanted; // error, edge
		Wanted.Init({0., -1}, Mesh.MaxTriangleID());
		ParallelFor(Mesh.MaxTriangleID(), [&](int32 T)
		{
			if (!Mesh.IsTriangle(T)) return;
			const FRelief* R = View.Relief(T);
			if (!R) return;
			const FIndex3i Edges = Mesh.GetTriEdges(T), Tri = Mesh.GetTriangle(T);
			double Longest = 0;
			int32 Which = -1;
			for (int32 K = 0; K < 3; K++)
			{
				const double L = Distance(Mesh.GetEdgePoint(Edges[K], 0), Mesh.GetEdgePoint(Edges[K], 1));
				// Neighbours must agree on ties, or flat grids keep splitting the wrong diagonal.
				if (L > Longest * (1 + 1e-6) || (L > Longest * (1 - 1e-6) && Edges[K] > Which)) { Longest = L; Which = Edges[K]; }
			}
			if (Longest < 2 * Job.MinEdgeCm) return;
			if (Job.bMove)
			{
				const double E = Error(View, T, .1 * FMath::Min(R->Maps->TexelMmU, R->Maps->TexelMmV), Longest);
				if (E > Job.TargetErrorCm) Wanted[T] = {E, Which};
			}
			else
			{
				const double Near = FMath::Min3(Seam[Tri.A], Seam[Tri.B], Seam[Tri.C]);
				if (Near < Job.SeamFalloffCm && Longest > FMath::Max(.6 * Job.SeamFalloffCm, 2 * Job.MinEdgeCm)) Wanted[T] = {Longest, Which};
			}
		});
		Wanted.RemoveAllSwap([](const TPair<double, int32>& W) { return W.Value < 0; });
		if (Wanted.IsEmpty()) return;
		Wanted.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key != B.Key ? A.Key > B.Key : A.Value < B.Value; });
		TSet<int32> Done;
		for (const TPair<double, int32>& W : Wanted)
		{
			if (Mesh.TriangleCount() + 2 > Job.MaxTriangles) { Out.bBudgetHit = true; return; }
			bool bAlready = false;
			Done.Add(W.Value, &bAlready);
			if (bAlready) continue;
			FDynamicMesh3::FEdgeSplitInfo Info;
			Mesh.SplitEdge(W.Value, Info);
		}
	}
}

struct FCorner { FVector3d Normal; double Height; int32 Count; };

// One offset for a welded vertex. It has to satisfy the height on every face
// that meets there, which at a hard edge no single normal can do.
FVector3d Offset(const FView& View, int32 V)
{
	TArray<FCorner, TInlineAllocator<8>> Corners;
	FVector3d Side = FVector3d::Zero();
	int32 Sides = 0;
	for (int32 T : View.Mesh.VtxTrianglesItr(V))
	{
		if (View.Mesh.GetTriArea(T) < 1e-10) continue;
		const FVector3d N = Normalized(FVector3d(View.Normals->GetElementAtVertex(T, V)));
		const FVector3d Bary = View.Corner(T, V);
		const double H = View.HeightCm(T, Bary);
		FCorner* Same = Corners.FindByPredicate([&](const FCorner& C) { return C.Normal.Dot(N) > CosSmooth; });
		if (Same) { Same->Height += H; Same->Count++; }
		else Corners.Add({N, H, 1});
		const FRelief* R = View.Relief(T);
		if (R && R->bLateral)
		{
			FVector3d P[3];
			FVector2f Q[3];
			View.Mesh.GetTriVertices(T, P[0], P[1], P[2]);
			View.UVs->GetTriElements(T, Q[0], Q[1], Q[2]);
			const FVector2d A(Q[1] - Q[0]), B(Q[2] - Q[0]);
			const double Det = A.X * B.Y - A.Y * B.X;
			if (FMath::Abs(Det) > 1e-12)
			{
				const FVector3d Du = Normalized((P[1] - P[0]) * (B.Y / Det) - (P[2] - P[0]) * (A.Y / Det)), Dv = Normalized((P[2] - P[0]) * (A.X / Det) - (P[1] - P[0]) * (B.X / Det));
				const FVector2f UV = View.UVs->GetElementAtVertex(T, V);
				Side += .1 * (Du * SampleMm(*R, R->Maps->LateralU, UV) + Dv * SampleMm(*R, R->Maps->LateralV, UV));
				Sides++;
			}
		}
	}
	if (Corners.IsEmpty()) return FVector3d::Zero();
	double Most = 0;
	for (FCorner& C : Corners) { C.Height /= C.Count; Most = FMath::Max(Most, FMath::Abs(C.Height)); }
	if (Corners.Num() == 1) return Corners[0].Normal * Corners[0].Height + (Sides ? Side / double(Sides) : FVector3d::Zero());
	FMatrix3d A = FMatrix3d::Zero();
	FVector3d B = FVector3d::Zero();
	for (const FCorner& C : Corners)
	{
		A.Row0 += C.Normal * C.Normal.X;
		A.Row1 += C.Normal * C.Normal.Y;
		A.Row2 += C.Normal * C.Normal.Z;
		B += C.Normal * C.Height;
	}
	A.Row0.X += 1e-4; A.Row1.Y += 1e-4; A.Row2.Z += 1e-4;
	FVector3d D = A.Inverse() * B;
	const double Length = D.Length();
	return Length > 2 * Most && Length > 0 ? D * (2 * Most / Length) : D;
}
} // namespace

FOutcome Rebuild(FDynamicMesh3& Mesh, const FJob& Job)
{
	const double Start = FPlatformTime::Seconds();
	FOutcome Out;
	const auto Open = [&] { int32 N = 0; for (int32 E : Mesh.EdgeIndicesItr()) N += Mesh.IsBoundaryEdge(E); return N; };
	Out.OpenEdgesBefore = Open();
	Refine(Mesh, Job, Out);
	const FView View(Mesh, Job);
	const TArray<double> Seam = SeamDistance(View);
	TArray<double> Weights;
	Weights.Init(1, Mesh.MaxVertexID());
	for (int32 V : Mesh.VertexIndicesItr()) Weights[V] = Weight(Seam[V], Job.SeamFalloffCm);
	double Area = 0, Frozen = 0;
	for (int32 T : Mesh.TriangleIndicesItr())
	{
		if (!View.Relief(T)) continue;
		const FIndex3i Tri = Mesh.GetTriangle(T);
		const double A = Mesh.GetTriArea(T);
		Area += A;
		Frozen += A * (1 - (Weights[Tri.A] + Weights[Tri.B] + Weights[Tri.C]) / 3);
	}
	Out.FrozenShare = Area > 0 ? Frozen / Area : 0;
	if (Job.bMove)
	{
		TArray<double> Errors;
		Errors.Init(0, Mesh.MaxTriangleID());
		ParallelFor(Mesh.MaxTriangleID(), [&](int32 T)
		{
			const FRelief* R = Mesh.IsTriangle(T) ? View.Relief(T) : nullptr;
			if (!R) return;
			FVector3d A, B, C;
			Mesh.GetTriVertices(T, A, B, C);
			Errors[T] = Error(View, T, .1 * FMath::Min(R->Maps->TexelMmU, R->Maps->TexelMmV), FMath::Max3(Distance(A, B), Distance(B, C), Distance(C, A)));
		});
		for (double E : Errors) Out.MaxErrorCm = FMath::Max(Out.MaxErrorCm, E);
		TArray<FVector3d> Moves;
		Moves.Init(FVector3d::Zero(), Mesh.MaxVertexID());
		ParallelFor(Mesh.MaxVertexID(), [&](int32 V) { if (Mesh.IsVertex(V)) Moves[V] = Offset(View, V) * Weights[V]; });
		for (int32 V : Mesh.VertexIndicesItr()) Mesh.SetVertex(V, Mesh.GetVertex(V) + Moves[V]);
		// Same smoothing groups as the source, new directions.
		FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
	}
	TArray<float> Sky;
	Sky.Init(1, Mesh.MaxVertexID());
	if (Job.bOcclusion)
	{
		const FDynamicMeshAABBTree3 Tree(&Mesh);
		FMeshNormals Smooth(&Mesh);
		Smooth.ComputeVertexNormals();
		const double Reach = FMath::Clamp(Mesh.GetBounds().DiagonalLength() * .1, 5., 60.);
		ParallelFor(Mesh.MaxVertexID(), [&](int32 V)
		{
			if (!Mesh.IsVertex(V)) return;
			const FVector3d N = Smooth[V], P = Mesh.GetVertex(V) + N * .05;
			FVector3d X, Y;
			VectorUtil::MakePerpVectors(N, X, Y);
			constexpr int32 Rays = 32;
			double Lost = 0;
			for (int32 I = 0; I < Rays; I++)
			{
				const double R = FMath::Sqrt((I + .5) / Rays), Phi = I * 2.399963229728653; // cosine weighted spiral
				const FVector3d D = X * (R * FMath::Cos(Phi)) + Y * (R * FMath::Sin(Phi)) + N * FMath::Sqrt(1 - R * R);
				double Hit = 0;
				int32 Tri = -1;
				IMeshSpatial::FQueryOptions Query;
				Query.MaxDistance = Reach;
				if (Tree.FindNearestHitTriangle(FRay3d(P, D), Hit, Tri, Query)) Lost += 1 - Hit / Reach;
			}
			Sky[V] = float(1 - Lost / Rays);
		});
	}
	// Red: sky seen by the mesh. Alpha: how much Nanite may displace here.
	Mesh.Attributes()->DisablePrimaryColors();
	Mesh.Attributes()->EnablePrimaryColors();
	FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
	TArray<int32> Element;
	Element.Init(-1, Mesh.MaxVertexID());
	for (int32 V : Mesh.VertexIndicesItr()) Element[V] = Colors->AppendElement(FVector4f(Sky[V], 1, 1, float(Weights[V])));
	for (int32 T : Mesh.TriangleIndicesItr())
	{
		const FIndex3i Tri = Mesh.GetTriangle(T);
		Colors->SetTriangle(T, FIndex3i(Element[Tri.A], Element[Tri.B], Element[Tri.C]));
	}
	Out.OpenEdgesAfter = Open();
	Out.Triangles = Mesh.TriangleCount();
	Out.Seconds = FPlatformTime::Seconds() - Start;
	return Out;
}

FDynamicMesh3 Simplify(const FDynamicMesh3& Mesh, double ErrorCm)
{
	FDynamicMesh3 Out;
	Out.Copy(Mesh, false, false, false, false);
	FDynamicMesh3 Target(Out);
	FDynamicMeshAABBTree3 Tree(&Target);
	FMeshProjectionTarget Projection(&Target, &Tree);
	FVolPresMeshSimplification Reduce(&Out);
	Reduce.SetProjectionTarget(&Projection);
	Reduce.ProjectionMode = FVolPresMeshSimplification::ETargetProjectionMode::NoProjection;
	Reduce.GeometricErrorConstraint = FVolPresMeshSimplification::EGeometricErrorCriteria::PredictedPointToProjectionTarget;
	Reduce.GeometricErrorTolerance = ErrorCm;
	Reduce.SimplifyToTriangleCount(12);
	Out.CompactInPlace();
	return Out;
}
} // namespace AGRMesh
