// Water and electricity heard on a character, as RF.exe plays them.
#include "RedFactionBrowserCharacter.h"

#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "RedFactionGlobalSoundRuntime.h"

namespace RedFactionLiquidSounds
{
    constexpr int32 UnderwaterLoop = 16, SwimLoop = 17, ElectricJolt = 35; // sounds.tbl
    constexpr double SplashIntervalSeconds = 2.0;
    constexpr double JoltSeconds = 1.3; // The length of Jolt_01.wav.
}

void ARedFactionBrowserCharacter::SetLiquidLoop(TObjectPtr<UAudioComponent>& Voice, bool& bPlaying,
    const bool bWanted, const int32 Event, const float Volume)
{
    if (bWanted == bPlaying) return;
    bPlaying = bWanted;
    if (Voice)
    {
        Voice->Stop();
        Voice->DestroyComponent();
        Voice = nullptr;
    }
    if (!bWanted) return;
    FString Error;
    Voice = FRedFactionGlobalSoundRuntime::Start2DLoop(this, Event, Volume, Error);
    if (!Voice && !Error.IsEmpty()) UE_LOG(LogTemp, Warning, TEXT("RF water loop %d: %s"), Event, *Error);
}

void ARedFactionBrowserCharacter::StopLiquidLoops()
{
    SetLiquidLoop(SwimVoice, bSwimLoop, false, 0, 0.0f);
    SetLiquidLoop(UnderwaterVoice, bUnderwaterLoop, false, 0, 0.0f);
}

void ARedFactionBrowserCharacter::UpdateLiquidSounds(const float FeetHeight, const float EyeHeight)
{
    using namespace RedFactionLiquidSounds;
    // RF 0x421870 / 0x434670: anybody falling or wading in, at most every two seconds.
    // Leaving the water is silent there; sounds.tbl rows 14 and 15 are never played.
    const double Now = GetWorld()->GetTimeSeconds();
    if (bLiquidFeetKnown && LastLiquidFeetHeight >= 0.0f && FeetHeight < 0.0f &&
        GetVelocity().Z < 0.0f && Now >= NextLiquidSplashSeconds)
    {
        NextLiquidSplashSeconds = Now + SplashIntervalSeconds;
        ++LiquidSplashCount;
        PlayRetailBodySound(TEXT("Large Water Splash"));
    }
    LastLiquidFeetHeight = FeetHeight;
    bLiquidFeetKnown = true;

    // RF 0x4430A0: the view is under water. RF 0x436DB6: swimming with the eyes above it,
    // louder with speed. Both belong to the local player.
    const bool bUnder = EyeHeight < 0.0f;
    const UCharacterMovementComponent* Movement = GetCharacterMovement();
    const bool bSwim = !bUnder && IsLocallyControlled() && Cast<APlayerController>(Controller) && !IsCombatDead() &&
        Movement && Movement->IsSwimming();
    SetLiquidLoop(UnderwaterVoice, bUnderwaterLoop, bUnder, UnderwaterLoop, 1.0f);
    SetLiquidLoop(SwimVoice, bSwimLoop, bSwim, SwimLoop, 0.6f);
    if (SwimVoice)
    {
        const float Speed = FMath::Clamp(GetVelocity().Size() / FMath::Max(Movement->MaxSwimSpeed, 1.0f), 0.0f, 1.0f);
        SwimVoice->SetVolumeMultiplier(0.8f * (0.6f + 0.4f * Speed));
    }
}

void ARedFactionBrowserCharacter::MulticastElectricJolt_Implementation()
{
    using namespace RedFactionLiquidSounds;
    // RF 0x422113: one at a time on each body while it keeps being shocked.
    const double Now = GetWorld()->GetTimeSeconds();
    if (GetNetMode() == NM_DedicatedServer || Now < NextJoltSeconds) return;
    NextJoltSeconds = Now + JoltSeconds;
    ++ElectricJoltCount;
    FString Error;
    FRedFactionGlobalSoundRuntime::PlayPositionedEvent(this, ElectricJolt, GetActorLocation(), Error);
}
