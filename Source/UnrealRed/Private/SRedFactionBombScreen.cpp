#include "SRedFactionBombScreen.h"

#include "Components/AudioComponent.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionImportLibrary.h"
#include "Rendering/DrawElements.h"
#include "Sound/SoundWaveProcedural.h"
#include "Styling/CoreStyle.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionBomb, Log, All);

namespace RedFactionBombScreenPrivate
{
    // The original paints everything on a screen of this size and stretches it.
    const FVector2f Screen(640.0f, 448.0f);
    const TCHAR* const ArrowNames[] = {TEXT("up"), TEXT("right"), TEXT("left"), TEXT("down")};
    // What reacts to the mouse, and where the lit button is painted.
    const FBox2f ArrowAreas[] = {
        FBox2f(FVector2f(373, 320), FVector2f(427, 340)), FBox2f(FVector2f(427, 340), FVector2f(456, 377)),
        FBox2f(FVector2f(345, 340), FVector2f(373, 377)), FBox2f(FVector2f(373, 377), FVector2f(427, 396))};
    const FVector2f ArrowPlaces[] = {FVector2f(386, 322), FVector2f(426, 344), FVector2f(344, 344), FVector2f(387, 366)};
    constexpr float FirstPlaces[] = {271, 346, 419, 492};
    constexpr float SecondPlaces[] = {276, 311, 346, 381, 416, 451, 486};
    constexpr float DoorEdge = 295.0f;
    constexpr float DefusedSeconds = 2.5f;
}

void SRedFactionBombScreen::Construct(const FArguments& Args)
{
    using namespace RedFactionBombScreenPrivate;
    Owner = Args._Owner;
    FRandomStream Random(FPlatformTime::Cycles());
    Bomb.Start(Args._Difficulty, Random);
    Help = TEXT("Use the mouse, the arrow keys or the directional pad to enter the defuse code.");
    TArray<FString> Names = {TEXT("bombbackground"), TEXT("bomb_defuse_door"), TEXT("bomb_defuse_red_glow"), TEXT("bomb_defuse_green_glow"),
        TEXT("bomb_defuse_digit_colon"), TEXT("bomb_defuse_digit_period"), TEXT("paused")};
    for (int32 Digit = 0; Digit < 10; ++Digit) Names.Add(FString::Printf(TEXT("bomb_defuse_digit_small_%d"), Digit));
    for (const TCHAR* Arrow : ArrowNames)
        for (const TCHAR* Form : {TEXT("%sbright"), TEXT("%sdull"), TEXT("bomb_%s")})
            Names.Add(FString(Form).Replace(TEXT("%s"), Arrow));
    for (const FString& Name : Names)
    {
        UTexture2D* Texture = nullptr;
        bool bAlpha = false;
        FString Found, Error;
        if (!URedFactionImportLibrary::LoadVirtualTexturePreview(Owner.Get(), Name + TEXT(".tga"), Texture, bAlpha, Found, Error) || !Texture)
        {
            UE_LOG(LogRedFactionBomb, Warning, TEXT("No picture %s: %s"), *Name, *Error);
            continue;
        }
        Textures.Add(TStrongObjectPtr<UTexture2D>(Texture));
        const TSharedPtr<FSlateBrush> Brush = MakeShared<FSlateBrush>();
        Brush->SetResourceObject(Texture);
        Brush->ImageSize = FVector2D(Texture->GetSizeX(), Texture->GetSizeY());
        Brush->DrawAs = ESlateBrushDrawType::Image;
        Brush->ImageType = bAlpha ? ESlateBrushImageType::FullColor : ESlateBrushImageType::Linear;
        Pictures.Add(Name, Brush);
    }
    TickVoice.Reset(Play(TEXT("bomb_tick.wav"), true));
}

SRedFactionBombScreen::~SRedFactionBombScreen()
{
    if (UAudioComponent* Voice = TickVoice.Get()) Voice->Stop();
}

UAudioComponent* SRedFactionBombScreen::Play(const TCHAR* FileName, const bool bLoop)
{
    ARedFactionBrowserPlayerController* Controller = Owner.Get();
    USoundWaveProcedural* Wave = nullptr;
    FString Error;
    if (!Controller || !FApp::CanEverRenderAudio() ||
        !FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(Controller, FileName, Wave, Error, bLoop, Controller) || !Wave)
    {
        if (!Error.IsEmpty()) UE_LOG(LogRedFactionBomb, Warning, TEXT("No sound %s: %s"), FileName, *Error);
        return nullptr;
    }
    auto* Voice = NewObject<UAudioComponent>(Controller, NAME_None, RF_Transient);
    Voice->bAutoActivate = false;
    Voice->bAllowSpatialization = false;
    Voice->bIsUISound = true; // The level stands still behind the screen.
    Voice->SetSound(Wave);
    Voice->RegisterComponent();
    Voice->Play();
    return Voice;
}

void SRedFactionBombScreen::PlayAll(const TArray<const TCHAR*>& Names)
{
    for (const TCHAR* Name : Names)
        if (UAudioComponent* Voice = Play(Name)) Voices.Add(TStrongObjectPtr<UAudioComponent>(Voice));
}

void SRedFactionBombScreen::Press(const FRedFactionBomb::EArrow Arrow)
{
    if (bPaused || bClosed) return;
    TArray<const TCHAR*> Sounds;
    Bomb.Press(Arrow, Sounds);
    PlayAll(Sounds);
    Pressed = Arrow;
    PressedSeconds = 0.15f;
}

void SRedFactionBombScreen::Tick(const FGeometry& Geometry, const double Now, const float DeltaSeconds)
{
    SLeafWidget::Tick(Geometry, Now, DeltaSeconds);
    if (bPaused || bClosed) return;
    // A long picture change must not eat the clock.
    const float Step = FMath::Min(DeltaSeconds, 0.25f);
    Age += Step;
    PressedSeconds = FMath::Max(PressedSeconds - Step, 0.0f);
    TArray<const TCHAR*> Sounds;
    Bomb.Advance(Step, Sounds);
    PlayAll(Sounds);
    if (!Bomb.IsTicking() && TickVoice.IsValid())
    {
        TickVoice->Stop();
        TickVoice.Reset();
    }
    if (Bomb.Stage == FRedFactionBomb::EStage::Defused && (EndSeconds += Step) >= RedFactionBombScreenPrivate::DefusedSeconds) bClosed = true;
    if (Bomb.Stage == FRedFactionBomb::EStage::Exploded && (White += 425.0f * Step) >= 255.0f)
    {
        White = 255.0f;
        bClosed = true;
    }
    if (bClosed && Owner.IsValid())
    {
        const bool bDefused = Bomb.Stage == FRedFactionBomb::EStage::Defused;
        const TWeakObjectPtr<ARedFactionBrowserPlayerController> Controller = Owner;
        // Not while Slate walks its widgets.
        Controller->GetWorldTimerManager().SetTimerForNextTick([Controller, bDefused]()
            { if (Controller.IsValid()) Controller->FinishBomb(bDefused); });
    }
    Invalidate(EInvalidateWidgetReason::Paint);
}

const FSlateBrush* SRedFactionBombScreen::FindPicture(const FString& Name) const
{
    const TSharedPtr<FSlateBrush>* Brush = Pictures.Find(Name);
    return Brush ? Brush->Get() : nullptr;
}

int32 SRedFactionBombScreen::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out,
    int32 Layer, const FWidgetStyle&, bool) const
{
    using namespace RedFactionBombScreenPrivate;
    const FVector2f Scale = FVector2f(Geometry.GetLocalSize()) / Screen;
    const auto Paint = [&](const FString& Name, const float X, const float Y, const bool bGlow = false)
    {
        const FSlateBrush* Brush = FindPicture(Name);
        if (!Brush) return;
        FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(FVector2f(Brush->ImageSize) * Scale, FSlateLayoutTransform(FVector2f(X, Y) * Scale)),
            Brush, bGlow ? ESlateDrawEffect::None : ESlateDrawEffect::NoBlending);
    };
    const FSlateBrush* Plain = FCoreStyle::Get().GetBrush("GenericWhiteBox");
    FSlateDrawElement::MakeBox(Out, Layer++, Geometry.ToPaintGeometry(), Plain, ESlateDrawEffect::None, FLinearColor::Black);
    Paint(TEXT("bombbackground"), 0, 0);
    ++Layer;

    const bool bBehindDoor = Bomb.Stage != FRedFactionBomb::EStage::First;
    const auto PaintCode = [&](const TArray<uint8>& Code, const float* Places, const float Y, const int32 Lit, const bool bDull)
    {
        for (int32 Index = 0; Index < Code.Num(); ++Index)
        {
            if (Index < Lit) Paint(FString(ArrowNames[Code[Index]]) + TEXT("bright"), Places[Index], Y);
            else if (bDull) Paint(FString(ArrowNames[Code[Index]]) + TEXT("dull"), Places[Index], Y);
        }
    };
    // Only what has been entered shows: the code itself has to be found out.
    PaintCode(Bomb.First, FirstPlaces, 120, bBehindDoor ? 0 : Bomb.Entered, bBehindDoor);
    if (bBehindDoor) PaintCode(Bomb.Second, SecondPlaces, 230, Bomb.Entered, false);
    ++Layer;
    if (Bomb.Stage == FRedFactionBomb::EStage::First || Bomb.Stage == FRedFactionBomb::EStage::Door)
        if (const FSlateBrush* Door = FindPicture(TEXT("bomb_defuse_door")))
        {
            // It sinks behind the plate with the buttons.
            Out.PushClip(FSlateClippingZone(Geometry.ToPaintGeometry(FVector2f(640.0f, DoorEdge) * Scale, FSlateLayoutTransform())));
            FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(FVector2f(Door->ImageSize) * Scale,
                FSlateLayoutTransform(FVector2f(244.0f, Bomb.DoorY) * Scale)), Door);
            Out.PopClip();
        }
    ++Layer;
    Paint(Bomb.Entered > 0 || Bomb.Stage == FRedFactionBomb::EStage::Defused ? TEXT("bomb_defuse_green_glow") : TEXT("bomb_defuse_red_glow"), 78, 130, true);

    const int32 Hundredths = FMath::FloorToInt(Bomb.SecondsLeft * 100.0f);
    const auto Digit = [&](const int32 Value, const float X) { Paint(FString::Printf(TEXT("bomb_defuse_digit_small_%d"), Value % 10), X, 61); };
    const int32 Minutes = Hundredths / 6000, Seconds = Hundredths / 100 % 60, Parts = Hundredths % 100;
    Digit(0, 292); Digit(0, 317);
    Paint(TEXT("bomb_defuse_digit_colon"), 341, 61);
    Digit(Minutes / 10, 348); Digit(Minutes, 373);
    Paint(TEXT("bomb_defuse_digit_colon"), 398, 61);
    Digit(Seconds / 10, 405); Digit(Seconds, 430);
    Paint(TEXT("bomb_defuse_digit_period"), 455, 61);
    Digit(Parts / 10, 463); Digit(Parts, 488);
    ++Layer;
    const int32 Lit = PressedSeconds > 0.0f ? Pressed : Hovered;
    if (Lit != INDEX_NONE && Bomb.TakesInput()) Paint(FString(TEXT("bomb_")) + ArrowNames[Lit], ArrowPlaces[Lit].X, ArrowPlaces[Lit].Y, true);
    ++Layer;
    if (Age < 10.0f && !Help.IsEmpty())
    {
        const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", FMath::Max(FMath::RoundToInt(9.0f * Scale.Y), 8));
        const FVector2f Size(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Help, Font));
        FSlateDrawElement::MakeText(Out, Layer, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(
            FVector2f((Geometry.GetLocalSize().X - Size.X) * 0.5f, 13.0f * Scale.Y))), Help, Font, ESlateDrawEffect::None, FLinearColor(0.2f, 1.0f, 0.3f));
    }
    if (bPaused) Paint(TEXT("paused"), 192, 208, true);
    ++Layer;
    if (White > 0.0f)
        FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(), Plain, ESlateDrawEffect::None, FLinearColor(1, 1, 1, White / 255.0f));
    return Layer;
}

int32 SRedFactionBombScreen::FindArrow(const FGeometry& Geometry, const FPointerEvent& Event) const
{
    using namespace RedFactionBombScreenPrivate;
    const FVector2f Point = FVector2f(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())) * Screen / FVector2f(Geometry.GetLocalSize());
    for (int32 Index = 0; Index < 4; ++Index) if (ArrowAreas[Index].IsInside(Point)) return Index;
    return INDEX_NONE;
}

FReply SRedFactionBombScreen::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    const int32 Arrow = FindArrow(Geometry, Event);
    if (Arrow != INDEX_NONE) Press(static_cast<FRedFactionBomb::EArrow>(Arrow));
    return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::SetDirectly);
}

FReply SRedFactionBombScreen::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
    Hovered = FindArrow(Geometry, Event);
    return FReply::Handled();
}

FReply SRedFactionBombScreen::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    if (Event.IsRepeat()) return FReply::Handled();
    const FKey Key = Event.GetKey();
    if (Key == EKeys::Escape || Key == EKeys::Gamepad_Special_Right)
    {
        bPaused = !bPaused;
        if (TickVoice.IsValid()) TickVoice->SetPaused(bPaused);
        for (const TStrongObjectPtr<UAudioComponent>& Voice : Voices) if (Voice.IsValid()) Voice->SetPaused(bPaused);
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    else if (Key == EKeys::Up || Key == EKeys::W || Key == EKeys::Gamepad_DPad_Up) Press(FRedFactionBomb::Up);
    else if (Key == EKeys::Down || Key == EKeys::S || Key == EKeys::Gamepad_DPad_Down) Press(FRedFactionBomb::Down);
    else if (Key == EKeys::Left || Key == EKeys::A || Key == EKeys::Gamepad_DPad_Left) Press(FRedFactionBomb::Left);
    else if (Key == EKeys::Right || Key == EKeys::D || Key == EKeys::Gamepad_DPad_Right) Press(FRedFactionBomb::Right);
    return FReply::Handled();
}

FReply SRedFactionBombScreen::OnKeyUp(const FGeometry&, const FKeyEvent&)
{
    return FReply::Handled();
}
