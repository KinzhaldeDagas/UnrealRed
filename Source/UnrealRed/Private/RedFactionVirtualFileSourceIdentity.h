#pragma once

#include "CoreMinimal.h"
#include "Misc/Paths.h"

struct FRedFactionVirtualFileSourceIdentity
{
    FString InstallRoot;
    uint64 Generation = 0;
    UPTRINT SubsystemIdentity = 0;

    bool IsValid() const
    {
        return !InstallRoot.IsEmpty() && Generation != 0 && SubsystemIdentity != 0;
    }

    bool Matches(const FRedFactionVirtualFileSourceIdentity& Other) const
    {
        return IsValid() &&
            Other.IsValid() &&
            NormalizeInstallRoot(InstallRoot).Equals(
                NormalizeInstallRoot(Other.InstallRoot),
                ESearchCase::CaseSensitive) &&
            Generation == Other.Generation &&
            SubsystemIdentity == Other.SubsystemIdentity;
    }

private:
    static FString NormalizeInstallRoot(FString Root)
    {
        Root.TrimStartAndEndInline();
        if (Root.IsEmpty())
        {
            return Root;
        }

        Root = FPaths::ConvertRelativePathToFull(Root);
        FPaths::CollapseRelativeDirectories(Root);
        FPaths::NormalizeDirectoryName(Root);
        // RF logical filenames are case-insensitive; host install paths need
        // not be. A conservative miss is safer than aliasing distinct roots.
        return Root;
    }
};

inline bool IsRedFactionVirtualFileCacheCurrent(
    const bool bLoaded,
    const FRedFactionVirtualFileSourceIdentity& CachedSource,
    const FRedFactionVirtualFileSourceIdentity& CurrentSource)
{
    return bLoaded && CachedSource.Matches(CurrentSource);
}
