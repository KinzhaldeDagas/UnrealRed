#include "RedFactionLocalMultiplayerProbe.h"

#if !UE_BUILD_SHIPPING
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionBrowserCharacter.h"
#include "Components/BoxComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionMultiplayerBotController.h"
#include "RedFactionNativeDirectedRoute.h"
#include "RedFactionNativeAvoidGraph.h"
#include "RedFactionNativeEvasion.h"
#include "RedFactionOriginalPhysicalSpheres.h"
#include "RedFactionNativeGeometryScene.h"
#include "RedFactionNativeRoomVisibility.h"
#include "RedFactionRoomVisibilitySubsystem.h"
#include "RHI.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

class FRedFactionOriginalMPProbeAccess
{
public:
    static bool HasTarget(const ARedFactionBrowserCharacter* Body, const APawn* Target)
    { return Body->PreviewEnemyCombatTargetPawn.Get() == Target && Body->bPreviewEnemyCombatHasLineOfSight; }
    static float Health(const ARedFactionBrowserCharacter* Body) { return Body->CurrentLife; }
    static FString Diagnostic(const ARedFactionBrowserCharacter* Body)
    { return FString::Printf(TEXT("pipeline=%d target=%d los=%d ready=%d weapon=%s dead=%d"),
        int32(Body->GetAIPipeline()),Body->bPreviewEnemyHasCombatTarget,Body->bPreviewEnemyCombatHasLineOfSight,
        Body->bPreviewEnemyWeaponReady,*Body->EquippedWeaponName,Body->IsCombatDead()); }
};

namespace
{
    FTSTicker::FDelegateHandle DevModeProbeTicker;
    int32 Step = 0, ExpectedRound = 0;
    TWeakObjectPtr<ARedFactionBrowserCharacter> OriginalBot;
    FVector InitialBotLocation;
    float InitialPlayerHealth = 0;
    bool SawTarget = false, SawMove = false, SawDamage = false;
    double Deadline = 0;
    TWeakObjectPtr<APawn> PreviousBody;
    int64 PreviousRevision = 0;
    TArray<FString> Identities;

    bool Finish(const bool Success, const FString& Detail)
    {
        UE_LOG(LogTemp, Display, TEXT("RF_DEV_MODE_PROBE_%s step=%d detail=%s"),
            Success ? TEXT("PASS") : TEXT("FAIL"), Step, *Detail);
        FPlatformMisc::RequestExitWithStatus(false, Success ? 0 : 1);
        return false;
    }
    void Advance()
    {
        UE_LOG(LogTemp, Display, TEXT("RF_DEV_MODE_PROBE_STEP_PASS step=%d"), Step);
        ++Step;
        Deadline = FPlatformTime::Seconds() + 150.0;
    }
    bool TickDevModeProbe(float)
    {
        if (FPlatformTime::Seconds() > Deadline) return Finish(false, TEXT("Timed out waiting for production round readiness"));
        UWorld* World = nullptr;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.WorldType == EWorldType::Game && Context.World()) { World = Context.World(); break; }
        auto* PC = World ? Cast<ARedFactionBrowserPlayerController>(World->GetFirstPlayerController()) : nullptr;
        auto* State = World ? World->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
        auto* Session = World && World->GetGameInstance()
            ? World->GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
        if (!PC || !State || !Session || !PC->HasActorBegunPlay()) return true;
        FString Error;
        if (Step == 0)
        {
            using namespace RedFactionNativeEvasion;
            if (Enter(7,1,1,false,-1)!=EEntry::Return || Enter(7,1,2,false,-1)!=EEntry::Restore ||
                Enter(7,1,0,true,7)!=EEntry::Follow || Enter(12,1,0,true,7)!=EEntry::Return ||
                Enter(12,1,0,true,0)!=EEntry::CheckCover || Enter(12,0,0,true,0)!=EEntry::Probes ||
                AfterRoute(7,-1)!=ERoute::ReactionProbes || AfterRoute(7,-2)!=ERoute::Deadline ||
                AfterRoute(12,-2)!=ERoute::LeaveSecondary || AfterRoute(12,0)!=ERoute::Return)
                return Finish(false,TEXT("Mode7/12 dispatch mismatch"));
            auto Cover = MakeShared<FRedFactionNativeGeometryScene>();
            Cover->Vertices = {FVector3f(-2,-2,0),FVector3f(2,-2,0),FVector3f(2,2,0),FVector3f(-2,2,0)};
            auto& Face = Cover->Faces.AddDefaulted_GetRef();
            Face.Vertices = {0,1,2,3};
            Face.BoundsMin = Cover->Vertices[0]; Face.BoundsMax = Cover->Vertices[2];
            Face.Normal = FVector3f(0,0,1); Face.Flags = 0x40;
            Cover->GlobalFaces.Add(0);
            const FVector3f Above(0,0,1), Below(0,0,-1);
            bool Blocked = false;
            if (!QueryRedFactionMode12Cover(Cover,Above,Below,Blocked,Error) || !Blocked ||
                IsRedFactionNativeGeometrySightSegmentObstructed(*Cover,Above,Below))
                return Finish(false,TEXT("Mode12 cover used acquisition mask"));
            Face.Flags = 0x80;
            if (QueryRedFactionMode12Cover(Cover,Above,Below,Blocked,Error))
                return Finish(false,TEXT("Mode12 fabricated alpha"));
            Error.Reset();
            FRedFactionLevelGeometry Geometry;
            Geometry.Rooms.SetNum(5);
            Geometry.Rooms[3].bSkyRoom = true;
            Geometry.Rooms[4].bDetailRoom = true;
            auto& Portal = Geometry.RoomPortals.AddDefaulted_GetRef();
            Portal.RoomA = 0; Portal.RoomB = 1;
            Portal.BoundsMin = FVector(400,0,0); Portal.BoundsMax = FVector(500,100,100);
            FRedFactionNativeRoomVisibility Rooms;
            uint8 Bit = 99;
            bool Reject = false, Available = true;
            int32 Projects = 0;
            const auto Project = [&](const FVector&,const FVector&,bool& Out,FVector4f& Rect)
            { ++Projects; Out = Reject; Rect = FVector4f(1,1,10,10); return Available; };
            const auto Pass = [&](int32 Room) { return Rooms.RenderWorldPass(Room,FVector::ZeroVector,20,20,Project); };
            const auto Read = [&](int32 Room,uint8 Expected) { return Rooms.Read352(Room,Bit) && Bit == Expected; };
            if (!Rooms.Initialize(Geometry) || Rooms.Read352(0,Bit)) return Finish(false,TEXT("Room constructor visibility"));
            Rooms.BeginGroup(1);
            if (!Pass(0) || !Read(0,1) || !Read(1,1) || !Read(2,0) || Projects!=1)
                return Finish(false,TEXT("Room portal traversal"));
            Rooms.BeginGroup(1);
            if (!Pass(2) || !Read(0,1) || !Read(2,1)) return Finish(false,TEXT("Room union lost"));
            Rooms.BeginGroup(2); Reject = true;
            if (!Pass(0) || !Read(1,0) || !Read(2,0)) return Finish(false,TEXT("Room group clear"));
            Available = false;
            if (Pass(0) || Pass(2) || Rooms.Read352(0,Bit)) return Finish(false,TEXT("Partial room group published"));
            Rooms.BeginGroup(3);
            if (!Pass(INDEX_NONE) || !Read(2,1) || !Read(3,0) || !Read(4,0))
                return Finish(false,TEXT("Room null start traversal"));
            UE_LOG(LogTemp,Display,TEXT("RF_DEV_MODE_PROBE_EVASION_ROOM_PASS"));
            FRedFactionOriginalAINavigationScene AvoidScene;
            TArray<FRedFactionNavigationPoint> Points;Points.SetNum(5);
            for (int32 I=0;I<5;++I)
            {
                Points[I].Position=FVector((I+1)*400.0,0,0);
                Points[I].RawFloatAfterPosition=3;Points[I].RawFloatBeforePosition=4;
                if(I<4)Points[I].LinkedPointIndices.Add(I+1);
            }
            if (!AvoidScene.Initialize(Points,Error)) return Finish(false,Error);
            TArray<FVector3f> AvoidPath;float ParentCost=-123;
            const auto Query=[](const FVector3f& A,const FVector3f&,float Radius,bool& Clear)
            { Clear=Radius!=0 || A.X<20;return true; };
            if (FRedFactionNativeAvoidGraph::Search(AvoidScene,FVector3f(0,1,0),FVector3f(-10,1,0),1,2,
                    INDEX_NONE,INDEX_NONE,4,Query,AvoidPath,ParentCost)!=ERedFactionOriginalAIRouteResult::Following ||
                AvoidPath.Num()!=4 || AvoidPath.Last().X!=12 || ParentCost!=245)
                return Finish(false,TEXT("Native avoid graph failed first occluded node / cumulative parent cost"));
            const auto NoCover=[](const FVector3f&,const FVector3f&,float,bool& Clear){Clear=true;return true;};
            if(FRedFactionNativeAvoidGraph::Search(AvoidScene,FVector3f(0,1,0),FVector3f(-10,1,0),1,2,
                    INDEX_NONE,INDEX_NONE,4,NoCover,AvoidPath,ParentCost)!=ERedFactionOriginalAIRouteResult::NoRoute ||
                    !AvoidPath.IsEmpty() || ParentCost!=245)
                return Finish(false,TEXT("Native avoid graph invented a path/cost with no cover"));
            int32 HintSweepCalls=0;
            const auto HintQuery=[&](const FVector3f& A,const FVector3f&,float Radius,bool& Clear)
            {if(Radius!=0)++HintSweepCalls;Clear=A.X<20;return true;};
            if(FRedFactionNativeAvoidGraph::Search(AvoidScene,FVector3f(0,1,0),FVector3f(-10,1,0),1,2,
                    4,INDEX_NONE,4,HintQuery,AvoidPath,ParentCost)!=ERedFactionOriginalAIRouteResult::Following ||
                    HintSweepCalls || AvoidPath.Num()!=2 || ParentCost!=401)
                return Finish(false,TEXT("Native avoid graph lost hint bypass semantics"));
            struct FAvoidTest final : IRedFactionOriginalAIRouteBackend
            {
                FRedFactionOriginalAIRouteBody Body;
                bool Short = false, Retried = false;
                bool GetCurrentBody(FRedFactionOriginalAIRouteBody& Out) override { Out = Body; return true; }
                bool ReadAvoidTarget(FVector3f& P,float& T) override { P = FVector3f(-10,1,0); T = 4; return true; }
                bool ReadAvoidClock(int32& Now) override { Now = 100; return true; }
                bool ArmAvoidRetry() override { Retried = true; return true; }
                bool SphereClearance(const FVector3f& A,const FVector3f&,float R,uint32 Flags,bool& Clear) override
                { Clear = R > 0 || (!Short && A.X < 20); return Flags == 0x45; }
                bool RandomFloat(float,float,float&) override { return false; }
                bool RawRandom(uint32&) override { return false; }
                void ToggleStrafe() override {}
                bool OnArrival(bool&) override { return false; }
            };
            for (int32 Mode : {7,12})
            {
                using E = ERedFactionOriginalAIRouteResult;
                FAvoidTest Backend;
                Backend.Body.OwnerToken = 1;
                Backend.Body.bOrdinaryGrounded = true;
                Backend.Body.AvoidMode = Mode;
                Backend.Body.Radius = 1;
                Backend.Body.Height = 2;
                Backend.Body.RawPosition = Backend.Body.RawReferencePosition = FVector3f(4,0,0);
                auto Scene = MakeShared<FRedFactionOriginalAINavigationScene>();
                FRedFactionOriginalAIRoute Route;
                FVector3f Goal;
                if (!Scene->Initialize(Points,Error) || !Route.Initialize(Scene,0,0,INDEX_NONE,Error) ||
                    Route.BuildAvoidRoute(Backend)!=E::Following || Route.GetCurrentIndex()!=1 ||
                    Route.Update(Backend,Goal)!=E::Following || Route.GetPreviousIndex()!=1 ||
                    Route.GetCurrentIndex()!=2 || Backend.Retried)
                    return Finish(false,TEXT("Avoid route did not replan to indices 1/2"));
                Backend.Short = true;
                if (Route.BuildAvoidRoute(Backend)!=E::Following || Route.GetPathCount()!=2)
                    return Finish(false,TEXT("Initial two-node avoid route rejected"));
                Backend.Body.RawPosition = Backend.Body.RawReferencePosition = FVector3f((Route.GetFirstHint()+1)*4,0,0);
                if (Route.Update(Backend,Goal)!=E::NoRoute || !Backend.Retried || Route.HasRoute())
                    return Finish(false,TEXT("Short avoidance replan missed retry/reset"));
            }
            uint32 Flags = 0x4008;
            int32 Arms = 0, Reloads = 0;
            const auto Arm = [&](int32 Lo,int32 Hi){ ++Arms; return Lo==1500 && Hi==2500; };
            const auto Reload = [&](){ if (Arms==2 && Flags==0x4008) ++Reloads; };
            if (!ToggleCover(1,true,Flags,Arm,Reload) || Flags!=8 || Reloads ||
                !ToggleCover(1,true,Flags,Arm,Reload) || Reloads!=1 || Arms!=2 ||
                !ToggleCover(2,true,Flags,Arm,Reload) || Arms!=2 ||
                !RefreshCover(true,2,0,1) || RefreshCover(true,1,1,2) || !RefreshCover(false,1,0,0) ||
                AdmitsModel(2,1,false,false,0,false) || !AdmitsModel(2,2,false,true,2,false) ||
                AdmitsModel(2,2,false,false,2,false) || AdmitsModel(2,2,false,true,0,true))
                return Finish(false,TEXT("Cover reload order or filtered admission mismatch"));
            {
                using namespace RedFactionOriginalPhysicalSpheres;
                FClassCache Cache;
                Cache.bStandingReady = Cache.bCrouchReady = Cache.bHasCrouch = true;
                Cache.Standing.AddDefaulted();
                Cache.Crouch.AddDefaulted_GetRef().OffsetRF = FVector3f(1,2,3);
                TArray<FBodySphere> Spheres;
                auto& Part = Spheres.AddDefaulted_GetRef();
                Part.RadiusRF = 4;
                Part.SpringConstant = 5;
                if (!UpdateBodyCenters(Cache,true,Spheres,Error) || Spheres[0].OffsetRF!=FVector3f(1,2,3) ||
                    Spheres[0].RadiusRF!=4 || Spheres[0].SpringConstant!=5)
                    return Finish(false,TEXT("Crouch changed physical sphere properties"));
            }
            UE_LOG(LogTemp,Display,TEXT("RF_DEV_MODE_PROBE_AVOID_COVER_RELOAD_PASS"));
            const auto Reenter=[&](const FVector3f&,const FVector3f&,float,bool& Clear)
            {Clear=true;FString Ignored;AvoidScene.Initialize(Points,Ignored);return true;};
            if(FRedFactionNativeAvoidGraph::Search(AvoidScene,FVector3f(0,1,0),FVector3f(-10,1,0),1,2,
                    INDEX_NONE,INDEX_NONE,4,Reenter,AvoidPath,ParentCost)!=ERedFactionOriginalAIRouteResult::OwnerChanged)
                return Finish(false,TEXT("Native avoid graph accepted callback-replaced source scratch"));

            bool Admit = false;
            if (!FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(FVector3f(0,0,0),FVector3f(0,0,0),FVector3f(5,0,0),4,Admit) || !Admit ||
                !FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(FVector3f(0,0,0),FVector3f(-5,0,0),FVector3f(5,0,0),4,Admit) || Admit ||
                !FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(FVector3f(0,2,0),FVector3f(-5,0,0),FVector3f(5,0,0),4,Admit) || !Admit)
                return Finish(false, TEXT("Native avoid segment endpoint escape/crossing/equality contract failed"));

            if (!PC->LoadLevelPreview(TEXT("dm01.rfl"), Error)) return Finish(false, Error);
            PreviousBody = PC->GetPawn();
            PreviousRevision = State->GetSessionSnapshot().SessionRevision;
            Advance(); return true;
        }
        if (Step == 1)
        {
            if (!PC->CanChangeDevGameMode()) return true;
            if (!PC->RestartDevGame(Error)) return Finish(false, Error);
            if (PC->GetPawn() == PreviousBody.Get() || State->GetSessionSnapshot().SessionRevision <= PreviousRevision)
                return Finish(false, TEXT("Plain-level restart did not replace the level and player body"));
            Advance(); return true;
        }
        if (Step == 2)
        {
            if (!PC->CanChangeDevGameMode()) return true;
            // Keep this probe's roster small; the product default fills the level.
            PC->RFBotCount(3);
            if (!PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::Deathmatch, Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (!Session->GetLastError().IsEmpty()) return Finish(false, Session->GetLastError());
        if (Step == 5)
        {
            if (State->GetLocalMultiplayerMatchState().Phase != ERedFactionLocalMultiplayerMatchPhase::Intermission) return true;
            if (State->GetLocalMultiplayerMatchState().EndReason != ERedFactionLocalMultiplayerMatchEndReason::FragLimit)
                return Finish(false, TEXT("Team total did not trigger the frag-limit intermission"));
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->RestartDevGame(Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (!PC->CanChangeDevGameMode() || Session->IsBusy() ||
            State->GetLocalMultiplayerMatchState().Phase != ERedFactionLocalMultiplayerMatchPhase::Playing) return true;
        if (World->GetNetDriver() || World->GetNetMode() != NM_Standalone || !Session->GetHostOptions().bOfflinePractice)
            return Finish(false, TEXT("Offline mode opened a network driver"));
        if (Step == 12)
        {
            auto* PlayerBody = Cast<ARedFactionBrowserCharacter>(PC->GetPawn());
            if (!OriginalBot.IsValid() || !PlayerBody) return Finish(false, TEXT("Original combat lost a participant"));
            if (OriginalBot->GetAIPipeline() != ERedFactionAIPipeline::Original) return Finish(false, TEXT("Bot was forced back to Unreal AI"));
            SawTarget |= FRedFactionOriginalMPProbeAccess::HasTarget(OriginalBot.Get(), PlayerBody);
            const FVector Delta = OriginalBot->GetActorLocation() - InitialBotLocation;
            SawMove |= FMath::Abs(Delta.Y) > 30 || Delta.X < -30;
            SawDamage |= FRedFactionOriginalMPProbeAccess::Health(PlayerBody) < InitialPlayerHealth;
            if (SawTarget && SawMove && SawDamage) return Finish(true, TEXT("Original bot acquired player, strafed/retreated, and dealt real weapon damage; count transitions also passed"));
            if (FPlatformTime::Seconds() > Deadline - 120)
                return Finish(false, FString::Printf(TEXT("Original encounter target=%d move=%d damage=%d %s"),SawTarget,SawMove,SawDamage,
                    *FRedFactionOriginalMPProbeAccess::Diagnostic(OriginalBot.Get())));
            return true;
        }
        if (Step >= 9)
        {
            const int32 ExpectedBots = Step == 9 ? 40 : Step == 10 ? 0 : 3;
            int32 ActualBots = 0;
            for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It) ++ActualBots;
            if (ActualBots != ExpectedBots || State->PlayerArray.Num() != ExpectedBots + 1 ||
                State->GetLocalMultiplayerMatchState().RoundSequence != ExpectedRound)
                return Finish(false, TEXT("Bot count resize lost or duplicated participants"));
            if (Step == 11)
            {
                auto* PlayerBody = Cast<ARedFactionBrowserCharacter>(PC->GetPawn());
                if (!PlayerBody) return Finish(false, TEXT("No player for Original encounter"));
                auto* Floor = World->SpawnActor<AActor>();
                auto* Box = NewObject<UBoxComponent>(Floor);
                Floor->SetRootComponent(Box); Floor->AddInstanceComponent(Box);
                Box->SetBoxExtent(FVector(4000,4000,50));
                Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
                Box->SetCollisionResponseToAllChannels(ECR_Block); Box->RegisterComponent();
                Floor->SetActorLocation(FVector(100000,100000,6000));
                PlayerBody->SetActorLocation(FVector(100800,100000,6150),false,nullptr,ETeleportType::TeleportPhysics);
                PlayerBody->GetCharacterMovement()->StopMovementImmediately();
                InitialPlayerHealth = FRedFactionOriginalMPProbeAccess::Health(PlayerBody);
                for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It)
                {
                    auto* Body = Cast<ARedFactionBrowserCharacter>(It->GetPawn());
                    if (!OriginalBot.IsValid())
                    {
                        OriginalBot = Body;
                        Body->SetActorLocation(FVector(100000,100000,6150),false,nullptr,ETeleportType::TeleportPhysics);
                        Body->SetActorRotation(FRotator::ZeroRotator); Body->GetCharacterMovement()->StopMovementImmediately();
                        Body->SetAIPipeline(ERedFactionAIPipeline::Original);
                        InitialBotLocation = Body->GetActorLocation();
                    }
                    else if (Body) Body->SetPreviewWorldPaused(true);
                }
                auto* Level = State->GetSessionSnapshot().ImportedLevelActor.Get();
                auto* Blocker = World->SpawnActor<AActor>();
                auto* Shape = NewObject<UBoxComponent>(Blocker);
                Blocker->SetRootComponent(Shape); Blocker->AddInstanceComponent(Shape);
                Shape->SetBoxExtent(FVector(50,200,200));
                Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
                Shape->SetCollisionResponseToAllChannels(ECR_Block); Shape->RegisterComponent();
                Blocker->SetActorLocation(FVector(100400,100000,6150));
                int32 A = INDEX_NONE, B = INDEX_NONE; bool Obstructed = true;
                FHitResult Hit;
                const FVector From(100000,100000,6150), To(100800,100000,6150);
                const bool UnrealBlocked = World->LineTraceSingleByChannel(Hit,From,To,ECC_Visibility);
                if (!UnrealBlocked || !Level || !Level->QueryImportedOriginalAIAcquisitionGeometry(From,To,A,B,Obstructed,Error) ||
                    Obstructed || A != INDEX_NONE || B != INDEX_NONE)
                    return Finish(false, TEXT("Native room/sight query substituted UE occluders or nearest-room ownership: ") + Error);
                auto* Renderer = World->GetSubsystem<URedFactionRoomVisibilitySubsystem>();
                uint8 RoomBit = 0;
                if (!Renderer || Renderer->Read352(Level,0,RoomBit) == GUsingNullRHI)
                    return Finish(false,TEXT("Renderer ROOM352 publication disagrees with RHI availability"));
                int32 VisibleRooms = 0;
                if (!GUsingNullRHI)
                {
                    for (int32 Index = 0; Index < Level->ImportedLevel.Rooms.Num(); ++Index)
                    {
                        uint8 Visible = 0;
                        if (!Renderer->Read352(Level, Index, Visible))
                            return Finish(false,TEXT("Incomplete room publication"));
                        const auto& Room = Level->ImportedLevel.Rooms[Index];
                        if (Visible && (Room.bSkyRoom || Room.bDetailRoom))
                            return Finish(false,TEXT("Sky/detail room marked visible"));
                        VisibleRooms += Visible;
                    }
                    if (!VisibleRooms) return Finish(false,TEXT("No visible world rooms"));
                }
                UE_LOG(LogTemp,Display,TEXT("RF_DEV_MODE_PROBE_RENDERER null=%d visible=%d total=%d"),
                    int32(GUsingNullRHI),VisibleRooms,Level->ImportedLevel.Rooms.Num());
                Blocker->Destroy();
                Advance(); return true;
            }
            ExpectedRound++;
            PC->RFBotCount(Step == 9 ? 0 : 3);
            Advance(); return true;
        }
        int32 Bots = 0, Red = 0, Blue = 0;
        TArray<FString> CurrentIdentities;
        for (APlayerState* Player : State->PlayerArray)
        {
            const auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Player);
            if (!RF || !RF->IsReadyForSession(State->GetSessionSnapshot())) return true;
            if (RF->IsABot()) ++Bots;
            if (RF->GetRedFactionTeam() == 0) ++Red;
            if (RF->GetRedFactionTeam() == 1) ++Blue;
            CurrentIdentities.Add(RF->GetSessionPlayerIdentity());
            if (Step >= 4 && RF->GetRedFactionScore() != 0) return Finish(false, TEXT("Round restart retained a score"));
        }
        if (Bots != 3 || State->PlayerArray.Num() != 4) return Finish(false, TEXT("Round restart duplicated or lost participants"));
        int32 BotControllers = 0;
        for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It) ++BotControllers;
        if (BotControllers != 3) return Finish(false, TEXT("Round restart duplicated bot controllers"));
        CurrentIdentities.Sort();
        if (Step == 3) Identities = CurrentIdentities;
        else if (Identities != CurrentIdentities) return Finish(false, TEXT("Mode switch replaced persistent player identities"));
        if (Step >= 4 && State->GetLocalMultiplayerMatchState().RoundSequence != ExpectedRound)
            return Finish(false, TEXT("Restart advanced the round more than once"));
        if (Step == 3)
        {
            if (PC->GetDevGameMode() != ERedFactionMultiplayerHUDMode::Deathmatch || !State->GetRetailHUDPresentation().bMatchTimerActive)
                return Finish(false, TEXT("Deathmatch rules did not start"));
            const int64 Revision = State->GetSessionSnapshot().SessionRevision;
            if (PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::CaptureTheFlag, Error) || Error.IsEmpty() ||
                State->GetSessionSnapshot().SessionRevision != Revision)
                return Finish(false, TEXT("Capture the Flag without flags changed the current match"));
            auto* Remote = World->SpawnActor<ARedFactionBrowserPlayerController>();
            const bool Denied = Remote && !Remote->SetDevGameMode(ERedFactionMultiplayerHUDMode::Disabled, Error);
            if (Remote) Remote->Destroy();
            if (!Denied || State->GetSessionSnapshot().SessionRevision != Revision)
                return Finish(false, TEXT("A non-local controller changed the host's rules"));
            PC->GetPlayerState<ARedFactionMultiplayerPlayerState>()->SetRedFactionScore(7);
            PreviousBody = PC->GetPawn();
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::TeamDeathmatch, Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (Step == 4 || Step == 6)
        {
            if (PC->GetDevGameMode() != ERedFactionMultiplayerHUDMode::TeamDeathmatch || Red != 2 || Blue != 2 ||
                State->GetRetailHUDPresentation().RedTeamScore != 0 || State->GetRetailHUDPresentation().BlueTeamScore != 0)
                return Finish(false, TEXT("Team mode did not reset scores or balance teams"));
            for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It)
            {
                const auto* BotPlayer = It->GetPlayerState<ARedFactionMultiplayerPlayerState>();
                for (APlayerState* Other : State->PlayerArray)
                {
                    const auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Other);
                    if (RF == BotPlayer) continue;
                    if (RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(It->GetPawn(), RF->GetPawn()) !=
                        (BotPlayer->GetRedFactionTeam() != RF->GetRedFactionTeam()))
                        return Finish(false, TEXT("Team bot targeting did not distinguish allies and opponents"));
                }
            }
            if (Step == 4)
            {
                if (PC->GetPawn() == PreviousBody.Get()) return Finish(false, TEXT("Mode switch reused the old player body"));
                // Exercise the actual authority limit path with a team total;
                // individual scores remain below the match limit.
                State->SetRetailTeamScores(State->GetLocalMultiplayerMatchState().FragLimit, 0);
                Advance(); return true;
            }
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::Disabled, Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (Step == 7 || Step == 8)
        {
            if (PC->GetDevGameMode() != ERedFactionMultiplayerHUDMode::Disabled || Red || Blue ||
                State->GetRetailHUDPresentation().bMatchTimerActive)
                return Finish(false, TEXT("Off retained team rules or the match timer"));
            for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It)
                if (!RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(It->GetPawn(), PC->GetPawn()))
                    return Finish(false, TEXT("Unscored Free Play stopped bot opponent admission"));
            if (Step == 8)
            {
                ExpectedRound++;
                PC->RFBotCount(40);
                Advance(); return true;
            }
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->RestartDevGame(Error)) return Finish(false, Error);
            Advance(); return true;
        }
        return Finish(false, TEXT("Unexpected probe stage"));
    }
}

void StartRedFactionDevGameModeProbe()
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("RFDevGameModeProbe"))) return;
    Deadline = FPlatformTime::Seconds() + 150.0;
    DevModeProbeTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickDevModeProbe));
}
void StopRedFactionDevGameModeProbe()
{
    FTSTicker::GetCoreTicker().RemoveTicker(DevModeProbeTicker);
    DevModeProbeTicker.Reset();
}
#else
void StartRedFactionDevGameModeProbe() {}
void StopRedFactionDevGameModeProbe() {}
#endif
