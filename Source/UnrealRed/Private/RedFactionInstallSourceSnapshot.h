#pragma once

#include "HAL/PlatformFileManager.h"
#include "RedFactionInstallSubsystem.h"

#if PLATFORM_MAC || PLATFORM_LINUX
#include <sys/stat.h>
#endif

namespace RedFactionInstallSource
{
    inline FRedFactionInstallSourceFileStamp ReadPhysicalFileStamp(const FString& AbsolutePath)
    {
        const FFileStatData Stat = FPlatformFileManager::Get().GetPlatformFile().GetStatData(*AbsolutePath);
        FRedFactionInstallSourceFileStamp Stamp;
        Stamp.Size = Stat.FileSize;
        Stamp.ModificationTime = Stat.ModificationTime;
        Stamp.CreationTime = Stat.CreationTime;
        Stamp.bValid = Stat.bIsValid;
        Stamp.bDirectory = Stat.bIsDirectory;
#if PLATFORM_MAC || PLATFORM_LINUX
        // UE 5.7's Apple/Unix stat conversion drops subsecond mtime/ctime and
        // reports directory size as -1. Preserve the physical install's native
        // timestamp precision so same-second additions and rewrites are seen.
        // FDateTime stores 100 ns ticks; other platforms retain their normal
        // IPlatformFile metadata path. No directory or archive-member scan.
        struct stat NativeStat;
        if (Stamp.bValid && ::stat(TCHAR_TO_UTF8(*AbsolutePath), &NativeStat) == 0)
        {
#if PLATFORM_MAC
            const int64 ModifiedNanoseconds = NativeStat.st_mtimespec.tv_nsec;
            const int64 ChangedNanoseconds = NativeStat.st_ctimespec.tv_nsec;
#else
            const int64 ModifiedNanoseconds = NativeStat.st_mtim.tv_nsec;
            const int64 ChangedNanoseconds = NativeStat.st_ctim.tv_nsec;
#endif
            Stamp.ModificationTime = FDateTime::FromUnixTimestamp(NativeStat.st_mtime) +
                FTimespan(ModifiedNanoseconds / 100);
            // Match the engine's ctime ownership field, with its lost fraction.
            Stamp.CreationTime = FDateTime::FromUnixTimestamp(NativeStat.st_ctime) +
                FTimespan(ChangedNanoseconds / 100);
        }
#endif
        return Stamp;
    }

    inline bool StampsMatch(
        const FRedFactionInstallSourceFileStamp& Left,
        const FRedFactionInstallSourceFileStamp& Right)
    {
        return Left.bValid == Right.bValid &&
            (!Left.bValid ||
                (Left.Size == Right.Size &&
                    Left.ModificationTime == Right.ModificationTime &&
                    Left.CreationTime == Right.CreationTime &&
                    Left.bDirectory == Right.bDirectory));
    }
}
