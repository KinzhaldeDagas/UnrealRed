#include "RedFactionOriginalFacing.h"
#include <atomic>
#include <cmath>

namespace RedFactionOriginalFacing
{
namespace BatchPrivate
{
    uint64 NextToken()
    {
        static std::atomic<uint64> Counter{0};
        uint64 Prior = Counter.load(std::memory_order_relaxed);
        while (Prior != MAX_uint64)
            if (Counter.compare_exchange_weak(Prior, Prior + 1, std::memory_order_relaxed)) return Prior + 1;
        return 0;
    }
    float F32(double Value) { return static_cast<float>(Value); }
    FResult Result(EStatus Status, const FString& Error, bool Completed = false)
    { FResult R; R.Status = Status; R.Diagnostic = Error; R.bCompleted = Completed; return R; }
    float Length(const FVector3f& V)
    { return F32(std::sqrt(double(F32(double(V.X)*V.X + double(V.Y)*V.Y + double(V.Z)*V.Z)))); }
    bool Touch(FState& Cell)
    {
        if (Cell.bRetired) return false;
        if (Cell.Revision == MAX_uint64) { Cell.bRetired = true; return false; }
        ++Cell.Revision;
        return true;
    }
}

struct FBatchFrame
{
    enum class EStep : uint8 { Inputs, Reset, Spring, Predict, Damage, Pairs, Sweep, Commit, RetireBody, Publish, Clear, Complete };
    struct FEntry
    {
        TSharedPtr<FState> Cell;
        uint64 Identity = 0, Revision = 0, InitialRevision = 0;
        FFrameInputs Inputs;
        TSharedPtr<FCommitRequest> Commit;
        bool bPublishPrefix = false;
    };
    TArray<FEntry> Entries;
    TArray<int32> Active;
    uint64 Token = 0;
    int32 Index = 0, Pass = 0;
    EStep Step = EStep::Inputs;
    bool bDriving = false, bRetired = false, bComplete = false;

    bool Pure() const
    {
        if (bRetired || !Token) return false;
        for (const auto& Entry : Entries)
            if (!Entry.Cell || Entry.Cell->bRetired || !Entry.Cell->bConstructed ||
                Entry.Cell->Identity != Entry.Identity || Entry.Cell->Revision != Entry.Revision ||
                Entry.Cell->BatchToken != Token || !Entry.Cell->bBatchPending) return false;
        return true;
    }
    FBodySnapshot Snapshot(const FEntry& Entry) const
    { FBodySnapshot S; S.Identity = Entry.Identity; S.Revision = Entry.Revision; S.Values = Entry.Cell->Values; return S; }
    void Invalidate()
    {
        if (bRetired || bComplete) return;
        bRetired = true;
        for (auto& Entry : Entries)
            if (Entry.Cell && Entry.Cell->BatchToken == Token)
            {
                Entry.Cell->bBatchPending = false;
                Entry.Cell->BatchToken = 0;
                Entry.Cell->bPhysicalContinuityKnown = false;
                Entry.Cell->Values.bViewKnown = false;
                BatchPrivate::Touch(*Entry.Cell);
            }
    }
};

// These cells are an explicitly admitted type0 physical work cohort, before
// 4B8FB0's reset/spring prefix. They are not an entity-ring-to-worklist guess,
// nor the already-reset native a1 array passed directly to4B8C20. Broader
// physical objects/association remain the backend's required admission domain.
FResult FBatch::Begin(TConstArrayView<TSharedPtr<FState>> States, IBackend& Backend)
{
    if (Pending && !Pending->bRetired && !Pending->bComplete)
    {
        auto R = BatchPrivate::Result(EStatus::Unavailable, TEXT("The same native physical batch is still pending."));
        R.bRequestRetained = true;
        return R;
    }
    auto Frame = MakeShared<FBatchFrame>();
    Frame->Token = BatchPrivate::NextToken();
    if (!Frame->Token) return BatchPrivate::Result(EStatus::Unsupported, TEXT("The physical batch token domain is exhausted."));
    TSet<uint64> Identities;
    for (const auto& Cell : States)
    {
        if (!Cell || Cell->bRetired || !Cell->bConstructed || !Cell->Identity ||
            !Cell->bPhysicalContinuityKnown || Cell->bBatchPending || Identities.Contains(Cell->Identity))
            return BatchPrivate::Result(EStatus::Unsupported, TEXT("The physical cohort is duplicate, retired, already pending, or has lost trajectory continuity."));
        Identities.Add(Cell->Identity);
        FBatchFrame::FEntry Entry; Entry.Cell = Cell; Entry.Identity = Cell->Identity; Entry.Revision = Entry.InitialRevision = Cell->Revision;
        Frame->Active.Add(Frame->Entries.Add(MoveTemp(Entry)));
    }
    Pending = Frame;
    for (auto& Entry : Frame->Entries)
    { Entry.Cell->BatchToken = Frame->Token; Entry.Cell->bBatchPending = true; }
    return Continue(Backend);
}

FBatch::~FBatch() { Retire(); }

bool FBatch::HasPending() const
{ return Pending && !Pending->bRetired && !Pending->bComplete; }

void FBatch::Retire()
{
    const auto Frame = Pending;
    Pending.Reset();
    if (Frame) Frame->Invalidate();
}

FResult FBatch::Continue(IBackend& Backend)
{
    using EStep = FBatchFrame::EStep;
    const auto Frame = Pending;
    if (!Frame || Frame->bRetired)
        return BatchPrivate::Result(EStatus::OwnerChanged, TEXT("The physical batch was retired."));
    if (Frame->bComplete) return BatchPrivate::Result(EStatus::Ready, TEXT(""), true);
    if (Frame->bDriving)
    { auto R = BatchPrivate::Result(EStatus::Unavailable, TEXT("The physical batch is already driving a native leaf.")); R.bRequestRetained = true; return R; }
    TGuardValue<bool> Driving(Frame->bDriving, true);
    const auto Current = [&]() { return Pending.Get() == Frame.Get() && Frame->Pure(); };
    const auto ResultForFrame = [&](EStatus Status, const FString& Error, bool Completed)
    {
        auto R = BatchPrivate::Result(Status, Error, Completed);
        for (const auto& Observed : Frame->Entries)
            R.bChanged |= Observed.Revision != Observed.InitialRevision;
        return R;
    };
    const auto Fail = [&](EStatus Status, const FString& Error)
    {
        auto R = ResultForFrame(Status, Error, false);
        if (Status == EStatus::Unavailable && Current()) R.bRequestRetained = true;
        else Frame->Invalidate();
        return R;
    };
    const auto Validate = [&](FString& Error)
    {
        if (!Current()) { Error = TEXT("The physical cohort allocation/revision changed."); return EStatus::OwnerChanged; }
        for (const auto& Entry : Frame->Entries)
        {
            const auto Status = Backend.CheckBody(*Entry.Cell, Error);
            if (!Current()) { Error = TEXT("A physical owner changed during validation."); return EStatus::OwnerChanged; }
            if (Status != EStatus::Ready) return Status;
        }
        return EStatus::Ready;
    };
    const auto Apply = [&](FBatchFrame::FEntry& Entry, const FMutation& Mutation)
    {
        if (!Mutation.bWritten) return true;
        if (Mutation.Identity != Entry.Identity || Mutation.ExpectedRevision != Entry.Revision || !Current()) return false;
        if (!BatchPrivate::Touch(*Entry.Cell)) return false;
        Entry.Cell->Values = Mutation.Values; Entry.Revision = Entry.Cell->Revision;
        return true;
    };
    const auto CompletedEffect = [&](const FEffectResult& Effect)
    { return Effect.bCompleted; };
    while (true)
    {
        FString Error;
        const auto Valid = Validate(Error);
        if (Valid != EStatus::Ready) return Fail(Valid, Error);
        if (Frame->Active.Num() == 0)
        {
            Frame->bComplete = true;
            for (auto& Entry : Frame->Entries)
                if (Entry.Cell->BatchToken == Frame->Token)
                { Entry.Cell->bBatchPending = false; Entry.Cell->BatchToken = 0; }
            return ResultForFrame(EStatus::Ready, TEXT(""), true);
        }
        auto& Entry = Frame->Entries[Frame->Active[Frame->Index]];
        auto& Cell = *Entry.Cell;
        const auto NextEntry = [&](EStep Next)
        {
            if (++Frame->Index == Frame->Active.Num()) { Frame->Index = 0; Frame->Step = Next; }
        };
        const auto FinishPublication = [&]()
        {
            Cell.Values.Physics.Flags424 &= ~0x40000000u;
            Cell.Values.Physics.FlagsKnownMask |= 0x40000000u;
            if (!BatchPrivate::Touch(Cell)) return false;
            Entry.Revision = Cell.Revision;
            Frame->Active.RemoveAt(Frame->Index);
            if (Frame->Active.Num() && Frame->Index == Frame->Active.Num())
            { Frame->Index = 0; ++Frame->Pass; Frame->Step = EStep::Predict; }
            else Frame->Step = EStep::Commit;
            return true;
        };
        const auto PauseAfterCompleted = [&](const FEffectResult& Effect)
        {
            if (Frame->Active.Num() == 0)
            {
                Frame->bComplete = true;
                for (auto& Finished : Frame->Entries)
                    if (Finished.Cell->BatchToken == Frame->Token)
                    { Finished.Cell->bBatchPending = false; Finished.Cell->BatchToken = 0; }
                return ResultForFrame(Effect.Status, Effect.Diagnostic, true);
            }
            return Fail(Effect.Status, Effect.Diagnostic);
        };
        if (Frame->Step == EStep::Inputs)
        {
            FFrameInputs Inputs;
            const auto Status = Backend.CaptureFrameInputs(Cell, Inputs, Error);
            if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("Frame-input capture changed the physical cohort."));
            if (Status != EStatus::Ready) return Fail(Status, Error);
            Entry.Inputs = Inputs; Frame->Step = EStep::Reset;
        }
        else if (Frame->Step == EStep::Reset)
        {
            if (!Entry.Inputs.GlobalFrameDelta.bKnown)
                return Fail(EStatus::Unavailable, TEXT("The native physical frame delta is unavailable."));
            const auto R = FrameReset(Cell, Entry.Inputs.GlobalFrameDelta.Value);
            Entry.Revision = Cell.Revision;
            if (!R.bCompleted) return Fail(R.Status, R.Diagnostic);
            Frame->Step = EStep::Spring;
        }
        else if (Frame->Step == EStep::Spring)
        {
            FEffectResult Completed; Completed.Status = EStatus::Ready; Completed.bCompleted = true;
            if ((Cell.Values.Physics.FlagsKnownMask & 0x2000u) == 0)
                return Fail(EStatus::Unavailable, TEXT("The native active-spring flag is unavailable."));
            if (Cell.Values.Physics.Flags424 & 0x2000u)
            {
                FMutation Mutation;
                const auto Effect = Backend.PrepareSpringForces(Frame->Snapshot(Entry), Mutation);
                if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("Spring preparation changed the physical cohort."));
                if (Effect.Status == EStatus::OwnerChanged) return Fail(Effect.Status, Effect.Diagnostic);
                if (!Apply(Entry, Mutation)) return Fail(EStatus::OwnerChanged, TEXT("The spring-force mutation does not own this body revision."));
                if (!CompletedEffect(Effect)) return Fail(Mutation.bWritten && Effect.Status == EStatus::Unavailable ? EStatus::Unsupported :
                    (Effect.Status == EStatus::Ready ? EStatus::Unavailable : Effect.Status), Effect.Diagnostic);
                Completed = Effect;
            }
            Cell.Values.Physics.Flags424 |= 0x40000000u;
            Cell.Values.Physics.FlagsKnownMask |= 0x40000000u;
            if (!BatchPrivate::Touch(Cell)) return Fail(EStatus::OwnerChanged, TEXT("The native body revision domain is exhausted."));
            Entry.Revision = Cell.Revision;
            if (++Frame->Index == Frame->Active.Num()) { Frame->Index = 0; Frame->Step = EStep::Predict; }
            else Frame->Step = EStep::Inputs;
            if (Completed.Status != EStatus::Ready) return PauseAfterCompleted(Completed);
        }
        else if (Frame->Step == EStep::Predict)
        {
            const auto R = Predict(Cell, Entry.Inputs); Entry.Revision = Cell.Revision;
            if (!R.bCompleted) return Fail(R.Status, R.Diagnostic);
            Frame->Step = EStep::Damage;
        }
        else if (Frame->Step == EStep::Damage)
        {
            FEffectResult Completed; Completed.Status = EStatus::Ready; Completed.bCompleted = true;
            if (BatchPrivate::Length(Cell.Values.Linear324) > 100.0)
            {
                const auto Effect = Backend.ApplyCatastrophicSpeedDamage(Frame->Snapshot(Entry));
                if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("Catastrophic-speed damage replaced the physical cohort."));
                if (!CompletedEffect(Effect)) return Fail(Effect.Status == EStatus::Ready ? EStatus::Unavailable : Effect.Status, Effect.Diagnostic);
                Completed = Effect;
            }
            NextEntry(EStep::Pairs);
            if (Frame->Step != EStep::Pairs) Frame->Step = EStep::Predict;
            if (Completed.Status != EStatus::Ready) return PauseAfterCompleted(Completed);
        }
        else if (Frame->Step == EStep::Pairs)
        {
            TArray<FBodySnapshot> Snapshots;
            for (const int32 ActiveIndex : Frame->Active) Snapshots.Add(Frame->Snapshot(Frame->Entries[ActiveIndex]));
            TArray<FMutation> Mutations;
            const auto Effect = Backend.SolvePairs(Snapshots, Mutations);
            if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("Pair solving changed the physical cohort."));
            if (!CompletedEffect(Effect)) return Fail(Effect.Status == EStatus::Ready ? EStatus::Unavailable : Effect.Status, Effect.Diagnostic);
            TSet<uint64> Written;
            for (const auto& Mutation : Mutations)
            {
                if (!Mutation.bWritten) continue;
                const auto* Found = Frame->Entries.FindByPredicate([&](const auto& E) { return E.Identity == Mutation.Identity; });
                if (!Found || Written.Contains(Mutation.Identity) || Mutation.ExpectedRevision != Found->Revision ||
                    Found->Revision == MAX_uint64)
                    return Fail(EStatus::OwnerChanged, TEXT("Pair solving returned a duplicate, foreign, or stale body mutation."));
                Written.Add(Mutation.Identity);
            }
            //Validate the whole returned mutation set before committing any row.
            for (const auto& Mutation : Mutations)
                if (Mutation.bWritten)
                {
                    auto* Found = Frame->Entries.FindByPredicate([&](const auto& E) { return E.Identity == Mutation.Identity; });
                    if (!Apply(*Found, Mutation)) return Fail(EStatus::OwnerChanged, TEXT("Pair solving lost its body mutation receipt."));
                }
            Frame->Index = 0; Frame->Step = EStep::Sweep;
            if (Effect.Status != EStatus::Ready) return PauseAfterCompleted(Effect);
        }
        else if (Frame->Step == EStep::Sweep)
        {
            if ((Cell.Values.Physics.FlagsKnownMask & 0x10u) == 0)
                return Fail(EStatus::Unavailable, TEXT("The native world-sweep admission flag is unavailable."));
            bool Sweep = (Cell.Values.Physics.Flags424 & 0x10u) != 0;
            if (Sweep)
            {
                if (!Entry.Inputs.MultiplayerMode.bKnown)
                    return Fail(EStatus::Unavailable, TEXT("Native world-sweep multiplayer admission is unavailable."));
                if (Entry.Inputs.MultiplayerMode.Value == 1)
                {
                    const auto All = Entry.Inputs.MultiplayerWorldSweepAll;
                    const auto Player = Entry.Inputs.IsGlobalPlayer;
                    if ((All.bKnown && All.Value == 1) || (Player.bKnown && Player.Value)) Sweep = true;
                    else if (All.bKnown && Player.bKnown) Sweep = false;
                    else return Fail(EStatus::Unavailable, TEXT("Native multiplayer world-sweep owner admission is unavailable."));
                }
            }
            if (Sweep)
            {
                FContact Contact;
                const auto Status = Backend.SweepWorld(Frame->Snapshot(Entry), Contact, Error);
                if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("World contact gathering changed the physical cohort."));
                if (Status == EStatus::OwnerChanged) return Fail(Status, Error);
                const bool WriteContact = Status == EStatus::Ready && Contact.bKnown && Contact.bHit;
                if (Contact.bBoundsChanged || WriteContact)
                {
                    if (!BatchPrivate::Touch(Cell)) return Fail(EStatus::OwnerChanged, TEXT("The native body revision domain is exhausted."));
                    auto& V = Cell.Values;
                    if (Contact.bBoundsChanged)
                    { V.BoundsMinimum400 = Contact.BoundsMinimum400; V.BoundsMaximum412 = Contact.BoundsMaximum412; }
                    if (WriteContact)
                    {
                        V.Fraction460 = Contact.Fraction; V.bFractionKnown = true;
                        V.ContactPoint436 = Contact.PointRF; V.ContactNormal448 = Contact.NormalRF;
                        V.ContactMaterial464 = Contact.Material; V.ContactReciprocal468 = Contact.Reciprocal;
                        V.OtherVelocity472 = Contact.OtherVelocity; V.ContactHandle484 = Contact.OtherHandle;
                        V.ContactRawMaterial488 = Contact.RawMaterial;
                        V.Liquid492 = Contact.Liquid; V.ContactFace496 = Contact.Face; V.ContactExtra500 = Contact.Extra;
                        V.bContactMetadataKnown = true;
                    }
                    Entry.Revision = Cell.Revision;
                }
                if (Status != EStatus::Ready)
                    return Fail(Contact.bBoundsChanged && Status == EStatus::Unavailable ? EStatus::Unsupported : Status, Error);
                if (!Contact.bKnown)
                    return Fail(Contact.bBoundsChanged ? EStatus::Unsupported : EStatus::Unavailable,
                        TEXT("A completed native contact query was not supplied; a committed bounds prefix cannot be replayed."));
            }
            NextEntry(EStep::Commit);
        }
        else if (Frame->Step == EStep::Commit)
        {
            auto R = Entry.Commit ? ContinueCommit(Cell, Entry.Inputs, Entry.Commit) : BeginCommit(Cell, Entry.Inputs, Entry.Commit);
            Entry.Revision = Cell.Revision;
            if (R.Status != EStatus::Ready) return Fail(R.Status, R.Diagnostic);
            if (R.bCompleted) { Entry.Commit.Reset(); Frame->Step = EStep::RetireBody; continue; }
            if (!Entry.Commit) return Fail(EStatus::Unsupported, TEXT("The native commit has no retained leaf receipt."));
            if (Entry.Commit->Phase == ECommitPhase::Dispatch)
            {
                const auto Effect = Backend.DispatchContact(Frame->Snapshot(Entry));
                if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("Contact dispatch changed the physical cohort."));
                if (!CompletedEffect(Effect)) return Fail(Effect.Status == EStatus::Ready ? EStatus::Unavailable : Effect.Status, Effect.Diagnostic);
                R = CompleteContactDispatch(Cell, Entry.Commit, Effect.NativeCode); Entry.Revision = Cell.Revision;
                if (R.Status != EStatus::Ready) return Fail(R.Status, R.Diagnostic);
                if (Effect.Status != EStatus::Ready) return PauseAfterCompleted(Effect);
            }
            else if (Entry.Commit->Phase == ECommitPhase::Response)
            {
                FMutation Mutation;
                const auto Effect = Backend.ApplyContactResponse(Frame->Snapshot(Entry), Mutation);
                if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("Contact response changed the physical cohort."));
                if (Effect.Status == EStatus::OwnerChanged) return Fail(Effect.Status, Effect.Diagnostic);
                if (!CompletedEffect(Effect))
                {
                    if (!Apply(Entry, Mutation)) return Fail(EStatus::OwnerChanged, TEXT("The partial response mutation does not own this body revision."));
                    return Fail(Mutation.bWritten && Effect.Status == EStatus::Unavailable ? EStatus::Unsupported :
                        (Effect.Status == EStatus::Ready ? EStatus::Unavailable : Effect.Status), Effect.Diagnostic);
                }
                R = CompleteContactResponse(Cell, Entry.Commit, Mutation); Entry.Revision = Cell.Revision;
                if (R.Status != EStatus::Ready) return Fail(R.Status, R.Diagnostic);
                if (Effect.Status != EStatus::Ready) return PauseAfterCompleted(Effect);
            }
        }
        else if (Frame->Step == EStep::RetireBody)
        {
            const float Remaining = Cell.Values.Remaining432;
            const bool Exhausted = Remaining <= 0.0f;
            //4B8ECF's unordered >=0.25 branch retries; the initial pass is0.
            if (!Exhausted && (Frame->Pass <= 3 || !(Remaining < 0.25f)) && Frame->Pass < 10)
            {
                if (++Frame->Index == Frame->Active.Num()) { Frame->Index = 0; ++Frame->Pass; Frame->Step = EStep::Predict; }
                else Frame->Step = EStep::Commit;
                continue;
            }
            if (!Exhausted)
            {
                if (!Cell.Values.Descriptor.bKnown || !Entry.Inputs.GlobalFrameDelta.bKnown)
                    return Fail(EStatus::Unavailable, TEXT("The final descriptor3 residual-speed predicate is unavailable."));
                if (Cell.Values.Descriptor.Index == 3)
                {
                    const auto& A = Cell.Values.CommonPosition3C; const auto& B = Cell.Values.PredictedPosition240;
                    const float X = BatchPrivate::F32(double(A.X)-B.X), Y = BatchPrivate::F32(double(A.Y)-B.Y), Z = BatchPrivate::F32(double(A.Z)-B.Z);
                    const float Metric = BatchPrivate::F32((double(X)*X + double(Y)*Y + double(Z)*Z) / Entry.Inputs.GlobalFrameDelta.Value);
                    if (double(Metric) < 0.0500000007450580596923828125)
                    {
                        Cell.Values.Linear324 = FVector3f::ZeroVector;
                        if (!BatchPrivate::Touch(Cell)) return Fail(EStatus::OwnerChanged, TEXT("The native body revision domain is exhausted."));
                        Entry.Revision = Cell.Revision;
                    }
                }
            }
            Frame->Step = EStep::Publish;
        }
        else if (Frame->Step == EStep::Publish)
        {
            if (!Entry.bPublishPrefix)
            {
                //The shared4BC330 value publisher precedes host scene application.
                const auto Published = PublishCommonPositionRF(Cell, Cell.Values.CurrentPosition228);
                Entry.Revision = Cell.Revision;
                if (!Published.bCompleted) return Fail(Published.Status, Published.Diagnostic);
                Entry.bPublishPrefix = true;
            }
            const auto Effect = Backend.PublishPosition(Frame->Snapshot(Entry));
            if (!Current()) return Fail(EStatus::OwnerChanged, TEXT("Position publication changed the physical cohort."));
            if (!CompletedEffect(Effect)) return Fail(Effect.Status == EStatus::Ready ? EStatus::Unavailable : Effect.Status, Effect.Diagnostic);
            if (!FinishPublication()) return Fail(EStatus::OwnerChanged, TEXT("The native body revision domain is exhausted."));
            if (Effect.Status != EStatus::Ready) return PauseAfterCompleted(Effect);
        }
        else return Fail(EStatus::Unsupported, TEXT("The native physical batch phase is invalid."));
    }
}
}
