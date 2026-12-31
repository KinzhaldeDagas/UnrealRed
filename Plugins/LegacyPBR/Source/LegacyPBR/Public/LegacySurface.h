#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "LegacySurface.generated.h"

class UMaterialInterface;
class UMaterialParameterCollection;
class UMaterialInstanceDynamic;
class UTexture;

USTRUCT()
struct FLegacyBinding
{
    GENERATED_BODY()
    UPROPERTY() FString SourceHash;
    UPROPERTY() FIntPoint Size = FIntPoint::ZeroValue;
    UPROPERTY() TSoftObjectPtr<UMaterialInterface> Material;
};

UCLASS()
class LEGACYPBR_API ULegacyLibrary : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY() TMap<FString, FLegacyBinding> Entries;
    UPROPERTY() TObjectPtr<UMaterialParameterCollection> Weather;
    // Older libraries hold Substrate-only masters and lack this field.
    UPROPERTY() bool bNeedsSubstrate = true;
    // Older Substrate masters cannot show a level's baked light.
    UPROPERTY() bool bReadsLightmaps = false;
    bool SupportsLightmaps() const { return bReadsLightmaps || !bNeedsSubstrate; }
    static UMaterialInterface* Resolve(const FString& LogicalName, const FString& Hash, FIntPoint Size, bool bLightmapped = false);
};

UCLASS(Blueprintable, ClassGroup=Rendering, meta=(BlueprintSpawnableComponent))
class LEGACYPBR_API ULegacyWeather : public UActorComponent
{
    GENERATED_BODY()
public:
    ULegacyWeather();
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Climate") TObjectPtr<UMaterialParameterCollection> Collection;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Climate") float TemperatureC = 16;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Climate") float Precipitation = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Climate") float Humidity = .45f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Climate") float DustFlux = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Climate") float TimeScale = 1;
    // Wetness, standing water, snow and ice.
    UPROPERTY(BlueprintReadWrite, SaveGame, Category="Climate") FLinearColor Water = FLinearColor::Transparent;
    // Dust, mud, moss and corrosion.
    UPROPERTY(BlueprintReadWrite, SaveGame, Category="Climate") FLinearColor Deposits = FLinearColor::Transparent;
    // Absorbed moisture, wood decay, frost, normalized temperature.
    UPROPERTY(BlueprintReadWrite, SaveGame, Category="Climate") FLinearColor Wood = FLinearColor::Transparent;
    UFUNCTION(BlueprintCallable, Category="Climate") void Advance(float Seconds);
    UFUNCTION(BlueprintCallable, Category="Climate") static void SetLocalState(UMaterialInstanceDynamic* Target, UTexture* StateMask, float Damage);
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Function) override;
};
