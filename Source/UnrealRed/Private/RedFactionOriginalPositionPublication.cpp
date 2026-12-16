#include "RedFactionOriginalPositionPublication.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionOriginalFacingPhase.h"
#include "Engine/World.h"

namespace RedFactionOriginalFacing
{
FEffectResult PublishCommonPositionToHost(ARedFactionBrowserCharacter* Actor,
    const TSharedPtr<FState>& SourceCell, const FBodySnapshot& Body,
    TFunctionRef<bool()> IsFrameCurrent)
{
    const auto Failure = [](EStatus Status, const FString& Error, bool Completed = false)
    { FEffectResult R; R.Status = Status; R.Diagnostic = Error; R.bCompleted = Completed; return R; };
    const TWeakObjectPtr<ARedFactionBrowserCharacter> Receiver(Actor);
    const auto Cell = SourceCell;
    const uint64 Token = Cell ? Cell->BatchToken : 0;
    const auto Pure = [&]()
    {
        return Receiver.IsValid() && Receiver.Get() == Actor && Cell &&
            !Cell->bRetired && Cell->bConstructed && Cell->bBatchPending &&
            Cell->bPhysicalContinuityKnown && Token && Cell->BatchToken == Token &&
            Body.Identity == Cell->Identity && Body.Revision == Cell->Revision;
    };
    if (!Pure()) return Failure(EStatus::OwnerChanged,
        TEXT("The position publication has no matching pending native body revision."));
    const TWeakObjectPtr<UWorld> World = Actor->GetWorld();
    uint64 Attempt = 0;
    FString Error;
    const auto Check = [&]()
    {
        if (!Pure()) return EStatus::OwnerChanged;
        const auto Status = Actor->CheckDecodedOriginalAIFacingCell(*Cell, Error);
        if (!Pure() || !IsFrameCurrent() || !Pure()) return EStatus::OwnerChanged;
        const auto* ActorWorld = Actor->GetWorld();
        if (!Pure() || !World.IsValid() || ActorWorld != World.Get()) return EStatus::OwnerChanged;
        uint64 CurrentAttempt = 0; bool Active = false;
        const bool Known = GetNativeFacingPhysicalPhase(World.Get(), CurrentAttempt, Active);
        if (!Pure()) return EStatus::OwnerChanged;
        if (!Known || !Active || !CurrentAttempt)
        {
            Error = TEXT("Position publication requires the current active native physical phase.");
            return Attempt ? EStatus::OwnerChanged : EStatus::Unavailable;
        }
        if (Attempt && CurrentAttempt != Attempt)
        { Error = TEXT("The native position publication crossed its physical phase."); return EStatus::OwnerChanged; }
        Attempt = CurrentAttempt;
        return Status;
    };
    auto Status = Check();
    if (Status != EStatus::Ready) return Failure(Status, Error);
    if (!Cell->Values.Physics.bKnown ||
        !(Cell->Values.CommonFlags124KnownMask & 0x04000000u) ||
        !(Cell->Values.CommonFlags124 & 0x04000000u))
        return Failure(EStatus::Unsupported,
            TEXT("The host position suffix has no completed native position/bounds prefix."));
    const FVector3f Position = Cell->Values.CommonPosition3C;
    if (Position.ContainsNaN()) return Failure(EStatus::Unsupported,
        TEXT("The native position cannot be represented by the finite host scene adapter."));
    // Native 4BC330 writes only position/bounds/dirty state. It does not change
    // room membership or orientation; those remain their separate owners.
    bool Attempted = false;
    const bool Applied = Actor->ApplyDecodedNativeCommonPositionToHost(Position, Error, &Attempted);
    const FString ApplyError = Error;
    Status = Check();
    if (Applied && !Attempted) return Failure(EStatus::Unsupported,
        TEXT("The host position adapter returned success without a mutation receipt."));
    if (!Applied)
    {
        // A preflight outage has no host mutation and can retain this same-frame
        // request. Once teleport was attempted, partial host movement cannot be
        // proven absent; retire rather than replay against a changed scene.
        if (Status != EStatus::Ready)
            return Failure(Attempted && Status == EStatus::Unavailable ? EStatus::Unsupported : Status,
                Error.IsEmpty() ? ApplyError : Error);
        return Failure(Attempted ? EStatus::Unsupported : EStatus::Unavailable, ApplyError);
    }
    // A completed teleport is retained even if a later provider becomes
    // unavailable. FBatch consumes the completed leaf once; no prefix replay.
    return Failure(Status, Error, true);
}
}
