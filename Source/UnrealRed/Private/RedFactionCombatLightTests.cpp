#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionCombatLight.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionRealLevelTestFixture.h"
#include "RedFactionWeaponParticleFxActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionCombatLightTablesTest, "UnrealRed.Graphics.CombatLightTables",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionCombatLightTablesTest::RunTest(const FString& Parameters)
{
    FRedFactionTableDocument Weapons, Entities;
    FString Error;
    TestTrue(TEXT("The weapon fixture parses"), URedFactionImportLibrary::ParseTableText(TEXT("weapons.tbl"),
        TEXT("#Primary Weapons\n$Name: \"Rifle\"\n$Flags: (\"player_weapon\" \"fixed_muz_flash\")\n")
        TEXT("$1st Person Muzzle Flash Bitmap: \"flash.tga\"\n$1st Person Muzzle Flash Radius: 0.35\n")
        TEXT("$3rd Person Muzzle Flash Glare: \"Rifle Flash\"\n")
        TEXT("$Muzzle Flash Light: true\n+Inner Radius: 2.0\n+Outer Radius: 6.0\n+Color: {255, 0, 51}\n")
        TEXT("$Glow: true\n+Inner Radius: 9.0\n+Outer Radius: 19.0\n$Name: \"Club\"\n$Flags: (\"melee\")\n#End\n"),
        Weapons, Error));
    TMap<FString, FRedFactionMuzzleFlashDefinition> Flashes;
    FRedFactionMuzzleFlashDefinition::ParseWeapons(Weapons, Flashes);
    const FRedFactionMuzzleFlashDefinition* Rifle = Flashes.Find(TEXT("rifle"));
    const FRedFactionMuzzleFlashDefinition* Club = Flashes.Find(TEXT("club"));
    if (!TestNotNull(TEXT("Weapons are found by name"), Rifle) || !TestNotNull(TEXT("Every weapon is read"), Club)) return false;
    TestEqual(TEXT("The flash picture is read"), Rifle->Texture, FString(TEXT("flash.tga")));
    TestEqual(TEXT("The flash size is read"), Rifle->Radius, 0.35f);
    TestEqual(TEXT("The third person flash is read"), Rifle->Halo, FString(TEXT("Rifle Flash")));
    TestTrue(TEXT("A fixed flash does not roll"), Rifle->bFixedRoll);
    TestEqual(TEXT("The projectile's glow is not the muzzle light"), Rifle->LightOuterRadius, 6.0f);
    TestEqual(TEXT("The light colour is read"), Rifle->LightColor, FLinearColor(1.0f, 0.0f, 0.2f));
    TestTrue(TEXT("A club shows nothing"), Club->Texture.IsEmpty() && Club->Halo.IsEmpty() && Club->LightOuterRadius == 0.0f);

    TestTrue(TEXT("The entity fixture parses"), URedFactionImportLibrary::ParseTableText(TEXT("entity.tbl"),
        TEXT("#Entity Classes\n$Name: \"drone\"\n$Primary Muzzle Glare Name: \"DroneChainGun\"\n$Name: \"miner\"\n#End\n"), Entities, Error));
    TMap<FString, FString> Halos;
    FRedFactionMuzzleFlashDefinition::ParseEntities(Entities, Halos);
    TestEqual(TEXT("Only machines bring their own flash"), Halos.Num(), 1);
    TestEqual(TEXT("The machine's flash is read"), Halos.FindRef(TEXT("drone")), FString(TEXT("DroneChainGun")));

    // The bright end of a beam picture is its bottom, and that belongs at the lamp or muzzle.
    FRedFactionGlowQuads::FBatch Batch;
    const FVector Start(0, 0, 0), End(100, 0, 0), Eye(50, -300, 0);
    TestTrue(TEXT("A beam seen from the side is drawn"), Batch.AddBeam(Start, End, 40.0f, Eye, 1.0f));
    bool bUpright = Batch.Positions.Num() == 4;
    for (int32 Index = 0; Index < Batch.Positions.Num(); ++Index)
        bUpright &= FMath::IsNearlyEqual(Batch.Positions[Index].X, Batch.UVs[Index].Y > 0.5 ? 0.0 : 100.0, 0.01);
    TestTrue(TEXT("The picture runs along the beam"), bUpright);
    TestFalse(TEXT("A beam pointing into the eye is not drawn"), Batch.AddBeam(Start, End, 40.0f, FVector(400, 0, 0), 1.0f));

    TestTrue(TEXT("A club burns no gas"), FRedFactionBlastStyle::Find(TEXT("Riot Stick")).Kind == ERedFactionBlastKind::None);
    TestTrue(TEXT("Nor does a flamethrower"), FRedFactionBlastStyle::Find(TEXT("Flamethrower")).Kind == ERedFactionBlastKind::None);
    TestTrue(TEXT("The scoped rifle is a slow, strong one"), FRedFactionBlastStyle::Find(TEXT("scope_assault_rifle")).Heat >
        FRedFactionBlastStyle::Find(TEXT("Assault Rifle")).Heat);
    TestTrue(TEXT("The rail gun is no fire weapon"), FRedFactionBlastStyle::Find(TEXT("rail_gun")).Kind == ERedFactionBlastKind::Energy);

    FVector Center(1000, 0, 0);
    const double Scale = FRedFactionGlowQuads::PullToEye(Center, FVector::ZeroVector, 200.0);
    TestEqual(TEXT("A sprite comes nearer by half its width"), Center.X, 800.0, 0.01);
    TestEqual(TEXT("It keeps its size on screen"), Scale, 0.8, 0.0001);
    Center = FVector(200, 0, 0);
    FRedFactionGlowQuads::PullToEye(Center, FVector::ZeroVector, 500.0);
    TestEqual(TEXT("It stays behind the player's gun"), Center.X, 130.0, 0.01);
    Center = FVector(100, 0, 0);
    TestEqual(TEXT("A sprite at the eye is left alone"), FRedFactionGlowQuads::PullToEye(Center, FVector::ZeroVector, 500.0), 1.0);

    const auto Make = [](const double X, const float Radius)
    {
        FRedFactionCombatLightRequest Light;
        Light.Location = FVector(X, 0, 0);
        Light.RadiusCentimeters = Radius;
        Light.Intensity = 5.0f;
        return Light;
    };
    TArray<FRedFactionCombatLightRequest> Lights{Make(1000, 300), Make(1050, 300)};
    URedFactionCombatLightSubsystem::Select(Lights, FVector::ZeroVector);
    TestEqual(TEXT("Neighbours share one light"), Lights.Num(), 1);
    TestTrue(TEXT("Which reaches further, but burns no brighter"), Lights[0].RadiusCentimeters > 300.0f && Lights[0].Intensity == 5.0f);
    Lights.Reset();
    for (int32 Index = 0; Index < 20; ++Index) Lights.Add(Make(5000 - Index * 200, 300));
    Lights.Add(Make(4900, 1200));
    URedFactionCombatLightSubsystem::Select(Lights, FVector::ZeroVector);
    TestEqual(TEXT("The number of lights is limited"), Lights.Num(), URedFactionCombatLightSubsystem::MaximumLights);
    TestTrue(TEXT("The big or near ones win"), Lights.ContainsByPredicate([](const auto& Light) { return Light.Location.X == 1200.0; }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionCombatLightRuntimeTest, "UnrealRed.Graphics.CombatLightRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionCombatLightRuntimeTest::RunTest(const FString& Parameters)
{
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l1s1.rfl"), Error)) { AddError(Error); return false; }
    auto* Pipelines = Fixture.Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    auto* Lights = Fixture.World->GetSubsystem<URedFactionCombatLightSubsystem>();
    if (!TestNotNull(TEXT("Combat lights exist"), Lights)) return false;
    const auto Tick = [&Fixture](const float Seconds)
    {
        ++GFrameCounter;
        Fixture.World->Tick(LEVELTICK_All, Seconds);
    };
    Pipelines->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);

    ARedFactionBrowserCharacter* Shooter = nullptr;
    int32 Clubs = 0;
    for (const FRedFactionRealLevelFixture::FBound& Bound : Fixture.Bound)
    {
        FRedFactionMuzzlePose Pose;
        const bool bFlashes = Bound.Character->CaptureMuzzlePose(false, Pose);
        if (Bound.Character->EquippedWeaponName.Contains(TEXT("Riot Stick")))
        {
            ++Clubs;
            TestFalse(TEXT("A riot stick has no muzzle"), bFlashes);
        }
        else if (bFlashes && !Shooter && !Bound.Character->IsMissionInactive()) Shooter = Bound.Character;
    }
    TestTrue(TEXT("The level has guards with sticks"), Clubs > 0);
    if (!TestNotNull(TEXT("The level has an armed character"), Shooter)) return false;
    Fixture.Controller->SetViewTarget(Shooter);
    Tick(0.01f);
    Tick(0.01f);

    Lights->AddMuzzleFlash(*Shooter, false);
    Lights->AddMuzzleFlash(*Shooter, false);
    TestEqual(TEXT("One gun has one flash"), Lights->NumFlashes(), 1);
    Tick(0.01f);
    TestEqual(TEXT("A shot lights its surroundings"), Lights->NumLit(), 1);
    for (int32 Frame = 0; Frame < 12; ++Frame) Tick(0.01f);
    TestEqual(TEXT("The flash is over after a tenth of a second"), Lights->NumFlashes(), 0);
    TestEqual(TEXT("So is its light"), Lights->NumLit(), 0);

    // Burning gas, sparks and smoke instead of the flat picture.
    const bool bBlastBefore = FRedFactionMuzzleBlast::IsEnabled();
    ON_SCOPE_EXIT { FRedFactionMuzzleBlast::SetEnabled(bBlastBefore); };
    if (TestTrue(TEXT("The materials of the muzzle fire exist"), Lights->GetBlast().IsReady()))
    {
        for (int32 Frame = 0; Frame < 60; ++Frame) Tick(0.05f);
        TestTrue(TEXT("Sparks and smoke are gone after a while"), Lights->GetBlast().NumSparks() == 0 && Lights->GetBlast().NumPuffs() == 0);
        FRedFactionMuzzleBlast::SetEnabled(true);
        // Sparks and smoke are only made near the eye.
        FVector Eye;
        FRotator View;
        Fixture.Controller->GetPlayerViewPoint(Eye, View);
        const FVector Stand = Shooter->GetActorLocation();
        Shooter->SetActorLocation(Eye + FVector(400.0, 0.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
        ON_SCOPE_EXIT { Shooter->SetActorLocation(Stand, false, nullptr, ETeleportType::TeleportPhysics); };
        Lights->AddMuzzleFlash(*Shooter, false);
        Tick(0.01f);
        TestTrue(TEXT("A shot burns in several flames"), Lights->GetBlast().NumFlameQuads() >= 2);
        TestTrue(TEXT("It throws sparks and smoke"), Lights->GetBlast().NumSparks() > 0 && Lights->GetBlast().NumPuffs() > 0);
        for (int32 Shot = 0; Shot < 60; ++Shot) { Lights->AddMuzzleFlash(*Shooter, false); Tick(0.06f); }
        TestTrue(TEXT("Rapid fire stays within its limits"), Lights->GetBlast().NumSparks() <= FRedFactionMuzzleBlast::MaximumSparks &&
            Lights->GetBlast().NumPuffs() <= FRedFactionMuzzleBlast::MaximumPuffs);
        for (int32 Frame = 0; Frame < 80; ++Frame) Tick(0.1f);
        TestEqual(TEXT("A barrel stops smoking"), Lights->GetBlast().NumPuffs(), 0);
        FRedFactionMuzzleBlast::SetEnabled(false);
        Lights->AddMuzzleFlash(*Shooter, false);
        Tick(0.01f);
        TestTrue(TEXT("Switched off, only the picture is left"), Lights->GetBlast().NumFlameQuads() == 0 &&
            Lights->GetBlast().NumSparks() == 0 && Lights->GetBlast().NumPuffs() == 0);
        for (int32 Frame = 0; Frame < 12; ++Frame) Tick(0.01f);
        FRedFactionMuzzleBlast::SetEnabled(true);
    }

    // A burst of fire glows; a puff of sparks from a wall does not.
    const FVector Place = Shooter->GetActorLocation() + FVector(0, 0, 60);
    TestTrue(TEXT("The rocket blast exists"), ARedFactionWeaponParticleFxActor::SpawnImpact(Fixture.World, Shooter, Shooter,
        Fixture.Level, Place, {TEXT("rocket_impact")}, {300.0f}, FVector::UpVector, FVector::DownVector, Error));
    int32 Lit = 0;
    for (int32 Frame = 0; Frame < 6; ++Frame) { Tick(0.03f); Lit = FMath::Max(Lit, Lights->NumLit()); }
    TestTrue(TEXT("An explosion lights its surroundings"), Lit > 0);

    Pipelines->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Tick(0.01f);
    TestEqual(TEXT("The Original look turns the lights off"), Lights->NumLit(), 0);
    TestNull(TEXT("And asks for none"), URedFactionCombatLightSubsystem::Find(Shooter));
    return true;
}
#endif
