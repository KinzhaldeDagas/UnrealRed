#include "AGRBuilder.h"
#include "ContentBrowserMenuContexts.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "IContentBrowserSingleton.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "AGR"

namespace
{
void Reconstruct(const TArray<UObject*>& Selected)
{
	const UAGRSettings* Settings = GetDefault<UAGRSettings>();
	FScopedSlowTask Task(Selected.Num(), LOCTEXT("Working", "Reconstructing surfaces"));
	Task.MakeDialog(true);
	TArray<UObject*> Made;
	FString Problems;
	for (UObject* Object : Selected)
	{
		if (Task.ShouldCancel()) break;
		Task.EnterProgressFrame(1, FText::FromString(Object->GetName()));
		FString Error;
		auto* Mesh = Cast<UStaticMesh>(Object);
		if (auto* Texture = Cast<UTexture2D>(Object))
			Mesh = AGRBuilder::MakePanel(Settings->OutputRoot, Texture, Settings->Defaults.TileMm > 0 ? Settings->Defaults.TileMm : Texture->Source.GetSizeX() * 15.625f, Error);
		if (Mesh)
		{
			const FAGRBuildResult R = AGRBuilder::Build(Mesh, Settings->Defaults, Settings->OutputRoot);
			Error = R.Error;
			if (R.Asset) Made.Add(R.Asset);
		}
		if (!Error.IsEmpty()) Problems += Object->GetName() + TEXT(": ") + Error + TEXT("\n");
	}
	if (Made.Num()) FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().SyncBrowserToAssets(Made);
	if (!Problems.IsEmpty()) FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Problems));
}

void Compare(const TArray<UObject*>& Selected)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World) return;
	const FScopedTransaction Transaction(LOCTEXT("Place", "Place AGR comparison"));
	double Y = 0;
	for (UObject* Object : Selected)
		if (auto* R = Cast<UAGRReconstruction>(Object); R && R->Source)
		{
			auto* Actor = World->SpawnActor<AAGRComparisonActor>(FVector(0, Y, 0), FRotator::ZeroRotator);
			Actor->Show(R, EAGRView::SideBySide);
			Actor->SetActorLabel(TEXT("AGR ") + R->Source->GetName());
			Y += R->Source->GetBoundingBox().GetSize().Y * 2.5;
		}
}

void Entry(FName Menu, FName Name, FText Label, FText Tip, void (*Action)(const TArray<UObject*>&))
{
	UToolMenus::Get()->ExtendMenu(Menu)->FindOrAddSection("GetAssetActions").AddDynamicEntry(Name, FNewToolMenuSectionDelegate::CreateLambda([=](FToolMenuSection& Section)
	{
		const auto* Context = Section.FindContext<UContentBrowserAssetContextMenuContext>();
		if (!Context || Context->SelectedAssets.IsEmpty()) return;
		Section.AddMenuEntry(Name, Label, Tip, FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Action, Assets = Context->SelectedAssets]
		{
			TArray<UObject*> Objects;
			for (const FAssetData& A : Assets) if (UObject* O = A.GetAsset()) Objects.Add(O);
			Action(Objects);
		})));
	}));
}
} // namespace

class FAGREditorModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		if (IsRunningCommandlet()) return;
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([this]
		{
			FToolMenuOwnerScoped Owner(this);
			const FText Label = LOCTEXT("Reconstruct", "Reconstruct geometry (AGR)");
			const FText Tip = LOCTEXT("ReconstructTip", "Makes a new mesh, textures and materials with real relief. The selected asset stays as it is. Options are in Project Settings, Plugins.");
			Entry("ContentBrowser.AssetContextMenu.StaticMesh", "AGRReconstruct", Label, Tip, &Reconstruct);
			Entry("ContentBrowser.AssetContextMenu.Texture2D", "AGRReconstruct", Label, Tip, &Reconstruct);
			Entry("ContentBrowser.AssetContextMenu.AGRReconstruction", "AGRCompare", LOCTEXT("Compare", "Place comparison in level"), LOCTEXT("CompareTip", "Puts the source and the result side by side."), &Compare);
		}));
	}
	virtual void ShutdownModule() override
	{
		if (UObjectInitialized() && !IsRunningCommandlet()) UToolMenus::UnregisterOwner(this);
	}
};
IMPLEMENT_MODULE(FAGREditorModule, AGREditor)
#undef LOCTEXT_NAMESPACE
