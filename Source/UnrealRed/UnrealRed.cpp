#include "Modules/ModuleManager.h"
#include "Private/RedFactionCombatTransportProbe.h"
#include "Private/RedFactionLevelCombatProbe.h"
#include "Private/RedFactionLocalMultiplayerProbe.h"

class FUnrealRedModule : public FDefaultGameModuleImpl
{
public:
    virtual void StartupModule() override
    {
        FDefaultGameModuleImpl::StartupModule();
        StartRedFactionCombatTransportProbe();
        StartRedFactionLevelCombatProbe();
        StartRedFactionLocalMultiplayerProbe();
        StartRedFactionDevGameModeProbe();
    }

    virtual void ShutdownModule() override
    {
        StopRedFactionLevelCombatProbe();
        StopRedFactionLocalMultiplayerProbe();
        StopRedFactionDevGameModeProbe();
        StopRedFactionCombatTransportProbe();
        FDefaultGameModuleImpl::ShutdownModule();
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FUnrealRedModule, UnrealRed, "UnrealRed");
