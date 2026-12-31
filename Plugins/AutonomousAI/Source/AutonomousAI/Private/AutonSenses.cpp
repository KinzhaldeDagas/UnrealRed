#include "AutonSenses.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectIterator.h"

float AutonSenses::EvaluateSight(const FAutonSightInput& In)
{
	if (In.Distance >= In.MaxDistance || In.Angle > In.HalfFieldOfView || In.Exposure <= 0.0f || In.Acuity <= 0.0f) { return 0.0f; }
	const float Range = 1.0f - FMath::Square(In.Distance / FMath::Max(In.MaxDistance, 1.0f));
	// The edge of the eye sees less, but notices movement.
	const float Edge = FMath::Square(In.Angle / FMath::Max(In.HalfFieldOfView, 1.0f));
	const float Motion = FMath::Clamp(In.TargetSpeed / 400.0f, 0.0f, 1.0f);
	const float Focus = 1.0f - Edge * (0.7f - 0.4f * Motion);
	// Even in the dark something close by is noticed.
	const float Close = FMath::Clamp(1.0f - In.Distance / 300.0f, 0.0f, 1.0f);
	const float Light = FMath::Max(FMath::Clamp(In.Illumination, 0.0f, 1.0f), 0.8f * Close);
	return FMath::Clamp(Range * Focus * FMath::Sqrt(Light) * FMath::Sqrt(FMath::Clamp(In.Exposure, 0.0f, 1.0f)) * In.Acuity * (1.0f + 0.3f * Motion), 0.0f, 1.0f);
}

float AutonSenses::EvaluateHearing(const float Distance, const float Radius, const float Loudness, const int32 WallsBetween, const float AmbientNoise)
{
	const float EffectiveRadius = Radius * FMath::Max(Loudness, 0.0f) * FMath::Pow(0.6f, static_cast<float>(WallsBetween));
	if (EffectiveRadius <= 0.0f || Distance >= EffectiveRadius) { return 0.0f; }
	return FMath::Clamp((1.0f - Distance / EffectiveRadius) - 0.5f * FMath::Clamp(AmbientNoise, 0.0f, 1.0f), 0.0f, 1.0f);
}

float AutonSenses::EstimateIllumination(const UWorld& World, const FVector& Location, const AActor* Ignore)
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AutonLight), false, Ignore);
	auto Blocked = [&](const FVector& Light) { return World.LineTraceTestByChannel(Location, Light, ECC_Visibility, Params); };
	float Total = 0.0f;
	bool bAnyLight = false;
	for (TObjectIterator<ULightComponentBase> It; It; ++It)
	{
		const ULightComponentBase* Light = *It;
		if (Light->GetWorld() != &World || !Light->IsRegistered() || !Light->IsVisible() || !Light->bAffectsWorld) { continue; }
		bAnyLight = true;
		if (Light->IsA<USkyLightComponent>()) { Total += 0.15f; }
		else if (const UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(Light))
		{
			if (!Blocked(Location - Sun->GetForwardVector() * 50000.0)) { Total += FMath::Min(Light->Intensity / 5.0f, 1.0f); }
		}
		else if (const ULocalLightComponent* Local = Cast<ULocalLightComponent>(Light))
		{
			const double Distance = FVector::Dist(Local->GetComponentLocation(), Location);
			const float Reach = FMath::Max(Local->AttenuationRadius, 1.0f);
			if (Distance < Reach && Local->AffectsBounds(FBoxSphereBounds(Location, FVector(10.0), 10.0)) && !Blocked(Local->GetComponentLocation())) { Total += FMath::Square(1.0f - static_cast<float>(Distance) / Reach) * 1.5f; }
		}
		if (Total >= 1.0f) { return 1.0f; }
	}
	// A level without light actors is lit some other way; do not blind everybody.
	return bAnyLight ? FMath::Clamp(Total, 0.0f, 1.0f) : 1.0f;
}

bool FAutonSightCache::IsVisible(const UWorld& World, const FVector& From, const FVector& To, const AActor* IgnoreA, const AActor* IgnoreB)
{
	auto Snap = [](const FVector& Point) { return FIntVector(FMath::RoundToInt32(Point.X / 25.0), FMath::RoundToInt32(Point.Y / 25.0), FMath::RoundToInt32(Point.Z / 25.0)); };
	FKey Key{ Snap(From), Snap(To) };
	// Sight works both ways, so A to B and B to A share a result.
	auto Order = [](const FIntVector& A, const FIntVector& B) { return A.X != B.X ? A.X < B.X : A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z; };
	if (Order(Key.B, Key.A)) { Swap(Key.A, Key.B); }
	const double Now = World.GetTimeSeconds();
	if (const FEntry* Found = Entries.Find(Key); Found && Found->Expires > Now) { ++Hits; return Found->bVisible; }
	++Misses;
	if (Entries.Num() > 4096) { Entries.Reset(); }
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AutonSight), false, IgnoreA);
	if (IgnoreB) { Params.AddIgnoredActor(IgnoreB); }
	const bool bVisible = !World.LineTraceTestByChannel(From, To, ECC_Visibility, Params);
	Entries.Add(Key, { Now + 0.25, bVisible });
	return bVisible;
}

float AutonSenses::EstimateExposure(const UWorld& World, const FVector& Eye, const AActor& Target, const AActor* Ignore, FAutonSightCache& Cache)
{
	FVector Center, Extent;
	Target.GetActorBounds(true, Center, Extent);
	const FVector Side = FVector::CrossProduct((Center - Eye).GetSafeNormal(), FVector::UpVector).GetSafeNormal() * FMath::Min(Extent.X, Extent.Y) * 0.8;
	const FVector Points[] = { Center, Center + FVector(0, 0, Extent.Z * 0.85), Center - FVector(0, 0, Extent.Z * 0.7), Center + Side, Center - Side };
	int32 Visible = 0;
	for (const FVector& Point : Points) { Visible += Cache.IsVisible(World, Eye, Point, Ignore, &Target) ? 1 : 0; }
	return static_cast<float>(Visible) / UE_ARRAY_COUNT(Points);
}

int32 AutonSenses::CountWalls(const UWorld& World, const FVector& From, const FVector& To, const AActor* Ignore)
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AutonSound), false, Ignore);
	FVector Start = From;
	const FVector Direction = (To - From).GetSafeNormal();
	for (int32 Walls = 0; Walls < 4; ++Walls)
	{
		FHitResult Hit;
		if (!World.LineTraceSingleByChannel(Hit, Start, To, ECC_Visibility, Params)) { return Walls; }
		if (Hit.GetComponent()) { Params.AddIgnoredComponent(Hit.GetComponent()); }
		Start = Hit.ImpactPoint + Direction;
	}
	return 4;
}
