#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionModelAmbience.generated.h"

class ARedFactionImportedLevelActor;

/**
 * Gives characters, items and other models the light around them in the Unreal
 * look. Level walls carry it in their lightmaps; models only receive the
 * few live lights and would be nearly black between them.
 */
UCLASS()
class URedFactionModelAmbienceSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    // Share of the light the original would put on the model.
    static constexpr float Strength = 0.7f;

    // Light arriving at a point from all sides, on the scale of the screen.
    static bool Measure(const ARedFactionImportedLevelActor& Level, const FVector& Position, FLinearColor& OutLight);

    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    struct FModel
    {
        TWeakObjectPtr<AActor> Actor;
        FLinearColor Light = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
        bool bLit = false;
    };

    void FindModels();
    void HandleActorSpawned(AActor* Actor);
    static void Apply(const AActor& Actor, const FLinearColor& Light);

    TArray<FModel> Models;
    double NextSearchSeconds = 0.0;
    double NextUpdateSeconds = 0.0;
    int32 NextStill = 0;
    bool bApplied = false;
    // Set while new models wait for their first light.
    bool bNewModels = false;
    FDelegateHandle SpawnedHandle;
};
