#pragma once

#include "CoreMinimal.h"
#include "HAL/ThreadSafeBool.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "RedFactionVirtualFileTypes.h"
#include "RFStreamVirtualFilesAsyncAction.generated.h"

class URedFactionInstallSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
    FRedFactionStreamVirtualFileLoaded,
    const FRedFactionAssetStreamResult&,
    Result,
    const FRedFactionAssetStreamBatchSummary&,
    Summary);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
    FRedFactionStreamVirtualFilesCompleted,
    const TArray<FRedFactionAssetStreamResult>&,
    Results,
    const FRedFactionAssetStreamBatchSummary&,
    Summary);

UCLASS()
class UNREALRED_API URFStreamVirtualFilesAsyncAction : public UBlueprintAsyncActionBase
{
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintAssignable)
    FRedFactionStreamVirtualFileLoaded OnFileLoaded;

    UPROPERTY(BlueprintAssignable)
    FRedFactionStreamVirtualFilesCompleted OnCompleted;

    UFUNCTION(BlueprintCallable, meta=(BlueprintInternalUseOnly="true", WorldContext="WorldContextObject", DisplayName="Stream Red Faction Virtual File Async"), Category="Red Faction|Streaming")
    static URFStreamVirtualFilesAsyncAction* StreamVirtualFileAsync(
        UObject* WorldContextObject,
        const FString& LogicalFileName,
        bool bUseCache,
        bool bStoreInCache);

    UFUNCTION(BlueprintCallable, meta=(BlueprintInternalUseOnly="true", WorldContext="WorldContextObject", DisplayName="Stream Red Faction Virtual Files Async"), Category="Red Faction|Streaming")
    static URFStreamVirtualFilesAsyncAction* StreamVirtualFilesAsync(
        UObject* WorldContextObject,
        const TArray<FString>& LogicalFileNames,
        bool bUseCache,
        bool bStoreInCache);

    virtual void Activate() override;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    void Cancel();

private:
    void CompleteStream(
        TArray<FRedFactionAssetStreamResult>&& Results,
        double StartTimeSeconds,
        int64 RequestedBytes,
        uint64 SourceGeneration);
    void BroadcastTerminalFailure(
        const FString& Error,
        int32 RequestedFiles = INDEX_NONE,
        int64 RequestedBytes = 0);

#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionAsyncVirtualFileMemoryPolicyTest;
    friend class FRedFactionAsyncVirtualFileCancellationTest;
    friend class FRedFactionSourceSelectionOwnershipTest;
#endif

    UPROPERTY()
    TObjectPtr<UObject> WorldContextObject;

    UPROPERTY()
    TObjectPtr<URedFactionInstallSubsystem> InstallSubsystem;

    UPROPERTY()
    TArray<FString> RequestedLogicalFileNames;

    // An oversized request is represented by this bounded error instead of
    // retaining a second copy of the caller's entire string array.
    UPROPERTY()
    FString PreflightError;

    UPROPERTY()
    int32 PreflightRequestedFileCount = 0;

    UPROPERTY()
    FString RequestId;

    UPROPERTY()
    bool bUseCache = true;

    UPROPERTY()
    bool bStoreInCache = true;

    TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> CancellationState;
    bool bActivated = false;
    bool bTerminal = false;
    bool bCompleting = false;
};
