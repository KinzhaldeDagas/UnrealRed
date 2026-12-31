#include "RedFactionInstallSubsystem.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionVfFont.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace
{
    FString BytesToAscii(const TArray<uint8>& Bytes)
    {
        TArray<ANSICHAR> NullTerminated;
        NullTerminated.SetNumUninitialized(Bytes.Num() + 1);
        if (!Bytes.IsEmpty())
        {
            FMemory::Memcpy(NullTerminated.GetData(), Bytes.GetData(), Bytes.Num());
        }
        NullTerminated.Last() = '\0';
        return ANSI_TO_TCHAR(NullTerminated.GetData());
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionInstallRootMarkerValidationTest,
    "UnrealRed.MainMenu.InstallRootMarkerValidation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionInstallRootMarkerValidationTest::RunTest(const FString& Parameters)
{
    UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
    URedFactionInstallSubsystem* InstallSubsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);

    FString Error;
    TestFalse(
        TEXT("An existing non-Red-Faction directory is rejected before indexing"),
        InstallSubsystem->SetRuntimeInstallRootOverride(FPaths::ProjectDir(), Error));
    TestTrue(
        TEXT("Rejected install roots explain the missing marker requirement"),
        Error.Contains(TEXT("marker"), ESearchCase::IgnoreCase));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMainMenuSelectedInstallTest,
    "UnrealRed.MainMenu.SelectedInstallContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMainMenuSelectedInstallTest::RunTest(const FString& Parameters)
{
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("SelectedInstallContract requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }

    UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
    URedFactionInstallSubsystem* InstallSubsystem = NewObject<URedFactionInstallSubsystem>(GameInstance);
    FString Error;
    if (!InstallSubsystem->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(FString::Printf(TEXT("Selected install was rejected: %s"), *Error));
        return false;
    }

    FRedFactionAssetStreamManifest Manifest;
    if (!InstallSubsystem->BuildAssetStreamManifest(Manifest, Error))
    {
        AddError(FString::Printf(TEXT("Selected-install manifest failed: %s"), *Error));
        return false;
    }
    TestTrue(TEXT("Selected-install manifest is populated"), Manifest.EntryCount > 0);

    struct FRequiredVirtualAsset
    {
        const TCHAR* LogicalName;
        const TCHAR* ExpectedArchive;
    };
    const FRequiredVirtualAsset RequiredAssets[] = {
        {TEXT("loadinglegal.tga"), TEXT("ui.vpp")},
        {TEXT("mars_background.tga"), TEXT("ui.vpp")},
        {TEXT("bar_left.vbm"), TEXT("ui.vpp")},
        {TEXT("bar_right.vbm"), TEXT("ui.vpp")},
        {TEXT("main_title.vbm"), TEXT("ui.vpp")},
        {TEXT("popup_top.vbm"), TEXT("ui.vpp")},
        {TEXT("popup_buttons.vbm"), TEXT("ui.vpp")},
        {TEXT("popup_button_select.tga"), TEXT("ui.vpp")},
        {TEXT("button.tga"), TEXT("ui.vpp")},
        {TEXT("button_more.tga"), TEXT("ui.vpp")},
        {TEXT("button_selected.tga"), TEXT("ui.vpp")},
        {TEXT("titlebar.vbm"), TEXT("ui.vpp")},
        {TEXT("loadgame_panel.tga"), TEXT("ui.vpp")},
        {TEXT("savegame_panel.tga"), TEXT("ui.vpp")},
        {TEXT("gamesettings_panel.vbm"), TEXT("ui.vpp")},
        {TEXT("performance_panel.vbm"), TEXT("ui.vpp")},
        {TEXT("audio_panel.vbm"), TEXT("ui.vpp")},
        {TEXT("controls_panel.vbm"), TEXT("ui.vpp")},
        {TEXT("player_config_panel.vbm"), TEXT("ui.vpp")},
        {TEXT("server_list_panel.vbm"), TEXT("ui.vpp")},
        {TEXT("server_options_panel.vbm"), TEXT("ui.vpp")},
        {TEXT("rfpc-large.vf"), TEXT("ui.vpp")},
        {TEXT("rfpc-medium.vf"), TEXT("ui.vpp")},
        {TEXT("rfpc-small.vf"), TEXT("ui.vpp")},
        {TEXT("game.tbl"), TEXT("tables.vpp")},
        {TEXT("sounds.tbl"), TEXT("tables.vpp")},
        {TEXT("menu_highlight.wav"), TEXT("audio.vpp")},
        {TEXT("menu_select.wav"), TEXT("audio.vpp")},
        {TEXT("panel_highlight.wav"), TEXT("audio.vpp")},
        {TEXT("panel_button_click.wav"), TEXT("audio.vpp")},
        {TEXT("sweep_in.wav"), TEXT("audio.vpp")},
        {TEXT("sweep_out.wav"), TEXT("audio.vpp")},
        {TEXT("music1.wav"), TEXT("music.vpp")},
    };

    for (const FRequiredVirtualAsset& RequiredAsset : RequiredAssets)
    {
        FRedFactionVirtualFileLocation Location;
        Error.Reset();
        const bool bResolved = InstallSubsystem->ResolveVirtualFileLocation(RequiredAsset.LogicalName, Location, Error);
        TestTrue(
            *FString::Printf(TEXT("Resolve selected-install asset %s: %s"), RequiredAsset.LogicalName, *Error),
            bResolved);
        if (bResolved)
        {
            TestEqual(
                *FString::Printf(TEXT("Archive provenance for %s"), RequiredAsset.LogicalName),
                FPaths::GetCleanFilename(Location.SourceArchivePath).ToLower(),
                FString(RequiredAsset.ExpectedArchive));
            TestTrue(
                *FString::Printf(TEXT("Non-empty selected-install asset %s"), RequiredAsset.LogicalName),
                Location.Size > 0);
        }
    }

    const TCHAR* DecodedWaveAssets[] = {
        TEXT("menu_highlight.wav"),
        TEXT("menu_select.wav"),
        TEXT("panel_highlight.wav"),
        TEXT("panel_button_click.wav"),
        TEXT("sweep_in.wav"),
        TEXT("sweep_out.wav"),
        TEXT("music1.wav"),
    };
    for (const TCHAR* WaveAsset : DecodedWaveAssets)
    {
        TArray<uint8> WaveBytes;
        Error.Reset();
        if (!InstallSubsystem->ReadVirtualFileBytes(WaveAsset, WaveBytes, Error))
        {
            AddError(FString::Printf(
                TEXT("Unable to stream selected-install audio %s: %s"),
                WaveAsset,
                *Error));
            continue;
        }

        TArray<uint8> Pcm16;
        int32 ChannelCount = 0;
        int32 SampleRate = 0;
        if (!FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(
                WaveBytes,
                Pcm16,
                ChannelCount,
                SampleRate,
                Error))
        {
            AddError(FString::Printf(
                TEXT("Unable to decode selected-install audio %s: %s"),
                WaveAsset,
                *Error));
            continue;
        }
        TestTrue(
            *FString::Printf(TEXT("Decoded PCM is populated for %s"), WaveAsset),
            !Pcm16.IsEmpty());
        TestTrue(
            *FString::Printf(TEXT("Decoded channel count is valid for %s"), WaveAsset),
            ChannelCount == 1 || ChannelCount == 2);
        TestTrue(
            *FString::Printf(TEXT("Decoded sample rate is valid for %s"), WaveAsset),
            SampleRate > 0);
        TestEqual(
            *FString::Printf(TEXT("Decoded PCM frames are aligned for %s"), WaveAsset),
            Pcm16.Num() % (ChannelCount * static_cast<int32>(sizeof(int16))),
            0);
    }

    struct FExpectedVfFont
    {
        const TCHAR* LogicalName;
        int32 GlyphCount;
        int32 DefaultAdvance;
        int32 Height;
        int32 BitmapSize;
    };
    const FExpectedVfFont ExpectedFonts[] = {
        {TEXT("rfpc-large.vf"), 221, 11, 23, 61594},
        {TEXT("rfpc-medium.vf"), 221, 6, 12, 17808},
        {TEXT("rfpc-small.vf"), 230, 3, 10, 10280},
    };
    for (const FExpectedVfFont& ExpectedFont : ExpectedFonts)
    {
        TArray<uint8> FontBytes;
        Error.Reset();
        if (!InstallSubsystem->ReadVirtualFileBytes(ExpectedFont.LogicalName, FontBytes, Error))
        {
            AddError(FString::Printf(TEXT("Unable to stream %s: %s"), ExpectedFont.LogicalName, *Error));
            continue;
        }

        FRedFactionVfDecodedData FontData;
        if (!FRedFactionVfFont::DecodeBytes(FontBytes, FontData, Error))
        {
            AddError(FString::Printf(TEXT("Unable to decode %s: %s"), ExpectedFont.LogicalName, *Error));
            continue;
        }
        TestEqual(*FString::Printf(TEXT("%s VF version"), ExpectedFont.LogicalName), FontData.Version, 1);
        TestEqual(*FString::Printf(TEXT("%s paletted pixel format"), ExpectedFont.LogicalName), FontData.PixelFormat, -16);
        TestEqual(*FString::Printf(TEXT("%s glyph count"), ExpectedFont.LogicalName), FontData.GlyphCount, ExpectedFont.GlyphCount);
        TestEqual(*FString::Printf(TEXT("%s first character"), ExpectedFont.LogicalName), FontData.FirstCharacter, 32);
        TestEqual(*FString::Printf(TEXT("%s default advance"), ExpectedFont.LogicalName), FontData.DefaultAdvance, ExpectedFont.DefaultAdvance);
        TestEqual(*FString::Printf(TEXT("%s line height"), ExpectedFont.LogicalName), FontData.Height, ExpectedFont.Height);
        TestEqual(*FString::Printf(TEXT("%s bitmap size"), ExpectedFont.LogicalName), FontData.BitmapSize, ExpectedFont.BitmapSize);
        TestEqual(*FString::Printf(TEXT("%s RF.exe atlas width"), ExpectedFont.LogicalName), FontData.AtlasWidth, 256);
        TestEqual(*FString::Printf(TEXT("%s RF.exe atlas height"), ExpectedFont.LogicalName), FontData.AtlasHeight, 256);
        TestEqual(
            *FString::Printf(TEXT("%s BGRA atlas byte count"), ExpectedFont.LogicalName),
            FontData.AtlasBgraPixels.Num(),
            256 * 256 * 4);

        TSharedPtr<FRedFactionVfFont> RuntimeFont;
        if (!FRedFactionVfFont::Create(ExpectedFont.LogicalName, FontBytes, RuntimeFont, Error))
        {
            AddError(FString::Printf(TEXT("Unable to create runtime font %s: %s"), ExpectedFont.LogicalName, *Error));
            continue;
        }
        TestTrue(*FString::Printf(TEXT("%s runtime font exists"), ExpectedFont.LogicalName), RuntimeFont.IsValid());
        TestTrue(
            *FString::Printf(TEXT("%s runtime glyph measurement"), ExpectedFont.LogicalName),
            RuntimeFont->Measure(TEXT("NEW")).X > 0.0f && RuntimeFont->Measure(TEXT("NEW")).Y == ExpectedFont.Height);
    }

    TArray<uint8> GameTableBytes;
    if (InstallSubsystem->ReadVirtualFileBytes(TEXT("game.tbl"), GameTableBytes, Error))
    {
        const FString GameTable = BytesToAscii(GameTableBytes);
        TestTrue(TEXT("game.tbl maps Main Menu music to music1.wav"), GameTable.Contains(TEXT("$Main Menu Music Filename:")) && GameTable.Contains(TEXT("\"music1.wav\"")));
        TestTrue(TEXT("game.tbl maps the campaign intro to intro.bik"), GameTable.Contains(TEXT("$Intro Movie Filename:")) && GameTable.Contains(TEXT("\"intro.bik\"")));
        TestTrue(TEXT("game.tbl maps the first campaign level to l1s1.rfl"), GameTable.Contains(TEXT("$First Level Filename:")) && GameTable.Contains(TEXT("\"l1s1.rfl\"")));
    }
    else
    {
        AddError(FString::Printf(TEXT("Unable to read game.tbl: %s"), *Error));
    }

    TArray<uint8> SoundsTableBytes;
    if (InstallSubsystem->ReadVirtualFileBytes(TEXT("sounds.tbl"), SoundsTableBytes, Error))
    {
        const FString SoundsTable = BytesToAscii(SoundsTableBytes);
        const TCHAR* RequiredSoundRows[] = {
            TEXT("\"menu_highlight.wav\""),
            TEXT("\"menu_select.wav\""),
            TEXT("\"panel_highlight.wav\""),
            TEXT("\"panel_button_click.wav\""),
            TEXT("\"sweep_in.wav\""),
            TEXT("\"sweep_out.wav\""),
        };
        for (const TCHAR* RequiredSoundRow : RequiredSoundRows)
        {
            TestTrue(
                *FString::Printf(TEXT("sounds.tbl contains decoded event row %s"), RequiredSoundRow),
                SoundsTable.Contains(RequiredSoundRow));
        }
    }
    else
    {
        AddError(FString::Printf(TEXT("Unable to read sounds.tbl: %s"), *Error));
    }

    const TCHAR* RequiredLooseMovies[] = {
        TEXT("data/movies/thqlogo.bik"),
        TEXT("data/movies/intro.bik"),
        TEXT("data/movies/sumtrailer.bik"),
    };
    for (const TCHAR* RelativeMoviePath : RequiredLooseMovies)
    {
        FString AbsoluteMoviePath;
        Error.Reset();
        const bool bResolved = InstallSubsystem->ResolveInstallFilePath(RelativeMoviePath, AbsoluteMoviePath, &Error);
        TestTrue(
            *FString::Printf(TEXT("Resolve selected-install movie %s: %s"), RelativeMoviePath, *Error),
            bResolved && IFileManager::Get().FileExists(*AbsoluteMoviePath));
    }

    return !HasAnyErrors();
}

#endif
