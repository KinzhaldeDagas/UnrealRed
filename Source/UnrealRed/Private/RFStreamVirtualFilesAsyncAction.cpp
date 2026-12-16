#include "RFStreamVirtualFilesAsyncAction.h"

#include "Async/Async.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Guid.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
#include "RedFactionInstallSubsystem.h"
#include "RedFactionInstallSettings.h"

namespace
{
    constexpr int32 DefaultMaxAsyncStreamBatchFiles = 128;
    constexpr int32 DefaultMaxAsyncStreamBatchMiB = 128;
    constexpr int64 BytesPerMiB = 1024ll * 1024ll;

    int32 ResolveMaxAsyncStreamBatchFiles()
    {
        const URedFactionInstallSettings* Settings = GetDefault<URedFactionInstallSettings>();
        return FMath::Clamp(
            Settings ? Settings->MaxAsyncStreamBatchFiles : DefaultMaxAsyncStreamBatchFiles,
            1,
            4096);
    }

    int64 ResolveMaxAsyncStreamBatchBytes()
    {
        const URedFactionInstallSettings* Settings = GetDefault<URedFactionInstallSettings>();
        return static_cast<int64>(FMath::Clamp(
            Settings ? Settings->MaxAsyncStreamBatchMiB : DefaultMaxAsyncStreamBatchMiB,
            1,
            4096)) * BytesPerMiB;
    }

    FString MakeBatchFileLimitError(const int32 RequestedFiles, const int32 MaxBatchFiles)
    {
        return FString::Printf(
            TEXT("The virtual-file batch requests %d files; the configured limit is %d."),
            RequestedFiles,
            MaxBatchFiles);
    }

    bool EnsureResultsMatchVirtualFileSource(
        const URedFactionInstallSubsystem* InstallSubsystem,
        const uint64 ExpectedGeneration,
        TArray<FRedFactionAssetStreamResult>& Results)
    {
        const bool bSourceCurrent = InstallSubsystem &&
            InstallSubsystem->IsVirtualFileSourceGenerationCurrent(ExpectedGeneration);
        const uint64 CurrentGeneration = InstallSubsystem
            ? InstallSubsystem->GetVirtualFileSourceGeneration()
            : 0;
        if (bSourceCurrent)
        {
            return true;
        }

        const FString Error = FString::Printf(
            TEXT("The Red Faction install source changed while this virtual-file stream was in flight; discarded stale results (expected generation %llu, current generation %llu)."),
            static_cast<unsigned long long>(ExpectedGeneration),
            static_cast<unsigned long long>(CurrentGeneration));
        for (FRedFactionAssetStreamResult& Result : Results)
        {
            Result.bSuccess = false;
            Result.bFromCache = false;
            Result.Bytes.Empty();
            Result.Location = FRedFactionVirtualFileLocation();
            Result.Error = Error;
        }
        return false;
    }

    struct FRedFactionPendingStreamRead
    {
        int32 ResultIndex = INDEX_NONE;
        FRedFactionVirtualFileLocation Location;
    };

    bool ReadVirtualFileSliceFromArchive(
        const FRedFactionVirtualFileLocation& FileLocation,
        TArray<uint8>& OutBytes,
        FString& OutError,
        const TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe>& CancellationState)
    {
        OutBytes.Reset();

        if (CancellationState.IsValid() && *CancellationState)
        {
            OutBytes.Empty();
            OutError = TEXT("The Red Faction virtual-file stream was cancelled.");
            return false;
        }

        if (FileLocation.Size < 0 || FileLocation.Size > MAX_int32)
        {
            OutError = FString::Printf(TEXT("Virtual file is too large for Blueprint byte arrays: %s"), *FileLocation.LogicalFileName);
            return false;
        }

        IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
        TUniquePtr<IFileHandle> FileHandle(PlatformFile.OpenRead(*FileLocation.SourceArchivePath));
        if (!FileHandle)
        {
            OutError = FString::Printf(TEXT("Failed to open source archive: %s"), *FileLocation.SourceArchivePath);
            return false;
        }

        if (FileLocation.bLooseFileOverride &&
            (FileLocation.Offset != 0 || FileHandle->Size() != FileLocation.Size))
        {
            OutError = FString::Printf(
                TEXT("Loose Red Faction file changed size after it was indexed; refresh the install source: %s"),
                *FileLocation.SourceArchivePath);
            return false;
        }

        const int64 PhysicalSize = FileHandle->Size();
        if (FileLocation.Offset < 0 || PhysicalSize < 0 ||
            FileLocation.Offset > PhysicalSize || FileLocation.Size > PhysicalSize - FileLocation.Offset)
        {
            OutError = FString::Printf(TEXT("Virtual-file range is outside its source file: %s"), *FileLocation.LogicalFileName);
            return false;
        }

        if (!FileHandle->Seek(FileLocation.Offset))
        {
            OutError = FString::Printf(TEXT("Failed to seek to archived file offset in %s"), *FileLocation.SourceArchivePath);
            return false;
        }

        OutBytes.SetNumUninitialized(static_cast<int32>(FileLocation.Size));
        for (int64 Cursor = 0; Cursor < FileLocation.Size;)
        {
            if (CancellationState.IsValid() && *CancellationState)
            {
                OutBytes.Empty();
                OutError = TEXT("The Red Faction virtual-file stream was cancelled.");
                return false;
            }
            const int64 ChunkSize = FMath::Min<int64>(BytesPerMiB, FileLocation.Size - Cursor);
            if (!FileHandle->Read(OutBytes.GetData() + Cursor, ChunkSize))
            {
                OutBytes.Empty();
                OutError = FString::Printf(TEXT("Failed to read archived Red Faction file: %s"), *FileLocation.LogicalFileName);
                return false;
            }
            Cursor += ChunkSize;
        }

        OutError.Reset();
        return true;
    }
}

URFStreamVirtualFilesAsyncAction* URFStreamVirtualFilesAsyncAction::StreamVirtualFileAsync(
    UObject* WorldContextObject,
    const FString& LogicalFileName,
    const bool bUseCache,
    const bool bStoreInCache)
{
    TArray<FString> LogicalFileNames;
    LogicalFileNames.Add(LogicalFileName);
    return StreamVirtualFilesAsync(WorldContextObject, LogicalFileNames, bUseCache, bStoreInCache);
}

URFStreamVirtualFilesAsyncAction* URFStreamVirtualFilesAsyncAction::StreamVirtualFilesAsync(
    UObject* WorldContextObject,
    const TArray<FString>& LogicalFileNames,
    const bool bUseCache,
    const bool bStoreInCache)
{
    URFStreamVirtualFilesAsyncAction* Action = NewObject<URFStreamVirtualFilesAsyncAction>();
    Action->WorldContextObject = WorldContextObject;
    Action->CancellationState = MakeShared<FThreadSafeBool, ESPMode::ThreadSafe>(false);
    Action->PreflightRequestedFileCount = LogicalFileNames.Num();
    const int32 MaxBatchFiles = ResolveMaxAsyncStreamBatchFiles();
    if (LogicalFileNames.Num() > MaxBatchFiles)
    {
        Action->PreflightError = MakeBatchFileLimitError(LogicalFileNames.Num(), MaxBatchFiles);
    }
    else
    {
        Action->RequestedLogicalFileNames = LogicalFileNames;
    }
    Action->bUseCache = bUseCache;
    Action->bStoreInCache = bStoreInCache;
    Action->RequestId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
    return Action;
}

void URFStreamVirtualFilesAsyncAction::Activate()
{
    if (bActivated || bTerminal)
    {
        return;
    }
    bActivated = true;
    if (!PreflightError.IsEmpty())
    {
        BroadcastTerminalFailure(PreflightError, PreflightRequestedFileCount);
        return;
    }

    if (!WorldContextObject)
    {
        BroadcastTerminalFailure(TEXT("WorldContextObject is null."));
        return;
    }

    UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
    if (!World)
    {
        BroadcastTerminalFailure(TEXT("Unable to resolve a world from the provided context."));
        return;
    }

    UGameInstance* GameInstance = World->GetGameInstance();
    if (!GameInstance)
    {
        BroadcastTerminalFailure(TEXT("Unable to resolve a game instance from the world."));
        return;
    }

    InstallSubsystem = GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!InstallSubsystem)
    {
        BroadcastTerminalFailure(TEXT("RedFactionInstallSubsystem is unavailable."));
        return;
    }

    const int32 MaxBatchFiles = ResolveMaxAsyncStreamBatchFiles();
    const int64 MaxBatchBytes = ResolveMaxAsyncStreamBatchBytes();
    if (RequestedLogicalFileNames.Num() > MaxBatchFiles)
    {
        BroadcastTerminalFailure(
            MakeBatchFileLimitError(RequestedLogicalFileNames.Num(), MaxBatchFiles),
            RequestedLogicalFileNames.Num());
        return;
    }

    RegisterWithGameInstance(GameInstance);

    TArray<FRedFactionAssetStreamResult> Results;
    Results.SetNum(RequestedLogicalFileNames.Num());

    TArray<FRedFactionPendingStreamRead> PendingReads;
    int64 RequestedBytes = 0;
    const double StartTimeSeconds = FPlatformTime::Seconds();

    for (int32 RequestIndex = 0; RequestIndex < RequestedLogicalFileNames.Num(); ++RequestIndex)
    {
        const FString& RequestedLogicalFileName = RequestedLogicalFileNames[RequestIndex];

        FRedFactionAssetStreamResult& Result = Results[RequestIndex];
        Result.RequestId = RequestId;
        Result.LogicalFileName = RequestedLogicalFileName;
        Result.AssetKind = URedFactionInstallSubsystem::ClassifyVirtualFileAssetKind(RequestedLogicalFileName);

        FString TrimmedLogicalFileName = RequestedLogicalFileName;
        TrimmedLogicalFileName.TrimStartAndEndInline();
        if (TrimmedLogicalFileName.IsEmpty())
        {
            Result.Error = TEXT("LogicalFileName must not be empty.");
            continue;
        }

        FString Error;
        if (!InstallSubsystem->ResolveVirtualFileLocation(TrimmedLogicalFileName, Result.Location, Error))
        {
            Result.Error = Error;
            continue;
        }

        Result.LogicalFileName = Result.Location.LogicalFileName;
        Result.AssetKind = URedFactionInstallSubsystem::ClassifyVirtualFileAssetKind(Result.Location.LogicalFileName);
        RequestedBytes += FMath::Max<int64>(0, Result.Location.Size);
        if (RequestedBytes > MaxBatchBytes)
        {
            BroadcastTerminalFailure(FString::Printf(
                TEXT("The virtual-file batch requests %lld bytes; the configured limit is %lld bytes."),
                static_cast<long long>(RequestedBytes),
                static_cast<long long>(MaxBatchBytes)),
                RequestedLogicalFileNames.Num(),
                RequestedBytes);
            return;
        }

        FRedFactionPendingStreamRead& PendingRead = PendingReads.AddDefaulted_GetRef();
        PendingRead.ResultIndex = RequestIndex;
        PendingRead.Location = Result.Location;
    }

    // Resolution can itself discover that the effective root or active mod
    // changed and advance the source epoch. Capture only after every location
    // has been resolved against that current mount identity.
    const uint64 SourceGeneration = InstallSubsystem->GetVirtualFileSourceGeneration();

    bool bLocationsShareCapturedGeneration = SourceGeneration != 0;
    for (const FRedFactionPendingStreamRead& PendingRead : PendingReads)
    {
        if (PendingRead.Location.SourceGeneration <= 0 ||
            static_cast<uint64>(PendingRead.Location.SourceGeneration) != SourceGeneration)
        {
            bLocationsShareCapturedGeneration = false;
            break;
        }
    }
    if (!bLocationsShareCapturedGeneration)
    {
        const FString Error = TEXT("The Red Faction install source changed while this virtual-file batch was being resolved; discarded mixed-source locations.");
        for (FRedFactionAssetStreamResult& Result : Results)
        {
            Result.bSuccess = false;
            Result.bFromCache = false;
            Result.Bytes.Reset();
            Result.Location = FRedFactionVirtualFileLocation();
            Result.Error = Error;
        }
        CompleteStream(MoveTemp(Results), StartTimeSeconds, RequestedBytes, SourceGeneration);
        return;
    }

    // Resolve and budget the complete request before copying any cached
    // payload. Otherwise an over-budget request can transiently retain a large
    // prefix of cached results before a later location trips the limit.
    if (bUseCache)
    {
        for (int32 PendingIndex = PendingReads.Num() - 1; PendingIndex >= 0; --PendingIndex)
        {
            const FRedFactionPendingStreamRead& PendingRead = PendingReads[PendingIndex];
            if (!Results.IsValidIndex(PendingRead.ResultIndex))
            {
                continue;
            }

            FRedFactionAssetStreamResult& Result = Results[PendingRead.ResultIndex];
            TArray<uint8> CachedBytes;
            FString CacheError;
            if (InstallSubsystem->ReadCachedVirtualFileBytesForLocation(
                    Result.Location,
                    CachedBytes,
                    CacheError))
            {
                Result.Bytes = MoveTemp(CachedBytes);
                Result.bSuccess = true;
                Result.bFromCache = true;
                Result.ReadSeconds = 0.0f;
                PendingReads.RemoveAtSwap(PendingIndex, EAllowShrinking::No);
            }
        }
    }

    if (PendingReads.Num() == 0)
    {
        CompleteStream(MoveTemp(Results), StartTimeSeconds, RequestedBytes, SourceGeneration);
        return;
    }

    TWeakObjectPtr<URFStreamVirtualFilesAsyncAction> WeakThis(this);
    const TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> CancellationStateCopy = CancellationState;
    Async(EAsyncExecution::ThreadPool, [WeakThis, CancellationStateCopy, PendingReads = MoveTemp(PendingReads), Results = MoveTemp(Results), StartTimeSeconds, RequestedBytes, SourceGeneration]() mutable
    {
        for (const FRedFactionPendingStreamRead& PendingRead : PendingReads)
        {
            if (CancellationStateCopy.IsValid() && *CancellationStateCopy)
            {
                // The game-thread cancellation already owns the terminal
                // callback. Release retained/cache-hit payloads on this worker.
                Results.Empty();
                return;
            }
            if (!Results.IsValidIndex(PendingRead.ResultIndex))
            {
                continue;
            }

            FRedFactionAssetStreamResult& Result = Results[PendingRead.ResultIndex];
            const double ReadStartSeconds = FPlatformTime::Seconds();

            FString Error;
            if (ReadVirtualFileSliceFromArchive(PendingRead.Location, Result.Bytes, Error, CancellationStateCopy))
            {
                Result.bSuccess = true;
                Result.bFromCache = false;
                Result.Error.Reset();
            }
            else
            {
                Result.bSuccess = false;
                Result.bFromCache = false;
                Result.Error = Error;
                Result.Bytes.Reset();
            }

            Result.ReadSeconds = static_cast<float>(FPlatformTime::Seconds() - ReadStartSeconds);
        }

        AsyncTask(ENamedThreads::GameThread, [WeakThis, Results = MoveTemp(Results), StartTimeSeconds, RequestedBytes, SourceGeneration]() mutable
        {
            if (!WeakThis.IsValid())
            {
                return;
            }

            WeakThis->CompleteStream(MoveTemp(Results), StartTimeSeconds, RequestedBytes, SourceGeneration);
        });
    });
}

void URFStreamVirtualFilesAsyncAction::CompleteStream(
    TArray<FRedFactionAssetStreamResult>&& Results,
    const double StartTimeSeconds,
    const int64 RequestedBytes,
    const uint64 SourceGeneration)
{
    if (bTerminal)
    {
        return;
    }
    bCompleting = true;
    auto ScrubCancelledResults = [this, &Results]()
    {
        if (!CancellationState.IsValid() || !*CancellationState)
        {
            return false;
        }
        for (FRedFactionAssetStreamResult& Result : Results)
        {
            Result.bSuccess = false;
            Result.bFromCache = false;
            Result.Bytes.Empty();
            Result.Location = FRedFactionVirtualFileLocation();
            Result.Error = TEXT("The Red Faction virtual-file stream was cancelled.");
        }
        return true;
    };
    auto BuildSummary = [this, &Results, StartTimeSeconds, RequestedBytes](const int32 CompletedFiles)
    {
        FRedFactionAssetStreamBatchSummary Summary;
        Summary.RequestId = RequestId;
        Summary.RequestedFiles = Results.Num();
        Summary.RequestedBytes = RequestedBytes;
        Summary.CompletedFiles = FMath::Clamp(CompletedFiles, 0, Results.Num());
        for (int32 ResultIndex = 0; ResultIndex < Summary.CompletedFiles; ++ResultIndex)
        {
            const FRedFactionAssetStreamResult& Result = Results[ResultIndex];
            if (Result.bSuccess)
            {
                ++Summary.SuccessfulFiles;
                Summary.CompletedBytes += Result.Bytes.Num();
                if (Result.bFromCache)
                {
                    ++Summary.CacheHits;
                }
            }
            else
            {
                ++Summary.FailedFiles;
            }
        }
        Summary.ElapsedSeconds = static_cast<float>(FPlatformTime::Seconds() - StartTimeSeconds);
        return Summary;
    };

    bool bSourceCurrent = EnsureResultsMatchVirtualFileSource(
        InstallSubsystem.Get(),
        SourceGeneration,
        Results);
    FRedFactionAssetStreamBatchSummary RunningSummary = BuildSummary(0);

    for (int32 ResultIndex = 0; ResultIndex < Results.Num(); ++ResultIndex)
    {
        if (ScrubCancelledResults())
        {
            bSourceCurrent = false;
            RunningSummary = BuildSummary(ResultIndex);
        }
        // Delegates are allowed to change the selected install. Recheck before
        // every cache write so a root switch from an earlier per-file callback
        // cannot repopulate the new source's cache with old payloads.
        if (bSourceCurrent &&
            !EnsureResultsMatchVirtualFileSource(
                InstallSubsystem.Get(),
                SourceGeneration,
                Results))
        {
            bSourceCurrent = false;
            RunningSummary = BuildSummary(ResultIndex);
        }

        FRedFactionAssetStreamResult& Result = Results[ResultIndex];
        if (Result.RequestId.IsEmpty())
        {
            Result.RequestId = RequestId;
        }

        if (bSourceCurrent &&
            Result.bSuccess &&
            bStoreInCache &&
            !Result.bFromCache &&
            InstallSubsystem)
        {
            FString CacheError;
            if (!InstallSubsystem->CacheVirtualFileBytes(Result.Location, Result.Bytes, CacheError))
            {
                Result.bSuccess = false;
                Result.bFromCache = false;
                Result.Bytes.Reset();
                Result.Error = CacheError;
            }
        }

        // A source setting can be changed off-thread between the pre-callback
        // check and cache commit. Reconcile the effective root/mod identity
        // once more before exposing this result to Blueprint delegates.
        if (bSourceCurrent &&
            !EnsureResultsMatchVirtualFileSource(
                InstallSubsystem.Get(),
                SourceGeneration,
                Results))
        {
            bSourceCurrent = false;
            RunningSummary = BuildSummary(ResultIndex);
        }

        ++RunningSummary.CompletedFiles;
        if (Result.bSuccess)
        {
            ++RunningSummary.SuccessfulFiles;
            RunningSummary.CompletedBytes += Result.Bytes.Num();
            if (Result.bFromCache)
            {
                ++RunningSummary.CacheHits;
            }
        }
        else
        {
            ++RunningSummary.FailedFiles;
        }

        RunningSummary.ElapsedSeconds = static_cast<float>(FPlatformTime::Seconds() - StartTimeSeconds);
        OnFileLoaded.Broadcast(Result, RunningSummary);
    }

    // The final per-file callback can also switch roots. Scrub the retained
    // batch before the terminal callback in that case.
    if (bSourceCurrent &&
        !EnsureResultsMatchVirtualFileSource(
            InstallSubsystem.Get(),
            SourceGeneration,
            Results))
    {
        RunningSummary = BuildSummary(Results.Num());
    }

    if (ScrubCancelledResults())
    {
        RunningSummary = BuildSummary(Results.Num());
    }
    bCompleting = false;
    bTerminal = true;
    FRedFactionAssetStreamBatchSummary FinalSummary = RunningSummary;
    FinalSummary.ElapsedSeconds = static_cast<float>(FPlatformTime::Seconds() - StartTimeSeconds);
    OnCompleted.Broadcast(Results, FinalSummary);
    SetReadyToDestroy();
}

void URFStreamVirtualFilesAsyncAction::Cancel()
{
    if (bTerminal)
    {
        return;
    }
    if (CancellationState.IsValid())
    {
        *CancellationState = true;
    }
    // A per-file delegate can cancel synchronously. Let the active completion
    // loop scrub its retained batch and emit its single terminal callback.
    if (!bCompleting)
    {
        BroadcastTerminalFailure(TEXT("The Red Faction virtual-file stream was cancelled."));
    }
}

void URFStreamVirtualFilesAsyncAction::BroadcastTerminalFailure(
    const FString& Error,
    const int32 RequestedFiles,
    const int64 RequestedBytes)
{
    if (bTerminal)
    {
        return;
    }
    bTerminal = true;
    FRedFactionAssetStreamResult Result;
    Result.RequestId = RequestId;
    Result.bSuccess = false;
    Result.Error = Error;

    TArray<FRedFactionAssetStreamResult> Results;
    Results.Add(Result);

    FRedFactionAssetStreamBatchSummary Summary;
    Summary.RequestId = RequestId;
    Summary.RequestedFiles = RequestedFiles == INDEX_NONE
        ? PreflightRequestedFileCount
        : FMath::Max(RequestedFiles, 0);
    Summary.RequestedBytes = FMath::Max<int64>(RequestedBytes, 0);
    Summary.CompletedFiles = 1;
    Summary.FailedFiles = 1;

    OnFileLoaded.Broadcast(Result, Summary);
    OnCompleted.Broadcast(Results, Summary);
    SetReadyToDestroy();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAsyncVirtualFileCancellationTest,
    "UnrealRed.Streaming.AsyncVirtualFileCancellation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAsyncVirtualFileCancellationTest::RunTest(const FString& Parameters)
{
    URFStreamVirtualFilesAsyncAction* BeforeActivation =
        URFStreamVirtualFilesAsyncAction::StreamVirtualFileAsync(nullptr, TEXT("cancelled.bin"), true, true);
    BeforeActivation->Cancel();
    TestTrue(TEXT("Cancellation immediately claims the terminal callback"), BeforeActivation->bTerminal);
    TestTrue(TEXT("Cancellation signals the worker without touching UObjects there"),
        BeforeActivation->CancellationState.IsValid() && *BeforeActivation->CancellationState);
    BeforeActivation->Activate();
    BeforeActivation->Cancel();
    TestFalse(TEXT("A cancelled request cannot start a later worker"), BeforeActivation->bActivated);

    FRedFactionVirtualFileLocation UnopenedLocation;
    UnopenedLocation.LogicalFileName = TEXT("never-opened.bin");
    UnopenedLocation.SourceArchivePath = TEXT("/nonexistent/never-opened.vpp");
    UnopenedLocation.Size = MAX_int32;
    TArray<uint8> Bytes { 1, 2, 3, 4 };
    FString Error;
    TestFalse(TEXT("A cancelled slice stops before opening a file or allocating its requested size"),
        ReadVirtualFileSliceFromArchive(UnopenedLocation, Bytes, Error, BeforeActivation->CancellationState));
    TestTrue(TEXT("The slice explains cancellation"), Error.Contains(TEXT("cancelled")));
    TestEqual(TEXT("Cancellation releases all retained payload allocation"), Bytes.GetAllocatedSize(), SIZE_T{0});

    UGameInstance* GameInstance = NewObject<UGameInstance>();
    URedFactionInstallSubsystem* Subsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);
    URFStreamVirtualFilesAsyncAction* InFlight =
        URFStreamVirtualFilesAsyncAction::StreamVirtualFileAsync(nullptr, TEXT("late.bin"), true, true);
    InFlight->InstallSubsystem = Subsystem;
    InFlight->bActivated = true;
    InFlight->Cancel();
    TArray<FRedFactionAssetStreamResult> LateResults;
    FRedFactionAssetStreamResult& LateResult = LateResults.AddDefaulted_GetRef();
    LateResult.bSuccess = true;
    LateResult.Bytes = { 0x44 };
    LateResult.Location.LogicalFileName = TEXT("late.bin");
    LateResult.Location.Size = 1;
    InFlight->CompleteStream(MoveTemp(LateResults), FPlatformTime::Seconds(), 1,
        Subsystem->GetVirtualFileSourceGeneration());
    FRedFactionAssetStreamCacheStats Stats;
    Subsystem->GetVirtualFileCacheStats(Stats);
    TestEqual(TEXT("Late completion after cancellation cannot repopulate the cache"), Stats.CachedFileCount, 0);
    TestTrue(TEXT("Late completion preserves the original terminal owner"), InFlight->bTerminal);

    URFStreamVirtualFilesAsyncAction* DuringCallback =
        URFStreamVirtualFilesAsyncAction::StreamVirtualFileAsync(nullptr, TEXT("callback.bin"), false, false);
    DuringCallback->bCompleting = true;
    DuringCallback->Cancel();
    TestFalse(TEXT("Callback cancellation defers terminal emission to its active completion loop"), DuringCallback->bTerminal);
    TestTrue(TEXT("Callback cancellation still signals the retained batch immediately"), *DuringCallback->CancellationState);
    DuringCallback->bCompleting = false;
    TArray<FRedFactionAssetStreamResult> CallbackResults;
    CallbackResults.AddDefaulted_GetRef().Bytes = { 0x55 };
    DuringCallback->CompleteStream(MoveTemp(CallbackResults), FPlatformTime::Seconds(), 1, 0);
    TestTrue(TEXT("The deferred cancellation finishes through the single completion owner"), DuringCallback->bTerminal);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAsyncVirtualFileMemoryPolicyTest,
    "UnrealRed.Memory.AsyncVirtualFilePolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAsyncVirtualFileMemoryPolicyTest::RunTest(const FString& Parameters)
{
    const int32 MaxBatchFiles = ResolveMaxAsyncStreamBatchFiles();
    TArray<FString> OversizedRequest;
    OversizedRequest.SetNum(MaxBatchFiles + 1);
    URFStreamVirtualFilesAsyncAction* Action =
        URFStreamVirtualFilesAsyncAction::StreamVirtualFilesAsync(
            nullptr,
            OversizedRequest,
            true,
            true);
    if (!TestNotNull(TEXT("The oversized request still returns a terminal async action"), Action))
    {
        return false;
    }

    TestEqual(
        TEXT("Preflight preserves only the requested count"),
        Action->PreflightRequestedFileCount,
        OversizedRequest.Num());
    TestTrue(
        TEXT("Preflight records a bounded limit error"),
        !Action->PreflightError.IsEmpty());
    TestTrue(
        TEXT("An oversized request does not retain a second string-array copy"),
        Action->RequestedLogicalFileNames.IsEmpty());
    TestEqual(
        TEXT("The rejected request array retains no allocation"),
        static_cast<uint64>(Action->RequestedLogicalFileNames.GetAllocatedSize()),
        uint64{0});

    UGameInstance* GameInstance = NewObject<UGameInstance>();
    URedFactionInstallSubsystem* InstallSubsystem =
        NewObject<URedFactionInstallSubsystem>(GameInstance);
    TArray<FRedFactionAssetStreamResult> Results;
    FRedFactionAssetStreamResult& Result = Results.AddDefaulted_GetRef();
    Result.bSuccess = true;
    Result.Location.LogicalFileName = TEXT("old.bin");
    Result.Location.SourceArchivePath = TEXT("/old/source/archive.vpp");
    Result.Bytes = {1, 2, 3, 4};
    Result.Location.Size = Result.Bytes.Num();
    FString PrimeError;
    if (!TestTrue(TEXT("The source-free fixture explicitly primes an automation cache"),
            InstallSubsystem->CacheVirtualFileBytesForTest(Result.Location, Result.Bytes, PrimeError)))
    {
        return false;
    }

    const uint64 CurrentGeneration = InstallSubsystem->GetVirtualFileSourceGeneration();
    TestTrue(
        TEXT("Matching source generations preserve streamed payloads"),
        EnsureResultsMatchVirtualFileSource(
            InstallSubsystem,
            CurrentGeneration,
            Results));
    TestEqual(TEXT("A current payload remains intact"), Result.Bytes.Num(), 4);

    TestFalse(
        TEXT("A mismatched source generation rejects stale payloads"),
        EnsureResultsMatchVirtualFileSource(
            InstallSubsystem,
            CurrentGeneration + 1,
            Results));
    TestFalse(TEXT("A stale result is not reported as successful"), Result.bSuccess);
    TestTrue(TEXT("A stale payload is emptied immediately"), Result.Bytes.IsEmpty());
    TestEqual(
        TEXT("A stale payload retains no allocation"),
        static_cast<uint64>(Result.Bytes.GetAllocatedSize()),
        uint64{0});
    TestTrue(
        TEXT("A stale archive location is released"),
        Result.Location.SourceArchivePath.IsEmpty());
    TestTrue(
        TEXT("A stale result explains the source-generation rejection"),
        Result.Error.Contains(TEXT("source changed"), ESearchCase::IgnoreCase));
    return !HasAnyErrors();
}
#endif
