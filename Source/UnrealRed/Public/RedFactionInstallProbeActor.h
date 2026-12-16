#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionInstallProbeActor.generated.h"

UCLASS()
class UNREALRED_API ARedFactionInstallProbeActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionInstallProbeActor();

    UFUNCTION(BlueprintCallable, Category="Red Faction|Probe")
    void LogInstallSummary();

protected:
    virtual void BeginPlay() override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Probe")
    bool bLogInstallSummaryOnBeginPlay;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Probe")
    FString RelativeDirectoryToScan;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Probe")
    FString VirtualLevelToSummarize;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Probe", meta=(ClampMin="1"))
    int32 MaxFilesToLog;
};
