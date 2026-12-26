#pragma once

#include "CoreMinimal.h"

namespace RedFactionRetailPlayerLimits
{
    // The last entry of the RF create-game selector table (0x661EF8), and the
    // ceiling documented by dedicated_server.txt. It counts the local player.
    inline constexpr int32 MaximumPlayers = 32;
    inline constexpr int32 MaximumBots = MaximumPlayers - 1;
    // PC RF ships no bots. A new multiplayer level starts with this many, which
    // makes eight with the local player. A host can choose another count.
    inline constexpr int32 DefaultBots = 7;
}
