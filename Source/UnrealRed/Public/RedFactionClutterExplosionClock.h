#pragma once
#include "CoreMinimal.h"

// RF class+0x70 is shared by all instances of the same clutter definition.
// The streamed level supplies simulation delta, excluding imported-world pause.
class UNREALRED_API FRedFactionClutterExplosionClock
{
public:
    static constexpr int64 Period = 1072800000;
    static constexpr int64 HalfPeriod = 536400000;
    void Reset();
    void Advance(float DeltaSeconds);
    int64 Now() const { return static_cast<int64>(Milliseconds); }
    void RegisterClass(const FString& ClassName);
    bool TryEmit(const FString& ClassName);
    static int64 Arm(int64 Now, int32 DurationMilliseconds);
    static bool Elapsed(int64 Now, int64 Deadline);
private:
    double Milliseconds = 0;
    TMap<FString, int64> ClassDeadlines;
};
