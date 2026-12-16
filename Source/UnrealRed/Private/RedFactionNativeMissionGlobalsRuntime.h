#pragma once
#include "CoreMinimal.h"

namespace RedFactionNativeMissionGlobals
{
//6612A4(active) and6612A8(configured) are independent process values, both
//initialized1 in this PE. Normal mission reset4EF150 does not reset either.
struct FDifficulty
{
    int32 Active = 1;
    int32 Configured = 1;
    //4494E0 console: invalid input preserves active, then copies active to config.
    void ApplyConsoleChoice(const int32 Choice)
    {
        if (Choice >= 0 && Choice <= 3) Active = Choice;
        Configured = Active;
    }
    //46B5C0 after a successful UI child callback; no choice-range validation.
    void ApplyGameplayChoice(const int32 Choice, const uint8 MultiplayerRuntime)
    {
        Configured = Choice;
        if (MultiplayerRuntime == 0) Active = Configured;
    }
    //5085B0 SP profile /5086D0 MP profile (4AEFE0 returns literal0).
    void ApplyWeaponProfile(const bool bMultiplayerRuntime)
    {
        Active = bMultiplayerRuntime ? 0 : Configured;
    }
    bool TryReadAcquisitionCadence(int32& OutMilliseconds) const
    {
        //661274 has four native entries. Out-of-table indexing is unsupported,
        //never clamped or turned into a fabricated successful scan cadence.
        static constexpr int32 Cadence[] = {600, 450, 300, 200};
        if (Active < 0 || Active >= 4) return false;
        OutMilliseconds = Cadence[Active];
        return true;
    }
};

// One GI owns this value frame. Voice tokens are host retained-voice identities,
// never RF's raw generation-tagged thirty-slot pool handles.
struct FValues
{
    bool bAlarm = false;
    bool bUndercover = false;
    int32 Deadline = -1; //4EEFF0 profile initialization, not every level reset.
    int64 VoiceToken = -1;
    bool bDeadlineKnown = true;
    bool bVoiceTokenKnown = true;
    uint64 Revision = 0;
};
enum class EOutcome { Completed, Unavailable, OwnerChanged };
struct FResult
{
    EOutcome Outcome = EOutcome::Completed;
    bool bAudioUnavailable = false;
    bool bClockUnavailable = false;
};
class IBackend
{
public:
    virtual ~IBackend() = default;
    virtual bool IsCurrent() const = 0;
    //Known sound-device/load failure completes with token -1. Missing source,
    //codec or native voice-pool ownership is a distinct unavailable effect.
    virtual bool PlayAlarm51(int64& OutVoiceToken) = 0;
    virtual bool StopVoice(int64 VoiceToken, bool bTokenKnown) = 0;
    virtual bool ReadNow(int32& OutNow) = 0;
    virtual bool IsDeadlineClockDomainCurrent() const = 0;
};
void ResetNormalLevel(FValues& Values); //4EF150: bytes only.
FResult Enable(FValues& Values, IBackend& Backend); //4EF780
FResult Disable(FValues& Values, IBackend& Backend); //4EF7D0
FResult Tick(FValues& Values, IBackend& Backend); //4EF740
}
