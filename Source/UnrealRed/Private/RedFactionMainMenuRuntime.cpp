#include "RedFactionMainMenuRuntime.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

void FRedFactionMenuRequestState::RequestDeferredPanel(
    const int32 PanelId,
    const bool bFlagA,
    const bool bFlagB)
{
    PendingRequest.Kind = ERedFactionMenuRequestKind::DeferredPanel;
    PendingRequest.Id = PanelId;
    PendingRequest.bFlagA = bFlagA;
    PendingRequest.bFlagB = bFlagB;
}

bool FRedFactionMenuRequestState::RequestImmediateAction(const int32 ActionId, const bool bForce)
{
    if (HasPendingRequest() && !bForce)
    {
        return false;
    }
    PendingRequest.Kind = ERedFactionMenuRequestKind::ImmediateAction;
    PendingRequest.Id = ActionId;
    PendingRequest.bFlagA = false;
    PendingRequest.bFlagB = false;
    return true;
}

bool FRedFactionMenuRequestState::Consume(FRedFactionMenuRequest& OutRequest)
{
    if (!HasPendingRequest())
    {
        return false;
    }
    OutRequest = PendingRequest;
    Clear();
    return true;
}

void FRedFactionMenuRequestState::Clear()
{
    PendingRequest = FRedFactionMenuRequest();
}

void FRedFactionMenuTransitionModel::BeginOpening(const float InButtonWidth)
{
    const float ButtonWidth = FMath::Max(InButtonWidth, 1.0f);
    ClosedX = FRedFactionMainMenuModel::OpenX - ButtonWidth;
    CurrentX = ClosedX;
    Speed = ButtonWidth * FRedFactionMainMenuModel::HorizontalSpeedMultiplier;
    Phase = ERedFactionMenuTransitionPhase::Opening;
}

void FRedFactionMenuTransitionModel::BeginClosing()
{
    if (Phase == ERedFactionMenuTransitionPhase::Closed || Phase == ERedFactionMenuTransitionPhase::Closing)
    {
        return;
    }
    Speed = (FRedFactionMainMenuModel::OpenX - ClosedX) *
        FRedFactionMainMenuModel::HorizontalClosingSpeedMultiplier;
    Phase = ERedFactionMenuTransitionPhase::Closing;
}

bool FRedFactionMenuTransitionModel::Tick(const float DeltaSeconds)
{
    if (Phase == ERedFactionMenuTransitionPhase::Opening)
    {
        CurrentX = FMath::Min(
            FRedFactionMainMenuModel::OpenX,
            CurrentX + Speed * FMath::Max(DeltaSeconds, 0.0f));
        if (CurrentX >= FRedFactionMainMenuModel::OpenX)
        {
            CurrentX = FRedFactionMainMenuModel::OpenX;
            Speed = 0.0f;
            Phase = ERedFactionMenuTransitionPhase::Open;
            return true;
        }
    }
    else if (Phase == ERedFactionMenuTransitionPhase::Closing)
    {
        CurrentX = FMath::Max(ClosedX, CurrentX + Speed * FMath::Max(DeltaSeconds, 0.0f));
        if (CurrentX <= ClosedX)
        {
            CurrentX = ClosedX;
            Speed = 0.0f;
            Phase = ERedFactionMenuTransitionPhase::Closed;
            return true;
        }
    }
    return false;
}

TConstArrayView<int32> FRedFactionMenuPanelModel::GetLocalMultiplayerPlayerLimits()
{
    // RF's create-game selector uses this discrete sequence rather than every
    // integer in the range. The default selection is eight players.
    static const int32 Limits[] = {2, 3, 4, 6, 8, 10, 12, 16, 24, 32};
    return MakeArrayView(Limits);
}

bool FRedFactionMenuPanelModel::Configure(
    const int32 PanelId,
    const bool bHasLocalMultiplayerSession)
{
    ActivePanelId = PanelId;
    Entries.Reset();
    switch (PanelId)
    {
        case RedFactionMenuPanelId::Extras:
            Title = TEXT("Extras");
            Entries = {
                {TEXT("CREDITS"), 46, ERedFactionMenuPanelAction::Credits, false, true},
                {TEXT("TRAILER"), 31, ERedFactionMenuPanelAction::Trailer, false, true},
                {TEXT("GLASSHOUSE"), 34, ERedFactionMenuPanelAction::Glasshouse, false, true},
                {TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true},
            };
            break;
        case RedFactionMenuPanelId::Options:
            Title = TEXT("Options");
            Entries = {
                {TEXT("GAME"), 34, ERedFactionMenuPanelAction::OptionsGame, true, true},
                {TEXT("VIDEO"), 47, ERedFactionMenuPanelAction::OptionsVideo, true, true},
                {TEXT("AUDIO"), 30, ERedFactionMenuPanelAction::OptionsAudio, true, true},
                {TEXT("CONTROLS"), 46, ERedFactionMenuPanelAction::OptionsControls, true, true},
                {TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true},
            };
            break;
        case RedFactionMenuPanelId::Multiplayer:
            Title = TEXT("Multiplayer");
            Entries = {
                {TEXT("PLAYER CONFIG"), 25, ERedFactionMenuPanelAction::PlayerConfig, true, true},
                {TEXT("JOIN GAME"), 36, ERedFactionMenuPanelAction::ServerList, false, true},
                {TEXT("CREATE GAME"), 46, ERedFactionMenuPanelAction::ServerOptions, false, true},
            };
            if (bHasLocalMultiplayerSession)
            {
                Entries.Add({TEXT("LEAVE GAME"), 48,
                    ERedFactionMenuPanelAction::LeaveLocalGame, false, true});
            }
            Entries.Add({TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true});
            break;
        case RedFactionMenuPanelId::Load:
            Title = TEXT("LOAD GAME");
            Entries = {{TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true}};
            break;
        case RedFactionMenuPanelId::Save:
            Title = TEXT("SAVE GAME");
            Entries = {{TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true}};
            break;
        case RedFactionMenuPanelId::Credits:
            Title = TEXT("CREDITS");
            Entries = {{TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true}};
            break;
        case RedFactionMenuPanelId::ServerList:
            Title = TEXT("Server List");
            Entries = {{TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true}};
            break;
        case RedFactionMenuPanelId::ServerOptions:
            Title = TEXT("Create game");
            Entries = {{TEXT("BACK"), 48, ERedFactionMenuPanelAction::Back, false, true}};
            break;
        default:
            Title.Reset();
            ActivePanelId = 0;
            SelectedIndex = INDEX_NONE;
            return false;
    }

    SelectedIndex = FindEnabledIndex(-1, 1);
    return true;
}

int32 FRedFactionMenuPanelModel::FindEnabledIndex(const int32 StartIndex, const int32 Direction) const
{
    if (Entries.IsEmpty() || Direction == 0)
    {
        return INDEX_NONE;
    }
    int32 Candidate = StartIndex;
    for (int32 Attempt = 0; Attempt < Entries.Num(); ++Attempt)
    {
        Candidate = (Candidate + Direction + Entries.Num()) % Entries.Num();
        if (Entries[Candidate].bEnabled)
        {
            return Candidate;
        }
    }
    return INDEX_NONE;
}

bool FRedFactionMenuPanelModel::MoveNext()
{
    const int32 NextIndex = FindEnabledIndex(SelectedIndex, 1);
    if (NextIndex == INDEX_NONE || NextIndex == SelectedIndex)
    {
        return false;
    }
    SelectedIndex = NextIndex;
    return true;
}

bool FRedFactionMenuPanelModel::MovePrevious()
{
    const int32 PreviousIndex = FindEnabledIndex(SelectedIndex, -1);
    if (PreviousIndex == INDEX_NONE || PreviousIndex == SelectedIndex)
    {
        return false;
    }
    SelectedIndex = PreviousIndex;
    return true;
}

bool FRedFactionMenuPanelModel::Select(const int32 EntryIndex)
{
    if (!Entries.IsValidIndex(EntryIndex) || !Entries[EntryIndex].bEnabled)
    {
        return false;
    }
    const bool bChanged = SelectedIndex != EntryIndex;
    SelectedIndex = EntryIndex;
    return bChanged;
}

const FRedFactionMenuPanelEntryState* FRedFactionMenuPanelModel::GetSelectedEntry() const
{
    return Entries.IsValidIndex(SelectedIndex) ? &Entries[SelectedIndex] : nullptr;
}

float FRedFactionMenuPanelModel::GetEntryY(const int32 EntryIndex) const
{
    return FRedFactionMainMenuModel::FirstRowY + FRedFactionMainMenuModel::RowStepY * EntryIndex;
}

bool FRedFactionMenuInputQueue::Enqueue(const uint16 Event)
{
    if (Count >= Capacity)
    {
        return false;
    }
    Events[WriteIndex] = Event;
    WriteIndex = (WriteIndex + 1) % Capacity;
    ++Count;
    return true;
}

bool FRedFactionMenuInputQueue::Dequeue(uint16& OutEvent)
{
    if (Count <= 0)
    {
        return false;
    }
    OutEvent = Events[ReadIndex];
    ReadIndex = (ReadIndex + 1) % Capacity;
    --Count;
    return true;
}

void FRedFactionMenuInputQueue::Reset()
{
    ReadIndex = 0;
    WriteIndex = 0;
    Count = 0;
}

FRedFactionMainMenuModel::FRedFactionMainMenuModel()
{
    Entries = {
        {ERedFactionMainMenuEntry::NewGame, TEXT("NEW"), 49, true},
        {ERedFactionMainMenuEntry::Load, TEXT("LOAD"), 38, true},
        {ERedFactionMainMenuEntry::Save, TEXT("SAVE"), 31, false},
        {ERedFactionMainMenuEntry::Multiplayer, TEXT("MULTI"), 50, true},
        {ERedFactionMainMenuEntry::Options, TEXT("OPTIONS"), 24, true},
        // Only in the pause menu: straight to the picture settings.
        {ERedFactionMainMenuEntry::Graphics, TEXT("GRAPHICS"), 24, false},
        {ERedFactionMainMenuEntry::Return, TEXT("RETURN"), 19, false},
        {ERedFactionMainMenuEntry::Extras, TEXT("EXTRAS"), 18, true},
        {ERedFactionMainMenuEntry::Quit, TEXT("QUIT"), 16, true},
    };
    Configure(false, false);
}

void FRedFactionMainMenuModel::Configure(const bool bHasActiveSession, const bool bMultiplayerRuntime)
{
    bActiveSession = bHasActiveSession;
    Entries[0].bEnabled = !bHasActiveSession;
    Entries[1].bEnabled = !bHasActiveSession || !bMultiplayerRuntime;
    Entries[2].bEnabled = bHasActiveSession && !bMultiplayerRuntime;
    Entries[3].bEnabled = !bHasActiveSession || bMultiplayerRuntime;
    Entries[4].bEnabled = true;
    Entries[5].bEnabled = bHasActiveSession;
    Entries[6].bEnabled = bHasActiveSession;
    Entries[7].bEnabled = !bHasActiveSession;
    Entries[8].bEnabled = true;
    SelectedIndex = FindEnabledIndex(-1, 1);
}

int32 FRedFactionMainMenuModel::FindEnabledIndex(const int32 StartIndex, const int32 Direction) const
{
    if (Entries.IsEmpty() || Direction == 0)
    {
        return INDEX_NONE;
    }

    int32 Candidate = StartIndex;
    for (int32 Attempt = 0; Attempt < Entries.Num(); ++Attempt)
    {
        Candidate = (Candidate + Direction + Entries.Num()) % Entries.Num();
        if (Entries[Candidate].bEnabled)
        {
            return Candidate;
        }
    }

    return INDEX_NONE;
}

bool FRedFactionMainMenuModel::MoveNext()
{
    const int32 NextIndex = FindEnabledIndex(SelectedIndex, 1);
    if (NextIndex == INDEX_NONE || NextIndex == SelectedIndex)
    {
        return false;
    }
    SelectedIndex = NextIndex;
    return true;
}

bool FRedFactionMainMenuModel::MovePrevious()
{
    const int32 PreviousIndex = FindEnabledIndex(SelectedIndex, -1);
    if (PreviousIndex == INDEX_NONE || PreviousIndex == SelectedIndex)
    {
        return false;
    }
    SelectedIndex = PreviousIndex;
    return true;
}

bool FRedFactionMainMenuModel::Select(const int32 EntryIndex)
{
    if (!Entries.IsValidIndex(EntryIndex) || !Entries[EntryIndex].bEnabled)
    {
        return false;
    }
    const bool bChanged = SelectedIndex != EntryIndex;
    SelectedIndex = EntryIndex;
    return bChanged;
}

const FRedFactionMainMenuEntryState* FRedFactionMainMenuModel::GetSelectedEntry() const
{
    return Entries.IsValidIndex(SelectedIndex) ? &Entries[SelectedIndex] : nullptr;
}

float FRedFactionMainMenuModel::GetEnabledEntryY(const int32 EntryIndex) const
{
    int32 EnabledRowsBefore = 0;
    for (int32 Index = 0; Index < EntryIndex && Entries.IsValidIndex(Index); ++Index)
    {
        EnabledRowsBefore += Entries[Index].bEnabled ? 1 : 0;
    }
    return FirstRowY + RowStepY * EnabledRowsBefore;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMainMenuModelTest,
    "UnrealRed.MainMenu.DecodedStateModel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMainMenuModelTest::RunTest(const FString& Parameters)
{
    FRedFactionMenuRequestState Requests;
    Requests.RequestDeferredPanel(RedFactionMenuPanelId::Multiplayer, true, true);
    TestTrue(TEXT("Decoded deferred request becomes pending"), Requests.HasPendingRequest());
    TestEqual(TEXT("Deferred request preserves panel ID"), Requests.GetPendingRequest().Id, RedFactionMenuPanelId::Multiplayer);
    TestTrue(TEXT("Deferred request preserves first transition flag"), Requests.GetPendingRequest().bFlagA);
    TestTrue(TEXT("Deferred request preserves second transition flag"), Requests.GetPendingRequest().bFlagB);
    TestFalse(TEXT("Ordinary immediate request is guarded while pending"), Requests.RequestImmediateAction(17, false));
    TestTrue(TEXT("Forced immediate request replaces a pending request"), Requests.RequestImmediateAction(17, true));
    TestEqual(TEXT("Forced request clears transition flags"), Requests.GetPendingRequest().bFlagA, false);
    FRedFactionMenuRequest ConsumedRequest;
    TestTrue(TEXT("Pending request can be consumed"), Requests.Consume(ConsumedRequest));
    TestEqual(TEXT("Consumed immediate action ID is retained"), ConsumedRequest.Id, 17);
    TestFalse(TEXT("Consume clears pending request state"), Requests.HasPendingRequest());

    FRedFactionMenuTransitionModel Transition;
    Transition.BeginOpening(256.0f);
    TestEqual(TEXT("Opening begins one button width left of open bound"), Transition.GetCurrentX(), 11.0f - 256.0f);
    Transition.Tick(0.25f);
    TestEqual(TEXT("Decoded 4x multiplier opens in one quarter second"), Transition.GetCurrentX(), 11.0f);
    TestEqual(TEXT("Opening reaches open phase"), Transition.GetPhase(), ERedFactionMenuTransitionPhase::Open);
    Transition.BeginClosing();
    Transition.Tick(0.25f);
    TestEqual(TEXT("Decoded -4x multiplier closes in one quarter second"), Transition.GetCurrentX(), 11.0f - 256.0f);
    TestEqual(TEXT("Closing reaches closed phase"), Transition.GetPhase(), ERedFactionMenuTransitionPhase::Closed);

    FRedFactionMenuPanelModel Panel;
    TestTrue(TEXT("Decoded Options panel is recognized"), Panel.Configure(RedFactionMenuPanelId::Options));
    TestEqual(TEXT("Options panel exposes five decoded entries"), Panel.GetEntries().Num(), 5);
    TestEqual(TEXT("Options starts on GAME"), Panel.GetSelectedEntry()->Label, FString(TEXT("GAME")));
    TestTrue(TEXT("Options GAME uses button_more"), Panel.GetSelectedEntry()->bUsesMoreButton);
    Panel.MovePrevious();
    TestEqual(TEXT("Options reverse navigation wraps to BACK"), Panel.GetSelectedEntry()->Action, ERedFactionMenuPanelAction::Back);
    TestTrue(TEXT("Decoded Extras panel is recognized"), Panel.Configure(RedFactionMenuPanelId::Extras));
    TestEqual(TEXT("Extras third action is Glasshouse"), Panel.GetEntries()[2].Action, ERedFactionMenuPanelAction::Glasshouse);
    TestEqual(TEXT("Extras Glasshouse width argument is decoded"), Panel.GetEntries()[2].WidthArgument, 34);
    TestTrue(TEXT("Local multiplayer opens the existing multiplayer panel"),
        Panel.Configure(RedFactionMenuPanelId::Multiplayer, false));
    TestFalse(TEXT("A disconnected menu offers no stale leave-game action"),
        Panel.GetEntries().ContainsByPredicate([](const FRedFactionMenuPanelEntryState& Entry)
        {
            return Entry.Action == ERedFactionMenuPanelAction::LeaveLocalGame;
        }));
    TestTrue(TEXT("An active local session keeps multiplayer navigation available"),
        Panel.Configure(RedFactionMenuPanelId::Multiplayer, true));
    TestEqual(TEXT("The active multiplayer panel fits all five navigation slots"),
        Panel.GetEntries().Num(), 5);
    TestTrue(TEXT("The active session's leave action can be selected"),Panel.Select(3));
    TestEqual(TEXT("Leave targets session teardown rather than quitting the application"),
        Panel.GetSelectedEntry()->Action,ERedFactionMenuPanelAction::LeaveLocalGame);
    TestTrue(TEXT("Back remains reachable after the active leave action"),Panel.MoveNext());
    TestEqual(TEXT("Back remains panel navigation"),
        Panel.GetSelectedEntry()->Action,ERedFactionMenuPanelAction::Back);

    FRedFactionMainMenuModel Model;
    TestEqual(TEXT("No-session initial selection is NEW"), Model.GetSelectedIndex(), 0);
    TestFalse(TEXT("SAVE is disabled without a session"), Model.GetEntries()[2].bEnabled);
    TestTrue(TEXT("Outside a game the original OPTIONS stands alone"), Model.GetEntries()[4].Label == TEXT("OPTIONS") && !Model.GetEntries()[5].bEnabled);
    TestFalse(TEXT("RETURN is disabled without a session"), Model.GetEntries()[6].bEnabled);
    TestEqual(TEXT("EXTRAS occupies the fifth enabled row"), Model.GetEnabledEntryY(7), 58.0f + 61.0f * 4.0f);
    TestEqual(TEXT("Decoded Mars background scroll rate is preserved"), FRedFactionMainMenuModel::BackgroundScrollPixelsPerSecond, 15.0f);
    TestEqual(TEXT("Decoded legal/bootstrap screen minimum is preserved"), FRedFactionMainMenuModel::StartupLegalMinimumSeconds, 3.0f);
    const FVector2D WidescreenScale = FRedFactionMainMenuModel::GetDisplayScale(FVector2D(1280.0, 720.0));
    TestEqual(TEXT("Decoded display transform scales X from 640 independently"), WidescreenScale.X, 2.0);
    TestEqual(TEXT("Decoded display transform scales Y from 480 independently"), WidescreenScale.Y, 1.5);

    const FVector2D TitleSize(512.0, 366.0);
    const FMargin NativeTitle = FRedFactionMainMenuModel::GetTitleOffset(FVector2D(640.0, 480.0), TitleSize);
    TestTrue(TEXT("The title has its own size and decoded place at 640x480"), NativeTitle == FMargin(125.0f, 58.0f, 512.0f, 366.0f));
    for (const FVector2D& Display : {FVector2D(640.0, 480.0), FVector2D(1280.0, 720.0), FVector2D(3440.0, 1440.0), FVector2D(1000.0, 1000.0)})
    {
        const FMargin Title = FRedFactionMainMenuModel::GetTitleOffset(Display, TitleSize);
        const FVector2D Scale = FRedFactionMainMenuModel::GetDisplayScale(Display);
        TestEqual(TEXT("The title keeps its shape on every display"),
            Title.Right * Scale.X / (Title.Bottom * Scale.Y), TitleSize.X / TitleSize.Y, 0.001);
        TestEqual(TEXT("The title stays behind the right bar"), Title.Left + Title.Right, 637.0f, 0.01f);
    }
    TestEqual(TEXT("A question with two answers uses the decoded popup place"), FRedFactionMainMenuModel::GetPopupButtonsY(2), 148.0f);
    for (int32 Choices = 1; Choices <= 4; ++Choices)
    {
        // popup_top is 119 high.
        TestTrue(TEXT("Every answer is below the popup top"), FRedFactionMainMenuModel::GetPopupButtonsY(Choices) +
            FRedFactionMainMenuModel::GetPopupChoiceY(Choices - 1) >= FRedFactionMainMenuModel::PopupY + 119.0f);
    }
    TestEqual(TEXT("The first answer has the lowest place"), FRedFactionMainMenuModel::GetPopupChoiceY(0), 134.0f);
    TestEqual(TEXT("The second answer is above it"), FRedFactionMainMenuModel::GetPopupChoiceY(1), 96.0f);

    Model.Configure(true, false);
    TestEqual(TEXT("Active-session initial selection is LOAD"), Model.GetSelectedIndex(), 1);
    TestTrue(TEXT("SAVE is enabled in single-player session"), Model.GetEntries()[2].bEnabled);
    TestFalse(TEXT("MULTI is disabled in single-player session"), Model.GetEntries()[3].bEnabled);
    TestTrue(TEXT("RETURN is enabled with a session"), Model.GetEntries()[6].bEnabled);
    TestFalse(TEXT("Disabled NEW cannot be selected"), Model.Select(0));
    TestTrue(TEXT("The pause menu keeps the original OPTIONS"), Model.GetEntries()[4].bEnabled && Model.GetEntries()[4].Label == TEXT("OPTIONS"));
    TestTrue(TEXT("and leads straight to GRAPHICS"), Model.GetEntries()[5].bEnabled && Model.GetEntries()[5].Label == TEXT("GRAPHICS"));
    TestTrue(TEXT("Every pause menu row fits the screen"), Model.GetEnabledEntryY(8) + FRedFactionMainMenuModel::RowStepY <= FRedFactionMainMenuModel::LogicalHeight);

    Model.Configure(true, true);
    TestTrue(TEXT("MULTI remains enabled in multiplayer runtime"), Model.GetEntries()[3].bEnabled);
    TestFalse(TEXT("LOAD is disabled in multiplayer runtime"), Model.GetEntries()[1].bEnabled);
    TestFalse(TEXT("SAVE is disabled in multiplayer runtime"), Model.GetEntries()[2].bEnabled);
    TestEqual(TEXT("Multiplayer initial selection skips to MULTI"), Model.GetSelectedIndex(), 3);
    Model.MovePrevious();
    TestEqual(TEXT("Reverse selection wraps to QUIT"), Model.GetSelectedIndex(), 8);

    FRedFactionMenuInputQueue Queue;
    for (uint16 Event = 0; Event < FRedFactionMenuInputQueue::Capacity; ++Event)
    {
        TestTrue(TEXT("Decoded FIFO accepts each of its sixteen slots"), Queue.Enqueue(Event));
    }
    TestFalse(TEXT("Decoded FIFO drops a new event when full"), Queue.Enqueue(99));
    for (uint16 Expected = 0; Expected < 8; ++Expected)
    {
        uint16 Actual = MAX_uint16;
        TestTrue(TEXT("Decoded FIFO dequeues its first half"), Queue.Dequeue(Actual));
        TestEqual(TEXT("Decoded FIFO preserves first-half order"), Actual, Expected);
    }
    for (uint16 Event = 16; Event < 24; ++Event)
    {
        TestTrue(TEXT("Decoded FIFO reuses wrapped slots"), Queue.Enqueue(Event));
    }
    for (uint16 Expected = 8; Expected < 24; ++Expected)
    {
        uint16 Actual = MAX_uint16;
        TestTrue(TEXT("Decoded FIFO dequeues after wrapping"), Queue.Dequeue(Actual));
        TestEqual(TEXT("Decoded FIFO preserves wrapped order"), Actual, Expected);
    }
    TestEqual(TEXT("Decoded FIFO is empty after ordered drain"), Queue.Num(), 0);
    return true;
}
#endif
