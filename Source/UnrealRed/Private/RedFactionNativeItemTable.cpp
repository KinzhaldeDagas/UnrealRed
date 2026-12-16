#include "RedFactionNativeItemTable.h"

#include <cstring>
#include <utility>

namespace RedFactionNativeItems
{
namespace ItemTablePrivate
{
using RedFactionNativeWeapons::FCursor;

uint8_t Fold(uint8_t Byte)
{
    return Byte >= 'A' && Byte <= 'Z'
        ? static_cast<uint8_t>(Byte + ('a' - 'A')) : Byte;
}

bool Equal(const std::string& Left, const std::string& Right)
{
    if (Left.size() != Right.size()) return false;
    for (size_t Index = 0; Index < Left.size(); ++Index)
        if (Fold(static_cast<uint8_t>(Left[Index])) != Fold(static_cast<uint8_t>(Right[Index]))) return false;
    return true;
}

int32_t FindWeapon(const std::vector<std::string>& Names, const std::string& Name)
{
    for (size_t Index = 0; Index < Names.size(); ++Index)
        if (Equal(Names[Index], Name)) return static_cast<int32_t>(Index);
    return -1;
}

bool ReadXstr(FCursor& Cursor, FXstr& Out)
{
    if (!Cursor.Xstr(Out.Literal, &Out.Id)) return false;
    Out.bPresent = true;
    return true;
}

bool OptionalXstr(FCursor& Cursor, const char* Token, FXstr& Out)
{
    return Cursor.Try(Token) ? ReadXstr(Cursor, Out) : Cursor.Good();
}

int32_t Milliseconds(int32_t Seconds)
{
    const uint32_t Bits = static_cast<uint32_t>(Seconds) * uint32_t{1000};
    int32_t Out = 0;
    std::memcpy(&Out, &Bits, sizeof(Out));
    return Out;
}

int32_t ModelKind(const std::string& Name)
{
    if (Equal(Name, "character")) return 2;
    if (Equal(Name, "static")) return 1;
    if (Equal(Name, "anim")) return 3;
    return 0;
}

bool Record(FCursor& Cursor, FRow& Row, const std::vector<std::string>& WeaponNames)
{
    if (!Cursor.Require("$HUD Msg Name:") || !ReadXstr(Cursor, Row.HudMessage)
        || !OptionalXstr(Cursor, "$Pickup Msg Single:", Row.PickupMessageSingle)
        || !OptionalXstr(Cursor, "$Pickup Msg Multi:", Row.PickupMessageMulti)
        || !OptionalXstr(Cursor, "$Pickup Msg W&A Single:", Row.PickupMessageWeaponAmmoSingle)
        || !OptionalXstr(Cursor, "$Pickup Msg W&A Multi:", Row.PickupMessageWeaponAmmoMulti)
        || !Cursor.Require("$V3D Filename:") || !Cursor.String(Row.MeshFilename)
        || !Cursor.Require("$V3D Type:") || !Cursor.String(Row.V3dType)
        || !Cursor.Require("$Count:") || !Cursor.Int(Row.CountSinglePlayer)) return false;
    Row.ModelKind = ModelKind(Row.V3dType);
    Row.CountMultiplayer = Row.CountSinglePlayer;
    if (Cursor.Try("$Count Multi:"))
    {
        Row.bHasCountMulti = true;
        if (!Cursor.Int(Row.CountMultiplayer)) return false;
    }
    if (!Cursor.Require("$Respawn Time:") || !Cursor.Int(Row.RespawnTimeSeconds)) return false;
    Row.RespawnMilliseconds = Milliseconds(Row.RespawnTimeSeconds);
    if (Cursor.Try("$Pickup Sound:"))
    {
        Row.PickupSound.bPresent = true;
        if (!Cursor.String(Row.PickupSound.Filename)) return false;
        if (!Row.PickupSound.Filename.empty()
            && (!Cursor.Number(Row.PickupSound.MinimumDistance) || !Cursor.Number(Row.PickupSound.Volume))) return false;
    }
    if (Cursor.Try("$Ammo For:"))
    {
        Row.bHasAmmoFor = true;
        if (!Cursor.String(Row.AmmoFor)) return false;
        Row.AmmoForWeaponIndex = FindWeapon(WeaponNames, Row.AmmoFor);
    }
    if (Cursor.Try("$Gives Weapon:"))
    {
        Row.bHasGivesWeapon = true;
        if (!Cursor.String(Row.GivesWeapon)) return false;
        Row.GivesWeaponIndex = FindWeapon(WeaponNames, Row.GivesWeapon);
    }
    static const std::vector<std::string> FlagNames{"no_pickup", "spins_in_multi"};
    return Cursor.Require("$Flags:") && Cursor.Flags(FlagNames, Row.Flags);
}

void BindHandler(std::vector<FRow>& Rows, const char* ClassName, EHandler Handler)
{
    const int32_t Index = FindClass(Rows, ClassName);
    if (Index >= 0) Rows[static_cast<size_t>(Index)].Handler = Handler;
}

void BindHandlers(std::vector<FRow>& Rows)
{
    // 472880 clears all96 handler/context pairs before parsing, then473770
    // selects only the first matching class for each registration.
    BindHandler(Rows, "Suit Repair", EHandler::SuitRepair);
    BindHandler(Rows, "Miner Envirosuit", EHandler::MinerEnvirosuit);
    BindHandler(Rows, "Medical Kit", EHandler::Health);
    BindHandler(Rows, "First Aid Kit", EHandler::Health);
    for (const char* Name : {"Multi Invulnerability", "Multi Damage Amplifier",
        "Multi Super Armor", "Multi Super Health", "Multi Nanoshield"})
        BindHandler(Rows, Name, EHandler::MultiplayerPowerup);
}
}

FParseResult Parse(const std::vector<uint8_t>& Bytes,
    const std::vector<std::string>& WeaponNames)
{
    RedFactionNativeWeapons::FCursor Cursor(Bytes);
    std::vector<FRow> Rows;
    if (WeaponNames.size() > 64)
        Cursor.Unsupported("The native item binding exceeds represented weapon storage");
    if (Cursor.Require("#Items"))
    {
        while (!Cursor.Try("#End"))
        {
            if (!Cursor.Good()) break;
            FRow Row;
            if (!Cursor.Require("$Class Name:") || !Cursor.String(Row.ClassName)) break;
            // First successful class-name RFString read would write record97.
            // Earlier token/string failures remain native grammar errors.
            if (Rows.size() == 96)
            {
                Cursor.Unsupported("Native item registry exceeds its ninety-six-slot storage");
                break;
            }
            if (!ItemTablePrivate::Record(Cursor, Row, WeaponNames)) break;
            Rows.push_back(std::move(Row));
        }
    }
    FParseResult Out;
    Out.Status = Cursor.Status();
    Out.Error = Cursor.Error();
    Out.Offset = Cursor.Offset();
    if (Cursor.Good())
    {
        ItemTablePrivate::BindHandlers(Rows);
        Out.Rows = std::move(Rows);
    }
    return Out;
}

int32_t FindClass(const std::vector<FRow>& Rows, const std::string& ClassName)
{
    for (size_t Index = 0; Index < Rows.size(); ++Index)
        if (ItemTablePrivate::Equal(Rows[Index].ClassName, ClassName)) return static_cast<int32_t>(Index);
    return -1;
}

int32_t FindForWeapon(const std::vector<FRow>& Rows, int32_t NativeWeaponIndex)
{
    if (NativeWeaponIndex < 0) return -1;
    for (size_t Index = 0; Index < Rows.size(); ++Index)
        if (Rows[Index].GivesWeaponIndex == NativeWeaponIndex) return static_cast<int32_t>(Index);
    return -1;
}

int32_t FindAmmoForWeapon(const std::vector<FRow>& Rows, int32_t NativeWeaponIndex)
{
    if (NativeWeaponIndex < 0) return -1;
    for (size_t Index = 0; Index < Rows.size(); ++Index)
        if (Rows[Index].AmmoForWeaponIndex == NativeWeaponIndex) return static_cast<int32_t>(Index);
    return -1;
}
}
