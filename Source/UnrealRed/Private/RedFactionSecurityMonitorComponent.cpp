#include "RedFactionSecurityMonitorComponent.h"

#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionPoseUpload.h"
#include "RedFactionRoomVisibilitySubsystem.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionSecurityCameraActor.h"

namespace RedFactionSecurityMonitorPrivate
{
    // RF.exe 0x417FA0 renders the camera with this width, not with the entity's own sight angle.
    constexpr float FieldOfViewDegrees = 50.0f;
    constexpr float SelfIllumination = 0.7f;
    constexpr float DefaultIntervalSeconds = 8.0f;
    // Static further away than 10 m does not move.
    constexpr double MovingNoiseDistance = 1000.0;
    constexpr float FrameSeconds = 1.0f / 30.0f;
    // A still picture is exposed for a second. Materials that were never on
    // screen before and Unreal's lighting are not ready in the first frame.
    constexpr int32 StillExposures = 12;
    constexpr float ExposureSeconds = 1.0f / 12.0f;
    constexpr int32 UnrealMinimumSize = 256;

    bool IsScreenSection(const FRedFactionMeshSection& Section)
    {
        return FPaths::GetCleanFilename(Section.TextureName).Equals(TEXT("screen.tga"), ESearchCase::IgnoreCase);
    }
}

URedFactionSecurityMonitorComponent::URedFactionSecurityMonitorComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

URedFactionSecurityMonitorComponent* URedFactionSecurityMonitorComponent::Attach(
    ARedFactionImportedMeshActor& Screen, const int32 Width, const int32 Height)
{
    auto* Monitor = NewObject<URedFactionSecurityMonitorComponent>(&Screen);
    Monitor->AuthoredSize = FIntPoint(FMath::Clamp(Width, 1, 1024), FMath::Clamp(Height, 1, 1024));
    Monitor->NoiseState = uint32(Screen.GetSourceClutterUid()) * 2u + 1u;
    Monitor->RegisterComponent();
    return Monitor;
}

ARedFactionImportedLevelActor* URedFactionSecurityMonitorComponent::GetLevel() const
{
    return GetOwner() ? Cast<ARedFactionImportedLevelActor>(GetOwner()->GetOwner()) : nullptr;
}

void URedFactionSecurityMonitorComponent::Configure(
    const int32 InMode, const bool bInContinuous, const float InIntervalSeconds)
{
    // A screen that was already seen without a camera must not keep its static.
    if (Mode != InMode) bPictureTaken = false;
    Mode = InMode;
    bContinuous |= bInContinuous; // Never cleared again.
    IntervalSeconds = InIntervalSeconds > 0.0f
        ? InIntervalSeconds : RedFactionSecurityMonitorPrivate::DefaultIntervalSeconds;
}

void URedFactionSecurityMonitorComponent::AddCamera(const int64 EntityUid)
{
    Cameras.AddUnique(EntityUid); // Triggers repeat these events. The order of the cameras stays the same.
    if (SelectedCamera == INDEX_NONE) SelectedCamera = EntityUid;
}

void URedFactionSecurityMonitorComponent::AdvanceCamera(const float DeltaSeconds)
{
    SecondsUntilNextCamera -= DeltaSeconds;
    if (SecondsUntilNextCamera > 0.0f) return;
    SecondsUntilNextCamera = IntervalSeconds;
    if (Cameras.Num() < 2) return;
    const int32 Current = Cameras.Find(SelectedCamera);
    if (Current == INDEX_NONE) return;
    const int64 Previous = SelectedCamera;
    SelectedCamera = Cameras[(Current + 1) % Cameras.Num()];
    FTransform Camera;
    const ARedFactionImportedLevelActor* Level = GetLevel();
    if (Mode == NoiseMode && Level && Level->ResolveImportedMonitorCamera(SelectedCamera, Camera)) Mode = CameraMode;
    // Retail keeps the first camera's still picture on the screen. The Unreal
    // pipeline shows the camera that is selected.
    if (bUnrealGraphics && SelectedCamera != Previous) bPictureTaken = false;
}

void URedFactionSecurityMonitorComponent::Present(const FVector& ViewLocation, const FVector& ViewDirection)
{
    using namespace RedFactionSecurityMonitorPrivate;
    const ARedFactionImportedLevelActor* Level = GetLevel();
    const AActor* Screen = GetOwner();
    if (!Level || !Screen) return;

    FTransform Camera;
    if (Mode == CameraMode && !Level->ResolveImportedMonitorCamera(SelectedCamera, Camera))
    {
        Mode = NoiseMode;
        bPictureTaken = false;
    }
    if (bContinuous) bPictureTaken = false;

    if (Mode == CameraMode)
    {
        bShowsCamera = true;
        if (!bPictureTaken)
        {
            TakePicture(Camera);
            bPictureTaken = true;
        }
    }
    else if (Mode == NoiseMode)
    {
        const bool bFacesViewer = FVector::DotProduct(ViewDirection, GetScreenDirection()) <= 0.0;
        const bool bNear = FVector::DistSquared(ViewLocation, Screen->GetActorLocation()) <=
            FMath::Square(MovingNoiseDistance);
        if (bFacesViewer && (!bPictureTaken || bNear))
        {
            bShowsCamera = false;
            DrawPixels(true);
            bPictureTaken = true;
        }
    }
    else if (Mode == BlackMode && !bPictureTaken)
    {
        bShowsCamera = false;
        DrawPixels(false);
        bPictureTaken = true;
    }
}

void URedFactionSecurityMonitorComponent::DrawPixels(const bool bNoise)
{
    Pixels.SetNumUninitialized(AuthoredSize.X * AuthoredSize.Y);
    for (FColor& Pixel : Pixels)
    {
        NoiseState *= 65539u; // RF.exe 0x417940
        Pixel = bNoise && (NoiseState & 0x40000u) == 0 ? FColor::White : FColor::Black;
    }
    if (!FApp::CanEverRender()) return;
    if (!PixelTexture)
    {
        PixelTexture = UTexture2D::CreateTransient(AuthoredSize.X, AuthoredSize.Y, PF_B8G8R8A8);
        if (!PixelTexture) return;
        PixelTexture->AddressX = TA_Wrap; // The mirrors use negative texture coordinates.
        PixelTexture->AddressY = TA_Wrap;
        PixelTexture->UpdateResource();
    }
    const int32 ByteCount = Pixels.Num() * sizeof(FColor);
    uint8* Upload = static_cast<uint8*>(FMemory::Malloc(ByteCount));
    FMemory::Memcpy(Upload, Pixels.GetData(), ByteCount);
    auto* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, AuthoredSize.X, AuthoredSize.Y);
    PixelTexture->UpdateTextureRegions(0, 1, Region, AuthoredSize.X * sizeof(FColor), sizeof(FColor), Upload,
        [](uint8* Data, const FUpdateTextureRegion2D* Regions)
        {
            FMemory::Free(Data);
            delete Regions;
        });
}

void URedFactionSecurityMonitorComponent::TakePicture(const FTransform& Camera)
{
    using namespace RedFactionSecurityMonitorPrivate;
    if (!FApp::CanEverRender()) return;
    const FIntPoint Size = bUnrealGraphics
        ? FIntPoint(FMath::Max(AuthoredSize.X, UnrealMinimumSize), FMath::Max(AuthoredSize.Y, UnrealMinimumSize))
        : AuthoredSize;
    if (!CameraTexture || CameraTexture->SizeX != Size.X || CameraTexture->SizeY != Size.Y)
    {
        ReleaseCapture();
        CameraTexture = NewObject<UTextureRenderTarget2D>(this);
        CameraTexture->ClearColor = FLinearColor::Black;
        CameraTexture->AddressX = TA_Wrap;
        CameraTexture->AddressY = TA_Wrap;
        CameraTexture->InitCustomFormat(Size.X, Size.Y, PF_B8G8R8A8, false);
        CameraTexture->UpdateResourceImmediate(true);
    }
    if (!Capture)
    {
        Capture = NewObject<USceneCaptureComponent2D>(GetOwner());
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->bAlwaysPersistRenderingState = true;
        Capture->FOVAngle = FieldOfViewDegrees;
        Capture->CaptureSource = SCS_FinalColorLDR;
        // The main view already applies the gamma ramp to the screen itself.
        Capture->ShowFlags.SetPostProcessMaterial(false);
        Capture->ShowFlags.SetMotionBlur(false);
        Capture->RegisterComponent();
    }
    // Shadows are most of the cost of a moving picture.
    Capture->ShowFlags.SetDynamicShadows(!bContinuous);
    Capture->TextureTarget = CameraTexture;
    Capture->SetWorldLocationAndRotation(Camera.GetLocation(), Camera.GetRotation());
    Capture->HiddenActors.Reset();
    if (AActor* Body = GetLevel()->FindImportedSecurityCamera(SelectedCamera)) Capture->HiddenActors.Add(Body);
    ExposuresLeft = FMath::Max(ExposuresLeft, bContinuous ? 1 : StillExposures);
}

void URedFactionSecurityMonitorComponent::ReleaseCapture()
{
    if (Capture) Capture->DestroyComponent();
    Capture = nullptr;
    ExposuresLeft = 0;
}

UTexture* URedFactionSecurityMonitorComponent::GetPicture() const
{
    return bShowsCamera ? static_cast<UTexture*>(CameraTexture.Get()) : static_cast<UTexture*>(PixelTexture.Get());
}

FVector URedFactionSecurityMonitorComponent::GetScreenDirection() const
{
    const auto* Screen = Cast<ARedFactionImportedMeshActor>(GetOwner());
    if (!Screen) return FVector::ZeroVector;
    FVector Direction = FVector::ZeroVector;
    for (const FRedFactionMeshSection& Section : Screen->GetDecodedVisualSections())
    {
        if (!RedFactionSecurityMonitorPrivate::IsScreenSection(Section)) continue;
        for (const FVector& Normal : Section.Normals) Direction += Normal;
    }
    return Screen->ProceduralMeshComponent->GetComponentTransform().TransformVectorNoScale(Direction).GetSafeNormal();
}

void URedFactionSecurityMonitorComponent::BindScreenMaterials()
{
    using namespace RedFactionSecurityMonitorPrivate;
    const auto* Screen = Cast<ARedFactionImportedMeshActor>(GetOwner());
    UTexture* Picture = GetPicture();
    if (!Screen || !Picture) return;
    int32 ScreenIndex = 0;
    const TArray<FRedFactionMeshSection>& Sections = Screen->GetDecodedVisualSections();
    for (int32 Section = 0; Section < Sections.Num(); ++Section)
    {
        if (!IsScreenSection(Sections[Section])) continue;
        UMaterialInterface* Current = Screen->ProceduralMeshComponent->GetMaterial(Section);
        if (!Current) continue;
        if (ScreenMaterials.Num() <= ScreenIndex) ScreenMaterials.SetNum(ScreenIndex + 1);
        TObjectPtr<UMaterialInstanceDynamic>& Material = ScreenMaterials[ScreenIndex++];
        // Pipeline changes and mesh rebuilds put the shared placeholder back.
        if (!Material || Current != Material)
        {
            auto* Source = Cast<UMaterialInstanceDynamic>(Current);
            Material = UMaterialInstanceDynamic::Create(Source && Source->Parent ? Source->Parent.Get() : Current, this);
            if (!Material) continue;
            if (Source) Material->CopyParameterOverrides(Source);
            Material->SetVectorParameterValue(TEXT("PreviewTint"), FLinearColor::White);
            Material->SetScalarParameterValue(TEXT("PreviewVertexColorStrength"), 0.0f);
            Material->SetScalarParameterValue(TEXT("PreviewPBREnabled"), 0.0f);
            Material->SetScalarParameterValue(TEXT("PreviewSourceSelfIlluminationStrength"), SelfIllumination);
            Screen->ProceduralMeshComponent->SetMaterial(Section, Material);
        }
        UTexture* Shown = nullptr;
        if (Material->GetTextureParameterValue(FName(TEXT("PreviewTexture")), Shown) && Shown == Picture) continue;
        for (const TCHAR* Parameter : {TEXT("PreviewTexture"), TEXT("PreviewSecondaryTexture"), TEXT("SlateUI")})
            Material->SetTextureParameterValue(Parameter, Picture);
    }
}

void URedFactionSecurityMonitorComponent::TickComponent(
    const float DeltaTime, const ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
    using namespace RedFactionSecurityMonitorPrivate;
    Super::TickComponent(DeltaTime, TickType, TickFunction);
    const auto* Screen = Cast<ARedFactionImportedMeshActor>(GetOwner());
    const ARedFactionImportedLevelActor* Level = GetLevel();
    if (!Screen || !Level || Screen->IsClutterDestroyed())
    {
        ReleaseCapture();
        return;
    }
    if (Level->IsImportedWorldPaused()) return;

    const bool bUnreal = URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) ==
        ERedFactionGraphicsPipeline::Unreal;
    if (bUnreal != bUnrealGraphics)
    {
        bUnrealGraphics = bUnreal;
        bPictureTaken = false;
    }
    AdvanceCamera(DeltaTime);
    if (!FApp::CanEverRender()) return;

    SecondsUntilNextFrame -= DeltaTime;
    const APlayerCameraManager* View = UGameplayStatics::GetPlayerCameraManager(this, 0);
    // Counts the player's own view only, so facing mirrors do not feed each other.
    if (SecondsUntilNextFrame <= 0.0f && View && Screen->ProceduralMeshComponent->WasRecentlyRendered(0.2f))
    {
        SecondsUntilNextFrame = FrameSeconds;
        Present(View->GetCameraLocation(), View->GetActorForwardVector());
    }
    if (Capture)
    {
        SecondsUntilNextExposure -= DeltaTime;
        if (ExposuresLeft > 0)
        {
            if (bContinuous || SecondsUntilNextExposure <= 0.0f)
            {
                SecondsUntilNextExposure = ExposureSeconds;
                --ExposuresLeft;
                if (auto* Poses = GetWorld()->GetSubsystem<URedFactionPoseUploadSubsystem>())
                {
                    Poses->DrawEverythingFor(0.5f);
                }
                if (auto* Rooms = GetWorld()->GetSubsystem<URedFactionRoomVisibilitySubsystem>())
                {
                    Rooms->DrawAllLampsFor(0.5f);
                }
                Capture->CaptureSceneDeferred();
            }
        }
        else if (!bContinuous)
        {
            ReleaseCapture(); // Its view state is large; a still picture no longer needs it.
        }
    }
    BindScreenMaterials();
}

void URedFactionSecurityMonitorComponent::OnUnregister()
{
    ReleaseCapture();
    Super::OnUnregister();
}
