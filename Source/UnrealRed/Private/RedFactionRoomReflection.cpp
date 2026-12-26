#include "RedFactionRoomReflection.h"

#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTargetCube.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionSurfaceDetail.h"
#include "GenerateMips.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "TextureResource.h"

bool URedFactionRoomReflectionSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionRoomReflectionSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionRoomReflectionSubsystem, STATGROUP_Tickables);
}

bool URedFactionRoomReflectionSubsystem::IsDue(const double SecondsSince, const double DistanceCentimeters)
{
    return SecondsSince >= LongestSeconds || (SecondsSince >= ShortestSeconds && DistanceCentimeters >= StepCentimeters);
}

FRotator URedFactionRoomReflectionSubsystem::GetFaceRotation(const int32 Face)
{
    const FVector Up = Face == CubeFace_PosY ? -FVector::ZAxisVector : Face == CubeFace_NegY ? FVector::ZAxisVector : FVector::YAxisVector;
    const FVector Axis = Face < 2 ? FVector::XAxisVector : Face < 4 ? FVector::YAxisVector : FVector::ZAxisVector;
    return FRotationMatrix::MakeFromXZ(Face % 2 == 0 ? Axis : -Axis, Up).Rotator();
}

bool URedFactionRoomReflectionSubsystem::CreateCamera()
{
    if (Camera.IsValid()) return true;
    const UTextureRenderTargetCube* Room = GetRedFactionRoomReflection();
    FActorSpawnParameters Parameters;
    Parameters.ObjectFlags |= RF_Transient;
    AActor* Holder = Room ? GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters) : nullptr;
    if (!Holder) return false;
    USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>(Holder);
    UTextureRenderTarget2D* Side = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
    Side->ClearColor = FLinearColor::Black;
    Side->InitCustomFormat(Room->SizeX, Room->SizeX, Room->GetFormat(), true);
    Holder->SetRootComponent(Capture);
    Capture->SetMobility(EComponentMobility::Movable);
    Capture->TextureTarget = Side;
    Capture->FOVAngle = 90.0f;
    Capture->bCaptureEveryFrame = false;
    Capture->bCaptureOnMovement = false;
    Capture->bAlwaysPersistRenderingState = false;
    Capture->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDRNoAlpha;
    Capture->RegisterComponent();
    // Registering resets the flags, so they come after it.
    // The room carries its light in its own surfaces, so the picture needs
    // none of the costly passes.
    FEngineShowFlags& Show = Capture->ShowFlags;
    Show.SetDirectLighting(false);
    Show.SetSkyLighting(false);
    Show.SetDynamicShadows(false);
    Show.SetGlobalIllumination(false);
    Show.SetLumenGlobalIllumination(false);
    Show.SetLumenReflections(false);
    Show.SetReflectionEnvironment(false);
    Show.SetScreenSpaceReflections(false);
    Show.SetAmbientOcclusion(false);
    Show.SetScreenSpaceAO(false);
    Show.SetDistanceFieldAO(false);
    Show.SetFog(false);
    Show.SetVolumetricFog(false);
    Show.SetTranslucency(false);
    Show.SetPostProcessing(false);
    Show.SetAntiAliasing(false);
    Show.SetTemporalAA(false);
    Show.SetMotionBlur(false);
    Show.SetBloom(false);
    Show.SetPointLights(false);
    Show.SetSpotLights(false);
    Show.SetRectLights(false);
    Show.SetDirectionalLights(false);
    Camera = Capture;
    return true;
}

namespace
{
    // Puts a finished side into the cube; the last one also renews its blurred versions.
    void CopyRoomSide(UTextureRenderTarget2D* Side, UTextureRenderTargetCube* Room, const int32 Face)
    {
        FTextureRenderTargetResource* From = Side ? Side->GameThread_GetRenderTargetResource() : nullptr;
        FTextureRenderTargetResource* To = Room ? Room->GameThread_GetRenderTargetResource() : nullptr;
        if (!From || !To) return;
        ENQUEUE_RENDER_COMMAND(RedFactionRoomSide)([From, To, Face](FRHICommandListImmediate& Commands)
        {
            if (!From->TextureRHI || !To->TextureRHI) return;
            FRDGBuilder Graph(Commands);
            FRDGTextureRef Source = RegisterExternalTexture(Graph, From->TextureRHI, TEXT("RedFactionRoomSide"));
            FRDGTextureRef Target = RegisterExternalTexture(Graph, To->TextureRHI, TEXT("RedFactionRoom"));
            FRHICopyTextureInfo Copy;
            Copy.DestSliceIndex = Face;
            AddCopyTexturePass(Graph, Source, Target, Copy);
            if (Face == CubeFace_NegZ)
                FGenerateMips::Execute(Graph, GMaxRHIFeatureLevel, Target, FGenerateMipsParams{SF_Bilinear, AM_Clamp, AM_Clamp});
            Graph.Execute();
        });
    }
}

void URedFactionRoomReflectionSubsystem::Tick(const float DeltaTime)
{
    Super::Tick(DeltaTime);
    UWorld* World = GetWorld();
    if (World->GetNetMode() == NM_DedicatedServer ||
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) != ERedFactionGraphicsPipeline::Unreal ||
        !URedFactionGraphicsPipelineSubsystem::IsPBREnabledFor(ERedFactionGraphicsPipeline::Unreal)) return;
    const APlayerController* Player = World->GetFirstPlayerController();
    if (!Player || !Player->IsLocalController()) return;
    FVector Eye;
    FRotator View;
    Player->GetPlayerViewPoint(Eye, View);
    if (Face != INDEX_NONE)
    {
        if (--Wait > 0) return;
        if (!Camera.IsValid()) { Face = INDEX_NONE; return; }
        // Taken when the last frames were drawn.
        CopyRoomSide(Camera->TextureTarget, GetRedFactionRoomReflection(), Face);
        if (++Face == CubeFace_MAX) { Face = INDEX_NONE; ++Captures; return; }
    }
    else
    {
        const double Now = World->GetRealTimeSeconds();
        if (!IsDue(Now - LastSeconds, FVector::Dist(Eye, LastPlace))) return;
        bool bLevelReady = false;
        for (TActorIterator<ARedFactionImportedLevelActor> It(World); It; ++It) bLevelReady |= It->IsImportedRuntimeGeometryPublished();
        if (!bLevelReady || !CreateCamera()) return;
        LastPlace = Eye;
        LastSeconds = Now;
        Face = CubeFace_PosX;
    }
    Camera->HiddenActors.Reset();
    if (APawn* Pawn = Player->GetPawn()) Camera->HiddenActors.Add(Pawn);
    // All sides are taken from one place, wherever the player is by then.
    Camera->SetWorldLocationAndRotation(LastPlace, GetFaceRotation(Face));
    Camera->CaptureSceneDeferred();
    Wait = FramesPerFace;
}
