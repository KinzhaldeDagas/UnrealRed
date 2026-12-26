#include "RedFactionSavedInstall.h"

#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Misc/Paths.h"

namespace RedFactionSavedInstallPrivate
{
    const TCHAR* Section = TEXT("RedFactionInstall");
    const TCHAR* RootKey = TEXT("LastInstallRoot");
    const TCHAR* AutoLoadKey = TEXT("bAutoLoadAtStartup");
    FString TestFile;

    FString GetFile()
    {
        if (GIsAutomationTesting) return TestFile;
        return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("RedFactionInstall.ini"));
    }

    FString Get(const TCHAR* Key)
    {
        FString Value;
        const FString File = GetFile();
        if (!File.IsEmpty() && FPaths::FileExists(File))
        {
            FConfigFile Config;
            Config.Read(File);
            Config.GetString(Section, Key, Value);
        }
        return Value;
    }

    void Set(const TCHAR* Key, const FString& Value)
    {
        const FString File = GetFile();
        if (File.IsEmpty()) return;
        FConfigFile Config;
        if (FPaths::FileExists(File)) Config.Read(File);
        Config.SetString(Section, Key, *Value);
        if (!Config.Write(File))
        {
            UE_LOG(LogTemp, Warning, TEXT("The Red Faction folder choice could not be saved to %s."), *File);
        }
    }
}

FString RedFactionSavedInstall::GetRoot()
{
    return RedFactionSavedInstallPrivate::Get(RedFactionSavedInstallPrivate::RootKey);
}

void RedFactionSavedInstall::SetRoot(const FString& Root)
{
    if (GetRoot() != Root) RedFactionSavedInstallPrivate::Set(RedFactionSavedInstallPrivate::RootKey, Root);
}

bool RedFactionSavedInstall::IsAutoLoadEnabled()
{
    const FString Value = RedFactionSavedInstallPrivate::Get(RedFactionSavedInstallPrivate::AutoLoadKey);
    return Value.IsEmpty() || Value.ToBool();
}

void RedFactionSavedInstall::SetAutoLoadEnabled(const bool bEnabled)
{
    RedFactionSavedInstallPrivate::Set(RedFactionSavedInstallPrivate::AutoLoadKey, bEnabled ? TEXT("True") : TEXT("False"));
}

#if WITH_DEV_AUTOMATION_TESTS
void RedFactionSavedInstall::SetFileForTest(const FString& FilePath)
{
    RedFactionSavedInstallPrivate::TestFile = FilePath;
}
#endif
