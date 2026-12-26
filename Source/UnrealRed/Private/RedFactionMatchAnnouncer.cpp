#include "RedFactionBrowserPlayerController.h"

#include "Engine/World.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionMultiplayerState.h"

namespace RedFactionMatchAnnouncer
{
    // sounds.tbl rows of the "mp_ann" voice.
    constexpr int32 GameOver = 78, Winner = 80, OneMinute = 81, ThirtySeconds = 82, CountdownBase = 67;
    constexpr uint32 OneMinuteBit = 1u << 11, ThirtySecondsBit = 1u << 12, ResultBit = 1u << 13;
}

// RF 0x49D230: one minute, thirty seconds, then every second from ten, each once.
int32 ARedFactionBrowserPlayerController::ResolveMatchAnnouncement(const int32 RemainingSeconds, uint32& InOutSpoken)
{
    using namespace RedFactionMatchAnnouncer;
    const auto Say = [&InOutSpoken](const uint32 Bit, const int32 Event)
    {
        if (InOutSpoken & Bit) return static_cast<int32>(INDEX_NONE);
        InOutSpoken |= Bit;
        return Event;
    };
    if (RemainingSeconds >= 55 && RemainingSeconds < 60) return Say(OneMinuteBit, OneMinute);
    if (RemainingSeconds >= 26 && RemainingSeconds <= 30) return Say(ThirtySecondsBit, ThirtySeconds);
    if (RemainingSeconds >= 1 && RemainingSeconds <= 10) return Say(1u << RemainingSeconds, CountdownBase + RemainingSeconds);
    return INDEX_NONE;
}

// RF 0x4A5BB0: a shared first place is no win, and neither is a match alone.
bool ARedFactionBrowserPlayerController::IsStrictMatchWinner(const int32 OwnScore, const TConstArrayView<int32> OtherScores)
{
    for (const int32 Other : OtherScores) if (Other >= OwnScore) return false;
    return !OtherScores.IsEmpty();
}

void ARedFactionBrowserPlayerController::TickMatchAnnouncer()
{
    using namespace RedFactionMatchAnnouncer;
    const auto* State = GetWorld()->GetGameState<ARedFactionMultiplayerGameState>();
    const auto* Self = GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!State || !Self || !State->IsLocalMultiplayerSession()) return;
    const auto& Match = State->GetLocalMultiplayerMatchState();
    if (AnnouncerRound != Match.RoundSequence)
    {
        AnnouncerRound = Match.RoundSequence;
        AnnouncerSpoken = 0;
    }
    const auto& HUD = State->GetRetailHUDPresentation();
    int32 Event = INDEX_NONE;
    if (Match.Phase == ERedFactionLocalMultiplayerMatchPhase::Intermission)
    {
        if (AnnouncerSpoken & ResultBit) return;
        AnnouncerSpoken |= ResultBit;
        TArray<int32, TInlineAllocator<32>> Others;
        int32 Own = Self->GetRedFactionScore();
        if (HUD.IsTeamMode())
        {
            const bool bBlue = Self->GetRedFactionTeam() == 1;
            Own = bBlue ? HUD.BlueTeamScore : HUD.RedTeamScore;
            Others.Add(bBlue ? HUD.RedTeamScore : HUD.BlueTeamScore);
        }
        else
        {
            for (const APlayerState* Player : State->PlayerArray)
                if (const auto* Other = Cast<ARedFactionMultiplayerPlayerState>(Player); Other && Other != Self)
                    Others.Add(Other->GetRedFactionScore());
        }
        Event = IsStrictMatchWinner(Own, Others) ? Winner : GameOver;
    }
    else if (State->IsLocalMultiplayerGameplayActive() && HUD.bMatchTimerActive)
    {
        Event = ResolveMatchAnnouncement(HUD.ResolveRemainingSeconds(State->GetServerWorldTimeSeconds()), AnnouncerSpoken);
    }
    if (Event == INDEX_NONE) return;
    FString Error;
    if (!FRedFactionGlobalSoundRuntime::Play2DEvent(this, Event, Error))
        UE_LOG(LogTemp, Warning, TEXT("RF match announcer row %d: %s"), Event, *Error);
}
