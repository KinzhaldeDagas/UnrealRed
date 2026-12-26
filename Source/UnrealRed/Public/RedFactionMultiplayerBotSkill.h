#pragma once

#include "CoreMinimal.h"
#include "RedFactionMultiplayerBotSkill.generated.h"

// Authored UnrealRed LAN bot difficulty. These are host gameplay settings,
// independent of RF's decoded Original AI and weapon damage definitions.
UENUM(BlueprintType)
enum class ERedFactionMultiplayerBotSkill : uint8
{
    Easy,
    Normal,
    Hard,
};

struct UNREALRED_API FRedFactionMultiplayerBotSkillProfile
{
    float ReactionSeconds = 0.4f;
    float AdditionalAimSpreadDegrees = 2.25f;
    float FirePauseScale = 1.25f;
    float CoverHealthFractionThreshold = 0.4f;
    // How badly hurt a bot must be to think of running, and how often it does.
    float RetreatHealthFraction = 0.4f;
    float RetreatChance = 0.6f;

    static FRedFactionMultiplayerBotSkillProfile ForSkill(ERedFactionMultiplayerBotSkill Skill);
};

class APawn;
namespace RedFactionLocalMultiplayerAI
{
    // Current possession and a live RF multiplayer identity are required; a
    // retained corpse/player state alone cannot become a combat participant.
    UNREALRED_API bool IsLivingParticipant(const APawn* Pawn);
    // Shared combat relationship for Deathmatch, unscored Free Play and Team
    // Deathmatch. Unassigned teams and unsupported objectives stay protected.
    UNREALRED_API bool IsDeathmatchOpponent(const APawn* Observer, const APawn* Candidate);
    // Living participants on the same assigned team. Modes without teams have none.
    UNREALRED_API bool IsTeamMate(const APawn* Observer, const APawn* Candidate);
}
