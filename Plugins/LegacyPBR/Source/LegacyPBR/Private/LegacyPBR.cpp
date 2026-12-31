#include "CoreMinimal.h"
#include "Interfaces/IPluginManager.h"
#include "ShaderCore.h"

class FLegacyPBRModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        const FString Root = IPluginManager::Get().FindPlugin(TEXT("LegacyPBR"))->GetBaseDir();
        AddShaderSourceDirectoryMapping(TEXT("/Plugin/LegacyPBR"), Root / TEXT("Shaders"));
    }
};
IMPLEMENT_MODULE(FLegacyPBRModule, LegacyPBR)
