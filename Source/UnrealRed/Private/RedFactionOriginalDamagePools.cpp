#include "RedFactionOriginalDamagePools.h"

namespace RedFactionOriginalDamagePools
{
namespace
{
float Store(const double Value)
{
    // RF's explicit x87 binary32 stores are observable, including underflow.
    volatile float Rounded = static_cast<float>(Value);
    return Rounded;
}
}

FResult Apply(const float Life, const float Armor, const float Damage,
    const float TypeFactor, const EArmorRule Rule, const bool bMultiplayerAuthority)
{
    FResult Result{Life, Armor, Damage};
    if (bMultiplayerAuthority)
    {
        // 421BD0..421C20: compare against the WIDE doubled armor first.
        // Unordered comparisons take the covered branch, as does equality.
        if (static_cast<double>(Damage) > static_cast<double>(Armor) * 2.0)
        {
            const float DoubledArmor = Store(static_cast<double>(Armor) * 2.0);
            const float Remainder = Store(static_cast<double>(Damage) - DoubledArmor);
            Result.Armor = 0.0f;
            Result.Life = Store(static_cast<double>(Life) - Remainder);
        }
        else
        {
            Result.Armor = Store(static_cast<double>(Armor) - static_cast<double>(Damage) * 0.5);
        }
    }
    else
    {
        // 421C44 rounds the class-scaled damage BEFORE calling 4221E0.
        Result.ScaledDamage = Store(static_cast<double>(Damage) * TypeFactor);
        float Remainder = Result.ScaledDamage;
        // 421C58 skips absorption for nonpositive OR unordered armor.
        if (Armor > 0.0f)
        {
            float Absorption = 0.0f;
            if (Rule == EArmorRule::Fire)
            {
                // 422225: unordered selects damage, not armor.
                Absorption = static_cast<double>(Armor) - Result.ScaledDamage <= 0.0
                    ? Armor : Result.ScaledDamage;
            }
            else if (Rule == EArmorRule::Ordinary)
            {
                Absorption = Store(static_cast<double>(Result.ScaledDamage) *
                    static_cast<double>(0.52f));
                if (static_cast<double>(Armor) - Absorption <= 0.0) Absorption = Armor;
            }
            Result.Armor = Store(static_cast<double>(Armor) - Absorption);
            // 421C71/421C89: returned absorption and remainder are separate floats.
            Remainder = Store(static_cast<double>(Result.ScaledDamage) - Absorption);
        }
        Result.Life = Store(static_cast<double>(Life) - Remainder);
    }
    // 421CB2..421CE1: only ordered [0, .5] becomes -.1f. Preserve overkill.
    if (Result.Life >= 0.0f && Result.Life <= 0.5f) Result.Life = -0.1f;
    return Result;
}
}
