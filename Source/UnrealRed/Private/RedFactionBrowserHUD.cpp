#include "RedFactionBrowserHUD.h"

#include "SceneView.h"
#if PLATFORM_MAC
#include "UnrealRedDK2Bridge.h"
#endif
#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "RedFactionHUDViewport.h"
#include "Engine/Canvas.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/Package.h"
#endif
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionVehicleActor.h"
#include "RedFactionVfFont.h"
#include "RedFactionWeaponPickupActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionBrowserHUD, Log, All);

namespace
{
    TAutoConsoleVariable<int32> CVarRFHUDNativePixels(TEXT("rf.HUD.NativePixels"), 0,
        TEXT("0: original HUD size, enlarged with screens above 1280x1024 and kept at their edges. 1: never scale or move it."));
#if WITH_DEV_AUTOMATION_TESTS
    FBox2D CaptureHUDCanvasRect(const UCanvas* Canvas, const FVector2D& Position, const FVector2D& Size)
    {
        FBox2D Result(EForceInit::ForceInit);
        const FMatrix Transform = Canvas->Canvas->GetTransform();
        for (const FVector2D Corner : {Position, Position+FVector2D(Size.X,0), Position+Size, Position+FVector2D(0,Size.Y)})
        {
            const auto Point = Transform.TransformPosition(FVector(Corner.X,Corner.Y,0));
            Result += FVector2D(Point.X,Point.Y);
        }
        return Result;
    }
#endif
    constexpr float RetailScannerRangeCentimeters = 900.0f * 100.0f;
    constexpr float RetailScannerSinglePlayerInsetHeightFraction = 0.5f;
    constexpr float RetailScannerMultiplayerInsetHeightFraction = 0.9f;
    constexpr float RetailWeaponZoomMinimumFactor = 1.0f;
    constexpr float RetailWeaponZoomMaximumFactor = 12.0f;
    constexpr float RetailPrecisionScopeNumberClipHeight = 40.0f;
    constexpr int32 RetailHUDCoordinateCount = 48;
    constexpr float RetailWorldTargetRadiusScale = 0.6f;
    constexpr float RetailWorldTargetCornerSegmentFraction = 0.2f;
    constexpr float RetailWorldTargetPulseAmplitudePixels = 3.0f;
    constexpr float RetailWorldTargetPulseAngularFrequency = 7.0f;
    constexpr bool RetailHUDUsesPlayerViewportRelativeProjection = true;
    constexpr float RetailMachinePistolSpecialRowOffsetPixels = 45.0f;

    struct FRetailMachinePistolHUDRow
    {
        bool bSpecial = false;
        bool bInactive = false;
        float VerticalOffset = 0.0f;
    };

    TArray<FRetailMachinePistolHUDRow> ResolveRetailMachinePistolHUDRows(
        const bool bSpecialModeActive,
        const bool bMultiplayerRuntime)
    {
        TArray<FRetailMachinePistolHUDRow> Rows;
        Rows.Reserve(bMultiplayerRuntime ? 1 : 2);
        Rows.Add({false, bSpecialModeActive, 0.0f});
        if (!bMultiplayerRuntime)
        {
            Rows.Add({
                true,
                !bSpecialModeActive,
                RetailMachinePistolSpecialRowOffsetPixels});
        }
        return Rows;
    }

    enum class ERetailHUDCompositionPass : uint8
    {
        WeaponOrScope,
        EngineHUD,
        WeaponStatus,
        Scanner,
        PlayerStatus,
        MissionMessage,
        MultiplayerStatus,
        WorldTargets,
        MissionCountdown,
        MultiplayerLate,
        Pause,
        ScreenTint,
    };

    TArray<ERetailHUDCompositionPass> ResolveRetailHUDCompositionOrder(
        const bool bScannerActive,
        const bool bFullScoreboardVisible)
    {
        if (bFullScoreboardVisible)
        {
            return {
                ERetailHUDCompositionPass::EngineHUD,
                ERetailHUDCompositionPass::MultiplayerStatus,
                ERetailHUDCompositionPass::MultiplayerLate,
                ERetailHUDCompositionPass::Pause,
                ERetailHUDCompositionPass::ScreenTint,
            };
        }
        if (bScannerActive)
        {
            return {
                ERetailHUDCompositionPass::Scanner,
                ERetailHUDCompositionPass::MultiplayerStatus,
                ERetailHUDCompositionPass::MultiplayerLate,
                ERetailHUDCompositionPass::Pause,
                ERetailHUDCompositionPass::ScreenTint,
            };
        }
        return {
            ERetailHUDCompositionPass::WeaponOrScope,
            ERetailHUDCompositionPass::EngineHUD,
            ERetailHUDCompositionPass::WeaponStatus,
            ERetailHUDCompositionPass::MissionMessage,
            ERetailHUDCompositionPass::PlayerStatus,
            ERetailHUDCompositionPass::MultiplayerStatus,
            ERetailHUDCompositionPass::WorldTargets,
            ERetailHUDCompositionPass::MissionCountdown,
            ERetailHUDCompositionPass::MultiplayerLate,
            ERetailHUDCompositionPass::Pause,
            ERetailHUDCompositionPass::ScreenTint,
        };
    }

    FColor ResolveRetailWorldTargetBracketColor(
        const bool bActivationEligible,
        const bool bRedTimerActive = false)
    {
        return bActivationEligible && !bRedTimerActive
            ? FColor(32, 192, 32, 255)
            : FColor(192, 32, 32, 128);
    }

    float ResolveRetailWorldTargetPulseExpansion(const float WorldTimeSeconds)
    {
        return FMath::Sin(
            WorldTimeSeconds * RetailWorldTargetPulseAngularFrequency) *
            RetailWorldTargetPulseAmplitudePixels;
    }

    void BuildRetailWorldTargetCornerSegments(
        const FVector2D& Minimum,
        const FVector2D& Maximum,
        TArray<TPair<FVector2D, FVector2D>>& OutSegments)
    {
        const FVector2D Size = Maximum - Minimum;
        const float HorizontalLength =
            Size.X * RetailWorldTargetCornerSegmentFraction;
        const float VerticalLength =
            Size.Y * RetailWorldTargetCornerSegmentFraction;
        OutSegments.Reset(8);
        OutSegments.Emplace(
            Minimum,
            FVector2D(Minimum.X + HorizontalLength, Minimum.Y));
        OutSegments.Emplace(
            FVector2D(Maximum.X - HorizontalLength, Minimum.Y),
            FVector2D(Maximum.X, Minimum.Y));
        OutSegments.Emplace(
            Minimum,
            FVector2D(Minimum.X, Minimum.Y + VerticalLength));
        OutSegments.Emplace(
            FVector2D(Minimum.X, Maximum.Y - VerticalLength),
            FVector2D(Minimum.X, Maximum.Y));
        OutSegments.Emplace(
            FVector2D(Minimum.X, Maximum.Y),
            FVector2D(Minimum.X + HorizontalLength, Maximum.Y));
        OutSegments.Emplace(
            FVector2D(Maximum.X - HorizontalLength, Maximum.Y),
            Maximum);
        OutSegments.Emplace(
            FVector2D(Maximum.X, Minimum.Y),
            FVector2D(Maximum.X, Minimum.Y + VerticalLength));
        OutSegments.Emplace(
            FVector2D(Maximum.X, Maximum.Y - VerticalLength),
            Maximum);
    }

    bool ParseRetailHUDIntegers(const FString& Source, TArray<int32>& OutValues)
    {
        FString Normalized = Source;
        Normalized.ReplaceInline(TEXT("{"), TEXT(" "));
        Normalized.ReplaceInline(TEXT("}"), TEXT(" "));
        Normalized.ReplaceInline(TEXT(","), TEXT(" "));
        TArray<FString> Tokens;
        Normalized.ParseIntoArrayWS(Tokens);
        OutValues.Reset(Tokens.Num());
        for (const FString& Token : Tokens)
        {
            int32 Value = 0;
            if (!LexTryParseString(Value, *Token))
            {
                return false;
            }
            OutValues.Add(Value);
        }
        return OutValues.Num() > 0;
    }

    bool ParseRetailHUDColor(const FString& Source, FColor& OutColor)
    {
        TArray<int32> Values;
        if (!ParseRetailHUDIntegers(Source, Values) ||
            (Values.Num() != 3 && Values.Num() != 4))
        {
            return false;
        }
        for (const int32 Value : Values)
        {
            if (Value < 0 || Value > 255)
            {
                return false;
            }
        }
        OutColor = FColor(
            static_cast<uint8>(Values[0]),
            static_cast<uint8>(Values[1]),
            static_cast<uint8>(Values[2]),
            static_cast<uint8>(Values.Num() == 4 ? Values[3] : 255));
        return true;
    }

    bool ParseRetailHUDDefinition(
        const FRedFactionTableDocument& Document,
        FRedFactionHUDDefinition& OutDefinition,
        FString& OutError)
    {
        FRedFactionHUDDefinition Definition;
        for (const FRedFactionTableSection& Section : Document.Sections)
        {
            if (Section.Name.Equals(TEXT("Root"), ESearchCase::IgnoreCase))
            {
                for (const FRedFactionTableEntry& Entry : Section.Entries)
                {
                    FColor* TargetColor = nullptr;
                    if (Entry.Name.Equals(TEXT("$HUD default color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.DefaultColor;
                    }
                    else if (Entry.Name.Equals(TEXT("$HUD msg color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.MessageColor;
                    }
                    else if (Entry.Name.Equals(TEXT("$HUD msg bg color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.MessageBackgroundColor;
                    }
                    else if (Entry.Name.Equals(TEXT("$HUD full color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.FullColor;
                    }
                    else if (Entry.Name.Equals(TEXT("$HUD mid color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.MidColor;
                    }
                    else if (Entry.Name.Equals(TEXT("$HUD low color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.LowColor;
                    }
                    else if (Entry.Name.Equals(TEXT("$HUD countdown color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.CountdownColor;
                    }
                    else if (Entry.Name.Equals(TEXT("$HUD body msg color"), ESearchCase::IgnoreCase))
                    {
                        TargetColor = &Definition.BodyMessageColor;
                    }
                    if (TargetColor && !ParseRetailHUDColor(Entry.Value, *TargetColor))
                    {
                        OutError = FString::Printf(
                            TEXT("Invalid HUD color row %s: %s"),
                            *Entry.Name,
                            *Entry.Value);
                        return false;
                    }
                }
                continue;
            }

            int32 Width = 0;
            int32 Height = 0;
            if (Section.Name.Equals(TEXT("640x480"), ESearchCase::IgnoreCase))
            {
                Width = 640;
                Height = 480;
            }
            else if (Section.Name.Equals(TEXT("800x600"), ESearchCase::IgnoreCase))
            {
                Width = 800;
                Height = 600;
            }
            else if (Section.Name.Equals(TEXT("1024x768"), ESearchCase::IgnoreCase))
            {
                Width = 1024;
                Height = 768;
            }
            else if (Section.Name.Equals(TEXT("1280x1024"), ESearchCase::IgnoreCase))
            {
                Width = 1280;
                Height = 1024;
            }
            else
            {
                continue;
            }

            FRedFactionHUDLayoutProfile Profile;
            Profile.Width = Width;
            Profile.Height = Height;
            Profile.Coordinates.Init(FIntPoint(-1, -1), RetailHUDCoordinateCount);
            for (const FRedFactionTableEntry& Entry : Section.Entries)
            {
                TArray<int32> Values;
                const FString CoordinateSource = Entry.Value.IsEmpty()
                    ? Entry.Name
                    : Entry.Name + TEXT(" ") + Entry.Value;
                if (!ParseRetailHUDIntegers(CoordinateSource, Values) || Values.Num() != 3)
                {
                    OutError = FString::Printf(
                        TEXT("Invalid coordinate row in #%s: %s"),
                        *Section.Name,
                        *CoordinateSource);
                    return false;
                }
                if (Values[0] < 0)
                {
                    OutError = FString::Printf(
                        TEXT("HUD coordinate index %d is negative."),
                        Values[0]);
                    return false;
                }
                if (Values[0] >= RetailHUDCoordinateCount)
                {
                    break;
                }
                Profile.Coordinates[Values[0]] = FIntPoint(Values[1], Values[2]);
            }
            Definition.Profiles.Add(Width, MoveTemp(Profile));
        }

        if (Definition.Profiles.Num() != 4)
        {
            OutError = FString::Printf(
                TEXT("hud.tbl defines %d of the four decoded PC profiles."),
                Definition.Profiles.Num());
            return false;
        }
        OutDefinition = MoveTemp(Definition);
        OutError.Reset();
        return true;
    }

    bool ParseRetailHUDString(const FString& Source, FString& OutValue)
    {
        FString Value = Source;
        Value.TrimStartAndEndInline();
        if (Value.Len() >= 2 && Value[0] == TEXT('"') && Value[Value.Len() - 1] == TEXT('"'))
        {
            Value = Value.Mid(1, Value.Len() - 2);
        }
        else if (Value.Contains(TEXT("\"")))
        {
            return false;
        }
        OutValue = MoveTemp(Value);
        return true;
    }

    bool ParseRetailAmmoIcons(
        const FRedFactionTableDocument& Document,
        TMap<FString, FString>& OutAmmoIconsByType,
        FString& OutError)
    {
        OutAmmoIconsByType.Reset();
        FString CurrentAmmoType;
        FString CurrentIcon;
        auto CommitCurrentAmmo = [&]()
        {
            if (CurrentAmmoType.IsEmpty())
            {
                return;
            }
            FString Key = CurrentAmmoType;
            Key.ToLowerInline();
            OutAmmoIconsByType.Add(MoveTemp(Key), CurrentIcon);
            CurrentAmmoType.Reset();
            CurrentIcon.Reset();
        };

        for (const FRedFactionTableSection& Section : Document.Sections)
        {
            if (!Section.Name.Equals(TEXT("Ammo"), ESearchCase::IgnoreCase))
            {
                continue;
            }
            for (const FRedFactionTableEntry& Entry : Section.Entries)
            {
                if (Entry.Name.Equals(TEXT("$Name"), ESearchCase::IgnoreCase))
                {
                    CommitCurrentAmmo();
                    if (!ParseRetailHUDString(Entry.Value, CurrentAmmoType) || CurrentAmmoType.IsEmpty())
                    {
                        OutError = FString::Printf(
                            TEXT("Invalid ammo.tbl $Name row: %s"),
                            *Entry.Value);
                        return false;
                    }
                }
                else if (Entry.Name.Equals(TEXT("$HUD Icon Filename"), ESearchCase::IgnoreCase))
                {
                    if (CurrentAmmoType.IsEmpty() || !ParseRetailHUDString(Entry.Value, CurrentIcon))
                    {
                        OutError = FString::Printf(
                            TEXT("Invalid ammo.tbl HUD icon row: %s"),
                            *Entry.Value);
                        return false;
                    }
                }
            }
            CommitCurrentAmmo();
        }

        if (OutAmmoIconsByType.IsEmpty())
        {
            OutError = TEXT("ammo.tbl does not define the decoded #Ammo HUD icon records.");
            return false;
        }
        OutError.Reset();
        return true;
    }

    bool ParseRetailHUDPersonas(
        const FRedFactionTableDocument& Document,
        TMap<FString, FRedFactionHUDPersonaDefinition>& OutPersonasByName,
        FString& OutError)
    {
        OutPersonasByName.Reset();
        FRedFactionHUDPersonaDefinition CurrentPersona;
        auto CommitCurrentPersona = [&]() -> bool
        {
            if (CurrentPersona.Name.IsEmpty())
            {
                return true;
            }
            if (CurrentPersona.ImageFileName.IsEmpty())
            {
                OutError = FString::Printf(
                    TEXT("hud_personas.tbl persona %s has no $Image row."),
                    *CurrentPersona.Name);
                return false;
            }
            if (CurrentPersona.DisplayName.IsEmpty())
            {
                CurrentPersona.DisplayName = CurrentPersona.Name;
            }
            FString Key = CurrentPersona.Name;
            Key.ToLowerInline();
            OutPersonasByName.Add(MoveTemp(Key), MoveTemp(CurrentPersona));
            CurrentPersona = FRedFactionHUDPersonaDefinition();
            return true;
        };

        for (const FRedFactionTableSection& Section : Document.Sections)
        {
            if (!Section.Name.Equals(TEXT("Personas"), ESearchCase::IgnoreCase))
            {
                continue;
            }
            for (const FRedFactionTableEntry& Entry : Section.Entries)
            {
                if (Entry.Name.Equals(TEXT("$Name"), ESearchCase::IgnoreCase))
                {
                    if (!CommitCurrentPersona() ||
                        !ParseRetailHUDString(Entry.Value, CurrentPersona.Name) ||
                        CurrentPersona.Name.IsEmpty())
                    {
                        if (OutError.IsEmpty())
                        {
                            OutError = FString::Printf(
                                TEXT("Invalid hud_personas.tbl $Name row: %s"),
                                *Entry.Value);
                        }
                        return false;
                    }
                }
                else if (Entry.Name.Equals(TEXT("$Display Name"), ESearchCase::IgnoreCase))
                {
                    if (CurrentPersona.Name.IsEmpty() ||
                        !ParseRetailHUDString(Entry.Value, CurrentPersona.DisplayName))
                    {
                        OutError = FString::Printf(
                            TEXT("Invalid hud_personas.tbl $Display Name row: %s"),
                            *Entry.Value);
                        return false;
                    }
                }
                else if (Entry.Name.Equals(TEXT("$Image"), ESearchCase::IgnoreCase))
                {
                    if (CurrentPersona.Name.IsEmpty() ||
                        !ParseRetailHUDString(Entry.Value, CurrentPersona.ImageFileName) ||
                        CurrentPersona.ImageFileName.IsEmpty())
                    {
                        OutError = FString::Printf(
                            TEXT("Invalid hud_personas.tbl $Image row: %s"),
                            *Entry.Value);
                        return false;
                    }
                }
            }
            if (!CommitCurrentPersona())
            {
                return false;
            }
        }

        if (OutPersonasByName.IsEmpty() || OutPersonasByName.Num() > 9)
        {
            OutError = FString::Printf(
                TEXT("hud_personas.tbl defines %d personas; RF.exe accepts 1-9 records."),
                OutPersonasByName.Num());
            return false;
        }
        OutError.Reset();
        return true;
    }

    const FRedFactionHUDPersonaDefinition* ResolveRetailHUDPersona(
        const FRedFactionHUDDefinition& Definition,
        const FString& PersonaName)
    {
        FString Key = PersonaName;
        Key.ToLowerInline();
        if (const FRedFactionHUDPersonaDefinition* Persona =
                Definition.PersonasByName.Find(Key))
        {
            return Persona;
        }
        for (const TPair<FString, FRedFactionHUDPersonaDefinition>& Entry :
             Definition.PersonasByName)
        {
            if (Entry.Value.DisplayName.Equals(PersonaName, ESearchCase::IgnoreCase))
            {
                return &Entry.Value;
            }
        }
        return Definition.PersonasByName.Find(TEXT("unknown"));
    }

    FString WrapRetailHUDText(
        const TSharedPtr<FRedFactionVfFont>& Font,
        const FString& Text,
        const float MaximumWidth,
        const int32 MaximumLines)
    {
        if (!Font.IsValid() || Text.IsEmpty() || MaximumLines <= 0)
        {
            return FString();
        }
        const FString Wrapped = Font->Wrap(Text, MaximumWidth);
        TArray<FString> Lines;
        Wrapped.ParseIntoArray(Lines, TEXT("\n"), false);
        if (Lines.Num() > MaximumLines)
        {
            Lines.SetNum(MaximumLines, EAllowShrinking::No);
        }
        return FString::Join(Lines, TEXT("\n"));
    }

    int32 SelectRetailHUDActiveProfileWidth(
        const FRedFactionHUDDefinition& Definition,
        const int32 RequestedWidth,
        const int32 CurrentActiveWidth)
    {
        switch (RequestedWidth)
        {
        case 640:
        case 800:
        case 1024:
        case 1280:
            return Definition.Profiles.Contains(RequestedWidth)
                ? RequestedWidth
                : CurrentActiveWidth;
        default:
            return Definition.Profiles.Contains(CurrentActiveWidth)
                ? CurrentActiveWidth
                : INDEX_NONE;
        }
    }

    FIntPoint ResolveRetailHUDCoordinate(
        const FRedFactionHUDDefinition& Definition,
        const int32 ActiveProfileWidth,
        const int32 CoordinateIndex)
    {
        const FRedFactionHUDLayoutProfile* Profile =
            Definition.Profiles.Find(ActiveProfileWidth);
        if (!Profile || !Profile->Coordinates.IsValidIndex(CoordinateIndex))
        {
            return FIntPoint(-1, -1);
        }
        return Profile->Coordinates[CoordinateIndex];
    }

    FString ResolveRetailAmmoIcon(
        const FRedFactionHUDDefinition& Definition,
        const FString& AmmoType,
        const bool bNativeAmmoIdentity = false,
        const FString& NativeAmmoIconFileName = FString())
    {
        if (bNativeAmmoIdentity)
        {
            return NativeAmmoIconFileName;
        }
        FString Key = AmmoType;
        Key.ToLowerInline();
        const FString* Icon = Definition.AmmoIconsByType.Find(Key);
        return Icon ? *Icon : FString();
    }

    int32 ResolveRetailHealthFrame(const float CurrentLife)
    {
        return FMath::Clamp(FMath::TruncToInt(CurrentLife / 10.0f), 0, 10) * 10;
    }

    int32 ResolveRetailHealthDisplayValue(const float CurrentLife)
    {
        return FMath::Max(FMath::TruncToInt(CurrentLife), 1);
    }

    int32 ResolveRetailSuitFrame(const float CurrentArmor, const float MaximumArmor)
    {
        const float Ratio = MaximumArmor > KINDA_SMALL_NUMBER
            ? CurrentArmor / MaximumArmor
            : 0.0f;
        return FMath::Clamp(FMath::TruncToInt(Ratio * 10.0f), 0, 10) * 10;
    }

    int32 ResolveRetailSpecialAmmoReserveDisplay(
        const int32 ReserveAmmo,
        const int32 ClipSize)
    {
        if (ReserveAmmo <= 0 || ClipSize <= 0)
        {
            return 0;
        }
        return FMath::CeilToInt(
            static_cast<float>(ReserveAmmo) / static_cast<float>(ClipSize));
    }

    FColor ResolveRetailVisibilityColor(const FColor& Color, const float Visibility)
    {
        FColor VisibleColor = Color;
        VisibleColor.A = static_cast<uint8>(FMath::Clamp(
            FMath::TruncToInt(static_cast<float>(Color.A) *
                FMath::Clamp(Visibility, 0.0f, 1.0f)),
            0,
            255));
        return VisibleColor;
    }

    FColor ResolveRetailPairedAmmoVisibilityColor(
        const FColor& Color,
        const float Visibility,
        const bool bInactive)
    {
        FColor VisibleColor = Color;
        const float SourceAlpha = bInactive
            ? static_cast<float>(Color.A) * 0.3f + 0.5f
            : static_cast<float>(Color.A);
        VisibleColor.A = static_cast<uint8>(FMath::Clamp(
            FMath::TruncToInt(
                SourceAlpha * FMath::Clamp(Visibility, 0.0f, 1.0f)),
            0,
            255));
        return VisibleColor;
    }

    FColor ResolveRetailAmmoAssemblyColor(
        const bool bOrdinaryClip,
        const FColor& DefaultColor)
    {
        return bOrdinaryClip
            ? FColor(255, 255, 255, DefaultColor.A)
            : DefaultColor;
    }

    FColor ResolveRetailPowerBarColor(
        const FRedFactionHUDDefinition& Definition,
        const float NormalizedAmmo)
    {
        const float ClampedAmmo = FMath::Clamp(NormalizedAmmo, 0.0f, 1.0f);
        const FColor& Start = ClampedAmmo <= 0.5f
            ? Definition.LowColor
            : Definition.MidColor;
        const FColor& End = ClampedAmmo <= 0.5f
            ? Definition.MidColor
            : Definition.FullColor;
        const float Alpha = ClampedAmmo <= 0.5f
            ? ClampedAmmo * 2.0f
            : (ClampedAmmo - 0.5f) * 2.0f;
        auto InterpolateChannel = [Alpha](const uint8 A, const uint8 B)
        {
            return static_cast<uint8>(FMath::Clamp(
                FMath::TruncToInt(static_cast<float>(A) +
                    (static_cast<float>(B) - static_cast<float>(A)) * Alpha),
                0,
                255));
        };
        return FColor(
            InterpolateChannel(Start.R, End.R),
            InterpolateChannel(Start.G, End.G),
            InterpolateChannel(Start.B, End.B),
            50);
    }

    float AdvanceRetailWeaponDisplayAlpha(
        const float CurrentAlpha,
        const float TargetAlpha,
        const float DeltaSeconds)
    {
        return FMath::FInterpConstantTo(
            CurrentAlpha,
            TargetAlpha,
            FMath::Max(DeltaSeconds, 0.0f),
            1.0f / 0.3f);
    }

    FString FormatRetailMissionCountdown(const float RemainingSeconds)
    {
        const float SafeRemainingSeconds = FMath::Max(RemainingSeconds, 0.0f);
        const int32 Minutes = FMath::TruncToInt(SafeRemainingSeconds) / 60;
        const float Seconds =
            SafeRemainingSeconds - static_cast<float>(Minutes * 60);
        return FString::Printf(TEXT("%02d:%04.1f"), Minutes, Seconds);
    }

    enum class ERetailWeaponZoomScope : uint8
    {
        None,
        Sniper,
        Precision,
    };

    float ResolveRetailScannerThermalStrength(const float DistanceCentimeters)
    {
        return FMath::Clamp(
            1.0f - FMath::Max(DistanceCentimeters, 0.0f) / RetailScannerRangeCentimeters,
            0.0f,
            1.0f);
    }

    FString ResolveRetailWeaponReticleFileName(
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
        const bool bLockComplete,
        const float ZoomFactor)
    {
        if (ZoomFactor > 0.0f)
        {
            return FString();
        }
        const FString& Source = bLockComplete && !RuntimeProfile.HUDLockedReticleFileName.IsEmpty()
            ? RuntimeProfile.HUDLockedReticleFileName : RuntimeProfile.HUDReticleFileName;
        if (Source.IsEmpty()) return FString();
        // RF 0x44ACC0 resolves weapon-table HUD bitmaps as basename_0.ext.
        return FPaths::GetBaseFilename(Source, false) + TEXT("_0") + FPaths::GetExtension(Source, true);
    }

    ERetailWeaponZoomScope ResolveRetailWeaponZoomScope(
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
        const float ZoomFactor)
    {
        if (!RuntimeProfile.bAltZoom || ZoomFactor <= 0.0f)
        {
            return ERetailWeaponZoomScope::None;
        }
        return RuntimeProfile.WeaponName.Equals(TEXT("Sniper Rifle"), ESearchCase::IgnoreCase)
            ? ERetailWeaponZoomScope::Sniper
            : ERetailWeaponZoomScope::Precision;
    }

    float ResolveRetailSniperScopeProgress(const float ZoomFactor)
    {
        return FMath::Clamp(ZoomFactor / RetailWeaponZoomMaximumFactor, 0.0f, 1.0f);
    }

    float ResolveRetailPrecisionScopeNumberSourceY(
        const float ZoomFactor,
        const float TextureHeight)
    {
        const float ScrollableHeight = FMath::Max(
            TextureHeight - RetailPrecisionScopeNumberClipHeight,
            0.0f);
        const float Progress = FMath::Clamp(
            (ZoomFactor - RetailWeaponZoomMinimumFactor) /
                (RetailWeaponZoomMaximumFactor - RetailWeaponZoomMinimumFactor),
            0.0f,
            1.0f);
        return ScrollableHeight * Progress;
    }

#if WITH_DEV_AUTOMATION_TESTS
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponHUDPresentationTest,
        "UnrealRed.Weapon.HUDPresentation",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponHUDPresentationTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile RuntimeProfile;
        RuntimeProfile.WeaponName = TEXT("Rocket Launcher");
        RuntimeProfile.HUDReticleFileName = TEXT("reticle_rocket.tga");
        RuntimeProfile.HUDLockedReticleFileName = TEXT("reticle_rocketlock.tga");

        TestEqual(
            TEXT("An ordinary weapon uses its authored native reticle"),
            ResolveRetailWeaponReticleFileName(RuntimeProfile, false, 0.0f),
            FString(TEXT("reticle_rocket_0.tga")));
        TestEqual(
            TEXT("A completed lock selects the authored locked reticle"),
            ResolveRetailWeaponReticleFileName(RuntimeProfile, true, 0.0f),
            FString(TEXT("reticle_rocketlock_0.tga")));
        TestTrue(
            TEXT("A zoom scope suppresses the ordinary bitmap reticle"),
            ResolveRetailWeaponReticleFileName(RuntimeProfile, true, 1.0f).IsEmpty());

        RuntimeProfile.bAltZoom = true;
        RuntimeProfile.WeaponName = TEXT("Sniper Rifle");
        TestEqual(
            TEXT("The stock Sniper Rifle selects the red hard-coded scope"),
            static_cast<uint8>(ResolveRetailWeaponZoomScope(RuntimeProfile, 1.0f)),
            static_cast<uint8>(ERetailWeaponZoomScope::Sniper));
        RuntimeProfile.WeaponName = TEXT("scope_assault_rifle");
        return TestEqual(
            TEXT("The other stock alt_zoom weapon selects the Precision scope"),
            static_cast<uint8>(ResolveRetailWeaponZoomScope(RuntimeProfile, 1.0f)),
            static_cast<uint8>(ERetailWeaponZoomScope::Precision));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponZoomScopeGeometryTest,
        "UnrealRed.Weapon.ZoomScopeGeometry",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponZoomScopeGeometryTest::RunTest(const FString& Parameters)
    {
        TestEqual(
            TEXT("The Sniper scope starts with one twelfth of its moving guides"),
            ResolveRetailSniperScopeProgress(1.0f),
            1.0f / 12.0f);
        TestEqual(
            TEXT("The Sniper scope guides reach full travel at factor twelve"),
            ResolveRetailSniperScopeProgress(12.0f),
            1.0f);
        TestEqual(
            TEXT("The Precision number strip begins at its first frame"),
            ResolveRetailPrecisionScopeNumberSourceY(1.0f, 256.0f),
            0.0f);
        TestEqual(
            TEXT("The Precision number strip ends with forty pixels visible"),
            ResolveRetailPrecisionScopeNumberSourceY(12.0f, 256.0f),
            216.0f);
        return TestEqual(
            TEXT("The Precision number strip is halfway through at factor 6.5"),
            ResolveRetailPrecisionScopeNumberSourceY(6.5f, 256.0f),
            108.0f);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionHUDDefinitionParsingTest,
        "UnrealRed.HUD.DefinitionParsing",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionHUDDefinitionParsingTest::RunTest(const FString& Parameters)
    {
        FRedFactionTableDocument HUDDocument;
        FRedFactionTableSection& Root = HUDDocument.Sections.AddDefaulted_GetRef();
        Root.Name = TEXT("Root");
        auto AddRootColor = [&Root](const TCHAR* Name, const TCHAR* Value)
        {
            FRedFactionTableEntry& Entry = Root.Entries.AddDefaulted_GetRef();
            Entry.Name = Name;
            Entry.Value = Value;
        };
        AddRootColor(TEXT("$HUD default color"), TEXT("{52,255,57,255}"));
        AddRootColor(TEXT("$HUD msg color"), TEXT("{228,205,32,255}"));
        AddRootColor(TEXT("$HUD msg bg color"), TEXT("{33,33,16,220}"));
        AddRootColor(TEXT("$HUD full color"), TEXT("{0,255,0,105}"));
        AddRootColor(TEXT("$HUD mid color"), TEXT("{255,255,0,150}"));
        AddRootColor(TEXT("$HUD low color"), TEXT("{255,0,0,150}"));
        AddRootColor(TEXT("$HUD countdown color"), TEXT("{153,153,153,255}"));
        AddRootColor(TEXT("$HUD body msg color"), TEXT("{53,109,53}"));

        const TPair<const TCHAR*, FIntPoint> Profiles[] = {
            {TEXT("640x480"), FIntPoint(640, 480)},
            {TEXT("800x600"), FIntPoint(800, 600)},
            {TEXT("1024x768"), FIntPoint(1024, 768)},
            {TEXT("1280x1024"), FIntPoint(1280, 1024)},
        };
        for (const TPair<const TCHAR*, FIntPoint>& FixtureProfile : Profiles)
        {
            FRedFactionTableSection& Section = HUDDocument.Sections.AddDefaulted_GetRef();
            Section.Name = FixtureProfile.Key;
            for (int32 CoordinateIndex = 0;
                 CoordinateIndex < RetailHUDCoordinateCount;
                 ++CoordinateIndex)
            {
                FRedFactionTableEntry& Entry = Section.Entries.AddDefaulted_GetRef();
                Entry.Name = FString::Printf(
                    TEXT("%d %d %d"),
                    CoordinateIndex,
                    FixtureProfile.Value.X + CoordinateIndex,
                    FixtureProfile.Value.Y + CoordinateIndex);
            }
        }

        FRedFactionHUDDefinition Definition;
        FString Error;
        TestTrue(
            TEXT("The decoded parser accepts all four 48-coordinate PC profiles"),
            ParseRetailHUDDefinition(HUDDocument, Definition, Error));
        TestEqual(TEXT("All PC profiles are retained"), Definition.Profiles.Num(), 4);
        TestEqual(
            TEXT("A three-channel table color receives opaque alpha"),
            Definition.BodyMessageColor,
            FColor(53, 109, 53, 255));
        const FRedFactionHUDLayoutProfile* Profile1024 = Definition.Profiles.Find(1024);
        TestNotNull(TEXT("The 1024 profile is keyed by width"), Profile1024);
        if (Profile1024)
        {
            TestEqual(TEXT("Every profile retains 48 coordinates"), Profile1024->Coordinates.Num(), 48);
            TestEqual(
                TEXT("Coordinate indices retain their authored values"),
                Profile1024->Coordinates[47],
                FIntPoint(1071, 815));
        }

        FRedFactionTableDocument SparseHUDDocument;
        for (const TPair<const TCHAR*, FIntPoint>& FixtureProfile : Profiles)
        {
            FRedFactionTableSection& Section =
                SparseHUDDocument.Sections.AddDefaulted_GetRef();
            Section.Name = FixtureProfile.Key;
            FRedFactionTableEntry& Entry = Section.Entries.AddDefaulted_GetRef();
            Entry.Name = TEXT("0 10 20");
        }
        FRedFactionHUDDefinition SparseDefinition;
        TestTrue(
            TEXT("RF accepts sparse coordinate profiles terminated by #End"),
            ParseRetailHUDDefinition(SparseHUDDocument, SparseDefinition, Error));
        const FRedFactionHUDLayoutProfile* SparseProfile640 =
            SparseDefinition.Profiles.Find(640);
        TestNotNull(TEXT("The sparse 640 profile is retained"), SparseProfile640);
        if (SparseProfile640)
        {
            TestEqual(
                TEXT("Unassigned RF coordinates retain the executable minus-one sentinel"),
                SparseProfile640->Coordinates[1],
                FIntPoint(-1, -1));
        }

        FRedFactionTableDocument AmmoDocument;
        FRedFactionTableSection& Ammo = AmmoDocument.Sections.AddDefaulted_GetRef();
        Ammo.Name = TEXT("Ammo");
        FRedFactionTableEntry& AmmoName = Ammo.Entries.AddDefaulted_GetRef();
        AmmoName.Name = TEXT("$Name");
        AmmoName.Value = TEXT("\"5.65mm AP\"");
        FRedFactionTableEntry& AmmoIcon = Ammo.Entries.AddDefaulted_GetRef();
        AmmoIcon.Name = TEXT("$HUD Icon Filename");
        AmmoIcon.Value = TEXT("\"bullet_icon_556.tga\"");
        TestTrue(
            TEXT("ammo.tbl HUD icon records parse without name inference"),
            ParseRetailAmmoIcons(AmmoDocument, Definition.AmmoIconsByType, Error));
        TestEqual(
            TEXT("Ammo icon lookup is case-insensitive and authored"),
            ResolveRetailAmmoIcon(Definition, TEXT("5.65MM AP")),
            FString(TEXT("bullet_icon_556.tga")));

        FRedFactionTableDocument PersonaDocument;
        FRedFactionTableSection& Personas = PersonaDocument.Sections.AddDefaulted_GetRef();
        Personas.Name = TEXT("Personas");
        auto AddPersonaEntry = [&Personas](const TCHAR* Name, const TCHAR* Value)
        {
            FRedFactionTableEntry& Entry = Personas.Entries.AddDefaulted_GetRef();
            Entry.Name = Name;
            Entry.Value = Value;
        };
        AddPersonaEntry(TEXT("$Name"), TEXT("\"Instructor\""));
        AddPersonaEntry(TEXT("$Display Name"), TEXT("\"Orion\""));
        AddPersonaEntry(TEXT("$Image"), TEXT("\"miner_persona_3.tga\""));
        TestTrue(
            TEXT("hud_personas.tbl records parse as authored units"),
            ParseRetailHUDPersonas(PersonaDocument, Definition.PersonasByName, Error));
        const FRedFactionHUDPersonaDefinition* Instructor = ResolveRetailHUDPersona(
            Definition,
            TEXT("Instructor"));
        TestNotNull(TEXT("Instructor resolves by its table key"), Instructor);
        if (Instructor)
        {
            TestEqual(TEXT("Instructor retains the Orion display label"), Instructor->DisplayName, FString(TEXT("Orion")));
            TestEqual(TEXT("Instructor retains its original portrait"), Instructor->ImageFileName, FString(TEXT("miner_persona_3.tga")));
        }
        return true;
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionHUDStatusMathTest,
        "UnrealRed.HUD.StatusMath",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionHUDStatusMathTest::RunTest(const FString& Parameters)
    {
        FRedFactionHUDDefinition Definition;
        FRedFactionHUDLayoutProfile Profile640;
        Profile640.Width = 640;
        Profile640.Height = 480;
        Profile640.Coordinates.Init(FIntPoint::ZeroValue, RetailHUDCoordinateCount);
        Profile640.Coordinates[6] = FIntPoint(518, 12);
        Profile640.Coordinates[20] = FIntPoint(320, 16);
        Profile640.Coordinates[21] = FIntPoint(16, 240);
        Profile640.Coordinates[22] = FIntPoint(320, 464);
        Profile640.Coordinates[23] = FIntPoint(624, 240);
        Profile640.Coordinates[37] = FIntPoint(320, 340);
        Definition.Profiles.Add(640, MoveTemp(Profile640));

        FRedFactionHUDLayoutProfile Profile1280;
        Profile1280.Width = 1280;
        Profile1280.Height = 1024;
        Profile1280.Coordinates.Init(FIntPoint::ZeroValue, RetailHUDCoordinateCount);
        Profile1280.Coordinates[6] = FIntPoint(1123, 27);
        Profile1280.Coordinates[20] = FIntPoint(640, 32);
        Profile1280.Coordinates[37] = FIntPoint(640, 700);
        Definition.Profiles.Add(1280, MoveTemp(Profile1280));

        TestEqual(
            TEXT("RF selects a HUD profile by width without checking height"),
            SelectRetailHUDActiveProfileWidth(Definition, 1280, INDEX_NONE),
            1280);
        TestEqual(
            TEXT("An unsupported width preserves the previously active RF profile"),
            SelectRetailHUDActiveProfileWidth(Definition, 1920, 1280),
            1280);
        TestEqual(
            TEXT("An unsupported initial width does not invent a profile"),
            SelectRetailHUDActiveProfileWidth(Definition, 1920, INDEX_NONE),
            INDEX_NONE);
        TestEqual(
            TEXT("The untouched RF active block retains its minus-one sentinel"),
            ResolveRetailHUDCoordinate(Definition, INDEX_NONE, 6),
            FIntPoint(-1, -1));
        TestEqual(
            TEXT("The active profile returns its authored ammo coordinate unchanged"),
            ResolveRetailHUDCoordinate(Definition, 1280, 6),
            FIntPoint(1123, 27));
        TestEqual(
            TEXT("The active profile returns its authored message coordinate unchanged"),
            ResolveRetailHUDCoordinate(Definition, 1280, 37),
            FIntPoint(640, 700));

        TestEqual(TEXT("Health quantizes downward by ten"), ResolveRetailHealthFrame(99.9f), 90);
        TestEqual(TEXT("Health frame selection clamps high"), ResolveRetailHealthFrame(140.0f), 100);
        TestEqual(TEXT("Living RF health display has a floor of one"), ResolveRetailHealthDisplayValue(0.75f), 1);
        TestEqual(TEXT("RF health display truncates fractional life"), ResolveRetailHealthDisplayValue(99.9f), 99);
        TestEqual(TEXT("Suit uses its configured maximum"), ResolveRetailSuitFrame(25.0f, 50.0f), 50);
        TestEqual(
            TEXT("An empty RF power-ammo reserve displays zero clips"),
            ResolveRetailSpecialAmmoReserveDisplay(0, 100),
            0);
        TestEqual(
            TEXT("A partial RF power-ammo reserve rounds up to one clip"),
            ResolveRetailSpecialAmmoReserveDisplay(1, 100),
            1);
        TestEqual(
            TEXT("An exact RF power-ammo reserve retains its clip count"),
            ResolveRetailSpecialAmmoReserveDisplay(200, 100),
            2);
        TestEqual(
            TEXT("RF power-ammo reserve display uses ceiling division"),
            ResolveRetailSpecialAmmoReserveDisplay(201, 100),
            3);
        TestEqual(
            TEXT("RF visibility alpha truncates instead of rounding"),
            ResolveRetailVisibilityColor(FColor(10, 20, 30, 105), 0.5f),
            FColor(10, 20, 30, 52));
        TestEqual(
            TEXT("Ordinary RF clip assembly preserves alpha but selects white RGB"),
            ResolveRetailAmmoAssemblyColor(true, FColor(52, 255, 57, 255)),
            FColor(255, 255, 255, 255));
        TestEqual(
            TEXT("Power and no-clip RF assemblies retain the default HUD color"),
            ResolveRetailAmmoAssemblyColor(false, FColor(52, 255, 57, 255)),
            FColor(52, 255, 57, 255));
        TestEqual(
            TEXT("An inactive paired ammo row uses RF's rounded thirty-percent source alpha"),
            ResolveRetailPairedAmmoVisibilityColor(
                FColor(255, 255, 255, 255),
                1.0f,
                true),
            FColor(255, 255, 255, 77));
        TestEqual(
            TEXT("Paired ammo visibility still truncates after inactive-row dimming"),
            ResolveRetailPairedAmmoVisibilityColor(
                FColor(255, 255, 255, 255),
                0.5f,
                true),
            FColor(255, 255, 255, 38));

        const TArray<FRetailMachinePistolHUDRow> BaseModeRows =
            ResolveRetailMachinePistolHUDRows(false, false);
        TestEqual(
            TEXT("Single-player Machine Pistol status contains both magazine rows"),
            BaseModeRows.Num(),
            2);
        if (BaseModeRows.Num() == 2)
        {
            TestTrue(
                TEXT("The base Machine Pistol row is first and active"),
                !BaseModeRows[0].bSpecial && !BaseModeRows[0].bInactive &&
                    FMath::IsNearlyZero(BaseModeRows[0].VerticalOffset));
            TestTrue(
                TEXT("The special Machine Pistol row is second, offset 45 pixels, and inactive"),
                BaseModeRows[1].bSpecial && BaseModeRows[1].bInactive &&
                    FMath::IsNearlyEqual(
                        BaseModeRows[1].VerticalOffset,
                        RetailMachinePistolSpecialRowOffsetPixels));
        }

        const TArray<FRetailMachinePistolHUDRow> SpecialModeRows =
            ResolveRetailMachinePistolHUDRows(true, false);
        if (SpecialModeRows.Num() == 2)
        {
            TestTrue(
                TEXT("Custom mode dims the base row and activates the special row"),
                SpecialModeRows[0].bInactive &&
                    !SpecialModeRows[1].bInactive);
        }
        const TArray<FRetailMachinePistolHUDRow> MultiplayerRows =
            ResolveRetailMachinePistolHUDRows(false, true);
        TestEqual(
            TEXT("Multiplayer suppresses RF's second Machine Pistol magazine row"),
            MultiplayerRows.Num(),
            1);
        if (MultiplayerRows.Num() == 1)
        {
            TestTrue(
                TEXT("The retained multiplayer row is the base Machine Pistol at offset zero"),
                !MultiplayerRows[0].bSpecial &&
                    FMath::IsNearlyZero(MultiplayerRows[0].VerticalOffset));
        }
        TestEqual(
            TEXT("Half power selects the decoded mid color with alpha fifty"),
            ResolveRetailPowerBarColor(Definition, 0.5f),
            FColor(255, 255, 0, 50));
        TestTrue(
            TEXT("Weapon visibility reaches one in 0.3 seconds"),
            FMath::IsNearlyEqual(AdvanceRetailWeaponDisplayAlpha(0.0f, 1.0f, 0.3f), 1.0f));
        FRedFactionHUDPersonaOpacity Persona;
        Persona.Activate(); Persona.Advance(0.1f);
        Persona.ObserveCompletion(true,true);
        TestEqual(TEXT("An expired timer retains the panel while its voice plays"),Persona.Target,1.0f);
        Persona.Advance(0.1f); Persona.ObserveCompletion(true,false);
        TestEqual(TEXT("Voice completion retains current-frame opacity"),Persona.Current,1.0f);
        TestEqual(TEXT("Voice completion requests fade on the next admitted frame"),Persona.Target,0.0f);
        Persona.Advance(0.375f);
        TestEqual(TEXT("Persona fades to half over 0.375 admitted seconds"),Persona.Current,0.5f);
        Persona.Activate(); Persona.Advance(0.01f);
        TestEqual(TEXT("Replacement immediately restores full opacity"),Persona.Current,1.0f);
        Persona.ObserveCompletion(true,false); Persona.Advance(0.75f);
        TestEqual(TEXT("Completed fade reaches retirement"),Persona.Current,0.0f);
        TestEqual(
            TEXT("Mission countdown uses RF's minutes and one-decimal seconds format"),
            FormatRetailMissionCountdown(65.25f),
            FString(TEXT("01:05.2")));
        return true;
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionHUDWorldTargetPresentationTest,
        "UnrealRed.HUD.WorldTargetPresentation",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionHUDWorldTargetPresentationTest::RunTest(
        const FString& Parameters)
    {
        TestEqual(
            TEXT("An eligible target uses RF's opaque green"),
            ResolveRetailWorldTargetBracketColor(true),
            FColor(32, 192, 32, 255));
        TestEqual(
            TEXT("An ineligible target uses RF's translucent red"),
            ResolveRetailWorldTargetBracketColor(false),
            FColor(192, 32, 32, 128));
        TestEqual(
            TEXT("An armed target timer overrides eligibility with RF red"),
            ResolveRetailWorldTargetBracketColor(true, true),
            FColor(192, 32, 32, 128));
        TestTrue(
            TEXT("The RF seven-radian pulse reaches its three-pixel amplitude"),
            FMath::IsNearlyEqual(
                ResolveRetailWorldTargetPulseExpansion(PI / 14.0f),
                3.0f));

        TArray<TPair<FVector2D, FVector2D>> Segments;
        BuildRetailWorldTargetCornerSegments(
            FVector2D(10.0f, 20.0f),
            FVector2D(110.0f, 70.0f),
            Segments);
        TestEqual(TEXT("RF target brackets contain eight line segments"), Segments.Num(), 8);
        if (Segments.Num() == 8)
        {
            TestTrue(
                TEXT("A horizontal corner segment occupies exactly twenty percent"),
                Segments[0].Value.Equals(FVector2D(30.0f, 20.0f)));
            TestTrue(
                TEXT("A vertical corner segment occupies exactly twenty percent"),
                Segments[2].Value.Equals(FVector2D(10.0f, 30.0f)));
            TestTrue(
                TEXT("The final segment terminates at the lower-right corner"),
                Segments[7].Value.Equals(FVector2D(110.0f, 70.0f)));
        }
        return true;
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionHUDCompositionOrderingTest,
        "UnrealRed.HUD.CompositionOrdering",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionHUDCompositionOrderingTest::RunTest(
        const FString& Parameters)
    {
        static_cast<void>(Parameters);
        TestTrue(
            TEXT("World-space HUD targets use coordinates relative to their owning player viewport"),
            RetailHUDUsesPlayerViewportRelativeProjection);

        const TArray<ERetailHUDCompositionPass> OrdinaryOrder =
            ResolveRetailHUDCompositionOrder(false, false);
        const int32 WeaponIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::WeaponOrScope);
        const int32 PlayerStatusIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::PlayerStatus);
        const int32 AmmoIndex = OrdinaryOrder.IndexOfByKey(ERetailHUDCompositionPass::WeaponStatus);
        const int32 MessageIndex = OrdinaryOrder.IndexOfByKey(ERetailHUDCompositionPass::MissionMessage);
        const int32 MultiplayerIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::MultiplayerStatus);
        const int32 TargetIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::WorldTargets);
        const int32 CountdownIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::MissionCountdown);
        const int32 MultiplayerLateIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::MultiplayerLate);
        const int32 PauseIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::Pause);
        const int32 TintIndex = OrdinaryOrder.IndexOfByKey(
            ERetailHUDCompositionPass::ScreenTint);
        TestTrue(
            TEXT("Weapon reticles and scopes remain below the ordinary status HUD"),
            WeaponIndex < PlayerStatusIndex);
        TestTrue(TEXT("Ammo precedes messages, which precede health/status"),
            AmmoIndex < MessageIndex && MessageIndex < PlayerStatusIndex);
        TestTrue(
            TEXT("Ordinary multiplayer status is below projected world targets"),
            MultiplayerIndex < TargetIndex);
        TestTrue(
            TEXT("World targets remain below mission countdown and multiplayer-late overlays"),
            TargetIndex < CountdownIndex &&
                CountdownIndex < MultiplayerLateIndex);
        TestTrue(
            TEXT("Pause remains below the decoded final full-screen tint"),
            PauseIndex < TintIndex && TintIndex == OrdinaryOrder.Num() - 1);

        const TArray<ERetailHUDCompositionPass> ScannerOrder =
            ResolveRetailHUDCompositionOrder(true, false);
        TestFalse(
            TEXT("Scanner presentation bypasses ordinary player status"),
            ScannerOrder.Contains(ERetailHUDCompositionPass::PlayerStatus));
        TestFalse(
            TEXT("Scanner presentation bypasses ordinary world targets"),
            ScannerOrder.Contains(ERetailHUDCompositionPass::WorldTargets));
        return TestEqual(
            TEXT("Scanner presentation retains tint as its final overlay"),
            static_cast<uint8>(ScannerOrder.Last()),
            static_cast<uint8>(ERetailHUDCompositionPass::ScreenTint));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionHUDVisibilityStateTest,
        "UnrealRed.HUD.VisibilityState",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionHUDVisibilityStateTest::RunTest(const FString& Parameters)
    {
        FRedFactionHUDVisibilitySnapshot Visibility;
        TestEqual(
            TEXT("Retail defaults enable all five serialized HUD layers"),
            Visibility.ToRetailSaveMask(),
            0x7C0u);

        Visibility.SetLayerEnabled(ERedFactionHUDLayer::WeaponStatus, false);
        Visibility.SetLayerEnabled(ERedFactionHUDLayer::PersonaMessages, false);
        TestEqual(
            TEXT("Each HUD layer owns its decoded save bit independently"),
            Visibility.ToRetailSaveMask(),
            0x540u);

        const FRedFactionHUDVisibilitySnapshot Restored =
            FRedFactionHUDVisibilitySnapshot::FromRetailSaveMask(0x2C0u);
        TestTrue(TEXT("Restore retains the master HUD bit"), Restored.bMasterEnabled);
        TestTrue(TEXT("Restore retains the weapon-status bit"), Restored.bWeaponStatusEnabled);
        TestFalse(TEXT("Restore clears an absent player-status bit"), Restored.bPlayerStatusEnabled);
        TestTrue(TEXT("Restore retains the persona-message bit"), Restored.bPersonaMessagesEnabled);
        TestFalse(TEXT("Restore clears an absent reticle bit"), Restored.bReticleEnabled);
        return TestEqual(
            TEXT("Decoded visibility state round-trips through RF's player mask"),
            Restored.ToRetailSaveMask(),
            0x2C0u);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionHUDSelectedInstallContractTest,
        "UnrealRed.HUD.SelectedInstallContract",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionHUDSelectedInstallContractTest::RunTest(const FString& Parameters)
    {
        FString InstallRoot;
        if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
        {
            AddError(TEXT("SelectedInstallContract requires -RFInstallDir=<selected Red Faction installation>."));
            return false;
        }

        UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
        URedFactionInstallSubsystem* InstallSubsystem =
            NewObject<URedFactionInstallSubsystem>(GameInstance);
        FString Error;
        if (!InstallSubsystem->SetRuntimeInstallRootOverride(InstallRoot, Error))
        {
            AddError(FString::Printf(TEXT("Selected install was rejected: %s"), *Error));
            return false;
        }

        auto ParseSelectedTable = [InstallSubsystem](
            const TCHAR* LogicalName,
            FRedFactionTableDocument& OutDocument,
            FString& OutError)
        {
            TArray<uint8> Bytes;
            if (!InstallSubsystem->ReadVirtualFileBytes(LogicalName, Bytes, OutError))
            {
                return false;
            }
            TArray<ANSICHAR> TextBytes;
            TextBytes.SetNumUninitialized(Bytes.Num() + 1);
            if (!Bytes.IsEmpty())
            {
                FMemory::Memcpy(TextBytes.GetData(), Bytes.GetData(), Bytes.Num());
            }
            TextBytes.Last() = '\0';
            return URedFactionImportLibrary::ParseTableText(
                LogicalName,
                ANSI_TO_TCHAR(TextBytes.GetData()),
                OutDocument,
                OutError);
        };

        FRedFactionTableDocument HUDDocument;
        FRedFactionTableDocument AmmoDocument;
        FRedFactionTableDocument PersonaDocument;
        FRedFactionHUDDefinition Definition;
        if (!ParseSelectedTable(TEXT("hud.tbl"), HUDDocument, Error) ||
            !ParseRetailHUDDefinition(HUDDocument, Definition, Error) ||
            !ParseSelectedTable(TEXT("ammo.tbl"), AmmoDocument, Error) ||
            !ParseRetailAmmoIcons(AmmoDocument, Definition.AmmoIconsByType, Error) ||
            !ParseSelectedTable(TEXT("hud_personas.tbl"), PersonaDocument, Error) ||
            !ParseRetailHUDPersonas(PersonaDocument, Definition.PersonasByName, Error))
        {
            AddError(FString::Printf(TEXT("Selected-install HUD tables failed: %s"), *Error));
            return false;
        }

        TestEqual(TEXT("Selected hud.tbl retains four PC profiles"), Definition.Profiles.Num(), 4);
        TestEqual(TEXT("Selected ammo.tbl retains all ammo records"), Definition.AmmoIconsByType.Num(), 16);
        TestEqual(TEXT("Selected hud_personas.tbl retains all personas"), Definition.PersonasByName.Num(), 9);
        TestEqual(
            TEXT("Selected default HUD color matches the decoded table"),
            Definition.DefaultColor,
            FColor(52, 255, 57, 255));
        const FRedFactionHUDLayoutProfile* Profile640 = Definition.Profiles.Find(640);
        TestNotNull(TEXT("Selected hud.tbl contains the 640x480 reference profile"), Profile640);
        if (Profile640)
        {
            TestEqual(
                TEXT("Selected health bitmap coordinate is authored"),
                Profile640->Coordinates[0],
                FIntPoint(24, 25));
            TestEqual(
                TEXT("Selected right damage center is authored"),
                Profile640->Coordinates[23],
                FIntPoint(624, 240));
        }
        TestEqual(
            TEXT("Selected ammo.tbl supplies the 5.65mm icon"),
            ResolveRetailAmmoIcon(Definition, TEXT("5.65mm AP")),
            FString(TEXT("bullet_icon_556.tga")));
        const FRedFactionHUDPersonaDefinition* Instructor = ResolveRetailHUDPersona(
            Definition,
            TEXT("Instructor"));
        TestNotNull(TEXT("Selected persona table resolves Instructor"), Instructor);
        if (Instructor)
        {
            TestEqual(TEXT("Selected Instructor display name is Orion"), Instructor->DisplayName, FString(TEXT("Orion")));
            TestEqual(TEXT("Selected Instructor portrait is authored"), Instructor->ImageFileName, FString(TEXT("miner_persona_3.tga")));
        }

        const TCHAR* RequiredAssets[] = {
            TEXT("hud.tbl"),
            TEXT("ammo.tbl"),
            TEXT("hud_personas.tbl"),
            TEXT("bigfont.vf"),
            TEXT("smallfont.vf"),
            TEXT("rfpc-medium.vf"),
            TEXT("health0_0.tga"),
            TEXT("health100_0.tga"),
            TEXT("enviro0_0.tga"),
            TEXT("enviro100_0.tga"),
            TEXT("ammo_bar_0.tga"),
            TEXT("ammo_bar_power_0.tga"),
            TEXT("noclip_ammo_bar_0.tga"),
            TEXT("ammo_signal_green_0.tga"),
            TEXT("ammo_signal_red_0.tga"),
            TEXT("bullet_icon_0.tga"),
            TEXT("bullet_icon_556_0.tga"),
            TEXT("bullet_icon_shotgun_0.tga"),
            TEXT("bullet_icon_50cal_0.tga"),
            TEXT("bullet_icon_powercell_0.tga"),
            TEXT("bullet_icon_rocket_0.tga"),
            TEXT("bullet_icon_gascanister_0.tga"),
            TEXT("bullet_icon_aluminum_0.tga"),
            TEXT("damage_indicator.tga"),
            TEXT("persona_capek.tga"),
            TEXT("persona_eos.tga"),
            TEXT("persona_hendrix.tga"),
            TEXT("miner_persona_3.tga"),
            TEXT("persona_masako.tga"),
            TEXT("miner_persona.tga"),
            TEXT("ultor_persona.tga"),
            TEXT("body_indicator.tga"),
            TEXT("health_jeep.tga"),
            TEXT("health_driller.tga"),
            TEXT("health_vehicleframe.tga"),
            TEXT("ws_riotstick.tga"),
            TEXT("ws_pistol.tga"),
            TEXT("ws_shotgun.tga"),
            TEXT("ws_sniper.tga"),
            TEXT("ws_precision.tga"),
            TEXT("ws_machpistol.tga"),
            TEXT("ws_assault.tga"),
            TEXT("ws_railgun.tga"),
            TEXT("ws_machinegun.tga"),
            TEXT("ws_rocketlauncher.tga"),
            TEXT("ws_remotecharge.tga"),
            TEXT("ws_grenade.tga"),
            TEXT("ws_flamethrow.tga"),
            TEXT("ws_fusion.tga"),
            TEXT("ws_riotshield.tga"),
        };
        for (const TCHAR* LogicalName : RequiredAssets)
        {
            FRedFactionVirtualFileLocation Location;
            Error.Reset();
            const bool bResolved = InstallSubsystem->ResolveVirtualFileLocation(
                LogicalName,
                Location,
                Error);
            TestTrue(
                *FString::Printf(TEXT("Resolve selected-install HUD asset %s: %s"), LogicalName, *Error),
                bResolved && Location.Size > 0);
        }

        const TCHAR* RequiredFonts[] = {
            TEXT("bigfont.vf"),
            TEXT("smallfont.vf"),
            TEXT("rfpc-medium.vf"),
        };
        for (const TCHAR* LogicalName : RequiredFonts)
        {
            TArray<uint8> FontBytes;
            FRedFactionVfDecodedData FontData;
            Error.Reset();
            if (!InstallSubsystem->ReadVirtualFileBytes(LogicalName, FontBytes, Error) ||
                !FRedFactionVfFont::DecodeBytes(FontBytes, FontData, Error))
            {
                AddError(FString::Printf(TEXT("Decode selected HUD font %s: %s"), LogicalName, *Error));
                continue;
            }
            TestTrue(
                *FString::Printf(TEXT("%s exposes RF glyph metrics"), LogicalName),
                FontData.GlyphCount > 0 && FontData.Height > 0);
            TestEqual(
                *FString::Printf(TEXT("%s uses RF.exe's selected atlas width"), LogicalName),
                FontData.AtlasWidth,
                256);
            TestEqual(
                *FString::Printf(TEXT("%s uses RF.exe's selected atlas height"), LogicalName),
                FontData.AtlasHeight,
                256);
        }
        return !HasAnyErrors();
    }
#endif
}

// A scoped transform keeps fonts, bitmaps, rectangles and wrapping in one
// coordinate space. It restores the physical player Canvas before projection,
// scopes, engine HUD work and full-viewport effects. Nested widget calls share it.
struct FRedFactionHUDCanvasScope
{
    ARedFactionBrowserHUD& HUD;
    UCanvas* Canvas = nullptr;
    int32 Width = 0, Height = 0;
    float ClipX = 0, ClipY = 0;
    explicit FRedFactionHUDCanvasScope(ARedFactionBrowserHUD& InHUD) : HUD(InHUD)
    {
        if (HUD.bRetailHUDCanvasScaled || HUD.UsesNativePixelHUD() ||
            !HUD.Canvas || !HUD.Canvas->Canvas || HUD.Canvas->SizeX <= 0 || HUD.Canvas->SizeY <= 0) return;
        Canvas = HUD.Canvas; Width = Canvas->SizeX; Height = Canvas->SizeY;
        ClipX = Canvas->ClipX; ClipY = Canvas->ClipY;
        const auto Fit = FRedFactionHUDViewportFit::ForSize(Width, Height);
        Canvas->Canvas->PushRelativeTransform(FScaleMatrix(FVector(Fit.Scale,Fit.Scale,1)));
        Canvas->SizeX = Fit.Width; Canvas->SizeY = Fit.Height;
        HUD.RetailHUDScaledProfileWidth = Fit.ProfileWidth;
        Canvas->ClipX = Canvas->SizeX; Canvas->ClipY = Canvas->SizeY;
        HUD.bRetailHUDCanvasScaled = true;
    }
    ~FRedFactionHUDCanvasScope()
    {
        if (!Canvas) return;
        Canvas->Canvas->PopTransform();
        Canvas->SizeX = Width; Canvas->SizeY = Height; Canvas->ClipX = ClipX; Canvas->ClipY = ClipY;
        HUD.bRetailHUDCanvasScaled = false;
    }
};

bool ARedFactionBrowserHUD::UsesNativePixelHUD()
{
    return CVarRFHUDNativePixels.GetValueOnGameThread() != 0;
}

void ARedFactionBrowserHUD::SetNativePixelHUD(bool bNative)
{
    CVarRFHUDNativePixels.AsVariable()->Set(bNative ? 1 : 0, ECVF_SetByConsole);
}

FIntPoint ARedFactionBrowserHUD::GetRetailHUDCoordinate(const int32 Index) const
{
    if (!bRetailHUDCanvasScaled || !Canvas) return ResolveRetailHUDCoordinate(RetailHUDDefinition, RetailHUDActiveProfileWidth, Index);
    // Modified games may only bring the smallest layout.
    const FRedFactionHUDLayoutProfile* Profile = RetailHUDDefinition.Profiles.Find(RetailHUDScaledProfileWidth);
    if (!Profile) Profile = RetailHUDDefinition.Profiles.Find(640);
    if (!Profile || !Profile->Coordinates.IsValidIndex(Index)) return FIntPoint(-1, -1);
    return Profile->Coordinates[Index] +
        FRedFactionHUDViewportFit::Shift(Index, FIntPoint(Canvas->SizeX - Profile->Width, Canvas->SizeY - Profile->Height));
}

UTexture2D* ARedFactionBrowserHUD::ResolveWeaponHUDTexture(
    const FString& LogicalName,
    const bool bAnimated)
{
    FString TrimmedLogicalName = LogicalName;
    TrimmedLogicalName.TrimStartAndEndInline();
    if (TrimmedLogicalName.IsEmpty())
    {
        return nullptr;
    }

    const UGameInstance* GameInstance = GetGameInstance();
    const URedFactionInstallSubsystem* InstallSubsystem = GameInstance
        ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>()
        : nullptr;
    const FString CurrentInstallRoot = InstallSubsystem
        ? InstallSubsystem->GetResolvedInstallRoot()
        : FString();
    const uint64 CurrentSourceGeneration = InstallSubsystem
        ? InstallSubsystem->SynchronizeVirtualFileSourceGeneration()
        : 0;
    if (!CurrentInstallRoot.Equals(WeaponHUDTextureInstallRoot, ESearchCase::IgnoreCase) ||
        CurrentSourceGeneration != WeaponHUDTextureSourceGeneration)
    {
        WeaponHUDTextureInstallRoot = CurrentInstallRoot;
        WeaponHUDTextureSourceGeneration = CurrentSourceGeneration;
        WeaponHUDTextures.Reset();
        NextWeaponHUDTextureLoadAttemptSeconds.Reset();
    }
    if (CurrentInstallRoot.IsEmpty())
    {
        return nullptr;
    }

    FString TextureKey = TrimmedLogicalName;
    TextureKey.ToLowerInline();
    if (!bAnimated)
    {
        if (const TObjectPtr<UTexture2D>* CachedTexture = WeaponHUDTextures.Find(TextureKey))
        {
            if (CachedTexture->Get() && CachedTexture->Get()->GetResource())
            {
                return CachedTexture->Get();
            }
            WeaponHUDTextures.Remove(TextureKey);
        }
    }

    const UWorld* World = GetWorld();
    const double CurrentTimeSeconds = World ? World->GetTimeSeconds() : 0.0;
    if (const double* NextAttemptSeconds = NextWeaponHUDTextureLoadAttemptSeconds.Find(TextureKey))
    {
        if (CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) < *NextAttemptSeconds)
        {
            return nullptr;
        }
    }
    NextWeaponHUDTextureLoadAttemptSeconds.Add(TextureKey, CurrentTimeSeconds + 1.0);

    UTexture2D* LoadedTexture = nullptr;
    bool bHasAlpha = false;
    FString ResolvedLogicalName;
    FString Error;
    const bool bLoadedTexture = bAnimated
        ? URedFactionImportLibrary::LoadVirtualAnimatedTexturePreview(
            this,
            TrimmedLogicalName,
            LoadedTexture,
            bHasAlpha,
            ResolvedLogicalName,
            Error)
        : URedFactionImportLibrary::LoadVirtualTexturePreview(
            this,
            TrimmedLogicalName,
            LoadedTexture,
            bHasAlpha,
            ResolvedLogicalName,
            Error);
    if (!bLoadedTexture ||
        !LoadedTexture)
    {
        UE_LOG(
            LogRedFactionBrowserHUD,
            Verbose,
            TEXT("Unable to stream weapon HUD texture %s: %s"),
            *TrimmedLogicalName,
            *Error);
        return nullptr;
    }

    if (!bAnimated)
    {
        WeaponHUDTextures.Add(TextureKey, LoadedTexture);
    }
    NextWeaponHUDTextureLoadAttemptSeconds.Remove(TextureKey);
    return LoadedTexture;
}

bool ARedFactionBrowserHUD::IsSplitScreenViewport() const
{
    const UGameInstance* GameInstance = GetGameInstance();
    return GameInstance && GameInstance->GetNumLocalPlayers() > 1;
}

void ARedFactionBrowserHUD::DrawOrdinaryWeaponReticle(
    const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
    const bool bLockComplete)
{
    FRedFactionHUDCanvasScope Layout(*this);
    const FString ReticleFileName = ResolveRetailWeaponReticleFileName(
        RuntimeProfile,
        bLockComplete,
        0.0f);
    UTexture2D* ReticleTexture = ResolveWeaponHUDTexture(ReticleFileName);
    if (!Canvas || !ReticleTexture || !ReticleTexture->GetResource())
    {
        return;
    }

    const float ReticleWidth = static_cast<float>(ReticleTexture->GetSizeX());
    const float ReticleHeight = static_cast<float>(ReticleTexture->GetSizeY());
    DrawRetailStatusTexture(ReticleTexture, FVector2D(
        (static_cast<float>(Canvas->SizeX) - ReticleWidth) * 0.5f,
        (static_cast<float>(Canvas->SizeY) - ReticleHeight) * 0.5f));
}

void ARedFactionBrowserHUD::DrawSniperScope(const float ZoomFactor)
{
    if (!Canvas)
    {
        return;
    }

    const float ViewWidth = static_cast<float>(Canvas->SizeX);
    const float ViewHeight = static_cast<float>(Canvas->SizeY);
    const float CenterX = ViewWidth * 0.5f;
    const float CenterY = ViewHeight * 0.5f;
    UTexture2D* CornerTexture = ResolveWeaponHUDTexture(TEXT("scope_zoom_corner256_red.tga"));
    float Aspect = 1.0f;
    if (CornerTexture && CornerTexture->GetSizeY() > 0)
        Aspect = float(CornerTexture->GetSizeX()) / CornerTexture->GetSizeY();
    const float ScopeHalfHeight = UsesNativePixelHUD() ? CenterY : FMath::Min(CenterY, CenterX / Aspect);
    const float ScopeHalfWidth = ScopeHalfHeight * Aspect;
    const float WidgetScale = UsesNativePixelHUD() ? 1.0f : FRedFactionHUDViewportFit::ForSize(Canvas->SizeX, Canvas->SizeY).Scale;
    const float FrameScale = ScopeHalfHeight / 240.0f;

    DrawRect(FLinearColor(180.0f / 255.0f, 0.0f, 0.0f, 90.0f / 255.0f), 0.0f, 0.0f, ViewWidth, ViewHeight);
    DrawMirroredScannerTexture(
        CornerTexture,
        FVector2D(CenterX - ScopeHalfWidth, CenterY - ScopeHalfHeight),
        FVector2D(ScopeHalfWidth * 2.0f, ScopeHalfHeight * 2.0f),
        FLinearColor::White);

    const float LeftBarWidth = FMath::Max(CenterX - ScopeHalfWidth, 0.0f);
    const float RightBarX = CenterX + ScopeHalfWidth;
    DrawRect(FLinearColor::Black, 0.0f, 0.0f, LeftBarWidth, ViewHeight);
    DrawRect(FLinearColor::Black, RightBarX, 0.0f, FMath::Max(ViewWidth - RightBarX, 0.0f), ViewHeight);
    DrawRect(FLinearColor::Black, 0, 0, ViewWidth, CenterY-ScopeHalfHeight);
    DrawRect(FLinearColor::Black, 0, CenterY+ScopeHalfHeight, ViewWidth, CenterY-ScopeHalfHeight);


    const float GuideHalfExtent = ScopeHalfHeight * 0.5625f;
    const float HorizontalOuterLength = CenterX - GuideHalfExtent;
    const float VerticalOuterLength = CenterY - GuideHalfExtent;
    const float MovingLength = GuideHalfExtent * ResolveRetailSniperScopeProgress(ZoomFactor);
    const FLinearColor GuideColor(0.0f, 0.0f, 0.0f, 64.0f / 255.0f);
    const FLinearColor StrongGuideColor(0.0f, 0.0f, 0.0f, 150.0f / 255.0f);
    DrawRect(GuideColor, CenterX - 1.0f, 0.0f, 2.0f, ViewHeight);
    DrawRect(GuideColor, 0.0f, CenterY - 1.0f, ViewWidth, 2.0f);
    DrawRect(StrongGuideColor, CenterX - 2.0f, 0.0f, 4.0f, VerticalOuterLength);
    DrawRect(StrongGuideColor, CenterX - 2.0f, ViewHeight - VerticalOuterLength, 4.0f, VerticalOuterLength);
    DrawRect(StrongGuideColor, 0.0f, CenterY - 2.0f, HorizontalOuterLength, 4.0f);
    DrawRect(StrongGuideColor, ViewWidth - HorizontalOuterLength, CenterY - 2.0f, HorizontalOuterLength, 4.0f);
    DrawRect(StrongGuideColor, CenterX - 1.0f, VerticalOuterLength, 2.0f, MovingLength);
    DrawRect(StrongGuideColor, CenterX - 1.0f, GuideHalfExtent + CenterY - MovingLength, 2.0f, MovingLength);
    DrawRect(StrongGuideColor, HorizontalOuterLength, CenterY - 1.0f, MovingLength, 2.0f);
    DrawRect(StrongGuideColor, GuideHalfExtent + CenterX - MovingLength, CenterY - 1.0f, MovingLength, 2.0f);

    if (!IsSplitScreenViewport())
    {
        if (UTexture2D* NumbersTexture = ResolveWeaponHUDTexture(TEXT("scope_numbers.vbm"), true))
        {
            DrawTextureSimple(NumbersTexture,
                UsesNativePixelHUD() ? ViewWidth*0.71f : CenterX+0.21f*640.0f*FrameScale,
                CenterY+4.0f*WidgetScale,WidgetScale,false);
        }
        if (UTexture2D* LightTexture = ResolveWeaponHUDTexture(TEXT("scope_light.vbm"), true))
        {
            DrawTextureSimple(LightTexture,
                UsesNativePixelHUD() ? ViewWidth*0.26f : CenterX-0.24f*640.0f*FrameScale,
                CenterY-3.0f*WidgetScale,WidgetScale,false);
        }
    }
}

void ARedFactionBrowserHUD::DrawPrecisionScope(const float ZoomFactor)
{
    if (!Canvas)
    {
        return;
    }

    const float ViewWidth = static_cast<float>(Canvas->SizeX);
    const float ViewHeight = static_cast<float>(Canvas->SizeY);
    const float CenterX = ViewWidth * 0.5f;
    const float CenterY = ViewHeight * 0.5f;
    UTexture2D* CircleTexture = ResolveWeaponHUDTexture(TEXT("ass2_scope_circle.tga"));
    float Aspect = 1.0f;
    if (CircleTexture && CircleTexture->GetSizeY() > 0)
        Aspect = float(CircleTexture->GetSizeX()) / CircleTexture->GetSizeY();
    const float ScopeHalfHeight = UsesNativePixelHUD() ? CenterY : FMath::Min(CenterY, CenterX / Aspect);
    const float ScopeHalfWidth = ScopeHalfHeight * Aspect;
    const float WidgetScale = UsesNativePixelHUD() ? 1.0f : FRedFactionHUDViewportFit::ForSize(Canvas->SizeX, Canvas->SizeY).Scale;
    const float FrameScale = ScopeHalfHeight / 240.0f;

    DrawRect(FLinearColor(0.0f, 180.0f / 255.0f, 0.0f, 90.0f / 255.0f), 0.0f, 0.0f, ViewWidth, ViewHeight);
    DrawMirroredScannerTexture(
        CircleTexture,
        FVector2D(CenterX - ScopeHalfWidth, CenterY - ScopeHalfHeight),
        FVector2D(ScopeHalfWidth * 2.0f, ScopeHalfHeight * 2.0f),
        FLinearColor::White);

    const float LeftBarWidth = FMath::Max(CenterX - ScopeHalfWidth, 0.0f);
    const float RightBarX = CenterX + ScopeHalfWidth;
    DrawRect(FLinearColor::Black, 0.0f, 0.0f, LeftBarWidth, ViewHeight);
    DrawRect(FLinearColor::Black, RightBarX, 0.0f, FMath::Max(ViewWidth - RightBarX, 0.0f), ViewHeight);
    DrawRect(FLinearColor::Black, 0, 0, ViewWidth, CenterY-ScopeHalfHeight);
    DrawRect(FLinearColor::Black, 0, CenterY+ScopeHalfHeight, ViewWidth, CenterY-ScopeHalfHeight);


    const float GuideWidth = UsesNativePixelHUD() ? ViewWidth : 640.0f*FrameScale;
    const float GuideHeight = UsesNativePixelHUD() ? ViewHeight : 480.0f*FrameScale;
    const float GuideBaseY = CenterY-GuideHeight*0.5f;
    const FLinearColor GuideColor(0.0f, 0.0f, 0.0f, 128.0f / 255.0f);
    DrawRect(GuideColor, CenterX, CenterY - GuideHeight * 0.35f, 1.0f, GuideHeight * 0.70f);
    DrawRect(GuideColor, CenterX - GuideWidth * 0.10f, CenterY, GuideWidth * 0.20f, 1.0f);
    DrawRect(GuideColor, CenterX - 6.0f*WidgetScale, CenterY + GuideHeight * 0.01f, 13.0f, 1.0f);
    DrawRect(GuideColor, CenterX - 5.0f*WidgetScale, CenterY + GuideHeight * 0.02f, 11.0f, 1.0f);
    DrawRect(GuideColor, CenterX - 4.0f*WidgetScale, CenterY + GuideHeight * 0.03f, 9.0f, 1.0f);
    DrawRect(GuideColor, CenterX - 3.0f*WidgetScale, CenterY + GuideHeight * 0.04f, 7.0f, 1.0f);

    DrawRect(FLinearColor::Black, CenterX - 1.0f, CenterY + GuideHeight * 0.05f, 3.0f, GuideHeight * 0.30f);
    DrawRect(FLinearColor::Black, CenterX - GuideWidth * 0.10f, CenterY - 1.0f, GuideWidth * 0.07f, 3.0f);
    DrawRect(FLinearColor::Black, CenterX + GuideWidth * 0.03f, CenterY - 1.0f, GuideWidth * 0.07f, 3.0f);
    DrawRect(FLinearColor::Black, CenterX - 7.0f*WidgetScale, GuideBaseY + GuideHeight * 0.67f, 15.0f, 3.0f);

    UTexture2D* NumbersTexture = ResolveWeaponHUDTexture(TEXT("ass2_scope_numbers.tga"));
    if (NumbersTexture && NumbersTexture->GetResource() && NumbersTexture->GetSizeY() > 0)
    {
        const float TextureWidth = static_cast<float>(NumbersTexture->GetSizeX());
        const float TextureHeight = static_cast<float>(NumbersTexture->GetSizeY());
        const float ClipHeight = FMath::Min(RetailPrecisionScopeNumberClipHeight, TextureHeight);
        const float SourceY = ResolveRetailPrecisionScopeNumberSourceY(ZoomFactor, TextureHeight);
        FCanvasTileItem NumberStrip(
            FVector2D(CenterX + GuideWidth * 0.02f, GuideBaseY + GuideHeight * 0.67f - ClipHeight * WidgetScale * 0.5f),
            NumbersTexture->GetResource(),
            FVector2D(TextureWidth * WidgetScale, ClipHeight * WidgetScale),
            FVector2D(0.0f, SourceY / TextureHeight),
            FVector2D(1.0f, (SourceY + ClipHeight) / TextureHeight),
            FLinearColor::White);
        NumberStrip.BlendMode = SE_BLEND_Translucent;
        Canvas->DrawItem(NumberStrip);
    }
}

void ARedFactionBrowserHUD::DrawWeaponHUD(
    const ARedFactionBrowserCharacter* WeaponOwner,
    const FRedFactionHUDVisibilitySnapshot& Visibility)
{
    if (!Canvas || !WeaponOwner || WeaponOwner->IsCombatDead())
    {
        return;
    }

    FRedFactionWeaponSelectorSnapshot SelectorSnapshot;
    WeaponOwner->GetRetailWeaponSelectorSnapshot(SelectorSnapshot);
    if (SelectorSnapshot.bOpen)
    {
        DrawRetailWeaponSelector(SelectorSnapshot);
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    WeaponOwner->GetEquippedWeaponRuntimeProfile(false, RuntimeProfile);
    const float ZoomFactor = WeaponOwner->GetEquippedWeaponZoomFactor();
    switch (ResolveRetailWeaponZoomScope(RuntimeProfile, ZoomFactor))
    {
    case ERetailWeaponZoomScope::Sniper:
        DrawSniperScope(ZoomFactor);
        return;
    case ERetailWeaponZoomScope::Precision:
        DrawPrecisionScope(ZoomFactor);
        return;
    default:
        break;
    }

    if (!Visibility.bMasterEnabled || !Visibility.bReticleEnabled)
    {
        return;
    }

    const ARedFactionBrowserPlayerController* BrowserController =
        Cast<ARedFactionBrowserPlayerController>(PlayerOwner);
    DrawOrdinaryWeaponReticle(
        RuntimeProfile,
        BrowserController && BrowserController->IsWeaponAltLockReadyForHUD());
}

void ARedFactionBrowserHUD::DrawRetailWeaponSelector(
    const FRedFactionWeaponSelectorSnapshot& Snapshot)
{
    FRedFactionHUDCanvasScope Layout(*this);
    if (!Canvas || !Snapshot.bOpen ||
        Snapshot.SelectedWeaponCategory < 0 ||
        Snapshot.SelectedWeaponCategory >= 4)
    {
        return;
    }

    const float ViewWidth = static_cast<float>(Canvas->SizeX);
    const FLinearColor RetailGreen(15.0f / 255.0f, 242.0f / 255.0f, 2.0f / 255.0f, 1.0f);
    const FLinearColor UsableGreen(60.0f / 255.0f, 126.0f / 255.0f, 5.0f / 255.0f, 1.0f);
    const FLinearColor EmptyRed(254.0f / 255.0f, 55.0f / 255.0f, 55.0f / 255.0f, 1.0f);
    const FLinearColor SelectionGold(239.0f / 255.0f, 213.0f / 255.0f, 52.0f / 255.0f, 1.0f);
    const TCHAR* CategoryNames[4] = {
        TEXT("Close Combat"),
        TEXT("Semi-Auto"),
        TEXT("Heavy"),
        TEXT("Explosive"),
    };

    auto DrawCenteredText = [this](
        const FString& Text,
        const float CenterX,
        const float Y,
        const FLinearColor& Color)
    {
        if (!RetailHUDMediumFont.IsValid())
        {
            return;
        }
        const float Width = RetailHUDMediumFont->Measure(Text).X;
        DrawRetailHUDText(
            RetailHUDMediumFont,
            Text,
            FVector2D(CenterX - Width * 0.5f, Y),
            Color);
    };

    DrawCenteredText(
        CategoryNames[Snapshot.SelectedWeaponCategory],
        ViewWidth - 74.0f,
        113.0f,
        RetailGreen);

    for (int32 Category = 0; Category < 4; ++Category)
    {
        const float BoxX = ViewWidth - 119.0f + 23.0f * Category;
        DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 128.0f / 255.0f), BoxX, 129.0f, 20.0f, 20.0f);
        DrawCenteredText(FString::FromInt(Category + 1), BoxX + 10.0f, 132.0f, RetailGreen);
    }

    const float SelectedCategoryX =
        ViewWidth - 120.0f + 23.0f * Snapshot.SelectedWeaponCategory;
    DrawRect(SelectionGold, SelectedCategoryX, 127.0f, 22.0f, 1.0f);
    DrawRect(SelectionGold, SelectedCategoryX + 22.0f, 127.0f, 1.0f, 22.0f);
    DrawRect(SelectionGold, SelectedCategoryX, 127.0f, 1.0f, 22.0f);
    DrawRect(SelectionGold, SelectedCategoryX + 1.0f, 149.0f, 22.0f, 1.0f);

    int32 SelectedCategoryCount = 0;
    for (const FRedFactionWeaponSelectorEntry& Entry : Snapshot.Entries)
    {
        if (Entry.WeaponCategory < 0 || Entry.WeaponCategory >= 4 || Entry.CategoryRow < 0)
        {
            continue;
        }

        DrawRect(
            Entry.bUsable ? UsableGreen : EmptyRed,
            ViewWidth - 114.0f + 23.0f * Entry.WeaponCategory,
            150.0f + 5.0f * Entry.CategoryRow,
            10.0f,
            3.0f);
        if (Entry.WeaponCategory != Snapshot.SelectedWeaponCategory)
        {
            continue;
        }

        SelectedCategoryCount = FMath::Max(SelectedCategoryCount, Entry.CategoryRow + 1);
        if (UTexture2D* WeaponIcon = ResolveWeaponHUDTexture(Entry.IconFileName))
        {
            DrawTextureSimple(
                WeaponIcon,
                ViewWidth - 139.0f,
                176.0f + 35.0f * Entry.CategoryRow,
                1.0f,
                false);
        }
        if (Entry.bSelected)
        {
            const float SelectionY = 176.0f + 35.0f * Entry.CategoryRow;
            DrawRect(SelectionGold, ViewWidth - 139.0f, SelectionY, 128.0f, 1.0f);
            DrawRect(SelectionGold, ViewWidth - 12.0f, SelectionY + 1.0f, 1.0f, 34.0f);
            DrawRect(SelectionGold, ViewWidth - 139.0f, SelectionY + 1.0f, 1.0f, 33.0f);
            DrawRect(SelectionGold, ViewWidth - 138.0f, SelectionY + 33.0f, 126.0f, 1.0f);
        }
    }

    DrawCenteredText(
        Snapshot.SelectedDisplayName,
        ViewWidth - 74.0f,
        176.0f + 35.0f * (SelectedCategoryCount + 1),
        RetailGreen);
}

void ARedFactionBrowserHUD::EnsureScannerTextures()
{
    const UGameInstance* GameInstance = GetGameInstance();
    const URedFactionInstallSubsystem* InstallSubsystem = GameInstance
        ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>()
        : nullptr;
    const FString CurrentInstallRoot = InstallSubsystem
        ? InstallSubsystem->GetResolvedInstallRoot()
        : FString();
    const uint64 CurrentSourceGeneration = InstallSubsystem
        ? InstallSubsystem->SynchronizeVirtualFileSourceGeneration()
        : 0;
    if (!CurrentInstallRoot.Equals(ScannerTextureInstallRoot, ESearchCase::IgnoreCase) ||
        CurrentSourceGeneration != ScannerTextureSourceGeneration)
    {
        ScannerTextureInstallRoot = CurrentInstallRoot;
        ScannerTextureSourceGeneration = CurrentSourceGeneration;
        ScannerGoggleMaskTexture = nullptr;
        ScannerCircleMaskTexture = nullptr;
        ScannerRailgunTextTexture = nullptr;
        NextScannerTextureLoadAttemptSeconds = 0.0;
    }

    if (CurrentInstallRoot.IsEmpty() ||
        (ScannerGoggleMaskTexture && ScannerCircleMaskTexture && ScannerRailgunTextTexture))
    {
        return;
    }

    const UWorld* World = GetWorld();
    const double CurrentTimeSeconds = World ? World->GetTimeSeconds() : 0.0;
    if (CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) < NextScannerTextureLoadAttemptSeconds)
    {
        return;
    }
    NextScannerTextureLoadAttemptSeconds = CurrentTimeSeconds + 1.0;

    auto LoadTexture = [this](const TCHAR* LogicalName, TObjectPtr<UTexture2D>& OutTexture)
    {
        if (OutTexture)
        {
            return;
        }

        UTexture2D* LoadedTexture = nullptr;
        bool bHasAlpha = false;
        FString ResolvedLogicalName;
        FString Error;
        if (URedFactionImportLibrary::LoadVirtualTexturePreview(
                this,
                LogicalName,
                LoadedTexture,
                bHasAlpha,
                ResolvedLogicalName,
                Error) &&
            LoadedTexture)
        {
            OutTexture = LoadedTexture;
            return;
        }

        UE_LOG(
            LogRedFactionBrowserHUD,
            Verbose,
            TEXT("Unable to stream Rail Driver scanner texture %s: %s"),
            LogicalName,
            *Error);
    };

    LoadTexture(TEXT("gogglemask.tga"), ScannerGoggleMaskTexture);
    LoadTexture(TEXT("128BlackCircle.tga"), ScannerCircleMaskTexture);
    LoadTexture(TEXT("railgun_text.vbm"), ScannerRailgunTextTexture);
}

void ARedFactionBrowserHUD::DrawMirroredScannerTexture(
    UTexture2D* Texture,
    const FVector2D& Origin,
    const FVector2D& Size,
    const FLinearColor& Tint) const
{
    if (!Canvas || !Texture || !Texture->GetResource())
    {
        return;
    }

    const FVector2D HalfSize = Size * 0.5f;
    const FVector2D Positions[4] = {
        Origin,
        Origin + FVector2D(HalfSize.X, 0.0f),
        Origin + FVector2D(0.0f, HalfSize.Y),
        Origin + HalfSize,
    };
    const FVector2D UV0[4] = {
        FVector2D(0.0f, 0.0f),
        FVector2D(1.0f, 0.0f),
        FVector2D(0.0f, 1.0f),
        FVector2D(1.0f, 1.0f),
    };
    const FVector2D UV1[4] = {
        FVector2D(1.0f, 1.0f),
        FVector2D(0.0f, 1.0f),
        FVector2D(1.0f, 0.0f),
        FVector2D(0.0f, 0.0f),
    };

    for (int32 QuadrantIndex = 0; QuadrantIndex < 4; ++QuadrantIndex)
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (bCaptureRetailStatusDraws) CapturedRetailStatusRects.Emplace(Texture,
            CaptureHUDCanvasRect(Canvas,Positions[QuadrantIndex],HalfSize));
#endif
        FCanvasTileItem Tile(
            Positions[QuadrantIndex],
            Texture->GetResource(),
            HalfSize,
            UV0[QuadrantIndex],
            UV1[QuadrantIndex],
            Tint);
        Tile.BlendMode = SE_BLEND_Translucent;
        Canvas->DrawItem(Tile);
    }
}

void ARedFactionBrowserHUD::DrawScannerThermalMarker(
    const ARedFactionBrowserCharacter* ScannerOwner,
    const AActor* TargetActor,
    const FVector2D& InsetOrigin,
    const float InsetSize,
    const bool bItemMarker)
{
    if (!Canvas || !PlayerOwner || !ScannerOwner || !IsValid(TargetActor) || TargetActor->IsHidden())
    {
        return;
    }

    const float DistanceCentimeters = FVector::Distance(
        ScannerOwner->GetActorLocation(),
        TargetActor->GetActorLocation());
    const float ThermalStrength = ResolveRetailScannerThermalStrength(DistanceCentimeters);
    if (ThermalStrength <= 0.0f)
    {
        return;
    }

    FVector BoundsOrigin = TargetActor->GetActorLocation();
    FVector BoundsExtent(20.0f, 20.0f, bItemMarker ? 20.0f : 90.0f);
    TargetActor->GetActorBounds(true, BoundsOrigin, BoundsExtent);

    FVector2D ScreenCenter;
    FVector2D ScreenTop;
    FVector2D ScreenBottom;
    if (!ProjectToHUD(
            BoundsOrigin,
            ScreenCenter) ||
        !ProjectToHUD(
            BoundsOrigin + FVector(0.0f, 0.0f, BoundsExtent.Z),
            ScreenTop) ||
        !ProjectToHUD(
            BoundsOrigin - FVector(0.0f, 0.0f, BoundsExtent.Z),
            ScreenBottom))
    {
        return;
    }

    const float ViewWidth = FMath::Max(static_cast<float>(Canvas->SizeX), 1.0f);
    const float ViewHeight = FMath::Max(static_cast<float>(Canvas->SizeY), 1.0f);
    auto MapIntoInset = [&InsetOrigin, InsetSize, ViewWidth, ViewHeight](const FVector2D& ScreenPoint)
    {
        return InsetOrigin + FVector2D(
            ScreenPoint.X / ViewWidth * InsetSize,
            ScreenPoint.Y / ViewHeight * InsetSize);
    };

    const FVector2D MarkerCenter = MapIntoInset(ScreenCenter);
    const FVector2D InsetCenter = InsetOrigin + FVector2D(InsetSize * 0.5f, InsetSize * 0.5f);
    const float MarkerHeight = FMath::Clamp(
        FMath::Abs(MapIntoInset(ScreenBottom).Y - MapIntoInset(ScreenTop).Y),
        4.0f,
        InsetSize * 0.35f);
    const float MarkerWidth = bItemMarker
        ? FMath::Clamp(MarkerHeight, 4.0f, 18.0f)
        : FMath::Clamp(MarkerHeight * 0.35f, 3.0f, InsetSize * 0.12f);
    if (FVector2D::Distance(MarkerCenter, InsetCenter) > InsetSize * 0.5f - MarkerWidth)
    {
        return;
    }

    const FLinearColor MarkerColor = bItemMarker
        ? FLinearColor(ThermalStrength * 0.5f, 0.0f, ThermalStrength * 0.5f, 0.9f)
        : FLinearColor(ThermalStrength, 0.0f, 0.0f, 0.9f);
    if (bItemMarker)
    {
        DrawRect(
            MarkerColor,
            MarkerCenter.X - MarkerWidth * 0.5f,
            MarkerCenter.Y - MarkerHeight * 0.5f,
            MarkerWidth,
            MarkerHeight);
        return;
    }

    const float HeadSize = FMath::Max(MarkerWidth * 0.6f, 2.0f);
    const float BodyHeight = MarkerHeight * 0.5f;
    DrawRect(
        MarkerColor,
        MarkerCenter.X - HeadSize * 0.5f,
        MarkerCenter.Y - MarkerHeight * 0.5f,
        HeadSize,
        HeadSize);
    DrawRect(
        MarkerColor,
        MarkerCenter.X - MarkerWidth * 0.5f,
        MarkerCenter.Y - MarkerHeight * 0.5f + HeadSize,
        MarkerWidth,
        BodyHeight);
    const float LegWidth = FMath::Max(MarkerWidth * 0.35f, 1.0f);
    const float LegTop = MarkerCenter.Y - MarkerHeight * 0.5f + HeadSize + BodyHeight;
    const float LegHeight = FMath::Max(MarkerHeight - HeadSize - BodyHeight, 1.0f);
    DrawRect(MarkerColor, MarkerCenter.X - MarkerWidth * 0.5f, LegTop, LegWidth, LegHeight);
    DrawRect(MarkerColor, MarkerCenter.X + MarkerWidth * 0.5f - LegWidth, LegTop, LegWidth, LegHeight);
}

void ARedFactionBrowserHUD::DrawScannerThermalTargets(
    const ARedFactionBrowserCharacter* ScannerOwner,
    const FVector2D& InsetOrigin,
    const float InsetSize)
{
    UWorld* World = GetWorld();
    if (!World || !ScannerOwner)
    {
        return;
    }

    for (TActorIterator<ARedFactionBrowserCharacter> CharacterIterator(World);
         CharacterIterator;
         ++CharacterIterator)
    {
        const ARedFactionBrowserCharacter* Candidate = *CharacterIterator;
        if (Candidate != ScannerOwner)
        {
            DrawScannerThermalMarker(ScannerOwner, Candidate, InsetOrigin, InsetSize, false);
        }
    }

    for (TActorIterator<ARedFactionWeaponPickupActor> PickupIterator(World);
         PickupIterator;
         ++PickupIterator)
    {
        const ARedFactionWeaponPickupActor* Pickup = *PickupIterator;
        if (Pickup && Pickup->IsPickupActive())
        {
            DrawScannerThermalMarker(ScannerOwner, Pickup, InsetOrigin, InsetSize, true);
        }
    }
}

void ARedFactionBrowserHUD::EnsureRetailHUDResources(const bool bNativeAmmoIdentity)
{
    UGameInstance* GameInstance = GetGameInstance();
    URedFactionInstallSubsystem* InstallSubsystem = GameInstance
        ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>()
        : nullptr;
    const FString CurrentInstallRoot = InstallSubsystem
        ? InstallSubsystem->GetResolvedInstallRoot()
        : FString();
    const uint64 CurrentSourceGeneration = InstallSubsystem
        ? InstallSubsystem->SynchronizeVirtualFileSourceGeneration()
        : 0;
    if (!CurrentInstallRoot.Equals(RetailHUDInstallRoot, ESearchCase::IgnoreCase) ||
        CurrentSourceGeneration != RetailHUDSourceGeneration ||
        bNativeAmmoIdentity != bRetailHUDUsesNativeAmmoIdentity)
    {
        RetailHUDInstallRoot = CurrentInstallRoot;
        RetailHUDSourceGeneration = CurrentSourceGeneration;
        bRetailHUDUsesNativeAmmoIdentity = bNativeAmmoIdentity;
        RetailHUDDefinition = FRedFactionHUDDefinition();
        ResetRetailPersonaPresentation();
        RetailHUDBigFont.Reset();
        RetailHUDSmallFont.Reset();
        RetailHUDMediumFont.Reset();
        RetailHUDLargeFont.Reset();
        RetailHUDActiveProfileWidth = INDEX_NONE;
        bRetailHUDProfileSelectionAttempted = false;
        RetailWeaponDisplayAlpha = 1.0f;
        NextRetailHUDLoadAttemptSeconds = 0.0;
        bRetailHUDReady = false;
    }
    if (!InstallSubsystem || CurrentInstallRoot.IsEmpty() || bRetailHUDReady)
    {
        return;
    }

    const UWorld* World = GetWorld();
    const double CurrentTimeSeconds = World ? World->GetTimeSeconds() : 0.0;
    if (CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) <
        NextRetailHUDLoadAttemptSeconds)
    {
        return;
    }
    NextRetailHUDLoadAttemptSeconds = CurrentTimeSeconds + 1.0;

    FString Error;
    FRedFactionTableDocument HUDDocument;
    FRedFactionTableDocument AmmoDocument;
    FRedFactionTableDocument PersonaDocument;
    FRedFactionHUDDefinition Definition;
    if (!URedFactionImportLibrary::LoadVirtualTable(this, TEXT("hud.tbl"), HUDDocument, Error) ||
        !ParseRetailHUDDefinition(HUDDocument, Definition, Error) ||
        (!bNativeAmmoIdentity &&
            (!URedFactionImportLibrary::LoadVirtualTable(this, TEXT("ammo.tbl"), AmmoDocument, Error) ||
             !ParseRetailAmmoIcons(AmmoDocument, Definition.AmmoIconsByType, Error))) ||
        !URedFactionImportLibrary::LoadVirtualTable(
            this,
            TEXT("hud_personas.tbl"),
            PersonaDocument,
            Error) ||
        !ParseRetailHUDPersonas(
            PersonaDocument,
            Definition.PersonasByName,
            Error))
    {
        UE_LOG(
            LogRedFactionBrowserHUD,
            Warning,
            TEXT("Retail HUD table bootstrap from %s failed: %s"),
            *CurrentInstallRoot,
            *Error);
        return;
    }

    TArray<uint8> BigFontBytes;
    TArray<uint8> SmallFontBytes;
    TArray<uint8> MediumFontBytes;
    TArray<uint8> LargeFontBytes;
    TSharedPtr<FRedFactionVfFont> BigFont;
    TSharedPtr<FRedFactionVfFont> SmallFont;
    TSharedPtr<FRedFactionVfFont> MediumFont;
    TSharedPtr<FRedFactionVfFont> LargeFont;
    if (!InstallSubsystem->ReadVirtualFileBytesCached(
            TEXT("bigfont.vf"), true, BigFontBytes, Error) ||
        BigFontBytes.IsEmpty() ||
        !FRedFactionVfFont::Create(TEXT("bigfont.vf"), BigFontBytes, BigFont, Error) ||
        !InstallSubsystem->ReadVirtualFileBytesCached(
            TEXT("smallfont.vf"), true, SmallFontBytes, Error) ||
        SmallFontBytes.IsEmpty() ||
        !FRedFactionVfFont::Create(TEXT("smallfont.vf"), SmallFontBytes, SmallFont, Error) ||
        !InstallSubsystem->ReadVirtualFileBytesCached(
            TEXT("rfpc-medium.vf"), true, MediumFontBytes, Error) ||
        MediumFontBytes.IsEmpty() ||
        !FRedFactionVfFont::Create(
            TEXT("rfpc-medium.vf"), MediumFontBytes, MediumFont, Error) ||
        !InstallSubsystem->ReadVirtualFileBytesCached(
            TEXT("rfpc-large.vf"), true, LargeFontBytes, Error) ||
        LargeFontBytes.IsEmpty() ||
        !FRedFactionVfFont::Create(
            TEXT("rfpc-large.vf"), LargeFontBytes, LargeFont, Error))
    {
        UE_LOG(
            LogRedFactionBrowserHUD,
            Warning,
            TEXT("Retail HUD VF bootstrap from %s failed: %s"),
            *CurrentInstallRoot,
            *Error);
        return;
    }

    RetailHUDDefinition = MoveTemp(Definition);
    RetailHUDBigFont = MoveTemp(BigFont);
    RetailHUDSmallFont = MoveTemp(SmallFont);
    RetailHUDMediumFont = MoveTemp(MediumFont);
    RetailHUDLargeFont = MoveTemp(LargeFont);
    bRetailHUDReady = true;
    UE_LOG(
        LogRedFactionBrowserHUD,
        Log,
        TEXT("Retail HUD ready from %s: profiles=%d ammo_icons=%d personas=%d fonts=bigfont.vf|smallfont.vf|rfpc-medium.vf|rfpc-large.vf."),
        *CurrentInstallRoot,
        RetailHUDDefinition.Profiles.Num(),
        RetailHUDDefinition.AmmoIconsByType.Num(),
        RetailHUDDefinition.PersonasByName.Num());
}

void ARedFactionBrowserHUD::DrawRetailStatusTexture(
    UTexture2D* Texture,
    const FVector2D& Position,
    const FLinearColor& Tint,
    const float RotationRadians,
    const bool bPositionIsCenter) const
{
    if (!Canvas || !Texture || !Texture->GetResource())
    {
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    if (bCaptureRetailStatusDraws) CapturedRetailStatusDraws.Emplace(Texture, Tint);
#endif

    const FVector2D Size(Texture->GetSizeX(), Texture->GetSizeY());
    const FVector2D DrawPosition = bPositionIsCenter
        ? Position - Size * 0.5f
        : Position;
#if WITH_DEV_AUTOMATION_TESTS
    if (bCaptureRetailStatusDraws) CapturedRetailStatusRects.Emplace(Texture, CaptureHUDCanvasRect(Canvas,DrawPosition,Size));
#endif
    FCanvasTileItem Tile(DrawPosition, Texture->GetResource(), Size, Tint);
    Tile.BlendMode = SE_BLEND_Translucent;
    if (!FMath::IsNearlyZero(RotationRadians))
    {
        Tile.Rotation.Yaw = FMath::RadiansToDegrees(RotationRadians);
        Tile.PivotPoint = FVector2D(0.5f, 0.5f);
    }
    Canvas->DrawItem(Tile);
}

FVector2D ARedFactionBrowserHUD::DrawRetailHUDText(
    const TSharedPtr<FRedFactionVfFont>& Font,
    const FString& Text,
    const FVector2D& Position,
    const FLinearColor& Tint,
    const float RegionWidth) const
{
    if (!Canvas || !Font.IsValid() || Text.IsEmpty())
    {
        return FVector2D::ZeroVector;
    }
    UTexture2D* AtlasTexture = Font->GetAtlasTexture();
    if (!AtlasTexture || !AtlasTexture->GetResource())
    {
        return FVector2D::ZeroVector;
    }

    const FVector2D Measured = Font->Measure(Text);
    TArray<FString> Lines;
    Text.ParseIntoArray(Lines, TEXT("\n"), false);
    float CursorY = Position.Y;
    for (const FString& Line : Lines)
    {
        const float LineWidth = Font->Measure(Line).X;
        float CursorX = Position.X + (RegionWidth > 0.0f
            ? FMath::TruncToFloat((RegionWidth - LineWidth) * 0.5f)
            : 0.0f);
#if WITH_DEV_AUTOMATION_TESTS
        if (bCaptureRetailStatusDraws) CapturedRetailTextRects.Emplace(Line,
            CaptureHUDCanvasRect(Canvas,FVector2D(CursorX,CursorY),FVector2D(LineWidth,Font->GetHeight())));
#endif
        for (int32 CharacterIndex = 0; CharacterIndex < Line.Len(); ++CharacterIndex)
        {
            const uint32 CharacterCode = static_cast<uint32>(Line[CharacterIndex]);
            const uint8 Character = CharacterCode <= 0xFF
                ? static_cast<uint8>(CharacterCode)
                : static_cast<uint8>('?');
            uint8 NextCharacter = 0;
            if (CharacterIndex + 1 < Line.Len())
            {
                const uint32 NextCode = static_cast<uint32>(Line[CharacterIndex + 1]);
                NextCharacter = NextCode <= 0xFF
                    ? static_cast<uint8>(NextCode)
                    : static_cast<uint8>('?');
            }

            if (const FRedFactionVfGlyph* Glyph = Font->FindGlyph(Character))
            {
                if (Glyph->BitmapWidth > 0)
                {
                    const FVector2D UV0(
                        static_cast<float>(Glyph->AtlasX) / Font->GetAtlasWidth(),
                        static_cast<float>(Glyph->AtlasY) / Font->GetAtlasHeight());
                    const FVector2D UV1(
                        static_cast<float>(Glyph->AtlasX + Glyph->BitmapWidth) /
                            Font->GetAtlasWidth(),
                        static_cast<float>(Glyph->AtlasY + Font->GetHeight()) /
                            Font->GetAtlasHeight());
                    FCanvasTileItem GlyphTile(
                        FVector2D(CursorX, CursorY),
                        AtlasTexture->GetResource(),
                        FVector2D(Glyph->BitmapWidth, Font->GetHeight()),
                        UV0,
                        UV1,
                        Tint);
#if WITH_DEV_AUTOMATION_TESTS
                    if (bCaptureRetailStatusDraws) CapturedRetailGlyphRects.Add(CaptureHUDCanvasRect(
                        Canvas,FVector2D(CursorX,CursorY),FVector2D(Glyph->BitmapWidth,Font->GetHeight())));
#endif
                    GlyphTile.BlendMode = SE_BLEND_Translucent;
                    Canvas->DrawItem(GlyphTile);
                }
            }
            CursorX += Font->GetAdvance(Character, NextCharacter);
        }
        CursorY += Font->GetHeight();
    }
    return Measured;
}

void ARedFactionBrowserHUD::DrawRetailCoreHUD(
    const ARedFactionBrowserCharacter* HUDOwner,
    const FRedFactionHUDVisibilitySnapshot& Visibility)
{
    FRedFactionHUDCanvasScope Layout(*this);
    if (!Canvas || !HUDOwner || !bRetailHUDReady || HUDOwner->IsCombatDead() ||
        !Visibility.bMasterEnabled)
    {
        return;
    }

    FRedFactionHUDStatusSnapshot Snapshot;
    HUDOwner->GetRetailHUDStatusSnapshot(Snapshot);
    const ARedFactionVehicleActor* Vehicle = HUDOwner->GetVehicle();
    if (Vehicle)
    {
        // Only a vehicle's rockets run out.
        const int32 Rounds = Vehicle->GetRounds(false) >= 0 ? Vehicle->GetRounds(false) : Vehicle->GetRounds(true);
        Snapshot.bConsumesAmmo = Rounds >= 0;
        Snapshot.bNativeAmmoIdentity = false;
        Snapshot.AmmoType = TEXT("rocket");
        Snapshot.AmmoIconFileName.Reset();
        Snapshot.ClipSize = 0;
        Snapshot.ReserveAmmo = Rounds;
    }
    auto Coordinate = [this](const int32 Index)
    {
        return FVector2D(GetRetailHUDCoordinate(Index));
    };
    auto ColorWithVisibility = [](const FColor& Color, const float Visibility)
    {
        return FLinearColor(ResolveRetailVisibilityColor(Color, Visibility));
    };

    const UWorld* World = GetWorld();
    if (Visibility.bWeaponStatusEnabled)
    {
        RetailWeaponDisplayAlpha = AdvanceRetailWeaponDisplayAlpha(
            RetailWeaponDisplayAlpha, 1.0f, World ? World->GetDeltaSeconds() : 0.0f);
    }
    const float WeaponVisibility = FMath::Clamp(RetailWeaponDisplayAlpha, 0.0f, 1.0f);

    if (Visibility.bWeaponStatusEnabled &&
        Snapshot.bConsumesAmmo &&
        (Snapshot.bNativeAmmoIdentity || !Snapshot.AmmoType.IsEmpty()))
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (bCaptureRetailStatusDraws) CapturedRetailCorePasses.Add(TEXT("WeaponStatus"));
#endif
        const bool bUsesClip = Snapshot.ClipSize > 0;
        const bool bHasLoadedAmmo = bUsesClip
            ? Snapshot.LoadedAmmo > 0
            : Snapshot.ReserveAmmo > 0;
        const FString AmmoIconName = ResolveRetailAmmoIcon(
            RetailHUDDefinition,
            Snapshot.AmmoType,
            Snapshot.bNativeAmmoIdentity,
            Snapshot.AmmoIconFileName);
        UTexture2D* AmmoIcon = AmmoIconName.IsEmpty()
            ? nullptr
            : ResolveWeaponHUDTexture(AmmoIconName);
        UTexture2D* AmmoSignal = ResolveWeaponHUDTexture(
            bHasLoadedAmmo
                ? TEXT("ammo_signal_green_0.tga")
                : TEXT("ammo_signal_red_0.tga"));

        const bool bMachinePistolPair =
            Snapshot.bHasMachinePistolPair &&
            (Snapshot.WeaponName.Equals(
                 TEXT("Machine Pistol"),
                 ESearchCase::IgnoreCase) ||
             Snapshot.WeaponName.Equals(
                 TEXT("Machine Pistol Special"),
                 ESearchCase::IgnoreCase));
        if (bMachinePistolPair)
        {
            const bool bSpecialModeActive = Snapshot.WeaponName.Equals(
                TEXT("Machine Pistol Special"),
                ESearchCase::IgnoreCase);
            const TArray<FRetailMachinePistolHUDRow> Rows =
                ResolveRetailMachinePistolHUDRows(
                    bSpecialModeActive,
                    Snapshot.bUseMultiplayerWeaponRules);
            const FColor AssemblyColor = ResolveRetailAmmoAssemblyColor(
                true,
                RetailHUDDefinition.DefaultColor);
            for (const FRetailMachinePistolHUDRow& Row : Rows)
            {
                const FRedFactionHUDWeaponAmmoSnapshot& Ammo = Row.bSpecial
                    ? Snapshot.MachinePistolSpecialAmmo
                    : Snapshot.MachinePistolBaseAmmo;
                if (!Ammo.bValid)
                {
                    continue;
                }

                auto RowCoordinate = [&Coordinate, &Row](const int32 Index)
                {
                    FVector2D Position = Coordinate(Index);
                    Position.Y += Row.VerticalOffset;
                    return Position;
                };
                const FString RowAmmoIconName = ResolveRetailAmmoIcon(
                    RetailHUDDefinition,
                    Ammo.AmmoType,
                    Ammo.bNativeAmmoIdentity,
                    Ammo.AmmoIconFileName);
                UTexture2D* RowAmmoIcon = RowAmmoIconName.IsEmpty()
                    ? nullptr
                    : ResolveWeaponHUDTexture(RowAmmoIconName);
                UTexture2D* RowAmmoSignal = ResolveWeaponHUDTexture(
                    Ammo.LoadedAmmo > 0
                        ? TEXT("ammo_signal_green_0.tga")
                        : TEXT("ammo_signal_red_0.tga"));
                const auto RowColorWithVisibility = [
                    WeaponVisibility,
                    bInactive = Row.bInactive](const FColor& Color)
                {
                    return FLinearColor(ResolveRetailPairedAmmoVisibilityColor(
                        Color,
                        WeaponVisibility,
                        bInactive));
                };

                DrawRetailStatusTexture(
                    ResolveWeaponHUDTexture(TEXT("ammo_bar_0.tga")),
                    RowCoordinate(6),
                    RowColorWithVisibility(AssemblyColor));
                DrawRetailStatusTexture(
                    RowAmmoSignal,
                    RowCoordinate(7),
                    RowColorWithVisibility(AssemblyColor));
                // RF resets the icon to ordinary weapon-display alpha even
                // when the paired row's bar and numerals are inactive.
                DrawRetailStatusTexture(
                    RowAmmoIcon,
                    RowCoordinate(8),
                    ColorWithVisibility(FColor::White, WeaponVisibility));
                DrawRetailHUDText(
                    RetailHUDBigFont,
                    FString::FromInt(Ammo.LoadedAmmo),
                    RowCoordinate(9),
                    RowColorWithVisibility(RetailHUDDefinition.FullColor),
                    Coordinate(10).X);
                DrawRetailHUDText(
                    RetailHUDBigFont,
                    FString::FromInt(Ammo.ReserveAmmo),
                    RowCoordinate(11),
                    RowColorWithVisibility(RetailHUDDefinition.MidColor),
                    Coordinate(12).X);
            }
        }
        else if (Snapshot.bUsesPowerBar && bUsesClip)
        {
            DrawRetailStatusTexture(
                ResolveWeaponHUDTexture(TEXT("ammo_bar_power_0.tga")),
                Coordinate(6),
                ColorWithVisibility(RetailHUDDefinition.DefaultColor, WeaponVisibility));
            DrawRetailStatusTexture(
                AmmoSignal,
                Coordinate(7),
                ColorWithVisibility(RetailHUDDefinition.DefaultColor, WeaponVisibility));
            DrawRetailStatusTexture(
                AmmoIcon,
                Coordinate(8),
                ColorWithVisibility(FColor::White, WeaponVisibility));

            const float NormalizedAmmo = Snapshot.ClipSize > 0
                ? FMath::Clamp(
                    static_cast<float>(Snapshot.LoadedAmmo) /
                        static_cast<float>(Snapshot.ClipSize),
                    0.0f,
                    1.0f)
                : 0.0f;
            const FVector2D FillOrigin = Coordinate(24);
            const FVector2D FillExtent = Coordinate(25);
            if (NormalizedAmmo > 0.0f && FillExtent.X > 0.0f && FillExtent.Y > 0.0f)
            {
                DrawRect(
                    ColorWithVisibility(
                        ResolveRetailPowerBarColor(RetailHUDDefinition, NormalizedAmmo),
                        WeaponVisibility),
                    FillOrigin.X,
                    FillOrigin.Y,
                    FillExtent.X * NormalizedAmmo,
                    FillExtent.Y);
            }
            DrawRetailHUDText(
                RetailHUDBigFont,
                FString::FromInt(ResolveRetailSpecialAmmoReserveDisplay(
                    Snapshot.ReserveAmmo,
                    Snapshot.ClipSize)),
                Coordinate(11),
                ColorWithVisibility(RetailHUDDefinition.MidColor, WeaponVisibility),
                Coordinate(12).X);
        }
        else if (bUsesClip)
        {
            const FColor AssemblyColor = ResolveRetailAmmoAssemblyColor(
                true,
                RetailHUDDefinition.DefaultColor);
            DrawRetailStatusTexture(
                ResolveWeaponHUDTexture(TEXT("ammo_bar_0.tga")),
                Coordinate(6),
                ColorWithVisibility(AssemblyColor, WeaponVisibility));
            DrawRetailStatusTexture(
                AmmoSignal,
                Coordinate(7),
                ColorWithVisibility(AssemblyColor, WeaponVisibility));
            DrawRetailStatusTexture(
                AmmoIcon,
                Coordinate(8),
                ColorWithVisibility(FColor::White, WeaponVisibility));
            DrawRetailHUDText(
                RetailHUDBigFont,
                FString::FromInt(Snapshot.LoadedAmmo),
                Coordinate(9),
                ColorWithVisibility(RetailHUDDefinition.FullColor, WeaponVisibility),
                Coordinate(10).X);
            DrawRetailHUDText(
                RetailHUDBigFont,
                FString::FromInt(Snapshot.ReserveAmmo),
                Coordinate(11),
                ColorWithVisibility(RetailHUDDefinition.MidColor, WeaponVisibility),
                Coordinate(12).X);
        }
        else
        {
            DrawRetailStatusTexture(
                ResolveWeaponHUDTexture(TEXT("noclip_ammo_bar_0.tga")),
                Coordinate(14),
                ColorWithVisibility(RetailHUDDefinition.DefaultColor, WeaponVisibility));
            DrawRetailStatusTexture(
                AmmoSignal,
                Coordinate(15),
                ColorWithVisibility(RetailHUDDefinition.DefaultColor, WeaponVisibility));
            DrawRetailStatusTexture(
                AmmoIcon,
                Coordinate(16),
                ColorWithVisibility(FColor::White, WeaponVisibility));
            DrawRetailHUDText(
                RetailHUDBigFont,
                FString::FromInt(Snapshot.ReserveAmmo),
                Coordinate(17),
                ColorWithVisibility(RetailHUDDefinition.MidColor, WeaponVisibility),
                Coordinate(18).X);
        }
    }

    // RF 0x44AB45 dispatches ammo before the zoom query at 0x44AB51.
    // Messages/personas then precede player status in the non-zoom branch.
    if (HUDOwner->GetEquippedWeaponZoomFactor() > 0.0f)
    {
        return;
    }
    DrawRetailMissionMessage(Visibility);
    if (!Visibility.bPlayerStatusEnabled)
    {
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    if (bCaptureRetailStatusDraws) CapturedRetailCorePasses.Add(TEXT("PlayerStatus"));
#endif

    if (Vehicle)
    {
        // RF 0x44DB02: in a jeep or driller its picture, frame and life take
        // the place of the body. The others had them on cockpit instruments.
        const bool bDriller = Vehicle->GetVehicleClass().ClassName.Equals(TEXT("Driller01"), ESearchCase::IgnoreCase);
        const bool bJeep = Vehicle->GetVehicleClass().ClassName.Equals(TEXT("Jeep01"), ESearchCase::IgnoreCase);
        const int32 First = bDriller ? 45 : 42;
        const FLinearColor Tint(1.0f, 1.0f, 1.0f, 120.0f / 255.0f);
        if (bDriller || bJeep)
            DrawRetailStatusTexture(ResolveWeaponHUDTexture(bDriller ? TEXT("health_driller.tga") : TEXT("health_jeep.tga")), Coordinate(First), Tint);
        DrawRetailStatusTexture(ResolveWeaponHUDTexture(TEXT("health_vehicleframe.tga")), Coordinate(First + 1), Tint);
        DrawRetailHUDText(RetailHUDSmallFont, FString::FromInt(FMath::Max(FMath::CeilToInt(Vehicle->GetCurrentClutterLife()), 0)),
            Coordinate(First + 2), FLinearColor(RetailHUDDefinition.FullColor));
        return;
    }
    const int32 HealthFrame = ResolveRetailHealthFrame(Snapshot.CurrentLife);
    const int32 SuitFrame = ResolveRetailSuitFrame(
        Snapshot.CurrentArmor,
        Snapshot.MaximumArmor);
    const FLinearColor StatusBitmapTint(1.0f, 1.0f, 1.0f, 120.0f / 255.0f);
    DrawRetailStatusTexture(
        ResolveWeaponHUDTexture(FString::Printf(TEXT("health%d_0.tga"), HealthFrame)),
        Coordinate(0),
        StatusBitmapTint);
    DrawRetailStatusTexture(
        ResolveWeaponHUDTexture(FString::Printf(TEXT("enviro%d_0.tga"), SuitFrame)),
        Coordinate(3),
        StatusBitmapTint);
    DrawRetailHUDText(
        RetailHUDSmallFont,
        FString::FromInt(ResolveRetailHealthDisplayValue(Snapshot.CurrentLife)),
        Coordinate(1),
        FLinearColor(RetailHUDDefinition.FullColor),
        Coordinate(2).X);
    DrawRetailHUDText(
        RetailHUDSmallFont,
        FString::FromInt(FMath::Max(FMath::TruncToInt(Snapshot.CurrentArmor), 0)),
        Coordinate(4),
        FLinearColor(RetailHUDDefinition.MidColor),
        Coordinate(5).X);

    UTexture2D* DamageIndicator = ResolveWeaponHUDTexture(TEXT("damage_indicator.tga"));
    constexpr float DamageRotations[4] = {
        0.0f,
        3.0f * PI / 2.0f,
        PI,
        PI / 2.0f,
    };
    for (int32 DirectionIndex = 0; DirectionIndex < 4; ++DirectionIndex)
    {
        const float DamageAlpha = FMath::Clamp(
            Snapshot.DirectionalDamageAlpha[DirectionIndex],
            0.0f,
            1.0f);
        if (DamageAlpha <= KINDA_SMALL_NUMBER)
        {
            continue;
        }
        DrawRetailStatusTexture(
            DamageIndicator,
            Coordinate(20 + DirectionIndex),
            FLinearColor(1.0f, 1.0f, 1.0f, DamageAlpha),
            DamageRotations[DirectionIndex],
            true);
    }
}

bool ARedFactionBrowserHUD::ProjectToHUD(const FVector& World, FVector2D& OutPosition) const
{
    if (EyeScale <= 0.0f || !Canvas || !Canvas->SceneView)
        return PlayerOwner && PlayerOwner->ProjectWorldLocationToScreen(World, OutPosition, RetailHUDUsesPlayerViewportRelativeProjection);
    const FSceneView& View = *Canvas->SceneView;
    const FVector4 Clip = View.ViewMatrices.GetViewProjectionMatrix().TransformFVector4(FVector4(World, 1.0));
    if (Clip.W <= 0.0) return false;
    const FVector2D Pixel((0.5 + Clip.X / Clip.W * 0.5) * View.UnscaledViewRect.Width(), (0.5 - Clip.Y / Clip.W * 0.5) * View.UnscaledViewRect.Height());
    OutPosition = (Pixel - EyeOffset) / EyeScale;
    return true;
}

void ARedFactionBrowserHUD::CoverView(const FLinearColor& Color)
{
    if (EyeScale <= 0.0f) { DrawRect(Color, 0.0f, 0.0f, Canvas->SizeX, Canvas->SizeY); return; }
    const FVector2D From = -EyeOffset / EyeScale;
    DrawRect(Color, From.X, From.Y, EyeSize.X / EyeScale, EyeSize.Y / EyeScale);
}

void ARedFactionBrowserHUD::DrawHUD()
{
    bool bHeadset = false;
#if PLATFORM_MAC
    bHeadset = UnrealRedDK2::IsStereoActive();
#endif
    if (!bHeadset || !Canvas || !Canvas->Canvas || !Canvas->SceneView)
    {
        DrawHUDContents();
        return;
    }
    // The engine offers the HUD to one eye only. Both get it here, on a screen
    // of the original's shape three meters away that the lenses show whole.
    // Scopes and the scanner fill the eye.
    const auto* Body = PlayerOwner ? Cast<ARedFactionBrowserCharacter>(PlayerOwner->GetPawn()) : nullptr;
    const bool bWhole = Body && (Body->IsEquippedWeaponScannerActive() || Body->GetEquippedWeaponZoomFactor() > 1.0f);
    const FIntRect Eye = Canvas->SceneView->UnscaledViewRect;
    const int32 SizeX = Canvas->SizeX, SizeY = Canvas->SizeY;
    const float ClipX = Canvas->ClipX, ClipY = Canvas->ClipY;
    const FIntPoint Layout = bWhole ? Eye.Size() : FIntPoint(1024, 768);
    constexpr float ShareOfEye = 0.74f, EyeToMiddle = 0.032f, Meters = 3.0f;
    const float Scale = bWhole ? 1.0f : ShareOfEye * Eye.Width() / Layout.X;
    const float Inward = bWhole ? 0.0f : Eye.Width() * 0.5f *
        static_cast<float>(Canvas->SceneView->ViewMatrices.GetProjectionMatrix().M[0][0]) * EyeToMiddle / Meters;
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const FVector2D InEye((Eye.Width() - Layout.X * Scale) * 0.5 + (Side == 0 ? Inward : -Inward), (Eye.Height() - Layout.Y * Scale) * 0.5);
        const FVector Move(Side * Eye.Width() - Eye.Min.X + InEye.X, InEye.Y, 0.0);
        Canvas->Canvas->PushRelativeTransform(FScaleMatrix(FVector(Scale, Scale, 1.0)) * FTranslationMatrix(Move));
        Canvas->SizeX = Layout.X; Canvas->SizeY = Layout.Y;
        Canvas->ClipX = Layout.X; Canvas->ClipY = Layout.Y;
        EyeScale = Scale;
        EyeOffset = InEye;
        EyeSize = FVector2D(Eye.Size());
        DrawHUDContents();
        EyeScale = 0.0f;
        Canvas->Canvas->PopTransform();
    }
    Canvas->SizeX = SizeX; Canvas->SizeY = SizeY;
    Canvas->ClipX = ClipX; Canvas->ClipY = ClipY;
}

void ARedFactionBrowserHUD::DrawHUDContents()
{
    const ARedFactionBrowserCharacter* ScannerOwner = PlayerOwner
        ? Cast<ARedFactionBrowserCharacter>(PlayerOwner->GetPawn())
        : nullptr;
    if (!Canvas)
    {
        return;
    }
    const ARedFactionBrowserPlayerController* BrowserController =
        Cast<ARedFactionBrowserPlayerController>(PlayerOwner);
    FRedFactionHUDStatusSnapshot AmmoIdentity;
    if (ScannerOwner)
    {
        ScannerOwner->GetRetailHUDStatusSnapshot(AmmoIdentity);
    }
    EnsureRetailHUDResources(AmmoIdentity.bNativeAmmoIdentity);
    const bool bNativePixels = UsesNativePixelHUD();
    if (!bRetailHUDSizingModeObserved || bNativePixels != bRetailHUDLastNativePixelMode)
    {
        bRetailHUDSizingModeObserved = true;
        bRetailHUDLastNativePixelMode = bNativePixels;
        bRetailHUDProfileSelectionAttempted = false;
    }
    if (bNativePixels && bRetailHUDReady && !bRetailHUDProfileSelectionAttempted)
    {
        RetailHUDActiveProfileWidth = SelectRetailHUDActiveProfileWidth(
            RetailHUDDefinition,
            Canvas->SizeX,
            RetailHUDActiveProfileWidth);
        bRetailHUDProfileSelectionAttempted = true;
    }
    const ARedFactionMultiplayerGameState* MultiplayerGameState = GetWorld()
        ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>()
        : nullptr;
    if (BrowserController && MultiplayerGameState &&
        MultiplayerGameState->GetRetailHUDPresentation().IsActive() &&
        BrowserController->IsRetailMultiplayerScoreboardVisible())
    {
        Super::DrawHUD();
        FRedFactionMultiplayerHUDSnapshot MultiplayerSnapshot;
        if (DrawRetailMultiplayerHUD(
                BrowserController,
                MultiplayerSnapshot))
        {
            DrawRetailMultiplayerLateOverlays(MultiplayerSnapshot);
        }
        DrawRetailLateHUD(ScannerOwner);
        return;
    }
    FRedFactionHUDVisibilitySnapshot Visibility = BrowserController
        ? BrowserController->GetRetailHUDVisibilitySnapshot()
        : FRedFactionHUDVisibilitySnapshot();
    if (GetNetMode() == NM_Standalone)
    {
        // A cutscene leaves only what is being said.
        for (TActorIterator<ARedFactionImportedLevelActor> Level(GetWorld()); Level; ++Level)
        {
            if (!Level->IsImportedCutscenePlaying()) continue;
            Visibility.bWeaponStatusEnabled = false;
            Visibility.bPlayerStatusEnabled = false;
            Visibility.bReticleEnabled = false;
        }
    }
    if (!ScannerOwner || !ScannerOwner->IsEquippedWeaponScannerActive())
    {
        // RF's ordinary compositor is deliberately ordered. The native
        // weapon/scope pass precedes status HUD; ordinary multiplayer status
        // precedes projected world targets; countdown and multiplayer-late
        // overlays follow those targets; pause and tint remain final.
        DrawWeaponHUD(ScannerOwner, Visibility);
        Super::DrawHUD();
        DrawRetailCoreHUD(ScannerOwner, Visibility);
        FRedFactionMultiplayerHUDSnapshot MultiplayerSnapshot;
        const bool bHasMultiplayerSnapshot = DrawRetailMultiplayerHUD(
            BrowserController,
            MultiplayerSnapshot);
        DrawRetailWorldTargetBrackets(ScannerOwner, Visibility);
        DrawRetailMissionCountdown(ScannerOwner, Visibility);
        if (bHasMultiplayerSnapshot)
        {
            DrawRetailMultiplayerLateOverlays(MultiplayerSnapshot);
        }
        DrawRetailLateHUD(ScannerOwner);
        return;
    }

    // Retail transfers HUD ownership to the scanner and bypasses the
    // ordinary HUD/weapon-reticle branches while this state is active.

    EnsureScannerTextures();

    const float ViewWidth = static_cast<float>(Canvas->SizeX);
    const float ViewHeight = static_cast<float>(Canvas->SizeY);
    const FVector2D ViewSize(ViewWidth, ViewHeight);
    const FVector2D ViewCenter = ViewSize * 0.5f;
    const float InsetHeightFraction = ScannerOwner->UsesMultiplayerWeaponRules()
        ? RetailScannerMultiplayerInsetHeightFraction
        : RetailScannerSinglePlayerInsetHeightFraction;
    const float InsetSize = UsesNativePixelHUD()
        ? ViewHeight * InsetHeightFraction
        : FMath::Min(ViewWidth, ViewHeight * InsetHeightFraction);
    const FVector2D InsetOrigin = ViewCenter - FVector2D(InsetSize * 0.5f, InsetSize * 0.5f);

    // Retail applies a green scanner treatment to the world before drawing
    // the mirrored goggle mask and the private thermal target pass.
    DrawRect(FLinearColor(0.0f, 0.5f, 0.0f, 0.24f), 0.0f, 0.0f, ViewWidth, ViewHeight);
    DrawMirroredScannerTexture(
        ScannerGoggleMaskTexture,
        FVector2D::ZeroVector,
        ViewSize,
        FLinearColor(0.0f, 0.5f, 0.0f, 0.7f));

    DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.92f), InsetOrigin.X, InsetOrigin.Y, InsetSize, InsetSize);
    DrawScannerThermalTargets(ScannerOwner, InsetOrigin, InsetSize);
    DrawMirroredScannerTexture(
        ScannerCircleMaskTexture,
        InsetOrigin,
        FVector2D(InsetSize, InsetSize),
        FLinearColor::White);

    const float MarkScale = UsesNativePixelHUD() ? 1.0f : FRedFactionHUDViewportFit::ForSize(Canvas->SizeX,Canvas->SizeY).Scale;
    const FLinearColor CrosshairColor = FLinearColor::Black;
    const float HorizontalLength = ViewWidth / 3.0f;
    const float VerticalLength = ViewHeight / 4.0f;
    const float InnerHorizontalLength = ViewWidth / 5.0f;
    DrawRect(CrosshairColor, ViewCenter.X + 10.0f*MarkScale, ViewCenter.Y, HorizontalLength, MarkScale);
    DrawRect(CrosshairColor, ViewCenter.X - 10.0f*MarkScale - HorizontalLength, ViewCenter.Y, HorizontalLength, MarkScale);
    DrawRect(CrosshairColor, ViewCenter.X, ViewCenter.Y + 10.0f*MarkScale, 1.0f, VerticalLength);
    DrawRect(CrosshairColor, ViewCenter.X, ViewCenter.Y - 10.0f*MarkScale - VerticalLength, 1.0f, VerticalLength);
    DrawRect(
        CrosshairColor,
        ViewCenter.X + 10.0f*MarkScale + HorizontalLength - InnerHorizontalLength,
        ViewCenter.Y - MarkScale,
        InnerHorizontalLength,
        3.0f*MarkScale);
    DrawRect(
        CrosshairColor,
        ViewCenter.X - 10.0f*MarkScale - HorizontalLength,
        ViewCenter.Y - MarkScale,
        InnerHorizontalLength,
        3.0f*MarkScale);

    if (ScannerRailgunTextTexture)
    {
        DrawTextureSimple(
            ScannerRailgunTextTexture,
            ViewCenter.X + 10.0f*MarkScale + HorizontalLength - InnerHorizontalLength,
            ViewCenter.Y + 5.0f*MarkScale,
            MarkScale,
            false);
    }

    FRedFactionMultiplayerHUDSnapshot MultiplayerSnapshot;
    if (DrawRetailMultiplayerHUD(BrowserController, MultiplayerSnapshot))
    {
        DrawRetailMultiplayerLateOverlays(MultiplayerSnapshot);
    }
    DrawRetailLateHUD(ScannerOwner);

}

void ARedFactionBrowserHUD::DrawRetailWorldTargetBrackets(
    const ARedFactionBrowserCharacter* HUDOwner,
    const FRedFactionHUDVisibilitySnapshot& Visibility)
{
    UWorld* World = GetWorld();
    APlayerCameraManager* CameraManager = PlayerOwner
        ? PlayerOwner->PlayerCameraManager
        : nullptr;
    if (!Canvas || !World || !PlayerOwner || !CameraManager || !HUDOwner ||
        HUDOwner->IsCombatDead() ||
        HUDOwner->GetEquippedWeaponZoomFactor() > 0.0f ||
        !Visibility.bMasterEnabled)
    {
        return;
    }

    ARedFactionImportedLevelActor* LevelActor = nullptr;
    for (TActorIterator<ARedFactionImportedLevelActor> LevelIterator(World);
         LevelIterator;
         ++LevelIterator)
    {
        LevelActor = *LevelIterator;
        break;
    }
    if (!LevelActor)
    {
        RetailWorldTargetLevelActor.Reset();
        RetailWorldTargetLevelGeneration = INDEX_NONE;
        RetailWorldTargetOcclusionByUid.Reset();
        return;
    }

    const int64 LevelGeneration = LevelActor->GetImportedLevelGeneration();
    if (RetailWorldTargetLevelActor.Get() != LevelActor ||
        RetailWorldTargetLevelGeneration != LevelGeneration)
    {
        RetailWorldTargetLevelActor = LevelActor;
        RetailWorldTargetLevelGeneration = LevelGeneration;
        RetailWorldTargetOcclusionByUid.Reset();
        RetailWorldTargetOcclusionPhase = 0;
    }

    TArray<FRedFactionRetailHUDTargetSnapshot> Targets;
    LevelActor->BuildRetailHUDTargetSnapshot(HUDOwner, Targets);
    const uint32 OcclusionPhase = RetailWorldTargetOcclusionPhase % 3u;
    RetailWorldTargetOcclusionPhase =
        (RetailWorldTargetOcclusionPhase + 1u) % 3u;

    const FVector CameraLocation = CameraManager->GetCameraLocation();
    const FRotator CameraRotation = CameraManager->GetCameraRotation();
    const FVector CameraForward = CameraRotation.Vector();
    const FVector CameraRight = FRotationMatrix(CameraRotation).GetScaledAxis(EAxis::Y);
    const FVector CameraUp = FRotationMatrix(CameraRotation).GetScaledAxis(EAxis::Z);
    for (int32 TargetIndex = 0; TargetIndex < Targets.Num(); ++TargetIndex)
    {
        const FRedFactionRetailHUDTargetSnapshot& Target = Targets[TargetIndex];
        AActor* TargetActor = Target.TargetActor.Get();
        if (!IsValid(TargetActor) || TargetActor->IsHidden())
        {
            continue;
        }

        FVector BoundsOrigin = TargetActor->GetActorLocation();
        FVector BoundsExtent = FVector::ZeroVector;
        TargetActor->GetActorBounds(true, BoundsOrigin, BoundsExtent);
        if (FVector::DotProduct(BoundsOrigin - CameraLocation, CameraForward) <= 0.0)
        {
            continue;
        }

        bool* CachedOcclusion =
            RetailWorldTargetOcclusionByUid.Find(Target.ClutterUid);
        if (!CachedOcclusion ||
            static_cast<uint32>(Target.RegistryIndex % 3) == OcclusionPhase)
        {
            FCollisionQueryParams QueryParams(
                SCENE_QUERY_STAT(RedFactionRetailHUDWorldTarget),
                false);
            QueryParams.AddIgnoredActor(HUDOwner);
            QueryParams.AddIgnoredActor(TargetActor);
            FHitResult VisibilityHit;
            const bool bOccluded = World->LineTraceSingleByChannel(
                VisibilityHit,
                CameraLocation,
                BoundsOrigin,
                ECC_Visibility,
                QueryParams);
            RetailWorldTargetOcclusionByUid.Add(Target.ClutterUid, bOccluded);
            CachedOcclusion =
                RetailWorldTargetOcclusionByUid.Find(Target.ClutterUid);
        }
        if (CachedOcclusion && *CachedOcclusion)
        {
            continue;
        }

        float TargetRadius = BoundsExtent.Size();
        if (const ARedFactionImportedMeshActor* ImportedTarget =
                Cast<ARedFactionImportedMeshActor>(TargetActor))
        {
            TargetRadius = ImportedTarget->GetRetailCollisionRadius();
        }
        TargetRadius = FMath::Max(TargetRadius, 1.0f);

        FVector2D ScreenCenter;
        FVector2D ScreenCorner;
        if (!ProjectToHUD(
                BoundsOrigin,
                ScreenCenter))
        {
            continue;
        }

        const FVector CornerOffset =
            (CameraRight + CameraUp) *
            (TargetRadius * RetailWorldTargetRadiusScale);
        if (!ProjectToHUD(
                BoundsOrigin + CornerOffset,
                ScreenCorner))
        {
            FVector2D OppositeCorner;
            if (!ProjectToHUD(
                    BoundsOrigin - CornerOffset,
                    OppositeCorner))
            {
                continue;
            }
            ScreenCorner = ScreenCenter * 2.0f - OppositeCorner;
        }

        const FVector2D ReflectedCorner = ScreenCenter * 2.0f - ScreenCorner;
        FVector2D Minimum = ScreenCorner.ComponentMin(ReflectedCorner);
        FVector2D Maximum = ScreenCorner.ComponentMax(ReflectedCorner);
        const float PulseExpansion = ResolveRetailWorldTargetPulseExpansion(
            World->GetTimeSeconds());
        Minimum -= FVector2D(PulseExpansion, PulseExpansion);
        Maximum += FVector2D(PulseExpansion, PulseExpansion);

        TArray<TPair<FVector2D, FVector2D>> Segments;
        BuildRetailWorldTargetCornerSegments(Minimum, Maximum, Segments);

        const FLinearColor BracketColor(
            ResolveRetailWorldTargetBracketColor(
                Target.bActivationEligible,
                Target.bRedDeadlineActive));
        for (const TPair<FVector2D, FVector2D>& Segment : Segments)
        {
            FCanvasLineItem LineItem(Segment.Key, Segment.Value);
            LineItem.SetColor(BracketColor);
            LineItem.BlendMode = SE_BLEND_Translucent;
            Canvas->DrawItem(LineItem);
        }
    }
}

void ARedFactionBrowserHUD::DrawRetailMissionCountdown(
    const ARedFactionBrowserCharacter* HUDOwner,
    const FRedFactionHUDVisibilitySnapshot& Visibility)
{
    FRedFactionHUDCanvasScope Layout(*this);
    if (!Canvas ||
        !HUDOwner ||
        HUDOwner->IsCombatDead() ||
        HUDOwner->GetEquippedWeaponZoomFactor() > 0.0f ||
        !Visibility.bMasterEnabled ||
        !bRetailHUDReady ||
        !RetailHUDLargeFont.IsValid())
    {
        return;
    }

    const ARedFactionMultiplayerGameState* MultiplayerGameState = GetWorld()
        ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>()
        : nullptr;
    const float RemainingSeconds = MultiplayerGameState
        ? MultiplayerGameState->GetRetailMissionCountdownRemainingSeconds()
        : 0.0f;
    if (RemainingSeconds <= 0.0f)
    {
        return;
    }

    const FString CountdownText = FormatRetailMissionCountdown(RemainingSeconds);
    const FIntPoint CountdownPosition = GetRetailHUDCoordinate(39);
    DrawRetailHUDText(
        RetailHUDLargeFont,
        CountdownText,
        FVector2D(CountdownPosition.X, CountdownPosition.Y),
        FLinearColor(RetailHUDDefinition.CountdownColor));
}

void ARedFactionBrowserHUD::DrawRetailLateHUD(
    const ARedFactionBrowserCharacter* HUDOwner)
{
    if (!Canvas)
    {
        return;
    }

    if (UGameplayStatics::IsGamePaused(this) && !IsSplitScreenViewport())
    {
        CoverView(FLinearColor(0.0f, 0.0f, 0.0f, 128.0f / 255.0f));
        if (RetailHUDLargeFont.IsValid())
        {
            FRedFactionHUDCanvasScope Layout(*this);
            const float TextViewWidth = Canvas->SizeX;
            const float TextViewHeight = Canvas->SizeY;
            const FString PauseText(TEXT("PAUSED"));
            const FVector2D TextSize = RetailHUDLargeFont->Measure(PauseText);
            DrawRetailHUDText(
                RetailHUDLargeFont,
                PauseText,
                FVector2D(
                    (TextViewWidth - TextSize.X) * 0.5f,
                    (TextViewHeight - TextSize.Y) * 0.5f -
                        (64.0f * TextViewHeight / 480.0f)),
                FLinearColor::White);
        }
    }

    if (!HUDOwner)
    {
        return;
    }
    FRedFactionHUDStatusSnapshot Snapshot;
    HUDOwner->GetRetailHUDStatusSnapshot(Snapshot);
    if (Snapshot.ScreenTintAlpha <= 0)
    {
        return;
    }

    FLinearColor Tint(Snapshot.ScreenTintColor);
    Tint.A = static_cast<float>(FMath::Clamp(Snapshot.ScreenTintAlpha, 0, 255)) /
        255.0f;
    CoverView(Tint);
}

void ARedFactionBrowserHUD::ResetRetailPersonaPresentation()
{
    RetailPersonaLevel.Reset(); RetailPersonaLevelGeneration = INDEX_NONE;
    RetailPersonaSequence = 0; RetailPersonaOpacity = {};
}

void ARedFactionBrowserHUD::DrawRetailMissionMessage(const FRedFactionHUDVisibilitySnapshot& Visibility)
{
    FRedFactionHUDCanvasScope Layout(*this);
    UWorld* World = GetWorld();
    const auto* HUDOwner = PlayerOwner ? Cast<ARedFactionBrowserCharacter>(PlayerOwner->GetPawn()) : nullptr;
    if (!Canvas || !World || !HUDOwner || HUDOwner->IsCombatDead() || !bRetailHUDReady ||
        !Visibility.bMasterEnabled || HUDOwner->GetEquippedWeaponZoomFactor()>0) return;
#if WITH_DEV_AUTOMATION_TESTS
    if (bCaptureRetailStatusDraws) CapturedRetailCorePasses.Add(TEXT("MissionMessage"));
#endif
    FRedFactionHUDMessageState Ordinary, PersonaState;
    ARedFactionImportedLevelActor* SourceLevel = nullptr;
    bool bOrdinary = false, bPersona = false;
    for (TActorIterator<ARedFactionImportedLevelActor> It(World); It; ++It)
    {
        bOrdinary = It->GetOrdinaryHUDMessage(Ordinary);
        bPersona = It->GetPersonaHUDMessage(PersonaState);
        if (bOrdinary || bPersona) { SourceLevel = *It; break; }
    }
    auto Coordinate = [this](int32 Index)
    {
        return FVector2D(GetRetailHUDCoordinate(Index));
    };
    const int32 ViewWidth = Canvas->SizeX;
    // The normal gameplay default selected by 0x448110/0x58CF00 is
    // rfpc-medium.vf. Negative persona/caption font slots use that default.
    if (bOrdinary && !Ordinary.Text.IsEmpty())
    {
        const auto Position = Coordinate(37);
        const float Width = FMath::Max(float(Position.X),1.0f);
        const FString Wrapped = WrapRetailHUDText(RetailHUDMediumFont,Ordinary.Text,Width,4);
        DrawRetailHUDText(RetailHUDMediumFont,Wrapped,FVector2D((ViewWidth-Width)*0.5f,Position.Y),
            FLinearColor(RetailHUDDefinition.DefaultColor),Width);
    }
    if (!SourceLevel || !bPersona) { ResetRetailPersonaPresentation(); return; }
    if (!SourceLevel->AllowsPersonaHUD(Visibility.bPersonaMessagesEnabled)) return;
    if (RetailPersonaLevel.Get()!=SourceLevel || RetailPersonaLevelGeneration!=PersonaState.LevelGeneration ||
        RetailPersonaSequence!=PersonaState.Sequence)
    {
        if (RetailPersonaLevel.Get()!=SourceLevel || RetailPersonaLevelGeneration!=PersonaState.LevelGeneration)
            RetailPersonaOpacity = {};
        RetailPersonaLevel = SourceLevel; RetailPersonaLevelGeneration = PersonaState.LevelGeneration;
        RetailPersonaSequence = PersonaState.Sequence; RetailPersonaOpacity.Activate();
    }
    RetailPersonaOpacity.Advance(World->GetDeltaSeconds());
    if (RetailPersonaOpacity.Current<=0)
    {
        SourceLevel->RetirePersonaHUDMessage(PersonaState.Sequence,PersonaState.LevelGeneration);
        ResetRetailPersonaPresentation(); return;
    }
    // Native checks completion AFTER advancing opacity; the current frame is
    // still drawn, and fade starts on the next admitted presentation update.
    RetailPersonaOpacity.ObserveCompletion(PersonaState.RemainingSeconds<=0,PersonaState.bVoicePlaying);
    const auto* Persona = ResolveRetailHUDPersona(RetailHUDDefinition,PersonaState.PersonaName);
    if (!Persona) return;
    const float PersonaAlpha = RetailPersonaOpacity.Current;
    const FString& MessageText = PersonaState.Text;
    const auto ColorWithAlpha = [](const FColor& Color,float Alpha)
    {
        return FLinearColor(ResolveRetailVisibilityColor(Color,Alpha));
    };
    const float PanelY = Coordinate(30).Y;
    const float PanelWidth = FMath::Max(static_cast<float>(ViewWidth) - 317.0f, 1.0f);
    DrawRect(
        FLinearColor(0.0f, 0.0f, 0.0f, FMath::TruncToFloat(PersonaAlpha*128.0f)/255.0f),
        159.0f,
        PanelY + 2.0f,
        PanelWidth,
        102.0f);
    const FLinearColor BorderColor(1.0f, 1.0f, 1.0f, FMath::TruncToFloat(PersonaAlpha*77.0f)/255.0f);
    DrawRect(BorderColor, 157.0f, PanelY, 2.0f, 106.0f);
    DrawRect(BorderColor, static_cast<float>(ViewWidth) - 158.0f, PanelY, 2.0f, 106.0f);
    DrawRect(BorderColor, 159.0f, PanelY, PanelWidth, 2.0f);
    DrawRect(BorderColor, 159.0f, PanelY + 104.0f, PanelWidth, 2.0f);
    DrawRect(
        ColorWithAlpha(RetailHUDDefinition.MessageColor, PersonaAlpha * (85.0f / 255.0f)),
        158.0f,
        11.0f,
        70.0f,
        PersonaAlpha * 85.0f);

    UTexture2D* Portrait = ResolveWeaponHUDTexture(Persona->ImageFileName);
    DrawRetailStatusTexture(
        Portrait,
        FVector2D(161.0f, PanelY + 4.0f),
        FLinearColor(1.0f,1.0f,1.0f,FMath::TruncToFloat(PersonaAlpha*255.0f)/255.0f));

    DrawRetailHUDText(
        RetailHUDMediumFont, Persona->DisplayName,
        FVector2D(193.0f-FMath::TruncToFloat(RetailHUDMediumFont->Measure(Persona->DisplayName).X*0.5f),82.0f),
        ColorWithAlpha(RetailHUDDefinition.MessageColor,PersonaAlpha));

    const float PersonaTextWidth = FMath::Max(Coordinate(33).X, 1.0f);
    const FString WrappedPersonaText = WrapRetailHUDText(
        RetailHUDMediumFont,
        MessageText,
        PersonaTextWidth,
        8);
    DrawRetailHUDText(
        RetailHUDMediumFont,
        WrappedPersonaText,
        FVector2D(235.0f, PanelY + 6.0f),
        ColorWithAlpha(RetailHUDDefinition.DefaultColor, PersonaAlpha));
}

void ARedFactionBrowserHUD::DrawRetailMultiplayerNotifications(
    const FRedFactionMultiplayerHUDSnapshot& Snapshot,
    const bool bFullScoreVisible)
{
    FRedFactionHUDCanvasScope Layout(*this);
    if (!Canvas ||
        Snapshot.NotificationAlpha <= 0.0f ||
        Snapshot.Presentation.NotificationRows.IsEmpty())
    {
        return;
    }

    const float ViewWidth = static_cast<float>(Canvas->SizeX);
    const float PanelWidth = FMath::Max(ViewWidth - 317.0f, 1.0f);
    const float FadeAlpha = FMath::Clamp(Snapshot.NotificationAlpha, 0.0f, 1.0f);
    const float BorderAlpha = (bFullScoreVisible ? 255.0f : 77.0f) / 255.0f * FadeAlpha;
    const float BackingAlpha = (bFullScoreVisible ? 255.0f : 128.0f) / 255.0f * FadeAlpha;
    const FLinearColor BorderColor(1.0f, 1.0f, 1.0f, BorderAlpha);
    DrawRect(BorderColor, 157.0f, 10.0f, 2.0f, 106.0f);
    DrawRect(BorderColor, ViewWidth - 158.0f, 10.0f, 2.0f, 106.0f);
    DrawRect(BorderColor, 159.0f, 10.0f, PanelWidth, 2.0f);
    DrawRect(BorderColor, 159.0f, 114.0f, PanelWidth, 2.0f);
    DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, BackingAlpha), 159.0f, 12.0f, PanelWidth, 102.0f);

    const float RowHeight = RetailHUDMediumFont.IsValid()
        ? static_cast<float>(RetailHUDMediumFont->GetHeight())
        : 12.0f;

    struct FNotificationVisualLine
    {
        FString PrefixText;
        FString SuffixText;
        ERedFactionMultiplayerHUDNotificationStyle Style =
            ERedFactionMultiplayerHUDNotificationStyle::Default;
        bool bColorPrefixOnly = false;
    };

    TArray<FNotificationVisualLine> VisualLines;
    VisualLines.Reserve(8);
    const float MaximumTextWidth = FMath::Max(ViewWidth - 320.0f, 1.0f);
    for (const FRedFactionMultiplayerHUDNotificationRow& Row :
        Snapshot.Presentation.NotificationRows)
    {
        const bool bPlayerPrefix =
            Row.Style == ERedFactionMultiplayerHUDNotificationStyle::RedPlayer ||
            Row.Style == ERedFactionMultiplayerHUDNotificationStyle::BluePlayer;
        const FString WrappedText = WrapRetailHUDText(
            RetailHUDMediumFont,
            Row.PrefixText + Row.SuffixText,
            MaximumTextWidth,
            8);
        TArray<FString> WrappedLines;
        WrappedText.ParseIntoArrayLines(WrappedLines, false);
        if (WrappedLines.IsEmpty())
        {
            WrappedLines.Add(Row.PrefixText + Row.SuffixText);
        }

        // The RF queue is bottom-up: a wrapped message's final line occupies
        // the newest slot while its first line remains above it.
        for (int32 LineIndex = WrappedLines.Num() - 1;
             LineIndex >= 0 && VisualLines.Num() < 8;
             --LineIndex)
        {
            FNotificationVisualLine& VisualLine = VisualLines.AddDefaulted_GetRef();
            VisualLine.Style = Row.Style;
            if (bPlayerPrefix &&
                LineIndex == 0 &&
                !Row.PrefixText.IsEmpty() &&
                WrappedLines[LineIndex].StartsWith(Row.PrefixText))
            {
                VisualLine.PrefixText = Row.PrefixText;
                VisualLine.SuffixText = WrappedLines[LineIndex].RightChop(
                    Row.PrefixText.Len());
                VisualLine.bColorPrefixOnly = true;
            }
            else
            {
                VisualLine.PrefixText = WrappedLines[LineIndex];
                VisualLine.Style = bPlayerPrefix
                    ? ERedFactionMultiplayerHUDNotificationStyle::White
                    : Row.Style;
            }
        }
        if (VisualLines.Num() >= 8)
        {
            break;
        }
    }

    for (int32 RowIndex = 0; RowIndex < VisualLines.Num(); ++RowIndex)
    {
        const FNotificationVisualLine& Row = VisualLines[RowIndex];
        const float RowY = 97.0f - RowHeight * static_cast<float>(RowIndex);
        FLinearColor RowColor = FLinearColor(RetailHUDDefinition.DefaultColor);
        switch (Row.Style)
        {
            case ERedFactionMultiplayerHUDNotificationStyle::RedPlayer:
                RowColor = FLinearColor(227.0f / 255.0f, 48.0f / 255.0f, 47.0f / 255.0f, 1.0f);
                break;
            case ERedFactionMultiplayerHUDNotificationStyle::BluePlayer:
                RowColor = FLinearColor(117.0f / 255.0f, 117.0f / 255.0f, 254.0f / 255.0f, 1.0f);
                break;
            case ERedFactionMultiplayerHUDNotificationStyle::Red:
                RowColor = FLinearColor(227.0f / 255.0f, 48.0f / 255.0f, 47.0f / 255.0f, 1.0f);
                break;
            case ERedFactionMultiplayerHUDNotificationStyle::Blue:
                RowColor = FLinearColor(117.0f / 255.0f, 117.0f / 255.0f, 254.0f / 255.0f, 1.0f);
                break;
            case ERedFactionMultiplayerHUDNotificationStyle::White:
                RowColor = FLinearColor::White;
                break;
            default:
                break;
        }
        RowColor.A = FadeAlpha;

        if (Row.bColorPrefixOnly)
        {
            DrawRetailHUDText(
                RetailHUDMediumFont,
                Row.PrefixText,
                FVector2D(165.0f, RowY),
                RowColor);
            const float PrefixWidth = RetailHUDMediumFont.IsValid()
                ? RetailHUDMediumFont->Measure(Row.PrefixText).X
                : 0.0f;
            DrawRetailHUDText(
                RetailHUDMediumFont,
                Row.SuffixText,
                FVector2D(165.0f + PrefixWidth, RowY),
                FLinearColor(1.0f, 1.0f, 1.0f, FadeAlpha));
        }
        else
        {
            DrawRetailHUDText(
                RetailHUDMediumFont,
                Row.PrefixText + Row.SuffixText,
                FVector2D(165.0f, RowY),
                RowColor);
        }
    }
}

void ARedFactionBrowserHUD::DrawRetailMultiplayerLateOverlays(
    const FRedFactionMultiplayerHUDSnapshot& Snapshot)
{
    FRedFactionHUDCanvasScope Layout(*this);
    if (!Canvas)
    {
        return;
    }

    const float ViewWidth = static_cast<float>(Canvas->SizeX);
    const float ViewHeight = static_cast<float>(Canvas->SizeY);
    const int32 PowerupFlags = Snapshot.LocalPowerupFlags;
    if ((PowerupFlags & static_cast<int32>(
            ERedFactionMultiplayerPowerupFlags::DamageAmplifier)) != 0)
    {
        DrawRetailStatusTexture(
            ResolveWeaponHUDTexture(TEXT("hud_pow_damage.tga")),
            FVector2D(324.0f, ViewHeight - 53.0f));
    }
    if ((PowerupFlags & static_cast<int32>(
            ERedFactionMultiplayerPowerupFlags::Invulnerability)) != 0)
    {
        DrawRetailStatusTexture(
            ResolveWeaponHUDTexture(TEXT("hud_pow_invuln.tga")),
            FVector2D(271.0f, ViewHeight - 53.0f));
    }
    if ((PowerupFlags & static_cast<int32>(
            ERedFactionMultiplayerPowerupFlags::NanoTech)) != 0)
    {
        DrawRetailStatusTexture(
            ResolveWeaponHUDTexture(TEXT("hud_pow_nano.tga")),
            FVector2D(384.0f, ViewHeight - 53.0f));
    }

    if (Snapshot.Presentation.bServerLoadingNewLevel)
    {
        const FString LoadingText = TEXT("Server is loading new level...");
        const float LoadingWidth = RetailHUDMediumFont.IsValid()
            ? RetailHUDMediumFont->Measure(LoadingText).X
            : 0.0f;
        DrawRetailHUDText(
            RetailHUDMediumFont,
            LoadingText,
            FVector2D((ViewWidth - LoadingWidth) * 0.5f, 10.0f),
            FLinearColor(0.0f, 1.0f, 0.0f, 128.0f / 255.0f));
    }
}

FString ARedFactionBrowserHUD::FitRetailHUDText(const TSharedPtr<FRedFactionVfFont>& Font, const FString& Text, const float MaximumWidth)
{
    if (!Font.IsValid() || Font->Measure(Text).X <= MaximumWidth) return Text;
    FString Short = Text;
    while (!Short.IsEmpty() && Font->Measure(Short + TEXT("...")).X > MaximumWidth) Short.LeftChopInline(1);
    return Short + TEXT("...");
}

bool ARedFactionBrowserHUD::DrawRetailMultiplayerHUD(
    const ARedFactionBrowserPlayerController* BrowserController,
    FRedFactionMultiplayerHUDSnapshot& OutSnapshot)
{
    FRedFactionHUDCanvasScope Layout(*this);
    OutSnapshot = FRedFactionMultiplayerHUDSnapshot();
    const UWorld* World = GetWorld();
    const ARedFactionMultiplayerGameState* MultiplayerGameState = World
        ? World->GetGameState<ARedFactionMultiplayerGameState>()
        : nullptr;
    const ARedFactionMultiplayerPlayerState* LocalPlayerState = BrowserController
        ? BrowserController->GetPlayerState<ARedFactionMultiplayerPlayerState>()
        : nullptr;
    if (!Canvas || !World || !bRetailHUDReady || !MultiplayerGameState)
    {
        RetailMultiplayerTimeAlpha = 0.0f;
        return false;
    }

    FRedFactionMultiplayerHUDSnapshot Snapshot;
    MultiplayerGameState->BuildRetailHUDSnapshot(LocalPlayerState, Snapshot);
    if (!Snapshot.Presentation.IsActive())
    {
        RetailMultiplayerTimeAlpha = 0.0f;
        return false;
    }
    OutSnapshot = Snapshot;

    if (BrowserController && BrowserController->IsRetailMultiplayerScoreboardVisible())
    {
        const float CenterX = static_cast<float>(Canvas->SizeX) * 0.5f;
        const float CenterY = static_cast<float>(Canvas->SizeY) * 0.5f;
        DrawRect(
            FLinearColor(0.0f, 0.0f, 0.0f, 150.0f / 255.0f),
            CenterX - 286.0f,
            CenterY - 185.0f,
            572.0f,
            370.0f);
        DrawRetailStatusTexture(
            ResolveWeaponHUDTexture(TEXT("score_rflogo.tga")),
            FVector2D(CenterX - 170.0f, CenterY - 171.0f));

        FString ModeTitle = TEXT("DEATHMATCH");
        if (Snapshot.Presentation.Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag)
        {
            ModeTitle = TEXT("CAPTURE THE FLAG");
        }
        else if (Snapshot.Presentation.Mode == ERedFactionMultiplayerHUDMode::TeamDeathmatch)
        {
            ModeTitle = TEXT("TEAM DEATHMATCH");
        }
        // RF.exe 0x492250: headers and names start at X, numbers end at X,
        // titles are centred on X. Names are cut to the width of their column.
        const FLinearColor TitleColor(215.0f / 255.0f, 215.0f / 255.0f, 215.0f / 255.0f, 1.0f);
        enum class EAlign : uint8 { Left, Centre, Right };
        const auto DrawAligned = [this, CenterX, CenterY](const TSharedPtr<FRedFactionVfFont>& Font, const EAlign Align,
            const float X, const float Y, const FString& Text, const FLinearColor& Color)
        {
            if (!Font.IsValid()) return;
            const float TextWidth = Font->Measure(Text).X;
            const float Shift = Align == EAlign::Right ? TextWidth : Align == EAlign::Centre ? FMath::TruncToFloat(TextWidth * 0.5f) : 0.0f;
            DrawRetailHUDText(Font, Text, FVector2D(CenterX + X - Shift, CenterY + Y), Color);
        };
        const auto DrawNumber = [this, &DrawAligned](const int32 Value, const float X, const float Y, const FLinearColor& Color)
        { DrawAligned(RetailHUDMediumFont, EAlign::Right, X, Y, FString::FromInt(Value), Color); };
        const auto DrawHeader = [this, &DrawAligned](const TCHAR* Text, const float X)
        { DrawAligned(RetailHUDMediumFont, EAlign::Left, X, -35.0f, Text, FLinearColor::White); };
        const auto DrawName = [this, &DrawAligned](const FString& Name, const float X, const float Y, const float MaximumWidth, const FLinearColor& Color)
        { DrawAligned(RetailHUDMediumFont, EAlign::Left, X, Y, FitRetailHUDText(RetailHUDMediumFont, Name, MaximumWidth), Color); };

        DrawAligned(RetailHUDLargeFont, EAlign::Centre, 0.0f, -143.0f, ModeTitle, TitleColor);
        DrawAligned(RetailHUDMediumFont, EAlign::Centre, 0.0f, -112.0f,
            MultiplayerGameState->GetSessionSnapshot().LevelIdentity.LogicalLevelFileName, TitleColor);

        const auto ResolveRowColor = [LocalPlayerState](const FRedFactionMultiplayerHUDPlayerRow& Row)
        {
            return LocalPlayerState && Row.PlayerName.Equals(LocalPlayerState->GetPlayerName(), ESearchCase::IgnoreCase)
                ? FLinearColor(224.0f / 255.0f, 217.0f / 255.0f, 44.0f / 255.0f, 1.0f)
                : FLinearColor::White;
        };
        constexpr float FirstRowY = -17.0f;
        constexpr float LastRowY = 185.0f; // The panel ends here.
        const float RowStep = RetailHUDMediumFont.IsValid() ? static_cast<float>(RetailHUDMediumFont->GetHeight()) : 12.0f;

        if (Snapshot.Presentation.Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag)
        {
            DrawRetailStatusTexture(ResolveWeaponHUDTexture(TEXT("hud_flag_red.tga")), FVector2D(CenterX - 115.0f, CenterY - 94.0f));
            DrawRetailStatusTexture(ResolveWeaponHUDTexture(TEXT("hud_flag_blue.tga")), FVector2D(CenterX + 74.0f, CenterY - 94.0f));
            for (const float Side : {-292.0f, 0.0f})
            {
                DrawHeader(TEXT("Player"), Side + 34.0f);
                DrawHeader(TEXT("Frags"), Side + 141.0f);
                DrawHeader(TEXT("Caps"), Side + 188.0f);
                DrawHeader(TEXT("Ping"), Side + 240.0f);
            }
            float RowY[2] = {FirstRowY, FirstRowY};
            for (const FRedFactionMultiplayerHUDPlayerRow& Row : Snapshot.Players)
            {
                if (Row.Team != 0 && Row.Team != 1) continue;
                const float Side = Row.Team == 0 ? -292.0f : 0.0f;
                float& Y = RowY[Row.Team];
                if (Y + RowStep > LastRowY) continue;
                const FLinearColor Color = ResolveRowColor(Row);
                DrawName(Row.PlayerName, Side + 23.0f, Y, 110.0f, Color);
                DrawNumber(Row.Score, Side + 169.0f, Y, Color);
                DrawNumber(Row.Captures, Side + 214.0f, Y, Color);
                DrawNumber(Row.PingMilliseconds, Side + 269.0f, Y, Color);
                const FString& Carrier = Row.Team == 1
                    ? Snapshot.Presentation.RedFlagCarrierName : Snapshot.Presentation.BlueFlagCarrierName;
                if (!Carrier.IsEmpty() && Carrier.Equals(Row.PlayerName, ESearchCase::IgnoreCase))
                {
                    DrawRetailStatusTexture(
                        ResolveWeaponHUDTexture(Row.Team == 1 ? TEXT("hud_microflag_red.tga") : TEXT("hud_microflag_blue.tga")),
                        FVector2D(CenterX + (Row.Team == 1 ? 12.0f : -279.0f), CenterY + Y + 1.0f));
                }
                Y += RowStep;
            }
        }
        else
        {
            const bool bTeams = Snapshot.Presentation.IsTeamMode();
            const bool bTwoColumns = bTeams || Snapshot.Players.Num() > 16;
            const float ColumnX[2] = {bTwoColumns ? -291.0f : -142.0f, 0.0f};
            for (int32 Column = 0; Column < (bTwoColumns ? 2 : 1); ++Column)
            {
                DrawHeader(TEXT("Player"), ColumnX[Column] + 43.0f);
                DrawHeader(TEXT("Frags"), ColumnX[Column] + 170.0f);
                DrawHeader(TEXT("Ping"), ColumnX[Column] + 224.0f);
            }
            float RowY[2] = {FirstRowY, FirstRowY};
            int32 RowIndex = 0;
            for (const FRedFactionMultiplayerHUDPlayerRow& Row : Snapshot.Players)
            {
                if (bTeams && Row.Team != 0 && Row.Team != 1) continue;
                const int32 Column = bTeams ? Row.Team : (RowIndex++ >= 16 ? 1 : 0);
                float& Y = RowY[Column];
                if (Y + RowStep > LastRowY) continue;
                const FLinearColor Color = ResolveRowColor(Row);
                DrawName(Row.PlayerName, ColumnX[Column] + 32.0f, Y, 128.0f, Color);
                DrawNumber(Row.Score, ColumnX[Column] + 199.0f, Y, Color);
                DrawNumber(Row.PingMilliseconds, ColumnX[Column] + 254.0f, Y, Color);
                Y += RowStep;
            }
        }
        if (Snapshot.Presentation.IsTeamMode())
        {
            DrawAligned(RetailHUDBigFont, EAlign::Centre, -174.0f, -88.0f, FString::FromInt(Snapshot.Presentation.RedTeamScore),
                FLinearColor(176.0f / 255.0f, 26.0f / 255.0f, 32.0f / 255.0f, 1.0f));
            DrawAligned(RetailHUDBigFont, EAlign::Centre, 174.0f, -88.0f, FString::FromInt(Snapshot.Presentation.BlueTeamScore),
                FLinearColor(25.0f / 255.0f, 22.0f / 255.0f, 209.0f / 255.0f, 1.0f));
        }
        // On a 480 line screen the message box would cover the title.
        if (CenterY - 185.0f >= 116.0f) DrawRetailMultiplayerNotifications(Snapshot, true);
        return true;
    }

    DrawRetailMultiplayerNotifications(Snapshot, false);

    const float ViewWidth = static_cast<float>(Canvas->SizeX);
    const float ViewHeight = static_cast<float>(Canvas->SizeY);
    const float FontHeight = RetailHUDMediumFont.IsValid()
        ? static_cast<float>(RetailHUDMediumFont->GetHeight())
        : 12.0f;
    const float DeltaSeconds = FMath::Max(World->GetDeltaSeconds(), 0.0f);
    if (Snapshot.Presentation.bMatchTimerActive)
    {
        RetailMultiplayerTimeAlpha = FMath::Min(
            RetailMultiplayerTimeAlpha + DeltaSeconds * 500.0f,
            192.0f);
        const FString TimeLeft = FRedFactionMultiplayerHUDPresentation::FormatTimeLeft(
            Snapshot.RemainingSeconds);
        const FVector2D TimeSize = RetailHUDMediumFont.IsValid()
            ? RetailHUDMediumFont->Measure(TimeLeft)
            : FVector2D::ZeroVector;
        DrawRetailHUDText(
            RetailHUDMediumFont,
            TimeLeft,
            FVector2D(ViewWidth - 161.0f - TimeSize.X, ViewHeight - 16.0f - FontHeight),
            FLinearColor(0.0f, 1.0f, 0.0f, RetailMultiplayerTimeAlpha / 255.0f));
    }
    else
    {
        RetailMultiplayerTimeAlpha = 0.0f;
    }

    if (Snapshot.Presentation.IsTeamMode())
    {
        const float PanelY = ViewHeight - 65.0f;
        DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 150.0f / 255.0f), 10.0f, PanelY, 185.0f, 55.0f);

        const FString LocalName = LocalPlayerState ? LocalPlayerState->GetPlayerName() : FString();
        if (Snapshot.Presentation.Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag)
        {
            // RF.exe 0x49DCC0: the flag you carry pulses between alpha 50 and 255.
            RetailMultiplayerFlagAlpha += (bRetailMultiplayerFlagFades ? -500.0f : 500.0f) * DeltaSeconds;
            if (RetailMultiplayerFlagAlpha <= 50.0f) bRetailMultiplayerFlagFades = false;
            else if (RetailMultiplayerFlagAlpha >= 255.0f) bRetailMultiplayerFlagFades = true;
            RetailMultiplayerFlagAlpha = FMath::Clamp(RetailMultiplayerFlagAlpha, 50.0f, 255.0f);

            const FLinearColor FlagTextColor(53.0f / 255.0f, 207.0f / 255.0f, 22.0f / 255.0f, 1.0f);
            for (const bool bRedFlag : {true, false})
            {
                DrawRetailHUDText(RetailHUDMediumFont, Snapshot.Presentation.ResolveFlagStatus(bRedFlag),
                    FVector2D(43.0f, ViewHeight - (bRedFlag ? 57.0f : 31.0f)), FlagTextColor);
                const auto State = bRedFlag ? Snapshot.Presentation.RedFlagState : Snapshot.Presentation.BlueFlagState;
                const FString& Carrier = bRedFlag ? Snapshot.Presentation.RedFlagCarrierName : Snapshot.Presentation.BlueFlagCarrierName;
                if (State == ERedFactionCTFFlagState::Carried && !LocalName.IsEmpty() && Carrier.Equals(LocalName, ESearchCase::IgnoreCase))
                {
                    DrawRetailStatusTexture(
                        ResolveWeaponHUDTexture(bRedFlag ? TEXT("hud_flag_red.tga") : TEXT("hud_flag_blue.tga")),
                        FVector2D(205.0f, ViewHeight - 65.0f),
                        FLinearColor(1.0f, 1.0f, 1.0f, RetailMultiplayerFlagAlpha / 255.0f));
                }
            }
        }

        const int32 LocalTeam = LocalPlayerState ? LocalPlayerState->GetRedFactionTeam() : INDEX_NONE;
        if (LocalTeam == 0 || LocalTeam == 1)
        {
            DrawRetailStatusTexture(ResolveWeaponHUDTexture(TEXT("hud_miniflag_hilight.tga")),
                FVector2D(17.0f, ViewHeight - (LocalTeam == 0 ? 61.0f : 35.0f)));
        }
        DrawRetailStatusTexture(ResolveWeaponHUDTexture(TEXT("hud_miniflag_red.tga")), FVector2D(17.0f, ViewHeight - 61.0f));
        DrawRetailStatusTexture(ResolveWeaponHUDTexture(TEXT("hud_miniflag_blue.tga")), FVector2D(17.0f, ViewHeight - 35.0f));

        const FString RedScore = FString::FromInt(Snapshot.Presentation.RedTeamScore);
        const FString BlueScore = FString::FromInt(Snapshot.Presentation.BlueTeamScore);
        const float RedScoreWidth = RetailHUDMediumFont.IsValid()
            ? RetailHUDMediumFont->Measure(RedScore).X
            : 0.0f;
        const float BlueScoreWidth = RetailHUDMediumFont.IsValid()
            ? RetailHUDMediumFont->Measure(BlueScore).X
            : 0.0f;
        DrawRetailHUDText(
            RetailHUDMediumFont,
            RedScore,
            FVector2D(190.0f - RedScoreWidth, ViewHeight - 57.0f),
            FLinearColor(192.0f / 255.0f, 0.0f, 0.0f, 1.0f));
        DrawRetailHUDText(
            RetailHUDMediumFont,
            BlueScore,
            FVector2D(190.0f - BlueScoreWidth, ViewHeight - 31.0f),
            FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
    }

    if (Snapshot.Presentation.bCompactScoreboardEnabled &&
        !Snapshot.Players.IsEmpty())
    {
        const float PanelHeight = 15.0f * static_cast<float>(Snapshot.Players.Num() + 1) + 30.0f;
        DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 128.0f / 255.0f), 185.0f, 35.0f, 305.0f, PanelHeight);
        const FLinearColor HeaderColor(0.0f, 128.0f / 255.0f, 0.0f, 1.0f);
        DrawRetailHUDText(RetailHUDMediumFont, TEXT("Name"), FVector2D(200.0f, 50.0f), HeaderColor);
        DrawRetailHUDText(RetailHUDMediumFont, TEXT("Team"), FVector2D(300.0f, 50.0f), HeaderColor);
        DrawRetailHUDText(RetailHUDMediumFont, TEXT("Score"), FVector2D(400.0f, 50.0f), HeaderColor);

        float RowY = 70.0f;
        for (const FRedFactionMultiplayerHUDPlayerRow& Row : Snapshot.Players)
        {
            FLinearColor RowColor(RetailHUDDefinition.DefaultColor);
            FString TeamLabel = Row.Team >= 0 ? FString::FromInt(Row.Team) : FString(TEXT("-"));
            if (Row.Team == 0)
            {
                RowColor = FLinearColor(192.0f / 255.0f, 0.0f, 0.0f, 1.0f);
            }
            else if (Row.Team == 1)
            {
                RowColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
            }
            DrawRetailHUDText(RetailHUDMediumFont, Row.PlayerName, FVector2D(200.0f, RowY), RowColor);
            DrawRetailHUDText(RetailHUDMediumFont, TeamLabel, FVector2D(300.0f, RowY), RowColor);
            DrawRetailHUDText(RetailHUDMediumFont, FString::FromInt(Row.Score), FVector2D(400.0f, RowY), RowColor);
            RowY += 15.0f;
        }

        if (Snapshot.Presentation.IsTeamMode())
        {
            RowY += 25.0f;
            DrawRect(
                FLinearColor(0.0f, 0.0f, 0.0f, 128.0f / 255.0f),
                285.0f,
                RowY - 15.0f,
                115.0f,
                55.0f);
            DrawRetailHUDText(
                RetailHUDMediumFont,
                FString::Printf(TEXT("Red Team: %d"), Snapshot.Presentation.RedTeamScore),
                FVector2D(300.0f, RowY),
                FLinearColor(192.0f / 255.0f, 0.0f, 0.0f, 1.0f));
            DrawRetailHUDText(
                RetailHUDMediumFont,
                FString::Printf(TEXT("Blue Team: %d"), Snapshot.Presentation.BlueTeamScore),
                FVector2D(300.0f, RowY + 15.0f),
                FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
        }
    }

    return true;
}

void ARedFactionBrowserHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    ScannerGoggleMaskTexture = nullptr;
    ScannerCircleMaskTexture = nullptr;
    ScannerRailgunTextTexture = nullptr;
    WeaponHUDTextures.Empty();
    NextWeaponHUDTextureLoadAttemptSeconds.Empty();
    ScannerTextureInstallRoot.Empty();
    ScannerTextureSourceGeneration = 0;
    WeaponHUDTextureInstallRoot.Empty();
    WeaponHUDTextureSourceGeneration = 0;
    RetailHUDDefinition = FRedFactionHUDDefinition();
    ResetRetailPersonaPresentation();
    RetailHUDBigFont.Reset();
    RetailHUDSmallFont.Reset();
    RetailHUDMediumFont.Reset();
    RetailHUDLargeFont.Reset();
    RetailHUDInstallRoot.Empty();
    RetailHUDSourceGeneration = 0;
    RetailHUDActiveProfileWidth = INDEX_NONE;
    bRetailHUDProfileSelectionAttempted = false;
    bRetailHUDSizingModeObserved = false;
    bRetailHUDCanvasScaled = false;
    NextRetailHUDLoadAttemptSeconds = 0.0;
    RetailWeaponDisplayAlpha = 1.0f;
    RetailMultiplayerTimeAlpha = 0.0f;
    RetailWorldTargetLevelActor.Reset();
    RetailWorldTargetLevelGeneration = INDEX_NONE;
    RetailWorldTargetOcclusionByUid.Reset();
    RetailWorldTargetOcclusionPhase = 0;
    bRetailHUDReady = false;
    NextScannerTextureLoadAttemptSeconds = 0.0;
    Super::EndPlay(EndPlayReason);
}
