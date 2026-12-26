#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RedFactionSecurityMonitorComponent.generated.h"

class ARedFactionImportedLevelActor;
class ARedFactionImportedMeshActor;
class UMaterialInstanceDynamic;
class USceneCaptureComponent2D;
class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;

// The picture on an is_screen clutter object. RF.exe (0x417A60) puts it on every
// screen.tga material of the model. Monitor_State links the cameras.
UCLASS(Transient)
class URedFactionSecurityMonitorComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    // Authored event values.
    static constexpr int32 CameraMode = 0;
    static constexpr int32 BlackMode = 1;
    static constexpr int32 NoiseMode = 2;

    URedFactionSecurityMonitorComponent();

    static URedFactionSecurityMonitorComponent* Attach(ARedFactionImportedMeshActor& Screen, int32 Width, int32 Height);

    void Configure(int32 InMode, bool bInContinuous, float InIntervalSeconds);
    void AddCamera(int64 EntityUid);
    // The next time the screen is in view its picture is taken again.
    void RequestPicture() { bPictureTaken = false; }
    void SetUsable(bool bInUsable) { bUsable = bInUsable; }
    bool IsUsable() const { return bUsable; }

    // The timer part, then the drawing part of one frame.
    void AdvanceCamera(float DeltaSeconds);
    void Present(const FVector& ViewLocation, const FVector& ViewDirection);

    int32 GetMode() const { return Mode; }
    int64 GetSelectedCamera() const { return SelectedCamera; }
    const TArray<int64>& GetCameras() const { return Cameras; }
    bool IsContinuous() const { return bContinuous; }
    bool HasPicture() const { return bPictureTaken; }
    float GetIntervalSeconds() const { return IntervalSeconds; }
    FIntPoint GetAuthoredSize() const { return AuthoredSize; }
    UTexture* GetPicture() const;
    const TArray<FColor>& GetPixels() const { return Pixels; }
    // The way the glass faces, in world space.
    FVector GetScreenDirection() const;

    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
    virtual void OnUnregister() override;

private:
    ARedFactionImportedLevelActor* GetLevel() const;
    void DrawPixels(bool bNoise);
    void TakePicture(const FTransform& Camera);
    void ReleaseCapture();
    void BindScreenMaterials();

    FIntPoint AuthoredSize = FIntPoint(64, 64);
    int32 Mode = CameraMode;
    int64 SelectedCamera = INDEX_NONE;
    TArray<int64> Cameras;
    float IntervalSeconds = 8.0f;
    float SecondsUntilNextCamera = 0.0f;
    float SecondsUntilNextFrame = 0.0f;
    float SecondsUntilNextExposure = 0.0f;
    bool bUsable = false;
    bool bContinuous = false;
    bool bPictureTaken = false;
    bool bShowsCamera = false;
    bool bUnrealGraphics = false;
    int32 ExposuresLeft = 0;
    uint32 NoiseState = 1;
    TArray<FColor> Pixels;

    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> PixelTexture;
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTarget2D> CameraTexture;
    UPROPERTY(Transient)
    TObjectPtr<USceneCaptureComponent2D> Capture;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInstanceDynamic>> ScreenMaterials;
};
