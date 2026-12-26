#pragma once

#include "CoreMinimal.h"
#include "RedFactionVirtualFileTypes.h"
#include "Widgets/SCompoundWidget.h"

class ARedFactionBrowserPlayerController;
class ITableRow;
class SEditableTextBox;
class SButton;
class SMultiLineEditableTextBox;
class SSearchBox;
class STableViewBase;
class STextBlock;
template <typename ItemType>
class SListView;

class SRedFactionAssetBrowser : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SRedFactionAssetBrowser)
    {
    }

        SLATE_ARGUMENT(TWeakObjectPtr<ARedFactionBrowserPlayerController>, OwnerController)

    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);

    void RefreshInstallRootFromSubsystem();
    void ShowRuntimeStartError(const FString& Error);

private:
    using FAssetItem = TSharedPtr<FString>;

    FReply HandleBrowseClicked();
    FReply HandleScanClicked();
    FReply HandleStartClicked();
    FReply HandleHideClicked();
    FReply HandleLoadSelectedLevelClicked();
    EActiveTimerReturnType LoadSelectedLevel(double CurrentTime, float DeltaTime);
    FReply HandleLoadSelectedMeshClicked();
    FReply HandleInspectSelectedTableClicked();

    void HandleFilterTextChanged(const FText& InFilterText);
    void HandleLevelSelectionChanged(FAssetItem InItem, ESelectInfo::Type SelectInfo);
    void HandleMeshSelectionChanged(FAssetItem InItem, ESelectInfo::Type SelectInfo);
    void HandleTableSelectionChanged(FAssetItem InItem, ESelectInfo::Type SelectInfo);
    void HandleLevelDoubleClicked(FAssetItem InItem);
    void HandleMeshDoubleClicked(FAssetItem InItem);
    void HandleTableDoubleClicked(FAssetItem InItem);

    void RebuildFilteredItems();
    void RefreshCountLabels();
    void SetStatusText(const FString& InStatusText);
    void SetSummaryText(const FString& InSummaryText);
    void SetDetailsText(const FString& InDetailsText);
    const FRedFactionAssetStreamManifestEntry* FindStreamManifestEntry(const FString& LogicalFileName) const;

    TSharedRef<ITableRow> GenerateAssetRow(FAssetItem InItem, const TSharedRef<STableViewBase>& OwnerTable) const;
    TSharedRef<SWidget> BuildLevelColumn();
    TSharedRef<SWidget> BuildMeshColumn();
    TSharedRef<SWidget> BuildTableAndDetailsColumn();

    TWeakObjectPtr<ARedFactionBrowserPlayerController> OwnerController;

    FRedFactionAssetScanResults ScanResults;
    FRedFactionAssetStreamManifest StreamManifest;
    FString ActiveFilter;

    FAssetItem SelectedLevelItem;
    bool bLoadingLevel = false;
    FAssetItem SelectedMeshItem;
    FAssetItem SelectedTableItem;

    TArray<FAssetItem> FilteredLevelItems;
    TArray<FAssetItem> FilteredMeshItems;
    TArray<FAssetItem> FilteredTableItems;

    TSharedPtr<SEditableTextBox> InstallPathTextBox;
    TSharedPtr<SButton> StartButton;
    TSharedPtr<SSearchBox> FilterTextBox;
    TSharedPtr<STextBlock> SummaryTextBlock;
    TSharedPtr<STextBlock> StatusTextBlock;
    TSharedPtr<STextBlock> LevelHeaderTextBlock;
    TSharedPtr<STextBlock> MeshHeaderTextBlock;
    TSharedPtr<STextBlock> TableHeaderTextBlock;
    TSharedPtr<SMultiLineEditableTextBox> DetailsTextBox;
    TSharedPtr<SListView<FAssetItem>> LevelListView;
    TSharedPtr<SListView<FAssetItem>> MeshListView;
    TSharedPtr<SListView<FAssetItem>> TableListView;
};
