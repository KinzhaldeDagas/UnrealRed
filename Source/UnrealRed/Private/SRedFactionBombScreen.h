#pragma once

#include "CoreMinimal.h"
#include "Components/AudioComponent.h"
#include "Engine/Texture2D.h"
#include "RedFactionBomb.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

class ARedFactionBrowserPlayerController;

/** The bomb as the player sees it, painted from the pictures of the install. */
class SRedFactionBombScreen : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SRedFactionBombScreen) {}
        SLATE_ARGUMENT(TWeakObjectPtr<ARedFactionBrowserPlayerController>, Owner)
        SLATE_ARGUMENT(int32, Difficulty)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    virtual ~SRedFactionBombScreen() override;

    virtual void Tick(const FGeometry& Geometry, double Now, float DeltaSeconds) override;
    virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling, FSlateWindowElementList& Out,
        int32 Layer, const FWidgetStyle& Style, bool bParentEnabled) const override;
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(640, 448); }
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    virtual FReply OnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event) override;
    virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override { return FCursorReply::Cursor(EMouseCursor::Default); }

    const FRedFactionBomb& GetBomb() const { return Bomb; }
    void Press(FRedFactionBomb::EArrow Arrow);

private:
    int32 FindArrow(const FGeometry& Geometry, const FPointerEvent& Event) const;
    const FSlateBrush* FindPicture(const FString& Name) const;
    UAudioComponent* Play(const TCHAR* FileName, bool bLoop = false);
    void PlayAll(const TArray<const TCHAR*>& Names);

    TWeakObjectPtr<ARedFactionBrowserPlayerController> Owner;
    FRedFactionBomb Bomb;
    TMap<FString, TSharedPtr<FSlateBrush>> Pictures;
    TArray<TStrongObjectPtr<UTexture2D>> Textures;
    TArray<TStrongObjectPtr<UAudioComponent>> Voices;
    TStrongObjectPtr<UAudioComponent> TickVoice;
    FString Help;
    float Age = 0.0f;
    float EndSeconds = 0.0f;
    float White = 0.0f;
    int32 Hovered = INDEX_NONE;
    int32 Pressed = INDEX_NONE;
    float PressedSeconds = 0.0f;
    bool bPaused = false;
    bool bClosed = false;
};
