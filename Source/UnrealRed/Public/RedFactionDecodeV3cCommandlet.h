#pragma once

#include "Commandlets/Commandlet.h"
#include "RedFactionDecodeV3cCommandlet.generated.h"

UCLASS()
class UNREALRED_API URedFactionDecodeV3cCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    URedFactionDecodeV3cCommandlet();

    virtual int32 Main(const FString& Params) override;
};
