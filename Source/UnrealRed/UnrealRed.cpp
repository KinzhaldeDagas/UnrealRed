#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Private/RedFactionCombatTransportProbe.h"
#include "Private/RedFactionLegacyAudit.h"
#include "Private/RedFactionLevelCombatProbe.h"
#include "Private/RedFactionLocalMultiplayerProbe.h"

class FUnrealRedModule : public FDefaultGameModuleImpl
{
public:
    virtual void StartupModule() override
    {
        FDefaultGameModuleImpl::StartupModule();
        // A failed engine self-check freezes a game for up to twenty seconds
        // while its crash report is made. A player gets the log lines only;
        // the editor and automated runs keep the full report.
        if (!GIsEditor && !IsRunningCommandlet() && !FApp::IsUnattended())
            if (IConsoleVariable* Reports = IConsoleManager::Get().FindConsoleVariable(TEXT("core.EnsuresAreErrors")))
                Reports->Set(0, ECVF_SetByCode);
        StartRedFactionCombatTransportProbe();
        StartRedFactionLevelCombatProbe();
        StartRedFactionLocalMultiplayerProbe();
        StartRedFactionDevGameModeProbe();
        StartRedFactionLegacyAudit();
    }

    virtual void ShutdownModule() override
    {
        StopRedFactionLegacyAudit();
        StopRedFactionLevelCombatProbe();
        StopRedFactionLocalMultiplayerProbe();
        StopRedFactionDevGameModeProbe();
        StopRedFactionCombatTransportProbe();
        FDefaultGameModuleImpl::ShutdownModule();
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FUnrealRedModule, UnrealRed, "UnrealRed");
