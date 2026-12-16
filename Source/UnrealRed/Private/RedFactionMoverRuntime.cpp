#include "RedFactionMoverRuntime.h"

namespace
{
    constexpr uint32 Waiting = 1, Door = 2, Rotating = 4, RampUp = 0x10, RampDown = 0x20,
        HasRamps = 0x40, Paused = 0x80, SpeedParameter = 0x400, ForwardDirectionMask = 0x2000;
    // RF 0x40D620 is an ordered branch, including when upper < lower.
    float RetailClamp(float Value, float Lower, float Upper)
    {
        if (Value < Lower) return Lower;
        return Value > Upper ? Upper : Value;
    }
    FVector3f Position(const FRedFactionMovingGroupKey& Key) { return FVector3f(Key.Transform.RawPosition); }
    float Angle(const FRedFactionMovingGroupKey& Key) { return -(Key.RawRotationDegrees * PI / 180.0f); }
}

bool FRedFactionMoverRuntime::Initialize(const FRedFactionLevelMovingGroup& Group, FString& OutError)
{
    *this = FRedFactionMoverRuntime();
    if (Group.Keys.IsEmpty() || Group.RawBehaviorBooleans.Num() != 6 || Group.GetMovementMode() < 1 ||
        (!Group.IsRotating() && !Group.Keys.IsValidIndex(Group.InitialKeyIndex)))
    {
        OutError = TEXT("Mover requires a complete key list, behavior flags and valid initial index/mode."); return false;
    }
    for (const auto& Key : Group.Keys)
    {
        if (Key.RawFloatParameters.Num() != 5 || Key.RawIntegerParameters.Num() != 3 ||
            Key.Transform.RawPosition.ContainsNaN() || Key.Transform.RawBasis.Num() != 9 || !FMath::IsFinite(Key.RawRotationDegrees))
        {
            OutError = TEXT("Mover key record is incomplete or nonfinite."); return false;
        }
        for (float Value : Key.RawFloatParameters) if (!FMath::IsFinite(Value)) { OutError = TEXT("Nonfinite mover parameter."); return false; }
        for (float Value : Key.Transform.RawBasis) if (!FMath::IsFinite(Value)) { OutError = TEXT("Nonfinite mover basis."); return false; }
    }
    Source = Group;
    Flags = Group.RawBehaviorBooleans[2] ? 0x100 : ForwardDirectionMask;
    if (Group.RawBehaviorBooleans[0]) Flags |= Door;
    if (Group.IsRotating()) Flags |= Rotating;
    if (Group.RawBehaviorBooleans[3]) Flags |= SpeedParameter;
    if (Group.RawBehaviorBooleans[4]) Flags |= 0x800;
    if (Group.RawBehaviorBooleans[5]) Flags |= 0x1000;
    if (Group.IsRotating() && (Group.Keys[0].RawFloatParameters[3] != 0 || Group.Keys[0].RawFloatParameters[4] != 0)) Flags |= HasRamps;
    CurrentKey = Group.IsRotating() ? 0 : Group.InitialKeyIndex;
    RawPosition = Position(Group.Keys[CurrentKey]);
    bInitialized = true; OutError.Reset(); return true;
}

void FRedFactionMoverRuntime::Emit(ERedFactionMoverEffect Kind, TArray<FRedFactionMoverEffect>& Effects, int64 Uid) const
{
    Effects.Add({Kind, Uid, (Flags & ForwardDirectionMask) != 0, TargetKey});
}

void FRedFactionMoverRuntime::AppendInitialEffects(TArray<FRedFactionMoverEffect>& Effects) const
{
    if (!bInitialized) return;
    for (int32 Index = 1; Index < 3; ++Index)
        if (Source.Keys[0].RawIntegerParameters[Index] != -1)
            Effects.Add({ERedFactionMoverEffect::SetLinkedPickupEnabled,
                static_cast<int64>(static_cast<uint32>(Source.Keys[0].RawIntegerParameters[Index])), false, TargetKey});
}

bool FRedFactionMoverRuntime::Activate(int64 InTriggerUid, TArray<FRedFactionMoverEffect>& Effects)
{
    if (!bInitialized || (!(Flags & Rotating) && Source.Keys.Num() < 2)) return false;
    if (IsActive()) return true;
    if (Flags & Rotating)
    {
        TargetKey = 0;
        if (Flags & HasRamps) { Flags = (Flags & ~RampDown) | RampUp; ElapsedSeconds = 0; }
    }
    else
    {
        TargetKey = CurrentKey + ((Flags & ForwardDirectionMask) ? 1 : -1);
        if (TargetKey >= Source.Keys.Num()) TargetKey = 0;
        if (TargetKey < 0) TargetKey = Source.Keys.Num() - 1;
        TerminalKey = Source.GetMovementMode() == 1 ? ((Flags & ForwardDirectionMask) ? Source.Keys.Num() - 1 : 0) : INDEX_NONE;
    }
    if (Source.GetMovementMode() == 1) Flags &= ~Waiting;
    TriggerUid = InTriggerUid;
    Emit(ERedFactionMoverEffect::DepartAudio, Effects);
    return true;
}

void FRedFactionMoverRuntime::ApplyNewLevelSolidBinding()
{
    // RF 0x48AC40 applies this once per resolved list1 solid, retaining duplicates.
    if (bInitialized && (Flags & Rotating) && !(Flags & (ForwardDirectionMask | 0x100)))
        Source.Keys[0].RawRotationDegrees *= -1.0f;
}

bool FRedFactionMoverRuntime::Stop()
{
    if (!bInitialized) return false;
    // RF 0x48ABB0: stop is not direction reversal. Its no-ramp helper
    // 0x48AC30 is empty; neither branch emits a sound-stop request.
    if (Flags & HasRamps) { Flags |= RampDown; RampSeconds = 0; }
    else TargetKey = INDEX_NONE;
    Speed = 0;
    return true;
}

bool FRedFactionMoverRuntime::ReverseForEvent(bool bReverseForwardDirection)
{
    if (!bInitialized) return false;
    // RF 0x501D60: idle/waiting movers and the opposite direction are no-ops.
    // There is no rotating-kind exclusion in the source handler.
    if (IsActive() && !(Flags & Waiting) && ((Flags & ForwardDirectionMask) != 0) == bReverseForwardDirection &&
        Source.Keys.IsValidIndex(CurrentKey) && Source.Keys.IsValidIndex(TargetKey)) ReverseLinear();
    return true;
}

bool FRedFactionMoverRuntime::SetPausedForEvent(bool bPaused)
{
    if (!bInitialized) return false;
    if (bPaused) Flags |= Paused;
    else Flags &= ~Paused;
    // RF's pause sound helper is empty; clocks, target and speed are retained.
    return true;
}

bool FRedFactionMoverRuntime::ModifyTravelTimesForEvent(bool bIncrease, float Percent)
{
    if (!bInitialized || !FMath::IsFinite(Percent)) return false;
    auto& Parameters = Source.Keys[0].RawFloatParameters;
    const double Ratio = static_cast<double>(Percent) / 100.0;
    const auto Adjust = [Ratio, bIncrease](float Value)
    { return static_cast<float>(bIncrease ? Value - Ratio * Value : Value + Ratio * Value); };
    const float Forward = Adjust(Parameters[1]), Backward = Adjust(Parameters[2]);
    if (!FMath::IsFinite(Forward) || !FMath::IsFinite(Backward)) return false;
    // "Increase" decreases both first-key times. Other strings take the plus
    // branch. RF does not clamp percentages or test the rotating flag here.
    Parameters[1] = Forward; Parameters[2] = Backward;
    return true;
}

void FRedFactionMoverRuntime::ArmWait(float Seconds, int64 NowMilliseconds)
{
    // Positive RF waits are quantized to nearest integer millisecond.
    const double Rounded = FMath::TruncToDouble(static_cast<double>(Seconds) * 1000.0 + 0.5);
    const int64 Duration = static_cast<int64>(FMath::Clamp(Rounded, 0.0, static_cast<double>(MAX_int32)));
    WaitDeadlineMilliseconds = NowMilliseconds > MAX_int64 - Duration ? MAX_int64 : NowMilliseconds + Duration;
}

void FRedFactionMoverRuntime::Arrive(const FRedFactionMovingGroupKey& Key, TArray<FRedFactionMoverEffect>& Effects)
{
    if (Key.RawIntegerParameters[0] != -1)
        Emit(ERedFactionMoverEffect::ActivateKeyEvent, Effects, static_cast<int64>(static_cast<uint32>(Key.RawIntegerParameters[0])));
    for (int32 Index = 1; Index < 3; ++Index)
        if (Source.Keys[0].RawIntegerParameters[Index] != -1)
            Emit(ERedFactionMoverEffect::SetLinkedPickupEnabled, Effects,
                static_cast<int64>(static_cast<uint32>(Source.Keys[0].RawIntegerParameters[Index])));
}

void FRedFactionMoverRuntime::Step(const FRedFactionMoverFrameContext& Context, TArray<FRedFactionMoverEffect>& Effects)
{
    if (!bInitialized || !IsActive() || Context.bWorldPaused || !FMath::IsFinite(Context.DeltaSeconds) || Context.DeltaSeconds <= 0) return;
    if (Flags & Rotating) StepRotating(Context, Effects);
    else if (!(Flags & Paused)) StepLinear(Context, Effects);
}

void FRedFactionMoverRuntime::ReverseLinear()
{
    const auto& Start = Source.Keys[CurrentKey]; const auto& End = Source.Keys[TargetKey];
    const float Parameter = (Flags & ForwardDirectionMask) ? Start.RawFloatParameters[1] : End.RawFloatParameters[2];
    const float Distance = FVector3f::Distance(Position(Start), Position(End));
    ElapsedSeconds = RetailClamp(0.0f, 0.0f, Parameter);
    TravelledDistance = RetailClamp(Distance - TravelledDistance, 0.0f, Distance);
    Flags ^= ForwardDirectionMask; Swap(CurrentKey, TargetKey); Speed = 0;
}

void FRedFactionMoverRuntime::StepLinear(const FRedFactionMoverFrameContext& Context, TArray<FRedFactionMoverEffect>& Effects)
{
    const auto& Start = Source.Keys[CurrentKey]; const auto& End = Source.Keys[TargetKey];
    const float Distance = FVector3f::Distance(Position(Start), Position(End));
    const float Parameter = (Flags & ForwardDirectionMask) ? Start.RawFloatParameters[1] : End.RawFloatParameters[2];
    // The zero-parameter branch snaps below; avoid generating infinity only to reset it.
    const float NominalSpeed = (Flags & SpeedParameter) ? Parameter : (Parameter == 0 ? 0 : Distance / Parameter);
    float Acceleration = 0;
    if (Start.RawFloatParameters[3] > 0 && Start.RawFloatParameters[3] >= ElapsedSeconds)
        Acceleration = NominalSpeed / Start.RawFloatParameters[3];
    if (Start.RawFloatParameters[4] > 0)
    {
        const float Deceleration = NominalSpeed / Start.RawFloatParameters[4];
        const float Boundary = Distance - Deceleration * 0.5f * Start.RawFloatParameters[4] * Start.RawFloatParameters[4];
        if (((Flags & ForwardDirectionMask) ? Boundary > 0 && Boundary <= TravelledDistance : TravelledDistance >= Boundary)) Acceleration = -Deceleration;
    }
    if (Acceleration == 0 && ElapsedSeconds == 0) Speed = NominalSpeed;
    else Speed = RetailClamp(Speed + Acceleration * Context.DeltaSeconds, 0.4f, NominalSpeed);
    ElapsedSeconds += Context.DeltaSeconds;
    const float PreviousDistance = TravelledDistance;
    TravelledDistance += Speed * Context.DeltaSeconds;
    // Linear bookkeeping advances even during a deadline wait in RF.
    if (Context.NowMilliseconds < WaitDeadlineMilliseconds) return;
    const int32 Mode = Source.GetMovementMode();
    if ((Flags & Waiting) && (Flags & Door) && (Flags & ForwardDirectionMask) && Mode != 1 && Context.bEndpointTriggerOccupied)
    {
        ArmWait(End.RawFloatParameters[0], Context.NowMilliseconds); return;
    }
    if (Parameter == 0 || (Flags & Waiting) || Distance <= PreviousDistance)
    {
        RawPosition = Position(End); Speed = 0; TravelledDistance = 0; CurrentKey = TargetKey;
        Arrive(End, Effects);
        if (!(Flags & Waiting) && End.RawFloatParameters[0] > 0)
        {
            ArmWait(End.RawFloatParameters[0], Context.NowMilliseconds); Flags |= Waiting;
            Emit(ERedFactionMoverEffect::StopAudio, Effects); return;
        }
        if (TerminalKey == TargetKey)
        {
            TargetKey = INDEX_NONE; ElapsedSeconds = 0;
            if (!(Flags & Waiting)) Emit(ERedFactionMoverEffect::StopAudio, Effects);
            if (CurrentKey == Source.Keys.Num() - 1) Flags &= ~ForwardDirectionMask;
            else if (CurrentKey == 0) Flags |= ForwardDirectionMask;
            return;
        }
        const bool bForward = (Flags & ForwardDirectionMask) != 0;
        TargetKey += bForward ? 1 : -1;
        if (TargetKey >= Source.Keys.Num() || TargetKey < 0)
        {
            const int32 Last = Source.Keys.Num() - 1;
            CurrentKey = bForward ? Last : 0;
            switch (Mode)
            {
                case 1: TargetKey = INDEX_NONE; Flags ^= ForwardDirectionMask; break;
                case 2: Flags ^= ForwardDirectionMask; TargetKey = bForward ? Last - 1 : 1; TerminalKey = bForward ? 0 : Last; break;
                case 3: Flags ^= ForwardDirectionMask; TargetKey = bForward ? Last - 1 : 1; break;
                case 4: TargetKey = bForward ? 0 : Last; TerminalKey = TargetKey; break;
                case 5: TargetKey = bForward ? 0 : Last; TerminalKey = INDEX_NONE; break;
            }
        }
        if (Flags & Waiting) { Emit(ERedFactionMoverEffect::DepartAudio, Effects); Flags &= ~Waiting; }
        ElapsedSeconds = 0; return;
    }
    if ((Flags & Door) && TargetKey == 0 && Mode != 1 && Context.bClosingTriggerOccupied)
    {
        ReverseLinear(); return;
    }
    if (TravelledDistance < Distance)
        RawPosition += (Position(End) - Position(Start)).GetSafeNormal() * (Speed * Context.DeltaSeconds);
    else RawPosition = Position(End);
}

void FRedFactionMoverRuntime::StepRotating(const FRedFactionMoverFrameContext& Context, TArray<FRedFactionMoverEffect>& Effects)
{
    if (Context.NowMilliseconds < WaitDeadlineMilliseconds) return;
    const auto& Key = Source.Keys[0]; const int32 Mode = Source.GetMovementMode();
    const float Duration = Key.RawFloatParameters[(Flags & ForwardDirectionMask) ? 1 : 2];
    ElapsedSeconds += Context.DeltaSeconds;
    if (Mode == 5 && Duration < ElapsedSeconds) ElapsedSeconds -= Duration;
    RampSeconds += Context.DeltaSeconds;
    float Multiplier = 1;
    if (Flags & RampUp)
    {
        Multiplier = Key.RawFloatParameters[3] == 0 ? 1 : RampSeconds / Key.RawFloatParameters[3];
        if (Multiplier >= 1) { Multiplier = 1; Flags &= ~RampUp; }
    }
    else if (Flags & RampDown)
    {
        Multiplier = Key.RawFloatParameters[4] == 0 ? 0 : 1 - RampSeconds / Key.RawFloatParameters[4];
        if (Multiplier <= 0) { Multiplier = 0; Flags &= ~RampDown; TargetKey = INDEX_NONE; RampSeconds = 0; }
    }
    if (Duration <= ElapsedSeconds)
    {
        Emit(ERedFactionMoverEffect::StopLoopAudio, Effects); Emit(ERedFactionMoverEffect::StopAudio, Effects);
        AngleRadians = (Flags & ForwardDirectionMask) ? Angle(Key) : 0;
        CurrentKey = TargetKey; Arrive(Key, Effects);
        if (!(Flags & Waiting) && (Flags & ForwardDirectionMask) && Key.RawFloatParameters[0] > 0)
        {
            ArmWait(Key.RawFloatParameters[0], Context.NowMilliseconds); Flags |= Waiting; return;
        }
        if (TerminalKey == TargetKey)
        {
            TargetKey = INDEX_NONE; ElapsedSeconds = 0; RampSeconds = 0; TerminalKey = INDEX_NONE; Flags ^= ForwardDirectionMask; return;
        }
        Flags ^= ForwardDirectionMask; CurrentKey = 0;
        switch (Mode)
        {
            case 1: TargetKey = INDEX_NONE; break;
            case 2: Flags &= ~ForwardDirectionMask; TargetKey = 0; TerminalKey = 0; break;
            case 3: Flags &= ~ForwardDirectionMask; TargetKey = 0; break;
            case 4: TargetKey = 0; TerminalKey = 0; break;
            case 5: TargetKey = 0; TerminalKey = INDEX_NONE; break;
        }
        if ((Flags & Waiting) && IsActive()) { Emit(ERedFactionMoverEffect::DepartAudio, Effects); Flags &= ~Waiting; }
        ElapsedSeconds = 0; RampSeconds = 0; return;
    }
    const float Rate = Duration == 0 ? 0 : Multiplier * Angle(Key) / Duration;
    if (Flags & ForwardDirectionMask)
    {
        AngleRadians += Rate * Context.DeltaSeconds;
        if (AngleRadians >= 2 * PI) AngleRadians -= 2 * PI;
    }
    else
    {
        AngleRadians -= Rate * Context.DeltaSeconds;
        if (AngleRadians <= -2 * PI) AngleRadians += 2 * PI;
    }
}


bool FRedFactionMoverRuntime::ComposeChildPose(const FTransform& AuthoredPose,
    const TArray<const FRedFactionMoverRuntime*>& Contributors, FTransform& OutPose, FString& OutError)
{
    OutPose = AuthoredPose;
    FVector Location = AuthoredPose.GetLocation(); FQuat Orientation = AuthoredPose.GetRotation();
    const auto Convert = [](const FVector& V) { return FVector(V.X, -V.Z, V.Y); };
    for (const auto* State : Contributors)
    {
        if (!State || !State->bInitialized)
        {
            OutError = TEXT("Child pose requires initialized mover contributors."); return false;
        }
        const auto& Key = State->Source.Keys[0];
        if (State->Flags & Rotating)
        {
            const auto& Basis = Key.Transform.RawBasis;
            const FVector Axis = Convert(FVector(Basis[6], Basis[7], Basis[8])).GetSafeNormal();
            if (Axis.IsNearlyZero() || !FMath::IsFinite(State->AngleRadians))
            {
                OutError = TEXT("Rotating mover has no finite axis/angle."); return false;
            }
            // 0x559BD0 applies the inverse bank rotation in its axis frame.
            const FQuat Rotation(Axis, -State->AngleRadians);
            const FVector Offset = AuthoredPose.GetLocation() - Convert(Key.Transform.RawPosition) * 100.0;
            Location += Rotation.RotateVector(Offset) - Offset;
            // RF rotates the saved base rows every time, rather than rotating
            // the preceding contributor's orientation or positional offset.
            Orientation = Rotation * AuthoredPose.GetRotation();
        }
        else
        {
            Location += Convert(FVector(State->RawPosition) - Key.Transform.RawPosition) * 100.0;
            if ((State->Flags & 0x800) && State->IsActive())
            {
                const FVector Direction = (State->Source.Keys[State->TargetKey].Transform.RawPosition -
                    State->Source.Keys[State->CurrentKey].Transform.RawPosition).GetSafeNormal();
                FVector Right;
                FVector Up;
                FVector ForwardAxis = Direction;
                if (FMath::Abs(Direction.X) >= 0.0001 || FMath::Abs(Direction.Z) >= 0.0001)
                {
                    Right = FVector(Direction.Z, 0, -Direction.X).GetSafeNormal();
                    Up = FVector::CrossProduct(Direction, Right);
                }
                else
                {
                    ForwardAxis = FVector(0, Direction.Y >= 0 ? 1 : -1, 0);
                    Right = FVector(1,0,0); Up = FVector(0,0,Direction.Y >= 0 ? -1 : 1);
                }
                const FVector AxisX = Convert(Right), AxisY = -Convert(ForwardAxis), AxisZ = Convert(Up);
                FMatrix Matrix = FMatrix::Identity; Matrix.SetAxes(&AxisX, &AxisY, &AxisZ);
                Orientation = FQuat(Matrix).GetNormalized();
            }
        }
    }
    if (Location.ContainsNaN() || Orientation.ContainsNaN()) { OutError = TEXT("Nonfinite composed mover pose."); return false; }
    OutPose = FTransform(Orientation.GetNormalized(), Location, AuthoredPose.GetScale3D());
    OutError.Reset(); return true;
}
