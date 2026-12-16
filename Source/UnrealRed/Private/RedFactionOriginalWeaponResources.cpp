#include "RedFactionOriginalWeaponResources.h"

bool FRedFactionOriginalWeaponResourceCache::DefinitionsMatch(
    const TArray<FRedFactionOriginalWeaponResourceDefinition>& Other) const
{
    return Definitions == Other;
}

void FRedFactionOriginalWeaponResourceCache::Reset()
{
    ++MutationEpoch;
    Source = FRedFactionVirtualFileSourceIdentity();
    Definitions.Reset();
    Assets.Reset();
    bReady = false;
}

bool FRedFactionOriginalWeaponResourceCache::Prepare(
    IRedFactionOriginalWeaponResourceBackend& Backend, FString& OutError)
{
    const uint64 Request = ++MutationEpoch;
    FRedFactionVirtualFileSourceIdentity RequestedSource;
    TArray<FRedFactionOriginalWeaponResourceDefinition> RequestedDefinitions;
    if (!Backend.CaptureSource(RequestedSource, RequestedDefinitions, OutError))
    {
        if (MutationEpoch == Request) Reset();
        return false;
    }
    if (MutationEpoch != Request)
    {
        OutError = TEXT("Original world-weapon preparation was superseded during source capture.");
        return false;
    }
    if (!RequestedSource.IsValid() || RequestedDefinitions.Num() > 64)
    {
        Reset();
        OutError = TEXT("Original world-weapon preparation requires a valid source and at most 64 native definitions.");
        return false;
    }
    if (bReady && Source.Matches(RequestedSource) && DefinitionsMatch(RequestedDefinitions))
    {
        OutError.Reset();
        return true;
    }

    // Invalidate the former payload before any asset read or external callback.
    bReady = false;
    Source = RequestedSource;
    Definitions = RequestedDefinitions;
    Assets.Reset();
    TArray<FAsset> CandidateAssets;
    CandidateAssets.SetNum(RequestedDefinitions.Num());
    const auto Fail = [&](const FString& Reason)
    {
        OutError = Reason;
        return false;
    };
    const auto CheckCurrent = [&]()
    {
        if (MutationEpoch != Request)
            return Fail(TEXT("Original world-weapon preparation was superseded by another request."));
        FRedFactionVirtualFileSourceIdentity CurrentSource;
        TArray<FRedFactionOriginalWeaponResourceDefinition> CurrentDefinitions;
        FString Error;
        if (!Backend.CaptureSource(CurrentSource, CurrentDefinitions, Error))
            return Fail(Error.IsEmpty() ? TEXT("Original world-weapon source became unavailable.") : Error);
        if (MutationEpoch != Request)
            return Fail(TEXT("Original world-weapon preparation was superseded during source validation."));
        if (!RequestedSource.Matches(CurrentSource) || CurrentDefinitions != RequestedDefinitions)
            return Fail(TEXT("Original world-weapon source or definitions changed during preparation."));
        return true;
    };
    for (int32 Index = 0; Index < RequestedDefinitions.Num(); ++Index)
    {
        const auto& Definition = RequestedDefinitions[Index];
        // An empty name represents native50FFA0's no-world-model admission.
        if (Definition.ThirdPersonMeshFileName.IsEmpty()) continue;
        FRedFactionMeshAsset Asset;
        FString Error;
        if (!Backend.LoadStaticWorldMesh(Definition.ThirdPersonMeshFileName, Asset, Error))
            return Fail(Error.IsEmpty() ? TEXT("An Original world-weapon mesh could not be loaded.") : Error);
        if (MutationEpoch != Request)
            return Fail(TEXT("Original world-weapon preparation was superseded during an asset read."));
        // RF449620 uses the V3M factory, independently of fpgun/render state.
        if (Asset.bAnimatedSource || static_cast<uint32>(Asset.ContainerSignature) != 0x52463344u)
            return Fail(TEXT("An Original world-weapon resource is not a decoded static V3M model."));
        if (!CheckCurrent()) return false;
        CandidateAssets[Index] = MakeShared<FRedFactionMeshAsset, ESPMode::ThreadSafe>(MoveTemp(Asset));
    }
    if (!CheckCurrent()) return false;
    Assets = MoveTemp(CandidateAssets);
    bReady = true;
    if (++PublicationToken == 0) ++PublicationToken;
    OutError.Reset();
    return true;
}

bool FRedFactionOriginalWeaponResourceCache::CapturePrepared(
    const FRedFactionVirtualFileSourceIdentity& CurrentSource,
    const TArray<FRedFactionOriginalWeaponResourceDefinition>& CurrentDefinitions,
    const int32 NativeWeaponIndex, FAsset& OutAsset, uint64& OutPublicationToken,
    FString& OutError) const
{
    OutAsset.Reset();
    OutPublicationToken = 0;
    if (!bReady || !Source.Matches(CurrentSource) || !DefinitionsMatch(CurrentDefinitions) ||
        !Assets.IsValidIndex(NativeWeaponIndex))
    {
        OutError = TEXT("Original world-weapon resources are not prepared for the current source and definition set.");
        return false;
    }
    if (!Definitions[NativeWeaponIndex].ThirdPersonMeshFileName.IsEmpty() && !Assets[NativeWeaponIndex])
    {
        OutError = TEXT("The prepared Original world-weapon payload is incomplete.");
        return false;
    }
    OutAsset = Assets[NativeWeaponIndex];
    OutPublicationToken = PublicationToken;
    OutError.Reset();
    return true;
}

// Retained snapshots use the cache publication lease, independently of an
// unrelated eviction of global table definitions or the item provider.
bool FRedFactionOriginalWeaponResourceCache::ValidatePreparedPublication(
    const FRedFactionVirtualFileSourceIdentity& CurrentSource, const int32 NativeWeaponIndex,
    const FAsset& Asset, const uint64 Token) const
{
    return bReady && Token != 0 && Token == PublicationToken && Source.Matches(CurrentSource) &&
        Assets.IsValidIndex(NativeWeaponIndex) && Assets[NativeWeaponIndex].Get() == Asset.Get();
}
