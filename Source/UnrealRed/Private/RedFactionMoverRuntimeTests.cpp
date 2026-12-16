#include "RedFactionMoverRuntime.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
    FRedFactionLevelMovingGroup MakeMover(int32 Mode = 1, bool bRotating = false)
    {
        FRedFactionLevelMovingGroup Group;
        Group.RawMovementMode = Mode; Group.RawBehaviorBooleans = {0, uint8(bRotating), 0, 0, 0, 0};
        for (int32 I = 0; I < (bRotating ? 1 : 2); ++I)
        {
            auto& Key = Group.Keys.AddDefaulted_GetRef(); Key.Transform.ObjectUid = 101 + I;
            Key.Transform.RawPosition = FVector(10 * I, 0, 0);
            Key.Transform.RawBasis = {0,0,1,1,0,0,0,1,0};
            Key.RawFloatParameters = {0,1,2,0,0}; Key.RawIntegerParameters = {-1,-1,-1}; Key.RawRotationDegrees = 90;
        }
        return Group;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverLinearRuntimeTest,
    "UnrealRed.Mission.MoverLinearRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverLinearRuntimeTest::RunTest(const FString& Parameters)
{
    FRedFactionMoverRuntime State; FString Error; TArray<FRedFactionMoverEffect> Effects;
    auto Group = MakeMover(); Group.Keys[1].RawIntegerParameters[0] = 500;
    Group.Keys[0].RawIntegerParameters[1] = 600; Group.Keys[1].RawIntegerParameters[1] = 601;
    TestTrue(TEXT("Valid linear mover initializes"), State.Initialize(Group, Error));
    State.AppendInitialEffects(Effects);
    TestTrue(TEXT("First-key linked pickup starts disabled"), Effects.ContainsByPredicate([](const auto& E) { return E.Kind == ERedFactionMoverEffect::SetLinkedPickupEnabled && E.Uid == 600 && !E.bForward; }));
    TestTrue(TEXT("Activation starts first segment"), State.Activate(700, Effects));
    State.Step({0.5f,500}, Effects);
    TestTrue(TEXT("Half-duration reaches middle in RF units"), State.RawPosition.Equals(FVector3f(5,0,0), 0.0001f));
    const float Elapsed = State.ElapsedSeconds;
    State.Activate(800, Effects);
    TestEqual(TEXT("Repeated activation does not restart segment"), State.ElapsedSeconds, Elapsed);
    TestEqual(TEXT("Repeated activation retains original trigger context"), State.TriggerUid, int64(700));
    State.Step({0.5f,1000}, Effects);
    TestTrue(TEXT("New distance snaps pose to endpoint"), State.RawPosition.Equals(FVector3f(10,0,0), 0.0001f));
    TestTrue(TEXT("RF defers arrival state transition until prior distance reaches endpoint"), State.IsActive());
    TestFalse(TEXT("Arrival event has not fired on the snap frame"), Effects.ContainsByPredicate([](const auto& E) { return E.Kind == ERedFactionMoverEffect::ActivateKeyEvent; }));
    State.Step({0.01f,1010}, Effects);
    TestFalse(TEXT("Mode1 stops at terminal"), State.IsActive());
    TestTrue(TEXT("Forward arrival enables the FIRST key's linked pickup"), Effects.ContainsByPredicate([](const auto& E) { return E.Kind == ERedFactionMoverEffect::SetLinkedPickupEnabled && E.Uid == 600 && E.bForward; }));
    TestFalse(TEXT("Later keys do not replace the linked-pickup registry"), Effects.ContainsByPredicate([](const auto& E) { return E.Kind == ERedFactionMoverEffect::SetLinkedPickupEnabled && E.Uid == 601; }));
    TestEqual(TEXT("Endpoint key event emitted once"), Effects.FilterByPredicate([](const auto& E) { return E.Kind == ERedFactionMoverEffect::ActivateKeyEvent && E.Uid == 500; }).Num(), 1);
    TestFalse(TEXT("Endpoint reverses next activation direction"), (State.Flags & 0x2000) != 0);
    State.Activate(701, Effects); State.Step({1.0f,2010}, Effects);
    TestTrue(TEXT("Reverse uses destination's backward travel parameter"), State.RawPosition.Equals(FVector3f(5,0,0), 0.0001f));
    State.Step({1.0f,3010, true}, Effects);
    TestTrue(TEXT("World pause preserves pose"), State.RawPosition.Equals(FVector3f(5,0,0), 0.0001f));
    TestEqual(TEXT("World pause preserves elapsed movement"), State.ElapsedSeconds, 1.0f);

    for (int32 Mode = 2; Mode <= 5; ++Mode)
    {
        Group = MakeMover(Mode); State.Initialize(Group, Error); Effects.Reset(); State.Activate(-1, Effects);
        State.Step({1,1000}, Effects); State.Step({0.01f,1010}, Effects);
        TestEqual(TEXT("Mode selects a return/wrap segment"), State.TargetKey, 0);
        TestEqual(TEXT("Modes2/4 return once; modes3/5 continue"), State.TerminalKey, (Mode == 2 || Mode == 4) ? 0 : INDEX_NONE);
        TestEqual(TEXT("Ping-pong modes reverse; wrap modes retain direction"), (State.Flags & 0x2000) != 0, Mode >= 4);
    }
    Group = MakeMover(); Group.RawBehaviorBooleans[3] = 1; Group.Keys[0].RawFloatParameters[1] = 2;
    State.Initialize(Group, Error); State.Activate(-1, Effects); State.Step({1,1000}, Effects);
    TestTrue(TEXT("Speed-mode parameter is RF units per second"), State.RawPosition.Equals(FVector3f(2,0,0), 0.0001f));
    Group.Keys[0].RawFloatParameters[1] = 0;
    State.Initialize(Group, Error); State.Activate(-1, Effects); State.Step({0.01f,10}, Effects);
    TestTrue(TEXT("Zero travel parameter snaps immediately"), State.RawPosition.Equals(FVector3f(10,0,0), 0.0001f));
    TestFalse(TEXT("Zero travel parameter completes terminal without infinity"), State.IsActive());
    TestTrue(TEXT("State remains finite"), FMath::IsFinite(State.Speed) && FMath::IsFinite(State.TravelledDistance));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverWaitAndDoorRuntimeTest,
    "UnrealRed.Mission.MoverWaitAndDoorRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverWaitAndDoorRuntimeTest::RunTest(const FString& Parameters)
{
    auto Group = MakeMover(2); Group.RawBehaviorBooleans[0] = 1;
    Group.Keys[1].RawFloatParameters[0] = 0.2504f; Group.Keys[1].RawIntegerParameters[0] = 900;
    FRedFactionMoverRuntime State; FString Error; TArray<FRedFactionMoverEffect> Effects;
    State.Initialize(Group, Error); State.Activate(700, Effects); State.Step({1,1000}, Effects); State.Step({0.01f,1010}, Effects);
    TestEqual(TEXT("Wait rounds to RF milliseconds"), State.WaitDeadlineMilliseconds, int64(1260));
    TestTrue(TEXT("Arrival retains active target during wait"), State.IsActive());
    const float Before = State.ElapsedSeconds;
    State.Step({0.1f,1110}, Effects);
    TestTrue(TEXT("Linear bookkeeping advances while deadline blocks pose"), State.ElapsedSeconds > Before);
    TestTrue(TEXT("Wait retains endpoint pose"), State.RawPosition.Equals(FVector3f(10,0,0), 0.0001f));
    State.Step({0.15f,1260,false,true,false}, Effects);
    TestEqual(TEXT("Occupied trigger rearms wait at expiry"), State.WaitDeadlineMilliseconds, int64(1510));
    State.Step({0.25f,1510,false,false,false}, Effects);
    TestEqual(TEXT("Unoccupied wait transitions to return segment"), State.TargetKey, 0);
    TestEqual(TEXT("RF arrival key event is revisited when wait expires"), Effects.FilterByPredicate([](const auto& E) { return E.Kind == ERedFactionMoverEffect::ActivateKeyEvent && E.Uid == 900; }).Num(), 2);
    State.Step({0.5f,2010,false,false,false}, Effects);
    const FVector3f BeforeReverse = State.RawPosition;
    State.Step({0.1f,2110,false,false,true}, Effects);
    TestEqual(TEXT("Closing occupied trigger reverses target"), State.TargetKey, 1);
    TestTrue(TEXT("Reversal preserves current physical position"), State.RawPosition.Equals(BeforeReverse));
    TestEqual(TEXT("Reversal resets speed"), State.Speed, 0.0f);
    TestEqual(TEXT("Reversal resets elapsed time"), State.ElapsedSeconds, 0.0f);

    Group = MakeMover(); Group.Keys[0].RawFloatParameters[3] = 2;
    State.Initialize(Group, Error); State.Activate(-1, Effects); State.Step({0.1f,100}, Effects);
    TestEqual(TEXT("Acceleration uses nominal speed divided by ramp time"), State.Speed, 0.5f);
    TestTrue(TEXT("Accelerated displacement follows updated speed"), State.RawPosition.Equals(FVector3f(0.05f,0,0), 0.0001f));
    Group.RawBehaviorBooleans[3] = 1; Group.Keys[0].RawFloatParameters[1] = 0.1f;
    State.Initialize(Group, Error); State.Activate(-1, Effects); State.Step({0.1f,100}, Effects);
    TestEqual(TEXT("Retail ordered clamp preserves the 0.4 lower branch even below nominal speed"), State.Speed, 0.4f);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverRotatingRuntimeTest,
    "UnrealRed.Mission.MoverRotatingRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverRotatingRuntimeTest::RunTest(const FString& Parameters)
{
    auto Group = MakeMover(1, true); FRedFactionMoverRuntime State; FString Error; TArray<FRedFactionMoverEffect> Effects;
    State.Initialize(Group, Error); State.Activate(500, Effects); State.Step({0.5f,500}, Effects);
    TestTrue(TEXT("RF rotation angle uses negative radians"), FMath::IsNearlyEqual(State.AngleRadians, -PI/4, 0.0001f));
    State.Step({0.5f,1000}, Effects);
    TestFalse(TEXT("Rotating mode1 stops on the reaching frame"), State.IsActive());
    TestTrue(TEXT("Rotation snaps exact endpoint"), FMath::IsNearlyEqual(State.AngleRadians, -PI/2, 0.0001f));
    State.Activate(500, Effects); State.Step({1,2000}, Effects);
    TestTrue(TEXT("Reverse rotation uses backward duration"), FMath::IsNearlyEqual(State.AngleRadians, -PI/4, 0.0001f));
    State.Step({1,3000}, Effects); TestFalse(TEXT("Reverse rotation stops at zero"), State.IsActive());
    TestEqual(TEXT("Reverse endpoint is exactly zero"), State.AngleRadians, 0.0f);

    Group = MakeMover(5, true); State.Initialize(Group, Error); State.Activate(-1, Effects);
    State.Step({0.75f,750}, Effects); State.Step({0.75f,1500}, Effects);
    TestEqual(TEXT("Continuous rotation subtracts one duration at strict overflow"), State.ElapsedSeconds, 0.5f);
    TestTrue(TEXT("Continuous rotation keeps accumulated angle"), FMath::IsNearlyEqual(State.AngleRadians, -3*PI/4, 0.0001f));
    TestTrue(TEXT("Continuous rotation retains active owner"), State.IsActive());
    Group = MakeMover(2, true); Group.Keys[0].RawFloatParameters[0] = 1;
    State.Initialize(Group, Error); State.Activate(-1, Effects); State.Step({1,1000}, Effects);
    const float Elapsed = State.ElapsedSeconds;
    State.Step({0.5f,1500}, Effects);
    TestEqual(TEXT("Rotating wait freezes elapsed timing before update"), State.ElapsedSeconds, Elapsed);
    State.Step({0.5f,2000}, Effects);
    TestEqual(TEXT("Rotating return-once installs terminal zero"), State.TerminalKey, 0);
    TestFalse(TEXT("Rotating return-once selects backward direction"), (State.Flags & 0x2000) != 0);
    Group.Keys[0].RawFloatParameters[3] = 1; Group.Keys[0].RawFloatParameters[0] = 0;
    State.Initialize(Group, Error); State.Activate(-1, Effects); State.Step({0.5f,500}, Effects);
    TestTrue(TEXT("Ramp scales angular increment rather than lerping elapsed angle"), FMath::IsNearlyEqual(State.AngleRadians, -PI/8, 0.0001f));
    auto Invalid = Group; Invalid.Keys[0].RawFloatParameters.Reset();
    TestFalse(TEXT("Incomplete imported keys cannot become live state"), State.Initialize(Invalid, Error));
    TestFalse(TEXT("Failed replacement leaves no live state"), State.IsInitialized());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverCompositionRuntimeTest,
    "UnrealRed.Mission.MoverCompositionRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverCompositionRuntimeTest::RunTest(const FString& Parameters)
{
    FRedFactionMoverRuntime Translation, Rotation, Rotation2; FString Error;
    auto Linear = MakeMover(); Linear.InitialKeyIndex = 1;
    TestTrue(TEXT("Initial selected key initializes the linear offset"), Translation.Initialize(Linear, Error));
    auto Rotor = MakeMover(1, true); Rotation.Initialize(Rotor, Error); Rotation.AngleRadians = -PI/2;
    const FTransform Base(FQuat::Identity, FVector(300,0,0)); FTransform Pose;
    TestTrue(TEXT("Ordered rotation and translation contributors compose"), FRedFactionMoverRuntime::ComposeChildPose(Base, {&Rotation, &Translation}, Pose, Error));
    TestTrue(TEXT("Linear offset is added to rotation about authored pivot"), Pose.GetLocation().Equals(FVector(1000,300,0), 0.001));
    FTransform ReverseOrder;
    FRedFactionMoverRuntime::ComposeChildPose(Base, {&Translation, &Rotation}, ReverseOrder, Error);
    TestTrue(TEXT("Rotation does not rotate a preceding linear contributor's offset"), ReverseOrder.GetLocation().Equals(Pose.GetLocation(), 0.001));
    FRedFactionMoverRuntime::ComposeChildPose(Base, {&Translation, &Translation}, Pose, Error);
    TestTrue(TEXT("Repeated authored edges remain repeated contributions"), Pose.GetLocation().Equals(FVector(2300,0,0), 0.001));
    Rotation2.Initialize(Rotor, Error); Rotation2.AngleRadians = -PI/4;
    FRedFactionMoverRuntime::ComposeChildPose(Base, {&Rotation, &Rotation2}, Pose, Error);
    TestTrue(TEXT("Last rotor owns orientation from saved base"), Pose.GetRotation().Equals(FQuat(FVector::UpVector, PI/4), 0.001));
    const FVector Expected = FVector(0,300,0) + FVector(300/FMath::Sqrt(2.0)-300,300/FMath::Sqrt(2.0),0);
    TestTrue(TEXT("Multiple rotors add their independent authored-pose offsets"), Pose.GetLocation().Equals(Expected, 0.001));
    FRedFactionMoverRuntime Invalid;
    TestFalse(TEXT("Invalid contributor cannot produce a partial pose"), FRedFactionMoverRuntime::ComposeChildPose(Base, {&Translation,&Invalid}, Pose, Error));
    TestTrue(TEXT("Rejected composition retains base output"), Pose.Equals(Base));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverEventOperationsTest,
    "UnrealRed.Mission.MoverEventOperations", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverEventOperationsTest::RunTest(const FString& Parameters)
{
    FString Error; FRedFactionMoverRuntime State; TArray<FRedFactionMoverEffect> Effects;
    TestFalse(TEXT("Uninitialized operation rejected"),State.ReverseForEvent(true));
    auto Group = MakeMover(); State.Initialize(Group,Error);
    State.ReverseForEvent(true); TestFalse(TEXT("Reverse does not start idle mover"),State.IsActive());
    State.Activate(77,Effects); State.Step({0.25f,250},Effects);
    const auto Position = State.RawPosition; const int32 EffectCount = Effects.Num();
    State.ReverseForEvent(false); TestEqual(TEXT("Opposite selected direction is unchanged"),State.TargetKey,1);
    State.ReverseForEvent(true);
    TestEqual(TEXT("Matching direction swaps source"),State.CurrentKey,1);
    TestEqual(TEXT("Matching direction swaps target"),State.TargetKey,0);
    TestEqual(TEXT("Reverse complements travelled distance"),State.TravelledDistance,7.5f);
    TestEqual(TEXT("Reverse clears segment elapsed"),State.ElapsedSeconds,0.0f);
    TestEqual(TEXT("Reverse clears speed"),State.Speed,0.0f);
    TestEqual(TEXT("Reverse retains terminal key"),State.TerminalKey,1);
    TestEqual(TEXT("Reverse retains trigger"),State.TriggerUid,int64(77));
    TestTrue(TEXT("Reverse does not teleport"),State.RawPosition.Equals(Position));
    State.ReverseForEvent(true); TestEqual(TEXT("Repeated direction request does not flip twice"),State.TargetKey,0);
    State.Flags |= 1; State.ReverseForEvent(false);
    TestEqual(TEXT("Waiting excludes reversal"),State.TargetKey,0); State.Flags &= ~1u;
    State.Step({0.1f,350},Effects); const float Elapsed=State.ElapsedSeconds,Speed=State.Speed,Travel=State.TravelledDistance;
    State.SetPausedForEvent(true); State.Step({0.5f,850},Effects);
    TestEqual(TEXT("Linear pause retains elapsed"),State.ElapsedSeconds,Elapsed);
    TestEqual(TEXT("Linear pause retains speed"),State.Speed,Speed);
    TestEqual(TEXT("Linear pause retains travel"),State.TravelledDistance,Travel);
    State.SetPausedForEvent(false); State.Step({0.1f,950},Effects);
    TestTrue(TEXT("Resume continues segment"),State.ElapsedSeconds>Elapsed);
    TestEqual(TEXT("Control requests emit no invented audio"),Effects.Num(),EffectCount);
    State.Initialize(Group,Error);
    TestTrue(TEXT("Modify applies to linear mover too"),State.ModifyTravelTimesForEvent(true,25));
    TestEqual(TEXT("Increase reduces first forward time"),State.GetSource().Keys[0].RawFloatParameters[1],0.75f);
    TestEqual(TEXT("Increase reduces first backward time"),State.GetSource().Keys[0].RawFloatParameters[2],1.5f);
    TestEqual(TEXT("Other key untouched"),State.GetSource().Keys[1].RawFloatParameters[1],1.0f);
    State.ModifyTravelTimesForEvent(true,25);
    TestEqual(TEXT("Duplicate modifications compound"),State.GetSource().Keys[0].RawFloatParameters[1],0.5625f);
    State.ModifyTravelTimesForEvent(false,100);
    TestEqual(TEXT("Fallback operation increases duration"),State.GetSource().Keys[0].RawFloatParameters[1],1.125f);
    State.ModifyTravelTimesForEvent(true,150);
    TestEqual(TEXT("RF does not clamp over-100 percentage"),State.GetSource().Keys[0].RawFloatParameters[1],-0.5625f);
    Group=MakeMover(5,true); State.Initialize(Group,Error); Effects.Reset(); State.Activate(77,Effects);
    State.SetPausedForEvent(true); State.Step({0.1f,100},Effects);
    TestTrue(TEXT("Retail rotating updater ignores pause bit"),State.AngleRadians!=0 && State.ElapsedSeconds>0);
    const float Angle=State.AngleRadians; State.ReverseForEvent(true);
    TestFalse(TEXT("Rotating mover is not excluded from reversal"),(State.Flags&0x2000)!=0);
    TestEqual(TEXT("Reversal retains current angle"),State.AngleRadians,Angle);
    State.ModifyTravelTimesForEvent(true,50);
    TestEqual(TEXT("Modify retains segment elapsed after reversal"),State.ElapsedSeconds,0.0f);
    TestEqual(TEXT("Rotator modified runtime time"),State.GetSource().Keys[0].RawFloatParameters[1],0.5f);
    return !HasAnyErrors();
}
#endif
