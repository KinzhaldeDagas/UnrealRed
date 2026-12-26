#include "RedFactionAIController.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionMultiplayerBotSkill.h"

bool ARedFactionBrowserCharacter::IsAltAISquadMate(const ARedFactionBrowserCharacter* Other) const
{
    if (!IsValid(Other) || Other == this || Other->GetWorld() != GetWorld() || Other->IsPlayerControlled() ||
        bLocalMultiplayerBot != Other->bLocalMultiplayerBot)
    {
        return false;
    }
    if (bLocalMultiplayerBot) { return RedFactionLocalMultiplayerAI::IsTeamMate(this, Other); }
    if (!bPreviewEnemyHasOriginalSourceEntity || !Other->bPreviewEnemyHasOriginalSourceEntity)
    {
        // Enemies spawned without level data have no faction. They form one
        // squad, but never join one that the level authored.
        return !bPreviewEnemyHasOriginalSourceEntity && !Other->bPreviewEnemyHasOriginalSourceEntity;
    }
    // Faction 3 fights everyone, including others with the same code.
    return FRedFactionOriginalAIFriendlinessAdmission::IsValidCode(PreviewEnemyOriginalFriendlinessCode) &&
        PreviewEnemyOriginalFriendlinessCode != 3 &&
        PreviewEnemyOriginalFriendlinessCode == Other->PreviewEnemyOriginalFriendlinessCode;
}

bool ARedFactionBrowserCharacter::IsInSameLevelRoom(const ARedFactionBrowserCharacter* Other) const
{
    const ARedFactionImportedLevelActor* Level = GetDecodedBurnLevelActor();
    int32 Room = INDEX_NONE;
    int32 OtherRoom = INDEX_NONE;
    // An unknown room is not a shared room.
    return IsValid(Level) && IsValid(Other) && Other->GetDecodedBurnLevelActor() == Level &&
        Level->FindImportedGeometryRoom(GetActorLocation(), Room) && Room != INDEX_NONE &&
        Level->FindImportedGeometryRoom(Other->GetActorLocation(), OtherRoom) && OtherRoom == Room;
}

bool ARedFactionBrowserCharacter::IsHostileToPlayersByFaction() const
{
    return bLocalMultiplayerBot || !bPreviewEnemyHasOriginalSourceEntity ||
        FRedFactionOriginalAIFriendlinessAdmission::IsAdmitted(PreviewEnemyOriginalFriendlinessCode,
            FRedFactionOriginalAIFriendlinessAdmission::LocalPlayerEntityCode);
}

bool ARedFactionAIController::ReceiveSecurityCameraAlert(APawn* Target)
{
    if (!IsEligibleUnrealCombatTarget(Target)) return false;
    RecordThreatStimulus(Target, Target->GetActorLocation(), false, 0.0f, 0.0f);
    return true;
}

int32 ARedFactionAIController::UpdateUnrealSquadAlert(const APawn* Target)
{
    const auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    FThreatMemory* Memory = IsValid(Target) ? ThreatMemoryByPawn.Find(Target) : nullptr;
    if (!Memory || Memory->SquadAlertTimeSeconds < 0.0 || !IsUnrealInvestigationPawnAvailable(Body) ||
        GetWorld()->GetTimeSeconds() < Memory->SquadAlertTimeSeconds)
    {
        return 0;
    }
    Memory->SquadAlertTimeSeconds = -1.0;
    if (!IsEligibleUnrealCombatTarget(Target) || !Body->IsHostileToPlayersByFaction()) { return 0; }

    // Share what was seen and when, never where the target is now.
    const FVector SeenLocation = Memory->LastVisibleLocation;
    const float Age = static_cast<float>(GetWorld()->GetTimeSeconds() - Memory->LastVisibleTimeSeconds);
    int32 Alerted = 0;
    for (TActorIterator<ARedFactionBrowserCharacter> Iterator(GetWorld()); Iterator; ++Iterator)
    {
        const ARedFactionBrowserCharacter* Mate = *Iterator;
        auto* MateController = IsValid(Mate) ? Cast<ARedFactionAIController>(Mate->GetController()) : nullptr;
        if (!Body->IsAltAISquadMate(Mate) || !MateController || Mate->IsMissionInactive() ||
            !MateController->IsUnrealInvestigationPawnAvailable(Mate) || !Body->IsInSameLevelRoom(Mate))
        {
            continue;
        }
        // Recorded as heard, not seen: it cannot aim a weapon and is not
        // passed on. Someone alerted must see the target to raise an alert.
        MateController->RecordThreatStimulus(const_cast<APawn*>(Target), SeenLocation, false, 0.0f, Age);
        ++Alerted;
    }
    return Alerted;
}
