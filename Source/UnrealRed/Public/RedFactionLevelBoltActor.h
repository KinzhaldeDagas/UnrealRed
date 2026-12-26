#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionImportTypes.h"
#include "RedFactionLevelBoltActor.generated.h"

class UProceduralMeshComponent;

/** Electric arcs between a bolt emitter and its target marker. Local and cosmetic. */
UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionLevelBoltActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionLevelBoltActor();
    virtual void Tick(float DeltaSeconds) override;

    void Configure(const FRedFactionLevelBoltEmitter& InBolt, const FTransform& LevelFrame,
        const FVector& TargetPosition, const FVector& TargetDirection, bool bInEnabled);
    void SetBoltEnabled(bool bInEnabled) { bEnabled = bInEnabled; }

    /** Points of one arc, both ends exact and the ones between thrown off the curve. */
    static TArray<FVector> MakeArc(const FVector& From, const FVector& FromControl, const FVector& ToControl,
        const FVector& To, int32 Segments, float JitterCentimeters, FRandomStream& Random);

private:
    struct FArc
    {
        TArray<FVector> Points;
        float Age = 0.0f;
        float Life = 0.1f;
    };

    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Mesh;
    FRedFactionLevelBoltEmitter Bolt;
    FVector Ends[4];
    TArray<FArc> Arcs;
    TArray<FRedFactionMeshSection> Sections;
    FRandomStream Random;
    float NextArcSeconds = 0.0f;
    bool bEnabled = false;
    bool bDrawn = false;
};
