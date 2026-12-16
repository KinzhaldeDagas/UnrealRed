#pragma once
#include "CoreMinimal.h"
#include "RedFactionVirtualFileSourceIdentity.h"

class UGameInstance;
class UWorld;

// Historical6FC428 sample taken before47C6C0's normal-load reset. An
// unobserved first-load value is unavailable, even though the PE storage is0.
struct FRedFactionNativeAIConstructorClockSnapshot
{
    float Seconds = 0.0f;
    bool bKnown = false;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<UGameInstance> Instance;
    uint64 ClockRevision = 0;
};

// Source capture precedes the actual RFL IO. Publishing a lease never stamps
// a new install identity onto old imported content.
struct FRedFactionNativeMissionImportLease
{
    FRedFactionVirtualFileSourceIdentity SourceIdentity;
    uint64 Serial = 0;
    uint64 PublicationEpoch = 0;
    TSharedPtr<const FRedFactionNativeAIConstructorClockSnapshot> ConstructorClock;
};

