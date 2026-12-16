#include "RedFactionMultiplayerBotSkill.h"

#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionMultiplayerState.h"

FRedFactionMultiplayerBotSkillProfile FRedFactionMultiplayerBotSkillProfile::ForSkill(
    const ERedFactionMultiplayerBotSkill Skill)
{
    FRedFactionMultiplayerBotSkillProfile Profile;
    switch (Skill)
    {
        case ERedFactionMultiplayerBotSkill::Easy:
            Profile.ReactionSeconds = 0.85f;
            Profile.AdditionalAimSpreadDegrees = 5.0f;
            Profile.FirePauseScale = 1.75f;
            Profile.CoverHealthFractionThreshold = 0.25f;
            break;
        case ERedFactionMultiplayerBotSkill::Hard:
            Profile.ReactionSeconds = 0.12f;
            Profile.AdditionalAimSpreadDegrees = 0.5f;
            Profile.FirePauseScale = 1.0f;
            Profile.CoverHealthFractionThreshold = 0.6f;
            break;
        case ERedFactionMultiplayerBotSkill::Normal:
            break;
    }
    return Profile;
}

bool RedFactionLocalMultiplayerAI::IsLivingParticipant(const APawn* Pawn)
{
    const ARedFactionBrowserCharacter* Character = Cast<ARedFactionBrowserCharacter>(Pawn);
    if (!IsValid(Character) || !Character->IsActorInitialized() ||
        Character->IsActorBeingDestroyed() || !Character->GetWorld() ||
        !Character->IsAltAICombatTargetAvailable())
    {
        return false;
    }
    const AController* Controller = Character->GetController();
    const ARedFactionMultiplayerPlayerState* State =
        Character->GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!IsValid(Controller) || Controller->GetPawn() != Character ||
        Controller->GetWorld() != Character->GetWorld() || !IsValid(State) ||
        Controller->PlayerState != State)
    {
        return false;
    }
    return Character->IsLocalMultiplayerBot()
        ? State->IsABot()
        : !State->IsABot() && IsValid(Cast<APlayerController>(Controller));
}

bool RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(
    const APawn* Observer, const APawn* Candidate)
{
    const auto* Bot = Cast<ARedFactionBrowserCharacter>(Observer);
    if (!IsValid(Bot) || !Bot->IsLocalMultiplayerBot() || Observer == Candidate ||
        !IsLivingParticipant(Observer) || !IsLivingParticipant(Candidate) ||
        Observer->GetWorld() != Candidate->GetWorld())
    {
        return false;
    }
    const auto* State = Observer->GetWorld()->GetGameState<ARedFactionMultiplayerGameState>();
    // Possession can outlive roster removal during disconnect/round cleanup.
    // Only active registered participants may feed target selection, damage
    // awareness, squad separation and weapon safety's opponent exemption.
    return State && State->IsLocalMultiplayerSession() && State->IsLocalMultiplayerGameplayActive() &&
        State->GetRetailHUDPresentation().Mode == ERedFactionMultiplayerHUDMode::Deathmatch &&
        State->PlayerArray.Contains(Observer->GetPlayerState()) &&
        State->PlayerArray.Contains(Candidate->GetPlayerState());
}
