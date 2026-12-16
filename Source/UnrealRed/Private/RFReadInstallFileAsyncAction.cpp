#include "RFReadInstallFileAsyncAction.h"

#include "Async/Async.h"
#include "Engine/Engine.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionInstallSourceSnapshot.h"

URFReadInstallFileAsyncAction* URFReadInstallFileAsyncAction::ReadInstallFileAsync(UObject* WorldContextObject, const FString& RelativePath)
{
    URFReadInstallFileAsyncAction* Action = NewObject<URFReadInstallFileAsyncAction>();
    Action->WorldContextObject = WorldContextObject;
    Action->CancellationState = MakeShared<FThreadSafeBool, ESPMode::ThreadSafe>(false);
    Action->RequestedRelativePath = RelativePath;
    return Action;
}

void URFReadInstallFileAsyncAction::Activate()
{
    if (bActivated || bTerminal)
    {
        return;
    }
    bActivated = true;
    if (!WorldContextObject)
    {
        BroadcastFailure(TEXT("WorldContextObject is null."));
        return;
    }

    UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
    if (!World)
    {
        BroadcastFailure(TEXT("Unable to resolve a world from the provided context."));
        return;
    }

    UGameInstance* GameInstance = World->GetGameInstance();
    if (!GameInstance)
    {
        BroadcastFailure(TEXT("Unable to resolve a game instance from the world."));
        return;
    }

    URedFactionInstallSubsystem* InstallSubsystem = GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!InstallSubsystem)
    {
        BroadcastFailure(TEXT("RedFactionInstallSubsystem is unavailable."));
        return;
    }

    RegisterWithGameInstance(GameInstance);

    FString AbsolutePath;
    FString Error;
    if (!InstallSubsystem->ResolveInstallFilePath(RequestedRelativePath, AbsolutePath, &Error))
    {
        BroadcastFailure(Error);
        return;
    }

    TWeakObjectPtr<URFReadInstallFileAsyncAction> WeakThis(this);
    TWeakObjectPtr<URedFactionInstallSubsystem> WeakInstallSubsystem(InstallSubsystem);
    const FString RelativePathCopy = RequestedRelativePath;
    InstallSubsystem->SynchronizeVirtualFileSourceGeneration();
    const uint64 SourceGeneration = InstallSubsystem->GetVirtualFileSourceGeneration();
    const FRedFactionInstallSourceFileStamp ExpectedFileStat = RedFactionInstallSource::ReadPhysicalFileStamp(AbsolutePath);
    const TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> CancellationStateCopy = CancellationState;

    Async(EAsyncExecution::ThreadPool, [WeakThis, WeakInstallSubsystem, AbsolutePath, RelativePathCopy, SourceGeneration, CancellationStateCopy, ExpectedFileStat]()
    {
        if (CancellationStateCopy.IsValid() && *CancellationStateCopy)
        {
            return;
        }
        TArray<uint8> FileBytes;
        FString LocalError;

        IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
        TUniquePtr<IFileHandle> FileHandle(PlatformFile.OpenRead(*AbsolutePath));
        if (!FileHandle)
        {
            LocalError = FString::Printf(TEXT("Failed to open Red Faction file for reading: %s"), *AbsolutePath);
        }
        else
        {
            const int64 FileSize = FileHandle->Size();
            if (FileSize < 0)
            {
                LocalError = FString::Printf(TEXT("Failed to determine file size: %s"), *AbsolutePath);
            }
            else if (FileSize > MAX_int32)
            {
                LocalError = FString::Printf(TEXT("File is too large for Blueprint byte arrays: %s"), *AbsolutePath);
            }
            else
            {
                FileBytes.SetNumUninitialized(static_cast<int32>(FileSize));

                for (int64 Cursor = 0; Cursor < FileSize;)
                {
                    if (CancellationStateCopy.IsValid() && *CancellationStateCopy)
                    {
                        // Cancellation has already emitted the game-thread
                        // terminal callback; no UObject access is needed here.
                        return;
                    }
                    const int64 ChunkSize = FMath::Min<int64>(1024ll * 1024ll, FileSize - Cursor);
                    if (!FileHandle->Read(FileBytes.GetData() + Cursor, ChunkSize))
                    {
                        FileBytes.Empty();
                        LocalError = FString::Printf(TEXT("Failed to read Red Faction file: %s"), *AbsolutePath);
                        break;
                    }
                    Cursor += ChunkSize;
                }
            }
        }

        AsyncTask(ENamedThreads::GameThread, [WeakThis, WeakInstallSubsystem, AbsolutePath, RelativePathCopy, SourceGeneration, ExpectedFileStat, FileBytes = MoveTemp(FileBytes), LocalError = MoveTemp(LocalError)]() mutable
        {
            if (!WeakThis.IsValid() || WeakThis->bTerminal)
            {
                return;
            }

            if (LocalError.IsEmpty())
            {
                const FRedFactionInstallSourceFileStamp CurrentFileStat = RedFactionInstallSource::ReadPhysicalFileStamp(AbsolutePath);
                if (!WeakInstallSubsystem.IsValid() ||
                    !WeakInstallSubsystem->IsInstallFileLocationCurrent(RelativePathCopy, AbsolutePath, SourceGeneration) ||
                    !ExpectedFileStat.bValid || !CurrentFileStat.bValid ||
                    CurrentFileStat.bDirectory || CurrentFileStat.Size != FileBytes.Num() ||
                    !RedFactionInstallSource::StampsMatch(ExpectedFileStat, CurrentFileStat))
                {
                    FileBytes.Empty();
                    LocalError = TEXT("The Red Faction install source or physical file changed while this loose-file read was in flight; discarded stale bytes.");
                }
            }

            WeakThis->bTerminal = true;
            if (LocalError.IsEmpty())
            {
                WeakThis->OnSuccess.Broadcast(RelativePathCopy, FileBytes);
            }
            else
            {
                WeakThis->OnFailure.Broadcast(RelativePathCopy, LocalError);
            }

            WeakThis->SetReadyToDestroy();
        });
    });
}

void URFReadInstallFileAsyncAction::Cancel()
{
    if (bTerminal)
    {
        return;
    }
    if (CancellationState.IsValid())
    {
        *CancellationState = true;
    }
    BroadcastFailure(TEXT("The Red Faction install-file read was cancelled."));
}

void URFReadInstallFileAsyncAction::BroadcastFailure(const FString& Error)
{
    if (bTerminal)
    {
        return;
    }
    bTerminal = true;
    OnFailure.Broadcast(RequestedRelativePath, Error);
    SetReadyToDestroy();
}
