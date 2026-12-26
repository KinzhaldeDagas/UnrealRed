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
            Profile.RetreatHealthFraction = 0.25f;
            Profile.RetreatChance = 0.35f;
            break;
        case ERedFactionMultiplayerBotSkill::Hard:
            Profile.ReactionSeconds = 0.12f;
            Profile.AdditionalAimSpreadDegrees = 0.5f;
            Profile.FirePauseScale = 1.0f;
            Profile.CoverHealthFractionThreshold = 0.6f;
            Profile.RetreatHealthFraction = 0.5f;
            Profile.RetreatChance = 0.8f;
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
    if (!State || !State->IsLocalMultiplayerSession() || !State->IsLocalMultiplayerGameplayActive() ||
        !State->PlayerArray.Contains(Observer->GetPlayerState()) ||
        !State->PlayerArray.Contains(Candidate->GetPlayerState())) return false;
    const auto Mode = State->GetRetailHUDPresentation().Mode;
    if (Mode == ERedFactionMultiplayerHUDMode::Deathmatch || Mode == ERedFactionMultiplayerHUDMode::Disabled)
        return true;
    if (!State->GetRetailHUDPresentation().IsTeamMode()) return false;
    const auto* A = Observer->GetPlayerState<ARedFactionMultiplayerPlayerState>();
    const auto* B = Candidate->GetPlayerState<ARedFactionMultiplayerPlayerState>();
    return A && B && A->GetRedFactionTeam() >= 0 && A->GetRedFactionTeam() <= 1 &&
        B->GetRedFactionTeam() >= 0 && B->GetRedFactionTeam() <= 1 &&
        A->GetRedFactionTeam() != B->GetRedFactionTeam();
}

bool RedFactionLocalMultiplayerAI::IsTeamMate(const APawn* Observer, const APawn* Candidate)
{
    if (Observer == Candidate || !IsLivingParticipant(Observer) || !IsLivingParticipant(Candidate) ||
        Observer->GetWorld() != Candidate->GetWorld())
    {
        return false;
    }
    const auto* State = Observer->GetWorld()->GetGameState<ARedFactionMultiplayerGameState>();
    if (!State || !State->IsLocalMultiplayerSession() || !State->IsLocalMultiplayerGameplayActive() ||
        !State->GetRetailHUDPresentation().IsTeamMode() ||
        !State->PlayerArray.Contains(Observer->GetPlayerState()) ||
        !State->PlayerArray.Contains(Candidate->GetPlayerState()))
    {
        return false;
    }
    const int32 Team = Observer->GetPlayerState<ARedFactionMultiplayerPlayerState>()->GetRedFactionTeam();
    return Team >= 0 && Team <= 1 &&
        Candidate->GetPlayerState<ARedFactionMultiplayerPlayerState>()->GetRedFactionTeam() == Team;
}
