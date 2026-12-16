#pragma once

#include "Commandlets/Commandlet.h"
#include "RedFactionImportPBRMaterialsCommandlet.generated.h"

UCLASS()
class UNREALRED_API URedFactionImportPBRMaterialsCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    URedFactionImportPBRMaterialsCommandlet();

    virtual int32 Main(const FString& Params) override;
};
