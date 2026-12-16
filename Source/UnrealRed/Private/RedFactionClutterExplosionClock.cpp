#include "RedFactionClutterExplosionClock.h"

void FRedFactionClutterExplosionClock::Reset()
{
    Milliseconds = 0;
    ClassDeadlines.Reset();
}

void FRedFactionClutterExplosionClock::Advance(const float DeltaSeconds)
{
    if (FMath::IsFinite(DeltaSeconds) && DeltaSeconds > 0)
    {
        Milliseconds = FMath::Fmod(Milliseconds + static_cast<double>(DeltaSeconds) * 1000.0,
            static_cast<double>(Period));
    }
}

int64 FRedFactionClutterExplosionClock::Arm(const int64 Now, const int32 DurationMilliseconds)
{
    return DurationMilliseconds <= Period - Now
        ? Now + DurationMilliseconds : DurationMilliseconds - (Period - Now);
}

bool FRedFactionClutterExplosionClock::Elapsed(const int64 Now, const int64 Deadline)
{
    return Deadline >= 0 && (Deadline <= Now
        ? Now - Deadline <= HalfPeriod : Deadline - Now > HalfPeriod);
}

void FRedFactionClutterExplosionClock::RegisterClass(const FString& ClassName)
{
    // RF 0x4155EB re-arms even an existing class whenever an instance is created.
    if (!ClassName.IsEmpty()) ClassDeadlines.Add(ClassName.ToLower(), Arm(Now(), 0));
}

bool FRedFactionClutterExplosionClock::TryEmit(const FString& ClassName)
{
    int64* Deadline = ClassDeadlines.Find(ClassName.ToLower());
    if (!Deadline || !Elapsed(Now(), *Deadline)) return false;
    // Reserve before calling effects: UE may synchronously destroy another
    // same-class object, whereas RF defers that object's death update.
    *Deadline = Arm(Now(), 50);
    return true;
}
