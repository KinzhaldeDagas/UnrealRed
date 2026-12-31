#pragma once

#include "CoreMinimal.h"
#include "RedFactionGlowQuads.h"
#include "RedFactionImportTypes.h"
#include "RedFactionLampHalo.h"
#include "RedFactionMuzzleBlast.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionCombatLight.generated.h"

class ARedFactionBrowserCharacter;
class UPointLightComponent;

/** What a weapon of weapons.tbl shows at its muzzle. Lengths are in metres. */
struct FRedFactionMuzzleFlashDefinition
{
    FString Texture;
    float Radius = 0.0f;
    FString AltTexture;
    float AltRadius = 0.0f;
    // An entry of the #Glares list in effects.tbl, for everybody else's gun.
    FString Halo;
    bool bFixedRoll = false;
    float LightInnerRadius = 0.0f;
    float LightOuterRadius = 0.0f;
    FLinearColor LightColor = FLinearColor::White;

    static void ParseWeapons(const FRedFactionTableDocument& Weapons, TMap<FString, FRedFactionMuzzleFlashDefinition>& OutFlashes);
    // $Primary Muzzle Glare Name of machines whose gun is part of the body.
    static void ParseEntities(const FRedFactionTableDocument& Entities, TMap<FString, FString>& OutHalos);
};

/** Where a character's gun flashes right now. */
struct FRedFactionMuzzlePose
{
    FString WeaponName;
    FString EntityClassName;
    FVector Location = FVector::ZeroVector;
    FVector Direction = FVector::ForwardVector;
    bool bFirstPerson = false;
    // The gun itself is out of sight, for example behind a scope.
    bool bGunHidden = false;
};

/** One light asked for during a frame. */
struct FRedFactionCombatLightRequest
{
    FVector Location = FVector::ZeroVector;
    FLinearColor Color = FLinearColor::White;
    float RadiusCentimeters = 0.0f;
    float Intensity = 0.0f;
    float Fog = 0.0f;
};

/**
 * Muzzle flashes, and the light that gunfire, explosions and flames throw on
 * their surroundings, in the Unreal look. A few movable lights are shared by
 * whatever shines brightest near the camera. Local and cosmetic.
 */
UCLASS()
class URedFactionCombatLightSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumLights = 6;
    // Only the strongest may cast shadows; they are what keeps an explosion
    // from lighting the next room.
    static constexpr int32 MaximumShadowedLights = 2;
    static constexpr float DrawDistanceCentimeters = 6000.0f;
    // rf_entity_fire_weapon arms the flash for 50 milliseconds.
    static constexpr double FlashSeconds = 0.05;

    static URedFactionCombatLightSubsystem* Find(const UObject* WorldContext);

    void AddMuzzleFlash(ARedFactionBrowserCharacter& Shooter, bool bAltFire);
    // Good until the next frame is lit.
    void Request(const FRedFactionCombatLightRequest& Light);
    // The colour of the light a glowing picture gives off, one at its brightest channel times its mean brightness.
    FLinearColor GetGlow(const FString& Texture);

    // Joins neighbours, then keeps the lights that matter most from View.
    static void Select(TArray<FRedFactionCombatLightRequest>& Lights, const FVector& View);

    int32 NumFlashes() const { return Flashes.Num(); }
    int32 NumLit() const { return LitCount; }
    const FRedFactionMuzzleBlast& GetBlast() const { return Blast; }

    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    struct FFlash
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Shooter;
        double StartSeconds = 0.0;
        bool bAltFire = false;
        bool bDrawn = false;
        uint32 Seed = 0;
    };
    // A barrel that was fired a lot goes on smoking for a moment.
    struct FBarrel
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Shooter;
        FString WeaponName;
        double LastShotSeconds = 0.0;
        double NextWispSeconds = 0.0;
        float Heat = 0.0f;
    };

    bool LoadTables();
    void DrawFlash(FFlash& Flash, double Age, const FVector& Eye, const FRotator& View, float HalfView,
        FRedFactionGlowQuads::FBatches& Hidden, FRedFactionGlowQuads::FBatches& OnTop);
    void DrawBlast(FFlash& Flash, double Age, const FVector& Eye, const FRedFactionMuzzlePose& Pose,
        const FRedFactionMuzzleFlashDefinition& Definition, const FRedFactionBlastStyle& Style);
    void SmokeBarrels(double Now, float DeltaTime, const FVector& Eye);
    void UpdateLights(const FVector& Eye);
    void TurnOff();

    TMap<FString, FRedFactionMuzzleFlashDefinition> Definitions;
    TMap<FString, FRedFactionLampHaloDefinition> Halos;
    TMap<FString, FString> EntityHalos;
    TMap<FString, FLinearColor> Glows;
    TArray<FFlash> Flashes;
    TArray<FRedFactionCombatLightRequest> Requests;
    TArray<TWeakObjectPtr<UPointLightComponent>> Lights;
    TWeakObjectPtr<AActor> Holder;
    FRedFactionGlowQuads Quads;
    FRedFactionMuzzleBlast Blast;
    TArray<FBarrel> Barrels;
    uint32 ShotCount = 0;
    int32 LitCount = 0;
    bool bTablesLoaded = false;
};
