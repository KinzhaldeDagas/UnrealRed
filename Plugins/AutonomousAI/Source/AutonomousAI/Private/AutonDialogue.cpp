#include "AutonDialogue.h"
#include "AutonTags.h"
#include "Dom/JsonObject.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

FAutonDialogueRequest AutonDialogue::MakeRequest(const FAutonWorld& World, const FAutonId Agent, const FString& SpeakerText)
{
	FAutonDialogueRequest Request;
	Request.Agent = Agent;
	Request.SpeakerText = SpeakerText.Left(500);
	const int32 Index = World.FindAgent(Agent);
	if (Index == INDEX_NONE) { return Request; }
	for (const FAutonGoalDef& Goal : World.GetDomain().GetDef().Goals) { if (Goal.bAllowExternalBias) { Request.AllowedGoals.Add(Goal.Tag); } }
	Request.Context = World.Describe(Agent);
	return Request;
}

bool AutonDialogue::Validate(const FAutonDialogueRequest& Request, const FString& RawJson, FAutonDialogueReply& Out, FString& OutError)
{
	Out = FAutonDialogueReply();
	if (RawJson.Len() > 8192) { OutError = TEXT("The reply is too long."); return false; }
	TSharedPtr<FJsonObject> Object;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RawJson), Object) || !Object) { OutError = TEXT("The reply is not a JSON object."); return false; }
	for (const auto& Field : Object->Values)
	{
		const FString Name(Field.Key);
		if (Name != TEXT("line") && Name != TEXT("goal") && Name != TEXT("strength")) { OutError = FString::Printf(TEXT("Unexpected field %s."), *Name.Left(40)); return false; }
	}
	FString Line;
	if (!Object->TryGetStringField(TEXT("line"), Line)) { OutError = TEXT("The reply has no line."); return false; }
	FString Clean;
	for (const TCHAR Character : Line.Left(300)) { Clean.AppendChar(Character < 32 || Character == 127 ? TEXT(' ') : Character); }
	Out.Line = Clean.TrimStartAndEnd();
	FString GoalName;
	if (Object->TryGetStringField(TEXT("goal"), GoalName) && !GoalName.IsEmpty())
	{
		const FGameplayTag* Goal = Request.AllowedGoals.FindByPredicate([&](const FGameplayTag Tag) { return Tag.ToString() == GoalName; });
		if (!Goal) { Out = FAutonDialogueReply(); OutError = FString::Printf(TEXT("Goal %s is not allowed."), *GoalName.Left(80)); return false; }
		double Strength = 0.5;
		Object->TryGetNumberField(TEXT("strength"), Strength);
		Out.Goal = *Goal;
		Out.Strength = FMath::IsFinite(Strength) ? static_cast<float>(FMath::Clamp(Strength, 0.0, 1.0)) : 0.0f;
	}
	return true;
}

bool AutonDialogue::Apply(FAutonWorld& World, const FAutonId Agent, const FAutonDialogueReply& Reply)
{
	return Reply.Goal.IsValid() && World.ProposeGoal(Agent, Reply.Goal, 0.3f * Reply.Strength, 300.0f);
}

FString AutonDialogue::MakeFallbackLine(const FAutonWorld& World, const FAutonId Agent, const FAutonId Listener)
{
	const int32 Index = World.FindAgent(Agent);
	if (Index == INDEX_NONE || !World.Data.Agents[Index].Hot.Body.IsAlive()) { return FString(); }
	const FAutonHot& Hot = World.Data.Agents[Index].Hot;
	const FAutonMind& Mind = World.Data.Minds[Index];
	if (const FAutonRelationship* Relation = Mind.FindRelationship(Listener); Relation && Relation->IsHostile()) { return TEXT("Stay away from me."); }
	if (Mind.Emotion.Fear > 0.5f) { return TEXT("Not now. It isn't safe here."); }
	if (Hot.Body.Health < 0.4f) { return TEXT("I'm hurt. I need a medic."); }
	if (Hot.Needs.Thirst > 0.7f) { return TEXT("I need something to drink."); }
	if (Hot.Needs.Hunger > 0.7f) { return TEXT("I haven't eaten all day."); }
	for (const FAutonBelief& Belief : Mind.Knowledge.Beliefs)
	{
		if (Belief.Predicate == AutonTags::Belief_Reputation && Belief.Value < -0.5f && Belief.Subject != Listener)
		{
			const int32 Subject = World.FindAgent(Belief.Subject);
			if (Subject != INDEX_NONE) { const FString& Name = World.Data.Agents[Subject].Name;
				return Belief.Source == EAutonSource::Observed ? FString::Printf(TEXT("Watch out for %s. I've seen what they do."), *Name) : FString::Printf(TEXT("People say %s is trouble."), *Name); }
		}
	}
	if (Mind.Goal == AutonTags::Goal_Work) { return TEXT("I have work to do."); }
	return Mind.Personality.Sociability > 0.5f ? TEXT("Good to see you.") : TEXT("Yes?");
}

bool FAutonLoopbackProvider::IsLoopbackUrl(const FString& Url)
{
	FString Rest;
	if (!Url.Split(TEXT("://"), nullptr, &Rest) || !(Url.StartsWith(TEXT("http://")) || Url.StartsWith(TEXT("https://")))) { return false; }
	int32 End = Rest.Len();
	for (const TCHAR* Delimiter : { TEXT("/"), TEXT("?"), TEXT("#"), TEXT("\\") }) { const int32 Found = Rest.Find(Delimiter); if (Found != INDEX_NONE) { End = FMath::Min(End, Found); } }
	FString Host = Rest.Left(End);
	if (Host.Contains(TEXT("@"))) { return false; }
	if (Host.StartsWith(TEXT("[::1]"))) { return Host.Len() == 5 || Host[5] == TEXT(':'); }
	FString Name;
	if (Host.Split(TEXT(":"), &Name, nullptr)) { Host = Name; }
	return Host == TEXT("127.0.0.1") || Host == TEXT("localhost");
}

void FAutonLoopbackProvider::Generate(const FAutonDialogueRequest& Request, TFunction<void(const FString&)> OnDone)
{
	if (!IsLoopbackUrl(Url)) { OnDone(FString()); return; }
	FString Goals;
	for (const FGameplayTag Goal : Request.AllowedGoals) { Goals += Goal.ToString() + TEXT(" "); }
	const FString System = FString::Printf(TEXT("You voice one game character. Use only the facts given. Answer with one JSON object: ")
		TEXT("{\"line\": what they say, \"goal\": one of [%s] or an empty string, \"strength\": 0 to 1}.\n%s"), *Goals.TrimEnd(), *Request.Context);
	FString Body;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Body);
	Writer->WriteObjectStart();
	if (!Model.IsEmpty()) { Writer->WriteValue(TEXT("model"), Model); }
	Writer->WriteValue(TEXT("max_tokens"), 200);
	Writer->WriteArrayStart(TEXT("messages"));
	Writer->WriteObjectStart(); Writer->WriteValue(TEXT("role"), TEXT("system")); Writer->WriteValue(TEXT("content"), System); Writer->WriteObjectEnd();
	Writer->WriteObjectStart(); Writer->WriteValue(TEXT("role"), TEXT("user")); Writer->WriteValue(TEXT("content"), Request.SpeakerText); Writer->WriteObjectEnd();
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	Writer->Close();

	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(Url);
	Http->SetVerb(TEXT("POST"));
	Http->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Http->SetTimeout(20.0f);
	Http->SetContentAsString(Body);
	Http->OnProcessRequestComplete().BindLambda([OnDone = MoveTemp(OnDone)](FHttpRequestPtr, const FHttpResponsePtr Response, const bool bConnected)
	{
		FString Content;
		TSharedPtr<FJsonObject> Object;
		const TArray<TSharedPtr<FJsonValue>>* Choices = nullptr;
		if (bConnected && Response && Response->GetResponseCode() == 200 && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Object)
			&& Object && Object->TryGetArrayField(TEXT("choices"), Choices) && Choices->Num() > 0)
		{
			const TSharedPtr<FJsonObject>* Choice = nullptr;
			const TSharedPtr<FJsonObject>* Message = nullptr;
			if ((*Choices)[0]->TryGetObject(Choice) && (*Choice)->TryGetObjectField(TEXT("message"), Message)) { (*Message)->TryGetStringField(TEXT("content"), Content); }
		}
		OnDone(Content);
	});
	if (!Http->ProcessRequest()) { Http->OnProcessRequestComplete().ExecuteIfBound(Http, nullptr, false); }
}
