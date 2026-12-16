#include "RedFactionNativeMissionGlobalsRuntime.h"
#include "RedFactionNativeDeadline.h"

namespace RedFactionNativeMissionGlobals
{
namespace Private
{
    void Changed(FValues& Values) { if (++Values.Revision == 0) ++Values.Revision; }
    bool Current(const FValues& Values, const uint64 Revision, const IBackend& Backend)
    {
        if (Values.Revision != Revision) return false;
        const bool bCurrent = Backend.IsCurrent();
        return bCurrent && Values.Revision == Revision;
    }
}
void ResetNormalLevel(FValues& Values)
{
    Values.bAlarm = false;
    Values.bUndercover = false;
    Private::Changed(Values);
}
FResult Enable(FValues& Values, IBackend& Backend)
{
    FResult Result;
    uint64 Revision = Values.Revision;
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    if (Values.bAlarm) return Result;
    int64 Voice = -1;
    const bool bVoiceKnown = Backend.PlayAlarm51(Voice);
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    Values.VoiceToken = Voice;
    Values.bVoiceTokenKnown = bVoiceKnown;
    Private::Changed(Values); Revision = Values.Revision;
    Result.bAudioUnavailable = !bVoiceKnown;
    int32 Now = 0;
    const bool bClockKnown = Backend.ReadNow(Now) && FRedFactionNativeDeadline::IsValidNow(Now);
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    Values.bDeadlineKnown = bClockKnown;
    if (bClockKnown) Values.Deadline = FRedFactionNativeDeadline::Arm(Now, 17000);
    //The byte write is unconditional after the native timestamp call. An
    //unavailable host time value does not invent a native false alarm byte.
    Values.bAlarm = true;
    Private::Changed(Values);
    Result.bClockUnavailable = !bClockKnown;
    if (Result.bAudioUnavailable || Result.bClockUnavailable) Result.Outcome = EOutcome::Unavailable;
    return Result;
}
FResult Disable(FValues& Values, IBackend& Backend)
{
    FResult Result;
    const uint64 Revision = Values.Revision;
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    const bool bStopped = Backend.StopVoice(Values.VoiceToken, Values.bVoiceTokenKnown);
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    Values.VoiceToken = -1;
    Values.bVoiceTokenKnown = true;
    Values.bAlarm = false;
    Private::Changed(Values);
    Result.bAudioUnavailable = !bStopped;
    if (!bStopped) Result.Outcome = EOutcome::Unavailable;
    return Result;
}
FResult Tick(FValues& Values, IBackend& Backend)
{
    FResult Result;
    uint64 Revision = Values.Revision;
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    if (!Values.bDeadlineKnown)
    { Result.Outcome = EOutcome::Unavailable; Result.bClockUnavailable = true; return Result; }
    //The native elapsed helper rejects a disarmed -1 before reading the clock.
    if (Values.Deadline == -1) return Result;
    if (!Backend.IsDeadlineClockDomainCurrent())
    { Result.Outcome = EOutcome::Unavailable; Result.bClockUnavailable = true; return Result; }
    int32 Now = 0;
    const bool bClockKnown = Backend.ReadNow(Now) && FRedFactionNativeDeadline::IsValidNow(Now);
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    if (!bClockKnown)
    { Result.Outcome = EOutcome::Unavailable; Result.bClockUnavailable = true; return Result; }
    if (!FRedFactionNativeDeadline::Elapsed(Now, Values.Deadline)) return Result;
    Result = Disable(Values, Backend);
    if (Result.Outcome == EOutcome::OwnerChanged) return Result;
    Revision = Values.Revision;
    if (!Private::Current(Values, Revision, Backend)) { Result.Outcome = EOutcome::OwnerChanged; return Result; }
    Values.Deadline = -1;
    Values.bDeadlineKnown = true;
    Private::Changed(Values);
    return Result;
}
}
