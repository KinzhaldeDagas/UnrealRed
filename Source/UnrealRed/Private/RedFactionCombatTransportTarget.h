#pragma once

#include "RedFactionBrowserCharacter.h"
#include "RedFactionCombatTransportTarget.generated.h"

// A type marker for the opt-in development probe. All combat and replication
// behavior comes from the production character; dynamic actor names do not
// survive network spawning, so the probe identifies this class on each peer.
UCLASS(NotPlaceable, Transient)
class ARedFactionCombatTransportTarget : public ARedFactionBrowserCharacter
{
    GENERATED_BODY()
};

UCLASS(NotPlaceable, Transient)
class ARedFactionCombatTransportVictim : public ARedFactionBrowserCharacter
{
    GENERATED_BODY()
};
