#include "RedFactionLocalMultiplayerProbe.h"

#if !UE_BUILD_SHIPPING
#include "AI/Navigation/NavigationBounds.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionAIController.h"
#include "NavigationSystem.h"
#include "NavigationData.h"
#include "NavMesh/RecastNavMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "UObject/UnrealType.h"

// Exercises the production menu/session APIs and the same input edges as a
// player. It creates no replacement level, player body, inventory or score.
class FRedFactionLocalMultiplayerProbeAccess
{
public:
    static bool IsPresented(const ARedFactionBrowserPlayerController* Controller)
    {
        return Controller->PresentedLocalMultiplayerSessionRevision > 0 &&
            !Controller->IsAnyMenuVisible();
    }
    static void Fire(ARedFactionBrowserPlayerController* Controller)
    {
        Controller->BeginHeldWeaponFire(false);
        Controller->ReleaseHeldWeaponFire(false);
    }
    static bool Respawn(ARedFactionBrowserPlayerController* Controller)
    {
        return Controller->TryRequestPlayerRespawn(false);
    }
    static FString BotBrain(const ARedFactionBrowserCharacter* Body)
    {
        const APawn* Target = Body->PreviewEnemyCombatTargetPawn.Get();
        const APlayerState* Player = Target ? Target->GetPlayerState() : nullptr;
        const auto* AI = Cast<ARedFactionAIController>(Body->GetController());
        auto* Nav = UNavigationSystemV1::GetCurrent(Body->GetWorld());
        const ANavigationData* Data = Nav ? Nav->GetNavDataForProps(
            Body->GetNavAgentPropertiesRef(),Body->GetNavAgentLocation()) : nullptr;
        FNavLocation Feet;
        const bool bProjected = Nav && Data && Nav->ProjectPointToNavigation(
            Body->GetNavAgentLocation(),Feet,FVector(100,100,250),Data);
        FVector CoverDestination;
        bool bCoverArrived = false;
        const bool bOwnedCover = AI && AI->GetUnrealCoverMoveState(CoverDestination,bCoverArrived);
        const auto* Recast = Cast<ARecastNavMesh>(Data);
        TArray<FNavTileRef> Tiles;
        if (Recast) { Recast->GetAllNavMeshTiles(Tiles); }
        return FString::Printf(TEXT("target=%s los=%d cover=%d tactical=%d ai=%d move=%d nav=%d dynamic=%d projected=%d navfeet=%s navstatic=%d navlocked=%d navbounds=%d navbuilding=%d navtiles=%d lastdamage=%.3f coverowned=%d coverarrived=%d coverdest=%s"),
            Player ? *Player->GetPlayerName() : TEXT("none"),
            Body->bPreviewEnemyCombatHasLineOfSight ? 1 : 0,
            Body->bPreviewEnemyAltAITakingCover ? 1 : 0,
            Body->bPreviewEnemyAltAIHasTacticalDestination ? 1 : 0,
            AI ? 1 : 0,AI ? static_cast<int32>(AI->GetMoveStatus()) : -1,
            Data ? 1 : 0,Data && Data->SupportsRuntimeGeneration() ? 1 : 0,
            bProjected ? 1 : 0,*Feet.Location.ToCompactString(),
            UNavigationSystemV1::IsNavigationSystemStatic() ? 1 : 0,
            Nav && Nav->IsNavigationBuildingLocked() ? 1 : 0,
            Nav ? Nav->GetNavigationBounds().Num() : 0,
            Nav && Nav->IsNavigationBuildInProgress() ? 1 : 0,Tiles.Num(),
            Body->PreviewEnemyTargetLastDamageTimeSeconds,bOwnedCover ? 1 : 0,
            bCoverArrived ? 1 : 0,*CoverDestination.ToCompactString());
    }

    static ARedFactionBrowserCharacter* NamedLivingBody(UWorld* World,const FString& Name)
    {
        for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
        {
            const APlayerState* Player = It->GetPlayerState();
            if (Player && Player->GetPlayerName() == Name && !It->IsCombatDead()) { return *It; }
        }
        return nullptr;
    }

    static void ResetDuelBrain(ARedFactionBrowserCharacter* Body)
    {
        // Test encounter setup uses the existing lifecycle reset. No sensory
        // stimulus, selected target, inventory or score is injected here.
        Body->ResetPreviewEnemyAIForPipelineChange();
        if (auto* AI = Cast<ARedFactionAIController>(Body->GetController()))
        {
            AI->SetAIPipeline(ERedFactionAIPipeline::Unreal);
        }
    }

    static bool PrepareBotDuel(UWorld* World,FString& OutError)
    {
        auto* State = World->GetGameState<ARedFactionMultiplayerGameState>();
        auto* Level = State ? State->GetSessionSnapshot().ImportedLevelActor.Get() : nullptr;
        auto* Victim = NamedLivingBody(World,TEXT("Bot 1"));
        auto* Shooter = NamedLivingBody(World,TEXT("Bot 2"));
        auto* Nav = UNavigationSystemV1::GetCurrent(World);
        const ANavigationData* Data = Nav && Victim ? Nav->GetNavDataForProps(
            Victim->GetNavAgentPropertiesRef(),Victim->GetNavAgentLocation()) : nullptr;
        if (!Level || !Level->IsImportedLevelReadyForNetworkGameplay() || !Victim || !Shooter || !Data)
        {
            OutError = TEXT("A ready imported floor and two living production bots are required.");
            return false;
        }
        FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionLocalMultiplayerProbeDuel),true);
        for (TActorIterator<APawn> It(World); It; ++It) { Query.AddIgnoredActor(*It); }
        const float HalfHeight = FMath::Max(Victim->GetSimpleCollisionHalfHeight(),Shooter->GetSimpleCollisionHalfHeight());
        const float Radius = FMath::Max(Victim->GetSimpleCollisionRadius(),Shooter->GetSimpleCollisionRadius());
        const FVector Lift(0,0,HalfHeight + 8);
        const auto ClearBody = [&](const FVector& Foot)
        {
            return !World->OverlapBlockingTestByChannel(Foot+Lift,FQuat::Identity,ECC_Pawn,
                FCollisionShape::MakeCapsule(Radius,HalfHeight),Query);
        };
        FVector VictimFoot,ShooterFoot,ParkFoot;
        float BestParkDistance = 0;
        for (const FRedFactionRespawnPoint& Point : Level->ImportedLevel.RespawnPoints)
        {
            FNavLocation First;
            if (!Nav->ProjectPointToNavigation(Point.Position,First,FVector(100,100,300),Data) || !ClearBody(First.Location)) { continue; }
            for (int32 Angle = 0; Angle < 8; ++Angle)
            {
                const FVector Direction = FVector::ForwardVector.RotateAngleAxis(Angle*45.0f,FVector::UpVector);
                FNavLocation Second;
                if (!Nav->ProjectPointToNavigation(First.Location+Direction*650,Second,FVector(100,100,100),Data) ||
                    !ClearBody(Second.Location) || FMath::Abs(First.Location.Z-Second.Location.Z)>60 ||
                    FVector::Dist2D(First.Location,Second.Location)<500) { continue; }
                FHitResult Hit;
                if (World->LineTraceSingleByChannel(Hit,First.Location+Lift+FVector(0,0,54),
                        Second.Location+Lift+FVector(0,0,46),ECC_Visibility,Query)) { continue; }
                for (const FRedFactionRespawnPoint& Park : Level->ImportedLevel.RespawnPoints)
                {
                    FNavLocation ProjectedPark;
                    if (!Nav->ProjectPointToNavigation(Park.Position,ProjectedPark,FVector(100,100,300),Data) || !ClearBody(ProjectedPark.Location)) { continue; }
                    const float Separation = FMath::Min(FVector::Dist2D(ProjectedPark.Location,First.Location),
                        FVector::Dist2D(ProjectedPark.Location,Second.Location));
                    // Fresh listeners cannot see humans outside the profile's
                    // initial sight radius; park only on an actual authored floor.
                    if (Separation>4000 && Separation>BestParkDistance)
                    {
                        BestParkDistance=Separation;
                        VictimFoot=First.Location;ShooterFoot=Second.Location;ParkFoot=ProjectedPark.Location;
                    }
                }
            }
        }
        if (BestParkDistance<=0)
        {
            OutError = TEXT("No clear projected duel corridor with a distant authored human spawn was found.");
            return false;
        }
        int32 HumanOrdinal = 0;
        for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
        {
            if (It->IsLocalMultiplayerBot() || It->IsCombatDead() || !It->GetPlayerState()) { continue; }
            FNavLocation Park;
            if (!Nav->ProjectPointToNavigation(ParkFoot+FVector(0,HumanOrdinal++*120,0),Park,FVector(100,100,150),Data))
            {
                OutError = TEXT("The human observer's separate authored floor could not be projected.");
                return false;
            }
            It->SetActorLocation(Park.Location+FVector(0,0,It->GetSimpleCollisionHalfHeight()+8),false,nullptr,ETeleportType::TeleportPhysics);
            It->GetCharacterMovement()->StopMovementImmediately();
            It->ForceNetUpdate();
        }
        const FVector Direction = (ShooterFoot-VictimFoot).GetSafeNormal2D();
        const FRotator Facing = (-Direction).Rotation();
        Victim->SetActorLocation(VictimFoot+FVector(0,0,Victim->GetSimpleCollisionHalfHeight()+8),false,nullptr,ETeleportType::TeleportPhysics);
        Shooter->SetActorLocation(ShooterFoot+FVector(0,0,Shooter->GetSimpleCollisionHalfHeight()+8),false,nullptr,ETeleportType::TeleportPhysics);
        for (auto* Body : {Victim,Shooter})
        {
            Body->SetActorRotation(Facing);
            if (Body->GetController()) { Body->GetController()->SetControlRotation(Facing); }
            ResetDuelBrain(Body);
            Body->ForceNetUpdate();
        }
        UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_DUEL time=%.3f victim=Bot1 shooter=Bot2 behind_dot=%.3f separation=%.2f human_distance=%.2f victimpos=%s shooterpos=%s"),
            World->GetTimeSeconds(),FVector::DotProduct(Victim->GetActorForwardVector(),Direction),
            FVector::Dist2D(VictimFoot,ShooterFoot),BestParkDistance,
            *Victim->GetActorLocation().ToCompactString(),*Shooter->GetActorLocation().ToCompactString());
        OutError.Reset();
        return true;
    }

    static bool HitBotFromBehind(UWorld* World,FString& OutError)
    {
        auto* Victim = NamedLivingBody(World,TEXT("Bot 1"));
        auto* Shooter = NamedLivingBody(World,TEXT("Bot 2"));
        if (!Victim || !Shooter) { OutError=TEXT("Both production duel bodies must still be living.");return false; }
        const FVector ToShooter = (Shooter->GetActorLocation()-Victim->GetActorLocation()).GetSafeNormal2D();
        const FRotator Facing = (-ToShooter).Rotation();
        Victim->SetActorRotation(Facing);
        if (Victim->GetController()) { Victim->GetController()->SetControlRotation(Facing); }
        ResetDuelBrain(Victim);
        UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_BOT_HIT time=%.3f victim=Bot1 source=Bot2 behind_dot=%.3f prior_lastdamage=%.3f"),
            World->GetTimeSeconds(),FVector::DotProduct(Victim->GetActorForwardVector(),ToShooter),
            Victim->PreviewEnemyTargetLastDamageTimeSeconds);
        return Victim->ApplyDecodedWeaponDamage(5,TEXT("energy"),Shooter,OutError);
    }

    static bool NavigationDiagnostics(UWorld* World)
    {
        auto* Nav = UNavigationSystemV1::GetCurrent(World);
        auto* State = World ? World->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
        auto* Level = State ? State->GetSessionSnapshot().ImportedLevelActor.Get() : nullptr;
        const auto* Data = Nav ? Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) : nullptr;
        const auto* Recast = Cast<ARecastNavMesh>(Data);
        TArray<FNavTileRef> Tiles;
        int32 Polygons = 0;
        if (Recast)
        {
            Recast->GetAllNavMeshTiles(Tiles);
            for (const FNavTileRef Tile : Tiles)
            {
                TArray<FNavPoly> TilePolygons;
                Recast->GetPolysInTile(Tile,TilePolygons);
                Polygons += TilePolygons.Num();
            }
        }
        const FBoolProperty* AutoCreateProperty = Nav
            ? FindFProperty<FBoolProperty>(Nav->GetClass(),TEXT("bAutoCreateNavigationData")) : nullptr;
        const int32 AutoCreate = AutoCreateProperty
            ? (AutoCreateProperty->GetPropertyValue_InContainer(Nav) ? 1 : 0) : -1;
        UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_NAV system=%s data=%s static=%d auto=%d locked=%d building=%d bounds=%d tiles=%d polys=%d meshbounds=%s radius=%.2f height=%.2f slope=%.2f cell=%.2f cellheight=%.2f"),
            *GetNameSafe(Nav),*GetNameSafe(Data),UNavigationSystemV1::IsNavigationSystemStatic() ? 1 : 0,
            AutoCreate,
            Nav && Nav->IsNavigationBuildingLocked() ? 1 : 0,
            Nav && Nav->IsNavigationBuildInProgress() ? 1 : 0,
            Nav ? Nav->GetNavigationBounds().Num() : 0,Tiles.Num(),Polygons,
            Recast ? *Recast->GetNavMeshBounds().ToString() : TEXT("none"),
            Recast ? Recast->AgentRadius : 0.0f,Recast ? Recast->AgentHeight : 0.0f,
            Recast ? Recast->AgentMaxSlope : 0.0f,
            Recast ? Recast->GetCellSize(ENavigationDataResolution::Default) : 0.0f,
            Recast ? Recast->GetCellHeight(ENavigationDataResolution::Default) : 0.0f);
        if (Nav)
        {
            for (const FNavigationBounds& Bounds : Nav->GetNavigationBounds())
            {
                UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_NAV_BOUND id=%u box=%s"),
                    Bounds.UniqueID,*Bounds.AreaBox.ToString());
            }
        }
        if (!Level) { return Nav != nullptr; }
        auto* Mesh = Level->ProceduralMeshComponent.Get();
        UBodySetup* BodySetup = Mesh ? Mesh->GetBodySetup() : nullptr;
        int32 CollisionSections = 0;
        int32 Triangles = 0;
        int32 UpwardTriangles = 0;
        int32 DownwardTriangles = 0;
        int32 OpposedNormals = 0;
        if (Mesh)
        {
            for (int32 Index = 0; Index < Mesh->GetNumSections(); ++Index)
            {
                if (const FProcMeshSection* Section = Mesh->GetProcMeshSection(Index))
                {
                    CollisionSections += Section->bEnableCollision ? 1 : 0;
                    Triangles += Section->bEnableCollision ? Section->ProcIndexBuffer.Num() / 3 : 0;
                    if (Section->bEnableCollision)
                    {
                        for (int32 Triangle = 0; Triangle + 2 < Section->ProcIndexBuffer.Num(); Triangle += 3)
                        {
                            const int32 A = Section->ProcIndexBuffer[Triangle];
                            const int32 B = Section->ProcIndexBuffer[Triangle + 1];
                            const int32 C = Section->ProcIndexBuffer[Triangle + 2];
                            if (!Section->ProcVertexBuffer.IsValidIndex(A) ||
                                !Section->ProcVertexBuffer.IsValidIndex(B) ||
                                !Section->ProcVertexBuffer.IsValidIndex(C)) { continue; }
                            const FVector Cross = FVector::CrossProduct(
                                Section->ProcVertexBuffer[B].Position - Section->ProcVertexBuffer[A].Position,
                                Section->ProcVertexBuffer[C].Position - Section->ProcVertexBuffer[A].Position).GetSafeNormal();
                            UpwardTriangles += Cross.Z > 0.5f ? 1 : 0;
                            DownwardTriangles += Cross.Z < -0.5f ? 1 : 0;
                            OpposedNormals += FVector::DotProduct(Cross,Section->ProcVertexBuffer[A].Normal) < -0.5f ? 1 : 0;
                        }
                    }
                }
            }
        }
        UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_NAV_GEOMETRY mesh=%s registered=%d canaffectnav=%d navrelevant=%d collision=%d pawnresponse=%d physics=%d body=%d physicsmeshes=%d doublesided=%d traceflag=%d cookedtrimeshes=%d slopebehavior=%d slopeangle=%.2f sections=%d collisionsections=%d triangles=%d upwardtri=%d downwardtri=%d opposednormals=%d bounds=%s"),
            *GetNameSafe(Mesh),Mesh && Mesh->IsRegistered() ? 1 : 0,
            Mesh && Mesh->CanEverAffectNavigation() ? 1 : 0,
            Mesh && Mesh->IsNavigationRelevant() ? 1 : 0,
            Mesh ? static_cast<int32>(Mesh->GetCollisionEnabled()) : -1,
            Mesh ? static_cast<int32>(Mesh->GetCollisionResponseToChannel(ECC_Pawn)) : -1,
            Mesh && Mesh->IsPhysicsStateCreated() ? 1 : 0,BodySetup ? 1 : 0,
            BodySetup && BodySetup->bCreatedPhysicsMeshes ? 1 : 0,
            BodySetup && BodySetup->bDoubleSidedGeometry ? 1 : 0,
            BodySetup ? static_cast<int32>(BodySetup->GetCollisionTraceFlag()) : -1,
            BodySetup ? BodySetup->TriMeshGeometries.Num() : 0,
            BodySetup ? static_cast<int32>(BodySetup->WalkableSlopeOverride.GetWalkableSlopeBehavior()) : -1,
            BodySetup ? BodySetup->WalkableSlopeOverride.GetWalkableSlopeAngle() : 0.0f,
            Mesh ? Mesh->GetNumSections() : 0,CollisionSections,Triangles,
            UpwardTriangles,DownwardTriangles,OpposedNormals,
            Mesh ? *Mesh->Bounds.GetBox().ToString() : TEXT("none"));
        FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionLocalMultiplayerProbeFloor),true);
        for (TActorIterator<APawn> It(World); It; ++It) { Query.AddIgnoredActor(*It); }
        int32 ProjectedCount = 0;
        int32 FloorCount = 0;
        int32 UpwardFloorCount = 0;
        int32 Ordinal = 0;
        for (const FRedFactionRespawnPoint& Point : Level->ImportedLevel.RespawnPoints)
        {
            FNavLocation Projected;
            const bool bProjected = Nav && Data && Nav->ProjectPointToNavigation(
                Point.Position,Projected,FVector(100,100,300),Data);
            ProjectedCount += bProjected ? 1 : 0;
            FHitResult Hit;
            const bool bFloor = World->LineTraceSingleByChannel(Hit,
                Point.Position + FVector(0,0,100),Point.Position - FVector(0,0,1000),
                ECC_Visibility,Query);
            FloorCount += bFloor ? 1 : 0;
            UpwardFloorCount += bFloor && Hit.ImpactNormal.Z > 0.5f ? 1 : 0;
            UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_NAV_SPAWN index=%d foot=%s projected=%d projectedfoot=%s floor=%d floorpoint=%s normal=%s actor=%s"),
                Ordinal++,*Point.Position.ToCompactString(),bProjected ? 1 : 0,
                *Projected.Location.ToCompactString(),bFloor ? 1 : 0,
                *Hit.ImpactPoint.ToCompactString(),*Hit.ImpactNormal.ToCompactString(),*GetNameSafe(Hit.GetActor()));
        }
        UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_NAV_SPAWNS total=%d projected=%d floor=%d upwardfloor=%d"),
            Ordinal,ProjectedCount,FloorCount,UpwardFloorCount);
        return Nav != nullptr && Data != nullptr;
    }
};

namespace
{
    FTSTicker::FDelegateHandle ProbeTicker;
    FString ControlFile;
    FString PlayerName;
    int32 LastSerial = 0;
    FString LastState;
    double LastSample = -1;
    double NextFire = 0;
    bool bFiring = false;
    TWeakObjectPtr<UWorld> ObservedWorld;

    ARedFactionBrowserCharacter* FindBody(UWorld* World, const FString& Name)
    {
        for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
        {
            const APlayerState* State = It->GetPlayerState();
            if (State && State->GetPlayerName() == Name && !It->IsCombatDead()) { return *It; }
        }
        return nullptr;
    }

    bool TickProbe(float)
    {
        if (!GEngine) { return true; }
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || !World->IsGameWorld() || !World->HasBegunPlay()) { continue; }
            auto* Controller = Cast<ARedFactionBrowserPlayerController>(World->GetFirstPlayerController());
            if (!Controller || !Controller->IsLocalPlayerController()) { continue; }
            if (ObservedWorld.Get() != World)
            {
                ObservedWorld = World;
                LastState.Reset();
                LastSample = -1;
                bFiring = false;
            }
            FString Input;
            if (FFileHelper::LoadFileToString(Input,*ControlFile))
            {
                TArray<FString> Words;
                Input.ParseIntoArrayWS(Words);
                const int32 Serial = Words.Num() > 0 ? FCString::Atoi(*Words[0]) : 0;
                if (Serial > LastSerial && Words.Num() > 1)
                {
                    LastSerial = Serial;
                    const FString& Action = Words[1];
                    FString Error;
                    bool Accepted = false;
                    if (Action == TEXT("host") && Words.Num() >= 6)
                    {
                        const int32 Bots = Words.Num() > 6 ? FCString::Atoi(*Words[6]) : 0;
                        const int32 FragLimit = Words.Num() > 7 ? FCString::Atoi(*Words[7]) : 30;
                        const int32 TimeLimitMinutes = Words.Num() > 8 ? FCString::Atoi(*Words[8]) : 30;
                        Accepted = Controller->HostLocalMultiplayerGame(
                            Words[2],PlayerName,FCString::Atoi(*Words[3]),
                            FCString::Atoi(*Words[4]),Error,Bots,
                            Words[5] == TEXT("Hard") ? ERedFactionMultiplayerBotSkill::Hard :
                            Words[5] == TEXT("Easy") ? ERedFactionMultiplayerBotSkill::Easy : ERedFactionMultiplayerBotSkill::Normal,
                            FragLimit,TimeLimitMinutes);
                    }
                    else if (Action == TEXT("join") && Words.Num() > 2)
                    {
                        Accepted = Controller->JoinLocalMultiplayerGame(Words[2],PlayerName,Error);
                    }
                    else if (Action == TEXT("leave"))
                    {
                        Accepted = Controller->LeaveLocalMultiplayerGame(Error);
                    }
                    else if (Action == TEXT("fire"))
                    {
                        Accepted = FRedFactionLocalMultiplayerProbeAccess::IsPresented(Controller);
                        bFiring = Accepted;
                        NextFire = 0;
                    }
                    else if (Action == TEXT("stop"))
                    {
                        bFiring = false;
                        Accepted = true;
                    }
                    else if (Action == TEXT("respawn"))
                    {
                        Accepted = FRedFactionLocalMultiplayerProbeAccess::Respawn(Controller);
                    }
                    else if (Action == TEXT("navdiag"))
                    {
                        Accepted = FRedFactionLocalMultiplayerProbeAccess::NavigationDiagnostics(World);
                    }
                    else if (Action == TEXT("aim") && Words.Num() > 2)
                    {
                        ARedFactionBrowserCharacter* Target = FindBody(World,Words[2]);
                        if (Target && Controller->GetPawn())
                        {
                            FVector Eye; FRotator Rotation;
                            Controller->GetPlayerViewPoint(Eye,Rotation);
                            Controller->SetControlRotation((Target->GetActorLocation()-Eye).Rotation());
                            Accepted = true;
                        }
                    }
                    else if (Action == TEXT("pose") && World->GetNetMode() == NM_ListenServer)
                    {
                        auto* Host = FindBody(World,TEXT("Host"));
                        auto* Peer = FindBody(World,TEXT("ClientOne"));
                        if (Host && Peer)
                        {
                            const FVector Forward = Controller->GetControlRotation().Vector().GetSafeNormal2D();
                            const FVector Base = Host->GetActorLocation();
                            Peer->SetActorLocation(Base+Forward*180,false,nullptr,ETeleportType::TeleportPhysics);
                            Host->GetCharacterMovement()->StopMovementImmediately();
                            Peer->GetCharacterMovement()->StopMovementImmediately();
                            Accepted = true;
                        }
                    }
                    else if (Action == TEXT("botduel") && World->GetNetMode() == NM_ListenServer)
                    {
                        Accepted = FRedFactionLocalMultiplayerProbeAccess::PrepareBotDuel(World,Error);
                    }
                    else if (Action == TEXT("bothit") && World->GetNetMode() == NM_ListenServer)
                    {
                        Accepted = FRedFactionLocalMultiplayerProbeAccess::HitBotFromBehind(World,Error);
                    }
                    else if (Action == TEXT("aipose") && World->GetNetMode() == NM_ListenServer)
                    {
                        auto* Peer = FindBody(World,TEXT("ClientOne"));
                        if (Peer)
                        {
                            const FVector Base = Peer->GetActorLocation();
                            const FVector Forward = Peer->GetActorForwardVector().GetSafeNormal2D();
                            for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
                            {
                                if (It->IsLocalMultiplayerBot() && !It->IsCombatDead())
                                {
                                    It->SetActorLocation(Base+Forward*650,false,nullptr,ETeleportType::TeleportPhysics);
                                    It->SetActorRotation((-Forward).Rotation());
                                    It->ForceNetUpdate();
                                    Accepted = true;
                                }
                            }
                            if (auto* Host = FindBody(World,TEXT("Host")))
                            {
                                Host->SetActorLocation(Base-Forward*10000,false,nullptr,ETeleportType::TeleportPhysics);
                                Host->ForceNetUpdate();
                            }
                        }
                    }
                    else if ((Action == TEXT("pressure") || Action == TEXT("killbot")) &&
                        World->GetNetMode() == NM_ListenServer)
                    {
                        for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
                        {
                            if (!It->IsLocalMultiplayerBot() || It->IsCombatDead()) { continue; }
                            FRedFactionHUDStatusSnapshot Before;
                            It->GetRetailHUDStatusSnapshot(Before);
                            const float Damage = Before.CurrentArmor*2+Before.CurrentLife*
                                (Action == TEXT("pressure") ? 0.8f : 2.0f);
                            Accepted = It->ApplyDecodedWeaponDamage(Damage,TEXT("energy"),
                                FindBody(World,TEXT("ClientOne")),Error);
                            break;
                        }
                    }
                    UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_COMMAND serial=%d action=%s accepted=%d error=%s"),
                        Serial,*Action,Accepted ? 1 : 0,*Error);
                }
            }
            if (bFiring && World->GetTimeSeconds() >= NextFire)
            {
                if (FRedFactionLocalMultiplayerProbeAccess::IsPresented(Controller))
                {
                    FRedFactionLocalMultiplayerProbeAccess::Fire(Controller);
                }
                NextFire = World->GetTimeSeconds()+0.3;
            }
            if (World->GetTimeSeconds()-LastSample < 0.25) { continue; }
            LastSample = World->GetTimeSeconds();
            const auto* State = World->GetGameState<ARedFactionMultiplayerGameState>();
            const auto* LocalSession = World->GetGameInstance()
                ? World->GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
            FString Snapshot = FString::Printf(TEXT("name=%s mode=%d local=%d ready=%d presented=%d active=%d menu=%d level=%s players=%d generation=%lld bytes=%lld hash=%lld revision=%lld"),
                *PlayerName,static_cast<int32>(World->GetNetMode()),
                State && State->IsLocalMultiplayerSession() ? 1 : 0,
                State ? State->GetReadyPlayerCount() : 0,
                FRedFactionLocalMultiplayerProbeAccess::IsPresented(Controller) ? 1 : 0,
                LocalSession && LocalSession->IsSessionActive() ? 1 : 0,
                Controller->IsRedFactionMainMenuVisible() ? 1 : 0,
                State ? *State->GetSessionSnapshot().LevelIdentity.LogicalLevelFileName : TEXT("none"),
                State ? State->PlayerArray.Num() : 0,
                State ? State->GetSessionSnapshot().LevelIdentity.Generation : 0,
                State ? State->GetSessionSnapshot().LevelIdentity.ContentByteCount : 0,
                State ? State->GetSessionSnapshot().LevelIdentity.ContentHash : 0,
                State ? State->GetSessionSnapshot().SessionRevision : 0);
            if (State)
            {
                const FRedFactionLocalMultiplayerMatchState& Match = State->GetLocalMultiplayerMatchState();
                const FRedFactionMultiplayerHUDPresentation& Presentation = State->GetRetailHUDPresentation();
                Snapshot += FString::Printf(TEXT(" phase=%d round=%d fraglimit=%d timemin=%d ending=%d intermission=%.3f timerleft=%d timeractive=%d scoreboard=%d matchrevision=%lld matchgeneration=%lld gameplay=%d clock=%.3f"),
                    static_cast<int32>(Match.Phase),Match.RoundSequence,Match.FragLimit,Match.TimeLimitMinutes,
                    static_cast<int32>(Match.EndReason),Match.IntermissionEndServerWorldTimeSeconds,
                    Presentation.ResolveRemainingSeconds(State->GetServerWorldTimeSeconds()),
                    Presentation.bMatchTimerActive ? 1 : 0,Controller->IsRetailMultiplayerScoreboardVisible() ? 1 : 0,
                    Match.SessionRevision,Match.LevelGeneration,State->IsLocalMultiplayerGameplayActive() ? 1 : 0,
                    State->GetServerWorldTimeSeconds());
                for (APlayerState* Player : State->PlayerArray)
                {
                    const auto* MP = Cast<ARedFactionMultiplayerPlayerState>(Player);
                    if (!MP) { continue; }
                    Snapshot += FString::Printf(TEXT(" [%s score=%d life=%d bot=%d]"),
                        *MP->GetPlayerName(),MP->GetRedFactionScore(),MP->GetLifeSequence(),MP->IsABot() ? 1 : 0);
                }
                // Read the same per-viewer snapshot consumed by the HUD. Hex
                // keeps authored/player text lossless without log delimiters
                // changing the state parser or adding a JSON module dependency.
                FRedFactionMultiplayerHUDSnapshot HUDSnapshot;
                State->BuildRetailHUDSnapshot(
                    Controller->GetPlayerState<ARedFactionMultiplayerPlayerState>(),HUDSnapshot);
                FString Feed = FString::Printf(
                    TEXT("clock=%.3f revision=%lld round=%d alpha=%.3f hold=%.3f count=%d"),
                    State->GetServerWorldTimeSeconds(),State->GetSessionSnapshot().SessionRevision,
                    Match.RoundSequence,HUDSnapshot.NotificationAlpha,
                    HUDSnapshot.Presentation.NotificationHoldEndServerWorldTimeSeconds,
                    HUDSnapshot.Presentation.NotificationRows.Num());
                const auto EncodeFeedText = [](const FString& Text)
                {
                    const FTCHARToUTF8 Bytes(*Text);
                    return Bytes.Length() > 0
                        ? BytesToHex(reinterpret_cast<const uint8*>(Bytes.Get()),Bytes.Length())
                        : FString(TEXT("-"));
                };
                for (const FRedFactionMultiplayerHUDNotificationRow& Row : HUDSnapshot.Presentation.NotificationRows)
                {
                    Feed += FString::Printf(TEXT(" [style=%d prefix=%s suffix=%s]"),
                        static_cast<int32>(Row.Style),*EncodeFeedText(Row.PrefixText),*EncodeFeedText(Row.SuffixText));
                }
                UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_FEED %s"),*Feed);
            }
            for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
            {
                const auto* BodyState = It->GetPlayerState();
                if (!BodyState) { continue; }
                FRedFactionHUDStatusSnapshot Status;
                It->GetRetailHUDStatusSnapshot(Status);
                Snapshot += FString::Printf(TEXT(" {%s health=%.2f dead=%d ammo=%d pos=%s%s}"),
                    *BodyState->GetPlayerName(),Status.CurrentLife,It->IsCombatDead() ? 1 : 0,
                    Status.LoadedAmmo,*It->GetActorLocation().ToCompactString(),
                    It->IsLocalMultiplayerBot() ? *FString(TEXT(" ")+FRedFactionLocalMultiplayerProbeAccess::BotBrain(*It)) : TEXT(""));
            }
            if (Snapshot != LastState)
            {
                LastState = Snapshot;
                UE_LOG(LogTemp,Display,TEXT("RF_LAN_PROBE_STATE %s"),*Snapshot);
            }
        }
        return true;
    }
}

void StartRedFactionLocalMultiplayerProbe()
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("RFLocalMultiplayerProbe"))) { return; }
    if (!FParse::Value(FCommandLine::Get(),TEXT("RFLocalMPControl="),ControlFile)) { return; }
    FParse::Value(FCommandLine::Get(),TEXT("RFLocalMPName="),PlayerName);
    ProbeTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickProbe));
}
void StopRedFactionLocalMultiplayerProbe()
{
    FTSTicker::GetCoreTicker().RemoveTicker(ProbeTicker);
    ProbeTicker.Reset();
}
#else
void StartRedFactionLocalMultiplayerProbe() {}
void StopRedFactionLocalMultiplayerProbe() {}
#endif
