#pragma once

#include "CoreMinimal.h"
#include "HAL/ThreadSafeBool.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "RFReadInstallFileAsyncAction.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FRedFactionReadFileSuccess, const FString&, RelativePath, const TArray<uint8>&, FileBytes);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FRedFactionReadFileFailure, const FString&, RelativePath, const FString&, Error);

UCLASS()
class UNREALRED_API URFReadInstallFileAsyncAction : public UBlueprintAsyncActionBase
{
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintAssignable)
    FRedFactionReadFileSuccess OnSuccess;

    UPROPERTY(BlueprintAssignable)
    FRedFactionReadFileFailure OnFailure;

    UFUNCTION(BlueprintCallable, meta=(BlueprintInternalUseOnly="true", WorldContext="WorldContextObject", DisplayName="Read Red Faction Install File Async"), Category="Red Faction|Streaming")
    static URFReadInstallFileAsyncAction* ReadInstallFileAsync(UObject* WorldContextObject, const FString& RelativePath);

    virtual void Activate() override;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    void Cancel();

private:
    void BroadcastFailure(const FString& Error);

    UPROPERTY()
    TObjectPtr<UObject> WorldContextObject;

    UPROPERTY()
    FString RequestedRelativePath;

    TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> CancellationState;
    bool bActivated = false;
    bool bTerminal = false;
};
