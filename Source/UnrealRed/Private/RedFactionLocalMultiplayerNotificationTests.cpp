#include "RedFactionMultiplayerState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

namespace
{
    struct FScopedNotificationWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ARedFactionMultiplayerGameState* State = nullptr;

        ~FScopedNotificationWorld()
        {
            if (World) { World->EndPlay(EEndPlayReason::Quit); }
            if (Instance) { Instance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }

        bool Initialize()
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            if (!World) { return false; }
            State = World->SpawnActor<ARedFactionMultiplayerGameState>();
            if (!State) { return false; }
            World->SetGameState(State);
            World->TimeSeconds = 100.0;
            State->SetLocalMultiplayerSession(true);
            State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::Deathmatch);
            SetPhase(ERedFactionLocalMultiplayerMatchPhase::Playing);
            return true;
        }

        void SetPhase(const ERedFactionLocalMultiplayerMatchPhase Phase)
        {
            FRedFactionLocalMultiplayerMatchState Match;
            Match.RoundSequence = 1;
            Match.Phase = Phase;
            State->SetLocalMultiplayerMatchState(Match);
        }

        ARedFactionMultiplayerPlayerState* AddPlayer(const TCHAR* Name)
        {
            auto* Player = World->SpawnActor<ARedFactionMultiplayerPlayerState>();
            if (Player)
            {
                Player->EnsureSessionPlayerIdentity();
                Player->SetPlayerName(Name);
                State->AddPlayerState(Player);
            }
            return Player;
        }
    };

    FString NotificationText(const FRedFactionMultiplayerHUDNotificationRow& Row)
    {
        return Row.PrefixText + Row.SuffixText;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerNotificationPerspectivesTest,
    "UnrealRed.Network.LocalMultiplayer.NotificationPerspectives",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLocalMultiplayerNotificationPerspectivesTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FScopedNotificationWorld Fixture;
    if (!TestTrue(TEXT("Notification admission owns an authority game world"), Fixture.Initialize())) { return false; }
    auto* Victim = Fixture.AddPlayer(TEXT("Victim"));
    auto* Killer = Fixture.AddPlayer(TEXT("Killer"));
    auto* Observer = Fixture.AddPlayer(TEXT("Observer"));
    if (!Victim || !Killer || !Observer) { AddError(TEXT("The three persistent participant states must spawn.")); return false; }
    auto* State = Fixture.State;
    const FString VictimIdentity = Victim->GetSessionPlayerIdentity();
    const FString KillerIdentity = Killer->GetSessionPlayerIdentity();
    const FString ObserverIdentity = Observer->GetSessionPlayerIdentity();
    TestTrue(TEXT("Names are not the participant identity"), VictimIdentity != KillerIdentity && !VictimIdentity.IsEmpty());
    TestTrue(TEXT("A distinct-player kill enters the existing replicated queue"),
        State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    const FRedFactionMultiplayerHUDNotificationRow Captured = State->GetRetailHUDPresentation().NotificationRows[0];
    const auto VictimRow = Captured.ResolveForViewer(VictimIdentity);
    const auto KillerRow = Captured.ResolveForViewer(KillerIdentity);
    const auto ObserverRow = Captured.ResolveForViewer(ObserverIdentity);
    TestEqual(TEXT("The victim receives RF's local victim sentence"), NotificationText(VictimRow), FString(TEXT("You were killed by Killer")));
    TestEqual(TEXT("The killer receives RF's local killer sentence"), NotificationText(KillerRow), FString(TEXT("You killed Victim")));
    TestEqual(TEXT("Other players receive the RF observer sentence"), NotificationText(ObserverRow), FString(TEXT("Victim was killed by Killer")));
    TestEqual(TEXT("Local victim feedback is white"), VictimRow.Style, ERedFactionMultiplayerHUDNotificationStyle::White);
    TestEqual(TEXT("Local killer feedback is white"), KillerRow.Style, ERedFactionMultiplayerHUDNotificationStyle::White);
    TestEqual(TEXT("An ordinary observer kill uses the default HUD color"), ObserverRow.Style, ERedFactionMultiplayerHUDNotificationStyle::Default);
    TestEqual(TEXT("A viewer without an identity remains an observer"), NotificationText(Captured.ResolveForViewer(FString())), NotificationText(ObserverRow));

    FRedFactionMultiplayerHUDSnapshot Snapshot;
    State->BuildRetailHUDSnapshot(Victim, Snapshot);
    TestEqual(TEXT("The production snapshot resolves local identity before HUD drawing"),
        NotificationText(Snapshot.Presentation.NotificationRows[0]), NotificationText(VictimRow));
    TestEqual(TEXT("Snapshot resolution does not mutate replicated observer data"),
        NotificationText(State->GetRetailHUDPresentation().NotificationRows[0].ResolveForViewer(ObserverIdentity)), NotificationText(ObserverRow));

    TestTrue(TEXT("A current riot-stick killer enters RF's special beat-down branch"),
        State->AddLocalMultiplayerDeathNotification(Victim, Killer, true, false));
    const auto Riot = State->GetRetailHUDPresentation().NotificationRows[0];
    TestEqual(TEXT("The riot-stick victim sees the verified special text and punctuation"),
        NotificationText(Riot.ResolveForViewer(VictimIdentity)), FString(TEXT("You just got beat down by Killer!")));
    TestEqual(TEXT("A riot-stick observer sees the verified named beat-down text"),
        NotificationText(Riot.ResolveForViewer(ObserverIdentity)), FString(TEXT("Victim got beat down by Killer!")));
    TestEqual(TEXT("The local killer branch takes priority over the special observer branch"),
        NotificationText(Riot.ResolveForViewer(KillerIdentity)), FString(TEXT("You killed Victim")));
    TestEqual(TEXT("The riot-stick observer branch is white too"),
        Riot.ResolveForViewer(ObserverIdentity).Style, ERedFactionMultiplayerHUDNotificationStyle::White);

    Victim->SetPlayerName(TEXT("Renamed Victim"));
    Killer->SetPlayerName(TEXT("Renamed Killer"));
    State->RemovePlayerState(Killer);
    TestEqual(TEXT("A queued death retains the victim's name at the event"), NotificationText(Captured.ResolveForViewer(KillerIdentity)), FString(TEXT("You killed Victim")));
    TestEqual(TEXT("Disconnecting or renaming cannot rewrite the killer's event name"), NotificationText(Captured.ResolveForViewer(VictimIdentity)), FString(TEXT("You were killed by Killer")));
    Observer->SetPlayerName(TEXT("Victim"));
    TestEqual(TEXT("Matching another player's display name cannot claim their local feedback"),
        NotificationText(Captured.ResolveForViewer(Observer->GetSessionPlayerIdentity())), FString(TEXT("Victim was killed by Killer")));
    State->AddPlayerState(Killer);

    TestTrue(TEXT("Self-kills enter the same queue"), State->AddLocalMultiplayerDeathNotification(Victim, Victim, false, false));
    const auto MaleSelf = State->GetRetailHUDPresentation().NotificationRows[0];
    TestEqual(TEXT("RF's local self-kill feedback includes its exclamation"), NotificationText(MaleSelf.ResolveForViewer(VictimIdentity)), FString(TEXT("You killed yourself!")));
    TestEqual(TEXT("The male observer branch is captured per death"), NotificationText(MaleSelf.ResolveForViewer(ObserverIdentity)), FString(TEXT("Renamed Victim was killed by his own hand")));
    TestEqual(TEXT("An observer self-kill uses the default style"), MaleSelf.ResolveForViewer(ObserverIdentity).Style, ERedFactionMultiplayerHUDNotificationStyle::Default);
    TestTrue(TEXT("The female self-kill branch enters the queue"), State->AddLocalMultiplayerDeathNotification(Victim, Victim, false, true));
    TestEqual(TEXT("The female observer branch uses RF's distinct suffix"),
        NotificationText(State->GetRetailHUDPresentation().NotificationRows[0].ResolveForViewer(ObserverIdentity)), FString(TEXT("Renamed Victim was killed by her own hand")));

    TestTrue(TEXT("An explicitly unresolved death enters RF's mysterious branch"), State->AddLocalMultiplayerDeathNotification(Victim, nullptr, false, false));
    const auto Mysterious = State->GetRetailHUDPresentation().NotificationRows[0];
    TestEqual(TEXT("An unresolved victim receives the same named mysterious sentence as observers"), NotificationText(Mysterious.ResolveForViewer(VictimIdentity)), FString(TEXT("Renamed Victim was killed mysteriously")));
    TestEqual(TEXT("The mysterious branch retains the default HUD style"), Mysterious.ResolveForViewer(VictimIdentity).Style, ERedFactionMultiplayerHUDNotificationStyle::Default);

    FRedFactionMultiplayerHUDNotificationRow Ordinary;
    Ordinary.PrefixText = TEXT("Red ");
    Ordinary.SuffixText = TEXT("joined");
    Ordinary.Style = ERedFactionMultiplayerHUDNotificationStyle::RedPlayer;
    const auto Unchanged = Ordinary.ResolveForViewer(VictimIdentity);
    TestEqual(TEXT("Existing non-death notification prefixes remain intact"), Unchanged.PrefixText, Ordinary.PrefixText);
    TestEqual(TEXT("Existing non-death notification suffixes remain intact"), Unchanged.SuffixText, Ordinary.SuffixText);
    TestEqual(TEXT("Existing non-death notification colors remain intact"), Unchanged.Style, Ordinary.Style);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerNotificationLifecycleTest,
    "UnrealRed.Network.LocalMultiplayer.NotificationLifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLocalMultiplayerNotificationLifecycleTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FScopedNotificationWorld Fixture, Other;
    if (!TestTrue(TEXT("Notification lifecycle owns authority worlds"), Fixture.Initialize() && Other.Initialize())) { return false; }
    auto* Victim = Fixture.AddPlayer(TEXT("Victim"));
    auto* Killer = Fixture.AddPlayer(TEXT("Killer"));
    auto* Foreign = Other.AddPlayer(TEXT("Foreign"));
    if (!Victim || !Killer || !Foreign) { AddError(TEXT("Lifecycle participants must spawn.")); return false; }
    auto* State = Fixture.State;
    auto* Unidentified = Fixture.World->SpawnActor<ARedFactionMultiplayerPlayerState>();
    if (!TestNotNull(TEXT("An uninitialized roster entry can be represented"), Unidentified)) { return false; }
    State->AddPlayerState(Unidentified);
    TestFalse(TEXT("A roster entry without its stable identity cannot be a victim"), State->AddLocalMultiplayerDeathNotification(Unidentified, Killer, false, false));
    TestFalse(TEXT("A roster entry without its stable identity cannot claim the killer's perspective"), State->AddLocalMultiplayerDeathNotification(Victim, Unidentified, false, false));
    TestFalse(TEXT("Absent victims cannot fabricate feed entries"), State->AddLocalMultiplayerDeathNotification(nullptr, Killer, false, false));
    TestFalse(TEXT("A foreign victim cannot enter this session's queue"), State->AddLocalMultiplayerDeathNotification(Foreign, Killer, false, false));
    TestFalse(TEXT("An explicit foreign killer cannot silently become an unresolved death"), State->AddLocalMultiplayerDeathNotification(Victim, Foreign, false, false));
    State->RemovePlayerState(Killer);
    TestFalse(TEXT("A killer outside the roster cannot enter the queue"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    State->AddPlayerState(Killer);
    State->RemovePlayerState(Victim);
    TestFalse(TEXT("A victim outside the roster cannot enter the queue"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    State->AddPlayerState(Victim);
    State->SetLocalMultiplayerSession(false);
    TestFalse(TEXT("Ordinary preview sessions do not generate LAN deaths"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    State->SetLocalMultiplayerSession(true);
    Fixture.SetPhase(ERedFactionLocalMultiplayerMatchPhase::Loading);
    TestFalse(TEXT("Loading bodies cannot generate a kill feed"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    Fixture.SetPhase(ERedFactionLocalMultiplayerMatchPhase::Intermission);
    TestFalse(TEXT("Intermission cannot append new death notifications"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    Fixture.SetPhase(ERedFactionLocalMultiplayerMatchPhase::Playing);
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::TeamDeathmatch);
    TestFalse(TEXT("The implemented producer remains scoped to Deathmatch"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::Deathmatch);
    State->SetRole(ROLE_SimulatedProxy);
    TestFalse(TEXT("A client cannot author the replicated death queue"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    State->SetRole(ROLE_Authority);
    TestEqual(TEXT("Rejected events leave the queue empty"), State->GetRetailHUDPresentation().NotificationRows.Num(), 0);

    for (int32 Index = 0; Index < 10; ++Index)
    {
        Victim->SetPlayerName(FString::Printf(TEXT("Victim%d"), Index));
        TestTrue(TEXT("An admitted distinct death appends to the bounded shared queue"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    }
    const auto& Presentation = State->GetRetailHUDPresentation();
    TestEqual(TEXT("Death notifications retain RF's maximum of eight shared rows"), Presentation.NotificationRows.Num(), 8);
    TestEqual(TEXT("The newest death occupies the first queue slot"),
        NotificationText(Presentation.NotificationRows[0].ResolveForViewer(FString())), FString(TEXT("Victim9 was killed by Killer")));
    TestEqual(TEXT("The oldest retained death is the eighth newest"),
        NotificationText(Presentation.NotificationRows[7].ResolveForViewer(FString())), FString(TEXT("Victim2 was killed by Killer")));
    const double End = Presentation.NotificationHoldEndServerWorldTimeSeconds;
    TestEqual(TEXT("The existing shared eight-second hold applies to death events"), End, State->GetServerWorldTimeSeconds() + 8.0);
    TestEqual(TEXT("Death notifications remain opaque through the shared deadline"), Presentation.ResolveNotificationAlpha(End), 1.0f);
    TestEqual(TEXT("Death notifications use the existing 750ms fade"), Presentation.ResolveNotificationAlpha(End + 0.375), 0.5f);
    TestEqual(TEXT("Death notifications disappear after that fade"), Presentation.ResolveNotificationAlpha(End + 0.75), 0.0f);

    Fixture.World->TimeSeconds = End + 0.76;
    TestTrue(TEXT("A death after the old queue fades starts a fresh shared hold"), State->AddLocalMultiplayerDeathNotification(Victim, Killer, false, false));
    TestEqual(TEXT("Expired notification rows are retired before the new death"), Presentation.NotificationRows.Num(), 1);
    TestTrue(TEXT("Ordinary notifications still share the same bounded queue"), State->AddRetailHUDNotification(TEXT("Player "), TEXT("joined"), ERedFactionMultiplayerHUDNotificationStyle::White));
    TestEqual(TEXT("Ordinary and death messages coexist in their common ordering"), Presentation.NotificationRows.Num(), 2);
    TestEqual(TEXT("The ordinary message remains the newest row"), NotificationText(Presentation.NotificationRows[0]), FString(TEXT("Player joined")));
    State->ClearRetailHUDNotifications();
    TestEqual(TEXT("Round cleanup clears semantic death rows too"), Presentation.NotificationRows.Num(), 0);
    TestEqual(TEXT("Round cleanup resets the shared hold deadline"), Presentation.NotificationHoldEndServerWorldTimeSeconds, 0.0);
    return !HasAnyErrors();
}
#endif
