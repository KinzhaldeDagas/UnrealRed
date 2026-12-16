#include "RedFactionCombatTransportProbe.h"

#if !UE_BUILD_SHIPPING
#include "RedFactionCombatTransportTarget.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogRFCombatTransportProbe, Log, All);

namespace
{
    FTSTicker::FDelegateHandle ProbeTicker;
    FString ControlFile;
    FString LastObservedState;
    FString LastObservedRole;
    int32 LastPhase = 0;
    TWeakObjectPtr<UWorld> ProbeWorld;
    TWeakObjectPtr<ARedFactionBrowserCharacter> ProbeTarget;

    FString ReadState(ARedFactionBrowserCharacter* Target)
    {
        FRedFactionHUDStatusSnapshot State;
        Target->GetRetailHUDStatusSnapshot(State);
        return FString::Printf(
            TEXT("life=%.3f armor=%.3f loaded=%d reserve=%d dead=%d weapon=[%s]"),
            State.CurrentLife, State.CurrentArmor, State.LoadedAmmo, State.ReserveAmmo,
            Target->IsCombatDead() ? 1 : 0, *State.WeaponName);
    }

    bool TickProbe(float)
    {
        if (!GEngine) { return true; }
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || !World->IsGameWorld() || !World->HasBegunPlay()) { continue; }
            if (ProbeWorld.Get() != World)
            {
                ProbeWorld = World;
                ProbeTarget.Reset();
                LastObservedState.Reset();
                LastObservedRole.Reset();
                LastPhase = 0;
            }
            if (World->GetNetMode() == NM_DedicatedServer || World->GetNetMode() == NM_ListenServer)
            {
                FString Command;
                if (!FFileHelper::LoadFileToString(Command, *ControlFile)) { return true; }
                const int32 Phase = FCString::Atoi(*Command);
                if (Phase <= LastPhase) { return true; }
                FString Error;
                bool bSuccess = false;
                auto* Target = ProbeTarget.Get();
                if (Phase == 1 && !Target)
                {
                    FActorSpawnParameters Spawn;
                    Spawn.Name = TEXT("RFCombatTransportTarget");
                    Spawn.bDeferConstruction = true;
                    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                    Target = World->SpawnActor<ARedFactionCombatTransportTarget>(
                        FVector(0, 0, 500), FRotator::ZeroRotator, Spawn);
                    if (Target)
                    {
                        Target->bAlwaysRelevant = true;
                        Target->SetMultiplayerRules(true);
                        Target->FinishSpawning(Target->GetActorTransform());
                        Target->GetCharacterMovement()->DisableMovement();
                        ProbeTarget = Target;
                        bSuccess = Target->AcquireWeaponPickup(TEXT("12mm handgun"), FString(), FString(), 60, Error) &&
                            Target->EquipWeaponSelectorChoice(TEXT("12mm handgun"), Error) &&
                            Target->AcquireArmorRepairPickup(6, Error);
                    }
                }
                else if (Target && Phase == 2)
                {
                    if (APlayerController* Owner = World->GetFirstPlayerController())
                    {
                        Owner->Possess(Target);
                        Target->GetCharacterMovement()->DisableMovement();
                        bSuccess = Target->ApplyDecodedWeaponDamage(17.0f, nullptr, Error);
                    }
                }
                else if (Target && Phase == 3)
                {
                    bSuccess = Target->AcquireWeaponPickup(TEXT("12mm handgun"), FString(), FString(), 7, Error);
                }
                else if (Target && Phase == 4)
                {
                    bSuccess = Target->ConsumeEquippedWeaponFireCost(false, nullptr, Error);
                }
                else if (Target && Phase == 5)
                {
                    bSuccess = Target->ApplyDecodedWeaponDamage(10000.0f, nullptr, Error);
                }
                LastPhase = Phase;
                if (bSuccess && Target)
                {
                    // The operation itself commits the authoritative snapshot.
                    // Do not force a correction: this verifies its real publication.
                    UE_LOG(LogRFCombatTransportProbe, Display, TEXT("RF_COMBAT_PHASE phase=%d %s"),
                        Phase, *ReadState(Target));
                }
                else
                {
                    UE_LOG(LogRFCombatTransportProbe, Error, TEXT("RF_COMBAT_FAILURE phase=%d error=%s"), Phase, *Error);
                }
            }
            else if (World->GetNetMode() == NM_Client)
            {
                if (!ProbeTarget.IsValid())
                {
                    for (TActorIterator<ARedFactionCombatTransportTarget> It(World); It; ++It)
                    {
                        ProbeTarget = *It;
                        break;
                    }
                }
                if (auto* Target = ProbeTarget.Get())
                {
                    const FString Role = FString::Printf(TEXT("authority=%d local=%d autonomous=%d"),
                        Target->HasAuthority() ? 1 : 0, Target->IsLocallyControlled() ? 1 : 0,
                        Target->GetLocalRole() == ROLE_AutonomousProxy ? 1 : 0);
                    if (Role != LastObservedRole)
                    {
                        LastObservedRole = Role;
                        UE_LOG(LogRFCombatTransportProbe, Display, TEXT("RF_COMBAT_ROLE %s"), *Role);
                    }
                    const FString State = ReadState(Target);
                    if (State != LastObservedState)
                    {
                        LastObservedState = State;
                        UE_LOG(LogRFCombatTransportProbe, Display, TEXT("RF_COMBAT_OBSERVED %s"), *State);
                    }
                }
            }
            break;
        }
        return true;
    }
}
#endif

void StartRedFactionCombatTransportProbe()
{
#if !UE_BUILD_SHIPPING
    if (FParse::Param(FCommandLine::Get(), TEXT("RFCombatTransportProbe")))
    {
        FParse::Value(FCommandLine::Get(), TEXT("RFCombatProbeControl="), ControlFile);
        ProbeTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickProbe), 0.2f);
    }
#endif
}

void StopRedFactionCombatTransportProbe()
{
#if !UE_BUILD_SHIPPING
    FTSTicker::GetCoreTicker().RemoveTicker(ProbeTicker);
    ProbeTicker.Reset();
    ProbeTarget.Reset();
    ProbeWorld.Reset();
    ControlFile.Reset();
    LastObservedState.Reset();
    LastObservedRole.Reset();
    LastPhase = 0;
#endif
}
