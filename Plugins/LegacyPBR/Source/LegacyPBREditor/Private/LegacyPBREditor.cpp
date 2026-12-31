#include "LegacySurface.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacyClimateTest, "LegacyPBR.State.Climate",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLegacyClimateTest::RunTest(const FString &Params)
{
    auto *W = NewObject<ULegacyWeather>();
    W->Precipitation = 1;
    W->Advance(120);
    TestTrue(TEXT("Wet surface and standing water"), W->Water.R > .7f && W->Water.G > .1f);
    W->TemperatureC = -8;
    W->Advance(120);
    TestTrue(TEXT("Snow, frost and ice"), W->Water.B > 0 && W->Water.A > 0 && W->Wood.B > 0);
    W->Precipitation = 0;
    W->TemperatureC = 32;
    W->Humidity = 0;
    W->DustFlux = .6f;
    W->Advance(1200);
    TestTrue(TEXT("Dry and thawed"), W->Water.R < .02f && W->Water.G < .02f && W->Water.B == 0 && W->Water.A == 0);
    TestTrue(TEXT("Persistent aging and dust"), W->Deposits.A > 0 && W->Deposits.R > 0 && W->Wood.G > 0);
    return true;
}
#endif
