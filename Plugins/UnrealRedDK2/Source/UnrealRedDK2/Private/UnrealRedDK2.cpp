#include "UnrealRedDK2Bridge.h"
#include "HeadMountedDisplayBase.h"
#include "IHeadMountedDisplayModule.h"
#include "SceneViewExtension.h"
#include "SceneView.h"
#include "Engine/Engine.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeLock.h"
#include "HAL/PlatformTime.h"
#include "DefaultXRCamera.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "LegacyScreenPercentageDriver.h"
#include "StereoRendering.h"

namespace
{
    FCriticalSection PoseMutex;
    FQuat Pose = FQuat::Identity, Base = FQuat::Identity;
    uint64 LastSequence = 0, LastPacketCycles = 0;
    uint64 SessionGeneration = 0;
    bool bSession = false, bStereo = false, bFlat = false;
    FVector2f EyeField = FVector2f::ZeroVector;
    float PictureWindow = 0.0f, PictureScale = 0.0f, PictureMaxScale = 0.0f; // game thread
    float WorldScale = 100.0f, IPD = 0.064f;
    constexpr float HorizontalFov = 85.0f;
    bool Fresh()
    {
        const uint64 Now = FPlatformTime::Cycles64();
        return LastPacketCycles && Now >= LastPacketCycles &&
            FPlatformTime::ToSeconds64(Now - LastPacketCycles) <= 0.3;
    }

    class FDK2Camera final : public FDefaultXRCamera
    {
        uint64 AnchorGeneration = 0;
        TWeakObjectPtr<APlayerController> Controller;
        TWeakObjectPtr<APawn> Pawn;
    public:
        FDK2Camera(const FAutoRegister& Register, IXRTrackingSystem* System, int32 Id)
            : FDefaultXRCamera(Register, System, Id) {}
        virtual void ApplyHMDRotation(APlayerController* PC, FRotator& ViewRotation) override
        {
            uint64 Generation;
            { FScopeLock Lock(&PoseMutex); Generation = SessionGeneration; }
            if (PC && (Generation != AnchorGeneration || Controller.Get() != PC || Pawn.Get() != PC->GetPawn()))
            {
                FQuat Orientation; FVector Position;
                if (!TrackingSystem->GetCurrentPose(DeviceId, Orientation, Position)) return;
                // The generic XR camera starts its controller heading at zero.
                // Anchor it to this player's current heading on enable/respawn.
                DeltaControlRotation = FRotator(0, PC->GetControlRotation().Yaw - Orientation.Rotator().Yaw, 0);
                DeltaControlOrientation = DeltaControlRotation.Quaternion();
                AnchorGeneration = Generation; Controller = PC; Pawn = PC->GetPawn();
            }
            FDefaultXRCamera::ApplyHMDRotation(PC, ViewRotation);
        }
    };

    class FDK2HMD final : public FHeadMountedDisplayBase, public FHMDSceneViewExtension
    {
    public:
        FDK2HMD(const FAutoRegister& Register) : FHeadMountedDisplayBase(nullptr), FHMDSceneViewExtension(Register) {}
        virtual FName GetSystemName() const override { return TEXT("UnrealRedDK2"); }
        virtual int32 GetXRSystemFlags() const override { return EXRSystemFlags::IsHeadMounted; }
        virtual bool EnumerateTrackedDevices(TArray<int32>& Devices, EXRTrackedDeviceType Type) override
        {
            if ((Type == EXRTrackedDeviceType::Any || Type == EXRTrackedDeviceType::HeadMountedDisplay) && IsHMDConnected())
            { Devices.Add(HMDDeviceId); return true; }
            return false;
        }
        virtual bool IsHMDConnected() override { FScopeLock Lock(&PoseMutex); return bSession && Fresh(); }
        virtual bool IsHMDEnabled() const override { FScopeLock Lock(&PoseMutex); return bSession && bStereo && !bFlat; }
        virtual void EnableHMD(bool Allow = true) override { if (!Allow) { FScopeLock Lock(&PoseMutex); bStereo = false; } }
        virtual bool IsStereoEnabled() const override { return IsHMDEnabled(); }
        virtual bool EnableStereo(bool Allow = true) override
        { FScopeLock Lock(&PoseMutex); bStereo = Allow && bSession && Fresh(); return bStereo; }
        virtual IHeadMountedDisplay* GetHMDDevice() override { return this; }
        virtual TSharedPtr<IStereoRendering, ESPMode::ThreadSafe> GetStereoRenderingDevice() override { return SharedThis(this); }
        virtual TSharedPtr<IXRCamera, ESPMode::ThreadSafe> GetXRCamera(int32 Id = HMDDeviceId) override
        {
            if (Id != HMDDeviceId) return nullptr;
            if (!XRCamera) XRCamera = FSceneViewExtensions::NewExtension<FDK2Camera>(this, Id);
            return XRCamera;
        }
        virtual bool GetCurrentPose(int32 Id, FQuat& Orientation, FVector& Position) override
        {
            FScopeLock Lock(&PoseMutex);
            Orientation = Base.Inverse() * Pose; Position = FVector::ZeroVector;
            return Id == HMDDeviceId && bSession && bStereo && Fresh();
        }
        virtual void SetInterpupillaryDistance(float Value) override
        { if (FMath::IsFinite(Value) && Value >= 0.04f && Value <= 0.08f) { FScopeLock Lock(&PoseMutex); IPD = Value; } }
        virtual float GetInterpupillaryDistance() const override { FScopeLock Lock(&PoseMutex); return IPD; }
        virtual void ResetOrientationAndPosition(float Yaw = 0) override { ResetOrientation(Yaw); }
        virtual void ResetOrientation(float Yaw = 0) override
        { FScopeLock Lock(&PoseMutex); Base = FQuat(FRotator(0, Pose.Rotator().Yaw - Yaw, 0)); }
        virtual void ResetPosition() override {}
        virtual void SetBaseRotation(const FRotator& Rotation) override { SetBaseOrientation(Rotation.Quaternion()); }
        virtual FRotator GetBaseRotation() const override { return GetBaseOrientation().Rotator(); }
        virtual void SetBaseOrientation(const FQuat& Orientation) override { FScopeLock Lock(&PoseMutex); Base = Orientation; }
        virtual FQuat GetBaseOrientation() const override { FScopeLock Lock(&PoseMutex); return Base; }
        virtual bool GetHMDMonitorInfo(MonitorInfo& Info) override
        { Info.MonitorName = TEXT("DK2VR external compositor"); Info.MonitorId = 0; Info.DesktopX = Info.DesktopY = 0; Info.ResolutionX = Info.ResolutionY = 0; return false; }
        virtual void GetFieldOfView(float& Horizontal, float& Vertical) const override
        {
            {
                FScopeLock Lock(&PoseMutex);
                if (!EyeField.IsZero())
                {
                    Horizontal = FMath::RadiansToDegrees(2.0f * FMath::Atan(EyeField.X));
                    Vertical = FMath::RadiansToDegrees(2.0f * FMath::Atan(EyeField.Y));
                    return;
                }
            }
            Horizontal = HorizontalFov; Vertical = FMath::RadiansToDegrees(2.0f * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(HorizontalFov / 2)) * 1080.0f / 960.0f));
        }
        virtual bool IsChromaAbCorrectionEnabled() const override { return false; }
        virtual bool GetHMDDistortionEnabled(EShadingPath) const override { return false; }
        virtual void DrawDistortionMesh_RenderThread(FHeadMountedDisplayPassContext&, const FIntPoint&) override { checkNoEntry(); }
        virtual void AdjustViewRect(int32 Eye, int32& X, int32&, uint32& Width, uint32&) const override
        { Width /= 2; X += Width * Eye; }
        virtual void CalculateStereoViewOffset(int32 Eye, FRotator& Rotation, float Meters, FVector& Location) override
        {
            if (Eye == 0 || Eye == 1)
                Location += Rotation.Quaternion().RotateVector(FVector(0, (Eye == 0 ? -0.5 : 0.5) * GetInterpupillaryDistance() * Meters, 0));
        }
        virtual FMatrix GetStereoProjectionMatrix(int32) const override
        {
            float X = 1.0f / FMath::Tan(FMath::DegreesToRadians(HorizontalFov / 2));
            float Y = X * 960.0f / 1080.0f;
            { FScopeLock Lock(&PoseMutex); if (!EyeField.IsZero()) { X = 1.0f / EyeField.X; Y = 1.0f / EyeField.Y; } }
            return FMatrix(FPlane(X,0,0,0), FPlane(0,Y,0,0), FPlane(0,0,0,1), FPlane(0,0,FMath::Max(GNearClippingPlane,0.001f),0));
        }
        virtual void GetEyeRenderParams_RenderThread(const FHeadMountedDisplayPassContext&, FVector2D& Scale, FVector2D& Offset) const override
        { Scale = FVector2D(1,1); Offset = FVector2D::ZeroVector; }
        virtual void SetupViewFamily(FSceneViewFamily& Family) override
        {
            if (!IsStereoEnabled()) return;
            Family.EngineShowFlags.MotionBlur = false;
            Family.EngineShowFlags.HMDDistortion = false;
            Family.EngineShowFlags.StereoRendering = true;
            // The engine leaves both limits of the picture size out in stereo.
            if (PictureWindow > 0.0f && Family.SupportsScreenPercentage()) Family.SecondaryViewFraction = PictureWindow;
            if (GWorld) { FScopeLock Lock(&PoseMutex); WorldScale = GWorld->GetWorldSettings()->WorldToMeters; }
        }
        // The XR camera supplies BaseHmdOrientation. Do not overwrite it with
        // identity: that would apply the entire tracked rotation again later.
        virtual void SetupView(FSceneViewFamily& Family, FSceneView& View) override
        {
            // Mirrors and scopes bring their own size.
            if (PictureScale > 0.0f && IStereoRendering::IsStereoEyeView(View) && !Family.GetScreenPercentageInterface() &&
                Family.SupportsScreenPercentage() && Family.EngineShowFlags.ScreenPercentage)
                Family.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(Family, PictureScale, PictureMaxScale));
        }
    protected:
        virtual float GetWorldToMetersScale() const override { FScopeLock Lock(&PoseMutex); return WorldScale; }
    };

    class FDK2Module final : public IHeadMountedDisplayModule
    {
        virtual FString GetModuleKeyName() const override { return TEXT("UnrealRedDK2"); }
        virtual TSharedPtr<IXRTrackingSystem, ESPMode::ThreadSafe> CreateTrackingSystem() override
        { return FSceneViewExtensions::NewExtension<FDK2HMD>(); }
    };
}
IMPLEMENT_MODULE(FDK2Module, UnrealRedDK2)

bool UnrealRedDK2::SubmitPose(uint64 Sequence, uint64 PacketCycles, double X, double Y, double Z, double W)
{
    FQuat Mapped(Z, -X, -Y, W);
    if (!Sequence || !PacketCycles || Mapped.ContainsNaN() || !FMath::IsFinite(Mapped.SizeSquared()) ||
        Mapped.SizeSquared() < 0.5 || Mapped.SizeSquared() > 1.5) return false;
    const uint64 Now = FPlatformTime::Cycles64();
    if (PacketCycles > Now || FPlatformTime::ToSeconds64(Now - PacketCycles) > 0.3) return false;
    FScopeLock Lock(&PoseMutex);
    if (Sequence <= LastSequence || PacketCycles < LastPacketCycles) return false;
    Mapped.Normalize(); Pose = Mapped; LastSequence = Sequence; LastPacketCycles = PacketCycles;
    return true;
}
bool UnrealRedDK2::HasFreshPose() { FScopeLock Lock(&PoseMutex); return Fresh(); }
bool UnrealRedDK2::IsStereoActive() { FScopeLock Lock(&PoseMutex); return bSession && bStereo && !bFlat; }
bool UnrealRedDK2::IsAvailable()
{
    return GEngine && GEngine->XRSystem && GEngine->StereoRenderingDevice &&
        GEngine->XRSystem->GetSystemName() == FName(TEXT("UnrealRedDK2"));
}
bool UnrealRedDK2::EnableStereo(bool Enable)
{
    if (!IsAvailable()) return false;
    {
        FScopeLock Lock(&PoseMutex);
        if (Enable && !bSession)
        {
            ++SessionGeneration;
            Base = FQuat(FRotator(0, Pose.Rotator().Yaw, 0));
        }
        bSession = Enable;
    }
    return GEngine->XRSystem->GetStereoRenderingDevice()->EnableStereo(Enable) == Enable;
}
void UnrealRedDK2::RetireSession()
{
    EnableStereo(false);
    SetPictureScale(0.0f, 0.0f, 0.0f);
    FScopeLock Lock(&PoseMutex); bSession = bStereo = bFlat = false; EyeField = FVector2f::ZeroVector;
    LastSequence = LastPacketCycles = 0; Pose = Base = FQuat::Identity;
}
void UnrealRedDK2::Recenter()
{
    if (GEngine && GEngine->XRSystem && GEngine->XRSystem->GetSystemName() == FName(TEXT("UnrealRedDK2")))
        GEngine->XRSystem->ResetOrientationAndPosition();
}
void UnrealRedDK2::SetFlat(const bool bNewFlat) { FScopeLock Lock(&PoseMutex); bFlat = bNewFlat; }
void UnrealRedDK2::SetEyeField(const float TanHalfWidth, const float TanHalfHeight)
{
    FScopeLock Lock(&PoseMutex);
    const bool bValid = TanHalfWidth > 0.2f && TanHalfWidth < 4.0f && TanHalfHeight > 0.2f && TanHalfHeight < 4.0f;
    EyeField = bValid ? FVector2f(TanHalfWidth, TanHalfHeight) : FVector2f::ZeroVector;
}
void UnrealRedDK2::SetPictureScale(const float Window, const float Scale, const float MaxScale)
{
    PictureWindow = Window > 0.0f ? FMath::Clamp(Window, 0.2f, 1.0f) : 0.0f;
    PictureMaxScale = MaxScale > 0.0f ? FMath::Clamp(MaxScale, 0.25f, 1.0f) : 0.0f;
    PictureScale = Scale > 0.0f && PictureMaxScale > 0.0f ? FMath::Clamp(Scale, 0.25f, PictureMaxScale) : 0.0f;
}
