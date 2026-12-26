#include "RedFactionSavedInstall.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionRealLevelTestFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionSavedInstallTest,
    "UnrealRed.Install.SavedFolder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionSavedInstallTest::RunTest(const FString&)
{
    using namespace RedFactionSavedInstall;
    const FString File = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("SavedInstall"), TEXT(".ini"));
    SetFileForTest(FString());
    ON_SCOPE_EXIT { SetFileForTest(FString()); IFileManager::Get().Delete(*File); };
    TestTrue(TEXT("No file means no folder"), GetRoot().IsEmpty());
    TestTrue(TEXT("Automatic loading is the default"), IsAutoLoadEnabled());

    FRedFactionRealLevelFixture Real;
    FString Error;
    if (!TestTrue(TEXT("Retail level"), Real.Initialize(TEXT("train02.rfl"), Error))) { AddError(Error); return false; }
    auto* Current = Real.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    const FString Root = Current ? Current->GetResolvedInstallRoot() : FString();
    if (!TestFalse(TEXT("There is an installation"), Root.IsEmpty())) return false;

    SetFileForTest(File);
    TestFalse(TEXT("A wrong folder is refused"), Current->RememberInstallRoot(FPaths::ProjectIntermediateDir(), Error));
    TestTrue(TEXT("And not saved"), !Error.IsEmpty() && GetRoot().IsEmpty());
    TestTrue(TEXT("The chosen folder is saved"), Current->RememberInstallRoot(Root, Error));
    TestTrue(TEXT("In the file"), FPaths::FileExists(File) && FPaths::IsSamePath(GetRoot(), Root));

    // Every start has its own game instance.
    const auto Start = [&](const bool bUnattended, const TCHAR* CommandLine, const bool bExpected, const TCHAR* What)
    {
        auto* Instance = NewObject<UGameInstance>(GEngine);
        Instance->InitializeStandalone();
        auto* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
        TestTrue(TEXT("The next start knows the folder"), FPaths::IsSamePath(Install->GetSavedInstallRoot(), GetRoot()));
        TestEqual(What, Install->ConsumeStartupAutoLoad(bUnattended, CommandLine), bExpected);
        TestFalse(TEXT("Only once"), Install->ConsumeStartupAutoLoad(bUnattended, CommandLine));
        UWorld* World = Instance->GetWorld();
        Instance->Shutdown();
        if (World)
        {
            GEngine->DestroyWorldContext(World);
            World->DestroyWorld(false);
        }
    };
    Start(false, TEXT(""), true, TEXT("Loads by itself"));
    Start(true, TEXT(""), false, TEXT("Not in unattended runs"));
    Start(false, TEXT("-RFNoAutoLoad"), false, TEXT("Not when the command line says so"));
    SetAutoLoadEnabled(false);
    TestTrue(TEXT("The folder is kept"), !IsAutoLoadEnabled() && FPaths::IsSamePath(GetRoot(), Root));
    Start(false, TEXT(""), false, TEXT("Browse panel first when turned off"));
    SetAutoLoadEnabled(true);
    SetRoot(FPaths::ProjectIntermediateDir() / TEXT("NoSuchFolder"));
    TestTrue(TEXT("Turned on again"), IsAutoLoadEnabled());
    return !HasAnyErrors();
}

#endif
