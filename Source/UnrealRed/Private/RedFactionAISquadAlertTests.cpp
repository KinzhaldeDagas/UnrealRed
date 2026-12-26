#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "RedFactionRealLevelTestFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAISquadAlertRuntimeTest,
    "UnrealRed.AI.Alt.SquadAlertRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAISquadAlertRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // Rooms, characters and factions all come from the retail level.
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!TestTrue(TEXT("The retail level loads"), Fixture.Initialize(TEXT("l2s1.rfl"), Error)))
    {
        AddError(Error);
        return false;
    }
    UWorld* World = Fixture.World;
    World->TimeSeconds = 100.0;
    struct FMember
    {
        ARedFactionBrowserCharacter* Body = nullptr;
        ARedFactionAIController* Controller = nullptr;
        int32 Room = INDEX_NONE;
        int32 Team = INDEX_NONE;
    };
    const auto Join = [&](ARedFactionBrowserCharacter* Body)
    {
        FMember Member;
        Body->AIPipeline = ERedFactionAIPipeline::Unreal;
        if (!Cast<ARedFactionAIController>(Body->GetController())) { Body->SpawnDefaultController(); }
        Body->SetActorTickEnabled(false);
        Member.Body = Body;
        Member.Controller = Cast<ARedFactionAIController>(Body->GetController());
        if (Member.Controller) { Member.Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal); }
        Fixture.Level->FindImportedGeometryRoom(Body->GetActorLocation(), Member.Room);
        Member.Team = Body->GetOriginalAIFriendlinessCode();
        return Member;
    };
    TArray<FMember> Members;
    for (const auto& Bound : Fixture.Bound)
    {
        if (Bound.Character->IsMissionInactive() || Bound.Character->IsCombatDead()) { continue; }
        const FMember Member = Join(Bound.Character);
        if (Member.Controller && Member.Controller->IsUnrealInvestigationPawnAvailable(Member.Body))
        {
            Members.Add(Member);
        }
    }
    auto* Player = World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!TestNotNull(TEXT("A player target exists"), Player)) { return false; }
    Player->bLifeInitialized = true;
    Player->CurrentLife = Player->MaximumLife = 100;
    Fixture.Controller->Possess(Player);
    if (!Fixture.Controller->PlayerState) { Fixture.Controller->SetPlayerState(World->SpawnActor<APlayerState>()); }
    Player->SetPlayerState(Fixture.Controller->PlayerState);

    const auto Forget = [&]()
    {
        for (const FMember& Member : Members) { Member.Controller->ThreatMemoryByPawn.Reset(); }
    };
    const auto Spot = [&](const FMember& Spotter)
    {
        Forget();
        Spotter.Controller->RecordThreatStimulus(Player, Player->GetActorLocation(), true, 0.0f);
        Spotter.Controller->UpdateUnrealSquadAlert(Player);
        const int32 Early = Spotter.Controller->UpdateUnrealSquadAlert(Player);
        World->TimeSeconds += 0.6;
        return Early == 0 ? Spotter.Controller->UpdateUnrealSquadAlert(Player) : INDEX_NONE;
    };
    const auto Knows = [&](const FMember& Member) { return Member.Controller->ThreatMemoryByPawn.Contains(Player); };

    // Every character where the level placed it.
    int32 Hostile = 0;
    int32 Told = 0;
    int32 OtherTeamInRoom = 0;
    int32 SameTeamElsewhere = 0;
    const FMember* First = nullptr;
    const FMember* Elsewhere = nullptr;
    const FMember* OtherTeam = nullptr;
    for (const FMember& Spotter : Members)
    {
        const bool bHostile = Spotter.Team == 0 || Spotter.Team == 3;
        Hostile += bHostile ? 1 : 0;
        const int32 Count = Spot(Spotter);
        int32 Expected = 0;
        for (const FMember& Mate : Members)
        {
            if (Mate.Body == Spotter.Body) { continue; }
            const bool bSameRoom = Spotter.Room != INDEX_NONE && Mate.Room == Spotter.Room;
            const bool bSameTeam = Spotter.Team != 3 && Mate.Team == Spotter.Team;
            const bool bExpected = bHostile && bSameRoom && bSameTeam;
            Expected += bExpected ? 1 : 0;
            OtherTeamInRoom += bHostile && bSameRoom && !bSameTeam ? 1 : 0;
            SameTeamElsewhere += bHostile && !bSameRoom && bSameTeam ? 1 : 0;
            if (Knows(Mate) != bExpected)
            {
                AddError(FString::Printf(TEXT("%s (room %d, team %d) alerting %s (room %d, team %d): expected %d"),
                    *Spotter.Body->GetName(), Spotter.Room, Spotter.Team, *Mate.Body->GetName(), Mate.Room, Mate.Team, bExpected));
            }
            if (Spotter.Team == 0 && bSameTeam && !bSameRoom && Mate.Room != INDEX_NONE && Spotter.Room != INDEX_NONE && !First)
            {
                First = &Spotter;
                Elsewhere = &Mate;
            }
            if (Spotter.Team == 0 && !bSameTeam) { OtherTeam = &Mate; }
        }
        TestEqual(TEXT("The reported count matches who was told"), Count, Expected);
        Told += Expected;
    }
    AddInfo(FString::Printf(TEXT("l2s1 members=%d hostile=%d told=%d other_team_same_room=%d same_team_other_room=%d"),
        Members.Num(), Hostile, Told, OtherTeamInRoom, SameTeamElsewhere));

    TestTrue(TEXT("The level exercises every rule"), Told > 0 && OtherTeamInRoom > 0 && SameTeamElsewhere > 0);

    if (!TestTrue(TEXT("The level has enemies in different rooms and another team"),
        First && Elsewhere && OtherTeam)) { return false; }
    const FVector Near = First->Body->GetActorLocation();
    const FVector Far = Elsewhere->Body->GetActorLocation();
    Spot(*First);
    TestFalse(TEXT("A squad mate in another room is not told"), Knows(*Elsewhere));
    Elsewhere->Body->SetActorLocation(Near, false, nullptr, ETeleportType::TeleportPhysics);
    OtherTeam->Body->SetActorLocation(Near, false, nullptr, ETeleportType::TeleportPhysics);
    const FVector Seen = Player->GetActorLocation();
    Spot(*First);
    TestTrue(TEXT("A squad mate in the same room is told"), Knows(*Elsewhere));
    TestFalse(TEXT("Another team in the same room is not told"), Knows(*OtherTeam));
    if (Knows(*Elsewhere))
    {
        const auto& Memory = Elsewhere->Controller->ThreatMemoryByPawn.FindChecked(Player);
        TestTrue(TEXT("The alert carries the seen position"), Memory.LastKnownLocation.Equals(Seen, 1.0f));
        TestFalse(TEXT("An alert is not a sighting"), Memory.bCurrentlyVisible || Memory.LastVisibleTimeSeconds >= 0.0);
        TestTrue(TEXT("The alert keeps the age of the sighting"),
            FMath::IsNearlyEqual(World->GetTimeSeconds() - Memory.LastSensedTimeSeconds, 0.6, 0.01));
        TestTrue(TEXT("An alert is not passed on"), Memory.SquadAlertTimeSeconds < 0.0);
        TestTrue(TEXT("The alerted squad mate selects the target"),
            Elsewhere->Controller->ResolveUnrealCombatTarget(1000000.0f) == Player);
    }
    // Continued sight does not repeat the alert.
    Elsewhere->Controller->ThreatMemoryByPawn.Reset();
    First->Controller->RecordThreatStimulus(Player, Seen, true, 0.0f);
    World->TimeSeconds += 0.6;
    TestEqual(TEXT("Continued sight does not repeat the alert"), First->Controller->UpdateUnrealSquadAlert(Player), 0);

    // Hearing or being told is not enough to raise an alert.
    Forget();
    First->Controller->RecordThreatStimulus(Player, Seen, false, 0.0f);
    World->TimeSeconds += 0.6;
    TestEqual(TEXT("Hearing alone raises no alert"), First->Controller->UpdateUnrealSquadAlert(Player), 0);

    // A spotter killed before the delay tells nobody.
    Forget();
    First->Controller->RecordThreatStimulus(Player, Seen, true, 0.0f);
    World->TimeSeconds += 0.6;
    First->Body->bCombatDead = true;
    TestEqual(TEXT("A dead spotter raises no alert"), First->Controller->UpdateUnrealSquadAlert(Player), 0);
    First->Body->bCombatDead = false;

    // A faction change by the mission takes effect at once.
    Elsewhere->Body->ApplyOriginalAISetFriendliness(2);
    Spot(*First);
    TestFalse(TEXT("A squad mate who changed sides is not told"), Knows(*Elsewhere));
    First->Body->ApplyOriginalAISetFriendliness(3);
    Elsewhere->Body->ApplyOriginalAISetFriendliness(3);
    Spot(*First);
    TestFalse(TEXT("Characters who fight everyone share nothing"), Knows(*Elsewhere));
    Elsewhere->Body->SetActorLocation(Far, false, nullptr, ETeleportType::TeleportPhysics);
    return !HasAnyErrors();
}
#endif
