#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "RedFactionVirtualFileTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionInstallSubsystem.generated.h"

struct FRedFactionVirtualFileCacheEntry
{
    FRedFactionVirtualFileLocation Location;
    TArray<uint8> Bytes;
    uint64 SourceGeneration = 0;
    int64 LastAccessSerial = 0;
    double LastAccessTimeSeconds = 0.0;
};

// Metadata observations keep mounted offsets and decoded caches tied to the
// files that produced them. Content-preserving timestamp edits still require
// the explicit same-root refresh operation.
struct FRedFactionInstallSourceFileStamp
{
    int64 Size = -1;
    FDateTime ModificationTime;
    FDateTime CreationTime;
    bool bValid = false;
    bool bDirectory = false;
};

UCLASS()
class UNREALRED_API URedFactionInstallSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    UFUNCTION(BlueprintPure, Category="Red Faction|Install")
    bool HasValidInstallRoot() const;

    UFUNCTION(BlueprintPure, Category="Red Faction|Install")
    FString GetResolvedInstallRoot() const;

    // A changed value means captured locations and payloads belong to an
    // install source that is no longer active. Call the synchronizing accessor
    // when a long-lived higher-level cache needs the effective root/mod epoch.
    uint64 GetVirtualFileSourceGeneration() const { return VirtualFileSourceGeneration; }
    uint64 SynchronizeVirtualFileSourceGeneration(bool bForcePhysicalRefresh = false) const;
    bool IsVirtualFileSourceGenerationCurrent(uint64 ExpectedGeneration) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Install")
    bool SetRuntimeInstallRootOverride(const FString& AbsoluteInstallRoot, FString& OutError);

    // Checks the folder and keeps it for the next start. The current source does not change.
    bool RememberInstallRoot(const FString& InstallRoot, FString& OutError) const;

    // The folder that was saved when this game started.
    const FString& GetSavedInstallRoot() const { return SavedInstallRoot; }

    // True once per game start, when the saved folder should load without the browse panel.
    bool ConsumeStartupAutoLoad(bool bUnattended, const FString& CommandLine);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Install")
    bool EnumerateInstallFiles(const FString& RelativeDirectory, bool bRecursive, TArray<FString>& OutFiles, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    bool ReadInstallFileBytes(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    bool ReadInstallFileText(const FString& RelativePath, FString& OutText, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|VFS")
    bool EnumerateKnownArchives(TArray<FString>& OutArchivePaths, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|VFS")
    bool EnumerateVirtualFiles(TArray<FRedFactionVirtualFileLocation>& OutFiles, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Scan")
    bool ScanImportableAssets(FRedFactionAssetScanResults& OutResults, FString& OutError) const;

    UFUNCTION(BlueprintPure, Category="Red Faction|Streaming")
    static ERedFactionStreamedAssetKind ClassifyVirtualFileAssetKind(const FString& LogicalFileName);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    bool BuildAssetStreamManifest(FRedFactionAssetStreamManifest& OutManifest, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    bool GetStreamableVirtualFilesByKind(ERedFactionStreamedAssetKind AssetKind, TArray<FString>& OutLogicalFileNames, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    bool ReadVirtualFileBytesCached(const FString& LogicalFileName, bool bAllowCacheWrite, TArray<uint8>& OutBytes, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    bool ReadCachedVirtualFileBytes(const FString& LogicalFileName, TArray<uint8>& OutBytes, FString& OutError) const;

    // C++ streaming path that additionally binds a cache hit to the freshly
    // resolved physical source, offset, size, and source generation.
    bool ReadCachedVirtualFileBytesForLocation(
        const FRedFactionVirtualFileLocation& ExpectedLocation,
        TArray<uint8>& OutBytes,
        FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    bool CacheVirtualFileBytes(const FRedFactionVirtualFileLocation& FileLocation, const TArray<uint8>& Bytes, FString& OutError);

#if WITH_DEV_AUTOMATION_TESTS
    // Explicitly bypasses production source provenance for isolated parser and
    // memory-policy fixtures that have no mounted Red Faction install.
    bool CacheVirtualFileBytesForTest(
        const FRedFactionVirtualFileLocation& FileLocation,
        const TArray<uint8>& Bytes,
        FString& OutError);
#endif

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    void ClearVirtualFileCache();

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    void SetVirtualFileCacheBudgetBytes(int64 CacheBudgetBytes);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Streaming")
    void GetVirtualFileCacheStats(FRedFactionAssetStreamCacheStats& OutStats) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|VFS")
    bool ReadVirtualFileBytes(const FString& LogicalFileName, TArray<uint8>& OutBytes, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|VFS")
    bool ResolveVirtualFileLocation(const FString& LogicalFileName, FRedFactionVirtualFileLocation& OutLocation, FString& OutError) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|VFS")
    bool SummarizeVirtualRfl(const FString& LogicalFileName, FRedFactionRflSummary& OutSummary, FString& OutError) const;

    bool ResolveInstallFilePath(const FString& RelativePath, FString& OutAbsolutePath, FString* OutError = nullptr) const;
    bool IsInstallFileLocationCurrent(const FString& RelativePath, const FString& ExpectedAbsolutePath, uint64 ExpectedGeneration) const;

private:
    bool TryNormalizeInstallRoot(const FString& CandidateRoot, FString& OutNormalizedRoot, FString* OutError = nullptr) const;
    FString ResolveInstallRoot(FString* OutError = nullptr) const;
    bool EnsurePathStaysUnderInstallRoot(const FString& InstallRoot, const FString& AbsolutePath, FString* OutError = nullptr) const;
    bool EnsureVirtualFileIndex(TArray<FString>* OutArchivePaths, FString* OutError, bool bForcePhysicalRefresh = false) const;
    bool IsVirtualFileSourceSnapshotCurrent() const;
    void CaptureVirtualFileSourcePath(const FString& AbsolutePath) const;
    void DiscoverArchivePaths(const FString& InstallRoot, const FString& ActiveModName, TArray<FString>& OutArchivePaths) const;
    bool ReadArchiveBytes(const FRedFactionVirtualFileLocation& FileLocation, TArray<uint8>& OutBytes, FString& OutError) const;
    void AdvanceVirtualFileSourceGeneration() const;
    void ClearVirtualFileCacheForSourceChange() const;
    static FString MakeVirtualFileCacheKey(const FRedFactionVirtualFileLocation& FileLocation);
    bool CacheVirtualFileBytesInternal(
        const FRedFactionVirtualFileLocation& FileLocation,
        const TArray<uint8>& Bytes,
        bool bValidateActiveSource,
        FString& OutError);
    void TrimVirtualFileCache_NoLock();
    static FString NormalizeLogicalFileName(const FString& LogicalFileName);

    UPROPERTY(Transient)
    FString RuntimeInstallRootOverride;
    FString SavedInstallRoot;
    bool bStartupAutoLoadConsumed = false;

    // One normalized candidate per subsystem; directory contents are reused
    // only while both native metadata observations remain current.
    mutable FString CachedRootDiscoveryParent;
    mutable FString CachedRootDiscoveryDataChild;
    mutable FRedFactionInstallSourceFileStamp CachedRootDiscoveryParentStamp;
    mutable FRedFactionInstallSourceFileStamp CachedRootDiscoveryDataChildStamp;
    mutable bool bCachedRootUsesDataChild = false;

    mutable FString CachedVirtualIndexRoot;
    mutable FString CachedVirtualIndexActiveModName;
    mutable TArray<FString> CachedArchivePaths;
    mutable TMap<FString, FRedFactionVirtualFileLocation> CachedVirtualFiles;
    mutable TMap<FString, FRedFactionVirtualFileLocation> CachedVppVirtualFiles;
    mutable TMap<FString, FRedFactionInstallSourceFileStamp> CachedVirtualSourceStamps;
    mutable uint64 LastVirtualSourceSnapshotFrame = MAX_uint64;
    // The last installation folder found to be there, and in which frame.
    mutable uint64 RootCheckedInFrame = MAX_uint64;
    mutable FString RootCheckedCandidate;
    mutable FString RootCheckedResult;
    mutable FCriticalSection VirtualFileCacheCriticalSection;
    mutable TMap<FString, FRedFactionVirtualFileCacheEntry> CachedVirtualFileBytes;
    mutable int64 CachedVirtualFileBytesTotal = 0;
    mutable int64 VirtualFileCacheAccessSerial = 0;
#if WITH_DEV_AUTOMATION_TESTS
    bool bAllowAutomationCacheOnlyReads = false;
#endif
    int64 VirtualFileCacheBudgetBytes = 64 * 1024 * 1024;
    mutable uint64 VirtualFileSourceGeneration = 1;
    bool bInstallSourceDeinitialized = false;
};
