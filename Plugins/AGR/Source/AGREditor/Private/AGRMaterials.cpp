#include "AGRMaterials.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "MaterialEditingLibrary.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "RenderUtils.h"
#include "ShaderCompiler.h"
#include "AGRAssets.h"
#include "UObject/SavePackage.h"

namespace AGRMaterials
{
using Edit = UMaterialEditingLibrary;

float BucketFor(float MinCm, float MaxCm)
{
	const float Need = 2 * FMath::Max(FMath::Abs(MinCm), FMath::Abs(MaxCm));
	for (float B : Buckets)
		if (Need <= B) return B;
	return 0;
}

template <class T> T* New(const FString& Package)
{
	UPackage* P = CreatePackage(*Package);
	P->FullyLoad();
	return NewObject<T>(P, *FPackageName::GetLongPackageAssetName(Package), RF_Public | RF_Standalone);
}
template UStaticMesh* New<UStaticMesh>(const FString&);
template UMaterialInstanceConstant* New<UMaterialInstanceConstant>(const FString&);
template UAGRReconstruction* New<UAGRReconstruction>(const FString&);

bool Save(UObject* Asset)
{
	UPackage* Package = Asset->GetOutermost();
	FAssetRegistryModule::AssetCreated(Asset);
	Package->MarkPackageDirty();
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	return UPackage::SavePackage(Package, Asset, *FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension()), Args);
}

UTexture2D* MakeTexture(const FString& Package, const FImage& Image, bool bNormal, bool bHeight, bool bWrap)
{
	UTexture2D* T = New<UTexture2D>(Package);
	T->PreEditChange(nullptr);
	T->Source.Init(Image);
	T->SRGB = false;
	// A grey 16 bit source with this setting stays 16 bit. The displacement setting reads alpha.
	T->CompressionSettings = bHeight ? TC_Grayscale : bNormal ? TC_Normalmap : TC_Masks;
	T->LODGroup = bNormal ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
	T->AddressX = T->AddressY = bWrap ? TA_Wrap : TA_Clamp;
	T->MipGenSettings = TMGS_SimpleAverage; // keeps mean height and mean slope
	T->PostEditChange();
	return Save(T) ? T : nullptr;
}

FString SharedName() { return FString::Printf(TEXT("Shared_v%d_%s"), agr::Version, Substrate::IsSubstrateEnabled() ? TEXT("Substrate") : TEXT("Classic")); }

namespace
{
template <class T> T* Existing(const FString& Package)
{
	const FString Path = Package + TEXT(".") + FPackageName::GetLongPackageAssetName(Package);
	if (T* Found = FindObject<T>(nullptr, *Path)) return Found;
	return FPackageName::DoesPackageExist(Package) ? LoadObject<T>(nullptr, *Path) : nullptr;
}

struct FGraph
{
	UMaterial* M;
	int32 Count = 0;
	template <class T> T* Add()
	{
		const int32 I = Count++;
		return CastChecked<T>(Edit::CreateMaterialExpression(M, T::StaticClass(), -1800 + (I / 8) * 380, (I % 8) * 240));
	}
	UMaterialExpression* Scalar(const TCHAR* Name, float Value)
	{
		auto* P = Add<UMaterialExpressionScalarParameter>();
		P->ParameterName = Name;
		P->DefaultValue = Value;
		return P;
	}
	UMaterialExpression* Texture(const TCHAR* Name, UTexture* Map, EMaterialSamplerType Type, UMaterialExpression* UV = nullptr)
	{
		auto* P = Add<UMaterialExpressionTextureSampleParameter2D>();
		P->ParameterName = Name;
		P->Texture = Map;
		P->SamplerType = Type;
		if (UV) P->Coordinates.Connect(0, UV);
		return P;
	}
	struct FPin { const TCHAR* Name; UMaterialExpression* Node; int32 Port = 0; };
	UMaterialExpression* Code(ECustomMaterialOutputType Type, const TCHAR* Body, std::initializer_list<FPin> Pins)
	{
		auto* C = Add<UMaterialExpressionCustom>();
		C->Inputs.Reset();
		C->IncludeFilePaths.Add(TEXT("/Plugin/AGR/Private/AGRSurface.ush"));
		C->Code = Body;
		C->OutputType = Type;
		for (const FPin& Pin : Pins)
		{
			auto& I = C->Inputs.AddDefaulted_GetRef();
			I.InputName = Pin.Name;
			I.Input.Connect(Pin.Port, Pin.Node);
		}
		C->RebuildOutputs();
		return C;
	}
};

UTexture2D* Constant(const FString& Package, FColor Color, bool bNormal, bool bHeight)
{
	if (UTexture2D* T = Existing<UTexture2D>(Package)) return T;
	FImage Image(4, 4, bHeight ? ERawImageFormat::G16 : ERawImageFormat::BGRA8, EGammaSpace::Linear);
	if (bHeight) for (uint16& V : Image.AsG16()) V = 32768;
	else for (FColor& V : Image.AsBGRA8()) V = Color;
	return MakeTexture(Package, Image, bNormal, bHeight, true);
}

UMaterial* Master(const FString& Folder, FString& Error)
{
	const FString Package = Folder / TEXT("M_AGR");
	if (UMaterial* M = Existing<UMaterial>(Package)) return M;
	UTexture2D* Flat = Constant(Folder / TEXT("T_Normal"), FColor(128, 128, 255), true, false);
	UTexture2D* Masks = Constant(Folder / TEXT("T_ORMC"), FColor(255, 180, 0, 255), false, false);
	UTexture2D* Plate = Constant(Folder / TEXT("T_Plate"), FColor(128, 128, 128, 128), false, false);
	UTexture2D* Height = Constant(Folder / TEXT("T_Height"), FColor(), false, true);
	UTexture* Color = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
	if (!Flat || !Masks || !Plate || !Height || !Color) { Error = TEXT("cannot make the shared textures"); return nullptr; }

	UMaterial* M = New<UMaterial>(Package);
	M->PreEditChange(nullptr);
	FGraph G{M};
	auto* Root = M->GetEditorOnlyData();
	auto* Base = G.Texture(TEXT("BaseColor"), Color, SAMPLERTYPE_Color);
	auto* N = G.Texture(TEXT("Normal"), Flat, SAMPLERTYPE_Normal);
	auto* O = G.Texture(TEXT("ORMC"), Masks, SAMPLERTYPE_Masks);
	auto* H = G.Texture(TEXT("Height"), Height, SAMPLERTYPE_LinearGrayscale);
	auto* Tiling = G.Add<UMaterialExpressionVectorParameter>();
	Tiling->ParameterName = TEXT("PlateTiling");
	Tiling->DefaultValue = FLinearColor(8, 8, 0, 0);
	auto* PlateUV = G.Code(CMOT_Float2, TEXT("return UV*Tiling.xy;"), {{TEXT("UV"), G.Add<UMaterialExpressionTextureCoordinate>()}, {TEXT("Tiling"), Tiling}});
	auto* P = G.Texture(TEXT("Plate"), Plate, SAMPLERTYPE_Masks, PlateUV);
	auto* Vertex = G.Add<UMaterialExpressionVertexColor>();
	auto* Depth = G.Add<UMaterialExpressionPixelDepth>();
	auto* Strength = G.Scalar(TEXT("MicroStrength"), 1);
	// Texture sample ports: 0 rgb, 1..4 r g b a, 5 rgba. Vertex colour: 0 rgb, 1..4 r g b a.
	auto* Surface = G.Code(CMOT_Float4, TEXT(
		"float2 S=Plate.xy*2-1;\n"
		"float3 Fine=float3(S,sqrt(saturate(1-dot(S,S))));\n"
		"float Shown;\n"
		"float3 Out=AGRNormal(N,Fine,Depth,Strength,Shown);\n"
		"return float4(Out,AGRRoughness(ORMC.g,Plate.b,Fine,Shown,Strength));"),
		{{TEXT("N"), N}, {TEXT("Plate"), P, 5}, {TEXT("ORMC"), O, 5}, {TEXT("Depth"), Depth}, {TEXT("Strength"), Strength}});
	auto* Normal = G.Code(CMOT_Float3, TEXT("return S.xyz;"), {{TEXT("S"), Surface}});
	auto* Rough = G.Code(CMOT_Float1, TEXT("return S.w;"), {{TEXT("S"), Surface}});
	Root->AmbientOcclusion.Connect(0, G.Code(CMOT_Float1, TEXT("return Map*Mesh;"), {{TEXT("Map"), O, 1}, {TEXT("Mesh"), Vertex, 1}}));
	if (Substrate::IsSubstrateEnabled())
	{
		auto* Slab = G.Add<UMaterialExpressionSubstrateSlabBSDF>();
		Slab->DiffuseAlbedo.Connect(0, G.Code(CMOT_Float3, TEXT("return C*(1-Metal);"), {{TEXT("C"), Base}, {TEXT("Metal"), O, 3}}));
		Slab->F0.Connect(0, G.Code(CMOT_Float3, TEXT("return lerp(.04.xxx*Cavity,C,Metal);"), {{TEXT("C"), Base}, {TEXT("Metal"), O, 3}, {TEXT("Cavity"), O, 4}}));
		Slab->Roughness.Connect(0, Rough);
		Slab->Normal.Connect(0, Normal);
		Root->FrontMaterial.Connect(0, Slab);
	}
	else
	{
		Root->BaseColor.Connect(0, Base);
		Root->Metallic.Connect(3, O);
		Root->Specular.Connect(0, G.Code(CMOT_Float1, TEXT("return .5*Cavity;"), {{TEXT("Cavity"), O, 4}}));
		Root->Roughness.Connect(0, Rough);
		Root->Normal.Connect(0, Normal);
	}
	Root->Displacement.Connect(0, G.Code(CMOT_Float1, TEXT("return AGRDisplacement(Height,Low,Range,Weight,Scale,Bucket);"),
		{{TEXT("Height"), H, 1}, {TEXT("Low"), G.Scalar(TEXT("HeightMinCm"), 0)}, {TEXT("Range"), G.Scalar(TEXT("HeightRangeCm"), 0)},
		 {TEXT("Weight"), Vertex, 4}, {TEXT("Scale"), G.Scalar(TEXT("DisplacementScale"), 1)}, {TEXT("Bucket"), G.Scalar(TEXT("BucketCm"), 4)}}));
	M->bEnableTessellation = true;
	M->DisplacementScaling.Magnitude = 4;
	M->DisplacementScaling.Center = .5f;
	M->bEnableDisplacementFade = true;
	M->DisplacementFadeRange.StartSizePixels = 4;
	M->DisplacementFadeRange.EndSizePixels = 1;
	M->bUsedWithNanite = true;
	M->bUsedWithInstancedStaticMeshes = true;
	M->PostEditChange();
	if (!Compiles(M, Error)) return nullptr;
	if (!Save(M)) { Error = TEXT("cannot save the master material"); return nullptr; }
	return M;
}
} // namespace

bool Compiles(UMaterialInterface* Material, FString& Error)
{
	if (!FApp::CanEverRender()) return true;
	Material->GetMaterial()->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
	FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	if (Resource) Resource->FinishCompilation(); // only ours, a first start may have hundreds of engine shaders queued
	if (!Resource) { Error = TEXT("no shaders for ") + Material->GetName(); return false; }
	if (Resource->GetCompileErrors().IsEmpty() && Resource->GetGameThreadShaderMap()) return true;
	Error = Material->GetName() + TEXT(": ") + FString::Join(Resource->GetCompileErrors(), TEXT("; "));
	return false;
}

UMaterialInterface* Parent(const FString& Root, float BucketCm, bool bTwoSided, FString& Error)
{
	const FString Folder = Root / SharedName();
	const FString Package = Folder / (BucketCm > 0 ? FString::Printf(TEXT("MI_AGR_%dcm"), FMath::RoundToInt(BucketCm)) : FString(TEXT("MI_AGR_Flat"))) + (bTwoSided ? TEXT("_TwoSided") : TEXT(""));
	if (auto* Found = Existing<UMaterialInstanceConstant>(Package)) return Found;
	UMaterial* M = Master(Folder, Error);
	if (!M) return nullptr;
	auto* I = New<UMaterialInstanceConstant>(Package);
	Edit::SetMaterialInstanceParent(I, M);
	auto& O = I->BasePropertyOverrides;
	if (BucketCm > 0)
	{
		O.bOverride_DisplacementScaling = true;
		O.DisplacementScaling.Magnitude = BucketCm;
		O.DisplacementScaling.Center = .5f;
		Edit::SetMaterialInstanceScalarParameterValue(I, TEXT("BucketCm"), BucketCm);
	}
	else
	{
		O.bOverride_bEnableTessellation = true;
		O.bEnableTessellation = false;
	}
	if (bTwoSided) O.bOverride_TwoSided = O.TwoSided = true;
	I->PostEditChange();
	Edit::UpdateMaterialInstance(I);
	if (FApp::CanEverRender())
	{
		FMaterialResource* Resource = I->GetMaterialResource(GMaxRHIShaderPlatform);
		if (Resource) Resource->FinishCompilation();
		if (Resource && !Resource->GetCompileErrors().IsEmpty()) { Error = FString::Join(Resource->GetCompileErrors(), TEXT("; ")); return nullptr; }
	}
	if (!Save(I)) { Error = TEXT("cannot save ") + Package; return nullptr; }
	return I;
}

UTexture2D* PlateTexture(const FString& Root, const FString& Class, const agr::Priors& Data, FString& Error)
{
	const FString Package = Root / FString::Printf(TEXT("Shared_v%d_Plates"), agr::Version) / TEXT("T_Plate_") + Class;
	if (UTexture2D* T = Existing<UTexture2D>(Package)) return T;
	const agr::Plate Plate = agr::MakePlate(TCHAR_TO_UTF8(*Class), Data, PlateSize, PlateMm);
	if (Plate.Size != PlateSize) { Error = TEXT("no plate for ") + Class; return nullptr; }
	FImage Image(PlateSize, PlateSize, ERawImageFormat::BGRA8, EGammaSpace::Linear);
	TArrayView64<FColor> Out = Image.AsBGRA8();
	const auto Pack = [](float V) { return uint8(FMath::Clamp(FMath::RoundToInt(V * 255), 0, 255)); };
	for (int64 I = 0; I < Out.Num(); I++)
		Out[I] = FColor(Pack(Plate.Normal[I][0] * .5f + .5f), Pack(Plate.Normal[I][1] * .5f + .5f), Pack(.5f + Plate.Roughness.V[I]), 255);
	UTexture2D* T = MakeTexture(Package, Image, false, false, true);
	if (!T) Error = TEXT("cannot save ") + Package;
	return T;
}

UMaterialInterface* Plain(const FString& Root, const FString& Package, UTexture* Color)
{
	const FString Shared = Root / TEXT("Sources/M_Source");
	UMaterial* M = Existing<UMaterial>(Shared);
	if (!M)
	{
		M = New<UMaterial>(Shared);
		M->PreEditChange(nullptr);
		FGraph G{M};
		M->GetEditorOnlyData()->BaseColor.Connect(0, G.Texture(TEXT("BaseColor"), LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture")), SAMPLERTYPE_Color));
		M->GetEditorOnlyData()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), .8f));
		M->bUsedWithNanite = true;
		M->PostEditChange();
		FString Ignored;
		if (!Compiles(M, Ignored) || !Save(M)) return nullptr;
	}
	auto* I = New<UMaterialInstanceConstant>(Package);
	Edit::SetMaterialInstanceParent(I, M);
	Edit::SetMaterialInstanceTextureParameterValue(I, TEXT("BaseColor"), Color);
	Edit::UpdateMaterialInstance(I);
	return Save(I) ? I : nullptr;
}
} // namespace AGRMaterials
