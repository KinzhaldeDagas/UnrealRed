#include "LegacyCapture.h"
#include "AssetCompilingManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "PreviewScene.h"
#include "ShaderCompiler.h"

namespace LegacyCapture
{
bool Compare(const FString &Directory, const FString &Key, const FString &SourceFile, UMaterialInterface *Instance)
{
    if (!GIsClient || !FApp::CanEverRender() || GUsingNullRHI)
        return false;
    IFileManager::Get().MakeDirectory(*Directory, true);
    TStrongObjectPtr<UTexture2D> Source(FImageUtils::ImportFileAsTexture2D(SourceFile));
    if (!Source.IsValid())
        return false;
    TStrongObjectPtr<UMaterial> Baseline(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
    Baseline->PreEditChange(nullptr);
    auto *Color = CastChecked<UMaterialExpressionTextureSample>(UMaterialEditingLibrary::CreateMaterialExpression(
        Baseline.Get(), UMaterialExpressionTextureSample::StaticClass()));
    Color->Texture = Source.Get();
    Color->SamplerType = SAMPLERTYPE_Color;
    auto *Slab = CastChecked<UMaterialExpressionSubstrateSlabBSDF>(UMaterialEditingLibrary::CreateMaterialExpression(
        Baseline.Get(), UMaterialExpressionSubstrateSlabBSDF::StaticClass()));
    Slab->DiffuseAlbedo.Connect(0, Color);
    auto *Root = Baseline->GetEditorOnlyData();
    Root->FrontMaterial.Connect(0, Slab);
    if (Instance->GetBlendMode() == BLEND_Masked)
    {
        Baseline->BlendMode = BLEND_Masked;
        Root->OpacityMask.Connect(4, Color);
    }
    Baseline->bUsedWithNanite = Instance->GetMaterial()->IsTessellationEnabled();
    Baseline->PostEditChange();
    Baseline->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    FPreviewScene Scene(FPreviewScene::ConstructionValues().SetTransactional(false).SetLightBrightness(4.f));
    auto *Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (!Sphere)
        return false;
    if (Instance->GetMaterial()->IsTessellationEnabled())
    {
        // Displacement moves only Nanite triangles, and the engine's sphere has none.
        Sphere = DuplicateObject(Sphere, GetTransientPackage());
        auto Nanite = Sphere->GetNaniteSettings();
        Nanite.bEnabled = true;
        Sphere->SetNaniteSettings(Nanite);
        Sphere->Build(true);
        FAssetCompilingManager::Get().FinishAllCompilation();
        if (!Sphere->HasValidNaniteData())
            return false;
    }
    auto *Mesh = NewObject<UStaticMeshComponent>();
    Mesh->SetStaticMesh(Sphere);
    // Turn the seam away from the view and show both halves of mixed maps.
    Scene.AddComponent(Mesh, FTransform(FRotator(0,90,0)));
    if (Instance->GetBlendMode()==BLEND_TranslucentColoredTransmittance)
    {
        // A lit backdrop gives transmitting surfaces something to reveal.
        auto* Wall=NewObject<UStaticMeshComponent>();
        Wall->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
        Wall->SetCastShadow(false);
        Scene.AddComponent(Wall,FTransform(FQuat::Identity,FVector(120,0,0),FVector(.1,3,3)));
    }
    auto *Camera = NewObject<USceneCaptureComponent2D>();
    Camera->bCaptureEveryFrame = false;
    Camera->bCaptureOnMovement = false;
    Camera->CaptureSource = SCS_FinalColorLDR;
    Camera->FOVAngle = 44;
    Camera->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
    Camera->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
    Camera->PostProcessSettings.AutoExposureMinBrightness = 1;
    Camera->PostProcessSettings.AutoExposureMaxBrightness = 1;
    Camera->TextureTarget = NewObject<UTextureRenderTarget2D>();
    Camera->TextureTarget->InitCustomFormat(384, 384, PF_B8G8R8A8, false);
    Camera->TextureTarget->UpdateResourceImmediate(true);
    Scene.AddComponent(Camera, FTransform(FVector(-146, 0, 0)));
    FAssetCompilingManager::Get().FinishAllCompilation();
    GShaderCompilingManager->FinishAllCompilation();
    TArray<UTexture*> Textures;
    Instance->GetUsedTextures(Textures);
    for (auto* Texture:Textures)
    {
        if (auto* T=Cast<UTexture2D>(Texture))
        {
            T->SetForceMipLevelsToBeResident(15.f);
            T->WaitForStreaming();
            const int32 Wanted=T->GetNumMipsAllowed(true);
            if (T->GetNumResidentMips()<Wanted)
            {
                T->StreamIn(Wanted,true);
                T->WaitForStreaming();
            }
            UE_LOG(LogTemp, Display, TEXT("Capture %s resident mips %d/%d"),*T->GetName(),T->GetNumResidentMips(),Wanted);
            if (T->GetNumResidentMips()<Wanted) return false;
        }
    }
    const FRotator Lights[] = {FRotator(-24, 15, 0), FRotator(-10, -72, 0), FRotator(-55, 49, 0)};
    const FColor Tints[] = {FColor::White, FColor(255, 219, 183), FColor(194, 220, 255)};
    for (int Side = 0; Side < 2; Side++)
    {
        Mesh->SetMaterial(0, Side ? Instance : Baseline.Get());
        for (int Light = 0; Light < 3; Light++)
        {
            Scene.SetLightDirection(Lights[Light]);
            Scene.SetLightColor(Tints[Light]);
            Scene.GetWorld()->SendAllEndOfFrameUpdates();
            FImage Image;
            double Elapsed = 0;
            for (int Pass = 0; Pass < 4; Pass++)
            {
                const double Start = FPlatformTime::Seconds();
                Camera->CaptureScene();
                FlushRenderingCommands();
                if (!FImageUtils::GetRenderTargetImage(Camera->TextureTarget, Image))
                    return false;
                if (Pass)
                    Elapsed += FPlatformTime::Seconds() - Start;
            }
            if (Image.Format != ERawImageFormat::BGRA8)
                return false;
            int Peak = 0;
            for (auto &Pixel : Image.AsBGRA8())
            {
                Peak = FMath::Max(Peak, int(Pixel.R) + Pixel.G + Pixel.B);
                Pixel.A = 255;
            }
            const FString File =
                Directory / FString::Printf(TEXT("%s_%s_%d.png"), *Key, Side ? TEXT("PBR") : TEXT("Source"), Light);
            UE_LOG(LogTemp, Display, TEXT("LegacyCapture %s synchronized capture + readback %.3f ms, peak %d"), *File,
                   Elapsed * 1000 / 3, Peak);
            if (!FImageUtils::SaveImageByExtension(*File, Image))
                return false;
            if (!Peak)
            {
                UE_LOG(LogTemp, Error, TEXT("Blank capture %s"), *File);
                return false;
            }
        }
    }
    return true;
}
} // namespace LegacyCapture
