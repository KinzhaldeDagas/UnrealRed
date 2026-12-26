#include "RedFactionBrowserHUD.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionImportedLevelActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RedFactionVfFont.h"
#include "ImageUtils.h"
#include "RenderingThread.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "GameFramework/WorldSettings.h"
#include "CanvasTypes.h"
#include "UnrealClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
    struct FHUDRuntimeWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ARedFactionBrowserHUD* HUD = nullptr;
        bool Initialize(FString& Error)
        {
            FString InstallRoot;
            if (!FParse::Value(FCommandLine::Get(),TEXT("RFInstallDir="),InstallRoot))
            { Error=TEXT("HUD runtime test requires RFInstallDir."); return false; }
            Instance=NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World=Instance->GetWorld();
            return World && Instance->GetSubsystem<URedFactionInstallSubsystem>()->SetRuntimeInstallRootOverride(InstallRoot,Error);
        }
        ~FHUDRuntimeWorld()
        {
            if (HUD) HUD->SetCanvas(nullptr,nullptr);
            if (World) World->EndPlay(EEndPlayReason::Quit);
            if (Instance) Instance->Shutdown();
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World); World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr); GEngine->DestroyWorldContext(World);
            }
        }
    };
    struct FHUDSubmissionTarget : FRenderTarget
    {
        virtual FIntPoint GetSizeXY() const override { return FIntPoint(640,480); }
    };
    struct FHUDNativeModeGuard
    {
        bool bPrevious = ARedFactionBrowserHUD::UsesNativePixelHUD();
        ~FHUDNativeModeGuard() { ARedFactionBrowserHUD::SetNativePixelHUD(bPrevious); }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionHUDScopedAmmoWorldTest,
    "UnrealRed.HUD.ScopedAmmoWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FRedFactionHUDScopedAmmoWorldTest::RunTest(const FString& Parameters)
{
    FHUDNativeModeGuard ModeGuard;
    ARedFactionBrowserHUD::SetNativePixelHUD(false);
    FString Error; FHUDRuntimeWorld Fixture;
    if (!TestTrue(TEXT("HUD engine world initializes"),Fixture.Initialize(Error))) { AddError(Error); return false; }
    Fixture.World->InitializeActorsForPlay(FURL()); Fixture.World->BeginPlay(); Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Controller=Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    auto* LocalPlayer=NewObject<ULocalPlayer>(GEngine);
    Fixture.Instance->AddLocalPlayer(LocalPlayer,FPlatformUserId::CreateFromInternalId(0)); Controller->SetPlayer(LocalPlayer);
    auto* Character=Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(); Controller->Possess(Character);
    if (!TestTrue(TEXT("Stock sniper receipt enters real inventory"),Character->AcquireWeaponPickup(TEXT("Sniper Rifle"),FString(),FString(),30,Error)))
    { AddError(Error); return false; }
    FRedFactionWeaponRuntimeProfile Profile;
    for (int32 I=0;I<4;++I)
    {
        Character->GetEquippedWeaponRuntimeProfile(false,Profile);
        if (Profile.WeaponName.Equals(TEXT("Sniper Rifle"),ESearchCase::IgnoreCase)) break;
        Character->CycleEquippedWeapon(1,Error);
    }
    if (!TestTrue(TEXT("Actual sniper is equipped"),Profile.WeaponName.Equals(TEXT("Sniper Rifle"),ESearchCase::IgnoreCase))) return false;
    FActorSpawnParameters Spawn; Spawn.Owner=Controller;
    auto* HUD=Fixture.World->SpawnActor<ARedFactionBrowserHUD>(Spawn); Fixture.HUD=HUD;
    FHUDSubmissionTarget Target;
    FCanvas Backend(&Target,nullptr,Fixture.World,Fixture.World->GetFeatureLevel());
    auto* Canvas=NewObject<UCanvas>(); Canvas->Init(640,480,nullptr,&Backend); HUD->SetCanvas(Canvas,nullptr);
    HUD->EnsureRetailHUDResources();
    if (!TestTrue(TEXT("HUD tables and VF fonts stream from selected install"),HUD->bRetailHUDReady)) return false;
    HUD->RetailHUDActiveProfileWidth=640; HUD->bRetailHUDProfileSelectionAttempted=true;
    HUD->bCaptureRetailStatusDraws=true;
    FRedFactionHUDVisibilitySnapshot Visibility;
    const auto Draw = [&]()
    {
        HUD->CapturedRetailStatusDraws.Reset(); HUD->CapturedRetailCorePasses.Reset();
        HUD->DrawRetailCoreHUD(Character,Visibility);
    };
    const auto Count = [&](UTexture2D* Texture)
    { return HUD->CapturedRetailStatusDraws.FilterByPredicate([Texture](const auto& Entry){return Entry.Key==Texture;}).Num(); };
    auto* AmmoBar=HUD->ResolveWeaponHUDTexture(TEXT("ammo_bar_0.tga"));
    auto* Health=HUD->ResolveWeaponHUDTexture(TEXT("health100_0.tga"));
    if (!TestNotNull(TEXT("Source ammo art resolves"),AmmoBar) || !TestNotNull(TEXT("Source health art resolves"),Health)) return false;
    Draw();
    TestEqual(TEXT("Unzoomed ammo is submitted"),Count(AmmoBar),1);
    TestEqual(TEXT("Unzoomed player status is submitted"),Count(Health),1);
    TestTrue(TEXT("Real core executes ammo then message then player status"),
        HUD->CapturedRetailCorePasses == TArray<FName>({TEXT("WeaponStatus"),TEXT("MissionMessage"),TEXT("PlayerStatus")}));
    TestEqual(TEXT("Native HUD reset begins with opaque ammo visibility"),HUD->RetailWeaponDisplayAlpha,1.0f);
    for (const auto& Entry : HUD->CapturedRetailStatusDraws)
        if (Entry.Key==AmmoBar) TestEqual(TEXT("First ammo draw retains full assembly alpha"),Entry.Value.A,1.0f);
    if (!TestTrue(TEXT("Normal local input starts sniper zoom"),Character->TryToggleEquippedWeaponZoom(Error))) { AddError(Error); return false; }
    Character->TickActor(0.05f,LEVELTICK_All,Character->PrimaryActorTick);
    if (!TestTrue(TEXT("Actual weapon zoom state is positive"),Character->GetEquippedWeaponZoomFactor()>0)) return false;
    Draw();
    TestEqual(TEXT("Positive zoom retains weapon-status draw"),Count(AmmoBar),1);
    TestEqual(TEXT("Positive zoom suppresses player-status draw"),Count(Health),0);
    TestTrue(TEXT("Positive zoom bypasses messages as well as player status"),
        HUD->CapturedRetailCorePasses == TArray<FName>({TEXT("WeaponStatus")}));
    Visibility.bWeaponStatusEnabled=false; Draw();
    TestTrue(TEXT("Disabled weapon status hides scoped ammo independently"),HUD->CapturedRetailStatusDraws.IsEmpty());
    Visibility.bWeaponStatusEnabled=true; Visibility.bMasterEnabled=false; Draw();
    TestTrue(TEXT("Master gate hides scoped ammo"),HUD->CapturedRetailStatusDraws.IsEmpty());
    Visibility.bMasterEnabled=true; Character->ResetEquippedWeaponZoom(); Draw();
    TestEqual(TEXT("Leaving zoom restores player status"),Count(Health),1);
    Visibility.bPlayerStatusEnabled=false; Draw();
    TestEqual(TEXT("Status flag does not hide ammo"),Count(AmmoBar),1);
    TestEqual(TEXT("Status flag hides health"),Count(Health),0);
    TestTrue(TEXT("Status flag keeps ordinary message pass independent"),
        HUD->CapturedRetailCorePasses.Contains(TEXT("MissionMessage")));
    Visibility.bPlayerStatusEnabled=true;
    Character->CycleEquippedWeapon(1,Error); Draw();
    TestEqual(TEXT("Changing weapons does not fabricate a fade from zero"),HUD->RetailWeaponDisplayAlpha,1.0f);
    Controller->UnPossess(); HUD->CapturedRetailCorePasses.Reset(); HUD->CapturedRetailStatusDraws.Reset();
    HUD->DrawHUD();
    TestTrue(TEXT("No live body bypasses the whole ordinary core, including messages"),HUD->CapturedRetailCorePasses.IsEmpty());
    HUD->SetCanvas(nullptr,nullptr);
    UE_LOG(LogTemp,Display,TEXT("RF_HUD_SCOPED_AMMO passed=%d opacity=%.3f zoom_input=exercised core_order=exercised body_gate=exercised"),!HasAnyErrors(),HUD->RetailWeaponDisplayAlpha);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionHUDViewportWorldTest,
    "UnrealRed.HUD.ViewportWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FRedFactionHUDViewportWorldTest::RunTest(const FString& Parameters)
{
    FHUDNativeModeGuard ModeGuard; ARedFactionBrowserHUD::SetNativePixelHUD(false);
    FString Error; FHUDRuntimeWorld Fixture;
    if (!TestTrue(TEXT("Viewport world initializes"),Fixture.Initialize(Error))) { AddError(Error); return false; }
    Fixture.World->InitializeActorsForPlay(FURL()); Fixture.World->BeginPlay(); Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Controller=Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    auto* LocalPlayer=NewObject<ULocalPlayer>(GEngine);
    Fixture.Instance->AddLocalPlayer(LocalPlayer,FPlatformUserId::CreateFromInternalId(0)); Controller->SetPlayer(LocalPlayer);
    auto* Character=Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(); Controller->Possess(Character);
    if (!TestTrue(TEXT("Real handgun receipt supplies source ammo data"),Character->AcquireWeaponPickup(TEXT("12mm handgun"),FString(),FString(),16,Error))) { AddError(Error); return false; }
    FActorSpawnParameters Spawn; Spawn.Owner=Controller;
    auto* HUD=Fixture.World->SpawnActor<ARedFactionBrowserHUD>(Spawn); Fixture.HUD=HUD;
    HUD->EnsureRetailHUDResources();
    if (!TestTrue(TEXT("Viewport test streams original HUD resources"),HUD->bRetailHUDReady)) return false;
    HUD->bCaptureRetailStatusDraws=true;
    auto* Health=HUD->ResolveWeaponHUDTexture(TEXT("health100_0.tga"));
    auto* Ammo=HUD->ResolveWeaponHUDTexture(TEXT("ammo_bar_0.tga"));
    FRedFactionWeaponRuntimeProfile Weapon;
    for (int32 I=0;I<4;++I)
    {
        Character->GetEquippedWeaponRuntimeProfile(false,Weapon);
        if (Weapon.WeaponName.Equals(TEXT("12mm handgun"),ESearchCase::IgnoreCase)) break;
        Character->CycleEquippedWeapon(1,Error);
    }
    UE_LOG(LogTemp,Display,TEXT("RF_HUD_VIEWPORT_WEAPON name=%s reticle=%s"),*Weapon.WeaponName,*Weapon.HUDReticleFileName);
    if (!TestTrue(TEXT("Real handgun selection supplies its authored reticle"),Weapon.WeaponName.Equals(TEXT("12mm handgun"),ESearchCase::IgnoreCase))) return false;
    auto* Reticle=HUD->ResolveWeaponHUDTexture(Weapon.HUDReticleFileName);
    if (!TestNotNull(TEXT("Original health art loads"),Health) || !TestNotNull(TEXT("Original ammo art loads"),Ammo) || !TestNotNull(TEXT("Original reticle loads"),Reticle)) return false;
    // The original art size up to 1280x1024, the same part of the screen above it.
    struct FCase { int32 W,H; float Scale; int32 ProfileWidth; FVector2D Parent; };
    const FCase Cases[] = {
        {640,480,1,640,{0,0}}, {800,600,1,800,{0,0}},
        {1024,768,1,1024,{0,0}}, {1280,1024,1,1280,{0,0}},
        {1280,720,1,800,{0,0}}, {1920,1080,1.0546875f,1280,{0,0}},
        {2560,1440,1.40625f,1280,{0,0}}, {3840,2160,2.109375f,1280,{0,0}}, {3440,1440,1.40625f,1280,{0,0}},
        {5120,1440,1.40625f,1280,{0,0}}, {600,900,0.9375f,640,{0,0}},
        {960,540,1,640,{960,540}}
    };
    const FString Directory=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("Verification/HUDViewport20261027"));
    IFileManager::Get().MakeDirectory(*Directory,true);
    for (const auto& C : Cases)
    {
        auto* Target=NewObject<UTextureRenderTarget2D>();
        const int32 TargetW=C.W+int32(C.Parent.X), TargetH=C.H+int32(C.Parent.Y);
        Target->ClearColor=FLinearColor(0.02f,0.025f,0.03f,1);
        Target->InitCustomFormat(TargetW,TargetH,PF_B8G8R8A8,true); Target->UpdateResourceImmediate(true);
        {
            FCanvas Backend(Target->GameThread_GetRenderTargetResource(),nullptr,Fixture.World,Fixture.World->GetFeatureLevel());
            Backend.PushRelativeTransform(FTranslationMatrix(FVector(C.Parent.X,C.Parent.Y,0)));
            const FMatrix Before=Backend.GetTransform();
            auto* Canvas=NewObject<UCanvas>(); Canvas->Init(C.W,C.H,nullptr,&Backend); HUD->SetCanvas(Canvas,nullptr);
            const float ClipX=Canvas->ClipX, ClipY=Canvas->ClipY;
            HUD->CapturedRetailStatusRects.Reset(); HUD->CapturedRetailGlyphRects.Reset(); HUD->CapturedRetailTextRects.Reset();
            Backend.Clear(Target->ClearColor); HUD->DrawHUD();
            TestEqual(TEXT("Physical viewport width restored"),Canvas->SizeX,C.W);
            TestEqual(TEXT("Physical viewport height restored"),Canvas->SizeY,C.H);
            TestEqual(TEXT("Physical clip width restored"),Canvas->ClipX,ClipX);
            TestEqual(TEXT("Physical clip height restored"),Canvas->ClipY,ClipY);
            TestTrue(TEXT("Parent Canvas transform restored"),Backend.GetTransform().Equals(Before,0.0001));
            TestFalse(TEXT("No widget scope leaks"),HUD->bRetailHUDCanvasScaled);
            const auto FindRect=[&](UTexture2D* Texture)->FBox2D
            {
                for (const auto& Entry : HUD->CapturedRetailStatusRects) if (Entry.Key==Texture) return Entry.Value;
                AddError(TEXT("Missing source texture submission in viewport test.")); return FBox2D(EForceInit::ForceInit);
            };
            const auto HealthRect=FindRect(Health), AmmoRect=FindRect(Ammo), ReticleRect=FindRect(Reticle);
            const FVector2D ExpectedHealth=C.Parent+FVector2D(24,25)*C.Scale;
            // hud.tbl keeps the ammo this far from the right edge.
            const double AmmoFromRight=C.ProfileWidth-HUD->RetailHUDDefinition.Profiles[C.ProfileWidth].Coordinates[6].X;
            const FVector2D ExpectedAmmo=C.Parent+FVector2D(C.W-AmmoFromRight*C.Scale,12*C.Scale);
            TestTrue(TEXT("Health follows fitted source coordinates"),HealthRect.Min.Equals(ExpectedHealth,0.05));
            TestTrue(TEXT("Ammo follows fitted source coordinates"),AmmoRect.Min.Equals(ExpectedAmmo,C.Scale*0.51));
            TestTrue(TEXT("Bitmap width uses common uniform scale"),FMath::IsNearlyEqual(HealthRect.GetSize().X,Health->GetSizeX()*C.Scale,0.05));
            TestTrue(TEXT("Bitmap height uses common uniform scale"),FMath::IsNearlyEqual(HealthRect.GetSize().Y,Health->GetSizeY()*C.Scale,0.05));
            TestTrue(TEXT("Reticle stays at owning viewport center"),ReticleRect.GetCenter().Equals(C.Parent+FVector2D(C.W,C.H)*0.5,C.Scale*0.51));
            TArray<FBox2D> StatusNumbers;
            for (const auto& Entry : HUD->CapturedRetailTextRects) if (Entry.Key==TEXT("100")) StatusNumbers.Add(Entry.Value);
            if (TestEqual(TEXT("Both health and suit values are submitted"),StatusNumbers.Num(),2))
            {
                const auto& Profile=HUD->RetailHUDDefinition.Profiles[C.ProfileWidth];
                for (int32 I=0;I<2;++I)
                {
                    const int32 OriginIndex=I==0 ? 1 : 4;
                    const double CenterX=C.Parent.X+(Profile.Coordinates[OriginIndex].X+Profile.Coordinates[OriginIndex+1].X*0.5)*C.Scale;
                    TestTrue(TEXT("Status number centered in its authored region"),FMath::IsNearlyEqual(StatusNumbers[I].GetCenter().X,CenterX,C.Scale*0.51));
                    TestTrue(TEXT("Health/suit use native small VF height"),FMath::IsNearlyEqual(StatusNumbers[I].GetSize().Y,HUD->RetailHUDSmallFont->GetHeight()*C.Scale,0.05));
                }
                TestTrue(TEXT("Health and suit numbers do not overlap"),StatusNumbers[0].Max.X<=StatusNumbers[1].Min.X);
            }
            if (TestTrue(TEXT("Original VF glyphs are submitted"),!HUD->CapturedRetailGlyphRects.IsEmpty()))
                TestTrue(TEXT("Glyphs scale with bitmap art"),FMath::IsNearlyEqual(HUD->CapturedRetailGlyphRects[0].GetSize().Y,HUD->RetailHUDBigFont->GetHeight()*C.Scale,0.05));
            Backend.Flush_GameThread(true);
            TArray<FColor> Pixels;
            if (!TestTrue(TEXT("Metal HUD pixel readback succeeds"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels))) return false;
            if (C.W==640 || C.W==1920 || C.W==3440 || C.W==600)
            {
                TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(TargetW,TargetH,MakeArrayView(Pixels),PNG);
                TestTrue(TEXT("Rendered HUD PNG saved"),FFileHelper::SaveArrayToFile(PNG,*FPaths::Combine(Directory,FString::Printf(TEXT("hud_%dx%d.png"),C.W,C.H))));
            }
            // Full-screen tint must cover physical margins outside the fitted HUD.
            Character->SetRetailHUDScreenTint(FColor::Blue,255);
            Backend.Clear(Target->ClearColor); HUD->DrawRetailLateHUD(Character); Backend.Flush_GameThread(true);
            TestTrue(TEXT("Tint readback succeeds"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels));
            for (const FIntPoint Point : {FIntPoint(int32(C.Parent.X),int32(C.Parent.Y)),FIntPoint(TargetW-1,TargetH-1)})
                TestEqual(TEXT("Tint covers physical player viewport corner"),Pixels[Point.Y*TargetW+Point.X],FColor::Blue);
            Character->SetRetailHUDScreenTint(FColor::Black,0);
            if (C.W==3440 || C.W==600)
            {
                Backend.Clear(Target->ClearColor); HUD->CapturedRetailStatusRects.Reset(); HUD->DrawPrecisionScope(3);
                auto* Circle=HUD->ResolveWeaponHUDTexture(TEXT("ass2_scope_circle.tga"));
                FBox2D ScopeBounds(EForceInit::ForceInit);
                for (const auto& Entry : HUD->CapturedRetailStatusRects) if (Entry.Key==Circle) ScopeBounds+=Entry.Value;
                TestTrue(TEXT("Scope is centered in physical viewport"),ScopeBounds.GetCenter().Equals(C.Parent+FVector2D(C.W,C.H)*0.5,0.05));
                TestTrue(TEXT("Scope fits width and height without aspect stretch"),ScopeBounds.GetSize().X<=C.W+0.05 && ScopeBounds.GetSize().Y<=C.H+0.05 &&
                    FMath::IsNearlyEqual(ScopeBounds.GetSize().X/ScopeBounds.GetSize().Y,double(Circle->GetSizeX())/Circle->GetSizeY(),0.001));
                Backend.Flush_GameThread(true); Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
                TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(TargetW,TargetH,MakeArrayView(Pixels),PNG);
                TestTrue(TEXT("Rendered scope PNG saved"),FFileHelper::SaveArrayToFile(PNG,*FPaths::Combine(Directory,FString::Printf(TEXT("scope_%dx%d.png"),C.W,C.H))));
            }
            UE_LOG(LogTemp,Display,TEXT("RF_HUD_VIEWPORT size=%dx%d scale=%.4f layout=%d parent=%.1f,%.1f pixel_readback=1"),C.W,C.H,C.Scale,C.ProfileWidth,C.Parent.X,C.Parent.Y);
            HUD->SetCanvas(nullptr,nullptr); Backend.PopTransform();
        }
        Target->ReleaseResource(); FlushRenderingCommands();
    }
    // Native is an explicit mode and retains the old width-only profile rule.
    ARedFactionBrowserHUD::SetNativePixelHUD(true);
    FHUDSubmissionTarget NativeTarget;
    FCanvas NativeBackend(&NativeTarget,nullptr,Fixture.World,Fixture.World->GetFeatureLevel());
    auto* NativeCanvas=NewObject<UCanvas>(); NativeCanvas->Init(1280,720,nullptr,&NativeBackend); HUD->SetCanvas(NativeCanvas,nullptr);
    HUD->CapturedRetailStatusRects.Reset(); HUD->DrawHUD();
    TestEqual(TEXT("Native mode still chooses width-only 1280 profile"),HUD->RetailHUDActiveProfileWidth,1280);
    for (const auto& Entry : HUD->CapturedRetailStatusRects)
        if (Entry.Key==Health) TestTrue(TEXT("Native art stays one pixel per source pixel"),FMath::IsNearlyEqual(Entry.Value.GetSize().X,double(Health->GetSizeX()),0.01));
    NativeCanvas->Init(1920,1080,nullptr,&NativeBackend); HUD->DrawHUD();
    TestEqual(TEXT("Unsupported native width retains prior profile"),HUD->RetailHUDActiveProfileWidth,1280);
    ARedFactionBrowserHUD::SetNativePixelHUD(false); NativeCanvas->Init(640,480,nullptr,&NativeBackend); HUD->DrawHUD();
    TestFalse(TEXT("Live mode/size changes do not leave a stale Canvas scope"),HUD->bRetailHUDCanvasScaled);
    HUD->SetCanvas(nullptr,nullptr);
    UE_LOG(LogTemp,Display,TEXT("RF_HUD_VIEWPORT_COMPLETE passed=%d cases=12 native_switch=exercised"),!HasAnyErrors());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionHUDPersonaWorldTest,
    "UnrealRed.HUD.PersonaWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FRedFactionHUDPersonaWorldTest::RunTest(const FString& Parameters)
{
    FHUDNativeModeGuard ModeGuard; ARedFactionBrowserHUD::SetNativePixelHUD(false);
    FString Error; FHUDRuntimeWorld Fixture;
    if (!TestTrue(TEXT("Persona world initializes"),Fixture.Initialize(Error))) { AddError(Error); return false; }
    Fixture.World->InitializeActorsForPlay(FURL()); Fixture.World->BeginPlay(); Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Controller=Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    auto* LocalPlayer=NewObject<ULocalPlayer>(GEngine);
    Fixture.Instance->AddLocalPlayer(LocalPlayer,FPlatformUserId::CreateFromInternalId(0)); Controller->SetPlayer(LocalPlayer);
    auto* Character=Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(); Controller->Possess(Character);
    Character->GetCharacterMovement()->DisableMovement();
    auto* Level=Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->SetActorTickEnabled(false); // Advance the source clock explicitly below.
    Level->ImportedLevel.LogicalFileName=TEXT("hud_test.rfl");
    Level->AppliedImportedLevelDescriptor.Generation=41;
    FRedFactionLevelEvent& Event=Level->ImportedLevel.Events.AddDefaulted_GetRef();
    Event.EventUid=98701; Event.Kind=ERedFactionLevelEventKind::Message; Event.TypeName=TEXT("Message");
    Level->ImportedLightingEventIndexByUid.Add(Event.EventUid,0);
    const auto Activate=[&](int32 PersonaIndex,const FString& Text)
    {
        Event.RawFloatParameter0=PersonaIndex; Event.RawBooleanParameter0=1;
        Event.ResolvedMessageText=Text; Event.ResolvedMessageAudioFileName.Reset();
        return Level->ActivateImportedMissionEvent(Event.EventUid);
    };
    TestTrue(TEXT("Real mission activation admits a persona"),Activate(4,TEXT("Follow the marked route.")));
    TestTrue(TEXT("Real mission activation admits a separate ordinary caption"),Activate(-1,TEXT("Objective updated")));
    FRedFactionHUDMessageState Persona, Ordinary;
    TestTrue(TEXT("Ordinary caption does not overwrite persona state"),Level->GetPersonaHUDMessage(Persona));
    TestTrue(TEXT("Persona and ordinary channels coexist"),Level->GetOrdinaryHUDMessage(Ordinary));
    TestTrue(TEXT("Activation stamps current imported generation"),Persona.LevelGeneration==41 && Ordinary.LevelGeneration==41);
    const uint64 OriginalSequence=Persona.Sequence;
    FActorSpawnParameters Spawn; Spawn.Owner=Controller;
    auto* HUD=Fixture.World->SpawnActor<ARedFactionBrowserHUD>(Spawn); Fixture.HUD=HUD;
    HUD->EnsureRetailHUDResources(); HUD->bCaptureRetailStatusDraws=true;
    if (!TestTrue(TEXT("Persona resources stream from original install"),HUD->bRetailHUDReady)) return false;
    auto* Portrait=HUD->ResolveWeaponHUDTexture(TEXT("miner_persona_3.tga"));
    if (!TestNotNull(TEXT("Authored Orion portrait resolves"),Portrait)) return false;
    auto* Target=NewObject<UTextureRenderTarget2D>();
    Target->ClearColor=FLinearColor(0.02f,0.025f,0.03f,1);
    FRedFactionHUDVisibilitySnapshot Visibility;
    const FString Directory=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("Verification/HUDPersona20261027"));
    IFileManager::Get().MakeDirectory(*Directory,true);
    for (const FIntPoint Size : {FIntPoint(640,480),FIntPoint(1920,1080)})
    {
        Target->InitCustomFormat(Size.X,Size.Y,PF_B8G8R8A8,true); Target->UpdateResourceImmediate(true);
        FCanvas Backend(Target->GameThread_GetRenderTargetResource(),nullptr,Fixture.World,Fixture.World->GetFeatureLevel());
        auto* Canvas=NewObject<UCanvas>(); Canvas->Init(Size.X,Size.Y,nullptr,&Backend); HUD->SetCanvas(Canvas,nullptr);
        const auto Draw=[&]()
        {
            HUD->CapturedRetailStatusDraws.Reset(); HUD->CapturedRetailStatusRects.Reset(); HUD->CapturedRetailTextRects.Reset();
            Backend.Clear(Target->ClearColor); HUD->DrawRetailMissionMessage(Visibility); Backend.Flush_GameThread(true);
        };
        Draw();
        const float Scale=Size.Y==480 ? 1.0f : Size.Y/1024.0f; const FVector2D Offset=FVector2D::ZeroVector;
        const auto FindText=[&](const FString& Text)->FBox2D
        {
            for (const auto& Entry : HUD->CapturedRetailTextRects) if (Entry.Key==Text) return Entry.Value;
            AddError(TEXT("Missing persona/caption text: ")+Text); return FBox2D(EForceInit::ForceInit);
        };
        const auto Name=FindText(TEXT("Orion")), Body=FindText(TEXT("Follow the marked route.")), Caption=FindText(TEXT("Objective updated"));
        TestTrue(TEXT("Persona name is centered at the native fixed anchor"),FMath::IsNearlyEqual(Name.GetCenter().X,Offset.X+193*Scale,Scale*0.51));
        TestTrue(TEXT("Persona name uses fixed source Y=82"),FMath::IsNearlyEqual(Name.Min.Y,82*Scale,0.05));
        TestTrue(TEXT("Persona body uses source position and common viewport transform"),Body.Min.Equals(Offset+FVector2D(235,16)*Scale,0.05));
        // Half a HUD pixel from the text and a quarter from the rounded screen width.
        TestTrue(TEXT("Caption remains centered independently"),FMath::IsNearlyEqual(Caption.GetCenter().X,Size.X*0.5,Scale*0.76));
        for (const auto& Rect : {Name,Body,Caption})
            TestTrue(TEXT("Name, body and caption use the normal gameplay medium VF font"),FMath::IsNearlyEqual(Rect.GetSize().Y,HUD->RetailHUDMediumFont->GetHeight()*Scale,0.05));
        bool bPortraitSubmitted=false;
        for (const auto& Entry : HUD->CapturedRetailStatusRects) if (Entry.Key==Portrait)
        {
            bPortraitSubmitted=true;
            TestTrue(TEXT("Persona portrait shares fitted source coordinates"),Entry.Value.Min.Equals(Offset+FVector2D(161,14)*Scale,0.05));
        }
        TestTrue(TEXT("Persona portrait is rendered alongside ordinary caption"),bPortraitSubmitted);
        TArray<FColor> Pixels;
        if (!TestTrue(TEXT("Persona Metal pixels read back"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels))) return false;
        TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Size.X,Size.Y,MakeArrayView(Pixels),PNG);
        TestTrue(TEXT("Persona frame saved"),FFileHelper::SaveArrayToFile(PNG,*FPaths::Combine(Directory,FString::Printf(TEXT("persona_%dx%d.png"),Size.X,Size.Y))));

        if (Size.X==1920)
        {
            // Advance source time while renderer admission is closed. The
            // source must retain the record until an admitted fade completes.
            Visibility.bPersonaMessagesEnabled=false;
            Level->UpdateActiveImportedMissionMessage(7); Draw();
            TestTrue(TEXT("Expired hidden persona remains owned by source"),Level->GetPersonaHUDMessage(Persona));
            TestEqual(TEXT("Hidden renderer does not advance persona opacity"),HUD->RetailPersonaOpacity.Current,1.0f);
            TestTrue(TEXT("Hidden persona submits no portrait"),HUD->CapturedRetailStatusRects.IsEmpty());
            TestFalse(TEXT("Ordinary timer expires independently"),Level->GetOrdinaryHUDMessage(Ordinary));
            Visibility.bPersonaMessagesEnabled=true; Draw();
            TestEqual(TEXT("First revealed expired frame remains opaque"),HUD->RetailPersonaOpacity.Current,1.0f);
            TestEqual(TEXT("Revealed completed voice requests fade"),HUD->RetailPersonaOpacity.Target,0.0f);
            const uint64 SavedFrame=GFrameCounter;
            for (int32 I=0;I<3;++I) { ++GFrameCounter; Fixture.World->Tick(LEVELTICK_All,0.125f); Draw(); }
            TestTrue(TEXT("Three admitted eighth-second frames reach half opacity"),FMath::IsNearlyEqual(HUD->RetailPersonaOpacity.Current,0.5f,0.001));
            Visibility.bMasterEnabled=false; Draw();
            TestTrue(TEXT("Master-hidden frame freezes fade"),FMath::IsNearlyEqual(HUD->RetailPersonaOpacity.Current,0.5f,0.001));
            Visibility.bMasterEnabled=true;
            TestTrue(TEXT("Replacement persona activates during fade"),Activate(4,TEXT("Replacement transmission"))); Draw();
            TestEqual(TEXT("Replacement snaps opacity upward"),HUD->RetailPersonaOpacity.Current,1.0f);
            TestFalse(TEXT("Stale completion cannot retire replacement"),Level->RetirePersonaHUDMessage(OriginalSequence,41));
            Level->UpdateActiveImportedMissionMessage(7); Draw();
            for (int32 I=0;I<7;++I) { ++GFrameCounter; Fixture.World->Tick(LEVELTICK_All,0.125f); Draw(); }
            GFrameCounter=SavedFrame;
            TestFalse(TEXT("Completed fade retires source record"),Level->GetPersonaHUDMessage(Persona));
            TestTrue(TEXT("Retired record submits no portrait"),HUD->CapturedRetailStatusRects.IsEmpty());
            Controller->SetRetailHUDLayerEnabled(ERedFactionHUDLayer::PersonaMessages,false);
            TestTrue(TEXT("Nontraining flag-gated activation dispatches"),Activate(4,TEXT("Suppressed transmission")));
            TestFalse(TEXT("Nontraining hidden persona is rejected"),Level->GetPersonaHUDMessage(Persona));
            Level->ImportedLevel.LogicalFileName=TEXT("TRAIN01.RFL");
            TestTrue(TEXT("Training persona activation dispatches with flag disabled"),Activate(4,TEXT("Training transmission")));
            TestTrue(TEXT("Training name exception retains persona"),Level->GetPersonaHUDMessage(Persona));
            Visibility.bPersonaMessagesEnabled=false; Draw();
            TestFalse(TEXT("Training exception also admits portrait rendering"),HUD->CapturedRetailStatusRects.IsEmpty());
            Level->AppliedImportedLevelDescriptor.Generation=42; Draw();
            TestTrue(TEXT("Generation change prevents stale persona rendering"),HUD->CapturedRetailStatusRects.IsEmpty());
            TestFalse(TEXT("Stale generation cannot retire a record"),Level->RetirePersonaHUDMessage(Persona.Sequence,41));
            Level->ReleaseRuntimeMemory();
            TestTrue(TEXT("Scene release clears both presentation channels"),Level->PersonaHUDMessage.Sequence==0 && Level->OrdinaryHUDMessage.Sequence==0);
        }
        HUD->SetCanvas(nullptr,nullptr);
    }
    Target->ReleaseResource(); FlushRenderingCommands();
    UE_LOG(LogTemp,Display,TEXT("RF_HUD_PERSONA passed=%d separate_channels=1 medium_font=1 hidden_expiry=1 fade_replacement=1 generation_teardown=1 live_mixer=unverified"),!HasAnyErrors());
    return !HasAnyErrors();
}
#endif
