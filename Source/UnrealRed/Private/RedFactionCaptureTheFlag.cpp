#include "RedFactionCaptureTheFlag.h"

#include "Navigation/NavLinkProxy.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionMultiplayerState.h"

DEFINE_LOG_CATEGORY(LogRedFactionCTF);

namespace RedFactionCTFPrivate
{
    // Placements face +X, converted models face -Y.
    const FTransform ModelTurn(FRotator(0.0, 90.0, 0.0));
    // $prop_flag of the flag models: where the pole is held.
    const FTransform Grip(FVector(-0.03, 0.92, -31.72));
    // The place on the carrier when a model has no $prop_flag.
    const FTransform DefaultBack(FRotator::ZeroRotator, FVector(-25.0, 0.0, 30.0));

    constexpr double TouchRadius = 120.0;
    constexpr double TouchHeight = 60.0;
    constexpr int32 CaptureFrags = 4;

    enum ESound { CaptureSound = 63, PickupSound = 64, RespawnSound = 65, ReturnSound = 66 };

    const TCHAR* Name(const int32 Team) { return Team == 0 ? TEXT("red") : TEXT("blue"); }
    const TCHAR* Title(const int32 Team) { return Team == 0 ? TEXT("Red") : TEXT("Blue"); }
    ERedFactionMultiplayerHUDNotificationStyle TeamStyle(const int32 Team)
    {
        return Team == 0 ? ERedFactionMultiplayerHUDNotificationStyle::Red : ERedFactionMultiplayerHUDNotificationStyle::Blue;
    }

    const FRedFactionLevelItem* FindItem(const FRedFactionLevelGeometry& Level, const TCHAR* ClassName)
    {
        return Level.Items.FindByPredicate([ClassName](const FRedFactionLevelItem& Item)
        { return Item.ClassName.Equals(ClassName, ESearchCase::IgnoreCase); });
    }
    const TCHAR* FlagClass(const int32 Team) { return Team == 0 ? TEXT("flag_red") : TEXT("flag_blue"); }
    const TCHAR* BaseClass(const int32 Team) { return Team == 0 ? TEXT("base_red") : TEXT("base_blue"); }
}

// ---- Models ----------------------------------------------------------------

ARedFactionVfxItemActor::ARedFactionVfxItemActor()
{
    PrimaryActorTick.bCanEverTick = true;
    Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    SetRootComponent(Root);
    Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
    Mesh->SetupAttachment(Root);
    Mesh->SetRelativeTransform(RedFactionCTFPrivate::ModelTurn);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetCanEverAffectNavigation(false);
}

void ARedFactionVfxItemActor::BeginPlay()
{
    Super::BeginPlay();
    if (auto* Graphics = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr)
        GraphicsPipelineHandle = Graphics->OnGraphicsPipelineChanged().AddUObject(this, &ARedFactionVfxItemActor::HandleGraphicsPipelineChanged);
}

void ARedFactionVfxItemActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (auto* Graphics = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr)
        Graphics->OnGraphicsPipelineChanged().Remove(GraphicsPipelineHandle);
    Super::EndPlay(EndPlayReason);
}

bool ARedFactionVfxItemActor::ShowModel(const FString& LogicalFileName, FString& OutError)
{
    ModelFileName = LogicalFileName;
    Sections.Reset();
    Frame = INDEX_NONE;
    AgeSeconds = 0.0f;
    return ShowFrame(0, OutError);
}

bool ARedFactionVfxItemActor::ShowFrame(const int32 NewFrame, FString& OutError)
{
    float Duration = 0.0f;
    TArray<FRedFactionMeshSection> Next;
    if (!URedFactionImportLibrary::LoadVirtualVfxFrameSections(
            this, ModelFileName, NewFrame, Next, FrameCount, FramesPerSecond, Duration, OutError)) return false;
    for (FRedFactionMeshSection& Section : Next) Section.bOriginalNonWorldVertexLighting = !Section.bFullBright;

    bool bSameShape = Next.Num() == Sections.Num() && Next.Num() <= Mesh->GetNumSections();
    for (int32 Index = 0; bSameShape && Index < Next.Num(); ++Index)
        bSameShape = Next[Index].Positions.Num() == Sections[Index].Positions.Num() && Next[Index].Indices == Sections[Index].Indices;
    if (bSameShape)
    {
        // Only the cloth moves. Keep the light of the previous frame.
        for (int32 Index = 0; Index < Next.Num(); ++Index)
        {
            const FProcMeshSection* Live = Mesh->GetProcMeshSection(Index);
            TArray<FLinearColor> Colors;
            for (const FProcMeshVertex& Vertex : Live->ProcVertexBuffer) Colors.Add(Vertex.Color.ReinterpretAsLinear());
            if (Colors.Num() != Next[Index].Positions.Num()) Colors = Next[Index].VertexColors;
            const TArray<FVector2D> NoUVs;
            Mesh->UpdateMeshSection_LinearColor(Index, Next[Index].Positions, Next[Index].Normals, Next[Index].UV0,
                NoUVs, NoUVs, NoUVs, Colors, TArray<FProcMeshTangent>(), false);
        }
    }
    else if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(this, Mesh, Next, false, OutError)) return false;
    Sections = MoveTemp(Next);
    Frame = NewFrame;
    return true;
}

void ARedFactionVfxItemActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    AgeSeconds += DeltaSeconds;
    if (Frame == INDEX_NONE || FrameCount < 2 || FramesPerSecond <= 0.0f || GetNetMode() == NM_DedicatedServer ||
        !Mesh->WasRecentlyRendered(0.5f)) return;
    // The last frame repeats the first one.
    const int32 Wanted = FMath::FloorToInt32(AgeSeconds * FramesPerSecond) % (FrameCount - 1);
    FString Error;
    if (Wanted != Frame && !ShowFrame(Wanted, Error)) Frame = INDEX_NONE;
}

void ARedFactionVfxItemActor::ApplyNonWorldLighting(const ARedFactionImportedLevelActor* OriginalLighting)
{
    ARedFactionImportedLevelActor::ApplyNonWorldVertexColors(Mesh, Sections, OriginalLighting);
}

void ARedFactionVfxItemActor::HandleGraphicsPipelineChanged(const ERedFactionGraphicsPipeline NewPipeline)
{
    FString Error;
    if (Sections.IsEmpty()) return;
    if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(this, Mesh, Sections, Error, NewPipeline))
    {
        UE_LOG(LogRedFactionCTF, Warning, TEXT("Unable to refresh %s: %s"), *ModelFileName, *Error);
    }
    else if (NewPipeline != ERedFactionGraphicsPipeline::Original) ApplyNonWorldLighting(nullptr);
}

// ---- Flag ------------------------------------------------------------------

ARedFactionFlagActor::ARedFactionFlagActor()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetNetUpdateFrequency(20.0f);
    PrimaryActorTick.TickGroup = TG_PostUpdateWork; // After the pose of the carrier.
    GetMesh()->SetOwnerNoSee(true); // The carrier owns it and has it on the back.
    // The bases are dim for objects without a lightmap; a glow keeps the flag visible.
    for (int32 Side = 0; Side < 2; ++Side)
    {
        Glow[Side] = CreateDefaultSubobject<UPointLightComponent>(Side == 0 ? TEXT("GlowFront") : TEXT("GlowBack"));
        Glow[Side]->SetupAttachment(GetRootComponent());
        Glow[Side]->SetCastShadows(false);
        Glow[Side]->SetUseInverseSquaredFalloff(false);
        Glow[Side]->SetLightFalloffExponent(2.0f);
        Glow[Side]->SetAttenuationRadius(300.0f);
        Glow[Side]->SetSpecularScale(0.2f);
        Glow[Side]->SetIntensity(3.0f);
        Glow[Side]->SetVisibility(false);
    }
}

void ARedFactionFlagActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ARedFactionFlagActor, Team);
    DOREPLIFETIME(ARedFactionFlagActor, Home);
    DOREPLIFETIME(ARedFactionFlagActor, Dropped);
    DOREPLIFETIME(ARedFactionFlagActor, Carrier);
    DOREPLIFETIME(ARedFactionFlagActor, bHome);
}

void ARedFactionFlagActor::BeginPlay()
{
    Super::BeginPlay();
    if (Team != INDEX_NONE && GetFrame() == INDEX_NONE) OnRep_Team();
}

void ARedFactionFlagActor::OnRep_Team()
{
    FString Error;
    if (!ShowModel(Team == 0 ? TEXT("CTFflag-red.vfx") : TEXT("CTFflag-blue.vfx"), Error))
        UE_LOG(LogRedFactionCTF, Warning, TEXT("The %s flag has no model: %s"), RedFactionCTFPrivate::Name(Team), *Error);
    PlaceGlow();
    ShowGlow(URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) == ERedFactionGraphicsPipeline::Unreal);
}

void ARedFactionFlagActor::PlaceGlow()
{
    const FBoxSphereBounds Model = GetMesh()->CalcBounds(GetMesh()->GetRelativeTransform());
    const FVector Across = Model.BoxExtent.X < Model.BoxExtent.Y ? FVector::ForwardVector : FVector::RightVector;
    const FVector Cloth = Model.Origin + FVector(0.0, 0.0, Model.BoxExtent.Z * 0.5);
    for (int32 Side = 0; Side < 2; ++Side)
    {
        Glow[Side]->SetRelativeLocation(Cloth + Across * (Side == 0 ? 110.0 : -110.0));
        Glow[Side]->SetLightColor(Team == 0 ? FLinearColor(1.0f, 0.55f, 0.5f) : FLinearColor(0.5f, 0.65f, 1.0f));
    }
}

void ARedFactionFlagActor::ShowGlow(const bool bShow)
{
    for (UPointLightComponent* Light : Glow) Light->SetVisibility(bShow);
}

void ARedFactionFlagActor::HandleGraphicsPipelineChanged(const ERedFactionGraphicsPipeline NewPipeline)
{
    Super::HandleGraphicsPipelineChanged(NewPipeline);
    ShowGlow(NewPipeline == ERedFactionGraphicsPipeline::Unreal);
}

void ARedFactionFlagActor::Place(const int32 InTeam, const FTransform& InHome)
{
    Team = InTeam;
    Home = Dropped = InHome;
    OnRep_Team();
    ReturnHome();
}

void ARedFactionFlagActor::PickUp(ARedFactionBrowserCharacter* NewCarrier)
{
    Carrier = NewCarrier;
    SetOwner(NewCarrier);
    bHome = false;
    UpdatePose();
    ForceNetUpdate();
}

void ARedFactionFlagActor::Drop()
{
    Carrier = nullptr;
    SetOwner(nullptr);
    Dropped = GetActorTransform(); // It stays where it was carried last.
    ForceNetUpdate();
}

void ARedFactionFlagActor::ReturnHome()
{
    Carrier = nullptr;
    SetOwner(nullptr);
    bHome = true;
    UpdatePose();
    ForceNetUpdate();
}

void ARedFactionFlagActor::UpdatePose()
{
    using namespace RedFactionCTFPrivate;
    FTransform Wanted = bHome ? Home : Dropped;
    if (IsValid(Carrier))
    {
        FTransform Back;
        if (Carrier->GetFlagAttachTransform(Back)) Wanted = ModelTurn.Inverse() * Grip.Inverse() * Back;
        else Wanted = DefaultBack * Carrier->GetActorTransform();
    }
    if (!GetActorTransform().Equals(Wanted, 0.001)) SetActorTransform(Wanted);
}

void ARedFactionFlagActor::Tick(const float DeltaSeconds)
{
    UpdatePose();
    Super::Tick(DeltaSeconds);
}

// ---- Rules -----------------------------------------------------------------

ARedFactionCaptureTheFlagMatch::ARedFactionCaptureTheFlagMatch()
{
    bReplicates = true; // For the sounds.
    bAlwaysRelevant = true;
}

void ARedFactionCaptureTheFlagMatch::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    for (ARedFactionFlagActor* Flag : Flags) if (IsValid(Flag)) Flag->Destroy();
    Flags.Reset();
    if (IsValid(PadRoutes)) PadRoutes->Destroy();
    for (AActor* Mark : ClosedMarks) if (IsValid(Mark)) Mark->Destroy();
    ClosedMarks.Reset();
    Super::EndPlay(EndPlayReason);
}

bool ARedFactionCaptureTheFlagMatch::HasFlags(const FRedFactionLevelGeometry& Level)
{
    using namespace RedFactionCTFPrivate;
    return FindItem(Level, FlagClass(0)) && FindItem(Level, FlagClass(1)) &&
        FindItem(Level, BaseClass(0)) && FindItem(Level, BaseClass(1));
}

bool ARedFactionCaptureTheFlagMatch::IsSupportedLevel(const ARedFactionImportedLevelActor* Level, FString& OutError)
{
    if (IsValid(Level) && HasFlags(Level->ImportedLevel))
    {
        OutError.Reset();
        return true;
    }
    OutError = TEXT("This level has no flags. Load a Capture the Flag level (ctf01 to ctf07) first.");
    return false;
}

ARedFactionCaptureTheFlagMatch* ARedFactionCaptureTheFlagMatch::Find(const UWorld* World)
{
    for (TActorIterator<ARedFactionCaptureTheFlagMatch> It(World); It; ++It)
        if (!It->IsActorBeingDestroyed()) return *It;
    return nullptr;
}

bool ARedFactionCaptureTheFlagMatch::Begin(ARedFactionImportedLevelActor* InLevel, FString& OutError)
{
    using namespace RedFactionCTFPrivate;
    if (!HasAuthority() || !IsSupportedLevel(InLevel, OutError)) return false;
    Level = InLevel;
    const FTransform Frame = Level->GetActorTransform();
    for (int32 Team = 0; Team < 2; ++Team)
    {
        const FRedFactionLevelItem& Item = *FindItem(Level->ImportedLevel, FlagClass(Team));
        Bases[Team] = Frame.TransformPosition(FindItem(Level->ImportedLevel, BaseClass(Team))->Position);
        FActorSpawnParameters Spawn;
        Spawn.Owner = this;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const FTransform Home = FTransform(Item.Orientation.Rotation, Item.Position) * Frame;
        auto* Flag = GetWorld()->SpawnActor<ARedFactionFlagActor>(ARedFactionFlagActor::StaticClass(), Home, Spawn);
        if (!Flag) { OutError = TEXT("A flag could not be created."); return false; }
        Flags.Add(Flag);
        Flag->Place(Team, Home);
        ReportFlagState(Team);
    }
    UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_BEGIN level=%s"), *Level->ImportedLevel.LogicalFileName);
    return true;
}

ARedFactionMultiplayerGameState* ARedFactionCaptureTheFlagMatch::GetState() const
{
    return GetWorld() ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
}

ARedFactionMultiplayerPlayerState* ARedFactionCaptureTheFlagMatch::GetPlayer(const ARedFactionBrowserCharacter* Body) const
{
    const auto* State = GetState();
    if (!State || !IsValid(Body) || Body->IsCombatDead() || Body->IsMultiplayerCorpse()) return nullptr;
    auto* Player = Body->GetPlayerState<ARedFactionMultiplayerPlayerState>();
    return IsValid(Player) && Player->GetPawn() == Body && State->PlayerArray.Contains(Player) &&
        (Player->GetRedFactionTeam() == 0 || Player->GetRedFactionTeam() == 1) ? Player : nullptr;
}

bool ARedFactionCaptureTheFlagMatch::HasContributed(const ARedFactionMultiplayerPlayerState* Player) const
{
    return Contributors.Contains(const_cast<ARedFactionMultiplayerPlayerState*>(Player));
}

bool ARedFactionCaptureTheFlagMatch::Touches(const ARedFactionBrowserCharacter& Body, const FVector& Place) const
{
    const FVector Offset = Body.GetActorLocation() - Place;
    return Offset.SizeSquared2D() <= FMath::Square(RedFactionCTFPrivate::TouchRadius) &&
        FMath::Abs(Offset.Z) <= Body.GetSimpleCollisionHalfHeight() + RedFactionCTFPrivate::TouchHeight;
}

void ARedFactionCaptureTheFlagMatch::ReportFlagState(const int32 Team)
{
    auto* State = GetState();
    if (!State) return;
    const ARedFactionFlagActor* Flag = Flags[Team];
    const auto* Player = GetPlayer(Flag->GetCarrier());
    State->SetRetailCTFFlagState(Team == 0, Player ? ERedFactionCTFFlagState::Carried
        : Flag->IsHome() ? ERedFactionCTFFlagState::AtBase : ERedFactionCTFFlagState::Missing,
        Player ? Player->GetPlayerName() : FString());
}

void ARedFactionCaptureTheFlagMatch::PlaySound_Implementation(
    const int32 EventIndex, const FVector_NetQuantize Location, const bool bEverywhere)
{
    FVector Place = Location;
    if (bEverywhere)
        if (const APlayerController* Local = GetWorld()->GetFirstPlayerController())
        {
            FRotator Rotation;
            Local->GetPlayerViewPoint(Place, Rotation);
        }
    FString Error;
    if (!FRedFactionGlobalSoundRuntime::PlayPositionedEvent(this, EventIndex, Place, Error))
        UE_LOG(LogRedFactionCTF, Verbose, TEXT("Flag sound %d: %s"), EventIndex, *Error);
}

void ARedFactionCaptureTheFlagMatch::ReturnFlag(const int32 Team, const bool bSound)
{
    Flags[Team]->ReturnHome();
    ReturnTimes[Team] = -1.0;
    NextTouchTime = GetWorld()->GetTimeSeconds() + TouchPauseSeconds;
    // The other team has to steal it again to earn assists.
    for (auto It = Contributors.CreateIterator(); It; ++It)
        if (!It->IsValid() || (*It)->GetRedFactionTeam() == 1 - Team) It.RemoveCurrent();
    if (bSound) PlaySound(RedFactionCTFPrivate::RespawnSound, Flags[Team]->GetActorLocation(), false);
    ReportFlagState(Team);
}

void ARedFactionCaptureTheFlagMatch::TouchFlag(
    ARedFactionBrowserCharacter& Body, ARedFactionMultiplayerPlayerState& Player, const int32 FlagTeam)
{
    using namespace RedFactionCTFPrivate;
    ARedFactionFlagActor* Flag = Flags[FlagTeam];
    auto* State = GetState();
    if (Flag->GetCarrier()) return;
    if (Player.GetRedFactionTeam() != FlagTeam)
    {
        PlaySound(PickupSound, Flag->GetActorLocation(), false);
        Flag->PickUp(&Body);
        ReturnTimes[FlagTeam] = -1.0;
        Contributors.Add(&Player);
        ReportFlagState(FlagTeam);
        State->AddLocalMultiplayerFlagNotification(&Player, TEXT("You have stolen the enemy flag!"),
            FString::Printf(TEXT("%s flag stolen by "), Title(FlagTeam)), Player.GetPlayerName(), TeamStyle(FlagTeam));
        UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_STOLEN flag=%s player=%s"), Name(FlagTeam), *Player.GetPlayerName());
    }
    else if (!Flag->IsHome())
    {
        PlaySound(ReturnSound, Flag->GetActorLocation(), true);
        ReturnFlag(FlagTeam, true);
        State->AddRetailHUDNotification(FString::Printf(TEXT("The %s flag was returned by "), Name(FlagTeam)),
            Player.GetPlayerName(), TeamStyle(FlagTeam));
        Player.SetRedFactionScore(Player.GetRedFactionScore() + 1);
        UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_RETURNED flag=%s player=%s"), Name(FlagTeam), *Player.GetPlayerName());
    }
}

void ARedFactionCaptureTheFlagMatch::TouchBase(
    ARedFactionBrowserCharacter& Body, ARedFactionMultiplayerPlayerState& Player)
{
    using namespace RedFactionCTFPrivate;
    const int32 Team = Player.GetRedFactionTeam(), Enemy = 1 - Team;
    if (Flags[Enemy]->GetCarrier() != &Body || !Flags[Team]->IsHome()) return;
    auto* State = GetState();
    const auto& HUD = State->GetRetailHUDPresentation();
    State->SetRetailTeamScores(HUD.RedTeamScore + (Team == 0 ? 1 : 0), HUD.BlueTeamScore + (Team == 1 ? 1 : 0));
    for (APlayerState* Other : State->PlayerArray)
        if (auto* Mate = Cast<ARedFactionMultiplayerPlayerState>(Other);
            Mate && Mate->GetRedFactionTeam() == Team && HasContributed(Mate))
            Mate->SetRedFactionScore(Mate->GetRedFactionScore() + 1);
    Player.SetRedFactionScore(Player.GetRedFactionScore() + CaptureFrags);
    Player.SetRetailCaptureCount(Player.GetRetailCaptureCount() + 1);
    PlaySound(CaptureSound, Body.GetActorLocation(), true);
    ReturnFlag(Enemy, false);
    State->AddLocalMultiplayerFlagNotification(&Player, FString::Printf(TEXT("You captured the %s flag!"), Name(Enemy)),
        Player.GetPlayerName(), FString::Printf(TEXT(" captured the %s flag!"), Name(Enemy)), TeamStyle(Enemy));
    UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_CAPTURED flag=%s player=%s red=%d blue=%d"),
        Name(Enemy), *Player.GetPlayerName(), HUD.RedTeamScore, HUD.BlueTeamScore);
}

void ARedFactionCaptureTheFlagMatch::Update()
{
    using namespace RedFactionCTFPrivate;
    auto* State = GetState();
    if (!HasAuthority() || Flags.Num() != 2 || !State || !State->IsLocalMultiplayerGameplayActive()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    for (int32 Team = 0; Team < 2; ++Team)
    {
        // Death, a new body, another team and a lost connection all drop the flag.
        ARedFactionFlagActor* Flag = Flags[Team];
        const auto* Player = GetPlayer(Flag->GetCarrier());
        if (Player && Player->GetRedFactionTeam() != Team) Flag->UpdatePose();
        else if (!Flag->IsHome() && ReturnTimes[Team] < 0.0)
        {
            Flag->Drop();
            ReturnTimes[Team] = Now + ReturnSeconds;
            ReportFlagState(Team);
            UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_DROPPED flag=%s"), Name(Team));
        }
        // Each flag has its own time. In the original, the return of one flag
        // also stopped the clock of the other, which then lay there for good.
        if (ReturnTimes[Team] >= 0.0 && Now >= ReturnTimes[Team])
        {
            ReturnFlag(Team, true);
            State->AddRetailHUDNotification(FString(), FString::Printf(TEXT("The %s flag has returned"), Name(Team)), TeamStyle(Team));
            UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_TIMEOUT flag=%s"), Name(Team));
        }
    }
    for (int32 Index = 0; Index < State->PlayerArray.Num(); ++Index)
    {
        auto* Body = State->PlayerArray[Index] ? Cast<ARedFactionBrowserCharacter>(State->PlayerArray[Index]->GetPawn()) : nullptr;
        auto* Player = GetPlayer(Body);
        if (!Player) continue;
        for (int32 Team = 0; Team < 2; ++Team)
            if (Now >= NextTouchTime && Touches(*Body, Flags[Team]->GetActorLocation())) TouchFlag(*Body, *Player, Team);
        if (Now >= NextTouchTime && Touches(*Body, Bases[Player->GetRedFactionTeam()])) TouchBase(*Body, *Player);
    }
    if (!bRoutesReady && GetNetMode() != NM_Client) PrepareBotRoutes();
    if (Now >= NextBotTime)
    {
        NextBotTime = Now + 0.5;
        DirectBots();
    }
}

// ---- Bots ------------------------------------------------------------------

void ARedFactionCaptureTheFlagMatch::SendBot(
    ARedFactionBrowserCharacter& Bot, const FVector& Destination, const bool bIgnoresCombat)
{
    const FRedFactionMissionOrder& Current = Bot.GetMissionOrder();
    if (Current.Kind == ERedFactionMissionOrder::Waypoints && Current.bIgnoresCombat == bIgnoresCombat &&
        Current.Points.Num() == 1 && FVector::DistSquared(Current.Points[0], Destination) < FMath::Square(150.0)) return;
    FRedFactionMissionOrder Order;
    Order.Kind = ERedFactionMissionOrder::Waypoints;
    Order.Method = ERedFactionWaypointMethod::Loop; // Stay there.
    Order.Points.Add(Destination);
    Order.bRun = true;
    Order.bIgnoresCombat = bIgnoresCombat;
    Bot.GiveMissionOrder(MoveTemp(Order));
}

// The original has no bots. A third of a team guards the base, the others go
// for the enemy flag. A fight on the way comes first, except with the prize at
// hand; shots from afar do not hold up anyone.
void ARedFactionCaptureTheFlagMatch::DirectBots()
{
    auto* State = GetState();
    TArray<ARedFactionBrowserCharacter*> Teams[2];
    for (const APlayerState* Other : State->PlayerArray)
    {
        auto* Body = Other ? Cast<ARedFactionBrowserCharacter>(Other->GetPawn()) : nullptr;
        const auto* Player = GetPlayer(Body);
        if (Player && Body->IsLocalMultiplayerBot()) Teams[Player->GetRedFactionTeam()].Add(Body);
    }
    TArray<const ARedFactionBrowserCharacter*> Living[2];
    for (const APlayerState* Other : State->PlayerArray)
    {
        const auto* Body = Other ? Cast<ARedFactionBrowserCharacter>(Other->GetPawn()) : nullptr;
        if (const auto* Player = GetPlayer(Body)) Living[Player->GetRedFactionTeam()].Add(Body);
    }
    constexpr double PrizeDistance = 1500.0, GuardDistance = 900.0, FightDistance = 2000.0;
    for (int32 Team = 0; Team < 2; ++Team)
    {
        const ARedFactionFlagActor* Own = Flags[Team];
        const ARedFactionFlagActor* Prize = Flags[1 - Team];
        const FVector Base = Bases[Team];
        // The nearest one fetches a flag that lies around.
        const ARedFactionBrowserCharacter* Fetcher = nullptr;
        if (!Own->IsHome() && !Own->GetCarrier())
            for (const auto* Bot : Teams[Team])
                if (Prize->GetCarrier() != Bot && (!Fetcher ||
                    FVector::DistSquared(Bot->GetActorLocation(), Own->GetActorLocation()) <
                    FVector::DistSquared(Fetcher->GetActorLocation(), Own->GetActorLocation()))) Fetcher = Bot;
        const int32 Guards = Teams[Team].Num() / 3;
        const auto HasEnemyNear = [this, &Living, Team](const ARedFactionBrowserCharacter& Bot)
        {
            // From time to time everyone pushes on, so that no duel lasts for ever.
            if (FMath::Fmod(GetWorld()->GetTimeSeconds() + Bot.GetUniqueID() % 14, 14.0) > 10.0) return false;
            return Living[1 - Team].ContainsByPredicate([&Bot](const ARedFactionBrowserCharacter* Enemy)
            { return FVector::DistSquared(Bot.GetActorLocation(), Enemy->GetActorLocation()) < FMath::Square(FightDistance); });
        };
        for (int32 Index = 0; Index < Teams[Team].Num(); ++Index)
        {
            ARedFactionBrowserCharacter& Bot = *Teams[Team][Index];
            const auto Near = [&Bot](const FVector& Place, const double Distance)
            { return FVector::DistSquared(Bot.GetActorLocation(), Place) < FMath::Square(Distance); };
            if (Prize->GetCarrier() == &Bot) SendBot(Bot, Base, Own->IsHome() || !Near(Base, GuardDistance));
            else if (&Bot == Fetcher) SendBot(Bot, Own->GetActorLocation(), Near(Own->GetActorLocation(), PrizeDistance));
            else if (Index < Guards)
            {
                if (Own->GetCarrier()) SendBot(Bot, Own->GetCarrier()->GetActorLocation(), !HasEnemyNear(Bot));
                else if (!Near(Base, GuardDistance)) SendBot(Bot, Base, false);
                else if (Bot.GetMissionOrder().Kind == ERedFactionMissionOrder::Waypoints) Bot.ClearMissionOrder(); // Looks around.
            }
            else if (Prize->GetCarrier())
            {
                // Escort, or hunt the thief of the own flag.
                const auto* Goal = Own->GetCarrier() ? Own->GetCarrier() : Prize->GetCarrier();
                if (Near(Goal->GetActorLocation(), 400.0)) Bot.ClearMissionOrder();
                else SendBot(Bot, Goal->GetActorLocation(), !HasEnemyNear(Bot));
            }
            else SendBot(Bot, Prize->GetActorLocation(), Near(Prize->GetActorLocation(), PrizeDistance) || !HasEnemyNear(Bot));
        }
    }
}
