#include "RedFactionImportedLevelActor.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionUnrealGeoProjection.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/PointLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "RenderingThread.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealGeoLightingPixelsTest,
    "UnrealRed.UnrealGeo.Rendering.LightingPixels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FUnrealGeoLightingPixelsTest::RunTest(const FString& Parameters)
{
    FString InstallRoot,Error;
    if (!FParse::Value(FCommandLine::Get(),TEXT("RFInstallDir="),InstallRoot))
    { AddError(TEXT("LightingPixels requires the selected RF install.")); return false; }
    struct FFixture
    {
        UGameInstance* Instance=nullptr; UWorld* World=nullptr;
        ~FFixture()
        {
            if (World) World->EndPlay(EEndPlayReason::Quit);
            if (Instance) Instance->Shutdown();
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World); World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr); GEngine->DestroyWorldContext(World);
            }
        }
    } F;
    F.Instance=NewObject<UGameInstance>(GEngine);
    F.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits))); F.World=F.Instance->GetWorld();
    if (!F.World || !F.Instance->GetSubsystem<URedFactionInstallSubsystem>()->SetRuntimeInstallRootOverride(InstallRoot,Error))
    { AddError(Error); return false; }
    F.World->InitializeActorsForPlay(FURL()); F.World->BeginPlay(); F.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Level=F.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->SetActorTickEnabled(false); Level->GraphicsPipeline=ERedFactionGraphicsPipeline::Unreal;
    Level->UnrealGeoDestructionPipeline=EUnrealGeoDestructionPipeline::Unreal;
    Level->bBuildNavMeshOnImport=false; Level->bCreateCollision=false;
    Level->bApplyImportedEnvironmentLighting=false; Level->bEnableUnrealGeoImpactLighting=false;
    Level->MaxGeomodDebrisPieces=0; Level->bPersistUnrealGeoDebris=false;
    Level->bEnableGeomod=true; Level->bEnableUnrealGeo=true;
    Level->ImportedLevel.LogicalFileName=TEXT("geomod_lighting_fixture.rfl");
    Level->ImportedLevel.LevelProperties.bIsValid=true;
    Level->ImportedLevel.LevelProperties.Hardness=1;
    Level->ImportedLevel.LevelProperties.GeomodTexture=TEXT("rck_canyon_rock03.tga");
    Level->ImportedLevel.BoundsMin=FVector(-2000); Level->ImportedLevel.BoundsMax=FVector(2000);
    auto& Room=Level->ImportedLevel.Rooms.AddDefaulted_GetRef(); Room.RoomId=10; Room.RoomIndex=0;
    Room.BoundsMin=FVector(-2000); Room.BoundsMax=FVector(2000); Room.Center=FVector::ZeroVector;
    FRedFactionMeshSection Floor;
    Floor.TextureName=TEXT("rck_canyon_rock03.tga"); Floor.SourceRoomIndex=0; Floor.SourceRoomId=10;
    Floor.Positions={{-900,-900,0},{900,-900,0},{900,900,0},{-900,900,0}};
    Floor.Indices={0,2,1,0,3,2}; Floor.Normals.Init(FVector::UpVector,4);
    for (const auto& P : Floor.Positions) Floor.UV0.Add(BuildRedFactionGeomodDominantAxisUv(P,FVector::UpVector,256,256));
    Floor.VertexColors.Init(FLinearColor::White,4); Floor.TriangleSourceFaceIndices={100,100};
    Floor.TriangleSourceNormals.Init(FVector::UpVector,2); Floor.TrianglePortalValues.Init(0,2);
    Floor.TriangleProvenance.Init(ERedFactionSurfaceProvenance::OriginalWorld,2);
    Level->ImportedMeshSections={Floor}; Level->ImportedBaseMeshSections={Floor};
    if (!BuildRedFactionUnrealGeoTopologySnapshot(Level->ImportedMeshSections,Level->UnrealGeoChunkSize,1,Level->UnrealGeoTopologySnapshot,Error) ||
        !Level->RebuildImportedMesh(Error)) { AddError(Error); return false; }
    Level->ImportedBaseUnrealGeoTopologySnapshot=Level->UnrealGeoTopologySnapshot;
    const auto Outcome=Level->ApplyGeomodSphereDamageDetailed(FVector::ZeroVector,280,0,10,Error);
    if (!TestTrue(TEXT("Real directionless weapon cutter commits terrain"),Outcome.bRetailAdmissionSucceeded && !Level->UnrealGeoOperationHistory.IsEmpty() && Level->UnrealGeoOperationHistory[0].bTerrainMutated))
    { AddError(Error); return false; }
    TestTrue(TEXT("Ordinary weapon cut preserves zero direction"),Level->UnrealGeoOperationHistory[0].WorldDirection.IsNearlyZero());
    TestFalse(TEXT("Directionless commit retains real removed-boundary openings"),Level->UnrealGeoApertureOpenings.IsEmpty());
    for (int32 S=0;S<Level->ImportedMeshSections.Num();++S)
    {
        const auto& Source=Level->ImportedMeshSections[S];
        if (!Source.bUnrealGeoInteriorSurface) continue;
        const auto* Render=Level->ProceduralMeshComponent->GetProcMeshSection(S);
        if (!TestNotNull(TEXT("Generated lining is submitted"),Render)) return false;
        for (int32 I=0;I+2<int32(Render->ProcIndexBuffer.Num());I+=3)
        {
            const auto& A=Render->ProcVertexBuffer[Render->ProcIndexBuffer[I]];
            const auto& B=Render->ProcVertexBuffer[Render->ProcIndexBuffer[I+1]];
            const auto& C=Render->ProcVertexBuffer[Render->ProcIndexBuffer[I+2]];
            TestTrue(TEXT("Submitted clockwise front face retains cavity-facing normal"),
                FVector::DotProduct(FVector::CrossProduct(B.Position-A.Position,C.Position-A.Position),A.Normal)<0);
        }
        TestEqual(TEXT("Render adaptation preserves source vertex count"),int32(Render->ProcVertexBuffer.Num()),Source.Positions.Num());
    }
    auto* LightActor=F.World->SpawnActor<APointLight>(); auto* Light=LightActor->PointLightComponent.Get();
    Light->SetMobility(EComponentMobility::Movable); LightActor->SetActorLocation(FVector(0,0,80));
    Light->SetIntensityUnits(ELightUnits::Lumens); Light->SetIntensity(12000); Light->SetAttenuationRadius(1600);
    Light->SetUseInverseSquaredFalloff(true); Light->SetCastShadows(true);
    auto* CaptureActor=F.World->SpawnActor<ASceneCapture2D>(); auto* Capture=CaptureActor->GetCaptureComponent2D();
    Capture->bCaptureEveryFrame=false; Capture->bCaptureOnMovement=false; Capture->FOVAngle=70;
    Capture->CaptureSource=SCS_FinalColorLDR;
    Capture->ShowFlags.SetTemporalAA(false); Capture->ShowFlags.SetAntiAliasing(false);
    Capture->ShowFlags.SetFog(false); Capture->ShowFlags.SetAtmosphere(false);
    Capture->ShowFlags.SetGlobalIllumination(false); Capture->ShowFlags.SetAmbientOcclusion(false);
    Capture->PostProcessSettings.bOverride_AutoExposureMethod=true; Capture->PostProcessSettings.AutoExposureMethod=AEM_Manual;
    Capture->PostProcessSettings.bOverride_AutoExposureBias=true; Capture->PostProcessSettings.AutoExposureBias=-6;
    Capture->PostProcessSettings.bOverride_BloomIntensity=true; Capture->PostProcessSettings.BloomIntensity=0;
    Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure=true;
    Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure=false;
    auto* Target=NewObject<UTextureRenderTarget2D>(); Target->ClearColor=FLinearColor::Black;
    Target->InitCustomFormat(512,512,PF_B8G8R8A8,false); Target->UpdateResourceImmediate(true); Capture->TextureTarget=Target;
    const FString Dir=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("Verification/GeomodLighting20261027"));
    IFileManager::Get().MakeDirectory(*Dir,true);
    FVector MeanColor=FVector::ZeroVector;
    const auto Render=[&](const FString& Name,const FVector& Eye,const FVector& Aim)->double
    {
        CaptureActor->SetActorLocationAndRotation(Eye,(Aim-Eye).Rotation());
        F.World->SendAllEndOfFrameUpdates(); FlushRenderingCommands(); Capture->CaptureScene(); FlushRenderingCommands();
        TArray<FColor> Pixels;
        if (!Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels)) { AddError(TEXT("Metal cut readback failed")); return 0; }
        TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(512,512,MakeArrayView(Pixels),PNG);
        FFileHelper::SaveArrayToFile(PNG,*FPaths::Combine(Dir,Name+TEXT(".png")));
        double Sum=0; int32 Count=0; MeanColor=FVector::ZeroVector;
        for (int32 Y=208;Y<304;++Y) for (int32 X=208;X<304;++X)
        { const auto& P=Pixels[Y*512+X]; Sum+=(P.R+P.G+P.B)/3.0; MeanColor+=FVector(P.R,P.G,P.B); ++Count; }
        MeanColor/=Count;
        return Sum/Count;
    };
    const FVector Eyes[]={FVector(0,-450,650),FVector(0,-35,-90),FVector(0,-900,1300)};
    const FVector Aims[]={FVector(0,0,-100),FVector(50,100,-180),FVector(0,0,-100)};
    for (int32 I=0;I<3;++I)
    {
        Light->SetVisibility(false); const double Dark=Render(FString::Printf(TEXT("view_%d_scene_dark"),I),Eyes[I],Aims[I]);
        Light->SetVisibility(true); const double Lit=Render(FString::Printf(TEXT("view_%d_scene_lit"),I),Eyes[I],Aims[I]);
        UE_LOG(LogTemp,Display,TEXT("RF_GEOMOD_LIGHT_PIXELS view=%d dark=%.4f lit=%.4f"),I,Dark,Lit);
        TestTrue(TEXT("Committed lining reacts to a real scene light from above and inside"),Lit>Dark+8);
    }
    Light->SetLightColor(FLinearColor::Red,false); Render(TEXT("inside_red_scene_light"),Eyes[1],Aims[1]);
    TestTrue(TEXT("Lining receives red scene-light energy"),MeanColor.X>MeanColor.Z+8);
    Light->SetLightColor(FLinearColor::Blue,false); Render(TEXT("inside_blue_scene_light"),Eyes[1],Aims[1]);
    TestTrue(TEXT("Lining reacts to changed scene-light color"),MeanColor.Z>MeanColor.X+8);
    Light->SetLightColor(FLinearColor::White,false);
    Light->SetVisibility(false); Level->bApplyImportedEnvironmentLighting=true;
    Level->RefreshUnrealGeoApertureLights();
    TestTrue(TEXT("Directionless explosion receives persistent aperture transport"),Level->UnrealGeoApertureLightComponents.Num()>0);
    for (int32 I=0;I<2;++I)
    {
        const double Lit=Render(FString::Printf(TEXT("view_%d_aperture"),I),Eyes[I],Aims[I]);
        TestTrue(TEXT("Persistent aperture lights actual lining without transient impact or scene light"),Lit>8);
        UE_LOG(LogTemp,Display,TEXT("RF_GEOMOD_APERTURE_PIXELS view=%d lit=%.4f"),I,Lit);
    }
    const auto Openings=Level->UnrealGeoApertureOpenings;
    const auto History=Level->UnrealGeoOperationHistory;
    Level->GraphicsPipeline=ERedFactionGraphicsPipeline::Original; Level->RefreshUnrealGeoApertureLights();
    TestTrue(TEXT("Original removes host-only transport"),Level->UnrealGeoApertureLightComponents.IsEmpty());
    Level->GraphicsPipeline=ERedFactionGraphicsPipeline::Unreal; Level->RefreshUnrealGeoApertureLights();
    TestTrue(TEXT("Switching back restores directionless transport"),Level->UnrealGeoApertureLightComponents.Num()>0);
    Level->bApplyImportedEnvironmentLighting=false;
    if (!TestTrue(TEXT("Actual cut replays"),Level->ReplayUnrealGeoOperations(History,Error))) { AddError(Error); return false; }
    TestEqual(TEXT("Replay rebuilds boundary evidence"),Level->UnrealGeoApertureOpenings.Num(),Openings.Num());
    for (int32 I=0;I<FMath::Min(Openings.Num(),Level->UnrealGeoApertureOpenings.Num());++I)
    {
        const auto& A=Openings[I]; const auto& B=Level->UnrealGeoApertureOpenings[I];
        TestTrue(TEXT("Replay preserves opening position and direction"),A.WorldCenter.Equals(B.WorldCenter,0.01) && A.WorldInwardDirection.Equals(B.WorldInwardDirection,0.001));
    }
    auto Corrupt=History; ++Corrupt[0].TopologyHash;
    TestFalse(TEXT("Invalid replay rolls back"),Level->ReplayUnrealGeoOperations(Corrupt,Error));
    TestEqual(TEXT("Rollback preserves committed aperture evidence"),Level->UnrealGeoApertureOpenings.Num(),Openings.Num());
    for (int32 I=0;I<FMath::Min(Openings.Num(),Level->UnrealGeoApertureOpenings.Num());++I)
        TestTrue(TEXT("Rollback restores exact committed opening positions"),Openings[I].WorldCenter.Equals(Level->UnrealGeoApertureOpenings[I].WorldCenter,0.01));
    TestTrue(TEXT("Empty replay restores baseline"),Level->ReplayUnrealGeoOperations({},Error));
    TestTrue(TEXT("Empty replay clears aperture evidence"),Level->UnrealGeoApertureOpenings.IsEmpty());
    Level->ReleaseRuntimeMemory();
    TestTrue(TEXT("Unload releases opening evidence and transport components"),Level->UnrealGeoApertureOpenings.IsEmpty() && Level->UnrealGeoApertureLightComponents.IsEmpty());
    Capture->TextureTarget=nullptr; Target->ReleaseResource(); FlushRenderingCommands();
    return !HasAnyErrors();
}
#endif
