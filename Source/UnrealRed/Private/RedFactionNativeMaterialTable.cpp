#include "RedFactionNativeMaterialTable.h"
#include <utility>

namespace RedFactionNativeMaterials
{
namespace
{
constexpr const char* Names[] = {"Default", "Rock", "Metal", "Flesh", "Water", "Lava", "Solid", "Sand", "Ice", "Glass"};
uint8_t Fold(uint8_t C) { return C >= 'A' && C <= 'Z' ? static_cast<uint8_t>(C + ('a' - 'A')) : C; }
bool Equal(const std::string& A, const char* B)
{
    size_t I = 0;
    for (; I < A.size() && B[I]; ++I)
        if (Fold(static_cast<uint8_t>(A[I])) != Fold(static_cast<uint8_t>(B[I]))) return false;
    return I == A.size() && !B[I];
}
}
int32_t FindName(const std::string& Name)
{
    for (int32_t I = 0; I < 10; ++I) if (Equal(Name, Names[I])) return I;
    return 0;
}
bool ReadTraction(const FTable& Table, int32_t Material, float& Out)
{
    const auto& Row = Table.Rows[Material > 0 && Material < 10 ? Material : 0];
    if (!Row.bKnown) return false;
    Out = Row.Traction;
    return true;
}
FParseResult Parse(const std::vector<uint8_t>& Bytes, const FTable* Prior)
{
    RedFactionNativeWeapons::FCursor Cursor(Bytes);
    FTable Pending = Prior ? *Prior : FTable{};
    if (Cursor.Require("#Materials"))
    {
        while (Cursor.Good() && !Cursor.Try("#End"))
        {
            std::string Name;
            if (!Cursor.Require("$name:") || !Cursor.String(Name)) break;
            const int32_t Id = FindName(Name);
            while (Cursor.Try("$bitmap prefix:"))
            {
                std::string Prefix;
                if (!Cursor.String(Prefix)) break;
                Pending.Prefixes.push_back({std::move(Prefix), Id});
            }
            FRow Row;
            if (!Cursor.Require("$elasticity:") || !Cursor.Number(Row.Elasticity) ||
                !Cursor.Require("$friction:") || !Cursor.Number(Row.Friction) ||
                !Cursor.Require("$density:") || !Cursor.Number(Row.Density) ||
                !Cursor.Require("$bouyancy:") || !Cursor.Number(Row.Buoyancy) ||
                !Cursor.Require("$traction:") || !Cursor.Number(Row.Traction) ||
                !Cursor.Require("$debris bitmap:") || !Cursor.String(Row.DebrisBitmap)) break;
            Row.bKnown = true;
            Pending.Rows[Id] = std::move(Row);
        }
    }
    if (Cursor.Good() && Cursor.Require("#Material Hit Sounds"))
    {
        std::array<int32_t, 10> Columns{};
        for (size_t I = 0; I < 10 && Cursor.Good(); ++I)
        {
            std::string Name;
            if (Cursor.String(Name)) Columns[I] = FindName(Name);
        }
        for (size_t I = 0; I < 10 && Cursor.Good(); ++I)
        {
            std::string Name;
            if (!Cursor.String(Name)) break;
            const int32_t Row = FindName(Name);
            for (size_t J = 0; J < 10 && Cursor.Good(); ++J)
            {
                int32_t Count = 0;
                if (!Cursor.Int(Count)) break;
                const size_t Index = static_cast<size_t>(Row * 10 + Columns[J]);
                Pending.HitCounts[Index] = Count;
                Pending.HitCountsKnown[Index] = true;
            }
        }
    }
    FParseResult Result;
    Result.Status = Cursor.Status(); Result.Error = Cursor.Error(); Result.Offset = Cursor.Offset();
    //A malformed candidate is not a usable resource snapshot. No live table
    //is mutated; caller retires this source rather than claiming rollback in RF.
    if (Cursor.Good()) Result.Table = std::move(Pending);
    return Result;
}
}
