#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "RedFactionVRSubsystem.generated.h"

class FRedFactionVRGovernor;
class FRedFactionVRLink;
class SWidget;
class SWindow;

// Local DK2VR capture session. It survives map travel and never replicates to
// other LAN participants. Existing DK2VR processes are attached, never stopped.
UCLASS()
class UNREALRED_API URedFactionVRSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
    GENERATED_BODY()
public:
    void SetEnabled(bool bEnabled);
    bool IsEnabled() const;
    bool CanToggle() const;
    FText GetStatusText() const;
    void Recenter();
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual bool IsTickable() const override { return !IsTemplate() && (Process.IsValid() || BridgeSocket >= 0 || bLinkSession); }
    virtual bool IsTickableWhenPaused() const override { return true; }
    virtual TStatId GetStatId() const override;
    virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }

private:
    enum class EState : uint8 { Off, Starting, Capturing, Stopping, Failed };
    EState State = EState::Off;
    FProcHandle Process;
    int32 BridgeSocket = -1;
    bool bBridgeDisconnected = false;
    void* OutputRead = nullptr;
    void* OutputWrite = nullptr;
    void* InputRead = nullptr;
    void* InputWrite = nullptr;
    FString Token, PendingOutput, Status = TEXT("VR off");
    bool bSessionFailed = false;
    bool bCaptureReady = false, bOwnsStereoSession = false, bStereoStarted = false, bPresentSent = false;
    uint64 StereoStartFrame = 0;
    double StartupDeadline = 0.0;
    double StopDeadline = 0.0;
    TWeakPtr<SWindow> CaptureWindow;
    FText PreviousWindowTitle;
    FString CaptureWindowTitle;

    // The player of the DK2 project that takes the head's direction with every
    // picture (--game-link). It keeps the headset at its own rate.
    TSharedPtr<FRedFactionVRLink> Link;
    TSharedPtr<FRedFactionVRGovernor> Governor;
    TSharedPtr<SWidget> StampWidget;
    FDelegateHandle BeginFrameHandle;
    FString PlayerMessage;
    bool bLinkSession = false;
    uint64 PoseSequence = 0;
    uint32 StampBits = 0;
    int32 AppliedSaving = 0;

    bool StartLinkSession(FString& OutError);
    void BeginLinkFrame();
    bool WantsFlatPicture() const;
    void RequestStop();
    void ConsumeOutput();
    void RestoreWindowTitle();
    void CloseSession();
    bool SendControl(const FString& Command);
};
