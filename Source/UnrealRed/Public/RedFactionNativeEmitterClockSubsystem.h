#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionNativeEmitterClockSubsystem.generated.h"

struct FRedFactionNativeEmitterClockSample
{
    uint64 Domain = 0;
    uint64 Revision = 0;
    int32 GameMilliseconds = 0;
    float EffectiveDeltaSeconds = 0.0f;
    // Startup raw time is known (one) before the first host frame supplies
    // a delta. Initializers need raw time and must not wait for that delta.
    bool bEffectiveDeltaKnown = false;
};

// One GameInstance represents RF's process clock lifetime. Level imports and
// resource-cache changes never reset it. The existing mission pre-actor hook
// supplies the UE frame/pause adapter; this owner registers no second delegate.
UCLASS()
class UNREALRED_API URedFactionNativeEmitterClockSubsystem final : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    URedFactionNativeEmitterClockSubsystem();
    URedFactionNativeEmitterClockSubsystem(FVTableHelper& Helper);
    virtual ~URedFactionNativeEmitterClockSubsystem() override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    // A new admitted frame may sample its current pause inputs after the
    // World/GameInstance queries. Stale/foreign/duplicate frames do not call it.
    bool AdvanceHostFrame(UWorld* World, uint64 HostFrame, float EffectiveDeltaSeconds,
        int32 GamePauseDepth, int32 FramePauseDepth, FString& OutError,
        const TFunction<bool(int32&, int32&)>& CapturePauseInputs = {});
    bool TryCaptureForWorld(const UWorld* World,
        FRedFactionNativeEmitterClockSample& OutSample, FString& OutError) const;
    bool IsDomainCurrentForWorld(const UWorld* World, uint64 Domain) const;

private:
    friend bool TryCaptureRedFactionNativeEmitterClock(const UObject*,
        FRedFactionNativeEmitterClockSample&, FString&);
    friend bool IsRedFactionNativeEmitterClockDomainCurrent(const UObject*, uint64);
    struct FImpl;
    TSharedPtr<FImpl> Impl;
    uint64 LifetimeSerial = 0;
};

bool TryCaptureRedFactionNativeEmitterClock(const UObject* Context,
    FRedFactionNativeEmitterClockSample& OutSample, FString& OutError);
bool IsRedFactionNativeEmitterClockDomainCurrent(const UObject* Context, uint64 Domain);
