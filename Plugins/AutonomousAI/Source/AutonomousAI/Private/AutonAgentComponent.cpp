#include "AutonAgentComponent.h"
#include "AIController.h"
#include "AutonAssets.h"
#include "AutonTags.h"
#include "AutonWorldSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationSystem.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "SmartObjectRequestTypes.h"
#include "SmartObjectSubsystem.h"

UAutonAgentComponent::UAutonAgentComponent() { PrimaryComponentTick.bCanEverTick = false; }

void UAutonAgentComponent::BeginPlay()
{
	Super::BeginPlay();
	Subsystem = GetWorld()->GetSubsystem<UAutonWorldSubsystem>();
	if (const ACharacter* Character = Cast<ACharacter>(GetOwner())) { UninjuredSpeed = Character->GetCharacterMovement()->MaxWalkSpeed; }
	GetOwner()->OnTakeAnyDamage.AddDynamic(this, &ThisClass::HandleDamage);
	if (!Subsystem) { return; }
	if (AgentId == 0)
	{
		FAutonAgent Agent;
		FAutonMind Mind;
		if (Archetype) { Archetype->MakeAgent(static_cast<int32>(GetTypeHash(GetOwner()->GetPathName()) & 0x7fffffff), Agent, Mind); }
		Agent.Name = GetOwner()->GetName();
		Agent.bHasMind = bHasMind;
		Agent.Hot.Location = GetOwner()->GetActorLocation();
		Agent.Hot.bEmbodied = true;
		Agent.Lod = EAutonLod::Full;
		BindAgent(Subsystem->GetSimulation().AddAgent(MoveTemp(Agent), MoveTemp(Mind)));
	}
	Subsystem->RegisterActor(AgentId, this);
	RefreshBody();
}

void UAutonAgentComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	StopMove();
	ReleaseSmartObject();
	if (AAIController* Controller = BoundController.Get())
	{
		Controller->ReceiveMoveCompleted.RemoveDynamic(this, &ThisClass::HandleMoveCompleted);
		if (UAIPerceptionComponent* Perception = Controller->GetAIPerceptionComponent()) { Perception->OnTargetPerceptionUpdated.RemoveDynamic(this, &ThisClass::HandleStimulus); }
	}
	if (Subsystem) { Subsystem->UnregisterActor(AgentId, this); }
	Super::EndPlay(Reason);
}

void UAutonAgentComponent::BindAgent(const int64 InAgentId)
{
	AgentId = InAgentId;
	SeenRevision = INDEX_NONE;
}

const FAutonMind* UAutonAgentComponent::GetMind() const
{
	const int32 Index = Subsystem ? Subsystem->GetSimulation().FindAgent(AgentId) : INDEX_NONE;
	return Index == INDEX_NONE ? nullptr : &Subsystem->GetSimulation().Data.Minds[Index];
}

const FAutonAgent* UAutonAgentComponent::GetAgent() const
{
	const int32 Index = Subsystem ? Subsystem->GetSimulation().FindAgent(AgentId) : INDEX_NONE;
	return Index == INDEX_NONE ? nullptr : &Subsystem->GetSimulation().Data.Agents[Index];
}

FGameplayTag UAutonAgentComponent::GetGoal() const { const FAutonMind* Mind = GetMind(); return Mind ? Mind->Goal : FGameplayTag(); }
FGameplayTag UAutonAgentComponent::GetAction() const { const FAutonMind* Mind = GetMind(); return Mind ? Mind->CurrentAction() : FGameplayTag(); }
EAutonPhase UAutonAgentComponent::GetPhase() const { const FAutonMind* Mind = GetMind(); return Mind ? Mind->Phase : EAutonPhase::Idle; }

EAutonGait UAutonAgentComponent::GetGait() const
{
	const FAutonAgent* Agent = GetAgent();
	if (!Agent) { return EAutonGait::Normal; }
	const FAutonBody& Body = Agent->Hot.Body;
	if (!Body.IsAlive() || Body.Mobility < 0.05f) { return EAutonGait::Incapacitated; }
	return Body.Mobility < 0.35f ? EAutonGait::Crawling : Body.Mobility < 0.8f ? EAutonGait::Limping : EAutonGait::Normal;
}

AAIController* UAutonAgentComponent::GetController() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	return Pawn ? Cast<AAIController>(Pawn->GetController()) : nullptr;
}

void UAutonAgentComponent::BindController()
{
	AAIController* Controller = GetController();
	if (Controller == BoundController.Get()) { return; }
	if (AAIController* Old = BoundController.Get())
	{
		Old->ReceiveMoveCompleted.RemoveDynamic(this, &ThisClass::HandleMoveCompleted);
		if (UAIPerceptionComponent* Perception = Old->GetAIPerceptionComponent()) { Perception->OnTargetPerceptionUpdated.RemoveDynamic(this, &ThisClass::HandleStimulus); }
	}
	BoundController = Controller;
	SeenRevision = INDEX_NONE;
	if (!Controller) { return; }
	Controller->ReceiveMoveCompleted.AddUniqueDynamic(this, &ThisClass::HandleMoveCompleted);
	if (UAIPerceptionComponent* Perception = Controller->GetAIPerceptionComponent()) { Perception->OnTargetPerceptionUpdated.AddUniqueDynamic(this, &ThisClass::HandleStimulus); }
}

void UAutonAgentComponent::Look()
{
	const AAIController* Controller = BoundController.Get();
	const UAIPerceptionComponent* Perception = Controller ? Controller->GetAIPerceptionComponent() : nullptr;
	const FAutonAgent* Agent = GetAgent();
	if (!Perception || !Agent) { return; }
	TArray<AActor*> Seen;
	Perception->GetCurrentlyPerceivedActors(UAISense_Sight::StaticClass(), Seen);
	FVector Eye;
	FRotator View;
	Controller->GetPawn()->GetActorEyesViewPoint(Eye, View);
	for (const AActor* Actor : Seen)
	{
		const int64 Other = Subsystem->FindAgentId(Actor);
		if (Other == 0 || Other == AgentId) { continue; }
		// Unreal decides who could be seen at all; this decides how clearly.
		const FVector ToTarget = Actor->GetActorLocation() - Eye;
		FAutonSightInput Sight;
		Sight.Distance = static_cast<float>(ToTarget.Size());
		Sight.MaxDistance = Subsystem->GetSimulation().Settings.SightRadius;
		Sight.Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(FVector::DotProduct(ToTarget.GetSafeNormal(), View.Vector())), -1.0f, 1.0f)));
		Sight.Illumination = AutonSenses::EstimateIllumination(*GetWorld(), Actor->GetActorLocation(), Actor);
		Sight.Exposure = AutonSenses::EstimateExposure(*GetWorld(), Eye, *Actor, GetOwner(), Subsystem->GetSightCache());
		Sight.TargetSpeed = static_cast<float>(Actor->GetVelocity().Size());
		Sight.Acuity = Agent->Hot.Body.Vision;
		const float Confidence = AutonSenses::EvaluateSight(Sight);
		if (Confidence > 0.1f) { Subsystem->GetSimulation().SeeAgent(AgentId, Other, Confidence); }
	}
}

void UAutonAgentComponent::HandleStimulus(AActor* Actor, const FAIStimulus Stimulus)
{
	if (!Subsystem || !bHasMind || !Stimulus.WasSuccessfullySensed()) { return; }
	if (Stimulus.Type == UAISense::GetSenseID<UAISense_Sight>()) { NextLook = 0.0; return; }
	if (Stimulus.Type != UAISense::GetSenseID<UAISense_Hearing>()) { return; }
	const FVector Ear = GetOwner()->GetActorLocation();
	const float Radius = Subsystem->GetSimulation().Settings.SightRadius * 1.5f;
	const float Clarity = AutonSenses::EvaluateHearing(static_cast<float>(FVector::Dist(Ear, Stimulus.StimulusLocation)), Radius, Stimulus.Strength,
		AutonSenses::CountWalls(*GetWorld(), Ear, Stimulus.StimulusLocation, GetOwner()), 0.0f);
	if (Clarity <= 0.05f) { return; }
	// A sound shows where something happened, not who caused it.
	FAutonBelief Belief;
	Belief.Subject = FAutonWorld::FirstEventId + (GetTypeHash(FAutonMemory::ToCell(Stimulus.StimulusLocation)) & 0x7fffffff);
	Belief.Predicate = AutonTags::Belief_Disturbance;
	Belief.Location = Stimulus.StimulusLocation;
	Belief.Confidence = 0.3f + 0.7f * Clarity;
	Belief.Source = EAutonSource::Inferred;
	Belief.Time = Subsystem->GetSimulation().Data.Now;
	Subsystem->GetSimulation().Tell(AgentId, Belief);
}

void UAutonAgentComponent::HandleDamage(AActor*, const float Damage, const UDamageType*, AController* InstigatedBy, AActor* Causer)
{
	if (!Subsystem || Damage <= 0.0f) { return; }
	AActor* Attacker = InstigatedBy && InstigatedBy->GetPawn() ? InstigatedBy->GetPawn() : Causer;
	if (GetOwner()->Implements<UAutonBodyProvider>()) { RefreshBody(Attacker); return; }
	const int64 AttackerId = Subsystem->ResolveAttacker(Attacker);
	Subsystem->GetSimulation().Harm(AgentId, AttackerId, Damage / MaxHealth);
	RefreshBody();
}

void UAutonAgentComponent::RefreshBody(AActor* Cause)
{
	if (!Subsystem) { return; }
	if (GetOwner()->Implements<UAutonBodyProvider>())
	{
		Subsystem->GetSimulation().SetBody(AgentId, IAutonBodyProvider::Execute_GetAutonBody(GetOwner()), Subsystem->ResolveAttacker(Cause));
	}
	const FAutonAgent* Agent = GetAgent();
	if (!Agent) { return; }
	if (ACharacter* Character = Cast<ACharacter>(GetOwner()); Character && bScaleMovementWithInjury)
	{
		Character->GetCharacterMovement()->MaxWalkSpeed = UninjuredSpeed * (Agent->Hot.Body.IsAlive() ? 0.15f + 0.85f * Agent->Hot.Body.Mobility : 0.0f);
	}
	OnBodyChanged.Broadcast(Agent->Hot.Body, GetGait());
}

void UAutonAgentComponent::ReportActionFailed(const bool bTargetUnreachable)
{
	if (const FAutonMind* Mind = GetMind()) { Subsystem->GetSimulation().NotifyFailed(AgentId, Mind->Revision, bTargetUnreachable); }
}

void UAutonAgentComponent::UpdateFromSimulation()
{
	BindController();
	const FAutonMind* Mind = GetMind();
	if (!Mind || !bHasMind) { return; }
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now >= NextLook) { NextLook = Now + 0.3; Look(); Mind = GetMind(); }
	if (Mind->Revision == SeenRevision && Mind->Phase == SeenPhase) { return; }
	const bool bNewStep = Mind->Revision != SeenRevision;
	SeenRevision = Mind->Revision;
	SeenPhase = Mind->Phase;
	if (bNewStep) { ReleaseSmartObject(); }
	if (Mind->Phase == EAutonPhase::Traveling) { if (!bExternallyDriven) { BeginMove(); } return; }
	if (bNewStep || Mind->Phase == EAutonPhase::Idle) { StopMove(); }
	if (Mind->Phase == EAutonPhase::Acting)
	{
		const FVector Location = GetAgent()->Hot.Destination;
		OnActionStarted.Broadcast(Mind->CurrentAction(), Subsystem->FindActor(Mind->Target), Location);
	}
}

bool UAutonAgentComponent::ClaimSmartObject(const FVector& Near)
{
	USmartObjectSubsystem* Objects = USmartObjectSubsystem::GetCurrent(GetWorld());
	if (!Objects || Claim.IsValid()) { return true; }
	FSmartObjectRequest Request(FBox::BuildAABB(Near, FVector(400.0)), FSmartObjectRequestFilter());
	// Taken slots are wanted too: a full place is not the same as one without slots.
	Request.Filter.bShouldIncludeClaimedSlots = true;
	TArray<FSmartObjectRequestResult> Results;
	Objects->FindSmartObjects(Request, Results, GetOwner());
	double BestDistance = MAX_dbl;
	FSmartObjectSlotHandle Best;
	for (const FSmartObjectRequestResult& Result : Results)
	{
		const TOptional<FVector> Slot = Objects->GetSlotLocation(Result);
		if (!Slot || !Objects->CanBeClaimed(Result.SlotHandle)) { continue; }
		const double Distance = FVector::DistSquared(*Slot, GetOwner()->GetActorLocation());
		if (Distance < BestDistance) { BestDistance = Distance; Best = Result.SlotHandle; }
	}
	if (Best.IsValid()) { Claim = Objects->MarkSlotAsClaimed(Best, ESmartObjectClaimPriority::Normal); }
	return Claim.IsValid() || Results.IsEmpty();
}

void UAutonAgentComponent::ReleaseSmartObject()
{
	if (!Claim.IsValid()) { return; }
	if (USmartObjectSubsystem* Objects = USmartObjectSubsystem::GetCurrent(GetWorld())) { Objects->MarkSlotAsFree(Claim); }
	Claim.Invalidate();
}

bool UAutonAgentComponent::BeginMove()
{
	AAIController* Controller = GetController();
	const FAutonMind* Mind = GetMind();
	if (!Controller || !Mind || Mind->Phase != EAutonPhase::Traveling) { return false; }
	FVector Goal = GetAgent()->Hot.Destination;
	// At a place with smart objects, take a free slot so that two agents never
	// use the same bed. A target character is approached directly.
	if (Mind->Target >= FAutonWorld::FirstSiteId)
	{
		if (!ClaimSmartObject(Goal))
		{
			// Remembered as unavailable for a while, so the agent does something else.
			Subsystem->GetSimulation().NotifyFailed(AgentId, Mind->Revision, true);
			return false;
		}
		if (Claim.IsValid())
		{
			FVector Slot;
			if (USmartObjectSubsystem::GetCurrent(GetWorld())->GetSlotLocation(Claim, Slot)) { Goal = Slot; }
		}
	}
	MoveRevision = Mind->Revision;
	MoveId = FAIRequestID::InvalidRequest;
	bRequestingMove = true;
	// Without a navigation system MoveTo would replace a projected goal with the
	// world origin, and an agent standing there would "arrive" at once.
	const bool bProject = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) != nullptr;
	const EPathFollowingRequestResult::Type Result = Controller->MoveToLocation(Goal, AcceptanceRadius, true, true, bProject, true, {}, false);
	bRequestingMove = false;
	FAutonWorld& World = Subsystem->GetSimulation();
	if (Result == EPathFollowingRequestResult::AlreadyAtGoal) { World.NotifyArrived(AgentId, MoveRevision); return true; }
	if (Result == EPathFollowingRequestResult::Failed) { World.NotifyFailed(AgentId, MoveRevision, true); return false; }
	MoveId = Controller->GetCurrentMoveRequestID();
	return true;
}

bool UAutonAgentComponent::NeedsMove() const
{
	const FAutonMind* Mind = GetMind();
	return Mind && Mind->Phase == EAutonPhase::Traveling && (MoveRevision != Mind->Revision || !MoveId.IsValid());
}

void UAutonAgentComponent::StopMove()
{
	if (!MoveId.IsValid()) { return; }
	const FAIRequestID Old = MoveId;
	MoveId = FAIRequestID::InvalidRequest;
	// Only our own request: another system may have taken over movement.
	if (AAIController* Controller = GetController(); Controller && Controller->GetCurrentMoveRequestID().IsEquivalent(Old)) { Controller->StopMovement(); }
}

void UAutonAgentComponent::HandleMoveCompleted(const FAIRequestID RequestId, const EPathFollowingResult::Type Result)
{
	if (bRequestingMove || !MoveId.IsValid() || !RequestId.IsEquivalent(MoveId) || !Subsystem) { return; }
	MoveId = FAIRequestID::InvalidRequest;
	if (Result == EPathFollowingResult::Success) { Subsystem->GetSimulation().NotifyArrived(AgentId, MoveRevision); }
	// Interrupted by somebody else: the destination itself may be fine.
	else { Subsystem->GetSimulation().NotifyFailed(AgentId, MoveRevision, Result != EPathFollowingResult::Aborted); }
}
