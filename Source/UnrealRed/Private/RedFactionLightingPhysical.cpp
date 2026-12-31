#include "RedFactionLightingPhysical.h"

#include "Dom/JsonObject.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionLightingPhysical, Log, All);

namespace
{
    TAutoConsoleVariable<int32> CVarLightingPhysical(
        TEXT("RF.LightingPhysical"), 0,
        TEXT("Unreal look. 1: level lamps use candela values and sizes of real lamps, with the colours of RF.LightingPhase1. 0: as before (default)."));

    struct FLampClass
    {
        // Zero: not a fixture, so nothing limits it.
        float FluxLumens = 0.0f;
        float SourceRadiusCentimeters = 0.0f;
        // Above zero: FluxLumens is for this length of tube.
        float FluxLengthCentimeters = 0.0f;
        float VolumetricScale = 1.0f;
    };

    struct FDatabase
    {
        bool bValid = false;
        float Lux = 0.0f;
        double MaxDuv = 0.0;
        double WhiteDuv = 0.0;
        TMap<FName, FLampClass> Classes;
    };

    const TCHAR* const ClassNames[] = {
        TEXT("tube_fixture"), TEXT("office_panel"), TEXT("mine_lamp"), TEXT("practical"), TEXT("accent"),
        TEXT("signal"), TEXT("spot_fixture"), TEXT("flood"), TEXT("glowstick"), TEXT("fill")};

    FDatabase ReadDatabase()
    {
        FDatabase Result;
        const FString Path = FPaths::ProjectContentDir() / TEXT("RedFaction/Lighting/LightingProperties.json");
        FString Text;
        TSharedPtr<FJsonObject> Root;
        const TSharedPtr<FJsonObject>* Calibration = nullptr;
        const TSharedPtr<FJsonObject>* White = nullptr;
        const TSharedPtr<FJsonObject>* Lamps = nullptr;
        const TSharedPtr<FJsonObject>* Classes = nullptr;
        if (!FFileHelper::LoadFileToString(Text, *Path) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root ||
            !Root->TryGetObjectField(TEXT("calibration"), Calibration) ||
            !Root->TryGetObjectField(TEXT("white_light"), White) ||
            !Root->TryGetObjectField(TEXT("lamps"), Lamps) ||
            !Root->TryGetObjectField(TEXT("classes"), Classes) ||
            !(*Calibration)->TryGetNumberField(TEXT("authored_unit_illuminance_lux"), Result.Lux) ||
            !(*White)->TryGetNumberField(TEXT("max_duv"), Result.MaxDuv) ||
            !(*White)->TryGetNumberField(TEXT("applies_below_duv"), Result.WhiteDuv))
        {
            UE_LOG(LogRedFactionLightingPhysical, Warning, TEXT("Cannot read %s; RF.LightingPhysical has no effect."), *Path);
            return Result;
        }
        for (const TCHAR* const Name : ClassNames)
        {
            const TSharedPtr<FJsonObject>* Class = nullptr;
            FLampClass Entry;
            if (!(*Classes)->TryGetObjectField(Name, Class) ||
                !(*Class)->TryGetNumberField(TEXT("volumetric"), Entry.VolumetricScale))
            {
                UE_LOG(LogRedFactionLightingPhysical, Warning, TEXT("%s has no usable class %s; RF.LightingPhysical has no effect."), *Path, Name);
                return Result;
            }
            FString LampName;
            if ((*Class)->TryGetStringField(TEXT("lamp"), LampName))
            {
                const TSharedPtr<FJsonObject>* Lamp = nullptr;
                float Count = 0.0f;
                if (!(*Lamps)->TryGetObjectField(LampName, Lamp) ||
                    !(*Class)->TryGetNumberField(TEXT("max_lamps"), Count) ||
                    !(*Lamp)->TryGetNumberField(TEXT("flux_lm"), Entry.FluxLumens) ||
                    !(*Lamp)->TryGetNumberField(TEXT("source_radius_cm"), Entry.SourceRadiusCentimeters) ||
                    Count * Entry.FluxLumens <= 0.0f)
                {
                    UE_LOG(LogRedFactionLightingPhysical, Warning, TEXT("%s: class %s has no usable lamp; RF.LightingPhysical has no effect."), *Path, Name);
                    return Result;
                }
                Entry.FluxLumens *= Count;
                bool bPerLength = false;
                if ((*Class)->TryGetBoolField(TEXT("per_length"), bPerLength) && bPerLength)
                {
                    (*Lamp)->TryGetNumberField(TEXT("source_length_cm"), Entry.FluxLengthCentimeters);
                }
            }
            Result.Classes.Add(Name, Entry);
        }
        Result.bValid = Result.Lux > 0.0f;
        return Result;
    }

    const FDatabase& Database()
    {
        static const FDatabase Instance = ReadDatabase();
        return Instance;
    }

    // The authored name first, then kind and range. Same rules as
    // docs/lighting/audit_lights.py.
    const TCHAR* Classify(const FRedFactionLevelLight& Light)
    {
        const FString Name = Light.ScriptName.ToLower();
        const auto Has = [&Name](std::initializer_list<const TCHAR*> Words)
        {
            for (const TCHAR* const Word : Words) if (Name.Contains(Word, ESearchCase::CaseSensitive)) return true;
            return false;
        };
        const float Range = Light.AttenuationRadius;
        if (Has({TEXT("redbar")}) || (Light.Color.R > 200 && Light.Color.G < 40 && Light.Color.B < 40)) return TEXT("signal");
        if (Has({TEXT("glowstick")}) && !Has({TEXT("fill")})) return TEXT("glowstick");
        if (Has({TEXT("fill"), TEXT("ambient"), TEXT("brightenfaces"), TEXT("under")})) return TEXT("fill");
        if (Has({TEXT("mine light"), TEXT("minelight"), TEXT("lantern")})) return TEXT("mine_lamp");
        if (Has({TEXT("officelight"), TEXT("admin_")})) return TEXT("office_panel");
        if (Name.StartsWith(TEXT("directional")) || Has({TEXT("street"), TEXT("pole light"), TEXT("polelight"), TEXT("pole_light"),
            TEXT("big spot"), TEXT("runway"), TEXT("exterior spot"), TEXT("spotlight")})) return TEXT("flood");
        if (Light.bTubeLight || Has({TEXT("tube"), TEXT("long light"), TEXT("wedge")})) return TEXT("tube_fixture");
        if (Light.bSpotLight) return TEXT("spot_fixture");
        if (Range >= 1500.0f && Light.Brightness <= 0.75f) return TEXT("fill");
        return Range <= 250.0f ? TEXT("accent") : TEXT("practical");
    }

    // Planckian locus in CIE 1960 (u, v), Krystek's approximation, 1000-15000 K.
    FVector2d Planckian(const double T)
    {
        return FVector2d(
            (0.860117757 + 1.54118254e-4 * T + 1.28641212e-7 * T * T) / (1.0 + 8.42420235e-4 * T + 7.08145163e-7 * T * T),
            (0.317398726 + 4.22806245e-5 * T + 4.20481691e-8 * T * T) / (1.0 - 2.89741816e-5 * T + 1.61456053e-7 * T * T));
    }

    FVector2d ToUv(const FLinearColor& C)
    {
        const double X = 0.4124 * C.R + 0.3576 * C.G + 0.1805 * C.B;
        const double Y = 0.2126 * C.R + 0.7152 * C.G + 0.0722 * C.B;
        const double Z = 0.0193 * C.R + 0.1192 * C.G + 0.9505 * C.B;
        const double Sum = X + 15.0 * Y + 3.0 * Z;
        return Sum > 0.0 ? FVector2d(4.0 * X, 6.0 * Y) / Sum : FVector2d::ZeroVector;
    }

    FVector2d NearestPlanckian(const FVector2d& Uv)
    {
        // Even steps in 1/T are nearly even steps along the locus.
        FVector2d Best = Planckian(1000.0);
        for (double Mired = 1000.0; Mired >= 67.0; Mired -= 3.0)
        {
            const FVector2d Point = Planckian(1.0e6 / Mired);
            if (FVector2d::DistSquared(Point, Uv) < FVector2d::DistSquared(Best, Uv)) Best = Point;
        }
        return Best;
    }
}

namespace RedFactionLightingPhysical
{
    bool IsEnabled()
    {
        return CVarLightingPhysical.GetValueOnGameThread() != 0 && Database().bValid;
    }

    FLamp DescribeLamp(const FRedFactionLevelLight& Light, const float TubeLengthCentimeters)
    {
        FLamp Result;
        Result.ClassName = Classify(Light);
        const FLampClass& Class = Database().Classes.FindChecked(Result.ClassName);
        // The authored light falls evenly from its lamp to its range. An
        // inverse-square lamp of E * R^2 / 12 puts as much light into that ball.
        float RangeMeters = FMath::Max(Light.AttenuationRadius, 1.0f) / 100.0f;
        if (Class.FluxLumens <= 0.0f)
        {
            // No fixture: kept faint, or it would show as a glaring point.
            RangeMeters = FMath::Min(RangeMeters, 2.5f);
        }
        Result.CandelaPerBrightness = Database().Lux * FMath::Square(RangeMeters) / 12.0f;
        Result.SourceRadiusCentimeters = Class.SourceRadiusCentimeters;
        Result.VolumetricScale = Class.VolumetricScale;
        if (Class.FluxLumens <= 0.0f)
        {
            Result.MaximumCandela = 720.0f;
            return Result;
        }
        float Flux = Class.FluxLumens;
        if (Class.FluxLengthCentimeters > 0.0f)
        {
            Flux *= FMath::Max(TubeLengthCentimeters / Class.FluxLengthCentimeters, 1.0f);
        }
        const float SolidAngle = Light.bSpotLight
            ? UE_TWO_PI * (1.0f - FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Light.OuterConeAngle, 1.0f, 80.0f))))
            : 4.0f * UE_PI;
        Result.MaximumCandela = Flux / SolidAngle;
        return Result;
    }

    FLinearColor WhiteLampColor(const FLinearColor& Decoded)
    {
        const FVector2d Uv = ToUv(Decoded);
        if (Uv.IsZero()) return Decoded;
        const FVector2d White = NearestPlanckian(Uv);
        const double Duv = FVector2d::Distance(Uv, White);
        if (Duv <= Database().MaxDuv || Duv > Database().WhiteDuv) return Decoded;
        const FVector2d Moved = White + (Uv - White) * (Database().MaxDuv / Duv);
        const double Down = 2.0 * Moved.X - 8.0 * Moved.Y + 4.0;
        const double Sx = 3.0 * Moved.X / Down;
        const double Sy = 2.0 * Moved.Y / Down;
        const double X = Sx / Sy;
        const double Z = (1.0 - Sx - Sy) / Sy;
        FLinearColor Result(
            FMath::Max(3.2406 * X - 1.5372 - 0.4986 * Z, 0.0),
            FMath::Max(-0.9689 * X + 1.8758 + 0.0415 * Z, 0.0),
            FMath::Max(0.0557 * X - 0.2040 + 1.0570 * Z, 0.0));
        // Same brightness as authored, but no channel above full.
        Result *= FMath::Min(Decoded.GetLuminance() / Result.GetLuminance(), 1.0f / Result.GetMax());
        Result.A = Decoded.A;
        return Result;
    }
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionLightingPhysicalTest,
    "UnrealRed.Lighting.Physical",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLightingPhysicalTest::RunTest(const FString& Parameters)
{
    using namespace RedFactionLightingPhysical;
    if (!TestTrue(TEXT("The database is readable"), Database().bValid)) return false;

    FRedFactionLevelLight Lamp;
    Lamp.AttenuationRadius = 250.0f;
    const FLamp Small = DescribeLamp(Lamp, 0.0f);
    TestTrue(TEXT("A 2.5 m lamp keeps its 26 cd"), FMath::IsNearlyEqual(Small.CandelaPerBrightness, 26.0f, 0.5f));
    // Light into a ball of radius R: 4 pi I R must equal E pi R^3 / 3.
    const float Range = 2.5f;
    TestTrue(TEXT("As much light in its reach as authored"), FMath::IsNearlyEqual(
        4.0f * UE_PI * Small.CandelaPerBrightness * Range, Database().Lux * UE_PI * FMath::Cube(Range) / 3.0f, 1.0f));

    Lamp.AttenuationRadius = 500.0f;
    TestTrue(TEXT("Twice the range takes four times the light"), FMath::IsNearlyEqual(
        DescribeLamp(Lamp, 0.0f).CandelaPerBrightness, 4.0f * Small.CandelaPerBrightness, 0.1f));
    Lamp.bTubeLight = true;
    TestTrue(TEXT("Four tubes at most"), FMath::IsNearlyEqual(
        DescribeLamp(Lamp, 100.0f).MaximumCandela * 4.0f * UE_PI, 11800.0f, 1.0f));
    TestTrue(TEXT("A longer row of tubes emits more"),
        DescribeLamp(Lamp, 500.0f).MaximumCandela > 4.0f * DescribeLamp(Lamp, 100.0f).MaximumCandela);
    Lamp.bTubeLight = false;
    Lamp.ScriptName = TEXT("Fill 3");
    Lamp.AttenuationRadius = 3000.0f;
    TestTrue(TEXT("A fill light is no fixture"), DescribeLamp(Lamp, 0.0f).ClassName == TEXT("fill") &&
        DescribeLamp(Lamp, 0.0f).VolumetricScale == 0.0f &&
        FMath::IsNearlyEqual(DescribeLamp(Lamp, 0.0f).CandelaPerBrightness, Small.CandelaPerBrightness, 0.1f));

    const FLinearColor Greenish = FLinearColor::FromSRGBColor(FColor(248, 252, 184));
    const FLinearColor White = WhiteLampColor(Greenish);
    TestTrue(TEXT("A greenish white lamp loses its green cast"), White.G / White.R < Greenish.G / Greenish.R);
    TestTrue(TEXT("It ends close to the Planckian locus"),
        FMath::IsNearlyEqual(FVector2d::Distance(ToUv(White), NearestPlanckian(ToUv(White))), Database().MaxDuv, 0.001));
    const FLinearColor Neutral = FLinearColor::White;
    TestTrue(TEXT("White stays white"), WhiteLampColor(Neutral).Equals(Neutral));
    const FLinearColor Green = FLinearColor::FromSRGBColor(FColor(40, 250, 60));
    TestTrue(TEXT("A green lamp stays green"), WhiteLampColor(Green).Equals(Green));
    return true;
}

#endif
