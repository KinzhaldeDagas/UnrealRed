#include "RedFactionBrowserPlayerController.h"
#include "RedFactionCaptureTheFlag.h"
#include "RedFactionBrowserGameMode.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

bool ARedFactionBrowserPlayerController::CanChangeDevGameMode() const
{
    const auto* World = GetWorld();
    const auto* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    if (!World || !IsLocalPlayerController() || !HasAuthority() || !Session || Session->IsBusy() ||
        !ResolveGameplayImportedLevelActor()) return false;
    const auto* State = World->GetGameState<ARedFactionMultiplayerGameState>();
    if (State && State->IsLocalMultiplayerSession())
        return Session->IsHosting() && Session->IsHostInstallSourceCurrent() &&
            State->GetLocalMultiplayerMatchState().Phase != ERedFactionLocalMultiplayerMatchPhase::Loading;
    return !Session->IsSessionActive() && World->GetNetMode() == NM_Standalone;
}

ERedFactionMultiplayerHUDMode ARedFactionBrowserPlayerController::GetDevGameMode() const
{
    const auto* State = GetWorld() ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    return State && State->IsLocalMultiplayerSession()
        ? State->GetRetailHUDPresentation().Mode : ERedFactionMultiplayerHUDMode::Disabled;
}

bool ARedFactionBrowserPlayerController::SetDevGameMode(
    const ERedFactionMultiplayerHUDMode Mode, FString& OutError)
{
    OutError.Reset();
    if (!CanChangeDevGameMode())
    {
        OutError = TEXT("Load a level and wait for it to finish. In LAN games only the host can change modes.");
        return false;
    }
    if (!URedFactionLocalMultiplayerSubsystem::IsSupportedMatchMode(Mode))
    {
        OutError = TEXT("Select Free Play, Deathmatch, Team Deathmatch or Capture the Flag.");
        return false;
    }
    if (Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag &&
        !ARedFactionCaptureTheFlagMatch::IsSupportedLevel(ResolveGameplayImportedLevelActor(), OutError)) return false;
    auto* Session = GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>();
    if (Session->IsSessionActive())
    {
        Session->SetHostCaptureLimit(GetDevCaptureLimit());
        auto* Game = GetWorld()->GetAuthGameMode<ARedFactionBrowserGameMode>();
        return Game && Game->RestartDeveloperMatch(this, Mode, OutError);
    }
    if (Mode == ERedFactionMultiplayerHUDMode::Disabled) return RestartDevGame(OutError);
    const auto* Level = ResolveGameplayImportedLevelActor();
    FRedFactionLocalMultiplayerHostOptions Options;
    Options.LogicalLevelFileName = Level->ImportedLevel.LogicalFileName;
    Options.PlayerName = PlayerState ? PlayerState->GetPlayerName() : TEXT("Player");
    if (Options.PlayerName.IsEmpty()) Options.PlayerName = TEXT("Player");
    Options.MatchMode = Mode;
    Options.bOfflinePractice = true;
    Options.BotCount = GetDevBotCount();
    Options.CaptureLimit = GetDevCaptureLimit();
    // Preflight uses the authored multiplayer respawns; campaign maps are
    // retained on failure instead of fabricating multiplayer spawn locations.
    return Session->HostGame(Options, OutError);
}

bool ARedFactionBrowserPlayerController::RestartDevGame(FString& OutError)
{
    OutError.Reset();
    if (!CanChangeDevGameMode())
    {
        OutError = TEXT("Load a level and wait for it to finish. In LAN games only the host can restart.");
        return false;
    }
    if (GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>()->IsSessionActive())
        return SetDevGameMode(GetDevGameMode(), OutError);

    const FString LevelName = ResolveGameplayImportedLevelActor()->ImportedLevel.LogicalFileName;
    if (!LoadLevelPreview(LevelName, OutError)) return false;
    // Replace health, inventory, movement, and corpse ownership as well as the
    // imported level. Keep the previous level alive until the import succeeds.
    RetireLocalMultiplayerRoundBodies();
    if (!MovePawnToImportedLevelSpawn(Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get())))
    {
        OutError = TEXT("The level reloaded but a fresh player could not be placed at its authored start.");
        return false;
    }
    if (auto* State = GetWorld()->GetGameState<ARedFactionMultiplayerGameState>())
    {
        State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::Disabled);
        State->ClearRetailMissionCountdown();
    }
    return true;
}

void ARedFactionBrowserPlayerController::RFGameMode(const int32 Mode)
{
    FString Error;
    if (Mode < 0 || Mode > 3)
    {
        DevGameModeStatus = TEXT("0 = Free Play, 1 = Deathmatch, 2 = Team Deathmatch, 3 = Capture the Flag.");
        return;
    }
    ERedFactionMultiplayerHUDMode Selection = ERedFactionMultiplayerHUDMode::CaptureTheFlag;
    if (Mode == 0) Selection = ERedFactionMultiplayerHUDMode::Disabled;
    if (Mode == 1) Selection = ERedFactionMultiplayerHUDMode::Deathmatch;
    if (Mode == 2) Selection = ERedFactionMultiplayerHUDMode::TeamDeathmatch;
    DevGameModeStatus = SetDevGameMode(Selection, Error) ? TEXT("Restarting level with selected mode…") : Error;
}

void ARedFactionBrowserPlayerController::RFRestartGame()
{
    FString Error;
    DevGameModeStatus = RestartDevGame(Error) ? TEXT("Restarting round and level…") : Error;
}

int32 ARedFactionBrowserPlayerController::GetDevBotCount() const
{
    if (DevBotCountOverride.IsSet()) return DevBotCountOverride.GetValue();
    const auto* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    return Session && Session->IsSessionActive() ? Session->GetHostOptions().BotCount : RedFactionRetailPlayerLimits::DefaultBots;
}

int32 ARedFactionBrowserPlayerController::GetDevCaptureLimit() const
{
    if (DevCaptureLimitOverride.IsSet()) return DevCaptureLimitOverride.GetValue();
    const auto* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    return Session && Session->IsSessionActive() ? Session->GetHostOptions().CaptureLimit
        : FRedFactionLocalMultiplayerHostOptions().CaptureLimit;
}

void ARedFactionBrowserPlayerController::RFBotCount(int32 Count)
{
    if (Count < 0) { DevGameModeStatus = TEXT("Bot count must be zero or greater."); return; }
    DevBotCountOverride = Count;
    ApplyDevBotCount();
}

void ARedFactionBrowserPlayerController::ApplyDevBotCount()
{
    FString Error;
    if (!CanChangeDevGameMode()) { DevGameModeStatus = TEXT("Wait for the level; only the host can set bots."); return; }
    auto* Session = GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>();
    if (!Session->IsSessionActive())
    { DevGameModeStatus = TEXT("Bot count selected. Enable a match mode to start bots."); return; }
    if (!Session->SetHostBotCount(GetDevBotCount(), Error) || !RestartDevGame(Error))
    { DevGameModeStatus = Error; return; }
    DevGameModeStatus = TEXT("Restarting round with selected bot count…");
    DevBotCountOverride.Reset();
}

TSharedRef<SWidget> ARedFactionBrowserPlayerController::BuildDevGameModeControls()
{
    auto Modes = SNew(SVerticalBox);
    Modes->AddSlot().AutoHeight()
    [ SNew(STextBlock).Text(FText::FromString(TEXT("Game Modes"))) ];
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [ SNew(STextBlock).Text(FText::FromString(TEXT("Bots (0 = none; no gameplay cap)"))) ];
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [
        SNew(SSpinBox<int32>).MinValue(0).MaxValue(TOptional<int32>())
        .MinSliderValue(0).MaxSliderValue(TOptional<int32>())
        .Value_Lambda([this]() { return GetDevBotCount(); })
        .OnValueChanged_Lambda([this](int32 Count) { DevBotCountOverride = FMath::Max(0, Count); })
        .IsEnabled_Lambda([this]() { return CanChangeDevGameMode(); })
    ];
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [
        SNew(SButton).Text(FText::FromString(TEXT("Apply Bot Count / Restart Round")))
        .IsEnabled_Lambda([this]() { return CanChangeDevGameMode(); })
        .OnClicked_Lambda([this]() { ApplyDevBotCount(); return FReply::Handled(); })
    ];
    const auto AddToggle = [this, &Modes](const TCHAR* Label, ERedFactionMultiplayerHUDMode Mode)
    {
        Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
        [
            SNew(SCheckBox)
            .IsEnabled_Lambda([this]() { return CanChangeDevGameMode(); })
            .IsChecked_Lambda([this, Mode]()
            { return GetDevGameMode() == Mode ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
            .OnCheckStateChanged_Lambda([this, Mode](ECheckBoxState NewState)
            {
                if (Mode == ERedFactionMultiplayerHUDMode::Disabled && NewState != ECheckBoxState::Checked) return;
                // Modes are mutually exclusive. Unchecking an active mode
                // turns scoring/timers off and restarts in unscored Free Play.
                const auto Target = NewState == ECheckBoxState::Checked ? Mode : ERedFactionMultiplayerHUDMode::Disabled;
                FString Error;
                DevGameModeStatus = SetDevGameMode(Target, Error) ? TEXT("Restarting level with selected mode…") : Error;
            })
            [ SNew(STextBlock).Text(FText::FromString(Label)) ]
        ];
    };
    AddToggle(TEXT("Off / Free Play"), ERedFactionMultiplayerHUDMode::Disabled);
    AddToggle(TEXT("Deathmatch"), ERedFactionMultiplayerHUDMode::Deathmatch);
    AddToggle(TEXT("Team Deathmatch"), ERedFactionMultiplayerHUDMode::TeamDeathmatch);
    AddToggle(TEXT("Capture the Flag (ctf01 to ctf07)"), ERedFactionMultiplayerHUDMode::CaptureTheFlag);
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [ SNew(STextBlock).Text(FText::FromString(TEXT("Captures to win (from the next round on)"))) ];
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [
        SNew(SSpinBox<int32>).MinValue(1).MaxValue(URedFactionLocalMultiplayerSubsystem::MaximumCaptureLimit)
        .MinSliderValue(1).MaxSliderValue(20)
        .Value_Lambda([this]() { return GetDevCaptureLimit(); })
        .OnValueChanged_Lambda([this](int32 Count)
        {
            DevCaptureLimitOverride = Count;
            GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>()->SetHostCaptureLimit(Count);
        })
        .IsEnabled_Lambda([this]() { return CanChangeDevGameMode(); })
    ];
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [
        SNew(STextBlock).AutoWrapText(true)
        .Text(FText::FromString(TEXT("Changing mode immediately restarts this level. Match modes require a multiplayer RFL. Offline matches use the selected bot count; LAN players are preserved. Off disables scoring and the round timer. Capture the Flag needs a level with flags.")))
    ];
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [
        SNew(SButton).Text(FText::FromString(TEXT("Restart Round / Level")))
        .IsEnabled_Lambda([this]() { return CanChangeDevGameMode(); })
        .OnClicked_Lambda([this]() { RFRestartGame(); return FReply::Handled(); })
    ];
    Modes->AddSlot().AutoHeight().Padding(0.0f, 4.0f)
    [
        SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
        {
            if (!DevGameModeStatus.IsEmpty() && !CanChangeDevGameMode()) return FText::FromString(DevGameModeStatus);
            if (!DevGameModeStatus.IsEmpty() && !DevGameModeStatus.StartsWith(TEXT("Restarting"))) return FText::FromString(DevGameModeStatus);
            return FText::FromString(CanChangeDevGameMode() ? TEXT("Ready. Select a mode or restart the current round.")
                : TEXT("Waiting for a loaded level. LAN clients use the host's rules."));
        })
    ];
    return Modes;
}
