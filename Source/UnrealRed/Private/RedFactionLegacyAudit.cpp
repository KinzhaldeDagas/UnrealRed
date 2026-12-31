#include "RedFactionLegacyAudit.h"

#if !UE_BUILD_SHIPPING
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionCampaign.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SpotLightComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/Light.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ShaderCompiler.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogRFLegacyAudit, Log, All);

namespace RedFactionLegacyAudit
{
    struct FNote { FString Texture; FString Reason; };
    TMap<TWeakObjectPtr<const UMaterialInterface>, FNote> Notes;
    bool bActive = false;
    FTSTicker::FDelegateHandle Ticker;
    TArray<FString> Levels;
    FString Folder;
    int32 ViewCount = 4;
    // -RFAuditSwitch= compares any other on/off console variable the same way.
    FString Switch = TEXT("r.LegacyPBR.Enable");
    float SwitchOn = 1.0f;
    int32 BounceWaits = 0;
    // Exposure needs longer than materials do to follow a change.
    float SettleSeconds = 1.0f;
    // Off, on, on, off: slow drift such as heat cancels out.
    const bool Passes[] = {false, true, true, false};

    enum class EStep { Wait, Load, Ready, Aim, Settle, Measure, Shot, Change };
    EStep Step = EStep::Wait;
    int32 LevelIndex = 0, Pass = 0, View = 0, Frames = 0;
    double Since = 0.0;
    TArray<FTransform> Views;
    TWeakObjectPtr<ACameraActor> Camera;
    TArray<float> Samples;
    TSharedPtr<FJsonObject> Report, LevelReport;
    TArray<TSharedPtr<FJsonValue>> LevelRows, Timings;

    void Next(const EStep To) { Step = To; Since = FPlatformTime::Seconds(); Frames = 0; }

    void SetConsole(const TCHAR* Name, const float Value)
    {
        if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name)) Variable->Set(Value, ECVF_SetByConsole);
    }

    FNote Describe(const UMaterialInterface* Material)
    {
        if (const FNote* Note = Notes.Find(Material)) return *Note;
        return {GetNameSafe(Material), TEXT("not a level surface material")};
    }

    ARedFactionImportedLevelActor* FindLevel(UWorld* World)
    {
        for (TActorIterator<ARedFactionImportedLevelActor> It(World); It; ++It) return *It;
        return nullptr;
    }

    // Widely spread places where the game puts people, each facing its most open side.
    void ChooseViews(UWorld* World, const ARedFactionImportedLevelActor* Level)
    {
        TArray<FVector> Places;
        const FRedFactionLevelGeometry& Source = Level->ImportedLevel;
        if (Source.PlayerStart.bIsValid) Places.Add(Source.PlayerStart.Position);
        for (const auto& Point : Source.RespawnPoints) Places.Add(Point.Position);
        for (const auto& Entity : Source.Entities) Places.Add(Entity.Position);
        Views.Reset();
        TArray<FVector> Chosen;
        while (Chosen.Num() < ViewCount && !Places.IsEmpty())
        {
            int32 Best = 0;
            double Far = -1.0;
            for (int32 Index = 0; Index < Places.Num(); ++Index)
            {
                double Near = Chosen.IsEmpty() ? 0.0 : TNumericLimits<double>::Max();
                for (const FVector& Other : Chosen) Near = FMath::Min(Near, FVector::DistSquared(Places[Index], Other));
                if (Near > Far) { Far = Near; Best = Index; }
            }
            const FVector Eye = Places[Best] + FVector(0.0, 0.0, 70.0);
            Chosen.Add(Places[Best]);
            Places.RemoveAtSwap(Best);
            double Open = -1.0;
            FRotator Facing;
            for (int32 Side = 0; Side < 12; ++Side)
            {
                const FRotator Look(-6.0, Side * 30.0, 0.0);
                FHitResult Hit;
                World->LineTraceSingleByChannel(Hit, Eye, Eye + Look.Vector() * 4000.0, ECC_Visibility);
                const double Distance = Hit.bBlockingHit ? Hit.Distance : 4000.0;
                if (Distance > Open) { Open = Distance; Facing = Look; }
            }
            Views.Add(FTransform(Facing, Eye));
        }
    }

    // Shares of the surface area of the level, and of the picture from every camera.
    void CountSurfaces(UWorld* World)
    {
        TMap<FString, double> Area, Screen;
        TMap<FString, TPair<double, FString>> Textures;
        double AreaSum = 0.0, ScreenSum = 0.0;
        for (TActorIterator<ARedFactionImportedLevelActor> It(World); It; ++It)
        {
            TInlineComponentArray<UProceduralMeshComponent*> Meshes(*It);
            for (UProceduralMeshComponent* Mesh : Meshes)
            {
                if (!Mesh->IsVisible()) continue;
                for (int32 Index = 0; Index < Mesh->GetNumSections(); ++Index)
                {
                    const FProcMeshSection* Section = Mesh->GetProcMeshSection(Index);
                    if (!Section || !Section->bSectionVisible) continue;
                    double Size = 0.0;
                    for (int32 Corner = 0; Corner + 2 < Section->ProcIndexBuffer.Num(); Corner += 3)
                    {
                        const FVector A = Section->ProcVertexBuffer[Section->ProcIndexBuffer[Corner]].Position;
                        const FVector B = Section->ProcVertexBuffer[Section->ProcIndexBuffer[Corner + 1]].Position;
                        const FVector C = Section->ProcVertexBuffer[Section->ProcIndexBuffer[Corner + 2]].Position;
                        Size += 0.5 * FVector::CrossProduct(B - A, C - A).Size();
                    }
                    const FNote Note = Describe(Mesh->GetMaterial(Index));
                    Area.FindOrAdd(Note.Reason) += Size;
                    auto& Texture = Textures.FindOrAdd(Note.Texture);
                    Texture.Key += Size;
                    Texture.Value = Note.Reason;
                    AreaSum += Size;
                }
            }
        }
        FCollisionQueryParams Query(NAME_None, true);
        Query.bReturnFaceIndex = true;
        for (TActorIterator<APawn> It(World); It; ++It) Query.AddIgnoredActor(*It);
        for (const FTransform& Eye : Views)
            for (int32 Y = 0; Y < 27; ++Y)
                for (int32 X = 0; X < 48; ++X)
                {
                    const FVector Ray = Eye.TransformVectorNoScale(FVector(1.0, (X + 0.5) / 24.0 - 1.0, (0.5625) * (1.0 - (Y + 0.5) / 13.5)));
                    FHitResult Hit;
                    if (!World->LineTraceSingleByChannel(Hit, Eye.GetLocation(), Eye.GetLocation() + Ray.GetSafeNormal() * 100000.0, ECC_Visibility, Query)) continue;
                    int32 Section = INDEX_NONE;
                    const UMaterialInterface* Material = Hit.GetComponent()
                        ? Hit.GetComponent()->GetMaterialFromCollisionFaceIndex(Hit.FaceIndex, Section) : nullptr;
                    Screen.FindOrAdd(Describe(Material).Reason) += 1.0;
                    ScreenSum += 1.0;
                }
        const auto Shares = [](TMap<FString, double>& From, const double Sum)
        {
            auto Out = MakeShared<FJsonObject>();
            From.ValueSort(TGreater<double>());
            for (const auto& Pair : From) Out->SetNumberField(Pair.Key, 100.0 * Pair.Value / FMath::Max(Sum, 1.0));
            return Out;
        };
        LevelReport->SetObjectField(TEXT("area_percent"), Shares(Area, AreaSum));
        LevelReport->SetObjectField(TEXT("screen_percent"), Shares(Screen, ScreenSum));
        Textures.ValueSort([](const auto& A, const auto& B) { return A.Key > B.Key; });
        TArray<TSharedPtr<FJsonValue>> Rows;
        for (const auto& Pair : Textures)
        {
            auto Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("texture"), Pair.Key);
            Row->SetNumberField(TEXT("area_percent"), 100.0 * Pair.Value.Key / FMath::Max(AreaSum, 1.0));
            Row->SetStringField(TEXT("result"), Pair.Value.Value);
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        LevelReport->SetArrayField(TEXT("textures"), Rows);
    }

    // -RFAuditScene writes what docs/lighting/reference needs to trace the same
    // place: the triangles, the lamps as they burn in each pass and the cameras.
    void WriteScene(UWorld* World)
    {
        const auto Numbers = [](std::initializer_list<double> Values)
        {
            TArray<TSharedPtr<FJsonValue>> Out;
            for (const double Value : Values) Out.Add(MakeShared<FJsonValueNumber>(Value));
            return Out;
        };
        const FString Name = Folder / FPaths::GetBaseFilename(Levels[LevelIndex]);
        auto Scene = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Surfaces, Lamps, Cameras;
        TArray<FVector3f> Corners;
        for (TActorIterator<ARedFactionImportedLevelActor> It(World); It; ++It)
        {
            TInlineComponentArray<UProceduralMeshComponent*> Meshes(*It);
            for (UProceduralMeshComponent* Mesh : Meshes)
            {
                // The merged copy that only shadow rays see would cover the real surfaces.
                if (!Mesh->IsVisible() || !Mesh->bRenderInMainPass) continue;
                const FTransform& Place = Mesh->GetComponentTransform();
                for (int32 Index = 0; Index < Mesh->GetNumSections(); ++Index)
                {
                    const FProcMeshSection* Section = Mesh->GetProcMeshSection(Index);
                    const UMaterialInterface* Material = Mesh->GetMaterial(Index);
                    if (!Section || !Section->bSectionVisible || (Material && IsTranslucentBlendMode(Material->GetBlendMode()))) continue;
                    const int32 Triangles = Section->ProcIndexBuffer.Num() / 3;
                    for (int32 Corner = 0; Corner < Triangles * 3; ++Corner)
                    {
                        Corners.Add(FVector3f(Place.TransformPosition(Section->ProcVertexBuffer[Section->ProcIndexBuffer[Corner]].Position)));
                    }
                    auto Row = MakeShared<FJsonObject>();
                    Row->SetStringField(TEXT("texture"), Describe(Material).Texture);
                    Row->SetNumberField(TEXT("triangles"), Triangles);
                    Surfaces.Add(MakeShared<FJsonValueObject>(Row));
                }
            }
            for (TActorIterator<ALight> Lamp(World); Lamp; ++Lamp)
            {
                const auto* Light = Lamp->GetOwner() == *It ? Cast<UPointLightComponent>(Lamp->GetLightComponent()) : nullptr;
                if (!Light || !Light->IsVisible() || Light->Intensity <= 0.0f) continue;
                const FVector At = Light->GetComponentLocation(), Aim = Light->GetForwardVector(), Along = Light->GetUpVector();
                const FLinearColor Color = Light->GetLightColor();
                auto Row = MakeShared<FJsonObject>();
                Row->SetArrayField(TEXT("at"), Numbers({At.X, At.Y, At.Z}));
                Row->SetArrayField(TEXT("aim"), Numbers({Aim.X, Aim.Y, Aim.Z}));
                Row->SetArrayField(TEXT("along"), Numbers({Along.X, Along.Y, Along.Z}));
                Row->SetArrayField(TEXT("color"), Numbers({Color.R, Color.G, Color.B}));
                Row->SetNumberField(TEXT("candela"), Light->ComputeLightBrightness() / 10000.0);
                Row->SetNumberField(TEXT("reach"), Light->AttenuationRadius);
                Row->SetNumberField(TEXT("radius"), Light->SourceRadius);
                Row->SetNumberField(TEXT("length"), Light->SourceLength);
                if (const auto* Spot = Cast<USpotLightComponent>(Light))
                {
                    Row->SetNumberField(TEXT("inner"), Spot->InnerConeAngle);
                    Row->SetNumberField(TEXT("outer"), Spot->OuterConeAngle);
                }
                Lamps.Add(MakeShared<FJsonValueObject>(Row));
            }
        }
        for (const FTransform& Eye : Views)
        {
            const FVector At = Eye.GetLocation(), X = Eye.GetUnitAxis(EAxis::X), Y = Eye.GetUnitAxis(EAxis::Y), Z = Eye.GetUnitAxis(EAxis::Z);
            Cameras.Add(MakeShared<FJsonValueArray>(Numbers({At.X, At.Y, At.Z, X.X, X.Y, X.Z, Y.X, Y.Y, Y.Z, Z.X, Z.Y, Z.Z})));
        }
        Scene->SetArrayField(TEXT("surfaces"), Surfaces);
        Scene->SetArrayField(TEXT("lamps"), Lamps);
        Scene->SetArrayField(TEXT("cameras"), Cameras);
        const TCHAR* State = Passes[Pass] ? TEXT("legacy") : TEXT("current");
        FString Text;
        FJsonSerializer::Serialize(Scene, TJsonWriterFactory<>::Create(&Text));
        FFileHelper::SaveStringToFile(Text, *FString::Printf(TEXT("%s_%s.scene.json"), *Name, State));
        FFileHelper::SaveArrayToFile(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Corners.GetData()), Corners.Num() * sizeof(FVector3f)),
            *FString::Printf(TEXT("%s_%s.triangles"), *Name, State));
        if (const ARedFactionImportedLevelActor* Level = FindLevel(World)) Level->SaveBouncedLight(FString::Printf(TEXT("%s_%s.bounce"), *Name, State));
    }

    void Save()
    {
        Report->SetArrayField(TEXT("levels"), LevelRows);
        FString Text;
        FJsonSerializer::Serialize(Report.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
        FFileHelper::SaveStringToFile(Text, *(Folder / TEXT("audit.json")));
    }

    // How many centimetres one repeat of each texture covers, over whole levels.
    // Reference materials have real sizes, so this puts both on one scale.
    void Census(UWorld* World)
    {
        struct FUse { TArray<TPair<double, double>> Sizes; double Area = 0.0; TSet<FString> Levels; };
        TMap<FString, FUse> Uses;
        for (const FString& Name : Levels)
        {
            FRedFactionLevelGeometry Geometry;
            FString Error;
            if (!URedFactionImportLibrary::LoadVirtualLevelStaticGeometry(World, Name, Geometry, Error))
            {
                UE_LOG(LogRFLegacyAudit, Error, TEXT("RF_LEGACY_CENSUS_FAILED %s %s"), *Name, *Error);
                continue;
            }
            TArray<FRedFactionMeshSection> Sections;
            URedFactionImportLibrary::ExtractMeshSectionsFromLevelData(Geometry, INDEX_NONE, false, false, Sections);
            for (const FRedFactionMeshSection& Section : Sections)
            {
                FUse& Use = Uses.FindOrAdd(Section.TextureName.ToLower());
                Use.Levels.Add(Name);
                for (int32 Corner = 0; Corner + 2 < Section.Indices.Num(); Corner += 3)
                {
                    const int32 I = Section.Indices[Corner], J = Section.Indices[Corner + 1], K = Section.Indices[Corner + 2];
                    if (!Section.UV0.IsValidIndex(I) || !Section.UV0.IsValidIndex(J) || !Section.UV0.IsValidIndex(K)) continue;
                    const double Area = 0.5 * FVector::CrossProduct(FVector(Section.Positions[J] - Section.Positions[I]),
                        FVector(Section.Positions[K] - Section.Positions[I])).Size();
                    const FVector2D A = FVector2D(Section.UV0[J]) - FVector2D(Section.UV0[I]), B = FVector2D(Section.UV0[K]) - FVector2D(Section.UV0[I]);
                    const double Tiles = 0.5 * FMath::Abs(A.X * B.Y - A.Y * B.X);
                    if (Area < 1.0 || Tiles < 1.e-8) continue;
                    Use.Area += Area;
                    Use.Sizes.Emplace(FMath::Sqrt(Area / Tiles), Area);
                }
            }
        }
        auto Rows = MakeShared<FJsonObject>();
        for (auto& Pair : Uses)
        {
            FUse& Use = Pair.Value;
            if (Use.Sizes.IsEmpty()) continue;
            Use.Sizes.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
            const auto At = [&Use](const double Share)
            {
                double Sum = 0.0;
                for (const auto& Size : Use.Sizes) if ((Sum += Size.Value) >= Share * Use.Area) return Size.Key;
                return Use.Sizes.Last().Key;
            };
            auto Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("tile_cm"), At(0.5));
            Row->SetNumberField(TEXT("tile_cm_p10"), At(0.1));
            Row->SetNumberField(TEXT("tile_cm_p90"), At(0.9));
            Row->SetNumberField(TEXT("area_m2"), Use.Area * 1.e-4);
            Row->SetNumberField(TEXT("levels"), Use.Levels.Num());
            Rows->SetObjectField(Pair.Key, Row);
        }
        FString Text;
        FJsonSerializer::Serialize(Rows, TJsonWriterFactory<>::Create(&Text));
        FFileHelper::SaveStringToFile(Text, *(Folder / TEXT("census.json")));
        UE_LOG(LogRFLegacyAudit, Display, TEXT("RF_LEGACY_CENSUS %d textures in %d levels"), Uses.Num(), Levels.Num());
    }

    void Quit()
    {
        Save();
        UE_LOG(LogRFLegacyAudit, Display, TEXT("RF_LEGACY_AUDIT_DONE levels=%d"), LevelRows.Num());
        bActive = false;
        FPlatformMisc::RequestExit(false, TEXT("RFLegacyAudit"));
    }

    bool Tick(float)
    {
        if (!bActive || !GEngine || !GEngine->GameViewport) return bActive;
        UWorld* World = GEngine->GameViewport->GetWorld();
        auto* Player = World ? Cast<ARedFactionBrowserPlayerController>(World->GetFirstPlayerController()) : nullptr;
        if (!Player) return true;
        const double Waited = FPlatformTime::Seconds() - Since;
        ++Frames;
        switch (Step)
        {
        case EStep::Wait:
            if (Waited < 1.0) break;
            if (FParse::Param(FCommandLine::Get(), TEXT("RFLegacyCensus"))) { Census(World); Quit(); return false; }
            // One fixed picture size, or a governor would hide every difference.
            SetConsole(TEXT("RF.UnrealFrameRate"), 0.0f);
            SetConsole(TEXT("r.DynamicRes.OperationMode"), 0.0f);
            SetConsole(TEXT("r.ScreenPercentage"), 100.0f);
            SetConsole(TEXT("r.VSync"), 0.0f);
            SetConsole(TEXT("t.MaxFPS"), 0.0f);
            Next(EStep::Load);
            break;
        case EStep::Load:
            if (!Levels.IsValidIndex(LevelIndex)) { Quit(); return false; }
            UE_LOG(LogRFLegacyAudit, Display, TEXT("RF_LEGACY_AUDIT_LEVEL %s"), *Levels[LevelIndex]);
            LevelReport = MakeShared<FJsonObject>();
            LevelReport->SetStringField(TEXT("level"), Levels[LevelIndex]);
            Timings.Reset();
            Notes.Reset();
            SetConsole(TEXT("r.LegacyPBR.Enable"), 1.0f);
            Player->BeginRedFactionLevel(Levels[LevelIndex]);
            Next(EStep::Ready);
            break;
        case EStep::Ready:
        {
            // Bots would shoot the idle player, and pain tints the whole picture.
            if (auto* Body = Cast<ARedFactionBrowserCharacter>(Player->GetPawn())) Body->SetMissionDamageProtected(true);
            const bool bCompiling = GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
            if ((bCompiling || Player->IsHeldAtLevelSpawn() || Waited < 3.0) && Waited < 600.0) break;
            ARedFactionImportedLevelActor* Level = FindLevel(World);
            if (!Level)
            {
                UE_LOG(LogRFLegacyAudit, Error, TEXT("RF_LEGACY_AUDIT_FAILED %s did not load"), *Levels[LevelIndex]);
                ++LevelIndex;
                Next(EStep::Load);
                break;
            }
            ChooseViews(World, Level);
            CountSurfaces(World);
            // Nobody walks through the picture or changes it between passes.
            for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
            {
                It->SetActorHiddenInGame(true);
                It->SetActorTickEnabled(false);
                if (AController* Mind = It->GetController(); Mind && Mind != Player) Mind->Destroy();
            }
            if (!Camera.IsValid()) Camera = World->SpawnActor<ACameraActor>();
            Camera->GetCameraComponent()->SetFieldOfView(90.0f);
            Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
            if (Player->IsBrowserVisible()) Player->ToggleBrowser();
            Player->SetViewTarget(Camera.Get());
            Pass = View = 0;
            if (Views.IsEmpty()) ++LevelIndex;
            Next(Views.IsEmpty() ? EStep::Load : EStep::Aim);
            break;
        }
        case EStep::Aim:
            SetConsole(*Switch, Passes[Pass] ? SwitchOn : 0.0f);
            if (Player->GetViewTarget() != Camera.Get()) Player->SetViewTarget(Camera.Get());
            Camera->SetActorTransform(Views[View]);
            Samples.Reset();
            BounceWaits = 0;
            Next(EStep::Settle);
            break;
        case EStep::Settle:
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && Waited < 600.0) break;
            if (const ARedFactionImportedLevelActor* Level = FindLevel(World); Level && Level->IsBouncedLightPending() && ++BounceWaits < 6000)
            {
                Since = FPlatformTime::Seconds();
                Frames = 0;
                break;
            }
            // The first look at a place also adapts the exposure and fills histories.
            if (Waited < (View == 0 ? 2.0 : 1.0) * SettleSeconds || Frames < 30) break;
            Next(EStep::Measure);
            break;
        case EStep::Measure:
            Samples.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
            if (Samples.Num() < 40) break;
            {
                Samples.Sort();
                auto Row = MakeShared<FJsonObject>();
                Row->SetNumberField(TEXT("view"), View);
                Row->SetNumberField(TEXT("pass"), Pass);
                Row->SetBoolField(TEXT("legacy_pbr"), Passes[Pass]);
                Row->SetNumberField(TEXT("gpu_ms_median"), Samples[Samples.Num() / 2]);
                Row->SetNumberField(TEXT("gpu_ms_p90"), Samples[Samples.Num() * 9 / 10]);
                Timings.Add(MakeShared<FJsonValueObject>(Row));
            }
            if (View == 0 && Pass < 2 && FParse::Param(FCommandLine::Get(), TEXT("RFAuditScene"))) WriteScene(World);
            // The repeats show how much the picture changes by itself.
            FScreenshotRequest::RequestScreenshot(Folder / FString::Printf(TEXT("%s_%d_%s%s.png"),
                *FPaths::GetBaseFilename(Levels[LevelIndex]), View, Passes[Pass] ? TEXT("legacy") : TEXT("current"),
                Pass < 2 ? TEXT("") : TEXT("_repeat")), false, false);
            Next(EStep::Shot);
            break;
        case EStep::Shot:
            if (Frames < 4) break;
            if (++View < Views.Num()) { Next(EStep::Aim); break; }
            View = 0;
            if (++Pass < UE_ARRAY_COUNT(Passes)) { Next(EStep::Aim); break; }
            if (FParse::Param(FCommandLine::Get(), TEXT("RFAuditChanges")))
            {
                SetConsole(*Switch, SwitchOn);
                Camera->SetActorTransform(Views[0]);
                Next(EStep::Change);
                break;
            }
            Next(EStep::Change);
            [[fallthrough]];
        case EStep::Change:
            if (FParse::Param(FCommandLine::Get(), TEXT("RFAuditChanges")))
            {
                // -RFAuditChanges: what happens to bounced light, and to frames, in play.
                ARedFactionImportedLevelActor* Level = FindLevel(World);
                if (Waited < 3.0 || (Level && Level->IsBouncedLightPending())) break;
                if (Level && !Level->CheckBouncedLightChanges(Views[0], Folder / FPaths::GetBaseFilename(Levels[LevelIndex]))) break;
            }
            LevelReport->SetArrayField(TEXT("timings"), Timings);
            LevelRows.Add(MakeShared<FJsonValueObject>(LevelReport));
            Save();
            ++LevelIndex;
            Next(EStep::Load);
            break;
        }
        return true;
    }
}
#endif

void NoteRedFactionLegacySurface(const UMaterialInterface* Material, const FString& Texture, const TCHAR* Reason)
{
#if !UE_BUILD_SHIPPING
    if (RedFactionLegacyAudit::bActive && Material) RedFactionLegacyAudit::Notes.Add(Material, {Texture, Reason});
#endif
}

void StartRedFactionLegacyAudit()
{
#if !UE_BUILD_SHIPPING
    using namespace RedFactionLegacyAudit;
    FString List;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFLegacyAudit="), List, false)) return;
    List.ParseIntoArray(Levels, TEXT(","));
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFLegacyAuditOut="), Folder)) Folder = FPaths::ProjectSavedDir() / TEXT("LegacyPBR/Audit");
    FParse::Value(FCommandLine::Get(), TEXT("RFLegacyAuditViews="), ViewCount);
    ViewCount = FMath::Clamp(ViewCount, 1, 16);
    FParse::Value(FCommandLine::Get(), TEXT("RFAuditSwitch="), Switch);
    FParse::Value(FCommandLine::Get(), TEXT("RFAuditOn="), SwitchOn);
    FParse::Value(FCommandLine::Get(), TEXT("RFAuditSettle="), SettleSeconds);
    SettleSeconds = FMath::Clamp(SettleSeconds, 1.0f, 20.0f);
    IFileManager::Get().MakeDirectory(*Folder, true);
    // Entering a campaign level saves the game. Never over the player's own.
    URedFactionCampaignSubsystem::Folder = Folder / TEXT("Saves");
    Report = MakeShared<FJsonObject>();
    Report->SetStringField(TEXT("command_line"), FCommandLine::Get());
    bActive = true;
    Next(EStep::Wait);
    Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick), 0.0f);
#endif
}

void StopRedFactionLegacyAudit()
{
#if !UE_BUILD_SHIPPING
    using namespace RedFactionLegacyAudit;
    FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
    Ticker.Reset();
    bActive = false;
#endif
}
