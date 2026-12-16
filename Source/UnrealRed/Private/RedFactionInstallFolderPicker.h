#pragma once

#include "CoreMinimal.h"

#if PLATFORM_MAC
namespace RedFactionInstallFolderPicker
{
    // Runtime AppKit picker: packaged games cannot depend on DesktopPlatform.
    bool Pick(const FString& InitialDirectory, FString& OutDirectory, FString& OutError);
}
#endif
