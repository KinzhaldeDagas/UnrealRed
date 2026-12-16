#include "RedFactionNativeEmitterPoolSubsystem.h"
#include "RedFactionNativeEmitterPool.h"
#include "RedFactionNativeEmitterClockSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace RedFactionNativeEmitterPoolPrivate
{
    uint64 NextIdentity = 1;
    bool bIdentityExhausted = false;

    uint64 AllocateIdentity()
    {
        if (bIdentityExhausted || !NextIdentity) return 0;
        const uint64 Result = NextIdentity;
        if (NextIdentity == MAX_uint64) bIdentityExhausted = true;
        else ++NextIdentity;
        return Result;
    }

    void AdvanceLifetime(uint64& Value)
    {
        if (++Value == 0) ++Value;
    }
}

URedFactionNativeEmitterPoolSubsystem::URedFactionNativeEmitterPoolSubsystem() = default;
URedFactionNativeEmitterPoolSubsystem::URedFactionNativeEmitterPoolSubsystem(FVTableHelper& Helper)
    : Super(Helper) {}
URedFactionNativeEmitterPoolSubsystem::~URedFactionNativeEmitterPoolSubsystem() = default;

void URedFactionNativeEmitterPoolSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    RedFactionNativeEmitterPoolPrivate::AdvanceLifetime(LifetimeSerial);
    const uint64 ExpectedLifetime = LifetimeSerial;
    const auto Retired = MoveTemp(Pool);
    if (Retired) Retired->Revoke();
    Instance.Reset();
    Super::Initialize(Collection);
    Collection.InitializeDependency<URedFactionNativeEmitterClockSubsystem>();
    UGameInstance* CurrentInstance = GetGameInstance();
    if (!IsInGameThread() || LifetimeSerial != ExpectedLifetime || Pool ||
        !IsValid(CurrentInstance)) return;
    const uint64 Identity = RedFactionNativeEmitterPoolPrivate::AllocateIdentity();
    if (!Identity) return;
    Instance = CurrentInstance;
    Pool = MakeShared<FRedFactionNativeEmitterPool>(Identity);
}

void URedFactionNativeEmitterPoolSubsystem::Deinitialize()
{
    RedFactionNativeEmitterPoolPrivate::AdvanceLifetime(LifetimeSerial);
    const auto Retired = MoveTemp(Pool);
    if (Retired) Retired->Revoke();
    Instance.Reset();
    Super::Deinitialize();
}

bool TryCaptureRedFactionNativeEmitterPool(const UObject* Context,
    TSharedPtr<FRedFactionNativeEmitterPool>& OutPool, FString& OutError)
{
    OutPool.Reset();
    if (!IsInGameThread() || !IsValid(Context))
    { OutError = TEXT("The native emitter pool context is unavailable."); return false; }
    UWorld* World = Context->GetWorld();
    UGameInstance* Instance = IsValid(World) && !World->bIsTearingDown
        ? World->GetGameInstance() : nullptr;
    auto* Subsystem = IsValid(Instance)
        ? Instance->GetSubsystem<URedFactionNativeEmitterPoolSubsystem>() : nullptr;
    if (!IsValid(Subsystem))
    { OutError = TEXT("The native emitter pool owner is unavailable."); return false; }
    const auto Held = Subsystem->Pool;
    const uint64 ExpectedLifetime = Subsystem->LifetimeSerial;
    // These queries can reenter host code. Complete them before checking the
    // captured lease and its lifetime; never write through a provider outref.
    const UWorld* PrimaryWorld = IsValid(Instance) ? Instance->GetWorld() : nullptr;
    const UWorld* FinalContextWorld = IsValid(Context) ? Context->GetWorld() : nullptr;
    const UGameInstance* FinalInstance = IsValid(World) ? World->GetGameInstance() : nullptr;
    const UGameInstance* SubsystemInstance = IsValid(Subsystem) ? Subsystem->GetGameInstance() : nullptr;
    if (!IsValid(Context) || !IsValid(World) || World->bIsTearingDown ||
        !IsValid(Instance) || !IsValid(Subsystem) || !Held || !Held->IsAlive() ||
        PrimaryWorld != World || FinalContextWorld != World || FinalInstance != Instance ||
        SubsystemInstance != Instance || Subsystem->Instance.Get() != Instance ||
        Subsystem->Pool.Get() != Held.Get() || Subsystem->LifetimeSerial != ExpectedLifetime)
    { OutError = TEXT("The native emitter pool query was superseded."); return false; }
    OutPool = Held;
    OutError.Reset();
    return true;
}
