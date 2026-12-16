#include "RedFactionInstallSettings.h"

URedFactionInstallSettings::URedFactionInstallSettings()
{
    ActiveModName.Reset();
    bRequireKnownMarkerFile = true;
    VirtualFileCacheBudgetMiB = 64;
    MaxAsyncStreamBatchMiB = 128;
    MaxAsyncStreamBatchFiles = 128;
    PreviewTextureCacheBudgetMiB = 128;
    MaxPreviewMaterialCacheEntries = 512;
    KnownInstallMarkers =
    {
        TEXT("RF.exe"),
        TEXT("RedFaction.exe"),
        TEXT("tables.vpp"),
        TEXT("tables.vpp_pc"),
        TEXT("levels1.vpp"),
        TEXT("levels1.vpp_pc")
    };
}

FName URedFactionInstallSettings::GetCategoryName() const
{
    return TEXT("Game");
}
