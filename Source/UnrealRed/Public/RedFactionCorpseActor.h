#pragma once

#include "CoreMinimal.h"
#include "RedFactionBrowserCharacter.h"

#include "RedFactionCorpseActor.generated.h"

/**
 * RF.exe allocates a common-object type 7 when a dead Entity completes its
 * death action. This distinct replicated actor preserves that ownership
 * boundary while reusing the decoded character renderer and animation path.
 */
UCLASS(NotBlueprintable)
class UNREALRED_API ARedFactionCorpseActor final : public ARedFactionBrowserCharacter
{
    GENERATED_BODY()
};
