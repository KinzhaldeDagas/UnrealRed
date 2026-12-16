#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "RedFactionVRSubsystem.generated.h"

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
    virtual bool IsTickable() const override { return !IsTemplate() && (Process.IsValid() || BridgeSocket >= 0); }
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

    void RequestStop();
    void ConsumeOutput();
    void RestoreWindowTitle();
    void CloseSession();
    bool SendControl(const FString& Command);
};
