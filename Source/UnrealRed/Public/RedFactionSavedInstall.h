#pragma once

#include "CoreMinimal.h"

// The Red Faction folder the user picked last and whether the next start uses it
// without showing the browse panel. Kept in Saved/RedFactionInstall.ini.
namespace RedFactionSavedInstall
{
    UNREALRED_API FString GetRoot();
    UNREALRED_API void SetRoot(const FString& Root);
    // On unless the user turned it off in the Dev menu.
    UNREALRED_API bool IsAutoLoadEnabled();
    UNREALRED_API void SetAutoLoadEnabled(bool bEnabled);

#if WITH_DEV_AUTOMATION_TESTS
    // Tests never see or change the user's own choice. An empty path means no file.
    UNREALRED_API void SetFileForTest(const FString& FilePath);
#endif
}
