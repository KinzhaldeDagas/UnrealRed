#include "LegacyGraph.h"
#include "Engine/Texture2D.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialExpressionBentNormalCustomOutput.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDBufferTexture.h"
#include "Materials/MaterialExpressionEyeAdaptationInverse.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSampleParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"

namespace LegacyGraph
{
using Expr = UMaterialExpression;
using Custom = UMaterialExpressionCustom;
using Edit = UMaterialEditingLibrary;

static void Input(Custom *C, FName Name, Expr *Node, int Port = 0)
{
    auto &I = C->Inputs.AddDefaulted_GetRef();
    I.InputName = Name;
    I.Input.Connect(Port, Node);
}

static void Setup(Custom *C, ECustomMaterialOutputType Type, const TCHAR *Body)
{
    C->Inputs.Reset();
    C->IncludeFilePaths.Add(TEXT("/Plugin/LegacyPBR/Private/LegacySurface.ush"));
    C->Code = Body;
    C->OutputType = Type;
    C->RebuildOutputs();
}

void DetailFunction(UMaterialFunction *F)
{
    F->bExposeToLibrary = true;
    auto *C = CastChecked<Custom>(Edit::CreateMaterialExpressionInFunction(F, Custom::StaticClass(), -350, 0));
    Setup(C, CMOT_Float4, TEXT("return LegacyDetail(Plate,PlateSampler,Pos,Axis,Dist,Q);"));
    int32 Index = 0;
    auto Add = [&](FName Name, EFunctionInputType Type)
    {
        auto *I = CastChecked<UMaterialExpressionFunctionInput>(Edit::CreateMaterialExpressionInFunction(
            F, UMaterialExpressionFunctionInput::StaticClass(), -760, Index * 220));
        I->InputName = Name;
        I->InputType = Type;
        I->SortPriority = Index++;
        I->Id = FGuid::NewGuid();
        Input(C, Name, I);
    };
    Add(TEXT("Plate"), FunctionInput_Texture2D);
    Add(TEXT("Pos"), FunctionInput_Vector3);
    Add(TEXT("Axis"), FunctionInput_Vector3);
    Add(TEXT("Dist"), FunctionInput_Scalar);
    Add(TEXT("Q"), FunctionInput_Scalar);
    auto *O = CastChecked<UMaterialExpressionFunctionOutput>(
        Edit::CreateMaterialExpressionInFunction(F, UMaterialExpressionFunctionOutput::StaticClass(), 0, 0));
    O->Id = FGuid::NewGuid();
    O->OutputName = TEXT("Detail");
    O->A.Connect(0, C);
}

struct FGraph
{
    UMaterial *M;
    int Row[6] = {};
    template <class T> T *Add(int Col = 0)
    {
        return CastChecked<T>(Edit::CreateMaterialExpression(M, T::StaticClass(), -2600 + Col * 435, Row[Col]++ * 270));
    }
    Expr *Scalar(FName Name, float Value)
    {
        auto *P = Add<UMaterialExpressionScalarParameter>(1);
        P->ParameterName = Name;
        P->DefaultValue = Value;
        return P;
    }
    template <class T> T *Texture(FName Name, UTexture2D *Map, EMaterialSamplerType Type)
    {
        T *P = Add<T>(2);
        P->ParameterName = Name;
        P->Texture = Map;
        P->SamplerType = Type;
        return P;
    }
};

struct FPin
{
    const TCHAR *Name;
    Expr *Node;
    int Port = 0;
};

static Custom *Snippet(FGraph &G, ECustomMaterialOutputType Type, const TCHAR *Body, std::initializer_list<FPin> In)
{
    auto *C = G.Add<Custom>(3);
    Setup(C, Type, Body);
    for (const FPin &Pin : In)
        Input(C, Pin.Name, Pin.Node, Pin.Port);
    return C;
}

// The level's own lightmap. The Preview* parameters carry the names the game
// already sets for its own materials.
static Expr *Baked(FGraph &G, const FMaps &Maps, Expr *Albedo, int Port)
{
    auto *UV1 = G.Add<UMaterialExpressionTextureCoordinate>();
    UV1->CoordinateIndex = 1;
    auto *Map = G.Texture<UMaterialExpressionTextureSampleParameter2D>(TEXT("PreviewSourceLightmapTexture"),
                                                                       Maps[TEXT("StateMask")], SAMPLERTYPE_Masks);
    Map->Coordinates.Connect(0, UV1);
    return Snippet(G, CMOT_Float3, TEXT("return Albedo.rgb*lerp(float3(1,1,1),saturate(Baked.rgb*Scale),Amount);"),
                   {{TEXT("Albedo"), Albedo, Port},
                    {TEXT("Baked"), Map},
                    {TEXT("Scale"), G.Scalar(TEXT("PreviewSourceLightmapModulationScale"), 2)},
                    {TEXT("Amount"), G.Scalar(TEXT("PreviewSourceLightmapStrength"), 0)}});
}

// Light the game bakes or hands to its models, as emission.
static Expr *LevelLight(FGraph &G, Expr *Color, int ColorPort, Expr *Base, Expr *N, int NPort, Expr *Up)
{
    auto *Decal = G.Add<UMaterialExpressionDBufferTexture>();
    Decal->DBufferTextureId = DBT_A;
    // Baked light also falls on decals such as blood instead of shining through.
    auto *Floor = Snippet(G, CMOT_Float3,
                       TEXT("float3 Lit=Color*Amount*LegacyBakedRelief(N,Relief);\n"
                            "return Lit*Decal.a+min(Lit/max(Albedo.rgb,.04),4)*Decal.rgb;"),
                       {{TEXT("Color"), Color, ColorPort},
                        {TEXT("Albedo"), Base},
                        {TEXT("N"), N, NPort},
                        {TEXT("Decal"), Decal},
                        {TEXT("Amount"), G.Scalar(TEXT("PreviewBakedLightmapEmissiveStrength"), 0)},
                        {TEXT("Relief"), G.Scalar(TEXT("BakedRelief"), 1.5f)}});
    // Models have no lightmap. The game hands them the light around them.
    auto *Ambient = G.Add<UMaterialExpressionVectorParameter>(1);
    Ambient->ParameterName = TEXT("PreviewMeshAmbientLight");
    Ambient->DefaultValue = FLinearColor(0, 0, 0, 0);
    Ambient->bUseCustomPrimitiveData = true;
    Ambient->PrimitiveDataIndex = 0;
    auto *Own = G.Add<UMaterialExpressionEyeAdaptationInverse>(4);
    Own->LightValueInput.Connect(0, Snippet(G, CMOT_Float3, TEXT("return Color*Ambient.rgb*(.8+.2*Up.z);"),
                                         {{TEXT("Color"), Base},
                                          {TEXT("Ambient"), Ambient},
                                          {TEXT("Up"), Up}}));
    Own->AlphaInput.Connect(0, G.Scalar(TEXT("AmbientExposureIndependence"), 1));
    return Snippet(G, CMOT_Float3, TEXT("return A+B;"), {{TEXT("A"), Floor}, {TEXT("B"), Own}});
}

void Master(UMaterial *M, const FMaps &Maps, UMaterialFunction *Function, UMaterialParameterCollection *Weather,
            URuntimeVirtualTexture *RVT, FString Mode, FString Profile, FString Relief,
            float DepthCm)
{
    const bool Glass = Mode == TEXT("glass"), Max = Profile == TEXT("maximum"), Low = Profile == TEXT("legacy");
    M->BlendMode = Glass ? BLEND_TranslucentColoredTransmittance : Mode == TEXT("masked") ? BLEND_Masked : BLEND_Opaque;
    M->TwoSided = Mode != TEXT("opaque");
    if (Glass)
        M->TranslucencyLightingMode = TLM_SurfacePerPixelLighting;
    FGraph G{M};
    auto *Root = M->GetEditorOnlyData();
    auto *World = G.Add<UMaterialExpressionWorldPosition>();
    auto *Axis = G.Add<UMaterialExpressionVertexNormalWS>();
    auto *D = G.Add<UMaterialExpressionDistance>();
    D->A.Connect(0, World);
    D->B.Connect(0, G.Add<UMaterialExpressionCameraPositionWS>());
    Expr *UV = G.Add<UMaterialExpressionTextureCoordinate>();
    if (Relief == TEXT("pom"))
    {
        auto *Eye = G.Add<UMaterialExpressionTransform>();
        Eye->TransformSourceType = TRANSFORMSOURCE_World;
        Eye->TransformType = TRANSFORM_Tangent;
        Eye->Input.Connect(0, G.Add<UMaterialExpressionCameraVectorWS>());
        auto *P = G.Add<Custom>(1);
        Setup(P, CMOT_Float2, TEXT("return LegacyParallax(Packed,PackedSampler,UV,Eye,Dist,Depth);"));
        Input(
            P, TEXT("Packed"),
            G.Texture<UMaterialExpressionTextureObjectParameter>(TEXT("ORMD"), Maps[TEXT("ORMD")], SAMPLERTYPE_Masks));
        Input(P, TEXT("UV"), UV);
        Input(P, TEXT("Eye"), Eye);
        Input(P, TEXT("Dist"), D);
        Input(P, TEXT("Depth"), G.Scalar(TEXT("ParallaxDepth"), .008f));
        UV = P;
    }
    auto Sample = [&](FName Name, EMaterialSamplerType Type)
    {
        auto *P = G.Texture<UMaterialExpressionTextureSampleParameter2D>(Name, Maps[Name], Type);
        P->Coordinates.Connect(0, UV);
        return P;
    };
    auto *Base = Sample(TEXT("Base"), SAMPLERTYPE_Color);
    auto *O = Sample(TEXT("ORMD"), SAMPLERTYPE_Masks);
    auto *Norm = Sample(TEXT("Normal"), SAMPLERTYPE_Normal);
    if (!Glass)
        Root->AmbientOcclusion.Connect(1, O);
    if (Mode == TEXT("masked"))
        Root->OpacityMask.Connect(4, Base);
    if (Relief == TEXT("nanite"))
    {
        // A magnitude per instance would compile shaders per texture. A share of
        // the master's magnitude does not.
        Root->Displacement.Connect(0, Snippet(G, CMOT_Float1, TEXT("return .5+(Height-.5)*Share;"),
                                              {{TEXT("Height"), O, 4}, {TEXT("Share"), G.Scalar(TEXT("DisplacementShare"), 1)}}));
        M->bEnableTessellation = true;
        M->bUsedWithNanite = true; // otherwise Nanite meshes show the default material
        M->DisplacementScaling.Magnitude = DepthCm;
        M->DisplacementScaling.Center = .5f;
    }
    if (!Low && !Glass)
        G.Add<UMaterialExpressionBentNormalCustomOutput>(4)->Input.Connect(0, Sample(TEXT("Bent"), SAMPLERTYPE_Normal));

    auto *Call = G.Add<UMaterialExpressionMaterialFunctionCall>(3);
    Call->SetMaterialFunction(Function);
    Expr *Args[] = {G.Texture<UMaterialExpressionTextureObjectParameter>(TEXT("DetailPlate"), Maps[TEXT("DetailPlate")],
                                                                         SAMPLERTYPE_Masks),
                    World, Axis, D, G.Scalar(TEXT("Quality"), Max ? 2.f : 1.f)};
    check(Call->FunctionInputs.Num() == 5);
    for (int i = 0; i < 5; i++)
        Call->FunctionInputs[i].Input.Connect(0, Args[i]);

    auto *C = G.Add<Custom>(3);
    Setup(C, CMOT_Float3,
          TEXT("return "
               "LegacyShade(Albedo,Nrm,Orm,Fx,Dir,Micro,Rain,Soil,Timber,LocalState,Axis,Strength,Damage,Absorb,IsWood,"
               "ClearAmount,Reflectance,NormalTS,TangentTS,Rough,Aniso,Coat,Emission,MFP,FuzzMask);"));
    Input(C, TEXT("Albedo"), Base);
    Input(C, TEXT("Nrm"), Norm);
    Input(C, TEXT("Orm"), O, 5);
    Input(C, TEXT("Fx"), Sample(TEXT("Effects"), SAMPLERTYPE_Masks), 5);
    Input(C, TEXT("Dir"), Sample(TEXT("Direction"), SAMPLERTYPE_Masks), 5);
    Input(C, TEXT("Micro"), Call);
    Input(C, TEXT("Axis"), Axis);
    auto Climate = [&](FName Key, FName Name)
    {
        auto *P = G.Add<UMaterialExpressionCollectionParameter>();
        P->Collection = Weather;
        P->ParameterName = Name;
        P->ParameterId = Weather->GetParameterId(Name);
        Input(C, Key, P);
    };
    Climate(TEXT("Rain"), TEXT("Water"));
    Climate(TEXT("Soil"), TEXT("Deposits"));
    Climate(TEXT("Timber"), TEXT("Wood"));
    if (RVT)
    {
        auto *R = G.Add<UMaterialExpressionRuntimeVirtualTextureSampleParameter>(2);
        R->ParameterName = TEXT("StateRVT");
        R->VirtualTexture = RVT;
        R->InitVirtualTextureDependentSettings();
        Input(C, TEXT("LocalState"), R, 7);
    }
    else
        Input(C, TEXT("LocalState"), Sample(TEXT("StateMask"), SAMPLERTYPE_Masks), 5);
    Input(C, TEXT("Strength"), G.Scalar(TEXT("Intensity"), .6f));
    Input(C, TEXT("Damage"), G.Scalar(TEXT("Damage"), 0));
    Input(C, TEXT("Absorb"), G.Scalar(TEXT("Absorption"), .4f));
    Input(C, TEXT("IsWood"), G.Scalar(TEXT("IsWood"), 0));
    Input(C, TEXT("ClearAmount"), G.Scalar(TEXT("Coating"), 0));
    auto Out = [&](FName Name, ECustomMaterialOutputType Type)
    {
        auto &Pin = C->AdditionalOutputs.AddDefaulted_GetRef();
        Pin.OutputName = Name;
        Pin.OutputType = Type;
    };
    Out(TEXT("Reflectance"), CMOT_Float3);
    Out(TEXT("NormalTS"), CMOT_Float3);
    Out(TEXT("TangentTS"), CMOT_Float3);
    Out(TEXT("Rough"), CMOT_Float1);
    Out(TEXT("Aniso"), CMOT_Float1);
    Out(TEXT("Coat"), CMOT_Float1);
    Out(TEXT("Emission"), CMOT_Float3);
    Out(TEXT("MFP"), CMOT_Float3);
    Out(TEXT("FuzzMask"), CMOT_Float1);
    C->RebuildOutputs();
    auto *Slab = G.Add<UMaterialExpressionSubstrateSlabBSDF>(4);
    // Levels bring their own light. It falls on the painted surface, so glass and cutouts go without.
    const bool InLevel = Mode == TEXT("opaque");
    Expr *Albedo = InLevel ? Baked(G, Maps, C, 0) : C;
    if (!Glass)
        Slab->DiffuseAlbedo.Connect(0, Albedo);
    Slab->F0.Connect(1, C);
    Slab->Roughness.Connect(4, C);
    Slab->Normal.Connect(2, C);
    if (InLevel)
        Slab->EmissiveColor.Connect(0, Snippet(G, CMOT_Float3, TEXT("return A+B;"),
                                               {{TEXT("A"), LevelLight(G, Albedo, 0, Base, C, 2, Axis)}, {TEXT("B"), C, 7}}));
    else
        Slab->EmissiveColor.Connect(7, C);
    if (!Low)
    {
        Slab->Tangent.Connect(3, C);
        Slab->Anisotropy.Connect(5, C);
        auto *Fuzz = G.Add<Custom>(3);
        Setup(Fuzz, CMOT_Float1, TEXT("return Amount*Mask;"));
        Input(Fuzz, TEXT("Amount"), G.Scalar(TEXT("Fuzz"), 0));
        Input(Fuzz, TEXT("Mask"), C, 9);
        Slab->FuzzAmount.Connect(0, Fuzz);
        Slab->FuzzColor.Connect(0, Base);
    }
    if (Glass)
    {
        Slab->SubSurfaceType = MSS_SimpleVolume;
        auto *Attenuation = G.Add<Custom>(3);
        Setup(Attenuation, CMOT_Float3, TEXT("return -1.0/log(clamp(Tint,.01,.995));"));
        Input(Attenuation, TEXT("Tint"), Base);
        Slab->SSSMFP.Connect(0, Attenuation);
        auto *Layer = G.Add<UMaterialExpressionSubstrateVerticalLayering>(5);
        auto *Exit = G.Add<UMaterialExpressionSubstrateSlabBSDF>(4);
        Exit->F0.Connect(1, C);
        Exit->Roughness.Connect(4, C);
        Exit->SubSurfaceType = MSS_SimpleVolume;
        Exit->SSSMFP.Connect(0, Attenuation);
        Layer->Top.Connect(0, Slab);
        Layer->Base.Connect(0, Exit);
        Layer->Thickness.Connect(0, G.Scalar(TEXT("ThicknessCm"), .28f));
        auto *Coverage = G.Add<UMaterialExpressionSubstrateWeight>(5);
        Coverage->A.Connect(0, Layer);
        Coverage->Weight.Connect(4, Base);
        Root->FrontMaterial.Connect(0, Coverage);
        return;
    }
    if (Max || Mode == TEXT("masked"))
    {
        Slab->SubSurfaceType = Mode == TEXT("masked") ? MSS_TwoSidedWrap : MSS_Diffusion;
        Slab->SSSMFP.Connect(8, C);
    }
    if (Max)
    {
        auto *Film = G.Add<UMaterialExpressionSubstrateThinFilm>(4);
        Film->F0.Connect(1, C);
        Film->Normal.Connect(2, C);
        Film->Thickness.Connect(0, G.Scalar(TEXT("Film"), 0));
        Slab->F0.Connect(0, Film);
        Slab->F90.Connect(1, Film);
        if (auto *Glints = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Substrate.Glints"));
            Glints && Glints->GetInt())
        {
            Slab->GlintValue.Connect(0, G.Scalar(TEXT("GlintDensity"), 12));
            Slab->GlintUV.Connect(0, UV);
        }
        auto *Clear = G.Add<UMaterialExpressionSubstrateSlabBSDF>(4);
        Clear->Roughness.Connect(0, G.Scalar(TEXT("CoatRoughness"), .11f));
        Clear->Normal.Connect(2, C);
        auto *Coverage = G.Add<UMaterialExpressionSubstrateWeight>(4);
        Coverage->A.Connect(0, Clear);
        Coverage->Weight.Connect(6, C);
        auto *Layer = G.Add<UMaterialExpressionSubstrateVerticalLayering>(5);
        Layer->Top.Connect(0, Coverage);
        Layer->Base.Connect(0, Slab);
        Layer->Thickness.Connect(0, G.Scalar(TEXT("ClearThicknessCm"), .006f));
        Root->FrontMaterial.Connect(0, Layer);
    }
    else
    {
        if (!Low)
        {
            Slab->SecondRoughness.Connect(0, G.Scalar(TEXT("CoatRoughness"), .14f));
            Slab->SecondRoughnessWeight.Connect(6, C);
        }
        Root->FrontMaterial.Connect(0, Slab);
    }
}

// Three surface textures, one shared plate near the camera and the level's own
// lightmap. Classic inputs work with and without Substrate. The Preview*
// parameters carry the names the game already sets for its own materials.
void Lean(UMaterial *M, const FMaps &Maps)
{
    M->BlendMode = BLEND_Opaque;
    M->TwoSided = false;
    FGraph G{M};
    auto *Root = M->GetEditorOnlyData();
    auto Sample = [&](FName Name, FName Map, EMaterialSamplerType Type, Expr *UV)
    {
        auto *P = G.Texture<UMaterialExpressionTextureSampleParameter2D>(Name, Maps[Map], Type);
        P->Coordinates.Connect(0, UV);
        return P;
    };
    auto *UV = G.Add<UMaterialExpressionTextureCoordinate>();
    auto *Base = Sample(TEXT("Base"), TEXT("Base"), SAMPLERTYPE_Color, UV);
    auto *O = Sample(TEXT("ORMD"), TEXT("ORMD"), SAMPLERTYPE_Masks, UV);
    auto *Norm = Sample(TEXT("Normal"), TEXT("Normal"), SAMPLERTYPE_Normal, UV);
    auto *World = G.Add<UMaterialExpressionWorldPosition>();
    auto *D = G.Add<UMaterialExpressionDistance>();
    D->A.Connect(0, World);
    D->B.Connect(0, G.Add<UMaterialExpressionCameraPositionWS>());
    auto Code = [&](ECustomMaterialOutputType Type, const TCHAR *Body, std::initializer_list<FPin> In)
    { return Snippet(G, Type, Body, In); };
    auto *Strength = G.Scalar(TEXT("Intensity"), .42f);
    auto *Micro = Code(CMOT_Float3, TEXT("return LegacyNearDetail(Plate,PlateSampler,Pos,Dist)*Strength;"),
                       {{TEXT("Plate"), G.Texture<UMaterialExpressionTextureObjectParameter>(
                                            TEXT("DetailPlate"), Maps[TEXT("DetailPlate")], SAMPLERTYPE_Masks)},
                        {TEXT("Pos"), World},
                        {TEXT("Dist"), D},
                        {TEXT("Strength"), Strength}});
    auto *Color = Baked(G, Maps, Base, 0);
    auto *N = Code(CMOT_Float3, TEXT("return normalize(float3(Nrm.xy+Micro.xy,max(.05,Nrm.z)));"),
                   {{TEXT("Nrm"), Norm}, {TEXT("Micro"), Micro}});
    Root->EmissiveColor.Connect(0, LevelLight(G, Color, 0, Base, N, 0, G.Add<UMaterialExpressionPixelNormalWS>()));
    Root->BaseColor.Connect(0, Color);
    Root->Normal.Connect(0, N);
    Root->Metallic.Connect(3, O);
    Root->AmbientOcclusion.Connect(1, O);
    Root->Specular.Connect(0, G.Scalar(TEXT("Specular"), .45f));
    Root->Roughness.Connect(0, Code(CMOT_Float1, TEXT("return clamp(Orm.g+Micro.z*.16,.055,.98);"),
                                    {{TEXT("Orm"), O}, {TEXT("Micro"), Micro}}));
}
} // namespace LegacyGraph
