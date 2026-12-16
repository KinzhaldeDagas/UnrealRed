#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionNativeEmitterPoolSubsystem.generated.h"

class FRedFactionNativeEmitterPool;

// RF allocates its 128 emitter records once at process startup (4CE0F0).
// A GameInstance is the host process-domain adapter. Importing/unloading a
// level does not reconstruct the pool or reclaim another owner's records.
// The pool has no Tick: each native owner retains its own processing phase.
UCLASS()
class UNREALRED_API URedFactionNativeEmitterPoolSubsystem final : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    URedFactionNativeEmitterPoolSubsystem();
    URedFactionNativeEmitterPoolSubsystem(FVTableHelper& Helper);
    virtual ~URedFactionNativeEmitterPoolSubsystem() override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

private:
    friend bool TryCaptureRedFactionNativeEmitterPool(const UObject*,
        TSharedPtr<FRedFactionNativeEmitterPool>&, FString&);
    TSharedPtr<FRedFactionNativeEmitterPool> Pool;
    TWeakObjectPtr<UGameInstance> Instance;
    uint64 LifetimeSerial = 0;
};

// Resolve the live primary World once, then use the returned pure pool lease.
// Operations on that lease never query UObject/resource providers. GI teardown
// revokes outstanding leases before any external teardown callbacks run.
bool TryCaptureRedFactionNativeEmitterPool(const UObject* Context,
    TSharedPtr<FRedFactionNativeEmitterPool>& OutPool, FString& OutError);
