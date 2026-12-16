#pragma once

#include "CoreMinimal.h"
#include "RedFactionNativeItemTable.h"
#include "RedFactionVirtualFileSourceIdentity.h"

class UObject;

struct FRedFactionOriginalItemWeaponBinding
{
    FRedFactionVirtualFileSourceIdentity SourceIdentity;
    FString RegistryFingerprint;
    // Original std::string bytes retained from native weapons parsing.
    std::vector<std::string> WeaponNames;
};

struct FRedFactionOriginalItemResourceSnapshot
{
    FRedFactionOriginalItemWeaponBinding Binding;
    std::vector<uint8_t> RawItemsBytes;
    FString ItemsDigest;
    std::vector<RedFactionNativeItems::FRow> Rows;
    uint64 ProviderIdentity = 0;
    uint64 PublicationToken = 0;
};

using FRedFactionOriginalItemSnapshot =
    TSharedPtr<const FRedFactionOriginalItemResourceSnapshot, ESPMode::ThreadSafe>;

// Character's admitted registry owner implements this shared entry point.
// It copies original raw names and their source/fingerprint in one lease;
// never convert typed FString names or attach a new identity to old data.
bool CaptureRedFactionOriginalItemWeaponBinding(UObject* WorldContextObject,
    FRedFactionOriginalItemWeaponBinding& OutBinding, FString& OutError);

class IRedFactionOriginalItemResourceBackend
{
public:
    virtual ~IRedFactionOriginalItemResourceBackend() = default;
    virtual bool IsSourceCurrent(const FRedFactionOriginalItemWeaponBinding& Binding) = 0;
    virtual bool ReadItemsBytes(const FRedFactionOriginalItemWeaponBinding& Binding,
        std::vector<uint8_t>& OutBytes, FString& OutError) = 0;
};

class FRedFactionOriginalItemResourceCache
{
public:
    // Prepare/Reset run on the engine game thread. Published payloads are
    // immutable; consumers may retain them across unrelated cache eviction.
    FRedFactionOriginalItemResourceCache();
    FRedFactionOriginalItemResourceCache(const FRedFactionOriginalItemResourceCache&) = delete;
    FRedFactionOriginalItemResourceCache& operator=(const FRedFactionOriginalItemResourceCache&) = delete;
    bool Prepare(const FRedFactionOriginalItemWeaponBinding& Binding,
        IRedFactionOriginalItemResourceBackend& Backend,
        FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError);
    bool CapturePrepared(const FRedFactionOriginalItemWeaponBinding& Binding,
        FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError) const;
    void Reset();

private:
    uint64 ProviderIdentity = 0;
    uint64 MutationEpoch = 0;
    uint64 PublicationSerial = 0;
    FRedFactionOriginalItemSnapshot Published;
};

bool DoesRedFactionOriginalItemSnapshotMatchBinding(
    const FRedFactionOriginalItemSnapshot& Snapshot,
    const FRedFactionOriginalItemWeaponBinding& Binding);
bool IsRedFactionOriginalItemSnapshotCurrent(UObject* WorldContextObject,
    const FRedFactionOriginalItemSnapshot& Snapshot);

// The explicit-binding overload is safe inside a native weapon-cache
// transaction; it does not recursively acquire that cache.
bool CaptureRedFactionOriginalItemResources(UObject* WorldContextObject,
    const FRedFactionOriginalItemWeaponBinding& Binding,
    FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError);
bool CaptureRedFactionOriginalItemResources(UObject* WorldContextObject,
    FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError);

FString RedFactionNativeItemBytesToString(const std::string& Bytes);
bool RedFactionNativeItemStringToBytes(const FString& Text, std::string& OutBytes);

struct FRedFactionEntitySpeechResourceSnapshot;
//Select registered custom sound, or exact native global0/12 fallback after
//known registration-1. PCM decoding is a later phase and never selects fallback.
bool CaptureRedFactionNativeItemPickupSound(UObject* WorldContextObject,
    const FRedFactionOriginalItemSnapshot& ItemResources, int32 DefinitionIndex,
    FRedFactionEntitySpeechResourceSnapshot& OutSnapshot, int32& OutLogicalEvent,
    int32& OutNativeFallbackGlobalIndex, FString& OutError);
