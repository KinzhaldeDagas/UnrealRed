#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionUnrealGeoImpactFxActor.generated.h"

class UPointLightComponent;
class FLifetimeProperty;
enum class ERedFactionGraphicsPipeline : uint8;

USTRUCT()
struct FUnrealGeoImpactFxState
{
    GENERATED_BODY()

    UPROPERTY()
    FLinearColor LightColor = FLinearColor(1.0f, 0.42f, 0.16f, 1.0f);

    UPROPERTY()
    float PeakIntensity = 4500.0f;

    UPROPERTY()
    float AttenuationRadius = 700.0f;

    UPROPERTY()
    float Duration = 0.22f;

    UPROPERTY()
    FLinearColor CavityLightColor = FLinearColor(1.0f, 0.32f, 0.10f, 1.0f);

    UPROPERTY()
    FVector CavityLightOffset = FVector::ZeroVector;

    UPROPERTY()
    float CavityPeakIntensity = 1800.0f;

    UPROPERTY()
    float CavityAttenuationRadius = 900.0f;

    UPROPERTY()
    float CavityDuration = 1.6f;
};

UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionUnrealGeoImpactFxActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionUnrealGeoImpactFxActor();

    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    void ConfigureImpact(const FUnrealGeoImpactFxState& InState);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TObjectPtr<UPointLightComponent> ImpactLightComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TObjectPtr<UPointLightComponent> CavityFillLightComponent;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UFUNCTION()
    void OnRep_ImpactState();

    void ApplyImpactState();
    void ApplyGraphicsPipelineProfile();
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);

    UPROPERTY(ReplicatedUsing=OnRep_ImpactState)
    FUnrealGeoImpactFxState ImpactState;

    FDelegateHandle GraphicsPipelineChangedHandle;
    float ImpactAge = 0.0f;
    bool bImpactFlashLightingEnabled = false;
    bool bCavityFillLightingEnabled = false;
};
