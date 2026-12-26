#include "RedFactionPadInput.h"

#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericApplication.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionGameSettings.h"
#include "RedFactionPadRumble.h"
#include "RedFactionVRSubsystem.h"
#if PLATFORM_MAC
#include "UnrealRedDK2Bridge.h"
#endif
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    constexpr double MoveDeadZone = 0.22, LookDeadZone = 0.14, FullStick = 0.96;
    constexpr float TurnDegreesPerSecond = 190.0f, TiltDegreesPerSecond = 120.0f;

    bool IsHeadsetOn()
    {
#if PLATFORM_MAC
        return UnrealRedDK2::IsStereoActive();
#else
        return false;
#endif
    }
}

FVector2D RedFactionPad::ShapeStick(const FVector2D Raw, const double DeadZone, const double Exponent)
{
    const double Push = Raw.Size();
    if (!FMath::IsFinite(Push) || Push <= DeadZone) return FVector2D::ZeroVector;
    const double Used = FMath::Min((Push - DeadZone) / (FullStick - DeadZone), 1.0);
    return Raw / Push * FMath::Pow(Used, Exponent);
}

FVector2D RedFactionPad::ResolveLook(const FVector2D Raw, const float DeltaSeconds, float& InOutFullSeconds)
{
    const FVector2D Stick = ShapeStick(Raw, LookDeadZone, 1.9);
    if (Stick.IsZero() || DeltaSeconds <= 0.0f)
    {
        InOutFullSeconds = 0.0f;
        return FVector2D::ZeroVector;
    }
    InOutFullSeconds = FMath::Abs(Stick.X) > 0.92 ? InOutFullSeconds + DeltaSeconds : 0.0f;
    const double Quicker = FMath::GetMappedRangeValueClamped(FVector2D(0.2, 0.6), FVector2D(1.0, 1.6), static_cast<double>(InOutFullSeconds));
    // A frame that took long must not throw the view round.
    const double Seconds = FMath::Min(DeltaSeconds, 0.1f);
    return FVector2D(Stick.X * TurnDegreesPerSecond * Quicker, Stick.Y * TiltDegreesPerSecond) * Seconds;
}

float RedFactionPad::ResolveStepTurn(const double Raw, bool& bInOutReady)
{
    if (FMath::Abs(Raw) < 0.35) bInOutReady = true;
    if (!bInOutReady || FMath::Abs(Raw) < 0.7) return 0.0f;
    bInOutReady = false;
    return Raw > 0.0 ? StepDegrees : -StepDegrees;
}

FString RedFactionPad::ShortName(const FKey& Key)
{
    static const TMap<FKey, FString> Names =
    {
        {EKeys::Gamepad_FaceButton_Bottom, TEXT("A")}, {EKeys::Gamepad_FaceButton_Right, TEXT("B")},
        {EKeys::Gamepad_FaceButton_Left, TEXT("X")}, {EKeys::Gamepad_FaceButton_Top, TEXT("Y")},
        {EKeys::Gamepad_LeftShoulder, TEXT("LB")}, {EKeys::Gamepad_RightShoulder, TEXT("RB")},
        {EKeys::Gamepad_LeftTrigger, TEXT("LT")}, {EKeys::Gamepad_RightTrigger, TEXT("RT")},
        {EKeys::Gamepad_LeftThumbstick, TEXT("Press L")}, {EKeys::Gamepad_RightThumbstick, TEXT("Press R")},
        {EKeys::Gamepad_Special_Left, TEXT("View")}, {EKeys::Gamepad_Special_Right, TEXT("Menu")},
        {EKeys::Gamepad_DPad_Up, TEXT("Pad up")}, {EKeys::Gamepad_DPad_Down, TEXT("Pad down")},
        {EKeys::Gamepad_DPad_Left, TEXT("Pad left")}, {EKeys::Gamepad_DPad_Right, TEXT("Pad right")},
    };
    const FString* Name = Names.Find(Key);
    return Name ? *Name : FString();
}

void ARedFactionBrowserCharacter::PadMoveRight(const float Value)
{
    PadMove.X = Value;
    const FVector2D Push = RedFactionPad::ShapeStick(PadMove, MoveDeadZone, 1.0);
    MoveForward(static_cast<float>(Push.Y));
    MoveRight(static_cast<float>(Push.X));
}

void ARedFactionBrowserCharacter::PadLookUp(const float Value)
{
    PadLook.Y = Value;
    APlayerController* Player = Cast<APlayerController>(Controller);
    const UWorld* World = GetWorld();
    if (!Player || !World || Player->IsLookInputIgnored() || bCombatDead)
    {
        PadFullTurnSeconds = 0.0f;
        return;
    }
    using namespace RedFactionPad;
    const float Speed = FRedFactionGameSettings::Get(ERedFactionSetting::PadSpeed);
    if (IsHeadsetOn())
    {
        // The head looks up and down; the stick only turns the body.
        Player->RotationInput.Yaw += FRedFactionGameSettings::IsOn(ERedFactionSetting::PadStepTurnInVR)
            ? ResolveStepTurn(PadLook.X, bPadStepTurnReady)
            : ResolveLook(FVector2D(PadLook.X, 0.0), World->GetDeltaSeconds(), PadFullTurnSeconds).X * Speed * 0.6;
        return;
    }
    const FVector2D Turn = ResolveLook(PadLook, World->GetDeltaSeconds(), PadFullTurnSeconds) * Speed * GetWeaponLookScale();
    if (Turn.IsZero()) return;
    const float Slower = ResolvePadAimSlowdown(World->GetTimeSeconds());
    Player->RotationInput.Yaw += Turn.X * Slower;
    Player->RotationInput.Pitch += Turn.Y * Slower * (FRedFactionGameSettings::IsOn(ERedFactionSetting::InvertLook) ? -1.0 : 1.0);
}

float ARedFactionBrowserCharacter::ResolvePadAimSlowdown(const double Now)
{
    // The view turns slower while the sight passes over somebody alive. It
    // never moves by itself.
    if (Now < NextPadAimCheck && NextPadAimCheck - Now < 1.0) return PadAimSlowdown;
    NextPadAimCheck = Now + 0.05;
    PadAimSlowdown = 1.0f;
    const APlayerController* Player = Cast<APlayerController>(Controller);
    const UWorld* World = GetWorld();
    if (!Player || !World || bPlayerWeaponHolstered) return PadAimSlowdown;
    FVector Eye;
    FRotator View;
    Player->GetPlayerViewPoint(Eye, View);
    FHitResult Hit;
    FCollisionObjectQueryParams Bodies(ECC_Pawn);
    Bodies.AddObjectTypesToQuery(ECC_WorldStatic);
    Bodies.AddObjectTypesToQuery(ECC_WorldDynamic);
    if (World->SweepSingleByObjectType(Hit, Eye + View.Vector() * 60.0, Eye + View.Vector() * 6000.0, FQuat::Identity, Bodies,
            FCollisionShape::MakeSphere(12.0f), FCollisionQueryParams(SCENE_QUERY_STAT(RedFactionPadAim), false, this)))
    {
        const auto* Other = Cast<ARedFactionBrowserCharacter>(Hit.GetActor());
        if (Other && !Other->IsCombatDead()) PadAimSlowdown = 0.55f;
    }
    return PadAimSlowdown;
}

void ARedFactionBrowserCharacter::TogglePadCrouch()
{
    // A thumb on B cannot also aim, so B crouches until it is pressed again.
    if (bIsCrouched) StopCrouchInput(); else StartCrouchInput();
}

bool ARedFactionBrowserPlayerController::IsPadConnected()
{
    const TSharedPtr<GenericApplication> Application = FSlateApplication::IsInitialized()
        ? FSlateApplication::Get().GetPlatformApplication() : nullptr;
    return Application.IsValid() && Application->IsGamepadAttached();
}

bool ARedFactionBrowserPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
    // Resting sticks report small values; those do not mean the pad is held.
    if (Params.Key.IsGamepadKey())
    {
        if (Params.Event != IE_Axis || FMath::Abs(Params.AmountDepressed) > 0.3f) bPadInUse = true;
    }
    else if (Params.Event == IE_Pressed || (Params.Event == IE_Axis && FMath::Abs(Params.AmountDepressed) > 2.0f)) bPadInUse = false;
    return Super::InputKey(Params);
}

void ARedFactionBrowserPlayerController::TickPadVibration(float)
{
    const auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!Body || !bPadInUse || !FRedFactionGameSettings::IsOn(ERedFactionSetting::PadVibration))
    {
        VibrationBody.Reset();
        return;
    }
    FRedFactionHUDStatusSnapshot Status;
    Body->GetRetailHUDStatusSnapshot(Status);
    const float Life = Status.CurrentLife + Status.CurrentArmor;
    const int32 Ammo = Status.LoadedAmmo + (Status.ClipSize > 0 ? 0 : Status.ReserveAmmo);
    if (VibrationBody.Get() == Body && VibrationWeapon == Status.WeaponName)
    {
        // A shot is felt by the share of the magazine it took, a hit by the life.
        if (Ammo < VibrationAmmo) RedFactionPadRumble::Play(
            FMath::Clamp(0.25f + 1.2f / FMath::Max(Status.ClipSize, 1), 0.25f, 0.9f), 0.07f);
        if (Life < VibrationLife - 0.5f) RedFactionPadRumble::Play(
            FMath::Clamp((VibrationLife - Life) / 50.0f, 0.3f, 1.0f), FMath::Clamp((VibrationLife - Life) / 100.0f, 0.12f, 0.45f));
    }
    VibrationBody = const_cast<ARedFactionBrowserCharacter*>(Body);
    VibrationWeapon = Status.WeaponName;
    VibrationLife = Life;
    VibrationAmmo = Ammo;
}

void ARedFactionBrowserPlayerController::RecenterVR()
{
    if (UGameInstance* Instance = GetGameInstance(); Instance && IsLocalPlayerController())
        if (auto* VR = Instance->GetSubsystem<URedFactionVRSubsystem>()) VR->Recenter();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionPadInputTest, "UnrealRed.Input.Controller",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionPadInputTest::RunTest(const FString&)
{
    using namespace RedFactionPad;
    TestTrue(TEXT("A resting stick does nothing"), ShapeStick(FVector2D(0.12, -0.12), 0.22, 1.0).IsZero());
    TestEqual(TEXT("The rim is full speed"), ShapeStick(FVector2D(0.0, 1.0), 0.22, 1.0).Y, 1.0);
    TestTrue(TEXT("Diagonal is no faster than straight"), ShapeStick(FVector2D(1.0, 1.0), 0.22, 1.0).Size() <= 1.0001);
    TestTrue(TEXT("Movement starts gently behind the dead zone"), ShapeStick(FVector2D(0.24, 0.0), 0.22, 1.0).X < 0.05);
    float Held = 0.0f;
    const double Fine = ResolveLook(FVector2D(0.4, 0.0), 0.01f, Held).X;
    const double Full = ResolveLook(FVector2D(1.0, 0.0), 0.01f, Held).X;
    TestTrue(TEXT("A small push aims finely"), Fine > 0.0 && Fine < Full * 0.2);
    for (int32 Frame = 0; Frame < 100; ++Frame) ResolveLook(FVector2D(1.0, 0.0), 0.01f, Held);
    TestTrue(TEXT("Holding the stick turns round quicker"), ResolveLook(FVector2D(1.0, 0.0), 0.01f, Held).X > Full * 1.5);
    ResolveLook(FVector2D::ZeroVector, 0.01f, Held);
    TestEqual(TEXT("Letting go ends that"), Held, 0.0f);
    // The same second gives the same turn at any frame rate.
    float HeldA = 0.0f, HeldB = 0.0f;
    double At30 = 0.0, At75 = 0.0;
    for (int32 Frame = 0; Frame < 30; ++Frame) At30 += ResolveLook(FVector2D(0.6, 0.3), 1.0f / 30.0f, HeldA).X;
    for (int32 Frame = 0; Frame < 75; ++Frame) At75 += ResolveLook(FVector2D(0.6, 0.3), 1.0f / 75.0f, HeldB).X;
    TestEqual(TEXT("Looking does not depend on the frame rate"), At30, At75, 0.01);
    bool bReady = true;
    TestEqual(TEXT("One push is one step"), ResolveStepTurn(0.9, bReady), StepDegrees);
    TestEqual(TEXT("Holding it is no second step"), ResolveStepTurn(1.0, bReady), 0.0f);
    ResolveStepTurn(0.1, bReady);
    TestEqual(TEXT("The next push steps again, either way"), ResolveStepTurn(-0.8, bReady), -StepDegrees);
    TestEqual(TEXT("Buttons have the names printed on them"), ShortName(EKeys::Gamepad_FaceButton_Left), FString(TEXT("X")));
    TestTrue(TEXT("Keys are not buttons"), ShortName(EKeys::W).IsEmpty());
    return !HasAnyErrors();
}
#endif
