#include "RedFactionNativeRandom.h"
#include <cstring>

void FRedFactionNativeRandom::InitializeEngine(const std::uint32_t Seed)
{
    State = Seed;
    bInitialized = true;
    std::uint32_t Discarded = 0;
    TryRead15(Discarded);
    TryRead15(Discarded);
    TryRead15(Discarded);
}

void FRedFactionNativeRandom::Reset()
{
    bInitialized = false;
    State = 0;
}

bool FRedFactionNativeRandom::TryRead15(std::uint32_t& OutValue)
{
    if (!bInitialized) return false;
    State = State * std::uint32_t{214013} + std::uint32_t{2531011};
    OutValue = (State >> 16u) & std::uint32_t{0x7fff};
    return true;
}

bool FRedFactionNativeRandom::TryReadUnit(float& OutValue)
{
    std::uint32_t Value = 0;
    if (!TryRead15(Value)) return false;
    // 567730: exactly float(rand()) / 32768, including its open upper bound.
    OutValue = static_cast<float>(Value) / 32768.0f;
    return true;
}

bool FRedFactionNativeRandom::TryReadRange(const float Minimum, const float Maximum, float& OutValue)
{
    float Unit = 0.0f;
    if (!TryReadUnit(Unit)) return false;
    // 5677D0 stores the unit before mapping and stores the final result.
    // Its 518F60 route callers use 0..radius, 0..2pi and -1..1.
    OutValue = static_cast<float>((static_cast<double>(Maximum) - Minimum) *
        static_cast<double>(Unit) + Minimum);
    return true;
}

bool FRedFactionNativeRandom::TryReadInclusiveInt32(const std::int32_t Minimum,
    const std::int32_t Maximum, std::int32_t& OutValue)
{
    std::uint32_t Random = 0;
    if (!TryRead15(Random)) return false;
    const std::uint32_t WidthBits = static_cast<std::uint32_t>(Maximum) -
        static_cast<std::uint32_t>(Minimum) + std::uint32_t{1};
    std::int32_t Divisor = 0;
    std::memcpy(&Divisor, &WidthBits, sizeof(Divisor));
    if (Divisor == 0) return false;
    // EAX is 0..32767, so IDIV cannot overflow even with divisor -1.
    const std::int32_t Remainder = static_cast<std::int32_t>(Random) % Divisor;
    const std::uint32_t ResultBits = static_cast<std::uint32_t>(Minimum) +
        static_cast<std::uint32_t>(Remainder);
    std::memcpy(&OutValue, &ResultBits, sizeof(OutValue));
    return true;
}
