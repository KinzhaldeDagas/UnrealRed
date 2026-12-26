#include "RedFactionImportedLevelActor.h"

#include "RedFactionGraphicsPipeline.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/PlayerController.h"

namespace
{
    // Centimetres. Each lamp gets one shadow ray per pixel. A wider lamp then
    // leaves dots on the held gun whenever the view moves, and more rays cost
    // about 2 ms a frame on an M3 Pro.
    constexpr float MaximumShadowedSourceRadius = 2.0f;
}

// Unreal pipeline: a level has far more lights than can afford shadows, so the
// shadow budget follows the camera onto the lights that shape what it sees.
void ARedFactionImportedLevelActor::UpdateRuntimeShadowSelection()
{
    UWorld* World = GetWorld();
    const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
    if (GraphicsPipeline != ERedFactionGraphicsPipeline::Unreal || !Controller || !Controller->IsLocalController())
    {
        return;
    }
    FVector View;
    FRotator ViewRotation;
    Controller->GetPlayerViewPoint(View, ViewRotation);
    const FVector Forward = ViewRotation.Vector();

    TArray<TPair<double, UPointLightComponent*>> Ranked;
    Ranked.Reserve(RuntimeLightPresentationByIndex.Num());
    for (const auto& Pair : RuntimeLightPresentationByIndex)
    {
        const AActor* LightActor = Pair.Value.LightActor.Get();
        UPointLightComponent* Light = LightActor
            ? LightActor->FindComponentByClass<UPointLightComponent>()
            : nullptr;
        if (!Light)
        {
            continue;
        }
        const FVector ToLight = Light->GetComponentLocation() - View;
        const double Radius = FMath::Max(Light->AttenuationRadius, 1.0f);
        double Score = Light->Intensity * FMath::Square(Radius) /
            (FMath::Square(Radius) + 4.0 * ToLight.SizeSquared());
        // Wholly behind the camera: nothing it lights is likely on screen.
        if (FVector::DotProduct(ToLight, Forward) < -Radius)
        {
            Score *= 0.1;
        }
        // Keep the current choice unless a clearly better light turns up.
        if (Light->CastShadows)
        {
            Score *= 1.25;
        }
        Ranked.Emplace(Score, Light);
    }
    Ranked.Sort([](const auto& Left, const auto& Right) { return Left.Key > Right.Key; });

    // 32 view-picked lights shadow the same pixels as every light does on the
    // stock levels tried; each further one only costs frame time.
    // The headset draws each of them for both eyes.
    static constexpr int32 HeadsetBudget[] = {16, 11, 7};
    const int32 Budget = FMath::Clamp(MaxShadowedRuntimeLights, 0, URedFactionGraphicsPipelineSubsystem::IsHeadsetInUse()
        ? HeadsetBudget[FMath::Clamp(URedFactionGraphicsPipelineSubsystem::GetHeadsetSaving(), 0, 2)] : 32);
    for (int32 Index = 0; Index < Ranked.Num(); ++Index)
    {
        UPointLightComponent* Light = Ranked[Index].Value;
        const bool bShadowed = Index < Budget && Ranked[Index].Key > 0.0;
        if (static_cast<bool>(Light->CastShadows) != bShadowed)
        {
            Light->ShadowResolutionScale = bShadowed ? 2.8f : 0.7f;
            Light->ContactShadowLength = bShadowed ? 0.09f : 0.0f;
            Light->SetCastShadows(bShadowed);
        }
        if (bShadowed && Light->SourceRadius > MaximumShadowedSourceRadius)
        {
            Light->SetSourceRadius(MaximumShadowedSourceRadius);
        }
    }
}
