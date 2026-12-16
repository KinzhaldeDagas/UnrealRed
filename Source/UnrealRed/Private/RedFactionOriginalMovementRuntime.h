#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"
#include "RedFactionVirtualFileSourceIdentity.h"

// Native4451D0's movemodes.tbl descriptor. An undefined slot's references
// are unavailable; their host zero initialization is not a decoded payload.
struct FRedFactionOriginalMovementMode
{
    bool bDefined = false;
    int32 NativeIndex = INDEX_NONE;
    int32 MoveReferences[3] = {0,0,0};
    int32 RotationReferences[3] = {0,0,0};
    bool operator==(const FRedFactionOriginalMovementMode& Other) const;
};

struct FRedFactionOriginalMovementModes
{
    static constexpr int32 Count = 16;
    FRedFactionOriginalMovementMode Entries[Count];

    static int32 FindCanonicalIndex(const FString& Name);
    // 445740: a missing/out-of-range requested slot resolves slot0 even when
    // slot0 itself is undefined. Callers must inspect its bDefined separately.
    int32 ResolveIndex(int32 RequestedIndex) const;
    // 445780: unknown name is INDEX_NONE, distinct from known-slot fallback0.
    int32 ResolveName(const FString& Name) const;
    bool operator==(const FRedFactionOriginalMovementModes& Other) const;
};

struct FRedFactionOriginalMovementModeSnapshot
{
    FRedFactionVirtualFileSourceIdentity SourceIdentity;
    FRedFactionOriginalMovementModes Modes;
};

struct FRedFactionOriginalMovementSpeedInputs
{
    float MaxVel = 0.0f;
    float SlowFactor = 1.0f;
    float FastFactor = 1.0f;
    float AccelerationRF = 0.0f;
    bool bFighter = false;
    int32 RequestedMode = 1;
    int64 CarriedHandle = -1;
    uint8 MultiplayerMode = 0;
    float Mass = 0.0f;
};

struct FRedFactionOriginalMovementSpeedOutputs
{
    int32 Mode = 1;
    float SpeedRF = 0.0f;
    bool bWritesPhysicsScalar = false;
    float PhysicsScalar = 0.0f;
};

class FRedFactionOriginalMovementRuntime
{
public:
    static bool ParseModes(const FRedFactionTableDocument& Document,
        FRedFactionOriginalMovementModes& OutModes, FString& OutError);
    // Pure4344D0 arithmetic, including native nonfinite/negative results.
    // A physical host adapter must establish its own supported-value boundary.
    static FRedFactionOriginalMovementSpeedOutputs ComputeSpeed(
        const FRedFactionOriginalMovementSpeedInputs& Inputs);
};
