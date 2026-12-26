#include "RedFactionBrowserCharacter.h"

#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"

// rf_player_render_fpgun (0x4E8A70) draws the last two digits of the loaded
// rounds on guns with an ammo_digit_1 (tens) and ammo_digit_2 (ones) point: a
// frame of assault_digits.vbm in pure red, added to the picture, flat on the
// point and 0.013 m to each side of it.
void ARedFactionBrowserCharacter::UpdateEquippedWeaponAmmoDigits()
{
    FTransform Points[2];
    const bool bShow = EquippedWeaponMeshComponent && CameraComponent && bEquippedWeaponUsesFirstPersonMesh &&
        !bPreviewEnemy && IsLocallyControlled() && OwnedWeapons.IsValidIndex(EquippedWeaponIndex) &&
        EquippedWeaponMeshComponent->IsVisible() && !EquippedWeaponMeshComponent->bHiddenInGame &&
        ResolveEquippedWeaponAmmoDigit(0, Points[0]) && ResolveEquippedWeaponAmmoDigit(1, Points[1]);
    if (!bShow)
    {
        if (AmmoDigitsMeshComponent) AmmoDigitsMeshComponent->SetHiddenInGame(true);
        return;
    }

    const int32 Rounds = FMath::Max(OwnedWeapons[EquippedWeaponIndex].LoadedAmmo, 0) % 100;
    const ERedFactionGraphicsPipeline Pipeline = URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this);
    TArray<FRedFactionMeshSection> Sections;
    Sections.SetNum(2);
    for (int32 Digit = 0; Digit < 2; ++Digit)
    {
        const FVector Center = Points[Digit].GetLocation();
        // The import turns points half round their up axis: right is minus X.
        const FVector Right = Points[Digit].GetUnitAxis(EAxis::X) * -1.3;
        const FVector Up = Points[Digit].GetUnitAxis(EAxis::Z) * 1.3;
        FRedFactionMeshSection& Section = Sections[Digit];
        Section.TextureName = TEXT("assault_digits.vbm");
        Section.PreviewTextureFrameIndex = Digit == 0 ? Rounds / 10 : Rounds % 10;
        Section.Positions = {Center - Right + Up, Center + Right + Up, Center + Right - Up, Center - Right - Up};
        Section.UV0 = {FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0), FVector2D(0.0, 1.0)};
        Section.Indices = {0, 1, 2, 0, 2, 3};
        Section.Normals.Init(FVector::UpVector, 4);
        Section.bFullBright = true;
        Section.bTransparent = true;
        Section.bAdditive = true;
        Section.TriangleFlags.Init(0x20, 2);
        Section.DoubleSidedTriangleCount = 2;
    }

    if (!AmmoDigitsMeshComponent)
    {
        AmmoDigitsMeshComponent = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        AmmoDigitsMeshComponent->SetupAttachment(EquippedWeaponMeshComponent);
        AmmoDigitsMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        AmmoDigitsMeshComponent->SetGenerateOverlapEvents(false);
        AmmoDigitsMeshComponent->SetCastShadow(false);
        AmmoDigitsMeshComponent->SetOnlyOwnerSee(true);
        AmmoDigitsMeshComponent->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
        AmmoDigitsMeshComponent->bUseAsyncCooking = false;
        AmmoDigitsMeshComponent->RegisterComponent();
        AmmoDigitsShown = INDEX_NONE;
    }
    if (AmmoDigitsShown != Rounds || AmmoDigitsPipeline != Pipeline)
    {
        AmmoDigitsShown = Rounds;
        AmmoDigitsPipeline = Pipeline;
        AmmoDigitsMeshComponent->ClearAllMeshSections();
        FString Error;
        if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(this, AmmoDigitsMeshComponent, Sections, false, Error))
        {
            UE_LOG(LogTemp, Warning, TEXT("The rifle's ammunition display is unavailable: %s"), *Error);
        }
        for (int32 Digit = 0; Digit < AmmoDigitsMeshComponent->GetNumSections(); ++Digit)
        {
            UMaterialInstanceDynamic* Shared = Cast<UMaterialInstanceDynamic>(AmmoDigitsMeshComponent->GetMaterial(Digit));
            if (!Shared) continue;
            UMaterialInstanceDynamic* Own = UMaterialInstanceDynamic::Create(Shared->Parent, this);
            Own->CopyMaterialUniformParameters(Shared);
            Own->SetVectorParameterValue(TEXT("PreviewTint"), FLinearColor::Red);
            Own->SetScalarParameterValue(TEXT("PreviewExposureIndependence"), 1.0f);
            AmmoDigitsMeshComponent->SetMaterial(Digit, Own);
        }
    }
    else
    {
        for (int32 Digit = 0; Digit < AmmoDigitsMeshComponent->GetNumSections(); ++Digit)
            AmmoDigitsMeshComponent->UpdateMeshSection_LinearColor(Digit, Sections[Digit].Positions, {}, Sections[Digit].UV0, {}, {});
    }
    // The original only draws a digit whose front faces the camera.
    const FTransform Gun = EquippedWeaponMeshComponent->GetComponentTransform();
    const FVector Away = FVector::CrossProduct(Points[0].GetUnitAxis(EAxis::Z), Points[0].GetUnitAxis(EAxis::X));
    const FVector ToPoint = Gun.TransformPosition(Points[0].GetLocation()) - CameraComponent->GetComponentLocation();
    AmmoDigitsMeshComponent->SetHiddenInGame(FVector::DotProduct(Gun.TransformVectorNoScale(Away), ToPoint) <= 0.0);
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponAmmoDigitsTest,
    "UnrealRed.Integration.Weapon.AmmoDigits",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponAmmoDigitsTest::RunTest(const FString& Parameters)
{
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("AmmoDigits requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }
    UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld* World = GameInstance->GetWorld();
    ON_SCOPE_EXIT
    {
        GameInstance->Shutdown();
        GEngine->ShutdownWorldNetDriver(World);
        World->DestroyWorld(true);
        GEngine->DestroyWorldContext(World);
    };
    FString Error;
    URedFactionInstallSubsystem* Install = GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(TEXT("Install subsystem"), Install) ||
        !TestTrue(TEXT("Retail install is accepted"), Install->SetRuntimeInstallRootOverride(InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    ARedFactionBrowserCharacter* Player = World->SpawnActor<ARedFactionBrowserCharacter>();
    APlayerController* Controller = World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("Player"), Player) || !TestNotNull(TEXT("Controller"), Controller)) return false;
    Controller->SetAsLocalPlayerController();
    Controller->Possess(Player);
    if (!TestTrue(TEXT("Retail weapons are granted"), Player->GrantDeveloperAllWeapons(Error)) ||
        !TestTrue(TEXT("The rifle equips"), Player->EquipWeaponSelectorChoice(TEXT("Assault Rifle"), Error)))
    {
        AddError(Error);
        return false;
    }

    const auto Shown = [&](const int32 Digit) -> UTexture*
    {
        const auto* Material = Player->AmmoDigitsMeshComponent
            ? Cast<UMaterialInstanceDynamic>(Player->AmmoDigitsMeshComponent->GetMaterial(Digit)) : nullptr;
        UTexture* Texture = nullptr;
        if (Material) Material->GetTextureParameterValue(FName(TEXT("PreviewTexture")), Texture);
        return Texture;
    };
    const auto Frame = [&](const int32 Index) -> UTexture*
    {
        UTexture2D* Texture = nullptr;
        bool bAlpha = false;
        FString Name;
        int32 Count = 0;
        float Rate = 0.0f;
        URedFactionImportLibrary::LoadVirtualTexturePreviewFrame(
            Player, TEXT("assault_digits.vbm"), Index, Texture, bAlpha, Name, Count, Rate, Error);
        return Texture;
    };
    for (const int32 Rounds : {12, 7, 42})
    {
        Player->OwnedWeapons[Player->EquippedWeaponIndex].LoadedAmmo = Rounds;
        Player->UpdateEquippedWeaponAmmoDigits();
        TestTrue(FString::Printf(TEXT("%d: tens"), Rounds), Shown(0) && Shown(0) == Frame(Rounds / 10));
        TestTrue(FString::Printf(TEXT("%d: ones"), Rounds), Shown(1) && Shown(1) == Frame(Rounds % 10));
    }
    if (!TestNotNull(TEXT("Display"), Player->AmmoDigitsMeshComponent.Get())) return false;
    // Raise the rifle; it is turned away while it is drawn.
    for (int32 Step = 0; Step < 90; ++Step)
    {
        Player->UpdateEquippedWeaponAnimation(1.0f / 30.0f);
        Player->RefreshEquippedWeaponAttachment();
    }
    Player->UpdateEquippedWeaponAmmoDigits();
    const FVector FromEye = Player->CameraComponent->GetComponentTransform().InverseTransformPosition(
        Player->AmmoDigitsMeshComponent->Bounds.Origin);
    AddInfo(FString::Printf(TEXT("Display seen from the eye: %s"), *FromEye.ToCompactString()));
    TestFalse(TEXT("The display faces the player"), Player->AmmoDigitsMeshComponent->bHiddenInGame);

    if (!TestTrue(TEXT("The shotgun equips"), Player->EquipWeaponSelectorChoice(TEXT("Shotgun"), Error))) return false;
    Player->UpdateEquippedWeaponAmmoDigits();
    TestTrue(TEXT("Other guns have no display"), Player->AmmoDigitsMeshComponent->bHiddenInGame);
    return true;
}

#endif
