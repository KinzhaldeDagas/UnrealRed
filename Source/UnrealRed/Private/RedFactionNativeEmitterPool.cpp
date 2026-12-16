#include "RedFactionNativeEmitterPool.h"

#include <cmath>

FRedFactionNativeEmitterPool::FRedFactionNativeEmitterPool(const uint64 PoolIdentity)
    : Identity(PoolIdentity), bAlive(PoolIdentity != 0)
{
    for (int32 Index = 0; Index < Capacity; ++Index) Append(FreeHead, Index);
}

void FRedFactionNativeEmitterPool::Revoke()
{
    // This invalidates leases; it is not native 4CE0F0 or a level pool reset.
    // Retained payload values are not silently cleared or reinitialized.
    bAlive = false;
}

bool FRedFactionNativeEmitterPool::CanAdvance(const uint64 Revision, const uint64 Steps)
{
    return Steps != 0 && Revision <= MAX_uint64 - Steps;
}

FRedFactionNativeEmitterRef FRedFactionNativeEmitterPool::MakeRef(const int32 Slot) const
{
    FRedFactionNativeEmitterRef Ref;
    Ref.PoolIdentity = Identity;
    Ref.Slot = Slot;
    Ref.Generation = Slots[Slot].Generation;
    return Ref;
}

bool FRedFactionNativeEmitterPool::Matches(const FRedFactionNativeEmitterRef& Ref) const
{
    return bAlive && Ref.PoolIdentity == Identity && Ref.IsSet() &&
        Slots[Ref.Slot].State != ERedFactionNativeEmitterSlotState::Free &&
        Slots[Ref.Slot].Generation == Ref.Generation;
}

void FRedFactionNativeEmitterPool::Append(int32& Head, const int32 Slot)
{
    auto& Entry = Slots[Slot];
    if (Head == INDEX_NONE)
    {
        Head = Slot;
        Entry.Next = Entry.Previous = Slot;
        return;
    }
    const int32 Tail = Slots[Head].Previous;
    Entry.Previous = Tail;
    Entry.Next = Head;
    Slots[Tail].Next = Slot;
    Slots[Head].Previous = Slot;
}

void FRedFactionNativeEmitterPool::Unlink(int32& Head, const int32 Slot)
{
    auto& Entry = Slots[Slot];
    if (Entry.Next == Slot) Head = INDEX_NONE;
    else
    {
        if (Head == Slot) Head = Entry.Next;
        Slots[Entry.Previous].Next = Entry.Next;
        Slots[Entry.Next].Previous = Entry.Previous;
    }
    Entry.Next = Entry.Previous = INDEX_NONE;
}

FRedFactionNativeEmitterReservation FRedFactionNativeEmitterPool::Reserve()
{
    FRedFactionNativeEmitterReservation Result;
    if (!bAlive)
    { Result.Diagnostic = TEXT("The shared native emitter pool lease was revoked."); return Result; }
    if (FreeHead == INDEX_NONE)
    {
        // Native synchronous allocation cannot see a host-deferred request.
        // Such reservations may suspend capacity, but cannot prove native NULL.
        for (const auto& Entry : Slots)
            if (!Entry.bNativeAllocation)
            { Result.Diagnostic = TEXT("Emitter capacity is held by host-deferred initialization."); return Result; }
        Result.Outcome = ERedFactionNativeEmitterPoolOutcome::NativeNull;
        return Result;
    }
    auto& Entry = Slots[FreeHead];
    if (Entry.Generation == MAX_uint64 || !CanAdvance(Entry.Revision))
    { Result.Diagnostic = TEXT("The shared emitter generation/revision domain is exhausted."); return Result; }
    const int32 Index = FreeHead;
    Unlink(FreeHead, Index);
    --FreeCount;
    ++Entry.Generation;
    ++Entry.Revision;
    Entry.State = ERedFactionNativeEmitterSlotState::Reserved;
    Entry.bLinkedActive = false;
    Entry.bNativeAllocation = false;
    // Do not assign a fresh payload: native pooled reuse retains fields which
    // 4CDAA0 does not write, including an unarmed/old raw spawn deadline.
    Result.Outcome = ERedFactionNativeEmitterPoolOutcome::Ready;
    Result.Ref = MakeRef(Index);
    Result.Revision = Entry.Revision;
    return Result;
}

bool FRedFactionNativeEmitterPool::Capture(const FRedFactionNativeEmitterRef& Ref,
    FRedFactionNativeEmitterSnapshot& Out) const
{
    if (!Matches(Ref) || Slots[Ref.Slot].State == ERedFactionNativeEmitterSlotState::Destroying) return false;
    const auto& Entry = Slots[Ref.Slot];
    FRedFactionNativeEmitterSnapshot Snapshot;
    Snapshot.Ref = Ref;
    Snapshot.Revision = Entry.Revision;
    Snapshot.State = Entry.State;
    Snapshot.Payload = Entry.Payload;
    Out = MoveTemp(Snapshot);
    return true;
}

bool FRedFactionNativeEmitterPool::Commit(const FRedFactionNativeEmitterRef& Ref,
    const uint64 ExpectedRevision, const FRedFactionNativeEmitterPayload& Payload, uint64& OutRevision)
{
    if (!Matches(Ref)) return false;
    auto& Entry = Slots[Ref.Slot];
    if (Entry.State == ERedFactionNativeEmitterSlotState::Destroying ||
        Entry.Revision != ExpectedRevision || !CanAdvance(Entry.Revision)) return false;
    Entry.Payload = Payload;
    OutRevision = ++Entry.Revision;
    return true;
}

bool FRedFactionNativeEmitterPool::BeginNativeInitialization(const FRedFactionNativeEmitterRef& Ref,
    const uint64 ExpectedRevision, uint64& OutRevision)
{
    if (!Matches(Ref)) return false;
    auto& Entry = Slots[Ref.Slot];
    if (Entry.State != ERedFactionNativeEmitterSlotState::Reserved ||
        Entry.Revision != ExpectedRevision || !CanAdvance(Entry.Revision)) return false;
    Entry.State = ERedFactionNativeEmitterSlotState::NativeInFlight;
    Entry.bNativeAllocation = true;
    OutRevision = ++Entry.Revision;
    return true;
}

bool FRedFactionNativeEmitterPool::DeferNativeInitialization(const FRedFactionNativeEmitterRef& Ref,
    const uint64 ExpectedRevision, uint64& OutRevision)
{
    if (!Matches(Ref)) return false;
    auto& Entry = Slots[Ref.Slot];
    if (Entry.State != ERedFactionNativeEmitterSlotState::NativeInFlight ||
        Entry.Revision != ExpectedRevision || !CanAdvance(Entry.Revision)) return false;
    Entry.State = ERedFactionNativeEmitterSlotState::Reserved;
    Entry.bNativeAllocation = false;
    OutRevision = ++Entry.Revision;
    return true;
}

bool FRedFactionNativeEmitterPool::Activate(const FRedFactionNativeEmitterRef& Ref,
    const uint64 ExpectedRevision, uint64& OutRevision)
{
    if (!Matches(Ref)) return false;
    auto& Entry = Slots[Ref.Slot];
    if (Entry.State != ERedFactionNativeEmitterSlotState::NativeInFlight ||
        Entry.Revision != ExpectedRevision || !CanAdvance(Entry.Revision)) return false;
    const auto& Definition = Entry.Payload.Control.Definition;
    // 4CEC90: retain the shown binary32 stores before the final extent store.
    const float AbsAcceleration = static_cast<float>(std::fabs(static_cast<double>(Definition.Acceleration)));
    const float AbsGravity = static_cast<float>(std::fabs(static_cast<double>(Definition.GravityScale) * 9.800000190734863));
    const float AccelerationExtent = static_cast<float>(static_cast<double>(AbsAcceleration) + AbsGravity);
    const float AbsVelocity = static_cast<float>(std::fabs(static_cast<double>(Definition.MaximumVelocity)));
    Entry.Payload.ConservativeExtentRF = static_cast<float>(
        static_cast<double>(AccelerationExtent) * Definition.MaximumLifeSeconds * Definition.MaximumLifeSeconds * 0.5 +
        static_cast<double>(AbsVelocity) * Definition.MaximumLifeSeconds + Definition.MaximumParticleRadius);
    Entry.Payload.CurrentExtentRF = 0.0f;
    Entry.Payload.bConservativeExtentKnown = true;
    Entry.Payload.bCurrentExtentKnown = true;
    Entry.State = ERedFactionNativeEmitterSlotState::Active;
    Entry.bLinkedActive = true;
    Append(ActiveHead, Ref.Slot);
    ++ActiveCount;
    OutRevision = ++Entry.Revision;
    return true;
}

void FRedFactionNativeEmitterPool::ReturnFree(const int32 Slot)
{
    auto& Entry = Slots[Slot];
    if (Entry.bLinkedActive)
    {
        Unlink(ActiveHead, Slot);
        --ActiveCount;
    }
    Entry.bLinkedActive = false;
    Entry.bNativeAllocation = false;
    Entry.State = ERedFactionNativeEmitterSlotState::Free;
    ++Entry.Revision;
    Append(FreeHead, Slot);
    ++FreeCount;
}

bool FRedFactionNativeEmitterPool::CancelReserved(const FRedFactionNativeEmitterRef& Ref)
{
    if (!Matches(Ref)) return false;
    const auto& Entry = Slots[Ref.Slot];
    if (Entry.State != ERedFactionNativeEmitterSlotState::Reserved || !CanAdvance(Entry.Revision)) return false;
    ReturnFree(Ref.Slot);
    return true;
}

bool FRedFactionNativeEmitterPool::BeginDestroy(const FRedFactionNativeEmitterRef& Ref,
    FRedFactionNativeEmitterDestroyTicket& Out)
{
    if (!Matches(Ref)) return false;
    auto& Entry = Slots[Ref.Slot];
    if (Entry.State == ERedFactionNativeEmitterSlotState::Destroying || !CanAdvance(Entry.Revision, 2)) return false;
    FRedFactionNativeEmitterDestroyTicket Ticket;
    Ticket.Ref = Ref;
    Ticket.Payload = Entry.Payload;
    Ticket.Revision = ++Entry.Revision;
    Entry.State = ERedFactionNativeEmitterSlotState::Destroying;
    Out = MoveTemp(Ticket);
    return true;
}

bool FRedFactionNativeEmitterPool::FinishDestroy(const FRedFactionNativeEmitterDestroyTicket& Ticket)
{
    if (!Matches(Ticket.Ref)) return false;
    const auto& Entry = Slots[Ticket.Ref.Slot];
    if (Entry.State != ERedFactionNativeEmitterSlotState::Destroying ||
        Entry.Revision != Ticket.Revision || !CanAdvance(Entry.Revision)) return false;
    ReturnFree(Ticket.Ref.Slot);
    return true;
}

int32 FRedFactionNativeEmitterPool::GetHostDeferredCount() const
{
    int32 Count = 0;
    for (const auto& Entry : Slots)
        if (Entry.State != ERedFactionNativeEmitterSlotState::Free && !Entry.bNativeAllocation) ++Count;
    return Count;
}

void FRedFactionNativeEmitterPool::CaptureActiveOrder(TArray<FRedFactionNativeEmitterRef>& Out) const
{
    Out.Reset();
    if (!bAlive || ActiveHead == INDEX_NONE) return;
    int32 Index = ActiveHead;
    do
    {
        Out.Add(MakeRef(Index));
        Index = Slots[Index].Next;
    } while (Index != ActiveHead);
}
