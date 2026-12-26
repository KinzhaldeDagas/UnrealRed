#include "RedFactionVRGovernor.h"

#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

void FRedFactionVRGovernor::Tick(const float GpuMs, const float FrameMs)
{
    if (!FMath::IsFinite(GpuMs) || GpuMs <= 0.0f || GpuMs > 200.0f) return;
    // Rises are believed quickly, falls slowly.
    Load = Load <= 0.0f ? GpuMs : FMath::Lerp(Load, GpuMs, GpuMs > Load ? 0.35f : 0.08f);
    ++SinceSaving;
    if (SettleFrames > 0) { --SettleFrames; return; }

    const bool bLate = FrameMs > 1000.0f / RefreshRate * 1.2f && GpuMs > BudgetMs;
    if (Load > BudgetMs || bLate)
    {
        CalmFrames = 0;
        if (Scale > SmallestScale + 0.001f)
        {
            // Part of a frame's work does not depend on the picture's size, so
            // a step has to be larger than the plain square root.
            const float Step = FMath::Clamp(FMath::Pow(BudgetMs / FMath::Max(Load, GpuMs), 0.75f), 0.82f, 0.985f);
            Scale = FMath::Max(Scale * Step, SmallestScale);
            Load *= Step;
            SettleFrames = 4;   // the measurement is that far behind
            LateFrames = 0;
        }
        else if (Saving < 2 && ++LateFrames > 30)
        {
            ++Saving;
            SinceSaving = LateFrames = 0;
            SettleFrames = 30;
        }
        return;
    }
    LateFrames = FMath::Max(LateFrames - 1, 0);
    if (Load < BudgetMs * 0.86f && ++CalmFrames > 20)
    {
        CalmFrames = 0;
        SettleFrames = 4;
        if (Scale < 1.0f) Scale = FMath::Min(Scale * 1.02f, 1.0f);
    }
    // Effects come back only after a quiet while, so they do not flicker.
    if (Saving > 0 && Scale > 0.8f && SinceSaving > 75 * 20)
    {
        --Saving;
        SinceSaving = 0;
        SettleFrames = 30;
    }
}

float FRedFactionVRGovernor::ResolveWindowShare(const FIntPoint Window)
{
    if (Window.X <= 0 || Window.Y <= 0) return 1.0f;
    return FMath::Clamp(FMath::Sqrt(PanelPixels / (static_cast<float>(Window.X) * Window.Y)), 0.25f, 1.0f);
}

class SRedFactionVRStamp final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SRedFactionVRStamp) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, TFunction<uint32()> InBits)
    {
        Bits = MoveTemp(InBits);
        ForceVolatile(true);
        SetVisibility(EVisibility::HitTestInvisible);
    }
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
    virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out,
        const int32 Layer, const FWidgetStyle&, bool) const override
    {
        const uint32 Cells = Bits ? Bits() : 0;
        if (!Cells) return Layer;
        const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
        const double Width = Geometry.GetLocalSize().X, Cell = Width / 256.0, Top = Geometry.GetLocalSize().Y - Cell;
        const auto Box = [&](const int32 At, const double From, const double Cellwidth, const FLinearColor& Tint)
        {
            FSlateDrawElement::MakeBox(Out, At, Geometry.ToPaintGeometry(FVector2D(Cellwidth, Cell), FSlateLayoutTransform(FVector2D(From, Top))),
                White, ESlateDrawEffect::NoPixelSnapping, Tint);
        };
        Box(Layer, Width / 16.0, Cell * 32.0, FLinearColor::Black);
        for (int32 Index = 0; Index < 32; ++Index)
            if (Cells >> (31 - Index) & 1) Box(Layer + 1, Width / 16.0 + Index * Cell, Cell, FLinearColor::White);
        return Layer + 1;
    }
private:
    TFunction<uint32()> Bits;
};

TSharedRef<SWidget> MakeRedFactionVRStamp(TFunction<uint32()> Bits) { return SNew(SRedFactionVRStamp, MoveTemp(Bits)); }

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionVRGovernorTest, "UnrealRed.VR.Governor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionVRGovernorTest::RunTest(const FString&)
{
    // A scene with a fixed part and a part that follows the picture's size,
    // measured three frames late as the real one is.
    struct FScene
    {
        FRedFactionVRGovernor Governor;
        TArray<float> Late = {6.0f, 6.0f, 6.0f};
        float Fixed = 3.0f, PerPicture = 9.0f;
        float Cost() const { return (Fixed + PerPicture * FMath::Square(Governor.GetScale())) * (1.0f - 0.2f * Governor.GetSaving()); }
        int32 Run(const int32 Frames)
        {
            int32 Missed = 0;
            for (int32 Frame = 0; Frame < Frames; ++Frame)
            {
                const float Now = Cost();
                Late.Add(Now);
                Missed += Now > 1000.0f / FRedFactionVRGovernor::RefreshRate;
                Governor.Tick(Late[Late.Num() - 4], FMath::Max(Now, 13.3f));
            }
            return Missed;
        }
    };
    FScene Easy;
    Easy.PerPicture = 4.0f;
    Easy.Run(2000);
    TestEqual(TEXT("An easy scene is drawn in full"), Easy.Governor.GetScale(), 1.0f);
    TestEqual(TEXT("with every effect"), Easy.Governor.GetSaving(), 0);
    Easy.PerPicture = 22.0f;
    TestTrue(TEXT("A sudden load is caught within a fifth of a second"), Easy.Run(600) <= 15);
    TestTrue(TEXT("and stays inside the budget"), Easy.Cost() <= FRedFactionVRGovernor::BudgetMs + 0.2f);
    const float Held = Easy.Governor.GetScale();
    Easy.Run(300);
    TestEqual(TEXT("The size settles"), Easy.Governor.GetScale(), Held, 0.03f);
    FScene Hard;
    Hard.Fixed = 10.0f;
    Hard.PerPicture = 12.0f;
    Hard.Run(1500);
    TestTrue(TEXT("Effects are taken back when size is not enough"), Hard.Governor.GetSaving() > 0);
    TestTrue(TEXT("which gets it under the budget"), Hard.Cost() <= FRedFactionVRGovernor::BudgetMs + 0.2f);
    FRedFactionVRGovernor Broken;
    Broken.Tick(0.0f, 13.0f);
    Broken.Tick(NAN, 13.0f);
    TestEqual(TEXT("A missing measurement changes nothing"), Broken.GetScale(), 0.75f);
    TestEqual(TEXT("A Retina window builds no more than the panel shows"),
        FRedFactionVRGovernor::ResolveWindowShare({3840, 2160}), 0.5f, 0.001f);
    TestEqual(TEXT("A small window is built in full"), FRedFactionVRGovernor::ResolveWindowShare({1280, 720}), 1.0f);
    return !HasAnyErrors();
}
#endif
