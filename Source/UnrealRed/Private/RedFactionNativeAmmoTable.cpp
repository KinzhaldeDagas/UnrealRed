#include "RedFactionNativeAmmoTable.h"

#include <utility>

namespace RedFactionNativeAmmo
{
namespace AmmoTablePrivate
{
uint8_t Fold(uint8_t Byte)
{
    return Byte >= 'A' && Byte <= 'Z'
        ? static_cast<uint8_t>(Byte + ('a' - 'A')) : Byte;
}

bool Equal(const std::string& Left, const std::string& Right)
{
    if (Left.size() != Right.size())
    {
        return false;
    }
    for (size_t Index = 0; Index < Left.size(); ++Index)
    {
        if (Fold(static_cast<uint8_t>(Left[Index])) != Fold(static_cast<uint8_t>(Right[Index])))
        {
            return false;
        }
    }
    return true;
}
}

FParseResult Parse(const std::vector<uint8_t>& Bytes)
{
    RedFactionNativeWeapons::FCursor Cursor(Bytes);
    std::vector<FRow> Rows;
    if (Cursor.Require("#Ammo"))
    {
        while (!Cursor.Try("#End"))
        {
            if (!Cursor.Good())
            {
                break;
            }
            FRow Row;
            if (!Cursor.Require("$Name:") || !Cursor.String(Row.Name))
            {
                break;
            }
            // The first completed RFString read writes the native row. Preserve
            // earlier required-token/string errors before this unsafe store.
            // Native507B00 never checks the32 physical records (20-byte stride,
            // proved by62F4D0 destruction) before indexing the next record.
            if (Rows.size() == 32)
            {
                Cursor.Unsupported("Native ammo registry exceeds its thirty-two-slot storage");
                break;
            }
            if (!Cursor.Require("$HUD Icon Filename:") || !Cursor.String(Row.HudIconFilename))
            {
                break;
            }
            Rows.push_back(std::move(Row));
        }
    }
    FParseResult Out;
    Out.Status = Cursor.Status();
    Out.Error = Cursor.Error();
    Out.Offset = Cursor.Offset();
    if (Cursor.Good())
    {
        Out.Rows = std::move(Rows);
    }
    return Out;
}

int32_t Find(const std::vector<FRow>& Rows, const std::string& Name)
{
    for (size_t Index = 0; Index < Rows.size(); ++Index)
    {
        if (AmmoTablePrivate::Equal(Rows[Index].Name, Name))
        {
            return static_cast<int32_t>(Index);
        }
    }
    return -1;
}
}
