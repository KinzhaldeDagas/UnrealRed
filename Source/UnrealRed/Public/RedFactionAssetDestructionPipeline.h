#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "RedFactionImportTypes.h"
#include "RedFactionMaterialPhysics.h"
#include "RedFactionUnrealGeoDebrisGeometry.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionAssetDestructionPipeline.generated.h"

inline constexpr int32 RedFactionSourceFractureSchemaVersion = 2;
inline constexpr int32 RedFactionMaximumSourceFracturePieces = 128;
inline constexpr int32 RedFactionMaximumSourceFractureSectionsPerPiece = 4;

UENUM(BlueprintType)
enum class ERedFactionAssetDestructionPipeline : uint8
{
    Original UMETA(DisplayName="Original Assets"),
    UnrealGeo UMETA(DisplayName="UnrealGeo Assets")
};

inline ERedFactionAssetDestructionPipeline ResolveRedFactionAssetDestructionPipeline(
    const ERedFactionAssetDestructionPipeline Pipeline)
{
    return Pipeline == ERedFactionAssetDestructionPipeline::UnrealGeo
        ? ERedFactionAssetDestructionPipeline::UnrealGeo
        : ERedFactionAssetDestructionPipeline::Original;
}

struct UNREALRED_API FRedFactionAssetDestructionPipelineProfile
{
    bool bUseDecodedReplacementModels = true;
    bool bFractureLiveSourceMesh = false;
    bool bRequireSourceGeometryHash = false;
    bool bFailIntactOnUnsupportedSource = false;

    static FRedFactionAssetDestructionPipelineProfile ForPipeline(
        ERedFactionAssetDestructionPipeline Pipeline);
};

USTRUCT(BlueprintType)
struct FRedFactionSourceFracturePieceState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    int32 PieceId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    int64 GeometryHash = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    FVector LocalCenter = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    FRotator RelativeRotation = FRotator::ZeroRotator;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    FVector LinearVelocity = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    FVector AngularVelocityDegrees = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    float MassKg = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    ERedFactionMaterialId PhysicsMaterialId = ERedFactionMaterialId::Default;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    TArray<FUnrealGeoDebrisMeshSection> MeshSections;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    bool bSleeping = false;
};

USTRUCT(BlueprintType)
struct FRedFactionSourceFractureState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    int32 SchemaVersion = RedFactionSourceFractureSchemaVersion;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    int64 SourceGeometryHash = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    int32 SourceTriangleCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    double SourceVolumeCubicCentimeters = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    int32 FractureRevision = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    int32 RandomSeed = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    TArray<FRedFactionSourceFracturePieceState> Pieces;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    bool bCommitted = false;
};

UNREALRED_API void ExtractRedFactionSourceFractureSections(
    const FRedFactionMeshAsset& MeshAsset,
    int32 LodIndex,
    TArray<FRedFactionMeshSection>& OutSections);

UNREALRED_API bool BuildRedFactionSourceFractureState(
    const TArray<FRedFactionMeshSection>& SourceSections,
    const FTransform& SourceTransform,
    const FVector& WorldImpactPoint,
    const FVector& WorldImpulseDirection,
    float LaunchSpeedCentimeters,
    const FString& InteriorTextureName,
    ERedFactionMaterialId PhysicsMaterialId,
    int32 FractureRevision,
    int32 RandomSeed,
    FRedFactionSourceFractureState& OutState,
    FString& OutError);

UNREALRED_API bool ValidateRedFactionSourceFracturePieceState(
    const FRedFactionSourceFracturePieceState& Piece,
    FUnrealGeoValidatedDetachedSolid& OutGeometry,
    FString& OutError);

UNREALRED_API bool ValidateRedFactionSourceFractureState(
    const FRedFactionSourceFractureState& State,
    FString& OutError);

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Red Faction Asset Destruction"))
class UNREALRED_API URedFactionAssetDestructionPipelineSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    URedFactionAssetDestructionPipelineSettings();

    virtual FName GetCategoryName() const override;

    UPROPERTY(EditAnywhere, Config, Category="Assets")
    ERedFactionAssetDestructionPipeline DefaultAssetDestructionPipeline;
};

DECLARE_MULTICAST_DELEGATE_OneParam(
    FRedFactionAssetDestructionPipelineChanged,
    ERedFactionAssetDestructionPipeline);

UCLASS()
class UNREALRED_API URedFactionAssetDestructionPipelineSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Assets")
    void SetAssetDestructionPipeline(ERedFactionAssetDestructionPipeline NewPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Assets")
    ERedFactionAssetDestructionPipeline GetAssetDestructionPipeline() const
    {
        return AssetDestructionPipeline;
    }

    static ERedFactionAssetDestructionPipeline ResolveAssetDestructionPipeline(
        const UObject* WorldContextObject);
    static FString DescribeAssetDestructionPipeline(
        ERedFactionAssetDestructionPipeline Pipeline);

    FRedFactionAssetDestructionPipelineChanged& OnAssetDestructionPipelineChanged()
    {
        return AssetDestructionPipelineChanged;
    }

private:
    UPROPERTY(Transient)
    ERedFactionAssetDestructionPipeline AssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;

    FRedFactionAssetDestructionPipelineChanged AssetDestructionPipelineChanged;
};
