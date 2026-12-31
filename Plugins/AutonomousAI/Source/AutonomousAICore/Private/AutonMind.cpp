#include "AutonMind.h"
#include "AutonTags.h"

namespace
{
	float HalfLife(const double Age, const float Seconds)
	{
		return static_cast<float>(FMath::Pow(0.5, FMath::Max(Age, 0.0) / FMath::Max(Seconds, 1.0f)));
	}
	float Unit(const float Value) { return FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.0f, 1.0f) : 0.0f; }
}

bool FAutonKnowledge::IsPlace(const FGameplayTag Predicate)
{
	static const FName Parent(TEXT("Auton.Site"));
	static const FGameplayTag SiteTag = FGameplayTag::RequestGameplayTag(Parent, false);
	return Predicate.MatchesTag(SiteTag);
}

float FAutonKnowledge::Confidence(const FAutonBelief& Belief, const double Now, const FAutonMemorySettings& Settings)
{
	return Belief.Confidence * HalfLife(Now - Belief.Time, IsPlace(Belief.Predicate) ? Settings.SiteHalfLifeSeconds : Settings.ActorHalfLifeSeconds);
}

const FAutonBelief* FAutonKnowledge::Find(const FAutonId Subject, const FGameplayTag Predicate) const
{
	return Beliefs.FindByPredicate([&](const FAutonBelief& Belief) { return Belief.Subject == Subject && Belief.Predicate == Predicate; });
}

void FAutonKnowledge::Forget(const FAutonId Subject, const FGameplayTag Predicate)
{
	Beliefs.RemoveAll([&](const FAutonBelief& Belief) { return Belief.Subject == Subject && Belief.Predicate == Predicate; });
}

bool FAutonKnowledge::Learn(const FAutonBelief& New, const double Now, const FAutonMemorySettings& Settings)
{
	if (New.Subject == 0 || !New.Predicate.IsValid() || !FMath::IsFinite(New.Value) || New.Location.ContainsNaN()) { return false; }
	const float NewConfidence = Confidence(New, Now, Settings);
	if (NewConfidence < Settings.ForgetBelow) { return false; }
	if (FAutonBelief* Old = const_cast<FAutonBelief*>(Find(New.Subject, New.Predicate)))
	{
		// Own eyes win when at least as recent. Otherwise newer evidence must also be credible.
		const bool bFirstHand = New.Source == EAutonSource::Observed && New.Time >= Old->Time;
		if (!bFirstHand && (New.Time <= Old->Time || NewConfidence < 0.5f * Confidence(*Old, Now, Settings))) { return false; }
		const bool bChanged = !FMath::IsNearlyEqual(Old->Value, New.Value, 0.05f) || Old->Source != New.Source || !Old->Location.Equals(New.Location, 50.0);
		*Old = New;
		return bChanged;
	}
	if (Beliefs.Num() >= Settings.MaxBeliefs)
	{
		int32 Weakest = 0;
		float WeakestConfidence = TNumericLimits<float>::Max();
		for (int32 Index = 0; Index < Beliefs.Num(); ++Index)
		{
			const float Value = Confidence(Beliefs[Index], Now, Settings);
			if (Value < WeakestConfidence) { Weakest = Index; WeakestConfidence = Value; }
		}
		if (WeakestConfidence >= NewConfidence) { return false; }
		Beliefs.RemoveAt(Weakest, EAllowShrinking::No);
	}
	Beliefs.Add(New);
	return true;
}

void FAutonKnowledge::Decay(const double Now, const FAutonMemorySettings& Settings)
{
	Beliefs.RemoveAll([&](const FAutonBelief& Belief) { return Confidence(Belief, Now, Settings) < Settings.ForgetBelow; });
}

void FAutonKnowledge::SelectNews(const double Now, const FAutonMemorySettings& Settings, const int32 Max, TArray<FAutonBelief>& Out) const
{
	struct FRanked { float Score; int32 Index; };
	TArray<FRanked, TInlineAllocator<96>> Ranked;
	for (int32 Index = 0; Index < Beliefs.Num(); ++Index)
	{
		const FAutonBelief& Belief = Beliefs[Index];
		// Rumours fade out after a few retellings; private bearings are not news.
		if (Belief.Hops >= 4 || Belief.Predicate == AutonTags::Belief_Seen || Belief.Predicate == AutonTags::Belief_Blocked) { continue; }
		const float Interest = IsPlace(Belief.Predicate) ? 0.6f : 1.0f;
		Ranked.Add({ Interest * Confidence(Belief, Now, Settings), Index });
	}
	Ranked.Sort([](const FRanked& A, const FRanked& B) { return A.Score != B.Score ? A.Score > B.Score : A.Index < B.Index; });
	for (int32 Index = 0; Index < FMath::Min(Max, Ranked.Num()); ++Index) { Out.Add(Beliefs[Ranked[Index].Index]); }
}

FAutonBelief FAutonKnowledge::Relay(const FAutonBelief& Belief, const FAutonId Speaker, const float Trust, const double Now, const FAutonMemorySettings& Settings)
{
	FAutonBelief Heard = Belief;
	Heard.Source = EAutonSource::Communicated;
	Heard.Informant = Speaker;
	Heard.Hops = static_cast<uint8>(FMath::Min(Belief.Hops + 1, 255));
	// Strangers (trust 0) are half believed; Time stays that of the original observation.
	Heard.Confidence = Belief.Confidence * FMath::Clamp(0.5f + 0.45f * Trust, 0.0f, 0.95f);
	return Heard;
}

FIntVector FAutonMemory::ToCell(const FVector& Location)
{
	return FIntVector(FMath::FloorToInt32(Location.X / CellSize), FMath::FloorToInt32(Location.Y / CellSize), FMath::FloorToInt32(Location.Z / CellSize));
}

float FAutonMemory::Strength(const FAutonEpisode& Episode, const double Now, const FAutonMemorySettings& Settings)
{
	// Important events are kept several times longer.
	return Episode.Importance * HalfLife(Now - Episode.Time, Settings.EpisodeHalfLifeSeconds * (0.5f + 3.0f * Episode.Importance));
}

void FAutonMemory::Remember(const FAutonEpisode& Episode, const FAutonMemorySettings& Settings)
{
	FAutonConcept* Concept = Concepts.FindByPredicate([&](const FAutonConcept& Item) { return Item.Event == Episode.Event && Item.Subject == Episode.Subject; });
	if (!Concept)
	{
		if (Concepts.Num() >= Settings.MaxEpisodes)
		{
			int32 Rarest = 0;
			for (int32 Index = 1; Index < Concepts.Num(); ++Index) { if (Concepts[Index].Count < Concepts[Rarest].Count) { Rarest = Index; } }
			Concepts.RemoveAt(Rarest, EAllowShrinking::No);
		}
		Concept = &Concepts.AddDefaulted_GetRef();
		Concept->Event = Episode.Event;
		Concept->Subject = Episode.Subject;
	}
	++Concept->Count;
	Concept->MeanValence += (Episode.Valence - Concept->MeanValence) / Concept->Count;

	if (Episodes.Num() >= Settings.MaxEpisodes)
	{
		int32 Weakest = 0;
		for (int32 Index = 1; Index < Episodes.Num(); ++Index)
		{
			if (Strength(Episodes[Index], Episode.Time, Settings) < Strength(Episodes[Weakest], Episode.Time, Settings)) { Weakest = Index; }
		}
		Episodes.RemoveAt(Weakest, EAllowShrinking::No);
	}
	Episodes.Add(Episode);
}

const FAutonEpisode* FAutonMemory::Recall(const FGameplayTag Event, const FAutonId Subject, const double Now, const FAutonMemorySettings& Settings) const
{
	const FAutonEpisode* Best = nullptr;
	float BestStrength = Settings.ForgetBelow;
	for (const FAutonEpisode& Episode : Episodes)
	{
		if ((Event.IsValid() && Episode.Event != Event) || (Subject != 0 && Episode.Subject != Subject)) { continue; }
		const float Value = Strength(Episode, Now, Settings);
		if (Value > BestStrength) { Best = &Episode; BestStrength = Value; }
	}
	return Best;
}

const FAutonConcept* FAutonMemory::FindConcept(const FGameplayTag Event, const FAutonId Subject) const
{
	return Concepts.FindByPredicate([&](const FAutonConcept& Item) { return Item.Event == Event && Item.Subject == Subject; });
}

FAutonPlace& FAutonMemory::FindOrAddPlace(const FVector& Location, const FAutonMemorySettings& Settings)
{
	const FIntVector Cell = ToCell(Location);
	if (FAutonPlace* Found = Places.FindByPredicate([&](const FAutonPlace& Place) { return Place.Cell == Cell; })) { return *Found; }
	if (Places.Num() >= Settings.MaxPlaces)
	{
		int32 Oldest = 0;
		for (int32 Index = 1; Index < Places.Num(); ++Index) { if (Places[Index].Time < Places[Oldest].Time) { Oldest = Index; } }
		Places.RemoveAt(Oldest, EAllowShrinking::No);
	}
	FAutonPlace& Place = Places.AddDefaulted_GetRef();
	Place.Cell = Cell;
	return Place;
}

void FAutonMemory::Visit(const FVector& Location, const double Now, const FAutonMemorySettings& Settings)
{
	FAutonPlace& Place = FindOrAddPlace(Location, Settings);
	Place.Danger = Place.Danger * HalfLife(Now - Place.Time, 86400.0f);
	Place.Time = Now;
	++Place.Visits;
}

void FAutonMemory::MarkDanger(const FVector& Location, const float Danger, const double Now, const FAutonMemorySettings& Settings)
{
	FAutonPlace& Place = FindOrAddPlace(Location, Settings);
	Place.Danger = Unit(FMath::Max(Place.Danger * HalfLife(Now - Place.Time, 86400.0f), Danger));
	Place.Time = Now;
}

float FAutonMemory::DangerAt(const FVector& Location, const double Now) const
{
	const FIntVector Cell = ToCell(Location);
	const FAutonPlace* Place = Places.FindByPredicate([&](const FAutonPlace& Item) { return Item.Cell == Cell; });
	return Place ? Place->Danger * HalfLife(Now - Place->Time, 86400.0f) : 0.0f;
}

int32 FAutonMemory::VisitsAt(const FVector& Location) const
{
	const FIntVector Cell = ToCell(Location);
	const FAutonPlace* Place = Places.FindByPredicate([&](const FAutonPlace& Item) { return Item.Cell == Cell; });
	return Place ? Place->Visits : 0;
}

void FAutonMemory::Decay(const double Now, const FAutonMemorySettings& Settings)
{
	Episodes.RemoveAll([&](const FAutonEpisode& Episode) { return Strength(Episode, Now, Settings) < Settings.ForgetBelow; });
}

void FAutonRelationship::Change(const float TrustDelta, const float AffinityDelta, const float FearDelta, const float FamiliarityDelta)
{
	Trust = FMath::Clamp(Trust + TrustDelta, -1.0f, 1.0f);
	Affinity = FMath::Clamp(Affinity + AffinityDelta, -1.0f, 1.0f);
	Fear = Unit(Fear + FearDelta);
	Familiarity = Unit(Familiarity + FamiliarityDelta);
}

void FAutonEmotion::Decay(const double Seconds)
{
	Fear *= HalfLife(Seconds, 120.0f);
	Anger *= HalfLife(Seconds, 600.0f);
	Joy *= HalfLife(Seconds, 1800.0f);
	Stress *= HalfLife(Seconds, 7200.0f);
}

void FAutonEmotion::Appraise(const FAutonEpisode& Episode, const FAutonPersonality& Personality)
{
	const float Weight = Unit(Episode.Importance);
	const float Bad = FMath::Max(-Episode.Valence, 0.0f) * Weight;
	Joy = Unit(Joy + FMath::Max(Episode.Valence, 0.0f) * Weight * 0.5f - Bad * 0.3f);
	Fear = Unit(Fear + Bad * (1.2f - Personality.Courage));
	Anger = Unit(Anger + Bad * Personality.Aggression);
	Stress = Unit(Stress + Bad * 0.3f - FMath::Max(Episode.Valence, 0.0f) * Weight * 0.1f);
}

void FAutonBody::Sanitize()
{
	Health = Unit(Health);
	Mobility = Unit(Mobility);
	Manipulation = Unit(Manipulation);
	Vision = Unit(Vision);
	Pain = Unit(Pain);
	Bleeding = FMath::IsFinite(Bleeding) ? FMath::Clamp(Bleeding, 0.0f, 100.0f) : 0.0f;
}

void FAutonOutcome::Record(const bool bSuccess)
{
	Successes = Successes * 0.9f + (bSuccess ? 1.0f : 0.0f);
	Failures = Failures * 0.9f + (bSuccess ? 0.0f : 1.0f);
}
