#include "AGRBenchmark.h"
#include "AGRAssets.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ContentStreaming.h"
#include "DynamicRHI.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HighResScreenshot.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "RenderUtils.h"
#include "RHIStats.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Containers/Ticker.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogAGRBenchmark, Log, All);

namespace AGRBenchmark
{
static FTSTicker::FDelegateHandle Handle;

struct FRun
{
	TArray<FString> Paths;
	FString Out;
	int32 Asset = 0, Distance = 0, Step = 0, Frame = -1, Warm = 150, Count = 60;
	TArray<float> Samples, Fresh;
	TMap<FString, TArray<float>> FreshMedians;
	TMap<FString, TArray<float>> Medians; // state -> one median per pass
	TArray<TSharedPtr<FJsonValue>> Rows, Series;
	TWeakObjectPtr<AAGRComparisonActor> Actor;
	TWeakObjectPtr<ACameraActor> Camera;
	TStrongObjectPtr<UAGRReconstruction> Current;
};

// Forwards then backwards, so slow drift hits every state alike.
struct FState { const TCHAR* Name; EAGRView View; bool bFlat; };
static const FState Order[] = {{TEXT("original"), EAGRView::Original, false}, {TEXT("shading"), EAGRView::Reconstructed, true},
	{TEXT("reconstructed"), EAGRView::Reconstructed, false}, {TEXT("reconstructed"), EAGRView::Reconstructed, false},
	{TEXT("shading"), EAGRView::Reconstructed, true}, {TEXT("original"), EAGRView::Original, false}};
// Distance in radii of the mesh, or along the face at arm's length, where depth shows most.
static const struct { const TCHAR* Name; float Radii; } Views[] = {{TEXT("near"), 1.1f}, {TEXT("middle"), 3.f}, {TEXT("far"), 12.f}, {TEXT("grazing"), 0.f}};

static float Median(TArray<float> V)
{
	V.Sort();
	return V.Num() ? V[V.Num() / 2] : 0;
}

static bool Setup(FRun& R, UWorld* World)
{
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// Nothing of the host game belongs in the measurement.
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* C = It->Get();
		if (C->GetPawn()) C->GetPawn()->SetActorHiddenInGame(true);
		if (C->GetHUD()) C->GetHUD()->bShowHUD = false;
	}
	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-28, 62, 0), P);
	Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	Sun->GetLightComponent()->SetIntensity(6);
	ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector::ZeroVector, FRotator::ZeroRotator, P);
	Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	Sky->GetLightComponent()->SourceType = SLS_SpecifiedCubemap;
	Sky->GetLightComponent()->SetCubemap(LoadObject<UTextureCube>(nullptr, TEXT("/Engine/EngineResources/GrayTextureCube.GrayTextureCube")));
	Sky->GetLightComponent()->SetIntensity(1.f);
	R.Actor = World->SpawnActor<AAGRComparisonActor>(FVector::ZeroVector, FRotator::ZeroRotator, P);
	R.Camera = World->SpawnActor<ACameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, P);
	UCameraComponent* C = R.Camera->GetCameraComponent();
	C->bConstrainAspectRatio = false;
	C->SetFieldOfView(60);
	C->PostProcessSettings.bOverride_AutoExposureMethod = true;
	C->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	C->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	C->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
	C->PostProcessSettings.bOverride_AutoExposureBias = true;
	C->PostProcessSettings.AutoExposureBias = 1.7f;
	C->PostProcessSettings.bOverride_MotionBlurAmount = true;
	C->PostProcessSettings.MotionBlurAmount = 0;
	return R.Actor.IsValid() && R.Camera.IsValid();
}

static void Place(FRun& R, UWorld* World)
{
	R.Actor->Show(R.Current.Get(), Order[R.Step].View, Order[R.Step].bFlat);
	const FBoxSphereBounds B = R.Current->Source->GetBounds();
	FVector Eye = B.Origin + FVector(-1, -.55, .32).GetSafeNormal() * B.SphereRadius * Views[R.Distance].Radii, At = B.Origin;
	if (Views[R.Distance].Radii <= 0)
	{
		Eye = B.Origin + FVector(-B.BoxExtent.X - 28, -B.BoxExtent.Y * .8, 0);
		At = B.Origin + FVector(-B.BoxExtent.X, B.BoxExtent.Y * .15, -B.BoxExtent.Z * .15);
	}
	R.Camera->SetActorLocationAndRotation(Eye, (At - Eye).Rotation());
	if (APlayerController* C = World->GetFirstPlayerController()) C->SetViewTarget(R.Camera.Get());
}

static void Finish(FRun& R, bool bGood)
{
	auto Report = MakeShared<FJsonObject>();
	Report->SetStringField(TEXT("gpu"), GRHIAdapterName);
	Report->SetStringField(TEXT("rhi"), FString(GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none")));
	Report->SetBoolField(TEXT("complete"), bGood);
	Report->SetBoolField(TEXT("nanite"), UseNanite(GMaxRHIShaderPlatform));
	Report->SetBoolField(TEXT("tessellation"), UseNaniteTessellation());
	for (const TCHAR* Name : {TEXT("r.Substrate"), TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.ReflectionMethod"), TEXT("r.Shadow.Virtual.Enable"),
		TEXT("r.Nanite.Tessellation"), TEXT("r.Nanite.DicingRate"), TEXT("r.Nanite.MaxPixelsPerEdge"), TEXT("r.ScreenPercentage")})
		if (const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name)) Report->SetNumberField(Name, V->GetFloat());
	if (GEngine && GEngine->GameViewport)
	{
		FVector2D Size;
		GEngine->GameViewport->GetViewportSize(Size);
		Report->SetNumberField(TEXT("width"), Size.X);
		Report->SetNumberField(TEXT("height"), Size.Y);
	}
	Report->SetArrayField(TEXT("views"), R.Rows);
	FString Text;
	FJsonSerializer::Serialize(Report, TJsonWriterFactory<>::Create(&Text));
	FFileHelper::SaveStringToFile(Text, *(R.Out / TEXT("benchmark.json")));
	UE_LOG(LogAGRBenchmark, Display, TEXT("AGR benchmark %s: %d views"), bGood ? TEXT("complete") : TEXT("FAILED"), R.Rows.Num());
	FPlatformMisc::RequestExitWithStatus(false, bGood ? 0 : 1);
}

static bool Tick(FRun& R)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& C : GEngine->GetWorldContexts())
			if (C.WorldType == EWorldType::Game && C.World() && C.World()->HasBegunPlay()) World = C.World();
	if (!World || !World->GetFirstPlayerController()) return true;
	if (!R.Actor.IsValid() && !Setup(R, World)) { Finish(R, false); return false; }
	if (R.Frame < 0)
	{
		if (!R.Current)
		{
			R.Current.Reset(LoadObject<UAGRReconstruction>(nullptr, *R.Paths[R.Asset]));
			if (!R.Current || !R.Current->Source || !R.Current->Mesh)
			{
				UE_LOG(LogAGRBenchmark, Error, TEXT("cannot load %s"), *R.Paths[R.Asset]);
				Finish(R, false);
				return false;
			}
		}
		Place(R, World);
		R.Samples.Reset();
		R.Fresh.Reset();
		// First sight of an asset also has to stream textures and compile.
		// Virtual Shadow Maps redraw a changed object every frame for 100 frames, then cache it.
		// The samples before that show what it costs under a moving light, those after it at rest.
		R.Warm = R.Step == 0 && R.Distance == 0 ? 240 : 150;
	}
	R.Frame++;
	if (R.Frame == R.Warm / 2) IStreamingManager::Get().StreamAllResources(5);
	if (R.Frame > 40 && R.Frame <= 95) R.Fresh.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
	if (R.Frame > R.Warm && R.Frame <= R.Warm + R.Count) R.Samples.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
	const FString Key = FString::Printf(TEXT("%s_%s_%s"), *R.Current->GetName(), Views[R.Distance].Name, Order[R.Step].Name);
	if (R.Frame == R.Warm + R.Count && R.Step < 3) FScreenshotRequest::RequestScreenshot(R.Out / Key + TEXT(".png"), false, false);
	if (R.Frame < R.Warm + R.Count + 6) return true;
	{
		// The course over a pass shows whether it had settled.
		TArray<TSharedPtr<FJsonValue>> Course;
		for (int32 I = 0; I < R.Samples.Num(); I += 6) Course.Add(MakeShared<FJsonValueNumber>(FMath::RoundToFloat(R.Samples[I] * 100) / 100));
		R.Series.Add(MakeShared<FJsonValueArray>(Course));
	}
	R.Medians.FindOrAdd(Order[R.Step].Name).Add(Median(R.Samples));
	R.FreshMedians.FindOrAdd(Order[R.Step].Name).Add(Median(R.Fresh));
	R.Frame = -1;
	if (++R.Step < int32(UE_ARRAY_COUNT(Order))) return true;
	auto Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("asset"), R.Current->GetName());
	Row->SetStringField(TEXT("view"), Views[R.Distance].Name);
	Row->SetArrayField(TEXT("passes"), R.Series);
	R.Series.Reset();
	for (const auto& [Name, V] : R.Medians)
	{
		Row->SetNumberField(Name + TEXT("_ms"), (V[0] + V[1]) / 2);
		Row->SetNumberField(Name + TEXT("_repeat_ms"), FMath::Abs(V[0] - V[1]));
	}
	R.Rows.Add(MakeShared<FJsonValueObject>(Row));
	// The second displaced pass follows the first without a change, so only the first one is fresh.
	for (const auto& [Name, V] : R.FreshMedians) Row->SetNumberField(Name + TEXT("_moving_ms"), V[0]);
	R.Medians.Reset();
	R.FreshMedians.Reset();
	R.Step = 0;
	if (++R.Distance < int32(UE_ARRAY_COUNT(Views))) return true;
	R.Distance = 0;
	R.Current.Reset();
	if (++R.Asset < R.Paths.Num()) return true;
	Finish(R, true);
	return false;
}

void Register()
{
	FString List, Out;
	if (!FParse::Value(FCommandLine::Get(), TEXT("AGRBenchmark="), List, false) || !FParse::Value(FCommandLine::Get(), TEXT("AGROut="), Out)) return;
	auto Run = MakeShared<FRun>();
	List.ParseIntoArray(Run->Paths, TEXT(","));
	Run->Out = Out;
	IFileManager::Get().MakeDirectory(*Out, true);
	if (Run->Paths.Num()) Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(*Run); }));
}

void Unregister()
{
	if (Handle.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Handle);
}
} // namespace AGRBenchmark
