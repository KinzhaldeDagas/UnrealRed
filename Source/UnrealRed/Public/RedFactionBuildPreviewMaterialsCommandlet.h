#pragma once

#include "Commandlets/Commandlet.h"
#include "RedFactionBuildPreviewMaterialsCommandlet.generated.h"

UCLASS()
class UNREALRED_API URedFactionBuildPreviewMaterialsCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    URedFactionBuildPreviewMaterialsCommandlet();

    virtual int32 Main(const FString& Params) override;
};
