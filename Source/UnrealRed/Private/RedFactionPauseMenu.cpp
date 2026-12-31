#include "RedFactionBrowserPlayerController.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameUserSettings.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCampaign.h"
#include "RedFactionGlassPhysics.h"
#include "RedFactionMuzzleBlast.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionSky.h"
#include "RedFactionUnrealAudio.h"
#include "SRedFactionMainMenu.h"
#include "Scalability.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionPauseMenu, Log, All);

void ARedFactionBrowserPlayerController::SetGamePausedByMenu(const bool bPause)
{
    if (bPause == bGamePausedByMenu) return;
    const UWorld* World = GetWorld();
    // Nobody may stop the match of the others.
    if (bPause && (!World || World->GetNetMode() != NM_Standalone)) return;
    bGamePausedByMenu = UGameplayStatics::SetGamePaused(this, bPause) && bPause;
}

void ARedFactionBrowserPlayerController::TogglePauseMenu()
{
    // Escape first leaves what is open on top of the game.
    if (IsBrowserVisible()) { ToggleBrowser(); return; }
    if (IsDevMenuVisible()) { ToggleDevMenu(); return; }
    if (IsViewingSecurityMonitor()) { LeaveSecurityMonitor(); return; }
    if (IsRedFactionMainMenuVisible() || !HasActiveRedFactionSession()) return;
    EnsureBrowser();
    if (!MainMenuWidget.IsValid()) return;
    // A level started without the menu has not read its pictures yet.
    FString Error;
    if (!MainMenuWidget->IsMenuReady() && !MainMenuWidget->InitializeMenuFromSelectedInstall(Error))
    {
        UE_LOG(LogRedFactionPauseMenu, Warning, TEXT("The pause menu could not be read: %s"), *Error);
        return;
    }
    ReleaseAllHeldWeaponFire();
    EndRetailMultiplayerScoreboard();
    EnterRedFactionMainMenu();
    SetGamePausedByMenu(IsRedFactionMainMenuVisible());
}

float ARedFactionBrowserPlayerController::GetMenuSetting(const ERedFactionSetting Setting) const
{
    const UGameInstance* Instance = GetGameInstance();
    const auto* Graphics = Instance ? Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr;
    const auto Console = [](const TCHAR* Name, const float Otherwise)
    {
        const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
        return Variable ? Variable->GetFloat() : Otherwise;
    };
    switch (Setting)
    {
    case ERedFactionSetting::Look: return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
    case ERedFactionSetting::PBR: return URedFactionGraphicsPipelineSubsystem::IsPBREnabledFor(GraphicsPipeline);
    case ERedFactionSetting::OriginalGamma: return Graphics ? Graphics->GetOriginalGamma() : 1.0f;
    case ERedFactionSetting::Dismemberment: return URedFactionGraphicsPipelineSubsystem::IsDismembermentEnabled();
    case ERedFactionSetting::RealSky: return FRedFactionSky::IsEnabled();
    case ERedFactionSetting::Clouds: return FRedFactionSky::AreCloudsEnabled();
    case ERedFactionSetting::DayCycle: return FRedFactionSky::IsCycleEnabled();
    case ERedFactionSetting::UnrealAudio: return FRedFactionUnrealAudio::IsEnabled();
    case ERedFactionSetting::GlassPhysics: return URedFactionGlassPhysicsSubsystem::IsSettingOn();
    case ERedFactionSetting::MuzzleBlast: return FRedFactionMuzzleBlast::IsEnabled();
    case ERedFactionSetting::GeoRegionDamage: return bDamageKeptToGeoRegions;
    case ERedFactionSetting::AI: return AIPipeline == ERedFactionAIPipeline::Unreal;
    case ERedFactionSetting::FrameRate: return Console(TEXT("RF.UnrealFrameRate"), 60.0f);
    case ERedFactionSetting::PictureLines: return Console(TEXT("RF.UnrealPictureLines"), 900.0f);
    case ERedFactionSetting::Shadows: return Scalability::GetQualityLevels().ShadowQuality;
    default: return FRedFactionGameSettings::Get(Setting);
    }
}

void ARedFactionBrowserPlayerController::SetMenuSetting(const ERedFactionSetting Setting, float Value)
{
    Value = FRedFactionGameSettings::Limit(Setting, Value);
    UGameInstance* Instance = GetGameInstance();
    auto* Graphics = Instance ? Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr;
    const bool bOn = Value > 0.5f;
    const auto Console = [Value](const TCHAR* Name)
    {
        // What is chosen in the menu is meant as much as what is typed.
        if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name)) Variable->Set(Value, ECVF_SetByConsole);
    };
    switch (Setting)
    {
    case ERedFactionSetting::Look:
        SetGraphicsPipeline(bOn ? ERedFactionGraphicsPipeline::Unreal : ERedFactionGraphicsPipeline::Original);
        break;
    case ERedFactionSetting::PBR:
        if (Graphics) Graphics->SetPBREnabled(bOn);
        // The original look keeps its own default from game to game.
        if (GraphicsPipeline == ERedFactionGraphicsPipeline::Original) return;
        break;
    case ERedFactionSetting::OriginalGamma: if (Graphics) Graphics->SetOriginalGamma(Value); break;
    case ERedFactionSetting::Dismemberment: if (Graphics) Graphics->SetDismembermentEnabled(bOn); break;
    case ERedFactionSetting::RealSky: FRedFactionSky::SetEnabled(bOn); break;
    case ERedFactionSetting::Clouds: FRedFactionSky::SetCloudsEnabled(bOn); break;
    case ERedFactionSetting::DayCycle: FRedFactionSky::SetCycleEnabled(bOn); break;
    case ERedFactionSetting::UnrealAudio: FRedFactionUnrealAudio::SetEnabled(bOn); break;
    case ERedFactionSetting::GlassPhysics: URedFactionGlassPhysicsSubsystem::SetSetting(bOn); break;
    case ERedFactionSetting::MuzzleBlast: FRedFactionMuzzleBlast::SetEnabled(bOn); break;
    case ERedFactionSetting::GeoRegionDamage: SetDamageKeptToGeoRegions(bOn); break;
    case ERedFactionSetting::Difficulty:
        Value = FMath::RoundToFloat(Value);
        if (auto* Campaign = URedFactionCampaignSubsystem::Get(this)) Campaign->SetDifficulty(FMath::RoundToInt(Value));
        break;
    case ERedFactionSetting::AI: SetAIPipeline(bOn ? ERedFactionAIPipeline::Unreal : ERedFactionAIPipeline::Original); break;
    case ERedFactionSetting::FrameRate: Console(TEXT("RF.UnrealFrameRate")); break;
    case ERedFactionSetting::PictureLines: Console(TEXT("RF.UnrealPictureLines")); break;
    case ERedFactionSetting::Shadows:
    {
        Scalability::FQualityLevels Levels = Scalability::GetQualityLevels();
        Levels.SetShadowQuality(FMath::RoundToInt(Value));
        Scalability::SetQualityLevels(Levels);
        break;
    }
    default: break;
    }
    FRedFactionGameSettings::Set(Setting, Value);
    if (Setting == ERedFactionSetting::EffectsVolume || Setting == ERedFactionSetting::MusicVolume ||
        Setting == ERedFactionSetting::MessagesVolume) FRedFactionGameSettings::ApplyVolumes(GetWorld());
    if (Setting == ERedFactionSetting::UnrealBrightness) FRedFactionGameSettings::ApplyUnrealBrightness(GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal);
}
