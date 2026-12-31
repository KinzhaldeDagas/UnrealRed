#include "SRedFactionMainMenu.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/GameUserSettings.h"
#include "GameFramework/InputSettings.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionVfFont.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionPadInput.h"
#include "RedFactionVRSubsystem.h"

// The original option pages and its match page, with the settings of this game
// in the sockets of the original pictures. All places are pixels of those.

namespace
{
    using ERow = ERedFactionPageRow;
    using ESet = ERedFactionSetting;

    FRedFactionPageRow Row(const ERow Kind, const float Y, const float Left, const float Right, const TCHAR* Label, const float LabelX)
    {
        FRedFactionPageRow New;
        New.Kind = Kind;
        New.Y = Y;
        New.Left = Left;
        New.Right = Right;
        New.Label = Label;
        New.LabelX = LabelX;
        return New;
    }

    FString OnOff(const bool bOn) { return bOn ? TEXT("On") : TEXT("Off"); }

    // The next of a few values; a value between two of them goes to a neighbour.
    float NextOf(const TConstArrayView<float> Values, const float Now, const int32 Way)
    {
        int32 Nearest = 0;
        for (int32 Index = 1; Index < Values.Num(); ++Index)
            if (FMath::Abs(Values[Index] - Now) < FMath::Abs(Values[Nearest] - Now)) Nearest = Index;
        return Values[(Nearest + Way + Values.Num()) % Values.Num()];
    }

    template <typename T>
    void Turn(const TArray<TSharedPtr<T>>& Choices, TSharedPtr<T>& Chosen, const int32 Way)
    {
        if (!Choices.IsEmpty()) Chosen = Choices[(FMath::Max(Choices.IndexOfByKey(Chosen), 0) + Way + Choices.Num()) % Choices.Num()];
    }

    const float FrameRates[] = {30.0f, 60.0f, 75.0f, 120.0f, 0.0f};
    const float PictureHeights[] = {600.0f, 720.0f, 900.0f, 1080.0f, 1440.0f, 0.0f};

    struct FBinding { const TCHAR* Title; const TCHAR* Name; float Scale; };
    const FBinding Bindings[] =
    {
        {TEXT("Fire"), TEXT("GeomodFire"), 0}, {TEXT("Alternate fire"), TEXT("AltGeomodFire"), 0}, {TEXT("Reload"), TEXT("Reload"), 0},
        {TEXT("Use"), TEXT("SceneInteract"), 0}, {TEXT("Jump"), TEXT("Jump"), 0}, {TEXT("Crouch"), TEXT("Crouch"), 0},
        {TEXT("Next weapon"), TEXT("NextWeapon"), 0}, {TEXT("Last weapon"), TEXT("PreviousWeapon"), 0},
        {TEXT("Weapons 1"), TEXT("WeaponCategory1"), 0}, {TEXT("Weapons 2"), TEXT("WeaponCategory2"), 0},
        {TEXT("Weapons 3"), TEXT("WeaponCategory3"), 0}, {TEXT("Weapons 4"), TEXT("WeaponCategory4"), 0},
        {TEXT("Holster"), TEXT("HideWeapon"), 0}, {TEXT("Scores"), TEXT("MultiplayerScoreboard"), 0},
        {TEXT("Pause"), TEXT("PauseMenu"), 0}, {TEXT("Center VR"), TEXT("RecenterVR"), 0},
        {TEXT("Forward"), TEXT("MoveForward"), 1}, {TEXT("Back"), TEXT("MoveForward"), -1},
        {TEXT("Left"), TEXT("MoveRight"), -1}, {TEXT("Right"), TEXT("MoveRight"), 1},
        {TEXT("Quick Save"), TEXT("QuickSave"), 0}, {TEXT("Quick Load"), TEXT("QuickLoad"), 0},
        {TEXT("Levels"), TEXT("ToggleBrowser"), 0}, {TEXT("Dev menu"), TEXT("ToggleDevMenu"), 0},
    };

    FString DescribeBinding(const FBinding& Binding)
    {
        const UInputSettings* Input = UInputSettings::GetInputSettings();
        FString Key, Button;
        const auto Note = [&](const FKey& Bound)
        {
            if (!Bound.IsGamepadKey()) { if (Key.IsEmpty()) Key = Bound.GetDisplayName(false).ToString(); }
            else if (Button.IsEmpty()) Button = RedFactionPad::ShortName(Bound);
        };
        if (Binding.Scale == 0.0f)
        {
            const FName Name(Binding.Name);
            for (const FInputActionKeyMapping& Mapping : Input->GetActionMappings())
                if (Mapping.ActionName == Name || (Name == TEXT("Crouch") && Mapping.ActionName == TEXT("PadCrouch"))) Note(Mapping.Key);
        }
        else
        {
            for (const FInputAxisKeyMapping& Mapping : Input->GetAxisMappings())
                if (Mapping.AxisName == Binding.Name && Mapping.Scale * Binding.Scale > 0.0f) Note(Mapping.Key);
            Button = TEXT("Left stick");
        }
        // "Mouse Wheel Down" does not fit between the other two.
        Key.ReplaceInline(TEXT("Mouse Wheel "), TEXT("Wheel "));
        return FString::Printf(TEXT("%s\t%s\t%s"), Binding.Title, *Key, *Button);
    }
}

bool SRedFactionMainMenu::LoadPageArt(FString& OutError)
{
    return LoadGlowBrush(TEXT("indicator_selected.tga"), PageArt.Lamp, OutError) &&
        LoadGlowBrush(TEXT("checkbox_checked.tga"), PageArt.SwitchOn, OutError) &&
        LoadTextureBrush(TEXT("slider_bar.tga"), PageArt.Knob, OutError) &&
        LoadTextureBrush(TEXT("slider_bar_on.tga"), PageArt.KnobLit, OutError) &&
        LoadTextureBrush(TEXT("cyclebutton_l.tga"), PageArt.Left, OutError) &&
        LoadTextureBrush(TEXT("cyclebutton_r.tga"), PageArt.Right, OutError) &&
        LoadTextureBrush(TEXT("cyclebutton_l_on.tga"), PageArt.LeftLit, OutError) &&
        LoadTextureBrush(TEXT("cyclebutton_r_on.tga"), PageArt.RightLit, OutError) &&
        LoadTextureBrush(TEXT("cyclebutton_u.tga"), PageArt.Up, OutError) &&
        LoadTextureBrush(TEXT("cyclebutton_d.tga"), PageArt.Down, OutError) &&
        LoadTextureBrush(TEXT("slider_bar_vert.tga"), PageArt.ListKnob, OutError);
}

float SRedFactionMainMenu::SettingOf(const ERedFactionSetting Setting) const
{
    if (const TOptional<float> Next = FRedFactionGameSettings::GetForNextStart(Setting)) return *Next;
    return OwnerController.IsValid() ? OwnerController->GetMenuSetting(Setting) : FRedFactionGameSettings::Get(Setting);
}

void SRedFactionMainMenu::ChangeSetting(const ERedFactionSetting Setting, const float Value)
{
    if (!OwnerController.IsValid()) return;
    if (FRedFactionGameSettings::NeedsRestart(Setting)) FRedFactionGameSettings::SetForNextStart(Setting, Value, OwnerController->GetMenuSetting(Setting));
    else OwnerController->SetMenuSetting(Setting, Value);
}

void SRedFactionMainMenu::ShowPage(const FString& TextureName)
{
    if (!Page.IsValid()) return;
    TArray<FRedFactionPageRow> Rows;
    if (TextureName == TEXT("gamesettings_panel.tga")) Rows = BuildGamePage();
    else if (TextureName == TEXT("performance_panel.tga")) Rows = BuildVideoPage();
    else if (TextureName == TEXT("audio_panel.tga")) Rows = BuildAudioPage();
    else if (TextureName == TEXT("controls_panel.tga")) Rows = BuildControlsPage();
    else if (TextureName == TEXT("player_config_panel.tga")) Rows = BuildPlayerPage();
    Page->SetRows(MoveTemp(Rows));
    bPageInUse = Page->HasRows();
    bPageOpenedDirectly = false;
}

void SRedFactionMainMenu::ClosePage()
{
    if (Page.IsValid()) Page->Clear();
    bPageInUse = bPageOpenedDirectly = bHostAdvanced = false;
}

bool SRedFactionMainMenu::IsPageEditing() const
{
    return bPageInUse && !bModalVisible && StartupScreen == ERedFactionStartupScreen::MenuPanel && Page.IsValid() &&
        Page->GetRows().IsValidIndex(Page->GetSelected()) && Page->GetRows()[Page->GetSelected()].Kind == ERow::Edit;
}

bool SRedFactionMainMenu::ProcessPageEvent(const uint16 Event)
{
    // The numbers of the keys, as in SRedFactionMainMenu.cpp.
    constexpr uint16 Escape = 1, Tab = 15, Activate = 28, Up = 200, Left = 203, Right = 205, Down = 208, ShiftTab = Tab | 0x1000;
    if (!Page.IsValid() || !Page->HasRows()) return false;
    if (!bPageInUse)
    {
        if (Event != Right) return false;
        bPageInUse = true;
        return true;
    }
    switch (Event)
    {
    case Up: case ShiftTab: Page->Move(-1); return true;
    case Down: case Tab: Page->Move(+1); return true;
    case Left: Page->Step(-1); return true;
    case Right: Page->Step(+1); return true;
    case Activate: Page->Press(); return true;
    case Escape:
        if (bHostAdvanced) { ShowHostPage(false); return true; }
        // The match page has no menu beside it, GRAPHICS came from the pause menu.
        if (PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions || bPageOpenedDirectly) return false;
        bPageInUse = false;
        return true;
    default: return true;
    }
}

FText SRedFactionMainMenu::GetPageHint() const
{
    if (!Page.IsValid() || !Page->HasRows()) return FText::GetEmpty();
    const bool bPad = OwnerController.IsValid() && OwnerController->IsPadConnected();
    if (PanelModel.GetPanelId() == RedFactionMenuPanelId::ServerOptions) return GetLocalMultiplayerFormStatus();
    if (FRedFactionGameSettings::IsRestartPending())
        return FText::FromString(TEXT("Restart the game for the settings marked (restart)."));
    return FText::FromString(bPageInUse
        ? bPad ? TEXT("Stick or arrows: choose and change    A or Enter: select    B or Escape: back")
               : TEXT("Arrows: choose and change    Enter: select    Escape: back")
        : TEXT(""));
}

TArray<FRedFactionPageRow> SRedFactionMainMenu::BuildAudioPage()
{
    TArray<FRedFactionPageRow> Rows;
    const auto Volume = [&](const float Y, const TCHAR* Label, const ESet Setting)
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Slider, Y, 147.0f, 251.0f, Label, 274.0f));
        New.Amount = [this, Setting] { return SettingOf(Setting); };
        New.SetAmount = [this, Setting](const float Value) { ChangeSetting(Setting, Value); };
    };
    Volume(83.0f, TEXT("Sound Effects Volume"), ESet::EffectsVolume);
    Volume(117.0f, TEXT("Music Volume"), ESet::MusicVolume);
    Volume(151.0f, TEXT("Messages Volume"), ESet::MessagesVolume);
    return Rows;
}

TArray<FRedFactionPageRow> SRedFactionMainMenu::BuildVideoPage()
{
    TArray<FRedFactionPageRow> Rows;
    // The look on the screen; the row below may already say what comes next.
    const auto IsUnreal = [this] { return OwnerController.IsValid() && OwnerController->GetMenuSetting(ESet::Look) > 0.5f; };
    const auto Named = [](const TCHAR* Label, const ESet Setting)
    {
        return FRedFactionGameSettings::NeedsRestart(Setting) ? FString(Label) + TEXT(" (restart)") : FString(Label);
    };
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, 30.0f, 160.0f, 244.0f, *Named(TEXT("Graphics"), ESet::Look), 290.0f));
        New.Text = [this] { return SettingOf(ESet::Look) > 0.5f ? TEXT("Unreal") : TEXT("Original"); };
        New.Step = [this](int32) { ChangeSetting(ESet::Look, SettingOf(ESet::Look) > 0.5f ? 0.0f : 1.0f); };
    }
    const auto Switch = [&](const float Y, const TCHAR* Label, const ESet Setting)-> FRedFactionPageRow&
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, Y, 0.0f, 0.0f, Label, 216.0f));
        New.IsOn = [this, Setting] { return SettingOf(Setting) > 0.5f; };
        New.Step = [this, Setting](int32) { ChangeSetting(Setting, SettingOf(Setting) > 0.5f ? 0.0f : 1.0f); };
        return New;
    };
    Switch(65.0f, TEXT("PBR materials"), ESet::PBR);
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, 91.0f, 0.0f, 0.0f, TEXT("Full screen"), 216.0f));
        // What the window is, not what was saved: -windowed may differ.
        const auto IsFull = [] { return GEngine && GEngine->GameViewport && GEngine->GameViewport->IsFullScreenViewport(); };
        New.IsOn = IsFull;
        New.Step = [IsFull](int32)
        {
            UGameUserSettings* Screen = UGameUserSettings::GetGameUserSettings();
            if (!Screen) return;
            const bool bWindow = IsFull();
            Screen->SetFullscreenMode(bWindow ? EWindowMode::Windowed : EWindowMode::WindowedFullscreen);
            Screen->SetScreenResolution(bWindow ? FIntPoint(1280, 720) : Screen->GetDesktopResolution());
            Screen->ApplyResolutionSettings(false);
            Screen->SaveSettings();
        };
    }
    Switch(117.0f, TEXT("Real sky"), ESet::RealSky).Enabled = IsUnreal;

    const auto Cycle = [&](const float Y, const TCHAR* Label, const ESet Setting, const TConstArrayView<float> Values,
        TFunction<FString(float)> Describe)
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, Y, 160.0f, 244.0f, Label, 290.0f));
        New.Text = [this, Setting, Describe] { return Describe(SettingOf(Setting)); };
        New.Step = [this, Setting, Values](const int32 Way) { ChangeSetting(Setting, NextOf(Values, SettingOf(Setting), Way)); };
        New.Enabled = IsUnreal;
    };
    Cycle(156.0f, TEXT("Frames per second"), ESet::FrameRate, FrameRates,
        [](const float Rate) { return Rate > 0.0f ? FString::FromInt(FMath::RoundToInt(Rate)) : FString(TEXT("Free")); });
    Cycle(190.0f, TEXT("Picture lines"), ESet::PictureLines, PictureHeights,
        [](const float Lines) { return Lines > 0.0f ? FString::FromInt(FMath::RoundToInt(Lines)) : FString(TEXT("Screen")); });
    static const float ShadowLevels[] = {1.0f, 2.0f, 3.0f, 4.0f};
    Cycle(224.0f, *Named(TEXT("Shadows"), ESet::Shadows), ESet::Shadows, ShadowLevels, [](const float Level)
    {
        static const TCHAR* const Names[] = {TEXT("Low"), TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Best")};
        return FString(Names[FMath::Clamp(FMath::RoundToInt(Level), 0, 4)]);
    });
    {
        // Each look has its own; the middle of the Unreal one is the usual picture.
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Slider, 258.0f, 149.0f, 254.0f, TEXT("Gamma/brightness"), 290.0f));
        New.Amount = [this, IsUnreal]
        {
            const float Value = SettingOf(IsUnreal() ? ESet::UnrealBrightness : ESet::OriginalGamma);
            return IsUnreal() ? Value < 1.0f ? (Value - 0.7f) / 0.6f : 0.5f + (Value - 1.0f) / 1.2f : (Value - 0.7f) / 1.5f;
        };
        New.SetAmount = [this, IsUnreal](const float Amount)
        {
            if (IsUnreal()) ChangeSetting(ESet::UnrealBrightness, Amount < 0.5f ? 0.7f + Amount * 0.6f : 1.0f + (Amount - 0.5f) * 1.2f);
            else ChangeSetting(ESet::OriginalGamma, 0.7f + Amount * 1.5f);
        };
    }
    return Rows;
}

TArray<FRedFactionPageRow> SRedFactionMainMenu::BuildGamePage()
{
    TArray<FRedFactionPageRow> Rows;
    {
        static const TCHAR* const Names[] = {TEXT("Easy"), TEXT("Medium"), TEXT("Hard"), TEXT("Insane")};
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, 30.0f, 156.0f, 250.0f, TEXT("Difficulty Level"), 292.0f));
        New.Text = [this] { return FString(Names[FMath::Clamp(FMath::RoundToInt(SettingOf(ESet::Difficulty)), 0, 3)]); };
        New.Step = [this](const int32 Way) { ChangeSetting(ESet::Difficulty, (FMath::RoundToInt(SettingOf(ESet::Difficulty)) + Way + 4) % 4); };
    }
    const auto Switch = [&](const float Y, const TCHAR* Label, const ESet Setting)
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, Y, 0.0f, 0.0f, Label, 218.0f));
        New.IsOn = [this, Setting] { return SettingOf(Setting) > 0.5f; };
        New.Step = [this, Setting](int32) { ChangeSetting(Setting, SettingOf(Setting) > 0.5f ? 0.0f : 1.0f); };
    };
    Switch(79.0f, TEXT("Show 1st Person Weapon"), ESet::ShowWeapon);
    Switch(105.0f, TEXT("Autoswitch Weapons"), ESet::AutoswitchWeapons);
    Switch(131.0f, TEXT("Autoswitch Explosives"), ESet::AutoswitchExplosives);

    // The original's list holds the weapons, best first. What this game adds
    // stands above them.
    WeaponPriority = FRedFactionGameSettings::GetWeaponOrder();
    if (WeaponPriority.IsEmpty())
    {
        FRedFactionTableDocument Document;
        FString Error;
        TArray<TPair<int32, FString>> Found;
        if (URedFactionImportLibrary::LoadVirtualTable(OwnerController.Get(), TEXT("weapons.tbl"), Document, Error))
        {
            FString Name;
            for (const FRedFactionTableSection& Section : Document.Sections)
                for (const FRedFactionTableEntry& Entry : Section.Entries)
                {
                    if (Entry.Name.Equals(TEXT("$Name"), ESearchCase::IgnoreCase))
                    {
                        const int32 From = Entry.Value.Find(TEXT("\"")), To = Entry.Value.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, From + 1);
                        Name = From != INDEX_NONE && To > From ? Entry.Value.Mid(From + 1, To - From - 1) : FString();
                    }
                    else if (Entry.Name.Equals(TEXT("$Pref Position"), ESearchCase::IgnoreCase) && !Name.IsEmpty())
                        Found.Emplace(FCString::Atoi(*Entry.Value), Name);
                }
        }
        Found.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
        for (const auto& Weapon : Found) WeaponPriority.AddUnique(Weapon.Value);
    }

    struct FExtra { const TCHAR* Name; ESet Setting; };
    static const FExtra Extras[] = {{TEXT("Enemy AI"), ESet::AI}, {TEXT("Dismemberment"), ESet::Dismemberment},
        {TEXT("Glass physics"), ESet::GlassPhysics}, {TEXT("Unreal animation"), ESet::UnrealAnimation},
        {TEXT("Muzzle flash"), ESet::MuzzleBlast},
        {TEXT("Real sky"), ESet::RealSky}, {TEXT("Clouds"), ESet::Clouds},
        {TEXT("Day and night"), ESet::DayCycle}, {TEXT("Unreal sound"), ESet::UnrealAudio},
        {TEXT("Damage in geo regions"), ESet::GeoRegionDamage}};
    constexpr int32 VRItem = UE_ARRAY_COUNT(Extras), WeaponsTitle = VRItem + 1, FirstWeapon = VRItem + 2;
    const auto GetVR = [this]() -> URedFactionVRSubsystem*
    {
        const UGameInstance* Instance = OwnerController.IsValid() ? OwnerController->GetGameInstance() : nullptr;
        return Instance ? Instance->GetSubsystem<URedFactionVRSubsystem>() : nullptr;
    };
    Rows.Add(Row(ERow::Note, 177.0f, 0.0f, 0.0f, TEXT("Unreal extras, Autoswitch Priority"), 133.0f));
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::List, 177.0f, 131.0f, 343.0f, TEXT(""), 0.0f));
        New.Top = 191.0f;
        New.Bottom = 320.0f;
        New.bHasScrollBar = true;
        New.ColumnPlaces = {0.0f, 146.0f};
        New.Count = [this] { return FirstWeapon + WeaponPriority.Num(); };
        New.Item = [this, GetVR](const int32 Item)
        {
            if (Item == VRItem) { const auto* VR = GetVR(); return FString::Printf(TEXT("VR headset\t%s"), VR && VR->IsEnabled() ? TEXT("On") : VR && VR->CanToggle() ? TEXT("Off") : TEXT("None")); }
            if (Item == WeaponsTitle) return FString(TEXT("Autoswitch Priority"));
            if (Item >= FirstWeapon) return FString::Printf(TEXT("  %d  %s"), Item - FirstWeapon + 1, *WeaponPriority[Item - FirstWeapon]);
            const bool bOn = SettingOf(Extras[Item].Setting) > 0.5f;
            return FString::Printf(TEXT("%s%s\t%s"), Extras[Item].Name, FRedFactionGameSettings::NeedsRestart(Extras[Item].Setting) ? TEXT(" (restart)") : TEXT(""),
                Extras[Item].Setting == ESet::AI ? bOn ? TEXT("Unreal") : TEXT("Original") : *OnOff(bOn));
        };
        New.ItemOn = [](const int32 Item) { return Item == WeaponsTitle; };
        New.ItemCanBePicked = [GetVR](const int32 Item) { const auto* VR = GetVR(); return Item < VRItem || (Item == VRItem && VR && VR->CanToggle()); };
        New.PickItem = [this, GetVR](const int32 Item, int32)
        {
            if (Item == VRItem) { if (auto* VR = GetVR()) VR->SetEnabled(!VR->IsEnabled()); }
            else ChangeSetting(Extras[Item].Setting, SettingOf(Extras[Item].Setting) > 0.5f ? 0.0f : 1.0f);
        };
    }
    const auto Mover = [&](const float Left, const float Right, const TCHAR* Text, const int32 Way)
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Button, 337.0f, Left, Right, TEXT(""), 0.0f));
        New.LampX = -100.0f; // this line has no lamp
        New.Text = [Text] { return FString(Text); };
        New.Press = [this, Way] { MoveWeaponPriority(Way); };
    };
    Mover(151.0f, 231.0f, TEXT("Move up"), -1);
    Mover(253.0f, 343.0f, TEXT("Move down"), +1);
    return Rows;
}

void SRedFactionMainMenu::MoveWeaponPriority(const int32 Way)
{
    FRedFactionPageRow* List = Page->FindList();
    if (!List) return;
    const int32 First = List->Count() - WeaponPriority.Num(), From = List->Cursor - First, To = From + Way;
    if (!WeaponPriority.IsValidIndex(From) || !WeaponPriority.IsValidIndex(To)) return;
    WeaponPriority.Swap(From, To);
    List->Cursor += Way;
    Page->ShowCursor();
    FRedFactionGameSettings::SetWeaponOrder(WeaponPriority);
}

int32 SRedFactionMainMenu::ChosenSaveLine() const
{
    const FRedFactionPageRow* List = Page->FindList();
    return List && SaveLines.IsValidIndex(List->Cursor) ? List->Cursor : INDEX_NONE;
}

void SRedFactionMainMenu::ShowSavePage(const bool bSave)
{
    if (!Page.IsValid() || !OwnerController.IsValid()) return;
    auto* Campaign = URedFactionCampaignSubsystem::Get(OwnerController.Get());
    if (!Campaign) return;
    SaveLines = Campaign->List();
    // The two own slots are written by the game, not by name.
    if (bSave) SaveLines.RemoveAll([](const auto& Line) { return Line.Slot == URedFactionCampaignSubsystem::AutoSlot || Line.Slot == URedFactionCampaignSubsystem::QuickSlot; });
    if (bSave && NewSaveName.IsEmpty()) NewSaveName = OwnerController->DescribeCampaignLevel().Left(28);

    TArray<FRedFactionPageRow> Rows;
    const float HeadY = bSave ? 91.0f : 40.0f;
    if (bSave)
    {
        FRedFactionPageRow& Name = Rows.Add_GetRef(Row(ERow::Edit, 47.0f, 50.0f, 258.0f, TEXT(""), 0.0f));
        Name.LampX = 34.0f;
        Name.Edited = &NewSaveName;
        Name.LongestEdit = 28;
        FRedFactionPageRow& Write = Rows.Add_GetRef(Row(ERow::Button, 47.0f, 296.0f, 390.0f, TEXT(""), 0.0f));
        Write.LampX = 281.0f;
        Write.Text = [] { return FString(TEXT("Save")); };
        Write.Press = [this]
        {
            const FString Name = NewSaveName.TrimStartAndEnd();
            if (Name.IsEmpty())
            {
                ShowModal(TEXT("Save Game"), TEXT("No filename specified"), {TEXT("OK")}, {[this] { CloseModal(); }});
                return;
            }
            if (const auto* Old = SaveLines.FindByPredicate([&](const auto& Line) { return Line.Name.Equals(Name, ESearchCase::IgnoreCase); }))
            {
                const FString Slot = Old->Slot;
                ShowModal(TEXT("Save Game"), TEXT("A file by that name already exists.  Would you like to overwrite it?"), {TEXT("No"), TEXT("Yes")},
                    {[this] { CloseModal(); }, [this, Slot, Name] { CloseModal(); SaveInto(Slot, Name); }});
                return;
            }
            SaveInto(FString(), Name);
        };
    }
    const auto Head = [&](const float X, const TCHAR* Text) { Rows.Add(Row(ERow::Note, HeadY, 0.0f, 0.0f, Text, X)); };
    Head(48.0f, TEXT("Name"));
    Head(266.0f, TEXT("Date/time"));
    Head(419.0f, TEXT("Game time"));
    {
        FRedFactionPageRow& List = Rows.Add_GetRef(Row(ERow::List, 0.0f, 29.0f, 521.0f, TEXT(""), 0.0f));
        List.Top = bSave ? 107.0f : 57.0f;
        List.Bottom = bSave ? 312.0f : 278.0f;
        List.LampX = -100.0f;
        List.bHasScrollBar = true;
        List.ColumnPlaces = {0.0f, 231.0f, 384.0f};
        List.Count = [this] { return SaveLines.Num(); };
        List.Item = [this](const int32 Item)
        {
            const FRedFactionSaveLine& Line = SaveLines[Item];
            const int32 Seconds = FMath::Max(0, FMath::FloorToInt32(Line.PlayedSeconds));
            return FString::Printf(TEXT("%s\t%s\t%02d:%02d:%02d"), *Line.Name, *Line.SavedAt.ToString(TEXT("%m/%d/%y %H:%M")),
                Seconds / 3600, Seconds / 60 % 60, Seconds % 60);
        };
        // The line that was used last stays the one the buttons mean.
        List.ItemOn = [this](const int32 Item) { return Item == ChosenSaveLine(); };
        List.PickItem = [this, bSave](const int32 Item, int32) { if (bSave) NewSaveName = SaveLines[Item].Name; };
        if (!bSave) List.Press = [this] { LoadChosenSave(); };
    }
    const auto Button = [&](const float Y, const TCHAR* Text, TFunction<void()> Press)
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Button, Y, 50.0f, 176.0f, TEXT(""), 0.0f));
        New.LampX = 34.0f;
        New.Text = [Text] { return FString(Text); };
        New.Press = MoveTemp(Press);
        New.Enabled = [this] { return !SaveLines.IsEmpty(); };
    };
    if (!bSave) Button(308.0f, TEXT("Load"), [this] { LoadChosenSave(); });
    Button(bSave ? 341.0f : 342.0f, TEXT("Delete"), [this, bSave] { AskToDeleteSave(bSave); });
    Page->SetRows(MoveTemp(Rows), SRedFactionMenuPage::Width);
    bPageInUse = bSave || !SaveLines.IsEmpty();
    bPageOpenedDirectly = false;
}

void SRedFactionMainMenu::LoadChosenSave()
{
    const int32 Line = ChosenSaveLine();
    if (Line == INDEX_NONE || !OwnerController.IsValid()) return;
    const FString Slot = SaveLines[Line].Slot;
    const auto Start = [this, Slot]
    {
        BeginMainMenuClose([this, Slot]
        {
            FString Error;
            if (OwnerController->LoadCampaign(Slot, Error)) return;
            ShowMainMenu();
            ShowModal(TEXT("Load Game"), Error, {TEXT("OK")}, {[this] { CloseModal(); }});
        });
    };
    Start();
}

void SRedFactionMainMenu::SaveInto(const FString& Slot, const FString& Name)
{
    auto* Campaign = OwnerController.IsValid() ? URedFactionCampaignSubsystem::Get(OwnerController.Get()) : nullptr;
    if (!Campaign) return;
    FString Error;
    const bool bSaved = OwnerController->SaveCampaign(Slot.IsEmpty() ? Campaign->MakeFreeSlot() : Slot, Name, Error);
    if (bSaved) { NewSaveName.Reset(); ShowSavePage(true); }
    ShowModal(TEXT("Save Game"), bSaved ? FString(TEXT("Game saved.")) : TEXT("You cannot save at this time.  ") + Error,
        {TEXT("OK")}, {[this] { CloseModal(); }});
}

void SRedFactionMainMenu::AskToDeleteSave(const bool bSave)
{
    const int32 Line = ChosenSaveLine();
    if (Line == INDEX_NONE) return;
    const FString Slot = SaveLines[Line].Slot;
    ShowModal(TEXT("Delete"), FString::Printf(TEXT("Delete \"%s\"?"), *SaveLines[Line].Name), {TEXT("No"), TEXT("Yes")},
        {[this] { CloseModal(); }, [this, Slot, bSave]
        {
            CloseModal();
            if (auto* Campaign = URedFactionCampaignSubsystem::Get(OwnerController.Get())) Campaign->Delete(Slot);
            ShowSavePage(bSave);
        }});
}

void SRedFactionMainMenu::LoadCredits()
{
    CreditsStartedAt = FPlatformTime::Seconds();
    if (!CreditLines.IsEmpty() || !OwnerController.IsValid()) return;
    const UGameInstance* Instance = OwnerController->GetGameInstance();
    auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    TArray<uint8> Bytes;
    FString Error;
    if (!Install || !Install->ReadVirtualFileBytes(TEXT("credits.tbl"), Bytes, Error)) return;
    FString Text;
    for (const uint8 Letter : Bytes) Text.AppendChar(static_cast<TCHAR>(Letter));
    TArray<FString> All;
    Text.ParseIntoArrayLines(All, false);
    const int32 From = All.IndexOfByPredicate([](const FString& Line) { return Line.StartsWith(TEXT("#English")); });
    for (int32 Index = From + 1; From != INDEX_NONE && Index < All.Num() && !All[Index].StartsWith(TEXT("#End")); ++Index)
    {
        // Long thanks are folded to the width of the page.
        FString Rest = All[Index].TrimStartAndEnd();
        while (SmallFont.IsValid() && SmallFont->Measure(Rest).X > 400.0f)
        {
            int32 Cut = Rest.Len();
            while (Cut > 1 && SmallFont->Measure(Rest.Left(Cut)).X > 400.0f)
            {
                const int32 Space = Rest.Left(Cut - 1).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
                Cut = Space > 0 ? Space : Cut - 1;
            }
            CreditLines.Add(Rest.Left(Cut));
            Rest = Rest.Mid(Cut).TrimStart();
        }
        CreditLines.Add(Rest);
    }
}

int32 SRedFactionMainMenu::PaintCredits(const FGeometry& Geometry, FSlateWindowElementList& Out, const int32 Layer) const
{
    if (!SmallFont.IsValid() || !MediumFont.IsValid() || CreditLines.IsEmpty()) return Layer;
    const float Tall = SmallFont->GetHeight() + 3.0f, High = 396.0f, Whole = Tall * CreditLines.Num() + High;
    const float Shift = High - FMath::Fmod(static_cast<float>(FPlatformTime::Seconds() - CreditsStartedAt) * 28.0f + High * 0.6f, Whole);
    for (int32 Index = 0; Index < CreditLines.Num(); ++Index)
    {
        const float Y = Shift + Index * Tall;
        if (CreditLines[Index].IsEmpty() || Y < -Tall || Y > High) continue;
        // A line after an empty one is the heading of a group.
        const bool bHead = Index == 0 || CreditLines[Index - 1].IsEmpty();
        const FRedFactionVfFont& Font = bHead && MediumFont->Measure(CreditLines[Index]).X < 400.0f ? *MediumFont : *SmallFont;
        const float Fade = FMath::Clamp(FMath::Min(Y, High - Tall - Y) / 50.0f, 0.0f, 1.0f);
        Font.PaintLine(Out, Layer, Geometry, FVector2f((420.0f - Font.Measure(CreditLines[Index]).X) * 0.5f, Y), CreditLines[Index],
            (bHead ? FLinearColor(1.0f, 0.72f, 0.35f) : FLinearColor(0.9f, 0.9f, 0.9f)).CopyWithNewOpacity(Fade));
    }
    return Layer;
}

TArray<FRedFactionPageRow> SRedFactionMainMenu::BuildControlsPage()
{
    TArray<FRedFactionPageRow> Rows;
    {
        // The middle of the slider is the usual speed.
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Slider, 30.0f, 144.0f, 250.0f, TEXT("Mouse Sensitivity"), 278.0f));
        New.Amount = [this] { const float Speed = SettingOf(ESet::MouseSpeed); return Speed < 1.0f ? (Speed - 0.1f) / 1.8f : 0.5f + (Speed - 1.0f) / 4.0f; };
        New.SetAmount = [this](const float Amount) { ChangeSetting(ESet::MouseSpeed, Amount < 0.5f ? 0.1f + Amount * 1.8f : 1.0f + (Amount - 0.5f) * 4.0f); };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, 62.0f, 0.0f, 0.0f, TEXT("Y-Invert (mouse and controller)"), 216.0f));
        New.IsOn = [this] { return SettingOf(ESet::InvertLook) > 0.5f; };
        New.Step = [this](int32) { ChangeSetting(ESet::InvertLook, SettingOf(ESet::InvertLook) > 0.5f ? 0.0f : 1.0f); };
    }
    Rows.Add(Row(ERow::Note, 97.0f, 0.0f, 0.0f, TEXT("Controller and keys"), 133.0f));
    constexpr int32 Choices = 3;
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::List, 119.0f, 133.0f, 416.0f, TEXT(""), 0.0f));
        New.Top = 111.0f;
        New.Bottom = 279.0f;
        New.LampX = 118.0f;
        New.bHasScrollBar = true;
        New.Count = [] { return Choices + static_cast<int32>(UE_ARRAY_COUNT(Bindings)); };
        New.Item = [this](const int32 Item)
        {
            if (Item == 0) return FString::Printf(TEXT("Look speed\t\t< %d%% >"), FMath::RoundToInt(SettingOf(ESet::PadSpeed) * 100.0f));
            if (Item == 1) return FString::Printf(TEXT("Vibration\t\t< %s >"), *OnOff(SettingOf(ESet::PadVibration) > 0.5f));
            if (Item == 2) return FString::Printf(TEXT("Step turns in VR\t\t< %s >"), *OnOff(SettingOf(ESet::PadStepTurnInVR) > 0.5f));
            return DescribeBinding(Bindings[Item - Choices]);
        };
        New.ItemOn = [](const int32 Item) { return Item < Choices; };
        New.ItemCanBePicked = [](const int32 Item) { return Item < Choices; };
        New.PickItem = [this](const int32 Item, const int32 Way)
        {
            if (Item == 0)
            {
                // Past the end it starts again, so one mouse button is enough.
                int32 Notch = FMath::RoundToInt(SettingOf(ESet::PadSpeed) * 4.0f) + Way;
                if (Notch > 10) Notch = 1;
                if (Notch < 1) Notch = 10;
                ChangeSetting(ESet::PadSpeed, Notch / 4.0f);
                return;
            }
            const ESet Setting = Item == 1 ? ESet::PadVibration : ESet::PadStepTurnInVR;
            ChangeSetting(Setting, SettingOf(Setting) > 0.5f ? 0.0f : 1.0f);
        };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Button, 306.0f, 133.0f, 260.0f, TEXT(""), 0.0f));
        New.Text = [] { return FString(TEXT("Defaults")); };
        New.Press = [this]
        {
            for (const ESet Setting : {ESet::MouseSpeed, ESet::InvertLook, ESet::PadSpeed, ESet::PadVibration, ESet::PadStepTurnInVR})
                ChangeSetting(Setting, FRedFactionGameSettings::DefaultOf(Setting));
        };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Note, 340.0f, 133.0f, 260.0f, TEXT("Controller"), 278.0f));
        New.Text = [] { return ARedFactionBrowserPlayerController::IsPadConnected() ? TEXT("Connected") : TEXT("Not found"); };
    }
    return Rows;
}

TArray<FRedFactionPageRow> SRedFactionMainMenu::BuildPlayerPage()
{
    TArray<FRedFactionPageRow> Rows;
    FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Edit, 30.0f, 133.0f, 276.0f, TEXT("Player name"), 296.0f));
    New.Edited = &LocalMultiplayerPlayerName;
    return Rows;
}

void SRedFactionMainMenu::RefreshSuitableLevels()
{
    SuitableHostLevels.Reset();
    for (int32 Index = 0; Index < HostLevels.Num(); ++Index)
        if (RedFactionMenuLevels::Suits(HostLevels[Index].File, HostMode)) SuitableHostLevels.Add(Index);
    if (!SuitableHostLevels.IsEmpty() && !SuitableHostLevels.ContainsByPredicate(
            [this](const int32 Index) { return HostLevels[Index].File == LocalMultiplayerMap; }))
        LocalMultiplayerMap = HostLevels[SuitableHostLevels[0]].File;
}

void SRedFactionMainMenu::ChooseGameMode(const ERedFactionMultiplayerHUDMode Mode)
{
    HostMode = Mode;
    LocalMultiplayerFormError.Reset();
    RefreshSuitableLevels();
}

void SRedFactionMainMenu::ShowHostPage(const bool bAdvanced)
{
    if (!Page.IsValid()) return;
    if (!bAdvanced)
    {
        // Levels may have been added, or another installation chosen.
        HostLevels = RedFactionMenuLevels::Find(OwnerController.Get(), LocalMultiplayerFormError);
        RefreshSuitableLevels();
    }
    if (const FSlateBrush* Brush = PanelBrushes.Find(bAdvanced ? TEXT("advanced_server_panel.tga") : TEXT("server_options_panel.tga")))
        PanelBackgroundBrush = *Brush;
    Page->SetRows(bAdvanced ? BuildHostAdvancedPage() : BuildHostPage());
    bHostAdvanced = bAdvanced;
    bPageInUse = true;
    Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
}

TArray<FRedFactionPageRow> SRedFactionMainMenu::BuildHostPage()
{
    using EMode = ERedFactionMultiplayerHUDMode;
    TArray<FRedFactionPageRow> Rows;
    const auto MayChange = [this] { return CanConfigureLocalMultiplayer(); };
    {
        // The choice the original puts third comes first in use.
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, 88.0f, 155.0f, 251.0f, TEXT("Game type"), 292.0f));
        New.Text = [this] { return HostMode == EMode::CaptureTheFlag ? TEXT("CTF") : HostMode == EMode::TeamDeathmatch ? TEXT("TeamDM") : TEXT("Deathmatch"); };
        New.Step = [this](const int32 Way)
        {
            static const EMode Modes[] = {EMode::Deathmatch, EMode::TeamDeathmatch, EMode::CaptureTheFlag};
            const int32 Now = HostMode == EMode::CaptureTheFlag ? 2 : HostMode == EMode::TeamDeathmatch ? 1 : 0;
            ChooseGameMode(Modes[(Now + Way + 3) % 3]);
        };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, 121.0f, 155.0f, 251.0f, TEXT("Max players"), 292.0f));
        New.Text = [this] { return FString::FromInt(LocalMultiplayerPlayerLimit.IsValid() ? *LocalMultiplayerPlayerLimit : 8); };
        New.Step = [this](const int32 Way) { Turn(LocalMultiplayerPlayerLimitOptions, LocalMultiplayerPlayerLimit, Way); };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, 152.0f, 212.0f, 351.0f, TEXT("Bots"), 366.0f));
        New.IsOn = [this] { return HostBots > 0; };
        New.Text = [this] { return HostBots > 0 ? FString::Printf(TEXT("< %d >"), HostBots) : FString(TEXT("None")); };
        New.Step = [this](const int32 Way) { HostBots = (HostBots + Way + 32) % 32; if (HostBots > 0) HostBotsWhenOn = HostBots; };
        New.Press = [this] { HostBots = HostBots > 0 ? 0 : HostBotsWhenOn; };
    }
    Rows.Add(Row(ERow::Note, 180.0f, 0.0f, 0.0f, TEXT("Map list (click a map to choose it)"), 133.0f));
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::List, 180.0f, 133.0f, 424.0f, TEXT(""), 0.0f));
        New.Top = 199.0f;
        New.Bottom = 321.0f;
        New.bHasScrollBar = true;
        New.Count = [this] { return SuitableHostLevels.Num(); };
        New.Item = [this](const int32 Item)
        {
            const FRedFactionMenuLevel& Level = HostLevels[SuitableHostLevels[Item]];
            // Most of the original's match levels are only called by their file.
            const FString File = Level.File.LeftChop(4), Name = Level.Name.Replace(TEXT(".rfl"), TEXT(""));
            return Name.IsEmpty() || Name.Equals(File, ESearchCase::IgnoreCase) ? File : FString::Printf(TEXT("%s\t%s"), *Name, *File);
        };
        New.ItemOn = [this](const int32 Item) { return HostLevels[SuitableHostLevels[Item]].File == LocalMultiplayerMap; };
        New.PickItem = [this](const int32 Item, int32) { LocalMultiplayerMap = HostLevels[SuitableHostLevels[Item]].File; LocalMultiplayerFormError.Reset(); };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Button, 340.0f, 152.0f, 280.0f, TEXT(""), 0.0f));
        New.LampX = 138.0f;
        New.Text = [] { return FString(TEXT("Rules")); };
        New.Press = [this] { ShowHostPage(true); };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Button, 340.0f, 319.0f, 445.0f, TEXT(""), 0.0f));
        New.LampX = 304.0f;
        New.Text = [] { return FString(TEXT("Start Server")); };
        New.Press = [this] { SubmitLocalMultiplayerForm(); };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Edit, 29.0f, 133.0f, 320.0f, TEXT("Player name"), 338.0f));
        New.Edited = &LocalMultiplayerPlayerName;
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, 59.0f, 0.0f, 0.0f, TEXT("Open to the network"), 216.0f));
        New.IsOn = [this] { return bHostOnNetwork; };
        New.Step = [this](int32) { bHostOnNetwork = !bHostOnNetwork; };
    }
    for (FRedFactionPageRow& New : Rows) New.Enabled = MayChange;
    return Rows;
}

TArray<FRedFactionPageRow> SRedFactionMainMenu::BuildHostAdvancedPage()
{
    TArray<FRedFactionPageRow> Rows;
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, 26.0f, 155.0f, 251.0f, TEXT("Max time (minutes)"), 292.0f));
        New.Text = [this] { return FString::FromInt(LocalMultiplayerTimeLimit.IsValid() ? *LocalMultiplayerTimeLimit : 30); };
        New.Step = [this](const int32 Way) { Turn(LocalMultiplayerTimeLimitOptions, LocalMultiplayerTimeLimit, Way); };
    }
    const auto IsCTF = [this] { return HostMode == ERedFactionMultiplayerHUDMode::CaptureTheFlag; };
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, 60.0f, 155.0f, 251.0f, TEXT("Max kills"), 292.0f));
        New.Text = [this] { return FString::FromInt(LocalMultiplayerFragLimit.IsValid() ? *LocalMultiplayerFragLimit : 30); };
        New.Step = [this](const int32 Way) { Turn(LocalMultiplayerFragLimitOptions, LocalMultiplayerFragLimit, Way); };
        New.Enabled = [IsCTF] { return !IsCTF(); };
    }
    // The five switches: one skill of the bots at a time, then the network.
    for (int32 Skill = 0; Skill < LocalMultiplayerBotSkillOptions.Num() && Skill < 3; ++Skill)
    {
        static const TCHAR* const Names[] = {TEXT("Easy bots"), TEXT("Normal bots"), TEXT("Hard bots")};
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, 91.0f + 26.0f * Skill, 0.0f, 0.0f, Names[Skill], 216.0f));
        New.IsOn = [this, Skill] { return LocalMultiplayerBotSkill == LocalMultiplayerBotSkillOptions[Skill]; };
        New.Step = [this, Skill](int32) { LocalMultiplayerBotSkill = LocalMultiplayerBotSkillOptions[Skill]; };
        New.Enabled = [this] { return HostBots > 0; };
    }
    {
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, 169.0f, 0.0f, 0.0f, TEXT("Open to the network"), 216.0f));
        New.IsOn = [this] { return bHostOnNetwork; };
        New.Step = [this](int32) { bHostOnNetwork = !bHostOnNetwork; };
    }
    {
        // The port others type after the address.
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Switch, 195.0f, 0.0f, 0.0f, TEXT(""), 216.0f));
        New.IsOn = [this] { return LocalMultiplayerPort != TEXT("7755"); };
        New.LabelText = [this] { return FString::Printf(TEXT("Other game port   < %s >"), *LocalMultiplayerPort); };
        New.Step = [this](const int32 Way) { LocalMultiplayerPort = FString::FromInt(FMath::Clamp(FCString::Atoi(*LocalMultiplayerPort) + Way, 1024, 65535)); };
        New.Press = [this] { LocalMultiplayerPort = LocalMultiplayerPort == TEXT("7755") ? TEXT("7756") : TEXT("7755"); };
        New.Enabled = [this] { return bHostOnNetwork; };
    }
    {
        static const float Captures[] = {1, 2, 3, 5, 7, 10, 15, 20};
        FRedFactionPageRow& New = Rows.Add_GetRef(Row(ERow::Cycle, 224.0f, 155.0f, 251.0f, TEXT("Max captures"), 292.0f));
        New.Text = [this] { return FString::FromInt(HostCaptureLimit); };
        New.Step = [this](const int32 Way) { HostCaptureLimit = FMath::RoundToInt(NextOf(Captures, HostCaptureLimit, Way)); };
        New.Enabled = IsCTF;
    }
    return Rows;
}
