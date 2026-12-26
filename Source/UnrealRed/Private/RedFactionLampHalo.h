#pragma once

#include "CoreMinimal.h"
#include "RedFactionGlowQuads.h"
#include "RedFactionImportTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionLampHalo.generated.h"

class APlayerController;
class ARedFactionImportedMeshActor;

struct FRedFactionLevelLight;
struct FRedFactionMeshSection;

// True for wall and model textures that show a lit lamp.
bool IsRedFactionLampTextureName(const FString& TextureName);

/** One entry of the #Glares list in effects.tbl. Lengths are in metres. */
struct FRedFactionLampHaloDefinition
{
    FString Name;
    FString CoronaTexture;
    float HalfConeDegrees = 0.0f;
    float Intensity = 0.0f;
    float DistanceFactor = 0.0f;
    float RadiusScale = 0.0f;
    float DiminishDistance = 0.0f;
    FString BeamTexture;
    float BeamHeight = 0.0f;
    float BeamLength = 0.0f;

    // The formulas of rf_glare_update_fade_and_render_corona and
    // rf_glare_render_runtime_volumetric_beam. The angle lies between the
    // lamp's direction and the way to the camera; centring is 1 in the middle
    // of the view and 0 at its edge.
    float CoronaOpacity(float DistanceMetres, float AngleDegrees, float Centring) const;
    float CoronaRadiusMetres(float DistanceMetres, float AngleDegrees, float Centring) const;
    float BeamOpacity(float AngleDegrees) const;
    // rf_glare_render_definition_beam_and_corona: a muzzle flash keeps its size at any distance.
    float FlashRadiusMetres(float AngleDegrees, float Centring) const;

    static void ParseEffects(const FRedFactionTableDocument& Effects, TMap<FString, FRedFactionLampHaloDefinition>& OutHalos);
};

/** Which halo a clutter class shows, by skin when the skin has its own. */
struct FRedFactionLampHaloClass
{
    FString Halo;
    TArray<FString> SkinHalos;

    const FString& Select(int32 SkinIndex) const;
    static void ParseClutter(const FRedFactionTableDocument& Clutter, TMap<FString, FRedFactionLampHaloClass>& OutClasses);
};

/** A lamp that is only painted on a wall, a ceiling or a model. */
struct FRedFactionSurfaceLamp
{
    FVector Center = FVector::ZeroVector;
    FVector Normal = FVector::DownVector;
    FLinearColor Color = FLinearColor::White;
    float RadiusCentimeters = 0.0f;

    // Joins the lamp faces of a level into lamps, each in the colour of the
    // light that belongs to it.
    static TArray<FRedFactionSurfaceLamp> Find(
        const TArray<FRedFactionMeshSection>& Sections, const TArray<FRedFactionLevelLight>& Lights,
        const FTransform& Frame = FTransform::Identity);
};

/** Draws the halos and light cones of Red Faction's lamps in the Unreal look. */
UCLASS()
class URedFactionLampHaloSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static constexpr float DrawDistanceMetres = 120.0f;

    // Registers the corona_1..N points of a placed lamp.
    void AddLamp(ARedFactionImportedMeshActor& Lamp, const FString& ClassName, const FRedFactionMeshAsset& Mesh);
    // Replaces the lamps painted on the level itself. Positions are relative to Level.
    void SetSurfaceLamps(const AActor& Level, TArray<FRedFactionSurfaceLamp> InLamps);
    // The same for a placed lamp model that has no halo of its own.
    void AddModelSurfaceLamps(ARedFactionImportedMeshActor& Model, const FString& ClassName, const FRedFactionMeshAsset& Mesh,
        const TArray<FRedFactionLevelLight>& Lights);
    int32 NumSurfaceLamps() const { return SurfaceLamps.Num(); }
    int32 NumLamps() const { return Lamps.Num(); }
    int32 NumVisible() const { return VisibleCount; }

    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual void Deinitialize() override;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    struct FLamp
    {
        TWeakObjectPtr<ARedFactionImportedMeshActor> Actor;
        FString ClassName;
        FString MeshName;
        FVector Point = FVector::ZeroVector;
        FVector Direction = FVector::DownVector;
        float Opacity = 0.0f;
        float Radius = 0.0f;
        bool bSeen = false;
    };
    struct FSurfaceLamp : FRedFactionSurfaceLamp
    {
        TWeakObjectPtr<ARedFactionImportedMeshActor> Model;
        bool bOnModel = false;
        float Opacity = 0.0f;
        bool bSeen = false;
    };
    void AddSurfaceGlows(const APlayerController& Player, const FVector& Eye, const FRotator& View, float Follow,
        FRedFactionGlowQuads::FBatches& Glows);
    bool LoadTables();
    void HideAll();

    TMap<FString, FRedFactionLampHaloDefinition> Halos;
    TMap<FString, FRedFactionLampHaloClass> Classes;
    TArray<FLamp> Lamps;
    TArray<FSurfaceLamp> SurfaceLamps;
    TWeakObjectPtr<const AActor> SurfaceLampLevel;
    FRedFactionGlowQuads Quads;
    bool bTablesLoaded = false;
    int32 VisibleCount = 0;
    uint32 FrameCounter = 0;
};
