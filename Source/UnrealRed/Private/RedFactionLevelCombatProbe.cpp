#include "RedFactionLevelCombatProbe.h"

#if !UE_BUILD_SHIPPING
#include "RedFactionCombatTransportTarget.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionWeaponProjectileActor.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/CapsuleComponent.h"
#include "ProceduralMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogRFLevelCombatProbe, Log, All);

// Calls the same entry points as local input and normal spawn placement.
// It does not bypass RPC readiness or modify character combat internals.
class FRedFactionLevelCombatProbeAccess
{
public:
    static FString ShadowRootState(const ARedFactionBrowserCharacter* Body)
    {
        if (!Body->LoadedVisualMeshAsset.IsValid() || !Body->CharacterVisualMeshComponent)
        {
            return FString();
        }
        FVector LocalRoot = FVector::ZeroVector;
        for (int32 Index = 0; Index < Body->LoadedVisualMeshAsset->Bones.Num(); ++Index)
        {
            if (Body->LoadedVisualMeshAsset->Bones[Index].ParentIndex < 0)
            {
                if (!Body->CurrentBoneTransforms.IsValidIndex(Index)) { return FString(); }
                LocalRoot = Body->CurrentBoneTransforms[Index].GetLocation();
                break;
            }
        }
        const FVector ModelRoot = Body->CharacterVisualMeshComponent->GetComponentTransform().TransformPosition(LocalRoot);
        const FVector CapsuleBase = Body->GetActorLocation() - FVector::UpVector * Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        return FString::Printf(TEXT("matched=%d vertices=%d root_offset=%.3f cache=%d root=%s base=%s radius=%.3f tick=%d paused=%d sections=%d source_radius=%.3f"),
            Body->OriginalProjectedShadowGeometryCacheKey.bValid && ModelRoot.Equals(Body->OriginalProjectedShadowGeometryCacheKey.SourceEntityRoot, 0.01) ? 1 : 0,
            Body->OriginalProjectedShadowCachedPositions.Num(), FVector::Distance(ModelRoot, CapsuleBase),
            Body->OriginalProjectedShadowGeometryCacheKey.bValid ? 1 : 0, *ModelRoot.ToString(), *CapsuleBase.ToString(),
            Body->GetCapsuleComponent()->GetScaledCapsuleRadius(), Body->IsActorTickEnabled() ? 1 : 0,
            Body->bPreviewWorldPaused ? 1 : 0, Body->OriginalProjectedShadowMeshComponent->GetNumSections(),
            Body->OriginalProjectedShadowGeometryCacheKey.SourceRadiusCentimeters);
    }
    static FString LockState(const ARedFactionBrowserPlayerController* Controller, const AActor* Target)
    {
        const bool Authority = Controller->HasAuthority();
        return FString::Printf(TEXT("active=%d ready=%d target=%d"),
            Authority ? Controller->bAuthoritativeWeaponAltLockActive : Controller->bWeaponAltLockActive,
            Authority ? Controller->bAuthoritativeWeaponAltLockReady : Controller->bWeaponAltLockReady,
            Authority ? Controller->AuthoritativeWeaponAltLockTarget.Get() == Target : Controller->WeaponAltLockTarget.Get() == Target);
    }
    static FString ProjectileState(const ARedFactionWeaponProjectileActor* Projectile, const AActor* Target)
    {
        return FString::Printf(TEXT("configured=%d homing=%d target=%d impact=%u presented=%u"),
            Projectile->PresentationSnapshot.bConfigured, Projectile->bHoming,
            Projectile->HomingTarget.Get() == Target, Projectile->ImpactPresentationSnapshot.Sequence,
            Projectile->LastPresentedImpactSequence);
    }
    static void HoldLock(ARedFactionBrowserPlayerController* Controller, AActor* Target)
    {
        if (Controller->IsBrowserVisible()) { Controller->ToggleBrowser(); }
        if (Controller->IsDevMenuVisible()) { Controller->ToggleDevMenu(); }
        Controller->BeginHeldWeaponFire(true);
        Controller->ClientConfirmWeaponAltLockReady_Implementation(Controller->WeaponAltLockRequestId - 1, Target);
        if (Controller->ConfirmedWeaponAltLockTarget.IsValid())
        {
            UE_LOG(LogTemp, Error, TEXT("RF_LEVEL_FAILURE stale lock acknowledgement accepted"));
        }
        else { UE_LOG(LogTemp, Display, TEXT("RF_LOCK_STALE_ACK_IGNORED")); }

    }
    static void ReleaseLock(ARedFactionBrowserPlayerController* Controller)
    {
        Controller->ReleaseHeldWeaponFire(true);
    }
    static bool RequestRespawn(ARedFactionBrowserPlayerController* Controller)
    {
        return Controller->TryRequestPlayerRespawn(false);
    }
    static bool IsReloading(const ARedFactionBrowserCharacter* Character)
    {
        return Character->ReloadWeaponIndex != INDEX_NONE;
    }
    static void Reload(ARedFactionBrowserPlayerController* Controller)
    {
        Controller->HandleReload();
    }
    static bool SpawnLocation(ARedFactionBrowserPlayerController* Controller,
        ARedFactionImportedLevelActor* Level, FVector& Position, FRotator& Rotation)
    {
        return Controller->FindPreferredLevelSpawn(Level, Position, Rotation);
    }
    static bool StaleFire(ARedFactionBrowserPlayerController* Controller, ARedFactionImportedLevelActor* Level)
    {
        if (!Controller->PredictWeaponFireRound(false, false)) { return false; }
        Controller->ServerHandleGeomodFire(false, Level, Level->GetImportedLevelGeneration() - 1);
        return true;
    }
    static void Fire(ARedFactionBrowserPlayerController* Controller)
    {
        if (Controller->IsBrowserVisible()) { Controller->ToggleBrowser(); }
        if (Controller->IsDevMenuVisible()) { Controller->ToggleDevMenu(); }
        Controller->BeginHeldWeaponFire(false);
        Controller->ReleaseHeldWeaponFire(false);
    }
};

namespace
{
    FTSTicker::FDelegateHandle Ticker;
    FString ControlFile;
    int32 LastPhase = 0;
    FString LastState;
    TWeakObjectPtr<APlayerState> RespawnPlayer;
    bool bDeathReadyLogged = false;
    bool bFreshBodyLogged = false;
    bool bOverlapLogged = false;
    bool bEarlyRespawn = false;
    bool bRocketLock = false;
    FString LastLockState;
    FString LastProjectileState;
    FString LastIdentity;
    FString LastShadowRoot;
    TSet<FString> ObservedBodyIdentities;

    int64 ReadyGeneration = 0;
    TWeakObjectPtr<UWorld> LastWorld;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TWeakObjectPtr<ARedFactionCombatTransportTarget> Shooter;
    TWeakObjectPtr<ARedFactionCombatTransportVictim> Victim;

    FString State()
    {
        if (!Shooter.IsValid() || !Victim.IsValid()) { return FString(); }
        FRedFactionHUDStatusSnapshot Fire, Hit;
        Shooter->GetRetailHUDStatusSnapshot(Fire);
        Victim->GetRetailHUDStatusSnapshot(Hit);
        return FString::Printf(TEXT("loaded=%d reserve=%d life=%.3f armor=%.3f dead=%d reload=%d"),
            Fire.LoadedAmmo, Fire.ReserveAmmo, Hit.CurrentLife, Hit.CurrentArmor,
            Victim->IsCombatDead() ? 1 : 0,
            FRedFactionLevelCombatProbeAccess::IsReloading(Shooter.Get()) ? 1 : 0);
    }

    template <typename T> T* SpawnBody(UWorld* World, const FVector& Location, const FRotator& Rotation)
    {
        FActorSpawnParameters Params;
        Params.bDeferConstruction = true;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        T* Body = World->SpawnActor<T>(Location, Rotation, Params);
        if (Body)
        {
            if (T::StaticClass() == ARedFactionCombatTransportTarget::StaticClass())
            {
                FParse::Value(FCommandLine::Get(), TEXT("RFProbeCharacterIndex="), Body->RequestedCharacterIndex);
            }
            Body->bAlwaysRelevant = true;
            Body->SetMultiplayerRules(true);
            Body->FinishSpawning(Body->GetActorTransform());
            if (!FParse::Param(FCommandLine::Get(), TEXT("RFShadowRootProbe")))
            {
                Body->GetCharacterMovement()->DisableMovement();
            }
        }
        return Body;
    }

    bool Tick(float)
    {
        if (!GEngine) { return true; }
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || !World->IsGameWorld() || !World->HasBegunPlay()) { continue; }
            if (LastWorld.Get() != World)
            {
                LastWorld = World;
                Level.Reset(); Shooter.Reset(); Victim.Reset();
                LastPhase = 0; LastState.Reset(); ReadyGeneration = 0;
                RespawnPlayer.Reset(); bDeathReadyLogged = false; bFreshBodyLogged = false; bOverlapLogged = false;
                LastLockState.Reset(); LastProjectileState.Reset(); LastIdentity.Reset(); LastShadowRoot.Reset(); ObservedBodyIdentities.Reset();
            }
            auto* GameState = World->GetGameState<ARedFactionMultiplayerGameState>();
            if (!GameState) { return true; }
            if (!Level.IsValid())
            {
                Level = GameState->GetSessionSnapshot().ImportedLevelActor.Get();
            }
            if (Level.IsValid() && Level->IsImportedLevelReadyForNetworkGameplay() && ReadyGeneration != Level->GetImportedLevelGeneration())
            {
                if (World->GetNetMode() != NM_Client ||
                    (World->GetFirstPlayerController() &&
                        GameState->CanPlayerMutateImportedLevel(
                            World->GetFirstPlayerController()->GetPlayerState<ARedFactionMultiplayerPlayerState>(),
                            Level.Get(), Level->GetImportedLevelGeneration())))
                {
                    ReadyGeneration = Level->GetImportedLevelGeneration();
                    UE_LOG(LogRFLevelCombatProbe, Display,
                        TEXT("RF_LEVEL_READY generation=%lld bytes=%lld hash=%lld"),
                        Level->GetImportedLevelGeneration(), Level->GetImportedLevelContentByteCount(),
                        Level->GetImportedLevelContentHash());
                }
            }
            FString Command;
            if (!FFileHelper::LoadFileToString(Command, *ControlFile)) { return true; }
            const int32 Phase = FCString::Atoi(*Command);
            if (Phase >= 10 || bRocketLock)
            {
                for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
                {
                    if (auto* Controller = Cast<ARedFactionBrowserPlayerController>(It->Get()))
                    {
                        if (Controller->GetRespawnPipeline() != ERedFactionRespawnPipeline::Original)
                        {
                            Controller->SetRespawnPipeline(ERedFactionRespawnPipeline::Original);
                        }
                    }
                }
                if (!RespawnPlayer.IsValid() && Shooter.IsValid())
                {
                    RespawnPlayer = Shooter->GetPlayerState();
                }
            }
            if (World->GetNetMode() == NM_DedicatedServer || World->GetNetMode() == NM_ListenServer)
            {
                if (Phase > LastPhase)
                {
                    FString Error;
                    bool bSuccess = false;
                    if (Phase == 1 && !Level.IsValid())
                    {
                        auto* Imported = World->SpawnActor<ARedFactionImportedLevelActor>();
                        if (Imported)
                        {
                            Imported->VirtualLevelFileName = TEXT("dm01.rfl");
                            Imported->RoomIndex = INDEX_NONE;
                            Imported->bIncludeTransparent = false;
                            Imported->bIncludeSkyRooms = false;
                            Imported->bCreateCollision = true;
                            Imported->bImportOnBeginPlay = false;
                            Imported->bEnableUnrealGeo = true;
                            Imported->bPartitionLargeUnrealGeoSections = true;
                            bSuccess = Imported->ImportNow(Error);
                            if (bSuccess) { Level = Imported; }
                            else { Imported->Destroy(); }
                        }
                    }
                    else if (Phase == 2 && Level.IsValid())
                    {
                        auto* Owner = Cast<ARedFactionBrowserPlayerController>(World->GetFirstPlayerController());
                        FVector Position; FRotator Rotation;
                        if (Owner && FRedFactionLevelCombatProbeAccess::SpawnLocation(Owner, Level.Get(), Position, Rotation))
                        {
                            Shooter = SpawnBody<ARedFactionCombatTransportTarget>(World, Position, Rotation);
                            Victim = SpawnBody<ARedFactionCombatTransportVictim>(World, Position + Rotation.Vector() * 180.0f, Rotation);
                            if (Shooter.IsValid() && Victim.IsValid())
                            {
                                Owner->Possess(Shooter.Get());
                                if (!FParse::Param(FCommandLine::Get(), TEXT("RFShadowRootProbe")))
                                {
                                    Shooter->GetCharacterMovement()->DisableMovement();
                                }
                                const FString Weapon = FParse::Param(FCommandLine::Get(), TEXT("RFBurstCombatProbe"))
                                    ? TEXT("Assault Rifle") : (bRocketLock ? TEXT("Rocket Launcher") : TEXT("12mm handgun"));
                                bSuccess = Shooter->AcquireWeaponPickup(Weapon, FString(), FString(), 60, Error) &&
                                    Shooter->EquipWeaponSelectorChoice(Weapon, Error);
                                // Use the authored initial facing; aim only after possession
                                // and the camera cache have reached the new pawn.
                                Owner->SetControlRotation(Rotation);
                                Owner->ClientSetRotation(Rotation, false);
                            }
                        }
                    }
                    else if (Phase == 3 && Shooter.IsValid() && Victim.IsValid())
                    {
                        auto* Owner = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController());
                        if (Owner)
                        {
                            FVector Eye; FRotator View;
                            Owner->GetPlayerViewPoint(Eye, View);
                            const FRotator Aim = (Victim->GetActorLocation() + FVector(0, 0, 20) - Eye).Rotation();
                            Owner->SetControlRotation(Aim);
                            Owner->ClientSetRotation(Aim, false);
                            FTransform Muzzle; FString Anchor;
                            Shooter->GetEquippedWeaponFireTransform(false, Muzzle, Anchor);
                            UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LEVEL_AIM_READY eye=%s shooter=%s muzzle=%s victim=%s aim=%s"),
                                *Eye.ToString(), *Shooter->GetActorLocation().ToString(), *Muzzle.GetLocation().ToString(),
                                *Victim->GetActorLocation().ToString(), *Aim.ToString());
                            bSuccess = true;
                        }
                    }
                    else if (bRocketLock && (Phase == 20 || Phase == 21) && Shooter.IsValid() && Victim.IsValid())
                    {
                        if (auto* Owner = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController()))
                        {
                            FVector Eye; FRotator View;
                            Owner->GetPlayerViewPoint(Eye, View);
                            FRotator Aim = (Victim->GetActorLocation() + FVector(0, 0, 20) - Eye).Rotation();
                            if (Phase == 20) { Aim.Yaw += 180.0f; }
                            Owner->SetControlRotation(Aim);
                            Owner->ClientSetRotation(Aim, false);
                            UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LOCK_AIM phase=%d"), Phase);
                            bSuccess = true;
                        }
                    }
                    else if (Phase == 4 || Phase == 6 || Phase == 8 || Phase == 9 || Phase == 11 || Phase == 24 || (bRocketLock && (Phase == 22 || Phase == 23))) { bSuccess = true; }
                    else if (Phase == 5 && Level.IsValid())
                    {
                        bSuccess = Level->ImportNow(Error);
                    }
                    else if (Phase == 10 && Shooter.IsValid())
                    {
                        bSuccess = Shooter->ApplyDecodedWeaponDamage(10000.0f, nullptr, Error);
                    }
                    else if (Phase == 7)
                    {
                        UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LEVEL_REJECTION_CHECK %s"), *State());
                        bSuccess = true;
                    }
                    LastPhase = Phase;
                    if (!bSuccess)
                    {
                        UE_LOG(LogRFLevelCombatProbe, Error, TEXT("RF_LEVEL_FAILURE phase=%d error=%s"), Phase, *Error);
                    }
                    else { UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LEVEL_PHASE phase=%d"), Phase); }
                }
            }
            else if (World->GetNetMode() == NM_Client)
            {
                if (!Shooter.IsValid())
                {
                    for (TActorIterator<ARedFactionCombatTransportTarget> It(World); It; ++It) { Shooter = *It; break; }
                }
                if (!Victim.IsValid())
                {
                    for (TActorIterator<ARedFactionCombatTransportVictim> It(World); It; ++It) { Victim = *It; break; }
                }
                if ((Phase == 4 || (bRocketLock && Phase == 22)) && LastPhase < Phase && Shooter.IsValid() && Shooter->IsLocallyControlled() && Level.IsValid() && ReadyGeneration == Level->GetImportedLevelGeneration())
                {
                    auto* Owner = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController());
                    if (Owner)
                    {
                        const FString Before = State();
                        if (bRocketLock) { FRedFactionLevelCombatProbeAccess::HoldLock(Owner, Victim.Get()); }
                        else { FRedFactionLevelCombatProbeAccess::Fire(Owner); }
                        UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LEVEL_CLIENT_TRIGGER before=[%s] after=[%s]"),
                            *Before, *State());
                        LastPhase = Phase;
                    }
                }
            }
            if (bRocketLock && Phase == 23 && LastPhase < 23 &&
                World->GetNetMode() == NM_Client && Shooter.IsValid() && Shooter->IsLocallyControlled())
            {
                if (auto* Owner = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController()))
                {
                    FRedFactionLevelCombatProbeAccess::ReleaseLock(Owner);
                    UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LOCK_RELEASE"));
                    LastPhase = 23;
                }
            }
            if (World->GetNetMode() == NM_Client && Phase == 6 && LastPhase < 6 &&
                Shooter.IsValid() && Shooter->IsLocallyControlled() && Level.IsValid())
            {
                auto* Owner = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController());
                const FString Before = State();
                if (Owner && FRedFactionLevelCombatProbeAccess::StaleFire(Owner, Level.Get()))
                {
                    UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LEVEL_CLIENT_STALE before=[%s] after=[%s]"),
                        *Before, *State());
                }
                else { UE_LOG(LogRFLevelCombatProbe, Error, TEXT("RF_LEVEL_FAILURE stale prediction not admitted")); }
                LastPhase = 6;
            }
            if (World->GetNetMode() == NM_Client && (Phase == 8 || Phase == 9) && LastPhase < Phase &&
                Shooter.IsValid() && Shooter->IsLocallyControlled() && Level.IsValid() &&
                ReadyGeneration == Level->GetImportedLevelGeneration())
            {
                if (auto* Owner = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController()))
                {
                    const FString Before = State();
                    if (Phase == 8) { FRedFactionLevelCombatProbeAccess::Reload(Owner); }
                    else { FRedFactionLevelCombatProbeAccess::Fire(Owner); }
                    UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LEVEL_CLIENT_RELOAD_CHECK phase=%d before=[%s] after=[%s]"),
                        Phase, *Before, *State());
                    LastPhase = Phase;
                }
            }
            if (Phase >= 10 && Shooter.IsValid() && Shooter->IsCombatDead() &&
                (bEarlyRespawn || Shooter->IsDeathPresentationFinalized()) && !bDeathReadyLogged &&
                GameState->GetServerWorldTimeSeconds() >= Shooter->GetCombatDeathTimeSeconds() + 1.05)
            {
                bDeathReadyLogged = true;
                UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_RESPAWN_DEATH_READY local=%.3f server=%.3f death=%.3f"),
                    World->GetTimeSeconds(), GameState->GetServerWorldTimeSeconds(), Shooter->GetCombatDeathTimeSeconds());
            }
            if (Phase == 11 && LastPhase < 11 && World->GetNetMode() == NM_Client &&
                Shooter.IsValid() && Shooter->IsLocallyControlled() && bDeathReadyLogged)
            {
                auto* Owner = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController());
                const bool bAdmitted = Owner && FRedFactionLevelCombatProbeAccess::RequestRespawn(Owner);
                UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_RESPAWN_REQUEST admitted=%d local=%.3f server=%.3f death=%.3f finalized=%d"),
                    bAdmitted ? 1 : 0, World->GetTimeSeconds(), GameState->GetServerWorldTimeSeconds(), Shooter->GetCombatDeathTimeSeconds(),
                    Shooter->IsDeathPresentationFinalized() ? 1 : 0);
                LastPhase = 11;
            }
            if (Phase >= 11 && RespawnPlayer.IsValid() && !bFreshBodyLogged)
            {
                int32 Corpses = 0;
                ARedFactionBrowserCharacter* Fresh = nullptr;
                for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
                {
                    if (It->IsMultiplayerCorpse()) { ++Corpses; }
                    if (It->GetPlayerState() == RespawnPlayer.Get() && !It->IsCombatDead() && *It != Shooter.Get()) { Fresh = *It; }
                }
                if (Fresh && Shooter.IsValid() && !Shooter->IsDeathPresentationFinalized() && !bOverlapLogged)
                {
                    UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_RESPAWN_OVERLAP corpses=%d old_dead=%d old_finalized=0 fresh_dead=%d"),
                        Corpses, Shooter->IsCombatDead() ? 1 : 0, Fresh->IsCombatDead() ? 1 : 0);
                    bOverlapLogged = true;
                }
                if (Fresh && Corpses > 0 && !Shooter.IsValid())
                {
                    FRedFactionHUDStatusSnapshot HUD;
                    Fresh->GetRetailHUDStatusSnapshot(HUD);
                    UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_RESPAWN_FRESH life=%.3f armor=%.3f corpses=%d local=%d character=%d"),
                        HUD.CurrentLife, HUD.CurrentArmor, Corpses, Fresh->IsLocallyControlled() ? 1 : 0,
                        Fresh->CharacterMetadata.ResolvedCharacterIndex);
                    bFreshBodyLogged = true;
                }
            }
            if (bRocketLock && Phase >= 4 && Shooter.IsValid() && Victim.IsValid())
            {
                if (auto* Controller = Cast<ARedFactionBrowserPlayerController>(Shooter->GetController()))
                {
                    const FString Lock = FRedFactionLevelCombatProbeAccess::LockState(Controller, Victim.Get());
                    if (Lock != LastLockState)
                    {
                        LastLockState = Lock;
                        UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LOCK_STATE %s"), *Lock);
                    }
                }
                for (TActorIterator<ARedFactionWeaponProjectileActor> It(World); It; ++It)
                {
                    if (It->GetOwner() != Shooter.Get()) { continue; }
                    const FString Projectile = FRedFactionLevelCombatProbeAccess::ProjectileState(*It, Victim.Get());
                    if (Projectile != LastProjectileState)
                    {
                        LastProjectileState = Projectile;
                        UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_ROCKET_STATE %s"), *Projectile);
                    }
                }
            }
            if (Shooter.IsValid())
            {
                const FString Identity = FString::Printf(TEXT("requested=%d resolved=%d"),
                    Shooter->RequestedCharacterIndex, Shooter->CharacterMetadata.ResolvedCharacterIndex);
                if (Identity != LastIdentity)
                {
                    LastIdentity = Identity;
                    UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_IDENTITY %s"), *Identity);
                }
            }
            if (Phase == 24)
            {
                for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
                {
                    FRedFactionHUDStatusSnapshot HUD;
                    It->GetRetailHUDStatusSnapshot(HUD);
                    const APlayerState* Player = It->GetPlayerState();
                    const FString Body = FString::Printf(
                        TEXT("actor=%s player=%d character=%d corpse=%d dead=%d life=%.3f local=%d"),
                        *It->GetName(), Player ? Player->GetPlayerId() : INDEX_NONE,
                        It->CharacterMetadata.ResolvedCharacterIndex, It->IsMultiplayerCorpse() ? 1 : 0,
                        It->IsCombatDead() ? 1 : 0, HUD.CurrentLife, It->IsLocallyControlled() ? 1 : 0);
                    if (!ObservedBodyIdentities.Contains(Body))
                    {
                        ObservedBodyIdentities.Add(Body);
                        UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_BODY_IDENTITY %s"), *Body);
                    }
                }
            }
            if (Shooter.IsValid() && FParse::Param(FCommandLine::Get(), TEXT("RFShadowRootProbe")))
            {
                if (World->GetNetMode() == NM_Client && World->GetFirstPlayerController() &&
                    World->GetFirstPlayerController()->GetViewTarget() != Shooter.Get())
                {
                    World->GetFirstPlayerController()->SetViewTarget(Shooter.Get());
                }
                const FString Shadow = FRedFactionLevelCombatProbeAccess::ShadowRootState(Shooter.Get());
                if (!Shadow.IsEmpty() && Shadow != LastShadowRoot)
                {
                    LastShadowRoot = Shadow;
                    UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_SHADOW_ROOT %s"), *Shadow);
                }
            }
            const FString Observed = State();
            if (!Observed.IsEmpty() && Observed != LastState)
            {
                LastState = Observed;
                UE_LOG(LogRFLevelCombatProbe, Display, TEXT("RF_LEVEL_STATE %s"), *Observed);
            }
            break;
        }
        return true;
    }
}
#endif

void StartRedFactionLevelCombatProbe()
{
#if !UE_BUILD_SHIPPING
    if (FParse::Param(FCommandLine::Get(), TEXT("RFLevelCombatProbe")))
    {
        bRocketLock = FParse::Param(FCommandLine::Get(), TEXT("RFRocketLockProbe"));
        bEarlyRespawn = FParse::Param(FCommandLine::Get(), TEXT("RFEarlyRespawnProbe"));
        FParse::Value(FCommandLine::Get(), TEXT("RFCombatProbeControl="), ControlFile);
        Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick), 0.2f);
    }
#endif
}

void StopRedFactionLevelCombatProbe()
{
#if !UE_BUILD_SHIPPING
    FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
    Ticker.Reset(); Level.Reset(); Shooter.Reset(); Victim.Reset(); LastWorld.Reset();
    LastPhase = 0; LastState.Reset(); ReadyGeneration = 0; ControlFile.Reset();
    RespawnPlayer.Reset(); bDeathReadyLogged = false; bFreshBodyLogged = false; bOverlapLogged = false;
                LastLockState.Reset(); LastProjectileState.Reset(); LastIdentity.Reset(); LastShadowRoot.Reset(); ObservedBodyIdentities.Reset();
#endif
}
