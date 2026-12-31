#include "CoreMinimal.h"
#include "LegacyBakeCommandlet.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Interfaces/IPluginManager.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace LegacyPanel
{
using Choice=TSharedPtr<FString>;
using Object=TSharedPtr<FJsonObject>;

static Object Load(const FString& File)
{
    FString Json;
    Object Doc;
    if (!FFileHelper::LoadFileToString(Json,*File) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Doc)) return nullptr;
    return Doc;
}

class SReconstruction : public SCompoundWidget
{
    TSharedPtr<SEditableTextBox> Python,Source,Config,Report,Override;
    TSharedPtr<STextComboBox> Items,Channels,Profiles;
    TArray<Choice> Names,Views,Levels;
    TMap<FString,Object> Rows;
    FString Folder,Status,Summary;
    float Intensity=.7f;
    FSlateBrush Left,Right;
    TStrongObjectPtr<UTexture2D> Original,Rebuilt;
    FProcHandle Worker;

    void Display(FSlateBrush& Brush,TStrongObjectPtr<UTexture2D>& Owner,FString Filename,int Channel=-1)
    {
        Owner.Reset();
        FImage Pixels;
        if (FPaths::FileExists(Filename) && FImageUtils::LoadImage(*Filename,Pixels))
        {
            Pixels.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
            if (Channel>=0 || Filename.EndsWith(TEXT("Segments.png")))
            {
                for (FColor& Pixel:Pixels.AsBGRA8())
                {
                    const uint8 Values[]={Pixel.R,Pixel.G,Pixel.B,Pixel.A};
                    if (Channel>=0)
                    {
                        uint8 Value=Values[Channel];
                        Pixel=FColor(Value,Value,Value,255);
                    }
                    else
                    {
                        const uint8 Id=Pixel.R;
                        Pixel=FColor(Id*57,Id*101,Id*157,255);
                    }
                }
            }
            Owner.Reset(UTexture2D::CreateTransient(Pixels.SizeX,Pixels.SizeY,PF_B8G8R8A8,NAME_None,Pixels.RawData));
            if (Owner.IsValid()) Owner->UpdateResource();
        }
        Brush.SetResourceObject(Owner.Get());
        if (Owner.IsValid()) Brush.SetImageSize(FVector2f(Owner->GetSizeX(),Owner->GetSizeY()));
        Invalidate(EInvalidateWidgetReason::Layout);
    }

    void Refresh()
    {
        if (!Items || !Channels || !Items->GetSelectedItem() || !Channels->GetSelectedItem()) return;
        const auto Row=Rows.FindRef(*Items->GetSelectedItem());
        if (!Row) return;
        FString Id=Row->GetStringField(TEXT("id"));
        if (Id.Len()!=64 || Id.Contains(TEXT("/")) || Id.Contains(TEXT("\\")) || Id.Contains(TEXT(".."))) return;
        const FString Dir=Folder/TEXT("sets")/Id;
        FString View=*Channels->GetSelectedItem();
        Display(Left,Original,Dir/(View==TEXT("Reconstructed")?TEXT("Original.png"):TEXT("Source.png")));
        const int Index=Views.IndexOfByKey(Channels->GetSelectedItem())-11;
        if (Index>=0)
        {
            const TCHAR* Packed[]={TEXT("ORMD"),TEXT("Effects"),TEXT("Direction")};
            Display(Right,Rebuilt,Dir/(FString(Packed[Index/4])+TEXT(".png")),Index%4);
        }
        else Display(Right,Rebuilt,Dir/(View+TEXT(".png")));
        Summary=FString::Printf(TEXT("%s    %.0f%% confidence    %s    %.1f%% uncertain pixels    %d review flags"),
            *Row->GetStringField(TEXT("material")),100*Row->GetNumberField(TEXT("confidence")),
            *Row->GetStringField(TEXT("profile")),100*Row->GetNumberField(TEXT("uncertain")),
            Row->GetArrayField(TEXT("flags")).Num());
    }

    FReply Read()
    {
        const FString File=Report->GetText().ToString();
        auto Doc=Load(File);
        if (!Doc || !Doc->HasField(TEXT("sets"))) {Status=TEXT("No readable batch report."); return FReply::Handled();}
        Folder=FPaths::GetPath(File);
        if (FPaths::GetCleanFilename(Folder)==TEXT("runs")) Folder=FPaths::GetPath(Folder);
        Names.Reset();
        Rows.Reset();
        for (const auto& Item:Doc->GetArrayField(TEXT("sets")))
        {
            auto Row=Item->AsObject();
            auto Name=MakeShared<FString>(Row->GetStringField(TEXT("source")));
            Names.Add(Name);
            Rows.Add(*Name,Row);
        }
        Items->RefreshOptions();
        if (Names.Num()) Items->SetSelectedItem(Names[0]);
        Refresh();
        Status=FString::Printf(TEXT("%d sets loaded. %d processing errors."),Names.Num(),Doc->GetArrayField(TEXT("errors")).Num());
        return FReply::Handled();
    }

    FReply Run(bool Single)
    {
        if (Worker.IsValid()) return FReply::Handled();
        const FString Root=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("LegacyPBR/Editor"));
        IFileManager::Get().MakeDirectory(*Root,true);
        const FString File=Config->GetText().ToString();
        Object Settings=File.IsEmpty()?MakeShared<FJsonObject>():Load(File);
        if (!Settings) {Status=TEXT("Cannot read JSON config."); return FReply::Handled();}
        const FString Level=Levels[0]==Profiles->GetSelectedItem()?TEXT("legacy"):
            Levels[1]==Profiles->GetSelectedItem()?TEXT("enhanced"):TEXT("maximum");
        Object Scope;
        if (Single)
        {
            if (!Items->GetSelectedItem()) {Status=TEXT("Select a texture first."); return FReply::Handled();}
            const FString Name=*Items->GetSelectedItem();
            Object List=Settings->HasField(TEXT("textures"))?Settings->GetObjectField(TEXT("textures")):MakeShared<FJsonObject>();
            Scope=List->HasField(Name)?List->GetObjectField(Name):MakeShared<FJsonObject>();
            List->SetObjectField(Name,Scope);
            Settings->SetObjectField(TEXT("textures"),List);
            Scope->SetStringField(TEXT("source_sha256"),Rows[Name]->GetStringField(TEXT("source_sha256")));
            Scope->SetBoolField(TEXT("reviewed"),false);
            if (Override->GetText().IsEmpty()) Scope->RemoveField(TEXT("class"));
            else Scope->SetStringField(TEXT("class"),Override->GetText().ToString().ToLower());
        }
        else
        {
            Scope=Settings->HasField(TEXT("defaults"))?Settings->GetObjectField(TEXT("defaults")):MakeShared<FJsonObject>();
            Settings->SetObjectField(TEXT("defaults"),Scope);
        }
        Scope->SetStringField(TEXT("profile"),Level);
        Scope->SetNumberField(TEXT("intensity"),Intensity);
        FString Json;
        FJsonSerializer::Serialize(Settings.ToSharedRef(),TJsonWriterFactory<>::Create(&Json));
        const FString Recipe=Root/(FGuid::NewGuid().ToString()+TEXT(".json"));
        if (!FFileHelper::SaveStringToFile(Json,*Recipe,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {Status=TEXT("Cannot write recipe."); return FReply::Handled();}
        Config->SetText(FText::FromString(Recipe));
        const FString Script=FPaths::ConvertRelativePathToFull(IPluginManager::Get().FindPlugin(TEXT("LegacyPBR"))->GetBaseDir()/TEXT("Tools/reconstruct.py"));
        FString Path=Source->GetText().ToString();
        if (Path.Contains(TEXT("\"")) || !FPaths::DirectoryExists(Path))
        {Status=TEXT("Enter an existing source directory.");return FReply::Handled();}
        const FString Args=FString::Printf(TEXT("\"%s\" \"%s\" \"%s\" --config \"%s\""),*Script,*Path,*(Root/TEXT("Library")),*Recipe);
        Worker=FPlatformProcess::CreateProc(*Python->GetText().ToString(),*Args,false,true,true,nullptr,0,nullptr,nullptr);
        Status=Worker.IsValid()?TEXT("Reconstructing..."):TEXT("Cannot start Python. Check executable path.");
        if (Worker.IsValid()) RegisterActiveTimer(.5f,FWidgetActiveTimerDelegate::CreateSP(this,&SReconstruction::Poll));
        return FReply::Handled();
    }

    EActiveTimerReturnType Poll(double,float)
    {
        if (FPlatformProcess::IsProcRunning(Worker)) return EActiveTimerReturnType::Continue;
        int32 Code=-1;
        FPlatformProcess::GetProcReturnCode(Worker,&Code);
        FPlatformProcess::CloseProc(Worker);
        Report->SetText(FText::FromString(FPaths::ConvertRelativePathToFull(
            FPaths::ProjectSavedDir()/TEXT("LegacyPBR/Editor/Library/report.json"))));
        if (Code==0) Read();
        else Status=TEXT("Worker failed. Check Python dependencies and report.json. Prior published versions are unchanged.");
        return EActiveTimerReturnType::Stop;
    }

public:
    SLATE_BEGIN_ARGS(SReconstruction) {}
    SLATE_END_ARGS()

    ~SReconstruction() { if (Worker.IsValid()) FPlatformProcess::CloseProc(Worker); }

    void Construct(const FArguments&)
    {
        for (FString V:{TEXT("Reconstructed"),TEXT("Base"),TEXT("Normal"),TEXT("Bent"),TEXT("ORMD"),
            TEXT("Effects"),TEXT("Direction"),TEXT("Height"),TEXT("Displacement"),TEXT("Segments"),TEXT("Confidence"),TEXT("Occlusion"),TEXT("Roughness"),TEXT("Metallic"),
            TEXT("Packed displacement"),TEXT("Specular"),TEXT("Anisotropy"),TEXT("Scattering"),TEXT("Emission"),
            TEXT("Tangent X"),TEXT("Tangent Y"),TEXT("Cavities"),TEXT("Wear")})
            Views.Add(MakeShared<FString>(V));
        for (FString V:{TEXT("Legacy Preservation"),TEXT("Enhanced Fidelity"),TEXT("Maximum Fidelity")})
            Levels.Add(MakeShared<FString>(V));
        auto Field=[](const TCHAR* Label,TSharedPtr<SEditableTextBox>& Widget,FString Value)
        {
            return SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth().Padding(5)[SNew(STextBlock).Text(FText::FromString(Label))]
                +SHorizontalBox::Slot()[SAssignNew(Widget,SEditableTextBox).Text(FText::FromString(Value))];
        };
        auto Change=[this](Choice,ESelectInfo::Type){Refresh();};
        auto Button=[](const TCHAR* Title,TFunction<FReply()> Action)
        {
            return SNew(SButton).Text(FText::FromString(Title)).OnClicked_Lambda(MoveTemp(Action));
        };
        auto Image=[](FSlateBrush* B)
        {
            return SNew(SBox).HeightOverride(490)[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SImage).Image(B)]];
        };
        FString Exe=FPlatformMisc::GetEnvironmentVariable(TEXT("LEGACYPBR_PYTHON"));
#if PLATFORM_MAC
        if (Exe.IsEmpty()) Exe=TEXT("/Library/Frameworks/Python.framework/Versions/Current/bin/python3");
#else
        if (Exe.IsEmpty()) Exe=TEXT("python");
#endif
        ChildSlot.Padding(12)[SNew(SScrollBox)
            +SScrollBox::Slot()[Field(TEXT("Python"),Python,Exe)]
            +SScrollBox::Slot()[Field(TEXT("Source folder"),Source,TEXT(""))]
            +SScrollBox::Slot()[Field(TEXT("Optional config"),Config,TEXT(""))]
            +SScrollBox::Slot().Padding(0,5)[SNew(SHorizontalBox)
                +SHorizontalBox::Slot()[SAssignNew(Profiles,STextComboBox).OptionsSource(&Levels).InitiallySelectedItem(Levels[1])]
                +SHorizontalBox::Slot().AutoWidth().Padding(6)[SNew(STextBlock).Text(FText::FromString(TEXT("Intensity")))]
                +SHorizontalBox::Slot()[SNew(SSpinBox<float>).MinValue(0).MaxValue(1).Value(.7f).OnValueChanged_Lambda([this](float V){Intensity=V;})]
                +SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Process folder"),[this]{return Run(false);})]]
            +SScrollBox::Slot()[Field(TEXT("Report or prior run"),Report,TEXT(""))]
            +SScrollBox::Slot().Padding(0,5)[SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Load report"),[this]{return Read();})]
                +SHorizontalBox::Slot()[SAssignNew(Items,STextComboBox).OptionsSource(&Names).OnSelectionChanged_Lambda(Change)]
                +SHorizontalBox::Slot()[SAssignNew(Channels,STextComboBox).OptionsSource(&Views).InitiallySelectedItem(Views[0]).OnSelectionChanged_Lambda(Change)]
                +SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Publish new version"),[this]{
                    if (!Worker.IsValid()) ULegacyBakeCommandlet::Publish(Report->GetText().ToString(),Status);
                    return FReply::Handled();})]]
            +SScrollBox::Slot()[SNew(SHorizontalBox)
                +SHorizontalBox::Slot()[Field(TEXT("Class override"),Override,TEXT(""))]
                +SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Apply profile and class to selection"),[this]{return Run(true);})]]
            +SScrollBox::Slot().Padding(0,6)[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]{return FText::FromString(Status);})]
            +SScrollBox::Slot()[SNew(STextBlock).Text_Lambda([this]{return FText::FromString(Summary);})]
            +SScrollBox::Slot().Padding(0,5)[SNew(STextBlock).Text(FText::FromString(TEXT("Source                                      Reconstruction    /    CPU lighting estimate")))]
            +SScrollBox::Slot()[SNew(SHorizontalBox)
                +SHorizontalBox::Slot()[Image(&Left)]+SHorizontalBox::Slot()[Image(&Right)]]];
    }
};

class FEditor : public IModuleInterface
{
    const FName Tab=TEXT("LegacyPBR");
public:
    void StartupModule() override
    {
        if (IsRunningCommandlet()) return;
        FGlobalTabmanager::Get()->RegisterNomadTabSpawner(Tab,FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&){
            return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SReconstruction)];
        })).SetDisplayName(FText::FromString(TEXT("Legacy PBR"))).SetMenuType(ETabSpawnerMenuType::Hidden);
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this,&FEditor::Menu));
    }
    void Menu()
    {
        FToolMenuOwnerScoped Owner(this);
        UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"))->FindOrAddSection(TEXT("LegacyPBR"))
            .AddMenuEntry(Tab,FText::FromString(TEXT("Legacy PBR")),FText::GetEmpty(),FSlateIcon(),
                FUIAction(FExecuteAction::CreateLambda([Name=Tab]{FGlobalTabmanager::Get()->TryInvokeTab(Name);})));
    }
    void ShutdownModule() override
    {
        if (IsRunningCommandlet()) return;
        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);
        FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(Tab);
    }
};
}
using FLegacyEditorModule=LegacyPanel::FEditor;
IMPLEMENT_MODULE(FLegacyEditorModule,LegacyPBREditor)
