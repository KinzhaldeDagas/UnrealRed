#pragma once

#include "CoreMinimal.h"

class ARedFactionBrowserPlayerController;
class USoundClass;
class UWorld;

enum class ERedFactionSetting : uint8
{
    // Kept here.
    MouseSpeed, InvertLook, PadSpeed, PadVibration, PadStepTurnInVR,
    EffectsVolume, MusicVolume, MessagesVolume, UnrealBrightness,
    // Kept by the systems they belong to; saved here.
    Look, PBR, RealSky, Clouds, DayCycle, UnrealAudio, FrameRate, PictureLines, Shadows, OriginalGamma,
    Dismemberment, GlassPhysics, AI, GeoRegionDamage,
    // 0 easy to 3 insane, as in the original.
    Difficulty, ShowWeapon, AutoswitchWeapons, AutoswitchExplosives,
    UnrealAnimation, MuzzleBlast, Count
};

enum class ERedFactionSoundGroup : uint8 { Effects, Music, Messages };

// What the pause menu can change. A choice is written to the user's own
// settings file when it is made, and read back when the next game starts. The
// command line wins over it, and the editor and the tests never read it.
class UNREALRED_API FRedFactionGameSettings
{
public:
    static float Get(ERedFactionSetting Setting);
    static void Set(ERedFactionSetting Setting, float Value);
    static bool IsOn(const ERedFactionSetting Setting) { return Get(Setting) > 0.5f; }
    static float Limit(ERedFactionSetting Setting, float Value);
    static float DefaultOf(ERedFactionSetting Setting);
    // Those that are only read when the game starts. The Dev menu still
    // changes them at once.
    static bool NeedsRestart(ERedFactionSetting Setting);
    static void SetForNextStart(ERedFactionSetting Setting, float Value, float Running);
    static TOptional<float> GetForNextStart(ERedFactionSetting Setting);
    static bool IsRestartPending();
    static TOptional<float> GetSaved(ERedFactionSetting Setting);
    static void Forget(TConstArrayView<ERedFactionSetting> Settings);

    // The player's own order of preference, best first; empty is the original's.
    static const TArray<FString>& GetWeaponOrder();
    static void SetWeaponOrder(const TArray<FString>& Order);

    // Once per game, after the systems have read the command line.
    static void ApplySaved(ARedFactionBrowserPlayerController& Controller);
    static bool IsSetByCommandLine(ERedFactionSetting Setting, const TCHAR* CommandLine);

    // Sounds, music and messages each have a volume, as on the original page.
    static USoundClass* GetSoundClass(ERedFactionSoundGroup Group);
    static ERedFactionSoundGroup ResolveSoundGroup(const FString& ArchivePath);
    // The Unreal look's own brightness; the original one has its gamma.
    static void ApplyUnrealBrightness(bool bUnrealLook);
    static void ApplyVolumes(UWorld* World, USoundClass* ExtraEffects = nullptr);
};
