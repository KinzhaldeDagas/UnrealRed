#include "AGRBudget.h"
#include "AGRBuilder.h"
#include "AGRMaterials.h"
#include "AGRMesh.h"
#include "AGRReconstructCommandlet.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/BodySetup.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace UE::Geometry;
#define AGR_TEST(Class, Name) IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "AGR." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter)

namespace AGRTests
{
static const TCHAR* Root = TEXT("/Game/__AGRTests");

// Running bond bricks, dark joints.
static agr::Image Bricks()
{
	agr::Image P;
	P.W = P.H = 256;
	P.V.resize(256 * 256);
	FRandomStream R(7);
	for (int32 Y = 0; Y < 256; Y++)
		for (int32 X = 0; X < 256; X++)
		{
			const int32 Row = Y / 32, Bx = (X + (Row % 2) * 32) % 256;
			const bool bJoint = Y % 32 < 4 || Bx % 64 < 4;
			const float Tone = .08f * FMath::Sin(float((Bx / 64) * 5 + Row * 3)), N = R.FRandRange(-.04f, .04f);
			P.V[Y * 256 + X] = bJoint ? std::array<float, 4>{.2f + N, .19f + N, .18f + N, 1} : std::array<float, 4>{.6f + Tone + N, .33f + Tone + N, .25f + Tone + N, 1};
		}
	return P;
}

// A box of 200 cm with one relief of constant height on all sides.
static FDynamicMesh3 Box(double Half)
{
	FDynamicMesh3 Mesh;
	for (int32 I = 0; I < 8; I++) Mesh.AppendVertex(FVector3d(I & 1 ? Half : -Half, I & 2 ? Half : -Half, I & 4 ? Half : -Half));
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnableMaterialID();
	auto* UVs = Mesh.Attributes()->PrimaryUV();
	auto* Normals = Mesh.Attributes()->PrimaryNormals();
	for (int32 Axis = 0; Axis < 3; Axis++)
		for (int32 Side = 0; Side < 2; Side++)
		{
			FVector3f N(0, 0, 0);
			N[Axis] = Side ? 1 : -1;
			const int32 A = 1 << Axis, B = 1 << ((Axis + 1) % 3), C = 1 << ((Axis + 2) % 3), O = Side ? A : 0;
			const int32 Quad[4] = {O, O | B, O | B | C, O | C};
			const FVector2f Uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
			int32 E[4], M[4];
			for (int32 K = 0; K < 4; K++) { E[K] = UVs->AppendElement(Uv[K]); M[K] = Normals->AppendElement(N); }
			for (int32 K = 1; K < 3; K++)
			{
				const int32 Y = Side ? K + 1 : K, Z = Side ? K : K + 1;
				const int32 T = Mesh.AppendTriangle(Quad[0], Quad[Y], Quad[Z]);
				UVs->SetTriangle(T, FIndex3i(E[0], E[Y], E[Z]));
				Normals->SetTriangle(T, FIndex3i(M[0], M[Y], M[Z]));
				Mesh.Attributes()->GetMaterialID()->SetValue(T, 0);
			}
		}
	return Mesh;
}

static void Clean()
{
	const FString Dir = FPackageName::LongPackageNameToFilename(FString(Root) + TEXT("/"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
}
} // namespace AGRTests

AGR_TEST(FAGRCoreTest, "Core")
bool FAGRCoreTest::RunTest(const FString&)
{
	FString Error;
	const agr::Priors* Data = AGRBuilder::Priors(Error);
	if (!TestNotNull(TEXT("priors ") + Error, Data)) return false;
	TestTrue(TEXT("references loaded"), Data->References.size() > 50);
	for (const agr::Profile& P : agr::Profiles())
	{
		if (!P.Prior.empty()) { TestNotNull(UTF8_TO_TCHAR(("prior of " + P.Name).c_str()), Data->Find(P.Prior)); continue; }
		// Glass and plants have no relief scans and must be turned down, not guessed.
		agr::Settings S;
		S.Material = P.Name;
		agr::Result R;
		const bool bMade = agr::Reconstruct(AGRTests::Bricks(), S, *Data, R);
		TestTrue(UTF8_TO_TCHAR((P.Name + " gets no relief").c_str()), !bMade || R.MaxMm - R.MinMm < .01f);
	}
	for (const auto& S : Data->Sources) TestTrue(TEXT("free licence"), S[3].find("CC0") != std::string::npos || S[3].find("CC-BY") != std::string::npos || S[3].find("CC BY") != std::string::npos);
	bool bObject = false;
	for (const auto& [Name, Class] : std::initializer_list<std::pair<const char*, const char*>>{{"T_mtl_rivetwall01", "painted_metal"}, {"mtl_rivetwall01", "painted_metal"}, {"rck_castlebrick01", "masonry"}, {"T_sld_roof_tiles01", "roof_tile"}, {"sld_wood_floor01", "wood"}})
		TestEqual(Name, FString(UTF8_TO_TCHAR(agr::ClassFromName(Name, bObject).first.c_str())), FString(Class));
	agr::Priors Bad;
	std::string Why;
	TestFalse(TEXT("garbage is refused"), agr::Priors::Parse("nonsense\t1\n", Bad, Why));

	agr::Settings O;
	O.Name = "brick_wall";
	O.TileMmU = O.TileMmV = 2000;
	agr::Result A, B;
	TestTrue(TEXT("reconstructs"), agr::Reconstruct(AGRTests::Bricks(), O, *Data, A));
	TestTrue(TEXT("again"), agr::Reconstruct(AGRTests::Bricks(), O, *Data, B));
	TestEqual(TEXT("class"), FString(UTF8_TO_TCHAR(A.Material.c_str())), FString(TEXT("brick")));
	TestTrue(TEXT("same input, same output"), A.Height.V == B.Height.V);
	TestEqual(TEXT("bricks found"), A.Elements, 32);
	double Joint = 0, Body = 0, Sum = 0;
	int32 Nj = 0, Nb = 0;
	for (int32 Y = 0; Y < A.Height.H; Y++)
		for (int32 X = 0; X < A.Height.W; X++)
		{
			const int32 Px = X * 256 / A.Height.W, Py = Y * 256 / A.Height.H, Row = Py / 32, Bx = (Px + (Row % 2) * 32) % 256;
			const float H = A.Height.At(X, Y);
			Sum = FMath::Max(Sum, double(FMath::Abs(H - A.Base.At(X, Y) - A.Residual.At(X, Y))));
			if (Py % 32 == 2 || Bx % 64 == 2) { Joint += H; Nj++; }
			else if (Py % 32 > 12 && Py % 32 < 24 && Bx % 64 > 16 && Bx % 64 < 52) { Body += H; Nb++; }
		}
	TestTrue(TEXT("mortar is recessed"), Joint / Nj < Body / Nb - 1);
	TestTrue(TEXT("base and residual make the height"), Sum < 1e-3);
	TestTrue(TEXT("normals fit the height"), A.Measured.NormalErrorDeg < 1.5f);
	TestTrue(TEXT("wraps"), A.Measured.SeamRatio < 1.5f);

	// Slopes of a wave must integrate back to it.
	agr::Field H(128, 128), Dx, Dy, Back;
	for (int32 Y = 0; Y < 128; Y++) for (int32 X = 0; X < 128; X++) H.At(X, Y) = 5 * FMath::Sin(2 * PI * X * 3 / 128) * FMath::Cos(2 * PI * Y * 2 / 128);
	agr::Slopes(H, 4, 4, Dx, Dy);
	agr::Integrate(Dx, Dy, 4, 4, Back);
	double Worst = 0;
	for (size_t I = 0; I < H.Num(); I++) Worst = FMath::Max(Worst, double(FMath::Abs(H.V[I] - Back.V[I])));
	TestTrue(FString::Printf(TEXT("integration error %.3f of 5 mm"), Worst), Worst < .1);
	return true;
}

AGR_TEST(FAGRMeshTest, "Mesh")
bool FAGRMeshTest::RunTest(const FString&)
{
	agr::Result Maps;
	Maps.TexelMmU = Maps.TexelMmV = 2000.f / 64;
	Maps.MinMm = -20;
	Maps.MaxMm = 20;
	Maps.Base = agr::Field(64, 64, 10);
	AGRMesh::FJob Job;
	Job.Slots.Add({&Maps, &Maps.Base, true, false});
	Job.MinEdgeCm = 2;
	Job.bMove = true;
	FDynamicMesh3 Mesh = AGRTests::Box(100);
	TestTrue(TEXT("box faces outwards"), Mesh.GetTriNormal(0).Dot(Mesh.GetTriCentroid(0)) * (FVector3d(Mesh.Attributes()->PrimaryNormals()->GetElementAtVertex(0, Mesh.GetTriangle(0).A)).Dot(Mesh.GetTriNormal(0))) > 0);
	AGRMesh::FOutcome Out = AGRMesh::Rebuild(Mesh, Job);
	// Every face moves out by 1 cm, so corners must sit on a box of 101.
	for (int32 V : Mesh.VertexIndicesItr()) TestTrue(TEXT("mitred corner"), Mesh.GetVertex(V).GetAbs().Equals(FVector3d(101), .01));
	TestEqual(TEXT("flat relief needs no triangles"), Out.Triangles, 12);

	for (int32 Y = 0; Y < 64; Y++) for (int32 X = 0; X < 64; X++) Maps.Base.At(X, Y) = 15 * FMath::Sin(2 * PI * X / 32.f) * FMath::Sin(2 * PI * Y / 32.f);
	Mesh = AGRTests::Box(100);
	Out = AGRMesh::Rebuild(Mesh, Job);
	TestTrue(FString::Printf(TEXT("refined to %d"), Out.Triangles), Out.Triangles > 2000);
	TestFalse(TEXT("within budget"), Out.bBudgetHit);
	TestTrue(FString::Printf(TEXT("largest error %.3f cm"), Out.MaxErrorCm), Out.MaxErrorCm <= Job.TargetErrorCm + .02);
	TestEqual(TEXT("still watertight"), Out.OpenEdgesAfter, 0);
	TestTrue(TEXT("valid topology"), Mesh.CheckValidity(FDynamicMesh3::FValidityOptions(), EValidityCheckFailMode::ReturnOnly));

	Job.MaxTriangles = 1000;
	Mesh = AGRTests::Box(100);
	Out = AGRMesh::Rebuild(Mesh, Job);
	TestTrue(TEXT("budget kept and reported"), Out.Triangles <= 1000 && Out.bBudgetHit);
	TestEqual(TEXT("watertight on budget"), Out.OpenEdgesAfter, 0);

	// For Nanite the box stays put and carries weights that vanish at hard edges.
	Job.MaxTriangles = 100000;
	Job.bMove = false;
	Mesh = AGRTests::Box(100);
	Out = AGRMesh::Rebuild(Mesh, Job);
	const auto* Colors = Mesh.Attributes()->PrimaryColors();
	bool bEdges = true, bFull = false;
	for (int32 T : Mesh.TriangleIndicesItr())
		for (int32 K = 0; K < 3; K++)
		{
			const FVector3d P = Mesh.GetVertex(Mesh.GetTriangle(T)[K]).GetAbs();
			const int32 OnFaces = (P.X > 99.99) + (P.Y > 99.99) + (P.Z > 99.99);
			const float W = Colors->GetElementAtVertex(T, Mesh.GetTriangle(T)[K]).W;
			if (OnFaces > 1) bEdges &= W < 1e-4f;
			bFull |= W > .999f;
		}
	TestTrue(TEXT("no Nanite displacement on hard edges"), bEdges);
	TestTrue(TEXT("full displacement inside"), bFull);
	TestTrue(TEXT("frozen share is sane"), Out.FrozenShare > .01 && Out.FrozenShare < .3);
	return true;
}

AGR_TEST(FAGRBudgetTest, "Budget")
bool FAGRBudgetTest::RunTest(const FString&)
{
	const auto Make = [](float Pixels, int64 Bytes, uint32 Group, bool bWas) { FAGRCandidate C; C.Pixels = Pixels; C.Bytes = Bytes; C.Group = Group; C.bWasDisplaced = bWas; return C; };
	const TArray<FAGRCandidate> C = {Make(10, 100, 1, false), Make(5, 100, 1, false), Make(8, 150, 2, false), Make(.5f, 10, 3, false), Make(.9f, 10, 3, true)};
	const auto All = UAGRBudgetSubsystem::Choose(C, 10, 1000, 1);
	TestTrue(TEXT("too small ones stay flat, hysteresis keeps the other"), All == TArray<bool>({true, true, true, false, true}));
	TestTrue(TEXT("component limit takes the largest"), UAGRBudgetSubsystem::Choose(C, 1, 1000, 1) == TArray<bool>({true, false, false, false, false}));
	TestTrue(TEXT("shared textures are paid once"), UAGRBudgetSubsystem::Choose(C, 10, 120, 1) == TArray<bool>({true, true, false, false, true}));
	TestEqual(TEXT("bucket holds both signs"), AGRMaterials::BucketFor(-1.9f, .5f), 4.f);
	TestEqual(TEXT("too deep"), AGRMaterials::BucketFor(-17, 0), 0.f);
	return true;
}

AGR_TEST(FAGRConfigTest, "Config")
bool FAGRConfigTest::RunTest(const FString&)
{
	FAGRBatchConfig C;
	FString Error;
	FAGROptions O;
	TestTrue(TEXT("parses ") + Error, FAGRBatchConfig::Parse(TEXT(R"({"defaults":{"mode":"OfflineMesh","maxTriangles":5000},"assets":{"Wall":{"DepthScale":1.5,"materials":{"*":"brick"}}}})"), FAGROptions(), C, Error));
	TestTrue(TEXT("applies"), C.For(TEXT("/Game/X/Wall"), O, Error));
	TestTrue(TEXT("both levels"), O.Mode == EAGRMode::OfflineMesh && O.MaxTriangles == 5000 && O.DepthScale == 1.5f && O.Materials.FindRef(TEXT("*")) == TEXT("brick"));
	TestTrue(TEXT("others keep defaults"), C.For(TEXT("/Game/X/Door"), O, Error) && O.DepthScale == 0 && O.MaxTriangles == 5000);
	TestFalse(TEXT("typos are errors"), FAGRBatchConfig::Parse(TEXT(R"({"defaults":{"maxTriangels":5}})"), FAGROptions(), C, Error));
	AddExpectedError(TEXT("Unable to import"), EAutomationExpectedErrorFlags::Contains, 2);
	TestFalse(TEXT("bad enum is an error"), FAGRBatchConfig::Parse(TEXT(R"({"defaults":{"mode":"Best"}})"), FAGROptions(), C, Error));
	return true;
}

AGR_TEST(FAGRBuildTest, "Build")
bool FAGRBuildTest::RunTest(const FString&)
{
	AGRTests::Clean();
	ON_SCOPE_EXIT { AGRTests::Clean(); };
	const agr::Image P = AGRTests::Bricks();
	FImage Image(P.W, P.H, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	for (int64 I = 0; I < Image.AsBGRA8().Num(); I++) Image.AsBGRA8()[I] = FColor(uint8(P.V[I][0] * 255), uint8(P.V[I][1] * 255), uint8(P.V[I][2] * 255), 255);
	const FString File = FPaths::ProjectSavedDir() / TEXT("AGRTests/brick_wall.png");
	FString Error;
	TestTrue(TEXT("picture written"), FImageUtils::SaveImageByExtension(*File, Image));
	UTexture2D* Texture = AGRBuilder::ImportPicture(AGRTests::Root, File, Error);
	UStaticMesh* Panel = Texture ? AGRBuilder::MakePanel(AGRTests::Root, Texture, 2000, Error) : nullptr;
	if (!TestNotNull(TEXT("panel ") + Error, Panel)) return false;
	const FString Before = Panel->GetSourceModel(0).GetMeshDescriptionBulkData()->GetIdString();
	Panel->GetOutermost()->SetDirtyFlag(false);
	Texture->GetOutermost()->SetDirtyFlag(false);
	FAGROptions O;
	O.MaxTextureSize = 512;
	O.MaxTriangles = 60000;
	for (EAGRMode Mode : {EAGRMode::Tessellation, EAGRMode::OfflineMesh, EAGRMode::Hybrid, EAGRMode::Shading, EAGRMode::Auto})
	{
		const FString Name = StaticEnum<EAGRMode>()->GetNameStringByValue(int64(Mode)) + TEXT(": ");
		O.Mode = Mode;
		O.Collision = Mode == EAGRMode::OfflineMesh ? EAGRCollision::ConvexHulls : Mode == EAGRMode::Hybrid ? EAGRCollision::Simplified : EAGRCollision::Original;
		const FAGRBuildResult R = AGRBuilder::Build(Panel, O, AGRTests::Root);
		if (!TestNotNull(Name + R.Error, R.Asset)) continue;
		const FAGRSurface& S = R.Asset->Surfaces[0];
		TestTrue(Name + TEXT("has Nanite data"), R.Asset->Mesh->HasValidNaniteData());
		TestEqual(Name + TEXT("recognised"), S.Class, FString(TEXT("brick")));
		TestTrue(Name + TEXT("height is 16 bit"), !S.Displaced || S.BucketCm > 0);
		TestTrue(Name + TEXT("displaced only when Nanite moves it"), (S.Displaced != nullptr) == (R.Asset->Mode == EAGRMode::Tessellation || R.Asset->Mode == EAGRMode::Hybrid));
		if (Mode == EAGRMode::Tessellation)
		{
			UTexture* Height = nullptr;
			TestTrue(TEXT("height bound"), S.Displaced->GetTextureParameterValue(FName(TEXT("Height")), Height) && Height);
			if (Height) TestTrue(TEXT("height built as G16"), Cast<UTexture2D>(Height)->GetPixelFormat() == PF_G16);
			UTexture* Color = nullptr;
			S.Displaced->GetTextureParameterValue(FName(TEXT("BaseColor")), Color);
			TestTrue(TEXT("original picture is used, not a copy"), Color == Texture);
			TestTrue(TEXT("tessellation on"), S.Displaced->IsTessellationEnabled() && !S.Shading->IsTessellationEnabled());
			TestEqual(TEXT("magnitude"), S.Displaced->GetDisplacementScaling().Magnitude, S.BucketCm);
			const FAGRBuildResult Again = AGRBuilder::Build(Panel, O, AGRTests::Root);
			TestTrue(TEXT("same request is reused"), Again.bReused && Again.Asset == R.Asset);
			UTexture2D* Same = AGRBuilder::ImportPicture(AGRTests::Root, File, Error);
			UStaticMesh* Panel2 = AGRBuilder::MakePanel(AGRTests::Root, Same, 2000, Error);
			TestTrue(TEXT("the same picture file is reused too"), AGRBuilder::Build(Panel2, O, AGRTests::Root).bReused);
			Panel = Panel2;
			Texture = Same;
			Panel->GetOutermost()->SetDirtyFlag(false);
			Texture->GetOutermost()->SetDirtyFlag(false);
		}
		if (Mode == EAGRMode::OfflineMesh)
		{
			TestTrue(TEXT("real triangles"), R.Asset->Mesh->GetNumNaniteTriangles() > 1000);
			TestTrue(TEXT("hulls"), R.Asset->Mesh->GetBodySetup()->AggGeom.GetElementCount() > 0);
		}
		if (Mode == EAGRMode::Hybrid) TestTrue(TEXT("own collision mesh"), R.Asset->Mesh->ComplexCollisionMesh && R.Asset->Mesh->ComplexCollisionMesh != Panel);
		if (Mode == EAGRMode::Tessellation || Mode == EAGRMode::Shading) TestTrue(TEXT("collision of the source"), R.Asset->Mesh->ComplexCollisionMesh == Panel && R.Asset->Mesh->GetBodySetup()->AggGeom.BoxElems.Num() == 1);
		const FBox Old = Panel->GetBoundingBox(), New = R.Asset->Mesh->GetBoundingBox();
		TestTrue(Name + TEXT("keeps its proportions"), New.GetSize().Equals(Old.GetSize(), 8));
	}
	TestTrue(TEXT("sources untouched"), !Panel->GetOutermost()->IsDirty() && !Texture->GetOutermost()->IsDirty() && Panel->GetSourceModel(0).GetMeshDescriptionBulkData()->GetIdString() == Before);
	O.Materials.Add(TEXT("*"), TEXT("unobtainium"));
	TestFalse(TEXT("unknown class is an error"), AGRBuilder::Build(Panel, O, AGRTests::Root).Error.IsEmpty());
	return true;
}
#endif
