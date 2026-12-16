#include "RedFactionInstallProbeActor.h"

#include "Engine/GameInstance.h"
#include "RedFactionInstallSubsystem.h"

ARedFactionInstallProbeActor::ARedFactionInstallProbeActor()
{
    PrimaryActorTick.bCanEverTick = false;
    bLogInstallSummaryOnBeginPlay = true;
    RelativeDirectoryToScan = TEXT("");
    VirtualLevelToSummarize = TEXT("dm01.rfl");
    MaxFilesToLog = 20;
}

void ARedFactionInstallProbeActor::BeginPlay()
{
    Super::BeginPlay();

    if (bLogInstallSummaryOnBeginPlay)
    {
        LogInstallSummary();
    }
}

void ARedFactionInstallProbeActor::LogInstallSummary()
{
    UGameInstance* GameInstance = GetGameInstance();
    if (!GameInstance)
    {
        UE_LOG(LogTemp, Warning, TEXT("RedFactionInstallProbeActor: no game instance is available."));
        return;
    }

    URedFactionInstallSubsystem* InstallSubsystem = GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!InstallSubsystem)
    {
        UE_LOG(LogTemp, Warning, TEXT("RedFactionInstallProbeActor: RedFactionInstallSubsystem is unavailable."));
        return;
    }

    const FString InstallRoot = InstallSubsystem->GetResolvedInstallRoot();
    if (InstallRoot.IsEmpty())
    {
        UE_LOG(LogTemp, Warning, TEXT("RedFactionInstallProbeActor: no valid Red Faction install root is configured."));
        return;
    }

    TArray<FString> Files;
    FString Error;
    if (!InstallSubsystem->EnumerateInstallFiles(RelativeDirectoryToScan, true, Files, Error))
    {
        UE_LOG(LogTemp, Warning, TEXT("RedFactionInstallProbeActor: %s"), *Error);
        return;
    }

    UE_LOG(LogTemp, Log, TEXT("RedFactionInstallProbeActor: install root = %s"), *InstallRoot);
    UE_LOG(LogTemp, Log, TEXT("RedFactionInstallProbeActor: discovered %d files under '%s'"), Files.Num(), *RelativeDirectoryToScan);

    const int32 FilesToLog = FMath::Min(MaxFilesToLog, Files.Num());
    for (int32 Index = 0; Index < FilesToLog; ++Index)
    {
        UE_LOG(LogTemp, Log, TEXT("RedFactionInstallProbeActor: [%d] %s"), Index, *Files[Index]);
    }

    TArray<FRedFactionVirtualFileLocation> VirtualFiles;
    if (InstallSubsystem->EnumerateVirtualFiles(VirtualFiles, Error))
    {
        UE_LOG(LogTemp, Log, TEXT("RedFactionInstallProbeActor: indexed %d logical files from VPP archives"), VirtualFiles.Num());
    }
    else
    {
        UE_LOG(LogTemp, Warning, TEXT("RedFactionInstallProbeActor: VPP indexing failed: %s"), *Error);
    }

    if (!VirtualLevelToSummarize.IsEmpty())
    {
        FRedFactionRflSummary RflSummary;
        if (InstallSubsystem->SummarizeVirtualRfl(VirtualLevelToSummarize, RflSummary, Error))
        {
            UE_LOG(LogTemp, Log, TEXT("RedFactionInstallProbeActor: %s -> level '%s', version 0x%X, %d sections"),
                *RflSummary.LogicalFileName,
                *RflSummary.LevelName,
                RflSummary.Version,
                RflSummary.Sections.Num());
        }
        else
        {
            UE_LOG(LogTemp, Warning, TEXT("RedFactionInstallProbeActor: failed to summarize '%s': %s"), *VirtualLevelToSummarize, *Error);
        }
    }
}
