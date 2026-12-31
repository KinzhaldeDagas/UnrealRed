#include "RedFactionGameSettings.h"

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionGlassPhysics.h"
#include "RedFactionMuzzleBlast.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionSky.h"
#include "RedFactionUnrealAudio.h"
#include "Scalability.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    const TCHAR* const SettingsSection = TEXT("UnrealRed.Settings");

    struct FSettingInfo
    {
        const TCHAR* Name;
        float Default, Lowest, Highest;
        const TCHAR* CommandLine;
    };

    // In the order of ERedFactionSetting.
    const FSettingInfo Infos[] =
    {
        {TEXT("MouseSpeed"), 1.0f, 0.1f, 3.0f, nullptr},
        {TEXT("InvertLook"), 0.0f, 0.0f, 1.0f, nullptr},
        {TEXT("ControllerSpeed"), 1.0f, 0.25f, 2.5f, nullptr},
        {TEXT("ControllerVibration"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("ControllerStepTurnInVR"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("EffectsVolume"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("MusicVolume"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("MessagesVolume"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("UnrealBrightness"), 1.0f, 0.7f, 1.6f, nullptr},
        {TEXT("Look"), 1.0f, 0.0f, 1.0f, TEXT("RFGraphicsPipeline=")},
        {TEXT("PBR"), 1.0f, 0.0f, 1.0f, TEXT("RFPBR=")},
        {TEXT("RealSky"), 1.0f, 0.0f, 1.0f, TEXT("RFRealSky=")},
        {TEXT("Clouds"), 1.0f, 0.0f, 1.0f, TEXT("RFClouds=")},
        {TEXT("DayCycle"), 1.0f, 0.0f, 1.0f, TEXT("RFDayNight=")},
        {TEXT("UnrealAudio"), 1.0f, 0.0f, 1.0f, TEXT("RFUnrealAudio=")},
        {TEXT("FrameRate"), 60.0f, 0.0f, 240.0f, TEXT("RF.UnrealFrameRate")},
        {TEXT("PictureLines"), 900.0f, 0.0f, 4320.0f, TEXT("RF.UnrealPictureLines")},
        {TEXT("Shadows"), 4.0f, 0.0f, 4.0f, TEXT("sg.ShadowQuality")},
        {TEXT("OriginalGamma"), 1.0f, 0.7f, 2.2f, TEXT("RFOriginalGamma=")},
        {TEXT("Dismemberment"), 1.0f, 0.0f, 1.0f, TEXT("RFDismemberment=")},
        {TEXT("GlassPhysics"), 1.0f, 0.0f, 1.0f, TEXT("RFGlassPhysics=")},
        {TEXT("AI"), 1.0f, 0.0f, 1.0f, TEXT("RFAIPipeline=")},
        {TEXT("GeoRegionDamage"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("Difficulty"), 1.0f, 0.0f, 3.0f, nullptr},
        {TEXT("ShowWeapon"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("AutoswitchWeapons"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("AutoswitchExplosives"), 1.0f, 0.0f, 1.0f, nullptr},
        {TEXT("UnrealAnimation"), 1.0f, 0.0f, 1.0f, TEXT("RFUnrealAnimation=")},
        {TEXT("MuzzleFlash"), 1.0f, 0.0f, 1.0f, TEXT("RFMuzzleFlash=")},
    };
    static_assert(UE_ARRAY_COUNT(Infos) == static_cast<int32>(ERedFactionSetting::Count));

    const FSettingInfo& InfoOf(const ERedFactionSetting Setting) { return Infos[static_cast<int32>(Setting)]; }

    // A test or the editor neither reads nor writes the user's choices.
    bool MayUseFile() { return !GIsEditor && !GIsAutomationTesting && GConfig; }

    TMap<ERedFactionSetting, float> Values;
    TMap<ERedFactionSetting, float> NextStart;
    TArray<FString> WeaponOrder;
    bool bWeaponOrderRead = false;

    TStrongObjectPtr<USoundClass> MusicClass, MessagesClass;
    TStrongObjectPtr<USoundMix> VolumeMix;
    // The guns of the Unreal sound have a class of their own.
    TWeakObjectPtr<USoundClass> GunClass;
}

float FRedFactionGameSettings::DefaultOf(const ERedFactionSetting Setting) { return InfoOf(Setting).Default; }

float FRedFactionGameSettings::Limit(const ERedFactionSetting Setting, const float Value)
{
    const FSettingInfo& Info = InfoOf(Setting);
    return FMath::IsFinite(Value) ? FMath::Clamp(Value, Info.Lowest, Info.Highest) : Info.Default;
}

TOptional<float> FRedFactionGameSettings::GetSaved(const ERedFactionSetting Setting)
{
    float Value = 0.0f;
    if (MayUseFile() && GConfig->GetFloat(SettingsSection, InfoOf(Setting).Name, Value, GGameUserSettingsIni))
        return Limit(Setting, Value);
    return {};
}

float FRedFactionGameSettings::Get(const ERedFactionSetting Setting)
{
    if (const float* Value = Values.Find(Setting)) return *Value;
    return Values.Add(Setting, GetSaved(Setting).Get(DefaultOf(Setting)));
}

void FRedFactionGameSettings::Set(const ERedFactionSetting Setting, const float Value)
{
    const float Limited = Limit(Setting, Value);
    Values.Add(Setting, Limited);
    if (!MayUseFile()) return;
    GConfig->SetFloat(SettingsSection, InfoOf(Setting).Name, Limited, GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}

const TArray<FString>& FRedFactionGameSettings::GetWeaponOrder()
{
    if (!bWeaponOrderRead)
    {
        bWeaponOrderRead = true;
        FString Saved;
        if (MayUseFile() && GConfig->GetString(SettingsSection, TEXT("WeaponOrder"), Saved, GGameUserSettingsIni))
            Saved.ParseIntoArray(WeaponOrder, TEXT("|"));
    }
    return WeaponOrder;
}

void FRedFactionGameSettings::SetWeaponOrder(const TArray<FString>& Order)
{
    WeaponOrder = Order;
    bWeaponOrderRead = true;
    if (!MayUseFile()) return;
    if (Order.IsEmpty()) GConfig->RemoveKey(SettingsSection, TEXT("WeaponOrder"), GGameUserSettingsIni);
    else GConfig->SetString(SettingsSection, TEXT("WeaponOrder"), *FString::Join(Order, TEXT("|")), GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}

void FRedFactionGameSettings::Forget(const TConstArrayView<ERedFactionSetting> Settings)
{
    for (const ERedFactionSetting Setting : Settings)
    {
        Values.Remove(Setting);
        if (MayUseFile()) GConfig->RemoveKey(SettingsSection, InfoOf(Setting).Name, GGameUserSettingsIni);
    }
    if (MayUseFile()) GConfig->Flush(false, GGameUserSettingsIni);
}

bool FRedFactionGameSettings::NeedsRestart(const ERedFactionSetting Setting)
{
    // One that is given on the command line would be given again.
    return (Setting == ERedFactionSetting::Look || Setting == ERedFactionSetting::Shadows || Setting == ERedFactionSetting::UnrealAudio) &&
        !IsSetByCommandLine(Setting, FCommandLine::Get());
}

void FRedFactionGameSettings::SetForNextStart(const ERedFactionSetting Setting, const float Value, const float Running)
{
    const float Limited = Limit(Setting, Value);
    Set(Setting, Limited);
    if (FMath::IsNearlyEqual(Limited, Running, 0.01f)) NextStart.Remove(Setting);
    else NextStart.Add(Setting, Limited);
}

TOptional<float> FRedFactionGameSettings::GetForNextStart(const ERedFactionSetting Setting)
{
    const float* Value = NextStart.Find(Setting);
    return Value ? TOptional<float>(*Value) : TOptional<float>();
}

bool FRedFactionGameSettings::IsRestartPending() { return !NextStart.IsEmpty(); }

bool FRedFactionGameSettings::IsSetByCommandLine(const ERedFactionSetting Setting, const TCHAR* CommandLine)
{
    return InfoOf(Setting).CommandLine && FCString::Stristr(CommandLine, InfoOf(Setting).CommandLine) != nullptr;
}

void FRedFactionGameSettings::ApplySaved(ARedFactionBrowserPlayerController& Controller)
{
    static bool bApplied = false;
    if (!bApplied && MayUseFile())
    {
        bApplied = true;
        const auto Saved = [](const ERedFactionSetting Setting) -> TOptional<float>
        {
            return IsSetByCommandLine(Setting, FCommandLine::Get()) ? TOptional<float>() : GetSaved(Setting);
        };
        const auto SetConsole = [](const TCHAR* Name, const float Value)
        {
            if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name)) Variable->Set(Value, ECVF_SetByGameSetting);
        };
        if (const auto Look = Saved(ERedFactionSetting::Look))
            Controller.SetGraphicsPipeline(*Look > 0.5f ? ERedFactionGraphicsPipeline::Unreal : ERedFactionGraphicsPipeline::Original);
        if (auto* Graphics = Controller.GetGameInstance()
                ? Controller.GetGameInstance()->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr)
        {
            // Each look has its own default, so the choice belongs to the look it was made in.
            if (const auto PBR = Saved(ERedFactionSetting::PBR))
                if (Graphics->GetGraphicsPipeline() == ERedFactionGraphicsPipeline::Unreal) Graphics->SetPBREnabled(*PBR > 0.5f);
            if (const auto Gamma = Saved(ERedFactionSetting::OriginalGamma)) Graphics->SetOriginalGamma(*Gamma);
            if (const auto Gore = Saved(ERedFactionSetting::Dismemberment)) Graphics->SetDismembermentEnabled(*Gore > 0.5f);
        }
        if (const auto Sky = Saved(ERedFactionSetting::RealSky)) FRedFactionSky::SetEnabled(*Sky > 0.5f);
        if (const auto Clouds = Saved(ERedFactionSetting::Clouds)) FRedFactionSky::SetCloudsEnabled(*Clouds > 0.5f);
        if (const auto Cycle = Saved(ERedFactionSetting::DayCycle)) FRedFactionSky::SetCycleEnabled(*Cycle > 0.5f);
        if (const auto Audio = Saved(ERedFactionSetting::UnrealAudio)) FRedFactionUnrealAudio::SetEnabled(*Audio > 0.5f);
        if (const auto Glass = Saved(ERedFactionSetting::GlassPhysics)) URedFactionGlassPhysicsSubsystem::SetSetting(*Glass > 0.5f);
        if (const auto Flash = Saved(ERedFactionSetting::MuzzleBlast)) FRedFactionMuzzleBlast::SetEnabled(*Flash > 0.5f);
        if (const auto Kept = Saved(ERedFactionSetting::GeoRegionDamage)) Controller.SetDamageKeptToGeoRegions(*Kept > 0.5f);
        if (const auto Rate = Saved(ERedFactionSetting::FrameRate)) SetConsole(TEXT("RF.UnrealFrameRate"), *Rate);
        if (const auto Lines = Saved(ERedFactionSetting::PictureLines)) SetConsole(TEXT("RF.UnrealPictureLines"), *Lines);
        if (const auto Shadows = Saved(ERedFactionSetting::Shadows))
        {
            Scalability::FQualityLevels Levels = Scalability::GetQualityLevels();
            Levels.SetShadowQuality(FMath::RoundToInt(*Shadows));
            Scalability::SetQualityLevels(Levels);
        }
        if (const auto Difficulty = Saved(ERedFactionSetting::Difficulty)) Controller.SetMenuSetting(ERedFactionSetting::Difficulty, *Difficulty);
        if (const auto AI = Saved(ERedFactionSetting::AI))
            Controller.SetAIPipeline(*AI > 0.5f ? ERedFactionAIPipeline::Unreal : ERedFactionAIPipeline::Original);
    }
    ApplyUnrealBrightness(Controller.GetGraphicsPipeline() == ERedFactionGraphicsPipeline::Unreal);
    ApplyVolumes(Controller.GetWorld());
}

void FRedFactionGameSettings::ApplyUnrealBrightness(const bool bUnrealLook)
{
    IConsoleVariable* Gamma = IConsoleManager::Get().FindConsoleVariable(TEXT("r.TonemapperGamma"));
    if (!Gamma) return;
    const float Brightness = Get(ERedFactionSetting::UnrealBrightness);
    // Left alone in the middle, so the picture is exactly the usual one.
    if (!bUnrealLook || FMath::IsNearlyEqual(Brightness, 1.0f, 0.01f)) Gamma->Unset(ECVF_SetByCode);
    else Gamma->Set(2.2f * Brightness, ECVF_SetByCode);
}

USoundClass* FRedFactionGameSettings::GetSoundClass(const ERedFactionSoundGroup Group)
{
    if (Group == ERedFactionSoundGroup::Effects) return GetMutableDefault<USoundWaveProcedural>()->GetSoundClass();
    TStrongObjectPtr<USoundClass>& Class = Group == ERedFactionSoundGroup::Music ? MusicClass : MessagesClass;
    if (!Class)
    {
        Class.Reset(NewObject<USoundClass>(GetTransientPackage(),
            Group == ERedFactionSoundGroup::Music ? TEXT("RedFactionMusic") : TEXT("RedFactionMessages")));
        // A class made in code is unknown to the mixer until it is registered,
        // and the mixer complains about it on every frame it is heard.
        if (FAudioDeviceManager* Manager = FAudioDeviceManager::Get()) Manager->RegisterSoundClass(Class.Get());
    }
    return Class.Get();
}

ERedFactionSoundGroup FRedFactionGameSettings::ResolveSoundGroup(const FString& ArchivePath)
{
    return FPaths::GetBaseFilename(ArchivePath).StartsWith(TEXT("music"), ESearchCase::IgnoreCase)
        ? ERedFactionSoundGroup::Music : ERedFactionSoundGroup::Effects;
}

void FRedFactionGameSettings::ApplyVolumes(UWorld* World, USoundClass* ExtraEffects)
{
    FAudioDevice* Device = World ? World->GetAudioDeviceRaw() : nullptr;
    if (ExtraEffects) GunClass = ExtraEffects;
    if (!Device) return;
    const float Effects = Get(ERedFactionSetting::EffectsVolume);
    const float Music = Get(ERedFactionSetting::MusicVolume);
    const float Messages = Get(ERedFactionSetting::MessagesVolume);
    // Nothing is touched while every volume is full, as it was before.
    if (!VolumeMix && Effects >= 1.0f && Music >= 1.0f && Messages >= 1.0f) return;
    if (!VolumeMix)
    {
        VolumeMix.Reset(NewObject<USoundMix>(GetTransientPackage(), TEXT("RedFactionVolumes")));
        VolumeMix->InitialDelay = VolumeMix->FadeInTime = VolumeMix->FadeOutTime = 0.0f;
        VolumeMix->Duration = -1.0f;
    }
    // A level change can bring another device, or have cleared this one's mixes.
    const auto Apply = [Device](USoundClass* Class, const float Volume)
    {
        if (!Class) return;
        Device->RegisterSoundClass(Class);
        Device->SetSoundMixClassOverride(VolumeMix.Get(), Class, Volume, 1.0f, 0.05f, false);
    };
    Device->PopSoundMixModifier(VolumeMix.Get());
    Device->PushSoundMixModifier(VolumeMix.Get());
    Apply(GetSoundClass(ERedFactionSoundGroup::Effects), Effects);
    Apply(GetSoundClass(ERedFactionSoundGroup::Music), Music);
    Apply(GetSoundClass(ERedFactionSoundGroup::Messages), Messages);
    Apply(GunClass.Get(), Effects);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionGameSettingsTest, "UnrealRed.MainMenu.Settings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionGameSettingsTest::RunTest(const FString&)
{
    using F = FRedFactionGameSettings;
    const TMap<ERedFactionSetting, float> Before = Values;
    ON_SCOPE_EXIT { Values = Before; };
    Values.Reset();
    for (int32 Index = 0; Index < static_cast<int32>(ERedFactionSetting::Count); ++Index)
    {
        const auto Setting = static_cast<ERedFactionSetting>(Index);
        TestEqual(TEXT("A new game has the defaults"), F::Get(Setting), F::DefaultOf(Setting));
        TestEqual(TEXT("A default is within its own limits"), F::Limit(Setting, F::DefaultOf(Setting)), F::DefaultOf(Setting));
        TestFalse(TEXT("A test never reads the user's file"), F::GetSaved(Setting).IsSet());
    }
    F::Set(ERedFactionSetting::MouseSpeed, 50.0f);
    TestEqual(TEXT("A value is limited"), F::Get(ERedFactionSetting::MouseSpeed), 3.0f);
    F::Set(ERedFactionSetting::MouseSpeed, NAN);
    TestEqual(TEXT("A broken value becomes the default"), F::Get(ERedFactionSetting::MouseSpeed), 1.0f);
    F::Set(ERedFactionSetting::InvertLook, 1.0f);
    F::Forget({ERedFactionSetting::InvertLook});
    TestFalse(TEXT("Defaults bring the old value back"), F::IsOn(ERedFactionSetting::InvertLook));
    TestTrue(TEXT("The command line wins"), F::IsSetByCommandLine(ERedFactionSetting::Look, TEXT("-game -RFGraphicsPipeline=Original")));
    TestFalse(TEXT("Other options are left alone"), F::IsSetByCommandLine(ERedFactionSetting::PBR, TEXT("-game -RFGraphicsPipeline=Original")));
    TestTrue(TEXT("The game's music has its own volume"), F::ResolveSoundGroup(TEXT("/x/music.vpp")) == ERedFactionSoundGroup::Music);
    TestTrue(TEXT("Everything else is a sound"), F::ResolveSoundGroup(TEXT("/x/music/audio.vpp")) == ERedFactionSoundGroup::Effects);
    return !HasAnyErrors();
}
#endif
