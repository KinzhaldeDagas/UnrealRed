#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionRealLevelTestFixture.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBomb.h"
#include "Components/CapsuleComponent.h"
#include "RedFactionCampaign.h"
#include "RedFactionCreatureActor.h"
#include "RedFactionLevelBoltActor.h"
#include "RedFactionUnrealPose.h"
#include "RedFactionVehicleActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionCampaignSaveTest, "UnrealRed.Campaign.SaveAndLoad",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionCampaignSaveTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    const FString Before = URedFactionCampaignSubsystem::Folder;
    URedFactionCampaignSubsystem::Folder = FPaths::ProjectSavedDir() / TEXT("Automation/CampaignTest");
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Automation/CampaignTest")), false, true);
        URedFactionCampaignSubsystem::Folder = Before;
    };
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l1s1.rfl"), Error)) { AddError(Error); return false; }
    auto* Campaign = Fixture.Instance->GetSubsystem<URedFactionCampaignSubsystem>();
    if (!TestNotNull(TEXT("There is a campaign"), Campaign)) return false;
    TestTrue(TEXT("Nothing is scaled outside a campaign"),
        URedFactionCampaignSubsystem::ScaleDamage(Fixture.World, 10.0f, true, false) == 10.0f);
    Campaign->Begin();
    Campaign->SetDifficulty(0);
    const float Easy = URedFactionCampaignSubsystem::ScaleDamage(Fixture.World, 10.0f, true, false);
    Campaign->SetDifficulty(3);
    const float Impossible = URedFactionCampaignSubsystem::ScaleDamage(Fixture.World, 10.0f, true, false);
    TestTrue(TEXT("Impossible hurts more than easy"), Impossible > Easy && Easy > 0.0f);

    // Someone is hurt and has moved; the level must bring both back.
    if (!TestTrue(TEXT("The level has characters"), Fixture.Bound.Num() > 1)) return false;
    ARedFactionBrowserCharacter* Miner = Fixture.Bound[0].Character;
    FRedFactionLevelMemory Memory;
    if (!TestTrue(TEXT("The level is remembered"), Fixture.Level->CaptureLevelMemory(Memory))) return false;
    TestTrue(TEXT("Characters are in it"), Memory.Entities.Num() > 1);
    FRedFactionEntityMemory* Kept = Memory.Entities.FindByPredicate(
        [&Fixture](const FRedFactionEntityMemory& Entity) { return Entity.Uid == Fixture.Bound[0].EntityUid; });
    if (!TestNotNull(TEXT("The first one is in it"), Kept)) return false;
    Kept->Life = 7.0f;
    Kept->Location += FVector(30.0, 0.0, 0.0);
    const FVector Expected = Kept->Location;
    Campaign->Remember(MoveTemp(Memory));

    FRedFactionPlayerMemory Player;
    Player.Life = 42.0f;
    Player.Equipped = TEXT("12mm handgun");
    Campaign->AddPlayedSeconds(75.0);
    TestTrue(TEXT("The game is saved"), Campaign->Save(TEXT("test"), TEXT("The mine"), TEXT("l1s1.rfl"), Player, Error));
    if (!Error.IsEmpty()) AddError(Error);
    const TArray<FRedFactionSaveLine> Lines = Campaign->List();
    TestTrue(TEXT("The list shows it"), Lines.Num() == 1 && Lines[0].Name == TEXT("The mine") && Lines[0].PlayedSeconds >= 75.0);
    Campaign->End();
    Campaign->SetDifficulty(1);
    if (!TestTrue(TEXT("It loads"), Campaign->Load(TEXT("test"), Error))) { AddError(Error); return false; }
    TestTrue(TEXT("Player and difficulty are back"), Campaign->GetRunning()->Player.Life == 42.0f && Campaign->GetRunning()->Difficulty == 3);
    FRedFactionLevelMemory* Loaded = Campaign->FindLevel(TEXT("L1S1.RFL"));
    if (!TestNotNull(TEXT("The level is found whatever its case"), Loaded)) return false;
    TestTrue(TEXT("The level takes it back"), Fixture.Level->RestoreLevelMemory(*Loaded, Error));
    if (!Error.IsEmpty()) AddError(Error);
    TestTrue(TEXT("Still hurt"), FMath::IsNearlyEqual(Miner->GetLifePoints(), 7.0f, 0.1f));
    TestTrue(TEXT("Stands where it stood"), FVector::Dist2D(Miner->GetActorLocation(), Expected) < 5.0);
    TestTrue(TEXT("It can be deleted"), Campaign->Delete(TEXT("test")) && Campaign->List().IsEmpty());
    TestFalse(TEXT("A game that is gone does not load"), Campaign->Load(TEXT("test"), Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLevelEffectsTest, "UnrealRed.Campaign.LevelEffects",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLevelEffectsTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l7s1.rfl"), Error, false)) { AddError(Error); return false; }
    const FRedFactionLevelGeometry& Level = Fixture.Level->ImportedLevel;
    TestFalse(TEXT("Every emitter was read"), Level.bHasUnownedParticleOrBoltEmitters);
    TestTrue(TEXT("The level has bolts"), Level.Effects.Bolts.Num() > 0);
    if (!TestTrue(TEXT("Its cutscene is there"), Level.Effects.Cutscenes.Num() == 1 && Level.Effects.Cutscenes[0].Uid == 5495)) return false;
    const FRedFactionLevelEvent* Event = Level.Events.FindByPredicate(
        [](const FRedFactionLevelEvent& Record) { return Record.EventUid == 5495; });
    TestTrue(TEXT("An event of the same number starts it"), Event && Event->Kind == ERedFactionLevelEventKind::Cutscene);
    for (const FRedFactionCutsceneShot& Shot : Level.Effects.Cutscenes[0].Shots)
    {
        TestTrue(TEXT("Each shot has its camera"), Level.Effects.Cameras.ContainsByPredicate(
            [&Shot](const FRedFactionCutsceneCamera& Camera) { return Camera.Uid == Shot.CameraUid; }));
        TestTrue(TEXT("Each shot has a sane length"), Shot.GetSeconds() >= 0.0f && Shot.GetSeconds() < 300.0f);
    }

    FRandomStream Random(7);
    const TArray<FVector> Arc = ARedFactionLevelBoltActor::MakeArc(
        FVector::ZeroVector, FVector(100, 0, 0), FVector(200, 0, 0), FVector(300, 0, 0), 12, 8.0f, Random);
    TestTrue(TEXT("An arc starts and ends where it must"), Arc.Num() >= 12 && Arc[0].IsNearlyZero(0.1) && Arc.Last().Equals(FVector(300, 0, 0), 0.1));

    const FString Table = TEXT("$Name: \"one\"\nEn:\nFirst.\n#end\n$Name: \"two\"\nGr:\nZweite.\n#end\nEn:\nSecond.\nMore.\n#end\n");
    TestEqual(TEXT("The right text is read"), ARedFactionBrowserPlayerController::ReadEndgameText(Table, TEXT("TWO")), FString(TEXT("Second.\nMore.")));
    TestTrue(TEXT("An unknown end has none"), ARedFactionBrowserPlayerController::ReadEndgameText(Table, TEXT("three")).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionUnrealPoseTest, "UnrealRed.Graphics.UnrealPose",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealPoseTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // A pelvis with one bent leg and a toe.
    FRedFactionUnrealPose Pose;
    Pose.Parents = {INDEX_NONE, 0, 1, 2, 3};
    Pose.Order = {0, 1, 2, 3, 4};
    Pose.Hips[0] = 1; Pose.Knees[0] = 2; Pose.Feet[0] = 3;
    const TArray<FTransform> Start = {
        FTransform(FVector(0, 0, 100)), FTransform(FVector(10, 0, 95)), FTransform(FVector(10, -6, 50)),
        FTransform(FVector(10, 0, 8)), FTransform(FVector(10, -12, 2))};
    Pose.Load(Start);
    const double Thigh = FVector::Dist(Start[1].GetLocation(), Start[2].GetLocation());
    const double Shin = FVector::Dist(Start[2].GetLocation(), Start[3].GetLocation());
    TestTrue(TEXT("The leg bends"), Pose.PlantFoot(0, FVector::UpVector, 20.0f, FVector(0, -0.5, 0.866).GetSafeNormal(), 1.0f));
    TestTrue(TEXT("The foot stands on the step"), Pose.Model[3].GetLocation().Equals(FVector(10, 0, 28), 0.5));
    TestTrue(TEXT("Bones keep their length"),
        FMath::IsNearlyEqual(FVector::Dist(Pose.Model[1].GetLocation(), Pose.Model[2].GetLocation()), Thigh, 0.1) &&
        FMath::IsNearlyEqual(FVector::Dist(Pose.Model[2].GetLocation(), Pose.Model[3].GetLocation()), Shin, 0.1));
    TestTrue(TEXT("The knee stays in front"), Pose.Model[2].GetLocation().Y < -6.0);
    TestTrue(TEXT("The hip stays"), Pose.Model[1].GetLocation().Equals(Start[1].GetLocation(), 0.01));
    TestTrue(TEXT("The sole lies on the slope"), Pose.Model[3].GetUnitAxis(EAxis::Z).Equals(FVector(0, -0.5, 0.866), 0.01));
    TestTrue(TEXT("The toe comes along"), FMath::IsNearlyEqual(FVector::Dist(Pose.Model[4].GetLocation(), Pose.Model[3].GetLocation()),
        FVector::Dist(Start[4].GetLocation(), Start[3].GetLocation()), 0.1));
    Pose.Load(Start);
    Pose.Rotate(1, FQuat(FVector::UpVector, UE_HALF_PI));
    TestTrue(TEXT("Turning a bone turns what hangs on it"), Pose.Model[2].GetLocation().Equals(FVector(16, 0, 50), 0.1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionVehicleTest, "UnrealRed.Campaign.Vehicle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionVehicleTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l10s1.rfl"), Error, false)) { AddError(Error); return false; }
    const FRedFactionLevelEntity* Source = Fixture.Level->ImportedLevel.Entities.FindByPredicate(
        [](const FRedFactionLevelEntity& Entity) { return Entity.ClassName.Equals(TEXT("Jeep01"), ESearchCase::IgnoreCase); });
    ARedFactionVehicleActor* Jeep = Source ? Fixture.Level->FindImportedVehicle(Source->EntityUid) : nullptr;
    if (!TestNotNull(TEXT("The jeep of the level stands there"), Jeep)) return false;
    TestTrue(TEXT("It is as in entity.tbl"), Jeep->GetVehicleClass().Move == ERedFactionVehicleMove::Ground &&
        Jeep->GetVehicleClass().Speed == 700.0f && Jeep->GetVehicleClass().EngineSound == TEXT("Jeep_idle.wav"));
    TestTrue(TEXT("It points where the level says"), Jeep->GetFrame().GetUnitAxis(EAxis::X).Equals(
        Source->Orientation.Rotation.Quaternion().GetForwardVector(), 0.01));

    TestFalse(TEXT("It is empty"), Jeep->IsOccupied());
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Player = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Jeep->GetEye() + FVector(0, 0, 50), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("A player"), Player)) return false;
    const float Radius = Player->GetSimpleCollisionRadius(), HalfHeight = Player->GetSimpleCollisionHalfHeight();
    TestTrue(TEXT("They get in"), Player->EnterVehicle(*Jeep) && Jeep->GetRider() == Player && Player->GetSimpleCollisionRadius() > Radius);
    TestFalse(TEXT("Nobody else does"), Player->EnterVehicle(*Jeep));
    const float Life = Player->GetLifePoints(), Hull = Jeep->GetCurrentClutterLife();
    Player->ApplyDecodedWeaponDamage(50.0f, TEXT("explosive"), nullptr, FRedFactionDecodedDamageContext(), Error);
    TestTrue(TEXT("The hull takes the hits"), Player->GetLifePoints() == Life && Jeep->GetCurrentClutterLife() < Hull);
    FRedFactionPlayerMemory Memory;
    Player->CapturePlayerMemory(Memory);
    TestTrue(TEXT("A saved game knows the vehicle"), Memory.Vehicle == TEXT("Jeep01") && Memory.VehicleLife == Jeep->GetCurrentClutterLife());
    TestTrue(TEXT("They get out"), Player->LeaveVehicle(true) && !Jeep->GetRider() && Player->GetSimpleCollisionRadius() == Radius &&
        Player->GetSimpleCollisionHalfHeight() == HalfHeight);

    FRedFactionVehicleWeapon Weapon;
    const FString Table = TEXT("$Name: \"Gun\"\n$Flags: (\"continuous_fire\")\n$Damage: 12 // much\n$Fire Wait: 0.05\n"
        "$Name: \"Rocket\"\n$V3D Filename: \"r.vfx\"\n$Damage: 200\n$Max Ammo: 20 20\n+Crater Radius: 8.0\n");
    TestTrue(TEXT("A gun never runs out"), ARedFactionVehicleActor::ReadWeapon(Table, TEXT("gun"), Weapon) &&
        Weapon.Rounds == -1 && Weapon.Profile.Damage == 12.0f && Weapon.Profile.ImpactMode == ERedFactionWeaponImpactMode::Hitscan);
    TestTrue(TEXT("Rockets are counted"), ARedFactionVehicleActor::ReadWeapon(Table, TEXT("Rocket"), Weapon) &&
        Weapon.Rounds == 20 && Weapon.Profile.ImpactMode == ERedFactionWeaponImpactMode::TimedExplosiveProjectile);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionBombTest, "UnrealRed.Campaign.Bomb",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionBombTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    using EStage = FRedFactionBomb::EStage;
    FRandomStream Random(11);
    TArray<const TCHAR*> Sounds;
    FRedFactionBomb Bomb;
    const auto Right = [&] { Bomb.Press(static_cast<FRedFactionBomb::EArrow>((Bomb.Stage == EStage::First ? Bomb.First : Bomb.Second)[Bomb.Entered]), Sounds); };
    Bomb.Start(3, Random);
    TestTrue(TEXT("The hardest game gives the least time"), Bomb.SecondsLeft < FRedFactionBomb::SecondsFor(0) && Bomb.First.Num() == 4 && Bomb.Second.Num() == 7);
    Right();
    Right();
    TestEqual(TEXT("Right arrows count"), Bomb.Entered, 2);
    Bomb.Press(static_cast<FRedFactionBomb::EArrow>((Bomb.First[2] + 1) % 4), Sounds);
    TestEqual(TEXT("A wrong one starts the row again"), Bomb.Entered, 0);
    for (int32 Index = 0; Index < 4; ++Index) Right();
    TestTrue(TEXT("The door opens"), Bomb.Stage == EStage::Door && !Bomb.TakesInput());
    Bomb.Advance(0.5f, Sounds);
    TestTrue(TEXT("It takes a second"), Bomb.Stage == EStage::Door);
    Bomb.Advance(0.6f, Sounds);
    TestTrue(TEXT("Then the second row is there"), Bomb.Stage == EStage::Second && Bomb.Entered == 0);
    for (int32 Index = 0; Index < 7; ++Index) Right();
    const float Left = Bomb.SecondsLeft;
    Bomb.Advance(100.0f, Sounds);
    TestTrue(TEXT("The clock stops"), Bomb.Stage == EStage::Defused && Bomb.SecondsLeft == Left);
    Bomb.Start(0, Random);
    Bomb.Advance(100.0f, Sounds);
    TestTrue(TEXT("Too late"), Bomb.Stage == EStage::Exploded && !Bomb.TakesInput());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionJeepRideTest, "UnrealRed.Campaign.JeepRide",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionJeepRideTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // L12S1: somebody drives, the player mans the gun.
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l12s1.rfl"), Error, false)) { AddError(Error); return false; }
    ARedFactionVehicleActor* Jeep = Fixture.Level->FindImportedVehicle(7629);
    if (!TestNotNull(TEXT("The jeep stands there"), Jeep)) return false;
    TestTrue(TEXT("It has a gun"), Jeep->HasGunnerSeat());
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Make = [&] { return Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Jeep->GetEye() + FVector(0, 0, 50), FRotator::ZeroRotator, Spawn); };
    ARedFactionBrowserCharacter* Driver = Make();
    ARedFactionBrowserCharacter* Player = Make();
    if (!TestNotNull(TEXT("A driver"), Driver) || !TestNotNull(TEXT("A player"), Player)) return false;
    Jeep->SetDriver(Driver);
    TestTrue(TEXT("With a driver one gets the gun"), Player->EnterVehicle(*Jeep) && Jeep->IsRiderGunner() && Jeep->GetDriver() == Driver);
    FRedFactionMissionOrder Order;
    TestTrue(TEXT("The level has the way"), Fixture.Level->FillImportedWaypoints(TEXT("JEEP_PATH"), TEXT("One way"), Order) && Order.Points.Num() == 34);
    TestTrue(TEXT("The jeep takes it"), Fixture.Level->OrderImportedVehicle(7629, MoveTemp(Order)));
    const FVector Start = Jeep->GetActorLocation();
    for (int32 Frame = 0; Frame < 60; ++Frame) Jeep->FollowOrder(1.0f / 30.0f);
    TestTrue(TEXT("It drives"), FVector::Dist2D(Start, Jeep->GetActorLocation()) > 200.0);
    Jeep->SetDriver(nullptr);
    const FVector Stop = Jeep->GetActorLocation();
    TestTrue(TEXT("Without a driver it stops"), !Jeep->FollowOrder(0.1f) && Jeep->GetActorLocation() == Stop);
    Jeep->SetHeadlamps(true);
    TestTrue(TEXT("Its lamps burn"), Jeep->AreHeadlampsOn());
    TestTrue(TEXT("The player gets out"), Player->LeaveVehicle(true) && !Jeep->GetRider());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionUndercoverTest, "UnrealRed.Campaign.Undercover",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUndercoverTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l8s4.rfl"), Error, false)) { AddError(Error); return false; }
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Player = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Fixture.Level->ImportedLevel.PlayerStart.Position + FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("A player"), Player)) return false;
    if (!Player->HasActorBegunPlay()) Player->DispatchBeginPlay(); // Life and armour start there.
    FRedFactionPlayerMemory Memory;
    Player->WearUndercover(TEXT("parker_suit"), true);
    Player->CapturePlayerMemory(Memory);
    TestEqual(TEXT("A saved game knows the clothes"), Memory.UndercoverClass, FString(TEXT("parker_suit")));
    TestEqual(TEXT("A suit is no armour"), Player->GetArmorPoints(), 0.0f);
    Player->WearUndercover(FString(), true);
    FRedFactionPlayerMemory After;
    Player->CapturePlayerMemory(After);
    TestTrue(TEXT("The own clothes come back"), After.UndercoverClass.IsEmpty());

    Player->SetMissionShield(true);
    const float Life = Player->GetLifePoints();
    Player->ApplyDecodedWeaponDamage(20.0f, TEXT("bullet"), nullptr, FRedFactionDecodedDamageContext(), Error);
    TestTrue(TEXT("The shield takes the hit"), Player->HasMissionShield() && Player->GetLifePoints() == Life);
    Player->SetMissionShield(false);
    TestFalse(TEXT("It goes out"), Player->HasMissionShield());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionCreatureTest, "UnrealRed.Campaign.Creatures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionCreatureTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // L9S4: laser turrets that walk, robots that hover, bats, fish and reepers.
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l9s4.rfl"), Error)) { AddError(Error); return false; }
    int32 Authored = 0, Placed = 0;
    for (const FRedFactionLevelEntity& Entity : Fixture.Level->ImportedLevel.Entities)
    {
        if (!ARedFactionCreatureActor::IsCreatureClass(Entity.ClassName)) continue;
        ++Authored;
        if (Fixture.Level->FindImportedCreature(Entity.EntityUid)) ++Placed;
    }
    TestTrue(TEXT("Every creature of the level is there"), Authored > 20 && Placed == Authored);
    ARedFactionCreatureActor* Meca = Fixture.Level->FindImportedCreature(964);
    ARedFactionCreatureActor* Reeper = Fixture.Level->FindImportedCreature(1197);
    if (!TestNotNull(TEXT("A walking turret"), Meca) || !TestNotNull(TEXT("A reeper"), Reeper)) return false;
    TestTrue(TEXT("They are hostile and stand in their own pose"), Meca->GetFriendliness() == 0 && Reeper->GetFriendliness() == 0 &&
        !Meca->GetShownAnimation().IsEmpty() && !Reeper->GetShownAnimation().IsEmpty());

    FRedFactionLevelMemory Memory;
    TestTrue(TEXT("The level is remembered"), Fixture.Level->CaptureLevelMemory(Memory) && Memory.Creatures.Num() == Authored);
    const float Life = Meca->GetCurrentClutterLife();
    Meca->ApplyDecodedWeaponDamage(20.0f, TEXT("explosive"), nullptr, Meca->GetActorLocation(), Error);
    TestTrue(TEXT("It is hurt"), Meca->GetCurrentClutterLife() < Life && !Meca->IsClutterDestroyed());
    Reeper->ApplyDecodedWeaponDamage(100000.0f, TEXT("explosive"), nullptr, Reeper->GetActorLocation(), Error);
    TestTrue(TEXT("A dead reeper leaves its body"), Reeper->IsClutterDestroyed() && Reeper->LeavesBody() && !Reeper->IsActorBeingDestroyed());
    FRedFactionLevelMemory After;
    Fixture.Level->CaptureLevelMemory(After);
    const FRedFactionVehicleMemory* Body = After.Creatures.FindByPredicate([](const FRedFactionVehicleMemory& Row) { return Row.Uid == 1197; });
    TestTrue(TEXT("A saved game knows the body"), Body && Body->bBody && !Body->bGone);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTurretTest, "UnrealRed.Campaign.Turret",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionTurretTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l3s2.rfl"), Error, false)) { AddError(Error); return false; }
    TestNotNull(TEXT("The automatic turret is there"), Fixture.Level->FindImportedCreature(1994));
    ARedFactionVehicleActor* Turret = Fixture.Level->FindImportedVehicle(935);
    if (!TestNotNull(TEXT("The manned gun is there"), Turret)) return false;
    TestTrue(TEXT("It is a gun on a stand"), Turret->IsTurret() && Turret->GetRounds(false) == -1);
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Player = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Turret->GetStandPlace(90.0f), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("A player"), Player)) return false;
    if (!Player->HasActorBegunPlay()) Player->DispatchBeginPlay();
    const FVector Stand = Turret->GetActorLocation();
    const float Radius = Player->GetCapsuleComponent()->GetUnscaledCapsuleRadius();
    TestTrue(TEXT("The player takes it"), Player->EnterVehicle(*Turret) && Turret->GetRider() == Player);
    TestTrue(TEXT("The player keeps their size"), Player->GetCapsuleComponent()->GetUnscaledCapsuleRadius() == Radius);
    const FRotator Before = Turret->GetFrame().Rotator();
    Turret->AimTurret(FRotator(80.0, Before.Yaw + 60.0, 0.0).Vector(), 10.0f);
    const FRotator Now = Turret->GetFrame().Rotator();
    TestTrue(TEXT("Only the gun looks up, and not to the sky"), FMath::Abs(Now.Pitch) < 0.01 && FMath::Abs(Turret->GetGunPitch() - 25.0f) < 0.01f);
    TestTrue(TEXT("It turns"), FMath::Abs(FRotator::NormalizeAxis(Now.Yaw - Before.Yaw - 60.0)) < 1.0);
    TestTrue(TEXT("It stays where it stands"), Turret->GetActorLocation() == Stand);
    TestTrue(TEXT("The player lets go"), Player->LeaveVehicle(false) && !Turret->GetRider());
    Player->SitInVehicle(nullptr);
    Turret->SetDriver(Player);
    TestTrue(TEXT("Somebody of the level can stand there too"), Turret->GetDriver() == Player && Player->IsSeatedAsCrew() && Player->GetActorEnableCollision());
    Turret->SetDriver(nullptr);
    Turret->ApplyDecodedWeaponDamage(100000.0f, TEXT("explosive"), nullptr, Turret->GetActorLocation(), Error);
    TestFalse(TEXT("The wreck waits for the explosion"), Turret->IsClutterDestroyed());
    // The clock of the explosions has to survive the publishing of the level.
    static_cast<AActor*>(Fixture.Level)->Tick(0.1f);
    TestTrue(TEXT("Its wreck stays"), Turret->IsClutterDestroyed() && !Turret->IsActorBeingDestroyed());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLevelPeopleTest, "UnrealRed.Campaign.LevelPeople",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLevelPeopleTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    int32 Skins = 0, Bodies = 0, Routes = 0, Items = 0;
    for (const TCHAR* LevelFile : {TEXT("l5s2.rfl"), TEXT("l11s2.rfl")})
    {
        FRedFactionRealLevelFixture Fixture;
        FString Error;
        if (!Fixture.Initialize(LevelFile, Error)) { AddError(Error); return false; }
        for (const FRedFactionLevelEntity& Entity : Fixture.Level->ImportedLevel.Entities)
        {
            const FString Name = FString::Printf(TEXT("%s %lld"), LevelFile, static_cast<long long>(Entity.EntityUid));
            auto* Character = Fixture.Level->ResolveRuntimeCharacterForImportedEntity(Entity.EntityUid);
            if (ARedFactionImportedLevelActor::IsAuthoredBody(Entity))
            {
                auto* Body = Fixture.Level->FindPlacedBody(Entity.EntityUid);
                if (!TestNotNull(*(Name + TEXT(" lies there")), Body)) continue;
                TestTrue(*(Name + TEXT(" is dead and stays")), Body->IsPlacedByLevel() && Body->IsCombatDead());
                TestNull(*(Name + TEXT(" does not walk about as well")), Character);
                TestEqual(*(Name + TEXT(" wears its skin")), Body->GetAuthoredSkin(), Entity.SkinName);
                ++Bodies;
                continue;
            }
            if (!Character) continue;
            if (!Entity.SkinName.IsEmpty())
            {
                TestEqual(*(Name + TEXT(" wears its skin")), Character->GetAuthoredSkin(), Entity.SkinName);
                ++Skins;
            }
            if (Entity.RawAIModeOption == 2 && !Entity.WaypointListName.IsEmpty())
            {
                TestTrue(*(Name + TEXT(" has its route")), Character->GetMissionOrder().IsActive());
                TestEqual(*(Name + TEXT(" keeps the pace of the level")), Character->GetMissionOrder().bRun, Entity.bRunsWaypoints);
                ++Routes;
            }
            TArray<UProceduralMeshComponent*> Meshes;
            Character->GetComponents(Meshes);
            for (const UProceduralMeshComponent* Mesh : Meshes)
                if (Mesh->GetName().StartsWith(TEXT("HandItem")) && Mesh->GetNumSections() > 0) ++Items;
        }
    }
    TestTrue(TEXT("Skins, bodies and routes were seen"), Skins > 10 && Bodies >= 2 && Routes >= 4);
    TestTrue(TEXT("Both nurses hold something"), Items >= 2);
    return true;
}
#endif
