#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionCasingLitter.generated.h"

class ARedFactionClutterDebrisActor;
class UProceduralMeshComponent;

/**
 * Keeps ejected bullet casings on the floor in the Unreal look. A casing falls
 * as a physical object; once it rests, its triangles move into a mesh shared
 * by the casings around it, so thousands of them stay cheap. It is removed
 * after half of the round time. Local and cosmetic.
 */
UCLASS()
class UNREALRED_API URedFactionCasingLitterSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumCasings = 4000;
    static constexpr int32 CasingsPerMesh = 64;
    static constexpr float WatchDistance = 2500.0f;

    static URedFactionCasingLitterSubsystem* Find(const UObject* WorldContext);
    static bool IsEnabled(const UObject* WorldContext);

    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual void Deinitialize() override;

    // The casing becomes litter as soon as it rests.
    void Track(ARedFactionClutterDebrisActor* Casing, const FString& ModelName);
    void Clear();
    int32 Num() const;
    // Half of the round. Free play and the campaign use the default round.
    float GetStaySeconds() const;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    struct FModel;
    struct FCasing
    {
        TSharedPtr<FModel> Model;
        FTransform Transform;
        double ExpirySeconds = 0.0;
        TWeakObjectPtr<UPrimitiveComponent> Ground;
        FTransform GroundTransform;
    };
    struct FPile
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        FString ModelName;
        FIntVector Cell = FIntVector::ZeroValue;
        TArray<FCasing> Casings; // Oldest first.
        bool bChanged = false;
    };
    struct FFalling
    {
        TWeakObjectPtr<ARedFactionClutterDebrisActor> Casing;
        FString ModelName;
        double StartSeconds = 0.0;
        FVector LastPosition = FVector::ZeroVector;
    };

    void KeepAboveGround(FFalling& Falling);
    bool TrySettle(const FFalling& Falling, double Now);
    void AddToPile(const FString& ModelName, FCasing&& Casing, UProceduralMeshComponent* Source);
    void CheckGround(double Now);
    void RebuildPile(FPile& Pile);
    void RemoveEmptyPiles();
    bool LevelChanged();

    TArray<FFalling> FallingCasings;
    TArray<FPile> Piles;
    TMap<FString, TSharedPtr<FModel>> Models;
    TWeakObjectPtr<AActor> Holder;
    TWeakObjectPtr<AActor> Level;
    int64 LevelGeneration = 0;
    double NextUpdateSeconds = 0.0;
    int32 NextPile = 0;
    int32 NextCasing = 0;
};
