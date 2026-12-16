#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionImportTypes.h"
#include "RedFactionRespawnFxActor.generated.h"

class ARedFactionBrowserCharacter;
class ARedFactionImportedLevelActor;
class UProceduralMeshComponent;
enum class ERedFactionGraphicsPipeline : uint8;

UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionRespawnFxActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionRespawnFxActor();

    virtual void Tick(float DeltaSeconds) override;

    bool Configure(
        ARedFactionBrowserCharacter* InSourceCharacter,
        ARedFactionImportedLevelActor* InLevelActor,
        float InInitialAgeSeconds,
        FString& OutError);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Respawn")
    TObjectPtr<UProceduralMeshComponent> EffectMeshComponent;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionRespawnFxMaterialOnlyPipelineTransitionTest;
#endif

    bool ApplyFrame(
        int32 FrameIndex,
        FString& OutError,
        TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride = {});
    void RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline GraphicsPipeline);
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);
    FString ActiveRespawnVfxLogicalFileName;
    TArray<FRedFactionMeshSection> EffectVisualSections;

    TWeakObjectPtr<ARedFactionBrowserCharacter> SourceCharacter;
    TWeakObjectPtr<ARedFactionImportedLevelActor> LevelActor;
    int32 FrameCount = 0;
    int32 CurrentFrameIndex = INDEX_NONE;
    float FramesPerSecond = 0.0f;
    float DurationSeconds = 0.0f;
    float EffectAgeSeconds = 0.0f;
    bool bConfigured = false;
    FDelegateHandle GraphicsPipelineChangedHandle;
};
