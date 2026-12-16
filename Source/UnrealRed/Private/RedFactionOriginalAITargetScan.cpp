#include "RedFactionOriginalAITargetScan.h"
#include "RedFactionNativeDeadline.h"
#include <cmath>
#include <cstring>
#include <limits>

namespace RedFactionOriginalAITargetScanPrivate
{
using EStatus = ERedFactionOriginalAITargetScanStatus;
using EInt = ERedFactionOriginalAITargetInt;
using EFloat = ERedFactionOriginalAITargetFloat;
using EVector = ERedFactionOriginalAITargetVector;
using EGlobal = ERedFactionOriginalAITargetGlobal;
using EPredicate = ERedFactionOriginalAITargetPredicate;
using EAction = ERedFactionOriginalAITargetAction;
enum class EOp : uint8 { First, Next, Int, Float, Vector, Target, Global, Seconds, Now,
    Predicate, Count, Entry, Resolve, Erase, Elapsed, Geometry, Flags, Random, Range, Duration, Action };
struct FOp
{
    EOp Kind = EOp::First;
    FRedFactionOriginalAITargetKey A = 0, B = 0, Key = 0;
    int32 Selector = 0, Integer = 0;
    uint32 Unsigned = 0;
    uint8 Byte = 0;
    float Scalar = 0.0f;
    FVector3f Vector = FVector3f::ZeroVector;
    bool bCompleted = false;
};
// This is an owned native-operation frontier, not another world/entity owner.
// Pure arithmetic may be reevaluated; completed reads, writes and RNG calls are
// replayed FROM VALUES and never invoked again. No borrowed entity/list arrays
// survive a provider call. Failed/unstarted operations remain at the frontier.
struct FTape
{
    FRedFactionOriginalAITargetKey Owner = 0;
    uint64 Token = 0;
    bool bCaptured = false, bBusy = false, bRevoked = false;
    int32 Cursor = 0;
    TArray<FOp> Operations;
    EStatus Status = EStatus::Unavailable;
    FString Diagnostic;
    bool Check(IRedFactionOriginalAITargetScanBackend& Backend, TFunctionRef<bool()> Local)
    {
        if (!Local() || bRevoked) { Status = EStatus::OwnerChanged; return false; }
        if (!bCaptured) return true;
        const auto Ready = Backend.CheckOperationOwner(Owner, Token);
        if (!Local()) { Status = EStatus::OwnerChanged; bRevoked = true; return false; }
        if (Ready != EStatus::Ready)
        { Status = Ready; if (Ready == EStatus::OwnerChanged) bRevoked = true; return false; }
        return true;
    }
    bool Begin(IRedFactionOriginalAITargetScanBackend& Backend, TFunctionRef<bool()> Local)
    {
        Cursor = 0; Diagnostic.Reset(); Status = EStatus::Ready;
        if (!Check(Backend, Local)) return false;
        if (!bCaptured)
        {
            FRedFactionOriginalAITargetKey CapturedOwner = 0; uint64 CapturedToken = 0;
            const auto Ready = Backend.CaptureOperationOwner(CapturedOwner, CapturedToken);
            if (!Local()) { Status = EStatus::OwnerChanged; bRevoked = true; return false; }
            if (CapturedOwner && CapturedToken)
            { Owner = CapturedOwner; Token = CapturedToken; bCaptured = true; }
            if (Ready != EStatus::Ready || !bCaptured)
            { Status = Ready == EStatus::Ready ? EStatus::Unavailable : Ready;
              if (Status == EStatus::OwnerChanged) bRevoked = true;
              return false; }
        }
        return Check(Backend, Local);
    }
    bool Read(IRedFactionOriginalAITargetScanBackend& Backend, TFunctionRef<bool()> Local,
        FOp Input, FOp& Out, TFunctionRef<EStatus(FOp&)> Callback)
    {
        if (Cursor < Operations.Num())
        {
            const FOp Saved = Operations[Cursor];
            if (Saved.Kind != Input.Kind || Saved.A != Input.A || Saved.B != Input.B || Saved.Selector != Input.Selector)
            { Status = EStatus::Unsupported; Diagnostic = TEXT("The retained native target-scan operation sequence changed."); return false; }
            ++Cursor; Out = Saved; return true;
        }
        if (!Check(Backend, Local)) return false;
        const auto Ready = Callback(Input);
        if (!Local()) { Status = EStatus::OwnerChanged; bRevoked = true; return false; }
        if (Ready == EStatus::Ready || Input.bCompleted)
        { Operations.Add(Input); ++Cursor; Out = Input; }
        if (!Check(Backend, Local)) return false;
        if (Ready != EStatus::Ready)
        { Status = Ready; if (Ready == EStatus::OwnerChanged) bRevoked = true; return false; }
        return true;
    }
};
struct FReader
{
    FTape& Tape;
    IRedFactionOriginalAITargetScanBackend& B;
    TFunctionRef<bool()> Local;
    bool Read(EOp Kind, FRedFactionOriginalAITargetKey A, FRedFactionOriginalAITargetKey Other, int32 Selector, FOp& Out, TFunctionRef<EStatus(FOp&)> Callback)
    { FOp Input; Input.Kind = Kind; Input.A = A; Input.B = Other; Input.Selector = Selector; return Tape.Read(B, Local, Input, Out, Callback); }
    bool Int(FRedFactionOriginalAITargetKey Key, EInt Field, int32& Out)
    { FOp V; if (!Read(EOp::Int, Key, 0, int32(Field), V, [&](FOp& X) { return B.ReadInt(Key, Field, X.Integer); })) return false; Out = V.Integer; return true; }
    bool Float(FRedFactionOriginalAITargetKey Key, EFloat Field, float& Out)
    { FOp V; if (!Read(EOp::Float, Key, 0, int32(Field), V, [&](FOp& X) { return B.ReadFloat(Key, Field, X.Scalar); })) return false; Out = V.Scalar; return true; }
    bool Vector(FRedFactionOriginalAITargetKey Key, EVector Field, FVector3f& Out)
    { FOp V; if (!Read(EOp::Vector, Key, 0, int32(Field), V, [&](FOp& X) { return B.ReadVector(Key, Field, X.Vector); })) return false; Out = V.Vector; return true; }
    bool Target(FRedFactionOriginalAITargetKey Key, FRedFactionOriginalAITargetKey& Out)
    { FOp V; if (!Read(EOp::Target, Key, 0, 0, V, [&](FOp& X) { return B.ReadRetainedTarget(Key, X.Key); })) return false; Out = V.Key; return true; }
    bool Global(EGlobal Field, int32& Out)
    { FOp V; if (!Read(EOp::Global, 0, 0, int32(Field), V, [&](FOp& X) { return B.ReadGlobal(Field, X.Integer); })) return false; Out = V.Integer; return true; }
    bool Seconds(float& Out)
    { FOp V; if (!Read(EOp::Seconds, 0, 0, 0, V, [&](FOp& X) { return B.ReadSeconds(X.Scalar); })) return false; Out = V.Scalar; return true; }
    bool Now(int32& Out)
    { FOp V; if (!Read(EOp::Now, 0, 0, 0, V, [&](FOp& X) { return B.ReadNativeNow(X.Integer); })) return false; Out = V.Integer; if (!FRedFactionNativeDeadline::IsValidNow(Out)) { Tape.Status = EStatus::Unsupported; Tape.Diagnostic = TEXT("The native target-scan clock is outside its proven domain."); return false; } return true; }
    bool Predicate(EPredicate What, FRedFactionOriginalAITargetKey A, FRedFactionOriginalAITargetKey Other, uint8& Out)
    { FOp V; if (!Read(EOp::Predicate, A, Other, int32(What), V, [&](FOp& X) { return B.Predicate(What, A, Other, X.Byte); })) return false; Out = V.Byte; return true; }
    bool First(FRedFactionOriginalAITargetKey& Out)
    { FOp V; if (!Read(EOp::First, 0, 0, 0, V, [&](FOp& X) { return B.FirstEntity(X.Key); })) return false; Out = V.Key; return true; }
    bool Next(FRedFactionOriginalAITargetKey Key, FRedFactionOriginalAITargetKey& Out)
    { FOp V; if (!Read(EOp::Next, Key, 0, 0, V, [&](FOp& X) { return B.NextEntity(Key, X.Key); })) return false; Out = V.Key; return true; }
    bool Count(FRedFactionOriginalAITargetKey Key, int32& Out)
    { FOp V; if (!Read(EOp::Count, Key, 0, 0, V, [&](FOp& X) { return B.HistoryCount(Key, X.Integer); })) return false; Out = V.Integer; return true; }
    bool Entry(FRedFactionOriginalAITargetKey Key, int32 Index, FRedFactionOriginalAITargetKey& Out)
    { FOp V; if (!Read(EOp::Entry, Key, 0, Index, V, [&](FOp& X) { return B.HistoryEntry(Key, Index, X.Key); })) return false; Out = V.Key; return true; }
    bool Resolve(FRedFactionOriginalAITargetKey Key, FRedFactionOriginalAITargetKey& Out)
    { FOp V; if (!Read(EOp::Resolve, Key, 0, 0, V, [&](FOp& X) { return B.ResolveCommon(Key, X.Key); })) return false; Out = V.Key; return true; }
    bool Effect(EOp Kind, FRedFactionOriginalAITargetKey Key, FRedFactionOriginalAITargetKey Other, int32 Selector, TFunctionRef<FRedFactionOriginalAITargetActionResult()> Callback)
    {
        FOp V;
        return Read(Kind, Key, Other, Selector, V, [&](FOp& X)
        { const auto Effect = Callback(); X.bCompleted = Effect.bCompleted;
          if (!Effect.Diagnostic.IsEmpty()) Tape.Diagnostic = Effect.Diagnostic;
          if (Effect.Status == EStatus::Ready && !Effect.bCompleted)
          { Tape.Diagnostic = TEXT("A native target-scan effect reported Ready without its completed phase."); return EStatus::Unsupported; }
          return Effect.Status; });
    }
    bool Erase(FRedFactionOriginalAITargetKey Key, int32 Index)
    { return Effect(EOp::Erase, Key, 0, Index, [&]() { return B.EraseHistory(Key, Index); }); }
    bool Flags(uint32 ClearMask, uint32 SetMask)
    { return Effect(EOp::Flags, ClearMask, SetMask, 0, [&]() { return B.MutateOwnerFlags(ClearMask, SetMask); }); }
    bool Elapsed(FRedFactionOriginalAITargetKey Key, int32& Out)
    { FOp V; if (!Read(EOp::Elapsed, Key, 0, 0, V, [&](FOp& X) { return B.SignedElapsed13FC(Key, X.Integer); })) return false; Out = V.Integer; return true; }
    bool Geometry(const FVector3f& From, const FVector3f& To, uint8& Out)
    { FOp V; if (!Read(EOp::Geometry, 0, 0, 0, V, [&](FOp& X) { return B.GeometryObstructed(From, To, X.Byte); })) return false; Out = V.Byte; return true; }
    bool Random(uint32& Out)
    { FOp V; if (!Read(EOp::Random, 0, 0, 0, V, [&](FOp& X) { return B.RawRandom15(X.Unsigned); })) return false; Out = V.Unsigned; return true; }
    bool Range(float& Out)
    { FOp V; if (!Read(EOp::Range, 0, 0, 0, V, [&](FOp& X) { return B.MaximumAttackRange(X.Scalar); })) return false; Out = V.Scalar; return true; }
    bool Duration(int32 Event, float& Out)
    { FOp V; if (!Read(EOp::Duration, 0, 0, Event, V, [&](FOp& X) { return B.SoundDuration(Event, X.Scalar); })) return false; Out = V.Scalar; return true; }
    bool Action(const FRedFactionOriginalAITargetActionRequest& Request)
    { return Effect(EOp::Action, Request.Target, uint32(Request.Value), int32(Request.Action), [&]() { return B.Action(Request); }); }
};
float Maximum(float First, float Second) { return First > Second ? First : Second; }
int32 WrappedAdd250(int64 Value)
{
    const uint32 Bits = static_cast<uint32>(static_cast<uint64>(Value)) + 250u;
    int32 Out; std::memcpy(&Out, &Bits, sizeof(Out)); return Out;
}
bool DurationMilliseconds(float Duration, int32& Out)
{
    const double Value = static_cast<double>(Duration) * 1000.0 + 0.5;
    // RF FTOL2 yields a signed64 then uses LOW32. Unrepresentable conversion
    // is explicit, rather than relying on undefined C++ float-to-int overflow.
    if (!std::isfinite(Value) || Value < -9223372036854775808.0 || Value >= 9223372036854775808.0) return false;
    Out = WrappedAdd250(static_cast<int64>(Value)); return true;
}
}
using namespace RedFactionOriginalAITargetScanPrivate;
struct FRedFactionOriginalAITargetScanFrame
{
    FTape Tape;
    float Threshold = 0.0f;
    bool bComplete = false;
    FRedFactionOriginalAITargetScanResult Result;
};
float FRedFactionOriginalAITargetScan::FastDistance(const FVector3f& A, const FVector3f& B)
{
    const float X = static_cast<float>(static_cast<double>(A.X) - B.X);
    const float Y = static_cast<float>(static_cast<double>(A.Y) - B.Y);
    const float Z = static_cast<float>(static_cast<double>(A.Z) - B.Z);
    //558CC0 negates only ORDERED-negative values (NaN and negative zero copy).
    float Largest = X < 0.0f ? -X : X, Middle = Y < 0.0f ? -Y : Y, Smallest = Z < 0.0f ? -Z : Z;
    if (Middle > Largest) { const float Swap = Largest; Largest = Middle; Middle = Swap; }
    if (Smallest > Middle)
    { const float Swap = Middle; Middle = Smallest; Smallest = Swap;
      if (Middle > Largest) { const float SwapAgain = Largest; Largest = Middle; Middle = SwapAgain; } }
    const float Weighted = static_cast<float>(static_cast<double>(Middle) / 4.0 + static_cast<double>(Smallest) / 8.0);
    return static_cast<float>(static_cast<double>(Largest) + Weighted + static_cast<double>(Weighted) / 2.0);
}
float FRedFactionOriginalAITargetScan::LatestActivity(float At7B0, float At7B4, float At7B8)
{ const float First = Maximum(At7B4, At7B0); return Maximum(First, At7B8); }
ERedFactionOriginalAITargetScanStatus FRedFactionOriginalAITargetScan::ShouldSeekReplacement(
    IRedFactionOriginalAITargetScanBackend& Backend, bool& Out, FString& OutError)
{
    FTape Tape; const auto Local = []() { return true; };
    const auto Missing = [&]() { OutError = Tape.Diagnostic.IsEmpty() ?
        TEXT("A native replacement-target predicate operand is unavailable.") : Tape.Diagnostic; return Tape.Status; };
    if (!Tape.Begin(Backend, Local)) return Missing();
    FReader Read{Tape, Backend, Local}; uint8 Byte = 0; int32 Mode = 0;
    if (!Read.Predicate(EPredicate::NonPlayerSentientOrRuntimeEnabled, Tape.Owner, 0, Byte)) return Missing();
    if (!Byte)
    { if (!Read.Int(Tape.Owner, EInt::NumericMode520, Mode)) return Missing();
      if (Mode != 15) { Out = false; OutError.Reset(); return EStatus::Ready; } }
    FRedFactionOriginalAITargetKey Target = 0, Resolved = 0; int32 OwnerCode = 0;
    if (!Read.Target(Tape.Owner, Target) || !Read.Resolve(Target, Resolved) ||
        !Read.Int(Tape.Owner, EInt::Friendliness1F8, OwnerCode)) return Missing();
    bool Value = false;
    if (OwnerCode == 1)
    { if (!Resolved) { int32 Count = 0; if (!Read.Count(Tape.Owner, Count)) return Missing(); Value = Count > 0; } }
    else if (!Target || !Resolved) Value = true;
    else
    { float Health = 0.0f; if (!Read.Float(Resolved, EFloat::Health34, Health)) return Missing();
      if (Health <= 0.0f) Value = true; //unordered health continues
      else { int32 TargetCode = 0; if (!Read.Int(Resolved, EInt::Friendliness1F8, TargetCode)) return Missing();
        if (TargetCode == OwnerCode) Value = true;
        else { if (!Read.Int(Tape.Owner, EInt::NumericMode520, Mode)) return Missing(); Value = Mode != 3; } } }
    if (!Tape.Check(Backend, Local)) return Missing();
    Out = Value; OutError.Reset(); return EStatus::Ready;
}
void FRedFactionOriginalAITargetScan::Retire() { Pending.Reset(); }
FRedFactionOriginalAITargetScanResult FRedFactionOriginalAITargetScan::Begin(
    IRedFactionOriginalAITargetScanBackend& Backend, float Threshold)
{ Pending = MakeShared<FRedFactionOriginalAITargetScanFrame>(); Pending->Threshold = Threshold; return Continue(Backend); }
FRedFactionOriginalAITargetScanResult FRedFactionOriginalAITargetScan::Continue(IRedFactionOriginalAITargetScanBackend& Backend)
{
    const auto Held = Pending;
    FRedFactionOriginalAITargetScanResult Missing;
    if (!Held) { Missing.Diagnostic = TEXT("There is no retained native target scan."); return Missing; }
    auto& F = *Held; auto& Tape = F.Tape;
    const auto Local = [&]() { return Pending.Get() == Held.Get(); };
    const auto Yield = [&]()
    { auto Result = F.Result; Result.Status = Tape.Status; Result.Diagnostic = Tape.Diagnostic.IsEmpty() ? TEXT("A native target-scan operand is unavailable.") : Tape.Diagnostic; return Result; };
    if (Tape.bBusy) { Missing.Diagnostic = TEXT("The same native target scan is already executing."); return Missing; }
    TGuardValue<bool> Busy(Tape.bBusy, true);
    if (!Tape.Begin(Backend, Local)) return Yield();
    if (F.bComplete) return F.Result;
    FReader Read{Tape, Backend, Local};
    FRedFactionOriginalAITargetKey Candidate = 0, Best = 0; float BestScore = F.Threshold; bool SeenWeightedPlayer = false;
    if (!Read.First(Candidate)) return Yield();
    while (Candidate)
    {
        //The native active ring includes dead/inactive entries; filtering is
        //in this exact order, never prefiltered by the host roster provider.
        if (Candidate != Tape.Owner)
        {
            float Multiplier = 1.0f; bool WeightedPlayer = false; uint8 Byte = 0; int32 Value = 0;
            bool Admit = true;
            if (!Read.Predicate(EPredicate::PlayerAssociated, Candidate, 0, Byte)) return Yield();
            if (Byte == 1)
            {
                if (!Read.Global(EGlobal::IgnorePlayer6663D0, Value)) return Yield();
                if (Value == 1) Admit = false;
                if (Admit)
                {
                    int32 MP = 0, Split = 0;
                    if (!Read.Global(EGlobal::Multiplayer, MP) || !Read.Global(EGlobal::SplitScreen, Split)) return Yield();
                    if (MP || Split)
                    { int32 Difficulty = 0; if (!Read.Global(EGlobal::Difficulty6612A4, Difficulty)) return Yield();
                      Multiplier = static_cast<float>(1.0 - static_cast<double>(Difficulty) / 5.0); WeightedPlayer = true; }
                }
            }
            if (Admit) { if (!Read.Predicate(EPredicate::Dead, Candidate, 0, Byte)) return Yield(); Admit = Byte != 1; }
            if (Admit) { if (!Read.Int(Candidate, EInt::CommonFlags7C, Value)) return Yield(); Admit = (uint32(Value) & 2u) == 0; }
            if (Admit) { if (!Read.Int(Candidate, EInt::NumericMode520, Value)) return Yield(); Admit = Value != 1; }
            if (Admit)
            {
                int32 OwnerCode = 0, CandidateCode = 0;
                if (!Read.Int(Tape.Owner, EInt::Friendliness1F8, OwnerCode) || !Read.Int(Candidate, EInt::Friendliness1F8, CandidateCode)) return Yield();
                if (OwnerCode < 0 || OwnerCode >= 4 || CandidateCode < 0 || CandidateCode >= 4)
                { Tape.Status = EStatus::Unsupported; Tape.Diagnostic = TEXT("The native friendliness matrix index is outside its proven four-code storage."); return Yield(); }
                static constexpr uint8 Matrix[16] = {0,0,1,1, 0,0,0,0, 1,0,0,1, 1,1,1,1};
                Admit = Matrix[OwnerCode * 4 + CandidateCode] != 0;
                //401180 increments its index even after erasing stale entries;
                //adjacent stale entries are intentionally not all compacted.
                for (int32 Index = 0; !Admit; ++Index)
                {
                    int32 Count = 0; if (!Read.Count(Tape.Owner, Count)) return Yield(); if (Index >= Count) break;
                    FRedFactionOriginalAITargetKey Entry = 0, Resolved = 0;
                    if (!Read.Entry(Tape.Owner, Index, Entry) || !Read.Resolve(Entry, Resolved)) return Yield();
                    if (!Resolved) { if (!Read.Erase(Tape.Owner, Index)) return Yield(); }
                    else if (Resolved == Candidate) Admit = true;
                    if (Index == MAX_int32) { Tape.Status = EStatus::Unsupported; return Yield(); }
                }
            }
            if (Admit) { if (!Read.Predicate(EPredicate::Inactive, Candidate, 0, Byte)) return Yield(); Admit = Byte != 1; }
            float Score = 0.0f;
            if (Admit)
            {
                FVector3f OwnerPosition, CandidatePosition;
                if (!Read.Vector(Tape.Owner, EVector::Common3C, OwnerPosition) || !Read.Vector(Candidate, EVector::Common3C, CandidatePosition)) return Yield();
                Score = static_cast<float>(static_cast<double>(FastDistance(OwnerPosition, CandidatePosition)) * Multiplier);
                //4022A3/JP: unordered threshold comparison also admits, unlike
                //the final strictly ordered best comparison below.
                Admit = !(Score >= F.Threshold);
            }
            if (Admit)
            {
                if (!Read.Int(Candidate, EInt::Flags7D0, Value)) return Yield();
                if ((uint32(Value) & 0x10000u) != 0)
                {
                    if (!Read.Int(Candidate, EInt::CarriedHandle75C, Value)) return Yield();
                    if (Value == -1)
                    {
                        //This is the source-bound shared alarm byte, not the
                        //undercover byte or an inferred no-alarm default.
                        int32 Alarm = 0;
                        if (!Read.Global(EGlobal::AlarmActive, Alarm)) return Yield();
                        if (!Alarm)
                        {
                            int32 Elapsed = 0; if (!Read.Elapsed(Candidate, Elapsed)) return Yield();
                            if (Elapsed > 1000)
                            {
                                if (!Read.Predicate(EPredicate::Holstered, Candidate, 0, Byte)) return Yield();
                                if (Byte == 1)
                                {
                                    bool Tracked = false;
                                    if (!Read.Predicate(EPredicate::PlayerAssociated, Candidate, 0, Byte)) return Yield();
                                    if (Byte)
                                    {
                                        FRedFactionOriginalAITargetKey Peer = 0; if (!Read.First(Peer)) return Yield();
                                        while (Peer)
                                        {
                                            if (Peer != Tape.Owner && Peer != Candidate)
                                            {
                                                if (!Read.Predicate(EPredicate::Inactive, Peer, 0, Byte)) return Yield();
                                                if (Byte != 1)
                                                { FRedFactionOriginalAITargetKey Target = 0; if (!Read.Target(Peer, Target)) return Yield();
                                                  if (Target == Candidate) { if (!Read.Int(Peer, EInt::NumericMode520, Value)) return Yield(); if (Value == 3) { Tracked = true; break; } } }
                                            }
                                            if (!Read.Next(Peer, Peer)) return Yield();
                                        }
                                    }
                                    if (!Tracked && Score > 4.0f) Admit = false;
                                }
                            }
                        }
                    }
                }
            }
            if (Admit)
            {
                if (!Read.Int(Tape.Owner, EInt::Flags7D0, Value)) return Yield();
                if ((uint32(Value) & 0x80u) != 0)
                { if (!Read.Predicate(EPredicate::PlayerAssociated, Candidate, 0, Byte)) return Yield(); Admit = Byte != 0; }
            }
            if (Admit)
            {
                if (!Read.Int(Tape.Owner, EInt::NumericMode520, Value)) return Yield();
                if (Value == 11)
                { float A = 0, B = 0, C = 0, Seconds = 0;
                  if (!Read.Float(Candidate, EFloat::Activity7B0, A) || !Read.Float(Candidate, EFloat::Activity7B4, B) || !Read.Float(Candidate, EFloat::Activity7B8, C) || !Read.Seconds(Seconds)) return Yield();
                  Admit = !(static_cast<double>(Seconds) - LatestActivity(A, B, C) > 0.2); }
            }
            if (Admit)
            {
                if (!Read.Int(Tape.Owner, EInt::Flags7D0, Value)) return Yield();
                if ((uint32(Value) & 0x20000u) == 0)
                { if (!Read.Predicate(EPredicate::Facing, Tape.Owner, Candidate, Byte)) return Yield(); Admit = Byte != 0; }
                if (Admit)
                {
                    if (!Read.Flags(0x20000u, 0)) return Yield();
                    if (!Read.Int(Tape.Owner, EInt::Flags7D0, Value)) return Yield();
                    FVector3f Origin, Destination;
                    if (!Read.Vector(Tape.Owner, (uint32(Value) & 0x40000u) ? EVector::Reference7D4 : EVector::Common3C, Origin)) return Yield();
                    if (!Read.Flags((uint32(Value) & 0x40000u) ? 0x40000u : 0u, (uint32(Value) & 0x40000u) ? 0u : 0x40000u)) return Yield();
                    if (!Read.Vector(Candidate, EVector::Reference7D4, Destination) || !Read.Geometry(Origin, Destination, Byte)) return Yield();
                    if (!Byte && Score < BestScore)
                    { BestScore = Score; Best = Candidate; if (WeightedPlayer) SeenWeightedPlayer = true; }
                }
            }
        }
        //Not a saved-next snapshot: newly appended native entities are visible.
        if (!Read.Next(Candidate, Candidate)) return Yield();
    }
    int32 Split = 0; if (!Read.Global(EGlobal::SplitScreen, Split)) return Yield();
    if (Split && !SeenWeightedPlayer)
    { FRedFactionOriginalAITargetKey Retained = 0; if (!Read.Target(Tape.Owner, Retained)) return Yield();
      if (Retained) { uint32 Draw = 0; if (!Read.Random(Draw)) return Yield(); if (Draw % 3u) Best = Retained; } }
    if (!Tape.Check(Backend, Local)) return Yield();
    F.Result.Status = EStatus::Ready; F.Result.bNativeResultKnown = true; F.Result.Target = Best;
    F.Result.BestScore = BestScore; F.Result.bEffectsComplete = true; F.bComplete = true;
    return F.Result;
}

struct FRedFactionOriginalAITargetCoordinatorFrame
{
    FTape Prefix, Speech, Tail;
    FRedFactionOriginalAITargetScan Scan;
    bool bBusy = false, bPrefixComplete = false, bScanStarted = false, bScanComplete = false;
    int32 RearmStartCursor = 0;
    bool bRearmComplete = false, bSpeechComplete = false, bTailComplete = false, bComplete = false;
    FRedFactionOriginalAITargetKey OldTarget = 0;
    FRedFactionOriginalAITargetScanResult Result;
};
void FRedFactionOriginalAITargetScanCoordinator::Retire() { Pending.Reset(); }
FRedFactionOriginalAITargetScanResult FRedFactionOriginalAITargetScanCoordinator::Begin(IRedFactionOriginalAITargetScanBackend& Backend)
{ Pending = MakeShared<FRedFactionOriginalAITargetCoordinatorFrame>(); return Continue(Backend); }
FRedFactionOriginalAITargetScanResult FRedFactionOriginalAITargetScanCoordinator::Continue(IRedFactionOriginalAITargetScanBackend& Backend)
{
    const auto Held = Pending; FRedFactionOriginalAITargetScanResult Missing;
    if (!Held) { Missing.Diagnostic = TEXT("There is no retained native scan coordinator."); return Missing; }
    auto& F = *Held; const auto Local = [&]() { return Pending.Get() == Held.Get(); };
    if (F.bBusy) { Missing.Diagnostic = TEXT("The same native scan coordinator is already executing."); return Missing; }
    TGuardValue<bool> Busy(F.bBusy, true);
    const auto Yield = [&](const FTape& Tape)
    { auto Result = F.Result; Result.Status = Tape.Status; Result.bEffectsComplete = false; Result.Diagnostic = Tape.Diagnostic.IsEmpty() ? TEXT("A native acquisition phase is unavailable.") : Tape.Diagnostic; return Result; };
    if (!F.Prefix.Begin(Backend, Local)) return Yield(F.Prefix);
    if (F.bComplete) return F.Result;
    FReader Prefix{F.Prefix, Backend, Local};
    if (!F.bPrefixComplete)
    {
        int32 Deadline = -1, Now = 0;
        if (!Prefix.Int(F.Prefix.Owner, EInt::ScanDeadlineAI2DC, Deadline) || !Prefix.Now(Now)) return Yield(F.Prefix);
        if (!FRedFactionNativeDeadline::Elapsed(Now, Deadline))
        { F.Result.Status = EStatus::Ready; F.Result.bEffectsComplete = true; F.bComplete = true; return F.Result; }
        float Range = 0;
        if (!Prefix.Target(F.Prefix.Owner, F.OldTarget) || !Prefix.Range(Range)) return Yield(F.Prefix);
        F.Result.BestScore = Maximum(Range, 100.0f); F.bPrefixComplete = true; F.RearmStartCursor = F.Prefix.Cursor;
    }
    F.Prefix.Cursor = F.RearmStartCursor;
    if (!F.bScanComplete)
    {
        const auto Scanned = F.bScanStarted ? F.Scan.Continue(Backend) : F.Scan.Begin(Backend, F.Result.BestScore);
        F.bScanStarted = true;
        if (!Local()) { Missing.Status = EStatus::OwnerChanged; return Missing; }
        if (!Scanned.bNativeResultKnown) return Scanned;
        F.Result = Scanned; F.bScanComplete = true;
    }
    //Prefix replay is only a value tape: the first rearm uses a fresh native
    //Now after the completed scan, independently of its initial elapsed test.
    if (!F.bRearmComplete)
    {
        int32 Milliseconds = 0, Now = 0;
        if (!Prefix.Global(EGlobal::CadenceMilliseconds, Milliseconds) || !Prefix.Now(Now)) return Yield(F.Prefix);
        FRedFactionOriginalAITargetActionRequest Request; Request.Action = EAction::WriteScanDeadlineAI2DC;
        Request.Value = FRedFactionNativeDeadline::Arm(Now, Milliseconds);
        if (!Prefix.Action(Request)) return Yield(F.Prefix);
        F.bRearmComplete = true;
    }
    if (!F.Result.Target)
    { F.Result.Status = EStatus::Ready; F.Result.bEffectsComplete = true; F.bComplete = true; return F.Result; }
    //Speech and target/reaction are separate retained phase tapes. A host audio
    //provider cannot erase independent known target/reaction work, and a later
    //retry cannot repeat a completed Foley RNG, voice call or target setter.
    F.Speech.Owner = F.Tail.Owner = F.Prefix.Owner;
    F.Speech.Token = F.Tail.Token = F.Prefix.Token;
    F.Speech.bCaptured = F.Tail.bCaptured = true;
    EStatus SpeechStatus = EStatus::Ready; FString SpeechDiagnostic;
    if (!F.bSpeechComplete)
    {
        const bool Started = F.Speech.Begin(Backend, Local);
        bool Ready = Started;
        FReader Speech{F.Speech, Backend, Local};
        int32 Mode = 0, Friend = 0, Alarm = -1, Event = -1;
        if (Ready) Ready = Speech.Int(F.Speech.Owner, EInt::NumericMode520, Mode);
        bool DoSpeech = Mode == 2;
        if (Ready && Mode == 4) { Ready = Speech.Int(F.Speech.Owner, EInt::Friendliness1F8, Friend); DoSpeech = Friend == 0; }
        if (Ready && DoSpeech)
        {
            if (F.OldTarget != F.Result.Target)
            {
                Ready = Speech.Int(F.Speech.Owner, EInt::AlarmEventHandleAI4CC, Alarm);
                if (Ready && Alarm != -1) Ready = Speech.Int(F.Speech.Owner, EInt::ClassAcquireFoley168, Event);
            }
            const bool Override = Alarm != -1 && Event >= 0;
            if (Ready && Override)
            {
                FRedFactionOriginalAITargetActionRequest Request; Request.Value = Event;
                Request.Action = EAction::ChooseFoleyAndDiscard; Ready = Speech.Action(Request);
                if (Ready) { Request.Action = EAction::ReplaceVoice; Ready = Speech.Action(Request); }
                if (Ready) { Request.Action = EAction::PropagateStimulus; Request.Target = F.Result.Target;
                    Ready = Speech.Vector(F.Speech.Owner, EVector::Common3C, Request.Position) && Speech.Action(Request); }
                float Duration = 0; int32 Delay = 0, Now = 0;
                if (Ready) Ready = Speech.Duration(Event, Duration);
                if (Ready && !DurationMilliseconds(Duration, Delay)) { F.Speech.Status = EStatus::Unsupported; F.Speech.Diagnostic = TEXT("The native acquisition sound duration exceeds its signed conversion domain."); Ready = false; }
                if (Ready) Ready = Speech.Now(Now);
                if (Ready) { Request.Action = EAction::WriteOverrideSpeechDeadlineAI4A4; Request.Target = 0;
                    Request.Value = FRedFactionNativeDeadline::Arm(Now, Delay); Ready = Speech.Action(Request); }
            }
            else if (Ready)
            { FRedFactionOriginalAITargetActionRequest Request; Request.Action = EAction::AcquisitionSpeech404900; Request.Target = F.Result.Target; Ready = Speech.Action(Request); }
        }
        if (Ready) F.bSpeechComplete = true;
        else { SpeechStatus = F.Speech.Status; SpeechDiagnostic = F.Speech.Diagnostic; }
        if (SpeechStatus == EStatus::OwnerChanged || !Local()) return Yield(F.Speech);
    }
    if (!F.bTailComplete)
    {
        if (!F.Tail.Begin(Backend, Local)) return Yield(F.Tail);
        FReader Tail{F.Tail, Backend, Local};
        FRedFactionOriginalAITargetActionRequest Request; Request.Action = EAction::SetTarget40BA80; Request.Target = F.Result.Target;
        if (!Tail.Action(Request)) return Yield(F.Tail);
        Request.Action = EAction::React40B2D0;
        if (!Tail.Action(Request)) return Yield(F.Tail);
        F.bTailComplete = true;
    }
    if (!F.Prefix.Check(Backend, Local)) return Yield(F.Prefix);
    if (!F.bSpeechComplete)
    { F.Result.Status = SpeechStatus; F.Result.bEffectsComplete = false;
      F.Result.Diagnostic = SpeechDiagnostic.IsEmpty() ? TEXT("The native target result is committed; acquisition speech effects remain unavailable.") : SpeechDiagnostic; return F.Result; }
    F.Result.Status = EStatus::Ready; F.Result.bEffectsComplete = true; F.Result.Diagnostic.Reset(); F.bComplete = true;
    return F.Result;
}
