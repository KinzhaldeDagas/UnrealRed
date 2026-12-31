#pragma once
#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "LegacyBakeCommandlet.generated.h"

UCLASS()
class ULegacyBakeCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    ULegacyBakeCommandlet();
    virtual int32 Main(const FString& Params) override;
    static bool Publish(const FString& Report, FString& Result, class URuntimeVirtualTexture* RVT = nullptr);
};
