#include "RedFactionSeverPower.h"

FRedFactionSeverPower GetRedFactionSeverPower(
    const FString& WeaponName, const FString& DamageTypeName, const float Damage, const bool bBlast)
{
    struct FKnown
    {
        const TCHAR* Name;
        FRedFactionSeverPower Power;
        // Damage at the heart of an explosion, zero for anything else.
        float BlastDamage = 0.0f;
    };
    // Names as weapons.tbl spells them.
    static const FKnown Known[] = {
        {TEXT("shotgun"), {2.6f, 0.55f, 500.0f, 2200.0f, true}},
        {TEXT("sniper rifle"), {1.0f, 1.0f}},
        {TEXT("rail_gun"), {2.5f, 1.5f, 100000.0f, 100000.0f, true}},
        {TEXT("12mm handgun"), {0.0f, 0.12f}},
        {TEXT("undercover 12mm handgun"), {0.0f, 0.10f}},
        {TEXT("silenced 12mm handgun"), {0.0f, 0.10f}},
        {TEXT("machine pistol"), {0.12f, 0.15f}},
        {TEXT("machine pistol special"), {0.25f, 0.22f}},
        {TEXT("assault rifle"), {0.40f, 0.30f}},
        {TEXT("scope_assault_rifle"), {0.70f, 0.50f}},
        {TEXT("heavy_machine_gun"), {1.0f, 0.60f}},
        {TEXT("vauss"), {1.8f, 1.0f, 100000.0f, 100000.0f, true}},
        {TEXT("tankbot chaingun"), {1.8f, 1.0f, 100000.0f, 100000.0f, true}},
        {TEXT("apc minigun"), {2.0f, 1.0f, 100000.0f, 100000.0f, true}},
        {TEXT("jeep gun"), {2.0f, 1.0f, 100000.0f, 100000.0f, true}},
        {TEXT("fighter minigun"), {2.0f, 1.0f, 100000.0f, 100000.0f, true}},
        {TEXT("laser"), {0.8f, 0.7f}},
        {TEXT("tribeam laser"), {1.6f, 1.0f, 100000.0f, 100000.0f, true}},
        {TEXT("capek cane"), {1.0f, 1.0f}},
        {TEXT("rock snake spit"), {0.5f, 0.4f}},
        {TEXT("big rock snake spit"), {0.8f, 0.6f}},
        // Clubs break bones; claws and drills cut.
        {TEXT("riot stick"), {0.0f, 0.0f}},
        {TEXT("riot shield"), {0.0f, 0.0f}},
        {TEXT("flamethrower"), {0.0f, 0.0f}},
        {TEXT("drill"), {1.4f, 0.8f}},
        {TEXT("reeper claw"), {0.7f, 0.5f}},
        {TEXT("baby reeper claw"), {0.1f, 0.15f}},
        {TEXT("mutant attack 1"), {0.4f, 0.3f}},
        {TEXT("mutant attack 2"), {0.4f, 0.3f}},
        {TEXT("grenade"), {4.0f, 2.0f}, 250.0f},
        {TEXT("rocket launcher"), {5.0f, 2.5f}, 275.0f},
        {TEXT("heap"), {5.0f, 2.5f}, 250.0f},
        {TEXT("torpedo"), {5.0f, 2.5f}, 200.0f},
        {TEXT("remote charge"), {6.0f, 3.0f}, 350.0f},
        {TEXT("remote charge detonator"), {6.0f, 3.0f}, 350.0f},
        {TEXT("fighter rocket"), {6.0f, 3.0f}, 200.0f},
        {TEXT("apc rocket"), {6.0f, 3.0f}, 300.0f},
        {TEXT("shoulder_cannon"), {9.0f, 6.0f}, 700.0f},
        {TEXT("drone missile"), {1.0f, 0.5f}, 15.0f},
        {TEXT("tankbot missile"), {1.0f, 0.5f}, 25.0f},
    };
    const float Hit = FMath::IsFinite(Damage) ? FMath::Max(Damage, 0.0f) : 0.0f;
    const FString Name = WeaponName.TrimStartAndEnd();
    for (const FKnown& Weapon : Known)
    {
        if (!Name.Equals(Weapon.Name, ESearchCase::IgnoreCase)) continue;
        FRedFactionSeverPower Power = Weapon.Power;
        if (Weapon.BlastDamage > 0.0f)
        {
            // The pressure falls off faster than the splinters that still kill.
            const float Share = FMath::Clamp((Hit / Weapon.BlastDamage - 0.10f) / 0.60f, 0.0f, 1.0f);
            Power.Limbs *= Share;
            Power.Wear *= Share;
            Power.bTears = true;
            Power.bBursts = Share >= 0.5f;
        }
        else
        {
            // A blade cuts; only a heavy slug bursts a skull.
            Power.bBursts = Power.Limbs >= 1.0f && !Name.Contains(TEXT("cane"));
        }
        return Power;
    }

    // Barrels, machines and creatures that carry no weapon by name.
    const FString Type = DamageTypeName.ToLower();
    if (bBlast || Type.Contains(TEXT("explosive")))
    {
        const float Limbs = Hit < 60.0f ? 0.0f : FMath::Min(Hit / 65.0f, 6.0f);
        return {Limbs, Limbs * 0.5f, 100000.0f, 100000.0f, true, Limbs >= 2.0f};
    }
    if (Type.Contains(TEXT("bullet"))) return {Hit >= 120.0f ? 1.0f : 0.0f, FMath::Min(Hit / 150.0f, 1.0f)};
    // Only something enormous.
    if (Type.Contains(TEXT("bash")) && Hit >= 800.0f) return {4.0f, 2.0f, 100000.0f, 100000.0f, true, true};
    return {};
}

int32 CountRedFactionSeveredLimbs(const FRedFactionSeverPower& Power, const float Distance, const float Roll)
{
    const float Far = Power.EndReach > Power.FullReach
        ? FMath::Clamp((Distance - Power.FullReach) / (Power.EndReach - Power.FullReach), 0.0f, 1.0f) : 0.0f;
    const float Limbs = Power.Limbs * FMath::Lerp(1.0f, 0.04f, Far);
    return FMath::Clamp(FMath::FloorToInt32(Limbs + FMath::Clamp(Roll, 0.0f, 0.999f)), 0, 9);
}
