#pragma once

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RedFactionInstallSettings.h"

// RF.i64 verification anchors:
//   0x0059E780 - fixed retail pack order
//   0x004F0650 - user_maps/single, then user_maps/multi
//   0x0057C880 - case-insensitive order within a dynamic group
//   0x0059EE90 - first case-insensitive archive basename wins
namespace RedFactionVppMount
{
    inline constexpr uint32 Signature = 0x51890ACEu;
    inline constexpr uint32 MinimumRevision = 1u;
    inline constexpr int64 Alignment = 0x800;
    inline constexpr int32 MaximumMountedArchives = 256;
    inline constexpr int32 MaximumEntries = 13500;
    inline constexpr int32 RetailArchiveCount = 17;

    // RF.i64: rf_vpackfile_add_entries @ 0x0059EA30 copies exactly 60 bytes,
    // then checksum/string-pool consumers scan for a NUL within that field.
    inline bool HasInFieldNullTerminator(const ANSICHAR* FieldBytes, const int32 FieldByteCount)
    {
        if (!FieldBytes || FieldByteCount <= 0)
        {
            return false;
        }

        for (int32 ByteIndex = 0; ByteIndex < FieldByteCount; ++ByteIndex)
        {
            if (FieldBytes[ByteIndex] == '\0')
            {
                return true;
            }
        }
        return false;
    }

    enum class EArchiveGroup : uint8
    {
        TopLevel,
        UserMapSingle,
        UserMapMulti,
        ActiveMod,
        Other,
    };

    inline bool TryNormalizeActiveModName(const FString& Candidate, FString& OutActiveModName)
    {
        OutActiveModName = Candidate;
        OutActiveModName.TrimStartAndEndInline();
        if (OutActiveModName.IsEmpty())
        {
            return true;
        }

        if (OutActiveModName.Equals(TEXT(".")) ||
            OutActiveModName.Equals(TEXT("..")) ||
            OutActiveModName.Contains(TEXT("/")) ||
            OutActiveModName.Contains(TEXT("\\")) ||
            OutActiveModName.Contains(TEXT(":")))
        {
            OutActiveModName.Reset();
            return false;
        }
        return true;
    }

    inline bool TryResolveConfiguredActiveModName(FString& OutActiveModName)
    {
        FString Candidate;
        if (!FParse::Value(FCommandLine::Get(), TEXT("RFActiveMod="), Candidate))
        {
            Candidate = GetDefault<URedFactionInstallSettings>()->ActiveModName;
        }

        // An invalid requested mod is not the explicit empty/no-mod selection.
        return TryNormalizeActiveModName(Candidate, OutActiveModName);
    }

    inline bool IsSupportedArchiveFileName(const FString& FileName)
    {
        const FString Extension = FPaths::GetExtension(FileName, true);
        // Retail RF enumerates exact *.vpp files. UnrealRed also admits the
        // already-supported .vpp_pc spelling, but no longer accepts suffixes
        // such as .vpp.bak through the former *.vpp* wildcard.
        return Extension.Equals(TEXT(".vpp"), ESearchCase::IgnoreCase) ||
            Extension.Equals(TEXT(".vpp_pc"), ESearchCase::IgnoreCase);
    }

    inline void AddDirectArchives(const FString& Directory, TSet<FString>& InOutArchivePaths)
    {
        if (!IFileManager::Get().DirectoryExists(*Directory))
        {
            return;
        }

        TArray<FString> FileNames;
        IFileManager::Get().FindFiles(FileNames, *(FPaths::Combine(Directory, TEXT("*"))), true, false);
        for (const FString& FileName : FileNames)
        {
            if (!IsSupportedArchiveFileName(FileName))
            {
                continue;
            }

            FString ArchivePath = FPaths::Combine(Directory, FileName);
            FPaths::NormalizeFilename(ArchivePath);
            InOutArchivePaths.Add(ArchivePath);
        }
    }

    inline bool IsRetailArchive(const FString& ArchivePath);

    inline bool FindDataChildWithArchives(const FString& ParentDirectory, FString& OutDataDirectory)
    {
        TArray<FString> ChildDirectories;
        IFileManager::Get().FindFiles(ChildDirectories, *(FPaths::Combine(ParentDirectory, TEXT("*"))), false, true);
        for (const FString& ChildDirectory : ChildDirectories)
        {
            if (!ChildDirectory.Equals(TEXT("Data"), ESearchCase::IgnoreCase))
            {
                continue;
            }

            FString Candidate = FPaths::Combine(ParentDirectory, ChildDirectory);
            FPaths::NormalizeDirectoryName(Candidate);
            TSet<FString> CandidateArchives;
            AddDirectArchives(Candidate, CandidateArchives);
            bool bContainsRetailArchive = false;
            for (const FString& ArchivePath : CandidateArchives)
            {
                if (IsRetailArchive(ArchivePath))
                {
                    bContainsRetailArchive = true;
                    break;
                }
            }
            if (bContainsRetailArchive)
            {
                OutDataDirectory = Candidate;
                return true;
            }
        }
        return false;
    }

    inline FString ResolveArchiveRoot(const FString& InstallRoot)
    {
        FString NormalizedRoot = InstallRoot;
        FPaths::NormalizeDirectoryName(NormalizedRoot);

        if (FPaths::GetCleanFilename(NormalizedRoot).Equals(TEXT("Data"), ESearchCase::IgnoreCase))
        {
            return NormalizedRoot;
        }

        FString DataDirectory;
        if (FindDataChildWithArchives(NormalizedRoot, DataDirectory))
        {
            return DataDirectory;
        }

        TSet<FString> TopLevelArchives;
        AddDirectArchives(NormalizedRoot, TopLevelArchives);
        if (!TopLevelArchives.IsEmpty())
        {
            return NormalizedRoot;
        }
        return NormalizedRoot;
    }

    inline FString GetUserMapsRoot(const FString& ArchiveRoot)
    {
        if (FPaths::GetCleanFilename(ArchiveRoot).Equals(TEXT("Data"), ESearchCase::IgnoreCase))
        {
            return FPaths::Combine(FPaths::GetPath(ArchiveRoot), TEXT("user_maps"));
        }
        return FPaths::Combine(ArchiveRoot, TEXT("user_maps"));
    }

    inline EArchiveGroup ClassifyArchiveAgainstRoot(
        const FString& ArchiveRoot,
        const FString& ActiveModName,
        const FString& ArchivePath)
    {
        const FString UserMapsRoot = GetUserMapsRoot(ArchiveRoot);
        const FString SingleRoot = FPaths::Combine(UserMapsRoot, TEXT("single"));
        const FString MultiRoot = FPaths::Combine(UserMapsRoot, TEXT("multi"));
        const FString ActiveModRoot = ActiveModName.IsEmpty()
            ? FString()
            : FPaths::Combine(FPaths::GetPath(UserMapsRoot), TEXT("mods"), ActiveModName);
        const FString ParentDirectory = FPaths::GetPath(ArchivePath);

        if (FPaths::IsSamePath(ParentDirectory, ArchiveRoot))
        {
            return EArchiveGroup::TopLevel;
        }
        if (FPaths::IsSamePath(ParentDirectory, SingleRoot))
        {
            return EArchiveGroup::UserMapSingle;
        }
        if (FPaths::IsSamePath(ParentDirectory, MultiRoot))
        {
            return EArchiveGroup::UserMapMulti;
        }
        if (!ActiveModRoot.IsEmpty() && FPaths::IsSamePath(ParentDirectory, ActiveModRoot))
        {
            return EArchiveGroup::ActiveMod;
        }
        return EArchiveGroup::Other;
    }

    inline EArchiveGroup ClassifyArchive(
        const FString& InstallRoot,
        const FString& ActiveModName,
        const FString& ArchivePath)
    {
        return ClassifyArchiveAgainstRoot(ResolveArchiveRoot(InstallRoot), ActiveModName, ArchivePath);
    }

    inline bool IsUserMapArchive(const FString& InstallRoot, const FString& ArchivePath)
    {
        const EArchiveGroup Group = ClassifyArchive(InstallRoot, FString(), ArchivePath);
        return Group == EArchiveGroup::UserMapSingle || Group == EArchiveGroup::UserMapMulti;
    }

    inline int32 GetRetailArchiveRank(const FString& ArchivePath)
    {
        static const TCHAR* const RetailOrder[] = {
            TEXT("audio"),
            TEXT("maps_en"),
            TEXT("levels1"),
            TEXT("levels2"),
            TEXT("levels3"),
            TEXT("levelsm"),
            TEXT("levelseb"),
            TEXT("levelsbg"),
            TEXT("maps1"),
            TEXT("maps2"),
            TEXT("maps3"),
            TEXT("maps4"),
            TEXT("meshes"),
            TEXT("motions"),
            TEXT("music"),
            TEXT("tables"),
            TEXT("ui"),
        };

        const FString BaseName = FPaths::GetBaseFilename(ArchivePath);
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(RetailOrder); ++Index)
        {
            if (BaseName.Equals(RetailOrder[Index], ESearchCase::IgnoreCase))
            {
                return Index;
            }
        }
        return RetailArchiveCount;
    }

    inline bool IsRetailArchive(const FString& ArchivePath)
    {
        return GetRetailArchiveRank(ArchivePath) < RetailArchiveCount;
    }

    inline int32 GetGroupRank(const EArchiveGroup Group)
    {
        switch (Group)
        {
            case EArchiveGroup::TopLevel: return 0;
            case EArchiveGroup::UserMapSingle: return 1;
            case EArchiveGroup::UserMapMulti: return 2;
            case EArchiveGroup::ActiveMod: return 3;
            default: return 4;
        }
    }

    inline void SortAndFilterArchiveMountPlan(
        const FString& InstallRoot,
        const FString& ActiveModName,
        TArray<FString>& InOutArchivePaths)
    {
        const FString ArchiveRoot = ResolveArchiveRoot(InstallRoot);
        InOutArchivePaths.Sort([&ArchiveRoot, &ActiveModName](const FString& Left, const FString& Right)
        {
            const EArchiveGroup LeftGroup = ClassifyArchiveAgainstRoot(ArchiveRoot, ActiveModName, Left);
            const EArchiveGroup RightGroup = ClassifyArchiveAgainstRoot(ArchiveRoot, ActiveModName, Right);
            const int32 LeftGroupRank = GetGroupRank(LeftGroup);
            const int32 RightGroupRank = GetGroupRank(RightGroup);
            if (LeftGroupRank != RightGroupRank)
            {
                return LeftGroupRank < RightGroupRank;
            }

            if (LeftGroup == EArchiveGroup::TopLevel)
            {
                const int32 LeftRetailRank = GetRetailArchiveRank(Left);
                const int32 RightRetailRank = GetRetailArchiveRank(Right);
                if (LeftRetailRank != RightRetailRank)
                {
                    return LeftRetailRank < RightRetailRank;
                }
            }

            const FString LeftFileName = FPaths::GetCleanFilename(Left);
            const FString RightFileName = FPaths::GetCleanFilename(Right);
            const int32 IgnoreCaseOrder = LeftFileName.Compare(RightFileName, ESearchCase::IgnoreCase);
            if (IgnoreCaseOrder != 0)
            {
                return IgnoreCaseOrder < 0;
            }
            return Left.Compare(Right, ESearchCase::CaseSensitive) < 0;
        });

        TArray<FString> FilteredArchivePaths;
        FilteredArchivePaths.Reserve(FMath::Min(InOutArchivePaths.Num(), MaximumMountedArchives));
        TSet<FString> MountedArchiveNames;
        for (const FString& ArchivePath : InOutArchivePaths)
        {
            // sub_59EE90 deduplicates the Source argument by __stricmp before
            // opening a path. The earlier single-map pack therefore survives a
            // same-named multi-map pack even though multi otherwise mounts later.
            const FString ArchiveNameKey = FPaths::GetCleanFilename(ArchivePath).ToLower();
            if (MountedArchiveNames.Contains(ArchiveNameKey))
            {
                continue;
            }
            if (FilteredArchivePaths.Num() >= MaximumMountedArchives)
            {
                break;
            }

            MountedArchiveNames.Add(ArchiveNameKey);
            FilteredArchivePaths.Add(ArchivePath);
        }
        InOutArchivePaths = MoveTemp(FilteredArchivePaths);
    }

    inline void DiscoverArchiveMountPlan(
        const FString& InstallRoot,
        const FString& ActiveModName,
        TArray<FString>& OutArchivePaths)
    {
        const FString ArchiveRoot = ResolveArchiveRoot(InstallRoot);
        const FString UserMapsRoot = GetUserMapsRoot(ArchiveRoot);

        TSet<FString> UniqueArchivePaths;
        TSet<FString> TopLevelArchivePaths;
        AddDirectArchives(ArchiveRoot, TopLevelArchivePaths);
        for (const FString& ArchivePath : TopLevelArchivePaths)
        {
            // sub_59E780 explicitly adds only these retail filenames. Custom
            // content belongs under the selected mods/<name> directory.
            if (IsRetailArchive(ArchivePath))
            {
                UniqueArchivePaths.Add(ArchivePath);
            }
        }
        AddDirectArchives(FPaths::Combine(UserMapsRoot, TEXT("single")), UniqueArchivePaths);
        AddDirectArchives(FPaths::Combine(UserMapsRoot, TEXT("multi")), UniqueArchivePaths);
        if (!ActiveModName.IsEmpty())
        {
            AddDirectArchives(
                FPaths::Combine(FPaths::GetPath(UserMapsRoot), TEXT("mods"), ActiveModName),
                UniqueArchivePaths);
        }

        OutArchivePaths.Reset();
        OutArchivePaths.Reserve(UniqueArchivePaths.Num());
        for (const FString& ArchivePath : UniqueArchivePaths)
        {
            OutArchivePaths.Add(ArchivePath);
        }
        SortAndFilterArchiveMountPlan(InstallRoot, ActiveModName, OutArchivePaths);
    }

    inline void DiscoverArchiveMountPlan(const FString& InstallRoot, TArray<FString>& OutArchivePaths)
    {
        FString ActiveModName;
        if (!TryResolveConfiguredActiveModName(ActiveModName))
        {
            OutArchivePaths.Reset();
            return;
        }
        DiscoverArchiveMountPlan(InstallRoot, ActiveModName, OutArchivePaths);
    }
}
