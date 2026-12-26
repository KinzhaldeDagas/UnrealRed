#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionUnrealAudio.generated.h"

class ARedFactionImportedLevelActor;
class UAudioComponent;
class UPrimitiveComponent;
class UReverbEffect;
class USoundClass;
class USoundMix;
class USubmixEffectSubmixEQPreset;
struct FSoundAttenuationSettings;

/** The echo of a room, on the scale of the EAX presets RF's levels name. */
struct UNREALRED_API FRedFactionRoomEcho
{
    float Density = 1.0f;
    float Diffusion = 1.0f;
    float GainHF = 0.8913f;
    float DecaySeconds = 1.49f;
    float DecayHFRatio = 0.83f;
    float ReflectionsGain = 0.05f;
    float ReflectionsDelay = 0.007f;
    float LateGain = 1.2589f;
    float LateDelay = 0.011f;
};

/** How a gun differs from the one loudness RF's tables give nearly all of them. */
struct UNREALRED_API FRedFactionGunshot
{
    // Of the authored volume.
    float Loudness = 1.0f;
    // Of the authored distance, both for full loudness and for being heard at all.
    float Reach = 1.0f;
    // What a wall nearby throws back, and how much other sounds give way.
    float Force = 0.0f;
};

/** Sound of the Unreal look: rooms echo, walls muffle, distance and water dull. */
struct UNREALRED_API FRedFactionUnrealAudio
{
    // DefaultEngine.ini "RedFactionSound": only what the level is built of blocks it.
    static constexpr ECollisionChannel WallChannel = ECC_GameTraceChannel1;

    static bool IsEnabled();
    static void SetEnabled(bool bEnabled);
    static void ResetFromCommandLine();
    /** Whether sounds started right now belong to the Unreal look. */
    static bool IsActive();

    static FRedFactionRoomEcho ResolveEcho(const FString& EaxEffect);
    /** Adds walls, air and echo to a sound's retail falloff, or takes them away again. */
    static void Dress(FSoundAttenuationSettings& Settings, bool bUnreal);
    /** A sound on a wall must not start inside it, or that wall would muffle it. */
    static FVector ClearOfWall(const UObject* Context, const FVector& Location);

    /** The gun a sound file belongs to, or nothing. */
    static const FRedFactionGunshot* FindGunshot(const FString& FileName);
    static constexpr float SoundSpeed = 34300.0f;
    /** Plays the shot loaded into Voice. False leaves the retail playback to the caller. */
    static bool PlayGunshot(const AActor* Shooter, UAudioComponent* Voice, const FString& FileName,
        float Volume, float MinimumDistance, bool bLooping);

private:
    friend class URedFactionUnrealAudioSubsystem;
    static bool bActive;
};

UCLASS()
class URedFactionUnrealAudioSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    void SetActive(bool bWanted);
    void UpdateRoom(const ARedFactionImportedLevelActor* Level);
    void UpdateWater(bool bUnderwater, float DeltaTime);
    void LetWallsBlockSound();

    friend struct FRedFactionUnrealAudio;
    // A shot, or its echo, on its way to the ear.
    struct FTravellingShot
    {
        double Time = 0.0;
        FString FileName;
        FVector Location = FVector::ZeroVector;
        float Volume = 1.0f;
        float MinimumDistance = 1.0f;
        float LowPass = 0.0f;
    };
    void EchoGunshot(const AActor* Shooter, const FTravellingShot& Shot, const FRedFactionGunshot& Gun, const FVector& Ear);
    void PlayArrivedShots();
    void MakeOthersGiveWay(float Force);
    void SetOthersVolume(float Volume);

    TArray<FTravellingShot> Travelling;
    TMap<TWeakObjectPtr<const AActor>, double> NextEchoes;

    UPROPERTY(Transient)
    TObjectPtr<USoundClass> GunClass;

    UPROPERTY(Transient)
    TObjectPtr<USoundClass> OtherClass;

    UPROPERTY(Transient)
    TObjectPtr<USoundMix> GunMix;

    float OthersVolume = 1.0f;
    double OthersHushedUntil = 0.0;

    UPROPERTY(Transient)
    TMap<FString, TObjectPtr<UReverbEffect>> Echoes;

    UPROPERTY(Transient)
    TObjectPtr<USubmixEffectSubmixEQPreset> Water;

    TWeakObjectPtr<ARedFactionImportedLevelActor> CurrentLevel;
    FString CurrentEcho;
    float WaterShare = 0.0f;
    double NextRoomSeconds = 0.0;
    double NextWallSeconds = 0.0;
    bool bApplied = false;
};
