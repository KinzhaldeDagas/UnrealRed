#include "RedFactionOriginalSpeechRuntime.h"

#include "RedFactionNativeDeadline.h"

namespace RedFactionOriginalSpeechPrivate
{
    struct FGuard
    {
        FRedFactionEntitySpeechState& Entity;
        IRedFactionOriginalSpeechBackend& Backend;
        FRedFactionSpeechEntityToken Token;
        uint64 EntityRevision;
        FRedFactionSpeechCadenceState* Cadence = nullptr;
        uint64 CadenceRevision = 0;
        FRedFactionSpeechCadenceToken Request;
        bool bHasRequest = false;

        FGuard(FRedFactionEntitySpeechState& InEntity, IRedFactionOriginalSpeechBackend& InBackend)
            : Entity(InEntity), Backend(InBackend), Token(InEntity.Entity), EntityRevision(InEntity.Revision) {}

        bool IsCurrent() const
        {
            return Entity.bInitialized && Token.IsValid() && Entity.Entity == Token &&
                Entity.Revision == EntityRevision && Backend.IsEntityCurrent(Token) &&
                (!Cadence || (Cadence->bInitialized && Cadence->Entity == Token &&
                    Cadence->Revision == CadenceRevision)) &&
                (!bHasRequest || Backend.IsCadenceCurrent(Request));
        }

        bool Check(FRedFactionSpeechResult& Result) const
        {
            if (IsCurrent()) return true;
            Result.Outcome = ERedFactionSpeechOutcome::OwnerChanged;
            return false;
        }

        bool WriteEntity(FRedFactionSpeechResult& Result)
        {
            if (!Check(Result)) return false;
            if (EntityRevision == ~uint64(0))
            {
                Result.Outcome = ERedFactionSpeechOutcome::Unavailable;
                return false;
            }
            Entity.Revision = ++EntityRevision;
            return true;
        }

        bool WriteCadence(FRedFactionSpeechResult& Result)
        {
            if (!Check(Result)) return false;
            if (!Cadence || CadenceRevision == ~uint64(0))
            {
                Result.Outcome = ERedFactionSpeechOutcome::Unavailable;
                return false;
            }
            Cadence->Revision = ++CadenceRevision;
            return true;
        }
    };

    void Incomplete(FRedFactionSpeechResult& Result)
    {
        if (Result.Outcome != ERedFactionSpeechOutcome::OwnerChanged)
            Result.Outcome = ERedFactionSpeechOutcome::Unavailable;
    }

    bool Now(FGuard& Guard, int32& OutNow, FRedFactionSpeechResult& Result)
    {
        if (!Guard.Check(Result)) return false;
        const auto Access = Guard.Backend.ReadNowMilliseconds(OutNow);
        if (!Guard.Check(Result)) return false;
        if (Access != ERedFactionSpeechAccess::Ready || !FRedFactionNativeDeadline::IsValidNow(OutNow))
        {
            Incomplete(Result);
            return false;
        }
        return true;
    }

    bool SoundDuration(FGuard& Guard, const int32 Sound, float& OutDuration, FRedFactionSpeechResult& Result)
    {
        if (!Guard.Check(Result)) return false;
        const auto Access = Guard.Backend.QuerySoundDuration(Sound, OutDuration);
        if (!Guard.Check(Result)) return false;
        // Both disabled sound and the native invalid-event bounds branch return
        // zero. A missing source/codec for an actual event is not that branch.
        if (Sound == -1)
        {
            OutDuration = 0.0f;
            return true;
        }
        if (Access != ERedFactionSpeechAccess::Ready)
        {
            Incomplete(Result);
            return false;
        }
        return true;
    }

    bool Stop(FGuard& Guard, FRedFactionSpeechResult& Result)
    {
        if (Guard.Entity.VoiceHandle == -1) return true;
        if (!Guard.Check(Result)) return false;
        const auto Access = Guard.Backend.StopVoice(Guard.Entity.VoiceHandle);
        if (!Guard.Check(Result)) return false;
        if (Access == ERedFactionSpeechAccess::Ready)
            Result.CommittedEffects |= RedFactionSpeechVoiceStopped;
        else
            Incomplete(Result);
        //437820's own handle store is independent of a backend stop result.
        // It never clears the countdown, action deadline or chosen action.
        if (!Guard.WriteEntity(Result)) return false;
        Guard.Entity.VoiceHandle = -1;
        Result.CommittedEffects |= RedFactionSpeechVoiceHandleWritten;
        return true;
    }

    void Discard(FGuard& Guard, const int64 Voice)
    {
        // Backend owns exact unpublished-instance admission. In particular it
        // must not stop a replacement published during a nested Play callback.
        if (Voice >= 0 && Guard.Entity.VoiceHandle != Voice)
            Guard.Backend.DiscardUnpublishedVoice(Voice);
    }

    void Replace(FGuard& Guard, const int32 Sound, const bool bNativeArg3, FRedFactionSpeechResult& Result)
    {
        Result.NativeSoundLogicalEventID = Sound;
        if (Sound == -1) return;
        if (!Guard.Check(Result)) return;
        FRedFactionSpeechReplacementRequest Request;
        const auto Access = Guard.Backend.ReadReplacementRequest(Request);
        if (!Guard.Check(Result)) return;
        if (Access != ERedFactionSpeechAccess::Ready)
        {
            Incomplete(Result);
            return;
        }
        if (!(Request.Entity == Guard.Token))
        {
            Result.Outcome = ERedFactionSpeechOutcome::OwnerChanged;
            return;
        }
        if (Request.bDead) return;
        if (!Stop(Guard, Result)) return;
        if (!bNativeArg3 && Request.bAdmitsBodyActions && !Request.bSplitScreen)
        {
            int32 CurrentNow = 0;
            if (Now(Guard, CurrentNow, Result))
            {
                if (!Guard.WriteEntity(Result)) return;
                Guard.Entity.ActionDeadline = FRedFactionNativeDeadline::Arm(CurrentNow, 0);
                Result.CommittedEffects |= RedFactionSpeechActionDeadlineWritten;
            }
            if (Result.Outcome == ERedFactionSpeechOutcome::OwnerChanged) return;
            float Duration = 0.0f;
            if (SoundDuration(Guard, Sound, Duration, Result))
            {
                if (!Guard.WriteEntity(Result)) return;
                Guard.Entity.RemainingSeconds = Duration;
                Result.CommittedEffects |= RedFactionSpeechCountdownWritten;
                if (!FMath::IsFinite(Duration)) Incomplete(Result);
            }
            if (Result.Outcome == ERedFactionSpeechOutcome::OwnerChanged) return;
        }
        if (!Guard.Check(Result)) return;
        int64 NewVoice = -1;
        Result.CommittedEffects |= RedFactionSpeechVoiceStartAttempted;
        const auto PlayAccess = Guard.Backend.StartPositionalVoice(Sound, NewVoice);
        if (!Guard.Check(Result))
        {
            Discard(Guard, NewVoice);
            return;
        }
        if (PlayAccess != ERedFactionSpeechAccess::Ready || NewVoice < -1)
        {
            Incomplete(Result);
            Discard(Guard, NewVoice);
            Guard.Check(Result);
            return;
        }
        if (!Guard.WriteEntity(Result))
        {
            Discard(Guard, NewVoice);
            return;
        }
        Guard.Entity.VoiceHandle = NewVoice;
        Result.CommittedEffects |= RedFactionSpeechVoiceHandleWritten;
    }

    bool DurationMilliseconds(const float Seconds, int32& Out, FRedFactionSpeechResult& Result)
    {
        if (FRedFactionNativeDeadline::TrySecondsToMillisecondsTruncated(Seconds, Out)) return true;
        Incomplete(Result);
        return false;
    }
}

FRedFactionSpeechResult FRedFactionOriginalSpeechRuntime::InitializeEntity(
    FRedFactionEntitySpeechState& State, IRedFactionOriginalSpeechBackend& Backend)
{
    FRedFactionSpeechResult Result;
    if (State.bInitialized)
    {
        Result.Outcome = Backend.IsEntityCurrent(State.Entity)
            ? ERedFactionSpeechOutcome::Skipped : ERedFactionSpeechOutcome::OwnerChanged;
        return Result;
    }
    const uint64 Revision = State.Revision;
    if (Revision == ~uint64(0)) return Result;
    FRedFactionSpeechEntityToken Token;
    const auto Access = Backend.CaptureEntityToken(Token);
    if (State.Revision != Revision || State.bInitialized)
    {
        Result.Outcome = ERedFactionSpeechOutcome::OwnerChanged;
        return Result;
    }
    if (Access != ERedFactionSpeechAccess::Ready || !Token.IsValid()) return Result;
    if (!Backend.IsEntityCurrent(Token))
    {
        Result.Outcome = ERedFactionSpeechOutcome::OwnerChanged;
        return Result;
    }
    State.Entity = Token;
    State.VoiceHandle = -1;
    State.NativeBodyActionHandle = -1;
    State.RemainingSeconds = 0.0f;
    State.ActionDeadline = -1;
    State.bInitialized = true;
    State.Revision = Revision + 1;
    Result.Outcome = ERedFactionSpeechOutcome::NativeCompleted;
    return Result;
}

FRedFactionSpeechResult FRedFactionOriginalSpeechRuntime::InitializeCadence(
    FRedFactionSpeechCadenceState& State, const FRedFactionEntitySpeechState& Entity, const int32 NativeNow)
{
    FRedFactionSpeechResult Result;
    if (!Entity.bInitialized || !Entity.Entity.IsValid()) return Result;
    if (State.bInitialized)
    {
        Result.Outcome = State.Entity == Entity.Entity
            ? ERedFactionSpeechOutcome::Skipped : ERedFactionSpeechOutcome::OwnerChanged;
        return Result;
    }
    if (!FRedFactionNativeDeadline::IsValidNow(NativeNow) || State.Revision == ~uint64(0)) return Result;
    State.Entity = Entity.Entity;
    State.Deadline = FRedFactionNativeDeadline::Arm(NativeNow, 0);
    State.bInitialized = true;
    ++State.Revision;
    Result.CommittedEffects = RedFactionSpeechCadenceDeadlineWritten;
    Result.Outcome = ERedFactionSpeechOutcome::NativeCompleted;
    return Result;
}

FRedFactionSpeechResult FRedFactionOriginalSpeechRuntime::TickCadence(
    FRedFactionSpeechCadenceState& State, FRedFactionEntitySpeechState& Entity,
    IRedFactionOriginalSpeechBackend& Backend)
{
    using namespace RedFactionOriginalSpeechPrivate;
    FRedFactionSpeechResult Result;
    if (!Entity.bInitialized || !State.bInitialized) return Result;
    FGuard Guard(Entity, Backend);
    Guard.Cadence = &State;
    Guard.CadenceRevision = State.Revision;
    if (!Guard.Check(Result)) return Result;
    FRedFactionSpeechCadenceRequest Request;
    const auto RequestAccess = Backend.ReadCadenceRequest(Request);
    if (!Guard.Check(Result)) return Result;
    if (RequestAccess != ERedFactionSpeechAccess::Ready) return Result;
    if (!(Request.Token.Entity == Entity.Entity))
    {
        Result.Outcome = ERedFactionSpeechOutcome::OwnerChanged;
        return Result;
    }
    Guard.Request = Request.Token;
    Guard.bHasRequest = true;
    if (!Guard.Check(Result)) return Result;
    Result.Outcome = ERedFactionSpeechOutcome::Skipped;
    const int32 Mode = Request.Token.NativeMode;
    if ((Request.EntityFlags2 & 0x200u) != 0 || (Mode != 17 && Mode != 7)) return Result;
    if (Mode == 7)
    {
        if (!Request.bSelectedWeaponAvailable)
        {
            Incomplete(Result);
            return Result;
        }
        if (Request.NativeSelectedWeaponIndex == -1)
        {
            if (!Request.bFleeMotionAvailable || !FMath::IsFinite(Request.FleeMotionRF.X) ||
                !FMath::IsFinite(Request.FleeMotionRF.Y) || !FMath::IsFinite(Request.FleeMotionRF.Z))
            {
                Incomplete(Result);
                return Result;
            }
            const float Squared = static_cast<float>(
                static_cast<double>(Request.FleeMotionRF.X) * Request.FleeMotionRF.X +
                static_cast<double>(Request.FleeMotionRF.Y) * Request.FleeMotionRF.Y +
                static_cast<double>(Request.FleeMotionRF.Z) * Request.FleeMotionRF.Z);
            const float Length = FMath::Sqrt(Squared);
            if (!FMath::IsFinite(Length))
            {
                Incomplete(Result);
                return Result;
            }
            if (Length < 0.10000000149011612f) return Result;
        }
    }
    if (!Request.bHumanoid || Request.bDead) return Result;
    int32 CurrentNow = 0;
    if (!Now(Guard, CurrentNow, Result) || !FRedFactionNativeDeadline::Elapsed(CurrentNow, State.Deadline)) return Result;
    FRedFactionSpeechSoundSet Sounds;
    const auto SetAccess = Backend.ReadPersonaSoundSet(Request, Sounds);
    if (!Guard.Check(Result)) return Result;
    if (SetAccess != ERedFactionSpeechAccess::Ready ||
        (Sounds.bNativeMissing && (!Sounds.NativeSoundLogicalEvents.IsEmpty() || Sounds.DeclaredVariantCount != 0)) ||
        (!Sounds.bNativeMissing && (Sounds.DeclaredVariantCount <= 0 ||
            Sounds.DeclaredVariantCount != Sounds.NativeSoundLogicalEvents.Num())))
    {
        Incomplete(Result);
        return Result;
    }
    int32 Sound = -1;
    if (!Sounds.bNativeMissing)
    {
        int32 Index = 0;
        if (Sounds.DeclaredVariantCount > 1)
        {
            const uint32 Random = Backend.RawRandom();
            if (!Guard.Check(Result)) return Result;
            Index = static_cast<int32>(Random % static_cast<uint32>(Sounds.DeclaredVariantCount));
        }
        Sound = Sounds.NativeSoundLogicalEvents[Index];
    }
    Result.NativeSoundLogicalEventID = Sound;
    Result.Outcome = ERedFactionSpeechOutcome::NativeCompleted;
    if (Entity.VoiceHandle != -1)
    {
        bool bPlaying = false;
        const auto PlayingAccess = Backend.IsVoicePlaying(Entity.VoiceHandle, bPlaying);
        if (!Guard.Check(Result)) return Result;
        if (PlayingAccess != ERedFactionSpeechAccess::Ready)
        {
            Incomplete(Result);
            return Result;
        }
        if (bPlaying && !Stop(Guard, Result)) return Result;
    }
    Replace(Guard, Sound, false, Result);
    if (Result.Outcome == ERedFactionSpeechOutcome::OwnerChanged) return Result;
    //405030 ignores replacement's native void result; a represented missing
    // phase does not invent a new native gate for these independent phases.
    float Duration = 0.0f;
    const bool bDurationKnown = SoundDuration(Guard, Sound, Duration, Result);
    if (Result.Outcome == ERedFactionSpeechOutcome::OwnerChanged) return Result;
    uint32 Extra = 0;
    if (Mode == 7)
    {
        Extra = Backend.RawRandom() % 3000u;
        if (!Guard.Check(Result)) return Result;
    }
    if (!bDurationKnown || !FMath::IsFinite(Duration))
    {
        Incomplete(Result);
        return Result;
    }
    int32 Milliseconds = 3000;
    if (Mode != 17 || Duration > 0.10000000149011612f)
        if (!DurationMilliseconds(Duration, Milliseconds, Result)) return Result;
    if (Mode == 7)
    {
        const int64 Sum = static_cast<int64>(Milliseconds) + 10000 + Extra;
        if (Sum < MIN_int32 || Sum > MAX_int32)
        {
            Incomplete(Result);
            return Result;
        }
        Milliseconds = static_cast<int32>(Sum);
    }
    if (!Now(Guard, CurrentNow, Result) || !Guard.WriteCadence(Result)) return Result;
    State.Deadline = FRedFactionNativeDeadline::Arm(CurrentNow, Milliseconds);
    Result.CommittedEffects |= RedFactionSpeechCadenceDeadlineWritten;
    return Result;
}

FRedFactionSpeechResult FRedFactionOriginalSpeechRuntime::ReplaceVoice(
    FRedFactionEntitySpeechState& State, const int32 NativeSoundLogicalEventID,
    const bool bNativeArg3, IRedFactionOriginalSpeechBackend& Backend)
{
    FRedFactionSpeechResult Result;
    if (!State.bInitialized) return Result;
    RedFactionOriginalSpeechPrivate::FGuard Guard(State, Backend);
    if (!Guard.Check(Result)) return Result;
    Result.Outcome = ERedFactionSpeechOutcome::NativeCompleted;
    RedFactionOriginalSpeechPrivate::Replace(Guard, NativeSoundLogicalEventID, bNativeArg3, Result);
    return Result;
}

FRedFactionSpeechResult FRedFactionOriginalSpeechRuntime::StopVoice(
    FRedFactionEntitySpeechState& State, IRedFactionOriginalSpeechBackend& Backend)
{
    FRedFactionSpeechResult Result;
    if (!State.bInitialized) return Result;
    RedFactionOriginalSpeechPrivate::FGuard Guard(State, Backend);
    if (!Guard.Check(Result)) return Result;
    Result.Outcome = State.VoiceHandle == -1
        ? ERedFactionSpeechOutcome::Skipped : ERedFactionSpeechOutcome::NativeCompleted;
    RedFactionOriginalSpeechPrivate::Stop(Guard, Result);
    return Result;
}

FRedFactionSpeechResult FRedFactionOriginalSpeechRuntime::TickBodyActions(
    FRedFactionEntitySpeechState& State, const float NativeDeltaSeconds,
    IRedFactionOriginalSpeechBackend& Backend)
{
    using namespace RedFactionOriginalSpeechPrivate;
    FRedFactionSpeechResult Result;
    if (!State.bInitialized) return Result;
    FGuard Guard(State, Backend);
    if (!Guard.Check(Result)) return Result;
    Result.Outcome = ERedFactionSpeechOutcome::Skipped;
    if (State.VoiceHandle == -1) return Result;
    if (!FMath::IsFinite(State.RemainingSeconds) || !FMath::IsFinite(NativeDeltaSeconds))
    {
        Incomplete(Result);
        return Result;
    }
    const float Remaining = static_cast<float>(static_cast<double>(State.RemainingSeconds) - NativeDeltaSeconds);
    if (!Guard.WriteEntity(Result)) return Result;
    State.RemainingSeconds = Remaining;
    Result.CommittedEffects |= RedFactionSpeechCountdownWritten;
    if (!FMath::IsFinite(Remaining))
    {
        Incomplete(Result);
        return Result;
    }
    if (Remaining < 0.0f)
    {
        State.RemainingSeconds = 0.0f;
        return Result;
    }
    FRedFactionSpeechActionHandles Handles;
    const auto HandleAccess = Backend.ReadSpeechActionHandles(Handles);
    if (!Guard.Check(Result)) return Result;
    if (HandleAccess != ERedFactionSpeechAccess::Ready)
    {
        Incomplete(Result);
        return Result;
    }
    if (Handles.Long41 == -1 || Handles.Short42 == -1) return Result;
    int32 CurrentNow = 0;
    if (!Now(Guard, CurrentNow, Result) || !FRedFactionNativeDeadline::Elapsed(CurrentNow, State.ActionDeadline)) return Result;
    float LongDuration = 0.0f;
    const auto LongAccess = Backend.QueryActionDuration(Handles.Long41, LongDuration);
    if (!Guard.Check(Result)) return Result;
    float ShortDuration = 0.0f;
    const auto ShortAccess = Backend.QueryActionDuration(Handles.Short42, ShortDuration);
    if (!Guard.Check(Result)) return Result;
    if (LongAccess != ERedFactionSpeechAccess::Ready || ShortAccess != ERedFactionSpeechAccess::Ready ||
        !FMath::IsFinite(LongDuration) || !FMath::IsFinite(ShortDuration))
    {
        Incomplete(Result);
        return Result;
    }
    int32 Action = 41;
    float ChosenDuration = LongDuration;
    if (LongDuration >= Remaining)
    {
        if (static_cast<double>(Remaining) <= static_cast<double>(ShortDuration) * 0.75) return Result;
        Action = 42;
        ChosenDuration = ShortDuration;
    }
    Result.Outcome = ERedFactionSpeechOutcome::NativeCompleted;
    Result.RequestedAction = Action;
    Result.CommittedEffects |= RedFactionSpeechBodyActionRequested;
    const auto ActionAccess = Backend.RequestBodyAction(Action, 1.0f, 0, 1);
    if (!Guard.Check(Result)) return Result;
    if (ActionAccess != ERedFactionSpeechAccess::Ready) Incomplete(Result);
    int32 Milliseconds = 0;
    if (DurationMilliseconds(ChosenDuration, Milliseconds, Result) && Now(Guard, CurrentNow, Result))
    {
        if (!Guard.WriteEntity(Result)) return Result;
        State.ActionDeadline = FRedFactionNativeDeadline::Arm(CurrentNow, Milliseconds);
        Result.CommittedEffects |= RedFactionSpeechActionDeadlineWritten;
    }
    if (Result.Outcome == ERedFactionSpeechOutcome::OwnerChanged) return Result;
    int64 ChosenHandle = -1;
    const auto ChosenAccess = Backend.ReadSelectedActionHandle(Action, ChosenHandle);
    if (!Guard.Check(Result)) return Result;
    if (ChosenAccess != ERedFactionSpeechAccess::Ready)
    {
        Incomplete(Result);
        return Result;
    }
    if (ChosenHandle >= 0)
    {
        if (!Guard.WriteEntity(Result)) return Result;
        State.NativeBodyActionHandle = ChosenHandle;
        Result.CommittedEffects |= RedFactionSpeechBodyActionHandleWritten;
    }
    return Result;
}

FRedFactionSpeechResult FRedFactionOriginalSpeechRuntime::UpdateVoicePose(
    FRedFactionEntitySpeechState& State, IRedFactionOriginalSpeechBackend& Backend)
{
    FRedFactionSpeechResult Result;
    if (!State.bInitialized) return Result;
    RedFactionOriginalSpeechPrivate::FGuard Guard(State, Backend);
    if (!Guard.Check(Result)) return Result;
    Result.Outcome = ERedFactionSpeechOutcome::Skipped;
    if (State.VoiceHandle == -1) return Result;
    const auto Access = Backend.UpdateVoicePose(State.VoiceHandle);
    if (!Guard.Check(Result)) return Result;
    Result.Outcome = Access == ERedFactionSpeechAccess::Ready
        ? ERedFactionSpeechOutcome::NativeCompleted : ERedFactionSpeechOutcome::Unavailable;
    if (Access == ERedFactionSpeechAccess::Ready)
        Result.CommittedEffects |= RedFactionSpeechVoicePoseUpdated;
    return Result;
}
