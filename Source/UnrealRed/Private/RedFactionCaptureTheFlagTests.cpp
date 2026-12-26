#include "RedFactionCaptureTheFlag.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/CapsuleComponent.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionRealLevelTestFixture.h"

// A round in ctf01 with two players a side.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionCaptureTheFlagRulesTest,
    "UnrealRed.Multiplayer.Local.CaptureTheFlag.Rules", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionCaptureTheFlagRulesTest::RunTest(const FString&)
{
    FRedFactionRealLevelFixture F;
    FString Error;
    if (!TestTrue(TEXT("Retail level"), F.Initialize(TEXT("ctf01.rfl"), Error, false))) { AddError(Error); return false; }
    UWorld* World = F.World;
    auto* State = World->SpawnActor<ARedFactionMultiplayerGameState>();
    World->SetGameState(State);
    State->SetLocalMultiplayerSession(true);
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::CaptureTheFlag);
    FRedFactionLocalMultiplayerMatchState Round;
    Round.RoundSequence = 1;
    Round.Phase = ERedFactionLocalMultiplayerMatchPhase::Playing;
    State->SetLocalMultiplayerMatchState(Round);

    TestTrue(TEXT("ctf01 has flags"), ARedFactionCaptureTheFlagMatch::IsSupportedLevel(F.Level, Error));
    auto* Match = World->SpawnActor<ARedFactionCaptureTheFlagMatch>();
    if (!Match->HasActorBegunPlay()) Match->DispatchBeginPlay();
    if (!TestTrue(TEXT("Match starts"), Match->Begin(F.Level, Error))) { AddError(Error); return false; }
    ARedFactionFlagActor* Red = Match->GetFlag(0);
    ARedFactionFlagActor* Blue = Match->GetFlag(1);
    const FVector RedBase = Match->GetBase(0), BlueBase = Match->GetBase(1);
    TestTrue(TEXT("Flag positions"), Red->GetActorLocation().Equals(FVector(8200, 8100, 200), 10) &&
        Blue->GetActorLocation().Equals(FVector(17990, 8220, 200), 10));
    TestTrue(TEXT("Flags have models"), Red->GetMesh()->GetNumSections() > 0 && Blue->GetMesh()->GetNumSections() > 0);
    TestTrue(TEXT("The pole stands"), Red->GetMesh()->Bounds.BoxExtent.Z > Red->GetMesh()->Bounds.BoxExtent.Y);
    AddInfo(FString::Printf(TEXT("flag bounds %s"), *Red->GetMesh()->Bounds.BoxExtent.ToString()));

    const FVector Away(0, 0, 50000);
    TArray<ARedFactionBrowserCharacter*> Bodies;
    TArray<ARedFactionMultiplayerPlayerState*> Players;
    for (int32 Index = 0; Index < 4; ++Index)
    {
        const FTransform Place(Away + FVector(Index * 1000, 0, 0));
        auto* Body = World->SpawnActorDeferred<ARedFactionBrowserCharacter>(ARedFactionBrowserCharacter::StaticClass(), Place,
            nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        Body->RequestedCharacterIndex = 0;
        Body->bUseRandomMultiplayerCharacter = false;
        Body->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
        Body->AutoPossessAI = EAutoPossessAI::Disabled;
        Body->ConfigureLocalMultiplayerBotSkill(ERedFactionMultiplayerBotSkill::Easy);
        Body->SetMultiplayerRules(true);
        Body->FinishSpawning(Place);
        if (!TestTrue(TEXT("Player body"), Body->RefreshRedFactionVisual() && Body->ResetForMultiplayerRespawn(Error))) { AddError(Error); return false; }
        auto* Controller = World->SpawnActor<ARedFactionAIController>();
        auto* Player = World->SpawnActor<ARedFactionMultiplayerPlayerState>();
        Player->SetIsABot(true);
        Player->EnsureSessionPlayerIdentity();
        Player->SetPlayerName(FString::Printf(TEXT("P%d"), Index));
        Player->SetRedFactionTeam(Index / 2);
        Controller->PlayerState = Player;
        Controller->Possess(Body);
        Bodies.Add(Body);
        Players.Add(Player);
    }
    if (!TestTrue(TEXT("Players are in the game"), State->PlayerArray.Contains(Players[3]) && Players[3]->GetPawn() == Bodies[3])) return false;

    const auto Put = [&](const int32 Index, const FVector& Place)
    { Bodies[Index]->SetActorLocation(Place + FVector(0, 0, Bodies[Index]->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics); };
    const auto Leave = [&](const int32 Index) { Put(Index, Away + FVector(Index * 1000, 0, 0)); };
    const auto Pass = [&](const double Seconds) { World->TimeSeconds += Seconds; Match->Update(); };
    const auto Score = [&](const int32 Index) { return Players[Index]->GetRedFactionScore(); };
    const auto& HUD = State->GetRetailHUDPresentation();
    const auto News = [&](const int32 Viewer)
    {
        const auto Row = HUD.NotificationRows[0].ResolveForViewer(Viewer < 0 ? FString() : Players[Viewer]->GetSessionPlayerIdentity());
        return Row.PrefixText + Row.SuffixText;
    };

    // Nothing happens to the own flag at home.
    Pass(1);
    Put(0, RedBase);
    Pass(1);
    TestTrue(TEXT("The own flag stays"), Red->IsHome() && Score(0) == 0);
    Leave(0);

    // Steal.
    Put(0, BlueBase);
    Pass(1);
    TestTrue(TEXT("Red carries the blue flag"), Blue->GetCarrier() == Bodies[0] && !Blue->IsHome() && Match->HasContributed(Players[0]));
    TestTrue(TEXT("Shown as carried"), HUD.BlueFlagState == ERedFactionCTFFlagState::Carried && HUD.BlueFlagCarrierName == TEXT("P0"));
    TestEqual(TEXT("Thief's news"), News(0), FString(TEXT("You have stolen the enemy flag!")));
    TestEqual(TEXT("News"), News(2), FString(TEXT("Blue flag stolen by P0")));
    Leave(0);
    Pass(0.1);
    FTransform Back;
    TestTrue(TEXT("Flag place on the back"), Bodies[0]->GetFlagAttachTransform(Back));
    const FVector Grip = Blue->GetMesh()->GetComponentTransform().TransformPosition(FVector(0, 0, -31.72));
    TestTrue(TEXT("The flag is there"), FVector::Dist(Grip, Back.GetLocation()) < 2 &&
        FVector::Dist(Back.GetLocation(), Bodies[0]->GetActorLocation()) < 100);
    TestTrue(TEXT("Upright"), Blue->GetMesh()->GetUpVector().Z > 0.7);
    AddInfo(FString::Printf(TEXT("grip relative %s up %s"), *(Back.GetLocation() - Bodies[0]->GetActorLocation()).ToString(), *Blue->GetMesh()->GetUpVector().ToString()));

    // The death of the carrier drops it, a team mate can take it over.
    Bodies[0]->ApplyDecodedWeaponDamage(5000, nullptr, Error);
    TestTrue(TEXT("Carrier dead"), Bodies[0]->IsCombatDead());
    Pass(0.1);
    TestTrue(TEXT("Dropped"), !Blue->GetCarrier() && !Blue->IsHome() && HUD.BlueFlagState == ERedFactionCTFFlagState::Missing);
    const FVector Lost = Blue->GetActorLocation();
    Pass(20);
    TestFalse(TEXT("Still there after 20 s"), Blue->IsHome());
    Bodies[1]->SetActorLocation(Lost);
    Pass(1);
    TestTrue(TEXT("Taken over"), Blue->GetCarrier() == Bodies[1]);
    Pass(30);
    TestTrue(TEXT("No return while carried"), Blue->GetCarrier() == Bodies[1]);

    // No capture while the own flag is away.
    Put(2, RedBase);
    Pass(1);
    TestTrue(TEXT("Blue carries the red flag"), Red->GetCarrier() == Bodies[2]);
    Leave(2);
    Put(1, RedBase);
    Pass(1);
    TestTrue(TEXT("No capture yet"), HUD.RedTeamScore == 0 && Blue->GetCarrier() == Bodies[1]);
    Leave(1);

    // The own dropped flag goes home by a touch, for one frag.
    Bodies[2]->ApplyDecodedWeaponDamage(5000, nullptr, Error);
    Pass(0.1);
    Bodies[1]->SetActorLocation(Red->GetActorLocation());
    Pass(0.1);
    TestTrue(TEXT("Returned"), Red->IsHome() && Red->GetActorLocation().Equals(Red->GetHome().GetLocation(), 0.1) && Score(1) == 1);
    TestEqual(TEXT("Return news"), News(-1), FString(TEXT("The red flag was returned by P1")));
    TestFalse(TEXT("The blue thief starts over"), Match->HasContributed(Players[2]));

    // Capture: 4 frags, plus 1 for everyone of the team who carried the flag.
    Put(1, RedBase);
    Pass(0.1);
    TestEqual(TEXT("Half a second of peace after a return"), HUD.RedTeamScore, 0);
    Pass(0.6);
    TestTrue(TEXT("Captured"), HUD.RedTeamScore == 1 && HUD.BlueTeamScore == 0 && Blue->IsHome() && Red->IsHome());
    TestTrue(TEXT("Captor"), Score(1) == 6 && Players[1]->GetRetailCaptureCount() == 1);
    TestTrue(TEXT("Assist"), Score(0) == 1 && Players[0]->GetRetailCaptureCount() == 0 && !Match->HasContributed(Players[0]));
    TestEqual(TEXT("Captor's news"), News(1), FString(TEXT("You captured the blue flag!")));
    TestEqual(TEXT("Capture news"), News(3), FString(TEXT("P1 captured the blue flag!")));
    Leave(1);

    // 25 seconds alone, and both flags away at once.
    Pass(1);
    Put(1, BlueBase);
    Put(3, RedBase);
    Pass(1);
    TestTrue(TEXT("Both stolen"), Blue->GetCarrier() == Bodies[1] && Red->GetCarrier() == Bodies[3]);
    Leave(1);
    Leave(3);
    Pass(0.1);
    Bodies[1]->ApplyDecodedWeaponDamage(5000, nullptr, Error);
    Pass(5);
    Players[3]->SetRedFactionTeam(INDEX_NONE); // Leaving the team drops it as well.
    Pass(0.1);
    TestTrue(TEXT("Both lie there"), HUD.BlueFlagState == ERedFactionCTFFlagState::Missing && HUD.RedFlagState == ERedFactionCTFFlagState::Missing);
    Players[3]->SetRedFactionTeam(1);
    Leave(3);
    Bodies[3]->AddActorWorldOffset(FVector(5000, 0, 0));
    Pass(24.95);
    TestTrue(TEXT("Each has its own time"), Blue->IsHome() && !Red->IsHome());
    Pass(1);
    TestTrue(TEXT("Both are home"), Blue->IsHome() && Red->IsHome());
    TestEqual(TEXT("Timeout news"), News(-1), FString(TEXT("The red flag has returned")));

    // Orders of the bots: P3 is the only one alive.
    const FRedFactionMissionOrder& Order = Bodies[3]->GetMissionOrder();
    TestTrue(TEXT("The bot goes for the enemy flag"), Order.Kind == ERedFactionMissionOrder::Waypoints && Order.Points[0].Equals(Red->GetActorLocation(), 1));
    Put(3, RedBase);
    Pass(1);
    Pass(1);
    TestTrue(TEXT("Then home without a fight"), Red->GetCarrier() == Bodies[3] && Order.bIgnoresCombat && Order.Points[0].Equals(BlueBase, 1));

    // A bot in the air: full steering from afar, brakes in time, rests above the target.
    TestTrue(TEXT("Steers to the target"), Match->GetAirSteering(FVector(2000, 0, -500), FVector(0, 0, 900), 600).Equals(FVector(1, 0, 0), 0.01));
    TestTrue(TEXT("Brakes near it"), Match->GetAirSteering(FVector(50, 0, -500), FVector(600, 0, -300), 600).X < -0.9);
    TestTrue(TEXT("Rests above it"), Match->GetAirSteering(FVector(0, 0, -500), FVector(0, 0, -300), 600).IsNearlyZero());
    // A route that starts its flight beside the pad is led onto it, others stay.
    Match->PadFlights.Emplace(FVector(1000, 0, 0), FVector(1000, 800, 600));
    TArray<FVector> Route{FVector(0, 0, 0), FVector(830, 20, 10), FVector(1040, 790, 600)};
    Match->RefineRoute(Route);
    TestTrue(TEXT("Onto the pad"), Route[1].Equals(FVector(1000, 0, 0)) && Route[0].IsZero() && Route[2].Equals(FVector(1040, 790, 600)));
    Route = {FVector(830, 20, 10), FVector(0, 900, 0)};
    Match->RefineRoute(Route);
    TestTrue(TEXT("Past the pad"), Route[0].Equals(FVector(830, 20, 10)));

    // Pause and the end of the match.
    Round.Phase = ERedFactionLocalMultiplayerMatchPhase::Intermission;
    State->SetLocalMultiplayerMatchState(Round);
    Put(3, BlueBase);
    Pass(1);
    TestEqual(TEXT("No capture after the round"), HUD.BlueTeamScore, 0);
    Match->Destroy();
    TestTrue(TEXT("The flags go with the match"), !IsValid(Red) && !IsValid(Blue));
    F.Level->ImportedLevel.Items.RemoveAll([](const FRedFactionLevelItem& Item) { return Item.ClassName == TEXT("base_blue"); });
    TestFalse(TEXT("A level without a base is refused"), ARedFactionCaptureTheFlagMatch::IsSupportedLevel(F.Level, Error));
    return !HasAnyErrors();
}

#endif
