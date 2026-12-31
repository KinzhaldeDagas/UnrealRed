#include "AGRBuilder.h"
#include "AGRMaterials.h"
#include "AGRMesh.h"
#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshToMeshDescription.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GeometryScript/CollisionFunctions.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Interfaces/IPluginManager.h"
#include "JsonObjectConverter.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "UDynamicMesh.h"

using namespace UE::Geometry;

namespace AGRBuilder
{
static FString PriorsHash;

const agr::Priors* Priors(FString& Error)
{
	static agr::Priors Data;
	static bool bLoaded = false;
	if (bLoaded) return &Data;
	const FString File = IPluginManager::Get().FindPlugin(TEXT("AGR"))->GetBaseDir() / TEXT("Data/priors.tsv");
	FString Text;
	std::string Reason;
	if (!FFileHelper::LoadFileToString(Text, *File)) { Error = TEXT("cannot read ") + File; return nullptr; }
	if (!agr::Priors::Parse(TCHAR_TO_UTF8(*Text), Data, Reason)) { Error = File + TEXT(": ") + UTF8_TO_TCHAR(Reason.c_str()); return nullptr; }
	PriorsHash = FMD5::HashAnsiString(*Text);
	bLoaded = true;
	return &Data;
}

namespace
{
struct FSlot
{
	FName Name;
	UMaterialInterface* Material = nullptr;
	UTexture2D *Color = nullptr, *Normal = nullptr;
	agr::Image Picture, NormalPicture;
	agr::Settings Settings;
	agr::Result Result;
	AGRMesh::FScale Scale;
	FString Note;
	bool bUsable = false, bDisplace = false;
};

bool Read(UTexture2D* Texture, agr::Image& Out, bool bColor)
{
	FImage Raw, Image;
	if (!Texture->Source.IsValid() || !Texture->Source.GetMipImage(Raw, 0)) return false;
	Raw.CopyTo(Image, ERawImageFormat::BGRA8, bColor ? EGammaSpace::sRGB : Raw.GammaSpace);
	Out.W = Image.SizeX;
	Out.H = Image.SizeY;
	const TArrayView64<const FColor> Pixels = Image.AsBGRA8();
	Out.V.resize(Pixels.Num());
	for (int64 I = 0; I < Pixels.Num(); I++) Out.V[I] = {Pixels[I].R / 255.f, Pixels[I].G / 255.f, Pixels[I].B / 255.f, Pixels[I].A / 255.f};
	return true;
}

// Does the picture continue across its own border like it does inside.
bool Wraps(const agr::Image& P)
{
	const auto Gap = [&](int32 X0, int32 Y0, int32 X1, int32 Y1)
	{
		float D = 0;
		for (int32 C = 0; C < 3; C++) D += FMath::Abs(P.V[size_t(Y0) * P.W + X0][C] - P.V[size_t(Y1) * P.W + X1][C]);
		return D;
	};
	double Edge[2] = {}, Inside[2] = {};
	for (int32 Y = 0; Y < P.H; Y++)
	{
		Edge[0] += Gap(P.W - 1, Y, 0, Y) / P.H;
		for (int32 X = 0; X + 1 < P.W; X++) Inside[0] += Gap(X, Y, X + 1, Y) / (double(P.H) * (P.W - 1));
	}
	for (int32 X = 0; X < P.W; X++)
	{
		Edge[1] += Gap(X, P.H - 1, X, 0) / P.W;
		for (int32 Y = 0; Y + 1 < P.H; Y++) Inside[1] += Gap(X, Y, X, Y + 1) / (double(P.W) * (P.H - 1));
	}
	return Edge[0] < 2 * Inside[0] + .02 && Edge[1] < 2 * Inside[1] + .02;
}

// The picture that carries the old look, and a normal map when there is one.
void FindTextures(FSlot& S)
{
	if (!S.Material) { S.Note = TEXT("no material"); return; }
	if (S.Material->GetBlendMode() != BLEND_Opaque) { S.Note = TEXT("not opaque, kept as it was"); return; }
	TArray<UTexture*> Used;
	S.Material->GetUsedTextures(Used);
	int64 Best = 0;
	int32 Colors = 0;
	for (UTexture* U : Used)
	{
		auto* T = Cast<UTexture2D>(U);
		if (!T || !T->Source.IsValid()) continue;
		const int64 Size = T->Source.GetSizeX() * T->Source.GetSizeY();
		if (T->CompressionSettings == TC_Normalmap) { if (!S.Normal) S.Normal = T; continue; }
		if (!T->SRGB) continue;
		Colors++;
		const FString Name = T->GetName().ToLower();
		int64 Score = Size;
		for (const TCHAR* Good : {TEXT("diff"), TEXT("albedo"), TEXT("color"), TEXT("base"), TEXT("_d")}) if (Name.Contains(Good)) { Score *= 16; break; }
		for (const TCHAR* Bad : {TEXT("emis"), TEXT("light"), TEXT("mask"), TEXT("detail"), TEXT("noise")}) if (Name.Contains(Bad)) { Score /= 256; break; }
		if (Score > Best) { Best = Score; S.Color = T; }
	}
	if (!S.Color) S.Note = TEXT("no colour texture with source data, kept as it was");
	else if (Colors > 1) S.Note = FString::Printf(TEXT("%d colour textures, took %s; other layers of the old material are not kept"), Colors, *S.Color->GetName());
}

FString Identity(const UStaticMesh& Source, const TArray<FSlot>& Slots, const FAGROptions& Options)
{
	FString Key = FString::Printf(TEXT("%d|%s|%s|%s|%s|"), agr::Version, *PriorsHash, *Source.GetPathName(), *Source.GetSourceModel(0).BuildSettings.BuildScale3D.ToString(), Source.GetSourceModel(0).BuildSettings.bRecomputeNormals ? TEXT("n") : TEXT(""));
	if (const FMeshDescriptionBulkData* Bulk = Source.GetSourceModel(0).GetMeshDescriptionBulkData()) Key += Bulk->GetIdString();
	for (const FSlot& S : Slots)
	{
		Key += TEXT("|") + S.Name.ToString() + TEXT("|") + GetPathNameSafe(S.Material);
		for (UTexture2D* T : {S.Color, S.Normal}) if (T) Key += TEXT("|") + T->Source.GetIdString();
	}
	FString Json;
	FJsonObjectConverter::UStructToJsonObjectString(Options, Json, 0, 0, 0, nullptr, false);
	return FMD5::HashAnsiString(*(Key + Json + AGRMaterials::SharedName())); // Substrate and classic materials are different assets
}

FImage Pack(const std::vector<std::array<float, 3>>& Normal, int32 W, int32 H)
{
	FImage Image(W, H, ERawImageFormat::BGRA8, EGammaSpace::Linear);
	const auto Q = [](float V) { return uint8(FMath::Clamp(FMath::RoundToInt((V * .5f + .5f) * 255), 0, 255)); };
	TArrayView64<FColor> Out = Image.AsBGRA8();
	for (int64 I = 0; I < Out.Num(); I++) Out[I] = FColor(Q(Normal[I][0]), Q(Normal[I][1]), Q(Normal[I][2]), 255);
	return Image;
}

FImage Masks(const agr::Result& R)
{
	FImage Image(R.Height.W, R.Height.H, ERawImageFormat::BGRA8, EGammaSpace::Linear);
	const auto Q = [](float V) { return uint8(FMath::Clamp(FMath::RoundToInt(V * 255), 0, 255)); };
	TArrayView64<FColor> Out = Image.AsBGRA8();
	for (int64 I = 0; I < Out.Num(); I++) Out[I] = FColor(Q(R.Occlusion.V[I]), Q(R.Roughness.V[I]), Q(R.Metal.V[I]), Q(R.Cavity.V[I]));
	return Image;
}

void Range(const agr::Field& F, float& Lo, float& Hi)
{
	Lo = TNumericLimits<float>::Max();
	Hi = -Lo;
	for (float V : F.V) { Lo = FMath::Min(Lo, V); Hi = FMath::Max(Hi, V); }
}

FImage Heights(const agr::Field& F, float Lo, float Hi)
{
	FImage Image(F.W, F.H, ERawImageFormat::G16, EGammaSpace::Linear);
	TArrayView64<uint16> Out = Image.AsG16();
	const float Scale = 65535 / FMath::Max(Hi - Lo, 1e-6f);
	for (int64 I = 0; I < Out.Num(); I++) Out[I] = uint16(FMath::Clamp(FMath::RoundToInt((F.V[I] - Lo) * Scale), 0, 65535));
	return Image;
}

// Source, height, normal, regions, elements, confidence.
void Preview(const FString& File, const FSlot& S)
{
	const agr::Result& R = S.Result;
	const int32 W = R.Height.W, H = R.Height.H;
	FImage Sheet(W * 6, H, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	TArrayView64<FColor> Out = Sheet.AsBGRA8();
	const FColor Regions[] = {FColor(150, 150, 150), FColor(40, 80, 200), FColor(220, 40, 40), FColor(240, 200, 40), FColor(190, 90, 20)};
	const auto Q = [](float V) { return uint8(FMath::Clamp(FMath::RoundToInt(V * 255), 0, 255)); };
	const float Span = FMath::Max(R.MaxMm - R.MinMm, 1e-4f);
	for (int32 Y = 0; Y < H; Y++)
		for (int32 X = 0; X < W; X++)
		{
			const size_t I = size_t(Y) * W + X;
			const auto& C = S.Picture.V[size_t(Y * S.Picture.H / H) * S.Picture.W + X * S.Picture.W / W];
			const auto& N = R.Normal[I];
			const uint8 Z = Q((R.Height.V[I] - R.MinMm) / Span), K = Q(R.ConfidenceMap.V[I]);
			const uint32 E = uint32(R.Element.empty() ? 0 : R.Element[I]) * 2654435761u;
			const FColor Tiles[] = {FColor(Q(C[0]), Q(C[1]), Q(C[2])), FColor(Z, Z, Z), FColor(Q(N[0] * .5f + .5f), Q(N[1] * .5f + .5f), Q(N[2] * .5f + .5f)),
				Regions[FMath::Min<int32>(R.Region.empty() ? 0 : R.Region[I], 4)], FColor(E >> 24, E >> 16, E >> 8), FColor(255 - K, K, 0)};
			for (int32 T = 0; T < 6; T++) Out[int64(Y) * W * 6 + T * W + X] = Tiles[T];
		}
	FImageUtils::SaveImageByExtension(*File, Sheet);
}

void Write(UStaticMesh* Mesh, const FDynamicMesh3& Geometry, const TArray<FStaticMaterial>& Materials, bool bNanite)
{
	Mesh->SetNumSourceModels(1);
	FMeshBuildSettings& Build = Mesh->GetSourceModel(0).BuildSettings;
	Build.bRecomputeNormals = false;
	Build.bRecomputeTangents = true;
	Build.bUseMikkTSpace = true;
	Build.bGenerateLightmapUVs = false;
	Build.bUseFullPrecisionUVs = true;
	Build.BuildScale3D = FVector::OneVector;
	FMeshDescription* Description = Mesh->CreateMeshDescription(0);
	FStaticMeshAttributes(*Description).Register();
	FConversionToMeshDescriptionOptions Options;
	FDynamicMeshToMeshDescription(Options).Convert(&Geometry, *Description, false);
	// Groups follow material ids, and their names are how sections find their slot.
	TPolygonGroupAttributesRef<FName> Names = FStaticMeshAttributes(*Description).GetPolygonGroupMaterialSlotNames();
	for (FPolygonGroupID G : Description->PolygonGroups().GetElementIDs())
		if (Materials.IsValidIndex(G.GetValue())) Names[G] = Materials[G.GetValue()].ImportedMaterialSlotName;
	UStaticMesh::FCommitMeshDescriptionParams Commit;
	Commit.bUseHashAsGuid = true; // the same picture must give the same source, or nothing is ever reused
	Mesh->CommitMeshDescription(0, Commit);
	Mesh->SetStaticMaterials(Materials);
	FMeshNaniteSettings Nanite = Mesh->GetNaniteSettings();
	Nanite.bEnabled = bNanite;
	Mesh->SetNaniteSettings(Nanite);
}

FString Collide(UStaticMesh* Source, UStaticMesh* Mesh, const FDynamicMesh3& Geometry, const FAGROptions& Options, const FString& Folder)
{
	Mesh->CreateBodySetup();
	if (UBodySetup* Old = Source->GetBodySetup()) Mesh->GetBodySetup()->CopyBodyPropertiesFrom(Old);
	UStaticMesh* Triangles = Source->ComplexCollisionMesh ? Source->ComplexCollisionMesh.Get() : Source;
	if (Options.Collision != EAGRCollision::Original)
	{
		FDynamicMesh3 Small = AGRMesh::Simplify(Geometry, Options.CollisionErrorMm * .1);
		UStaticMesh* Asset = AGRMaterials::New<UStaticMesh>(Folder / TEXT("SM_Collision"));
		TArray<FStaticMaterial> Slots;
		for (const FStaticMaterial& M : Mesh->GetStaticMaterials()) Slots.Add(FStaticMaterial(nullptr, M.MaterialSlotName, M.ImportedMaterialSlotName));
		Write(Asset, Small, Slots, false);
		Asset->PostEditChange();
		if (!AGRMaterials::Save(Asset)) return TEXT("cannot save the collision mesh");
		Triangles = Asset;
		if (Options.Collision == EAGRCollision::ConvexHulls)
		{
			TStrongObjectPtr<UDynamicMesh> Shape(NewObject<UDynamicMesh>());
			Shape->SetMesh(MoveTemp(Small));
			FGeometryScriptCollisionFromMeshOptions Hulls;
			Hulls.bEmitTransaction = false;
			Hulls.Method = EGeometryScriptCollisionGenerationMethod::ConvexHulls;
			Hulls.MaxConvexHullsPerMesh = Options.MaxHulls;
			UGeometryScriptLibrary_CollisionFunctions::SetStaticMeshCollisionFromMesh(Shape.Get(), Mesh, Hulls);
			if (Mesh->GetBodySetup()->AggGeom.ConvexElems.IsEmpty() && Mesh->GetBodySetup()->AggGeom.GetElementCount() == 0) return TEXT("no convex hulls came out");
		}
	}
	Mesh->ComplexCollisionMesh = Triangles;
	Mesh->SetCustomizedCollision(true);
	return FString();
}
} // namespace

FAGRBuildResult Build(UStaticMesh* Source, const FAGROptions& Options, const FString& OutputRoot, const FString& PreviewDir, bool bRebuild)
{
	FAGRBuildResult Out;
	const double Start = FPlatformTime::Seconds();
	const auto Fail = [&](const FString& Why) { Out.Error = Why; Out.Seconds = FPlatformTime::Seconds() - Start; return Out; };
	const agr::Priors* Data = Priors(Out.Error);
	if (!Data) return Out;
	if (!Source) return Fail(TEXT("no source mesh"));
	if (!FPackageName::IsValidLongPackageName(OutputRoot)) return Fail(TEXT("bad output root ") + OutputRoot);

	FDynamicMesh3 Geometry;
	TArray<int32> SlotToMaterial;
	FString Error;
	if (!AGRMesh::Load(*Source, Geometry, SlotToMaterial, Error)) return Fail(Error);
	const int32 SourceTriangles = Geometry.TriangleCount();
	const TArray<AGRMesh::FScale> Scales = AGRMesh::Measure(Geometry, SlotToMaterial.Num());
	TArray<FSlot> Slots;
	Slots.SetNum(SlotToMaterial.Num());
	TArray<FString> Notes;
	for (int32 I = 0; I < Slots.Num(); I++)
	{
		FSlot& S = Slots[I];
		const auto& Materials = Source->GetStaticMaterials();
		if (Materials.IsValidIndex(SlotToMaterial[I]))
		{
			S.Material = Materials[SlotToMaterial[I]].MaterialInterface;
			S.Name = Materials[SlotToMaterial[I]].MaterialSlotName;
		}
		if (S.Name.IsNone()) S.Name = *FString::Printf(TEXT("Slot%d"), I);
		S.Scale = Scales[I];
		FindTextures(S);
	}
	const FString Id = Identity(*Source, Slots, Options);
	const FString Folder = OutputRoot / Source->GetName() + TEXT("_") + Id.Left(8);
	const FString Package = Folder / TEXT("DA_") + Source->GetName();
	if (!bRebuild && FPackageName::DoesPackageExist(Package))
		if (auto* Old = LoadObject<UAGRReconstruction>(nullptr, *(Package + TEXT(".DA_") + Source->GetName())); Old && Old->Identity == Id && Old->Mesh)
		{
			Out.Asset = Old;
			Out.bReused = true;
			Out.Seconds = FPlatformTime::Seconds() - Start;
			return Out;
		}

	// Surfaces. Textures are read here, the rest needs no engine objects.
	for (FSlot& S : Slots)
	{
		if (!S.Color) continue;
		if (!Read(S.Color, S.Picture, true)) { S.Note = TEXT("cannot read the texture source"); continue; }
		agr::Settings& T = S.Settings;
		T.Name = TCHAR_TO_UTF8(*S.Color->GetName());
		const FString* Class = Options.Materials.Find(S.Name.ToString());
		if (!Class) Class = Options.Materials.Find(TEXT("*"));
		if (Class)
		{
			T.Material = TCHAR_TO_UTF8(**Class);
			if (!agr::FindProfile(T.Material)) return Fail(TEXT("unknown material class ") + *Class);
		}
		// A square texel keeps its aspect when only one size is given.
		T.TileMmU = Options.TileMm > 0 ? Options.TileMm : S.Scale.TileMm.X;
		T.TileMmV = Options.TileMm > 0 ? Options.TileMm * S.Picture.H / S.Picture.W : S.Scale.TileMm.Y;
		T.bTile = Options.Tiling == EAGRTiling::Repeats || (Options.Tiling == EAGRTiling::Auto && (S.Scale.Reach.GetMax() > 1.02f || Wraps(S.Picture)));
		T.TargetTexelMm = Options.TargetTexelMm;
		T.Macro = Options.Macro;
		T.Meso = Options.Meso;
		T.DepthScale = Options.Depth();
		T.Micro = Options.Micro / FMath::Max(T.DepthScale, 1.f); // grain keeps its real size, exaggerated it looks like leather
		T.MaxDepthMm = Options.MaxDepthMm;
		T.PlaneQuantile = Options.PlaneQuantile;
		T.SplitMm = 4 * Options.MinEdgeMm;
		if (S.Normal && Read(S.Normal, S.NormalPicture, false)) T.NormalMap = &S.NormalPicture;
		S.bUsable = true;
	}
	int32 Size = Options.MaxTextureSize;
	int64 Bytes = 0;
	for (;; Size /= 2)
	{
		ParallelFor(Slots.Num(), [&](int32 I)
		{
			FSlot& S = Slots[I];
			if (!S.bUsable) return;
			S.Settings.MaxSize = Size;
			S.Result = agr::Result();
			if (!agr::Reconstruct(S.Picture, S.Settings, *Data, S.Result)) { S.bUsable = false; S.Note = UTF8_TO_TCHAR(S.Result.Reason.c_str()); }
		});
		Bytes = 0;
		for (const FSlot& S : Slots) if (S.bUsable) Bytes += int64(S.Result.Height.Num()) * 4 * 4 / 3; // normal 1, masks 1, height 2, mips
		if (Bytes <= Options.MaxTextureMB * 1048576 || Size <= 64) break;
	}
	if (Size < Options.MaxTextureSize) Notes.Add(FString::Printf(TEXT("textures limited to %d by the memory budget"), Size));
	if (!Slots.ContainsByPredicate([](const FSlot& S) { return S.bUsable; })) return Fail(TEXT("no usable surface: ") + FString::JoinBy(Slots, TEXT("; "), [](const FSlot& S) { return S.Name.ToString() + TEXT(" ") + S.Note; }));
	Out.SurfaceSeconds = FPlatformTime::Seconds() - Start;

	// Geometry, only where the evidence carries it.
	EAGRMode Mode = Options.Mode;
	bool bAny = false;
	for (FSlot& S : Slots)
	{
		const agr::Result& R = S.Result;
		if (!S.bUsable) continue;
		if (R.Confidence.Total < Options.MinConfidence) S.Note += FString::Printf(TEXT("%sconfidence %.2f below %.2f, shading only"), S.Note.IsEmpty() ? TEXT("") : TEXT("; "), R.Confidence.Total, Options.MinConfidence);
		else if (R.MaxMm - R.MinMm < Options.MinDisplacementMm) S.Note += FString::Printf(TEXT("%srelief of %.1f mm, shading only"), S.Note.IsEmpty() ? TEXT("") : TEXT("; "), R.MaxMm - R.MinMm);
		else S.bDisplace = bAny = true;
	}
	if (!bAny && Mode != EAGRMode::Shading) { Mode = EAGRMode::Shading; Notes.Add(TEXT("no surface qualifies for geometry")); }
	const auto Job = [&](bool bMove)
	{
		AGRMesh::FJob J;
		J.TargetErrorCm = Options.TargetErrorMm * .1;
		J.MinEdgeCm = Options.MinEdgeMm * .1;
		J.SeamFalloffCm = Options.SeamFalloffMm * .1;
		J.MaxTriangles = Options.MaxTriangles;
		J.bMove = bMove;
		J.bLockOpenEdges = Options.bLockOpenEdges;
		J.bOcclusion = Options.bMeshOcclusion;
		for (const FSlot& S : Slots)
		{
			AGRMesh::FRelief& R = J.Slots.AddDefaulted_GetRef();
			if (!S.bDisplace || Mode == EAGRMode::Shading) continue;
			R.Maps = &S.Result;
			R.Height = bMove ? &S.Result.Base : &S.Result.Height;
			R.bRepeats = S.Settings.bTile;
			R.bLateral = bMove && !S.Result.LateralU.Empty();
		}
		return J;
	};
	FDynamicMesh3 Work(Geometry);
	AGRMesh::FOutcome Shape;
	const bool bAuto = Mode == EAGRMode::Auto;
	if (bAuto || Mode == EAGRMode::Tessellation || Mode == EAGRMode::Shading)
	{
		Shape = AGRMesh::Rebuild(Work, Job(false));
		if (bAuto)
		{
			Mode = Shape.FrozenShare > .35 ? EAGRMode::OfflineMesh : EAGRMode::Tessellation;
			Notes.Add(FString::Printf(TEXT("%.0f%% of the area lies next to edges where Nanite displacement would tear, chose %s"), Shape.FrozenShare * 100, Mode == EAGRMode::Tessellation ? TEXT("Nanite tessellation") : TEXT("an offline mesh")));
		}
	}
	const bool bMove = Mode == EAGRMode::OfflineMesh || Mode == EAGRMode::Hybrid;
	if (bMove)
	{
		Work = Geometry;
		Shape = AGRMesh::Rebuild(Work, Job(true));
	}
	if (Shape.bBudgetHit) Notes.Add(FString::Printf(TEXT("triangle budget of %d reached, largest error left %.1f mm"), Options.MaxTriangles, Shape.MaxErrorCm * 10));
	if (Shape.OpenEdgesBefore > 0) Notes.Add(FString::Printf(TEXT("source has %d open edges"), Shape.OpenEdgesBefore));
	Out.MeshSeconds = FPlatformTime::Seconds() - Start - Out.SurfaceSeconds;

	// Assets. The data asset goes last, so a broken run is never reused.
	auto* Asset = AGRMaterials::New<UAGRReconstruction>(Package);
	TStrongObjectPtr<UAGRReconstruction> Keep(Asset);
	Asset->Surfaces.Reset();
	Asset->LargestDisplacementCm = 0;
	TArray<FStaticMaterial> Materials;
	for (int32 I = 0; I < Slots.Num(); I++)
	{
		FSlot& S = Slots[I];
		const agr::Result& R = S.Result;
		FAGRSurface& F = Asset->Surfaces.AddDefaulted_GetRef();
		F.Slot = S.Name.ToString();
		F.Source = GetPathNameSafe(S.Color);
		F.Note = S.Note;
		F.Shading = S.Material;
		if (S.bUsable)
		{
			F.Class = UTF8_TO_TCHAR(R.Material.c_str());
			F.Confidence = R.Confidence.Total;
			F.ClassConfidence = R.Confidence.Class;
			F.StructureConfidence = R.Confidence.Structure;
			F.ReferenceConfidence = R.Confidence.Reference;
			F.ScaleConfidence = R.Confidence.Scale;
			F.TileMm = FVector2f(S.Settings.TileMmU, S.Settings.TileMmV);
			F.MinMm = R.MinMm;
			F.MaxMm = R.MaxMm;
			F.LayerRmsMm = FVector3f(R.Measured.MacroRms, R.Measured.MesoRms, R.Measured.MicroRms);
			F.Elements = R.Elements;
			F.Fixtures = R.Fixtures;
			F.NormalErrorDeg = R.Measured.NormalErrorDeg;
			F.SeamRatio = R.Measured.SeamRatio;
			for (const auto& [Name, Weight] : R.References) F.References.Add(FString::Printf(TEXT("%s %.2f"), UTF8_TO_TCHAR(Name.c_str()), Weight));
			const FString Stem = FString::Printf(TEXT("%d_%s"), I, *S.Color->GetName());
			const bool bMoved = bMove && S.bDisplace;
			UTexture2D* Normal = AGRMaterials::MakeTexture(Folder / TEXT("T_N_") + Stem, Pack(bMoved ? R.ResidualNormal : R.Normal, R.Height.W, R.Height.H), true, false, S.Settings.bTile);
			UTexture2D* Mask = AGRMaterials::MakeTexture(Folder / TEXT("T_ORMC_") + Stem, Masks(R), false, false, S.Settings.bTile);
			UTexture2D* Plate = AGRMaterials::PlateTexture(OutputRoot, F.Class, *Data, Error);
			UTexture* Color = S.Color;
			if (S.Color->VirtualTextureStreaming)
			{
				auto* Copy = DuplicateObject<UTexture2D>(S.Color, CreatePackage(*(Folder / TEXT("T_C_") + Stem)), *(TEXT("T_C_") + Stem));
				Copy->SetFlags(RF_Public | RF_Standalone);
				Copy->VirtualTextureStreaming = false;
				Copy->PostEditChange();
				if (!AGRMaterials::Save(Copy)) return Fail(TEXT("cannot save the colour copy"));
				Color = Copy;
			}
			if (!Normal || !Mask || !Plate) return Fail(Error.IsEmpty() ? FString(TEXT("cannot save textures")) : Error);
			const auto Instance = [&](const TCHAR* Prefix, float Bucket) -> UMaterialInstanceConstant*
			{
				UMaterialInterface* P = AGRMaterials::Parent(OutputRoot, Bucket, S.Material->IsTwoSided(), Error);
				if (!P) return nullptr;
				auto* M = AGRMaterials::New<UMaterialInstanceConstant>(Folder / Prefix + Stem);
				using Edit = UMaterialEditingLibrary;
				Edit::SetMaterialInstanceParent(M, P);
				Edit::SetMaterialInstanceTextureParameterValue(M, TEXT("BaseColor"), Color);
				Edit::SetMaterialInstanceTextureParameterValue(M, TEXT("Normal"), Normal);
				Edit::SetMaterialInstanceTextureParameterValue(M, TEXT("ORMC"), Mask);
				Edit::SetMaterialInstanceTextureParameterValue(M, TEXT("Plate"), Plate);
				Edit::SetMaterialInstanceVectorParameterValue(M, TEXT("PlateTiling"), FLinearColor(R.TexelMmU * R.Height.W / AGRMaterials::PlateMm, R.TexelMmV * R.Height.H / AGRMaterials::PlateMm, 0, 0));
				Edit::SetMaterialInstanceScalarParameterValue(M, TEXT("MicroStrength"), .4f * Options.Micro);
				return M;
			};
			auto* Flat = Instance(TEXT("MI_Shading_"), 0);
			if (!Flat) return Fail(Error);
			UMaterialEditingLibrary::UpdateMaterialInstance(Flat);
			if (!AGRMaterials::Save(Flat)) return Fail(TEXT("cannot save a material"));
			F.Shading = Flat;
			Asset->TextureBytes += Normal->CalcTextureMemorySizeEnum(TMC_AllMips) + Mask->CalcTextureMemorySizeEnum(TMC_AllMips);
			if (S.bDisplace && (Mode == EAGRMode::Tessellation || Mode == EAGRMode::Hybrid))
			{
				const agr::Field& Layer = bMove ? R.Residual : R.Height;
				float Lo, Hi;
				Range(Layer, Lo, Hi);
				F.BucketCm = AGRMaterials::BucketFor(Lo * .1f, Hi * .1f);
				if (F.BucketCm <= 0) return Fail(TEXT("relief deeper than the largest displacement"));
				UTexture2D* Height = AGRMaterials::MakeTexture(Folder / TEXT("T_H_") + Stem, Heights(Layer, Lo, Hi), false, true, S.Settings.bTile);
				auto* Deep = Height ? Instance(TEXT("MI_Displaced_"), F.BucketCm) : nullptr;
				if (!Deep) return Fail(Error.IsEmpty() ? FString(TEXT("cannot save the height")) : Error);
				UMaterialEditingLibrary::SetMaterialInstanceTextureParameterValue(Deep, TEXT("Height"), Height);
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(Deep, TEXT("HeightMinCm"), Lo * .1f);
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(Deep, TEXT("HeightRangeCm"), (Hi - Lo) * .1f);
				UMaterialEditingLibrary::UpdateMaterialInstance(Deep);
				if (!AGRMaterials::Save(Deep)) return Fail(TEXT("cannot save a material"));
				F.Displaced = Deep;
				Asset->TextureBytes += Height->CalcTextureMemorySizeEnum(TMC_AllMips);
				Asset->LargestDisplacementCm = FMath::Max(Asset->LargestDisplacementCm, .1f * FMath::Max(FMath::Abs(Lo), FMath::Abs(Hi)));
			}
			if (!PreviewDir.IsEmpty()) Preview(PreviewDir / Source->GetName() + TEXT("_") + Stem + TEXT(".png"), S);
		}
		Materials.Add(FStaticMaterial(F.Displaced ? F.Displaced.Get() : F.Shading.Get(), S.Name, S.Name));
	}
	auto* Mesh = AGRMaterials::New<UStaticMesh>(Folder / TEXT("SM_") + Source->GetName());
	Work.CompactInPlace();
	Write(Mesh, Work, Materials, true);
	Mesh->SetLightMapCoordinateIndex(Source->GetLightMapCoordinateIndex());
	Mesh->SetLightMapResolution(Source->GetLightMapResolution());
	Error = Collide(Source, Mesh, Work, Options, Folder);
	if (!Error.IsEmpty()) return Fail(Error);
	Mesh->PostEditChange();
	if (!Mesh->HasValidNaniteData()) return Fail(TEXT("the engine built no Nanite data"));
	Asset->Identity = Id;
	Asset->AlgorithmVersion = agr::Version;
	Asset->Source = Source;
	Asset->Mesh = Mesh;
	Asset->Mode = Mode;
	Asset->Options = Options;
	Asset->SourceTriangles = SourceTriangles;
	Asset->Triangles = Shape.Triangles;
	Asset->bTriangleBudgetHit = Shape.bBudgetHit;
	Asset->MaxErrorMm = float(Shape.MaxErrorCm * 10);
	Asset->Notes = Notes;
	auto* Link = NewObject<UAGRMeshData>(Mesh);
	Link->Reconstruction = Asset;
	Mesh->AddAssetUserData(Link);
	if (!AGRMaterials::Save(Mesh) || !AGRMaterials::Save(Asset)) return Fail(TEXT("cannot save the result"));
	Out.Asset = Asset;
	Out.Seconds = FPlatformTime::Seconds() - Start;
	Out.AssetSeconds = Out.Seconds - Out.SurfaceSeconds - Out.MeshSeconds;
	return Out;
}

UTexture2D* ImportPicture(const FString& OutputRoot, const FString& File, FString& Error)
{
	FImage Image;
	if (!FImageUtils::LoadImage(*File, Image)) { Error = TEXT("cannot read ") + File; return nullptr; }
	Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	const FString Name = FPaths::MakeValidFileName(FPaths::GetBaseFilename(File), TEXT('_')).Replace(TEXT(" "), TEXT("_")).Replace(TEXT("."), TEXT("_"));
	auto* T = AGRMaterials::New<UTexture2D>(OutputRoot / TEXT("Sources/T_") + Name);
	T->PreEditChange(nullptr);
	T->Source.Init(Image);
	T->SRGB = true;
	T->CompressionSettings = TC_Default;
	T->PostEditChange();
	if (!AGRMaterials::Save(T)) { Error = TEXT("cannot save ") + Name; return nullptr; }
	return T;
}

UStaticMesh* MakePanel(const FString& OutputRoot, UTexture2D* Texture, float TileMm, FString& Error)
{
	FString Name = Texture->GetName();
	Name.RemoveFromStart(TEXT("T_"));
	const double Tile = FMath::Max(TileMm, 10.f) * .1, TileV = Tile * Texture->Source.GetSizeY() / Texture->Source.GetSizeX();
	const FVector3d Half(FMath::Clamp(Tile * .12, 5., 40.), FMath::Clamp(Tile, 25., 300.), FMath::Clamp(Tile * .75, 20., 200.));
	FDynamicMesh3 Mesh;
	for (int32 I = 0; I < 8; I++) Mesh.AppendVertex(FVector3d(I & 1 ? Half.X : -Half.X, I & 2 ? Half.Y : -Half.Y, I & 4 ? Half.Z : -Half.Z));
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnableMaterialID();
	auto* UVs = Mesh.Attributes()->PrimaryUV();
	auto* Normals = Mesh.Attributes()->PrimaryNormals();
	for (int32 Axis = 0; Axis < 3; Axis++)
		for (int32 Side = 0; Side < 2; Side++)
		{
			FVector3d N = FVector3d::Zero();
			N[Axis] = Side ? 1 : -1;
			const int32 A = 1 << Axis, B = 1 << ((Axis + 1) % 3), C = 1 << ((Axis + 2) % 3), O = Side ? A : 0;
			int32 Quad[4] = {O, O | B, O | B | C, O | C};
			int32 E[4], M[4];
			for (int32 K = 0; K < 4; K++)
			{
				const FVector3d P = Mesh.GetVertex(Quad[K]);
				const FVector2d Q = Axis == 0 ? FVector2d(N.X * P.Y, -P.Z) : Axis == 1 ? FVector2d(-N.Y * P.X, -P.Z) : FVector2d(P.Y, P.X);
				E[K] = UVs->AppendElement(FVector2f(float(Q.X / Tile), float(Q.Y / TileV)));
				M[K] = Normals->AppendElement(FVector3f(N));
			}
			for (int32 K = 1; K < 3; K++)
			{
				// Unreal faces are clockwise from outside.
				const int32 X = 0, Y = Side ? K + 1 : K, Z = Side ? K : K + 1;
				const int32 T = Mesh.AppendTriangle(Quad[X], Quad[Y], Quad[Z]);
				UVs->SetTriangle(T, FIndex3i(E[X], E[Y], E[Z]));
				Normals->SetTriangle(T, FIndex3i(M[X], M[Y], M[Z]));
				Mesh.Attributes()->GetMaterialID()->SetValue(T, 0);
			}
		}
	UMaterialInterface* Look = AGRMaterials::Plain(OutputRoot, OutputRoot / TEXT("Sources/MI_") + Name, Texture);
	if (!Look) { Error = TEXT("cannot make the source material"); return nullptr; }
	auto* Asset = AGRMaterials::New<UStaticMesh>(OutputRoot / TEXT("Sources/") + Name);
	Write(Asset, Mesh, {FStaticMaterial(Look, TEXT("Surface"), TEXT("Surface"))}, false);
	Asset->CreateBodySetup();
	FKBoxElem Box(Half.X * 2, Half.Y * 2, Half.Z * 2);
	Asset->GetBodySetup()->AggGeom.BoxElems = {Box};
	Asset->PostEditChange();
	if (!AGRMaterials::Save(Asset)) { Error = TEXT("cannot save the panel"); return nullptr; }
	return Asset;
}
} // namespace AGRBuilder
