#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"

class FRedFactionVfFont;

// The original's own parts for its option pages, read from ui.vpp.
struct FRedFactionPageArt
{
    FSlateBrush Lamp;           // indicator_selected: the row in use
    FSlateBrush SwitchOn;       // checkbox_checked
    FSlateBrush Knob, KnobLit;  // slider_bar, slider_bar_on
    FSlateBrush Left, Right;    // cyclebutton_l, cyclebutton_r
    FSlateBrush LeftLit, RightLit;
    FSlateBrush Up, Down;
    FSlateBrush ListKnob;
};

enum class ERedFactionPageRow : uint8 { Slider, Switch, Cycle, Edit, List, Button, Note };

// One control in a socket of a panel picture. Places are pixels of that picture.
struct FRedFactionPageRow
{
    ERedFactionPageRow Kind = ERedFactionPageRow::Note;
    FString Label;
    float Y = 0.0f;                      // middle of the row
    float Left = 0.0f, Right = 0.0f;     // the black socket
    float Top = 0.0f, Bottom = 0.0f;     // a list's black field
    float LabelX = 0.0f;
    float LampX = 118.0f;

    TFunction<FString()> Text;           // shown in the socket
    TFunction<FString()> LabelText;      // instead of Label
    TFunction<float()> Amount;           // slider, 0 to 1
    TFunction<void(float)> SetAmount;
    TFunction<bool()> IsOn;
    TFunction<void(int32)> Step;         // -1 or +1
    TFunction<void()> Press;
    TFunction<bool()> Enabled;
    FString* Edited = nullptr;
    int32 LongestEdit = 24;

    TFunction<int32()> Count;            // list
    TFunction<FString(int32)> Item;
    TFunction<bool(int32)> ItemOn;
    TFunction<void(int32, int32)> PickItem;
    TFunction<bool(int32)> ItemCanBePicked;
    TArray<float> ColumnPlaces;          // from Left; evenly spread without
    int32 Cursor = 0, First = 0;
    bool bHasScrollBar = false;

    bool CanUse() const { return Kind != ERedFactionPageRow::Note && (!Enabled || Enabled()); }
};

class SRedFactionMenuPage : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SRedFactionMenuPage) {}
        SLATE_ARGUMENT(const FRedFactionPageArt*, Art)
        SLATE_ATTRIBUTE(TSharedPtr<FRedFactionVfFont>, Font)
        SLATE_ATTRIBUTE(TSharedPtr<FRedFactionVfFont>, ListFont)
        SLATE_ATTRIBUTE(bool, InUse)
        SLATE_EVENT(FSimpleDelegate, OnMoved)
        SLATE_EVENT(FSimpleDelegate, OnChanged)
        SLATE_EVENT(FSimpleDelegate, OnTaken)
    SLATE_END_ARGS()

    // The load and save pictures are this wide; the others end at the same edge.
    static constexpr float Width = 599.0f, NarrowWidth = 512.0f, Height = 366.0f;

    void Construct(const FArguments& InArgs);
    void SetRows(TArray<FRedFactionPageRow>&& InRows, float PictureWidth = NarrowWidth);
    void Clear() { SetRows({}); }
    bool HasRows() const { return !Rows.IsEmpty(); }
    const TArray<FRedFactionPageRow>& GetRows() const { return Rows; }
    int32 GetSelected() const { return Selected; }
    FRedFactionPageRow* FindList() { return Rows.FindByPredicate([](const auto& Row) { return Row.Kind == ERedFactionPageRow::List; }); }
    void ShowCursor() { if (FRedFactionPageRow* List = FindList()) KeepCursorVisible(*List); }

    // Keys and controller. Each says whether the page used it.
    bool Move(int32 Direction);
    bool Step(int32 Direction);
    bool Press();
    bool Type(TCHAR Character);
    bool Erase();

    virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
        FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bParentEnabled) const override;
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Width, Height); }
    virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override { return OnMouseButtonDown(Geometry, Event); }
    virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override;

    void ClickAt(const FVector2f Point);

private:
    FVector2f PointOf(const FGeometry& Geometry, const FPointerEvent& Event) const;
    float PictureLeft = Width - NarrowWidth;
    int32 RowAt(FVector2f Point) const;
    int32 LineHeight() const;
    int32 VisibleLines(const FRedFactionPageRow& Row) const;
    void KeepCursorVisible(FRedFactionPageRow& Row) const;
    void DragTo(FRedFactionPageRow& Row, float X);
    void SelectRow(int32 Index);

    const FRedFactionPageArt* Art = nullptr;
    TAttribute<TSharedPtr<FRedFactionVfFont>> Font, ListFont;
    TAttribute<bool> InUse;
    FSimpleDelegate OnMoved, OnChanged, OnTaken;
    TArray<FRedFactionPageRow> Rows;
    int32 Selected = INDEX_NONE;
    int32 Dragged = INDEX_NONE;
};
