#pragma once

#include "CoreMinimal.h"

// Raw RF coordinates and three row-major orientation vectors. The backend
// supplies the decoded 420020 frame and owns all engine/resource handles.
struct FRedFactionSelectedWeaponDropFrame
{
    FVector3f Position = FVector3f::ZeroVector;
    FVector3f Rows[3] = {FVector3f(1,0,0), FVector3f(0,1,0), FVector3f(0,0,1)};
};

struct FRedFactionSelectedWeaponDropSelection
{
    uint64 OwnerToken = 0;
    int32 HostInventoryIndex = INDEX_NONE;
    // Explicit host lease metadata, not fields from the RF entity structure.
    uint64 HostSelectedWeaponLifeSerial = 0;
    uint64 HostSelectedWeaponMutationSerial = 0;
    uint64 HostInventoryCounterRevision = 0;
    FString WeaponName;
    int32 NativeWeaponIndex = INDEX_NONE;
    int32 LoadedAmmo = 0;
    int32 ReserveAmmo = 0;
    int32 ActiveClipSize = 0;
    uint8 NativeMultiplayerMode = 0;
    bool bGrenade = false;
    bool bNoDrop = false;
    FVector3f BodyPosition = FVector3f::ZeroVector;
    float AIHeight = 0.0f;
};

struct FRedFactionSelectedWeaponDropResources
{
    uint64 ResourceToken = 0;
    // Zero is native missing initial item mapping. A later Remote Charges
    // remap may also yield zero, but that happens after the random count draw.
    uint64 ItemDefinitionToken = 0;
    bool bRemoteCharges = false;
    FRedFactionSelectedWeaponDropFrame InitialFrame;
};

struct FRedFactionSelectedWeaponDropContact
{
    FVector3f Position = FVector3f::ZeroVector;
    FVector3f Normal = FVector3f::ZeroVector;
    float Fraction = 1.0f;
    int32 HitCount = 0;
};

struct FRedFactionSelectedWeaponDropSpawnRequest
{
    uint64 OwnerToken = 0;
    uint64 ResourceToken = 0;
    uint64 ItemDefinitionToken = 0;
    int32 Count = 0;
    FRedFactionSelectedWeaponDropFrame Frame;
};

struct FRedFactionSelectedWeaponDropSpawned
{
    uint64 Token = 0;
    // Actual item position after creation, not the requested descriptor pose.
    FVector3f ActualPosition = FVector3f::ZeroVector;
};

enum class ERedFactionSelectedWeaponDropAccess : uint8
{
    Ready,
    NativeRejected,
    Unavailable
};

enum class ERedFactionSelectedWeaponDropOutcome : uint8
{
    NativeRejected,
    Unavailable,
    OwnerChanged,
    RemovedNoGround,
    SpawnFailed,
    Spawned
};

struct FRedFactionSelectedWeaponDropResult
{
    ERedFactionSelectedWeaponDropOutcome Outcome = ERedFactionSelectedWeaponDropOutcome::Unavailable;
    bool bSelectionRemoved = false;
    bool bSpawned = false;
    uint64 SpawnedToken = 0;
    int32 Count = 0;
};

class IRedFactionSelectedWeaponDropBackend
{
public:
    virtual ~IRedFactionSelectedWeaponDropBackend() = default;
    virtual ERedFactionSelectedWeaponDropAccess ReadSelection(FRedFactionSelectedWeaponDropSelection&) = 0;
    // This is body/source/directive lifetime admission. Expected ownership
    // removal does not invalidate it. Reads and guards must not mutate state.
    virtual bool IsCurrent(const FRedFactionSelectedWeaponDropSelection&) const = 0;
    // Resolve the 420020 frame before the initial selected-item mapping.
    virtual ERedFactionSelectedWeaponDropAccess ResolveResources(
        const FRedFactionSelectedWeaponDropSelection&, FRedFactionSelectedWeaponDropResources&) = 0;
    virtual float RandomRange(float Minimum, float Maximum) = 0;
    // A completed singular-name lookup can return zero. Preserve that result
    // through removal and ground query into a real failed spawn attempt.
    virtual bool ResolveRemoteChargeItem(const FRedFactionSelectedWeaponDropSelection&,
        uint64 InitialItemToken, uint64& OutItemToken) = 0;
    // False means the captured record/index/name is no longer the selection.
    // True must perform the real selected-only ownership/index mutation.
    virtual bool RemoveSelected(const FRedFactionSelectedWeaponDropSelection&) = 0;
    virtual bool QueryGround(const FRedFactionSelectedWeaponDropSelection&,
        const FVector3f& Start, const FVector3f& End, float Radius, uint32 Flags,
        FRedFactionSelectedWeaponDropContact&) = 0;
    // True means a completed spawn service call; Token==0 is native failure.
    virtual bool Spawn(const FRedFactionSelectedWeaponDropSelection&,
        const FRedFactionSelectedWeaponDropSpawnRequest&, FRedFactionSelectedWeaponDropSpawned&) = 0;
    virtual bool IsSpawnCurrent(const FRedFactionSelectedWeaponDropSelection&,
        const FRedFactionSelectedWeaponDropSpawned&) const = 0;
    virtual bool MarkDroppedFlag8(const FRedFactionSelectedWeaponDropSelection&,
        const FRedFactionSelectedWeaponDropSpawned&) = 0;
    // Refresh ActualPosition from the actual spawned object while reading its
    // own model bound. This may differ from the requested spawn position.
    virtual bool GetSpawnedModelMaxX(const FRedFactionSelectedWeaponDropSelection&,
        FRedFactionSelectedWeaponDropSpawned& InOutItem, float& OutMaxX) = 0;
    virtual bool SetFinalPosition(const FRedFactionSelectedWeaponDropSelection&,
        const FRedFactionSelectedWeaponDropSpawned&, const FVector3f&) = 0;
};

// 439220's a2==0 selected-weapon branch used by panic. This synchronous value
// owner preserves committed phases across callbacks; it never rolls ownership
// back after removal. It does not implement the separate a2==1 caller branch.
class UNREALRED_API FRedFactionSelectedWeaponDropRuntime
{
public:
    static FRedFactionSelectedWeaponDropResult Execute(IRedFactionSelectedWeaponDropBackend&);
};
