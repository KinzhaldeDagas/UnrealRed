#include "SRedFactionMainMenu.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "RedFactionBrowserPlayerController.h"
#include "RedFactionInstallSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"

// Draws the real menu and the quit popup with the art of the selected install
// into Saved/Automation/MenuArtwork, to be looked at.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMenuArtworkTest,
    "UnrealRed.MainMenu.Artwork",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMenuArtworkTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FApp::CanEverRender() || !FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddInfo(TEXT("Artwork requires rendering and -RFInstallDir=<selected Red Faction installation>."));
        return true;
    }
    struct FScopedMenuWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ~FScopedMenuWorld()
        {
            if (GameInstance) { GameInstance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;
    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(FName(*FString::Printf(
        TEXT("rf_menu_artwork_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("Menu artwork fixture has a world"), Fixture.World)) { return false; }
    ARedFactionBrowserPlayerController* Controller = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    URedFactionInstallSubsystem* Install = Fixture.GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(TEXT("Menu artwork fixture has a controller"), Controller) ||
        !TestNotNull(TEXT("Menu artwork fixture has an install source"), Install)) { return false; }
    FString Error;
    if (!Install->SetRuntimeInstallRootOverride(InstallRoot, Error)) { AddError(Error); return false; }
    TSharedRef<SRedFactionMainMenu> Menu = SNew(SRedFactionMainMenu).OwnerController(Controller);
    if (!Menu->InitializeFromSelectedInstall(Error)) { AddError(Error); return false; }
    TestEqual(TEXT("The title picture has its own size"), FVector2D(Menu->TitleBrush.ImageSize), FVector2D(512.0, 366.0));
    TestEqual(TEXT("The popup top has its own size"), FVector2D(Menu->PopupTopBrush.ImageSize), FVector2D(400.0, 119.0));
    TestEqual(TEXT("The popup buttons have their own size"), FVector2D(Menu->PopupButtonsBrush.ImageSize), FVector2D(400.0, 183.0));

    FWidgetRenderer Renderer(true);
    const auto Draw = [&](const TCHAR* Name, const FIntPoint Size)
    {
        UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, false);
        // The first frames settle the slide-in and the cached window size.
        for (int32 Frame = 0; Frame < 5; ++Frame)
        {
            Renderer.DrawWidget(Target, Menu, FVector2D(Size), 0.2f);
            FlushRenderingCommands();
        }
        TArray<FColor> Pixels;
        FReadSurfaceDataFlags Flags(RCM_UNorm);
        if (!TestTrue(TEXT("Read the drawn menu"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels, Flags))) { return; }
        for (FColor& Pixel : Pixels) { Pixel.A = 255; }
        TArray64<uint8> Png;
        FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
        const FString File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation/MenuArtwork"), FString(Name) + TEXT(".png"));
        TestTrue(TEXT("Save the drawn menu"), FFileHelper::SaveArrayToFile(Png, *File));
    };
    Menu->ShowMainMenu();
    Draw(TEXT("menu_16x9"), FIntPoint(1280, 720));
    Draw(TEXT("menu_4x3"), FIntPoint(960, 720));
    Menu->ActivateEntry(ERedFactionMainMenuEntry::Quit);
    TestTrue(TEXT("QUIT asks first"), Menu->bModalVisible);
    TestEqual(TEXT("No is the first answer"), Menu->SelectedModalChoice, 0);
    Draw(TEXT("quit_16x9"), FIntPoint(1280, 720));
    Menu->HandleModalChoiceHovered(1);
    Draw(TEXT("quit_yes_4x3"), FIntPoint(960, 720));
    Menu->CloseModal();
    Menu->ActivateEntry(ERedFactionMainMenuEntry::NewGame);
    Draw(TEXT("new_game_16x9"), FIntPoint(1280, 720));
    Menu->CloseModal();
    Menu->StopMainMenuMusic();
    return !HasAnyErrors();
}

#endif
