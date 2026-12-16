#pragma once

#include "CoreMinimal.h"

class AActor;
class ARedFactionMultiplayerPlayerState;

// RF 0x4E1E60 / 0x4DBBE0: 64 finalized player-body identities, replaced
// cyclically. Weak object serials retain identity after the body is destroyed.
// The owning game mode must still validate the resolved player's live roster.
class UNREALRED_API FRedFactionMultiplayerBodyCreditHistory
{
public:
    static constexpr int32 Capacity = 64;
    void Reset();
    bool Remember(AActor* Body, ARedFactionMultiplayerPlayerState* Player);
    ARedFactionMultiplayerPlayerState* Resolve(const TWeakObjectPtr<AActor>& Body) const;

private:
    struct FEntry
    {
        TWeakObjectPtr<AActor> Body;
        TWeakObjectPtr<ARedFactionMultiplayerPlayerState> Player;
        FString PlayerIdentity;
    };
    FEntry Entries[Capacity];
    int32 NextEntry = 0;
};
