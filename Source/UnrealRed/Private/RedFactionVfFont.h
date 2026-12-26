#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

class UTexture2D;

struct FRedFactionVfKerningPair
{
    uint8 CurrentGlyph = 0;
    uint8 NextGlyph = 0;
    int8 Adjustment = 0;
};

struct FRedFactionVfGlyph
{
    int32 Advance = 0;
    int32 BitmapWidth = 0;
    int32 BitmapOffset = 0;
    int16 KerningStart = -1;
    int16 Unknown = 0;
    int32 AtlasX = 0;
    int32 AtlasY = 0;
};

struct FRedFactionVfDecodedData
{
    int32 Version = 0;
    int32 PixelFormat = 0;
    int32 GlyphCount = 0;
    int32 FirstCharacter = 0;
    int32 DefaultAdvance = 0;
    int32 Height = 0;
    int32 BitmapSize = 0;
    int32 AtlasWidth = 0;
    int32 AtlasHeight = 0;
    TArray<FRedFactionVfKerningPair> KerningPairs;
    TArray<FRedFactionVfGlyph> Glyphs;
    TArray<uint8> AtlasBgraPixels;
};

class FRedFactionVfFont : public TSharedFromThis<FRedFactionVfFont>
{
public:
    static bool DecodeBytes(const TArray<uint8>& Bytes, FRedFactionVfDecodedData& OutData, FString& OutError);
    static bool Create(const FString& LogicalName, const TArray<uint8>& Bytes, TSharedPtr<FRedFactionVfFont>& OutFont, FString& OutError);

    int32 GetHeight() const { return Data.Height; }
    int32 GetFirstCharacter() const { return Data.FirstCharacter; }
    int32 GetGlyphCount() const { return Data.GlyphCount; }
    int32 GetAtlasWidth() const { return Data.AtlasWidth; }
    int32 GetAtlasHeight() const { return Data.AtlasHeight; }
    UTexture2D* GetAtlasTexture() const { return AtlasTexture.Get(); }
    FVector2D Measure(const FString& Text) const;
    FString Wrap(const FString& Text, float MaximumWidth) const;
    int32 GetAdvance(uint8 Character, uint8 NextCharacter) const;
    // One line, its top left corner at Origin.
    void PaintLine(class FSlateWindowElementList& OutDrawElements, int32 LayerId, const struct FGeometry& Geometry,
        FVector2f Origin, const FString& Line, const FLinearColor& Tint) const;
    const FRedFactionVfGlyph* FindGlyph(uint8 Character) const;
    const FSlateBrush* FindGlyphBrush(uint8 Character) const;

private:
    bool InitializeTexture(const FString& LogicalName, FString& OutError);

    FRedFactionVfDecodedData Data;
    TStrongObjectPtr<UTexture2D> AtlasTexture;
    TArray<FSlateBrush> GlyphBrushes;
};

class SRedFactionVfText : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SRedFactionVfText)
        : _Text(FText::GetEmpty())
        , _ColorAndOpacity(FSlateColor::UseForeground())
        , _HorizontalAlignment(HAlign_Left)
        , _VerticalAlignment(VAlign_Top)
        , _WrapWidth(0.0f)
    {
    }
        SLATE_ATTRIBUTE(TSharedPtr<FRedFactionVfFont>, Font)
        SLATE_ATTRIBUTE(FText, Text)
        SLATE_ATTRIBUTE(FSlateColor, ColorAndOpacity)
        SLATE_ARGUMENT(EHorizontalAlignment, HorizontalAlignment)
        SLATE_ARGUMENT(EVerticalAlignment, VerticalAlignment)
        SLATE_ARGUMENT(float, WrapWidth)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);

    virtual int32 OnPaint(
        const FPaintArgs& Args,
        const FGeometry& AllottedGeometry,
        const FSlateRect& MyCullingRect,
        FSlateWindowElementList& OutDrawElements,
        int32 LayerId,
        const FWidgetStyle& InWidgetStyle,
        bool bParentEnabled) const override;
    virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
    TAttribute<TSharedPtr<FRedFactionVfFont>> Font;
    TAttribute<FText> Text;
    TAttribute<FSlateColor> ColorAndOpacity;
    EHorizontalAlignment HorizontalAlignment = HAlign_Left;
    EVerticalAlignment VerticalAlignment = VAlign_Top;
    float WrapWidth = 0.0f;
};
