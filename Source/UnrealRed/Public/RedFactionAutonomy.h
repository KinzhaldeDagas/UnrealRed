#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionAutonomy.generated.h"

class ARedFactionAIController;
class FAutonWorld;
class FRedFactionPathGrid;
struct FRedFactionAltAIPatrolCandidate;

// Gives each roaming Alt AI character a mind in the Autonomous AI plugin. The mind
// remembers where it noticed enemies and where it was hurt, and so decides where
// to walk while nothing is going on. Combat, orders and Original AI do not use it.
UCLASS()
class UNREALRED_API URedFactionAutonomySubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    // Null when switched off with RF.AutonomousAI 0.
    static URedFactionAutonomySubsystem* Find(const UObject* WorldContext);

    // Something the character itself noticed. Source tells enemies apart.
    void NoticeThreat(const ARedFactionAIController& Controller, const AActor& Source, const FVector& Location);
    void ForgetThreat(const ARedFactionAIController& Controller, const AActor& Source);
    void NoticeInjury(const ARedFactionAIController& Controller, const FVector& Location);

    // Reports how the last walk ended. Then either returns the place to look at
    // next, or INDEX_NONE after making places it was hurt at less attractive.
    int32 Choose(const ARedFactionAIController& Controller, const FRedFactionPathGrid& Grid,
        const FVector& Feet, TArray<FRedFactionAltAIPatrolCandidate>& Candidates);

    int32 NumMinds() const { return Minds.Num(); }
    int64 FindMind(const ARedFactionAIController& Controller) const;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    struct FMind
    {
        int64 Id = 0;
        // The plan step being walked, or INDEX_NONE.
        int32 Revision = INDEX_NONE;
        FVector Destination = FVector::ZeroVector;
    };

    FAutonWorld* GetSimulation() const;
    FMind& FindOrAdd(FAutonWorld& Simulation, const ARedFactionAIController& Controller);

    TMap<TWeakObjectPtr<const ARedFactionAIController>, FMind> Minds;
    bool bPrepared = false;
};
