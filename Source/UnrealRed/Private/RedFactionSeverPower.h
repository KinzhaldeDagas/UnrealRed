#pragma once

#include "CoreMinimal.h"

/**
 * What a weapon does to limbs in the Unreal look, after its real counterpart:
 * a shotgun tears at arm's length and only wounds far away, a rail slug goes
 * through everything behind it, a pistol just makes holes.
 */
struct FRedFactionSeverPower
{
    // Limbs a deadly hit takes off up close. The fraction is a chance.
    float Limbs = 0.0f;
    // Share of a limb that one more hit on a dead body wears through.
    float Wear = 0.0f;
    // Full strength up to here, and next to none from there on, in centimetres.
    float FullReach = 100000.0f;
    float EndReach = 100000.0f;
    // Also takes what lies next to the wound when it struck the trunk.
    bool bTears = false;
    // What it strikes flies to pieces instead of coming off whole.
    bool bBursts = false;
};

FRedFactionSeverPower GetRedFactionSeverPower(const FString& WeaponName, const FString& DamageTypeName, float Damage, bool bBlast);

/** How many limbs come off. Roll lies between 0 and 1. */
int32 CountRedFactionSeveredLimbs(const FRedFactionSeverPower& Power, float Distance, float Roll);
