#include "SRedFactionMainMenu.h"

#include "RedFactionBrowserPlayerController.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionLocalMultiplayerSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Components/AudioComponent.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "String/LexFromString.h"
#include "Sound/SoundWaveProcedural.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RedFactionVppMountOrder.h"
#endif

namespace
{
    constexpr int32 MenuHighlightEvent = 40;
    constexpr int32 MenuSelectEvent = 41;
    constexpr int32 PanelHighlightEvent = 42;
    constexpr int32 PanelSelectEvent = 43;
    constexpr int32 SweepInEvent = 48;
    constexpr int32 SweepOutEvent = 49;
    constexpr uint16 EscapeInputEvent = 1;
    constexpr uint16 TabInputEvent = 15;
    constexpr uint16 ActivateInputEvent = 28;
    constexpr uint16 UpInputEvent = 200;
    constexpr uint16 DownInputEvent = 208;
    constexpr uint16 ShiftModifier = 0x1000;
    constexpr uint16 ShiftTabInputEvent = TabInputEvent | ShiftModifier;

    FText LocalBotSkillLabel(const ERedFactionMultiplayerBotSkill Skill)
    {
        switch (Skill)
        {
        case ERedFactionMultiplayerBotSkill::Easy: return FText::FromString(TEXT("Easy"));
        case ERedFactionMultiplayerBotSkill::Hard: return FText::FromString(TEXT("Hard"));
        default: return FText::FromString(TEXT("Normal"));
        }
    }

    URedFactionInstallSubsystem* GetMenuInstallSource(const TWeakObjectPtr<ARedFactionBrowserPlayerController>& Controller)
    {
        UGameInstance* GameInstance = Controller.IsValid() ? Controller->GetGameInstance() : nullptr;
        return GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    }

    bool IsMenuSourceCurrent(URedFactionInstallSubsystem* Source,
        const TWeakObjectPtr<URedFactionInstallSubsystem>& Owner, const uint64 Generation)
    {
        return Source && Owner.Get() == Source && Generation != 0 &&
            Source->SynchronizeVirtualFileSourceGeneration() == Generation;
    }

    TSharedRef<FThreadSafeBool, ESPMode::ThreadSafe> BindMenuMusicLoop(
        USoundWaveProcedural* Wave, TArray<uint8>&& Pcm16)
    {
        const TSharedRef<TArray<uint8>, ESPMode::ThreadSafe> LoopData =
            MakeShared<TArray<uint8>, ESPMode::ThreadSafe>(MoveTemp(Pcm16));
        const TSharedRef<FThreadSafeBool, ESPMode::ThreadSafe> Stopped =
            MakeShared<FThreadSafeBool, ESPMode::ThreadSafe>(false);
        // UE executes underflow on the audio render thread. Keep the delegate
        // immutable after publication; cancellation only changes a shared flag.
        Wave->OnSoundWaveProceduralUnderflow.BindLambda(
            [LoopData, Stopped](USoundWaveProcedural* ProceduralWave, int32)
            {
                if (!*Stopped && ProceduralWave && !LoopData->IsEmpty())
                {
                    ProceduralWave->QueueAudio(LoopData->GetData(), LoopData->Num());
                }
            });
        Wave->QueueAudio(LoopData->GetData(), LoopData->Num());
        return Stopped;
    }

    FString ParseQuotedValue(const FString& Source)
    {
        int32 FirstQuote = INDEX_NONE;
        if (!Source.FindChar(TEXT('"'), FirstQuote))
        {
            return FString();
        }
        const int32 SecondQuote = Source.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, FirstQuote + 1);
        return SecondQuote == INDEX_NONE ? FString() : Source.Mid(FirstQuote + 1, SecondQuote - FirstQuote - 1);
    }
}

void SRedFactionMainMenu::Construct(const FArguments& InArgs)
{
    OwnerController = InArgs._OwnerController;
    for (const ERedFactionMultiplayerBotSkill Skill : {
            ERedFactionMultiplayerBotSkill::Easy,
            ERedFactionMultiplayerBotSkill::Normal,
            ERedFactionMultiplayerBotSkill::Hard})
    {
        TSharedPtr<ERedFactionMultiplayerBotSkill> Item =
            MakeShared<ERedFactionMultiplayerBotSkill>(Skill);
        LocalMultiplayerBotSkillOptions.Add(Item);
        if (Skill == ERedFactionMultiplayerBotSkill::Normal)
        {
            LocalMultiplayerBotSkill = Item;
        }
    }
    for (const int32 Limit : FRedFactionMenuPanelModel::GetLocalMultiplayerPlayerLimits())
    {
        TSharedPtr<int32> Item = MakeShared<int32>(Limit);
        LocalMultiplayerPlayerLimitOptions.Add(Item);
        if (Limit == 8)
        {
            LocalMultiplayerPlayerLimit = Item;
        }
    }

    for (const int32 Limit : URedFactionLocalMultiplayerSubsystem::GetSupportedFragLimits())
    {
        const TSharedPtr<int32> Item = MakeShared<int32>(Limit);
        LocalMultiplayerFragLimitOptions.Add(Item);
        if (Limit == 30) { LocalMultiplayerFragLimit = Item; }
    }
    for (const int32 Limit : URedFactionLocalMultiplayerSubsystem::GetSupportedTimeLimitsMinutes())
    {
        const TSharedPtr<int32> Item = MakeShared<int32>(Limit);
        LocalMultiplayerTimeLimitOptions.Add(Item);
        if (Limit == 30) { LocalMultiplayerTimeLimit = Item; }
    }

    ChildSlot
    [
        SNew(SBorder)
        .BorderImage(FAppStyle::GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor::Black)
        .Padding(0.0f)
        [
            SNew(SOverlay)
            + SOverlay::Slot()
            [
                SNew(SScaleBox)
                .Stretch(EStretch::ScaleToFit)
                .Visibility_Lambda([this]() { return StartupScreen == ERedFactionStartupScreen::MoviePlayback ? EVisibility::Visible : EVisibility::Collapsed; })
                [
                    SNew(SBox)
                    .WidthOverride(FRedFactionMainMenuModel::LogicalWidth)
                    .HeightOverride(FRedFactionMainMenuModel::LogicalHeight)
                    [
                        SNew(SImage)
                        .Image(&MovieBrush)
                    ]
                ]
            ]
            + SOverlay::Slot()
            [
                SNew(SImage)
                .Image(&LegalLoadingBrush)
                .Visibility_Lambda([this]() { return StartupScreen == ERedFactionStartupScreen::LegalLoading ? EVisibility::Visible : EVisibility::Collapsed; })
            ]
            + SOverlay::Slot()
            .HAlign(HAlign_Left)
            .VAlign(VAlign_Top)
            [
                SNew(SBox)
                .WidthOverride(FRedFactionMainMenuModel::LogicalWidth)
                .HeightOverride(FRedFactionMainMenuModel::LogicalHeight)
                .RenderTransform(this, &SRedFactionMainMenu::GetLogicalScreenRenderTransform)
                .RenderTransformPivot(FVector2D::ZeroVector)
                .Visibility_Lambda([this]() { return StartupScreen == ERedFactionStartupScreen::MainMenu ? EVisibility::Visible : EVisibility::Collapsed; })
                [
                    BuildMainMenuLayer()
                ]
            ]
            + SOverlay::Slot()
            .HAlign(HAlign_Left)
            .VAlign(VAlign_Top)
            [
                SNew(SBox)
                .WidthOverride(FRedFactionMainMenuModel::LogicalWidth)
                .HeightOverride(FRedFactionMainMenuModel::LogicalHeight)
                .RenderTransform(this, &SRedFactionMainMenu::GetLogicalScreenRenderTransform)
                .RenderTransformPivot(FVector2D::ZeroVector)
                .Visibility_Lambda([this]() { return StartupScreen == ERedFactionStartupScreen::MenuPanel ? EVisibility::Visible : EVisibility::Collapsed; })
                [
                    BuildPanelLayer()
                ]
            ]
            + SOverlay::Slot()
            .HAlign(HAlign_Left)
            .VAlign(VAlign_Top)
            [
                SNew(SBox)
                .WidthOverride(FRedFactionMainMenuModel::LogicalWidth)
                .HeightOverride(FRedFactionMainMenuModel::LogicalHeight)
                .RenderTransform(this, &SRedFactionMainMenu::GetLogicalScreenRenderTransform)
                .RenderTransformPivot(FVector2D::ZeroVector)
                .HAlign(HAlign_Center)
                .VAlign(VAlign_Center)
                [
                    BuildModalLayer()
                ]
            ]
        ]
    ];
}

SRedFactionMainMenu::~SRedFactionMainMenu()
{
    ReleaseLoadedRuntimeResources();
}

void SRedFactionMainMenu::ReleaseLoadedRuntimeResources()
{
    StopMainMenuMusic();
    // Active sounds retain their own waves through UE's audio lifetime. Drop
    // the widget's retention without mutating audio-render-thread delegates.
    ActiveSoundWaves.Empty();
    SoundsByEvent.Empty();
    SoundContractSource.Reset();
    SoundContractSourceGeneration = 0;
    GameContractSource.Reset();
    GameContractSourceGeneration = 0;
    FirstLevelFilename.Reset();
    MainMenuMusicFilename.Reset();
    IntroMovieFilename.Reset();

    // Slate brushes keep resource-object references independently of the
    // strong texture array. Clear both sides of that relationship so a menu
    // reinitialization cannot leave stale texture pointers resident until the
    // widget itself is destroyed.
    LegalLoadingBrush = FSlateBrush();
    MovieBrush = FSlateBrush();
    BackgroundBrush = FSlateBrush();
    BarLeftBrush = FSlateBrush();
    BarRightBrush = FSlateBrush();
    TitleBrush = FSlateBrush();
    ButtonBrush = FSlateBrush();
    ButtonMoreBrush = FSlateBrush();
    SelectedButtonBrush = FSlateBrush();
    TitleBarBrush = FSlateBrush();
    PanelBackgroundBrush = FSlateBrush();
    LoadedTextures.Empty();
    PanelBrushes.Empty();
    LargeFont.Reset();
    MediumFont.Reset();
    SmallFont.Reset();
}

bool SRedFactionMainMenu::InitializeFromSelectedInstall(FString& OutError)
{
    return InitializeStartupScreenFromSelectedInstall(OutError) && InitializeMenuFromSelectedInstall(OutError);
}

bool SRedFactionMainMenu::InitializeStartupScreenFromSelectedInstall(FString& OutError)
{
    ReleaseLoadedRuntimeResources();
    InputQueue.Reset();
    BackgroundSourceX = 0.0f;
    bStartupScreenInitialized = false;

    if (!LoadTextureBrush(TEXT("loadinglegal.tga"), LegalLoadingBrush, OutError))
    {
        return false;
    }

    bStartupScreenInitialized = true;
    OutError.Reset();
    return true;
}

bool SRedFactionMainMenu::InitializeMenuFromSelectedInstall(FString& OutError)
{
    if (!bStartupScreenInitialized && !InitializeStartupScreenFromSelectedInstall(OutError))
    {
        return false;
    }

    if (!LoadTextureBrush(TEXT("mars_background.tga"), BackgroundBrush, OutError) ||
        !LoadTextureBrush(TEXT("bar_left.tga"), BarLeftBrush, OutError) ||
        !LoadTextureBrush(TEXT("bar_right.tga"), BarRightBrush, OutError) ||
        !LoadTextureBrush(TEXT("main_title.tga"), TitleBrush, OutError) ||
        !LoadTextureBrush(TEXT("button.tga"), ButtonBrush, OutError) ||
        !LoadTextureBrush(TEXT("button_selected.tga"), SelectedButtonBrush, OutError))
    {
        return false;
    }

    MenuImageWidth = FMath::Max(ButtonBrush.ImageSize.X, 1.0f);
    UpdateBackgroundUvRegion();
    if (!LoadFontContract(OutError) || !LoadSoundContract(OutError) || !LoadGameContract(OutError) || !LoadPanelContract(OutError))
    {
        return false;
    }

    RefreshSessionState();
    OutError.Reset();
    return true;
}

bool SRedFactionMainMenu::LoadFontContract(FString& OutError)
{
    UGameInstance* GameInstance = OwnerController.IsValid() ? OwnerController->GetGameInstance() : nullptr;
    URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!InstallSubsystem)
    {
        OutError = TEXT("RedFactionInstallSubsystem is unavailable for the decoded VF font contract.");
        return false;
    }

    struct FRequiredFont
    {
        const TCHAR* LogicalName;
        TSharedPtr<FRedFactionVfFont>* RuntimeFont;
    };
    const FRequiredFont RequiredFonts[] = {
        {TEXT("rfpc-large.vf"), &LargeFont},
        {TEXT("rfpc-medium.vf"), &MediumFont},
        {TEXT("rfpc-small.vf"), &SmallFont},
    };
    for (const FRequiredFont& RequiredFont : RequiredFonts)
    {
        TArray<uint8> Bytes;
        if (!InstallSubsystem->ReadVirtualFileBytesCached(RequiredFont.LogicalName, true, Bytes, OutError) || Bytes.IsEmpty())
        {
            OutError = FString::Printf(
                TEXT("Required Main Menu font %s could not be streamed: %s"),
                RequiredFont.LogicalName,
                *OutError);
            return false;
        }
        if (!FRedFactionVfFont::Create(RequiredFont.LogicalName, Bytes, *RequiredFont.RuntimeFont, OutError))
        {
            OutError = FString::Printf(
                TEXT("Required Main Menu font %s failed RF.exe-compatible VF decoding: %s"),
                RequiredFont.LogicalName,
                *OutError);
            return false;
        }
    }
    Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
    OutError.Reset();
    return true;
}

bool SRedFactionMainMenu::LoadTextureBrush(const FString& LogicalName, FSlateBrush& OutBrush, FString& OutError)
{
    UTexture2D* Texture = nullptr;
    bool bHasAlpha = false;
    FString ResolvedName;
    if (!URedFactionImportLibrary::LoadVirtualTexturePreview(
            OwnerController.Get(), LogicalName, Texture, bHasAlpha, ResolvedName, OutError) || !Texture)
    {
        OutError = FString::Printf(TEXT("Required Main Menu texture %s could not be streamed: %s"), *LogicalName, *OutError);
        return false;
    }

    LoadedTextures.Add(TStrongObjectPtr<UTexture2D>(Texture));
    OutBrush.SetResourceObject(Texture);
    OutBrush.ImageSize = FVector2D(Texture->GetSizeX(), Texture->GetSizeY());
    OutBrush.DrawAs = ESlateBrushDrawType::Image;
    OutBrush.Tiling = ESlateBrushTileType::NoTile;
    OutBrush.ImageType = bHasAlpha ? ESlateBrushImageType::FullColor : ESlateBrushImageType::Linear;
    return true;
}

bool SRedFactionMainMenu::LoadSoundContract(FString& OutError)
{
    UGameInstance* GameInstance = OwnerController.IsValid() ? OwnerController->GetGameInstance() : nullptr;
    URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    SoundsByEvent.Reset();
    SoundContractSource.Reset();
    SoundContractSourceGeneration = 0;
    if (!InstallSubsystem)
    {
        OutError = TEXT("RedFactionInstallSubsystem is unavailable for sounds.tbl.");
        return false;
    }
    const uint64 SourceGeneration = InstallSubsystem->SynchronizeVirtualFileSourceGeneration(true);
    TMap<int32, FRedFactionMenuSoundDefinition> CandidateSounds;

    TArray<uint8> Bytes;
    if (!InstallSubsystem->ReadVirtualFileBytesCached(TEXT("sounds.tbl"), true, Bytes, OutError))
    {
        return false;
    }

    TArray<ANSICHAR> TextBytes;
    TextBytes.SetNumUninitialized(Bytes.Num() + 1);
    FMemory::Memcpy(TextBytes.GetData(), Bytes.GetData(), Bytes.Num());
    TextBytes.Last() = '\0';
    FString Text = ANSI_TO_TCHAR(TextBytes.GetData());
    TArray<FString> Lines;
    Text.ParseIntoArrayLines(Lines, false);

    bool bInsideSounds = false;
    int32 SoundIndex = 0;
    const TSet<int32> RequiredEvents = {MenuHighlightEvent, MenuSelectEvent, PanelHighlightEvent, PanelSelectEvent, SweepInEvent, SweepOutEvent};
    for (FString Line : Lines)
    {
        const int32 Comment = Line.Find(TEXT("//"));
        if (Comment != INDEX_NONE)
        {
            Line.LeftInline(Comment, EAllowShrinking::No);
        }
        Line.TrimStartAndEndInline();
        if (Line.Equals(TEXT("#Sounds Start"), ESearchCase::IgnoreCase))
        {
            bInsideSounds = true;
            continue;
        }
        if (Line.Equals(TEXT("#Sounds End"), ESearchCase::IgnoreCase))
        {
            break;
        }
        if (!bInsideSounds || !Line.StartsWith(TEXT("\"")))
        {
            continue;
        }

        if (RequiredEvents.Contains(SoundIndex))
        {
            const int32 ClosingQuote = Line.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
            TArray<FString> Values;
            Line.Mid(ClosingQuote + 1).ParseIntoArrayWS(Values);
            if (ClosingQuote <= 1 || Values.Num() < 3)
            {
                OutError = FString::Printf(TEXT("sounds.tbl row %d does not match RF.exe's filename/float/float/float contract."), SoundIndex);
                return false;
            }

            FRedFactionMenuSoundDefinition& Sound = CandidateSounds.Add(SoundIndex);
            Sound.FileName = Line.Mid(1, ClosingQuote - 1);
            if (!LexTryParseString(Sound.MinimumDistance, *Values[0]) ||
                !LexTryParseString(Sound.Volume, *Values[1]) ||
                !LexTryParseString(Sound.Rolloff, *Values[2]))
            {
                OutError = FString::Printf(TEXT("sounds.tbl row %d contains invalid numeric fields."), SoundIndex);
                return false;
            }
        }
        ++SoundIndex;
    }

    if (CandidateSounds.Num() != RequiredEvents.Num())
    {
        OutError = TEXT("sounds.tbl did not provide all decoded Main Menu events 40-43 and 48-49.");
        return false;
    }
    if (!InstallSubsystem->IsVirtualFileSourceGenerationCurrent(SourceGeneration))
    {
        OutError = TEXT("The selected-install source changed while loading menu sound definitions.");
        return false;
    }
    SoundsByEvent = MoveTemp(CandidateSounds);
    SoundContractSource = InstallSubsystem;
    SoundContractSourceGeneration = SourceGeneration;
    OutError.Reset();
    return true;
}

bool SRedFactionMainMenu::LoadGameContract(FString& OutError)
{
    URedFactionInstallSubsystem* Source = GetMenuInstallSource(OwnerController);
    const uint64 SourceGeneration = Source ? Source->SynchronizeVirtualFileSourceGeneration(true) : 0;
    GameContractSource.Reset();
    GameContractSourceGeneration = 0;
    FirstLevelFilename.Reset();
    MainMenuMusicFilename.Reset();
    IntroMovieFilename.Reset();
    if (SourceGeneration == 0)
    {
        OutError = TEXT("Selected-install game.tbl ownership is unavailable.");
        return false;
    }
    FRedFactionTableDocument Document;
    if (!URedFactionImportLibrary::LoadVirtualTable(OwnerController.Get(), TEXT("game.tbl"), Document, OutError))
    {
        return false;
    }

    FString CandidateFirstLevel;
    FString CandidateMusic;
    FString CandidateIntro;
    for (const FRedFactionTableSection& Section : Document.Sections)
    {
        for (const FRedFactionTableEntry& Entry : Section.Entries)
        {
            if (Entry.Name.Equals(TEXT("$First Level Filename"), ESearchCase::IgnoreCase))
            {
                CandidateFirstLevel = ParseQuotedValue(Entry.Value);
            }
            else if (Entry.Name.Equals(TEXT("$Main Menu Music Filename"), ESearchCase::IgnoreCase))
            {
                CandidateMusic = ParseQuotedValue(Entry.Value);
            }
            else if (Entry.Name.Equals(TEXT("$Intro Movie Filename"), ESearchCase::IgnoreCase))
            {
                CandidateIntro = ParseQuotedValue(Entry.Value);
            }
        }
    }
    if (CandidateFirstLevel.IsEmpty() || CandidateMusic.IsEmpty())
    {
        OutError = TEXT("game.tbl is missing the decoded first-level or Main Menu music filename.");
        return false;
    }
    FRedFactionMenuSoundDefinition Music;
    Music.FileName = CandidateMusic;
    if (!EnsureSoundData(Music, OutError))
    {
        OutError = FString::Printf(TEXT("Configured Main Menu music %s could not be streamed: %s"), *CandidateMusic, *OutError);
        return false;
    }
    if (!Source->IsVirtualFileSourceGenerationCurrent(SourceGeneration))
    {
        CandidateFirstLevel.Reset();
        CandidateMusic.Reset();
        CandidateIntro.Reset();
        OutError = TEXT("The selected-install source changed while loading the menu game contract.");
        return false;
    }
    FirstLevelFilename = MoveTemp(CandidateFirstLevel);
    MainMenuMusicFilename = MoveTemp(CandidateMusic);
    IntroMovieFilename = MoveTemp(CandidateIntro);
    GameContractSource = Source;
    GameContractSourceGeneration = SourceGeneration;
    OutError.Reset();
    return true;
}

bool SRedFactionMainMenu::LoadPanelContract(FString& OutError)
{
    if (!LoadTextureBrush(TEXT("titlebar.tga"), TitleBarBrush, OutError) ||
        !LoadTextureBrush(TEXT("button_more.tga"), ButtonMoreBrush, OutError))
    {
        return false;
    }

    static const TCHAR* RequiredPanelTextures[] = {
        TEXT("loadgame_panel.tga"),
        TEXT("savegame_panel.tga"),
        TEXT("gamesettings_panel.tga"),
        TEXT("performance_panel.tga"),
        TEXT("audio_panel.tga"),
        TEXT("controls_panel.tga"),
        TEXT("player_config_panel.tga"),
        TEXT("server_list_panel.tga"),
        TEXT("server_options_panel.tga"),
    };
    for (const TCHAR* TextureName : RequiredPanelTextures)
    {
        FSlateBrush Brush;
        if (!LoadTextureBrush(TextureName, Brush, OutError))
        {
            return false;
        }
        PanelBrushes.Add(TextureName, MoveTemp(Brush));
    }
    OutError.Reset();
    return true;
}

bool SRedFactionMainMenu::EnsureSoundData(FRedFactionMenuSoundDefinition& Sound, FString& OutError)
{
    URedFactionInstallSubsystem* InstallSubsystem = GetMenuInstallSource(OwnerController);
    const uint64 SourceGeneration = InstallSubsystem ? InstallSubsystem->SynchronizeVirtualFileSourceGeneration(true) : 0;
    if (!Sound.Pcm16.IsEmpty() && SourceGeneration != 0 &&
        Sound.PcmSource.Get() == InstallSubsystem && Sound.PcmSourceGeneration == SourceGeneration)
    {
        OutError.Reset();
        return true;
    }
    Sound.Pcm16.Reset();
    Sound.ChannelCount = 0;
    Sound.SampleRate = 0;
    Sound.PcmSource.Reset();
    Sound.PcmSourceGeneration = 0;
    if (SourceGeneration == 0)
    {
        OutError = TEXT("RedFactionInstallSubsystem is unavailable for streamed menu audio.");
        return false;
    }
    TArray<uint8> Bytes;
    if (!InstallSubsystem->ReadVirtualFileBytesCached(Sound.FileName, true, Bytes, OutError))
    {
        return false;
    }
    TArray<uint8> CandidatePcm;
    int32 CandidateChannels = 0;
    int32 CandidateSampleRate = 0;
    if (!FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(Bytes, CandidatePcm,
        CandidateChannels, CandidateSampleRate, OutError))
    {
        return false;
    }
    if (!InstallSubsystem->IsVirtualFileSourceGenerationCurrent(SourceGeneration))
    {
        OutError = TEXT("The selected-install source changed while decoding menu audio.");
        return false;
    }
    Sound.Pcm16 = MoveTemp(CandidatePcm);
    Sound.ChannelCount = CandidateChannels;
    Sound.SampleRate = CandidateSampleRate;
    Sound.PcmSource = InstallSubsystem;
    Sound.PcmSourceGeneration = SourceGeneration;
    return true;
}

void SRedFactionMainMenu::PlaySoundEvent(const int32 EventId)
{
    FString Error;
    if (!IsMenuSourceCurrent(GetMenuInstallSource(OwnerController), SoundContractSource, SoundContractSourceGeneration) &&
        !LoadSoundContract(Error))
    {
        return;
    }
    FRedFactionMenuSoundDefinition* Sound = SoundsByEvent.Find(EventId);
    if (!Sound || !EnsureSoundData(*Sound, Error) || !OwnerController.IsValid())
    {
        return;
    }
    if (Sound->PcmSource != SoundContractSource || Sound->PcmSourceGeneration != SoundContractSourceGeneration)
    {
        return;
    }

    USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(OwnerController.Get());
    Wave->NumChannels = Sound->ChannelCount;
    Wave->SetSampleRate(static_cast<uint32>(Sound->SampleRate));
    Wave->SampleByteSize = sizeof(int16);
    Wave->SoundGroup = SOUNDGROUP_UI;
    Wave->QueueAudio(Sound->Pcm16.GetData(), Sound->Pcm16.Num());
    URedFactionInstallSubsystem* Source = Sound->PcmSource.Get();
    if (!Source || !Source->IsVirtualFileSourceGenerationCurrent(Sound->PcmSourceGeneration))
    {
        return;
    }
    ActiveSoundWaves.Add(TStrongObjectPtr<USoundWaveProcedural>(Wave));
    if (ActiveSoundWaves.Num() > 30)
    {
        const int32 RetiredWaveCount = ActiveSoundWaves.Num() - 30;
        ActiveSoundWaves.RemoveAt(0, RetiredWaveCount, EAllowShrinking::No);
    }
    UGameplayStatics::PlaySound2D(OwnerController.Get(), Wave, FMath::Clamp(Sound->Volume, 0.0f, 1.0f));
}

void SRedFactionMainMenu::PlayMainMenuMusic()
{
    FString Error;
    if (!IsMenuSourceCurrent(GetMenuInstallSource(OwnerController), GameContractSource, GameContractSourceGeneration))
    {
        StopMainMenuMusic();
        if (!LoadGameContract(Error))
        {
            return;
        }
    }
    if (bMainMenuMusicStarted || MainMenuMusicFilename.IsEmpty())
    {
        return;
    }
    FRedFactionMenuSoundDefinition Music;
    Music.FileName = MainMenuMusicFilename;
    Music.Volume = 1.0f;
    if (!EnsureSoundData(Music, Error) || !OwnerController.IsValid())
    {
        return;
    }
    if (Music.PcmSource != GameContractSource || Music.PcmSourceGeneration != GameContractSourceGeneration)
    {
        return;
    }
    USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(OwnerController.Get());
    Wave->NumChannels = Music.ChannelCount;
    Wave->SetSampleRate(static_cast<uint32>(Music.SampleRate));
    Wave->SampleByteSize = sizeof(int16);
    Wave->SoundGroup = SOUNDGROUP_Music;
    Wave->bLooping = true;
    Wave->Duration = INDEFINITELY_LOOPING_DURATION;

    MainMenuMusicStopSignal = BindMenuMusicLoop(Wave, MoveTemp(Music.Pcm16));
    URedFactionInstallSubsystem* Source = Music.PcmSource.Get();
    if (!Source || !Source->IsVirtualFileSourceGenerationCurrent(Music.PcmSourceGeneration))
    {
        *MainMenuMusicStopSignal = true;
        MainMenuMusicStopSignal.Reset();
        return;
    }
    MainMenuMusicWave.Reset(Wave);
    MainMenuMusicComponent = UGameplayStatics::SpawnSound2D(OwnerController.Get(), Wave, 1.0f, 1.0f, 0.0f, nullptr, false, false);
    bMainMenuMusicStarted = MainMenuMusicComponent.IsValid();
    if (!bMainMenuMusicStarted)
    {
        *MainMenuMusicStopSignal = true;
        MainMenuMusicStopSignal.Reset();
        MainMenuMusicWave.Reset();
    }
}

void SRedFactionMainMenu::StopMainMenuMusic()
{
    if (MainMenuMusicStopSignal.IsValid())
    {
        *MainMenuMusicStopSignal = true;
        MainMenuMusicStopSignal.Reset();
    }
    if (UAudioComponent* Component = MainMenuMusicComponent.Get())
    {
        Component->Stop();
        Component->DestroyComponent();
    }
    MainMenuMusicComponent.Reset();
    if (MainMenuMusicWave.IsValid())
    {
        MainMenuMusicWave.Reset();
    }
    bMainMenuMusicStarted = false;
}

void SRedFactionMainMenu::UpdateBackgroundUvRegion()
{
    const float ImageWidth = BackgroundBrush.ImageSize.X;
    if (ImageWidth <= 0.0f)
    {
        return;
    }
    const float VisibleWidth = FMath::Min(FRedFactionMainMenuModel::LogicalWidth, ImageWidth);
    const float U0 = BackgroundSourceX / ImageWidth;
    const float U1 = (BackgroundSourceX + VisibleWidth) / ImageWidth;
    BackgroundBrush.SetUVRegion(FBox2f(FVector2f(U0, 0.0f), FVector2f(U1, 1.0f)));
}

TSharedRef<SWidget> SRedFactionMainMenu::BuildMainMenuLayer()
{
    TSharedRef<SConstraintCanvas> Canvas = SAssignNew(MenuCanvas, SConstraintCanvas);
    Canvas->AddSlot().Anchors(FAnchors(0, 0, 1, 1)).Offset(FMargin(0))
    [
        SNew(SImage).Image(&BackgroundBrush)
    ];
    Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset(FMargin(0, 0, 64, 480))
    [
        SNew(SImage).Image(&BarLeftBrush)
    ];
    Canvas->AddSlot().Anchors(FAnchors(1, 0)).Alignment(FVector2D(1, 0)).Offset(FMargin(0, 0, 64, 480))
    [
        SNew(SImage).Image(&BarRightBrush)
    ];
    Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset(FMargin(0, 58, 640, 120))
    [
        SNew(SImage).Image(&TitleBrush)
    ];
    for (int32 Index = 0; Index < static_cast<int32>(ERedFactionMainMenuEntry::Count); ++Index)
    {
        Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset(TAttribute<FMargin>::CreateSP(this, &SRedFactionMainMenu::GetEntryPadding, Index))
        [
            BuildMenuButton(Index)
        ];
    }
    return Canvas;
}

TSharedRef<SWidget> SRedFactionMainMenu::BuildMenuButton(const int32 EntryIndex)
{
    return SNew(SBox)
        .WidthOverride_Lambda([this]() { return ButtonBrush.ImageSize.X; })
        .HeightOverride_Lambda([this]() { return ButtonBrush.ImageSize.Y; })
        .Visibility(this, &SRedFactionMainMenu::GetEntryVisibility, EntryIndex)
        [
            SNew(SButton)
            .ButtonStyle(FAppStyle::Get(), "NoBorder")
            .ContentPadding(0.0f)
            .OnClicked(this, &SRedFactionMainMenu::HandleMenuButtonClicked, EntryIndex)
            .OnHovered(this, &SRedFactionMainMenu::HandleMenuButtonHovered, EntryIndex)
            [
                SNew(SOverlay)
                + SOverlay::Slot()[SNew(SImage).Image(&ButtonBrush)]
                + SOverlay::Slot()[SNew(SImage).Image(&SelectedButtonBrush).Visibility(this, &SRedFactionMainMenu::GetSelectedOverlayVisibility, EntryIndex)]
                + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                [
                    SNew(SRedFactionVfText)
                    .Font_Lambda([this]() { return MediumFont; })
                    .Text(FText::FromString(MenuModel.GetEntries()[EntryIndex].Label))
                    .ColorAndOpacity(this, &SRedFactionMainMenu::GetEntryTextColor, EntryIndex)
                ]
            ]
        ];
}

TSharedRef<SWidget> SRedFactionMainMenu::BuildPanelLayer()
{
    TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
    Canvas->AddSlot().Anchors(FAnchors(0, 0, 1, 1)).Offset(FMargin(0))
    [
        SNew(SImage).Image(&BackgroundBrush)
    ];
    Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset(FMargin(0, 0, 64, 480))
    [
        SNew(SImage).Image(&BarLeftBrush)
    ];
    Canvas->AddSlot().Anchors(FAnchors(1, 0)).Alignment(FVector2D(1, 0)).Offset(FMargin(0, 0, 64, 480))
    [
        SNew(SImage).Image(&BarRightBrush)
    ];
    Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset_Lambda([this]()
    {
        return FMargin(
            FRedFactionMainMenuModel::LogicalWidth - TitleBarBrush.ImageSize.X,
            0.0f,
            TitleBarBrush.ImageSize.X,
            TitleBarBrush.ImageSize.Y);
    })
    [
        SNew(SImage).Image(&TitleBarBrush)
    ];
    Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset_Lambda([this]()
    {
        return FMargin(
            FRedFactionMainMenuModel::LogicalWidth - PanelBackgroundBrush.ImageSize.X,
            TitleBarBrush.ImageSize.Y,
            PanelBackgroundBrush.ImageSize.X,
            PanelBackgroundBrush.ImageSize.Y);
    })
    [
        SNew(SImage)
        .Image(this, &SRedFactionMainMenu::GetPanelBackgroundBrush)
        .Visibility(this, &SRedFactionMainMenu::GetPanelBackgroundVisibility)
    ];
    Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset(FMargin(140, 12, 480, 40))
    [
        SNew(SRedFactionVfText)
        .Font_Lambda([this]() { return LargeFont; })
        .Text(this, &SRedFactionMainMenu::GetPanelTitleText)
        .ColorAndOpacity(FLinearColor::White)
    ];
    for (int32 Index = 0; Index < 5; ++Index)
    {
        Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset(TAttribute<FMargin>::CreateSP(this, &SRedFactionMainMenu::GetPanelEntryPadding, Index))
        [
            BuildPanelButton(Index)
        ];
    }
    LocalMultiplayerForm = BuildLocalMultiplayerForm();
    Canvas->AddSlot().Anchors(FAnchors(0, 0)).Offset(FMargin(280, 66, 340, 390))
    [
        LocalMultiplayerForm.ToSharedRef()
    ];
    return Canvas;
}

TSharedRef<SWidget> SRedFactionMainMenu::BuildLocalMultiplayerForm()
{
    const auto Label = [this](const TCHAR* Text) -> TSharedRef<SWidget>
    {
        return SNew(SRedFactionVfText)
            .Font_Lambda([this]() { return SmallFont; })
            .Text(FText::FromString(Text))
            .ColorAndOpacity(FLinearColor::White);
    };
    const auto HostVisibility = [this]()
    {
        return PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions
            ? EVisibility::Visible : EVisibility::Collapsed;
    };
    const auto JoinVisibility = [this]()
    {
        return PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerList
            ? EVisibility::Visible : EVisibility::Collapsed;
    };
    const TSharedRef<SVerticalBox> Fields = SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                Label(TEXT("LOCAL NETWORK"))
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 9)
            [
                SNew(SRedFactionVfText)
                .Font_Lambda([this]() { return SmallFont; })
                .Text_Lambda([this]()
                {
                    return FText::FromString(PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions
                        ? TEXT("Create a game for players on your network.")
                        : TEXT("Enter the host's address and game port."));
                })
                .WrapWidth(292.0f)
                .ColorAndOpacity(FLinearColor::White)
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SVerticalBox).Visibility_Lambda(HostVisibility)
                + SVerticalBox::Slot().AutoHeight()[Label(TEXT("LEVEL"))]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 8)
                [
                    SAssignNew(LocalMultiplayerMapInput, SEditableTextBox)
                    .Text_Lambda([this]() { return FText::FromString(LocalMultiplayerMap); })
                    .HintText(FText::FromString(TEXT("Multiplayer level, e.g. dm01.rfl")))
                    .SelectAllTextWhenFocused(true)
                    .IsEnabled(this, &SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                    .OnTextChanged_Lambda([this](const FText& Text) { LocalMultiplayerMap = Text.ToString(); })
                    .OnTextCommitted(this, &SRedFactionMainMenu::SubmitLocalMultiplayerText)
                ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SVerticalBox).Visibility_Lambda(JoinVisibility)
                + SVerticalBox::Slot().AutoHeight()[Label(TEXT("HOST ADDRESS"))]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 8)
                [
                    SAssignNew(LocalMultiplayerAddressInput, SEditableTextBox)
                    .Text_Lambda([this]() { return FText::FromString(LocalMultiplayerAddress); })
                    .HintText(FText::FromString(TEXT("192.168.1.10:7755")))
                    .SelectAllTextWhenFocused(true)
                    .IsEnabled(this, &SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                    .OnTextChanged_Lambda([this](const FText& Text) { LocalMultiplayerAddress = Text.ToString(); })
                    .OnTextCommitted(this, &SRedFactionMainMenu::SubmitLocalMultiplayerText)
                ]
            ]
            + SVerticalBox::Slot().AutoHeight()[Label(TEXT("PLAYER NAME"))]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 8)
            [
                SNew(SEditableTextBox)
                .Text_Lambda([this]() { return FText::FromString(LocalMultiplayerPlayerName); })
                .SelectAllTextWhenFocused(true)
                .IsEnabled(this, &SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                .OnTextChanged_Lambda([this](const FText& Text) { LocalMultiplayerPlayerName = Text.ToString(); })
                .OnTextCommitted(this, &SRedFactionMainMenu::SubmitLocalMultiplayerText)
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox).Visibility_Lambda(HostVisibility)
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 8, 0)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Label(TEXT("GAME PORT"))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 8)
                    [
                        SNew(SEditableTextBox)
                        .Text_Lambda([this]() { return FText::FromString(LocalMultiplayerPort); })
                        .SelectAllTextWhenFocused(true)
                        .IsEnabled(this, &SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                        .OnTextChanged_Lambda([this](const FText& Text) { LocalMultiplayerPort = Text.ToString(); })
                        .OnTextCommitted(this, &SRedFactionMainMenu::SubmitLocalMultiplayerText)
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Label(TEXT("MAX PLAYERS"))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 8)
                    [
                        SNew(SComboBox<TSharedPtr<int32>>)
                        .OptionsSource(&LocalMultiplayerPlayerLimitOptions)
                        .InitiallySelectedItem(LocalMultiplayerPlayerLimit)
                        .IsEnabled(this, &SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                        .OnGenerateWidget_Lambda([](TSharedPtr<int32> Item) -> TSharedRef<SWidget>
                        {
                            return SNew(STextBlock).Text(FText::AsNumber(Item.IsValid() ? *Item : 8));
                        })
                        .OnSelectionChanged_Lambda([this](TSharedPtr<int32> Item, ESelectInfo::Type)
                        {
                            if (Item.IsValid()) { LocalMultiplayerPlayerLimit = Item; }
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this]()
                            {
                                return FText::AsNumber(LocalMultiplayerPlayerLimit.IsValid()
                                    ? *LocalMultiplayerPlayerLimit : 8);
                            })
                        ]
                    ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox).Visibility_Lambda(HostVisibility)
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0,0,8,0)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Label(TEXT("BOTS"))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,3,0,8)
                    [
                        SNew(SEditableTextBox)
                        .Text_Lambda([this]() { return FText::FromString(LocalMultiplayerBotCount); })
                        .SelectAllTextWhenFocused(true)
                        .IsEnabled(this,&SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                        .OnTextChanged_Lambda([this](const FText& Text) { LocalMultiplayerBotCount = Text.ToString(); })
                        .OnTextCommitted(this,&SRedFactionMainMenu::SubmitLocalMultiplayerText)
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Label(TEXT("BOT SKILL"))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,3,0,8)
                    [
                        SNew(SComboBox<TSharedPtr<ERedFactionMultiplayerBotSkill>>)
                        .OptionsSource(&LocalMultiplayerBotSkillOptions)
                        .InitiallySelectedItem(LocalMultiplayerBotSkill)
                        .IsEnabled(this,&SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                        .OnGenerateWidget_Lambda([](TSharedPtr<ERedFactionMultiplayerBotSkill> Item) -> TSharedRef<SWidget>
                        {
                            return SNew(STextBlock).Text(LocalBotSkillLabel(
                                Item.IsValid() ? *Item : ERedFactionMultiplayerBotSkill::Normal));
                        })
                        .OnSelectionChanged_Lambda([this](TSharedPtr<ERedFactionMultiplayerBotSkill> Item,ESelectInfo::Type)
                        {
                            if (Item.IsValid()) { LocalMultiplayerBotSkill = Item; }
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this]()
                            {
                                return LocalBotSkillLabel(LocalMultiplayerBotSkill.IsValid()
                                    ? *LocalMultiplayerBotSkill : ERedFactionMultiplayerBotSkill::Normal);
                            })
                        ]
                    ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox).Visibility_Lambda(HostVisibility)
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(0,0,8,0)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Label(TEXT("FRAG LIMIT"))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,3,0,8)
                    [
                        SNew(SComboBox<TSharedPtr<int32>>)
                        .OptionsSource(&LocalMultiplayerFragLimitOptions)
                        .InitiallySelectedItem(LocalMultiplayerFragLimit)
                        .IsEnabled(this,&SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                        .OnGenerateWidget_Lambda([](TSharedPtr<int32> Item) -> TSharedRef<SWidget>
                        {
                            return SNew(STextBlock).Text(FText::AsNumber(Item.IsValid() ? *Item : 30));
                        })
                        .OnSelectionChanged_Lambda([this](TSharedPtr<int32> Item,ESelectInfo::Type)
                        {
                            if (Item.IsValid()) { LocalMultiplayerFragLimit = Item; }
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this]()
                            {
                                return FText::AsNumber(LocalMultiplayerFragLimit.IsValid()
                                    ? *LocalMultiplayerFragLimit : 30);
                            })
                        ]
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Label(TEXT("TIME LIMIT (MIN)"))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,3,0,8)
                    [
                        SNew(SComboBox<TSharedPtr<int32>>)
                        .OptionsSource(&LocalMultiplayerTimeLimitOptions)
                        .InitiallySelectedItem(LocalMultiplayerTimeLimit)
                        .IsEnabled(this,&SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                        .OnGenerateWidget_Lambda([](TSharedPtr<int32> Item) -> TSharedRef<SWidget>
                        {
                            return SNew(STextBlock).Text(FText::AsNumber(Item.IsValid() ? *Item : 30));
                        })
                        .OnSelectionChanged_Lambda([this](TSharedPtr<int32> Item,ESelectInfo::Type)
                        {
                            if (Item.IsValid()) { LocalMultiplayerTimeLimit = Item; }
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this]()
                            {
                                return FText::AsNumber(LocalMultiplayerTimeLimit.IsValid()
                                    ? *LocalMultiplayerTimeLimit : 30);
                            })
                        ]
                    ]
                ]
            ];

    return SNew(SBorder)
        .Visibility(this, &SRedFactionMainMenu::GetLocalMultiplayerFormVisibility)
        .BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
        .BorderBackgroundColor(FLinearColor(0.02f, 0.02f, 0.02f, 0.92f))
        .Padding(14.0f)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().FillHeight(1.0f)
            [
                SNew(SScrollBox)
                .ScrollWhenFocusChanges(EScrollWhenFocusChanges::AnimatedScroll)
                .ScrollBarThickness(FVector2D(8.0f,8.0f))
                .ScrollBarPadding(FMargin(2.0f))
                .Clipping(EWidgetClipping::ClipToBounds)
                + SScrollBox::Slot()
                [
                    Fields
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 10)
            [
                SNew(SRedFactionVfText)
                .Font_Lambda([this]() { return SmallFont; })
                .Text(this, &SRedFactionMainMenu::GetLocalMultiplayerFormStatus)
                .WrapWidth(308.0f)
                .ColorAndOpacity_Lambda([this]()
                {
                    return LocalMultiplayerFormError.IsEmpty()
                        ? FLinearColor(0.8f, 0.8f, 0.8f) : FLinearColor(1.0f, 0.35f, 0.25f);
                })
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SButton)
                .ContentPadding(FMargin(12, 6))
                .IsEnabled(this, &SRedFactionMainMenu::CanConfigureLocalMultiplayer)
                .OnClicked(this, &SRedFactionMainMenu::SubmitLocalMultiplayerForm)
                [
                    SNew(SRedFactionVfText)
                    .Font_Lambda([this]() { return MediumFont; })
                    .Text_Lambda([this]()
                    {
                        return FText::FromString(PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions
                            ? TEXT("CREATE GAME") : TEXT("JOIN GAME"));
                    })
                    .ColorAndOpacity(FLinearColor::White)
                ]
            ]
        ];
}

EVisibility SRedFactionMainMenu::GetLocalMultiplayerFormVisibility() const
{
    return !bPanelSubpageVisible &&
        (PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions ||
         PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerList)
        ? EVisibility::Visible : EVisibility::Collapsed;
}

bool SRedFactionMainMenu::CanConfigureLocalMultiplayer() const
{
    return !bModalVisible && MenuTransition.AcceptsInput() &&
        OwnerController.IsValid() && !OwnerController->IsLocalMultiplayerBusy() &&
        !OwnerController->IsLocalMultiplayerSession();
}

FText SRedFactionMainMenu::GetLocalMultiplayerFormStatus() const
{
    if (!LocalMultiplayerFormError.IsEmpty())
    {
        return FText::FromString(LocalMultiplayerFormError);
    }
    if (OwnerController.IsValid())
    {
        const FString Status = OwnerController->GetLocalMultiplayerStatusText();
        if (!Status.IsEmpty()) { return FText::FromString(Status); }
    }
    return FText::FromString(PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions
        ? TEXT("Use a multiplayer level from your selected installation.")
        : TEXT("Each player needs a matching Red Faction installation."));
}

void SRedFactionMainMenu::SubmitLocalMultiplayerText(const FText& Text, const ETextCommit::Type CommitType)
{
    if (CommitType == ETextCommit::OnEnter)
    {
        SubmitLocalMultiplayerForm();
    }
}

FReply SRedFactionMainMenu::SubmitLocalMultiplayerForm()
{
    if (!CanConfigureLocalMultiplayer()) { return FReply::Handled(); }
    LocalMultiplayerFormError.Reset();
    InputQueue.Reset();
    bool bAccepted = false;
    if (PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions)
    {
        int32 Port = 0;
        const FString PortText = LocalMultiplayerPort.TrimStartAndEnd();
        bool bPortContainsOnlyDigits = !PortText.IsEmpty();
        for (const TCHAR Character : PortText)
        {
            bPortContainsOnlyDigits &= Character >= TEXT('0') && Character <= TEXT('9');
        }
        if (!bPortContainsOnlyDigits || PortText.Len() > 5 ||
            !LexTryParseString(Port, *PortText) || Port < 1 || Port > 65535)
        {
            LocalMultiplayerFormError = TEXT("Enter a game port between 1 and 65535.");
            return FReply::Handled();
        }
        int32 BotCount = 0;
        const FString BotText = LocalMultiplayerBotCount.TrimStartAndEnd();
        bool bBotDigitsOnly = !BotText.IsEmpty();
        for (const TCHAR Character : BotText)
        {
            bBotDigitsOnly &= Character >= TEXT('0') && Character <= TEXT('9');
        }
        if (!bBotDigitsOnly || BotText.Len() > 2 || !LexTryParseString(BotCount,*BotText))
        {
            LocalMultiplayerFormError = TEXT("Enter a bot count from zero to one less than the player limit.");
            return FReply::Handled();
        }
        bAccepted = OwnerController->HostLocalMultiplayerGame(
            LocalMultiplayerMap, LocalMultiplayerPlayerName, Port,
            LocalMultiplayerPlayerLimit.IsValid() ? *LocalMultiplayerPlayerLimit : 8,
            LocalMultiplayerFormError,BotCount,LocalMultiplayerBotSkill.IsValid()
                ? *LocalMultiplayerBotSkill : ERedFactionMultiplayerBotSkill::Normal,
            LocalMultiplayerFragLimit.IsValid() ? *LocalMultiplayerFragLimit : 30,
            LocalMultiplayerTimeLimit.IsValid() ? *LocalMultiplayerTimeLimit : 30);
    }
    else if (PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerList)
    {
        bAccepted = OwnerController->JoinLocalMultiplayerGame(
            LocalMultiplayerAddress, LocalMultiplayerPlayerName, LocalMultiplayerFormError);
    }
    if (bAccepted)
    {
        PlaySoundEvent(PanelSelectEvent);
    }
    return FReply::Handled();
}

void SRedFactionMainMenu::LeaveLocalMultiplayerGame()
{
    if (!OwnerController.IsValid()) { return; }
    LocalMultiplayerFormError.Reset();
    if (!OwnerController->LeaveLocalMultiplayerGame(LocalMultiplayerFormError))
    {
        ShowModal(TEXT("Local multiplayer"), LocalMultiplayerFormError,
            {TEXT("OK")}, {[this]() { CloseModal(); }});
    }
}

TSharedRef<SWidget> SRedFactionMainMenu::BuildPanelButton(const int32 EntryIndex)
{
    return SNew(SBox)
        .WidthOverride_Lambda([this]() { return ButtonBrush.ImageSize.X; })
        .HeightOverride_Lambda([this]() { return ButtonBrush.ImageSize.Y; })
        .Visibility(this, &SRedFactionMainMenu::GetPanelEntryVisibility, EntryIndex)
        [
            SNew(SButton)
            .ButtonStyle(FAppStyle::Get(), "NoBorder")
            .ContentPadding(0.0f)
            .OnClicked(this, &SRedFactionMainMenu::HandlePanelButtonClicked, EntryIndex)
            .OnHovered(this, &SRedFactionMainMenu::HandlePanelButtonHovered, EntryIndex)
            [
                SNew(SOverlay)
                + SOverlay::Slot()[SNew(SImage).Image(this, &SRedFactionMainMenu::GetPanelButtonBrush, EntryIndex)]
                + SOverlay::Slot()[SNew(SImage).Image(&SelectedButtonBrush).Visibility(this, &SRedFactionMainMenu::GetPanelSelectedOverlayVisibility, EntryIndex)]
                + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                [
                    SNew(SRedFactionVfText)
                    .Font_Lambda([this]() { return MediumFont; })
                    .Text_Lambda([this, EntryIndex]()
                    {
                        return FText::FromString(PanelModel.GetEntries().IsValidIndex(EntryIndex)
                            ? PanelModel.GetEntries()[EntryIndex].Label
                            : FString());
                    })
                    .ColorAndOpacity(this, &SRedFactionMainMenu::GetPanelEntryTextColor, EntryIndex)
                ]
            ]
        ];
}

TSharedRef<SWidget> SRedFactionMainMenu::BuildModalLayer()
{
    return SNew(SBorder)
        .Visibility_Lambda([this]() { return bModalVisible ? EVisibility::Visible : EVisibility::Collapsed; })
        .BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
        .BorderBackgroundColor(FLinearColor(0.02f, 0.02f, 0.02f, 0.96f))
        .Padding(24.0f)
        [
            SNew(SBox).WidthOverride(520.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SRedFactionVfText)
                    .Font_Lambda([this]() { return MediumFont; })
                    .Text_Lambda([this]() { return FText::FromString(ModalTitle); })
                    .ColorAndOpacity(FLinearColor::White)
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 16)
                [
                    SNew(SBox).WidthOverride(472.0f)
                    [
                        SNew(SRedFactionVfText)
                        .Font_Lambda([this]() { return MediumFont; })
                        .Text_Lambda([this]() { return FText::FromString(ModalMessage); })
                        .ColorAndOpacity(FLinearColor::White)
                        .WrapWidth(472.0f)
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(4)
                    [
                        SNew(SButton)
                        .ContentPadding(FMargin(12.0f, 6.0f))
                        .Visibility(this, &SRedFactionMainMenu::GetModalChoiceVisibility, 0)
                        .OnClicked(this, &SRedFactionMainMenu::HandleModalChoiceClicked, 0)
                        [
                            SNew(SRedFactionVfText)
                            .Font_Lambda([this]() { return MediumFont; })
                            .Text(this, &SRedFactionMainMenu::GetModalChoiceText, 0)
                            .ColorAndOpacity(this, &SRedFactionMainMenu::GetModalChoiceTextColor, 0)
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(4)
                    [
                        SNew(SButton)
                        .ContentPadding(FMargin(12.0f, 6.0f))
                        .Visibility(this, &SRedFactionMainMenu::GetModalChoiceVisibility, 1)
                        .OnClicked(this, &SRedFactionMainMenu::HandleModalChoiceClicked, 1)
                        [
                            SNew(SRedFactionVfText)
                            .Font_Lambda([this]() { return MediumFont; })
                            .Text(this, &SRedFactionMainMenu::GetModalChoiceText, 1)
                            .ColorAndOpacity(this, &SRedFactionMainMenu::GetModalChoiceTextColor, 1)
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(4)
                    [
                        SNew(SButton)
                        .ContentPadding(FMargin(12.0f, 6.0f))
                        .Visibility(this, &SRedFactionMainMenu::GetModalChoiceVisibility, 2)
                        .OnClicked(this, &SRedFactionMainMenu::HandleModalChoiceClicked, 2)
                        [
                            SNew(SRedFactionVfText)
                            .Font_Lambda([this]() { return MediumFont; })
                            .Text(this, &SRedFactionMainMenu::GetModalChoiceText, 2)
                            .ColorAndOpacity(this, &SRedFactionMainMenu::GetModalChoiceTextColor, 2)
                        ]
                    ]
                ]
            ]
        ];
}

void SRedFactionMainMenu::ShowMoviePlayback()
{
    StartupScreen = ERedFactionStartupScreen::MoviePlayback;
    bModalVisible = false;
    InputQueue.Reset();
}

void SRedFactionMainMenu::SetMovieTexture(UTexture* MovieTexture)
{
    MovieBrush.SetResourceObject(MovieTexture);
    MovieBrush.ImageSize = FVector2D(
        FRedFactionMainMenuModel::LogicalWidth,
        FRedFactionMainMenuModel::LogicalHeight);
}

void SRedFactionMainMenu::ShowLegalLoading()
{
    StartupScreen = ERedFactionStartupScreen::LegalLoading;
    bModalVisible = false;
    InputQueue.Reset();
}

void SRedFactionMainMenu::ShowMainMenu()
{
    StartupScreen = ERedFactionStartupScreen::MainMenu;
    MenuRequestState.Clear();
    PanelHistory.Reset();
    PendingCloseAction.Reset();
    bPanelSubpageVisible = false;
    PanelBackgroundBrush = FSlateBrush();
    bModalVisible = false;
    ModalChoiceLabels.Reset();
    ModalChoiceActions.Reset();
    InputQueue.Reset();
    RefreshSessionState();
    MenuTransition.BeginOpening(MenuImageWidth);
    PlaySoundEvent(SweepOutEvent);
    PlayMainMenuMusic();
}

void SRedFactionMainMenu::ShowLocalMultiplayerReturnToMenu(const FString& Error)
{
    LocalMultiplayerFormError.Reset();
    ShowMainMenu();
    if (!Error.IsEmpty())
    {
        ShowModal(TEXT("Local multiplayer"), Error,
            {TEXT("OK")}, {[this]() { CloseModal(); }});
    }
}

void SRedFactionMainMenu::ResumeActiveMenuPanel()
{
    if (PanelModel.GetPanelId() == 0)
    {
        ShowMainMenu();
        return;
    }
    StartupScreen = ERedFactionStartupScreen::MenuPanel;
    InputQueue.Reset();
    MenuTransition.BeginOpening(MenuImageWidth);
    PlaySoundEvent(SweepOutEvent);
    PlayMainMenuMusic();
}

TOptional<FSlateRenderTransform> SRedFactionMainMenu::GetLogicalScreenRenderTransform() const
{
    const FVector2D ScreenSize = GetCachedGeometry().GetLocalSize();
    if (ScreenSize.X <= 0.0f || ScreenSize.Y <= 0.0f)
    {
        return FSlateRenderTransform();
    }
    const FVector2D DisplayScale = FRedFactionMainMenuModel::GetDisplayScale(ScreenSize);
    return FSlateRenderTransform(FScale2D(FVector2f(
        static_cast<float>(DisplayScale.X),
        static_cast<float>(DisplayScale.Y))));
}

void SRedFactionMainMenu::RefreshSessionState()
{
    const bool bMultiplayerRuntime = OwnerController.IsValid() &&
        (OwnerController->IsLocalMultiplayerSession() || OwnerController->IsLocalMultiplayerBusy());
    const bool bHasSession = bMultiplayerRuntime ||
        (OwnerController.IsValid() && OwnerController->HasActiveRedFactionSession());
    MenuModel.Configure(bHasSession, bMultiplayerRuntime);
}

void SRedFactionMainMenu::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
    SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
    if (bMainMenuMusicStarted &&
        !IsMenuSourceCurrent(GetMenuInstallSource(OwnerController), GameContractSource, GameContractSourceGeneration))
    {
        StopMainMenuMusic();
        PlayMainMenuMusic();
    }
    if (StartupScreen == ERedFactionStartupScreen::MainMenu || StartupScreen == ERedFactionStartupScreen::MenuPanel)
    {
        MenuTransition.Tick(InDeltaTime);
        if (MenuTransition.GetPhase() == ERedFactionMenuTransitionPhase::Closed)
        {
            if (MenuRequestState.HasPendingRequest())
            {
                DispatchClosedMainMenuRequest();
            }
            else if (PendingCloseAction)
            {
                TFunction<void()> Completion = MoveTemp(PendingCloseAction);
                PendingCloseAction.Reset();
                Completion();
            }
        }

        const float MaximumSourceX = FMath::Max(BackgroundBrush.ImageSize.X - FRedFactionMainMenuModel::LogicalWidth, 0.0f);
        BackgroundSourceX += FRedFactionMainMenuModel::BackgroundScrollPixelsPerSecond * InDeltaTime;
        if (BackgroundSourceX > MaximumSourceX)
        {
            BackgroundSourceX = 0.0f;
        }
        UpdateBackgroundUvRegion();
        Invalidate(EInvalidateWidgetReason::Paint);
        if (MenuTransition.AcceptsInput())
        {
            ProcessInputQueue();
        }
    }
}

FReply SRedFactionMainMenu::OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
    if (!bModalVisible && StartupScreen == ERedFactionStartupScreen::MenuPanel &&
        GetLocalMultiplayerFormVisibility() == EVisibility::Visible &&
        InKeyEvent.GetKey() == EKeys::Escape)
    {
        if (!InKeyEvent.IsRepeat() && MenuTransition.AcceptsInput())
        {
            ReturnToMainMenuFromPanel();
        }
        return FReply::Handled();
    }
    return SCompoundWidget::OnPreviewKeyDown(MyGeometry, InKeyEvent);
}

FReply SRedFactionMainMenu::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
    if (StartupScreen == ERedFactionStartupScreen::MoviePlayback)
    {
        if (OwnerController.IsValid())
        {
            OwnerController->SkipRedFactionStartupMovie();
        }
        return FReply::Handled();
    }
    if (StartupScreen != ERedFactionStartupScreen::MainMenu && StartupScreen != ERedFactionStartupScreen::MenuPanel)
    {
        return FReply::Handled();
    }

    // Text editing, field traversal and combo selection belong to the form's
    // focused controls. They must not also navigate RF's queued left menu.
    if (!bModalVisible && StartupScreen == ERedFactionStartupScreen::MenuPanel &&
        GetLocalMultiplayerFormVisibility() == EVisibility::Visible &&
        LocalMultiplayerForm.IsValid() && LocalMultiplayerForm->HasFocusedDescendants())
    {
        return FReply::Unhandled();
    }

    const FKey Key = InKeyEvent.GetKey();
    uint16 Event = 0;
    if (Key == EKeys::Escape)
    {
        Event = EscapeInputEvent;
    }
    else if (Key == EKeys::Tab)
    {
        Event = InKeyEvent.IsShiftDown() ? ShiftTabInputEvent : TabInputEvent;
    }
    else if (Key == EKeys::Up)
    {
        Event = UpInputEvent;
    }
    else if (Key == EKeys::Down)
    {
        Event = DownInputEvent;
    }
    else if (Key == EKeys::Enter)
    {
        Event = ActivateInputEvent;
    }
    else
    {
        return FReply::Unhandled();
    }

    if (!InKeyEvent.IsRepeat())
    {
        InputQueue.Enqueue(Event);
    }
    return FReply::Handled();
}

void SRedFactionMainMenu::ProcessInputQueue()
{
    uint16 Event = 0;
    while (InputQueue.Dequeue(Event))
    {
        ProcessInputEvent(Event);
    }
}

void SRedFactionMainMenu::ProcessInputEvent(const uint16 Event)
{
    if (bModalVisible)
    {
        if (Event == EscapeInputEvent)
        {
            CloseModal();
        }
        else if (Event == ActivateInputEvent && ModalChoiceActions.IsValidIndex(SelectedModalChoice))
        {
            HandleModalChoiceClicked(SelectedModalChoice);
        }
        else if (Event == TabInputEvent || Event == DownInputEvent)
        {
            SelectedModalChoice = (SelectedModalChoice - 1 + ModalChoiceActions.Num()) % FMath::Max(ModalChoiceActions.Num(), 1);
            PlaySoundEvent(PanelHighlightEvent);
        }
        else if (Event == UpInputEvent || Event == ShiftTabInputEvent)
        {
            SelectedModalChoice = (SelectedModalChoice + 1) % FMath::Max(ModalChoiceActions.Num(), 1);
            PlaySoundEvent(PanelHighlightEvent);
        }
        return;
    }

    if (StartupScreen == ERedFactionStartupScreen::MenuPanel)
    {
        if (bPanelSubpageVisible)
        {
            if (Event == EscapeInputEvent)
            {
                LeavePanelSubpage();
            }
            return;
        }

        bool bMoved = false;
        if (Event == TabInputEvent || Event == DownInputEvent)
        {
            bMoved = PanelModel.MoveNext();
        }
        else if (Event == UpInputEvent || Event == ShiftTabInputEvent)
        {
            bMoved = PanelModel.MovePrevious();
        }
        else if (Event == ActivateInputEvent)
        {
            ActivateSelectedPanelEntry();
            return;
        }
        else if (Event == EscapeInputEvent)
        {
            ReturnToMainMenuFromPanel();
            return;
        }
        if (bMoved)
        {
            PlaySoundEvent(MenuHighlightEvent);
        }
        return;
    }

    bool bMoved = false;
    if (Event == TabInputEvent || Event == DownInputEvent)
    {
        bMoved = MenuModel.MoveNext();
    }
    else if (Event == UpInputEvent || Event == ShiftTabInputEvent)
    {
        bMoved = MenuModel.MovePrevious();
    }
    else if (Event == ActivateInputEvent)
    {
        ActivateSelectedEntry();
        return;
    }
    else if (Event == EscapeInputEvent && MenuModel.HasActiveSession())
    {
        ActivateEntry(ERedFactionMainMenuEntry::Return);
        return;
    }

    if (bMoved)
    {
        PlaySoundEvent(MenuHighlightEvent);
    }
}

FReply SRedFactionMainMenu::HandleMenuButtonClicked(const int32 EntryIndex)
{
    if (MenuModel.Select(EntryIndex))
    {
        PlaySoundEvent(MenuHighlightEvent);
    }
    ActivateSelectedEntry();
    return FReply::Handled();
}

void SRedFactionMainMenu::HandleMenuButtonHovered(const int32 EntryIndex)
{
    if (MenuModel.Select(EntryIndex))
    {
        PlaySoundEvent(MenuHighlightEvent);
    }
}

void SRedFactionMainMenu::ActivateSelectedEntry()
{
    if (const FRedFactionMainMenuEntryState* Selected = MenuModel.GetSelectedEntry())
    {
        PlaySoundEvent(MenuSelectEvent);
        ActivateEntry(Selected->Entry);
    }
}

void SRedFactionMainMenu::ActivateEntry(const ERedFactionMainMenuEntry Entry)
{
    if (!OwnerController.IsValid())
    {
        return;
    }

    switch (Entry)
    {
        case ERedFactionMainMenuEntry::NewGame:
        {
            const FString FirstLevel = FirstLevelFilename;
            ShowModal(TEXT("NEW GAME"), TEXT("Choose where to begin."),
                {TEXT("Cancel"), TEXT("Skip Training"), TEXT("Go to Training")},
                { [this]() { CloseModal(); },
                  [this, FirstLevel]()
                  {
                      CloseModal();
                      BeginMainMenuClose([this, FirstLevel]() { OwnerController->BeginRedFactionLevel(FirstLevel); });
                  },
                  [this]()
                  {
                      CloseModal();
                      BeginMainMenuClose([this]() { OwnerController->BeginRedFactionLevel(TEXT("train01.rfl")); });
                  } });
            break;
        }
        case ERedFactionMainMenuEntry::Load:
            RequestDeferredPanel(RedFactionMenuPanelId::Load);
            break;
        case ERedFactionMainMenuEntry::Save:
            RequestDeferredPanel(RedFactionMenuPanelId::Save);
            break;
        case ERedFactionMainMenuEntry::Multiplayer:
            RequestDeferredPanel(RedFactionMenuPanelId::Multiplayer, true, true);
            break;
        case ERedFactionMainMenuEntry::Options:
            RequestDeferredPanel(RedFactionMenuPanelId::Options);
            break;
        case ERedFactionMainMenuEntry::Return:
            MenuRequestState.Clear();
            BeginMainMenuClose([this]() { OwnerController->ReturnFromRedFactionMainMenu(); });
            break;
        case ERedFactionMainMenuEntry::Extras:
            RequestDeferredPanel(RedFactionMenuPanelId::Extras);
            break;
        case ERedFactionMainMenuEntry::Quit:
        {
            const bool bActiveSession = MenuModel.HasActiveSession();
            ShowModal(
                bActiveSession ? TEXT("Quit game") : TEXT("Quit Red Faction"),
                bActiveSession ? TEXT("Quit current game?") : TEXT("Are you sure you want to quit Red Faction?"),
                {TEXT("No"), TEXT("Yes")},
                { [this]() { CloseModal(); }, [this, bActiveSession]()
                  {
                      CloseModal();
                      if (MenuRequestState.RequestImmediateAction(bActiveSession ? 13 : 17, false))
                      {
                          MenuTransition.BeginClosing();
                          PlaySoundEvent(SweepInEvent);
                      }
                  } });
            break;
        }
        default:
            break;
    }
}

FReply SRedFactionMainMenu::HandlePanelButtonClicked(const int32 EntryIndex)
{
    if (bPanelSubpageVisible || !MenuTransition.AcceptsInput())
    {
        return FReply::Handled();
    }
    if (PanelModel.Select(EntryIndex))
    {
        PlaySoundEvent(MenuHighlightEvent);
    }
    ActivateSelectedPanelEntry();
    return FReply::Handled();
}

void SRedFactionMainMenu::HandlePanelButtonHovered(const int32 EntryIndex)
{
    if (!bPanelSubpageVisible && MenuTransition.AcceptsInput() && PanelModel.Select(EntryIndex))
    {
        PlaySoundEvent(MenuHighlightEvent);
    }
}

void SRedFactionMainMenu::ActivateSelectedPanelEntry()
{
    if (const FRedFactionMenuPanelEntryState* Selected = PanelModel.GetSelectedEntry())
    {
        PlaySoundEvent(MenuSelectEvent);
        ActivatePanelAction(Selected->Action);
    }
}

void SRedFactionMainMenu::ActivatePanelAction(const ERedFactionMenuPanelAction Action)
{
    switch (Action)
    {
        case ERedFactionMenuPanelAction::Back:
            ReturnToMainMenuFromPanel();
            break;
        case ERedFactionMenuPanelAction::Credits:
            RequestDeferredPanel(RedFactionMenuPanelId::Credits);
            break;
        case ERedFactionMenuPanelAction::Trailer:
            if (OwnerController.IsValid())
            {
                OwnerController->PlayRedFactionMenuTrailer();
            }
            break;
        case ERedFactionMenuPanelAction::Glasshouse:
            if (OwnerController.IsValid())
            {
                BeginMainMenuClose([this]() { OwnerController->BeginRedFactionLevel(TEXT("glass_house.rfl")); });
            }
            break;
        case ERedFactionMenuPanelAction::OptionsGame:
            EnterPanelSubpage(TEXT("gamesettings_panel.tga"));
            break;
        case ERedFactionMenuPanelAction::OptionsVideo:
            EnterPanelSubpage(TEXT("performance_panel.tga"));
            break;
        case ERedFactionMenuPanelAction::OptionsAudio:
            EnterPanelSubpage(TEXT("audio_panel.tga"));
            break;
        case ERedFactionMenuPanelAction::OptionsControls:
            EnterPanelSubpage(TEXT("controls_panel.tga"));
            break;
        case ERedFactionMenuPanelAction::PlayerConfig:
            EnterPanelSubpage(TEXT("player_config_panel.tga"));
            break;
        case ERedFactionMenuPanelAction::ServerList:
            RequestDeferredPanel(RedFactionMenuPanelId::ServerList);
            break;
        case ERedFactionMenuPanelAction::ServerOptions:
            RequestDeferredPanel(RedFactionMenuPanelId::ServerOptions);
            break;
        case ERedFactionMenuPanelAction::LeaveLocalGame:
            LeaveLocalMultiplayerGame();
            break;
        default:
            break;
    }
}

void SRedFactionMainMenu::RequestDeferredPanel(const int32 PanelId, const bool bFlagA, const bool bFlagB)
{
    if (StartupScreen == ERedFactionStartupScreen::MainMenu)
    {
        PanelHistory.Reset();
    }
    else if (StartupScreen == ERedFactionStartupScreen::MenuPanel && PanelModel.GetPanelId() != PanelId)
    {
        PanelHistory.Add(PanelModel.GetPanelId());
    }
    MenuRequestState.RequestDeferredPanel(PanelId, bFlagA, bFlagB);
    PendingCloseAction.Reset();
    MenuTransition.BeginClosing();
    PlaySoundEvent(SweepInEvent);
}

void SRedFactionMainMenu::BeginMainMenuClose(TFunction<void()>&& CompletionAction)
{
    MenuRequestState.Clear();
    PendingCloseAction = MoveTemp(CompletionAction);
    MenuTransition.BeginClosing();
    PlaySoundEvent(SweepInEvent);
}

void SRedFactionMainMenu::DispatchClosedMainMenuRequest()
{
    FRedFactionMenuRequest Request;
    if (!MenuRequestState.Consume(Request))
    {
        return;
    }
    if (Request.Kind == ERedFactionMenuRequestKind::DeferredPanel)
    {
        ShowMenuPanel(Request.Id);
    }
    else if (Request.Kind == ERedFactionMenuRequestKind::ImmediateAction && OwnerController.IsValid())
    {
        if (Request.Id == 13)
        {
            OwnerController->QuitFromRedFactionMainMenu(true);
        }
        else if (Request.Id == 17)
        {
            OwnerController->QuitFromRedFactionMainMenu(false);
        }
    }
}

void SRedFactionMainMenu::ShowMenuPanel(const int32 PanelId)
{
    const bool bHasLocalSession = OwnerController.IsValid() &&
        (OwnerController->IsLocalMultiplayerSession() || OwnerController->IsLocalMultiplayerBusy());
    if (!PanelModel.Configure(PanelId, bHasLocalSession))
    {
        ShowMainMenu();
        return;
    }

    StartupScreen = ERedFactionStartupScreen::MenuPanel;
    bModalVisible = false;
    bPanelSubpageVisible = false;
    LocalMultiplayerFormError.Reset();
    PanelBackgroundBrush = FSlateBrush();
    const TCHAR* InitialTexture = nullptr;
    switch (PanelId)
    {
        case RedFactionMenuPanelId::Load:
            InitialTexture = TEXT("loadgame_panel.tga");
            break;
        case RedFactionMenuPanelId::Save:
            InitialTexture = TEXT("savegame_panel.tga");
            break;
        case RedFactionMenuPanelId::ServerList:
            InitialTexture = TEXT("server_list_panel.tga");
            break;
        case RedFactionMenuPanelId::ServerOptions:
            InitialTexture = TEXT("server_options_panel.tga");
            break;
        default:
            break;
    }
    if (InitialTexture)
    {
        if (const FSlateBrush* Brush = PanelBrushes.Find(InitialTexture))
        {
            PanelBackgroundBrush = *Brush;
        }
    }

    InputQueue.Reset();
    MenuTransition.BeginOpening(MenuImageWidth);
    PlaySoundEvent(SweepOutEvent);
    PlayMainMenuMusic();
    Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
    if (FSlateApplication::IsInitialized())
    {
        if (PanelId == RedFactionMenuPanelId::ServerOptions && LocalMultiplayerMapInput.IsValid())
        {
            FSlateApplication::Get().SetKeyboardFocus(LocalMultiplayerMapInput, EFocusCause::SetDirectly);
        }
        else if (PanelId == RedFactionMenuPanelId::ServerList && LocalMultiplayerAddressInput.IsValid())
        {
            FSlateApplication::Get().SetKeyboardFocus(LocalMultiplayerAddressInput, EFocusCause::SetDirectly);
        }
    }
}

void SRedFactionMainMenu::ReturnToMainMenuFromPanel()
{
    if (OwnerController.IsValid() && OwnerController->IsLocalMultiplayerBusy() &&
        GetLocalMultiplayerFormVisibility() == EVisibility::Visible)
    {
        // Back cancels a pending connection, never an already playing host.
        LocalMultiplayerFormError.Reset();
        if (!OwnerController->LeaveLocalMultiplayerGame(LocalMultiplayerFormError))
        {
            return;
        }
    }
    if (FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
    }
    MenuRequestState.Clear();
    if (!PanelHistory.IsEmpty())
    {
        const int32 ParentPanelId = PanelHistory.Pop(EAllowShrinking::No);
        PendingCloseAction = [this, ParentPanelId]() { ShowMenuPanel(ParentPanelId); };
    }
    else
    {
        PendingCloseAction = [this]() { ShowMainMenu(); };
    }
    MenuTransition.BeginClosing();
    PlaySoundEvent(SweepInEvent);
}

void SRedFactionMainMenu::EnterPanelSubpage(const FString& TextureName)
{
    if (const FSlateBrush* Brush = PanelBrushes.Find(TextureName))
    {
        PanelBackgroundBrush = *Brush;
        bPanelSubpageVisible = true;
        InputQueue.Reset();
        Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
    }
}

void SRedFactionMainMenu::LeavePanelSubpage()
{
    bPanelSubpageVisible = false;
    PanelBackgroundBrush = FSlateBrush();
    InputQueue.Reset();
    Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
}

void SRedFactionMainMenu::ShowModal(
    const FString& Title,
    const FString& Message,
    const TArray<FString>& Labels,
    TArray<TFunction<void()>>&& Actions)
{
    if (bModalVisible)
    {
        return;
    }
    ModalTitle = Title;
    ModalMessage = Message;
    ModalChoiceLabels = Labels;
    ModalChoiceActions = MoveTemp(Actions);
    SelectedModalChoice = 0;
    bModalVisible = true;
    Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
}

void SRedFactionMainMenu::CloseModal()
{
    bModalVisible = false;
    ModalChoiceLabels.Reset();
    ModalChoiceActions.Reset();
}

FReply SRedFactionMainMenu::HandleModalChoiceClicked(const int32 ChoiceIndex)
{
    if (!ModalChoiceActions.IsValidIndex(ChoiceIndex))
    {
        return FReply::Handled();
    }
    PlaySoundEvent(PanelSelectEvent);
    TFunction<void()> Action = MoveTemp(ModalChoiceActions[ChoiceIndex]);
    if (Action)
    {
        Action();
    }
    return FReply::Handled();
}

EVisibility SRedFactionMainMenu::GetEntryVisibility(const int32 EntryIndex) const
{
    return MenuModel.GetEntries().IsValidIndex(EntryIndex) && MenuModel.GetEntries()[EntryIndex].bEnabled
        ? EVisibility::Visible
        : EVisibility::Collapsed;
}

EVisibility SRedFactionMainMenu::GetSelectedOverlayVisibility(const int32 EntryIndex) const
{
    return MenuModel.GetSelectedIndex() == EntryIndex ? EVisibility::Visible : EVisibility::Hidden;
}

FSlateColor SRedFactionMainMenu::GetEntryTextColor(const int32 EntryIndex) const
{
    const uint8 Brightness = MenuModel.GetSelectedIndex() == EntryIndex ? 240 : 192;
    const float Value = static_cast<float>(Brightness) / 255.0f;
    return FSlateColor(FLinearColor(Value, Value, Value, 1.0f));
}

FMargin SRedFactionMainMenu::GetEntryPadding(const int32 EntryIndex) const
{
    return FMargin(MenuTransition.GetCurrentX(), MenuModel.GetEnabledEntryY(EntryIndex), ButtonBrush.ImageSize.X, ButtonBrush.ImageSize.Y);
}

EVisibility SRedFactionMainMenu::GetPanelBackgroundVisibility() const
{
    return PanelBackgroundBrush.GetResourceObject() ? EVisibility::Visible : EVisibility::Collapsed;
}

const FSlateBrush* SRedFactionMainMenu::GetPanelBackgroundBrush() const
{
    return &PanelBackgroundBrush;
}

FText SRedFactionMainMenu::GetPanelTitleText() const
{
    return FText::FromString(PanelModel.GetTitle());
}

EVisibility SRedFactionMainMenu::GetPanelEntryVisibility(const int32 EntryIndex) const
{
    return !bPanelSubpageVisible && PanelModel.GetEntries().IsValidIndex(EntryIndex) && PanelModel.GetEntries()[EntryIndex].bEnabled
        ? EVisibility::Visible
        : EVisibility::Collapsed;
}

EVisibility SRedFactionMainMenu::GetPanelSelectedOverlayVisibility(const int32 EntryIndex) const
{
    return PanelModel.GetSelectedIndex() == EntryIndex ? EVisibility::Visible : EVisibility::Hidden;
}

FSlateColor SRedFactionMainMenu::GetPanelEntryTextColor(const int32 EntryIndex) const
{
    const uint8 Brightness = PanelModel.GetSelectedIndex() == EntryIndex ? 240 : 192;
    const float Value = static_cast<float>(Brightness) / 255.0f;
    return FSlateColor(FLinearColor(Value, Value, Value, 1.0f));
}

FMargin SRedFactionMainMenu::GetPanelEntryPadding(const int32 EntryIndex) const
{
    if (PanelModel.GetEntries().Num() == 1)
    {
        return FMargin(28.0f, 330.0f, ButtonBrush.ImageSize.X, ButtonBrush.ImageSize.Y);
    }
    return FMargin(
        MenuTransition.GetCurrentX(),
        PanelModel.GetEntryY(EntryIndex),
        ButtonBrush.ImageSize.X,
        ButtonBrush.ImageSize.Y);
}

const FSlateBrush* SRedFactionMainMenu::GetPanelButtonBrush(const int32 EntryIndex) const
{
    return PanelModel.GetEntries().IsValidIndex(EntryIndex) && PanelModel.GetEntries()[EntryIndex].bUsesMoreButton
        ? &ButtonMoreBrush
        : &ButtonBrush;
}

EVisibility SRedFactionMainMenu::GetModalChoiceVisibility(const int32 ChoiceIndex) const
{
    return ModalChoiceLabels.IsValidIndex(ChoiceIndex) ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SRedFactionMainMenu::GetModalChoiceText(const int32 ChoiceIndex) const
{
    return FText::FromString(ModalChoiceLabels.IsValidIndex(ChoiceIndex) ? ModalChoiceLabels[ChoiceIndex] : FString());
}

FSlateColor SRedFactionMainMenu::GetModalChoiceTextColor(const int32 ChoiceIndex) const
{
    const uint8 Brightness = SelectedModalChoice == ChoiceIndex ? 240 : 192;
    const float Value = static_cast<float>(Brightness) / 255.0f;
    return FSlateColor(FLinearColor(Value, Value, Value, 1.0f));
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMenuAudioOwnershipTest,
    "UnrealRed.Audio.MenuSourceOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMenuAudioOwnershipTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedMenuAudioWorld
    {
        FString Root;
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ~FScopedMenuAudioWorld()
        {
            if (GameInstance) { GameInstance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
            IFileManager::Get().DeleteDirectory(*Root, false, true);
        }
    } Fixture;
    Fixture.Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
        TEXT("Automation/MenuAudio"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    const FString RootA = FPaths::Combine(Fixture.Root, TEXT("A"));
    const FString RootB = FPaths::Combine(Fixture.Root, TEXT("B"));
    auto WriteInstall = [](const FString& Root, const uint8 FirstSample, const int32 SoundRows, const bool bValidWave)
    {
        auto ToBytes = [](const FString& Text)
        {
            const FTCHARToUTF8 Utf8(*Text);
            TArray<uint8> Bytes;
            Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
            return Bytes;
        };
        TArray<uint8> Wave;
        auto U16 = [&Wave](const uint16 Value) { Wave.Add(Value & 255); Wave.Add(Value >> 8); };
        auto U32 = [&Wave](const uint32 Value)
        {
            for (uint32 Shift = 0; Shift < 32; Shift += 8) { Wave.Add((Value >> Shift) & 255); }
        };
        auto FourCc = [&Wave](const ANSICHAR* Value) { Wave.Append(reinterpret_cast<const uint8*>(Value), 4); };
        FourCc("RIFF"); U32(38); FourCc("WAVE"); FourCc("fmt "); U32(16);
        U16(1); U16(1); U32(8000); U32(8000); U16(1); U16(8);
        FourCc("data"); U32(2); Wave.Add(FirstSample); Wave.Add(128);
        if (!bValidWave) { Wave[0] = 0; }
        FString Sounds = TEXT("#Sounds Start\n");
        for (int32 Row = 0; Row < SoundRows; ++Row)
        {
            Sounds += TEXT("\"menu.wav\" 10 0.5 1\n");
        }
        Sounds += TEXT("#Sounds End\n");
        const FString Game = FString::Printf(TEXT("#Game Start\n$First Level Filename: \"level_%u.rfl\"\n")
            TEXT("$Main Menu Music Filename: \"menu.wav\"\n$Intro Movie Filename: \"intro.bik\"\n#Game End\n"), FirstSample);
        const TArray<FString> Names = {TEXT("menu.wav"), TEXT("sounds.tbl"), TEXT("game.tbl")};
        const TArray<TArray<uint8>> Payloads = {Wave, ToBytes(Sounds), ToBytes(Game)};
        const int32 Alignment = static_cast<int32>(RedFactionVppMount::Alignment);
        int32 TotalSize = Alignment * 2;
        for (const TArray<uint8>& Payload : Payloads) { TotalSize += Align(Payload.Num(), Alignment); }
        TArray<uint8> Archive;
        Archive.SetNumZeroed(TotalSize);
        auto WriteU32 = [&Archive](const int32 Offset, const uint32 Value)
        {
            for (int32 Byte = 0; Byte < 4; ++Byte) { Archive[Offset + Byte] = (Value >> (Byte * 8)) & 255; }
        };
        WriteU32(0, RedFactionVppMount::Signature);
        WriteU32(4, 1);
        WriteU32(8, Names.Num());
        WriteU32(12, Archive.Num());
        int32 PayloadOffset = Alignment * 2;
        for (int32 Member = 0; Member < Names.Num(); ++Member)
        {
            const FTCHARToUTF8 Name(*Names[Member]);
            FMemory::Memcpy(Archive.GetData() + Alignment + Member * 64, Name.Get(), Name.Length());
            WriteU32(Alignment + Member * 64 + 60, Payloads[Member].Num());
            FMemory::Memcpy(Archive.GetData() + PayloadOffset, Payloads[Member].GetData(), Payloads[Member].Num());
            PayloadOffset += Align(Payloads[Member].Num(), Alignment);
        }
        return IFileManager::Get().MakeDirectory(*Root, true) &&
            FFileHelper::SaveArrayToFile(Archive, *FPaths::Combine(Root, TEXT("tables.vpp")));
    };
    if (!TestTrue(TEXT("Write real menu VPP/WAV source A"), WriteInstall(RootA, 0, 50, true)) ||
        !TestTrue(TEXT("Write real menu VPP/WAV source B"), WriteInstall(RootB, 255, 50, true))) { return false; }
    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(FName(*FString::Printf(
        TEXT("rf_menu_audio_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("Menu audio fixture has a world"), Fixture.World)) { return false; }
    ARedFactionBrowserPlayerController* Controller = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    URedFactionInstallSubsystem* Source = Fixture.GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(TEXT("Menu audio fixture has a controller"), Controller) ||
        !TestNotNull(TEXT("Menu audio fixture has an install source"), Source)) { return false; }
    TSharedPtr<SRedFactionMainMenu> Menu = SNew(SRedFactionMainMenu).OwnerController(Controller);
    FString Error;
    TestTrue(TEXT("Select source A"), Source->SetRuntimeInstallRootOverride(RootA, Error));
    FRedFactionMenuSoundDefinition Sound;
    Sound.FileName = TEXT("menu.wav");
    if (!TestTrue(TEXT("Decode actual source A WAV through the VPP reader"), Menu->EnsureSoundData(Sound, Error)))
    {
        AddError(Error);
        return false;
    }
    const TArray<uint8> OriginalPcm = Sound.Pcm16;
    TestEqual(TEXT("PCM source A is mono"), Sound.ChannelCount, 1);
    TestEqual(TEXT("PCM source A has the authored sample rate"), Sound.SampleRate, 8000);
    TestTrue(TEXT("Load source A sound definitions"), Menu->LoadSoundContract(Error));
    TestTrue(TEXT("Load source A game/audio contract"), Menu->LoadGameContract(Error));
    TestEqual(TEXT("Source A game contract is published"), Menu->GetFirstLevelFilename(), FString(TEXT("level_0.rfl")));
    TestTrue(TEXT("Select source B"), Source->SetRuntimeInstallRootOverride(RootB, Error));
    TestTrue(TEXT("Retained PCM definition reloads after source replacement"), Menu->EnsureSoundData(Sound, Error));
    TestTrue(TEXT("Replacement PCM differs despite identical logical filename"), Sound.Pcm16 != OriginalPcm);
    TestEqual(TEXT("Replacement PCM is owned by current source generation"), Sound.PcmSourceGeneration,
        Source->GetVirtualFileSourceGeneration());
    TestTrue(TEXT("Reload source B game/audio contract"), Menu->LoadGameContract(Error));
    TestEqual(TEXT("Source B game contract replaces source A"), Menu->GetFirstLevelFilename(), FString(TEXT("level_255.rfl")));
    TestTrue(TEXT("Reload full source B sound definitions"), Menu->LoadSoundContract(Error));
    TestEqual(TEXT("Complete table publishes all six required events"), Menu->SoundsByEvent.Num(), 6);
    TestTrue(TEXT("Replace B with incomplete sound definitions and malformed WAV"), WriteInstall(RootB, 255, 41, false));
    TestTrue(TEXT("Explicitly refresh the replacement source"), Source->SetRuntimeInstallRootOverride(RootB, Error));
    TestFalse(TEXT("Missing rows cannot be supplied by the old table cache"), Menu->LoadSoundContract(Error));
    TestTrue(TEXT("Rejected sound definitions leave no old-source entries"), Menu->SoundsByEvent.IsEmpty());
    TestFalse(TEXT("A malformed replacement cannot reuse decoded PCM"), Menu->EnsureSoundData(Sound, Error));
    TestTrue(TEXT("Rejected PCM replacement clears the old payload"), Sound.Pcm16.IsEmpty());
    TestEqual(TEXT("Rejected PCM replacement clears channel metadata"), Sound.ChannelCount, 0);
    TestEqual(TEXT("Rejected PCM replacement clears sample-rate metadata"), Sound.SampleRate, 0);

    TStrongObjectPtr<USoundWaveProcedural> RetainedWave(NewObject<USoundWaveProcedural>(Controller));
    TArray<uint8> LoopPcm = {1, 2, 3, 4};
    Menu->MainMenuMusicStopSignal = BindMenuMusicLoop(RetainedWave.Get(), MoveTemp(LoopPcm));
    Menu->MainMenuMusicWave.Reset(RetainedWave.Get());
    RetainedWave->OnSoundWaveProceduralUnderflow.Execute(RetainedWave.Get(), 2);
    TestEqual(TEXT("Active underflow replenishes the owned PCM loop"), RetainedWave->GetAvailableAudioByteCount(), 8);
    Menu->StopMainMenuMusic();
    TestTrue(TEXT("Stopping never mutates the published audio-thread delegate"),
        RetainedWave->OnSoundWaveProceduralUnderflow.IsBound());
    RetainedWave->OnSoundWaveProceduralUnderflow.ExecuteIfBound(RetainedWave.Get(), 2);
    TestEqual(TEXT("A delayed underflow cannot refill a stopped loop"), RetainedWave->GetAvailableAudioByteCount(), 8);
    Menu.Reset();
    RetainedWave->OnSoundWaveProceduralUnderflow.ExecuteIfBound(RetainedWave.Get(), 2);
    TestEqual(TEXT("Underflow remains safe after widget destruction"), RetainedWave->GetAvailableAudioByteCount(), 8);
    return !HasAnyErrors();
}
#endif
