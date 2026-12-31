#include "RedFactionBrowserCharacter.h"

#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionCampaign.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionVehicleActor.h"
#include "RedFactionWeaponParticleFxActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionMissionState, Log, All);

// Seats, shields and disguises that level events give to people.

// ---- At the wheel ----------------------------------------------------------

void ARedFactionBrowserCharacter::SitInVehicle(ARedFactionVehicleActor* Vehicle)
{
    const TWeakObjectPtr<ARedFactionVehicleActor> Former = SeatVehicle;
    if (Former.Get() == Vehicle) return;
    if (Vehicle)
    {
        ClearMissionOrder();
        SeatVehicle = Vehicle;
        // Behind a gun on a stand one can be shot.
        SetActorEnableCollision(Vehicle->IsTurret());
        GetCharacterMovement()->StopMovementImmediately();
        GetCharacterMovement()->DisableMovement();
        if (EquippedWeaponMeshComponent) EquippedWeaponMeshComponent->SetHiddenInGame(true);
        if (!ApplyImportedPlayAnimation(TEXT("none"), false, Vehicle->IsTurret() ? TEXT("ult2_on_turret.mvf") : TEXT("park_jeep_driver.mvf"), false))
            UE_LOG(LogRedFactionMissionState, Warning, TEXT("%s has no pose for the driver's seat."), *GetName());
        return;
    }
    SeatVehicle.Reset();
    ClearOriginalAIScriptedAnimationContext();
    if (EquippedWeaponMeshComponent) EquippedWeaponMeshComponent->SetHiddenInGame(false);
    // Whoever died in the seat stays without the capsule of the living.
    SetCharacterCollisionEnabled(!bDeathCollisionRemoved);
    if (const ARedFactionVehicleActor* Seat = Former.Get(); Seat && !Seat->IsTurret())
    {
        // Out through the door on the driver's side, or the other one.
        const UCapsuleComponent& Capsule = *GetCapsuleComponent();
        const FBox Box = Seat->GetModelBox();
        const FTransform Frame = Seat->GetFrame();
        FCollisionQueryParams Params(TEXT("RedFactionDriverExit"), false, this);
        Params.AddIgnoredActor(Seat);
        for (const double Side : {Box.Min.Y - Capsule.GetScaledCapsuleRadius() - 10.0, Box.Max.Y + Capsule.GetScaledCapsuleRadius() + 10.0})
        {
            const FVector Place = Frame.TransformPosition(FVector(0.0, Side, Box.Min.Z + 15.0)) + FVector(0, 0, Capsule.GetScaledCapsuleHalfHeight());
            if (GetWorld()->OverlapBlockingTestByChannel(Place, FQuat::Identity, ECC_Pawn, Capsule.GetCollisionShape(), Params)) continue;
            SetActorLocationAndRotation(Place, FRotator(0.0, Frame.Rotator().Yaw, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
            break;
        }
    }
    if (!IsCombatDead()) GetCharacterMovement()->SetMovementMode(MOVE_Falling);
}

void ARedFactionBrowserCharacter::SetPlacedBodyInactive(const bool bInactive)
{
    if (!bPlacedByLevel) return;
    // Loose limbs without collision would fall out of the level.
    if (bInactive) DeactivateUnrealRagdoll(true);
    SetMissionInactive(bInactive);
    if (!bInactive) RefreshUnrealRagdollPresentation(URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

// ---- Capek's shield --------------------------------------------------------

void ARedFactionBrowserCharacter::SetMissionShield(const bool bOn)
{
    if (bMissionShield == bOn || (bOn && IsCombatDead())) return;
    bMissionShield = bOn;
    if (!bOn)
    {
        ShowMissionShieldEffect(TEXT("Nano Shield Destroy"), GetActorLocation());
        if (MissionShieldMesh) MissionShieldMesh->DestroyComponent();
        MissionShieldMesh = nullptr;
        return;
    }
    FString Error;
    TArray<FRedFactionMeshSection> Sections;
    if (!URedFactionImportLibrary::LoadVirtualVfxModelSections(this, TEXT("NanoShieldConstant.vfx"), Sections, Error))
    {
        UE_LOG(LogRedFactionMissionState, Warning, TEXT("No shield: %s"), *Error);
        return;
    }
    MissionShieldMesh = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
    MissionShieldMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    MissionShieldMesh->SetCastShadow(false);
    MissionShieldMesh->SetupAttachment(GetRootComponent());
    MissionShieldMesh->SetRelativeRotation(FRotator(0.0, 90.0, 0.0));
    MissionShieldMesh->RegisterComponent();
    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(this, MissionShieldMesh, Sections, false, Error))
        UE_LOG(LogRedFactionMissionState, Warning, TEXT("The shield was not built: %s"), *Error);
}

void ARedFactionBrowserCharacter::ShowMissionShieldEffect(const TCHAR* Clip, const FVector& Place)
{
    FString Error;
    ARedFactionWeaponParticleFxActor::SpawnImpact(this, this, nullptr, Cast<ARedFactionImportedLevelActor>(GetOwner()), Place, {Clip}, {100.0f},
        FVector::UpVector, FVector::UpVector, Error, true);
}

bool ARedFactionBrowserCharacter::ShieldTakesDamage(const float Damage, const FVector& Point)
{
    if (!bMissionShield) return false;
    const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
    if (Now >= NextShieldFlashSeconds)
    {
        NextShieldFlashSeconds = Now + 0.1;
        // A blast reaches the whole body, a bullet one spot.
        const bool bSpot = !Point.IsNearlyZero() && FVector::Dist(Point, GetActorLocation()) < 200.0;
        ShowMissionShieldEffect(Damage >= 50.0f ? TEXT("Nano Shield Big Hit") : TEXT("Nano Shield Small Hit"), bSpot ? Point : GetActorLocation());
    }
    return true;
}

// ---- Undercover ------------------------------------------------------------

void ARedFactionBrowserCharacter::LoadUndercoverBody(const FString& EntityClass)
{
    UndercoverClass = EntityClass;
    RequestedAuthoredEntityClass = EntityClass;
    RequestedAuthoredSkin.Reset();
    // The original makes a new entity here, so what the old one was born with is void.
    NativeClassProtectionSeed.Reset();
    if (!LoadDefaultRedFactionVisual())
        UE_LOG(LogRedFactionMissionState, Warning, TEXT("The body %s was not built."), EntityClass.IsEmpty() ? TEXT("of the player") : *EntityClass);
}

void ARedFactionBrowserCharacter::WearUndercover(const FString& EntityClass, const bool bFromEvent)
{
    if (!HasAuthority() || bPreviewEnemy || IsCombatDead() || GetVehicle() || EntityClass.Equals(UndercoverClass, ESearchCase::IgnoreCase)) return;
    static const TCHAR* const Gun = TEXT("Undercover 12mm handgun");
    FString Error;
    const bool bHolstered = bPlayerWeaponHolstered;
    if (!EntityClass.IsEmpty())
    {
        // The other guns wait where the old clothes are.
        if (UndercoverClass.IsEmpty())
        {
            UndercoverStash = MakeShared<FRedFactionPlayerMemory>();
            CapturePlayerMemory(*UndercoverStash);
        }
        const float Life = CurrentLife;
        StripMissionWeapons();
        LoadUndercoverBody(EntityClass);
        RestoreVitals(Life, 0.0f);
        if (!AcquireWeaponPickup(Gun, FString(), FString(), 125, Error))
            UE_LOG(LogRedFactionMissionState, Warning, TEXT("No gun for the disguise: %s"), *Error);
        ActiveSilencedWeaponKeys.Add(FString(Gun).ToLower());
        if (const int32 Index = FindOwnedWeaponIndexByName(Gun); Index != INDEX_NONE) EquipOwnedWeaponByIndex(Index, false, Error);
    }
    else
    {
        const float Life = CurrentLife;
        const TSharedPtr<FRedFactionPlayerMemory> Stash = MoveTemp(UndercoverStash);
        UndercoverStash.Reset();
        LoadUndercoverBody(FString());
        if (Stash.IsValid())
        {
            FRedFactionPlayerMemory Kept = *Stash;
            Kept.Life = Life;
            // The event gives a whole new suit; walking on only the old one.
            if (bFromEvent) Kept.Armor = MaximumArmor;
            if (!RestorePlayerMemory(Kept, Error))
                UE_LOG(LogRedFactionMissionState, Warning, TEXT("The guns did not come back: %s"), *Error);
        }
    }
    bPlayerWeaponHolstered = bHolstered;
    RefreshEquippedWeaponAttachment();
    UE_LOG(LogRedFactionMissionState, Log, TEXT("The player now goes as %s with %d guns, %s."), UndercoverClass.IsEmpty() ? TEXT("miner1") : *UndercoverClass,
        OwnedWeapons.Num(), *EquippedWeaponName);
}

void ARedFactionBrowserCharacter::CaptureUndercover(FRedFactionPlayerMemory& Out) const
{
    if (UndercoverClass.IsEmpty() || !UndercoverStash.IsValid()) return;
    Out.UndercoverClass = UndercoverClass;
    Out.StashArmor = UndercoverStash->Armor;
    Out.StashNativeReserve = UndercoverStash->NativeReserve;
    Out.StashWeapons = UndercoverStash->Weapons;
    Out.StashSilenced = UndercoverStash->Silenced;
    Out.StashEquipped = UndercoverStash->Equipped;
}

void ARedFactionBrowserCharacter::RestoreUndercover(const FRedFactionPlayerMemory& Memory)
{
    // RestorePlayerMemory also gives the stash back; that says nothing about clothes.
    UndercoverStash.Reset();
    if (!Memory.UndercoverClass.IsEmpty())
    {
        UndercoverStash = MakeShared<FRedFactionPlayerMemory>();
        UndercoverStash->bNativeInventory = Memory.bNativeInventory;
        UndercoverStash->Armor = Memory.StashArmor;
        UndercoverStash->NativeReserve = Memory.StashNativeReserve;
        UndercoverStash->Weapons = Memory.StashWeapons;
        UndercoverStash->Silenced = Memory.StashSilenced;
        UndercoverStash->Equipped = Memory.StashEquipped;
    }
    if (!Memory.UndercoverClass.Equals(UndercoverClass, ESearchCase::IgnoreCase)) LoadUndercoverBody(Memory.UndercoverClass);
}

FString ARedFactionBrowserCharacter::ResolveUndercoverHand(const FString& TextureName) const
{
    if (!UndercoverClass.Equals(TEXT("parker_sci"), ESearchCase::IgnoreCase)) return TextureName;
    return TextureName.Replace(TEXT("suithand01"), TEXT("scientisthand1")).Replace(TEXT("suithand02"), TEXT("scientisthand2"));
}
