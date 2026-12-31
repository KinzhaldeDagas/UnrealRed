#include "RedFactionLightingPhase1.h"
#include "RedFactionLightingPhysical.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

namespace
{
    TAutoConsoleVariable<int32> CVarLightingPhase1(
        TEXT("RF.LightingPhase1"), 0,
        TEXT("Unreal look. 1: lamp and ambient colours are decoded from sRGB, the grade matches them and repeated lights are lit once. 0: as before (default)."));

    constexpr float EarlierGradeSaturation = 1.1f;
    // Decoded lamps bring more colour of their own. Closest to Original in 13
    // matching views of six levels; brightness did not need a new gain.
    constexpr float DecodedGradeSaturation = 0.9f;
}

namespace RedFactionLightingPhase1
{
    bool IsEnabled()
    {
        return CVarLightingPhase1.GetValueOnGameThread() != 0 || RedFactionLightingPhysical::IsEnabled();
    }

    FLinearColor LampColor(const FColor& Stored)
    {
        if (!IsEnabled()) return Stored.ReinterpretAsLinear();
        const FLinearColor Decoded = FLinearColor::FromSRGBColor(Stored);
        return RedFactionLightingPhysical::IsEnabled() ? RedFactionLightingPhysical::WhiteLampColor(Decoded) : Decoded;
    }

    FLinearColor AmbientTint(const FLinearColor& Undecoded)
    {
        if (!IsEnabled()) return Undecoded;
        FLinearColor Result = FLinearColor::FromSRGBColor(Undecoded.QuantizeRound());
        const float Decoded = Result.GetLuminance();
        if (Decoded <= KINDA_SMALL_NUMBER) return Undecoded;
        Result *= Undecoded.GetLuminance() / Decoded;
        Result.A = Undecoded.A;
        return Result;
    }

    float GradeSaturation()
    {
        return IsEnabled() ? DecodedGradeSaturation : EarlierGradeSaturation;
    }

    TSet<int32> FindDuplicates(const TArray<FRedFactionLevelLight>& Lights,
        TFunctionRef<bool(int32)> IsLit, TFunctionRef<float(int32)> Brightness)
    {
        TSet<int32> Duplicates;
        if (!IsEnabled()) return Duplicates;
        TArray<int32> Kept;
        for (int32 Index = 0; Index < Lights.Num(); ++Index)
        {
            if (!IsLit(Index)) continue;
            const FRedFactionLevelLight& Light = Lights[Index];
            const bool bRepeats = Kept.ContainsByPredicate([&](const int32 Other)
            {
                const FRedFactionLevelLight& Earlier = Lights[Other];
                return Light.RawProfileLightType == Earlier.RawProfileLightType &&
                    Light.Position.Equals(Earlier.Position, 5.0) &&
                    Light.Color == Earlier.Color &&
                    FMath::IsNearlyEqual(Light.AttenuationRadius, Earlier.AttenuationRadius, 0.5f) &&
                    FMath::IsNearlyEqual(Brightness(Index), Brightness(Other), 0.005f) &&
                    Light.Orientation.Forward.Equals(Earlier.Orientation.Forward, 0.01) &&
                    FMath::IsNearlyEqual(Light.SourceLength, Earlier.SourceLength, 0.5f) &&
                    FMath::IsNearlyEqual(Light.OuterConeAngle, Earlier.OuterConeAngle, 0.5f);
            });
            if (bRepeats) Duplicates.Add(Index);
            else Kept.Add(Index);
        }
        return Duplicates;
    }
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionLightingPhase1Test,
    "UnrealRed.Lighting.Phase1",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLightingPhase1Test::RunTest(const FString& Parameters)
{
    IConsoleVariable* Switch = CVarLightingPhase1.AsVariable();
    const int32 Before = Switch->GetInt();
    // The physical lamps bring this phase with them, so they are off here.
    IConsoleVariable* Physical = IConsoleManager::Get().FindConsoleVariable(TEXT("RF.LightingPhysical"));
    if (!TestNotNull(TEXT("RF.LightingPhysical exists"), Physical)) return false;
    const int32 PhysicalBefore = Physical->GetInt();
    Physical->Set(0, ECVF_SetByConsole);
    const FColor Amber(252, 176, 101);
    const FLinearColor Ambient = FColor(96, 80, 64).ReinterpretAsLinear();

    TArray<FRedFactionLevelLight> Lights;
    Lights.SetNum(4);
    for (FRedFactionLevelLight& Light : Lights) Light.RawProfileLightType = 1;
    Lights[2].Position = FVector(100.0, 0.0, 0.0);
    const auto Lit = [](int32) { return true; };
    const auto Same = [](int32) { return 1.0f; };

    Switch->Set(1, ECVF_SetByConsole);
    TestTrue(TEXT("Lamp colour is decoded"),
        RedFactionLightingPhase1::LampColor(Amber).Equals(FLinearColor::FromSRGBColor(Amber)));
    const FLinearColor Tinted = RedFactionLightingPhase1::AmbientTint(Ambient);
    TestTrue(TEXT("Ambient keeps its brightness"),
        FMath::IsNearlyEqual(Tinted.GetLuminance(), Ambient.GetLuminance(), 0.001f));
    TestTrue(TEXT("Ambient gains its tint"), Tinted.R / Tinted.B > Ambient.R / Ambient.B);
    TSet<int32> Duplicates = RedFactionLightingPhase1::FindDuplicates(Lights, Lit, Same);
    TestTrue(TEXT("Only the repeats are dropped"),
        Duplicates.Num() == 2 && Duplicates.Contains(1) && Duplicates.Contains(3));
    Duplicates = RedFactionLightingPhase1::FindDuplicates(Lights, [](int32 Index) { return Index != 0; }, Same);
    TestTrue(TEXT("The twin of a switched-off light shines"), !Duplicates.Contains(1));

    Switch->Set(0, ECVF_SetByConsole);
    TestTrue(TEXT("Off keeps the stored bytes"),
        RedFactionLightingPhase1::LampColor(Amber).Equals(Amber.ReinterpretAsLinear()));
    TestTrue(TEXT("Off keeps the ambient colour"), RedFactionLightingPhase1::AmbientTint(Ambient).Equals(Ambient));
    TestTrue(TEXT("Off drops nothing"), RedFactionLightingPhase1::FindDuplicates(Lights, Lit, Same).IsEmpty());

    Switch->Set(Before, ECVF_SetByConsole);
    Physical->Set(PhysicalBefore, ECVF_SetByConsole);
    return true;
}

#endif
