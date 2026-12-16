#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "RedFactionInstallSettings.generated.h"

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Red Faction Install"))
class UNREALRED_API URedFactionInstallSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    URedFactionInstallSettings();

    virtual FName GetCategoryName() const override;

    UPROPERTY(EditAnywhere, Config, Category="Install")
    FDirectoryPath InstallRoot;

    // Optional RF mod directory name under <install>/mods. The command-line
    // switch -RFActiveMod=<name> overrides this setting for a launch.
    UPROPERTY(EditAnywhere, Config, Category="Install")
    FString ActiveModName;

    UPROPERTY(EditAnywhere, Config, Category="Validation")
    bool bRequireKnownMarkerFile;

    UPROPERTY(EditAnywhere, Config, Category="Validation")
    TArray<FString> KnownInstallMarkers;

    // Raw VPP payloads are only a staging cache. Keep the default bounded well
    // below the decoded texture/mesh residency that these bytes feed.
    UPROPERTY(EditAnywhere, Config, Category="Streaming", meta=(ClampMin="0", ClampMax="4096", Units="MiB"))
    int32 VirtualFileCacheBudgetMiB;

    // Blueprint batch results retain every payload until the terminal delegate
    // returns, so cap both dimensions before background reads begin.
    UPROPERTY(EditAnywhere, Config, Category="Streaming", meta=(ClampMin="1", ClampMax="4096", Units="MiB"))
    int32 MaxAsyncStreamBatchMiB;

    UPROPERTY(EditAnywhere, Config, Category="Streaming", meta=(ClampMin="1", ClampMax="4096"))
    int32 MaxAsyncStreamBatchFiles;

    // Transient decoded preview textures are non-streaming UObject/RHI resources.
    // The cache may temporarily exceed this soft limit only for the texture being
    // returned or frames required by a live animated material.
    UPROPERTY(EditAnywhere, Config, Category="Streaming", meta=(ClampMin="0", ClampMax="4096", Units="MiB"))
    int32 PreviewTextureCacheBudgetMiB;

    // Preview material entries are weak references; this cap bounds their cache-key
    // metadata while live components retain their own material instances.
    UPROPERTY(EditAnywhere, Config, Category="Streaming", meta=(ClampMin="0", ClampMax="65536"))
    int32 MaxPreviewMaterialCacheEntries;
};
