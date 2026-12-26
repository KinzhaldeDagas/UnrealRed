#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NavigationSystemBase.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionAIController.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionSecurityMonitorComponent.h"
#include "RedFactionSecurityCameraActor.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "RedFactionWeaponPickupActor.h"

using EKind = ERedFactionLevelEventKind;

// A retail level with its own characters, clutter and items, plus a local player.
class FRedFactionMissionEffectsFixture
{
public:
    FRedFactionRealLevelFixture Real;
    ARedFactionBrowserCharacter* Player = nullptr;
    APlayerController* PlayerController = nullptr;
    int64 NextUid = 9000001;

    bool Initialize(const TCHAR* LevelFile, FString& Error)
    {
        if (!Real.Initialize(LevelFile, Error)) return false;
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const FVector Start = Real.Bound.IsEmpty() ? FVector::ZeroVector : Real.Bound[0].Character->GetActorLocation();
        Player = Real.World->SpawnActor<ARedFactionBrowserCharacter>(Start + FVector(0, 0, 20), FRotator::ZeroRotator, Spawn);
        PlayerController = Real.World->SpawnActor<APlayerController>();
        auto* Local = NewObject<ULocalPlayer>(GEngine);
        Real.Instance->AddLocalPlayer(Local, FPlatformUserId::CreateFromInternalId(0));
        if (!Player || !PlayerController) { Error = TEXT("No fixture player."); return false; }
        PlayerController->SetPlayer(Local);
        PlayerController->Possess(Player);
        if (!Player->HasActorBegunPlay()) Player->DispatchBeginPlay();
        Player->bLifeInitialized = Player->bArmorInitialized = true;
        Player->MaximumLife = Player->CurrentLife = 100;
        Player->MaximumArmor = 100;
        Player->CurrentArmor = 0;
        if (UGameplayStatics::GetPlayerCharacter(Real.Level, 0) != Player) { Error = TEXT("The player is not the local player."); return false; }
        return true;
    }

    ARedFactionImportedLevelActor* Level() const { return Real.Level; }
    // The returned reference lasts until the next Add.
    FRedFactionLevelEvent& Add(const EKind Kind, const TArray<int64>& Targets = {})
    {
        FRedFactionLevelEvent& Event = Real.AddEvent(NextUid++, Kind, TEXT("Fixture"));
        Event.TargetUids = Targets;
        return Event;
    }
    int64 LastUid() const { return NextUid - 1; }
    bool Forward(const int64 Uid) { return Level()->ActivateImportedMissionEvent(Uid); }
    bool Apply(const int64 Uid, const bool bForward)
    {
        const FRedFactionLevelEvent Event = Real.Event(Uid);
        return Level()->ApplyImportedMissionEffect(Event, bForward);
    }
    void Update(const float Seconds) { Level()->UpdateImportedMissionEffects(Seconds); }
    int32 SharedGoal(const TCHAR* Name)
    {
        return Real.Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>()->SharedMissionGoals.FindRef(Name);
    }
    int32 Goal(const TCHAR* Name) const { return Level()->MissionGoals.FindRef(Name); }
    UAudioComponent* Voice(const int64 Uid) const
    {
        const auto* Entry = Level()->MissionVoicesByEventUid.Find(Uid);
        return Entry ? Entry->Component.Get() : nullptr;
    }
    UAudioComponent* Music() const { return Level()->MissionMusic.Get(); }
    static void Move(ARedFactionBrowserCharacter* Character, const float Seconds) { Character->UpdatePreviewEnemyMovement(Seconds); }
    static void MakeWalker(ARedFactionBrowserCharacter* Body, const ERedFactionAIPipeline Pipeline)
    {
        Body->SetWeaponMultiplayerRules(true);
        Body->bPreviewEnemy = true;
        Body->AIPipeline = Pipeline;
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100;
        Body->CurrentArmor = 0;
        Body->PreviewEnemyDesiredMoveSpeed = 450;
        Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
        Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        Body->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
    }
    static bool Arm(ARedFactionBrowserCharacter* Body, const TCHAR* Weapon, FString& Error)
    {
        if (!Body->AcquireWeaponInternal(Weapon, FString(), FString(), 200, false, false, Error)) return false;
        Body->EquippedWeaponIndex = Body->FindOwnedWeaponIndexByName(Weapon);
        Body->EquippedWeaponName = Weapon;
        return Body->EquippedWeaponIndex != INDEX_NONE;
    }
    void Reset() { Level()->ResetImportedMissionEffects(); }
    void RemoveDead()
    {
        Level()->DrainImportedEntityCommonObjectRemovals(0.1f);
        Level()->UpdateImportedWhenDeadEvents();
    }
    void PlaceCameras() { Level()->SpawnImportedSecurityCameras(); }
    void Hide(const int64 Uid, const bool bHidden) { Level()->SetImportedCommonInactive(Uid, bHidden); }
    bool InvulnerableTo(ARedFactionBrowserCharacter* Character) const { return Character->IsMissionDamageProtected(); }
    static float& Life(ARedFactionBrowserCharacter* Character) { return Character->CurrentLife; }
    static float& Armor(ARedFactionBrowserCharacter* Character) { return Character->CurrentArmor; }
    static float MaximumLife(ARedFactionBrowserCharacter* Character) { return Character->MaximumLife; }
    static int32 WeaponCount(ARedFactionBrowserCharacter* Character) { return Character->OwnedWeapons.Num(); }
    static FQuat Shake(ARedFactionBrowserCharacter* Character, const double Now) { return Character->SampleMissionCameraShake(Now); }
    static bool Step(ARedFactionBrowserCharacter* Character, const float Seconds, FRedFactionMissionOrderStep& Out)
    { return Character->UpdateMissionOrder(Seconds, Out); }
    static APawn* CombatTarget(ARedFactionBrowserCharacter* Character) { return Character->PreviewEnemyCombatTargetPawn.Get(); }
    const TArray<TObjectPtr<ARedFactionImportedMeshActor>>& Clutter() const { return Level()->SpawnedClutterActors; }
    const TArray<TObjectPtr<ARedFactionWeaponPickupActor>>& Pickups() const { return Level()->SpawnedWeaponPickups; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionEffectsWorldTest,
    "UnrealRed.Mission.Effects.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionEffectsWorldTest::RunTest(const FString&)
{
    FRedFactionMissionEffectsFixture F;
    FString Error;
    if (!TestTrue(TEXT("Retail level and player"), F.Initialize(TEXT("l1s1.rfl"), Error))) { AddError(Error); return false; }
    auto* Level = F.Level();
    auto* Player = F.Player;
    if (!TestTrue(TEXT("Three usable characters"), F.Real.Bound.Num() >= 3)) return false;
    const auto& Victim = F.Real.Bound[0];
    const auto& Second = F.Real.Bound[1];
    using X = FRedFactionMissionEffectsFixture;

    // Every type is accepted by the dispatcher and passes the signal on. The
    // goal at the end counts the arrivals.
    F.Add(EKind::GoalCreate).ScriptName = TEXT("Chain");
    const int64 CreateChain = F.LastUid();
    F.Add(EKind::GoalSet).RawStringParameter0 = TEXT("chain");
    const int64 CountChain = F.LastUid();
    TestTrue(TEXT("Goal_Create activates"), F.Forward(CreateChain));
    int32 Expected = 0;
    for (uint8 Raw = uint8(EKind::PlaySound); Raw <= uint8(EKind::ForceMonitorUpdate); ++Raw)
    {
        const EKind Kind = EKind(Raw);
        if (Kind == EKind::EnableNavpoint || Kind == EKind::GoalCreate || Kind == EKind::GoalSet || Kind == EKind::SetGravity ||
            Kind == EKind::TeleportPlayer || Kind == EKind::BlackOutPlayer || Kind == EKind::StripPlayerWeapons ||
            Kind == EKind::Explode || Kind == EKind::ContinuousDamage) continue; // Checked one by one below.
        F.Add(Kind, {CountChain});
        TestTrue(FString::Printf(TEXT("Type %d activates"), Raw), F.Forward(F.LastUid()));
        ++Expected;
        TestEqual(FString::Printf(TEXT("Type %d passes the signal on"), Raw), F.Goal(TEXT("chain")), Expected);
    }

    // Goals.
    TestTrue(TEXT("Goal_Set counts down in reverse"), F.Apply(CountChain, false) && F.Goal(TEXT("chain")) == Expected - 1);
    auto& Check = F.Add(EKind::GoalCheck, {CountChain});
    Check.RawStringParameter0 = TEXT("CHAIN"); Check.RawState = Expected;
    const int64 CheckUid = F.LastUid();
    F.Forward(CheckUid);
    TestEqual(TEXT("A goal below its threshold holds the signal"), F.Goal(TEXT("chain")), Expected - 1);
    F.Apply(CountChain, true);
    F.Forward(CheckUid);
    TestEqual(TEXT("A reached goal passes it on"), F.Goal(TEXT("chain")), Expected + 1);
    auto& SharedGoal = F.Add(EKind::GoalCreate);
    SharedGoal.ScriptName = TEXT("Kept"); SharedGoal.RawBooleanParameter0 = 1; SharedGoal.RawIntegerParameter1 = 4;
    const int64 SharedUid = F.LastUid();
    F.Apply(SharedUid, true);
    F.Add(EKind::GoalSet).RawStringParameter0 = TEXT("kept");
    F.Apply(F.LastUid(), true);
    F.Apply(SharedUid, true);
    TestEqual(TEXT("A shared goal keeps its count when it is created again"), F.SharedGoal(TEXT("kept")), 5);

    // Damage, slaying, healing.
    X::Life(Victim.Character) = X::MaximumLife(Victim.Character);
    const float VictimLife = X::Life(Victim.Character);
    F.Add(EKind::Heal, {Victim.EntityUid}).RawState = -10;
    F.Apply(F.LastUid(), true);
    TestEqual(TEXT("A negative Heal takes life"), X::Life(Victim.Character), VictimLife - 10.0f);
    TestEqual(TEXT("It leaves the player alone"), X::Life(Player), 100.0f);
    auto& HealAll = F.Add(EKind::Heal, {Victim.EntityUid});
    HealAll.RawState = 1000; HealAll.RawBooleanParameter0 = 1;
    X::Life(Player) = 40;
    F.Apply(F.LastUid(), true);
    TestEqual(TEXT("Heal stops at the maximum"), X::Life(Victim.Character), VictimLife);
    TestEqual(TEXT("Its flag also heals the player"), X::Life(Player), 100.0f);
    auto& Armor = F.Add(EKind::Armor);
    Armor.RawState = 35; Armor.RawBooleanParameter0 = 1;
    F.Apply(F.LastUid(), true);
    TestEqual(TEXT("Armor event"), X::Armor(Player), 35.0f);
    X::Armor(Player) = 0;
    auto& Hurt = F.Add(EKind::ContinuousDamage, {Victim.EntityUid});
    Hurt.RawState = 60; Hurt.RawIntegerParameter1 = 4;
    const int64 HurtUid = F.LastUid();
    X::Armor(Victim.Character) = 0; // It would absorb the damage first.
    F.Real.World->DeltaTimeSeconds = 0.1f;
    F.Apply(HurtUid, true);
    TestTrue(TEXT("Continuous damage takes life by the second"), X::Life(Victim.Character) < VictimLife &&
        X::Life(Victim.Character) > VictimLife - 60.0f);
    TestFalse(TEXT("Without a fatal result"), Victim.Character->IsCombatDead());

    // Slay_Object reaches a protected character.
    Second.Character->SetMissionDamageProtected(true);
    F.Add(EKind::SlayObject, {Second.EntityUid});
    TestTrue(TEXT("Slay_Object activates"), F.Forward(F.LastUid()));
    TestTrue(TEXT("Slay_Object kills through protection"), Second.Character->IsCombatDead());
    ARedFactionImportedMeshActor* Breakable = nullptr;
    for (const auto& Item : F.Clutter())
        if (Item && Item->GetCurrentClutterLife() > 0 && !Item->IsClutterDestroyed()) { Breakable = Item; break; }
    if (TestNotNull(TEXT("A breakable object"), Breakable))
    {
        F.Add(EKind::SlayObject, {Breakable->GetSourceClutterUid()});
        TWeakObjectPtr<ARedFactionImportedMeshActor> Weak = Breakable;
        F.Forward(F.LastUid());
        TestTrue(TEXT("Slay_Object destroys clutter"), !Weak.IsValid() || Weak->IsClutterDestroyed());
    }

    // Monitors.
    auto& LifeLow = F.Add(EKind::WhenLifeReaches, {Victim.EntityUid, CountChain});
    LifeLow.RawState = 20;
    F.Add(EKind::WhenHit, {Victim.EntityUid, CountChain});
    X::Life(Victim.Character) = 50;
    F.Update(0.01f);
    int32 Count = F.Goal(TEXT("chain"));
    F.Update(0.01f);
    TestEqual(TEXT("Nothing fires without a change"), F.Goal(TEXT("chain")), Count);
    X::Life(Victim.Character) = 45;
    F.Update(0.01f);
    TestEqual(TEXT("When_Hit fires"), F.Goal(TEXT("chain")), Count + 1);
    X::Life(Victim.Character) = 10;
    F.Update(0.01f);
    TestEqual(TEXT("When_Hit fires again and When_Life_Reaches once"), F.Goal(TEXT("chain")), Count + 3);
    F.Update(0.01f);
    TestEqual(TEXT("When_Life_Reaches does not repeat"), F.Goal(TEXT("chain")), Count + 3);

    auto& Timer = F.Add(EKind::CyclicTimer, {CountChain});
    Timer.RawFloatParameter0 = 0.5f; Timer.RawState = 3;
    const int64 TimerUid = F.LastUid();
    F.Apply(TimerUid, true);
    Count = F.Goal(TEXT("chain"));
    F.Update(0.01f);
    TestEqual(TEXT("The timer fires at once"), F.Goal(TEXT("chain")), Count + 1);
    F.Update(0.3f);
    TestEqual(TEXT("Then waits"), F.Goal(TEXT("chain")), Count + 1);
    for (int32 I = 0; I < 6; ++I) F.Update(0.5f);
    TestEqual(TEXT("And stops at its limit"), F.Goal(TEXT("chain")), Count + 3);

    auto* State = F.Real.World->SpawnActor<ARedFactionMultiplayerGameState>();
    F.Real.World->SetGameState(State);
    F.Add(EKind::WhenCountdownReaches, {CountChain}).RawState = 30;
    F.Add(EKind::WhenCountdownOver, {CountChain});
    Count = F.Goal(TEXT("chain"));
    TestTrue(TEXT("Countdown starts"), State->StartRetailMissionCountdown(40));
    F.Update(0.01f);
    TestEqual(TEXT("40 seconds is above the mark"), F.Goal(TEXT("chain")), Count);
    State->StartRetailMissionCountdown(20);
    F.Update(0.01f);
    TestEqual(TEXT("When_Countdown_Reaches fires"), F.Goal(TEXT("chain")), Count + 1);
    State->ClearRetailMissionCountdown();
    F.Update(0.01f);
    TestEqual(TEXT("Ending the countdown early is not its end"), F.Goal(TEXT("chain")), Count + 1);
    State->StartRetailMissionCountdown(0.05f);
    F.Update(0.01f);
    F.Real.World->TimeSeconds += 0.1;
    F.Update(0.1f);
    // The pass over all types above left a second event of this kind.
    TestEqual(TEXT("When_Countdown_Over fires when time runs out"), F.Goal(TEXT("chain")), Count + 3);

    // Items and weapons.
    F.Add(EKind::GiveItemToPlayer).RawStringParameter0 = TEXT("Shotgun");
    F.Apply(F.LastUid(), true);
    TestTrue(TEXT("Give_Item_To_Player gives a weapon"), X::WeaponCount(Player) > 0);
    F.Add(EKind::GiveItemToPlayer).RawStringParameter0 = TEXT("Miner Envirosuit");
    F.Apply(F.LastUid(), true);
    TestEqual(TEXT("The envirosuit fills the armor"), X::Armor(Player), 100.0f);
    F.Add(EKind::StripPlayerWeapons);
    F.Apply(F.LastUid(), true);
    TestEqual(TEXT("Strip_Player_Weapons takes every weapon"), X::WeaponCount(Player), 0);
    if (TestTrue(TEXT("The level has items"), !F.Pickups().IsEmpty()))
    {
        ARedFactionWeaponPickupActor* Pickup = F.Pickups()[0];
        F.Add(EKind::ItemPickupState, {Pickup->GetSourceItemUid()});
        F.Apply(F.LastUid(), false);
        TestFalse(TEXT("Item_Pickup_State blocks an item"),
            Pickup->IsMoverPickupEnabled());
        F.Apply(F.LastUid(), true);
        TestTrue(TEXT("And allows it again"), Pickup->IsMoverPickupEnabled());
    }

    // View, gravity, teleport.
    auto& ShakeEvent = F.Add(EKind::ShakePlayer);
    ShakeEvent.RawFloatParameter0 = 5; ShakeEvent.RawFloatParameter1 = 2;
    F.Apply(F.LastUid(), true);
    const double Now = F.Real.World->GetTimeSeconds();
    const float Angle = X::Shake(Player, Now).GetAngle();
    TestTrue(TEXT("The view shakes inside its cone"), Angle > 0.0f && Angle <= FMath::Acos(0.95f) + 0.001f);
    TestTrue(TEXT("The shake ends"), X::Shake(Player, Now + 3).IsIdentity());
    F.Add(EKind::BlackOutPlayer);
    F.Apply(F.LastUid(), true);
    TestTrue(TEXT("Black_Out_Player fades"), F.PlayerController->PlayerCameraManager &&
        F.PlayerController->PlayerCameraManager->bEnableFading);
    const float Gravity = F.Real.World->GetGravityZ();
    F.Add(EKind::SetGravity).RawFloatParameter0 = 3;
    F.Apply(F.LastUid(), true);
    TestEqual(TEXT("Set_Gravity"), F.Real.World->GetGravityZ(), -300.0f);
    F.Reset();
    TestEqual(TEXT("The next level has its own gravity"), F.Real.World->GetGravityZ(), Gravity);
    auto& Teleport = F.Add(EKind::TeleportPlayer);
    Teleport.Position = Victim.Character->GetActorLocation() + FVector(0, 0, 60);
    Teleport.bHasOrientationTail = true; Teleport.Orientation.Rotation = FRotator(0, 90, 0);
    const FVector Destination = Teleport.Position;
    Player->SetActorLocation(Destination + FVector(3000, 0, 0));
    F.Apply(F.LastUid(), true);
    TestTrue(TEXT("Teleport_Player"), FVector::Dist2D(Player->GetActorLocation(), Destination) < 5.0f);
    TestEqual(TEXT("With its facing"), FRotator::NormalizeAxis(F.PlayerController->GetControlRotation().Yaw), 90.0);

    // Navigation points.
    if (TestTrue(TEXT("The level has navigation points"), !Level->ImportedLevel.NavigationPoints.IsEmpty()))
    {
        const float Radius = Level->ImportedLevel.NavigationPoints[0].RawFloatAfterPosition;
        F.Add(EKind::EnableNavpoint, {Level->ImportedLevel.NavigationPoints[0].PointUid});
        TestFalse(TEXT("Enable_Navpoint does not forward"), F.Apply(F.LastUid(), false));
        TestEqual(TEXT("Reverse closes the point"), Level->ImportedLevel.NavigationPoints[0].RawFloatAfterPosition, 0.0f);
        F.Apply(F.LastUid(), true);
        TestEqual(TEXT("Forward opens it"), Level->ImportedLevel.NavigationPoints[0].RawFloatAfterPosition, Radius);
    }

    // An explosion hurts whoever stands near it.
    X::Life(Player) = 100; X::Armor(Player) = 0;
    auto& Explode = F.Add(EKind::Explode, {CountChain});
    Explode.Position = Player->GetActorLocation() + FVector(100, 0, 0);
    Explode.RawFloatParameter0 = 5; Explode.RawFloatParameter1 = 4;
    TestTrue(TEXT("Explode activates"), F.Forward(F.LastUid()));
    TestTrue(TEXT("Explode hurts the player"), X::Life(Player) < 100.0f);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionEffectsSoundTest,
    "UnrealRed.Mission.Effects.Sound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionEffectsSoundTest::RunTest(const FString&)
{
    FRedFactionMissionEffectsFixture F;
    FString Error;
    if (!TestTrue(TEXT("Retail level and player"), F.Initialize(TEXT("l1s1.rfl"), Error))) { AddError(Error); return false; }
    // Every sound that this retail level plays exists in the installation.
    int32 Sounds = 0;
    const int32 AuthoredCount = F.Level()->ImportedLevel.Events.Num();
    for (int32 Index = 0; Index < AuthoredCount; ++Index)
    {
        const FRedFactionLevelEvent Event = F.Level()->ImportedLevel.Events[Index];
        if ((Event.Kind != EKind::PlaySound && Event.Kind != EKind::MusicStart) || Event.RawStringParameter0.IsEmpty()) continue;
        // The installation has no such file. The original stays silent, too.
        if (Event.RawStringParameter0.Equals(TEXT("Hit_Rock.wav"), ESearchCase::IgnoreCase)) continue;
        ++Sounds;
        F.Apply(Event.EventUid, true);
        TestNotNull(FString::Printf(TEXT("%s has a voice"), *Event.RawStringParameter0),
            Event.Kind == EKind::MusicStart ? F.Music() : F.Voice(Event.EventUid));
    }
    AddInfo(FString::Printf(TEXT("%d authored sounds"), Sounds));
    TestTrue(TEXT("The retail level plays sounds by event"), Sounds > 0);
    const FRedFactionLevelEvent* Authored = F.Level()->ImportedLevel.Events.FindByPredicate(
        [](const auto& Event) { return Event.Kind == EKind::PlaySound && !Event.RawStringParameter0.IsEmpty(); });
    if (!TestNotNull(TEXT("A Play_Sound event"), Authored)) return false;
    const FString File = Authored->RawStringParameter0;
    auto& Timed = F.Add(EKind::PlaySound);
    Timed.RawStringParameter0 = File; Timed.RawFloatParameter1 = 1.0f; Timed.RawFloatParameter0 = 10.0f;
    const int64 TimedUid = F.LastUid();
    F.Apply(TimedUid, true);
    TWeakObjectPtr<UAudioComponent> First = F.Voice(TimedUid);
    TestTrue(TEXT("A sound with a distance is placed in the world"), First.IsValid() && First->bAllowSpatialization);
    F.Update(0.5f);
    TestTrue(TEXT("It plays for its duration"), F.Voice(TimedUid) == First.Get() && First.IsValid());
    F.Update(0.6f);
    TestNull(TEXT("Then it stops"), F.Voice(TimedUid));
    auto& Song = F.Add(EKind::MusicStart);
    Song.RawStringParameter0 = File;
    F.Apply(F.LastUid(), true);
    TestNotNull(TEXT("Music_Start plays"), F.Music());
    TestTrue(TEXT("Music is not placed in the world"), F.Music() && !F.Music()->bAllowSpatialization);
    F.Add(EKind::MusicStop);
    F.Apply(F.LastUid(), true);
    TestNull(TEXT("Music_Stop ends it"), F.Music());
    F.Reset();
    TestNull(TEXT("A reset keeps no voices"), F.Voice(Authored->EventUid));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionEffectsOrdersTest,
    "UnrealRed.Mission.Effects.Orders", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionEffectsOrdersTest::RunTest(const FString&)
{
    FRedFactionMissionEffectsFixture F;
    FString Error;
    if (!TestTrue(TEXT("Retail level and player"), F.Initialize(TEXT("l1s1.rfl"), Error))) { AddError(Error); return false; }
    using X = FRedFactionMissionEffectsFixture;
    if (!TestTrue(TEXT("Three usable characters"), F.Real.Bound.Num() >= 3)) return false;
    const auto& Npc = F.Real.Bound[0];
    const auto& Foe = F.Real.Bound[1];
    FRedFactionMissionOrderStep Step;

    // Paths through the points of an authored list.
    const auto Visit = [&](const TCHAR* Method, const int32 Moves)
    {
        TArray<int32> Order;
        FRedFactionMissionOrder Path;
        Path.Kind = ERedFactionMissionOrder::Waypoints;
        Path.Method = FCString::Strcmp(Method, TEXT("Loop")) == 0 ? ERedFactionWaypointMethod::Loop
            : FCString::Strcmp(Method, TEXT("Ping Pong")) == 0 ? ERedFactionWaypointMethod::PingPong
            : ERedFactionWaypointMethod::OneWay;
        Path.Points = {FVector(0), FVector(1000, 0, 0), FVector(2000, 0, 0)};
        for (int32 I = 0; I < Moves && Path.IsActive(); ++I) { Order.Add(Path.PointIndex); Path.SelectNextPoint(); }
        return FString::JoinBy(Order, TEXT(""), [](const int32 I) { return FString::FromInt(I); });
    };
    TestEqual(TEXT("One way"), Visit(TEXT("One way"), 9), TEXT("012"));
    TestEqual(TEXT("Loop"), Visit(TEXT("Loop"), 7), TEXT("0120120"));
    TestEqual(TEXT("Ping Pong"), Visit(TEXT("Ping Pong"), 7), TEXT("0121012"));

    // An authored path. Its own walker, the injured miner, has a scripted
    // animation that this build does not spawn, so another character walks it.
    const FRedFactionLevelEvent* Authored = F.Level()->ImportedLevel.Events.FindByPredicate(
        [](const auto& Event) { return Event.Kind == EKind::FollowWaypoints; });
    if (!TestNotNull(TEXT("The level has an authored path"), Authored)) return false;
    const FString ListName = Authored->RawStringParameter0;
    auto& Follow = F.Add(EKind::FollowWaypoints, {Npc.EntityUid});
    Follow.RawStringParameter0 = ListName; Follow.RawBooleanParameter1 = 1;
    TestTrue(TEXT("Follow_Waypoints activates"), F.Forward(F.LastUid()));
    TestTrue(TEXT("The character follows the authored list"), Npc.Character->GetMissionOrder().Kind == ERedFactionMissionOrder::Waypoints &&
        Npc.Character->GetMissionOrder().Points.Num() > 0 && Npc.Character->GetMissionOrder().bRun);
    F.Add(EKind::FollowWaypoints, {Npc.EntityUid}).RawStringParameter0 = TEXT("no such list");
    Npc.Character->ClearMissionOrder();
    F.Apply(F.LastUid(), true);
    TestFalse(TEXT("An unknown list changes nothing"), Npc.Character->GetMissionOrder().IsActive());

    F.Add(EKind::GotoPlayer, {Npc.EntityUid}).RawBooleanParameter0 = 1;
    const int64 GotoUid = F.LastUid();
    F.Player->SetActorLocation(Npc.Character->GetActorLocation() + FVector(2000, 0, 0));
    F.Apply(GotoUid, true);
    TestTrue(TEXT("Goto_Player moves"), X::Step(Npc.Character, 0.1f, Step) && Step.bMove && Step.bRun);
    TestTrue(TEXT("To the player"), Step.Destination.Equals(F.Player->GetActorLocation(), 1.0f));
    F.Player->SetActorLocation(Npc.Character->GetActorLocation() + FVector(150, 0, 0));
    TestFalse(TEXT("Beside the player it ends"), X::Step(Npc.Character, 0.1f, Step) || Npc.Character->GetMissionOrder().IsActive());

    auto& Look = F.Add(EKind::LookAt, {Npc.EntityUid});
    Look.RawState = -999;
    F.Apply(F.LastUid(), true);
    TestTrue(TEXT("Look_At faces the player and stays"), X::Step(Npc.Character, 0.1f, Step) && !Step.bMove && !Step.bShoot &&
        Step.LookPoint.Equals(F.Player->GetActorLocation(), 1.0f));
    F.Apply(F.LastUid(), false);
    TestFalse(TEXT("Its reverse ends it"), Npc.Character->GetMissionOrder().IsActive());
    F.Add(EKind::ShootAt, {Npc.EntityUid}).Position = FVector(100, 200, 300);
    F.Apply(F.LastUid(), true);
    TestTrue(TEXT("Shoot_At fires at the event"), X::Step(Npc.Character, 0.1f, Step) && Step.bShoot &&
        Step.LookPoint.Equals(FVector(100, 200, 300), 0.1f));
    F.Apply(F.LastUid(), false);

    auto& Attack = F.Add(EKind::Attack, {Foe.EntityUid});
    Attack.RawState = Npc.EntityUid;
    const int64 AttackUid = F.LastUid();
    F.Apply(AttackUid, true);
    TestTrue(TEXT("Attack names its victim"), Npc.Character->GetMissionOrder().Kind == ERedFactionMissionOrder::Attack &&
        Npc.Character->GetMissionOrder().Target == Foe.Character);
    F.Add(EKind::SlayObject, {Foe.EntityUid});
    F.Apply(F.LastUid(), true);
    TestFalse(TEXT("It ends with the victim"), X::Step(Npc.Character, 0.1f, Step) || Npc.Character->GetMissionOrder().IsActive());
    auto& AttackPlayer = F.Add(EKind::Attack);
    AttackPlayer.RawState = Npc.EntityUid; AttackPlayer.ScriptName = TEXT("Player");
    F.Apply(F.LastUid(), true);
    TestTrue(TEXT("Attack on the player uses combat"), X::CombatTarget(Npc.Character) == F.Player);
    return !HasAnyErrors();
}

// Orders carried out by the real decision, path and movement code.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionEffectsMovementTest,
    "UnrealRed.Mission.Effects.Movement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionEffectsMovementTest::RunTest(const FString&)
{
    FRedFactionRealLevelFixture Real;
    FString Error, InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot)) { AddError(TEXT("RFInstallDir is required.")); return false; }
    Real.Instance = NewObject<UGameInstance>(GEngine);
    Real.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UWorld* World = Real.World = Real.Instance->GetWorld();
    if (!World || !Real.Instance->GetSubsystem<URedFactionInstallSubsystem>()->SetRuntimeInstallRootOverride(InstallRoot, Error))
    { AddError(Error); return false; }
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    Real.Level = RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, Error);
    if (!TestNotNull(TEXT("A displaced retail level publishes body ownership"), Real.Level)) { AddError(Error); return false; }
    AActor* Floor = World->SpawnActor<AActor>();
    auto* Mesh = NewObject<UStaticMeshComponent>(Floor);
    Floor->SetRootComponent(Mesh);
    Floor->AddInstanceComponent(Mesh);
    Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Mesh->SetCollisionResponseToAllChannels(ECR_Block);
    Mesh->SetMobility(EComponentMobility::Static);
    Mesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(60, 60, 0.2)));
    Mesh->RegisterComponent();
    auto* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
    auto* Box = NewObject<UBoxComponent>(Bounds);
    Bounds->AddInstanceComponent(Box);
    Box->SetupAttachment(Bounds->GetRootComponent());
    Box->SetBoxExtent(FVector(3000, 3000, 500));
    Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Box->SetCanEverAffectNavigation(false);
    Box->RegisterComponent();
    FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
    auto* Navigation = UNavigationSystemV1::GetCurrent(World);
    if (!TestNotNull(TEXT("Navigation system"), Navigation)) return false;
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestNotNull(TEXT("Navigation data"), NavData)) return false;
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    for (const ERedFactionAIPipeline Pipeline : {ERedFactionAIPipeline::Original, ERedFactionAIPipeline::Unreal})
    {
        const TCHAR* Label = Pipeline == ERedFactionAIPipeline::Original ? TEXT("Original") : TEXT("Unreal");
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(-1500, 0, 98), FRotator::ZeroRotator, Spawn);
        auto* Friend = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(1500, 1500, 98), FRotator::ZeroRotator, Spawn);
        auto* Brain = World->SpawnActor<ARedFactionAIController>();
        if (!Body || !Friend || !Brain) { AddError(TEXT("No walker.")); return false; }
        if (!Body->HasActorBegunPlay()) Body->DispatchBeginPlay();
        if (!Friend->HasActorBegunPlay()) Friend->DispatchBeginPlay();
        FRedFactionMissionEffectsFixture::MakeWalker(Body, Pipeline);
        FRedFactionMissionEffectsFixture::Life(Friend) = 100;
        FRedFactionMissionEffectsFixture::MakeWalker(Friend, Pipeline);
        Friend->SetActorTickEnabled(false);
        Friend->GetCharacterMovement()->SetComponentTickEnabled(false);
        Brain->Possess(Body);
        if (!Brain->HasActorBegunPlay()) Brain->DispatchBeginPlay();
        Body->SetActorTickEnabled(false);
        Brain->SetActorTickEnabled(false);
        Body->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        Brain->FindComponentByClass<UAIPerceptionComponent>()->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
        const auto Run = [&](const float Seconds, TFunctionRef<bool()> Done)
        {
            constexpr float Delta = 1.0f / 30.0f;
            for (float Time = 0; Time < Seconds && !Done(); Time += Delta)
            {
                Body->GetCharacterMovement()->SetComponentTickEnabled(false);
                Brain->GetPathFollowingComponent()->SetComponentTickEnabled(false);
                World->Tick(LEVELTICK_All, Delta);
                FRedFactionMissionEffectsFixture::Move(Body, Delta);
                auto* Following = Brain->GetPathFollowingComponent();
                Following->TickComponent(Delta, LEVELTICK_All, &Following->PrimaryComponentTick);
                auto* Movement = Body->GetCharacterMovement();
                Movement->TickComponent(Delta, LEVELTICK_All, &Movement->PrimaryComponentTick);
            }
        };
        const auto Idle = [&]() { return !Body->GetMissionOrder().IsActive(); };

        FRedFactionMissionOrder Path;
        Path.Kind = ERedFactionMissionOrder::Waypoints;
        Path.Points = {FVector(-800, 0, 98), FVector(-800, 900, 98)};
        TArray<bool> Reached = {false, false};
        const TArray<FVector> Points = Path.Points;
        Body->GiveMissionOrder(MoveTemp(Path));
        Run(15, [&]()
        {
            for (int32 I = 0; I < 2; ++I) Reached[I] |= FVector::Dist2D(Body->GetActorLocation(), Points[I]) < 130;
            return Idle();
        });
        TestTrue(FString::Printf(TEXT("%s: walks the whole path and stops"), Label), Reached[0] && Reached[1] && Idle());

        FRedFactionMissionOrder Goto;
        Goto.Kind = ERedFactionMissionOrder::GoToActor;
        Goto.Target = Friend;
        Body->GiveMissionOrder(MoveTemp(Goto));
        Run(15, Idle);
        TestTrue(FString::Printf(TEXT("%s: reaches the actor"), Label), Idle() &&
            FVector::Dist2D(Body->GetActorLocation(), Friend->GetActorLocation()) < 260);

        FRedFactionMissionOrder Look;
        Look.Kind = ERedFactionMissionOrder::LookAt;
        Look.Location = Body->GetActorLocation() + FVector(-500, -500, 0);
        const FVector Side = (Look.Location - Body->GetActorLocation()).GetSafeNormal2D();
        Body->GiveMissionOrder(MoveTemp(Look));
        Run(3, []() { return false; });
        TestTrue(FString::Printf(TEXT("%s: turns to the point"), Label), FVector::DotProduct(Body->GetActorForwardVector(), Side) > 0.9f);
        Body->ClearMissionOrder();

        if (!TestTrue(FString::Printf(TEXT("%s: armed"), Label), FRedFactionMissionEffectsFixture::Arm(Body, TEXT("12mm handgun"), Error)))
        { AddError(Error); return false; }
        FRedFactionMissionOrder Attack;
        Attack.Kind = ERedFactionMissionOrder::Attack;
        Attack.Target = Friend;
        Body->GiveMissionOrder(MoveTemp(Attack));
        Run(40, [&]() { return Friend->IsCombatDead(); });
        TestTrue(FString::Printf(TEXT("%s: kills the ordered victim"), Label), Friend->IsCombatDead());
        Run(0.2f, []() { return false; });
        TestTrue(FString::Printf(TEXT("%s: then stops"), Label), Idle());
        Body->Destroy(); Friend->Destroy(); Brain->Destroy();
    }
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionEffectsMonitorsTest,
    "UnrealRed.Mission.Effects.Monitors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionEffectsMonitorsTest::RunTest(const FString&)
{
    using FMonitor = URedFactionSecurityMonitorComponent;
    FRedFactionMissionEffectsFixture F;
    FString Error;
    if (!TestTrue(TEXT("Retail level and player"), F.Initialize(TEXT("l3s1.rfl"), Error))) { AddError(Error); return false; }
    auto* Level = F.Level();
    const auto Find = [&F](const int64 Uid) -> FMonitor*
    {
        for (const auto& Clutter : F.Clutter())
            if (Clutter && Clutter->GetSourceClutterUid() == Uid) return Clutter->FindComponentByClass<FMonitor>();
        return nullptr;
    };
    FMonitor* Overlook = Find(849);
    FMonitor* Desk = Find(850);
    FMonitor* Spare = Find(6996);
    if (!TestTrue(TEXT("Every small screen carries a picture"), Overlook && Desk && Spare)) return false;
    TestEqual(TEXT("Default picture size"), Overlook->GetAuthoredSize(), FIntPoint(64, 64));
    for (const auto& Clutter : F.Clutter())
        if (Clutter && Clutter->FindComponentByClass<FMonitor>())
            TestTrue(TEXT("Only screens carry one"), Clutter->GetDecodedVisualSections().ContainsByPredicate(
                [](const FRedFactionMeshSection& Section) { return Section.TextureName.EndsWith(TEXT("screen.tga")); }));

    TestTrue(TEXT("The level links its screens while it starts"),
        Desk->GetCameras() == TArray<int64>{2162} && Spare->GetCameras() == TArray<int64>{2162});
    for (FMonitor** Monitor : {&Overlook, &Desk, &Spare})
    {
        auto* Owner = CastChecked<ARedFactionImportedMeshActor>((*Monitor)->GetOwner());
        (*Monitor)->DestroyComponent();
        *Monitor = FMonitor::Attach(*Owner, 64, 64);
    }

    // Without a camera the screen shows static, which moves for a near viewer in front of it.
    const auto Look = [&](FMonitor* Monitor, const double Metres)
    {
        const FVector Out = Monitor->GetScreenDirection();
        Monitor->Present(Monitor->GetOwner()->GetActorLocation() + Out * Metres * 100.0, Metres < 0.0 ? Out : -Out);
    };
    const auto* Placement = Level->ImportedLevel.Clutters.FindByPredicate([](const auto& Record) { return Record.ClutterUid == 850; });
    TestTrue(TEXT("The glass faces the way the screen was placed"), Placement &&
        Desk->GetScreenDirection().Equals(Level->GetActorQuat().RotateVector(Placement->Orientation.Rotation.Vector()), 0.01));
    Look(Desk, 3.0);
    TestEqual(TEXT("No camera means static"), Desk->GetMode(), FMonitor::NoiseMode);
    const TArray<FColor> First = Desk->GetPixels();
    TestTrue(TEXT("Static is black and white"), First.Num() == 64 * 64 && First.Contains(FColor::Black) && First.Contains(FColor::White));
    Look(Desk, 12.0);
    TestTrue(TEXT("Far static stands still"), Desk->GetPixels() == First);
    Look(Desk, -3.0);
    TestTrue(TEXT("Static stands still from behind"), Desk->GetPixels() == First);
    Look(Desk, 3.0);
    TestTrue(TEXT("Near static moves"), Desk->GetPixels() != First);

    // The shipped events.
    TestTrue(TEXT("Desk event runs"), F.Forward(6438));
    TestTrue(TEXT("The desk screen gets its camera"), Desk->GetCameras() == TArray<int64>{2162} && Desk->GetSelectedCamera() == 2162);
    TestEqual(TEXT("No interval means eight seconds"), Desk->GetIntervalSeconds(), 8.0f);
    TestTrue(TEXT("The static is replaced"), Desk->GetMode() == FMonitor::CameraMode && !Desk->HasPicture());
    Look(Desk, 3.0);
    TestTrue(TEXT("One picture is taken and kept"), Desk->HasPicture() && !Desk->IsContinuous());
    TestTrue(TEXT("Overlook event runs"), F.Forward(2176));
    TestTrue(TEXT("Both overlook cameras are linked"), Overlook->GetCameras() == TArray<int64>{2179, 2181});
    TestTrue(TEXT("Other screens stay unlinked"), Spare->GetCameras().IsEmpty());
    Overlook->AdvanceCamera(9.0f);
    TestEqual(TEXT("Next camera"), Overlook->GetSelectedCamera(), int64(2181));
    Overlook->AdvanceCamera(4.4f);
    TestEqual(TEXT("Camera stays for 4.5 seconds"), Overlook->GetSelectedCamera(), int64(2181));
    Overlook->AdvanceCamera(0.2f);
    TestEqual(TEXT("Back to the first camera"), Overlook->GetSelectedCamera(), int64(2179));

    F.Add(EKind::ForceMonitorUpdate, {850, 849, 2162});
    F.Forward(F.LastUid());
    TestFalse(TEXT("A forced update takes a new picture"), Desk->HasPicture());

    FTransform Camera;
    const auto* Entity = Level->ImportedLevel.Entities.FindByPredicate([](const auto& Record) { return Record.EntityUid == 2181; });
    TestTrue(TEXT("Cameras look from their entity"), Entity && Level->ResolveImportedMonitorCamera(2181, Camera) &&
        Camera.GetLocation().Equals(Level->GetActorTransform().TransformPosition(Entity->Position), 0.01) &&
        Camera.GetRotation().Equals(Level->GetActorQuat() * Entity->Orientation.Rotation.Quaternion(), 0.001));

    // The mirrors use the continuous flag.
    auto& Live = F.Add(EKind::MonitorState, {2162, 6996, 850});
    Live.RawBooleanParameter0 = 1;
    F.Forward(F.LastUid());
    TestTrue(TEXT("The first linked screen gets the camera"), Spare->IsContinuous() && Spare->GetCameras().Num() == 1 && !Desk->IsContinuous());
    F.Add(EKind::MonitorState, {6996}).RawState = FMonitor::BlackMode;
    F.Forward(F.LastUid());
    Look(Spare, 3.0);
    TestTrue(TEXT("Black mode"), Spare->GetPixels().Num() == 64 * 64 && !Spare->GetPixels().Contains(FColor::White) && Spare->IsContinuous());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionEffectsCamerasTest,
    "UnrealRed.Mission.Effects.Cameras", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionEffectsCamerasTest::RunTest(const FString&)
{
    using FMonitor = URedFactionSecurityMonitorComponent;
    FRedFactionMissionEffectsFixture F;
    FString Error;
    if (!TestTrue(TEXT("Retail level and player"), F.Initialize(TEXT("l3s1.rfl"), Error))) { AddError(Error); return false; }
    auto* Level = F.Level();
    ARedFactionSecurityCameraActor* Desk = Level->FindImportedSecurityCamera(2162);
    ARedFactionSecurityCameraActor* East = Level->FindImportedSecurityCamera(2179);
    ARedFactionSecurityCameraActor* Friendly = Level->FindImportedSecurityCamera(847);
    if (!TestTrue(TEXT("The level has its cameras"), Desk && East && Friendly)) return false;
    const auto Entity = [Level](const int64 Uid)
    { return Level->ImportedLevel.Entities.FindByPredicate([Uid](const auto& Record) { return Record.EntityUid == Uid; }); };
    TestTrue(TEXT("Sweep angles"), Entity(2162)->SweepMinimumDegrees == -30 && Entity(2162)->SweepMaximumDegrees == 30 &&
        Entity(847)->SweepMinimumDegrees == 0);
    TestEqual(TEXT("A guard watches the desk camera"), Entity(407)->AlertCameraUid, 2162);
    TestTrue(TEXT("They have a body"), !Desk->GetDecodedVisualSections().IsEmpty() && !Desk->IsHidden());
    TestTrue(TEXT("The view direction of the lens component"),
        Desk->GetLens()->GetForwardVector().Equals(Desk->GetLensTransform().GetRotation().GetForwardVector(), 0.001));

    // Only cameras with a monitor are linked.
    TestTrue(TEXT("Link state"), Desk->IsLinked() && East->IsLinked() && !Friendly->IsLinked());
    F.Player->SetActorLocation(FVector(500000, 500000, 0));
    const double StartYaw = Entity(2162)->Orientation.Rotation.Yaw;
    FRedFactionLevelEntity Sweeping = *Entity(847);
    Sweeping.SweepMinimumDegrees = -30;
    Sweeping.SweepMaximumDegrees = 30;
    Friendly->Place(Sweeping, Level->GetActorTransform());
    const FRotator FriendlyStart = Friendly->GetLensTransform().Rotator();
    double Left = 0, Right = 0, Fastest = 0, Previous = Desk->GetLensTransform().Rotator().Yaw;
    for (int32 Frame = 0; Frame < 400; ++Frame)
    {
        F.Update(0.1f);
        const double Yaw = Desk->GetLensTransform().Rotator().Yaw;
        Fastest = FMath::Max(Fastest, FMath::Abs(FRotator::NormalizeAxis(Yaw - Previous)));
        Previous = Yaw;
        const double Turned = FRotator::NormalizeAxis(Yaw - StartYaw);
        Left = FMath::Min(Left, Turned);
        Right = FMath::Max(Right, Turned);
    }
    TestTrue(TEXT("Sweeps between both angles"), FMath::IsNearlyEqual(Left, -30.0, 0.1) && FMath::IsNearlyEqual(Right, 30.0, 0.1));
    TestTrue(TEXT("Turn rate"), FMath::IsNearlyEqual(Fastest, 1.7189, 0.01));
    TestTrue(TEXT("An unlinked camera stands still"), Friendly->GetLensTransform().Rotator().Equals(FriendlyStart, 0.001));

    // Seeing the player alerts the guards of the camera.
    // The level's own four follow a path, which this fixture does not place.
    ARedFactionBrowserCharacter* Guard = nullptr;
    for (const auto& Body : F.Real.Bound)
        if (!Guard && Body.Character->IsHostileToPlayersByFaction() && !Body.Character->IsMissionInactive())
        {
            Guard = Body.Character;
            Level->ImportedLevel.Entities[Body.Ordinal].AlertCameraUid = 2162;
        }
    if (!TestNotNull(TEXT("A guard is there"), Guard)) return false;
    TestNull(TEXT("The guard knows nobody"), F.CombatTarget(Guard));
    const auto Stand = [&](ARedFactionSecurityCameraActor* Camera, const double Distance)
    {
        const FTransform Lens = Camera->GetLensTransform();
        F.Player->SetActorLocation(Lens.GetLocation() + Lens.GetRotation().GetForwardVector() * Distance -
            FVector::UpVector * F.Player->BaseEyeHeight, false, nullptr, ETeleportType::TeleportPhysics);
    };
    Stand(Desk, 150.0);
    TestTrue(TEXT("In sight"), Desk->CanSee(*F.Player));
    Stand(Desk, -150.0);
    TestFalse(TEXT("Not behind it"), Desk->CanSee(*F.Player));
    Stand(Desk, 3100.0);
    TestFalse(TEXT("Not beyond 30 m"), Desk->CanSee(*F.Player));
    Stand(Desk, 150.0);
    Desk->SetFriendliness(1);
    F.Update(1.0f);
    TestNull(TEXT("A friendly camera does not care"), Desk->GetTarget());
    Desk->SetFriendliness(0);
    F.Update(1.0f);
    TestTrue(TEXT("The camera has a target"), Desk->GetTarget() == F.Player);
    TestTrue(TEXT("Its guard is told"), F.CombatTarget(Guard) == F.Player);
    F.Player->AddActorWorldOffset(FVector(0, 0, -100));
    for (int32 Frame = 0; Frame < 100; ++Frame) F.Update(0.1f);
    const FTransform Lens = Desk->GetLensTransform();
    TestTrue(TEXT("It follows the target"), FVector::DotProduct(Lens.GetRotation().GetForwardVector(),
        (F.Player->GetPawnViewLocation() - Lens.GetLocation()).GetSafeNormal()) > 0.999);
    FTransform Picture;
    TestTrue(TEXT("The monitor gets the turned view"), Level->ResolveImportedMonitorCamera(2162, Picture) && Picture.Equals(Lens, 0.01));

    // Which monitor the player can use.
    FMonitor* Monitor = nullptr;
    for (const auto& Clutter : F.Clutter())
        if (Clutter && Clutter->GetSourceClutterUid() == 850) Monitor = Clutter->FindComponentByClass<FMonitor>();
    if (!TestNotNull(TEXT("Desk monitor"), Monitor)) return false;
    const FVector Out = Monitor->GetScreenDirection(), Glass = Monitor->GetOwner()->GetActorLocation();
    TestTrue(TEXT("Usable in front of it"), Level->FindUsableSecurityMonitor(Glass + Out * 100, -Out) != nullptr);
    TestTrue(TEXT("Not from afar, from behind or when looking away"),
        !Level->FindUsableSecurityMonitor(Glass + Out * 300, -Out) && !Level->FindUsableSecurityMonitor(Glass - Out * 100, Out) &&
        !Level->FindUsableSecurityMonitor(Glass + Out * 100, Out));

    // When_Dead, death, static, and no repair by a rebuild.
    F.Add(EKind::GoalCreate).ScriptName = TEXT("camera_dead");
    F.Forward(F.LastUid());
    F.Add(EKind::GoalSet).RawStringParameter0 = TEXT("camera_dead");
    const int64 Counter = F.LastUid();
    F.Add(EKind::WhenDead, {2162, Counter});
    TestFalse(TEXT("A scratch"), Desk->ApplyDecodedWeaponDamage(3, TEXT("bullet"), F.Player, Lens.GetLocation(), Error) && Desk->IsClutterDestroyed());
    // Its model has no pieces for UnrealGeo; it must break all the same.
    Level->SetAssetDestructionPipeline(ERedFactionAssetDestructionPipeline::UnrealGeo);
    TestTrue(TEXT("Takes damage"), Desk->ApplyDecodedWeaponDamage(500, TEXT("bullet"), F.Player, Lens.GetLocation(), Error));
    TestTrue(TEXT("Shot"), Desk->IsClutterDestroyed());
    Level->SetAssetDestructionPipeline(ERedFactionAssetDestructionPipeline::Original);
    TestFalse(TEXT("No view any more"), Level->ResolveImportedMonitorCamera(2162, Picture));
    Monitor->Present(Glass + Out * 300, -Out);
    TestEqual(TEXT("The monitor shows static"), Monitor->GetMode(), FMonitor::NoiseMode);
    TestNull(TEXT("Its monitor is useless"), Level->FindUsableSecurityMonitor(Glass + Out * 100, -Out));
    F.RemoveDead();
    TestEqual(TEXT("When_Dead notices it"), F.Goal(TEXT("camera_dead")), 1);
    F.PlaceCameras();
    TestTrue(TEXT("Stays destroyed"), Level->FindImportedSecurityCamera(2162) == Desk && Desk->IsClutterDestroyed());
    TestFalse(TEXT("Still no view"), Level->ResolveImportedMonitorCamera(2162, Picture));

    // Hide and show.
    F.Hide(2179, true);
    TestTrue(TEXT("Hidden"), East->IsMissionInactive() && East->IsHidden());
    F.Hide(2179, false);
    TestFalse(TEXT("Shown"), East->IsHidden());
    return !HasAnyErrors();
}

#endif
