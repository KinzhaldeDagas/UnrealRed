#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "RedFactionHUDMessageState.h"
#include "RedFactionBrowserHUD.generated.h"

class AActor;
class ARedFactionBrowserCharacter;
class ARedFactionBrowserPlayerController;
class ARedFactionImportedLevelActor;
class FRedFactionVfFont;
struct FRedFactionWeaponRuntimeProfile;
struct FRedFactionWeaponSelectorSnapshot;
struct FRedFactionHUDStatusSnapshot;
struct FRedFactionHUDVisibilitySnapshot;
struct FRedFactionMultiplayerHUDSnapshot;
class UTexture2D;

struct FRedFactionHUDLayoutProfile
{
    int32 Width = 640;
    int32 Height = 480;
    TArray<FIntPoint> Coordinates;
};

struct FRedFactionHUDPersonaDefinition
{
    FString Name;
    FString DisplayName;
    FString ImageFileName;
};

struct FRedFactionHUDDefinition
{
    FColor DefaultColor = FColor(52, 255, 57, 255);
    FColor MessageColor = FColor(228, 205, 32, 255);
    FColor MessageBackgroundColor = FColor(33, 33, 16, 220);
    FColor FullColor = FColor(0, 255, 0, 105);
    FColor MidColor = FColor(255, 255, 0, 150);
    FColor LowColor = FColor(255, 0, 0, 150);
    FColor CountdownColor = FColor(153, 153, 153, 255);
    FColor BodyMessageColor = FColor(53, 109, 53, 255);
    TMap<int32, FRedFactionHUDLayoutProfile> Profiles;
    TMap<FString, FString> AmmoIconsByType;
    TMap<FString, FRedFactionHUDPersonaDefinition> PersonasByName;
};

UCLASS()
class UNREALRED_API ARedFactionBrowserHUD : public AHUD
{
    GENERATED_BODY()

public:
    virtual void DrawHUD() override;
    void DrawHUDContents();
    // Where a place in the world is on the HUD being drawn, also in one eye
    // of the headset.
    bool ProjectToHUD(const FVector& World, FVector2D& OutPosition) const;
    // Over everything that is seen, not just the HUD's part of the eye.
    void CoverView(const FLinearColor& Color);
    float EyeScale = 0.0f;
    FVector2D EyeOffset = FVector2D::ZeroVector;
    FVector2D EyeSize = FVector2D::ZeroVector;
    static bool UsesNativePixelHUD();
    static void SetNativePixelHUD(bool bNative);

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    friend struct FRedFactionHUDCanvasScope;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionHUDScopedAmmoWorldTest;
    friend class FRedFactionHUDViewportWorldTest;
    friend class FRedFactionHUDPersonaWorldTest;
    bool bCaptureRetailStatusDraws = false;
    mutable TArray<TPair<UTexture2D*, FLinearColor>> CapturedRetailStatusDraws;
    mutable TArray<FName> CapturedRetailCorePasses;
    mutable TArray<TPair<UTexture2D*, FBox2D>> CapturedRetailStatusRects;
    mutable TArray<FBox2D> CapturedRetailGlyphRects;
    mutable TArray<TPair<FString, FBox2D>> CapturedRetailTextRects;
#endif
    FIntPoint GetRetailHUDCoordinate(int32 Index) const;
    bool bRetailHUDCanvasScaled = false;
    int32 RetailHUDScaledProfileWidth = 640;
    bool bRetailHUDSizingModeObserved = false;
    bool bRetailHUDLastNativePixelMode = false;
    bool bRetailHUDUsesNativeAmmoIdentity = false;
    TWeakObjectPtr<ARedFactionImportedLevelActor> RetailPersonaLevel;
    int64 RetailPersonaLevelGeneration = INDEX_NONE;
    uint64 RetailPersonaSequence = 0;
    FRedFactionHUDPersonaOpacity RetailPersonaOpacity;
    UTexture2D* ResolveWeaponHUDTexture(const FString& LogicalName, bool bAnimated = false);
    void DrawWeaponHUD(
        const ARedFactionBrowserCharacter* WeaponOwner,
        const FRedFactionHUDVisibilitySnapshot& Visibility);
    void DrawRetailWeaponSelector(const FRedFactionWeaponSelectorSnapshot& Snapshot);
    void EnsureRetailHUDResources(bool bNativeAmmoIdentity = false);
    void DrawRetailCoreHUD(
        const ARedFactionBrowserCharacter* HUDOwner,
        const FRedFactionHUDVisibilitySnapshot& Visibility);
    void DrawRetailStatusTexture(
        UTexture2D* Texture,
        const FVector2D& Position,
        const FLinearColor& Tint = FLinearColor::White,
        float RotationRadians = 0.0f,
        bool bPositionIsCenter = false) const;
    static FString FitRetailHUDText(const TSharedPtr<FRedFactionVfFont>& Font, const FString& Text, float MaximumWidth);
    FVector2D DrawRetailHUDText(
        const TSharedPtr<FRedFactionVfFont>& Font,
        const FString& Text,
        const FVector2D& Position,
        const FLinearColor& Tint,
        float RegionWidth = 0.0f) const;
    void DrawRetailMissionMessage(const FRedFactionHUDVisibilitySnapshot& Visibility);
    void ResetRetailPersonaPresentation();
    void DrawRetailWorldTargetBrackets(
        const ARedFactionBrowserCharacter* HUDOwner,
        const FRedFactionHUDVisibilitySnapshot& Visibility);
    void DrawRetailMissionCountdown(
        const ARedFactionBrowserCharacter* HUDOwner,
        const FRedFactionHUDVisibilitySnapshot& Visibility);
    void DrawRetailLateHUD(const ARedFactionBrowserCharacter* HUDOwner);
    bool DrawRetailMultiplayerHUD(
        const ARedFactionBrowserPlayerController* BrowserController,
        FRedFactionMultiplayerHUDSnapshot& OutSnapshot);
    void DrawRetailMultiplayerNotifications(
        const FRedFactionMultiplayerHUDSnapshot& Snapshot,
        bool bFullScoreVisible);
    void DrawRetailMultiplayerLateOverlays(
        const FRedFactionMultiplayerHUDSnapshot& Snapshot);
    void DrawOrdinaryWeaponReticle(
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
        bool bLockComplete);
    void DrawSniperScope(float ZoomFactor);
    void DrawPrecisionScope(float ZoomFactor);
    bool IsSplitScreenViewport() const;
    void EnsureScannerTextures();
    void DrawMirroredScannerTexture(
        UTexture2D* Texture,
        const FVector2D& Origin,
        const FVector2D& Size,
        const FLinearColor& Tint) const;
    void DrawScannerThermalTargets(
        const ARedFactionBrowserCharacter* ScannerOwner,
        const FVector2D& InsetOrigin,
        float InsetSize);
    void DrawScannerThermalMarker(
        const ARedFactionBrowserCharacter* ScannerOwner,
        const AActor* TargetActor,
        const FVector2D& InsetOrigin,
        float InsetSize,
        bool bItemMarker);

    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> ScannerGoggleMaskTexture;

    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> ScannerCircleMaskTexture;

    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> ScannerRailgunTextTexture;

    UPROPERTY(Transient)
    TMap<FString, TObjectPtr<UTexture2D>> WeaponHUDTextures;

    FString ScannerTextureInstallRoot;
    uint64 ScannerTextureSourceGeneration = 0;
    FString WeaponHUDTextureInstallRoot;
    uint64 WeaponHUDTextureSourceGeneration = 0;
    TMap<FString, double> NextWeaponHUDTextureLoadAttemptSeconds;
    FRedFactionHUDDefinition RetailHUDDefinition;
    TSharedPtr<FRedFactionVfFont> RetailHUDBigFont;
    TSharedPtr<FRedFactionVfFont> RetailHUDSmallFont;
    TSharedPtr<FRedFactionVfFont> RetailHUDMediumFont;
    TSharedPtr<FRedFactionVfFont> RetailHUDLargeFont;
    FString RetailHUDInstallRoot;
    uint64 RetailHUDSourceGeneration = 0;
    int32 RetailHUDActiveProfileWidth = INDEX_NONE;
    bool bRetailHUDProfileSelectionAttempted = false;
    double NextRetailHUDLoadAttemptSeconds = 0.0;
    // RF 0x44E130 initializes current and target visibility to one.
    float RetailWeaponDisplayAlpha = 1.0f;
    float RetailMultiplayerTimeAlpha = 0.0f;
    float RetailMultiplayerFlagAlpha = 255.0f;
    bool bRetailMultiplayerFlagFades = true;
    bool bRetailHUDReady = false;
    double NextScannerTextureLoadAttemptSeconds = 0.0;
    TWeakObjectPtr<ARedFactionImportedLevelActor> RetailWorldTargetLevelActor;
    int64 RetailWorldTargetLevelGeneration = INDEX_NONE;
    TMap<int64, bool> RetailWorldTargetOcclusionByUid;
    uint32 RetailWorldTargetOcclusionPhase = 0;
};
