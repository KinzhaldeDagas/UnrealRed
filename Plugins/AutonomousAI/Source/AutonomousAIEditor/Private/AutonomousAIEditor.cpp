#include "AutonFactories.h"
#include "AutonAssets.h"
#include "AutonWorldSubsystem.h"
#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

UAutonDomainFactory::UAutonDomainFactory() { SupportedClass = UAutonDomainAsset::StaticClass(); bCreateNew = true; bEditAfterNew = true; }

UObject* UAutonDomainFactory::FactoryCreateNew(UClass* Class, UObject* Parent, const FName Name, const EObjectFlags Flags, UObject*, FFeedbackContext*)
{
	UAutonDomainAsset* Asset = NewObject<UAutonDomainAsset>(Parent, Class, Name, Flags);
	Asset->Domain = FAutonDomainDef::MakeDefault();
	return Asset;
}

UAutonArchetypeFactory::UAutonArchetypeFactory() { SupportedClass = UAutonArchetypeAsset::StaticClass(); bCreateNew = true; bEditAfterNew = true; }

UObject* UAutonArchetypeFactory::FactoryCreateNew(UClass* Class, UObject* Parent, const FName Name, const EObjectFlags Flags, UObject*, FFeedbackContext*)
{
	return NewObject<UAutonArchetypeAsset>(Parent, Class, Name, Flags);
}

// Lists the agents of the running game and shows the mind of the selected one.
class SAutonInspector : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAutonInspector) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&)
	{
		ChildSlot
		[
			SNew(SSplitter)
			+ SSplitter::Slot().Value(0.35f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[ SNew(SSearchBox).OnTextChanged_Lambda([this](const FText& Text) { Filter = Text.ToString(); Refresh(); }) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(4)[ SNew(STextBlock).Text_Lambda([this] { return Summary; }) ]
				+ SVerticalBox::Slot().FillHeight(1)
				[
					SAssignNew(List, SListView<TSharedPtr<int64>>).ListItemsSource(&Items).SelectionMode(ESelectionMode::Single)
					.OnGenerateRow(this, &SAutonInspector::MakeRow)
					.OnSelectionChanged_Lambda([this](const TSharedPtr<int64> Item, ESelectInfo::Type) { Selected = Item ? *Item : Selected; })
				]
			]
			+ SSplitter::Slot().Value(0.65f)
			[
				SNew(SScrollBox) + SScrollBox::Slot().Padding(6)
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Mono", 9)).Text_Lambda([this] { return Details; })
				]
			]
		];
		RegisterActiveTimer(0.5f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float) { Refresh(); return EActiveTimerReturnType::Continue; }));
		Refresh();
	}

private:
	static const UAutonWorldSubsystem* FindSubsystem() { return GEditor && GEditor->PlayWorld ? GEditor->PlayWorld->GetSubsystem<UAutonWorldSubsystem>() : nullptr; }

	TSharedRef<ITableRow> MakeRow(const TSharedPtr<int64> Item, const TSharedRef<STableViewBase>& Owner)
	{
		return SNew(STableRow<TSharedPtr<int64>>, Owner)
		[
			SNew(STextBlock).Text_Lambda([Id = *Item]
			{
				const UAutonWorldSubsystem* Subsystem = FindSubsystem();
				const int32 Index = Subsystem ? Subsystem->GetSimulation().FindAgent(Id) : INDEX_NONE;
				if (Index == INDEX_NONE) { return FText::GetEmpty(); }
				const FAutonWorldData& Data = Subsystem->GetSimulation().Data;
				return FText::FromString(FString::Printf(TEXT("%lld  %s  %s"), Id, *Data.Agents[Index].Name, *Data.Minds[Index].Goal.GetTagLeafName().ToString()));
			})
		];
	}

	void Refresh()
	{
		const UAutonWorldSubsystem* Subsystem = FindSubsystem();
		if (!Subsystem)
		{
			Summary = INVTEXT("Start Play In Editor to inspect agents.");
			Details = FText::GetEmpty();
			if (!Items.IsEmpty()) { Items.Reset(); List->RequestListRefresh(); }
			return;
		}
		const FAutonWorld& World = Subsystem->GetSimulation();
		TArray<TSharedPtr<int64>> Next;
		for (const FAutonAgent& Agent : World.Data.Agents)
		{
			if (Filter.IsEmpty() || Agent.Name.Contains(Filter) || Agent.Faction.ToString().Contains(Filter)) { Next.Add(MakeShared<int64>(Agent.Id)); }
			if (Next.Num() >= 500) { break; }
		}
		bool bSame = Next.Num() == Items.Num();
		for (int32 Index = 0; bSame && Index < Next.Num(); ++Index) { bSame = *Next[Index] == *Items[Index]; }
		if (!bSame) { Items = MoveTemp(Next); List->RequestListRefresh(); }
		Summary = FText::FromString(FString::Printf(TEXT("%d agents, %d actors, %d thinks, %d deferred"), World.Data.Agents.Num(), Subsystem->GetActorCount(), World.LastStep.Thinks, World.LastStep.Deferred));
		Details = Selected != 0 ? FText::FromString(World.Describe(Selected)) : INVTEXT("Select an agent.");
	}

	TArray<TSharedPtr<int64>> Items;
	TSharedPtr<SListView<TSharedPtr<int64>>> List;
	FString Filter;
	FText Summary, Details;
	int64 Selected = 0;
};

class FAutonomousAIEditorModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		if (!FSlateApplication::IsInitialized()) { return; } // Commandlets.
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&) { return SNew(SDockTab).TabRole(NomadTab)[ SNew(SAutonInspector) ]; }))
			.SetDisplayName(INVTEXT("Autonomous AI Inspector"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory());
	}
	virtual void ShutdownModule() override { if (FSlateApplication::IsInitialized()) { FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName); } }
	const FName TabName = TEXT("AutonomousAIInspector");
};

IMPLEMENT_MODULE(FAutonomousAIEditorModule, AutonomousAIEditor)
