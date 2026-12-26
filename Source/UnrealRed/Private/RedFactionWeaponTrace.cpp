#include "RedFactionWeaponTrace.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionCombatMath.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportedMeshActor.h"

namespace
{
    constexpr int32 MaximumPiercingContacts = 16;
    constexpr float ContactAdvanceCentimeters = 2.0f;
    constexpr float RfUnitsToUnrealCentimeters = 100.0f;

    float ResolveUsableCollisionRadiusCentimeters(const float DecodedRadius)
    {
        return FMath::IsFinite(DecodedRadius) &&
                DecodedRadius > KINDA_SMALL_NUMBER
            ? DecodedRadius
            : ContactAdvanceCentimeters;
    }

    float ResolveCharacterCollisionRadiusCentimeters(
        const ARedFactionBrowserCharacter& Character)
    {
        const float DecodedRadius = Character.CharacterMetadata.CollisionRadius;
        if (FMath::IsFinite(DecodedRadius) &&
            DecodedRadius > KINDA_SMALL_NUMBER)
        {
            return DecodedRadius;
        }

        return ResolveUsableCollisionRadiusCentimeters(
            Character.GetSimpleCollisionRadius());
    }

    ARedFactionBrowserCharacter* ResolveHitCharacter(const FHitResult& Hit)
    {
        ARedFactionBrowserCharacter* HitCharacter =
            Cast<ARedFactionBrowserCharacter>(Hit.GetActor());
        if (!HitCharacter && Hit.GetActor())
        {
            HitCharacter = Cast<ARedFactionBrowserCharacter>(Hit.GetActor()->GetOwner());
        }
        return HitCharacter;
    }

    ARedFactionImportedMeshActor* ResolveHitClutter(const FHitResult& Hit)
    {
        ARedFactionImportedMeshActor* HitClutter =
            Cast<ARedFactionImportedMeshActor>(Hit.GetActor());
        return IsValid(HitClutter) && HitClutter->GetSourceClutterIndex() != INDEX_NONE
            ? HitClutter
            : nullptr;
    }

    // RF.exe 0x52F1B0 skips every ShowSky face unless the query asks for sky
    // (flag 0x800), so a shot into the sky leaves no mark at all.
    bool IsSkyContact(const FHitResult& Hit)
    {
        const ARedFactionImportedLevelActor* Level =
            Cast<ARedFactionImportedLevelActor>(Hit.GetActor());
        return Level && Level->IsSkyImpact(Hit);
    }

    bool IsActorIgnoredByQuery(
        const FCollisionQueryParams& QueryParams,
        const AActor* Actor)
    {
        return Actor && QueryParams.GetIgnoredSourceObjects().Contains(
            Actor->GetUniqueID());
    }
}

bool RedFactionWeaponTrace::TraceWeaponShot(
    UWorld* World,
    const FVector& TraceStart,
    const FVector& TraceEnd,
    const FRedFactionWeaponRuntimeProfile& WeaponProfile,
    const FCollisionQueryParams& BaseQueryParams,
    FHitResult& OutHit)
{
    OutHit = FHitResult();
    if (!World ||
        TraceStart.ContainsNaN() ||
        TraceEnd.ContainsNaN() ||
        (TraceEnd - TraceStart).IsNearlyZero())
    {
        return false;
    }

    FCollisionQueryParams WeaponQueryParams = BaseQueryParams;
    WeaponQueryParams.bReturnFaceIndex = true;

    if (!WeaponProfile.bUseMultiplayerRules)
    {
        if (!World->LineTraceSingleByChannel(
                OutHit,
                TraceStart,
                TraceEnd,
                ECC_Visibility,
                WeaponQueryParams))
        {
            return false;
        }
        if (IsSkyContact(OutHit))
        {
            OutHit = FHitResult();
            return false;
        }
        return true;
    }

    // RF.exe sub_4D43E0 resolves world first, then compares every eligible
    // character against the stock AABB or custom VMesh policy. Strip Unreal
    // capsule contacts from the ordinary trace and insert analytic character
    // contacts below, preserving strict nearest-contact replacement.
    FCollisionQueryParams NonCharacterQueryParams = WeaponQueryParams;
    FHitResult NonCharacterHit;
    bool bHasNonCharacterHit = false;
    constexpr int32 MaximumRejectedCapsuleContacts = 128;
    for (int32 RejectedContactCount = 0;
         RejectedContactCount < MaximumRejectedCapsuleContacts;
         ++RejectedContactCount)
    {
        FHitResult CandidateHit;
        if (!World->LineTraceSingleByChannel(
                CandidateHit,
                TraceStart,
                TraceEnd,
                ECC_Visibility,
                NonCharacterQueryParams))
        {
            break;
        }

        ARedFactionBrowserCharacter* HitCharacter =
            ResolveHitCharacter(CandidateHit);
        if (!HitCharacter)
        {
            NonCharacterHit = CandidateHit;
            bHasNonCharacterHit = true;
            break;
        }

        NonCharacterQueryParams.AddIgnoredActor(HitCharacter);
        if (CandidateHit.GetActor() &&
            CandidateHit.GetActor() != HitCharacter)
        {
            NonCharacterQueryParams.AddIgnoredActor(
                CandidateHit.GetActor());
        }
    }

    // The sky ends the shot's reach but is never the thing that was hit.
    float BestTime = bHasNonCharacterHit
        ? NonCharacterHit.Time
        : 1.0f;
    const bool bEndsInSky = bHasNonCharacterHit && IsSkyContact(NonCharacterHit);
    bool bHasBestHit = bHasNonCharacterHit && !bEndsInSky;
    if (bHasBestHit)
    {
        OutHit = NonCharacterHit;
    }

    for (TActorIterator<ARedFactionBrowserCharacter> CharacterIterator(World);
         CharacterIterator;
         ++CharacterIterator)
    {
        ARedFactionBrowserCharacter* CandidateCharacter =
            *CharacterIterator;
        if (!IsValid(CandidateCharacter) ||
            IsActorIgnoredByQuery(BaseQueryParams, CandidateCharacter))
        {
            continue;
        }

        FHitResult CharacterHit;
        if (!CandidateCharacter->ResolveRetailMultiplayerWeaponContact(
                TraceStart,
                TraceEnd,
                WeaponProfile.bMultiMeshCollide,
                WeaponProfile.MultiBoundingBoxSizeFactor,
                WeaponProfile.ProjectileCollisionRadius,
                CharacterHit))
        {
            continue;
        }

        if ((!bHasBestHit && !bEndsInSky) || CharacterHit.Time < BestTime)
        {
            OutHit = CharacterHit;
            BestTime = CharacterHit.Time;
            bHasBestHit = true;
        }
    }

    return bHasBestHit;
}

bool RedFactionWeaponTrace::TracePiercingShot(
    UWorld* World,
    ARedFactionImportedLevelActor* LevelActor,
    const FVector& TraceStart,
    const FVector& TraceDirection,
    const float TraceDistance,
    const FRedFactionWeaponRuntimeProfile& WeaponProfile,
    const FCollisionQueryParams& BaseQueryParams,
    TArray<FRedFactionPiercingContact>& OutContacts)
{
    OutContacts.Reset();
    FVector CurrentDirection = TraceDirection.GetSafeNormal();
    if (!World ||
        !IsValid(LevelActor) ||
        !WeaponProfile.bPiercing ||
        WeaponProfile.PiercingPower <= 0.0f ||
        TraceDistance <= 0.0f ||
        CurrentDirection.IsNearlyZero())
    {
        return false;
    }

    FVector CurrentStart = TraceStart;
    float RemainingDistance = TraceDistance;
    float RemainingPower = WeaponProfile.PiercingPower;
    FCollisionQueryParams QueryParams = BaseQueryParams;
    UPrimitiveComponent* LevelMeshComponent = LevelActor->ProceduralMeshComponent.Get();

    for (int32 ContactIndex = 0;
         ContactIndex < MaximumPiercingContacts &&
             RemainingDistance > ContactAdvanceCentimeters &&
             RemainingPower > 0.0f;
         ++ContactIndex)
    {
        FHitResult Hit;
        if (!TraceWeaponShot(
                World,
                CurrentStart,
                CurrentStart + CurrentDirection * RemainingDistance,
                WeaponProfile,
                QueryParams,
                Hit) ||
            !Hit.Component.IsValid())
        {
            break;
        }

        ARedFactionBrowserCharacter* HitCharacter = ResolveHitCharacter(Hit);
        ARedFactionImportedMeshActor* HitClutter = ResolveHitClutter(Hit);
        const bool bHitImportedLevel =
            Hit.GetActor() == LevelActor || Hit.Component.Get() == LevelMeshComponent;
        if (!HitCharacter && !HitClutter && !bHitImportedLevel)
        {
            break;
        }

        FRedFactionPiercingContact& Contact = OutContacts.AddDefaulted_GetRef();
        Contact.Hit = Hit;
        Contact.HitCharacter = HitCharacter;
        Contact.HitClutter = HitClutter;
        Contact.IncomingDirection = CurrentDirection;
        Contact.OutgoingDirection = CurrentDirection;
        Contact.RemainingPowerBefore = RemainingPower;
        Contact.RemainingPowerAfter = RemainingPower;
        Contact.bHitImportedLevel = bHitImportedLevel;

        const float TravelToContact = FVector::Distance(CurrentStart, Hit.ImpactPoint);
        RemainingDistance = FMath::Max(RemainingDistance - TravelToContact, 0.0f);

        if (HitCharacter)
        {
            const float TargetCollisionRadiusCentimeters =
                ResolveCharacterCollisionRadiusCentimeters(*HitCharacter);
            Contact.DamageScale = RedFactionCombat::ResolvePiercingDamageScale(
                true,
                RemainingPower,
                WeaponProfile.PiercingPower);
            RemainingPower = RedFactionCombat::ConsumePiercingObjectPowerCentimeters(
                RemainingPower,
                TargetCollisionRadiusCentimeters);
            Contact.RemainingPowerAfter = RemainingPower;
            Contact.bTerminal = RemainingPower <= 0.0f;
            Contact.Outcome = Contact.bTerminal
                ? ERedFactionPiercingContactOutcome::Stop
                : ERedFactionPiercingContactOutcome::PenetrateCharacter;
            if (Contact.bTerminal)
            {
                break;
            }

            QueryParams.AddIgnoredActor(HitCharacter);
            if (Hit.GetActor() && Hit.GetActor() != HitCharacter)
            {
                QueryParams.AddIgnoredActor(Hit.GetActor());
            }
            CurrentStart = Hit.ImpactPoint +
                CurrentDirection * TargetCollisionRadiusCentimeters;
            RemainingDistance = FMath::Max(
                RemainingDistance - TargetCollisionRadiusCentimeters,
                0.0f);
            continue;
        }

        if (HitClutter)
        {
            const float TargetCollisionRadiusCentimeters =
                ResolveUsableCollisionRadiusCentimeters(
                    HitClutter->GetRetailCollisionRadius());
            Contact.DamageScale = RedFactionCombat::ResolvePiercingDamageScale(
                true,
                RemainingPower,
                WeaponProfile.PiercingPower);
            RemainingPower = RedFactionCombat::ConsumePiercingObjectPowerCentimeters(
                RemainingPower,
                TargetCollisionRadiusCentimeters);
            Contact.RemainingPowerAfter = RemainingPower;
            Contact.bTerminal = RemainingPower <= 0.0f;
            Contact.Outcome = Contact.bTerminal
                ? ERedFactionPiercingContactOutcome::Stop
                : ERedFactionPiercingContactOutcome::PenetrateClutter;
            if (Contact.bTerminal)
            {
                break;
            }

            QueryParams.AddIgnoredActor(HitClutter);
            CurrentStart = Hit.ImpactPoint +
                CurrentDirection * TargetCollisionRadiusCentimeters;
            RemainingDistance = FMath::Max(
                RemainingDistance - TargetCollisionRadiusCentimeters,
                0.0f);
            continue;
        }

        const bool bRicochet =
            !WeaponProfile.bPiercesAll &&
            RedFactionCombat::ShouldRicochetPiercingShot(
                CurrentDirection,
                Hit.ImpactNormal,
                WeaponProfile.RicochetCosineThreshold);
        if (bRicochet)
        {
            const float AbsoluteIncidence = FMath::Abs(FVector::DotProduct(
                CurrentDirection.GetSafeNormal(),
                Hit.ImpactNormal.GetSafeNormal()));
            const FVector PerfectReflection = RedFactionCombat::ReflectPiercingShot(
                CurrentDirection,
                Hit.ImpactNormal);
            const FVector ReflectedDirection = RedFactionCombat::PerturbRicochetDirection(
                PerfectReflection,
                AbsoluteIncidence,
                FMath::FRand(),
                FMath::FRand());
            Contact.Outcome = ERedFactionPiercingContactOutcome::Ricochet;
            Contact.OutgoingDirection = ReflectedDirection;
            Contact.bTerminal = ReflectedDirection.IsNearlyZero();
            if (Contact.bTerminal)
            {
                break;
            }

            CurrentDirection = ReflectedDirection;
            CurrentStart = Hit.ImpactPoint + CurrentDirection * ContactAdvanceCentimeters;
            RemainingDistance = FMath::Max(RemainingDistance - ContactAdvanceCentimeters, 0.0f);
            continue;
        }

        FVector WorldExitPoint;
        float TraversalCentimeters = 0.0f;
        const float MaximumTraversalCentimeters = FMath::Min(
            RemainingPower * RfUnitsToUnrealCentimeters,
            RemainingDistance);
        if (LevelActor->ResolveWeaponPiercingExit(
                Hit.ImpactPoint,
                CurrentDirection,
                MaximumTraversalCentimeters,
                WorldExitPoint,
                TraversalCentimeters))
        {
            const float TraversalRfUnits = TraversalCentimeters / RfUnitsToUnrealCentimeters;
            if (TraversalRfUnits < RemainingPower)
            {
                RemainingPower -= TraversalRfUnits;
                Contact.RemainingPowerAfter = RemainingPower;
                Contact.Outcome = ERedFactionPiercingContactOutcome::PenetrateWorld;
                Contact.bTerminal = false;
                CurrentStart = WorldExitPoint;
                RemainingDistance = FMath::Max(
                    RemainingDistance - TraversalCentimeters,
                    0.0f);
                continue;
            }
        }

        Contact.RemainingPowerAfter = 0.0f;
        Contact.Outcome = ERedFactionPiercingContactOutcome::Stop;
        Contact.bTerminal = true;
        break;
    }

    return OutContacts.Num() > 0;
}
