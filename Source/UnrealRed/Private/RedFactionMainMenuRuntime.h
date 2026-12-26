#pragma once

#include "CoreMinimal.h"

enum class ERedFactionMainMenuEntry : uint8
{
    NewGame,
    Load,
    Save,
    Multiplayer,
    Options,
    Graphics,
    Return,
    Extras,
    Quit,
    Count
};

namespace RedFactionMenuPanelId
{
    static constexpr int32 MainMenu = 2;
    static constexpr int32 Extras = 3;
    static constexpr int32 Load = 6;
    static constexpr int32 Save = 7;
    static constexpr int32 Options = 14;
    static constexpr int32 Multiplayer = 15;
    static constexpr int32 Credits = 23;
    static constexpr int32 ServerList = 30;
    static constexpr int32 ServerOptions = 32;
}

enum class ERedFactionMenuRequestKind : uint8
{
    None,
    DeferredPanel,
    ImmediateAction
};

struct FRedFactionMenuRequest
{
    ERedFactionMenuRequestKind Kind = ERedFactionMenuRequestKind::None;
    int32 Id = 0;
    bool bFlagA = false;
    bool bFlagB = false;

    bool IsPending() const { return Kind != ERedFactionMenuRequestKind::None; }
};

class FRedFactionMenuRequestState
{
public:
    void RequestDeferredPanel(int32 PanelId, bool bFlagA, bool bFlagB);
    bool RequestImmediateAction(int32 ActionId, bool bForce);
    bool Consume(FRedFactionMenuRequest& OutRequest);
    void Clear();

    const FRedFactionMenuRequest& GetPendingRequest() const { return PendingRequest; }
    bool HasPendingRequest() const { return PendingRequest.IsPending(); }

private:
    FRedFactionMenuRequest PendingRequest;
};

enum class ERedFactionMenuTransitionPhase : uint8
{
    Closed,
    Opening,
    Open,
    Closing
};

class FRedFactionMenuTransitionModel
{
public:
    void BeginOpening(float InButtonWidth);
    void BeginClosing();
    bool Tick(float DeltaSeconds);

    float GetCurrentX() const { return CurrentX; }
    float GetClosedX() const { return ClosedX; }
    ERedFactionMenuTransitionPhase GetPhase() const { return Phase; }
    bool AcceptsInput() const { return Phase == ERedFactionMenuTransitionPhase::Opening || Phase == ERedFactionMenuTransitionPhase::Open; }

private:
    float CurrentX = 11.0f;
    float ClosedX = 11.0f;
    float Speed = 0.0f;
    ERedFactionMenuTransitionPhase Phase = ERedFactionMenuTransitionPhase::Closed;
};

enum class ERedFactionMenuPanelAction : uint8
{
    None,
    Back,
    Credits,
    Trailer,
    Glasshouse,
    OptionsGame,
    OptionsVideo,
    OptionsAudio,
    OptionsControls,
    PlayerConfig,
    ServerList,
    ServerOptions,
    LeaveLocalGame
};

struct FRedFactionMenuPanelEntryState
{
    FString Label;
    int32 WidthArgument = 0;
    ERedFactionMenuPanelAction Action = ERedFactionMenuPanelAction::None;
    bool bUsesMoreButton = false;
    bool bEnabled = true;
};

class FRedFactionMenuPanelModel
{
public:
    bool Configure(int32 PanelId, bool bHasLocalMultiplayerSession = false);
    static TConstArrayView<int32> GetLocalMultiplayerPlayerLimits();
    bool MoveNext();
    bool MovePrevious();
    bool Select(int32 EntryIndex);

    const FString& GetTitle() const { return Title; }
    const TArray<FRedFactionMenuPanelEntryState>& GetEntries() const { return Entries; }
    const FRedFactionMenuPanelEntryState* GetSelectedEntry() const;
    int32 GetSelectedIndex() const { return SelectedIndex; }
    int32 GetPanelId() const { return ActivePanelId; }
    float GetEntryY(int32 EntryIndex) const;

private:
    int32 FindEnabledIndex(int32 StartIndex, int32 Direction) const;

    FString Title;
    TArray<FRedFactionMenuPanelEntryState> Entries;
    int32 ActivePanelId = 0;
    int32 SelectedIndex = INDEX_NONE;
};

struct FRedFactionMainMenuEntryState
{
    ERedFactionMainMenuEntry Entry = ERedFactionMainMenuEntry::NewGame;
    FString Label;
    int32 WidthArgument = 0;
    bool bEnabled = true;
};

class FRedFactionMenuInputQueue
{
public:
    static constexpr int32 Capacity = 16;

    bool Enqueue(uint16 Event);
    bool Dequeue(uint16& OutEvent);
    void Reset();
    int32 Num() const { return Count; }

private:
    uint16 Events[Capacity] = {};
    int32 ReadIndex = 0;
    int32 WriteIndex = 0;
    int32 Count = 0;
};

class FRedFactionMainMenuModel
{
public:
    FRedFactionMainMenuModel();

    void Configure(bool bHasActiveSession, bool bMultiplayerRuntime);
    bool MoveNext();
    bool MovePrevious();
    bool Select(int32 EntryIndex);

    const TArray<FRedFactionMainMenuEntryState>& GetEntries() const { return Entries; }
    const FRedFactionMainMenuEntryState* GetSelectedEntry() const;
    int32 GetSelectedIndex() const { return SelectedIndex; }
    bool HasActiveSession() const { return bActiveSession; }
    float GetEnabledEntryY(int32 EntryIndex) const;
    static FVector2D GetDisplayScale(const FVector2D& DisplaySize)
    {
        return FVector2D(DisplaySize.X / LogicalWidth, DisplaySize.Y / LogicalHeight);
    }

    static constexpr float LogicalWidth = 640.0f;
    static constexpr float LogicalHeight = 480.0f;
    static constexpr float OpenX = 11.0f;
    static constexpr float FirstRowY = 58.0f;
    static constexpr float RowStepY = 61.0f;
    static constexpr float HorizontalSpeedMultiplier = 4.0f;
    static constexpr float HorizontalClosingSpeedMultiplier = -4.0f;
    static constexpr float BackgroundScrollPixelsPerSecond = 15.0f;
    static constexpr float StartupLegalMinimumSeconds = 3.0f;

private:
    int32 FindEnabledIndex(int32 StartIndex, int32 Direction) const;

    TArray<FRedFactionMainMenuEntryState> Entries;
    int32 SelectedIndex = INDEX_NONE;
    bool bActiveSession = false;
};
