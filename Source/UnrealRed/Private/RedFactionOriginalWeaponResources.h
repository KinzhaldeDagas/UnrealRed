#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"
#include "RedFactionVirtualFileSourceIdentity.h"
#include "RedFactionOriginalItemResources.h"

struct FRedFactionSelectedWeaponDropResourceSnapshot
{
    FRedFactionVirtualFileSourceIdentity SourceIdentity;
    uint64 PublicationToken = 0;
    int32 NativeWeaponIndex = INDEX_NONE;
    TSharedPtr<const FRedFactionMeshAsset, ESPMode::ThreadSafe> WorldWeaponMesh;
    // Native item-registry order, including nonweapon records. Tokens are
    // source-order index+1; a missing later remap remains zero.
    TArray<FRedFactionItemClassDefinition> NativeItemDefinitions;
    bool bNativeItemsTableValid = false;
    FRedFactionOriginalItemSnapshot NativeItems;
};

// Native weapon-table order, with no player/item/family aliases.
struct FRedFactionOriginalWeaponResourceDefinition
{
    FString WeaponName;
    FString ThirdPersonMeshFileName;
    bool operator==(const FRedFactionOriginalWeaponResourceDefinition& Other) const
    {
        return WeaponName == Other.WeaponName && ThirdPersonMeshFileName == Other.ThirdPersonMeshFileName;
    }
};

class IRedFactionOriginalWeaponResourceBackend
{
public:
    virtual ~IRedFactionOriginalWeaponResourceBackend() = default;
    virtual bool CaptureSource(FRedFactionVirtualFileSourceIdentity& OutSource,
        TArray<FRedFactionOriginalWeaponResourceDefinition>& OutDefinitions, FString& OutError) = 0;
    virtual bool LoadStaticWorldMesh(const FString& FileName,
        FRedFactionMeshAsset& OutAsset, FString& OutError) = 0;
};

// Headless owner for the registry-lifetime world models loaded by RF449620.
// Capture never invokes the backend or loads a resource.
class FRedFactionOriginalWeaponResourceCache
{
public:
    using FAsset = TSharedPtr<const FRedFactionMeshAsset, ESPMode::ThreadSafe>;
    bool Prepare(IRedFactionOriginalWeaponResourceBackend& Backend, FString& OutError);
    bool CapturePrepared(const FRedFactionVirtualFileSourceIdentity& CurrentSource,
        const TArray<FRedFactionOriginalWeaponResourceDefinition>& CurrentDefinitions,
        int32 NativeWeaponIndex, FAsset& OutAsset, uint64& OutPublicationToken,
        FString& OutError) const;
    bool ValidatePreparedPublication(const FRedFactionVirtualFileSourceIdentity& CurrentSource,
        int32 NativeWeaponIndex, const FAsset& Asset, uint64 Token) const;
    void Reset();

private:
    bool DefinitionsMatch(const TArray<FRedFactionOriginalWeaponResourceDefinition>& Other) const;
    FRedFactionVirtualFileSourceIdentity Source;
    TArray<FRedFactionOriginalWeaponResourceDefinition> Definitions;
    TArray<FAsset> Assets;
    uint64 MutationEpoch = 0;
    uint64 PublicationToken = 0;
    bool bReady = false;
};
