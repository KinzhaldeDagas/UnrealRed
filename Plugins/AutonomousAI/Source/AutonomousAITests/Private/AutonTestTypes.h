#pragma once

#include "SmartObjectDefinition.h"
#include "AutonTestTypes.generated.h"

// A slot is only valid with a behaviour, and the engine's base class is abstract.
UCLASS(HideDropdown, NotBlueprintType)
class UAutonTestSlotBehavior : public USmartObjectBehaviorDefinition
{
	GENERATED_BODY()
};
