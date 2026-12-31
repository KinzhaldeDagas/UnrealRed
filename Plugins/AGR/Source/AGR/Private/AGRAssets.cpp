#include "AGRAssets.h"
#include "AGRBenchmark.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FAGRModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/AGR"), FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("AGR"))->GetBaseDir(), TEXT("Shaders")));
		AGRBenchmark::Register();
	}
	virtual void ShutdownModule() override { AGRBenchmark::Unregister(); }
};
IMPLEMENT_MODULE(FAGRModule, AGR)

AAGRComparisonActor::AAGRComparisonActor()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Before = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Before"));
	After = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("After"));
	Before->SetupAttachment(RootComponent);
	After->SetupAttachment(RootComponent);
	After->ComponentTags.Add(TEXT("AGRUnmanaged"));
}

void AAGRComparisonActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	Refresh();
}

void AAGRComparisonActor::Show(UAGRReconstruction* InReconstruction, EAGRView InView, bool bInFlat)
{
	Reconstruction = InReconstruction;
	View = InView;
	bFlat = bInFlat;
	Refresh();
}

void AAGRComparisonActor::Refresh()
{
	Before->SetStaticMesh(Reconstruction ? Reconstruction->Source : nullptr);
	After->SetStaticMesh(Reconstruction ? Reconstruction->Mesh : nullptr);
	if (!Reconstruction || !Reconstruction->Source || !Reconstruction->Mesh)
		return;
	for (int32 I = 0; I < Reconstruction->Surfaces.Num(); I++)
		After->SetMaterial(I, bFlat || !Reconstruction->Surfaces[I].Displaced ? Reconstruction->Surfaces[I].Shading : Reconstruction->Surfaces[I].Displaced);
	const bool bBoth = View == EAGRView::SideBySide;
	const double Shift = bBoth ? Reconstruction->Source->GetBoundingBox().GetSize().Y * .55 : 0;
	Before->SetRelativeLocation(FVector(0, -Shift, 0));
	After->SetRelativeLocation(FVector(0, Shift, 0));
	const bool bBefore = bBoth || View == EAGRView::Original, bAfter = bBoth || View == EAGRView::Reconstructed;
	Before->SetVisibility(bBefore);
	After->SetVisibility(bAfter);
	Before->SetCollisionEnabled(bBefore ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	After->SetCollisionEnabled(bAfter ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
}
