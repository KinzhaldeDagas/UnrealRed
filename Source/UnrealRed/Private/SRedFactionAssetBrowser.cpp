#include "SRedFactionAssetBrowser.h"

#include "RedFactionBrowserPlayerController.h"

#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

namespace
{
    FString FormatByteCount(const int64 Bytes)
    {
        static constexpr double KiB = 1024.0;
        static constexpr double MiB = KiB * 1024.0;
        static constexpr double GiB = MiB * 1024.0;

        if (Bytes >= static_cast<int64>(GiB))
        {
            return FString::Printf(TEXT("%.2f GiB"), static_cast<double>(Bytes) / GiB);
        }

        if (Bytes >= static_cast<int64>(MiB))
        {
            return FString::Printf(TEXT("%.2f MiB"), static_cast<double>(Bytes) / MiB);
        }

        if (Bytes >= static_cast<int64>(KiB))
        {
            return FString::Printf(TEXT("%.2f KiB"), static_cast<double>(Bytes) / KiB);
        }

        return FString::Printf(TEXT("%lld bytes"), static_cast<long long>(Bytes));
    }

    FString DescribeStreamedAssetKind(const ERedFactionStreamedAssetKind AssetKind)
    {
        switch (AssetKind)
        {
            case ERedFactionStreamedAssetKind::Level:
                return TEXT("Level");

            case ERedFactionStreamedAssetKind::StaticMesh:
                return TEXT("Static Mesh");

            case ERedFactionStreamedAssetKind::CharacterMesh:
                return TEXT("Character Mesh");

            case ERedFactionStreamedAssetKind::Animation:
                return TEXT("Animation");

            case ERedFactionStreamedAssetKind::Table:
                return TEXT("Table");

            case ERedFactionStreamedAssetKind::Texture:
                return TEXT("Texture");

            case ERedFactionStreamedAssetKind::Audio:
                return TEXT("Audio");

            case ERedFactionStreamedAssetKind::Movie:
                return TEXT("Movie");

            case ERedFactionStreamedAssetKind::Unknown:
            default:
                return TEXT("Unknown");
        }
    }

    FString BuildStreamManifestEntryDetails(const FRedFactionAssetStreamManifestEntry& Entry)
    {
        return FString::Printf(
            TEXT("Selected asset: %s\nKind: %s\nSize: %s\nArchive: %s\nArchive offset: %lld\nStreaming priority: %d\n\nThis file can be read through the virtual-file cache or the async batch streaming node."),
            *Entry.LogicalFileName,
            *DescribeStreamedAssetKind(Entry.AssetKind),
            *FormatByteCount(Entry.Location.Size),
            *Entry.Location.SourceArchivePath,
            static_cast<long long>(Entry.Location.Offset),
            Entry.StreamingPriority);
    }
}

void SRedFactionAssetBrowser::Construct(const FArguments& InArgs)
{
    OwnerController = InArgs._OwnerController;

    ChildSlot
    [
        SNew(SBorder)
        .BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
        .BorderBackgroundColor(FLinearColor(0.05f, 0.06f, 0.08f, 0.94f))
        .Padding(18.0f)
        [
            SNew(SBox)
            .WidthOverride(1450.0f)
            .HeightOverride(780.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    .FillWidth(1.0f)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot()
                        .AutoHeight()
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Red Faction Browser")))
                            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 20))
                        ]
                        + SVerticalBox::Slot()
                        .AutoHeight()
                        .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(WITH_EDITOR
                                ? TEXT("Pick the Red Faction folder or its Data folder, scan the VPP archives, then double-click a mesh or level to preview it in PIE.")
                                : TEXT("Paste the Red Faction folder or its Data folder, scan the VPP archives, then double-click a mesh or level to preview it.")))
                            .AutoWrapText(true)
                            .ColorAndOpacity(FSlateColor(FLinearColor(0.80f, 0.84f, 0.90f)))
                        ]
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .VAlign(VAlign_Top)
                    .Padding(12.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SAssignNew(StartButton, SButton)
                        .Text(FText::FromString(TEXT("Start")))
                        .ToolTipText(FText::FromString(TEXT("Begin the Red Faction startup sequence using the selected installation.")))
                        .IsEnabled_Lambda([this]()
                        {
                            return InstallPathTextBox.IsValid() && !InstallPathTextBox->GetText().IsEmpty();
                        })
                        .OnClicked(this, &SRedFactionAssetBrowser::HandleStartClicked)
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .VAlign(VAlign_Top)
                    .Padding(8.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("Hide Panel")))
                        .OnClicked(this, &SRedFactionAssetBrowser::HandleHideClicked)
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 14.0f, 0.0f, 0.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    .FillWidth(1.0f)
                    [
                        SAssignNew(InstallPathTextBox, SEditableTextBox)
                        .HintText(FText::FromString(TEXT("Select the Red Faction folder or Data folder...")))
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .Padding(10.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("Browse...")))
                        .Visibility((WITH_EDITOR || PLATFORM_MAC) ? EVisibility::Visible : EVisibility::Collapsed)
                        .ToolTipText(FText::FromString(TEXT("Select your Red Faction installation folder or its Data folder.")))
                        .OnClicked(this, &SRedFactionAssetBrowser::HandleBrowseClicked)
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .Padding(10.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("Scan Assets")))
                        .OnClicked(this, &SRedFactionAssetBrowser::HandleScanClicked)
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 10.0f, 0.0f, 0.0f)
                [
                    SAssignNew(SummaryTextBlock, STextBlock)
                    .AutoWrapText(true)
                    .ColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.95f, 0.98f)))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SAssignNew(StatusTextBlock, STextBlock)
                    .AutoWrapText(true)
                    .ColorAndOpacity(FSlateColor(FLinearColor(0.72f, 0.84f, 1.00f)))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 12.0f, 0.0f, 0.0f)
                [
                    SAssignNew(FilterTextBox, SSearchBox)
                    .HintText(FText::FromString(TEXT("Filter scanned asset names")))
                    .OnTextChanged(this, &SRedFactionAssetBrowser::HandleFilterTextChanged)
                ]
                + SVerticalBox::Slot()
                .FillHeight(1.0f)
                .Padding(0.0f, 14.0f, 0.0f, 0.0f)
                [
                    SNew(SSplitter)
                    + SSplitter::Slot()
                    .Value(0.33f)
                    [
                        BuildLevelColumn()
                    ]
                    + SSplitter::Slot()
                    .Value(0.33f)
                    [
                        BuildMeshColumn()
                    ]
                    + SSplitter::Slot()
                    .Value(0.34f)
                    [
                        BuildTableAndDetailsColumn()
                    ]
                ]
            ]
        ]
    ];

    RefreshInstallRootFromSubsystem();
    SetSummaryText(TEXT("No scan has run yet."));
    SetStatusText(TEXT("Select the Red Faction folder or Data folder and press Scan Assets. Press K after hiding the panel to bring it back."));
    SetDetailsText(TEXT("Tables can be inspected as parsed text, while levels and meshes can be spawned directly into the current PIE world."));
    RefreshCountLabels();
}

void SRedFactionAssetBrowser::RefreshInstallRootFromSubsystem()
{
    if (!InstallPathTextBox.IsValid() || !OwnerController.IsValid())
    {
        return;
    }

    FString CurrentInstallRoot = OwnerController->GetCurrentInstallRoot();
    // Keeps a saved folder visible while its drive is missing.
    if (CurrentInstallRoot.IsEmpty()) CurrentInstallRoot = OwnerController->GetSavedInstallRoot();
    if (!CurrentInstallRoot.IsEmpty())
    {
        InstallPathTextBox->SetText(FText::FromString(CurrentInstallRoot));
    }
}

void SRedFactionAssetBrowser::ShowRuntimeStartError(const FString& Error)
{
    SetStatusText(Error);
}

FReply SRedFactionAssetBrowser::HandleBrowseClicked()
{
    if (!OwnerController.IsValid())
    {
        SetStatusText(TEXT("Browser controller is unavailable."));
        return FReply::Handled();
    }

    FString PickedInstallRoot;
    FString Error;
    if (OwnerController->PickInstallRoot(PickedInstallRoot, Error))
    {
        if (InstallPathTextBox.IsValid())
        {
            InstallPathTextBox->SetText(FText::FromString(PickedInstallRoot));
        }

        if (OwnerController->RememberInstallRoot(PickedInstallRoot, Error))
        {
            SetStatusText(TEXT("Folder selected and saved for the next start. Press Start to play, or Scan Assets to list its files."));
        }
        else
        {
            SetStatusText(Error);
        }
    }
    else if (!Error.IsEmpty())
    {
        SetStatusText(Error);
    }

    return FReply::Handled();
}

FReply SRedFactionAssetBrowser::HandleScanClicked()
{
    if (!OwnerController.IsValid())
    {
        SetStatusText(TEXT("Browser controller is unavailable."));
        return FReply::Handled();
    }

    const FString InstallRoot = InstallPathTextBox.IsValid()
        ? InstallPathTextBox->GetText().ToString().TrimStartAndEnd()
        : FString();

    if (InstallRoot.IsEmpty())
    {
        SetStatusText(TEXT("Enter or browse to a Red Faction install folder first."));
        return FReply::Handled();
    }

    FString Error;
    if (!OwnerController->ApplyInstallRootOverride(InstallRoot, Error))
    {
        SetStatusText(Error);
        return FReply::Handled();
    }

    if (!OwnerController->ScanImportableAssets(ScanResults, Error))
    {
        SetStatusText(Error);
        return FReply::Handled();
    }

    FString ManifestError;
    const bool bBuiltStreamManifest = OwnerController->BuildAssetStreamManifest(StreamManifest, ManifestError);
    if (!bBuiltStreamManifest)
    {
        StreamManifest = FRedFactionAssetStreamManifest();
    }

    FRedFactionAssetStreamCacheStats CacheStats;
    OwnerController->GetVirtualFileCacheStats(CacheStats);

    if (InstallPathTextBox.IsValid())
    {
        InstallPathTextBox->SetText(FText::FromString(ScanResults.InstallRoot));
    }

    RebuildFilteredItems();

    SetSummaryText(FString::Printf(
        TEXT("Install files: %d | Archives: %d | Virtual files: %d | Levels: %d | Meshes: %d | Tables: %d | Textures: %d | Other: %d"),
        ScanResults.InstallFileCount,
        ScanResults.ArchivePaths.Num(),
        ScanResults.VirtualFileCount,
        ScanResults.LevelFiles.Num(),
        ScanResults.MeshFiles.Num(),
        ScanResults.TableFiles.Num(),
        ScanResults.TextureFiles.Num(),
        ScanResults.OtherVirtualFileCount));

    SetStatusText(bBuiltStreamManifest
        ? TEXT("Scan complete. Stream manifest is ready; double-click a level or mesh to import it into the current PIE world.")
        : FString::Printf(TEXT("Scan complete, but stream manifest failed: %s"), *ManifestError));

    if (bBuiltStreamManifest)
    {
        SetDetailsText(FString::Printf(
            TEXT("Install Root:\n%s\n\nStream Manifest:\nEntries: %d\nTotal virtual bytes: %s\nLevels: %d | Meshes: %d | Animations: %d | Tables: %d | Textures: %d | Audio: %d | Movies: %d | Other: %d\n\nVirtual File Cache:\nFiles: %d\nUsed: %s / %s"),
            *StreamManifest.InstallRoot,
            StreamManifest.EntryCount,
            *FormatByteCount(StreamManifest.TotalBytes),
            StreamManifest.LevelCount,
            StreamManifest.MeshCount,
            StreamManifest.AnimationCount,
            StreamManifest.TableCount,
            StreamManifest.TextureCount,
            StreamManifest.AudioCount,
            StreamManifest.MovieCount,
            StreamManifest.OtherCount,
            CacheStats.CachedFileCount,
            *FormatByteCount(CacheStats.CachedBytes),
            *FormatByteCount(CacheStats.CacheBudgetBytes)));
    }
    else
    {
        SetDetailsText(FString::Printf(
            TEXT("Install Root:\n%s\n\nTextures are indexed for discovery, but the stream manifest could not be built:\n%s"),
            *ScanResults.InstallRoot,
            *ManifestError));
    }

    return FReply::Handled();
}

FReply SRedFactionAssetBrowser::HandleHideClicked()
{
    if (OwnerController.IsValid())
    {
        OwnerController->ToggleBrowser();
    }

    return FReply::Handled();
}

FReply SRedFactionAssetBrowser::HandleStartClicked()
{
    if (!OwnerController.IsValid())
    {
        SetStatusText(TEXT("Browser controller is unavailable."));
        return FReply::Handled();
    }

    const FString InstallRoot = InstallPathTextBox.IsValid()
        ? InstallPathTextBox->GetText().ToString().TrimStartAndEnd()
        : FString();
    if (InstallRoot.IsEmpty())
    {
        SetStatusText(TEXT("Select a Red Faction installation before starting."));
        return FReply::Handled();
    }

    SetStatusText(TEXT("Preparing the selected-install startup sequence..."));
    FString Error;
    const FString CurrentInstallRoot = OwnerController->GetCurrentInstallRoot();
    if ((CurrentInstallRoot.IsEmpty() || !FPaths::IsSamePath(CurrentInstallRoot, InstallRoot)) &&
        !OwnerController->ApplyInstallRootOverride(InstallRoot, Error, false))
    {
        SetStatusText(Error);
        return FReply::Handled();
    }
    // A typed folder counts as chosen once it is started.
    FString IgnoredError;
    OwnerController->RememberInstallRoot(InstallRoot, IgnoredError);
    if (!OwnerController->StartRedFactionRuntime(Error))
    {
        SetStatusText(Error);
    }

    return FReply::Handled();
}

FReply SRedFactionAssetBrowser::HandleLoadSelectedLevelClicked()
{
    if (!OwnerController.IsValid())
    {
        SetStatusText(TEXT("Browser controller is unavailable."));
        return FReply::Handled();
    }

    if (!SelectedLevelItem.IsValid())
    {
        SetStatusText(TEXT("Select a level first."));
        return FReply::Handled();
    }

    if (bLoadingLevel) return FReply::Handled();
    // The import blocks the game, so let the message reach the screen first.
    bLoadingLevel = true;
    SetStatusText(FString::Printf(TEXT("Loading %s, please wait..."), **SelectedLevelItem));
    RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateSP(this, &SRedFactionAssetBrowser::LoadSelectedLevel));
    return FReply::Handled();
}

EActiveTimerReturnType SRedFactionAssetBrowser::LoadSelectedLevel(double, float)
{
    bLoadingLevel = false;
    if (!OwnerController.IsValid() || !SelectedLevelItem.IsValid()) return EActiveTimerReturnType::Stop;
    const FString Level = *SelectedLevelItem;
    FString Error;
    if (!OwnerController->OpenLevelFromBrowser(Level, Error))
    {
        SetStatusText(Error);
        return EActiveTimerReturnType::Stop;
    }
    SetStatusText(FString::Printf(TEXT("Loaded level: %s"), *Level));
    SetDetailsText(FString::Printf(TEXT("%s is running. Press K to pick another level."), *Level));
    return EActiveTimerReturnType::Stop;
}

FReply SRedFactionAssetBrowser::HandleLoadSelectedMeshClicked()
{
    if (!OwnerController.IsValid())
    {
        SetStatusText(TEXT("Browser controller is unavailable."));
        return FReply::Handled();
    }

    if (!SelectedMeshItem.IsValid())
    {
        SetStatusText(TEXT("Select a mesh first."));
        return FReply::Handled();
    }

    FString Error;
    if (!OwnerController->LoadMeshPreview(*SelectedMeshItem, Error))
    {
        SetStatusText(Error);
        return FReply::Handled();
    }

    SetStatusText(FString::Printf(TEXT("Loaded mesh preview: %s"), **SelectedMeshItem));
    SetDetailsText(FString::Printf(
        TEXT("Loaded mesh preview for %s.\n\nThe preview actor is spawned a short distance in front of the active camera."),
        **SelectedMeshItem));

    return FReply::Handled();
}

FReply SRedFactionAssetBrowser::HandleInspectSelectedTableClicked()
{
    if (!OwnerController.IsValid())
    {
        SetStatusText(TEXT("Browser controller is unavailable."));
        return FReply::Handled();
    }

    if (!SelectedTableItem.IsValid())
    {
        SetStatusText(TEXT("Select a table first."));
        return FReply::Handled();
    }

    FString PreviewText;
    FString Error;
    if (!OwnerController->InspectTableAsset(*SelectedTableItem, PreviewText, Error))
    {
        SetStatusText(Error);
        return FReply::Handled();
    }

    SetStatusText(FString::Printf(TEXT("Parsed table: %s"), **SelectedTableItem));
    SetDetailsText(PreviewText);
    return FReply::Handled();
}

void SRedFactionAssetBrowser::HandleFilterTextChanged(const FText& InFilterText)
{
    ActiveFilter = InFilterText.ToString().TrimStartAndEnd();
    RebuildFilteredItems();
}

void SRedFactionAssetBrowser::HandleLevelSelectionChanged(FAssetItem InItem, ESelectInfo::Type)
{
    SelectedLevelItem = InItem;
    if (SelectedLevelItem.IsValid())
    {
        if (const FRedFactionAssetStreamManifestEntry* ManifestEntry = FindStreamManifestEntry(**SelectedLevelItem))
        {
            SetDetailsText(BuildStreamManifestEntryDetails(*ManifestEntry));
            return;
        }

        SetDetailsText(FString::Printf(
            TEXT("Selected level: %s\n\nDouble-click or use Load Selected Level to import the level's static geometry into the current PIE session."),
            **SelectedLevelItem));
    }
}

void SRedFactionAssetBrowser::HandleMeshSelectionChanged(FAssetItem InItem, ESelectInfo::Type)
{
    SelectedMeshItem = InItem;
    if (SelectedMeshItem.IsValid())
    {
        if (const FRedFactionAssetStreamManifestEntry* ManifestEntry = FindStreamManifestEntry(**SelectedMeshItem))
        {
            SetDetailsText(BuildStreamManifestEntryDetails(*ManifestEntry));
            return;
        }

        SetDetailsText(FString::Printf(
            TEXT("Selected mesh: %s\n\nDouble-click or use Load Selected Mesh to spawn a runtime preview a short distance in front of the camera."),
            **SelectedMeshItem));
    }
}

void SRedFactionAssetBrowser::HandleTableSelectionChanged(FAssetItem InItem, ESelectInfo::Type)
{
    SelectedTableItem = InItem;
    if (SelectedTableItem.IsValid())
    {
        if (const FRedFactionAssetStreamManifestEntry* ManifestEntry = FindStreamManifestEntry(**SelectedTableItem))
        {
            SetDetailsText(BuildStreamManifestEntryDetails(*ManifestEntry));
            return;
        }

        SetDetailsText(FString::Printf(
            TEXT("Selected table: %s\n\nUse Inspect Selected Table to parse the table and dump a readable preview here."),
            **SelectedTableItem));
    }
}

void SRedFactionAssetBrowser::HandleLevelDoubleClicked(FAssetItem InItem)
{
    SelectedLevelItem = InItem;
    HandleLoadSelectedLevelClicked();
}

void SRedFactionAssetBrowser::HandleMeshDoubleClicked(FAssetItem InItem)
{
    SelectedMeshItem = InItem;
    HandleLoadSelectedMeshClicked();
}

void SRedFactionAssetBrowser::HandleTableDoubleClicked(FAssetItem InItem)
{
    SelectedTableItem = InItem;
    HandleInspectSelectedTableClicked();
}

void SRedFactionAssetBrowser::RebuildFilteredItems()
{
    auto RebuildList = [this](const TArray<FString>& Source, TArray<FAssetItem>& Destination)
    {
        Destination.Reset();

        for (const FString& Entry : Source)
        {
            if (ActiveFilter.IsEmpty() || Entry.Contains(ActiveFilter, ESearchCase::IgnoreCase))
            {
                Destination.Add(MakeShared<FString>(Entry));
            }
        }
    };

    RebuildList(ScanResults.LevelFiles, FilteredLevelItems);
    RebuildList(ScanResults.MeshFiles, FilteredMeshItems);
    RebuildList(ScanResults.TableFiles, FilteredTableItems);

    SelectedLevelItem.Reset();
    SelectedMeshItem.Reset();
    SelectedTableItem.Reset();

    if (LevelListView.IsValid())
    {
        LevelListView->ClearSelection();
        LevelListView->RequestListRefresh();
    }

    if (MeshListView.IsValid())
    {
        MeshListView->ClearSelection();
        MeshListView->RequestListRefresh();
    }

    if (TableListView.IsValid())
    {
        TableListView->ClearSelection();
        TableListView->RequestListRefresh();
    }

    RefreshCountLabels();
}

void SRedFactionAssetBrowser::RefreshCountLabels()
{
    const auto MakeLabel = [](const TCHAR* Title, const int32 FilteredCount, const int32 TotalCount) -> FString
    {
        return FilteredCount == TotalCount
            ? FString::Printf(TEXT("%s (%d)"), Title, TotalCount)
            : FString::Printf(TEXT("%s (%d / %d)"), Title, FilteredCount, TotalCount);
    };

    if (LevelHeaderTextBlock.IsValid())
    {
        LevelHeaderTextBlock->SetText(FText::FromString(MakeLabel(TEXT("Levels"), FilteredLevelItems.Num(), ScanResults.LevelFiles.Num())));
    }

    if (MeshHeaderTextBlock.IsValid())
    {
        MeshHeaderTextBlock->SetText(FText::FromString(MakeLabel(TEXT("Meshes"), FilteredMeshItems.Num(), ScanResults.MeshFiles.Num())));
    }

    if (TableHeaderTextBlock.IsValid())
    {
        TableHeaderTextBlock->SetText(FText::FromString(MakeLabel(TEXT("Tables"), FilteredTableItems.Num(), ScanResults.TableFiles.Num())));
    }
}

void SRedFactionAssetBrowser::SetStatusText(const FString& InStatusText)
{
    if (StatusTextBlock.IsValid())
    {
        StatusTextBlock->SetText(FText::FromString(InStatusText));
    }
}

void SRedFactionAssetBrowser::SetSummaryText(const FString& InSummaryText)
{
    if (SummaryTextBlock.IsValid())
    {
        SummaryTextBlock->SetText(FText::FromString(InSummaryText));
    }
}

void SRedFactionAssetBrowser::SetDetailsText(const FString& InDetailsText)
{
    if (DetailsTextBox.IsValid())
    {
        DetailsTextBox->SetText(FText::FromString(InDetailsText));
    }
}

const FRedFactionAssetStreamManifestEntry* SRedFactionAssetBrowser::FindStreamManifestEntry(const FString& LogicalFileName) const
{
    for (const FRedFactionAssetStreamManifestEntry& Entry : StreamManifest.Entries)
    {
        if (Entry.LogicalFileName.Equals(LogicalFileName, ESearchCase::IgnoreCase))
        {
            return &Entry;
        }
    }

    return nullptr;
}

TSharedRef<ITableRow> SRedFactionAssetBrowser::GenerateAssetRow(FAssetItem InItem, const TSharedRef<STableViewBase>& OwnerTable) const
{
    return SNew(STableRow<FAssetItem>, OwnerTable)
    [
        SNew(STextBlock)
        .Text(FText::FromString(InItem.IsValid() ? *InItem : FString()))
        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
    ];
}

TSharedRef<SWidget> SRedFactionAssetBrowser::BuildLevelColumn()
{
    return SNew(SBorder)
        .BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
        .Padding(12.0f)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SAssignNew(LevelHeaderTextBlock, STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("RFL levels that can be spawned as static geometry previews.")))
                .AutoWrapText(true)
                .ColorAndOpacity(FSlateColor(FLinearColor(0.78f, 0.82f, 0.88f)))
            ]
            + SVerticalBox::Slot()
            .FillHeight(1.0f)
            .Padding(0.0f, 8.0f, 0.0f, 8.0f)
            [
                SAssignNew(LevelListView, SListView<FAssetItem>)
                .ListItemsSource(&FilteredLevelItems)
                .SelectionMode(ESelectionMode::Single)
                .OnGenerateRow(this, &SRedFactionAssetBrowser::GenerateAssetRow)
                .OnSelectionChanged(this, &SRedFactionAssetBrowser::HandleLevelSelectionChanged)
                .OnMouseButtonDoubleClick(this, &SRedFactionAssetBrowser::HandleLevelDoubleClicked)
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(SButton)
                .Text(FText::FromString(TEXT("Load Selected Level")))
                .OnClicked(this, &SRedFactionAssetBrowser::HandleLoadSelectedLevelClicked)
            ]
        ];
}

TSharedRef<SWidget> SRedFactionAssetBrowser::BuildMeshColumn()
{
    return SNew(SBorder)
        .BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
        .Padding(12.0f)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SAssignNew(MeshHeaderTextBlock, STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("V3M and V3C meshes that can be spawned as runtime previews.")))
                .AutoWrapText(true)
                .ColorAndOpacity(FSlateColor(FLinearColor(0.78f, 0.82f, 0.88f)))
            ]
            + SVerticalBox::Slot()
            .FillHeight(1.0f)
            .Padding(0.0f, 8.0f, 0.0f, 8.0f)
            [
                SAssignNew(MeshListView, SListView<FAssetItem>)
                .ListItemsSource(&FilteredMeshItems)
                .SelectionMode(ESelectionMode::Single)
                .OnGenerateRow(this, &SRedFactionAssetBrowser::GenerateAssetRow)
                .OnSelectionChanged(this, &SRedFactionAssetBrowser::HandleMeshSelectionChanged)
                .OnMouseButtonDoubleClick(this, &SRedFactionAssetBrowser::HandleMeshDoubleClicked)
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(SButton)
                .Text(FText::FromString(TEXT("Load Selected Mesh")))
                .OnClicked(this, &SRedFactionAssetBrowser::HandleLoadSelectedMeshClicked)
            ]
        ];
}

TSharedRef<SWidget> SRedFactionAssetBrowser::BuildTableAndDetailsColumn()
{
    return SNew(SBorder)
        .BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
        .Padding(12.0f)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SAssignNew(TableHeaderTextBlock, STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("TBL documents for quick parsed previews while browsing assets.")))
                .AutoWrapText(true)
                .ColorAndOpacity(FSlateColor(FLinearColor(0.78f, 0.82f, 0.88f)))
            ]
            + SVerticalBox::Slot()
            .FillHeight(0.48f)
            .Padding(0.0f, 8.0f, 0.0f, 8.0f)
            [
                SAssignNew(TableListView, SListView<FAssetItem>)
                .ListItemsSource(&FilteredTableItems)
                .SelectionMode(ESelectionMode::Single)
                .OnGenerateRow(this, &SRedFactionAssetBrowser::GenerateAssetRow)
                .OnSelectionChanged(this, &SRedFactionAssetBrowser::HandleTableSelectionChanged)
                .OnMouseButtonDoubleClick(this, &SRedFactionAssetBrowser::HandleTableDoubleClicked)
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(SButton)
                .Text(FText::FromString(TEXT("Inspect Selected Table")))
                .OnClicked(this, &SRedFactionAssetBrowser::HandleInspectSelectedTableClicked)
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 12.0f, 0.0f, 6.0f)
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("Details")))
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
            ]
            + SVerticalBox::Slot()
            .FillHeight(0.52f)
            [
                SAssignNew(DetailsTextBox, SMultiLineEditableTextBox)
                .IsReadOnly(true)
                .AutoWrapText(true)
            ]
        ];
}
