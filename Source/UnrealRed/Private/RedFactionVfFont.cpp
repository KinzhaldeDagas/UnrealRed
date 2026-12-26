#include "RedFactionVfFont.h"

#include "Engine/Texture2D.h"
#include "Rendering/DrawElements.h"

namespace
{
    constexpr int32 RfAlphaPixelFormat = 15;
    constexpr int32 RfArgb4444PixelFormat = 0x0F0F0F0F;
    constexpr int32 RfPalettedPixelFormat = -16;

    class FVfByteReader
    {
    public:
        explicit FVfByteReader(const TArray<uint8>& InBytes)
            : Bytes(InBytes)
        {
        }

        bool ReadUint8(uint8& OutValue)
        {
            if (!CanRead(1))
            {
                return false;
            }
            OutValue = Bytes[Cursor++];
            return true;
        }

        bool ReadInt8(int8& OutValue)
        {
            uint8 Value = 0;
            if (!ReadUint8(Value))
            {
                return false;
            }
            OutValue = static_cast<int8>(Value);
            return true;
        }

        bool ReadInt16(int16& OutValue)
        {
            if (!CanRead(2))
            {
                return false;
            }
            const uint16 Value = static_cast<uint16>(Bytes[Cursor]) |
                (static_cast<uint16>(Bytes[Cursor + 1]) << 8);
            Cursor += 2;
            OutValue = static_cast<int16>(Value);
            return true;
        }

        bool ReadInt32(int32& OutValue)
        {
            if (!CanRead(4))
            {
                return false;
            }
            const uint32 Value = static_cast<uint32>(Bytes[Cursor]) |
                (static_cast<uint32>(Bytes[Cursor + 1]) << 8) |
                (static_cast<uint32>(Bytes[Cursor + 2]) << 16) |
                (static_cast<uint32>(Bytes[Cursor + 3]) << 24);
            Cursor += 4;
            OutValue = static_cast<int32>(Value);
            return true;
        }

        bool Skip(int64 Count)
        {
            if (!CanRead(Count))
            {
                return false;
            }
            Cursor += Count;
            return true;
        }

        const uint8* GetData() const
        {
            return Bytes.GetData() + Cursor;
        }

        int64 Tell() const { return Cursor; }
        int64 Remaining() const { return Bytes.Num() - Cursor; }

    private:
        bool CanRead(int64 Count) const
        {
            return Count >= 0 && Cursor >= 0 && Cursor <= Bytes.Num() && Count <= Bytes.Num() - Cursor;
        }

        const TArray<uint8>& Bytes;
        int64 Cursor = 0;
    };

    uint8 ExpandNibble(const uint8 Value)
    {
        return static_cast<uint8>((Value & 0x0F) * 17);
    }

    uint8 ToRfCharacter(const TCHAR Character)
    {
        return Character >= 0 && Character <= 0xFF ? static_cast<uint8>(Character) : 0;
    }
}

bool FRedFactionVfFont::DecodeBytes(const TArray<uint8>& Bytes, FRedFactionVfDecodedData& OutData, FString& OutError)
{
    OutData = FRedFactionVfDecodedData();
    if (Bytes.Num() < 36 || FMemory::Memcmp(Bytes.GetData(), "VFNT", 4) != 0)
    {
        OutError = TEXT("VF data is missing RF.exe's VFNT signature.");
        return false;
    }

    FVfByteReader Reader(Bytes);
    if (!Reader.Skip(4) || !Reader.ReadInt32(OutData.Version) || OutData.Version < 0 || OutData.Version > 1)
    {
        OutError = TEXT("VF version is outside RF.exe's supported range 0-1.");
        return false;
    }

    OutData.PixelFormat = RfAlphaPixelFormat;
    if (OutData.Version >= 1 && !Reader.ReadInt32(OutData.PixelFormat))
    {
        OutError = TEXT("VF data ended before its pixel-format field.");
        return false;
    }

    int32 KerningPairCount = 0;
    if (!Reader.ReadInt32(OutData.GlyphCount) ||
        !Reader.ReadInt32(OutData.FirstCharacter) ||
        !Reader.ReadInt32(OutData.DefaultAdvance) ||
        !Reader.ReadInt32(OutData.Height) ||
        !Reader.ReadInt32(KerningPairCount))
    {
        OutError = TEXT("VF data ended inside its decoded metric header.");
        return false;
    }

    if (OutData.Version < 1 && !Reader.Skip(8))
    {
        OutError = TEXT("Legacy VF data ended before RF.exe's two compatibility fields.");
        return false;
    }
    if (!Reader.ReadInt32(OutData.BitmapSize))
    {
        OutError = TEXT("VF data ended before its bitmap-size field.");
        return false;
    }

    if (OutData.GlyphCount <= 0 || OutData.GlyphCount > 4096 ||
        OutData.FirstCharacter < 0 || OutData.FirstCharacter > 255 ||
        OutData.DefaultAdvance < 0 || OutData.DefaultAdvance > 4096 ||
        OutData.Height <= 0 || OutData.Height > 1024 ||
        KerningPairCount < 0 || KerningPairCount > 65535 ||
        OutData.BitmapSize <= 0 || OutData.BitmapSize > Bytes.Num())
    {
        OutError = TEXT("VF header metrics are outside RF.exe-compatible bounds.");
        return false;
    }
    if (OutData.PixelFormat != RfAlphaPixelFormat &&
        OutData.PixelFormat != RfArgb4444PixelFormat &&
        OutData.PixelFormat != RfPalettedPixelFormat)
    {
        OutError = FString::Printf(TEXT("VF pixel format %d is not handled by RF.exe's font atlas path."), OutData.PixelFormat);
        return false;
    }

    OutData.KerningPairs.SetNumUninitialized(KerningPairCount);
    for (FRedFactionVfKerningPair& Pair : OutData.KerningPairs)
    {
        if (!Reader.ReadUint8(Pair.CurrentGlyph) || !Reader.ReadUint8(Pair.NextGlyph) || !Reader.ReadInt8(Pair.Adjustment))
        {
            OutError = TEXT("VF data ended inside its three-byte kerning table.");
            return false;
        }
    }

    OutData.Glyphs.SetNumUninitialized(OutData.GlyphCount);
    for (FRedFactionVfGlyph& Glyph : OutData.Glyphs)
    {
        if (!Reader.ReadInt32(Glyph.Advance) ||
            !Reader.ReadInt32(Glyph.BitmapWidth) ||
            !Reader.ReadInt32(Glyph.BitmapOffset) ||
            !Reader.ReadInt16(Glyph.KerningStart) ||
            !Reader.ReadInt16(Glyph.Unknown))
        {
            OutError = TEXT("VF data ended inside its 16-byte glyph table.");
            return false;
        }
        if (Glyph.Advance < -1024 || Glyph.Advance > 4096 ||
            Glyph.BitmapWidth < 0 || Glyph.BitmapWidth > 1024 ||
            Glyph.BitmapOffset < 0 || Glyph.BitmapOffset > OutData.BitmapSize ||
            Glyph.KerningStart < -1 || Glyph.KerningStart >= KerningPairCount)
        {
            OutError = TEXT("VF glyph metrics are outside RF.exe-compatible bounds.");
            return false;
        }
    }

    const int32 BytesPerPixel = OutData.PixelFormat == RfArgb4444PixelFormat ? 2 : 1;
    for (const FRedFactionVfGlyph& Glyph : OutData.Glyphs)
    {
        const int64 GlyphByteCount = static_cast<int64>(Glyph.BitmapWidth) * OutData.Height * BytesPerPixel;
        if (GlyphByteCount > OutData.BitmapSize - Glyph.BitmapOffset)
        {
            OutError = TEXT("VF glyph bitmap extends beyond the decoded bitmap payload.");
            return false;
        }
    }

    if (Reader.Remaining() < OutData.BitmapSize)
    {
        OutError = TEXT("VF data ended before its bitmap payload completed.");
        return false;
    }
    const uint8* BitmapData = Reader.GetData();
    Reader.Skip(OutData.BitmapSize);

    const uint8* PaletteData = nullptr;
    if (OutData.PixelFormat == RfPalettedPixelFormat)
    {
        if (Reader.Remaining() < 1024)
        {
            OutError = TEXT("Paletted VF data is missing RF.exe's 256-entry palette.");
            return false;
        }
        PaletteData = Reader.GetData();
        Reader.Skip(1024);
    }
    if (Reader.Remaining() != 0)
    {
        OutError = TEXT("VF data has bytes beyond RF.exe's decoded payload contract.");
        return false;
    }

    const int32 PixelCount = OutData.PixelFormat == RfArgb4444PixelFormat
        ? OutData.BitmapSize / 2
        : OutData.BitmapSize;
    if (2 * PixelCount >= 16384)
    {
        OutData.AtlasWidth = 256;
        OutData.AtlasHeight = 256;
    }
    else if (2 * PixelCount >= 4096)
    {
        OutData.AtlasWidth = 128;
        OutData.AtlasHeight = 128;
    }
    else
    {
        OutData.AtlasWidth = 64;
        OutData.AtlasHeight = 64;
    }

    OutData.AtlasBgraPixels.SetNumZeroed(OutData.AtlasWidth * OutData.AtlasHeight * 4);
    int32 AtlasX = 0;
    int32 AtlasY = 0;
    for (FRedFactionVfGlyph& Glyph : OutData.Glyphs)
    {
        if (Glyph.BitmapWidth + AtlasX >= OutData.AtlasWidth)
        {
            AtlasX = 0;
            AtlasY += OutData.Height;
        }
        if (AtlasY + OutData.Height > OutData.AtlasHeight)
        {
            OutError = TEXT("VF glyphs exceed the atlas dimensions selected by RF.exe.");
            return false;
        }

        Glyph.AtlasX = AtlasX;
        Glyph.AtlasY = AtlasY;
        const uint8* Source = BitmapData + Glyph.BitmapOffset;
        for (int32 Y = 0; Y < OutData.Height; ++Y)
        {
            for (int32 X = 0; X < Glyph.BitmapWidth; ++X)
            {
                uint8 Blue = 255;
                uint8 Green = 255;
                uint8 Red = 255;
                uint8 Alpha = 255;
                if (OutData.PixelFormat == RfAlphaPixelFormat)
                {
                    const uint8 Coverage = FMath::Min<uint8>(*Source++, 14);
                    Alpha = static_cast<uint8>((static_cast<int32>(Coverage) * 255) / 14);
                }
                else if (OutData.PixelFormat == RfArgb4444PixelFormat)
                {
                    const uint16 Argb4444 = static_cast<uint16>(Source[0]) |
                        (static_cast<uint16>(Source[1]) << 8);
                    Source += 2;
                    Blue = ExpandNibble(static_cast<uint8>(Argb4444));
                    Green = ExpandNibble(static_cast<uint8>(Argb4444 >> 4));
                    Red = ExpandNibble(static_cast<uint8>(Argb4444 >> 8));
                    Alpha = ExpandNibble(static_cast<uint8>(Argb4444 >> 12));
                }
                else
                {
                    const uint8* PaletteEntry = PaletteData + static_cast<int32>(*Source++) * 4;
                    Blue = ExpandNibble(PaletteEntry[0]);
                    Green = ExpandNibble(PaletteEntry[1]);
                    Red = ExpandNibble(PaletteEntry[2]);
                    Alpha = ExpandNibble(PaletteEntry[3]);
                }

                const int32 Destination = ((AtlasY + Y) * OutData.AtlasWidth + AtlasX + X) * 4;
                OutData.AtlasBgraPixels[Destination] = Blue;
                OutData.AtlasBgraPixels[Destination + 1] = Green;
                OutData.AtlasBgraPixels[Destination + 2] = Red;
                OutData.AtlasBgraPixels[Destination + 3] = Alpha;
            }
        }
        AtlasX += Glyph.BitmapWidth;
    }

    OutError.Reset();
    return true;
}

bool FRedFactionVfFont::Create(
    const FString& LogicalName,
    const TArray<uint8>& Bytes,
    TSharedPtr<FRedFactionVfFont>& OutFont,
    FString& OutError)
{
    OutFont.Reset();
    TSharedPtr<FRedFactionVfFont> Font = MakeShared<FRedFactionVfFont>();
    if (!DecodeBytes(Bytes, Font->Data, OutError) || !Font->InitializeTexture(LogicalName, OutError))
    {
        return false;
    }
    OutFont = MoveTemp(Font);
    return true;
}

bool FRedFactionVfFont::InitializeTexture(const FString& LogicalName, FString& OutError)
{
    UTexture2D* Texture = UTexture2D::CreateTransient(Data.AtlasWidth, Data.AtlasHeight, PF_B8G8R8A8);
    if (!Texture || !Texture->GetPlatformData() || Texture->GetPlatformData()->Mips.IsEmpty())
    {
        OutError = FString::Printf(TEXT("Unable to create the runtime atlas for %s."), *LogicalName);
        return false;
    }

    Texture->SRGB = true;
    Texture->NeverStream = true;
    Texture->LODGroup = TEXTUREGROUP_UI;
    Texture->AddressX = TA_Clamp;
    Texture->AddressY = TA_Clamp;
    Texture->Filter = TF_Nearest;
    FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
    void* TextureData = Mip.BulkData.Lock(LOCK_READ_WRITE);
    FMemory::Memcpy(TextureData, Data.AtlasBgraPixels.GetData(), Data.AtlasBgraPixels.Num());
    Mip.BulkData.Unlock();
    Texture->UpdateResource();
    AtlasTexture.Reset(Texture);

    GlyphBrushes.SetNum(Data.Glyphs.Num());
    for (int32 Index = 0; Index < Data.Glyphs.Num(); ++Index)
    {
        const FRedFactionVfGlyph& Glyph = Data.Glyphs[Index];
        FSlateBrush& Brush = GlyphBrushes[Index];
        Brush.SetResourceObject(Texture);
        Brush.ImageSize = FVector2D(Glyph.BitmapWidth, Data.Height);
        Brush.DrawAs = ESlateBrushDrawType::Image;
        Brush.Tiling = ESlateBrushTileType::NoTile;
        Brush.ImageType = ESlateBrushImageType::FullColor;
        Brush.SetUVRegion(FBox2f(
            FVector2f(
                static_cast<float>(Glyph.AtlasX) / Data.AtlasWidth,
                static_cast<float>(Glyph.AtlasY) / Data.AtlasHeight),
            FVector2f(
                static_cast<float>(Glyph.AtlasX + Glyph.BitmapWidth) / Data.AtlasWidth,
                static_cast<float>(Glyph.AtlasY + Data.Height) / Data.AtlasHeight)));
    }

    OutError.Reset();
    return true;
}

const FRedFactionVfGlyph* FRedFactionVfFont::FindGlyph(const uint8 Character) const
{
    const int32 Index = static_cast<int32>(Character) - Data.FirstCharacter;
    return Data.Glyphs.IsValidIndex(Index) ? &Data.Glyphs[Index] : nullptr;
}

const FSlateBrush* FRedFactionVfFont::FindGlyphBrush(const uint8 Character) const
{
    const int32 Index = static_cast<int32>(Character) - Data.FirstCharacter;
    return GlyphBrushes.IsValidIndex(Index) ? &GlyphBrushes[Index] : nullptr;
}

int32 FRedFactionVfFont::GetAdvance(const uint8 Character, const uint8 NextCharacter) const
{
    const int32 GlyphIndex = static_cast<int32>(Character) - Data.FirstCharacter;
    if (!Data.Glyphs.IsValidIndex(GlyphIndex))
    {
        return Data.DefaultAdvance;
    }

    const FRedFactionVfGlyph& Glyph = Data.Glyphs[GlyphIndex];
    int32 Advance = Glyph.Advance;
    if (Glyph.KerningStart >= 0 && NextCharacter != 0 && NextCharacter != '\n')
    {
        const int32 NextGlyph = static_cast<int32>(NextCharacter) - Data.FirstCharacter;
        if (Data.Glyphs.IsValidIndex(NextGlyph))
        {
            for (int32 PairIndex = Glyph.KerningStart; PairIndex < Data.KerningPairs.Num(); ++PairIndex)
            {
                const FRedFactionVfKerningPair& Pair = Data.KerningPairs[PairIndex];
                if (Pair.CurrentGlyph != GlyphIndex || Pair.NextGlyph > NextGlyph)
                {
                    break;
                }
                if (Pair.NextGlyph == NextGlyph)
                {
                    Advance += Pair.Adjustment;
                    break;
                }
            }
        }
    }
    return Advance;
}

FVector2D FRedFactionVfFont::Measure(const FString& Text) const
{
    int32 MaximumWidth = 0;
    int32 LineWidth = 0;
    int32 LineCount = 1;
    for (int32 Index = 0; Index < Text.Len(); ++Index)
    {
        if (Text[Index] == '\n')
        {
            MaximumWidth = FMath::Max(MaximumWidth, LineWidth);
            LineWidth = 0;
            ++LineCount;
            continue;
        }
        const uint8 Character = ToRfCharacter(Text[Index]);
        const uint8 NextCharacter = Index + 1 < Text.Len() ? ToRfCharacter(Text[Index + 1]) : 0;
        LineWidth += GetAdvance(Character, NextCharacter);
    }
    MaximumWidth = FMath::Max(MaximumWidth, LineWidth);
    return FVector2D(MaximumWidth, LineCount * Data.Height);
}

FString FRedFactionVfFont::Wrap(const FString& Text, const float MaximumWidth) const
{
    if (MaximumWidth <= 0.0f || Text.IsEmpty())
    {
        return Text;
    }

    TArray<FString> Paragraphs;
    Text.ParseIntoArray(Paragraphs, TEXT("\n"), false);
    FString Result;
    for (int32 ParagraphIndex = 0; ParagraphIndex < Paragraphs.Num(); ++ParagraphIndex)
    {
        TArray<FString> Words;
        Paragraphs[ParagraphIndex].ParseIntoArrayWS(Words);
        FString Line;
        for (const FString& Word : Words)
        {
            const FString Candidate = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
            if (Line.IsEmpty() || Measure(Candidate).X <= MaximumWidth)
            {
                Line = Candidate;
                continue;
            }

            if (!Result.IsEmpty())
            {
                Result.AppendChar(TEXT('\n'));
            }
            Result += Line;
            Line = Word;
        }
        if (!Line.IsEmpty())
        {
            if (!Result.IsEmpty())
            {
                Result.AppendChar(TEXT('\n'));
            }
            Result += Line;
        }
        if (Words.IsEmpty() && ParagraphIndex + 1 < Paragraphs.Num())
        {
            Result.AppendChar(TEXT('\n'));
        }
    }
    return Result;
}

void FRedFactionVfFont::PaintLine(FSlateWindowElementList& OutDrawElements, const int32 LayerId,
    const FGeometry& Geometry, FVector2f Origin, const FString& Line, const FLinearColor& Tint) const
{
    for (int32 Index = 0; Index < Line.Len(); ++Index)
    {
        const uint8 Character = ToRfCharacter(Line[Index]);
        const uint8 NextCharacter = Index + 1 < Line.Len() ? ToRfCharacter(Line[Index + 1]) : 0;
        const FRedFactionVfGlyph* Glyph = FindGlyph(Character);
        const FSlateBrush* GlyphBrush = FindGlyphBrush(Character);
        if (Glyph && GlyphBrush && Glyph->BitmapWidth > 0)
        {
            FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Geometry.ToPaintGeometry(
                FVector2f(Glyph->BitmapWidth, GetHeight()), FSlateLayoutTransform(Origin)),
                GlyphBrush, ESlateDrawEffect::None, Tint);
        }
        Origin.X += GetAdvance(Character, NextCharacter);
    }
}

void SRedFactionVfText::Construct(const FArguments& InArgs)
{
    Font = InArgs._Font;
    Text = InArgs._Text;
    ColorAndOpacity = InArgs._ColorAndOpacity;
    HorizontalAlignment = InArgs._HorizontalAlignment;
    VerticalAlignment = InArgs._VerticalAlignment;
    WrapWidth = InArgs._WrapWidth;
}

FVector2D SRedFactionVfText::ComputeDesiredSize(float) const
{
    const TSharedPtr<FRedFactionVfFont> CurrentFont = Font.Get();
    return CurrentFont.IsValid()
        ? CurrentFont->Measure(CurrentFont->Wrap(Text.Get().ToString(), WrapWidth))
        : FVector2D::ZeroVector;
}

int32 SRedFactionVfText::OnPaint(
    const FPaintArgs& Args,
    const FGeometry& AllottedGeometry,
    const FSlateRect& MyCullingRect,
    FSlateWindowElementList& OutDrawElements,
    const int32 LayerId,
    const FWidgetStyle& InWidgetStyle,
    const bool bParentEnabled) const
{
    const TSharedPtr<FRedFactionVfFont> CurrentFont = Font.Get();
    if (!CurrentFont.IsValid())
    {
        return LayerId;
    }

    const FString CurrentText = CurrentFont->Wrap(Text.Get().ToString(), WrapWidth);
    const FVector2D MeasuredSize = CurrentFont->Measure(CurrentText);
    const FVector2D AllottedSize = AllottedGeometry.GetLocalSize();
    float OriginY = 0.0f;
    if (VerticalAlignment == VAlign_Center)
    {
        OriginY = (AllottedSize.Y - MeasuredSize.Y) * 0.5f;
    }
    else if (VerticalAlignment == VAlign_Bottom)
    {
        OriginY = AllottedSize.Y - MeasuredSize.Y;
    }

    const FLinearColor Tint = ColorAndOpacity.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint();
    const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bParentEnabled)
        ? ESlateDrawEffect::None
        : ESlateDrawEffect::DisabledEffect;
    TArray<FString> Lines;
    CurrentText.ParseIntoArray(Lines, TEXT("\n"), false);
    if (Lines.IsEmpty())
    {
        Lines.Add(FString());
    }
    auto GetLineOriginX = [this, &AllottedSize, &CurrentFont, &Lines](const int32 LineIndex) -> float
    {
        const float LineWidth = Lines.IsValidIndex(LineIndex) ? CurrentFont->Measure(Lines[LineIndex]).X : 0.0f;
        if (HorizontalAlignment == HAlign_Center)
        {
            return (AllottedSize.X - LineWidth) * 0.5f;
        }
        if (HorizontalAlignment == HAlign_Right)
        {
            return AllottedSize.X - LineWidth;
        }
        return 0.0f;
    };

    int32 LineIndex = 0;
    float CursorX = GetLineOriginX(LineIndex);
    float CursorY = OriginY;
    for (int32 Index = 0; Index < CurrentText.Len(); ++Index)
    {
        if (CurrentText[Index] == '\n')
        {
            CursorX = GetLineOriginX(++LineIndex);
            CursorY += CurrentFont->GetHeight();
            continue;
        }

        const uint8 Character = ToRfCharacter(CurrentText[Index]);
        const uint8 NextCharacter = Index + 1 < CurrentText.Len() ? ToRfCharacter(CurrentText[Index + 1]) : 0;
        const FRedFactionVfGlyph* Glyph = CurrentFont->FindGlyph(Character);
        const FSlateBrush* GlyphBrush = CurrentFont->FindGlyphBrush(Character);
        if (Glyph && GlyphBrush && Glyph->BitmapWidth > 0)
        {
            FSlateDrawElement::MakeBox(
                OutDrawElements,
                LayerId,
                AllottedGeometry.ToPaintGeometry(
                    FVector2f(Glyph->BitmapWidth, CurrentFont->GetHeight()),
                    FSlateLayoutTransform(FVector2f(CursorX, CursorY))),
                GlyphBrush,
                DrawEffects,
                Tint);
        }
        CursorX += CurrentFont->GetAdvance(Character, NextCharacter);
    }
    return LayerId;
}
