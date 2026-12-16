#include "RedFactionProjectedShadowAdmission.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include <cmath>
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalProjectedShadowNormalAdmissionTest,
    "UnrealRed.Graphics.OriginalProjectedShadowNormalAdmission",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalProjectedShadowNormalAdmissionTest::RunTest(const FString& Parameters)
{
    const float Threshold = 0.1f;
    const float Below = std::nextafter(Threshold, -std::numeric_limits<float>::infinity());
    const float Above = std::nextafter(Threshold, std::numeric_limits<float>::infinity());
    TestFalse(TEXT("The preceding representable float fails RF's normal-Y gate"),
        RfOriginalProjectedShadowNormalAdmitted(Below));
    TestTrue(TEXT("The exact authored float threshold is admitted"),
        RfOriginalProjectedShadowNormalAdmitted(Threshold));
    TestTrue(TEXT("The next representable float is admitted"),
        RfOriginalProjectedShadowNormalAdmitted(Above));
    TestFalse(TEXT("A vertical wall's normal Y is rejected regardless of face area"),
        RfOriginalProjectedShadowNormalAdmitted(0.0f));
    TestFalse(TEXT("A downward face normal is rejected"),
        RfOriginalProjectedShadowNormalAdmitted(-1.0f));
    TestTrue(TEXT("An upward face normal is admitted"),
        RfOriginalProjectedShadowNormalAdmitted(1.0f));

    // RFL version >=167 provides the plane; RF copies its magnitude unchanged.
    // These cases discriminate authored-value transport from normalization.
    const FVector LargeAuthoredNormal(10.0, 0.0, Threshold);
    TestTrue(TEXT("Nonunit authored normal Y at threshold is admitted"),
        RfOriginalProjectedShadowNormalAdmitted(static_cast<float>(LargeAuthoredNormal.Z)));
    TestFalse(TEXT("Normalizing that authored normal would incorrectly reject it"),
        RfOriginalProjectedShadowNormalAdmitted(static_cast<float>(LargeAuthoredNormal.GetSafeNormal().Z)));
    const FVector SmallAuthoredNormal(0.01, 0.0, Below);
    TestFalse(TEXT("Nonunit authored normal Y below threshold stays rejected"),
        RfOriginalProjectedShadowNormalAdmitted(static_cast<float>(SmallAuthoredNormal.Z)));
    TestTrue(TEXT("Normalizing the rejected authored normal would incorrectly admit it"),
        RfOriginalProjectedShadowNormalAdmitted(static_cast<float>(SmallAuthoredNormal.GetSafeNormal().Z)));

    // This documents the decoded x87 branch, not valid topology admission.
    TestTrue(TEXT("RF's unordered comparison branch is preserved by the pure predicate"),
        RfOriginalProjectedShadowNormalAdmitted(std::numeric_limits<float>::quiet_NaN()));
    return !HasAnyErrors();
}

#endif
