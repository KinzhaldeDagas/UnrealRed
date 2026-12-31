#include "AutonActors.h"
#include "AutonAgentComponent.h"
#include "AutonWorldSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Sight.h"
#include "Perception/AISenseConfig_Hearing.h"
#include "Perception/AISenseConfig_Sight.h"
#include "UObject/ConstructorHelpers.h"

AAutonAIController::AAutonAIController()
{
	UAIPerceptionComponent* Senses = CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("Senses"));
	UAISenseConfig_Sight* Sight = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("Sight"));
	Sight->SightRadius = 2500.0f;
	Sight->LoseSightRadius = 3000.0f;
	Sight->PeripheralVisionAngleDegrees = 80.0f;
	Sight->DetectionByAffiliation.bDetectEnemies = Sight->DetectionByAffiliation.bDetectFriendlies = Sight->DetectionByAffiliation.bDetectNeutrals = true;
	UAISenseConfig_Hearing* Hearing = CreateDefaultSubobject<UAISenseConfig_Hearing>(TEXT("Hearing"));
	Hearing->HearingRange = 4000.0f;
	Hearing->DetectionByAffiliation = Sight->DetectionByAffiliation;
	Senses->ConfigureSense(*Sight);
	Senses->ConfigureSense(*Hearing);
	Senses->SetDominantSense(UAISense_Sight::StaticClass());
	SetPerceptionComponent(*Senses);
}

AAutonSiteActor::AAutonSiteActor() { RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root")); }

void AAutonSiteActor::BeginPlay()
{
	Super::BeginPlay();
	if (UAutonWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UAutonWorldSubsystem>())
	{
		// Streamed in again, or restored from a save: keep the existing place and its stock.
		const FName Name = Site.Name.IsNone() ? GetFName() : Site.Name;
		for (const FAutonSite& Known : Subsystem->GetSimulation().Data.Sites)
		{
			if (Known.Name == Name && Known.Location.Equals(GetActorLocation(), 100.0)) { SiteId = Known.Id; return; }
		}
		FAutonSite New = Site;
		New.Name = Name;
		New.Location = GetActorLocation();
		SiteId = Subsystem->AddSite(New);
	}
}

void UAutonDestructibleComponent::BeginPlay()
{
	Super::BeginPlay();
	TInlineComponentArray<UGeometryCollectionComponent*> Collections(GetOwner());
	for (UGeometryCollectionComponent* Collection : Collections)
	{
		Collection->SetNotifyBreaks(true);
		Collection->OnChaosBreakEvent.AddUniqueDynamic(this, &ThisClass::HandleBreak);
	}
}

void UAutonDestructibleComponent::HandleBreak(const FChaosBreakEvent& Event)
{
	// One collapse breaks hundreds of pieces; it is still one event.
	if (GetWorld()->GetTimeSeconds() >= NextReport) { ReportDestroyed(Event.Location); }
}

void UAutonDestructibleComponent::ReportDestroyed(const FVector Location)
{
	NextReport = GetWorld()->GetTimeSeconds() + 2.0;
	UAutonWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UAutonWorldSubsystem>();
	if (!Subsystem) { return; }
	Subsystem->ReportDisturbance(Location, NoiseRadius, 1.0f);
	if (const AAutonSiteActor* Place = Cast<AAutonSiteActor>(GetOwner())) { Subsystem->SetSiteUsable(Place->GetSiteId(), false); }
}

AAutonDemoCharacter::AAutonDemoCharacter()
{
	AIControllerClass = AAutonAIController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	GetCharacterMovement()->MaxWalkSpeed = 250.0f;
	GetCharacterMovement()->bOrientRotationToMovement = true;
	bUseControllerRotationYaw = false;
	CreateDefaultSubobject<UAutonAgentComponent>(TEXT("Autonomy"));
	UStaticMeshComponent* Shape = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Shape"));
	Shape->SetupAttachment(GetCapsuleComponent());
	Shape->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Shape->SetRelativeScale3D(FVector(0.6, 0.6, 1.7));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (Mesh.Succeeded()) { Shape->SetStaticMesh(Mesh.Object); }
}
