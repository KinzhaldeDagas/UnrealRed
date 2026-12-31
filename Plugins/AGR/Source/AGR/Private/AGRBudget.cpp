#include "AGRBudget.h"
#include "AGRAssets.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicRHI.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "UObject/UObjectIterator.h"

TArray<bool> UAGRBudgetSubsystem::Choose(const TArray<FAGRCandidate>& Candidates, int32 MaxComponents, int64 MaxBytes, float MinPixels)
{
	TArray<int32> Order;
	for (int32 I = 0; I < Candidates.Num(); I++)
		Order.Add(I);
	auto Worth = [&](int32 I) { return Candidates[I].Pixels * (Candidates[I].bWasDisplaced ? 1.25f : 1.f); };
	Order.StableSort([&](int32 A, int32 B) { return Worth(A) > Worth(B); });
	TArray<bool> Out;
	Out.Init(false, Candidates.Num());
	TSet<uint32> Paid;
	int64 Bytes = 0;
	int32 Count = 0;
	for (int32 I : Order)
	{
		const FAGRCandidate& C = Candidates[I];
		if (Count >= MaxComponents || Worth(I) < MinPixels)
			break;
		const int64 Extra = Paid.Contains(C.Group) ? 0 : C.Bytes;
		if (Bytes + Extra > MaxBytes)
			continue;
		Paid.Add(C.Group);
		Bytes += Extra;
		Count++;
		Out[I] = true;
	}
	return Out;
}

void UAGRBudgetSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	const UAGRSettings* Settings = GetDefault<UAGRSettings>();
	if (Settings->TargetGpuMs > 0)
		SmoothedGpuMs = FMath::Lerp(SmoothedGpuMs, FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()), .05f);
	Wait -= DeltaTime;
	if (Wait > 0 || !Settings->bManageBudget)
		return;
	Wait = .5f;
	Review();
	Pace();
}

void UAGRBudgetSubsystem::Review()
{
	const APlayerController* Player = GetWorld()->GetFirstPlayerController();
	if (!Player || !Player->PlayerCameraManager)
		return;
	const FVector Eye = Player->PlayerCameraManager->GetCameraLocation();
	int32 Width = 0, Height = 0;
	Player->GetViewportSize(Width, Height);
	// Pixels per centimetre at one centimetre. The field of view is horizontal.
	const float Lens = Width * .5f / FMath::Tan(FMath::DegreesToRadians(Player->PlayerCameraManager->GetFOVAngle() * .5f));
	const UAGRSettings* Settings = GetDefault<UAGRSettings>();
	TArray<FAGRCandidate> Candidates;
	TArray<UStaticMeshComponent*> Components;
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		UStaticMeshComponent* C = *It;
		if (C->GetWorld() != GetWorld() || !C->IsRegistered() || !C->GetStaticMesh() || C->ComponentHasTag(TEXT("AGRUnmanaged")))
			continue;
		const UAGRMeshData* Data = Cast<UAGRMeshData>(C->GetStaticMesh()->GetAssetUserDataOfClass(UAGRMeshData::StaticClass()));
		if (!Data || !Data->Reconstruction || Data->Reconstruction->LargestDisplacementCm <= 0)
			continue;
		const FBoxSphereBounds& B = C->Bounds;
		const double Distance = FMath::Max(10., FMath::Sqrt(FBox(B.Origin - B.BoxExtent, B.Origin + B.BoxExtent).ComputeSquaredDistanceToPoint(Eye)));
		FAGRCandidate& Candidate = Candidates.AddDefaulted_GetRef();
		Candidate.Pixels = Data->Reconstruction->LargestDisplacementCm * C->GetComponentScale().GetAbsMax() * Lens / Distance;
		Candidate.Bytes = Data->Reconstruction->TextureBytes;
		Candidate.Group = Data->Reconstruction->GetUniqueID();
		const bool* Was = State.Find(C);
		Candidate.bWasDisplaced = !Was || *Was;
		Components.Add(C);
	}
	const TArray<bool> Chosen = Choose(Candidates, Settings->MaxDisplacedComponents, int64(Settings->MaxDisplacedTextureMB * 1048576), Settings->MinDisplacementPixels);
	NumDisplaced = NumFlat = 0;
	for (auto It = State.CreateIterator(); It; ++It)
		if (!It.Key().IsValid())
			It.RemoveCurrent();
	for (int32 I = 0; I < Components.Num(); I++)
	{
		(Chosen[I] ? NumDisplaced : NumFlat)++;
		if (Candidates[I].bWasDisplaced == Chosen[I])
			continue;
		State.Add(Components[I], Chosen[I]);
		const UAGRMeshData* Data = Cast<UAGRMeshData>(Components[I]->GetStaticMesh()->GetAssetUserDataOfClass(UAGRMeshData::StaticClass()));
		const auto& Surfaces = Data->Reconstruction->Surfaces;
		for (int32 S = 0; S < Surfaces.Num(); S++)
		{
			// Only swap our own materials. Whatever a game put there stays.
			UMaterialInterface* From = Chosen[I] ? Surfaces[S].Shading : Surfaces[S].Displaced;
			UMaterialInterface* To = Chosen[I] ? Surfaces[S].Displaced : Surfaces[S].Shading;
			if (To && Components[I]->GetMaterial(S) == From)
				Components[I]->SetMaterial(S, To);
		}
	}
}

void UAGRBudgetSubsystem::Pace()
{
	const UAGRSettings* Settings = GetDefault<UAGRSettings>();
	IConsoleVariable* Dicing = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.DicingRate"));
	if (Settings->TargetGpuMs <= 0 || !Dicing || SmoothedGpuMs <= 0)
		return;
	if (OriginalDicing <= 0)
		OriginalDicing = Dicing->GetFloat();
	const float Now = Dicing->GetFloat();
	float Next = Now;
	if (SmoothedGpuMs > Settings->TargetGpuMs * 1.05f)
		Next = FMath::Min(Now * 1.15f, FMath::Max(Settings->MaxDicingRate, OriginalDicing));
	else if (SmoothedGpuMs < Settings->TargetGpuMs * .85f)
		Next = FMath::Max(Now / 1.1f, OriginalDicing);
	if (!FMath::IsNearlyEqual(Next, Now))
		Dicing->Set(Next, ECVF_SetByGameOverride);
}

void UAGRBudgetSubsystem::Deinitialize()
{
	if (OriginalDicing > 0)
		if (IConsoleVariable* Dicing = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.DicingRate")))
			Dicing->Set(OriginalDicing, ECVF_SetByGameOverride);
	Super::Deinitialize();
}
