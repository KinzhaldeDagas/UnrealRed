#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionUnrealAudio.h"
#include "RedFactionWeaponPickupActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMatchAnnouncerTest, "UnrealRed.Audio.MatchAnnouncer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMatchAnnouncerTest::RunTest(const FString&)
{
    using FController = ARedFactionBrowserPlayerController;
    uint32 Spoken = 0;
    TArray<int32> Heard;
    for (int32 Seconds = 1800; Seconds >= 0; --Seconds)
        for (int32 Frame = 0; Frame < 3; ++Frame)
            if (const int32 Event = FController::ResolveMatchAnnouncement(Seconds, Spoken); Event != INDEX_NONE) Heard.Add(Event);
    TestTrue(TEXT("One minute, thirty seconds, then ten down to one, each once"),
        Heard == TArray<int32>({81, 82, 77, 76, 75, 74, 73, 72, 71, 70, 69, 68}));
    TestTrue(TEXT("The best score wins"), FController::IsStrictMatchWinner(5, {4, 0}));
    TestFalse(TEXT("A shared first place is no win"), FController::IsStrictMatchWinner(5, {5, 0}));
    return TestFalse(TEXT("A match alone has no winner"), FController::IsStrictMatchWinner(5, {}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionSoundCorrectnessTest, "UnrealRed.Audio.GameplaySoundSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSoundCorrectnessTest::RunTest(const FString&)
{
    FString InstallRoot, Error;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("GameplaySoundSelection requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FFixture
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FFixture()
        {
            if (Instance) Instance->Shutdown();
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UWorld* World = Fixture.World = Fixture.Instance->GetWorld();
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!World || !Install || !TestTrue(TEXT("The installation is accepted"), Install->SetRuntimeInstallRootOverride(InstallRoot, Error)))
        return false;
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    auto* Player = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Controller = World->SpawnActor<ARedFactionBrowserPlayerController>();
    if (!Player || !Controller) return false;
    auto* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
    Fixture.Instance->AddLocalPlayer(LocalPlayer, FPlatformUserId::CreateFromInternalId(0));
    Controller->SetPlayer(LocalPlayer);
    Controller->Possess(Player);
    Player->GetCharacterMovement()->SetMovementMode(MOVE_Flying);
    Player->bLifeInitialized = true;
    Player->CurrentLife = Player->MaximumLife = 100;

    // Materials, straight from the shipped foley.tbl.
    // The request loads the table; a run without an audio device cannot play it.
    Player->PlayStreamedFoleySoundSetAtLocation(TEXT("Metal Footstep"), FVector::ZeroVector, Error);
    const TArray<FString> Steps = {TEXT("Default Footstep"), TEXT("Rock Footstep"), TEXT("Metal Footstep"), TEXT("Water Footstep")};
    using FBody = ARedFactionBrowserCharacter;
    TestEqual(TEXT("Metal floor"), FBody::ResolveRetailMaterialSoundSet(Steps, TEXT("metal")), FString(TEXT("Metal Footstep")));
    TestEqual(TEXT("Rock floor"), FBody::ResolveRetailMaterialSoundSet(Steps, TEXT("rock")), FString(TEXT("Rock Footstep")));
    TestEqual(TEXT("Water"), FBody::ResolveRetailMaterialSoundSet(Steps, TEXT("water")), FString(TEXT("Water Footstep")));
    TestEqual(TEXT("An unauthored material falls back"), FBody::ResolveRetailMaterialSoundSet(Steps, TEXT("glass")), FString(TEXT("Default Footstep")));
    TestTrue(TEXT("A class without sets is silent"), FBody::ResolveRetailMaterialSoundSet({}, TEXT("metal")).IsEmpty());

    // The old weapon goes down, then the new one comes up.
    if (!TestTrue(TEXT("Two real weapons"),
            Player->AcquireWeaponInternal(TEXT("12mm handgun"), FString(), FString(), 32, false, false, Error) &&
            Player->AcquireWeaponInternal(TEXT("Shotgun"), FString(), FString(), 32, false, false, Error)))
    { AddError(Error); return false; }
    const int32 Handgun = Player->FindOwnedWeaponIndexByName(TEXT("12mm handgun"));
    const int32 Shotgun = Player->FindOwnedWeaponIndexByName(TEXT("Shotgun"));
    if (!TestTrue(TEXT("The handgun is in hand"), Player->EquipOwnedWeaponByIndex(Handgun, false, Error))) { AddError(Error); return false; }
    const auto Step = [World](const int32 Count)
    {
        for (int32 Index = 0; Index < Count; ++Index) { ++GFrameCounter; World->Tick(LEVELTICK_All, 1.0f / 60.0f); }
    };
    Step(5);
    TestTrue(TEXT("The switch is accepted"), Player->BeginWeaponSwitch(Shotgun, Error));
    TestTrue(TEXT("The handgun is put away first"), Player->IsEquippedWeaponActionActive(TEXT("holster")));
    TestEqual(TEXT("and stays the equipped weapon meanwhile"), Player->EquippedWeaponIndex, Handgun);
    int32 Frames = 0, HolsterFrames = 0;
    while (Player->EquippedWeaponIndex == Handgun && Frames < 240)
    {
        Step(1);
        ++Frames;
        if (Player->EquippedWeaponIndex == Handgun && Player->IsEquippedWeaponActionActive(TEXT("holster"))) ++HolsterFrames;
    }
    AddInfo(FString::Printf(TEXT("switch took %d frames, holster %d"), Frames, HolsterFrames));
    TestTrue(TEXT("The whole 0.47 s holster action is played"), HolsterFrames >= 25 && HolsterFrames <= 31);
    TestEqual(TEXT("The shotgun arrives"), Player->EquippedWeaponIndex, Shotgun);
    TestTrue(TEXT("with its own draw"), Player->IsEquippedWeaponActionActive(TEXT("draw")));
    TestTrue(TEXT("0.15 s after the holster action"), Frames - HolsterFrames >= 8 && Frames - HolsterFrames <= 13);
    TestTrue(TEXT("Nothing stays pending"), Player->PendingSwitchWeaponName.IsEmpty());

    // Choosing another weapon meanwhile changes the target without a second holster.
    Step(180);
    TestTrue(TEXT("A new switch starts"), Player->BeginWeaponSwitch(Handgun, Error));
    Step(2);
    TestTrue(TEXT("and can be redirected"), Player->BeginWeaponSwitch(Shotgun, Error));
    TestEqual(TEXT("to the last choice"), Player->PendingSwitchWeaponName, FString(TEXT("Shotgun")));
    Player->CurrentLife = 0;
    Player->bCombatDead = true;
    Player->UpdatePendingWeaponSwitch();
    TestTrue(TEXT("Death drops the pending switch"), Player->PendingSwitchWeaponName.IsEmpty());

    // Pickups: weapons and ammunition 12, all others 0.
    auto* Item = World->SpawnActor<ARedFactionWeaponPickupActor>();
    if (!Item) return false;
    Item->bWeaponPickup = true;
    TestEqual(TEXT("Weapon pickup"), Item->ResolveDefaultPickupSoundEvent(), 12);
    Item->bWeaponPickup = false;
    Item->WeaponName = TEXT("Shotgun");
    TestEqual(TEXT("Ammunition pickup"), Item->ResolveDefaultPickupSoundEvent(), 12);
    Item->WeaponName.Reset();
    Item->bRestoresLife = true;
    TestEqual(TEXT("Health pickup"), Item->ResolveDefaultPickupSoundEvent(), 0);
    TArray<FRedFactionGlobalSoundDefinition> Rows;
    if (TestTrue(TEXT("sounds.tbl loads"), FRedFactionGlobalSoundRuntime::LoadDefinitions(World, Rows, Error)) && Rows.Num() > 82)
        for (const int32 Row : {0, 2, 12, 37, 68, 77, 78, 80, 81, 82})
        {
            AddInfo(FString::Printf(TEXT("row %d = %s"), Row, *Rows[Row].FileName));
            TestTrue(TEXT("The event plays its own file"), FRedFactionGlobalSoundRuntime::Play2DEvent(World, Row, Error));
        }
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionUnrealAudioTest, "UnrealRed.Audio.UnrealRooms",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealAudioTest::RunTest(const FString&)
{
    using FAudio = FRedFactionUnrealAudio;
    const float Cell = FAudio::ResolveEcho(TEXT("paddedcell")).DecaySeconds;
    const float Cave = FAudio::ResolveEcho(TEXT("Cave")).DecaySeconds;
    const float Hangar = FAudio::ResolveEcho(TEXT("hangar")).DecaySeconds;
    TestTrue(TEXT("A hangar rings longest, a padded cell hardly"), Cell < 0.5f && Cave > 2.0f && Hangar > Cave);
    TestEqual(TEXT("An unknown room sounds generic"), FAudio::ResolveEcho(TEXT("?")).DecaySeconds,
        FAudio::ResolveEcho(TEXT("generic")).DecaySeconds);

    FSoundAttenuationSettings Sound = FRedFactionGlobalSoundRuntime::BuildRetailPositionedAttenuation(10.0f, 0.8f);
    const float Reach = Sound.GetMaxDimension();
    FAudio::Dress(Sound, true);
    TestTrue(TEXT("Unreal adds walls, air and echo"),
        Sound.bEnableOcclusion && Sound.bAttenuateWithLPF && Sound.bEnableReverbSend);
    TestEqual(TEXT("and keeps how far RF lets the sound carry"), Sound.GetMaxDimension(), Reach);
    const auto* Handgun = FAudio::FindGunshot(TEXT("handgun_fire01.wav"));
    const auto* Silenced = FAudio::FindGunshot(TEXT("Silencer_01.WAV"));
    const auto* Sniper = FAudio::FindGunshot(TEXT("sniper_fire_01.wav"));
    if (!TestTrue(TEXT("Guns have a loudness of their own"), Handgun && Silenced && Sniper)) return false;
    TestTrue(TEXT("A rifle carries furthest, a silenced shot is over soon"),
        Silenced->Reach < 0.5f && Handgun->Reach > 1.0f && Sniper->Reach > Handgun->Reach);
    TestTrue(TEXT("No wall answers a silenced shot"), Silenced->Force == 0.0f && Sniper->Force > Handgun->Force);
    TestNull(TEXT("Other sounds stay as RF made them"), FAudio::FindGunshot(TEXT("fp_glock_draw.wav")));
    FAudio::Dress(Sound, false);
    return TestFalse(TEXT("Original takes all of it away"),
        Sound.bEnableOcclusion || Sound.bAttenuateWithLPF || Sound.bEnableReverbSend);
}

#endif
