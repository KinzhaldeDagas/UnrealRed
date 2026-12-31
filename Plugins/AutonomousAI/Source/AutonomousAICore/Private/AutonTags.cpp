#include "AutonTags.h"
#include "Modules/ModuleManager.h"

namespace AutonTags
{
#define AUTON_DEFINE(Name, Text) UE_DEFINE_GAMEPLAY_TAG(Name, Text);
	AUTON_TAG_LIST(AUTON_DEFINE)
#undef AUTON_DEFINE
}

IMPLEMENT_MODULE(FDefaultModuleImpl, AutonomousAICore)
