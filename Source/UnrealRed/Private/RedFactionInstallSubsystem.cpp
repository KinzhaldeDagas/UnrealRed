#include "RedFactionInstallSubsystem.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Engine/GameInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSettings.h"
#include "RedFactionSavedInstall.h"
#include "RedFactionVppMountOrder.h"
#include "RedFactionVirtualFileSourceIdentity.h"
#include "RedFactionInstallSourceSnapshot.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "RFStreamVirtualFilesAsyncAction.h"
#include "Misc/Guid.h"
#if PLATFORM_MAC || PLATFORM_LINUX
#include <fcntl.h>
#endif
#endif

namespace RedFaction
{
    static constexpr uint32 RflSignature = 0xD4BADA55u;

    static constexpr uint32 RflEnd = 0x00000000u;
    static constexpr uint32 RflStaticGeometry = 0x00000100u;
    static constexpr uint32 RflGeomodRegions = 0x00000200u;
    static constexpr uint32 RflLights = 0x00000300u;
    static constexpr uint32 RflMpRespawns = 0x00000700u;
    static constexpr uint32 RflLevelProperties = 0x00000900u;
    static constexpr uint32 RflLightmaps = 0x00001200u;
    static constexpr uint32 RflGeometryRecordCache00002000 = 0x00002000u;
    static constexpr uint32 RflEntities = 0x00030000u;
    static constexpr uint32 RflItems = 0x00040000u;
    static constexpr uint32 RflClutters = 0x00050000u;
    static constexpr uint32 RflTriggers = 0x00060000u;
    static constexpr uint32 RflPlayerStart = 0x00070000u;
    static constexpr uint32 RflLevelInfo = 0x01000000u;
    static constexpr uint32 RflGeometryRecordCache02000000 = 0x02000000u;
}

#pragma pack(push, 1)
struct FRedFactionVppHeaderRaw
{
    uint32 Signature;
    uint32 Version;
    uint32 FileCount;
    uint32 ArchiveSize;
};

struct FRedFactionVppEntryRaw
{
    ANSICHAR FileName[60];
    uint32 FileSize;
};

struct FRedFactionRflHeaderRaw
{
    uint32 Signature;
    uint32 Version;
    uint32 Timestamp;
    uint32 PlayerStartOffset;
    uint32 LevelInfoOffset;
    uint32 SectionsCount;
    uint32 UnknownSize;
};

struct FRedFactionRflSectionHeaderRaw
{
    uint32 Type;
    uint32 Size;
};
#pragma pack(pop)

namespace
{
    constexpr int64 BytesPerMiB = 1024ll * 1024ll;
#if WITH_DEV_AUTOMATION_TESTS
    uint64 RootDirectoryDiscoveryPasses = 0;
#endif

    struct FRedFactionVppReverseEntryRecord
    {
        int32 EntryIndex = 0;
        FString LogicalFileName;
        int64 Offset = 0;
        int64 Size = 0;
        FString Extension;
    };

    struct FRedFactionVppReverseArchiveReport
    {
        FString ArchivePath;
        FString RelativeArchivePath;
        uint32 HeaderVersion = 0;
        uint32 HeaderFileCount = 0;
        uint32 HeaderArchiveSize = 0;
        int64 ActualArchiveSize = 0;
        int64 FileTableOffset = 0;
        int64 DataOffset = 0;
        TArray<FRedFactionVppReverseEntryRecord> Entries;
        TMap<FString, int32> ExtensionCounts;
    };

    struct FRedFactionVppReverseDuplicateRecord
    {
        FString LogicalFileName;
        FString ExistingArchivePath;
        FString ReplacementArchivePath;
        int64 ExistingOffset = 0;
        int64 ExistingSize = 0;
        int64 ReplacementOffset = 0;
        int64 ReplacementSize = 0;
    };

    int64 AlignToBoundary(const int64 Value, const int64 Alignment)
    {
        return (Value + Alignment - 1) & ~(Alignment - 1);
    }

    // RF.i64: rf_vfile_is_special_path @ 0x005922D0 checks drive-colon,
    // leading slash, and leading backslash before the relative VFile lookup.
    bool IsNativeSpecialVirtualFileRequest(const FString& Request)
    {
        return (Request.Len() > 1 && Request[1] == TEXT(':')) ||
            Request.StartsWith(TEXT("/")) ||
            Request.StartsWith(TEXT("\\"));
    }

    bool DirectoryContainsVppLikeFiles(const FString& Directory)
    {
        if (!IFileManager::Get().DirectoryExists(*Directory))
        {
            return false;
        }

        TSet<FString> ArchiveFiles;
        RedFactionVppMount::AddDirectArchives(Directory, ArchiveFiles);
        for (const FString& ArchivePath : ArchiveFiles)
        {
            if (RedFactionVppMount::IsRetailArchive(ArchivePath))
            {
                return true;
            }
        }
        return false;
    }

    enum class ERfLooseSearchRoot : uint8
    {
        Base,
        Movies,
        DataConfig,
        Savegame,
        VppContainer,
    };

    bool IsCapturedRfLooseAssetFileNameForRoot(
        const FString& FileName,
        const ERfLooseSearchRoot SearchRoot)
    {
        const FString Extension = FPaths::GetExtension(FileName, false);
        if (SearchRoot == ERfLooseSearchRoot::Movies)
        {
            return Extension.Equals(TEXT("bik"), ESearchCase::IgnoreCase);
        }
        if (SearchRoot == ERfLooseSearchRoot::DataConfig)
        {
            return Extension.Equals(TEXT("cfg"), ESearchCase::IgnoreCase);
        }
        if (SearchRoot == ERfLooseSearchRoot::Savegame)
        {
            return Extension.Equals(TEXT("svl"), ESearchCase::IgnoreCase);
        }
        if (SearchRoot == ERfLooseSearchRoot::VppContainer)
        {
            return Extension.Equals(TEXT("vpp"), ESearchCase::IgnoreCase);
        }

        static const TCHAR* const BaseExtensions[] = {
            TEXT("vpp"), TEXT("plr"), TEXT("txt"), TEXT("map"),
            TEXT("bty"), TEXT("btz"), TEXT("ver"),
        };
        for (const TCHAR* CapturedExtension : BaseExtensions)
        {
            if (Extension.Equals(CapturedExtension, ESearchCase::IgnoreCase))
            {
                return true;
            }
        }
        return false;
    }

    bool TryFindChildDirectoryIgnoreCase(const FString& ParentDirectory, const FString& DesiredLeafName, FString& OutChildDirectory)
    {
        OutChildDirectory.Reset();
#if WITH_DEV_AUTOMATION_TESTS
        ++RootDirectoryDiscoveryPasses;
#endif

        TArray<FString> ChildDirectories;
        IFileManager::Get().FindFiles(ChildDirectories, *(FPaths::Combine(ParentDirectory, TEXT("*"))), false, true);
        for (const FString& ChildDirectoryName : ChildDirectories)
        {
            if (ChildDirectoryName.Equals(DesiredLeafName, ESearchCase::IgnoreCase))
            {
                OutChildDirectory = FPaths::Combine(ParentDirectory, ChildDirectoryName);
                FPaths::NormalizeDirectoryName(OutChildDirectory);
                return true;
            }
        }

        return false;
    }

    FString DescribeRflSectionType(const uint32 SectionType)
    {
        switch (SectionType)
        {
            case RedFaction::RflEnd: return TEXT("End");
            case RedFaction::RflStaticGeometry: return TEXT("Static Geometry");
            case RedFaction::RflGeomodRegions: return TEXT("GeoMod Regions");
            case RedFaction::RflLights: return TEXT("Lights");
            case RedFaction::RflMpRespawns: return TEXT("MP Respawns");
            case RedFaction::RflLevelProperties: return TEXT("Level Properties");
            case RedFaction::RflLightmaps: return TEXT("Lightmaps");
            case RedFaction::RflGeometryRecordCache00002000: return TEXT("geometry_record_cache_0x00002000");
            case RedFaction::RflEntities: return TEXT("Entities");
            case RedFaction::RflItems: return TEXT("Items");
            case RedFaction::RflClutters: return TEXT("Clutters");
            case RedFaction::RflTriggers: return TEXT("Triggers");
            case RedFaction::RflPlayerStart: return TEXT("Player Start");
            case RedFaction::RflLevelInfo: return TEXT("Level Info");
            case RedFaction::RflGeometryRecordCache02000000: return TEXT("geometry_record_cache_0x02000000");
            default:
                return FString::Printf(TEXT("0x%08X"), SectionType);
        }
    }

    bool ReadRflString(const TArray<uint8>& Bytes, int64& Cursor, FString& OutString, FString* OutError)
    {
        OutString.Reset();

        if (Cursor + static_cast<int64>(sizeof(uint16)) > Bytes.Num())
        {
            if (OutError)
            {
                *OutError = TEXT("Unexpected end of RFL while reading string length.");
            }
            return false;
        }

        uint16 Length = 0;
        FMemory::Memcpy(&Length, Bytes.GetData() + Cursor, sizeof(uint16));
        Cursor += sizeof(uint16);

        if (Cursor + Length > Bytes.Num())
        {
            if (OutError)
            {
                *OutError = TEXT("Unexpected end of RFL while reading string payload.");
            }
            return false;
        }

        if (Length > 0)
        {
            TArray<ANSICHAR> TempChars;
            TempChars.SetNumUninitialized(Length + 1);
            FMemory::Memcpy(TempChars.GetData(), Bytes.GetData() + Cursor, Length);
            TempChars[Length] = '\0';
            OutString = ANSI_TO_TCHAR(TempChars.GetData());
        }

        Cursor += Length;
        return true;
    }

    FString MakeReverseSafeName(const FString& InName)
    {
        FString SafeName = InName;
        SafeName.ReplaceInline(TEXT("\\"), TEXT("_"));
        SafeName.ReplaceInline(TEXT("/"), TEXT("_"));
        SafeName.ReplaceInline(TEXT(":"), TEXT("_"));
        SafeName.ReplaceInline(TEXT("*"), TEXT("_"));
        SafeName.ReplaceInline(TEXT("?"), TEXT("_"));
        SafeName.ReplaceInline(TEXT("\""), TEXT("_"));
        SafeName.ReplaceInline(TEXT("<"), TEXT("_"));
        SafeName.ReplaceInline(TEXT(">"), TEXT("_"));
        SafeName.ReplaceInline(TEXT("|"), TEXT("_"));
        SafeName.ReplaceInline(TEXT(" "), TEXT("_"));
        return SafeName;
    }

    FString MakeReverseRelativePath(const FString& InstallRoot, const FString& AbsolutePath)
    {
        FString RelativePath = AbsolutePath;
        if (!InstallRoot.IsEmpty())
        {
            FPaths::MakePathRelativeTo(RelativePath, *InstallRoot);
        }

        FPaths::NormalizeFilename(RelativePath);
        return RelativePath;
    }

    FString GetReversedVppRootDirectory()
    {
#if WITH_EDITOR
        return FPaths::Combine(FPaths::ProjectDir(), TEXT("reversed"), TEXT("vpp"));
#else
        return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("RedFactionReverse"), TEXT("vpp"));
#endif
    }

    bool ShouldWriteVppReverseReports()
    {
#if WITH_EDITOR
        // Automation fixtures must not overwrite the checked-in retail reverse
        // corpus. Developers can still opt in when intentionally capturing it.
        if (GIsAutomationTesting)
            return FParse::Param(FCommandLine::Get(), TEXT("RFReverseCaptureDuringAutomation"));
        return GIsEditor || IsRunningCommandlet() || FParse::Param(FCommandLine::Get(), TEXT("RFReverseCapture"));
#else
        return FParse::Param(FCommandLine::Get(), TEXT("RFReverseCapture"));
#endif
    }

    int32 GetStreamingPriorityForKind(const ERedFactionStreamedAssetKind AssetKind)
    {
        switch (AssetKind)
        {
            case ERedFactionStreamedAssetKind::Level:
                return 1000;

            case ERedFactionStreamedAssetKind::CharacterMesh:
            case ERedFactionStreamedAssetKind::StaticMesh:
                return 900;

            case ERedFactionStreamedAssetKind::Animation:
                return 800;

            case ERedFactionStreamedAssetKind::Table:
                return 700;

            case ERedFactionStreamedAssetKind::Texture:
                return 600;

            case ERedFactionStreamedAssetKind::Audio:
                return 400;

            case ERedFactionStreamedAssetKind::Movie:
                return 200;

            case ERedFactionStreamedAssetKind::Unknown:
            default:
                return 0;
        }
    }

    bool IsPrimaryPreviewStreamAsset(const ERedFactionStreamedAssetKind AssetKind)
    {
        return AssetKind == ERedFactionStreamedAssetKind::Level ||
            AssetKind == ERedFactionStreamedAssetKind::StaticMesh ||
            AssetKind == ERedFactionStreamedAssetKind::CharacterMesh ||
            AssetKind == ERedFactionStreamedAssetKind::Table ||
            AssetKind == ERedFactionStreamedAssetKind::Texture;
    }

    void IncrementManifestKindCount(FRedFactionAssetStreamManifest& Manifest, const ERedFactionStreamedAssetKind AssetKind)
    {
        switch (AssetKind)
        {
            case ERedFactionStreamedAssetKind::Level:
                ++Manifest.LevelCount;
                break;

            case ERedFactionStreamedAssetKind::StaticMesh:
            case ERedFactionStreamedAssetKind::CharacterMesh:
                ++Manifest.MeshCount;
                break;

            case ERedFactionStreamedAssetKind::Animation:
                ++Manifest.AnimationCount;
                break;

            case ERedFactionStreamedAssetKind::Table:
                ++Manifest.TableCount;
                break;

            case ERedFactionStreamedAssetKind::Texture:
                ++Manifest.TextureCount;
                break;

            case ERedFactionStreamedAssetKind::Audio:
                ++Manifest.AudioCount;
                break;

            case ERedFactionStreamedAssetKind::Movie:
                ++Manifest.MovieCount;
                break;

            case ERedFactionStreamedAssetKind::Unknown:
            default:
                ++Manifest.OtherCount;
                break;
        }
    }

    void WriteVppReverseReports(
        const FString& InstallRoot,
        const TArray<FRedFactionVppReverseArchiveReport>& ArchiveReports,
        const TMap<FString, FRedFactionVirtualFileLocation>& VirtualFiles,
        const TArray<FString>& IndexingErrors,
        const TArray<FRedFactionVppReverseDuplicateRecord>& DuplicateRecords)
    {
        if (!ShouldWriteVppReverseReports())
        {
            return;
        }

        const FString OutputRoot = GetReversedVppRootDirectory();
        const FString ArchivesRoot = FPaths::Combine(OutputRoot, TEXT("archives"));
        IFileManager::Get().MakeDirectory(*ArchivesRoot, true);

        TMap<FString, int32> GlobalExtensionCounts;
        TArray<FString> SortedLogicalNames;
        VirtualFiles.GetKeys(SortedLogicalNames);
        SortedLogicalNames.Sort();
        for (const FString& LogicalFileName : SortedLogicalNames)
        {
            const FString Extension = FPaths::GetExtension(LogicalFileName, true).ToLower();
            GlobalExtensionCounts.FindOrAdd(Extension.IsEmpty() ? TEXT("<none>") : Extension) += 1;
        }

        FString IndexSummary;
        IndexSummary += FString::Printf(TEXT("install_root=%s\n"), *InstallRoot);
        IndexSummary += FString::Printf(TEXT("archive_count=%d\n"), ArchiveReports.Num());
        IndexSummary += FString::Printf(TEXT("indexed_virtual_file_count=%d\n"), VirtualFiles.Num());
        IndexSummary += FString::Printf(TEXT("duplicate_logical_name_count=%d\n"), DuplicateRecords.Num());

        IndexSummary += TEXT("\n[indexing_errors]\n");
        for (const FString& IndexingError : IndexingErrors)
        {
            IndexSummary += IndexingError + TEXT("\n");
        }

        IndexSummary += TEXT("\n[virtual_file_extensions]\n");
        TArray<FString> SortedExtensions;
        GlobalExtensionCounts.GetKeys(SortedExtensions);
        SortedExtensions.Sort();
        for (const FString& Extension : SortedExtensions)
        {
            IndexSummary += FString::Printf(TEXT("%s=%d\n"), *Extension, GlobalExtensionCounts[Extension]);
        }

        IndexSummary += TEXT("\n[archives]\n");
        for (const FRedFactionVppReverseArchiveReport& ArchiveReport : ArchiveReports)
        {
            IndexSummary += FString::Printf(
                TEXT("archive=%s header_version=%u header_file_count=%u indexed_entries=%d header_archive_size=%u actual_archive_size=%lld file_table_offset=%lld data_offset=%lld\n"),
                *ArchiveReport.RelativeArchivePath,
                ArchiveReport.HeaderVersion,
                ArchiveReport.HeaderFileCount,
                ArchiveReport.Entries.Num(),
                ArchiveReport.HeaderArchiveSize,
                static_cast<long long>(ArchiveReport.ActualArchiveSize),
                static_cast<long long>(ArchiveReport.FileTableOffset),
                static_cast<long long>(ArchiveReport.DataOffset));
        }

        IndexSummary += TEXT("\n[duplicates]\n");
        for (const FRedFactionVppReverseDuplicateRecord& DuplicateRecord : DuplicateRecords)
        {
            IndexSummary += FString::Printf(
                TEXT("logical=%s existing=%s@%lld:%lld replacement=%s@%lld:%lld\n"),
                *DuplicateRecord.LogicalFileName,
                *MakeReverseRelativePath(InstallRoot, DuplicateRecord.ExistingArchivePath),
                static_cast<long long>(DuplicateRecord.ExistingOffset),
                static_cast<long long>(DuplicateRecord.ExistingSize),
                *MakeReverseRelativePath(InstallRoot, DuplicateRecord.ReplacementArchivePath),
                static_cast<long long>(DuplicateRecord.ReplacementOffset),
                static_cast<long long>(DuplicateRecord.ReplacementSize));
        }

        FFileHelper::SaveStringToFile(IndexSummary, *FPaths::Combine(OutputRoot, TEXT("index_summary.txt")));

        FString VirtualFilesSummary;
        VirtualFilesSummary += FString::Printf(TEXT("install_root=%s\n"), *InstallRoot);
        VirtualFilesSummary += FString::Printf(TEXT("virtual_file_count=%d\n"), VirtualFiles.Num());
        VirtualFilesSummary += TEXT("\n[files]\n");
        for (const FString& LogicalFileName : SortedLogicalNames)
        {
            const FRedFactionVirtualFileLocation& FileLocation = VirtualFiles[LogicalFileName];
            VirtualFilesSummary += FString::Printf(
                TEXT("logical=%s archive=%s offset=%lld size=%lld\n"),
                *FileLocation.LogicalFileName,
                *MakeReverseRelativePath(InstallRoot, FileLocation.SourceArchivePath),
                static_cast<long long>(FileLocation.Offset),
                static_cast<long long>(FileLocation.Size));
        }
        FFileHelper::SaveStringToFile(VirtualFilesSummary, *FPaths::Combine(OutputRoot, TEXT("virtual_files.txt")));

        for (const FRedFactionVppReverseArchiveReport& ArchiveReport : ArchiveReports)
        {
            const FString ArchiveDirectory = FPaths::Combine(ArchivesRoot, MakeReverseSafeName(ArchiveReport.RelativeArchivePath));
            IFileManager::Get().MakeDirectory(*ArchiveDirectory, true);

            FString ArchiveSummary;
            ArchiveSummary += FString::Printf(TEXT("archive=%s\n"), *ArchiveReport.RelativeArchivePath);
            ArchiveSummary += FString::Printf(TEXT("archive_path=%s\n"), *ArchiveReport.ArchivePath);
            ArchiveSummary += FString::Printf(TEXT("header_version=%u\n"), ArchiveReport.HeaderVersion);
            ArchiveSummary += FString::Printf(TEXT("header_file_count=%u\n"), ArchiveReport.HeaderFileCount);
            ArchiveSummary += FString::Printf(TEXT("indexed_entries=%d\n"), ArchiveReport.Entries.Num());
            ArchiveSummary += FString::Printf(TEXT("header_archive_size=%u\n"), ArchiveReport.HeaderArchiveSize);
            ArchiveSummary += FString::Printf(TEXT("actual_archive_size=%lld\n"), static_cast<long long>(ArchiveReport.ActualArchiveSize));
            ArchiveSummary += FString::Printf(TEXT("file_table_offset=%lld\n"), static_cast<long long>(ArchiveReport.FileTableOffset));
            ArchiveSummary += FString::Printf(TEXT("data_offset=%lld\n"), static_cast<long long>(ArchiveReport.DataOffset));

            ArchiveSummary += TEXT("\n[extension_counts]\n");
            TArray<FString> ArchiveExtensions;
            ArchiveReport.ExtensionCounts.GetKeys(ArchiveExtensions);
            ArchiveExtensions.Sort();
            for (const FString& Extension : ArchiveExtensions)
            {
                ArchiveSummary += FString::Printf(TEXT("%s=%d\n"), *Extension, ArchiveReport.ExtensionCounts[Extension]);
            }

            ArchiveSummary += TEXT("\n[entries]\n");
            for (const FRedFactionVppReverseEntryRecord& Entry : ArchiveReport.Entries)
            {
                ArchiveSummary += FString::Printf(
                    TEXT("index=%d logical=%s extension=%s offset=%lld size=%lld\n"),
                    Entry.EntryIndex,
                    *Entry.LogicalFileName,
                    *Entry.Extension,
                    static_cast<long long>(Entry.Offset),
                    static_cast<long long>(Entry.Size));
            }

            FFileHelper::SaveStringToFile(ArchiveSummary, *FPaths::Combine(ArchiveDirectory, TEXT("manifest.txt")));
        }
    }
}

void URedFactionInstallSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    SavedInstallRoot = RedFactionSavedInstall::GetRoot();
    bInstallSourceDeinitialized = false;

    const URedFactionInstallSettings* Settings = GetDefault<URedFactionInstallSettings>();
    const int32 ConfiguredBudgetMiB = Settings
        ? FMath::Clamp(Settings->VirtualFileCacheBudgetMiB, 0, 4096)
        : 64;
    VirtualFileCacheBudgetBytes = static_cast<int64>(ConfiguredBudgetMiB) * BytesPerMiB;

    int32 CommandLineBudgetMiB = INDEX_NONE;
    if (FParse::Value(FCommandLine::Get(), TEXT("RFVirtualFileCacheMiB="), CommandLineBudgetMiB))
    {
        VirtualFileCacheBudgetBytes =
            static_cast<int64>(FMath::Clamp(CommandLineBudgetMiB, 0, 4096)) * BytesPerMiB;
    }
}

void URedFactionInstallSubsystem::Deinitialize()
{
    bInstallSourceDeinitialized = true;
    AdvanceVirtualFileSourceGeneration();
    ClearVirtualFileCache();
    CachedVirtualFiles.Empty();
    CachedVppVirtualFiles.Empty();
    CachedVirtualSourceStamps.Empty();
    CachedArchivePaths.Empty();
    CachedVirtualIndexRoot.Empty();
    CachedVirtualIndexActiveModName.Empty();
    RuntimeInstallRootOverride.Empty();
    CachedRootDiscoveryParent.Empty();
    CachedRootDiscoveryDataChild.Empty();
#if WITH_DEV_AUTOMATION_TESTS
    bAllowAutomationCacheOnlyReads = false;
#endif
    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    Super::Deinitialize();
}

void URedFactionInstallSubsystem::AdvanceVirtualFileSourceGeneration() const
{
    ++VirtualFileSourceGeneration;
    if (VirtualFileSourceGeneration == 0)
    {
        // Zero is reserved as an obviously uncaptured/invalid epoch.
        ++VirtualFileSourceGeneration;
    }
}

uint64 URedFactionInstallSubsystem::SynchronizeVirtualFileSourceGeneration(const bool bForcePhysicalRefresh) const
{
    FString IgnoredError;
    return EnsureVirtualFileIndex(nullptr, &IgnoredError, bForcePhysicalRefresh) ? VirtualFileSourceGeneration : 0;
}

bool URedFactionInstallSubsystem::IsVirtualFileSourceGenerationCurrent(const uint64 ExpectedGeneration) const
{
    if (bInstallSourceDeinitialized)
    {
        return false;
    }
#if WITH_DEV_AUTOMATION_TESTS
    // Only explicitly primed automation caches may publish without a source.
    // A production owner must not become current again after source loss has
    // cleared its index, even if the caller captured the new invalid epoch.
    if (bAllowAutomationCacheOnlyReads && CachedVirtualIndexRoot.IsEmpty())
    {
        return ExpectedGeneration != 0 && VirtualFileSourceGeneration == ExpectedGeneration;
    }
#endif

    FString IgnoredError;
    if (!EnsureVirtualFileIndex(nullptr, &IgnoredError, true))
    {
        return false;
    }
    return ExpectedGeneration != 0 && VirtualFileSourceGeneration == ExpectedGeneration;
}

bool URedFactionInstallSubsystem::HasValidInstallRoot() const
{
    return !ResolveInstallRoot(nullptr).IsEmpty();
}

FString URedFactionInstallSubsystem::GetResolvedInstallRoot() const
{
    return ResolveInstallRoot(nullptr);
}

bool URedFactionInstallSubsystem::SetRuntimeInstallRootOverride(const FString& AbsoluteInstallRoot, FString& OutError)
{
    if (bInstallSourceDeinitialized)
    {
        OutError = TEXT("The Red Faction install subsystem has shut down.");
        return false;
    }
    // Explicit selection/refresh must also re-enumerate directories, including
    // changes hidden by filesystem timestamp precision.
    CachedRootDiscoveryParent.Empty();
    CachedRootDiscoveryDataChild.Empty();
    FString NormalizedRoot;
    if (!TryNormalizeInstallRoot(AbsoluteInstallRoot, NormalizedRoot, &OutError))
    {
        return false;
    }

    // A successful setter call is also the supported refresh operation. Every
    // index/cache reset must start a new source epoch, including same-root
    // refreshes, so an older async read cannot repopulate the cleared cache.
    AdvanceVirtualFileSourceGeneration();
    RuntimeInstallRootOverride = NormalizedRoot;
#if WITH_DEV_AUTOMATION_TESTS
    bAllowAutomationCacheOnlyReads = false;
#endif
    CachedVirtualIndexRoot.Empty();
    CachedVirtualIndexActiveModName.Empty();
    CachedArchivePaths.Empty();
    CachedVirtualFiles.Empty();
    CachedVppVirtualFiles.Empty();
    CachedVirtualSourceStamps.Empty();
    ClearVirtualFileCache();
    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::RememberInstallRoot(const FString& InstallRoot, FString& OutError) const
{
    FString NormalizedRoot;
    if (!TryNormalizeInstallRoot(InstallRoot, NormalizedRoot, &OutError)) return false;
    RedFactionSavedInstall::SetRoot(NormalizedRoot);
    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::ConsumeStartupAutoLoad(const bool bUnattended, const FString& CommandLine)
{
    if (bStartupAutoLoadConsumed) return false;
    bStartupAutoLoadConsumed = true;
    if (bUnattended || SavedInstallRoot.IsEmpty() || !RedFactionSavedInstall::IsAutoLoadEnabled() ||
        FParse::Param(*CommandLine, TEXT("RFNoAutoLoad")) || FParse::Param(*CommandLine, TEXT("RFAutoStart")))
    {
        return false;
    }
    // A different folder on the command line was chosen for this run only.
    const FString Root = ResolveInstallRoot(nullptr);
    return Root.IsEmpty() || FPaths::IsSamePath(Root, SavedInstallRoot);
}

bool URedFactionInstallSubsystem::EnumerateInstallFiles(const FString& RelativeDirectory, bool bRecursive, TArray<FString>& OutFiles, FString& OutError) const
{
    OutFiles.Reset();

    FString InstallRoot = ResolveInstallRoot(&OutError);
    if (InstallRoot.IsEmpty())
    {
        return false;
    }

    FString SearchRoot = InstallRoot;
    if (!RelativeDirectory.IsEmpty())
    {
        FString NormalizedRelativeDirectory = RelativeDirectory;
        FPaths::NormalizeFilename(NormalizedRelativeDirectory);

        while (NormalizedRelativeDirectory.StartsWith(TEXT("/")))
        {
            NormalizedRelativeDirectory.RightChopInline(1, EAllowShrinking::No);
        }

        SearchRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(InstallRoot, NormalizedRelativeDirectory));
        FPaths::CollapseRelativeDirectories(SearchRoot);
        FPaths::NormalizeDirectoryName(SearchRoot);

        if (!EnsurePathStaysUnderInstallRoot(InstallRoot, SearchRoot, &OutError))
        {
            return false;
        }
    }

    if (!IFileManager::Get().DirectoryExists(*SearchRoot))
    {
        OutError = FString::Printf(TEXT("Directory does not exist under Red Faction install root: %s"), *SearchRoot);
        return false;
    }

    TArray<FString> AbsoluteFiles;
    if (bRecursive)
    {
        IFileManager::Get().FindFilesRecursive(AbsoluteFiles, *SearchRoot, TEXT("*"), true, false);
    }
    else
    {
        TArray<FString> LocalFiles;
        IFileManager::Get().FindFiles(LocalFiles, *(SearchRoot / TEXT("*")), true, false);

        for (const FString& LocalFile : LocalFiles)
        {
            AbsoluteFiles.Add(FPaths::Combine(SearchRoot, LocalFile));
        }
    }

    for (FString AbsoluteFile : AbsoluteFiles)
    {
        FPaths::NormalizeFilename(AbsoluteFile);

        FString RelativeFile = AbsoluteFile;
        FPaths::MakePathRelativeTo(RelativeFile, *InstallRoot);
        FPaths::NormalizeFilename(RelativeFile);

        OutFiles.Add(RelativeFile);
    }

    OutFiles.Sort();
    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::ReadInstallFileBytes(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const
{
    OutBytes.Reset();

    FString AbsolutePath;
    if (!ResolveInstallFilePath(RelativePath, AbsolutePath, &OutError))
    {
        return false;
    }

    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
    TUniquePtr<IFileHandle> FileHandle(PlatformFile.OpenRead(*AbsolutePath));
    if (!FileHandle)
    {
        OutError = FString::Printf(TEXT("Failed to open Red Faction file for reading: %s"), *AbsolutePath);
        return false;
    }

    const int64 FileSize = FileHandle->Size();
    if (FileSize < 0)
    {
        OutError = FString::Printf(TEXT("Failed to determine file size: %s"), *AbsolutePath);
        return false;
    }

    if (FileSize > MAX_int32)
    {
        OutError = FString::Printf(TEXT("File is too large for Blueprint byte arrays: %s"), *AbsolutePath);
        return false;
    }

    OutBytes.SetNumUninitialized(static_cast<int32>(FileSize));
    if (FileSize > 0 && !FileHandle->Read(OutBytes.GetData(), FileSize))
    {
        OutBytes.Reset();
        OutError = FString::Printf(TEXT("Failed to read Red Faction file: %s"), *AbsolutePath);
        return false;
    }

    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::ReadInstallFileText(const FString& RelativePath, FString& OutText, FString& OutError) const
{
    OutText.Reset();

    FString AbsolutePath;
    if (!ResolveInstallFilePath(RelativePath, AbsolutePath, &OutError))
    {
        return false;
    }

    if (!FFileHelper::LoadFileToString(OutText, *AbsolutePath))
    {
        OutError = FString::Printf(TEXT("Failed to read Red Faction text file: %s"), *AbsolutePath);
        return false;
    }

    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::EnumerateKnownArchives(TArray<FString>& OutArchivePaths, FString& OutError) const
{
    OutArchivePaths.Reset();

    if (!EnsureVirtualFileIndex(&OutArchivePaths, &OutError))
    {
        return false;
    }

    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::EnumerateVirtualFiles(TArray<FRedFactionVirtualFileLocation>& OutFiles, FString& OutError) const
{
    OutFiles.Reset();

    if (!EnsureVirtualFileIndex(nullptr, &OutError))
    {
        return false;
    }

    CachedVirtualFiles.GenerateValueArray(OutFiles);
    OutFiles.Sort([](const FRedFactionVirtualFileLocation& Left, const FRedFactionVirtualFileLocation& Right)
    {
        return Left.LogicalFileName < Right.LogicalFileName;
    });

    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::ScanImportableAssets(FRedFactionAssetScanResults& OutResults, FString& OutError) const
{
    OutResults = FRedFactionAssetScanResults();

    OutResults.InstallRoot = ResolveInstallRoot(&OutError);
    if (OutResults.InstallRoot.IsEmpty())
    {
        return false;
    }

    TArray<FString> InstallFiles;
    if (!EnumerateInstallFiles(TEXT(""), true, InstallFiles, OutError))
    {
        return false;
    }
    OutResults.InstallFileCount = InstallFiles.Num();

    if (!EnumerateKnownArchives(OutResults.ArchivePaths, OutError))
    {
        return false;
    }

    TArray<FRedFactionVirtualFileLocation> VirtualFiles;
    if (!EnumerateVirtualFiles(VirtualFiles, OutError))
    {
        return false;
    }

    OutResults.VirtualFileCount = VirtualFiles.Num();

    for (const FRedFactionVirtualFileLocation& FileLocation : VirtualFiles)
    {
        const FString Extension = FPaths::GetExtension(FileLocation.LogicalFileName, false).ToLower();
        if (Extension == TEXT("rfl"))
        {
            OutResults.LevelFiles.Add(FileLocation.LogicalFileName);
        }
        else if (Extension == TEXT("v3m") || Extension == TEXT("v3c"))
        {
            OutResults.MeshFiles.Add(FileLocation.LogicalFileName);
        }
        else if (Extension == TEXT("tbl"))
        {
            OutResults.TableFiles.Add(FileLocation.LogicalFileName);
        }
        else if (Extension == TEXT("tga") || Extension == TEXT("vbm"))
        {
            OutResults.TextureFiles.Add(FileLocation.LogicalFileName);
        }
        else
        {
            ++OutResults.OtherVirtualFileCount;
        }
    }

    OutResults.LevelFiles.Sort();
    OutResults.MeshFiles.Sort();
    OutResults.TableFiles.Sort();
    OutResults.TextureFiles.Sort();

    OutError.Reset();
    return true;
}

ERedFactionStreamedAssetKind URedFactionInstallSubsystem::ClassifyVirtualFileAssetKind(const FString& LogicalFileName)
{
    const FString Extension = FPaths::GetExtension(LogicalFileName, false).ToLower();
    if (Extension == TEXT("rfl"))
    {
        return ERedFactionStreamedAssetKind::Level;
    }

    if (Extension == TEXT("v3m"))
    {
        return ERedFactionStreamedAssetKind::StaticMesh;
    }

    if (Extension == TEXT("v3c"))
    {
        return ERedFactionStreamedAssetKind::CharacterMesh;
    }

    if (Extension == TEXT("rfa"))
    {
        return ERedFactionStreamedAssetKind::Animation;
    }

    if (Extension == TEXT("tbl"))
    {
        return ERedFactionStreamedAssetKind::Table;
    }

    if (Extension == TEXT("tga") || Extension == TEXT("vbm"))
    {
        return ERedFactionStreamedAssetKind::Texture;
    }

    if (Extension == TEXT("wav") || Extension == TEXT("mp3") || Extension == TEXT("ogg"))
    {
        return ERedFactionStreamedAssetKind::Audio;
    }

    if (Extension == TEXT("bik"))
    {
        return ERedFactionStreamedAssetKind::Movie;
    }

    return ERedFactionStreamedAssetKind::Unknown;
}

bool URedFactionInstallSubsystem::BuildAssetStreamManifest(FRedFactionAssetStreamManifest& OutManifest, FString& OutError) const
{
    OutManifest = FRedFactionAssetStreamManifest();
    OutManifest.InstallRoot = ResolveInstallRoot(&OutError);
    if (OutManifest.InstallRoot.IsEmpty())
    {
        return false;
    }

    if (!EnumerateKnownArchives(OutManifest.ArchivePaths, OutError))
    {
        return false;
    }

    TArray<FRedFactionVirtualFileLocation> VirtualFiles;
    if (!EnumerateVirtualFiles(VirtualFiles, OutError))
    {
        return false;
    }

    OutManifest.Entries.Reserve(VirtualFiles.Num());
    for (const FRedFactionVirtualFileLocation& FileLocation : VirtualFiles)
    {
        FRedFactionAssetStreamManifestEntry& Entry = OutManifest.Entries.AddDefaulted_GetRef();
        Entry.LogicalFileName = FileLocation.LogicalFileName;
        Entry.Extension = FPaths::GetExtension(FileLocation.LogicalFileName, false).ToLower();
        Entry.AssetKind = ClassifyVirtualFileAssetKind(FileLocation.LogicalFileName);
        Entry.Location = FileLocation;
        Entry.bPrimaryPreviewAsset = IsPrimaryPreviewStreamAsset(Entry.AssetKind);
        Entry.StreamingPriority = GetStreamingPriorityForKind(Entry.AssetKind);

        OutManifest.TotalBytes += FMath::Max<int64>(0, FileLocation.Size);
        IncrementManifestKindCount(OutManifest, Entry.AssetKind);
    }

    OutManifest.Entries.Sort([](const FRedFactionAssetStreamManifestEntry& Left, const FRedFactionAssetStreamManifestEntry& Right)
    {
        if (Left.StreamingPriority != Right.StreamingPriority)
        {
            return Left.StreamingPriority > Right.StreamingPriority;
        }

        if (Left.AssetKind != Right.AssetKind)
        {
            return static_cast<uint8>(Left.AssetKind) < static_cast<uint8>(Right.AssetKind);
        }

        return Left.LogicalFileName < Right.LogicalFileName;
    });

    OutManifest.EntryCount = OutManifest.Entries.Num();
    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::GetStreamableVirtualFilesByKind(
    const ERedFactionStreamedAssetKind AssetKind,
    TArray<FString>& OutLogicalFileNames,
    FString& OutError) const
{
    OutLogicalFileNames.Reset();

    TArray<FRedFactionVirtualFileLocation> VirtualFiles;
    if (!EnumerateVirtualFiles(VirtualFiles, OutError))
    {
        return false;
    }

    for (const FRedFactionVirtualFileLocation& FileLocation : VirtualFiles)
    {
        if (ClassifyVirtualFileAssetKind(FileLocation.LogicalFileName) == AssetKind)
        {
            OutLogicalFileNames.Add(FileLocation.LogicalFileName);
        }
    }

    OutLogicalFileNames.Sort();
    OutError.Reset();
    return true;
}

FString URedFactionInstallSubsystem::MakeVirtualFileCacheKey(
    const FRedFactionVirtualFileLocation& FileLocation)
{
    const FString NormalizedLogicalFileName = NormalizeLogicalFileName(FileLocation.LogicalFileName);
    return FileLocation.bPathQualifiedLookup
        ? FString::Printf(TEXT("$rf_vpp$/%s"), *NormalizedLogicalFileName)
        : NormalizedLogicalFileName;
}

bool URedFactionInstallSubsystem::ReadVirtualFileBytesCached(
    const FString& LogicalFileName,
    const bool bAllowCacheWrite,
    TArray<uint8>& OutBytes,
    FString& OutError)
{
    OutBytes.Reset();

#if WITH_DEV_AUTOMATION_TESTS
    if (bAllowAutomationCacheOnlyReads &&
        CachedVirtualIndexRoot.IsEmpty() &&
        ReadCachedVirtualFileBytes(LogicalFileName, OutBytes, OutError))
    {
        OutError.Reset();
        return true;
    }
#endif

    // Keep the selected-install/mod/index failure available to the caller.
    if (!EnsureVirtualFileIndex(nullptr, &OutError, true))
    {
        return false;
    }

    FRedFactionVirtualFileLocation FileLocation;
    if (!ResolveVirtualFileLocation(LogicalFileName, FileLocation, OutError))
    {
        return false;
    }

    if (ReadCachedVirtualFileBytesForLocation(FileLocation, OutBytes, OutError))
    {
        if (!IsVirtualFileSourceGenerationCurrent(
                static_cast<uint64>(FileLocation.SourceGeneration)))
        {
            OutBytes.Reset();
            OutError = TEXT("The Red Faction install source changed while cached virtual-file bytes were being copied.");
            return false;
        }
        OutError.Reset();
        return true;
    }

    if (!ReadArchiveBytes(FileLocation, OutBytes, OutError))
    {
        return false;
    }

    const uint64 ResolvedGeneration = static_cast<uint64>(FileLocation.SourceGeneration);
    if (!IsVirtualFileSourceGenerationCurrent(ResolvedGeneration))
    {
        OutBytes.Reset();
        OutError = TEXT("The Red Faction install source changed while the virtual file was being read.");
        return false;
    }

    if (bAllowCacheWrite)
    {
        FString CacheError;
        if (!CacheVirtualFileBytes(FileLocation, OutBytes, CacheError))
        {
            OutBytes.Reset();
            OutError = CacheError;
            return false;
        }
    }

    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::ReadCachedVirtualFileBytes(const FString& LogicalFileName, TArray<uint8>& OutBytes, FString& OutError) const
{
    OutBytes.Reset();

    if (IsNativeSpecialVirtualFileRequest(LogicalFileName))
    {
        OutError = TEXT("Special or absolute paths are outside the indexed Red Faction virtual-file namespace.");
        return false;
    }

    FString NormalizedRequest = LogicalFileName;
    FPaths::NormalizeFilename(NormalizedRequest);
    const bool bPathQualifiedLookup = NormalizedRequest.Contains(TEXT("/"));
    const FString NormalizedLogicalFileName = NormalizeLogicalFileName(NormalizedRequest);
    if (NormalizedLogicalFileName.IsEmpty())
    {
        OutError = TEXT("LogicalFileName must not be empty.");
        return false;
    }

    // Once an index exists, resolve the currently winning physical source
    // before accepting a cache hit. RF's winner can change from VPP to loose
    // file (or across roots/mods) without changing the logical basename.
    if (!CachedVirtualIndexRoot.IsEmpty())
    {
        FRedFactionVirtualFileLocation ExpectedLocation;
        if (!ResolveVirtualFileLocation(NormalizedRequest, ExpectedLocation, OutError))
        {
            return false;
        }
        if (!ReadCachedVirtualFileBytesForLocation(ExpectedLocation, OutBytes, OutError))
        {
            return false;
        }
        if (!IsVirtualFileSourceGenerationCurrent(
                static_cast<uint64>(ExpectedLocation.SourceGeneration)))
        {
            OutBytes.Reset();
            OutError = FString::Printf(
                TEXT("The Red Faction install source changed while cached virtual-file bytes were being copied: %s"),
                *NormalizedLogicalFileName);
            return false;
        }
        OutError.Reset();
        return true;
    }

    FRedFactionVirtualFileLocation RequestedLocation;
    RequestedLocation.LogicalFileName = NormalizedLogicalFileName;
    RequestedLocation.bPathQualifiedLookup = bPathQualifiedLookup;
    const FString CacheKey = MakeVirtualFileCacheKey(RequestedLocation);
    FScopeLock Lock(&VirtualFileCacheCriticalSection);
    FRedFactionVirtualFileCacheEntry* CacheEntry = CachedVirtualFileBytes.Find(CacheKey);
    if (!CacheEntry)
    {
        OutError = FString::Printf(TEXT("Virtual file is not cached: %s"), *NormalizedLogicalFileName);
        return false;
    }

    if (CacheEntry->SourceGeneration != VirtualFileSourceGeneration ||
        CacheEntry->Location.SourceGeneration != static_cast<int64>(VirtualFileSourceGeneration) ||
        CacheEntry->Location.Size != CacheEntry->Bytes.Num())
    {
        CachedVirtualFileBytesTotal = FMath::Max<int64>(
            0,
            CachedVirtualFileBytesTotal - CacheEntry->Bytes.Num());
        CachedVirtualFileBytes.Remove(CacheKey);
        OutError = FString::Printf(TEXT("Cached virtual file source is stale or inconsistent: %s"), *NormalizedLogicalFileName);
        return false;
    }

    OutBytes = CacheEntry->Bytes;
    CacheEntry->LastAccessSerial = ++VirtualFileCacheAccessSerial;
    CacheEntry->LastAccessTimeSeconds = FPlatformTime::Seconds();

    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::ReadCachedVirtualFileBytesForLocation(
    const FRedFactionVirtualFileLocation& ExpectedLocation,
    TArray<uint8>& OutBytes,
    FString& OutError) const
{
    OutBytes.Reset();

    const FString NormalizedLogicalFileName = NormalizeLogicalFileName(ExpectedLocation.LogicalFileName);
    if (NormalizedLogicalFileName.IsEmpty())
    {
        OutError = TEXT("LogicalFileName must not be empty.");
        return false;
    }

    if (ExpectedLocation.SourceGeneration <= 0 ||
        !IsVirtualFileSourceGenerationCurrent(static_cast<uint64>(ExpectedLocation.SourceGeneration)))
    {
        OutError = FString::Printf(
            TEXT("Cached virtual file belongs to an inactive source epoch: %s"),
            *NormalizedLogicalFileName);
        return false;
    }

    const FString CacheKey = MakeVirtualFileCacheKey(ExpectedLocation);
    if (ExpectedLocation.bLooseFileOverride)
    {
        // Native RF opens registered loose files again for each request. Do not
        // let a retained byte copy mask an in-place rewrite, resize, or delete.
        FScopeLock Lock(&VirtualFileCacheCriticalSection);
        if (FRedFactionVirtualFileCacheEntry* ExistingEntry = CachedVirtualFileBytes.Find(CacheKey))
        {
            CachedVirtualFileBytesTotal = FMath::Max<int64>(
                0,
                CachedVirtualFileBytesTotal - ExistingEntry->Bytes.Num());
            CachedVirtualFileBytes.Remove(CacheKey);
        }
        OutError = FString::Printf(
            TEXT("Registered loose files bypass retained byte caching and must be re-read from disk: %s"),
            *NormalizedLogicalFileName);
        return false;
    }

    {
        FScopeLock Lock(&VirtualFileCacheCriticalSection);
        FRedFactionVirtualFileCacheEntry* CacheEntry = CachedVirtualFileBytes.Find(CacheKey);
        if (!CacheEntry)
        {
            OutError = FString::Printf(TEXT("Virtual file is not cached: %s"), *NormalizedLogicalFileName);
            return false;
        }

        const bool bLocationMatches =
            CacheEntry->SourceGeneration == VirtualFileSourceGeneration &&
            CacheEntry->Location.SourceGeneration == ExpectedLocation.SourceGeneration &&
            ExpectedLocation.SourceGeneration == static_cast<int64>(VirtualFileSourceGeneration) &&
            FPaths::IsSamePath(CacheEntry->Location.SourceArchivePath, ExpectedLocation.SourceArchivePath) &&
            CacheEntry->Location.Offset == ExpectedLocation.Offset &&
            CacheEntry->Location.Size == ExpectedLocation.Size &&
            CacheEntry->Location.bLooseFileOverride == ExpectedLocation.bLooseFileOverride &&
            CacheEntry->Location.bPathQualifiedLookup == ExpectedLocation.bPathQualifiedLookup &&
            CacheEntry->Bytes.Num() == ExpectedLocation.Size;
        if (!bLocationMatches)
        {
            CachedVirtualFileBytesTotal = FMath::Max<int64>(
                0,
                CachedVirtualFileBytesTotal - CacheEntry->Bytes.Num());
            CachedVirtualFileBytes.Remove(CacheKey);
            OutError = FString::Printf(TEXT("Cached virtual file no longer matches the active source: %s"), *NormalizedLogicalFileName);
            return false;
        }

        OutBytes = CacheEntry->Bytes;
        CacheEntry->LastAccessSerial = ++VirtualFileCacheAccessSerial;
        CacheEntry->LastAccessTimeSeconds = FPlatformTime::Seconds();
    }

    if (!IsVirtualFileSourceGenerationCurrent(
            static_cast<uint64>(ExpectedLocation.SourceGeneration)))
    {
        OutBytes.Reset();
        OutError = FString::Printf(
            TEXT("The Red Faction install source changed while cached virtual-file bytes were being copied: %s"),
            *NormalizedLogicalFileName);
        return false;
    }
    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::CacheVirtualFileBytes(
    const FRedFactionVirtualFileLocation& FileLocation,
    const TArray<uint8>& Bytes,
    FString& OutError)
{
    return CacheVirtualFileBytesInternal(FileLocation, Bytes, true, OutError);
}

#if WITH_DEV_AUTOMATION_TESTS
bool URedFactionInstallSubsystem::CacheVirtualFileBytesForTest(
    const FRedFactionVirtualFileLocation& FileLocation,
    const TArray<uint8>& Bytes,
    FString& OutError)
{
    bAllowAutomationCacheOnlyReads = true;
    return CacheVirtualFileBytesInternal(FileLocation, Bytes, false, OutError);
}
#endif

bool URedFactionInstallSubsystem::CacheVirtualFileBytesInternal(
    const FRedFactionVirtualFileLocation& FileLocation,
    const TArray<uint8>& Bytes,
    const bool bValidateActiveSource,
    FString& OutError)
{
    uint64 ValidatedSourceGeneration = VirtualFileSourceGeneration;
    const FString NormalizedLogicalFileName = NormalizeLogicalFileName(FileLocation.LogicalFileName);
    if (NormalizedLogicalFileName.IsEmpty())
    {
        OutError = TEXT("Cannot cache a virtual file with an empty logical name.");
        return false;
    }

    if (FileLocation.Size < 0 || FileLocation.Size != Bytes.Num())
    {
        OutError = FString::Printf(
            TEXT("Cached payload size does not match its resolved virtual-file location: %s"),
            *NormalizedLogicalFileName);
        return false;
    }

    if (bValidateActiveSource)
    {
        if (FileLocation.SourceGeneration <= 0 ||
            !IsVirtualFileSourceGenerationCurrent(static_cast<uint64>(FileLocation.SourceGeneration)))
        {
            OutError = FString::Printf(
                TEXT("Refused to cache a virtual-file location from an older source epoch: %s"),
                *NormalizedLogicalFileName);
            return false;
        }

        FRedFactionVirtualFileLocation ExpectedLocation;
        FString ResolveError;
        const FString ValidationLookupName = FileLocation.bPathQualifiedLookup
            ? FPaths::Combine(TEXT("__rf_vpp_fallback__"), NormalizedLogicalFileName)
            : NormalizedLogicalFileName;
        if (!ResolveVirtualFileLocation(ValidationLookupName, ExpectedLocation, ResolveError))
        {
            OutError = FString::Printf(
                TEXT("Cannot cache a virtual file that is absent from the active source: %s (%s)"),
                *NormalizedLogicalFileName,
                *ResolveError);
            return false;
        }

        if (!FPaths::IsSamePath(FileLocation.SourceArchivePath, ExpectedLocation.SourceArchivePath) ||
            FileLocation.Offset != ExpectedLocation.Offset ||
            FileLocation.Size != ExpectedLocation.Size ||
            FileLocation.bLooseFileOverride != ExpectedLocation.bLooseFileOverride ||
            FileLocation.bPathQualifiedLookup != ExpectedLocation.bPathQualifiedLookup ||
            FileLocation.SourceGeneration != ExpectedLocation.SourceGeneration)
        {
            OutError = FString::Printf(
                TEXT("Refused to cache a stale virtual-file location: %s"),
                *NormalizedLogicalFileName);
            return false;
        }
        ValidatedSourceGeneration = static_cast<uint64>(ExpectedLocation.SourceGeneration);
    }

    const int64 BytesCount = Bytes.Num();
    const FString CacheKey = MakeVirtualFileCacheKey(FileLocation);
    FScopeLock Lock(&VirtualFileCacheCriticalSection);
    if (VirtualFileSourceGeneration != ValidatedSourceGeneration)
    {
        OutError = FString::Printf(
            TEXT("The Red Faction source epoch changed before the cache commit: %s"),
            *NormalizedLogicalFileName);
        return false;
    }

    if (bValidateActiveSource && FileLocation.bLooseFileOverride)
    {
        // A production cache-assisted read still succeeds, but the loose bytes
        // remain live on disk just as they do in RF's direct-file path.
        if (FRedFactionVirtualFileCacheEntry* ExistingEntry = CachedVirtualFileBytes.Find(CacheKey))
        {
            CachedVirtualFileBytesTotal = FMath::Max<int64>(
                0,
                CachedVirtualFileBytesTotal - ExistingEntry->Bytes.Num());
            CachedVirtualFileBytes.Remove(CacheKey);
        }
        OutError.Reset();
        return true;
    }

    if (VirtualFileCacheBudgetBytes <= 0 || BytesCount > VirtualFileCacheBudgetBytes)
    {
        if (FRedFactionVirtualFileCacheEntry* ExistingEntry = CachedVirtualFileBytes.Find(CacheKey))
        {
            CachedVirtualFileBytesTotal -= ExistingEntry->Bytes.Num();
            CachedVirtualFileBytes.Remove(CacheKey);
        }

        OutError.Reset();
        return true;
    }

    if (FRedFactionVirtualFileCacheEntry* ExistingEntry = CachedVirtualFileBytes.Find(CacheKey))
    {
        CachedVirtualFileBytesTotal -= ExistingEntry->Bytes.Num();
    }

    FRedFactionVirtualFileCacheEntry& CacheEntry = CachedVirtualFileBytes.FindOrAdd(CacheKey);
    CacheEntry.Location = FileLocation;
    CacheEntry.Location.LogicalFileName = NormalizedLogicalFileName;
    CacheEntry.Location.SourceGeneration = static_cast<int64>(ValidatedSourceGeneration);
    CacheEntry.Bytes = Bytes;
    CacheEntry.SourceGeneration = ValidatedSourceGeneration;
    CacheEntry.LastAccessSerial = ++VirtualFileCacheAccessSerial;
    CacheEntry.LastAccessTimeSeconds = FPlatformTime::Seconds();
    CachedVirtualFileBytesTotal += BytesCount;

    TrimVirtualFileCache_NoLock();

    OutError.Reset();
    return true;
}

void URedFactionInstallSubsystem::ClearVirtualFileCache()
{
    ClearVirtualFileCacheForSourceChange();
}

void URedFactionInstallSubsystem::ClearVirtualFileCacheForSourceChange() const
{
    FScopeLock Lock(&VirtualFileCacheCriticalSection);
    CachedVirtualFileBytes.Empty();
    CachedVirtualFileBytesTotal = 0;
}

void URedFactionInstallSubsystem::SetVirtualFileCacheBudgetBytes(const int64 CacheBudgetBytes)
{
    FScopeLock Lock(&VirtualFileCacheCriticalSection);
    VirtualFileCacheBudgetBytes = FMath::Max<int64>(0, CacheBudgetBytes);
    TrimVirtualFileCache_NoLock();
}

void URedFactionInstallSubsystem::GetVirtualFileCacheStats(FRedFactionAssetStreamCacheStats& OutStats) const
{
    FScopeLock Lock(&VirtualFileCacheCriticalSection);
    OutStats.CacheBudgetBytes = VirtualFileCacheBudgetBytes;
    OutStats.CachedBytes = CachedVirtualFileBytesTotal;
    OutStats.CachedFileCount = CachedVirtualFileBytes.Num();
    OutStats.CacheSerial = VirtualFileCacheAccessSerial;
}

bool URedFactionInstallSubsystem::ReadVirtualFileBytes(const FString& LogicalFileName, TArray<uint8>& OutBytes, FString& OutError) const
{
    OutBytes.Reset();

    // Keep the selected-install/mod/index failure available to the caller.
    if (!EnsureVirtualFileIndex(nullptr, &OutError, true))
    {
        return false;
    }

    FRedFactionVirtualFileLocation FileLocation;
    if (!ResolveVirtualFileLocation(LogicalFileName, FileLocation, OutError))
    {
        return false;
    }

    if (!ReadArchiveBytes(FileLocation, OutBytes, OutError))
    {
        return false;
    }
    if (!IsVirtualFileSourceGenerationCurrent(
            static_cast<uint64>(FileLocation.SourceGeneration)))
    {
        OutBytes.Reset();
        OutError = TEXT("The Red Faction install source changed while the virtual file was being read.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::ResolveVirtualFileLocation(const FString& LogicalFileName, FRedFactionVirtualFileLocation& OutLocation, FString& OutError) const
{
    OutLocation = FRedFactionVirtualFileLocation();

    if (IsNativeSpecialVirtualFileRequest(LogicalFileName))
    {
        OutError = TEXT("Special or absolute paths cannot resolve through registered loose files or VPP members.");
        return false;
    }

    if (!EnsureVirtualFileIndex(nullptr, &OutError))
    {
        return false;
    }

    FString NormalizedRequest = LogicalFileName;
    FPaths::NormalizeFilename(NormalizedRequest);
    const bool bPathQualifiedLookup = NormalizedRequest.Contains(TEXT("/"));
    const FString NormalizedLogicalFileName = NormalizeLogicalFileName(NormalizedRequest);
    if (NormalizedLogicalFileName.IsEmpty())
    {
        OutError = TEXT("LogicalFileName must not be empty.");
        return false;
    }

    const TMap<FString, FRedFactionVirtualFileLocation>& LookupFiles = bPathQualifiedLookup
        ? CachedVppVirtualFiles
        : CachedVirtualFiles;
    const FRedFactionVirtualFileLocation* FileLocation = LookupFiles.Find(NormalizedLogicalFileName);
    if (!FileLocation)
    {
        OutError = FString::Printf(
            TEXT("Virtual Red Faction file was not found in registered loose roots or indexed VPP archives: %s"),
            *NormalizedLogicalFileName);
        return false;
    }

    OutLocation = *FileLocation;
    OutLocation.bPathQualifiedLookup = bPathQualifiedLookup;
    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::SummarizeVirtualRfl(const FString& LogicalFileName, FRedFactionRflSummary& OutSummary, FString& OutError) const
{
    OutSummary = FRedFactionRflSummary();

    FString EffectiveLogicalFileName = LogicalFileName;
    if (!EffectiveLogicalFileName.EndsWith(TEXT(".rfl"), ESearchCase::IgnoreCase))
    {
        EffectiveLogicalFileName += TEXT(".rfl");
    }

    TArray<uint8> Bytes;
    if (!ReadVirtualFileBytes(EffectiveLogicalFileName, Bytes, OutError))
    {
        return false;
    }

    if (Bytes.Num() < static_cast<int32>(sizeof(FRedFactionRflHeaderRaw)))
    {
        OutError = TEXT("RFL file is too small to contain a valid header.");
        return false;
    }

    FRedFactionRflHeaderRaw Header;
    FMemory::Memcpy(&Header, Bytes.GetData(), sizeof(Header));
    if (Header.Signature != RedFaction::RflSignature)
    {
        OutError = TEXT("RFL signature did not match the Red Faction 1 format.");
        return false;
    }

    OutSummary.LogicalFileName = NormalizeLogicalFileName(EffectiveLogicalFileName);
    OutSummary.Version = static_cast<int32>(Header.Version);
    OutSummary.Timestamp = Header.Timestamp;
    OutSummary.PlayerStartOffset = Header.PlayerStartOffset;
    OutSummary.LevelInfoOffset = Header.LevelInfoOffset;
    OutSummary.SectionCount = static_cast<int32>(Header.SectionsCount);

    int64 Cursor = sizeof(FRedFactionRflHeaderRaw);
    if (!ReadRflString(Bytes, Cursor, OutSummary.LevelName, &OutError))
    {
        return false;
    }

    if (!ReadRflString(Bytes, Cursor, OutSummary.ModName, &OutError))
    {
        return false;
    }

    while (Cursor + static_cast<int64>(sizeof(FRedFactionRflSectionHeaderRaw)) <= Bytes.Num())
    {
        FRedFactionRflSectionHeaderRaw SectionHeader;
        FMemory::Memcpy(&SectionHeader, Bytes.GetData() + Cursor, sizeof(SectionHeader));
        Cursor += sizeof(FRedFactionRflSectionHeaderRaw);

        if (SectionHeader.Type == RedFaction::RflEnd)
        {
            break;
        }

        const int64 PayloadOffset = Cursor;
        const int64 PayloadEnd = PayloadOffset + static_cast<int64>(SectionHeader.Size);
        if (PayloadEnd > Bytes.Num())
        {
            OutError = TEXT("RFL section extends past the end of the file.");
            return false;
        }

        FRedFactionRflSectionInfo SectionInfo;
        SectionInfo.Type = static_cast<int32>(SectionHeader.Type);
        SectionInfo.TypeName = DescribeRflSectionType(SectionHeader.Type);
        SectionInfo.Offset = PayloadOffset;
        SectionInfo.Size = SectionHeader.Size;
        OutSummary.Sections.Add(SectionInfo);

        Cursor = PayloadEnd;
    }

    OutError.Reset();
    return true;
}

bool URedFactionInstallSubsystem::IsInstallFileLocationCurrent(
    const FString& RelativePath,
    const FString& ExpectedAbsolutePath,
    const uint64 ExpectedGeneration) const
{
    // Direct install reads also support valid roots with no admitted VPP
    // members. Synchronize source ownership without requiring a VFS entry.
    SynchronizeVirtualFileSourceGeneration(true);
    FString CurrentPath;
    return !bInstallSourceDeinitialized && ExpectedGeneration != 0 &&
        ExpectedGeneration == VirtualFileSourceGeneration &&
        ResolveInstallFilePath(RelativePath, CurrentPath) &&
        CurrentPath.Equals(ExpectedAbsolutePath, ESearchCase::CaseSensitive);
}

bool URedFactionInstallSubsystem::ResolveInstallFilePath(const FString& RelativePath, FString& OutAbsolutePath, FString* OutError) const
{
    OutAbsolutePath.Reset();
    if (bInstallSourceDeinitialized)
    {
        if (OutError)
        {
            *OutError = TEXT("The Red Faction install subsystem has shut down.");
        }
        return false;
    }
    FString InstallRoot = ResolveInstallRoot(OutError);
    if (InstallRoot.IsEmpty())
    {
        return false;
    }

    FString NormalizedRelativePath = RelativePath;
    FPaths::NormalizeFilename(NormalizedRelativePath);

    while (NormalizedRelativePath.StartsWith(TEXT("/")))
    {
        NormalizedRelativePath.RightChopInline(1, EAllowShrinking::No);
    }

    if (NormalizedRelativePath.IsEmpty())
    {
        if (OutError)
        {
            *OutError = TEXT("RelativePath must not be empty.");
        }
        return false;
    }

    OutAbsolutePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(InstallRoot, NormalizedRelativePath));
    FPaths::CollapseRelativeDirectories(OutAbsolutePath);
    FPaths::NormalizeFilename(OutAbsolutePath);

    return EnsurePathStaysUnderInstallRoot(InstallRoot, OutAbsolutePath, OutError);
}

bool URedFactionInstallSubsystem::TryNormalizeInstallRoot(const FString& CandidateRoot, FString& OutNormalizedRoot, FString* OutError) const
{
    if (CandidateRoot.IsEmpty())
    {
        if (OutError)
        {
            *OutError = TEXT("Install root is empty.");
        }
        return false;
    }

    FString NormalizedRoot = FPaths::ConvertRelativePathToFull(CandidateRoot);
    FPaths::CollapseRelativeDirectories(NormalizedRoot);
    FPaths::NormalizeDirectoryName(NormalizedRoot);

    if (!IFileManager::Get().DirectoryExists(*NormalizedRoot))
    {
        if (OutError)
        {
            *OutError = FString::Printf(TEXT("Install root does not exist: %s"), *NormalizedRoot);
        }
        return false;
    }

    // Cache only directory discovery, never install validity. Parent metadata
    // catches a new/removed Data child; child metadata catches retail archive
    // additions/removals within an existing Data directory. Marker settings and
    // existence checks below stay live on every call. Forced source checks still
    // observe fresh metadata; the explicit setter clears this discovery cache.
    const FRedFactionInstallSourceFileStamp ParentStamp = RedFactionInstallSource::ReadPhysicalFileStamp(NormalizedRoot);
    const bool bDiscoveryCurrent = ParentStamp.bValid && ParentStamp.bDirectory &&
        CachedRootDiscoveryParent.Equals(NormalizedRoot, ESearchCase::CaseSensitive) &&
        RedFactionInstallSource::StampsMatch(CachedRootDiscoveryParentStamp, ParentStamp) &&
        (CachedRootDiscoveryDataChild.IsEmpty() ||
            RedFactionInstallSource::StampsMatch(CachedRootDiscoveryDataChildStamp,
                RedFactionInstallSource::ReadPhysicalFileStamp(CachedRootDiscoveryDataChild)));
    if (!bDiscoveryCurrent)
    {
        FString DataChild;
        TryFindChildDirectoryIgnoreCase(NormalizedRoot, TEXT("Data"), DataChild);
        const FRedFactionInstallSourceFileStamp ChildStamp = DataChild.IsEmpty()
            ? FRedFactionInstallSourceFileStamp()
            : RedFactionInstallSource::ReadPhysicalFileStamp(DataChild);
        const bool bUseDataChild = !DataChild.IsEmpty() && DirectoryContainsVppLikeFiles(DataChild);
        if (!ParentStamp.bValid || !ParentStamp.bDirectory ||
            !RedFactionInstallSource::StampsMatch(ParentStamp, RedFactionInstallSource::ReadPhysicalFileStamp(NormalizedRoot)) ||
            (!DataChild.IsEmpty() && !RedFactionInstallSource::StampsMatch(ChildStamp,
                RedFactionInstallSource::ReadPhysicalFileStamp(DataChild))))
        {
            CachedRootDiscoveryParent.Empty();
            CachedRootDiscoveryDataChild.Empty();
            if (OutError)
            {
                *OutError = TEXT("The Red Faction install directories changed during discovery; retry the request.");
            }
            return false;
        }
        CachedRootDiscoveryParent = NormalizedRoot;
        CachedRootDiscoveryParentStamp = ParentStamp;
        CachedRootDiscoveryDataChild = MoveTemp(DataChild);
        CachedRootDiscoveryDataChildStamp = ChildStamp;
        bCachedRootUsesDataChild = bUseDataChild;
    }
    if (bCachedRootUsesDataChild)
    {
        NormalizedRoot = CachedRootDiscoveryDataChild;
    }

    const URedFactionInstallSettings* Settings = GetDefault<URedFactionInstallSettings>();
    if (Settings->bRequireKnownMarkerFile)
    {
        bool bFoundMarker = false;
        for (const FString& Marker : Settings->KnownInstallMarkers)
        {
            const FString MarkerPath = FPaths::Combine(NormalizedRoot, Marker);
            if (IFileManager::Get().FileExists(*MarkerPath))
            {
                bFoundMarker = true;
                break;
            }
        }

        if (!bFoundMarker)
        {
            if (OutError)
            {
                *OutError = TEXT("Install root is missing all configured Red Faction marker files.");
            }
            return false;
        }
    }

    OutNormalizedRoot = NormalizedRoot;
    if (OutError)
    {
        OutError->Reset();
    }
    return true;
}

FString URedFactionInstallSubsystem::ResolveInstallRoot(FString* OutError) const
{
    if (bInstallSourceDeinitialized)
    {
        if (OutError)
        {
            *OutError = TEXT("The Red Faction install subsystem has shut down.");
        }
        return FString();
    }

    // Configuration precedence selects an owner, not a list of recovery
    // installs. A missing selected install must fail until it returns or the
    // user explicitly selects another one. Otherwise tables, meshes and async
    // publication can silently migrate to unrelated content. RF 0x592DF0
    // reports a resolved-source open failure; epochs/configuration are our
    // host adaptation (see saved source-ownership-20260930 IDA evidence).
    auto ResolveSelected = [this, OutError](const TCHAR* SourceLabel, const FString& Candidate)
    {
        // Asking the disk again for every lookup of a frame made a character
        // changing its gun cost a long frame. The stamps of the files are still
        // compared wherever a physical check is forced.
        if (!GIsAutomationTesting && IsInGameThread() && RootCheckedInFrame == GFrameCounter &&
            RootCheckedCandidate.Equals(Candidate, ESearchCase::CaseSensitive))
        {
            if (OutError) OutError->Reset();
            return RootCheckedResult;
        }
        FString ResolvedRoot;
        FString Error;
        if (!TryNormalizeInstallRoot(Candidate, ResolvedRoot, &Error))
        {
            if (OutError)
            {
                *OutError = FString::Printf(TEXT("%s: %s"), SourceLabel, *Error);
            }
            return FString();
        }
        if (OutError)
        {
            OutError->Reset();
        }
        if (IsInGameThread())
        {
            RootCheckedInFrame = GFrameCounter;
            RootCheckedCandidate = Candidate;
            RootCheckedResult = ResolvedRoot;
        }
        return ResolvedRoot;
    };

    if (!RuntimeInstallRootOverride.IsEmpty())
    {
        return ResolveSelected(TEXT("Runtime override"), RuntimeInstallRootOverride);
    }
    FString CommandLineInstallRoot;
    if (FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), CommandLineInstallRoot))
    {
        return ResolveSelected(TEXT("Command line"), CommandLineInstallRoot);
    }
    const FString EnvInstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("RED_FACTION_INSTALL_DIR"));
    if (!EnvInstallRoot.IsEmpty())
    {
        return ResolveSelected(TEXT("Environment variable"), EnvInstallRoot);
    }
    if (!SavedInstallRoot.IsEmpty())
    {
        return ResolveSelected(TEXT("Saved folder"), SavedInstallRoot);
    }
    const FString SettingsRoot = GetDefault<URedFactionInstallSettings>()->InstallRoot.Path;
    if (!SettingsRoot.IsEmpty())
    {
        return ResolveSelected(TEXT("Project settings"), SettingsRoot);
    }
    if (OutError)
    {
        *OutError = TEXT("No Red Faction install root is configured.");
    }
    return FString();
}

bool URedFactionInstallSubsystem::EnsurePathStaysUnderInstallRoot(const FString& InstallRoot, const FString& AbsolutePath, FString* OutError) const
{
    FString NormalizedRoot = InstallRoot;
    FPaths::NormalizeDirectoryName(NormalizedRoot);

    FString NormalizedAbsolutePath = AbsolutePath;
    FPaths::CollapseRelativeDirectories(NormalizedAbsolutePath);
    FPaths::NormalizeFilename(NormalizedAbsolutePath);

    if (!FPaths::IsUnderDirectory(NormalizedAbsolutePath, NormalizedRoot) && !NormalizedAbsolutePath.Equals(NormalizedRoot, ESearchCase::IgnoreCase))
    {
        if (OutError)
        {
            *OutError = TEXT("Requested path escapes the configured Red Faction install root.");
        }
        return false;
    }

    if (OutError)
    {
        OutError->Reset();
    }
    return true;
}

void URedFactionInstallSubsystem::CaptureVirtualFileSourcePath(const FString& AbsolutePath) const
{
    // A VPP container may also be a registered loose file. Preserve its first
    // pre-parse observation instead of masking a mid-index rewrite later.
    if (CachedVirtualSourceStamps.Contains(AbsolutePath))
    {
        return;
    }
    CachedVirtualSourceStamps.Add(AbsolutePath, RedFactionInstallSource::ReadPhysicalFileStamp(AbsolutePath));
}

bool URedFactionInstallSubsystem::IsVirtualFileSourceSnapshotCurrent() const
{
    for (const TPair<FString, FRedFactionInstallSourceFileStamp>& Pair : CachedVirtualSourceStamps)
    {
        if (!RedFactionInstallSource::StampsMatch(Pair.Value,
                RedFactionInstallSource::ReadPhysicalFileStamp(Pair.Key)))
        {
            return false;
        }
    }
    return true;
}

bool URedFactionInstallSubsystem::EnsureVirtualFileIndex(TArray<FString>* OutArchivePaths, FString* OutError, const bool bForcePhysicalRefresh) const
{
    if (bInstallSourceDeinitialized)
    {
        if (OutArchivePaths)
        {
            OutArchivePaths->Reset();
        }
        if (OutError)
        {
            *OutError = TEXT("The Red Faction install subsystem has shut down.");
        }
        return false;
    }
    const FString InstallRoot = ResolveInstallRoot(OutError);
    FString ActiveModName;
    const bool bValidModSelection = RedFactionVppMount::TryResolveConfiguredActiveModName(ActiveModName);
    if (InstallRoot.IsEmpty() || !bValidModSelection)
    {
        if (!InstallRoot.IsEmpty() && !bValidModSelection && OutError)
        {
            *OutError = TEXT("Invalid Red Faction active mod: expected a single directory name beneath mods, without path separators, a drive prefix, '.' or '..'.");
        }
        if (!CachedVirtualIndexRoot.IsEmpty())
        {
            AdvanceVirtualFileSourceGeneration();
            ClearVirtualFileCacheForSourceChange();
            CachedVirtualIndexRoot.Empty();
            CachedVirtualIndexActiveModName.Empty();
            CachedArchivePaths.Empty();
            CachedVirtualFiles.Empty();
            CachedVppVirtualFiles.Empty();
            CachedVirtualSourceStamps.Empty();
            URedFactionImportLibrary::ResetRuntimePreviewCaches();
        }
        if (OutArchivePaths)
        {
            OutArchivePaths->Reset();
        }
        return false;
    }

    // Batch resolution and decoded-cache hits share one metadata observation
    // per frame. Publication/physical-read validation explicitly forces a new
    // observation, including reentrant callbacks within that same frame.
    const bool bCheckPhysicalSource = bForcePhysicalRefresh || LastVirtualSourceSnapshotFrame != GFrameCounter;
    const bool bPhysicalSourceChanged = bCheckPhysicalSource && !CachedVirtualIndexRoot.IsEmpty() &&
        !IsVirtualFileSourceSnapshotCurrent();
    if (bCheckPhysicalSource)
    {
        LastVirtualSourceSnapshotFrame = GFrameCounter;
    }
    if (CachedVirtualIndexRoot.Equals(InstallRoot, ESearchCase::CaseSensitive) &&
        CachedVirtualIndexActiveModName.Equals(ActiveModName, ESearchCase::CaseSensitive) &&
        !bPhysicalSourceChanged && CachedVirtualFiles.Num() > 0)
    {
        if (OutArchivePaths)
        {
            *OutArchivePaths = CachedArchivePaths;
        }

        if (OutError)
        {
            OutError->Reset();
        }
        return true;
    }

    const bool bHadIndexedSource = !CachedVirtualIndexRoot.IsEmpty();
    const bool bSourceIdentityChanged = bHadIndexedSource &&
        (!CachedVirtualIndexRoot.Equals(InstallRoot, ESearchCase::CaseSensitive) ||
            !CachedVirtualIndexActiveModName.Equals(ActiveModName, ESearchCase::CaseSensitive) ||
            bPhysicalSourceChanged);
    if (bSourceIdentityChanged)
    {
        AdvanceVirtualFileSourceGeneration();
        ClearVirtualFileCacheForSourceChange();
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
    }

    CachedVirtualIndexRoot = InstallRoot;
    CachedVirtualIndexActiveModName = ActiveModName;
    CachedArchivePaths.Reset();
    CachedVirtualFiles.Reset();
    CachedVppVirtualFiles.Reset();

    CachedVirtualSourceStamps.Reset();

    // Observe registered source directories before discovery so additions,
    // removals and replacements trigger a new epoch without scanning the whole
    // install on each decoded-cache lookup. This is host streaming adaptation;
    // RF's registered masks and archive/loose precedence remain unchanged.
    const FString ArchiveRoot = RedFactionVppMount::ResolveArchiveRoot(InstallRoot);
    const FString RuntimeRoot = FPaths::GetCleanFilename(ArchiveRoot).Equals(
            TEXT("Data"), ESearchCase::IgnoreCase)
        ? FPaths::GetPath(ArchiveRoot)
        : ArchiveRoot;
    const FString UserMapsRoot = RedFactionVppMount::GetUserMapsRoot(ArchiveRoot);
    CaptureVirtualFileSourcePath(ArchiveRoot);
    CaptureVirtualFileSourcePath(RuntimeRoot);
    CaptureVirtualFileSourcePath(FPaths::Combine(RuntimeRoot, TEXT("data")));
    CaptureVirtualFileSourcePath(FPaths::Combine(RuntimeRoot, TEXT("data/movies")));
    CaptureVirtualFileSourcePath(FPaths::Combine(RuntimeRoot, TEXT("savegame")));
    CaptureVirtualFileSourcePath(UserMapsRoot);
    CaptureVirtualFileSourcePath(FPaths::Combine(UserMapsRoot, TEXT("single")));
    CaptureVirtualFileSourcePath(FPaths::Combine(UserMapsRoot, TEXT("multi")));
    if (!ActiveModName.IsEmpty())
    {
        CaptureVirtualFileSourcePath(FPaths::Combine(RuntimeRoot, TEXT("mods")));
        CaptureVirtualFileSourcePath(FPaths::Combine(RuntimeRoot, TEXT("mods"), ActiveModName));
    }

    DiscoverArchivePaths(InstallRoot, ActiveModName, CachedArchivePaths);

    TArray<FString> IndexingErrors;
    TArray<FRedFactionVppReverseArchiveReport> ArchiveReports;
    TArray<FRedFactionVppReverseDuplicateRecord> DuplicateRecords;
    int32 TotalAdmittedEntryCount = 0;
    for (const FString& ArchivePath : CachedArchivePaths)
    {
        CaptureVirtualFileSourcePath(ArchivePath);
        IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
        const int64 ActualArchiveSize = PlatformFile.FileSize(*ArchivePath);
        TUniquePtr<IFileHandle> FileHandle(PlatformFile.OpenRead(*ArchivePath));
        if (!FileHandle)
        {
            IndexingErrors.Add(FString::Printf(TEXT("Failed to open archive: %s"), *ArchivePath));
            continue;
        }

        FRedFactionVppHeaderRaw Header;
        if (!FileHandle->Read(reinterpret_cast<uint8*>(&Header), sizeof(Header)))
        {
            IndexingErrors.Add(FString::Printf(TEXT("Failed to read VPP header: %s"), *ArchivePath));
            continue;
        }

        if (Header.Signature != RedFactionVppMount::Signature ||
            Header.Version < RedFactionVppMount::MinimumRevision ||
            Header.FileCount == 0)
        {
            IndexingErrors.Add(FString::Printf(TEXT("Skipped non-Red-Faction or unsupported VPP archive: %s"), *ArchivePath));
            continue;
        }

        if (Header.FileCount > static_cast<uint32>(RedFactionVppMount::MaximumEntries - TotalAdmittedEntryCount))
        {
            IndexingErrors.Add(FString::Printf(
                TEXT("Skipped VPP archive because it would exceed RF's %d-entry pool: %s"),
                RedFactionVppMount::MaximumEntries,
                *ArchivePath));
            continue;
        }

        const int64 TableBytes = static_cast<int64>(Header.FileCount) * sizeof(FRedFactionVppEntryRaw);
        const int64 DataOffset = RedFactionVppMount::Alignment +
            AlignToBoundary(TableBytes, RedFactionVppMount::Alignment);
        if (ActualArchiveSize < RedFactionVppMount::Alignment || DataOffset > ActualArchiveSize)
        {
            IndexingErrors.Add(FString::Printf(TEXT("Skipped truncated VPP table: %s"), *ArchivePath));
            continue;
        }

        if (!FileHandle->Seek(RedFactionVppMount::Alignment))
        {
            IndexingErrors.Add(FString::Printf(TEXT("Failed to seek to VPP file table: %s"), *ArchivePath));
            continue;
        }

        TArray<FRedFactionVppEntryRaw> Entries;
        Entries.SetNumUninitialized(static_cast<int32>(Header.FileCount));
        if (!FileHandle->Read(
                reinterpret_cast<uint8*>(Entries.GetData()),
                static_cast<int64>(Entries.Num()) * sizeof(FRedFactionVppEntryRaw)))
        {
            IndexingErrors.Add(FString::Printf(TEXT("Failed to read VPP file table: %s"), *ArchivePath));
            continue;
        }

        bool bEntryNamesAreValid = true;
        for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
        {
            if (!RedFactionVppMount::HasInFieldNullTerminator(
                    Entries[EntryIndex].FileName,
                    static_cast<int32>(sizeof(Entries[EntryIndex].FileName))))
            {
                IndexingErrors.Add(FString::Printf(
                    TEXT("Skipped VPP archive with unterminated 60-byte filename at entry %d: %s"),
                    EntryIndex,
                    *ArchivePath));
                bEntryNamesAreValid = false;
                break;
            }
        }
        if (!bEntryNamesAreValid)
        {
            continue;
        }

        int64 ValidatedPayloadOffset = DataOffset;
        bool bPayloadLayoutIsValid = true;
        for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
        {
            const int64 EntrySize = Entries[EntryIndex].FileSize;
            const int64 AlignedEntrySize = AlignToBoundary(EntrySize, RedFactionVppMount::Alignment);
            if (ValidatedPayloadOffset > ActualArchiveSize ||
                EntrySize > ActualArchiveSize - ValidatedPayloadOffset ||
                (EntryIndex + 1 < Entries.Num() &&
                    AlignedEntrySize > ActualArchiveSize - ValidatedPayloadOffset))
            {
                IndexingErrors.Add(FString::Printf(
                    TEXT("Skipped VPP archive with out-of-bounds payload %d: %s"),
                    EntryIndex,
                    *ArchivePath));
                bPayloadLayoutIsValid = false;
                break;
            }
            ValidatedPayloadOffset += AlignedEntrySize;
        }
        if (!bPayloadLayoutIsValid)
        {
            continue;
        }

        TotalAdmittedEntryCount += static_cast<int32>(Header.FileCount);
        FRedFactionVppReverseArchiveReport& ArchiveReport = ArchiveReports.AddDefaulted_GetRef();
        ArchiveReport.ArchivePath = ArchivePath;
        ArchiveReport.RelativeArchivePath = MakeReverseRelativePath(InstallRoot, ArchivePath);
        ArchiveReport.HeaderVersion = Header.Version;
        ArchiveReport.HeaderFileCount = Header.FileCount;
        ArchiveReport.HeaderArchiveSize = Header.ArchiveSize;
        ArchiveReport.ActualArchiveSize = ActualArchiveSize;
        ArchiveReport.FileTableOffset = RedFactionVppMount::Alignment;
        ArchiveReport.DataOffset = DataOffset;
        int64 CurrentPayloadOffset = DataOffset;
        // ArchiveRoot was resolved before discovery. Reuse it instead of
        // re-enumerating install directories once per archive.
        const RedFactionVppMount::EArchiveGroup ArchiveGroup =
            RedFactionVppMount::ClassifyArchiveAgainstRoot(ArchiveRoot, FString(), ArchivePath);
        const bool bUserMapArchive = ArchiveGroup == RedFactionVppMount::EArchiveGroup::UserMapSingle ||
            ArchiveGroup == RedFactionVppMount::EArchiveGroup::UserMapMulti;
        for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
        {
            const FRedFactionVppEntryRaw& Entry = Entries[EntryIndex];

            ANSICHAR NullTerminatedName[61];
            FMemory::Memzero(NullTerminatedName, sizeof(NullTerminatedName));
            FMemory::Memcpy(NullTerminatedName, Entry.FileName, sizeof(Entry.FileName));

            FRedFactionVirtualFileLocation FileLocation;
            FileLocation.LogicalFileName = NormalizeLogicalFileName(ANSI_TO_TCHAR(NullTerminatedName));
            FileLocation.SourceArchivePath = ArchivePath;
            FileLocation.Offset = CurrentPayloadOffset;
            FileLocation.Size = Entry.FileSize;
            FileLocation.SourceGeneration = static_cast<int64>(VirtualFileSourceGeneration);

            const bool bSuppressUserMapTable =
                bUserMapArchive &&
                FPaths::GetExtension(FileLocation.LogicalFileName, true).Equals(TEXT(".tbl"), ESearchCase::IgnoreCase);
            if (!FileLocation.LogicalFileName.IsEmpty() && !bSuppressUserMapTable)
            {
                FRedFactionVppReverseEntryRecord& ReverseEntry = ArchiveReport.Entries.AddDefaulted_GetRef();
                ReverseEntry.EntryIndex = EntryIndex;
                ReverseEntry.LogicalFileName = FileLocation.LogicalFileName;
                ReverseEntry.Offset = FileLocation.Offset;
                ReverseEntry.Size = FileLocation.Size;
                ReverseEntry.Extension = FPaths::GetExtension(FileLocation.LogicalFileName, true).ToLower();
                if (ReverseEntry.Extension.IsEmpty())
                {
                    ReverseEntry.Extension = TEXT("<none>");
                }
                ArchiveReport.ExtensionCounts.FindOrAdd(ReverseEntry.Extension) += 1;

                if (const FRedFactionVirtualFileLocation* ExistingLocation = CachedVirtualFiles.Find(FileLocation.LogicalFileName))
                {
                    FRedFactionVppReverseDuplicateRecord& DuplicateRecord = DuplicateRecords.AddDefaulted_GetRef();
                    DuplicateRecord.LogicalFileName = FileLocation.LogicalFileName;
                    DuplicateRecord.ExistingArchivePath = ExistingLocation->SourceArchivePath;
                    DuplicateRecord.ReplacementArchivePath = FileLocation.SourceArchivePath;
                    DuplicateRecord.ExistingOffset = ExistingLocation->Offset;
                    DuplicateRecord.ExistingSize = ExistingLocation->Size;
                    DuplicateRecord.ReplacementOffset = FileLocation.Offset;
                    DuplicateRecord.ReplacementSize = FileLocation.Size;
                }

                CachedVirtualFiles.Add(FileLocation.LogicalFileName, FileLocation);
                CachedVppVirtualFiles.Add(FileLocation.LogicalFileName, FileLocation);
            }

            CurrentPayloadOffset += AlignToBoundary(Entry.FileSize, RedFactionVppMount::Alignment);
        }
    }

    // RF.i64 0x005929A0 resolves a registered loose file before calling the
    // VPP lookup fallback. Mirror that precedence for direct files in the
    // selected RF registered roots. RF.i64 sub_4F0A60 registers these exact
    // direct roots/masks; sub_592700 enumerates each with *.* and filters by
    // that root's mask before adding a loose lookup entry.
    TArray<TPair<FString, ERfLooseSearchRoot>> LooseSearchDirectories;
    LooseSearchDirectories.Emplace(RuntimeRoot, ERfLooseSearchRoot::Base);
    LooseSearchDirectories.Emplace(
        FPaths::Combine(RuntimeRoot, TEXT("data/movies")),
        ERfLooseSearchRoot::Movies);
    LooseSearchDirectories.Emplace(
        FPaths::Combine(RuntimeRoot, TEXT("data")),
        ERfLooseSearchRoot::DataConfig);
    LooseSearchDirectories.Emplace(
        FPaths::Combine(RuntimeRoot, TEXT("savegame")),
        ERfLooseSearchRoot::Savegame);
    LooseSearchDirectories.Emplace(
        FPaths::Combine(UserMapsRoot, TEXT("multi")),
        ERfLooseSearchRoot::VppContainer);
    LooseSearchDirectories.Emplace(
        FPaths::Combine(UserMapsRoot, TEXT("single")),
        ERfLooseSearchRoot::VppContainer);
    if (!ActiveModName.IsEmpty())
    {
        LooseSearchDirectories.Emplace(
            FPaths::Combine(RuntimeRoot, TEXT("mods"), ActiveModName),
            ERfLooseSearchRoot::VppContainer);
    }
    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
    for (const TPair<FString, ERfLooseSearchRoot>& LooseSearch : LooseSearchDirectories)
    {
        const FString& LooseSearchDirectory = LooseSearch.Key;
        if (!IFileManager::Get().DirectoryExists(*LooseSearchDirectory))
        {
            continue;
        }

        TArray<FString> DirectLooseFileNames;
        IFileManager::Get().FindFiles(
            DirectLooseFileNames,
            *(FPaths::Combine(LooseSearchDirectory, TEXT("*"))),
            true,
            false);
        DirectLooseFileNames.Sort([](const FString& Left, const FString& Right)
        {
            return Left.Compare(Right, ESearchCase::CaseSensitive) < 0;
        });
        for (const FString& LooseFileName : DirectLooseFileNames)
        {
            const FString LogicalName = NormalizeLogicalFileName(LooseFileName);
            FRedFactionVirtualFileLocation* ExistingLocation = CachedVirtualFiles.Find(LogicalName);
            if (LooseFileName.StartsWith(TEXT(".")) ||
                !IsCapturedRfLooseAssetFileNameForRoot(LogicalName, LooseSearch.Value) ||
                (ExistingLocation && ExistingLocation->bLooseFileOverride))
            {
                continue;
            }

            FString LooseFilePath = FPaths::Combine(LooseSearchDirectory, LooseFileName);
            FPaths::NormalizeFilename(LooseFilePath);
            CaptureVirtualFileSourcePath(LooseFilePath);
            const int64 LooseFileSize = PlatformFile.FileSize(*LooseFilePath);
            if (LooseFileSize < 0 || LooseFileSize > MAX_int32)
            {
                continue;
            }

            FRedFactionVirtualFileLocation& LooseLocation = ExistingLocation
                ? *ExistingLocation
                : CachedVirtualFiles.Add(LogicalName);
            LooseLocation.LogicalFileName = LogicalName;
            LooseLocation.SourceArchivePath = LooseFilePath;
            LooseLocation.Offset = 0;
            LooseLocation.Size = LooseFileSize;
            LooseLocation.bLooseFileOverride = true;
            LooseLocation.SourceGeneration = static_cast<int64>(VirtualFileSourceGeneration);
        }
    }

    // A source can change while its table is being parsed. Do not publish
    // offsets or a cache identity assembled from more than one observation.
    if (!IsVirtualFileSourceSnapshotCurrent())
    {
        AdvanceVirtualFileSourceGeneration();
        ClearVirtualFileCacheForSourceChange();
        CachedVirtualIndexRoot.Empty();
        CachedVirtualIndexActiveModName.Empty();
        CachedArchivePaths.Empty();
        CachedVirtualFiles.Empty();
        CachedVppVirtualFiles.Empty();
        CachedVirtualSourceStamps.Empty();
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        if (OutArchivePaths)
        {
            OutArchivePaths->Reset();
        }
        if (OutError)
        {
            *OutError = TEXT("The Red Faction install source changed while its virtual-file index was being built; retry the request.");
        }
        return false;
    }

    LastVirtualSourceSnapshotFrame = GFrameCounter;
    WriteVppReverseReports(InstallRoot, ArchiveReports, CachedVirtualFiles, IndexingErrors, DuplicateRecords);

    if (OutArchivePaths)
    {
        *OutArchivePaths = CachedArchivePaths;
    }

    if (CachedVirtualFiles.Num() == 0)
    {
        if (OutError)
        {
            *OutError = IndexingErrors.Num() > 0
                ? FString::Join(IndexingErrors, TEXT("\n"))
                : TEXT("No Red Faction VPP archives were found under the configured install root.");
        }
        return false;
    }

    if (OutError)
    {
        OutError->Reset();
    }
    return true;
}

void URedFactionInstallSubsystem::DiscoverArchivePaths(
    const FString& InstallRoot,
    const FString& ActiveModName,
    TArray<FString>& OutArchivePaths) const
{
    RedFactionVppMount::DiscoverArchiveMountPlan(InstallRoot, ActiveModName, OutArchivePaths);
}

bool URedFactionInstallSubsystem::ReadArchiveBytes(const FRedFactionVirtualFileLocation& FileLocation, TArray<uint8>& OutBytes, FString& OutError) const
{
    OutBytes.Reset();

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
    if (FileLocation.Size > 0 && !FileHandle->Read(OutBytes.GetData(), FileLocation.Size))
    {
        OutBytes.Reset();
        OutError = FString::Printf(TEXT("Failed to read archived Red Faction file: %s"), *FileLocation.LogicalFileName);
        return false;
    }

    OutError.Reset();
    return true;
}

void URedFactionInstallSubsystem::TrimVirtualFileCache_NoLock()
{
    while (VirtualFileCacheBudgetBytes >= 0 &&
        CachedVirtualFileBytesTotal > VirtualFileCacheBudgetBytes &&
        CachedVirtualFileBytes.Num() > 0)
    {
        FString OldestKey;
        int64 OldestSerial = MAX_int64;
        int64 OldestSize = 0;

        for (const TPair<FString, FRedFactionVirtualFileCacheEntry>& CachePair : CachedVirtualFileBytes)
        {
            if (CachePair.Value.LastAccessSerial < OldestSerial)
            {
                OldestKey = CachePair.Key;
                OldestSerial = CachePair.Value.LastAccessSerial;
                OldestSize = CachePair.Value.Bytes.Num();
            }
        }

        if (OldestKey.IsEmpty())
        {
            break;
        }

        CachedVirtualFileBytes.Remove(OldestKey);
        CachedVirtualFileBytesTotal = FMath::Max<int64>(0, CachedVirtualFileBytesTotal - OldestSize);
    }
}

FString URedFactionInstallSubsystem::NormalizeLogicalFileName(const FString& LogicalFileName)
{
    FString Normalized = FPaths::GetCleanFilename(LogicalFileName);
    FPaths::NormalizeFilename(Normalized);
    return Normalized.ToLower();
}

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
    struct FRedFactionSyntheticVppMember
    {
        FString Name;
        TArray<uint8> Bytes;

        FRedFactionSyntheticVppMember(const TCHAR* InName, TArray<uint8> InBytes)
            : Name(InName)
            , Bytes(MoveTemp(InBytes))
        {
        }
    };

    struct FRedFactionScopedSyntheticVppRoot
    {
        FString Root;

        ~FRedFactionScopedSyntheticVppRoot()
        {
            if (!Root.IsEmpty())
            {
                IFileManager::Get().DeleteDirectory(*Root, false, true);
            }
        }
    };

    struct FRedFactionScopedActiveModSetting
    {
        URedFactionInstallSettings* Settings = nullptr;
        FString PreviousActiveModName;

        explicit FRedFactionScopedActiveModSetting(const TCHAR* ActiveModName)
        {
            Settings = GetMutableDefault<URedFactionInstallSettings>();
            PreviousActiveModName = Settings->ActiveModName;
            Settings->ActiveModName = ActiveModName;
        }

        ~FRedFactionScopedActiveModSetting()
        {
            Settings->ActiveModName = PreviousActiveModName;
        }
    };

    bool WriteSyntheticVpp(
        const FString& ArchivePath,
        const uint32 Revision,
        const TArray<FRedFactionSyntheticVppMember>& Members,
        FString& OutError)
    {
        if (Members.IsEmpty())
        {
            OutError = TEXT("Synthetic VPP fixtures require at least one member.");
            return false;
        }

        const int64 TableBytes = static_cast<int64>(Members.Num()) * sizeof(FRedFactionVppEntryRaw);
        const int64 DataOffset = RedFactionVppMount::Alignment +
            AlignToBoundary(TableBytes, RedFactionVppMount::Alignment);
        int64 ArchiveSize = DataOffset;
        for (const FRedFactionSyntheticVppMember& Member : Members)
        {
            ArchiveSize += AlignToBoundary(Member.Bytes.Num(), RedFactionVppMount::Alignment);
        }
        if (ArchiveSize > MAX_int32)
        {
            OutError = TEXT("Synthetic VPP fixture exceeds the test array limit.");
            return false;
        }

        TArray<uint8> ArchiveBytes;
        ArchiveBytes.SetNumZeroed(static_cast<int32>(ArchiveSize));

        FRedFactionVppHeaderRaw Header;
        Header.Signature = RedFactionVppMount::Signature;
        Header.Version = Revision;
        Header.FileCount = Members.Num();
        Header.ArchiveSize = static_cast<uint32>(ArchiveSize);
        FMemory::Memcpy(ArchiveBytes.GetData(), &Header, sizeof(Header));

        int64 CurrentPayloadOffset = DataOffset;
        for (int32 MemberIndex = 0; MemberIndex < Members.Num(); ++MemberIndex)
        {
            const FRedFactionSyntheticVppMember& Member = Members[MemberIndex];
            FRedFactionVppEntryRaw Entry;
            FMemory::Memzero(Entry);
            const FTCHARToUTF8 Utf8Name(*Member.Name);
            const int32 NameBytes = FMath::Min(Utf8Name.Length(), static_cast<int32>(sizeof(Entry.FileName) - 1));
            FMemory::Memcpy(Entry.FileName, Utf8Name.Get(), NameBytes);
            Entry.FileSize = Member.Bytes.Num();
            FMemory::Memcpy(
                ArchiveBytes.GetData() + RedFactionVppMount::Alignment +
                    static_cast<int64>(MemberIndex) * sizeof(FRedFactionVppEntryRaw),
                &Entry,
                sizeof(Entry));

            if (!Member.Bytes.IsEmpty())
            {
                FMemory::Memcpy(
                    ArchiveBytes.GetData() + CurrentPayloadOffset,
                    Member.Bytes.GetData(),
                    Member.Bytes.Num());
            }
            CurrentPayloadOffset += AlignToBoundary(Member.Bytes.Num(), RedFactionVppMount::Alignment);
        }

        if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(ArchivePath), true) ||
            !FFileHelper::SaveArrayToFile(ArchiveBytes, *ArchivePath))
        {
            OutError = FString::Printf(TEXT("Failed to write synthetic VPP fixture: %s"), *ArchivePath);
            return false;
        }

        OutError.Reset();
        return true;
    }

    bool RewriteSyntheticVppReportedArchiveSize(
        const FString& ArchivePath,
        const uint32 ReportedArchiveSize,
        FString& OutError)
    {
        TArray<uint8> ArchiveBytes;
        if (!FFileHelper::LoadFileToArray(ArchiveBytes, *ArchivePath) ||
            ArchiveBytes.Num() < static_cast<int32>(sizeof(FRedFactionVppHeaderRaw)))
        {
            OutError = FString::Printf(TEXT("Failed to reopen synthetic VPP header: %s"), *ArchivePath);
            return false;
        }

        FRedFactionVppHeaderRaw Header;
        FMemory::Memcpy(&Header, ArchiveBytes.GetData(), sizeof(Header));
        Header.ArchiveSize = ReportedArchiveSize;
        FMemory::Memcpy(ArchiveBytes.GetData(), &Header, sizeof(Header));
        if (!FFileHelper::SaveArrayToFile(ArchiveBytes, *ArchivePath))
        {
            OutError = FString::Printf(TEXT("Failed to rewrite synthetic VPP header: %s"), *ArchivePath);
            return false;
        }

        OutError.Reset();
        return true;
    }

    bool RewriteSyntheticVppEntryNameWithoutTerminator(
        const FString& ArchivePath,
        const int32 EntryIndex,
        FString& OutError)
    {
        constexpr int64 NameFieldBytes = 60;
        TArray<uint8> ArchiveBytes;
        if (!FFileHelper::LoadFileToArray(ArchiveBytes, *ArchivePath))
        {
            OutError = FString::Printf(TEXT("Failed to reopen synthetic VPP table: %s"), *ArchivePath);
            return false;
        }

        const int64 EntryOffset = RedFactionVppMount::Alignment +
            static_cast<int64>(EntryIndex) * sizeof(FRedFactionVppEntryRaw);
        if (EntryIndex < 0 || EntryOffset < 0 ||
            EntryOffset + NameFieldBytes > ArchiveBytes.Num())
        {
            OutError = FString::Printf(
                TEXT("Synthetic VPP entry index is outside the file table: %d (%s)"),
                EntryIndex,
                *ArchivePath);
            return false;
        }

        FMemory::Memset(ArchiveBytes.GetData() + EntryOffset, 'X', NameFieldBytes);
        if (!FFileHelper::SaveArrayToFile(ArchiveBytes, *ArchivePath))
        {
            OutError = FString::Printf(TEXT("Failed to rewrite synthetic VPP filename: %s"), *ArchivePath);
            return false;
        }

        OutError.Reset();
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionNativeVppMountSemanticsTest,
    "UnrealRed.Streaming.NativeVppMountSemantics",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionNativeVppMountSemanticsTest::RunTest(const FString& Parameters)
{
    FRedFactionScopedActiveModSetting ActiveModSetting(TEXT("test_mod"));
    FRedFactionScopedSyntheticVppRoot Fixture;
    Fixture.Root = FPaths::Combine(
        FPaths::ProjectIntermediateDir(),
        TEXT("Automation"),
        FString::Printf(TEXT("RFVppNativeMount_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    if (!IFileManager::Get().MakeDirectory(*Fixture.Root, true))
    {
        AddError(FString::Printf(TEXT("Unable to create VPP fixture root: %s"), *Fixture.Root));
        return false;
    }

    FString Error;
    TArray<FRedFactionSyntheticVppMember> Members;
    Members.Emplace(TEXT("precedence.tga"), TArray<uint8>{0x10});
    Members.Emplace(TEXT("precedence.txt"), TArray<uint8>{0x11});
    Members.Emplace(TEXT("vpp_precedence.bin"), TArray<uint8>{0x10});
    Members.Emplace(TEXT("revision2.bin"), TArray<uint8>{0x20});
    Members.Emplace(TEXT("protected.tbl"), TArray<uint8>{0x30});
    Members.Emplace(TEXT("stock_table.tbl"), TArray<uint8>{0x31});
    if (!WriteSyntheticVpp(FPaths::Combine(Fixture.Root, TEXT("maps_en.vpp")), 2, Members, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("precedence.tga"), TArray<uint8>{0x40});
    Members.Emplace(TEXT("precedence.txt"), TArray<uint8>{0x41});
    Members.Emplace(TEXT("vpp_precedence.bin"), TArray<uint8>{0x40});
    if (!WriteSyntheticVpp(FPaths::Combine(Fixture.Root, TEXT("maps1.vpp")), 1, Members, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("unterminated_name.bin"), TArray<uint8>{0xE0});
    Members.Emplace(TEXT("valid_sibling_rejected.bin"), TArray<uint8>{0xE1});
    const FString UnterminatedNameArchivePath = FPaths::Combine(Fixture.Root, TEXT("maps2.vpp"));
    if (!WriteSyntheticVpp(UnterminatedNameArchivePath, 1, Members, Error) ||
        !RewriteSyntheticVppEntryNameWithoutTerminator(UnterminatedNameArchivePath, 0, Error))
    {
        AddError(Error);
        return false;
    }

    FString ValidBoundaryName;
    ValidBoundaryName.Reserve(59);
    for (int32 CharacterIndex = 0; CharacterIndex < 55; ++CharacterIndex)
    {
        ValidBoundaryName.AppendChar(TEXT('n'));
    }
    ValidBoundaryName += TEXT(".bin");
    Members.Reset();
    Members.Emplace(*ValidBoundaryName, TArray<uint8>{0xE2});
    if (!WriteSyntheticVpp(FPaths::Combine(Fixture.Root, TEXT("maps3.vpp")), 1, Members, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("undersized_header.bin"), TArray<uint8>{0xD0});
    const FString UndersizedHeaderArchivePath = FPaths::Combine(Fixture.Root, TEXT("levels2.vpp"));
    if (!WriteSyntheticVpp(UndersizedHeaderArchivePath, 1, Members, Error) ||
        !RewriteSyntheticVppReportedArchiveSize(UndersizedHeaderArchivePath, 1, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("oversized_header.bin"), TArray<uint8>{0xD1});
    const FString OversizedHeaderArchivePath = FPaths::Combine(Fixture.Root, TEXT("levels3.vpp"));
    if (!WriteSyntheticVpp(OversizedHeaderArchivePath, 1, Members, Error) ||
        !RewriteSyntheticVppReportedArchiveSize(OversizedHeaderArchivePath, MAX_uint32, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("rejected_revision.bin"), TArray<uint8>{0x50});
    if (!WriteSyntheticVpp(FPaths::Combine(Fixture.Root, TEXT("ui.vpp")), 0, Members, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("dynamic.bin"), TArray<uint8>{0x60});
    Members.Emplace(TEXT("protected.tbl"), TArray<uint8>{0x61});
    Members.Emplace(TEXT("stock_table.tbl"), TArray<uint8>{0x62});
    Members.Emplace(TEXT("user_only.tbl"), TArray<uint8>{0x63});
    if (!WriteSyntheticVpp(
            FPaths::Combine(Fixture.Root, TEXT("user_maps/single/a_single.vpp")),
            1,
            Members,
            Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("same_archive.bin"), TArray<uint8>{0x70});
    if (!WriteSyntheticVpp(
            FPaths::Combine(Fixture.Root, TEXT("user_maps/single/same.vpp")),
            1,
            Members,
            Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("dynamic.bin"), TArray<uint8>{0x80});
    Members.Emplace(TEXT("protected.tbl"), TArray<uint8>{0x81});
    Members.Emplace(TEXT("stock_table.tbl"), TArray<uint8>{0x82});
    Members.Emplace(TEXT("user_only.tbl"), TArray<uint8>{0x83});
    if (!WriteSyntheticVpp(
            FPaths::Combine(Fixture.Root, TEXT("user_maps/multi/b_multi.vpp")),
            1,
            Members,
            Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("same_archive.bin"), TArray<uint8>{0x90});
    if (!WriteSyntheticVpp(
            FPaths::Combine(Fixture.Root, TEXT("user_maps/multi/same.vpp")),
            1,
            Members,
            Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("ignored_suffix.bin"), TArray<uint8>{0xA0});
    if (!WriteSyntheticVpp(FPaths::Combine(Fixture.Root, TEXT("ignored.vpp.bak")), 1, Members, Error) ||
        !WriteSyntheticVpp(
            FPaths::Combine(Fixture.Root, TEXT("user_maps/multi/nested/ignored.vpp")),
            1,
            Members,
            Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("unknown_top_level.bin"), TArray<uint8>{0xA1});
    if (!WriteSyntheticVpp(FPaths::Combine(Fixture.Root, TEXT("unknown.vpp")), 1, Members, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("stray_data.bin"), TArray<uint8>{0xA3});
    if (!WriteSyntheticVpp(FPaths::Combine(Fixture.Root, TEXT("Data/custom.vpp")), 1, Members, Error))
    {
        AddError(Error);
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("malformed_payload.bin"), TArray<uint8>{0xA2});
    const FString MalformedArchivePath = FPaths::Combine(Fixture.Root, TEXT("levelsbg.vpp"));
    if (!WriteSyntheticVpp(MalformedArchivePath, 1, Members, Error))
    {
        AddError(Error);
        return false;
    }
    TArray<uint8> TruncatedArchiveBytes;
    if (!FFileHelper::LoadFileToArray(TruncatedArchiveBytes, *MalformedArchivePath))
    {
        AddError(TEXT("Unable to reopen the malformed VPP fixture."));
        return false;
    }
    TruncatedArchiveBytes.SetNum(static_cast<int32>(RedFactionVppMount::Alignment * 2));
    if (!FFileHelper::SaveArrayToFile(TruncatedArchiveBytes, *MalformedArchivePath))
    {
        AddError(TEXT("Unable to truncate the malformed VPP fixture."));
        return false;
    }

    Members.Reset();
    Members.Emplace(TEXT("dynamic.bin"), TArray<uint8>{0xB0});
    Members.Emplace(TEXT("protected.tbl"), TArray<uint8>{0xB1});
    Members.Emplace(TEXT("mod_only.bin"), TArray<uint8>{0xB2});
    if (!WriteSyntheticVpp(
            FPaths::Combine(Fixture.Root, TEXT("mods/test_mod/mod_patch.vpp")),
            1,
            Members,
            Error))
    {
        AddError(Error);
        return false;
    }

    const FString UnregisteredLooseTgaPath = FPaths::Combine(Fixture.Root, TEXT("precedence.tga"));
    if (!FFileHelper::SaveArrayToFile(TArray<uint8>{0xC0}, *UnregisteredLooseTgaPath))
    {
        AddError(TEXT("Unable to write the unregistered loose TGA fixture."));
        return false;
    }
    const FString LoosePrecedencePath = FPaths::Combine(Fixture.Root, TEXT("precedence.txt"));
    if (!FFileHelper::SaveArrayToFile(TArray<uint8>{0xC1}, *LoosePrecedencePath))
    {
        AddError(TEXT("Unable to write the native loose-file precedence fixture."));
        return false;
    }
    const FString LooseOnlyVfxPath = FPaths::Combine(Fixture.Root, TEXT("loose_only.vfx"));
    if (!FFileHelper::SaveArrayToFile(TArray<uint8>{0xC2}, *LooseOnlyVfxPath))
    {
        AddError(TEXT("Unable to write the unregistered loose-only VFX fixture."));
        return false;
    }
    const FString LooseOnlyTextPath = FPaths::Combine(Fixture.Root, TEXT("loose_only.txt"));
    if (!FFileHelper::SaveArrayToFile(TArray<uint8>{0xC3}, *LooseOnlyTextPath))
    {
        AddError(TEXT("Unable to write the registered loose-only text fixture."));
        return false;
    }
    const FString HiddenLooseTextPath = FPaths::Combine(Fixture.Root, TEXT(".hidden.txt"));
    if (!FFileHelper::SaveArrayToFile(TArray<uint8>{0xC7}, *HiddenLooseTextPath))
    {
        AddError(TEXT("Unable to write the hidden loose text fixture."));
        return false;
    }
    const FString LooseMoviePath = FPaths::Combine(Fixture.Root, TEXT("data/movies/loose_movie.bik"));
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(LooseMoviePath), true) ||
        !FFileHelper::SaveArrayToFile(TArray<uint8>{0xC4}, *LooseMoviePath))
    {
        AddError(TEXT("Unable to write the registered loose movie fixture."));
        return false;
    }
    const FString LooseConfigPath = FPaths::Combine(Fixture.Root, TEXT("data/loose_data.cfg"));
    if (!FFileHelper::SaveArrayToFile(TArray<uint8>{0xC5}, *LooseConfigPath))
    {
        AddError(TEXT("Unable to write the registered loose data-config fixture."));
        return false;
    }
    const FString LooseSavePath = FPaths::Combine(Fixture.Root, TEXT("savegame/slot_test.svl"));
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(LooseSavePath), true) ||
        !FFileHelper::SaveArrayToFile(TArray<uint8>{0xC6}, *LooseSavePath))
    {
        AddError(TEXT("Unable to write the registered loose savegame fixture."));
        return false;
    }

    UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
    URedFactionInstallSubsystem* Subsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);
    TestNotNull(TEXT("A transient subsystem can index the synthetic native mount plan"), Subsystem);
    if (!Subsystem || !Subsystem->SetRuntimeInstallRootOverride(Fixture.Root, Error))
    {
        AddError(FString::Printf(TEXT("Synthetic install root was rejected: %s"), *Error));
        return false;
    }

    TArray<FString> ArchivePaths;
    if (!Subsystem->EnumerateKnownArchives(ArchivePaths, Error))
    {
        AddError(FString::Printf(TEXT("Synthetic archives could not be enumerated: %s"), *Error));
        return false;
    }

    auto FindArchiveIndex = [&ArchivePaths](const TCHAR* FileName)
    {
        return ArchivePaths.IndexOfByPredicate([FileName](const FString& ArchivePath)
        {
            return FPaths::GetCleanFilename(ArchivePath).Equals(FileName, ESearchCase::IgnoreCase);
        });
    };

    const int32 MapsEnIndex = FindArchiveIndex(TEXT("maps_en.vpp"));
    const int32 Maps1Index = FindArchiveIndex(TEXT("maps1.vpp"));
    const int32 SingleIndex = FindArchiveIndex(TEXT("a_single.vpp"));
    const int32 MultiIndex = FindArchiveIndex(TEXT("b_multi.vpp"));
    const int32 ActiveModIndex = FindArchiveIndex(TEXT("mod_patch.vpp"));
    TestTrue(TEXT("RF retail order mounts maps_en before maps1"), MapsEnIndex != INDEX_NONE && MapsEnIndex < Maps1Index);
    TestTrue(TEXT("RF dynamic order mounts single user maps before multi user maps"), SingleIndex != INDEX_NONE && SingleIndex < MultiIndex);
    TestTrue(TEXT("The selected active mod mounts after user-map packs"), MultiIndex != INDEX_NONE && MultiIndex < ActiveModIndex);
    TestEqual(TEXT("Exact archive discovery omits .vpp.bak"), FindArchiveIndex(TEXT("ignored.vpp.bak")), INDEX_NONE);
    TestEqual(TEXT("Unknown top-level packs are not native RF mounts"), FindArchiveIndex(TEXT("unknown.vpp")), INDEX_NONE);
    TestEqual(TEXT("A stray Data pack does not mask a valid top-level retail install"), FindArchiveIndex(TEXT("custom.vpp")), INDEX_NONE);

    int32 SameArchiveCount = 0;
    for (const FString& ArchivePath : ArchivePaths)
    {
        SameArchiveCount += FPaths::GetCleanFilename(ArchivePath).Equals(TEXT("same.vpp"), ESearchCase::IgnoreCase) ? 1 : 0;
    }
    TestEqual(TEXT("The first case-insensitive archive basename wins"), SameArchiveCount, 1);

    auto VerifyPayload = [this, Subsystem, &Error](
        const TCHAR* LogicalFileName,
        const TCHAR* ExpectedArchive,
        const uint8 ExpectedByte,
        const bool bExpectedLooseFile)
    {
        FRedFactionVirtualFileLocation Location;
        Error.Reset();
        const bool bResolved = Subsystem->ResolveVirtualFileLocation(LogicalFileName, Location, Error);
        TestTrue(*FString::Printf(TEXT("Resolve %s: %s"), LogicalFileName, *Error), bResolved);
        if (!bResolved)
        {
            return;
        }
        TestTrue(
            *FString::Printf(TEXT("%s resolves from %s"), LogicalFileName, ExpectedArchive),
            FPaths::GetCleanFilename(Location.SourceArchivePath).Equals(ExpectedArchive, ESearchCase::IgnoreCase));
        TestEqual(
            *FString::Printf(TEXT("%s loose-file source classification"), LogicalFileName),
            Location.bLooseFileOverride,
            bExpectedLooseFile);

        TArray<uint8> Bytes;
        Error.Reset();
        const bool bRead = Subsystem->ReadVirtualFileBytes(LogicalFileName, Bytes, Error);
        TestTrue(*FString::Printf(TEXT("Read %s: %s"), LogicalFileName, *Error), bRead);
        if (bRead)
        {
            TestTrue(
                *FString::Printf(TEXT("%s payload matches native precedence"), LogicalFileName),
                Bytes.Num() == 1 && Bytes[0] == ExpectedByte);
        }
    };

    VerifyPayload(TEXT("dir\\VPP_PRECEDENCE.BIN"), TEXT("maps1.vpp"), 0x40, false);
    VerifyPayload(TEXT("dir\\PRECEDENCE.TGA"), TEXT("maps1.vpp"), 0x40, false);
    VerifyPayload(TEXT("dir\\PRECEDENCE.TXT"), TEXT("maps1.vpp"), 0x41, false);
    VerifyPayload(TEXT("PRECEDENCE.TXT"), TEXT("precedence.txt"), 0xC1, true);
    VerifyPayload(TEXT("loose_only.txt"), TEXT("loose_only.txt"), 0xC3, true);
    VerifyPayload(TEXT("loose_movie.bik"), TEXT("loose_movie.bik"), 0xC4, true);
    VerifyPayload(TEXT("loose_data.cfg"), TEXT("loose_data.cfg"), 0xC5, true);
    VerifyPayload(TEXT("slot_test.svl"), TEXT("slot_test.svl"), 0xC6, true);
    VerifyPayload(TEXT("revision2.bin"), TEXT("maps_en.vpp"), 0x20, false);
    VerifyPayload(TEXT("undersized_header.bin"), TEXT("levels2.vpp"), 0xD0, false);
    VerifyPayload(TEXT("oversized_header.bin"), TEXT("levels3.vpp"), 0xD1, false);
    VerifyPayload(*ValidBoundaryName, TEXT("maps3.vpp"), 0xE2, false);
    VerifyPayload(TEXT("dynamic.bin"), TEXT("mod_patch.vpp"), 0xB0, false);
    VerifyPayload(TEXT("same_archive.bin"), TEXT("same.vpp"), 0x70, false);
    VerifyPayload(TEXT("protected.tbl"), TEXT("mod_patch.vpp"), 0xB1, false);
    VerifyPayload(TEXT("stock_table.tbl"), TEXT("maps_en.vpp"), 0x31, false);
    VerifyPayload(TEXT("mod_only.bin"), TEXT("mod_patch.vpp"), 0xB2, false);

    TArray<uint8> QualifiedCachedBytes;
    Error.Reset();
    TestTrue(
        TEXT("A path-qualified request can cache its VPP fallback without aliasing the bare loose winner"),
        Subsystem->ReadVirtualFileBytesCached(
            TEXT("dir\\precedence.txt"), true, QualifiedCachedBytes, Error));
    TestTrue(
        TEXT("The path-qualified cache payload remains the VPP member"),
        QualifiedCachedBytes.Num() == 1 && QualifiedCachedBytes[0] == 0x41);
    TArray<uint8> BareCachedBytes;
    Error.Reset();
    TestTrue(
        TEXT("The cache-assisted bare request reads the loose winner"),
        Subsystem->ReadVirtualFileBytesCached(
            TEXT("precedence.txt"), true, BareCachedBytes, Error));
    TestTrue(
        TEXT("The cache-assisted bare payload is the loose file"),
        BareCachedBytes.Num() == 1 && BareCachedBytes[0] == 0xC1);
    QualifiedCachedBytes.Reset();
    Error.Reset();
    TestTrue(
        TEXT("The path-qualified VPP cache entry survives a bare loose read"),
        Subsystem->ReadCachedVirtualFileBytes(
            TEXT("dir\\precedence.txt"), QualifiedCachedBytes, Error));
    TestTrue(
        TEXT("The qualified cache key returns the exact VPP payload"),
        QualifiedCachedBytes.Num() == 1 && QualifiedCachedBytes[0] == 0x41);

    TArray<uint8> LooseCacheProbe;
    Error.Reset();
    TestFalse(
        TEXT("A production loose-file winner is deliberately absent from the retained byte cache"),
        Subsystem->ReadCachedVirtualFileBytes(TEXT("precedence.txt"), LooseCacheProbe, Error));

    TestTrue(
        TEXT("A same-length loose rewrite can occur without refreshing the index"),
        FFileHelper::SaveArrayToFile(TArray<uint8>{0xC8}, *LoosePrecedencePath));
    TArray<uint8> RewrittenLooseBytes;
    Error.Reset();
    TestTrue(
        TEXT("A cache-assisted loose read observes a same-length rewrite immediately"),
        Subsystem->ReadVirtualFileBytesCached(
            TEXT("precedence.txt"), true, RewrittenLooseBytes, Error));
    TestTrue(
        TEXT("The cache-assisted loose read returns the rewritten disk payload"),
        RewrittenLooseBytes.Num() == 1 && RewrittenLooseBytes[0] == 0xC8);
    TestTrue(
        TEXT("The loose precedence fixture can be restored for later source-epoch checks"),
        FFileHelper::SaveArrayToFile(TArray<uint8>{0xC1}, *LoosePrecedencePath));

    TArray<uint8> SeededVppBytes;
    Error.Reset();
    TestTrue(
        TEXT("An ordinary VPP basename can seed the retained cache"),
        Subsystem->ReadVirtualFileBytesCached(
            TEXT("vpp_precedence.bin"), true, SeededVppBytes, Error));
    TestTrue(
        TEXT("The seeded ordinary VPP payload is exact"),
        SeededVppBytes.Num() == 1 && SeededVppBytes[0] == 0x40);

    const TCHAR* SpecialRequests[] =
    {
        TEXT("C:\\missing\\vpp_precedence.bin"),
        TEXT("/missing/vpp_precedence.bin"),
        TEXT("\\missing\\vpp_precedence.bin"),
    };
    for (const TCHAR* SpecialRequest : SpecialRequests)
    {
        FRedFactionVirtualFileLocation SpecialLocation;
        Error.Reset();
        TestFalse(
            *FString::Printf(TEXT("Native special path bypasses indexed resolution: %s"), SpecialRequest),
            Subsystem->ResolveVirtualFileLocation(SpecialRequest, SpecialLocation, Error));
        TestTrue(
            *FString::Printf(TEXT("Special-path rejection is explicit: %s"), SpecialRequest),
            Error.Contains(TEXT("Special or absolute")));

        TArray<uint8> SpecialCachedBytes;
        Error.Reset();
        TestFalse(
            *FString::Printf(TEXT("Native special path cannot alias a basename cache entry: %s"), SpecialRequest),
            Subsystem->ReadCachedVirtualFileBytes(SpecialRequest, SpecialCachedBytes, Error));
    }

    FRedFactionVirtualFileLocation RejectedLocation;
    Error.Reset();
    TestFalse(
        TEXT("A base-root VFX is ignored because RF never registered that extension there"),
        Subsystem->ResolveVirtualFileLocation(TEXT("loose_only.vfx"), RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("A leading-dot file is ignored before RF applies the registered extension mask"),
        Subsystem->ResolveVirtualFileLocation(TEXT(".hidden.txt"), RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("Revision zero is rejected even though every nonzero revision is admitted"),
        Subsystem->ResolveVirtualFileLocation(TEXT("rejected_revision.bin"), RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("Nonrecursive user-map discovery omits nested archives"),
        Subsystem->ResolveVirtualFileLocation(TEXT("ignored_suffix.bin"), RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("Native retail discovery omits arbitrary top-level packs"),
        Subsystem->ResolveVirtualFileLocation(TEXT("unknown_top_level.bin"), RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("An unrecognized Data child pack is neither selected nor mounted"),
        Subsystem->ResolveVirtualFileLocation(TEXT("stray_data.bin"), RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("User-map-only tables remain deliberately unfindable"),
        Subsystem->ResolveVirtualFileLocation(TEXT("user_only.tbl"), RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("An out-of-bounds payload is rejected during index admission"),
        Subsystem->ResolveVirtualFileLocation(TEXT("malformed_payload.bin"), RejectedLocation, Error));
    FString UnterminatedName;
    UnterminatedName.Reserve(60);
    for (int32 CharacterIndex = 0; CharacterIndex < 60; ++CharacterIndex)
    {
        UnterminatedName.AppendChar(TEXT('X'));
    }
    Error.Reset();
    TestFalse(
        TEXT("A 60-byte VPP name without an in-field terminator rejects the whole archive"),
        Subsystem->ResolveVirtualFileLocation(UnterminatedName, RejectedLocation, Error));
    Error.Reset();
    TestFalse(
        TEXT("A valid sibling is not partially admitted from an invalid-name archive"),
        Subsystem->ResolveVirtualFileLocation(TEXT("valid_sibling_rejected.bin"), RejectedLocation, Error));

    FRedFactionVirtualFileLocation OldModLocation;
    Error.Reset();
    TestTrue(
        TEXT("The selected mod location is captured before changing mount identity"),
        Subsystem->ResolveVirtualFileLocation(TEXT("dynamic.bin"), OldModLocation, Error));
    TArray<uint8> CachedModBytes;
    Error.Reset();
    TestTrue(
        TEXT("The selected mod payload enters the source-bound cache"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("dynamic.bin"), true, CachedModBytes, Error));
    const uint64 GenerationBeforeModChange = Subsystem->GetVirtualFileSourceGeneration();
    ActiveModSetting.Settings->ActiveModName.Reset();
    TArray<uint8> StaleModCacheBytes;
    Error.Reset();
    TestFalse(
        TEXT("A location-bound cache read synchronizes and rejects the old active-mod epoch"),
        Subsystem->ReadCachedVirtualFileBytesForLocation(OldModLocation, StaleModCacheBytes, Error));
    Error.Reset();
    TestFalse(
        TEXT("A retained old-mod location cannot repopulate the cache after the mount identity changes"),
        Subsystem->CacheVirtualFileBytes(OldModLocation, CachedModBytes, Error));
    TestTrue(
        TEXT("Changing the configured active mod advances the source epoch"),
        Subsystem->GetVirtualFileSourceGeneration() != GenerationBeforeModChange);
    TArray<uint8> UnmoddedDynamicBytes;
    Error.Reset();
    TestTrue(
        TEXT("A cache-assisted read resolves against the new unmodded source"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("dynamic.bin"), false, UnmoddedDynamicBytes, Error));
    TestTrue(
        TEXT("The old mod cache cannot mask the multi-user-map payload"),
        UnmoddedDynamicBytes.Num() == 1 && UnmoddedDynamicBytes[0] == 0x80);
    ActiveModSetting.Settings->ActiveModName = TEXT("test_mod");

    TArray<uint8> CachedLooseBytes;
    Error.Reset();
    TestTrue(
        TEXT("The cache-assisted API reads the loose winner before refresh"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("precedence.txt"), true, CachedLooseBytes, Error));
    TestTrue(
        TEXT("The loose winner has the distinct disk payload"),
        CachedLooseBytes.Num() == 1 && CachedLooseBytes[0] == 0xC1);
    TestTrue(
        TEXT("The loose winner can be resized behind the existing index"),
        FFileHelper::SaveArrayToFile(TArray<uint8>{0xC1, 0xD1}, *LoosePrecedencePath));
    TArray<uint8> ResizedLooseBytes;
    Error.Reset();
    TestTrue(
        TEXT("A loose-file size change refreshes the source before another physical read"),
        Subsystem->ReadVirtualFileBytes(TEXT("precedence.txt"), ResizedLooseBytes, Error));
    TestTrue(TEXT("The refreshed loose read returns its entire new payload"), ResizedLooseBytes == TArray<uint8>({0xC1, 0xD1}));
    ResizedLooseBytes.Reset();
    Error.Reset();
    TestTrue(
        TEXT("The cache-assisted API reads the refreshed loose size"),
        Subsystem->ReadVirtualFileBytesCached(
            TEXT("precedence.txt"), true, ResizedLooseBytes, Error));
    TestTrue(
        TEXT("The synthetic loose winner can be removed before a same-root refresh"),
        IFileManager::Get().Delete(*LoosePrecedencePath, false, true, true));
    ResizedLooseBytes.Reset();
    Error.Reset();
    TestTrue(
        TEXT("Loose deletion refreshes the registered source and restores the VPP fallback"),
        Subsystem->ReadVirtualFileBytesCached(
            TEXT("precedence.txt"), true, ResizedLooseBytes, Error));

    const uint64 GenerationBeforeRefresh = Subsystem->GetVirtualFileSourceGeneration();
    Error.Reset();
    TestTrue(
        TEXT("The same install root can be explicitly refreshed"),
        Subsystem->SetRuntimeInstallRootOverride(Fixture.Root, Error));
    TestTrue(
        TEXT("A same-root refresh advances the source epoch before clearing streaming state"),
        Subsystem->GetVirtualFileSourceGeneration() != GenerationBeforeRefresh);
    VerifyPayload(TEXT("precedence.txt"), TEXT("maps1.vpp"), 0x41, false);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionPhysicalSourceTimestampPrecisionTest,
    "UnrealRed.Streaming.PhysicalSourceTimestampPrecision",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPhysicalSourceTimestampPrecisionTest::RunTest(const FString& Parameters)
{
#if PLATFORM_MAC || PLATFORM_LINUX
    FRedFactionScopedSyntheticVppRoot Fixture;
    Fixture.Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
        FPaths::ProjectIntermediateDir(), TEXT("Automation"),
        FString::Printf(TEXT("RFPhysicalTimestamp_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    IFileManager::Get().MakeDirectory(*Fixture.Root, true);
    // .bin is outside registered loose masks: direct async reads must observe
    // the file itself, independently of a mounted-directory generation change.
    const FString DirectPath = FPaths::Combine(Fixture.Root, TEXT("direct.bin"));
    if (!TestTrue(TEXT("The direct-file precision fixture is written"),
            FFileHelper::SaveArrayToFile(TArray<uint8>{1, 2, 3, 4}, *DirectPath)))
    {
        return false;
    }
    struct timespec Times[2] = {{1700000000, 100000000}, {1700000000, 100000000}};
    if (!TestEqual(TEXT("The first subsecond timestamp can be assigned"),
            ::utimensat(AT_FDCWD, TCHAR_TO_UTF8(*DirectPath), Times, 0), 0))
    {
        return false;
    }
    const FRedFactionInstallSourceFileStamp First = RedFactionInstallSource::ReadPhysicalFileStamp(DirectPath);
    struct stat FirstNative;
    if (!TestEqual(TEXT("The first native timestamp can be observed"),
            ::stat(TCHAR_TO_UTF8(*DirectPath), &FirstNative), 0))
    {
        return false;
    }
    TestTrue(TEXT("The direct file can be rewritten at the same size"),
        FFileHelper::SaveArrayToFile(TArray<uint8>{4, 3, 2, 1}, *DirectPath));
    Times[1].tv_nsec = 200000000;
    if (!TestEqual(TEXT("The second same-second timestamp can be assigned"),
            ::utimensat(AT_FDCWD, TCHAR_TO_UTF8(*DirectPath), Times, 0), 0))
    {
        return false;
    }
    struct stat SecondNative;
    if (!TestEqual(TEXT("The second native timestamp can be observed"),
            ::stat(TCHAR_TO_UTF8(*DirectPath), &SecondNative), 0))
    {
        return false;
    }
    const FRedFactionInstallSourceFileStamp Second = RedFactionInstallSource::ReadPhysicalFileStamp(DirectPath);
#if PLATFORM_MAC
    const bool bFilesystemRetainsSubseconds = FirstNative.st_mtimespec.tv_nsec != SecondNative.st_mtimespec.tv_nsec;
#else
    const bool bFilesystemRetainsSubseconds = FirstNative.st_mtim.tv_nsec != SecondNative.st_mtim.tv_nsec;
#endif
    if (bFilesystemRetainsSubseconds)
    {
        TestEqual(TEXT("Both writes occupy the same whole-second timestamp"),
            FirstNative.st_mtime, SecondNative.st_mtime);
        TestEqual(TEXT("Both writes have the same physical size"), First.Size, Second.Size);
        TestTrue(TEXT("The source snapshot preserves observed subsecond modification changes"),
            First.ModificationTime != Second.ModificationTime);
        TestFalse(TEXT("The direct async source guard rejects same-second same-size replacement bytes"),
            RedFactionInstallSource::StampsMatch(First, Second));
    }
    else
    {
        AddInfo(TEXT("This filesystem does not retain the assigned subsecond timestamps; explicit source refresh remains required for metadata-identical changes."));
    }
#else
    AddInfo(TEXT("This platform uses its native IPlatformFile timestamp precision; POSIX nanosecond conversion is not active."));
#endif
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionVirtualFileLiveSourceEpochTest,
    "UnrealRed.Streaming.VirtualFileLiveSourceEpoch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionVirtualFileLiveSourceEpochTest::RunTest(const FString& Parameters)
{
    FRedFactionScopedActiveModSetting ActiveModSetting(TEXT(""));
    FRedFactionScopedSyntheticVppRoot Fixture;
    Fixture.Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
        FPaths::ProjectIntermediateDir(), TEXT("Automation"),
        FString::Printf(TEXT("RFVppLiveSource_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    IFileManager::Get().MakeDirectory(*Fixture.Root, true);
    const FString ArchivePath = FPaths::Combine(Fixture.Root, TEXT("tables.vpp"));
    const FString LoosePath = FPaths::Combine(Fixture.Root, TEXT("precedence.txt"));
    TArray<FRedFactionSyntheticVppMember> Members;
    Members.Emplace(TEXT("mutable.bin"), TArray<uint8>{0x11});
    Members.Emplace(TEXT("precedence.txt"), TArray<uint8>{0x21});
    FString Error;
    if (!WriteSyntheticVpp(ArchivePath, 1, Members, Error))
    {
        AddError(Error);
        return false;
    }

    UGameInstance* GameInstance = NewObject<UGameInstance>();
    URedFactionInstallSubsystem* Subsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);
    if (!TestTrue(TEXT("The live-source fixture mounts"), Subsystem->SetRuntimeInstallRootOverride(Fixture.Root, Error)))
    {
        return false;
    }
    TArray<uint8> Bytes;
    TestTrue(TEXT("The original archive payload is cached"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("mutable.bin"), true, Bytes, Error));
    FRedFactionVirtualFileLocation OldLocation;
    TestTrue(TEXT("The initial physical location is captured"),
        Subsystem->ResolveVirtualFileLocation(TEXT("mutable.bin"), OldLocation, Error));
    const uint64 InitialGeneration = Subsystem->GetVirtualFileSourceGeneration();
    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
    const FDateTime OriginalTimestamp = PlatformFile.GetTimeStamp(*ArchivePath);
    Members[0].Bytes[0] = 0x12;
    TestTrue(TEXT("The mounted archive can be rewritten without changing its size"),
        WriteSyntheticVpp(ArchivePath, 1, Members, Error));
    PlatformFile.SetTimeStamp(*ArchivePath, OriginalTimestamp + FTimespan::FromSeconds(5));
    TestFalse(TEXT("A publication check discovers a same-frame archive replacement"),
        Subsystem->IsVirtualFileSourceGenerationCurrent(InitialGeneration));
    TestFalse(TEXT("Old captured bytes cannot be committed under rebuilt archive offsets"),
        Subsystem->CacheVirtualFileBytes(OldLocation, TArray<uint8>{0x11}, Error));
    TestTrue(TEXT("A cache-assisted read returns the replacement archive bytes"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("mutable.bin"), true, Bytes, Error));
    TestTrue(TEXT("Replacement archive bytes are exact"), Bytes == TArray<uint8>({0x12}));

    const uint64 BeforeLooseAddition = Subsystem->GetVirtualFileSourceGeneration();
    TestTrue(TEXT("A registered loose override can be added after mount"),
        FFileHelper::SaveArrayToFile(TArray<uint8>{0x31}, *LoosePath));
    TestTrue(TEXT("Directory metadata changes invalidate the decoded-cache epoch"),
        Subsystem->SynchronizeVirtualFileSourceGeneration(true) != BeforeLooseAddition);
    TestTrue(TEXT("The newly registered loose override takes precedence"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("precedence.txt"), true, Bytes, Error));
    TestTrue(TEXT("The new loose payload is returned"), Bytes == TArray<uint8>({0x31}));
    const uint64 BeforeLooseRewrite = Subsystem->GetVirtualFileSourceGeneration();
    const FDateTime LooseTimestamp = PlatformFile.GetTimeStamp(*LoosePath);
    TestTrue(TEXT("The loose override can be replaced at the same size"),
        FFileHelper::SaveArrayToFile(TArray<uint8>{0x32}, *LoosePath));
    PlatformFile.SetTimeStamp(*LoosePath, LooseTimestamp + FTimespan::FromSeconds(5));
    TestTrue(TEXT("A same-size loose rewrite invalidates higher-level cache identities"),
        Subsystem->SynchronizeVirtualFileSourceGeneration(true) != BeforeLooseRewrite);
    TestTrue(TEXT("The rewritten loose payload remains live"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("precedence.txt"), true, Bytes, Error));
    TestTrue(TEXT("Rewritten loose bytes are exact"), Bytes == TArray<uint8>({0x32}));
    TestTrue(TEXT("The loose winner can be deleted"), IFileManager::Get().Delete(*LoosePath));
    TestTrue(TEXT("Deletion refreshes the source before resolving the archive fallback"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("precedence.txt"), true, Bytes, Error));
    TestTrue(TEXT("The original VPP fallback is restored"), Bytes == TArray<uint8>({0x21}));

    const uint64 BeforeShutdown = Subsystem->GetVirtualFileSourceGeneration();
    Subsystem->Deinitialize();
    TestFalse(TEXT("An async owner cannot resurrect the source after shutdown"),
        Subsystem->IsVirtualFileSourceGenerationCurrent(BeforeShutdown));
    TestEqual(TEXT("A shutdown subsystem cannot publish a decoded-cache identity"),
        Subsystem->SynchronizeVirtualFileSourceGeneration(true), uint64{0});
    TestFalse(TEXT("A retained async owner cannot read the configured fallback install"),
        Subsystem->ReadVirtualFileBytes(TEXT("mutable.bin"), Bytes, Error));
    TestTrue(TEXT("A rejected post-shutdown read releases its output bytes"), Bytes.IsEmpty());

    const FRedFactionVirtualFileSourceIdentity CaseA { TEXT("/host/RedFaction"), 5, 1 };
    const FRedFactionVirtualFileSourceIdentity CaseB { TEXT("/host/redfaction"), 5, 1 };
    const FRedFactionVirtualFileSourceIdentity NormalizedA { TEXT("/host/./RedFaction/"), 5, 1 };
    TestFalse(TEXT("Distinct physical root spelling cannot alias on case-sensitive volumes"), CaseA.Matches(CaseB));
    TestTrue(TEXT("Equivalent physical paths still normalize"), CaseA.Matches(NormalizedA));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionSourceSelectionOwnershipTest,
    "UnrealRed.Streaming.SourceSelectionOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSourceSelectionOwnershipTest::RunTest(const FString& Parameters)
{
    struct FScopedConfiguration
    {
        FString CommandLine = FCommandLine::Get();
        FString Environment = FPlatformMisc::GetEnvironmentVariable(TEXT("RED_FACTION_INSTALL_DIR"));
        FString SettingsRoot = GetDefault<URedFactionInstallSettings>()->InstallRoot.Path;
        FString Mod = GetDefault<URedFactionInstallSettings>()->ActiveModName;
        bool bRequireMarker = GetDefault<URedFactionInstallSettings>()->bRequireKnownMarkerFile;
        ~FScopedConfiguration()
        {
            FCommandLine::Set(*CommandLine);
            FPlatformMisc::SetEnvironmentVar(TEXT("RED_FACTION_INSTALL_DIR"), *Environment);
            GetMutableDefault<URedFactionInstallSettings>()->InstallRoot.Path = SettingsRoot;
            GetMutableDefault<URedFactionInstallSettings>()->ActiveModName = Mod;
            GetMutableDefault<URedFactionInstallSettings>()->bRequireKnownMarkerFile = bRequireMarker;
        }
    } Configuration;
    FRedFactionScopedSyntheticVppRoot Fixture;
    Fixture.Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
        FPaths::ProjectIntermediateDir(), TEXT("Automation"),
        FString::Printf(TEXT("RFSourceOwnership_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    const FString Selected = FPaths::Combine(Fixture.Root, TEXT("selected"));
    const FString Fallback = FPaths::Combine(Fixture.Root, TEXT("fallback"));
    const FString Missing = FPaths::Combine(Fixture.Root, TEXT("missing"));
    const FString SelectedArchive = FPaths::Combine(Selected, TEXT("tables.vpp"));
    TArray<FRedFactionSyntheticVppMember> Members;
    Members.Emplace(TEXT("ownership.bin"), TArray<uint8>{0x11});
    FString Error;
    if (!WriteSyntheticVpp(SelectedArchive, 1, Members, Error))
    {
        AddError(Error);
        return false;
    }
    Members[0].Bytes[0] = 0x22;
    if (!WriteSyntheticVpp(FPaths::Combine(Fallback, TEXT("tables.vpp")), 1, Members, Error))
    {
        AddError(Error);
        return false;
    }
    auto* Settings = GetMutableDefault<URedFactionInstallSettings>();
    Settings->ActiveModName.Empty();
    Settings->bRequireKnownMarkerFile = true;
    Settings->InstallRoot.Path = Fallback;
    FPlatformMisc::SetEnvironmentVar(TEXT("RED_FACTION_INSTALL_DIR"), *Fallback);
    FCommandLine::Set(*FString::Printf(TEXT("-RFInstallDir=\"%s\""), *Fallback));
    UGameInstance* GameInstance = NewObject<UGameInstance>();
    auto* Subsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);
    TestTrue(TEXT("The selected install is admitted"), Subsystem->SetRuntimeInstallRootOverride(Selected, Error));
    TArray<uint8> Bytes;
    TestTrue(TEXT("Read and cache the selected source"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("ownership.bin"), true, Bytes, Error));
    TestTrue(TEXT("The selected bytes differ from every fallback"), Bytes == TArray<uint8>({0x11}));
    const TArray<uint8> PendingBytes = Bytes;
    FRedFactionVirtualFileLocation OldLocation;
    TestTrue(TEXT("Capture the selected physical location"),
        Subsystem->ResolveVirtualFileLocation(TEXT("ownership.bin"), OldLocation, Error));
    const uint64 OldGeneration = Subsystem->GetVirtualFileSourceGeneration();
    TestTrue(TEXT("Remove the selected install's sole marker and archive"),
        IFileManager::Get().Delete(*SelectedArchive));
    TestFalse(TEXT("Root loss must not select the valid command-line, environment or settings install"),
        Subsystem->HasValidInstallRoot());
    TestFalse(TEXT("A physical read fails after source loss"),
        Subsystem->ReadVirtualFileBytes(TEXT("ownership.bin"), Bytes, Error));
    TestTrue(TEXT("Source loss clears the read output and identifies the selected owner"),
        Bytes.IsEmpty() && Error.Contains(TEXT("Runtime override")));
    TestFalse(TEXT("The old source epoch cannot publish"),
        Subsystem->IsVirtualFileSourceGenerationCurrent(OldGeneration));
    const uint64 LostGeneration = Subsystem->GetVirtualFileSourceGeneration();
    TestTrue(TEXT("Source loss advances the epoch"), LostGeneration != OldGeneration);
    TestFalse(TEXT("Even the invalid epoch cannot authorize production publication"),
        Subsystem->IsVirtualFileSourceGenerationCurrent(LostGeneration));
    TestFalse(TEXT("Cache-assisted reads cannot migrate to the fallback"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("ownership.bin"), true, Bytes, Error));
    TestFalse(TEXT("Delayed cache commits are rejected"),
        Subsystem->CacheVirtualFileBytes(OldLocation, TArray<uint8>{0x11}, Error));

    // Deterministically hold the result of the physical read across source
    // loss, then run the real game-thread completion/cache/delegate path.
    auto* Action = URFStreamVirtualFilesAsyncAction::StreamVirtualFileAsync(nullptr, TEXT("ownership.bin"), true, true);
    Action->InstallSubsystem = Subsystem;
    TArray<FRedFactionAssetStreamResult> Results;
    auto& Result = Results.AddDefaulted_GetRef();
    Result.bSuccess = true;
    Result.Location = OldLocation;
    Result.Bytes = PendingBytes;
    Action->CompleteStream(MoveTemp(Results), FPlatformTime::Seconds(), 1, OldGeneration);
    TestTrue(TEXT("Delayed completion terminates after source loss"), Action->bTerminal);
    TestTrue(TEXT("Delayed completion releases bytes and physical location before delivery"),
        Results.Num() == 1 && !Results[0].bSuccess && Results[0].Bytes.GetAllocatedSize() == 0 &&
        Results[0].Location.SourceArchivePath.IsEmpty() && Results[0].Error.Contains(TEXT("source changed")));
    FRedFactionAssetStreamCacheStats Stats;
    Subsystem->GetVirtualFileCacheStats(Stats);
    TestEqual(TEXT("Source loss and late completion retain no cached files"), Stats.CachedFileCount, 0);
    TestEqual(TEXT("Repeated failures do not churn source epochs"), Subsystem->GetVirtualFileSourceGeneration(), LostGeneration);

    Members[0].Bytes[0] = 0x33;
    TestTrue(TEXT("Restore the selected physical source"), WriteSyntheticVpp(SelectedArchive, 1, Members, Error));
    TestTrue(TEXT("The selected source recovers without a new selection"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("ownership.bin"), true, Bytes, Error));
    TestTrue(TEXT("Recovery reads the restored selected payload"), Bytes == TArray<uint8>({0x33}));
    TestFalse(TEXT("Restoring the same path never revives an old location"),
        Subsystem->CacheVirtualFileBytes(OldLocation, TArray<uint8>{0x11}, Error));

    const uint64 BeforeInvalidMod = Subsystem->GetVirtualFileSourceGeneration();
    Settings->ActiveModName = TEXT("../invalid");
    TestEqual(TEXT("A malformed mod cannot publish a no-mod identity"), Subsystem->SynchronizeVirtualFileSourceGeneration(true), uint64{0});
    TestFalse(TEXT("Invalid mod rejects archive resolution with a useful error"),
        Subsystem->ReadVirtualFileBytes(TEXT("ownership.bin"), Bytes, Error));
    TestTrue(TEXT("The invalid mod is reported explicitly"), Error.Contains(TEXT("Invalid Red Faction active mod")));
    TestFalse(TEXT("Invalid mod retires the prior source"), Subsystem->IsVirtualFileSourceGenerationCurrent(BeforeInvalidMod));
    TArray<FString> Archives;
    Archives.Add(TEXT("stale archive"));
    RedFactionVppMount::DiscoverArchiveMountPlan(Selected, Archives);
    TestTrue(TEXT("Importer discovery also rejects invalid mod settings"), Archives.IsEmpty());
    Settings->ActiveModName.Empty();
    TestTrue(TEXT("Explicitly choosing no mod recovers the source"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("ownership.bin"), true, Bytes, Error));
    TestTrue(TEXT("No-mod recovery preserves selected content"), Bytes == TArray<uint8>({0x33}));
    FCommandLine::Set(*FString::Printf(TEXT("-RFInstallDir=\"%s\" -RFActiveMod=../invalid"), *Fallback));
    TestFalse(TEXT("Malformed command-line mod also fails"),
        Subsystem->ReadVirtualFileBytes(TEXT("ownership.bin"), Bytes, Error));
    FCommandLine::Set(*FString::Printf(TEXT("-RFInstallDir=\"%s\""), *Fallback));
    TestTrue(TEXT("Explicitly selecting another install is still supported"),
        Subsystem->SetRuntimeInstallRootOverride(Fallback, Error));
    TestTrue(TEXT("Read the explicitly selected replacement"),
        Subsystem->ReadVirtualFileBytes(TEXT("ownership.bin"), Bytes, Error));
    TestTrue(TEXT("Only explicit selection admits replacement bytes"), Bytes == TArray<uint8>({0x22}));
    Subsystem->Deinitialize();
    TestFalse(TEXT("Shutdown cannot report a configured fallback as valid"), Subsystem->HasValidInstallRoot());
    TestTrue(TEXT("Shutdown exposes no resolved install"), Subsystem->GetResolvedInstallRoot().IsEmpty());

    auto* ConfigurationOnly = NewObject<URedFactionInstallSubsystem>(GameInstance);
    FCommandLine::Set(*FString::Printf(TEXT("-RFInstallDir=\"%s\""), *Missing));
    TestFalse(TEXT("An invalid explicit command-line root does not fall through"), ConfigurationOnly->HasValidInstallRoot());
    FCommandLine::Set(TEXT(""));
    FPlatformMisc::SetEnvironmentVar(TEXT("RED_FACTION_INSTALL_DIR"), *Missing);
    TestFalse(TEXT("An invalid explicit environment root does not fall through"), ConfigurationOnly->HasValidInstallRoot());
    FPlatformMisc::SetEnvironmentVar(TEXT("RED_FACTION_INSTALL_DIR"), TEXT(""));
    TestTrue(TEXT("Absent higher-priority settings permit the project root"),
        ConfigurationOnly->ReadVirtualFileBytes(TEXT("ownership.bin"), Bytes, Error));
    TestTrue(TEXT("The project root payload is exact"), Bytes == TArray<uint8>({0x22}));
    Settings->InstallRoot.Path.Empty();
    TestEqual(TEXT("Removing all configuration retires the index"), ConfigurationOnly->SynchronizeVirtualFileSourceGeneration(true), uint64{0});
    TestFalse(TEXT("An unconfigured production epoch is never current"),
        ConfigurationOnly->IsVirtualFileSourceGenerationCurrent(ConfigurationOnly->GetVirtualFileSourceGeneration()));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionInstallRootDiscoveryCacheTest,
    "UnrealRed.Streaming.InstallRootDiscoveryCache",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionInstallRootDiscoveryCacheTest::RunTest(const FString& Parameters)
{
    FRedFactionScopedActiveModSetting ActiveMod(TEXT(""));
    struct FScopedMarkers
    {
        URedFactionInstallSettings* Settings = GetMutableDefault<URedFactionInstallSettings>();
        TArray<FString> Markers = Settings->KnownInstallMarkers;
        bool bRequired = Settings->bRequireKnownMarkerFile;
        ~FScopedMarkers()
        {
            Settings->KnownInstallMarkers = Markers;
            Settings->bRequireKnownMarkerFile = bRequired;
        }
    } MarkerScope;
    MarkerScope.Settings->KnownInstallMarkers = {TEXT("tables.vpp")};
    MarkerScope.Settings->bRequireKnownMarkerFile = true;
    FRedFactionScopedSyntheticVppRoot Fixture;
    Fixture.Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
        FPaths::ProjectIntermediateDir(), TEXT("Automation"),
        FString::Printf(TEXT("RFRootDiscovery_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    const FString DataRoot = FPaths::Combine(Fixture.Root, TEXT("Data"));
    const FString DataArchive = FPaths::Combine(DataRoot, TEXT("tables.vpp"));
    const FString TopArchive = FPaths::Combine(Fixture.Root, TEXT("tables.vpp"));
    TArray<FRedFactionSyntheticVppMember> Members;
    Members.Emplace(TEXT("root_selection.bin"), TArray<uint8>{0x11});
    FString Error;
    if (!WriteSyntheticVpp(TopArchive, 1, Members, Error))
    {
        AddError(Error);
        return false;
    }
    UGameInstance* GameInstance = NewObject<UGameInstance>();
    auto* Subsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);
    if (!TestTrue(TEXT("Admit the fixture's parent root"), Subsystem->SetRuntimeInstallRootOverride(Fixture.Root, Error)))
    {
        return false;
    }
    TArray<uint8> Bytes;
    TestTrue(TEXT("Read the initial parent source"), Subsystem->ReadVirtualFileBytesCached(TEXT("root_selection.bin"), true, Bytes, Error));
    const uint64 ParentGeneration = Subsystem->GetVirtualFileSourceGeneration();
    auto RequireWarmDiscovery = [&](const FString& ExpectedRoot)
    {
        const uint64 Before = RootDirectoryDiscoveryPasses;
        for (int32 Index = 0; Index < 100; ++Index)
        {
            if (Subsystem->GetResolvedInstallRoot() != ExpectedRoot)
            {
                AddError(TEXT("Warm root discovery changed the selected physical path."));
                break;
            }
        }
        TestEqual(TEXT("Unchanged root queries perform no directory enumeration"), RootDirectoryDiscoveryPasses, Before);
    };
    RequireWarmDiscovery(Fixture.Root);
    TestTrue(TEXT("Create an initially empty Data child"), IFileManager::Get().MakeDirectory(*DataRoot, true));
    // Force distinguishable directory timestamps on coarse filesystems too.
    auto Touch = [](const FString& Path)
    {
        IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
        PlatformFile.SetTimeStamp(*Path, PlatformFile.GetTimeStamp(*Path) + FTimespan::FromSeconds(2));
    };
    Touch(Fixture.Root);
    TestEqual(TEXT("An empty Data child does not replace the selected root"), Subsystem->GetResolvedInstallRoot(), Fixture.Root);
    RequireWarmDiscovery(Fixture.Root);
    const auto ParentBeforeChildWrite = RedFactionInstallSource::ReadPhysicalFileStamp(Fixture.Root);
    Members[0].Bytes[0] = 0x22;
    TestTrue(TEXT("Add a retail archive inside the existing Data child"), WriteSyntheticVpp(DataArchive, 1, Members, Error));
    Touch(DataRoot);
    TestTrue(TEXT("Child contents change without changing the parent metadata"),
        RedFactionInstallSource::StampsMatch(ParentBeforeChildWrite, RedFactionInstallSource::ReadPhysicalFileStamp(Fixture.Root)));
    TestEqual(TEXT("A changed child invalidates the cached negative discovery"), Subsystem->GetResolvedInstallRoot(), DataRoot);
    RequireWarmDiscovery(DataRoot);
    TestTrue(TEXT("Read the newly selected Data source"), Subsystem->ReadVirtualFileBytesCached(TEXT("root_selection.bin"), true, Bytes, Error));
    TestTrue(TEXT("Data selection returns its own bytes"), Bytes == TArray<uint8>({0x22}));
    TestFalse(TEXT("A root transition retires the prior epoch"), Subsystem->IsVirtualFileSourceGenerationCurrent(ParentGeneration));
    const uint64 BeforeMarkerChange = RootDirectoryDiscoveryPasses;
    MarkerScope.Settings->KnownInstallMarkers = {TEXT("missing.marker")};
    TestFalse(TEXT("Marker configuration changes remain live on a cache hit"), Subsystem->HasValidInstallRoot());
    MarkerScope.Settings->KnownInstallMarkers = {TEXT("tables.vpp")};
    TestTrue(TEXT("Restoring marker policy recovers without directory discovery"), Subsystem->HasValidInstallRoot());
    TestEqual(TEXT("Marker checks do not re-enumerate directories"), RootDirectoryDiscoveryPasses, BeforeMarkerChange);
    TestTrue(TEXT("Remove the child retail archive"), IFileManager::Get().Delete(*DataArchive));
    Touch(DataRoot);
    TestEqual(TEXT("Removing a retail child archive restores parent selection"), Subsystem->GetResolvedInstallRoot(), Fixture.Root);
    TestTrue(TEXT("The parent payload is recovered through the live index"),
        Subsystem->ReadVirtualFileBytesCached(TEXT("root_selection.bin"), true, Bytes, Error) && Bytes == TArray<uint8>({0x11}));
    RequireWarmDiscovery(Fixture.Root);
    const uint64 BeforeExplicitRefresh = RootDirectoryDiscoveryPasses;
    TestTrue(TEXT("Explicit same-root refresh is accepted"), Subsystem->SetRuntimeInstallRootOverride(Fixture.Root, Error));
    TestTrue(TEXT("Explicit refresh bypasses discovery metadata reuse"), RootDirectoryDiscoveryPasses > BeforeExplicitRefresh);
    Subsystem->Deinitialize();
    TestFalse(TEXT("Discovery caching cannot revive a shutdown subsystem"), Subsystem->HasValidInstallRoot());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionStreamingLookupBenchmark,
    "UnrealRed.Streaming.LookupBenchmark",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionStreamingLookupBenchmark::RunTest(const FString& Parameters)
{
    FString Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), Root))
    {
        AddError(TEXT("LookupBenchmark requires a selected retail install."));
        return false;
    }
    UGameInstance* GameInstance = NewObject<UGameInstance>();
    auto* Subsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);
    FString Error;
    if (!Subsystem->SetRuntimeInstallRootOverride(Root, Error))
    {
        AddError(Error);
        return false;
    }
    FRedFactionVirtualFileLocation Location;
    TArray<uint8> Bytes;
    if (!Subsystem->ReadVirtualFileBytesCached(TEXT("weapons.tbl"), true, Bytes, Error))
    {
        AddError(Error);
        return false;
    }
    const int32 ExpectedBytes = Bytes.Num();
    const uint64 Generation = Subsystem->GetVirtualFileSourceGeneration();
    for (int32 Sample = 0; Sample < 3; ++Sample)
    {
        auto Measure = [this, Sample](const TCHAR* Label, int32 Count, auto&& Operation)
        {
            const uint64 Before = RootDirectoryDiscoveryPasses;
            const double Start = FPlatformTime::Seconds();
            for (int32 Index = 0; Index < Count; ++Index)
            {
                if (!Operation())
                {
                    AddError(FString::Printf(TEXT("Benchmark operation failed: %s"), Label));
                    return;
                }
            }
            const double ElapsedMs = (FPlatformTime::Seconds() - Start) * 1000.0;
            AddInfo(FString::Printf(TEXT("RF_STREAM_PERF label=%s sample=%d iterations=%d directory_scans=%llu elapsed_ms=%.3f"),
                Label, Sample, Count, static_cast<unsigned long long>(RootDirectoryDiscoveryPasses - Before), ElapsedMs));
        };
        Measure(TEXT("root"), 1000, [&]() { return !Subsystem->GetResolvedInstallRoot().IsEmpty(); });
        Measure(TEXT("location"), 1000, [&]() { return Subsystem->ResolveVirtualFileLocation(TEXT("weapons.tbl"), Location, Error); });
        Measure(TEXT("cached_bytes"), 100, [&]() { return Subsystem->ReadVirtualFileBytesCached(TEXT("weapons.tbl"), true, Bytes, Error) && Bytes.Num() == ExpectedBytes; });
    }
    TestEqual(TEXT("Warm lookups preserve their source epoch"), Subsystem->GetVirtualFileSourceGeneration(), Generation);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionVirtualFileCacheMemoryBudgetTest,
    "UnrealRed.Memory.VirtualFileCacheBudget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionVirtualFileCacheMemoryBudgetTest::RunTest(const FString& Parameters)
{
    UGameInstance* GameInstance = NewObject<UGameInstance>();
    URedFactionInstallSubsystem* Subsystem =
        NewObject<URedFactionInstallSubsystem>(GameInstance);
    TestNotNull(TEXT("A transient install subsystem can host the cache policy"), Subsystem);
    if (!Subsystem)
    {
        return false;
    }

    Subsystem->SetVirtualFileCacheBudgetBytes(8);

    FRedFactionVirtualFileLocation FirstLocation;
    FirstLocation.LogicalFileName = TEXT("first.bin");
    FRedFactionVirtualFileLocation SecondLocation;
    SecondLocation.LogicalFileName = TEXT("second.bin");
    const TArray<uint8> FirstPayload = {1, 2, 3, 4, 5, 6};
    const TArray<uint8> SecondPayload = {7, 8, 9, 10, 11, 12};
    FirstLocation.Size = FirstPayload.Num();
    SecondLocation.Size = SecondPayload.Num();
    FString Error;

    TestTrue(
        TEXT("The first payload enters the bounded cache"),
        Subsystem->CacheVirtualFileBytesForTest(FirstLocation, FirstPayload, Error));
    TestTrue(
        TEXT("The second payload enters after evicting the LRU payload"),
        Subsystem->CacheVirtualFileBytesForTest(SecondLocation, SecondPayload, Error));

    FRedFactionAssetStreamCacheStats Stats;
    Subsystem->GetVirtualFileCacheStats(Stats);
    TestEqual(TEXT("The cache remains under its byte budget"), Stats.CachedBytes, int64{6});
    TestEqual(TEXT("Only one payload remains after LRU eviction"), Stats.CachedFileCount, 1);

    TArray<uint8> CachedBytes;
    TestFalse(
        TEXT("The least-recently-used payload was evicted"),
        Subsystem->ReadCachedVirtualFileBytes(FirstLocation.LogicalFileName, CachedBytes, Error));
    TestTrue(
        TEXT("The newest payload remains cached"),
        Subsystem->ReadCachedVirtualFileBytes(SecondLocation.LogicalFileName, CachedBytes, Error));
    TestTrue(TEXT("The retained cache payload is exact"), CachedBytes == SecondPayload);

    TArray<uint8> SpecialAliasBytes;
    Error.Reset();
    TestFalse(
        TEXT("A special-looking indexless request cannot alias a seeded basename cache entry"),
        Subsystem->ReadCachedVirtualFileBytes(
            TEXT("C:\\missing\\second.bin"), SpecialAliasBytes, Error));

    Subsystem->ClearVirtualFileCache();
    Subsystem->GetVirtualFileCacheStats(Stats);
    TestEqual(TEXT("Explicit cache release drops retained bytes"), Stats.CachedBytes, int64{0});
    TestEqual(TEXT("Explicit cache release drops retained entries"), Stats.CachedFileCount, 0);

    Subsystem->SetVirtualFileCacheBudgetBytes(0);
    TestTrue(
        TEXT("A zero cache budget still permits an uncached read workflow"),
        Subsystem->CacheVirtualFileBytesForTest(SecondLocation, SecondPayload, Error));
    Subsystem->GetVirtualFileCacheStats(Stats);
    TestEqual(TEXT("A zero budget retains no payload bytes"), Stats.CachedBytes, int64{0});
    TestEqual(TEXT("A zero budget retains no payload entries"), Stats.CachedFileCount, 0);
    return !HasAnyErrors();
}
#endif
