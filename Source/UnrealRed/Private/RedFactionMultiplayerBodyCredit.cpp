#include "RedFactionMultiplayerBodyCredit.h"

#include "RedFactionMultiplayerState.h"
#include "GameFramework/Actor.h"

void FRedFactionMultiplayerBodyCreditHistory::Reset()
{
    for (FEntry& Entry : Entries) { Entry = FEntry(); }
    NextEntry = 0;
}

bool FRedFactionMultiplayerBodyCreditHistory::Remember(
    AActor* Body, ARedFactionMultiplayerPlayerState* Player)
{
    if (!IsValid(Body) || !IsValid(Player) || Player->GetSessionPlayerIdentity().IsEmpty())
    {
        return false;
    }
    const TWeakObjectPtr<AActor> Identity(Body);
    for (const FEntry& Entry : Entries)
    {
        // RF clears Player+0x14 after registration, preventing a second
        // registration. UE may retain the possessed body for presentation.
        if (Entry.Body.HasSameIndexAndSerialNumber(Identity)) { return false; }
    }
    FEntry& Entry = Entries[NextEntry];
    Entry.Body = Body;
    Entry.Player = Player;
    Entry.PlayerIdentity = Player->GetSessionPlayerIdentity();
    NextEntry = (NextEntry + 1) % Capacity;
    return true;
}

ARedFactionMultiplayerPlayerState* FRedFactionMultiplayerBodyCreditHistory::Resolve(
    const TWeakObjectPtr<AActor>& Body) const
{
    if (Body.IsExplicitlyNull()) { return nullptr; }
    for (const FEntry& Entry : Entries)
    {
        if (Entry.Body.HasSameIndexAndSerialNumber(Body))
        {
            ARedFactionMultiplayerPlayerState* Player = Entry.Player.Get();
            return IsValid(Player) && Player->GetSessionPlayerIdentity() == Entry.PlayerIdentity
                ? Player : nullptr;
        }
    }
    return nullptr;
}
