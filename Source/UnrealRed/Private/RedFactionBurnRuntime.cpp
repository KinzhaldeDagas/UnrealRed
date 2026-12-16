#include "RedFactionBurnRuntime.h"
#include "RedFactionNativeDeadline.h"

namespace
{
namespace RedFactionBurnRuntimePrivate
{
    float Product(float A, float B) { return static_cast<float>(double(A) * B); }
    float Quotient(float A, float B) { return static_cast<float>(double(A) / B); }
    bool LegMidpoint(const FVector& LeftCm, const FVector& RightCm, FVector& Out)
    {
        const FVector3f Left(LeftCm.X * .01, LeftCm.Z * .01, -LeftCm.Y * .01);
        const FVector3f Right(RightCm.X * .01, RightCm.Z * .01, -RightCm.Y * .01);
        const FVector3f Difference = Right - Left;
        const float Squared = static_cast<float>(double(Difference.X) * Difference.X +
            double(Difference.Y) * Difference.Y + double(Difference.Z) * Difference.Z);
        const float Length = FMath::Sqrt(Squared);
        if (!FMath::IsFinite(Length) || Length <= 0.0f) return false;
        const FVector3f Unit = Difference * (1.0f / Length);
        const FVector3f Full = Unit * Length;
        const FVector3f Half = Full * .5f;
        const FVector3f Mid = Left + Half;
        Out = FVector(Mid.X, -Mid.Z, Mid.Y) * 100.0;
        return !Out.ContainsNaN();
    }
    bool SpreadDistance(const FVector& PointCm, const FVector& CandidateCm)
    {
        const FVector3f A(PointCm.X * .01, PointCm.Z * .01, -PointCm.Y * .01);
        const FVector3f B(CandidateCm.X * .01, CandidateCm.Z * .01, -CandidateCm.Y * .01);
        const FVector3f D = B - A;
        const float Squared = static_cast<float>(double(D.X) * D.X + double(D.Y) * D.Y + double(D.Z) * D.Z);
        return Squared <= 4.0f;
    }
}
}

FRedFactionBurnRuntime::FRedFactionBurnRuntime()
{
    for (int32 I = 0; I < Capacity; ++I) Append(FreeHead, I);
}

void FRedFactionBurnRuntime::Append(int32& Head, int32 Index)
{
    auto& R = Records[Index];
    if (Head == INDEX_NONE) { Head = Index; R.Next = R.Previous = Index; return; }
    const int32 Tail = Records[Head].Previous;
    R.Previous = Tail; R.Next = Head;
    Records[Tail].Next = Index; Records[Head].Previous = Index;
}

void FRedFactionBurnRuntime::Unlink(int32& Head, int32 Index)
{
    auto& R = Records[Index];
    if (R.Next == Index) Head = INDEX_NONE;
    else
    {
        if (Head == Index) Head = R.Next;
        Records[R.Previous].Next = R.Next;
        Records[R.Next].Previous = R.Previous;
    }
    R.Next = R.Previous = INDEX_NONE;
}

int32 FRedFactionBurnRuntime::Find(FRedFactionBurnBodyId Owner) const
{
    if (!Owner) return INDEX_NONE;
    for (int32 I = 0; I < Capacity; ++I)
        if (Records[I].bActive && Records[I].Owner == Owner) return I;
    return INDEX_NONE;
}

int32 FRedFactionBurnRuntime::FindOwned(FRedFactionBurnBodyId Owner) const
{
    if (!Owner) return INDEX_NONE;
    for (int32 I = 0; I < Capacity; ++I)
        if ((Records[I].bReserved || Records[I].bActive) && Records[I].Owner == Owner) return I;
    return INDEX_NONE;
}

const FRedFactionBurnRecord* FRedFactionBurnRuntime::Get(int32 Index) const
{
    return Index >= 0 && Index < Capacity &&
        (Records[Index].bReserved || Records[Index].bActive) ? &Records[Index] : nullptr;
}

bool FRedFactionBurnRuntime::StillCurrent(int32 Index, uint64 Serial) const
{
    return Index >= 0 && Index < Capacity &&
        (Records[Index].bReserved || Records[Index].bActive) && Records[Index].Serial == Serial;
}

FRedFactionBurnBodyId FRedFactionBurnRuntime::GetIgnitionSource(FRedFactionBurnBodyId Owner) const
{
    const int32 Index = Find(Owner);
    return Index == INDEX_NONE ? 0 : Records[Index].IgnitionSource;
}

bool FRedFactionBurnRuntime::BindBones(FRedFactionBurnBodyId Owner, int32* Bones,
    IRedFactionBurnBackend& Backend, const TFunction<bool()>& IsCurrent)
{
    const TCHAR* Alternatives[4][4] = {
        {TEXT("lowerleg-l"), TEXT("tech- leg-l-lower"), nullptr, nullptr},
        {TEXT("lowerleg-r"), TEXT("tech- leg-r-lower"), nullptr, nullptr},
        {TEXT("spine01"), TEXT("spine03"), TEXT("tech- 1spine"), TEXT("tech- 1spine01")},
        {TEXT("head"), nullptr, nullptr, nullptr}};
    bool Complete = true;
    for (int32 I = 0; I < 4; ++I)
    {
        Bones[I] = INDEX_NONE;
        for (int32 J = 0; J < 4 && Alternatives[I][J]; ++J)
        {
            if (IsCurrent && !IsCurrent()) return false;
            const bool Found = Backend.FindPrimaryBone(Owner, Alternatives[I][J], Bones[I]);
            if (IsCurrent && !IsCurrent()) return false;
            if (Found) break;
        }
        Complete &= Bones[I] != INDEX_NONE;
    }
    return Complete;
}

bool FRedFactionBurnRuntime::Allocate(FRedFactionBurnBodyId Owner,
    FRedFactionBurnBodyId Source, bool bAutomatic, bool bRunPanic,
    const FRedFactionBurnSubject* OriginalSubject, IRedFactionBurnBackend& Backend, FString& Error,
    const TSharedPtr<const FRedFactionBurnInitializationContext>& OriginalContext)
{
    Error.Reset();
    if (bResetting)
    { Error = TEXT("Burn initialization cannot continue during reset."); return false; }
    const int32 Existing = FindOwned(Owner);
    if (Existing != INDEX_NONE)
        return Records[Existing].bActive || ContinueInitialization(Existing, Backend, Error);
    if (bResetting || !Owner || FreeHead == INDEX_NONE)
    { Error = TEXT("RF burn owner allocation was not admitted."); return false; }
    const int32 Index = FreeHead;
    Unlink(FreeHead, Index);
    Records[Index] = FRedFactionBurnRecord();
    auto& R = Records[Index];
    R.Owner = Owner; R.IgnitionSource = Source; R.Serial = NextSerial++;
    if (!R.Serial) R.Serial = NextSerial++;
    R.bReserved = true;
    R.bAutomaticIgnition = bAutomatic;
    R.bInitializationRunPanic = bRunPanic;
    if (OriginalContext)
    {
        R.InitializationContext = OriginalContext;
        R.InitializationPhase = ERedFactionBurnInitializationPhase::Subject;
    }
    if (OriginalSubject)
    {
        R.InitializationSubject = *OriginalSubject;
        R.bInitializationSubjectCaptured = true;
    }
    return ContinueInitialization(Index, Backend, Error);
}

bool FRedFactionBurnRuntime::ContinueInitialization(int32 Index,
    IRedFactionBurnBackend& Backend, FString& Error)
{
    if (bResetting)
    { Error = TEXT("Burn initialization cannot continue during reset."); return false; }
    if (Index < 0 || Index >= Capacity || !Records[Index].bReserved)
    { Error = TEXT("The burn initialization reservation is no longer owned."); return false; }
    auto& R = Records[Index];
    if (R.bInitializationInProgress)
    { Error = TEXT("The burn initialization already has an in-flight continuation."); return false; }
    const uint64 Serial = R.Serial;
    const FRedFactionBurnBodyId Owner = R.Owner;
    R.bInitializationInProgress = true;
    const auto Current = [&]() { return StillCurrent(Index, Serial) && Records[Index].Owner == Owner; };
    const auto Deferred = [&](const FString& Reason)
    {
        Error = Reason.IsEmpty() ? TEXT("The burn initialization provider is unavailable; its reservation is pending.") : Reason;
        if (Current()) R.InitializationDiagnostic = Error;
        return false;
    };
    const auto Check = [&]()
    {
        if (!Current()) { Error = TEXT("A newer burn lifetime superseded initialization."); return false; }
        if (!R.InitializationContext)
            return Deferred(TEXT("The original burn initialization source is unavailable."));
        FString Diagnostic;
        const auto Status = Backend.CheckInitializationContext(R, Diagnostic);
        if (!Current()) { Error = TEXT("A newer burn lifetime superseded initialization."); return false; }
        if (Status == ERedFactionEmitterInitializationStatus::OwnerChanged)
        {
            const FString Reason = Diagnostic.IsEmpty() ? TEXT("The original burn initialization owner was revoked.") : Diagnostic;
            Release(Index, Backend, false);
            Error = Reason;
            return false;
        }
        return Status == ERedFactionEmitterInitializationStatus::Ready || Deferred(Diagnostic);
    };
    const auto Run = [&]()
    {
        while (Current())
        {
            if (R.InitializationPhase != ERedFactionBurnInitializationPhase::Context && !Check()) return false;
            switch (R.InitializationPhase)
            {
            case ERedFactionBurnInitializationPhase::Context:
            {
                TSharedPtr<const FRedFactionBurnInitializationContext> Context;
                FString Diagnostic;
                const auto Status = Backend.CaptureInitializationContext(Owner, Context, Diagnostic);
                if (!Current()) { Error = TEXT("A newer burn lifetime superseded source capture."); return false; }
                // A cold immutable lease may be captured while its provider is
                // unavailable. Never replace that original lease on retry.
                if (Context)
                {
                    R.InitializationContext = MoveTemp(Context);
                    R.InitializationPhase = ERedFactionBurnInitializationPhase::Subject;
                }
                if (Status == ERedFactionEmitterInitializationStatus::OwnerChanged)
                {
                    Release(Index, Backend, false);
                    Error = Diagnostic.IsEmpty() ? TEXT("The burn source owner was revoked during capture.") : Diagnostic;
                    return false;
                }
                if (Status != ERedFactionEmitterInitializationStatus::Ready || !R.InitializationContext)
                    return Deferred(Diagnostic);
                break;
            }
            case ERedFactionBurnInitializationPhase::Subject:
            {
                if (!R.bInitializationSubjectCaptured)
                {
                    FRedFactionBurnSubject Subject;
                    const bool Available = Backend.Resolve(Owner, Subject);
                    if (!Check()) return false;
                    if (!Available) return Deferred(TEXT("The original burn subject is unavailable."));
                    R.InitializationSubject = MoveTemp(Subject);
                    R.bInitializationSubjectCaptured = true;
                }
                const auto& Subject = R.InitializationSubject;
                if (!Subject.bIsEntity || !Subject.bHasModel || Subject.ClassModelKind != 2 ||
                    Subject.bNanoShieldActive || Subject.ClassName.Equals(TEXT("masako"), ESearchCase::IgnoreCase))
                {
                    Release(Index, Backend, false);
                    Error = TEXT("RF burn owner allocation was not admitted.");
                    return false;
                }
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Bones;
                break;
            }
            case ERedFactionBurnInitializationPhase::Bones:
            {
                int32 Bones[4];
                bool bBindingInterrupted = false;
                const auto BoneCurrent = [&]()
                {
                    const bool bCurrent = Check();
                    bBindingInterrupted |= !bCurrent;
                    return bCurrent;
                };
                const bool Complete = BindBones(Owner, Bones, Backend, BoneCurrent);
                // A later ready query must not turn an interrupted lookup
                // into a known missing-name constructor rejection.
                if (bBindingInterrupted) return false;
                if (!Check()) return false;
                if (!Complete)
                {
                    Release(Index, Backend, false);
                    Error = TEXT("RF burn owner requires both lower legs, spine and head.");
                    return false;
                }
                for (int32 I = 0; I < 4; ++I) R.Bones[I] = Bones[I];
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Definitions;
                break;
            }
            case ERedFactionBurnInitializationPhase::Definitions:
            {
                FRedFactionWeaponParticleEmitterDefinition Flame, Smoke;
                FString Diagnostic;
                const bool Available = Backend.LoadDefinitions(Flame, Smoke, Diagnostic);
                if (!Check()) return false;
                if (!Available) return Deferred(Diagnostic);
                for (int32 I = 0; I < 4; ++I) R.EmitterDefinitions[I] = I == 3 ? Smoke : Flame;
                R.SmokeStartAlpha = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Smoke.StartColor.A * 255.0f), 0, 255));
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Presentation;
                break;
            }
            case ERedFactionBurnInitializationPhase::Presentation:
            {
                const FRedFactionBurnSubject Subject = R.InitializationSubject;
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Emitters;
                Backend.BeginPresentation(Index, R, Subject);
                break;
            }
            case ERedFactionBurnInitializationPhase::Emitters:
            {
                if (R.CreateFrontier >= 4)
                {
                    R.InitializationPhase = ERedFactionBurnInitializationPhase::Voice;
                    break;
                }
                const int32 Emitter = R.CreateFrontier;
                const uint8 Bit = static_cast<uint8>(1u << Emitter);
                const FRedFactionBurnSubject Subject = R.InitializationSubject;
                const auto Result = Backend.InitializeEmitter(Index, Emitter, R, Subject);
                if (!Current()) { Error = TEXT("A newer burn lifetime superseded emitter creation."); return false; }
                if (Result.bCreateAttemptCompleted)
                {
                    R.CompletedCreateMask |= Bit;
                    if (Result.bEmitterPresent) R.EmitterMask |= Bit;
                    else R.EmitterMask &= static_cast<uint8>(~Bit);
                    ++R.CreateFrontier;
                }
                if (Result.Status == ERedFactionEmitterInitializationStatus::OwnerChanged)
                {
                    Release(Index, Backend, false);
                    Error = Result.Diagnostic.IsEmpty() ? TEXT("The burn emitter receiver was revoked.") : Result.Diagnostic;
                    return false;
                }
                if (Result.Status != ERedFactionEmitterInitializationStatus::Ready || !Result.bCreateAttemptCompleted)
                    return Deferred(Result.Diagnostic);
                break;
            }
            case ERedFactionBurnInitializationPhase::Voice:
            {
                const FRedFactionBurnSubject Subject = R.InitializationSubject;
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Duration;
                const int32 Voice = Backend.BeginVoice(Subject);
                if (!Current())
                {
                    if (Voice != INDEX_NONE) Backend.StopVoice(Voice);
                    Error = TEXT("A newer burn lifetime superseded the voice attempt."); return false;
                }
                R.VoiceHandle = Voice; //NONE is a completed optional attempt.
                break;
            }
            case ERedFactionBurnInitializationPhase::Duration:
            {
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Notify;
                const float Duration = R.bAutomaticIgnition && R.bInitializationRunPanic
                    ? Backend.RandomRange(5.0f, 10.0f) : 0.0f;
                if (!Current()) { Error = TEXT("A newer burn lifetime superseded the ignition draw."); return false; }
                R.InitializationDurationSeconds = Duration;
                break;
            }
            case ERedFactionBurnInitializationPhase::Notify:
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Commit;
                Backend.Ignited(Owner, R.bAutomaticIgnition && R.bInitializationRunPanic,
                    R.InitializationDurationSeconds);
                break;
            case ERedFactionBurnInitializationPhase::Commit:
                if (R.CompletedCreateMask != 15 || R.CreateFrontier != 4)
                    return Deferred(TEXT("The burn creation frontier is incomplete."));
                R.bReserved = false;
                R.bActive = true;
                R.InitializationPhase = ERedFactionBurnInitializationPhase::Complete;
                R.InitializationDiagnostic.Reset();
                Append(ActiveHead, Index);
                Error.Reset();
                return true;
            case ERedFactionBurnInitializationPhase::Complete:
                Error.Reset(); return R.bActive;
            }
        }
        Error = TEXT("A newer burn lifetime superseded initialization.");
        return false;
    };
    const bool Complete = Run();
    if (Current()) R.bInitializationInProgress = false;
    return Complete;
}

bool FRedFactionBurnRuntime::IgniteExplicit(FRedFactionBurnBodyId Owner,
    FRedFactionBurnBodyId Source, IRedFactionBurnBackend& Backend, FString& Error)
{
    return Allocate(Owner, Source, false, false, nullptr, Backend, Error);
}

bool FRedFactionBurnRuntime::OnFireDamage(FRedFactionBurnBodyId Owner,
    FRedFactionBurnBodyId Source, bool bSpread, bool bForced,
    IRedFactionBurnBackend& Backend, FString& Error)
{
    Error.Reset();
    if (bResetting)
    { Error = TEXT("Burn ignition cannot continue during reset."); return false; }
    const uint64 AdmissionEpoch = ResetEpoch;
    const auto RuntimeCurrent = [&]()
    {
        if (bResetting || ResetEpoch != AdmissionEpoch)
        { Error = TEXT("A burn reset superseded the automatic ignition request."); return false; }
        return true;
    };
    const int32 Existing = FindOwned(Owner);
    if (Existing != INDEX_NONE)
        return Records[Existing].bActive || ContinueInitialization(Existing, Backend, Error);
    // Pin the automatic caller's cohort before its armor/friendliness reads;
    // the constructor may not adopt that old intent under a later source.
    TSharedPtr<const FRedFactionBurnInitializationContext> Context;
    const auto CaptureStatus = Backend.CaptureInitializationContext(Owner, Context, Error);
    if (!RuntimeCurrent()) return false;
    if (CaptureStatus != ERedFactionEmitterInitializationStatus::Ready || !Context)
    {
        if (Error.IsEmpty()) Error = TEXT("The automatic burn admission source is unavailable before allocation.");
        return false;
    }
    FRedFactionBurnRecord AdmissionLease;
    AdmissionLease.Owner = Owner;
    AdmissionLease.InitializationContext = Context;
    const auto CallerCurrent = [&]()
    {
        if (!RuntimeCurrent()) return false;
        const auto Status = Backend.CheckInitializationContext(AdmissionLease, Error);
        return RuntimeCurrent() && Status == ERedFactionEmitterInitializationStatus::Ready;
    };
    FRedFactionBurnSubject Target;
    const bool TargetAvailable = Backend.Resolve(Owner, Target);
    if (!CallerCurrent()) return false;
    if (!TargetAvailable || !Target.bIsEntity) return false;
    const bool ArmorAdmits = Target.ClassMaximumArmor == 0.0f ||
        double(Target.CurrentArmor) / Target.ClassMaximumArmor < .5 || bForced;
    if (!ArmorAdmits)
    {
        if (bSpread)
        {
            const float Duration = Backend.RandomRange(3.0f, 5.0f);
            if (!CallerCurrent()) return false;
            Backend.SpreadArmorReaction(Owner, Source, Duration);
        }
        return false;
    }
    if (Target.bUseVehicle || Target.bAttachedVehicle || Target.bPlayerFlag) return false;
    FRedFactionBurnSubject SourceSubject;
    const bool SourceAvailable = Source && Backend.Resolve(Source, SourceSubject);
    if (!CallerCurrent()) return false;
    if (SourceAvailable && SourceSubject.bIsEntity)
    {
        if (!((SourceSubject.bPlayerFlag && SourceSubject.bPlayerRecord && !bSpread) ||
            SourceSubject.Friendliness != Target.Friendliness)) return false;
    }
    else Source = 0;
    if (!RuntimeCurrent()) return false;
    return Allocate(Owner, Source, true, !Target.bIgnoreFire, &Target, Backend, Error, Context);
}

void FRedFactionBurnRuntime::Release(int32 Index, IRedFactionBurnBackend& Backend, bool bReset)
{
    if (Index < 0 || Index >= Capacity || (!Records[Index].bReserved && !Records[Index].bActive)) return;
    const FRedFactionBurnRecord OldRecord = Records[Index];
    if (Records[Index].bActive) Unlink(ActiveHead, Index);
    Records[Index].bReserved = false;
    Records[Index].bActive = false;
    Records[Index].Owner = 0;
    Records[Index].VoiceHandle = INDEX_NONE;
    for (auto& Ref : Records[Index].EmitterRefs) Ref = FRedFactionNativeEmitterRef();
    Records[Index].InitializationContext.Reset();
    Append(FreeHead, Index);
    // Revoke before callbacks. Logical resources retire before optional visual
    // or voice cleanup; the owned value cannot target a reused record's refs.
    Backend.ReleaseEmitters(OldRecord);
    Backend.ReleasePresentation(Index, OldRecord.Serial, bReset);
    if (OldRecord.VoiceHandle != INDEX_NONE) Backend.StopVoice(OldRecord.VoiceHandle);
}

void FRedFactionBurnRuntime::Remove(FRedFactionBurnBodyId Owner,
    IRedFactionBurnBackend& Backend, bool bReset)
{
    const int32 Index = FindOwned(Owner);
    if (Index != INDEX_NONE) Release(Index, Backend, bReset);
}

void FRedFactionBurnRuntime::Reset(IRedFactionBurnBackend& Backend)
{
    if (bResetting) return;
    bResetting = true;
    ++ResetEpoch;
    for (int32 I = 0; I < Capacity; ++I)
        if (Records[I].bReserved || Records[I].bActive) Release(I, Backend, true);
    FreeHead = ActiveHead = INDEX_NONE;
    for (int32 I = 0; I < Capacity; ++I)
    {
        Records[I] = FRedFactionBurnRecord();
        Append(FreeHead, I);
    }
    PulseDeadline = -1;
    bResetting = false;
}

bool FRedFactionBurnRuntime::Transfer(FRedFactionBurnBodyId Owner,
    FRedFactionBurnBodyId Replacement, IRedFactionBurnBackend& Backend, FString* OutError)
{
    if (OutError) OutError->Reset();
    const int32 Index = FindOwned(Owner);
    if (Index == INDEX_NONE) return false;
    if (Records[Index].bReserved)
    {
        Release(Index, Backend, false);
        if (OutError) *OutError = TEXT("The pending burn reservation was cancelled instead of being reparented.");
        return false;
    }
    if (Records[Index].EmitterMask != 15)
    {
        if (OutError) *OutError = TEXT("RF transfer with a known NULL emitter is outside the safe native domain.");
        return false;
    }
    const uint64 Serial = Records[Index].Serial;
    const auto Current = [&]() { return StillCurrent(Index, Serial) && Records[Index].Owner == Owner; };
    FRedFactionBurnSubject Subject;
    const bool Resolved = Replacement && Backend.Resolve(Replacement, Subject);
    if (!Current()) return false;
    if (!Resolved) { Release(Index, Backend, false); return false; }
    auto& R = Records[Index];
    int32 Bones[4];
    BindBones(Replacement, Bones, Backend, Current); //43FBF0 ignores known missing names.
    if (!Current()) return false;
    R.Owner = Replacement;
    for (int32 I = 0; I < 4; ++I) R.Bones[I] = Bones[I];
    R.bFading = true; R.FadeAge = 0.0f;
    return true;
}

bool FRedFactionBurnRuntime::Fade(int32 Index, bool Pulse, IRedFactionBurnBackend& Backend)
{
    auto& R = Records[Index];
    const uint64 Serial = R.Serial;
    const FRedFactionBurnBodyId Owner = R.Owner;
    const float Age = R.FadeAge;
    FRedFactionNativeEmitterRef Refs[4];
    for (int32 I = 0; I < 4; ++I) Refs[I] = R.EmitterRefs[I];
    const auto Current = [&]()
    {
        if (!StillCurrent(Index, Serial) || !R.bActive || R.Owner != Owner || R.FadeAge != Age) return false;
        for (int32 I = 0; I < 4; ++I) if (R.EmitterRefs[I] != Refs[I]) return false;
        return true;
    };
    const auto Unavailable = [&]()
    {
        if (Current()) R.InitializationDiagnostic = TEXT("The native burn pool control changed during fade.");
        return false;
    };
    const auto Capture = [&](int32 Emitter, FRedFactionWeaponParticleEmitterState& Control, uint64& Revision)
    {
        const bool Ready = Backend.CaptureEmitterControl(R, Emitter, Control, Revision);
        if (!Current()) return false;
        return Ready || Unavailable();
    };
    const auto Commit = [&](int32 Emitter, uint64 Revision, const FRedFactionWeaponParticleEmitterState& Control)
    {
        const bool Ready = Backend.CommitEmitterControl(R, Emitter, Revision, Control);
        if (!Current()) return false;
        return Ready || Unavailable();
    };
    if (Age > 12.0f)
    {
        FRedFactionWeaponParticleEmitterState Controls[3];
        uint64 Revisions[3] = {};
        bool bAnyCanEmit = false;
        for (int32 I = 0; I < 3; ++I)
        {
            if (!Capture(I, Controls[I], Revisions[I])) return false;
            bAnyCanEmit |= Controls[I].bCanEmit;
        }
        if (bAnyCanEmit)
        {
            for (int32 I = 0; I < 3; ++I)
            {
                Controls[I].bCanEmit = false;
                if (!Commit(I, Revisions[I], Controls[I])) return false;
            }
            R.bFlamesDisabled = true;
        }
    }
    if (Age > 17.0f) { Release(Index, Backend, false); return false; }
    if (!Pulse) return true;
    if (Age > 5.0f)
    {
        const uint8 NextAlpha = static_cast<uint8>(uint32(R.SmokeStartAlpha) - 1u);
        FRedFactionWeaponParticleEmitterState Smoke;
        uint64 Revision = 0;
        if (!Capture(3, Smoke, Revision)) return false;
        Smoke.Definition.StartColor.A = float(NextAlpha) / 255.0f;
        if (!Commit(3, Revision, Smoke)) return false;
        R.SmokeStartAlpha = NextAlpha;
        if (!R.SmokeStartAlpha) { Release(Index, Backend, false); return false; }
    }
    for (int32 I = 0; I < 4; ++I)
    {
        FRedFactionWeaponParticleEmitterState Control;
        uint64 Revision = 0;
        if (!Capture(I, Control, Revision)) return false;
        auto& D = Control.Definition;
        const float Radius = I == 3 ? .75f : .95f;
        const float Speed = I == 3 ? .75f : .90f;
        D.MinimumParticleRadius = RedFactionBurnRuntimePrivate::Product(D.MinimumParticleRadius, Radius);
        D.MaximumParticleRadius = RedFactionBurnRuntimePrivate::Product(D.MaximumParticleRadius, Radius);
        D.MinimumVelocity = RedFactionBurnRuntimePrivate::Product(D.MinimumVelocity, Speed);
        D.MaximumVelocity = RedFactionBurnRuntimePrivate::Product(D.MaximumVelocity, Speed);
        if (I != 3)
        {
            D.MinimumSpawnDelay = RedFactionBurnRuntimePrivate::Product(D.MinimumSpawnDelay, .95f);
            D.MaximumSpawnDelay = RedFactionBurnRuntimePrivate::Product(D.MaximumSpawnDelay, .95f);
        }
        if (!Commit(I, Revision, Control)) return false;
    }
    R.VoiceGain = RedFactionBurnRuntimePrivate::Product(R.VoiceGain, .95f);
    return true;
}

void FRedFactionBurnRuntime::Tick(float Delta, int64 Now, IRedFactionBurnBackend& Backend)
{
    if (bResetting || bTickInProgress || !FMath::IsFinite(Delta) || Delta < 0.0f ||
        Now < 0 || Now > FRedFactionNativeDeadline::Period) return;
    TGuardValue<bool> TickGuard(bTickInProgress, true);
    const int32 RawNow = static_cast<int32>(Now);
    const uint64 TickEpoch = ResetEpoch;
    // Pending entries are host reservations, not members of the native active
    // ring. Snapshot their serials so reentrant new reservations wait one pass.
    uint64 Pending[Capacity] = {};
    for (int32 I = 0; I < Capacity; ++I)
        if (Records[I].bReserved) Pending[I] = Records[I].Serial;
    for (int32 I = 0; I < Capacity; ++I)
    {
        if (ResetEpoch != TickEpoch) return;
        if (Pending[I] && Records[I].bReserved && Records[I].Serial == Pending[I])
        {
            FString Error;
            ContinueInitialization(I, Backend, Error);
        }
    }
    if (ResetEpoch != TickEpoch) return;
    const bool Pulse = FRedFactionNativeDeadline::Elapsed(RawNow, PulseDeadline);
    int32 Current = ActiveHead;
    while (Current != INDEX_NONE)
    {
        const int32 Index = Current;
        auto& R = Records[Index];
        const uint64 Serial = R.Serial;
        const int32 SavedNext = R.Next == ActiveHead ? INDEX_NONE : R.Next;
        const uint64 NextGeneration = SavedNext == INDEX_NONE ? 0 : Records[SavedNext].Serial;
        const FRedFactionBurnBodyId Owner = R.Owner;
        const auto StepCurrent = [&]()
        {
            return ResetEpoch == TickEpoch && StillCurrent(Index, Serial) &&
                R.bActive && R.Owner == Owner;
        };
        const auto ProcessRecord = [&]()
        {
            // Native 43F270 skips partial-NULL records before resolving owner.
            if (R.EmitterMask != 15) return;
            FRedFactionBurnSubject Subject;
            const bool bResolved = Backend.Resolve(Owner, Subject);
            if (!StepCurrent()) return;
            if (!bResolved) { Release(Index, Backend, false); return; }
            FVector Points[4];
            const bool bSpineAvailable = Backend.GetBoneModelPosition(Owner, R.Bones[2], Points[2]);
            if (!StepCurrent()) return;
            if (!bSpineAvailable) { Release(Index, Backend, false); return; }
            Backend.ProcessEmitter(Index, 3, R, Subject, Points[2], Delta);
            if (!StepCurrent()) return;
            if (R.FadeAge <= 12.0f)
            {
                const bool bLeftAvailable = Backend.GetBoneModelPosition(Owner, R.Bones[0], Points[0]);
                if (!StepCurrent()) return;
                if (!bLeftAvailable) { Release(Index, Backend, false); return; }
                const bool bRightAvailable = Backend.GetBoneModelPosition(Owner, R.Bones[1], Points[1]);
                if (!StepCurrent()) return;
                if (!bRightAvailable) { Release(Index, Backend, false); return; }
                const bool bHeadAvailable = Backend.GetBoneModelPosition(Owner, R.Bones[3], Points[3]);
                if (!StepCurrent()) return;
                if (!bHeadAvailable) { Release(Index, Backend, false); return; }
                FVector Mid;
                if (!RedFactionBurnRuntimePrivate::LegMidpoint(Points[0], Points[1], Mid))
                { Release(Index, Backend, false); return; }
                Backend.ProcessEmitter(Index, 0, R, Subject, Mid, Delta);
                if (!StepCurrent()) return;
                Backend.ProcessEmitter(Index, 1, R, Subject, Points[2], Delta);
                if (!StepCurrent()) return;
                Backend.ProcessEmitter(Index, 2, R, Subject, Points[3], Delta);
                if (!StepCurrent()) return;
                if (Pulse)
                {
                    const FVector SpreadPoint = Subject.ModelToWorld.TransformPosition(Points[2]);
                    TArray<FRedFactionBurnBodyId> Candidates;
                    Backend.EnumerateEntities(Candidates);
                    if (!StepCurrent()) return;
                    for (const auto Candidate : Candidates)
                    {
                        if (!StepCurrent()) return;
                        if (Candidate == Owner) continue;
                        FRedFactionBurnSubject Target;
                        const bool bTargetAvailable = Backend.Resolve(Candidate, Target);
                        if (!StepCurrent()) return;
                        if (!bTargetAvailable || !Target.bIsEntity || !Target.bAlive ||
                            Target.bUseVehicle || Target.bInactive || Target.bAttachedVehicle ||
                            !RedFactionBurnRuntimePrivate::SpreadDistance(SpreadPoint, Target.CommonPosition)) continue;
                        const float RandomValue = Backend.RandomRange(5.0f, 8.0f);
                        if (!StepCurrent()) return;
                        const float Base = RedFactionBurnRuntimePrivate::Quotient(Target.ClassMaximumLife, RandomValue);
                        Backend.Damage(Candidate, RedFactionBurnRuntimePrivate::Quotient(Base, 4.0f), Owner, true);
                        if (!StepCurrent()) return;
                    }
                }
            }
            Backend.UpdateVoice(R.VoiceHandle, Subject, R.VoiceGain);
            if (!StepCurrent()) return;
            if (R.bFading)
            {
                R.FadeAge = static_cast<float>(double(R.FadeAge) + Delta);
                Fade(Index, Pulse, Backend);
            }
            else
            {
                FRedFactionBurnSubject CurrentSubject;
                const bool bCurrentSubjectAvailable = Backend.Resolve(Owner, CurrentSubject);
                if (!StepCurrent()) return;
                if (bCurrentSubjectAvailable && CurrentSubject.bIsEntity && CurrentSubject.bAlive)
                {
                    const float RandomValue = Backend.RandomRange(5.0f, 8.0f);
                    if (!StepCurrent()) return;
                    const float Base = RedFactionBurnRuntimePrivate::Quotient(CurrentSubject.ClassMaximumLife, RandomValue);
                    // Native 43F270 always completes this post-damage tail,
                    // including lethal dispatch/transfer. Keep captured Owner;
                    // these calls never write through the possibly reused R.
                    Backend.Damage(Owner, RedFactionBurnRuntimePrivate::Product(Base, Delta), 0, false);
                    const int32 Choice = Backend.RandomThree();
                    Backend.SelectPostDamageDeathSlot(Owner, Choice == 0 ? 5 : Choice == 1 ? 14 : 15);
                }
            }
        };
        ProcessRecord();
        if (ResetEpoch != TickEpoch) return;
        // Preserve native saved-next append visibility, but never follow a
        // freed/reused record into its free ring after reentrant host callbacks.
        if (SavedNext != INDEX_NONE && StillCurrent(SavedNext, NextGeneration)) Current = SavedNext;
        else if (SavedNext != INDEX_NONE && StillCurrent(Index, Serial))
            Current = Records[Index].Next == ActiveHead ? INDEX_NONE : Records[Index].Next;
        else Current = INDEX_NONE;
    }
    if (ResetEpoch == TickEpoch && (PulseDeadline < 0 || Pulse))
        PulseDeadline = FRedFactionNativeDeadline::Arm(RawNow, 225);
}
