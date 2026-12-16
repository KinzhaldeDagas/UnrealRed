#include "RedFactionNativeWeaponTable.h"

#include <utility>

namespace RedFactionNativeWeapons
{
namespace WeaponTablePrivate
{
const std::vector<std::string> WeaponFlagNames = {
    "alt_fire", "continuous_fire", "alt_continuous_fire", "flickers", "thruster",
    "melee", "remote_charge", "player_wep", "alt_zoom", "underwater", "from_eye",
    "infrared", "gravity", "fixed_muz_flash", "alt_lock", "silent", "torpedo",
    "drill", "detonator", "alt_custom_mode", "semi_automatic", "autoaim", "ps2_fp_full_clip"
};
const std::vector<std::string> WeaponFlag2Names = {
    "pierces_all", "random_bmp_orient", "cycle_alpha", "no_fire_through", "no_world_collide",
    "undeviating", "flame", "has_scanner", "damage_self", "has_pilot_flame", "multi_mesh_collide"
};

// 4BCFF0 walks eleven slots, but 662D94 has only nine nonnull names.
// Unknown spellings reach the native CRT null-argument path, whose process
// policy is not represented here. This is distinct from an unknown ammo name.
bool IsKnownDamageName(const std::string& Value)
{
    static const char* const DamageNames[] = {
        "bash", "bullet", "armor piercing bullet", "explosive", "fire",
        "energy", "electrical", "acid", "scalding"
    };
    for (const char* Name : DamageNames)
    {
        const std::string Candidate(Name);
        if (Value.size() != Candidate.size()) { continue; }
        bool Equal = true;
        for (size_t Index = 0; Index < Value.size(); ++Index)
        {
            const unsigned char Byte = static_cast<unsigned char>(Value[Index]);
            const unsigned char Folded = Byte >= 'A' && Byte <= 'Z'
                ? static_cast<unsigned char>(Byte + ('a' - 'A')) : Byte;
            if (Folded != static_cast<unsigned char>(Candidate[Index]))
            {
                Equal = false;
                break;
            }
        }
        if (Equal) { return true; }
    }
    return false;
}

class FTableParser
{
public:
    explicit FTableParser(const std::vector<uint8_t>& Bytes) : Cursor(Bytes) {}

    FParseResult Run()
    {
        if (!Cursor.Require("#Primary Weapons") || !Section(false))
        {
            return Result();
        }
        if (!Cursor.Require("#Secondary Weapons"))
        {
            return Result();
        }
        PrimaryCount = static_cast<int32_t>(Rows.size());
        Section(true);
        // 50D5B0 closes immediately after the secondary #End, without an EOF test.
        return Result();
    }

private:
    FCursor Cursor;
    std::vector<FRow> Rows;
    int32_t PrimaryCount = 0;
    std::array<bool, 32> CycleUsed{};
    std::array<bool, 32> PreferenceUsed{};

    FParseResult Result()
    {
        FParseResult Out;
        Out.Status = Cursor.Status();
        Out.Error = Cursor.Error();
        Out.Offset = Cursor.Offset();
        if (Cursor.Good())
        {
            Out.PrimaryCount = PrimaryCount;
            Out.Rows = std::move(Rows);
        }
        return Out;
    }

    static std::string Key(const char* Token)
    {
        std::string Out(Token);
        if (!Out.empty() && Out.back() == ':')
        {
            Out.pop_back();
        }
        return Out;
    }

    static void Emit(FRow& Row, const char* Token, std::string Value)
    {
        Row.Entries.push_back({Key(Token), std::move(Value)});
    }

    bool String(FRow& Row, const char* Token, bool Required = true, std::string* Capture = nullptr)
    {
        if (!(Required ? Cursor.Require(Token) : Cursor.Try(Token)))
        {
            return !Required && Cursor.Good();
        }
        std::string Value;
        if (!Cursor.String(Value)) { return false; }
        if (Capture != nullptr) { *Capture = Value; }
        Emit(Row, Token, Quote(Value));
        return true;
    }

    bool Number(FRow& Row, const char* Token, bool Required = true,
        float Default = 0.0f, float* Capture = nullptr, bool EmitDefault = true)
    {
        float Value = Default;
        if (Required ? Cursor.Require(Token) : Cursor.Try(Token))
        {
            if (!Cursor.Number(Value)) { return false; }
        }
        else if (Required || !Cursor.Good()) { return false; }
        else if (!EmitDefault) { return true; }
        if (Capture != nullptr) { *Capture = Value; }
        Emit(Row, Token, CanonicalFloat(Value));
        return true;
    }

    bool Integer(FRow& Row, const char* Token, bool Required = true,
        int32_t Default = 0, int32_t* Capture = nullptr)
    {
        int32_t Value = Default;
        if (Required ? Cursor.Require(Token) : Cursor.Try(Token))
        {
            if (!Cursor.Int(Value)) { return false; }
        }
        else if (Required || !Cursor.Good()) { return false; }
        if (Capture != nullptr) { *Capture = Value; }
        Emit(Row, Token, std::to_string(Value));
        return true;
    }

    bool NumberPair(FRow& Row, const char* Token, bool Required = true, float Default = 0.0f)
    {
        float A = Default;
        float B = Default;
        if (Required ? Cursor.Require(Token) : Cursor.Try(Token))
        {
            if (!Cursor.Number(A) || !Cursor.Number(B)) { return false; }
        }
        else if (Required || !Cursor.Good()) { return false; }
        Emit(Row, Token, CanonicalFloat(A) + " " + CanonicalFloat(B));
        return true;
    }

    bool IntegerPair(FRow& Row, const char* Token, bool Required = true)
    {
        int32_t A = 0;
        int32_t B = 0;
        if (Required ? Cursor.Require(Token) : Cursor.Try(Token))
        {
            if (!Cursor.Int(A) || !Cursor.Int(B)) { return false; }
        }
        else if (Required || !Cursor.Good()) { return false; }
        Emit(Row, Token, std::to_string(A) + " " + std::to_string(B));
        return true;
    }

    bool Boolean(FRow& Row, const char* Token, bool& Out, bool Required = true)
    {
        Out = false;
        if (Required ? Cursor.Require(Token) : Cursor.Try(Token))
        {
            if (!Cursor.Bool(Out)) { return false; }
        }
        else if (Required || !Cursor.Good()) { return false; }
        Emit(Row, Token, Out ? "true" : "false");
        return true;
    }

    bool Vector(FRow& Row, const char* Token, bool Required = true)
    {
        std::array<float, 3> Value{};
        if (Required ? Cursor.Require(Token) : Cursor.Try(Token))
        {
            if (!Cursor.Vector(Value)) { return false; }
        }
        else if (Required || !Cursor.Good()) { return false; }
        Emit(Row, Token, "< " + CanonicalFloat(Value[0]) + ", " + CanonicalFloat(Value[1])
            + ", " + CanonicalFloat(Value[2]) + " >");
        return true;
    }

    bool NamedFlags(FRow& Row, const char* Token, const std::vector<std::string>& Names,
        uint32_t& Out, bool Required = true)
    {
        Out = 0;
        if (Required ? Cursor.Require(Token) : Cursor.Try(Token))
        {
            if (!Cursor.Flags(Names, Out)) { return false; }
        }
        else if (Required || !Cursor.Good()) { return false; }
        std::string Value = "(";
        for (size_t Index = 0; Index < Names.size(); ++Index)
        {
            if ((Out & (uint32_t{1} << Index)) != 0)
            {
                Value += " " + Quote(Names[Index]);
            }
        }
        Emit(Row, Token, Value + " )");
        return true;
    }

    bool DirectSoundValue(std::string& Out)
    {
        std::string Filename;
        if (!Cursor.String(Filename)) { return false; }
        Out = Quote(Filename);
        if (!Filename.empty())
        {
            float Distance = 0.0f;
            float Volume = 0.0f;
            if (!Cursor.Number(Distance) || !Cursor.Number(Volume)) { return false; }
            Out += " " + CanonicalFloat(Distance) + " " + CanonicalFloat(Volume);
        }
        return true;
    }

    bool DirectSound(FRow& Row, const char* Token, bool Required = true)
    {
        if (!(Required ? Cursor.Require(Token) : Cursor.Try(Token)))
        {
            return !Required && Cursor.Good();
        }
        std::string Value;
        if (!DirectSoundValue(Value)) { return false; }
        Emit(Row, Token, std::move(Value));
        return true;
    }

    bool Light(FRow& Row)
    {
        if (!Number(Row, "+Inner Radius:") || !Number(Row, "+Outer Radius:")
            || !Cursor.Require("+Color:")) { return false; }
        std::array<uint8_t, 4> Value{};
        if (!Cursor.Color(Value)) { return false; }
        Emit(Row, "+Color:", "{" + std::to_string(Value[0]) + "," + std::to_string(Value[1])
            + "," + std::to_string(Value[2]) + "," + std::to_string(Value[3]) + "}");
        return true;
    }

    bool List(FRow& Row, const char* Token, bool Strings)
    {
        if (!Cursor.Require(Token) || !Cursor.Require("(")) { return false; }
        std::string Value = "(";
        size_t Count = 0;
        while (!Cursor.Try(")"))
        {
            if (!Cursor.Good()) { return false; }
            // 512440 proves 3 RFStrings at +1120; the unbounded reader's
            // ignored capacity3 is not a native grammar check.
            if (Count == 3) { return Cursor.Unsupported("Native impact list exceeds its three-slot storage"); }
            if (Strings)
            {
                std::string Item;
                if (!Cursor.String(Item)) { return false; }
                Value += " " + Quote(Item);
            }
            else
            {
                float Item = 0.0f;
                if (!Cursor.Number(Item)) { return false; }
                Value += " " + CanonicalFloat(Item);
            }
            ++Count;
        }
        Emit(Row, Token, Value + " )");
        return true;
    }

    bool StateAndActions(FRow& Row)
    {
        size_t StateCount = 0;
        while (Cursor.Try("+State:"))
        {
            std::string Name;
            std::string Filename;
            if (!Cursor.String(Name) || !Cursor.String(Filename)) { return false; }
            if (!Filename.empty())
            {
                if (StateCount == 3) { return Cursor.Unsupported("Native state count exceeds its three-slot storage"); }
                Emit(Row, "+State:", Quote(Name) + " " + Quote(Filename));
                ++StateCount;
            }
        }
        size_t ActionCount = 0;
        size_t LastEntry = 0;
        std::string LastName;
        std::string LastFilename;
        while (Cursor.Try("+Action:"))
        {
            std::string Name;
            std::string Filename;
            std::string Sound;
            if (!Cursor.String(Name) || !Cursor.String(Filename)) { return false; }
            if (!Filename.empty() && ActionCount == 12)
            {
                return Cursor.Unsupported("Native action count exceeds its twelve-slot storage");
            }
            if (!Cursor.String(Sound)) { return false; }
            if (Filename.empty())
            {
                if (ActionCount == 0)
                {
                    // Native writes action[-1].sound at WeaponInfo+748, the
                    // third state sound field. That alias is not represented.
                    return Cursor.Unsupported("First empty action filename aliases native third-state sound");
                }
                Row.Entries[LastEntry].Value = Quote(LastName) + " " + Quote(LastFilename) + " " + Quote(Sound);
            }
            else
            {
                LastEntry = Row.Entries.size();
                LastName = std::move(Name);
                LastFilename = std::move(Filename);
                Emit(Row, "+Action:", Quote(LastName) + " " + Quote(LastFilename) + " " + Quote(Sound));
                ++ActionCount;
            }
        }
        return Cursor.Good();
    }

    bool ImpactDelays(FRow& Row, const char* Token)
    {
        size_t Count = 0;
        while (Cursor.Try(Token))
        {
            if (Count < 2)
            {
                float Value = 0.0f;
                if (!Cursor.Number(Value)) { return false; }
                Emit(Row, Token, CanonicalFloat(Value));
                ++Count;
            }
            // After two values native consumes additional labels ONLY.
        }
        while (Count < 2)
        {
            Emit(Row, Token, CanonicalFloat(0.0f));
            ++Count;
        }
        return Cursor.Good();
    }

    bool Record(FRow& Row)
    {
        Row.Begin = Cursor.Offset();
        if (!String(Row, "$Name:", true, &Row.Name)) { return false; }
        // The first RFString destination write follows successful name parsing.
        // Preserve earlier required-token/string errors before this unsafe store.
        if (Rows.size() == 64)
        {
            return Cursor.Unsupported("Native weapon registry exceeds its sixty-four-slot storage");
        }
        if (Cursor.Try("$Display Name:"))
        {
            std::string DisplayLiteral;
            int32_t DisplayId = 0;
            if (!Cursor.Xstr(DisplayLiteral, &DisplayId)) { return false; }
            // Preserve the localization ID rather than silently presenting its
            // source literal as a resolved native localization-table result.
            Emit(Row, "$Display Name:", "XSTR(" + std::to_string(DisplayId) + "," + Quote(DisplayLiteral) + ")");
        }
        else
        {
            Emit(Row, "$Display Name:", Quote(Row.Name));
        }
        uint32_t ParsedFlags = 0;
        uint32_t Flags2 = 0;
        if (!String(Row, "$V3D Filename:")
            || !NamedFlags(Row, "$Flags:", WeaponFlagNames, ParsedFlags)
            || !NamedFlags(Row, "$Flags2:", WeaponFlag2Names, Flags2, false)) { return false; }
        Row.Flags = ParsedFlags;
        if ((ParsedFlags & 0x80u) != 0)
        {
            if (!Integer(Row, "$Cycle Position:", true, -1, &Row.Cycle)
                || !Integer(Row, "$Pref Position:", true, -1, &Row.Preference)
                || !Number(Row, "$Fine Aim Region Size:")
                || !Number(Row, "$Fine Aim Region Size SS:")) { return false; }
        }
        else if (!Number(Row, "$Fine Aim Region Size:", false, 0.64999998f)
            || !Number(Row, "$Fine Aim Region Size SS:", false, 0.64999998f)) { return false; }
        if (Cursor.Try("$Weapon Type:"))
        {
            std::string Value;
            if (!Cursor.String(Value)) { return false; }
            Emit(Row, "$Weapon Type:", Quote(Value));
            if (!String(Row, "$Weapon Icon:")) { return false; }
        }
        std::string DamageName;
        if (!String(Row, "$Damage Type:", true, &DamageName)) { return false; }
        if (!IsKnownDamageName(DamageName))
        {
            return Cursor.Unsupported("Unknown damage type reaches native CRT null-name slot");
        }
        if (!String(Row, "$3rd Person V3D:", false)
            || !String(Row, "$3rd Person Muzzle Flash Glare:", false)) { return false; }
        if (Cursor.Try("$1st Person Mesh:"))
        {
            std::string Value;
            if (!Cursor.String(Value)) { return false; }
            Emit(Row, "$1st Person Mesh:", Quote(Value));
            if (!Number(Row, "$1st person FOV:", false, 90.0f)
                || !Number(Row, "$Splitscreen FOV:", false, 90.0f)
                || !Vector(Row, "$1st Person offset:") || !Vector(Row, "$1st Person offset SS:")) { return false; }
        }
        for (const auto& Pair : {std::pair<const char*, const char*>{"$1st person muzzle flash bitmap:", "$1st person muzzle flash radius:"},
            {"$1st person alt muzzle flash bitmap:", "$1st person alt muzzle flash radius:"}})
        {
            if (Cursor.Try(Pair.first))
            {
                std::string Value;
                if (!Cursor.String(Value)) { return false; }
                Emit(Row, Pair.first, Quote(Value));
                if (!Number(Row, Pair.second)) { return false; }
            }
        }
        if (!String(Row, "$Silencer V3D:", false) || !String(Row, "$Spark VFX:", false)
            || !StateAndActions(Row)) { return false; }
        std::string Bitmap;
        if (!String(Row, "$Bitmap Filename:", true, &Bitmap)) { return false; }
        if (Bitmap.size() > 4)
        {
            if (!Number(Row, "$Head Radius:")) { return false; }
            if (Cursor.Try("+Length:"))
            {
                float Length = 0.0f;
                if (!Cursor.Number(Length)) { return false; }
                Emit(Row, "+Length:", CanonicalFloat(Length));
                Row.Flags |= 0x04000000u;
                if (!Number(Row, "+Tail Radius:")) { return false; }
            }
        }
        if (!String(Row, "$HUD Icon Filename:", false) || !String(Row, "$HUD Reticle Filename:", false)
            || !String(Row, "$HUD Zoomed Reticle Filename:", false) || !String(Row, "$HUD Locked Reticle Filename:", false)
            || !String(Row, "$PS2 Selection Icon Filemame:", false)
            || !Number(Row, "$Collision Radius:") || !IntegerPair(Row, "$Max Ammo:")
            || !String(Row, "$Ammo Type:") || !NumberPair(Row, "$AI Attack Range:")
            || !IntegerPair(Row, "$Clip Size:", false)
            || !Number(Row, "$Clip Reload Time:", false, 2.0f) || !Number(Row, "$Clip Drain Time:", false, 1.0f)
            || !Number(Row, "$Mass:")) { return false; }
        float Velocity = 0.0f;
        float FireWait = 0.0f;
        float Spread = 0.0f;
        float AltSpread = 0.0f;
        if (!Number(Row, "$Velocity:", true, 0.0f, &Velocity)
            || !Number(Row, "$Velocity Multi:", false, Velocity)
            || !Number(Row, "$Fire Wait:", true, 0.0f, &FireWait)
            || !Number(Row, "$Alt Fire Wait:", false, FireWait)
            || !Integer(Row, "$Num Projectiles:", false, 1)
            || !Number(Row, "$Spread Degrees:", false, 0.0f, &Spread)
            || !Number(Row, "$Spread Degrees Multi:", false, Spread)
            || !NumberPair(Row, "$AI Spread Degrees:", false)
            || !Number(Row, "$Alt Spread Degrees:", false, 0.0f, &AltSpread)
            || !Number(Row, "$Alt Spread Degrees Multi:", false, AltSpread)
            || !NumberPair(Row, "$AI Alt Spread Degrees:", false)
            || !String(Row, "$Start Sound:", false) || !Number(Row, "$Start Delay:", false)
            || !String(Row, "$Stop Sound:", false)) { return false; }
        bool Enabled = false;
        if (!Boolean(Row, "$Burst Mode:", Enabled, false)) { return false; }
        if (Enabled)
        {
            bool AltFire = false;
            if (!Integer(Row, "+Burst Count:") || !Number(Row, "+Burst Delay:")
                || !DirectSound(Row, "+Burst Launch Sound:") || !Boolean(Row, "+Burst Alt Fire:", AltFire)) { return false; }
            Row.Flags |= AltFire ? 0x10000000u : 0x08000000u;
        }
        float Damage = 0.0f;
        float DamageMulti = 0.0f;
        float Lifetime = 0.0f;
        if (!Number(Row, "$Damage:", true, 0.0f, &Damage)
            || !Number(Row, "$Damage Multi:", false, Damage, &DamageMulti)
            || !Number(Row, "$Alt Damage:", false, Damage)
            || !Number(Row, "$Alt Damage Multi:", false, DamageMulti)
            || !NumberPair(Row, "$AI Damage Scale:", false, 1.0f)
            || !Number(Row, "$Lifetime:", true, 0.0f, &Lifetime)
            || !Number(Row, "$Lifetime Multi:", false, Lifetime)
            || !Boolean(Row, "$Homing:", Enabled)) { return false; }
        if (Enabled)
        {
            Row.Flags |= 0x00800000u;
            if (!Number(Row, "+Turn Time:") || !Number(Row, "+View Cone:")
                || !Number(Row, "+Scanning Range:") || !Number(Row, "+Wakeup Time:", false)) { return false; }
        }
        if (!String(Row, "$Launch:") || !String(Row, "$Alt Launch:", false)
            || !String(Row, "$Silent Launch:", false) || !String(Row, "$Underwater Launch:", false)
            || !String(Row, "$Launch Fail:", false) || !DirectSound(Row, "$Fly Sound:")
            || !DirectSound(Row, "$Zoom Sound:", false)
            || !ImpactDelays(Row, "$Impact Delay:") || !ImpactDelays(Row, "$Alt Impact Delay:")) { return false; }
        while (Cursor.Try("$Impact Sound:"))
        {
            std::string Material;
            std::string Sound;
            if (!Cursor.String(Material) || !Cursor.String(Sound)) { return false; }
            Emit(Row, "$Impact Sound:", Quote(Material) + " " + Quote(Sound));
        }
        if (!String(Row, "$Near Miss Sound:", false) || !String(Row, "$Near Miss Underwater:", false)
            || !String(Row, "$Geomod Sound:", false) || !List(Row, "$Impact Vclips:", true)
            || !List(Row, "$Impact Vclips Radius:", false)) { return false; }
        if (Cursor.Try("$Impact Decal:"))
        {
            std::string BitmapName;
            float A = 0.0f;
            float B = 0.0f;
            if (!Cursor.String(BitmapName) || !Cursor.Number(A) || !Cursor.Number(B)) { return false; }
            Emit(Row, "$Impact Decal:", Quote(BitmapName) + " " + CanonicalFloat(A) + " " + CanonicalFloat(B));
        }
        float DamageRadius = 0.0f;
        if (!String(Row, "$Trail emitter:", false)
            || !Number(Row, "$Damage Radius:", true, 0.0f, &DamageRadius)
            || !Number(Row, "$Damage Radius Multi:", false, DamageRadius)
            || !Number(Row, "+Crater Radius:", false) || !Boolean(Row, "$Sticky:", Enabled)) { return false; }
        if (Enabled)
        {
            Row.Flags |= 0x01000000u;
            while (Cursor.Try("+Stick Sound:"))
            {
                std::string Material;
                std::string Sound;
                if (!Cursor.String(Material) || !DirectSoundValue(Sound)) { return false; }
                Emit(Row, "+Stick Sound:", Quote(Material) + " " + Sound);
            }
            if (!String(Row, "+Embedded V3D Filename:", false)) { return false; }
        }
        if (!Boolean(Row, "$Glow:", Enabled)) { return false; }
        if (Enabled && !Light(Row)) { return false; }
        if (!Boolean(Row, "$Muzzle Flash Light:", Enabled, false)) { return false; }
        if (Enabled && !Light(Row)) { return false; }
        if (!Number(Row, "$Drill Time:", false, 0.0f, nullptr, false)
            || !Number(Row, "$Drill Range:", false, 0.0f, nullptr, false)
            || !Number(Row, "$Drill Charge:", false, 0.0f, nullptr, false)
            || !String(Row, "$Scorch Bitmap:", false) || !Vector(Row, "$Scorch Size:", false)
            || !String(Row, "$Glass Decal Bitmap:", false) || !Vector(Row, "$Glass Decal Size:", false)) { return false; }
        if (Cursor.Try("$Shells Ejected:"))
        {
            Emit(Row, "$Shells Ejected:", "");
            if (!String(Row, "+V3D:") || !Vector(Row, "+Base Dir:") || !Number(Row, "+Eject Velocity:")
                || !String(Row, "+Custom Sound Set:", false)
                || !Number(Row, "+Primary Pause Time Before Eject:", false)) { return false; }
        }
        if (Cursor.Try("$Clips Ejected:"))
        {
            Emit(Row, "$Clips Ejected:", "");
            if (!String(Row, "+V3D:") || !Number(Row, "+Drop Pause Time:")
                || !String(Row, "+Custom Sound Set:", false)) { return false; }
        }
        if (Cursor.Try("$Camera Shake:"))
        {
            Emit(Row, "$Camera Shake:", "");
            Row.Flags |= 0x20000000u;
            if (!Number(Row, "+Distance:") || !Number(Row, "+Time:")) { return false; }
        }
        // Absence of Camera Shake is represented by absence of its block; the
        // native distance/time are zero, without synthetic orphan + fields.
        if (!Boolean(Row, "$Tracers:", Enabled, false)) { return false; }
        if (Enabled)
        {
            Row.Flags |= 0x40000000u;
            if (!Integer(Row, "+Tracer Frequency:") || !String(Row, "+Tracer Effect:", false)) { return false; }
        }
        if (!Boolean(Row, "$Piercing:", Enabled, false)) { return false; }
        if (Enabled)
        {
            Row.Flags |= 0x80000000u;
            if (!Number(Row, "+Piercing Power:") || !Number(Row, "+Ricochet Angle:", false, 180.0f)
                || !String(Row, "+Ricochet Bitmap:", false) || !Vector(Row, "+Ricochet Size:", false)) { return false; }
        }
        if (!Number(Row, "$Thrust Lifetime:", false) || !Number(Row, "$Reload Zero Drain:", false)
            || !Number(Row, "$Multi BBox Size Factor:", false, 1.0f)) { return false; }
        Row.End = Cursor.Offset();
        return Cursor.Good();
    }

    bool Section(bool Secondary)
    {
        while (!Cursor.Try("#End"))
        {
            if (!Cursor.Good()) { return false; }
            FRow Row;
            Row.bSecondary = Secondary;
            if (!Record(Row)) { return false; }
            if (!Secondary && (Row.Flags & 0x80u) != 0)
            {
                // 5087F0 validates only AFTER the complete record; 50AC20 does
                // not register or range-check secondary player_wep positions.
                if (Row.Cycle < 0 || Row.Cycle >= 32 || Row.Preference < 0 || Row.Preference >= 32)
                {
                    return Cursor.Fail("Primary player weapon position is outside 0..31");
                }
                const size_t Cycle = static_cast<size_t>(Row.Cycle);
                const size_t Preference = static_cast<size_t>(Row.Preference);
                if (CycleUsed[Cycle] || PreferenceUsed[Preference])
                {
                    return Cursor.Fail("Duplicate primary player weapon cycle or preference position");
                }
                CycleUsed[Cycle] = true;
                PreferenceUsed[Preference] = true;
            }
            Rows.push_back(std::move(Row));
        }
        return Cursor.Good();
    }
};
}

FParseResult Parse(const std::vector<uint8_t>& Bytes)
{
    return WeaponTablePrivate::FTableParser(Bytes).Run();
}
}
