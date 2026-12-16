#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionNativeRandomSubsystem.generated.h"

// One host gameplay session represents RF's game-thread CRT stream. Its
// lifetime follows the GameInstance, rather than any actor or resource cache.
// Other not-yet-ported native consumers still leave a call-order parity gap.
UCLASS()
class UNREALRED_API URedFactionNativeRandomSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    URedFactionNativeRandomSubsystem();
    URedFactionNativeRandomSubsystem(FVTableHelper& Helper);
    virtual ~URedFactionNativeRandomSubsystem() override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    bool IsAvailable() const;
    bool TryRead15(uint32& OutValue);
    bool TryReadUnit(float& OutValue);
    bool TryReadRange(float Minimum, float Maximum, float& OutValue);
    bool TryReadInclusiveInt32(int32 Minimum, int32 Maximum, int32& OutValue);
private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};

bool IsRedFactionNativeRandomAvailable(UObject* Context);
bool TryReadRedFactionNativeRandom15(UObject* Context, uint32& OutValue, FString& OutError);
bool TryReadRedFactionNativeRandomUnit(UObject* Context, float& OutValue, FString& OutError);

bool TryReadRedFactionNativeRandomRange(UObject* Context, float Minimum, float Maximum, float& OutValue, FString& OutError);
bool TryReadRedFactionNativeRandomInclusiveInt32(UObject* Context, int32 Minimum, int32 Maximum, int32& OutValue, FString& OutError);
