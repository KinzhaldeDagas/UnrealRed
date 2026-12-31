#include "RedFactionAutonomy.h"

#include "AutonTags.h"
#include "AutonWorldSubsystem.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "RedFactionAdvancedCombatAI.h"
#include "RedFactionAIController.h"
#include "RedFactionPathGrid.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionAutonomy, Log, All);

namespace RedFactionAutonomyPrivate
{
    TAutoConsoleVariable<int32> CVarEnabled(TEXT("RF.AutonomousAI"), 1,
        TEXT("Alt AI characters that are not alerted walk where their memory suggests. 0: path grid only."));

    // A noise is worth a walk for a minute or two, not for the rest of the match.
    constexpr float NoticeHalfLifeSeconds = 60.0f;
    constexpr double LookRadius = 600.0;
    constexpr double ArrivalRadius = 250.0;
    constexpr float InjuryDanger = 0.4f;
    constexpr float DangerCost = 1.5f;

    TSharedPtr<const FAutonDomain> MakeDomain()
    {
        // Only movement: what a character needs, fights or trades is up to the game.
        FAutonDomainDef Def = FAutonDomainDef::MakeDefault();
        Def.Tasks.Reset();
        Def.Actions.RemoveAll([](const FAutonActionDef& Action)
            { return Action.Tag != AutonTags::Action_Explore && Action.Tag != AutonTags::Action_Investigate; });
        Def.Goals.RemoveAll([](const FAutonGoalDef& Goal)
            { return Goal.Tag != AutonTags::Goal_Explore && Goal.Tag != AutonTags::Goal_Investigate; });
        // Pauses at a place belong to the character.
        for (FAutonActionDef& Action : Def.Actions) Action.DurationSeconds = 0.1f;
        TArray<FString> Errors;
        const TSharedPtr<const FAutonDomain> Domain = FAutonDomain::Build(Def, Errors);
        if (!Domain) UE_LOG(LogRedFactionAutonomy, Error, TEXT("Invalid domain: %s"), *FString::Join(Errors, TEXT("; ")));
        return Domain;
    }
}

bool URedFactionAutonomySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

URedFactionAutonomySubsystem* URedFactionAutonomySubsystem::Find(const UObject* WorldContext)
{
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    auto* Autonomy = World && RedFactionAutonomyPrivate::CVarEnabled.GetValueOnGameThread() != 0
        ? World->GetSubsystem<URedFactionAutonomySubsystem>() : nullptr;
    if (!Autonomy) return nullptr;
    if (!Autonomy->bPrepared)
    {
        FAutonWorld* Simulation = Autonomy->GetSimulation();
        const TSharedPtr<const FAutonDomain> Domain = Simulation ? RedFactionAutonomyPrivate::MakeDomain() : nullptr;
        if (!Domain) return nullptr;
        Simulation->SetDomain(Domain.ToSharedRef());
        Simulation->Settings.Memory.ActorHalfLifeSeconds = RedFactionAutonomyPrivate::NoticeHalfLifeSeconds;
        Autonomy->bPrepared = true;
    }
    return Autonomy;
}

FAutonWorld* URedFactionAutonomySubsystem::GetSimulation() const
{
    auto* Subsystem = GetWorld()->GetSubsystem<UAutonWorldSubsystem>();
    return Subsystem ? &Subsystem->GetSimulation() : nullptr;
}

int64 URedFactionAutonomySubsystem::FindMind(const ARedFactionAIController& Controller) const
{
    const FMind* Mind = Minds.Find(&Controller);
    return Mind ? Mind->Id : 0;
}

URedFactionAutonomySubsystem::FMind& URedFactionAutonomySubsystem::FindOrAdd(
    FAutonWorld& Simulation, const ARedFactionAIController& Controller)
{
    if (FMind* Known = Minds.Find(&Controller)) return *Known;
    for (auto Mind = Minds.CreateIterator(); Mind; ++Mind)
    {
        const ARedFactionAIController* Owner = Mind->Key.Get();
        if (Owner && Owner->GetAIPipeline() == ERedFactionAIPipeline::Unreal) continue;
        Simulation.RemoveAgent(Mind->Value.Id);
        Mind.RemoveCurrent();
    }
    FAutonAgent Agent;
    Agent.Name = Controller.GetName();
    Agent.Hot.bEmbodied = true;
    Agent.Lod = EAutonLod::Full;
    if (const APawn* Body = Controller.GetPawn()) Agent.Hot.Location = Body->GetNavAgentLocation();
    FAutonMind Mind;
    FRandomStream Random(static_cast<int32>(GetTypeHash(Controller.GetFName()) & 0x7fffffff));
    Mind.Personality.Courage = Random.FRandRange(0.3f, 0.9f);
    Mind.Personality.Curiosity = Random.FRandRange(0.4f, 1.0f);
    FMind& Added = Minds.Add(&Controller);
    Added.Id = Simulation.AddAgent(MoveTemp(Agent), MoveTemp(Mind));
    return Added;
}

void URedFactionAutonomySubsystem::NoticeThreat(
    const ARedFactionAIController& Controller, const AActor& Source, const FVector& Location)
{
    FAutonWorld* Simulation = GetSimulation();
    if (!Simulation || Location.ContainsNaN()) return;
    FAutonBelief Belief;
    // One memory per enemy: the newest place replaces the older one.
    Belief.Subject = FAutonWorld::FirstEventId + Source.GetUniqueID();
    Belief.Predicate = AutonTags::Belief_Disturbance;
    Belief.Location = Location;
    Belief.Source = EAutonSource::Observed;
    Belief.Time = Simulation->Data.Now;
    const int64 Id = FindOrAdd(*Simulation, Controller).Id;
    // Heard again after giving up on it: worth another look.
    if (const int32 Index = Simulation->FindAgent(Id); Index != INDEX_NONE)
        Simulation->Data.Minds[Index].Knowledge.Forget(Belief.Subject, AutonTags::Belief_Blocked);
    Simulation->Tell(Id, Belief);
}

void URedFactionAutonomySubsystem::ForgetThreat(const ARedFactionAIController& Controller, const AActor& Source)
{
    const FMind* Known = Minds.Find(&Controller);
    FAutonWorld* Simulation = Known ? GetSimulation() : nullptr;
    const int32 Index = Simulation ? Simulation->FindAgent(Known->Id) : INDEX_NONE;
    if (Index == INDEX_NONE) return;
    Simulation->Data.Minds[Index].Knowledge.Forget(
        FAutonWorld::FirstEventId + Source.GetUniqueID(), AutonTags::Belief_Disturbance);
    Simulation->Wake(Known->Id, true);
}

void URedFactionAutonomySubsystem::NoticeInjury(const ARedFactionAIController& Controller, const FVector& Location)
{
    FAutonWorld* Simulation = GetSimulation();
    if (!Simulation || Location.ContainsNaN()) return;
    const int32 Index = Simulation->FindAgent(FindOrAdd(*Simulation, Controller).Id);
    if (Index == INDEX_NONE) return;
    Simulation->Data.Minds[Index].Memory.MarkDanger(Location, RedFactionAutonomyPrivate::InjuryDanger,
        Simulation->Data.Now, Simulation->Settings.Memory);
}

int32 URedFactionAutonomySubsystem::Choose(const ARedFactionAIController& Controller, const FRedFactionPathGrid& Grid,
    const FVector& Feet, TArray<FRedFactionAltAIPatrolCandidate>& Candidates)
{
    using namespace RedFactionAutonomyPrivate;
    FAutonWorld* Simulation = GetSimulation();
    if (!Simulation) return INDEX_NONE;
    FMind& Known = FindOrAdd(*Simulation, Controller);
    const int32 Index = Simulation->FindAgent(Known.Id);
    if (Index == INDEX_NONE) return INDEX_NONE;
    Simulation->SetLocation(Known.Id, Feet);
    if (Known.Revision != INDEX_NONE)
    {
        // Reports for a plan that has changed since are ignored.
        if (FVector::Dist(Feet, Known.Destination) <= ArrivalRadius) Simulation->NotifyArrived(Known.Id, Known.Revision);
        else Simulation->NotifyFailed(Known.Id, Known.Revision, true);
        Known.Revision = INDEX_NONE;
    }
    const FAutonMind& Mind = Simulation->Data.Minds[Index];
    if (Mind.Phase == EAutonPhase::Traveling && Mind.CurrentAction() == AutonTags::Action_Investigate)
    {
        const FVector Goal = Simulation->Data.Agents[Index].Hot.Destination;
        if (FVector::Dist(Feet, Goal) <= LookRadius)
        {
            // Already there, as after a search that has just ended.
            Simulation->NotifyArrived(Known.Id, Mind.Revision);
        }
        else
        {
            int32 Best = INDEX_NONE;
            double BestDistance = LookRadius;
            for (const FRedFactionAltAIPatrolCandidate& Candidate : Candidates)
            {
                const double Distance = FVector::Dist(Grid.Nodes[Candidate.StableIdentifier].Location, Goal);
                if (Distance < BestDistance) { BestDistance = Distance; Best = Candidate.StableIdentifier; }
            }
            if (Best != INDEX_NONE)
            {
                Known.Revision = Mind.Revision;
                Known.Destination = Grid.Nodes[Best].Location;
                UE_LOG(LogRedFactionAutonomy, Verbose, TEXT("%s goes to look at %s, %.0f cm away"),
                    *Controller.GetName(), *Goal.ToCompactString(), FVector::Dist(Feet, Goal));
                return Best;
            }
            // Out of reach, or too far from a guard's post.
            Simulation->NotifyFailed(Known.Id, Mind.Revision, true);
        }
    }
    const float Caution = DangerCost * (1.0f - Mind.Personality.Courage);
    for (FRedFactionAltAIPatrolCandidate& Candidate : Candidates)
        Candidate.Bias += Caution * Mind.Memory.DangerAt(Grid.Nodes[Candidate.StableIdentifier].Location, Simulation->Data.Now);
    return INDEX_NONE;
}
