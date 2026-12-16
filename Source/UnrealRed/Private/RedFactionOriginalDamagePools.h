#pragma once

#include "CoreMinimal.h"

namespace RedFactionOriginalDamagePools
{
// Only the arithmetic leaf of RF 421BA0/4221E0. Admission, class-factor
// residency, the shared damage clock and post-damage effects belong to callers.
enum class EArmorRule : uint8 { Ordinary, Fire, Bypass };

struct FResult
{
    float Life;
    float Armor;
    float ScaledDamage;
};

FResult Apply(float Life, float Armor, float Damage, float TypeFactor,
    EArmorRule Rule, bool bMultiplayerAuthority);
}
