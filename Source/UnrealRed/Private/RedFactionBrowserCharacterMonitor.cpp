#include "RedFactionBrowserCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionWeaponMonitor.h"
#include "RHI.h"

namespace
{
    void AppendThermalMesh(const UProceduralMeshComponent* Component, RedFactionWeaponMonitor::FTarget& Target)
    {
        if (!Component)
        {
            return;
        }
        const FTransform ToWorld = Component->GetComponentTransform();
        UProceduralMeshComponent* Mutable = const_cast<UProceduralMeshComponent*>(Component);
        for (int32 SectionIndex = 0; SectionIndex < Mutable->GetNumSections(); ++SectionIndex)
        {
            const FProcMeshSection* Section = Mutable->GetProcMeshSection(SectionIndex);
            if (!Section)
            {
                continue;
            }
            const int32 Base = Target.Vertices.Num();
            for (const FProcMeshVertex& Vertex : Section->ProcVertexBuffer)
            {
                Target.Vertices.Add(ToWorld.TransformPosition(Vertex.Position));
            }
            for (const uint32 Index : Section->ProcIndexBuffer)
            {
                Target.Indices.Add(Base + static_cast<int32>(Index));
            }
        }
    }

    // Skip the vertex copy for bodies the display would reject anyway.
    bool IsThermalCandidate(const FTransform& View, RedFactionWeaponMonitor::FTarget& Target,
        const USceneComponent* Component)
    {
        if (!Component)
        {
            return false;
        }
        Target.Center = Component->Bounds.Origin;
        Target.Radius = static_cast<float>(Component->Bounds.SphereRadius);
        return RedFactionWeaponMonitor::ResolveHeat(
            View, Target.Center, Target.Radius, Target.Temperature) >= 0.0f;
    }
}

void ARedFactionBrowserCharacter::UpdateEquippedWeaponMonitor()
{
    if (!EquippedWeaponMeshComponent || !CameraComponent || !bEquippedWeaponUsesFirstPersonMesh ||
        bPreviewEnemy || !IsLocallyControlled())
    {
        return;
    }

    const int32 SectionIndex = EquippedWeaponRuntimeSections.IndexOfByPredicate(
        [](const FRedFactionMeshSection& Section)
        {
            return FPaths::GetCleanFilename(Section.TextureName).Equals(TEXT("screen.tga"), ESearchCase::IgnoreCase);
        });
    UMaterialInterface* SectionMaterial = SectionIndex != INDEX_NONE
        ? EquippedWeaponMeshComponent->GetMaterial(SectionIndex)
        : nullptr;
    if (!SectionMaterial)
    {
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    GetEquippedWeaponRuntimeProfile(false, RuntimeProfile);
    if (!RuntimeProfile.bInfrared)
    {
        return;
    }

    const bool bFusion = RuntimeProfile.WeaponName.Equals(TEXT("shoulder_cannon"), ESearchCase::IgnoreCase);
    const int32 Width = bFusion
        ? RedFactionWeaponMonitor::FusionLauncherSize
        : RedFactionWeaponMonitor::RocketLauncherWidth;
    const int32 Height = bFusion
        ? RedFactionWeaponMonitor::FusionLauncherSize
        : RedFactionWeaponMonitor::RocketLauncherHeight;
    bool bNeedsImage = false;
    if (!WeaponMonitorTexture || WeaponMonitorTexture->GetSizeX() != Width ||
        WeaponMonitorTexture->GetSizeY() != Height)
    {
        WeaponMonitorTexture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
        if (!WeaponMonitorTexture)
        {
            return;
        }
        WeaponMonitorTexture->AddressX = TA_Clamp;
        WeaponMonitorTexture->AddressY = TA_Clamp;
        WeaponMonitorTexture->UpdateResource();
        WeaponMonitorMaterial = nullptr;
        bNeedsImage = true;
    }

    // Mesh rebuilds and pipeline changes reassign section materials, so rebind
    // whenever ours is no longer the one on the screen. The shared screen.tga
    // instance stays untouched for any other user of that placeholder.
    if (!WeaponMonitorMaterial || SectionMaterial != WeaponMonitorMaterial)
    {
        const UMaterialInstanceDynamic* Source = Cast<UMaterialInstanceDynamic>(SectionMaterial);
        WeaponMonitorMaterial = UMaterialInstanceDynamic::Create(
            Source && Source->Parent ? Source->Parent.Get() : SectionMaterial, this);
        if (!WeaponMonitorMaterial)
        {
            return;
        }
        if (Source)
        {
            WeaponMonitorMaterial->CopyParameterOverrides(const_cast<UMaterialInstanceDynamic*>(Source));
        }
        for (const TCHAR* Parameter : {TEXT("PreviewTexture"), TEXT("PreviewSecondaryTexture"), TEXT("SlateUI")})
        {
            WeaponMonitorMaterial->SetTextureParameterValue(Parameter, WeaponMonitorTexture);
        }
        WeaponMonitorMaterial->SetVectorParameterValue(TEXT("PreviewTint"), FLinearColor::White);
        WeaponMonitorMaterial->SetScalarParameterValue(TEXT("PreviewVertexColorStrength"), 0.0f);
        WeaponMonitorMaterial->SetScalarParameterValue(TEXT("PreviewPBREnabled"), 0.0f);
        WeaponMonitorMaterial->SetScalarParameterValue(
            TEXT("PreviewSourceSelfIlluminationStrength"), RedFactionWeaponMonitor::SelfIllumination);
        EquippedWeaponMeshComponent->SetMaterial(SectionIndex, WeaponMonitorMaterial);
    }

    // Retail refreshes the image on every second frame.
    bWeaponMonitorSkipFrame = !bWeaponMonitorSkipFrame;
    UWorld* World = GetWorld();
    if (!World || (bWeaponMonitorSkipFrame && !bNeedsImage))
    {
        return;
    }

    const FQuat ViewRotation = CameraComponent->GetComponentQuat();
    const FTransform View(ViewRotation,
        CameraComponent->GetComponentLocation() + ViewRotation.GetForwardVector() * (bFusion ? 200.0 : 100.0));
    // Corpses derive from the character class, so this covers both. Death times
    // are on the server clock, which clients read through the game state.
    const AGameStateBase* GameState = World->GetGameState();
    const double Now = GameState ? GameState->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
    TArray<RedFactionWeaponMonitor::FTarget> Targets;
    for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
    {
        const ARedFactionBrowserCharacter* Body = *It;
        RedFactionWeaponMonitor::FTarget Target;
        if (Body->IsCombatDead() && Body->GetCombatDeathTimeSeconds() >= 0.0)
        {
            Target.Temperature = RedFactionWeaponMonitor::ResolveCorpseTemperature(
                Now - Body->GetCombatDeathTimeSeconds());
        }
        if (Body != this && !Body->IsHidden() &&
            IsThermalCandidate(View, Target, Body->CharacterVisualMeshComponent))
        {
            AppendThermalMesh(Body->CharacterVisualMeshComponent, Target);
            Targets.Add(MoveTemp(Target));
        }
    }
    RedFactionWeaponMonitor::Render(View, Width, Height, Targets, WeaponMonitorPixels);
    if (GUsingNullRHI)
    {
        return;
    }
    const int32 ByteCount = WeaponMonitorPixels.Num() * sizeof(FColor);
    uint8* Upload = static_cast<uint8*>(FMemory::Malloc(ByteCount));
    FMemory::Memcpy(Upload, WeaponMonitorPixels.GetData(), ByteCount);
    FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Width, Height);
    WeaponMonitorTexture->UpdateTextureRegions(0, 1, Region, Width * sizeof(FColor), sizeof(FColor), Upload,
        [](uint8* Data, const FUpdateTextureRegion2D* Regions)
        {
            FMemory::Free(Data);
            delete Regions;
        });
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponMonitorBindingTest,
    "UnrealRed.Integration.Weapon.InfraredMonitorBinding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponMonitorBindingTest::RunTest(const FString& Parameters)
{
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("InfraredMonitorBinding requires -RFInstallDir=<selected Red Faction installation>."));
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
    if (!TestNotNull(TEXT("Player"), Player) || !TestNotNull(TEXT("Controller"), Controller))
    {
        return false;
    }
    Controller->SetAsLocalPlayerController();
    Controller->Possess(Player);
    if (!TestTrue(TEXT("The player is locally controlled"), Player->IsLocallyControlled()) ||
        !TestTrue(TEXT("Retail weapons are granted"), Player->GrantDeveloperAllWeapons(Error)))
    {
        AddError(Error);
        return false;
    }

    for (const TCHAR* WeaponName : {TEXT("Rocket Launcher"), TEXT("shoulder_cannon")})
    {
        if (!TestTrue(TEXT("The launcher equips"), Player->EquipWeaponSelectorChoice(WeaponName, Error)))
        {
            AddError(FString::Printf(TEXT("%s: %s"), WeaponName, *Error));
            return false;
        }
        Player->UpdateEquippedWeaponMonitor();
        const int32 ScreenSection = Player->EquippedWeaponRuntimeSections.IndexOfByPredicate(
            [](const FRedFactionMeshSection& Section)
            {
                return FPaths::GetCleanFilename(Section.TextureName).Equals(TEXT("screen.tga"), ESearchCase::IgnoreCase);
            });
        AddInfo(FString::Printf(TEXT("%s screen.tga section: %d"), WeaponName, ScreenSection));
        if (ScreenSection == INDEX_NONE)
        {
            continue;
        }
        UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(
            Player->EquippedWeaponMeshComponent->GetMaterial(ScreenSection));
        UTexture* Bound = nullptr;
        if (!TestNotNull(TEXT("The screen has its own material"), Material) ||
            !TestTrue(TEXT("The screen samples the monitor image, not the white placeholder"),
                Material->GetTextureParameterValue(FName(TEXT("PreviewTexture")), Bound) &&
                Bound == Player->WeaponMonitorTexture))
        {
            return false;
        }
        TestFalse(TEXT("With nobody in view the screen is black"),
            Player->WeaponMonitorPixels.IsEmpty() ||
            Player->WeaponMonitorPixels.ContainsByPredicate([](const FColor& Pixel) { return Pixel != FColor::Black; }));
    }

    // A body two meters down the view lights the screen.
    ARedFactionBrowserCharacter* Body = World->SpawnActor<ARedFactionBrowserCharacter>(
        Player->CameraComponent->GetComponentLocation() +
        Player->CameraComponent->GetForwardVector() * 300.0, FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("Target body"), Body) ||
        !TestTrue(TEXT("Launcher re-equips"), Player->EquipWeaponSelectorChoice(TEXT("Rocket Launcher"), Error)))
    {
        return false;
    }
    Body->CharacterVisualMeshComponent->ClearAllMeshSections();
    Body->CharacterVisualMeshComponent->SetWorldLocation(Body->GetActorLocation());
    const FVector Right = Body->CharacterVisualMeshComponent->GetComponentTransform().InverseTransformVectorNoScale(
        Player->CameraComponent->GetRightVector()) * 40.0;
    const FVector Up(0.0, 0.0, 40.0);
    Body->CharacterVisualMeshComponent->CreateMeshSection_LinearColor(
        0, {-Right - Up, Right - Up, Up}, {0, 1, 2}, {}, {}, {}, {}, false);
    Player->bWeaponMonitorSkipFrame = false;
    Player->WeaponMonitorTexture = nullptr;
    Player->UpdateEquippedWeaponMonitor();
    TestTrue(TEXT("A nearby body shows as a heat silhouette"),
        Player->WeaponMonitorPixels.ContainsByPredicate([](const FColor& Pixel) { return Pixel != FColor::Black; }));
    return true;
}

#endif
