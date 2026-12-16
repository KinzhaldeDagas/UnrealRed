#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "UObject/SoftObjectPtr.h"
#include "RedFactionPBRMaterialLibrary.generated.h"

class UMaterialInstanceConstant;
class UTexture2D;

UENUM(BlueprintType)
enum class ERedFactionPBRAppearancePolicy : uint8
{
    // Preserve the decoded Red Faction Base Color. Generated maps contribute
    // bounded, retiled microstructure without replacing the authored layout.
    SourcePreserving,

    // Use the complete mutually aligned StableMaterials texture triad. This is
    // reserved for explicitly reviewed material-only surfaces.
    GeneratedReplacement,

    // Retain an authored shader path such as glass, liquid, emissive, or UI.
    AuthoredSpecialized,
};

USTRUCT(BlueprintType)
struct UNREALRED_API FRedFactionPBRMaterialLibraryEntry
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString LogicalName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString MaterialId;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString MaterialType;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString GenerationProfile;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString SourceSha256;

    // Exact dimensions of the decoded RF source used to condition this set.
    // Runtime source-preserving binding requires these dimensions and the
    // source hash to match before generated detail can be enabled.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    int32 SourceWidth = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    int32 SourceHeight = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString BaseColorSha256;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString NormalSha256;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString PropertiesSha256;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString PipelineSha256;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString RecipeVersion;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString ModelRevision;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    int32 Width = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    int32 Height = 0;

    // StableMaterials-authored relief amplitude before the Unreal material
    // class applies its physically bounded parallax scale.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR|Relief")
    float HeightStrength = 0.0f;

    // Per-UV-tile BumpOffset ratio used only by the Unreal Experience. The
    // Original Experience always supplies zero and preserves RF sampling.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR|Relief")
    float ParallaxHeightRatio = 0.0f;

    // Material-class calibration for the generated tangent-space normal map.
    // Values above one retain coarse mineral/rust relief; values below one
    // keep paint, tile, and polished stone from reading as rubbery surfaces.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR|Relief")
    float NormalStrength = 1.0f;

    // StableMaterials is semantically conditioned rather than spatially
    // registered to the RF texels. The runtime policy therefore defaults to
    // preserving RF Base Color and treats generated maps as bounded detail.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR|Appearance")
    ERedFactionPBRAppearancePolicy AppearancePolicy =
        ERedFactionPBRAppearancePolicy::SourcePreserving;

    // UV multiplier for generated normal/properties detail. Source-preserving
    // entries use a higher frequency so unrelated macro shapes cannot replace
    // the authored RF architectural layout.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR|Appearance")
    float DetailUVScale = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    TSoftObjectPtr<UTexture2D> BaseColorTexture;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    TSoftObjectPtr<UTexture2D> NormalTexture;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    TSoftObjectPtr<UTexture2D> PropertiesTexture;

    // Canonical opaque/lit/one-sided material for this generated set. Runtime
    // MIDs use it when the RF section selects the same parent permutation;
    // incompatible two-sided or baked-lighting permutations keep their
    // specialized parent and bind the texture set directly.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    TSoftObjectPtr<UMaterialInstanceConstant> Material;

    FString BuildIdentity() const;
};

UCLASS(BlueprintType)
class UNREALRED_API URedFactionPBRMaterialLibrary : public UDataAsset
{
    GENERATED_BODY()

public:
    // Surface revision 6 includes normal-aware roughness mip generation and
    // texture-group filtering. Composite build settings are stripped at cook.
    static constexpr int32 CurrentSchemaVersion = 6;

    // Keep the class default permanently invalid. UE delta serialization can
    // omit a value equal to the CDO; a rolling default would silently promote
    // an older library whose schema was omitted when it was saved. Only the
    // verified publisher stamps CurrentSchemaVersion into the asset.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    int32 SchemaVersion = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    FString SourceManifestSha256;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Red Faction|PBR")
    TArray<FRedFactionPBRMaterialLibraryEntry> Entries;

    const FRedFactionPBRMaterialLibraryEntry* FindEntry(const FString& LogicalName) const;
};
