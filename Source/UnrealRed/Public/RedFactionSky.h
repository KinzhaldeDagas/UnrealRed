#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionSky.generated.h"

class ASkyAtmosphere;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class UVolumetricCloudComponent;
struct FRedFactionMeshSection;

/** What a level's painted sky shows, and so how its real sky starts out. */
enum class ERedFactionSkyKind : uint8
{
    None,
    MarsDay,
    MarsDusk,
    MarsMorning,
    MarsNight,
    Space
};

/** Where sun and moon stand and how much light they give at one moment. */
struct UNREALRED_API FRedFactionSkyMoment
{
    float Hour = 12.0f;
    FVector ToSun = FVector::UpVector;
    FVector ToMoon = -FVector::UpVector;
    // The one light that shines on the level: the sun, or at night the moon.
    FVector ToLight = FVector::UpVector;
    bool bMoonlight = false;
    float LightScale = 1.0f;
    float AmbientScale = 1.0f;
    // The same light on air, clouds and walls.
    float Illuminance = 0.0f;
    // What stays of the light RF painted on outdoor walls: lamps and bounce.
    float PaintedShare = 1.0f;
    float Stars = 0.0f;
    float Dusk = 0.0f;
    float Daylight = 1.0f;
    FLinearColor LightTint = FLinearColor::White;
};

struct UNREALRED_API FRedFactionSky
{
    static bool IsPaintedSkyTexture(const FString& TextureName);
    static ERedFactionSkyKind ResolveKind(const TArray<FRedFactionMeshSection>& PaintedSky);
    /** Where rock meets open sky, as centres and radii of puffs of dust. */
    static TArray<FVector4> ResolveRim(const TArray<FRedFactionMeshSection>& Sections);
    /** Rooms open enough to the sky to be lit by it. A skylight is not enough. */
    static TSet<int32> ResolveOutdoorRooms(const TArray<FRedFactionMeshSection>& Sections);
    /** Smaller turns of the sun cannot be seen but would redo the shadows. */
    static constexpr double SmallestTurnDegrees = 0.1;
    static float StartHour(ERedFactionSkyKind Kind);
    static FRedFactionSkyMoment Resolve(ERedFactionSkyKind Kind, float Hour);

    // Settings, shown in the Dev menu; they last until the game is closed.
    static bool IsEnabled();
    static void SetEnabled(bool bEnabled);
    static bool IsCycleEnabled();
    static void SetCycleEnabled(bool bEnabled);
    static bool AreCloudsEnabled();
    static void SetCloudsEnabled(bool bEnabled);
    static float DayMinutes();
    static void SetDayMinutes(float Minutes);
    /** Hours the player moved the clock on from where the level starts. */
    static float ClockShift();
    static void SetClockShift(float Hours);
    static void ResetFromCommandLine();
};

/**
 * Sun, moon, stars, air and clouds of an outdoor level in the Unreal look.
 * The level's own directional light is its sun, so walls and sky share one light.
 */
UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionSkyActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionSkyActor();

    bool Configure(ERedFactionSkyKind InKind, ASkyAtmosphere* InAtmosphere, double GroundHeight);
    void Present(const FRedFactionSkyMoment& Moment, const FVector& ViewLocation, const FQuat& StarRotation, bool bSeen);
    /** Dust that softens the line between rock and sky. */
    void SetRim(const TArray<FVector4>& Points);

    UPROPERTY(VisibleAnywhere, Category="Red Faction")
    TObjectPtr<UStaticMeshComponent> Dome;

    UPROPERTY(VisibleAnywhere, Category="Red Faction")
    TObjectPtr<UVolumetricCloudComponent> Clouds;

    UPROPERTY(VisibleAnywhere, Category="Red Faction")
    TObjectPtr<UInstancedStaticMeshComponent> RimDust;

private:
    void PresentRimDust(const FRedFactionSkyMoment& Moment, bool bSeen);

    ERedFactionSkyKind Kind = ERedFactionSkyKind::None;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> DomeMaterial;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> CloudMaterial;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> RimMaterial;
};
