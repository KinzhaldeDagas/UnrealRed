#include "SRedFactionMenuPage.h"

#include "InputCoreTypes.h"
#include "RedFactionVfFont.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    constexpr float ArrowWidth = 25.0f;
    constexpr float KnobWidth = 12.0f;
    constexpr float ScrollGap = 2.0f, ScrollWidth = 20.0f, ScrollEnd = 18.0f;
    const FLinearColor LabelColor(0.012f, 0.012f, 0.014f);
    const FLinearColor DimColor(0.18f, 0.18f, 0.19f);
    const FLinearColor SocketText(0.62f, 0.78f, 0.80f);
    const FLinearColor LitText(1.0f, 1.0f, 1.0f);
}

void SRedFactionMenuPage::Construct(const FArguments& InArgs)
{
    Art = InArgs._Art;
    Font = InArgs._Font;
    ListFont = InArgs._ListFont;
    InUse = InArgs._InUse;
    OnMoved = InArgs._OnMoved;
    OnChanged = InArgs._OnChanged;
    OnTaken = InArgs._OnTaken;
}

void SRedFactionMenuPage::SetRows(TArray<FRedFactionPageRow>&& InRows, const float PictureWidth)
{
    PictureLeft = Width - PictureWidth;
    Rows = MoveTemp(InRows);
    Selected = Dragged = INDEX_NONE;
    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        if (Selected == INDEX_NONE && Rows[Index].CanUse()) Selected = Index;
        // A list opens on the entry that is chosen.
        FRedFactionPageRow& Row = Rows[Index];
        if (Row.Kind != ERedFactionPageRow::List || !Row.ItemOn) continue;
        for (int32 Item = 0; Item < Row.Count(); ++Item)
        {
            if (!Row.ItemOn(Item)) continue;
            Row.Cursor = Item;
            KeepCursorVisible(Row);
            break;
        }
    }
    // Nothing can be used while the page still slides in; it can right after.
    if (Selected == INDEX_NONE)
        Selected = Rows.IndexOfByPredicate([](const FRedFactionPageRow& Row) { return Row.Kind != ERedFactionPageRow::Note; });
}

int32 SRedFactionMenuPage::LineHeight() const
{
    const TSharedPtr<FRedFactionVfFont> Lines = ListFont.Get();
    return FMath::Max(Lines.IsValid() ? Lines->GetHeight() : 12, 8);
}

int32 SRedFactionMenuPage::VisibleLines(const FRedFactionPageRow& Row) const
{
    return FMath::Max(1, FMath::FloorToInt((Row.Bottom - Row.Top - 4.0f) / LineHeight()));
}

void SRedFactionMenuPage::KeepCursorVisible(FRedFactionPageRow& Row) const
{
    const int32 Lines = VisibleLines(Row), Count = Row.Count();
    Row.Cursor = FMath::Clamp(Row.Cursor, 0, FMath::Max(Count - 1, 0));
    Row.First = FMath::Clamp(Row.First, FMath::Max(Row.Cursor - Lines + 1, 0), Row.Cursor);
    Row.First = FMath::Clamp(Row.First, 0, FMath::Max(Count - Lines, 0));
}

void SRedFactionMenuPage::SelectRow(const int32 Index)
{
    if (Index == Selected || !Rows.IsValidIndex(Index) || !Rows[Index].CanUse()) return;
    Selected = Index;
    OnMoved.ExecuteIfBound();
}

bool SRedFactionMenuPage::Move(const int32 Direction)
{
    if (!Rows.IsValidIndex(Selected)) return false;
    FRedFactionPageRow& Row = Rows[Selected];
    if (Row.Kind == ERedFactionPageRow::List && Row.Count() > 0)
    {
        const int32 Next = Row.Cursor + Direction;
        if (Next >= 0 && Next < Row.Count())
        {
            Row.Cursor = Next;
            KeepCursorVisible(Row);
            OnMoved.ExecuteIfBound();
            return true;
        }
    }
    for (int32 Turn = 1; Turn <= Rows.Num(); ++Turn)
    {
        const int32 Next = (Selected + Direction * Turn + Rows.Num() * 2) % Rows.Num();
        if (!Rows[Next].CanUse()) continue;
        FRedFactionPageRow& Entered = Rows[Next];
        if (Entered.Kind == ERedFactionPageRow::List && Next != Selected && !Entered.ItemOn)
        {
            Entered.Cursor = Direction > 0 ? 0 : FMath::Max(Entered.Count() - 1, 0);
        }
        if (Entered.Kind == ERedFactionPageRow::List) KeepCursorVisible(Entered);
        SelectRow(Next);
        return true;
    }
    return false;
}

bool SRedFactionMenuPage::Step(const int32 Direction)
{
    if (!Rows.IsValidIndex(Selected) || !Rows[Selected].CanUse()) return false;
    FRedFactionPageRow& Row = Rows[Selected];
    switch (Row.Kind)
    {
    case ERedFactionPageRow::Slider:
        Row.SetAmount(FMath::Clamp(FMath::RoundToFloat(Row.Amount() * 20.0f + Direction) / 20.0f, 0.0f, 1.0f));
        break;
    case ERedFactionPageRow::List:
        if (!Row.PickItem || (Row.ItemCanBePicked && !Row.ItemCanBePicked(Row.Cursor))) return true;
        Row.PickItem(Row.Cursor, Direction);
        break;
    default:
        if (!Row.Step) return false;
        Row.Step(Direction);
        break;
    }
    OnChanged.ExecuteIfBound();
    return true;
}

bool SRedFactionMenuPage::Press()
{
    if (!Rows.IsValidIndex(Selected) || !Rows[Selected].CanUse()) return false;
    FRedFactionPageRow& Row = Rows[Selected];
    if (Row.Press)
    {
        // What is pressed may well replace this page.
        const TFunction<void()> Action = Row.Press;
        OnChanged.ExecuteIfBound();
        Action();
        return true;
    }
    if (Row.Kind == ERedFactionPageRow::Slider || Row.Kind == ERedFactionPageRow::Edit) return true;
    return Step(+1);
}

bool SRedFactionMenuPage::Type(const TCHAR Character)
{
    if (!Rows.IsValidIndex(Selected) || Rows[Selected].Kind != ERedFactionPageRow::Edit || !Rows[Selected].CanUse()) return false;
    FString* Edited = Rows[Selected].Edited;
    // The original's fonts have these letters and no others.
    if (!Edited || Character < 32 || Character > 126) return false;
    if (Edited->Len() < Rows[Selected].LongestEdit) Edited->AppendChar(Character);
    return true;
}

bool SRedFactionMenuPage::Erase()
{
    if (!Rows.IsValidIndex(Selected) || Rows[Selected].Kind != ERedFactionPageRow::Edit || !Rows[Selected].Edited) return false;
    if (!Rows[Selected].Edited->IsEmpty()) Rows[Selected].Edited->LeftChopInline(1);
    return true;
}

int32 SRedFactionMenuPage::RowAt(const FVector2f Point) const
{
    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        const FRedFactionPageRow& Row = Rows[Index];
        if (!Row.CanUse()) continue;
        if (Row.Kind == ERedFactionPageRow::List)
        {
            if (Point.X >= Row.Left && Point.X <= Row.Right + ScrollGap + ScrollWidth &&
                Point.Y >= Row.Top && Point.Y <= Row.Bottom) return Index;
            continue;
        }
        if (FMath::Abs(Point.Y - Row.Y) > 13.0f || Point.X < Row.LampX - 8.0f) continue;
        // Two buttons share a line; everything else has the line to itself.
        if (Row.Kind == ERedFactionPageRow::Button && Point.X > Row.Right + 4.0f) continue;
        return Index;
    }
    return INDEX_NONE;
}

void SRedFactionMenuPage::DragTo(FRedFactionPageRow& Row, const float X)
{
    const float Travel = Row.Right - Row.Left - KnobWidth;
    if (Travel > 0.0f) Row.SetAmount(FMath::Clamp((X - Row.Left - KnobWidth * 0.5f) / Travel, 0.0f, 1.0f));
}

void SRedFactionMenuPage::ClickAt(const FVector2f Point)
{
    const int32 Index = RowAt(Point);
    if (Index == INDEX_NONE) return;
    OnTaken.ExecuteIfBound();
    SelectRow(Index);
    FRedFactionPageRow& Row = Rows[Index];
    switch (Row.Kind)
    {
    case ERedFactionPageRow::Slider:
        if (Point.X < Row.Left - 6.0f || Point.X > Row.Right + 6.0f) return;
        Dragged = Index;
        DragTo(Row, Point.X);
        break;
    case ERedFactionPageRow::Cycle:
        Step(Point.X < Row.Left ? -1 : +1);
        break;
    case ERedFactionPageRow::List:
        if (Point.X > Row.Right)
        {
            const int32 Lines = VisibleLines(Row);
            const float Middle = (Row.Top + Row.Bottom) * 0.5f;
            const bool bEnd = Point.Y < Row.Top + ScrollEnd || Point.Y > Row.Bottom - ScrollEnd;
            Row.First = FMath::Clamp(Row.First + (Point.Y < Middle ? -1 : 1) * (bEnd ? 1 : Lines), 0, FMath::Max(Row.Count() - Lines, 0));
            Row.Cursor = FMath::Clamp(Row.Cursor, Row.First, FMath::Max(FMath::Min(Row.First + Lines, Row.Count()) - 1, 0));
            break;
        }
        {
            const int32 Item = Row.First + FMath::FloorToInt((Point.Y - Row.Top - 2.0f) / LineHeight());
            if (Item < 0 || Item >= Row.Count()) break;
            Row.Cursor = Item;
            Step(+1);
        }
        break;
    default:
        Press();
        break;
    }
}

FVector2f SRedFactionMenuPage::PointOf(const FGeometry& Geometry, const FPointerEvent& Event) const
{
    return FVector2f(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())) - FVector2f(PictureLeft, 0.0f);
}

FReply SRedFactionMenuPage::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (Event.GetEffectingButton() != EKeys::LeftMouseButton || Rows.IsEmpty()) return FReply::Unhandled();
    ClickAt(PointOf(Geometry, Event));
    return Dragged != INDEX_NONE ? FReply::Handled().CaptureMouse(AsShared()) : FReply::Handled();
}

FReply SRedFactionMenuPage::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
    if (Dragged == INDEX_NONE) return FReply::Unhandled();
    Dragged = INDEX_NONE;
    OnChanged.ExecuteIfBound();
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SRedFactionMenuPage::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (Rows.IsEmpty()) return FReply::Unhandled();
    const FVector2f Point = PointOf(Geometry, Event);
    if (Rows.IsValidIndex(Dragged) && HasMouseCapture())
    {
        DragTo(Rows[Dragged], Point.X);
        return FReply::Handled();
    }
    if (InUse.Get(true) && !Event.GetCursorDelta().IsNearlyZero()) SelectRow(RowAt(Point));
    return FReply::Unhandled();
}

FReply SRedFactionMenuPage::OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event)
{
    const int32 Index = RowAt(PointOf(Geometry, Event));
    if (!Rows.IsValidIndex(Index) || Rows[Index].Kind != ERedFactionPageRow::List) return FReply::Unhandled();
    FRedFactionPageRow& Row = Rows[Index];
    const int32 Lines = VisibleLines(Row);
    Row.First = FMath::Clamp(Row.First - FMath::RoundToInt(Event.GetWheelDelta()) * 2, 0, FMath::Max(Row.Count() - Lines, 0));
    Row.Cursor = FMath::Clamp(Row.Cursor, Row.First, FMath::Max(FMath::Min(Row.First + Lines, Row.Count()) - 1, 0));
    return FReply::Handled();
}

int32 SRedFactionMenuPage::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, const bool) const
{
    const TSharedPtr<FRedFactionVfFont> Text = Font.Get(), Small = ListFont.Get();
    if (!Art || !Text.IsValid() || !Small.IsValid()) return Layer;
    const bool bUsed = InUse.Get(true);
    const FLinearColor Tint = Style.GetColorAndOpacityTint();
    const auto Picture = [&](const FSlateBrush& Brush, const float X, const float Y)
    {
        if (Brush.GetResourceObject()) FSlateDrawElement::MakeBox(Out, Layer + 1, Geometry.ToPaintGeometry(
            FVector2f(Brush.GetImageSize()), FSlateLayoutTransform(FVector2f(X + PictureLeft, Y))), &Brush, ESlateDrawEffect::None, Tint);
    };
    const auto Fill = [&](const float X, const float Y, const float W, const float H, const FLinearColor& Color)
    {
        FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X + PictureLeft, Y))),
            FAppStyle::GetBrush("WhiteBrush"), ESlateDrawEffect::None, Color * Tint);
    };
    const auto Write = [&](const FRedFactionVfFont& With, const FString& Line, const float X, const float Middle, const FLinearColor& Color)
    {
        With.PaintLine(Out, Layer + 2, Geometry, FVector2f(X + PictureLeft, FMath::RoundToFloat(Middle - With.GetHeight() * 0.5f)), Line, Color * Tint);
    };
    // Never wider than its socket.
    const auto Shorten = [](const FRedFactionVfFont& With, FString Line, const float Room)
    {
        while (Line.Len() > 1 && With.Measure(Line).X > Room) Line.LeftChopInline(1);
        return Line;
    };

    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        const FRedFactionPageRow& Row = Rows[Index];
        const bool bUsable = Row.CanUse() || Row.Kind == ERedFactionPageRow::Note;
        const bool bLit = bUsed && Index == Selected && Row.CanUse();
        const FString Label = Row.LabelText ? Row.LabelText() : Row.Label;
        if (!Label.IsEmpty()) Write(*Text, Label, Row.LabelX, Row.Y, bUsable ? LabelColor : DimColor);
        if (bLit) Picture(Art->Lamp, Row.LampX - 7.0f, Row.Y - 14.0f);
        const FLinearColor Inside = !bUsable ? DimColor : bLit ? LitText : SocketText;
        switch (Row.Kind)
        {
        case ERedFactionPageRow::Slider:
        {
            const float X = Row.Left + FMath::Clamp(Row.Amount(), 0.0f, 1.0f) * (Row.Right - Row.Left - KnobWidth);
            Picture(bLit || Index == Dragged ? Art->KnobLit : Art->Knob, X, Row.Y - 10.0f);
            break;
        }
        case ERedFactionPageRow::Switch:
            // The switch picture starts at the lamp, left of the switch itself.
            if (Row.IsOn && Row.IsOn()) Picture(Art->SwitchOn, 113.0f, Row.Y - 13.0f);
            if (Row.Text)
            {
                const FString Value = Shorten(*Text, Row.Text(), Row.Right - Row.Left - 8.0f);
                Write(*Text, Value, (Row.Left + Row.Right - Text->Measure(Value).X) * 0.5f, Row.Y, Inside);
            }
            break;
        case ERedFactionPageRow::Cycle:
        {
            Picture(bLit ? Art->LeftLit : Art->Left, Row.Left - ArrowWidth + 3.0f, Row.Y - 13.0f);
            Picture(bLit ? Art->RightLit : Art->Right, Row.Right + 4.0f, Row.Y - 13.0f);
            const FString Value = Row.Text ? Row.Text() : FString();
            const FRedFactionVfFont& With = Text->Measure(Value).X <= Row.Right - Row.Left - 4.0f ? *Text : *Small;
            const FString Fitted = Shorten(With, Value, Row.Right - Row.Left - 4.0f);
            Write(With, Fitted, (Row.Left + Row.Right - With.Measure(Fitted).X) * 0.5f, Row.Y, Inside);
            break;
        }
        case ERedFactionPageRow::Edit:
        {
            FString Value = Row.Edited ? *Row.Edited : FString();
            while (Value.Len() > 1 && Text->Measure(Value).X > Row.Right - Row.Left - 16.0f) Value.RightChopInline(1);
            Write(*Text, Value, Row.Left + 6.0f, Row.Y, Inside);
            if (bLit && FMath::Fmod(FPlatformTime::Seconds(), 1.0) < 0.55)
                Fill(Row.Left + 8.0f + Text->Measure(Value).X, Row.Y - 7.0f, 2.0f, 14.0f, LitText);
            break;
        }
        case ERedFactionPageRow::Button:
        case ERedFactionPageRow::Note:
            if (Row.Text && Row.Right > Row.Left)
            {
                const FString Value = Row.Text();
                const FRedFactionVfFont& With = Text->Measure(Value).X <= Row.Right - Row.Left - 4.0f ? *Text : *Small;
                const FString Fitted = Shorten(With, Value, Row.Right - Row.Left - 4.0f);
                Write(With, Fitted, (Row.Left + Row.Right - With.Measure(Fitted).X) * 0.5f, Row.Y, Inside);
            }
            break;
        case ERedFactionPageRow::List:
        {
            // Darker behind small letters, so they stand out from the picture.
            Fill(Row.Left, Row.Top, Row.Right - Row.Left, Row.Bottom - Row.Top, FLinearColor(0.0f, 0.0f, 0.0f, 0.62f));
            const int32 Count = Row.Count(), Lines = VisibleLines(Row), Tall = LineHeight();
            for (int32 Line = 0; Line < Lines && Row.First + Line < Count; ++Line)
            {
                const int32 Item = Row.First + Line;
                const float Middle = Row.Top + 2.0f + (Line + 0.5f) * Tall;
                const bool bChosen = Row.ItemOn && Row.ItemOn(Item);
                const bool bAt = bLit && Item == Row.Cursor;
                if (bAt) Fill(Row.Left + 1.0f, Middle - Tall * 0.5f, Row.Right - Row.Left - 2.0f, Tall, FLinearColor(0.02f, 0.16f, 0.18f));
                TArray<FString> Columns;
                Row.Item(Item).ParseIntoArray(Columns, TEXT("\t"), false);
                for (int32 Column = 0; Column < Columns.Num(); ++Column)
                {
                    const float Wide = Row.Right - Row.Left - 10.0f, Even = Wide / Columns.Num();
                    const bool bPlaced = Row.ColumnPlaces.IsValidIndex(Column);
                    const float From = bPlaced ? Row.ColumnPlaces[Column] : Column * Even;
                    const float Room = !bPlaced ? Even : (Row.ColumnPlaces.IsValidIndex(Column + 1) ? Row.ColumnPlaces[Column + 1] : Wide) - From;
                    Write(*Small, Shorten(*Small, Columns[Column], Room - 4.0f), Row.Left + 6.0f + From, Middle,
                        bAt ? LitText : bChosen ? FLinearColor(0.10f, 0.85f, 0.95f) : SocketText);
                }
            }
            if (Row.bHasScrollBar)
            {
                const float X = Row.Right + ScrollGap;
                Picture(Art->Up, X - 3.0f, Row.Top - 1.0f);
                Picture(Art->Down, X - 3.0f, Row.Bottom - 18.0f);
                if (Count > Lines)
                {
                    const float Room = Row.Bottom - Row.Top - ScrollEnd * 2.0f - 14.0f;
                    Picture(Art->ListKnob, X, Row.Top + ScrollEnd + 1.0f + Room * Row.First / (Count - Lines));
                }
            }
            break;
        }
        default:
            break;
        }
    }
    return Layer + 2;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMenuPageTest, "UnrealRed.MainMenu.OptionPage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMenuPageTest::RunTest(const FString&)
{
    float Volume = 0.5f;
    bool bOn = false, bUsable = false;
    int32 Choice = 0, Picked = INDEX_NONE, Pressed = 0;
    FString Name = TEXT("Ab");
    TArray<FRedFactionPageRow> Rows;
    Rows.AddDefaulted(7);
    Rows[0].Kind = ERedFactionPageRow::Note;
    Rows[1].Kind = ERedFactionPageRow::Slider; Rows[1].Y = 30; Rows[1].Left = 100; Rows[1].Right = 212;
    Rows[1].LampX = 80; Rows[1].Amount = [&] { return Volume; }; Rows[1].SetAmount = [&](const float New) { Volume = New; };
    Rows[2].Kind = ERedFactionPageRow::Switch; Rows[2].Y = 60; Rows[2].IsOn = [&] { return bOn; };
    Rows[2].Step = [&](int32) { bOn = !bOn; }; Rows[2].Enabled = [&] { return bUsable; };
    Rows[3].Kind = ERedFactionPageRow::Cycle; Rows[3].Y = 90; Rows[3].Left = 150; Rows[3].Right = 250;
    Rows[3].Step = [&](const int32 Way) { Choice += Way; };
    Rows[4].Kind = ERedFactionPageRow::Edit; Rows[4].Y = 120; Rows[4].Edited = &Name; Rows[4].LongestEdit = 3;
    Rows[5].Kind = ERedFactionPageRow::List; Rows[5].Left = 100; Rows[5].Right = 300; Rows[5].Top = 150; Rows[5].Bottom = 190;
    Rows[5].Count = [] { return 5; }; Rows[5].Item = [](const int32 Item) { return FString::FromInt(Item); };
    Rows[5].PickItem = [&](const int32 Item, int32) { Picked = Item; };
    Rows[6].Kind = ERedFactionPageRow::Button; Rows[6].Y = 220; Rows[6].Left = 150; Rows[6].Right = 250; Rows[6].Press = [&] { ++Pressed; };
    const TSharedRef<SRedFactionMenuPage> Page = SNew(SRedFactionMenuPage);
    Page->SetRows(MoveTemp(Rows));

    TestEqual(TEXT("The page starts on its first control"), Page->GetSelected(), 1);
    Page->Step(+1);
    TestEqual(TEXT("Right moves a slider one notch"), Volume, 0.55f, 0.001f);
    for (int32 Turn = 0; Turn < 20; ++Turn) Page->Step(-1);
    TestEqual(TEXT("A slider stops at its end"), Volume, 0.0f);
    Page->Move(+1);
    TestEqual(TEXT("A control that cannot be used is passed over"), Page->GetSelected(), 3);
    Page->Step(-1);
    Page->Press();
    Page->Press();
    TestEqual(TEXT("Left and accept turn a choice both ways"), Choice, 1);
    Page->Move(+1);
    TestTrue(TEXT("Letters are typed into a name"), Page->Type('c') && Page->Type('d') && Name == TEXT("Abc"));
    TestFalse(TEXT("Letters the original font lacks are refused"), Page->Type(0x00E9));
    TestTrue(TEXT("A letter can be erased"), Page->Erase() && Name == TEXT("Ab"));
    Page->Move(+1);
    Page->Move(+1);
    TestEqual(TEXT("Down walks through a list first"), Page->GetSelected(), 5);
    Page->Press();
    TestEqual(TEXT("Accept picks the list's line"), Picked, 1);
    for (int32 Turn = 0; Turn < 4; ++Turn) Page->Move(+1);
    TestEqual(TEXT("and leaves it at its end"), Page->GetSelected(), 6);
    Page->Press();
    TestEqual(TEXT("Accept presses a button once"), Pressed, 1);
    Page->Move(+1);
    TestEqual(TEXT("The page goes round"), Page->GetSelected(), 1);

    Page->ClickAt(FVector2f(212.0f, 32.0f));
    TestEqual(TEXT("A click sets a slider"), Volume, 1.0f);
    bUsable = true;
    Page->ClickAt(FVector2f(300.0f, 62.0f));
    TestTrue(TEXT("A click on its name turns a switch"), bOn);
    Page->ClickAt(FVector2f(130.0f, 90.0f));
    TestEqual(TEXT("A click on the left arrow goes back"), Choice, 0);
    Page->ClickAt(FVector2f(120.0f, 155.0f));
    TestTrue(TEXT("A click picks the line under it"), Picked >= 0 && Picked < 5);
    TestFalse(TEXT("An empty page uses nothing"), [&] { Page->Clear(); return Page->Move(1) || Page->Step(1) || Page->Press() || Page->Type('x'); }());
    bool bOpen = false;
    TArray<FRedFactionPageRow> Sliding;
    Sliding.AddDefaulted(2);
    for (FRedFactionPageRow& Row : Sliding)
    {
        Row.Kind = ERedFactionPageRow::Cycle;
        Row.Enabled = [&bOpen] { return bOpen; };
        Row.Step = [&](const int32 Way) { Choice += Way; };
    }
    Page->SetRows(MoveTemp(Sliding));
    bOpen = true;
    Choice = 0;
    Page->Move(+1);
    Page->Step(+1);
    TestEqual(TEXT("A page set up before it may be used still answers the keys"), Choice, 1);
    return !HasAnyErrors();
}
#endif
