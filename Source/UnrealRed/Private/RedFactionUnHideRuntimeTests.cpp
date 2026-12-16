#include "RedFactionUnHideRuntime.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionUnHidePollingTest,
    "UnrealRed.Mission.UnHide.Polling", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionUnHidePollingTest::RunTest(const FString& Parameters)
{
    FRedFactionUnHideRuntime State;
    const TArray<int64> Links = {17, 23, 17, 0xF0123456LL};
    TArray<int64> Shown, Hidden;
    bool bBlock23 = true;
    auto TryShow = [&](int64 Uid)
    {
        if (Uid == 23 && bBlock23) return false;
        // Last UID is unresolved; RF skips it and does not retain the request.
        if (Uid != 0xF0123456LL) Shown.Add(Uid);
        return true;
    };
    auto Hide = [&](int64 Uid) { if (Uid != 0xF0123456LL) Hidden.Add(Uid); };
    State.Initialize(100);
    State.Step(100, false, Links, TryShow, Hide);
    TestTrue(TEXT("Construction has no pending work"), Shown.IsEmpty() && Hidden.IsEmpty());
    State.RequestShow();
    State.RequestHide();
    TestTrue(TEXT("Input setters perform no local object mutation"), Shown.IsEmpty() && Hidden.IsEmpty());
    State.Step(100, false, Links, TryShow, Hide);
    TestTrue(TEXT("Eligible duplicate links reactivate in original order"), Shown == TArray<int64>({17, 17}));
    TestTrue(TEXT("Blocked ordinary entity keeps show pending"), State.IsShowPending());
    TestTrue(TEXT("Show pass defers pending hide"), State.IsHidePending() && Hidden.IsEmpty());
    TestEqual(TEXT("Shared poll arms relative to this update"), State.GetDeadlineMilliseconds(), int64(600));
    State.RequestShow(); State.RequestHide();
    TestEqual(TEXT("Repeated input neither cancels nor rearms"), State.GetDeadlineMilliseconds(), int64(600));
    State.Step(599, false, Links, TryShow, Hide);
    TestEqual(TEXT("No work before deadline"), Shown.Num(), 2);
    State.Step(600, false, Links, TryShow, Hide);
    TestEqual(TEXT("Already-reactivated eligible links are visited on every retry"), Shown.Num(), 4);
    TestTrue(TEXT("Blocked retry can starve hide"), State.IsHidePending() && Hidden.IsEmpty());
    bBlock23 = false;
    State.Step(1100, true, Links, TryShow, Hide);
    TestEqual(TEXT("Host pause does not consume ready work"), Shown.Num(), 4);
    TestEqual(TEXT("Host pause does not change deadline"), State.GetDeadlineMilliseconds(), int64(1100));
    State.Step(1100, false, Links, TryShow, Hide);
    TestTrue(TEXT("Successful pass preserves order and duplicates"), Shown == TArray<int64>({17, 17, 17, 17, 17, 23, 17}));
    TestFalse(TEXT("Missing links do not prevent show completion"), State.IsShowPending());
    TestTrue(TEXT("Successful show still postpones hide"), State.IsHidePending() && Hidden.IsEmpty());
    State.Step(1599, false, Links, TryShow, Hide);
    TestTrue(TEXT("Hide shares the show's deadline"), Hidden.IsEmpty());
    State.Step(1600, false, Links, TryShow, Hide);
    TestTrue(TEXT("Hide visits every resolved link including duplicates"), Hidden == TArray<int64>({17, 23, 17}));
    TestFalse(TEXT("Hide clears only its own pending byte"), State.IsHidePending());
    const int32 HideCount = Hidden.Num();
    State.Step(2100, false, Links, TryShow, Hide);
    TestEqual(TEXT("Completed hide does not replay"), Hidden.Num(), HideCount);
    State.RequestShow();
    TestEqual(TEXT("Show queued after hide keeps shared deadline"), State.GetDeadlineMilliseconds(), int64(2100));
    State.Step(2100, false, Links, TryShow, Hide);
    TestFalse(TEXT("Show queued after hide can complete"), State.IsShowPending());

    // Reinitializing an owner cannot carry pending work across level lifetimes.
    State.RequestShow(); State.RequestHide(); State.Initialize(50);
    TestTrue(TEXT("New owner clears both pending bits"), !State.IsShowPending() && !State.IsHidePending());
    TestEqual(TEXT("New owner arms at its construction clock"), State.GetDeadlineMilliseconds(), int64(50));
    State.RequestHide();
    Hidden.Reset(); State.Step(50, false, Links, TryShow, Hide);
    TestTrue(TEXT("Reverse-only request runs immediately without show eligibility"), Hidden == TArray<int64>({17, 23, 17}));

    State.Initialize(10); State.RequestShow(); State.RequestHide();
    State.Step(10, false, {}, TryShow, Hide);
    TestFalse(TEXT("Empty show completes"), State.IsShowPending());
    TestTrue(TEXT("Even empty show consumes the shared poll slot"), State.IsHidePending());
    State.Step(510, false, {}, TryShow, Hide);
    TestFalse(TEXT("Empty hide completes on its own slot"), State.IsHidePending());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionUnHideClockTest,
    "UnrealRed.Mission.UnHide.Clock", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionUnHideClockTest::RunTest(const FString& Parameters)
{
    FRedFactionUnHideRuntime State;
    const TArray<int64> Links = {1};
    int32 ShowCalls = 0, HideCalls = 0;
    auto Show = [&](int64) { ++ShowCalls; return true; };
    auto Hide = [&](int64) { ++HideCalls; };
    const int64 Period = FRedFactionUnHideRuntime::ClockPeriodMilliseconds;
    const int64 Half = FRedFactionUnHideRuntime::ClockHalfPeriodMilliseconds;
    State.RequestShow(); State.Step(0, false, Links, Show, Hide);
    TestEqual(TEXT("Uninitialized negative deadline does not expire"), ShowCalls, 0);
    State.Initialize(Period - 250); State.RequestHide();
    State.Step(Period - 250, false, Links, Show, Hide);
    TestEqual(TEXT("Arming wraps past the period"), State.GetDeadlineMilliseconds(), int64(250));
    State.RequestShow();
    State.Step(Period - 1, false, Links, Show, Hide);
    State.Step(249, false, Links, Show, Hide);
    TestEqual(TEXT("Wrapped future deadline stays pending on both sides of zero"), ShowCalls, 0);
    State.Step(250, false, Links, Show, Hide);
    TestEqual(TEXT("Wrapped deadline fires exactly"), ShowCalls, 1);

    State.Initialize(Period - 500); State.RequestHide();
    State.Step(Period - 500, false, Links, Show, Hide);
    TestEqual(TEXT("Exact-period arm preserves source boundary"), State.GetDeadlineMilliseconds(), Period);
    State.RequestShow(); State.Step(0, false, Links, Show, Hide);
    TestEqual(TEXT("Deadline at period has elapsed at wrapped zero"), ShowCalls, 2);

    State.Initialize(0); State.RequestShow();
    State.Step(Half, false, Links, Show, Hide);
    TestEqual(TEXT("Past deadline includes the exact half-period boundary"), ShowCalls, 3);
    State.Initialize(0); State.RequestShow();
    State.Step(Half + 1, false, Links, Show, Hide);
    TestEqual(TEXT("Past deadline beyond half-period is treated as future"), ShowCalls, 3);
    State.Initialize(Half); State.RequestShow();
    State.Step(0, false, Links, Show, Hide);
    TestEqual(TEXT("Future deadline at half-period is not elapsed"), ShowCalls, 3);
    State.Initialize(Half + 1); State.RequestShow();
    State.Step(0, false, Links, Show, Hide);
    TestEqual(TEXT("Future numerical deadline beyond half-period has wrapped"), ShowCalls, 4);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionUnHideAdmissionTest,
    "UnrealRed.Mission.UnHide.Admission", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionUnHideAdmissionTest::RunTest(const FString& Parameters)
{
    int32 GlobalCalls = 0, GeometryCalls = 0;
    bool bGlobal = false, bObstructed = false;
    auto Global = [&]() { ++GlobalCalls; return bGlobal; };
    auto Geometry = [&]() { ++GeometryCalls; return bObstructed; };
    auto Admit = [&](bool bPlayer, int32 Type, int32 Friendliness, const TCHAR* Class)
    { return FRedFactionUnHideRuntime::CanReactivate(bPlayer, Type, Friendliness, Class, Global, Geometry); };
    TestTrue(TEXT("No local player admits an ordinary entity"), Admit(false, 0, 0, TEXT("guard")));
    for (int32 Type : {1, 2, 4, 5, 6, 7, 8, 9, 27})
        TestTrue(TEXT("Every nonzero common type bypasses the entity visibility gate"), Admit(true, Type, 0, TEXT("guard")));
    TestTrue(TEXT("Friendliness2 bypasses geometry"), Admit(true, 0, 2, TEXT("guard")));
    for (const TCHAR* Class : {TEXT("MASAKO_FIGHTER"), TEXT("Capek"), TEXT("gRyPhOn")})
        TestTrue(TEXT("Exact special class names compare case-insensitively"), Admit(true, 0, 0, Class));
    TestEqual(TEXT("Early admissions never query the global owner"), GlobalCalls, 0);
    TestEqual(TEXT("Early admissions never query geometry"), GeometryCalls, 0);
    TestFalse(TEXT("Clear geometry keeps an ordinary entity pending"), Admit(true, 0, 0, TEXT("guard")));
    TestEqual(TEXT("Ordinary admission queries the global gate"), GlobalCalls, 1);
    TestEqual(TEXT("Clear global gate falls through to geometry"), GeometryCalls, 1);
    bGlobal = true;
    TestTrue(TEXT("Active global owner admits an ordinary entity"), Admit(true, 0, 0, TEXT("guard")));
    TestEqual(TEXT("Global admission short-circuits geometry"), GeometryCalls, 1);
    bGlobal = false; bObstructed = true;
    TestTrue(TEXT("Geometry obstruction admits reveal"), Admit(true, 0, 0, TEXT("guard")));
    bObstructed = false;
    for (const TCHAR* Class : {TEXT("masako"), TEXT("capek_clone"), TEXT(" gryphon"), TEXT("")})
        TestFalse(TEXT("Class exceptions are exact names, not prefixes or substrings"), Admit(true, 0, 0, Class));
    for (int32 Friendliness : {-1, 0, 1, 3, 4})
        TestFalse(TEXT("Other friendliness values do not bypass clear geometry"), Admit(true, 0, Friendliness, TEXT("guard")));

    // A pass must resolve each link at the point it is visited. Earlier effects
    // may make a later link missing or change its admission during that pass.
    FRedFactionUnHideRuntime State; State.Initialize(0); State.RequestShow();
    const TArray<int64> Links = {10, 20, 30};
    TArray<int64> Visited, Reactivated;
    bool bTarget20Exists = true;
    State.Step(0, false, Links, [&](int64 Uid)
    {
        Visited.Add(Uid);
        if (Uid == 20 && !bTarget20Exists) return true;
        if (!Admit(true, 0, 0, TEXT("guard"))) return false;
        Reactivated.Add(Uid); return true;
    }, [](int64) {});
    TestTrue(TEXT("Rejected early targets do not truncate the pass"), Visited == Links);
    TestTrue(TEXT("Clear view keeps the whole show request pending"), State.IsShowPending() && Reactivated.IsEmpty());
    Visited.Reset(); bObstructed = true;
    State.Step(500, false, Links, [&](int64 Uid)
    {
        Visited.Add(Uid);
        if (Uid == 10) bTarget20Exists = false;
        if (Uid == 20 && !bTarget20Exists) return true;
        if (!Admit(true, 0, 0, TEXT("guard"))) return false;
        Reactivated.Add(Uid); return true;
    }, [](int64) {});
    TestTrue(TEXT("Retry resolves every current link in order"), Visited == Links);
    TestTrue(TEXT("Removal during pass cannot reactivate a stale target"), Reactivated == TArray<int64>({10, 30}));
    TestFalse(TEXT("Now-missing target does not keep the request alive"), State.IsShowPending());
    return !HasAnyErrors();
}
#endif
