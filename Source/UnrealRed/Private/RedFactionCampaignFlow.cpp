#include "RedFactionBrowserPlayerController.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCampaign.h"
#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "RedFactionVehicleActor.h"
#include "SRedFactionBombScreen.h"
#include "Misc/ScopeExit.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "SRedFactionMainMenu.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionCampaignFlow, Log, All);

// How the player goes through the campaign: levels that stay as they were left,
// saved games, and what happens after death.

bool ARedFactionBrowserPlayerController::IsCampaignRunning() const
{
    const auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    const auto* Level = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    return Campaign && Campaign->IsRunning() && Level && GetNetMode() == NM_Standalone &&
        !Level->ImportedLevel.LevelInfo.bMultiplayerLevel;
}

bool ARedFactionBrowserPlayerController::CanSaveCampaign(FString& OutReason) const
{
    const auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    const auto* Level = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    OutReason.Reset();
    if (!IsCampaignRunning()) OutReason = TEXT("Only a single player game can be saved.");
    else if (!Body || Body->IsCombatDead()) OutReason = TEXT("The dead cannot save.");
    else if (Body->IsMissionInactive() || CampaignRestore.IsSet() || bCampaignAutoSavePending || !Level->CanRestoreLevelMemory() ||
        bHasPendingImportedLevelTransitionRetry) OutReason = TEXT("Not now.");
    return OutReason.IsEmpty();
}

bool ARedFactionBrowserPlayerController::SaveCampaign(const FString& Slot, const FString& Name, FString& OutError)
{
    auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    const auto* Level = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    const auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!CanSaveCampaign(OutError)) return false;
    FRedFactionLevelMemory Memory;
    if (!Level->CaptureLevelMemory(Memory)) { OutError = TEXT("Not now."); return false; }
    const FString LevelFile = Memory.LevelFile;
    Campaign->Remember(MoveTemp(Memory));
    FRedFactionPlayerMemory Player;
    Body->CapturePlayerMemory(Player);
    Player.View = GetControlRotation();
    return Campaign->Save(Slot, Name.TrimStartAndEnd().IsEmpty() ? DescribeCampaignLevel() : Name, LevelFile, Player, OutError);
}

FString ARedFactionBrowserPlayerController::DescribeCampaignLevel() const
{
    const auto* Level = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    if (!Level) return FString();
    const FString Name = Level->ImportedLevel.LevelName.TrimStartAndEnd();
    const FString File = FPaths::GetBaseFilename(Level->ImportedLevel.LogicalFileName);
    return Name.IsEmpty() ? File : Name;
}

bool ARedFactionBrowserPlayerController::LoadCampaign(const FString& Slot, FString& OutError)
{
    auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    if (!Campaign || GetNetMode() != NM_Standalone) { OutError = TEXT("Leave the match first."); return false; }
    if (!Campaign->Load(Slot, OutError)) return false;
    const URedFactionCampaignSaveGame* Game = Campaign->GetRunning();
    SetMenuSetting(ERedFactionSetting::Difficulty, Game->Difficulty);

    CloseBomb();
    SetGamePausedByMenu(false);
    ResetImportedLevelTransitionRetry();
    // The dead body belongs to the game that is thrown away.
    if (auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn()); Body && Body->IsCombatDead())
    {
        UnPossess();
        Body->Destroy();
    }
    bPlayerDeathObserved = false;
    bPlayerRespawnRequestPending = false;

    CampaignArrival = FCampaignArrival();
    CampaignArrival->Location = Game->Player.Location;
    CampaignArrival->View = Game->Player.View;
    CampaignVehicle = Game->Player.Vehicle;
    CampaignVehicleLife = Game->Player.VehicleLife;
    CampaignEntry = ECampaignEntry::Load;
    const FString LevelFile = Game->Level;
    const bool bLoaded = LoadLevelPreview(LevelFile, OutError, true);
    CampaignEntry = ECampaignEntry::Fresh;
    CampaignArrival.Reset();
    if (!bLoaded) return false;
    StopStartupPresentation();
    EnterLoadedRedFactionLevel();
    return true;
}

bool ARedFactionBrowserPlayerController::TryUseVehicle(ARedFactionImportedLevelActor& Level)
{
    auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!Body || GetNetMode() != NM_Standalone) return false;
    if (Body->GetVehicle())
    {
        if ((Body->GetVehicle()->IsTurret() || Level.MayLeaveImportedVehicle()) && IsValid(Body)) Body->LeaveVehicle(false);
        return true;
    }
    FVector Eye;
    FRotator View;
    GetPlayerViewPoint(Eye, View);
    ARedFactionVehicleActor* Vehicle = Level.FindUsableVehicle(Eye, View.Vector());
    if (!Vehicle) return false;
    ReleaseAllHeldWeaponFire();
    return Level.BoardImportedVehicle(*Body, *Vehicle);
}

void ARedFactionBrowserPlayerController::PrepareCampaignTransition(const FRedFactionImportedLevelTransitionRequest& Request)
{
    CampaignArrival.Reset();
    CampaignVehicle.Reset();
    if (auto* Driver = Cast<ARedFactionBrowserCharacter>(GetPawn()); Driver && Driver->GetVehicle() && !Driver->GetVehicle()->IsTurret())
    {
        CampaignVehicle = Driver->GetVehicle()->GetVehicleClass().ClassName;
        CampaignVehicleLife = Driver->GetVehicle()->GetCurrentClutterLife();
    }
    // The vehicle itself belongs to the level that goes away.
    ON_SCOPE_EXIT
    {
        if (auto* Driver = Cast<ARedFactionBrowserCharacter>(GetPawn())) Driver->LeaveVehicle(true);
    };
    auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    const auto* Level = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    const APawn* Body = GetPawn();
    if (!Campaign || !Campaign->IsRunning() || !Level || !Body) return;
    FRedFactionLevelMemory Memory;
    if (Level->CaptureLevelMemory(Memory)) Campaign->Remember(MoveTemp(Memory));
    CampaignEntry = ECampaignEntry::Walk;
    // RF.exe 0x4FF1A0: with its flag set, the event leads to the start of the
    // next level. Otherwise the player stands as far from the event of the same
    // name there as from this one here, looking the same way.
    if (Request.RawBooleanParameter0 != 0) return;
    const auto* Event = Level->ImportedLevel.Events.FindByPredicate([&](const auto& Row) { return Row.EventUid == Request.SourceEventUid; });
    if (!Event) return;
    CampaignArrival = FCampaignArrival();
    CampaignArrival->EventName = Event->ScriptName.IsEmpty() ? Event->LegacyScriptName : Event->ScriptName;
    CampaignArrival->Location = Body->GetActorLocation() - Level->GetActorTransform().TransformPosition(Event->Position);
    CampaignArrival->View = GetControlRotation();
}

bool ARedFactionBrowserPlayerController::FindCampaignArrival(const FRedFactionLevelGeometry& Level,
    const FString& EventName, const FVector& Offset, FVector& OutLocation)
{
    const FRedFactionLevelEvent* Found = nullptr;
    const FString Own = URedFactionCampaignSubsystem::KeyOf(Level.LogicalFileName);
    for (const FRedFactionLevelEvent& Event : Level.Events)
    {
        if (Event.Kind != ERedFactionLevelEventKind::LoadLevel || EventName.IsEmpty() ||
            !(Event.ScriptName.IsEmpty() ? Event.LegacyScriptName : Event.ScriptName).Equals(EventName, ESearchCase::IgnoreCase)) continue;
        // The marker of an entrance names the level it stands in.
        const bool bMarker = URedFactionCampaignSubsystem::KeyOf(Event.RawStringParameter0) == Own;
        if (!Found || bMarker) Found = &Event;
        if (bMarker) break;
    }
    if (Found) OutLocation = Found->Position + Offset;
    return Found != nullptr;
}

void ARedFactionBrowserPlayerController::ApplyCampaignArrival(ARedFactionImportedLevelActor* Level)
{
    APawn* Body = GetPawn();
    if (!CampaignArrival.IsSet() || !Body || !Level) return;
    FVector Location = CampaignArrival->Location;
    if (!CampaignArrival->EventName.IsEmpty() &&
        !FindCampaignArrival(Level->ImportedLevel, CampaignArrival->EventName, CampaignArrival->Location, Location)) return;
    if (Location.ContainsNaN()) return;
    Body->SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
    Body->SetActorRotation(FRotator(0.0f, CampaignArrival->View.Yaw, 0.0f), ETeleportType::TeleportPhysics);
    SetControlRotation(CampaignArrival->View);
    UE_LOG(LogRedFactionCampaignFlow, Log, TEXT("Arrived in %s at %s (%s)"), *Level->ImportedLevel.LogicalFileName,
        *Location.ToCompactString(), CampaignArrival->EventName.IsEmpty() ? TEXT("saved game") : *CampaignArrival->EventName);
}

void ARedFactionBrowserPlayerController::EnterCampaignLevel(ARedFactionImportedLevelActor* Level)
{
    auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    CampaignRestore.Reset();
    bCampaignAutoSavePending = false;
    if (!Campaign || !Level) return;
    if (Level->ImportedLevel.LevelInfo.bMultiplayerLevel || GetNetMode() != NM_Standalone)
    {
        Campaign->End();
        return;
    }
    if (CampaignEntry == ECampaignEntry::Fresh)
    {
        Campaign->Begin();
        CampaignVehicle.Reset();
    }
    if (Level->bOpensFromMemory || CampaignEntry == ECampaignEntry::Load)
    {
        CampaignRestore = FCampaignRestore();
        CampaignRestore->bPlayer = CampaignEntry == ECampaignEntry::Load;
        CampaignRestore->Deadline = FPlatformTime::Seconds() + 30.0;
    }
    // Every level starts in the player's own clothes; its events change them.
    if (CampaignEntry != ECampaignEntry::Load)
        if (auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn())) Body->WearUndercover(FString(), false);
    // A loaded game is the saved one already.
    bCampaignAutoSavePending = CampaignEntry != ECampaignEntry::Load;
    CampaignSettleSeconds = 0.0f;
}

void ARedFactionBrowserPlayerController::TickCampaign(const float DeltaTime)
{
    if (!IsCampaignRunning()) return;
    auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    auto* Level = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!IsPaused()) Campaign->AddPlayedSeconds(DeltaTime);

    if (CampaignRestore.IsSet())
    {
        const bool bReady = Level->CanRestoreLevelMemory() && Body && Body->HasActorBegunPlay();
        if (!bReady && FPlatformTime::Seconds() < CampaignRestore->Deadline) return;
        const FCampaignRestore Restore = *CampaignRestore;
        CampaignRestore.Reset();
        FString Error;
        if (Restore.bPlayer && Body && !Body->RestorePlayerMemory(Campaign->GetRunning()->Player, Error))
            UE_LOG(LogRedFactionCampaignFlow, Warning, TEXT("The player could not be restored: %s"), *Error);
        if (Restore.bPlayer && Body)
        {
            const FRedFactionPlayerMemory& Saved = Campaign->GetRunning()->Player;
            Body->RestoreUndercover(Saved);
            if (auto* Globals = !Saved.UndercoverClass.IsEmpty() && GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr)
                Globals->SetNativeUndercover(Level, true);
        }
        Level->bKeepsRiddenVehicle = Restore.bPlayer;
        const FRedFactionLevelMemory* Memory = Campaign->FindLevel(Level->ImportedLevel.LogicalFileName);
        if (Memory && !Level->RestoreLevelMemory(*Memory, Error))
            UE_LOG(LogRedFactionCampaignFlow, Warning, TEXT("The level starts anew: %s"), *Error);
        return;
    }
    if (!CampaignVehicle.IsEmpty() && Level && Body && !Body->IsCombatDead() && !IsHeldAtLevelSpawn() && Level->CanRestoreLevelMemory())
    {
        const FString Name = MoveTemp(CampaignVehicle);
        CampaignVehicle.Reset();
        Level->BringImportedVehicle(*Body, Name, CampaignVehicleLife);
    }
    if (!bCampaignAutoSavePending || !Body || Body->IsCombatDead() || IsHeldAtLevelSpawn() || !Level->CanRestoreLevelMemory()) return;
    // The first moment lets the opening scripts and the floor settle.
    CampaignSettleSeconds += DeltaTime;
    if (CampaignSettleSeconds < 0.75f) return;
    bCampaignAutoSavePending = false;
    if (GIsAutomationTesting) return;
    FString Error;
    if (!SaveCampaign(URedFactionCampaignSubsystem::AutoSlot, FString::Printf(TEXT("Auto: %s"), *DescribeCampaignLevel()), Error))
        UE_LOG(LogRedFactionCampaignFlow, Warning, TEXT("No automatic save: %s"), *Error);
}

bool ARedFactionBrowserPlayerController::TryReloadAfterCampaignDeath()
{
    const auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    if (!IsCampaignRunning() || Campaign->GetLastSlot().IsEmpty()) return false;
    const FString Slot = Campaign->GetLastSlot();
    FString Error;
    if (LoadCampaign(Slot, Error)) return true;
    UE_LOG(LogRedFactionCampaignFlow, Warning, TEXT("The last game could not be loaded again: %s"), *Error);
    return false;
}

void ARedFactionBrowserPlayerController::ShowCampaignNote(const FString& Text)
{
    if (auto* Level = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get())) Level->ShowOrdinaryNote(Text, 2.5f);
}

void ARedFactionBrowserPlayerController::QuickSave()
{
    if (IsAnyMenuVisible() || !IsCampaignRunning()) return;
    FString Error;
    const bool bSaved = SaveCampaign(URedFactionCampaignSubsystem::QuickSlot, FString::Printf(TEXT("Quick: %s"), *DescribeCampaignLevel()), Error);
    ShowCampaignNote(bSaved ? FString(TEXT("Game saved")) : Error);
}

void ARedFactionBrowserPlayerController::QuickLoad()
{
    if (IsAnyMenuVisible() || !IsCampaignRunning()) return;
    FString Error;
    if (!LoadCampaign(URedFactionCampaignSubsystem::QuickSlot, Error)) ShowCampaignNote(Error);
}

// ---- The end ---------------------------------------------------------------

/** What endgame.tbl says about a lost mission, until a key is pressed. */
class SRedFactionEndgame : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SRedFactionEndgame) {}
        SLATE_ARGUMENT(FText, Text)
        SLATE_ARGUMENT(TWeakObjectPtr<ARedFactionBrowserPlayerController>, Owner)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Owner = Args._Owner;
        ShownAt = FPlatformTime::Seconds();
        ChildSlot
        [
            SNew(SBorder)
            .BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
            .BorderBackgroundColor(FLinearColor::Black)
            .HAlign(HAlign_Center)
            .VAlign(VAlign_Center)
            [
                SNew(STextBlock)
                .Text(Args._Text)
                .Justification(ETextJustify::Center)
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 22))
                .ColorAndOpacity(FLinearColor(0.86f, 0.62f, 0.28f))
            ]
        ];
    }

    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override { return Leave(); }
    virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override { return Leave(); }

private:
    FReply Leave()
    {
        // The shot that lost the mission must not skip the reason.
        if (FPlatformTime::Seconds() - ShownAt > 1.0 && Owner.IsValid()) Owner->LeaveEndgame();
        return FReply::Handled();
    }

    TWeakObjectPtr<ARedFactionBrowserPlayerController> Owner;
    double ShownAt = 0.0;
};

FString ARedFactionBrowserPlayerController::ReadEndgameText(const FString& Table, const FString& Name)
{
    TArray<FString> Lines;
    Table.ParseIntoArrayLines(Lines, false);
    FString Out;
    bool bEntry = false, bText = false;
    for (const FString& Raw : Lines)
    {
        const FString Line = Raw.TrimStartAndEnd();
        if (Line.StartsWith(TEXT("$Name:")))
        {
            if (bEntry) break;
            FString Found = Line.Mid(6).TrimStartAndEnd();
            bEntry = Found.TrimQuotes().Equals(Name, ESearchCase::IgnoreCase);
        }
        else if (bEntry && bText)
        {
            if (Line.StartsWith(TEXT("#end"))) break;
            Out += Line + TEXT("\n");
        }
        else if (bEntry && Line == TEXT("En:")) bText = true;
    }
    return Out.TrimEnd();
}

void ARedFactionBrowserPlayerController::ShowEndgame(const FString& Name)
{
    if (EndgameWidget.IsValid() || !GetWorld() || !GetWorld()->GetGameViewport()) return;
    if (Name.Equals(TEXT("call_credits"), ESearchCase::IgnoreCase))
    {
        // Won. The credits run in the menu.
        QuitFromRedFactionMainMenu(true);
        if (MainMenuWidget.IsValid()) MainMenuWidget->ShowCreditsPanel();
        return;
    }
    FString Text;
    const UGameInstance* Instance = GetGameInstance();
    auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    TArray<uint8> Bytes;
    FString Error;
    if (Install && Install->ReadVirtualFileBytes(TEXT("endgame.tbl"), Bytes, Error))
    {
        FString Table;
        for (const uint8 Letter : Bytes) Table.AppendChar(static_cast<TCHAR>(Letter));
        Text = ReadEndgameText(Table, Name);
    }
    if (Text.IsEmpty()) Text = TEXT("The mission has failed.");
    EndgameWidget = SNew(SRedFactionEndgame).Owner(this).Text(FText::FromString(Text));
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(EndgameWidget.ToSharedRef(), 5000);
    SetGamePausedByMenu(true);
    FInputModeUIOnly Mode;
    Mode.SetWidgetToFocus(EndgameWidget);
    SetInputMode(Mode);
}

void ARedFactionBrowserPlayerController::ShowBomb()
{
    if (BombWidget.IsValid() || EndgameWidget.IsValid() || !GetWorld() || !GetWorld()->GetGameViewport()) return;
    const auto* Campaign = URedFactionCampaignSubsystem::Get(this);
    ReleaseAllHeldWeaponFire();
    BombWidget = SNew(SRedFactionBombScreen).Owner(this).Difficulty(Campaign ? Campaign->GetDifficulty() : 1);
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(BombWidget.ToSharedRef(), 5000);
    SetGamePausedByMenu(true);
    FInputModeUIOnly Mode;
    Mode.SetWidgetToFocus(BombWidget);
    SetInputMode(Mode);
    SetShowMouseCursor(true);
}

void ARedFactionBrowserPlayerController::CloseBomb()
{
    if (!BombWidget.IsValid()) return;
    if (GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(BombWidget.ToSharedRef());
    BombWidget.Reset();
    SetGamePausedByMenu(false);
}

void ARedFactionBrowserPlayerController::FinishBomb(const bool bDefused)
{
    if (!BombWidget.IsValid()) return;
    CloseBomb();
    UE_LOG(LogRedFactionCampaignFlow, Log, TEXT("The bomb: %s"), bDefused ? TEXT("defused") : TEXT("exploded"));
    if (!bDefused)
    {
        UpdateInputModeForMenus();
        if (PlayerCameraManager) PlayerCameraManager->StartCameraFade(1.0f, 0.0f, 3.0f, FLinearColor::White, false, false);
        FString Error;
        if (auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn()); Body && !Body->IsCombatDead())
            Body->ApplyDecodedWeaponDamage(10000.0f, TEXT("explosive"), nullptr,
                FRedFactionDecodedDamageContext::ContinuousDamageEvent(Body->GetActorLocation()), Error);
        return;
    }
    // Won: the last film, then the credits.
    QuitFromRedFactionMainMenu(true);
    if (!MainMenuWidget.IsValid()) return;
    MainMenuWidget->StopMainMenuMusic();
    MainMenuWidget->ShowMoviePlayback();
    MainMenuWidget->SetVisibility(EVisibility::Visible);
    FString Error;
    if (!PlaySelectedInstallMovie(TEXT("data/movies/end.bik"), ERedFactionMoviePurpose::CampaignEnd, Error))
        HandleMoviePlaybackFailureForPurpose(ERedFactionMoviePurpose::CampaignEnd, Error);
    UpdateInputModeForMenus();
    FocusRedFactionRuntimeWidget();
}

void ARedFactionBrowserPlayerController::LeaveEndgame()
{
    if (!EndgameWidget.IsValid()) return;
    if (GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(EndgameWidget.ToSharedRef());
    EndgameWidget.Reset();
    SetGamePausedByMenu(false);
    if (!TryReloadAfterCampaignDeath()) QuitFromRedFactionMainMenu(true);
    UpdateInputModeForMenus();
}
