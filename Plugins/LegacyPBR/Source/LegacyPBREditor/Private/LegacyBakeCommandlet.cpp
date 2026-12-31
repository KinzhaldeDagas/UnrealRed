#include "LegacyBakeCommandlet.h"
#include "Algo/AllOf.h"
#include "LegacyGraph.h"
#include "LegacyCapture.h"
#include "LegacySurface.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ShaderCompiler.h"
#include "Shader.h"
#include "RenderUtils.h"
#include "UObject/SavePackage.h"
#include "VT/RuntimeVirtualTexture.h"
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY_STATIC(LogLegacyBake, Log, All);

namespace LegacyBake
{
using JObject = TSharedPtr<FJsonObject>;

static FString Hash(const TArray<uint8> &Bytes)
{
    uint8 Out[32];
    SHA256(Bytes.GetData(), Bytes.Num(), Out);
    return BytesToHex(Out, 32).ToLower();
}

template <class T> T *New(const FString &Package)
{
    auto *P = CreatePackage(*Package);
    auto *Asset =
        NewObject<T>(P, *FPackageName::GetLongPackageAssetName(Package), RF_Public | RF_Standalone | RF_Transactional);
    Asset->PreEditChange(nullptr);
    return Asset;
}

static bool Save(UObject *Asset)
{
    Asset->PostEditChange();
    FAssetRegistryModule::AssetCreated(Asset);
    auto *Package = Asset->GetOutermost();
    Package->MarkPackageDirty();
    FString Filename =
        FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    Args.SaveFlags = SAVE_NoError;
    if (!UPackage::SavePackage(Package, Asset, *Filename, Args))
    {
        UE_LOG(LogLegacyBake, Error, TEXT("Save failed %s"), *Filename);
        return false;
    }
    return true;
}

static UTexture2D *Texture(const FString &Package, const FImage &Image, FName Role, bool Tile,
                          bool NoAlpha = false)
{
    auto *T = New<UTexture2D>(Package);
    const bool Normal = Role == TEXT("Normal") || Role == TEXT("Bent");
    const bool Color = Role == TEXT("Base");
    T->Source.Init(Image);
    T->SRGB = Color;
    T->CompressionSettings = Normal ? TC_Normalmap : Color ? TC_Default : TC_Masks;
    T->CompressionNoAlpha = NoAlpha && !Normal; // half the memory of an unused channel
    T->LODGroup = Normal ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
    T->AddressX = T->AddressY = Tile ? TA_Wrap : TA_Clamp;
    T->MipGenSettings = TMGS_FromTextureGroup;
    T->NeverStream = false;
    T->VirtualTextureStreaming = false;
    return Save(T) ? T : nullptr;
}

// The in-game path. Weather, local state and emission need the full master.
static bool IsLean(const FJsonObject &Row)
{
    bool Emissive = false;
    Row.TryGetBoolField(TEXT("emissive"), Emissive);
    return Row.GetStringField(TEXT("profile")) == TEXT("legacy") && Row.GetStringField(TEXT("mode")) == TEXT("opaque") &&
           Row.GetStringField(TEXT("relief")) == TEXT("none") && !Emissive &&
           !FParse::Param(FCommandLine::Get(), TEXT("LegacyClimate"));
}

static bool Enabled(const TCHAR *Name)
{
    const auto *Var = IConsoleManager::Get().FindConsoleVariable(Name);
    return Var && Var->GetInt() != 0;
}

static bool Verify(UMaterial *M)
{
    if (!FApp::CanEverRender())
        return true;
    // PostEditChange alone requests EMaterialShaderPrecompileMode::None in 5.7.
    M->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    GShaderCompilingManager->FinishAllCompilation();
    auto *Resource = M->GetMaterialResource(GMaxRHIShaderPlatform);
    if (!Resource)
        return false;
    for (const FString &Error : Resource->GetCompileErrors())
        UE_LOG(LogLegacyBake, Error, TEXT("%s %s"), *M->GetName(), *Error);
    if (!Resource->GetCompileErrors().IsEmpty() || !Resource->GetGameThreadShaderMap())
        return false;
    TMap<FShaderId, TShaderRef<FShader>> Shaders;
    Resource->GetGameThreadShaderMap()->GetShaderList(Shaders);
    if (Shaders.IsEmpty())
    {
        UE_LOG(LogLegacyBake, Error, TEXT("No compiled shaders for %s"), *M->GetPathName());
        return false;
    }
    uint32 PixelInstructions = 0;
    for (auto &Pair : Shaders)
        if (Pair.Value->GetFrequency() == SF_Pixel)
            PixelInstructions = FMath::Max(PixelInstructions, Pair.Value->GetNumInstructions());
    UE_LOG(LogLegacyBake, Display,
           TEXT("%s shader entries %d, max reported pixel instructions %u (zero means unavailable)"), *M->GetName(),
           Shaders.Num(), PixelInstructions);
    uint32 VS = 0, PS = 0;
    Resource->GetEstimatedNumTextureSamples(VS, PS);
    UE_LOG(LogLegacyBake, Display, TEXT("%s samplers %d, estimated samples VS %u PS %u (custom HLSL extra)"),
           *M->GetName(), Resource->GetSamplerUsage(), VS, PS);
    return true;
}
} // namespace LegacyBake

bool ULegacyBakeCommandlet::Publish(const FString &Report, FString &Result, URuntimeVirtualTexture *RVT)
{
    using namespace LegacyBake;
    FString Raw;
    JObject Doc;
    Result = TEXT("State RVT requires virtual texturing and a Mask4 asset.");
    if (RVT &&
        (!Enabled(TEXT("r.VirtualTextures")) || RVT->GetMaterialType() != ERuntimeVirtualTextureMaterialType::Mask4))
        return false;
    Result = TEXT("Invalid report, empty batch or unresolved processing errors.");
    if (!FFileHelper::LoadFileToString(Raw, *Report) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Doc) || !Doc ||
        Doc->GetIntegerField(TEXT("schema")) != 1 || !Doc->GetArrayField(TEXT("errors")).IsEmpty() ||
        Doc->GetArrayField(TEXT("sets")).IsEmpty())
        return false;
    const FString Root = FPaths::GetPath(Report);
    const FString Input = FPaths::GetCleanFilename(Root) == TEXT("runs") ? FPaths::GetPath(Root) : Root;
    const FString Batch = TEXT("/Game/LegacyPBR/R_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Result = TEXT("Cannot save shared assets.");
    TStrongObjectPtr<ULegacyLibrary> Library(New<ULegacyLibrary>(Batch / TEXT("DA_Library")));
    Library->bNeedsSubstrate = false;
    Library->bReadsLightmaps = true;
    auto *Weather = New<UMaterialParameterCollection>(Batch / TEXT("MPC_Weather"));
    Library->Weather = Weather;
    for (FName Name : {FName(TEXT("Water")), FName(TEXT("Deposits")), FName(TEXT("Wood"))})
    {
        auto &V = Weather->VectorParameters.AddDefaulted_GetRef();
        V.ParameterName = Name;
        V.Id = FGuid::NewGuid();
        V.DefaultValue = FLinearColor(0, 0, 0, Name == TEXT("Wood") ? .56f : 0.f);
    }
    if (!Save(Weather))
        return false;
    TStrongObjectPtr<UMaterialFunction> Detail(New<UMaterialFunction>(Batch / TEXT("MF_MicroDetail")));
    LegacyGraph::DetailFunction(Detail.Get());
    if (!Save(Detail.Get()))
        return false;
    FImage Black(4, 4, ERawImageFormat::BGRA8, EGammaSpace::Linear);
    FMemory::Memzero(Black.RawData.GetData(), Black.RawData.Num());
    TStrongObjectPtr<UTexture2D> State(Texture(Batch / TEXT("T_State"), Black, TEXT("StateMask"), true));
    if (!State.IsValid())
        return false;
    TMap<FString, TStrongObjectPtr<UTexture2D>> Plates;
    TMap<FString, TStrongObjectPtr<UMaterial>> Parents;
    TSet<FString> Ids;
    int32 Count = 0;
    for (const auto &Row : Doc->GetArrayField(TEXT("sets")))
    {
        auto Entry = Row->AsObject();
        Result = TEXT("Invalid entry");
        if (!Entry)
            return false;
        auto Str = [&](const TCHAR *Key) { return Entry->GetStringField(Key); };
        const FString Id = Str(TEXT("id")), SHA = Str(TEXT("source_sha256")), Mode = Str(TEXT("mode")),
                      Profile = Str(TEXT("profile")), Relief = Str(TEXT("relief")), Family = Str(TEXT("material"));
        auto ValidHash = [](const FString &S)
        { return S.Len() == 64 && Algo::AllOf(S, [](TCHAR C) { return FChar::IsHexDigit(C); }); };
        if (!ValidHash(Id) || !ValidHash(SHA) || Ids.Contains(Id) ||
            !(Mode == TEXT("opaque") || Mode == TEXT("glass") || Mode == TEXT("masked")) ||
            !(Profile == TEXT("legacy") || Profile == TEXT("enhanced") || Profile == TEXT("maximum")) ||
            !(Relief == TEXT("none") || Relief == TEXT("nanite") || Relief == TEXT("pom")))
            return false;
        Ids.Add(Id);
        const bool bLean = !RVT && IsLean(*Entry);
        if (!bLean && !Enabled(TEXT("r.Substrate")))
        {
            Result = TEXT("Enable Substrate in the project or use the documented launch override.");
            return false;
        }
        if (Relief == TEXT("nanite") &&
            (!DoesPlatformSupportNanite(GMaxRHIShaderPlatform) || !Enabled(TEXT("r.Nanite.Tessellation"))))
        {
            Result = TEXT("Nanite tessellation unavailable or disabled. Use POM or set r.Nanite.Tessellation=1.");
            return false;
        }
        const FIntPoint Size(Entry->GetIntegerField(TEXT("width")), Entry->GetIntegerField(TEXT("height")));
        const int32 Scale = Entry->GetIntegerField(TEXT("scale"));
        if (Size.X < 3 || Size.Y < 3 || Size.X > 8192 || Size.Y > 8192 ||
            !(Scale == 1 || Scale == 2 || Scale == 4 || Scale == 8))
            return false;
        TArray<uint8> Bytes;
        Result = TEXT("Source integrity failure ") + Id;
        if (!FFileHelper::LoadFileToArray(Bytes, *(Input / TEXT("sources") / SHA.Left(2) / SHA)) || Hash(Bytes) != SHA)
            return false;
        const FString Key = Id.Left(24);
        const FString Folder = Batch / TEXT("Sets") / Key;
        LegacyGraph::FMaps Maps;
        const bool Wood = Family == TEXT("wood") || Family == TEXT("roots") || Family == TEXT("bark");
        // Grain finer than a texel, made by the worker from the reference spectra.
        FString Grain;
        Result = TEXT("Run the worker again: no grain for ") + Family;
        const JObject *Grains;
        if (!Doc->TryGetObjectField(TEXT("plates"), Grains) || !(*Grains)->TryGetStringField(Family, Grain) || !ValidHash(Grain))
            return false;
        if (!Plates.Contains(Grain))
        {
            FImage Image;
            if (!FFileHelper::LoadFileToArray(Bytes, *(Input / TEXT("sources") / Grain.Left(2) / Grain)) || Hash(Bytes) != Grain ||
                !FImageUtils::DecompressImage(Bytes.GetData(), Bytes.Num(), Image) || Image.Format != ERawImageFormat::BGRA8)
                return false;
            Plates.Emplace(Grain, TStrongObjectPtr<UTexture2D>(
                                      Texture(Batch / TEXT("T_Micro_") + Family, Image, TEXT("DetailPlate"), true)));
        }
        if (!Plates[Grain].IsValid())
            return false;
        Maps.Add(TEXT("DetailPlate"), Plates[Grain].Get());
        Maps.Add(TEXT("StateMask"), State.Get());
        for (FString Role :
             {TEXT("Base"), TEXT("Normal"), TEXT("ORMD"), TEXT("Direction"), TEXT("Effects"), TEXT("Bent")})
        {
            if ((Role == TEXT("Bent") && (Profile == TEXT("legacy") || Mode == TEXT("glass"))) ||
                (bLean && (Role == TEXT("Direction") || Role == TEXT("Effects"))))
                continue;
            const FString Filename = Role + TEXT(".png");
            Result = TEXT("Invalid map or failed package save ") + Id / TEXT("/") / Filename;
            FImage Image;
            const int Factor = Role == TEXT("Base") ? Scale : 1;
            if (!FFileHelper::LoadFileToArray(Bytes, *(Input / TEXT("sets") / Id / Filename)) ||
                Hash(Bytes) != Entry->GetObjectField(TEXT("hashes"))->GetStringField(Filename) ||
                !FImageUtils::DecompressImage(Bytes.GetData(), Bytes.Num(), Image) || Image.SizeX != Size.X * Factor ||
                Image.SizeY != Size.Y * Factor || Image.Format != ERawImageFormat::BGRA8)
                return false;
            auto *T = Texture(Folder / (TEXT("T_") + Key + TEXT("_") + Role), Image, FName(Role),
                              Entry->GetBoolField(TEXT("tile")), bLean);
            if (!T)
                return false;
            Maps.Add(FName(Role), T);
        }
        // Parallax and displacement use the depth the normals were made from.
        double Depth = 12, Tile = 1500; // mm, when the worker did not know the real size
        const JObject *Physical;
        if (Entry->TryGetObjectField(TEXT("physical"), Physical))
        {
            Depth = (*Physical)->GetNumberField(TEXT("relief_mm"));
            Tile = (*Physical)->GetNumberField(TEXT("tile_mm"));
        }
        Result = TEXT("Impossible depth ") + Id;
        if (!(Depth >= 0 && Depth <= 640 && Tile >= 10))
            return false;
        // A few masters by depth keep Nanite's bounds tight.
        const int32 DepthCm = Depth <= 10 ? 1 : Depth <= 40 ? 4 : Depth <= 160 ? 16 : 64;
        const FString Variant = Profile + TEXT("_") + Mode + TEXT("_") + Relief + (bLean ? TEXT("_lean") : TEXT("")) +
                                (Relief == TEXT("nanite") ? FString::Printf(TEXT("_%dcm"), DepthCm) : FString());
        if (!Parents.Contains(Variant))
        {
            Result = TEXT("Master failed ") + Variant;
            auto *Master = New<UMaterial>(Batch / (TEXT("M_") + Variant));
            Parents.Emplace(Variant, TStrongObjectPtr<UMaterial>(Master));
            if (bLean)
                LegacyGraph::Lean(Master, Maps);
            else
                LegacyGraph::Master(Master, Maps, Detail.Get(), Weather, RVT, Mode, Profile, Relief, DepthCm);
            if (!Save(Master) || !Verify(Master))
                return false;
        }
        auto *MI = New<UMaterialInstanceConstant>(Folder / (TEXT("MI_") + Key));
        MI->SetParentEditorOnly(Parents[Variant].Get(), false);
        for (const auto &Pair : Maps)
            MI->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(Pair.Key), Pair.Value);
        auto Scalar = [&](const TCHAR *Name, float V)
        { MI->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(FName(Name)), V); };
        auto Params = Entry->GetObjectField(TEXT("parameters"));
        Scalar(TEXT("Intensity"), Entry->GetNumberField(TEXT("intensity")));
        Scalar(TEXT("Absorption"), Params->GetNumberField(TEXT("absorption")));
        Scalar(TEXT("Fuzz"), Params->GetNumberField(TEXT("fuzz")));
        Scalar(TEXT("Coating"), Params->GetNumberField(TEXT("coat")));
        Scalar(TEXT("Film"), Params->GetNumberField(TEXT("film")));
        Scalar(TEXT("IsWood"), Wood ? 1 : 0);
        double Specular = .45;
        Params->TryGetNumberField(TEXT("specular"), Specular);
        Scalar(TEXT("Specular"), Specular);
        Scalar(TEXT("ParallaxDepth"), Depth / Tile);
        Scalar(TEXT("DisplacementShare"), Depth / (DepthCm * 10.));
        Result = TEXT("Instance save failed ") + Id;
        if (!Save(MI))
            return false;
        FString Capture;
        if (IsRunningCommandlet() && FParse::Value(FCommandLine::Get(), TEXT("LegacyCapture="), Capture))
        {
            Result = TEXT("Capture failed ") + Key;
            if (!LegacyCapture::Compare(Capture, Key, Input / TEXT("sets") / Id / TEXT("Source.png"), MI))
                return false;
            uint64 BytesInMips = 0;
            for (auto &Pair : Maps)
                if (Pair.Key != TEXT("StateMask") && Pair.Key != TEXT("DetailPlate"))
                    BytesInMips += Pair.Value->CalcTextureMemorySizeEnum(TMC_AllMips);
            UE_LOG(LogLegacyBake, Display, TEXT("%s full mip bytes excluding shared textures %llu"), *Key, BytesInMips);
        }
        if (Entry->GetBoolField(TEXT("eligible")) && Mode == TEXT("opaque") &&
            Entry->GetArrayField(TEXT("flags")).IsEmpty() && Entry->GetNumberField(TEXT("confidence")) >= .6 &&
            Entry->GetObjectField(TEXT("recipe"))->GetStringField(TEXT("source_sha256")) == SHA &&
            Entry->GetObjectField(TEXT("recipe"))->GetBoolField(TEXT("reviewed")))
        {
            const FString Name = FPaths::GetCleanFilename(Str(TEXT("source"))).ToLower();
            Result = TEXT("Ambiguous runtime name ") + Name;
            if (Library->Entries.Contains(Name))
                return false;
            auto &Binding = Library->Entries.Add(Name);
            Binding.Material = MI;
            Binding.SourceHash = SHA;
            Binding.Size = Size;
            Library->bNeedsSubstrate |= !bLean;
        }
        UE_LOG(LogLegacyBake, Display, TEXT("%s -> %s"), *Str(TEXT("source")), *MI->GetPathName());
        if (++Count % 32 == 0 && IsRunningCommandlet())
        {
            FAssetCompilingManager::Get().FinishAllCompilation();
            CollectGarbage(RF_NoFlags);
        }
    }
    Result = TEXT("Library save failed.");
    if (!Save(Library.Get()))
        return false;
    Result = Library->GetPathName();
    UE_LOG(LogLegacyBake, Display, TEXT("Published %d sets, %d reviewed bindings. %s"), Count, Library->Entries.Num(),
           *Result);
    return true;
}

ULegacyBakeCommandlet::ULegacyBakeCommandlet()
{
    IsEditor = true;
    IsClient = true;
    IsServer = false;
    LogToConsole = true;
}

int32 ULegacyBakeCommandlet::Main(const FString &Params)
{
    FString Path, Result, RVTPath;
    if (!FParse::Value(*Params, TEXT("Report="), Path))
        return 2;
    URuntimeVirtualTexture *RVT = nullptr;
    if (FParse::Value(*Params, TEXT("StateRVT="), RVTPath))
    {
        RVT = LoadObject<URuntimeVirtualTexture>(nullptr, *RVTPath);
        if (!RVT)
            return 2;
    }
    FString LibraryPath;
    if (FParse::Value(*Params, TEXT("VerifyLibrary="), LibraryPath))
    {
        if (!LibraryPath.StartsWith(TEXT("/Game/LegacyPBR/")))
            return 2;
        TStrongObjectPtr<ULegacyLibrary> Library(LoadObject<ULegacyLibrary>(nullptr, *LibraryPath));
        FString Json;
        LegacyBake::JObject Doc;
        if (!Library.IsValid() || !Library->Weather || !FFileHelper::LoadFileToString(Json, *Path) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Doc) || !Doc ||
            Doc->GetIntegerField(TEXT("schema")) != 1 || !Doc->GetArrayField(TEXT("errors")).IsEmpty())
            return 2;
        const FString Batch = FPaths::GetPath(Library->GetOutermost()->GetName());
        TSet<FString> Verified;
        int32 Count = 0, Bound = 0;
        for (const auto &Item : Doc->GetArrayField(TEXT("sets")))
        {
            const auto &Row = Item->AsObject();
            const FString Key = Row->GetStringField(TEXT("id")).Left(24);
            if (Key.Len() != 24 || !Algo::AllOf(Key, [](TCHAR C) { return FChar::IsHexDigit(C); }))
                return 2;
            const FString Folder = Batch / TEXT("Sets") / Key;
            const FString Name = TEXT("MI_") + Key;
            auto *MI = LoadObject<UMaterialInstanceConstant>(nullptr, *(Folder / (Name + TEXT(".") + Name)));
            auto *Parent = MI ? Cast<UMaterial>(MI->Parent) : nullptr;
            const bool bLean = Parent && Parent->GetName().EndsWith(TEXT("_lean"));
            if (!Parent || (!bLean && !Parent->HasSubstrateFrontMaterialConnected()))
            {
                UE_LOG(LogLegacyBake, Error, TEXT("Missing master for %s"), *Key);
                return 1;
            }
            if (!Verified.Contains(Parent->GetPathName()))
            {
                if (!LegacyBake::Verify(Parent))
                    return 1;
                Verified.Add(Parent->GetPathName());
            }
            const FIntPoint Size(Row->GetIntegerField(TEXT("width")), Row->GetIntegerField(TEXT("height")));
            const int32 Scale = Row->GetIntegerField(TEXT("scale"));
            for (FString Role :
                 {TEXT("Base"), TEXT("Normal"), TEXT("ORMD"), TEXT("Effects"), TEXT("Direction"), TEXT("Bent")})
            {
                if (Role == TEXT("Bent") && (Row->GetStringField(TEXT("profile")) == TEXT("legacy") ||
                                             Row->GetStringField(TEXT("mode")) == TEXT("glass")))
                    continue;
                if (bLean && (Role == TEXT("Direction") || Role == TEXT("Effects")))
                    continue;
                UTexture *Map = nullptr;
                MI->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(Role)), Map, true);
                auto *Tex = Cast<UTexture2D>(Map);
                const FString Expected = Folder / (TEXT("T_") + Key + TEXT("_") + Role);
                const bool Color = Role == TEXT("Base"), Normal = Role == TEXT("Normal") || Role == TEXT("Bent");
                if (!Tex || Tex->GetOutermost()->GetName() != Expected || Tex->SRGB != Color ||
                    Tex->CompressionSettings != (Color    ? TC_Default
                                                 : Normal ? TC_Normalmap
                                                          : TC_Masks) ||
                    Tex->Source.GetSizeX() != Size.X * (Color ? Scale : 1) ||
                    Tex->Source.GetSizeY() != Size.Y * (Color ? Scale : 1))
                {
                    UE_LOG(LogLegacyBake, Error, TEXT("Invalid %s texture binding on %s"), *Role, *Key);
                    return 1;
                }
            }
            if (Row->GetBoolField(TEXT("eligible")))
            {
                const FString File = FPaths::GetCleanFilename(Row->GetStringField(TEXT("source"))).ToLower();
                const auto *Binding = Library->Entries.Find(File);
                const FString SHA = Row->GetStringField(TEXT("source_sha256"));
                if (!Binding || Binding->SourceHash != SHA || Binding->Size != Size ||
                    Binding->Material.ToSoftObjectPath() != FSoftObjectPath(MI))
                    return 1;
                if (FParse::Param(*Params, TEXT("CheckResolver")) &&
                    (ULegacyLibrary::Resolve(File, SHA, Size) != MI ||
                     ULegacyLibrary::Resolve(File, SHA, Size + FIntPoint(1, 0)) ||
                     ULegacyLibrary::Resolve(File, FString::ChrN(64, TEXT('0')), Size)))
                    return 1;
                Bound++;
            }
            if (++Count % 32 == 0)
                CollectGarbage(RF_NoFlags);
        }
        if (!Count || Bound != Library->Entries.Num())
            return 1;
        UE_LOG(LogLegacyBake, Display, TEXT("Verified %d instances, %d masters and %d bindings"), Count, Verified.Num(),
               Bound);
        return 0;
    }
    if (Publish(Path, Result, RVT))
        return 0;
    UE_LOG(LogLegacyBake, Error, TEXT("%s"), *Result);
    return 1;
}
