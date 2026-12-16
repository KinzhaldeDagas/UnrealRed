#include "RedFactionNativeRandomSubsystem.h"
#include "RedFactionNativeRandom.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/DateTime.h"

struct URedFactionNativeRandomSubsystem::FImpl
{
    FRedFactionNativeRandom Random;
};

URedFactionNativeRandomSubsystem::URedFactionNativeRandomSubsystem() = default;
URedFactionNativeRandomSubsystem::URedFactionNativeRandomSubsystem(FVTableHelper& Helper) : Super(Helper) {}
URedFactionNativeRandomSubsystem::~URedFactionNativeRandomSubsystem() = default;

void URedFactionNativeRandomSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Impl = MakeUnique<FImpl>();
    if (IsInGameThread())
    {
        // 4F1440->594700(-1): low DWORD of time64, followed by three draws.
        // Mapping RF process startup to GameInstance startup is a host
        // lifecycle adapter; actor creation and level rebuild never reseed it.
        const int64 UnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
        Impl->Random.InitializeEngine(static_cast<uint32>(UnixSeconds));
    }
}

void URedFactionNativeRandomSubsystem::Deinitialize()
{
    if (Impl) Impl->Random.Reset();
    Impl.Reset();
    Super::Deinitialize();
}

bool URedFactionNativeRandomSubsystem::IsAvailable() const
{
    return IsInGameThread() && IsValid(GetGameInstance()) && Impl && Impl->Random.IsInitialized();
}

bool URedFactionNativeRandomSubsystem::TryRead15(uint32& OutValue)
{
    return IsAvailable() && Impl->Random.TryRead15(OutValue);
}

bool URedFactionNativeRandomSubsystem::TryReadUnit(float& OutValue)
{
    return IsAvailable() && Impl->Random.TryReadUnit(OutValue);
}

bool URedFactionNativeRandomSubsystem::TryReadRange(const float Minimum, const float Maximum, float& OutValue)
{
    return IsAvailable() && Impl->Random.TryReadRange(Minimum, Maximum, OutValue);
}

bool URedFactionNativeRandomSubsystem::TryReadInclusiveInt32(const int32 Minimum, const int32 Maximum, int32& OutValue)
{
    return IsAvailable() && Impl->Random.TryReadInclusiveInt32(Minimum, Maximum, OutValue);
}

namespace RedFactionNativeRandomPrivate
{
URedFactionNativeRandomSubsystem* Resolve(UObject* Context)
{
    if (!IsInGameThread() || !IsValid(Context)) return nullptr;
    const TWeakObjectPtr<UObject> ContextOwner = Context;
    UWorld* World = Context->GetWorld();
    if (!ContextOwner.IsValid() || !IsValid(World) || World->bIsTearingDown) return nullptr;
    const TWeakObjectPtr<UWorld> WorldOwner = World;
    UGameInstance* Instance = World->GetGameInstance();
    if (!IsValid(Instance)) return nullptr;
    const TWeakObjectPtr<UGameInstance> InstanceOwner = Instance;
    URedFactionNativeRandomSubsystem* Subsystem = Instance->GetSubsystem<URedFactionNativeRandomSubsystem>();
    if (!IsValid(Subsystem)) return nullptr;
    const TWeakObjectPtr<URedFactionNativeRandomSubsystem> SubsystemOwner = Subsystem;

    // GetWorld is virtual. Complete that query before the final pure owner
    // checks: it can retire or replace any of the captured gameplay owners.
    // No stream value is consumed until this entire acquisition succeeds.
    UWorld* CurrentWorld = Context->GetWorld();
    return ContextOwner.IsValid() && WorldOwner.IsValid() && InstanceOwner.IsValid() &&
        SubsystemOwner.IsValid() && CurrentWorld == World && !World->bIsTearingDown &&
        World->GetGameInstance() == Instance && Subsystem->GetGameInstance() == Instance &&
        Instance->GetSubsystem<URedFactionNativeRandomSubsystem>() == Subsystem ? Subsystem : nullptr;
}
}

bool IsRedFactionNativeRandomAvailable(UObject* Context)
{
    const auto* Subsystem = RedFactionNativeRandomPrivate::Resolve(Context);
    return Subsystem && Subsystem->IsAvailable();
}

bool TryReadRedFactionNativeRandom15(UObject* Context, uint32& OutValue, FString& OutError)
{
    auto* Subsystem = RedFactionNativeRandomPrivate::Resolve(Context);
    if (!Subsystem || !Subsystem->TryRead15(OutValue))
    {
        OutError = TEXT("The native game-thread random owner is unavailable.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool TryReadRedFactionNativeRandomUnit(UObject* Context, float& OutValue, FString& OutError)
{
    auto* Subsystem = RedFactionNativeRandomPrivate::Resolve(Context);
    if (!Subsystem || !Subsystem->TryReadUnit(OutValue))
    {
        OutError = TEXT("The native game-thread random owner is unavailable.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool TryReadRedFactionNativeRandomRange(UObject* Context, const float Minimum, const float Maximum,
    float& OutValue, FString& OutError)
{
    auto* Subsystem = RedFactionNativeRandomPrivate::Resolve(Context);
    if (!Subsystem || !Subsystem->TryReadRange(Minimum, Maximum, OutValue))
    {
        OutError = TEXT("The native game-thread random owner is unavailable.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool TryReadRedFactionNativeRandomInclusiveInt32(UObject* Context, const int32 Minimum,
    const int32 Maximum, int32& OutValue, FString& OutError)
{
    auto* Subsystem = RedFactionNativeRandomPrivate::Resolve(Context);
    if (!Subsystem || !Subsystem->IsAvailable())
    {
        OutError = TEXT("The native game-thread random owner is unavailable.");
        return false;
    }
    if (!Subsystem->TryReadInclusiveInt32(Minimum, Maximum, OutValue))
    {
        OutError = TEXT("The native inclusive random interval has a zero wrapped divisor after its draw.");
        return false;
    }
    OutError.Reset();
    return true;
}
