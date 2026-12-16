#pragma once
#include <cstdint>

// RF's CRT random state, shared by represented native gameplay consumers.
// 605ACA/605ADC; engine594700 seeds and consumes three startup values.
class FRedFactionNativeRandom
{
public:
    void InitializeEngine(std::uint32_t Seed);
    void Reset();
    bool IsInitialized() const { return bInitialized; }
    bool TryRead15(std::uint32_t& OutValue);
    bool TryReadUnit(float& OutValue);
    bool TryReadRange(float Minimum, float Maximum, float& OutValue);
    // 55EFF0 consumes one draw before signed division by the wrapped width.
    // A zero divisor is an unsupported native fault, with the draw retained.
    bool TryReadInclusiveInt32(std::int32_t Minimum, std::int32_t Maximum, std::int32_t& OutValue);
private:
    std::uint32_t State = 0;
    bool bInitialized = false;
};
