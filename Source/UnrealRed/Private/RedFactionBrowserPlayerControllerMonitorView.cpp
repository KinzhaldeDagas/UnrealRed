#include "RedFactionBrowserPlayerController.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionSecurityCameraActor.h"
#include "RedFactionSecurityMonitorComponent.h"

namespace
{
    constexpr int32 MonitorSwitchSoundEvent = 37; // sounds.tbl switch_01.wav
}

// RF.exe 0x4E2740: looking through the camera of a monitor (single-player).
bool ARedFactionBrowserPlayerController::TryUseSecurityMonitor(const ARedFactionImportedLevelActor& Level)
{
    if (IsViewingSecurityMonitor())
    {
        LeaveSecurityMonitor();
        return true;
    }
    if (GetNetMode() != NM_Standalone || !PlayerCameraManager || !GetPawn()) return false;
    FVector Eye;
    FRotator View;
    GetPlayerViewPoint(Eye, View);
    auto* Monitor = Level.FindUsableSecurityMonitor(Eye, View.Vector());
    if (!Monitor) return false;

    ReleaseAllHeldWeaponFire();
    SecurityMonitorFieldOfView = PlayerCameraManager->GetFOVAngle();
    ViewedSecurityMonitor = Monitor;
    bViewingSecurityMonitor = true;
    SetIgnoreMoveInput(true);
    SetIgnoreLookInput(true);
    FString Error;
    FRedFactionGlobalSoundRuntime::Play2DEvent(this, MonitorSwitchSoundEvent, Error);
    TickSecurityMonitorView();
    return true;
}

void ARedFactionBrowserPlayerController::LeaveSecurityMonitor()
{
    if (!bViewingSecurityMonitor) return;
    bViewingSecurityMonitor = false;
    SetIgnoreMoveInput(false);
    SetIgnoreLookInput(false);
    if (APawn* Body = GetPawn())
    {
        SetViewTarget(Body);
        FString Error;
        FRedFactionGlobalSoundRuntime::Play2DEvent(this, MonitorSwitchSoundEvent, Error);
    }
    if (auto* Monitor = ViewedSecurityMonitor.Get()) Monitor->RequestPicture();
    ViewedSecurityMonitor.Reset();
}

void ARedFactionBrowserPlayerController::TickSecurityMonitorView()
{
    if (!bViewingSecurityMonitor) return;
    const auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    const auto* Monitor = ViewedSecurityMonitor.Get();
    const auto* Screen = Monitor ? Cast<ARedFactionImportedMeshActor>(Monitor->GetOwner()) : nullptr;
    const auto* Level = Screen ? Cast<ARedFactionImportedLevelActor>(Screen->GetOwner()) : nullptr;
    ARedFactionSecurityCameraActor* Camera = Level ? Level->FindImportedSecurityCamera(Monitor->GetSelectedCamera()) : nullptr;
    if (!Body || Body->IsCombatDead() || !Screen || Screen->IsClutterDestroyed() ||
        Monitor->GetMode() != URedFactionSecurityMonitorComponent::CameraMode ||
        !IsValid(Camera) || Camera->IsClutterDestroyed())
    {
        LeaveSecurityMonitor();
        return;
    }
    // The monitor may switch to its next camera meanwhile.
    if (GetViewTarget() == Camera) return;
    Camera->GetLens()->SetFieldOfView(SecurityMonitorFieldOfView);
    SetViewTarget(Camera);
}
