#pragma once

#include "CoreMinimal.h"
#include "HAL/ThreadSafeBool.h"
#include "RedFactionMainMenuRuntime.h"
#include "RedFactionMultiplayerBotSkill.h"
#include "RedFactionRetailPlayerLimits.h"
#include "RedFactionGameSettings.h"
#include "RedFactionMenuLevels.h"
#include "RedFactionVfFont.h"
#include "SRedFactionMenuPage.h"
#include "RedFactionCampaign.h"
#include "Sound/SoundWaveProcedural.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class ARedFactionBrowserPlayerController;
class SConstraintCanvas;
class SEditableTextBox;
class UAudioComponent;
class UTexture;
class UTexture2D;
class URedFactionInstallSubsystem;

enum class ERedFactionStartupScreen : uint8
{
    MoviePlayback,
    LegalLoading,
    MainMenu,
    MenuPanel
};

struct FRedFactionMenuSoundDefinition
{
    FString FileName;
    float MinimumDistance = 10.0f;
    float Volume = 1.0f;
    float Rolloff = 1.0f;
    TArray<uint8> Pcm16;
    int32 ChannelCount = 0;
    int32 SampleRate = 0;
    TWeakObjectPtr<URedFactionInstallSubsystem> PcmSource;
    uint64 PcmSourceGeneration = 0;
};

class SRedFactionMainMenu : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SRedFactionMainMenu)
    {
    }
        SLATE_ARGUMENT(TWeakObjectPtr<ARedFactionBrowserPlayerController>, OwnerController)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);
    virtual ~SRedFactionMainMenu() override;
    bool InitializeStartupScreenFromSelectedInstall(FString& OutError);
    bool InitializeMenuFromSelectedInstall(FString& OutError);
    bool InitializeFromSelectedInstall(FString& OutError);
    void ShowMoviePlayback();
    void SetMovieTexture(UTexture* MovieTexture);
    void ShowLegalLoading();
    void ShowMainMenu();
    void ShowCreditsPanel();
    void ShowLocalMultiplayerReturnToMenu(const FString& Error);
    void ResumeActiveMenuPanel();
    void StopMainMenuMusic();
    void RefreshSessionState();
    bool IsMenuReady() const { return bStartupScreenInitialized && LargeFont.IsValid() && !PanelBrushes.IsEmpty(); }
    const FString& GetFirstLevelFilename() const { return FirstLevelFilename; }
    const FString& GetIntroMovieFilename() const { return IntroMovieFilename; }

    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
    virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
    virtual FReply OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent) override;
    virtual void Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime) override;

private:
    friend class FRedFactionMenuAudioOwnershipTest;
    friend class FRedFactionMenuArtworkTest;
    // The option pages (SRedFactionMainMenuPages.cpp).
    bool LoadPageArt(FString& OutError);
    void ShowPage(const FString& TextureName);
    void ClosePage();
    TArray<FRedFactionPageRow> BuildGamePage();
    TArray<FRedFactionPageRow> BuildVideoPage();
    TArray<FRedFactionPageRow> BuildAudioPage();
    TArray<FRedFactionPageRow> BuildControlsPage();
    TArray<FRedFactionPageRow> BuildPlayerPage();
    void ShowSavePage(bool bSave);
    int32 ChosenSaveLine() const;
    void LoadChosenSave();
    void SaveInto(const FString& Slot, const FString& Name);
    void AskToDeleteSave(bool bSave);
    void MoveWeaponPriority(int32 Way);
    void LoadCredits();
    int32 PaintCredits(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer) const;
    TArray<FRedFactionPageRow> BuildHostPage();
    TArray<FRedFactionPageRow> BuildHostAdvancedPage();
    void ShowHostPage(bool bAdvanced);
    void ChooseGameMode(ERedFactionMultiplayerHUDMode Mode);
    void RefreshSuitableLevels();
    bool ProcessPageEvent(uint16 Event);
    bool IsPageEditing() const;
    FText GetPageHint() const;
    float SettingOf(ERedFactionSetting Setting) const;
    void ChangeSetting(ERedFactionSetting Setting, float Value);
    void ReleaseLoadedRuntimeResources();
    bool LoadTextureBrush(const FString& LogicalName, FSlateBrush& OutBrush, FString& OutError);
    bool LoadFontContract(FString& OutError);
    bool LoadSoundContract(FString& OutError);
    bool LoadGameContract(FString& OutError);
    bool LoadPanelContract(FString& OutError);
    bool EnsureSoundData(FRedFactionMenuSoundDefinition& Sound, FString& OutError);
    void PlaySoundEvent(int32 EventId);
    void PlayMainMenuMusic();
    void UpdateBackgroundUvRegion();
    void ProcessInputQueue();
    void ProcessInputEvent(uint16 Event);
    TSharedRef<SWidget> BuildMainMenuLayer();
    TSharedRef<SWidget> BuildMenuButton(int32 EntryIndex);
    TSharedRef<SWidget> BuildPanelLayer();
    TSharedRef<SWidget> BuildPanelButton(int32 EntryIndex);
    TSharedRef<SWidget> BuildLocalMultiplayerForm();
    EVisibility GetLocalMultiplayerFormVisibility() const;
    bool CanConfigureLocalMultiplayer() const;
    FText GetLocalMultiplayerFormStatus() const;
    FReply SubmitLocalMultiplayerForm();
    void SubmitLocalMultiplayerText(const FText& Text, ETextCommit::Type CommitType);
    void LeaveLocalMultiplayerGame();
    TSharedRef<SWidget> BuildModalLayer();
    FReply HandleMenuButtonClicked(int32 EntryIndex);
    void HandleMenuButtonHovered(int32 EntryIndex);
    void ActivateSelectedEntry();
    void ActivateEntry(ERedFactionMainMenuEntry Entry);
    FReply HandlePanelButtonClicked(int32 EntryIndex);
    void HandlePanelButtonHovered(int32 EntryIndex);
    void ActivateSelectedPanelEntry();
    void ActivatePanelAction(ERedFactionMenuPanelAction Action);
    void RequestDeferredPanel(int32 PanelId, bool bFlagA = false, bool bFlagB = false);
    void BeginMainMenuClose(TFunction<void()>&& CompletionAction);
    void DispatchClosedMainMenuRequest();
    void ShowMenuPanel(int32 PanelId);
    void ReturnToMainMenuFromPanel();
    void EnterPanelSubpage(const FString& TextureName);
    void LeavePanelSubpage();
    void ShowModal(const FString& Title, const FString& Message, const TArray<FString>& Labels, TArray<TFunction<void()>>&& Actions);
    void CloseModal();
    TSharedRef<SWidget> BuildModalChoice(int32 ChoiceIndex);
    TSharedPtr<FRedFactionVfFont> GetModalMessageFont() const;
    FReply HandleModalChoiceClicked(int32 ChoiceIndex);
    void HandleModalChoiceHovered(int32 ChoiceIndex);
    EVisibility GetEntryVisibility(int32 EntryIndex) const;
    EVisibility GetSelectedOverlayVisibility(int32 EntryIndex) const;
    FSlateColor GetEntryTextColor(int32 EntryIndex) const;
    FMargin GetEntryPadding(int32 EntryIndex) const;
    EVisibility GetPanelBackgroundVisibility() const;
    const FSlateBrush* GetPanelBackgroundBrush() const;
    FText GetPanelTitleText() const;
    EVisibility GetPanelEntryVisibility(int32 EntryIndex) const;
    EVisibility GetPanelSelectedOverlayVisibility(int32 EntryIndex) const;
    FSlateColor GetPanelEntryTextColor(int32 EntryIndex) const;
    FMargin GetPanelEntryPadding(int32 EntryIndex) const;
    const FSlateBrush* GetPanelButtonBrush(int32 EntryIndex) const;
    // Load, Save and Server List have their button drawn in the panel picture.
    bool UsesLitPanelButton() const;
    FVector2D GetPanelButtonSize() const;
    // The highlight pictures are light on black: RF.exe adds them to the button.
    bool LoadGlowBrush(const FString& LogicalName, FSlateBrush& OutBrush, FString& OutError);
    EVisibility GetModalChoiceVisibility(int32 ChoiceIndex) const;
    FText GetModalChoiceText(int32 ChoiceIndex) const;
    FSlateColor GetModalChoiceTextColor(int32 ChoiceIndex) const;
    TOptional<FSlateRenderTransform> GetLogicalScreenRenderTransform() const;
    // Same scale in both directions, in the middle of the window.
    TOptional<FSlateRenderTransform> GetUniformScreenRenderTransform() const;

    TWeakObjectPtr<ARedFactionBrowserPlayerController> OwnerController;
    ERedFactionStartupScreen StartupScreen = ERedFactionStartupScreen::MoviePlayback;
    FRedFactionMainMenuModel MenuModel;
    FRedFactionMenuPanelModel PanelModel;
    FRedFactionMenuInputQueue InputQueue;
    FRedFactionMenuTransitionModel MenuTransition;
    FRedFactionMenuRequestState MenuRequestState;
    TArray<int32> PanelHistory;
    float MenuImageWidth = 256.0f;
    bool bPanelSubpageVisible = false;
    TFunction<void()> PendingCloseAction;
    bool bModalVisible = false;
    int32 SelectedModalChoice = 0;
    FString ModalTitle;
    FString ModalMessage;
    TArray<FString> ModalChoiceLabels;
    TArray<TFunction<void()>> ModalChoiceActions;
    FString FirstLevelFilename;
    FString MainMenuMusicFilename;
    FString IntroMovieFilename;
    bool bMainMenuMusicStarted = false;
    bool bStartupScreenInitialized = false;
    float BackgroundSourceX = 0.0f;

    FSlateBrush LegalLoadingBrush;
    FSlateBrush MovieBrush;
    FSlateBrush BackgroundBrush;
    FSlateBrush BarLeftBrush;
    FSlateBrush BarRightBrush;
    FSlateBrush TitleBrush;
    FSlateBrush PopupTopBrush;
    FSlateBrush PopupButtonsBrush;
    FSlateBrush PopupSelectedBrush;
    FSlateBrush ButtonBrush;
    FSlateBrush ButtonMoreBrush;
    FSlateBrush LitButtonSelectedBrush;
    FSlateBrush SelectedButtonBrush;
    FSlateBrush TitleBarBrush;
    FSlateBrush PanelBackgroundBrush;
    TMap<FString, FSlateBrush> PanelBrushes;
    TArray<TStrongObjectPtr<UTexture2D>> LoadedTextures;
    TMap<int32, FRedFactionMenuSoundDefinition> SoundsByEvent;
    TWeakObjectPtr<URedFactionInstallSubsystem> SoundContractSource;
    uint64 SoundContractSourceGeneration = 0;
    TWeakObjectPtr<URedFactionInstallSubsystem> GameContractSource;
    uint64 GameContractSourceGeneration = 0;
    TSharedPtr<FRedFactionVfFont> LargeFont;
    TSharedPtr<FRedFactionVfFont> MediumFont;
    TSharedPtr<FRedFactionVfFont> SmallFont;
    TArray<TStrongObjectPtr<USoundWaveProcedural>> ActiveSoundWaves;
    TStrongObjectPtr<USoundWaveProcedural> MainMenuMusicWave;
    TWeakObjectPtr<UAudioComponent> MainMenuMusicComponent;
    TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> MainMenuMusicStopSignal;
    TSharedPtr<SConstraintCanvas> MenuCanvas;
    TSharedPtr<SRedFactionMenuPage> Page;
    FRedFactionPageArt PageArt;
    bool bPageInUse = false;
    // Opened by GRAPHICS in the pause menu, so leaving it leads back there.
    bool bPageOpenedDirectly = false;
    bool bOpenVideoPage = false;
    bool bHostAdvanced = false;
    TArray<FRedFactionMenuLevel> HostLevels;
    TArray<struct FRedFactionSaveLine> SaveLines;
    FString NewSaveName;
    TArray<FString> WeaponPriority;
    TArray<FString> CreditLines;
    double CreditsStartedAt = 0.0;
    TArray<int32> SuitableHostLevels;
    ERedFactionMultiplayerHUDMode HostMode = ERedFactionMultiplayerHUDMode::Deathmatch;
    int32 HostCaptureLimit = 5;
    int32 HostBots = RedFactionRetailPlayerLimits::DefaultBots;
    int32 HostBotsWhenOn = RedFactionRetailPlayerLimits::DefaultBots;
    bool bHostOnNetwork = true;
    TSharedPtr<SWidget> LocalMultiplayerForm;
    TSharedPtr<SEditableTextBox> LocalMultiplayerAddressInput;
    TArray<TSharedPtr<int32>> LocalMultiplayerPlayerLimitOptions;
    TSharedPtr<int32> LocalMultiplayerPlayerLimit;
    TArray<TSharedPtr<int32>> LocalMultiplayerFragLimitOptions;
    TSharedPtr<int32> LocalMultiplayerFragLimit;
    TArray<TSharedPtr<int32>> LocalMultiplayerTimeLimitOptions;
    TSharedPtr<int32> LocalMultiplayerTimeLimit;
    TArray<TSharedPtr<ERedFactionMultiplayerBotSkill>> LocalMultiplayerBotSkillOptions;
    TSharedPtr<ERedFactionMultiplayerBotSkill> LocalMultiplayerBotSkill;
    FString LocalMultiplayerMap = TEXT("dm01.rfl");
    FString LocalMultiplayerAddress;
    FString LocalMultiplayerPlayerName = TEXT("Player");
    FString LocalMultiplayerPort = TEXT("7755");
    FString LocalMultiplayerFormError;
};
