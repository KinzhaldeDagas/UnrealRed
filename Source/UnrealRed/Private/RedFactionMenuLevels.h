#pragma once

#include "CoreMinimal.h"
#include "RedFactionMultiplayerState.h"

struct FRedFactionMenuLevel
{
    FString File;   // dm01.rfl
    FString Name;   // The Lobby
};

// The multiplayer levels of the chosen installation, with the names the game
// shows for them.
namespace RedFactionMenuLevels
{
    bool IsCampaignLevel(const FString& File, const FString& Archive);
    // The original offers dm levels for Deathmatch and Team Deathmatch and ctf
    // levels for Capture the Flag. A level named otherwise is offered for all.
    bool Suits(const FString& File, ERedFactionMultiplayerHUDMode Mode);
    FString ReadName(TConstArrayView<uint8> LevelHeader, const TMap<int32, FString>& Strings);
    TArray<FRedFactionMenuLevel> Find(UObject* WorldContext, FString& OutError);
}
