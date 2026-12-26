#include "RedFactionLampHalo.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "MaterialShared.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionImportLibrary.h"

namespace RedFactionLampHaloPrivate
{
    constexpr float MinimumOpacity = 0.05f;
    constexpr float MinimumBeamOpacity = 2.0f / 255.0f;
    // The original adds halos to finished pixels; the Unreal look adds light
    // before the display curve, which reads brighter.
    constexpr float CoronaStrength = 0.6f;
    constexpr float BeamStrength = 1.7f;
    // A lamp's own housing and the wall it is mounted on do not hide it.
    constexpr double MountingDepth = 20.0;
    constexpr uint32 SightCheckInterval = 4;
    // Glow around a lamp that is part of a wall or ceiling.
    const TCHAR* const SurfaceGlowTexture = TEXT("flourescentglow.tga");
    constexpr float SurfaceGlowStrength = 0.55f;
    constexpr double SurfaceGlowDistance = 5000.0;
    constexpr double SurfaceLampGap = 15.0;
    // Smaller ones are the signal lights of machines.
    constexpr double SurfaceLampMinimumArea = 150.0;
    constexpr double SurfaceLampLightDistance = 500.0;

    FString Unquoted(FString Value)
    {
        int32 First = INDEX_NONE;
        if (!Value.FindChar(TEXT('"'), First)) return Value.TrimStartAndEnd();
        const int32 Last = Value.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, First + 1);
        return Last == INDEX_NONE ? Value.Mid(First + 1) : Value.Mid(First + 1, Last - First - 1);
    }

    bool Is(const FRedFactionTableEntry& Entry, const TCHAR* Name)
    {
        return Entry.Name.Equals(Name, ESearchCase::IgnoreCase);
    }

    // Glass and other see-through surfaces do not hide a glow.
    bool IsInSight(const UWorld& World, const FVector& Eye, const FVector& Target, FCollisionQueryParams Query)
    {
        constexpr int32 MaximumPanes = 4;
        const FVector Direction = (Target - Eye).GetSafeNormal();
        FVector Start = Eye;
        Query.bTraceComplex = true;
        Query.bReturnFaceIndex = true;
        for (int32 Pane = 0; Pane <= MaximumPanes; ++Pane)
        {
            FHitResult Hit;
            if (!World.LineTraceSingleByChannel(Hit, Start, Target, ECC_Visibility, Query)) return true;
            int32 Section = INDEX_NONE;
            const UPrimitiveComponent* Component = Hit.GetComponent();
            const UMaterialInterface* Material = Component && Hit.FaceIndex != INDEX_NONE
                ? Component->GetMaterialFromCollisionFaceIndex(Hit.FaceIndex, Section) : nullptr;
            if (!Material || !IsTranslucentBlendMode(*Material)) return false;
            Start = Hit.ImpactPoint + Direction * 2.0;
            if (((Target - Start) | Direction) <= 0.0) return true;
        }
        return false;
    }

    bool SectionIs(const FRedFactionTableSection& Section, const TCHAR* Name)
    {
        return Section.Name.Equals(Name, ESearchCase::IgnoreCase);
    }
}

bool IsRedFactionLampTextureName(const FString& TextureName)
{
    const FString Name = FPaths::GetBaseFilename(TextureName).ToLower();
    if (!Name.Contains(TEXT("light")) && !Name.Contains(TEXT("lite"))) return false;
    if (Name.EndsWith(TEXT("-d"))) return false;
    // Names that only contain the word, sprites, and housings without a lamp.
    static const TCHAR* const NotLamps[] = {
        TEXT("elite"), TEXT("satellite"), TEXT("hilight"), TEXT("debris"), TEXT("lightbeam"), TEXT("lightcorona"),
        TEXT("lightvolume"), TEXT("litecables"), TEXT("lightshaft"), TEXT("glo"), TEXT("flare"), TEXT("icon"),
        TEXT("lightfix02_parts02"), TEXT("minelight03"), TEXT("mtl_admin_lite02"), TEXT("scope_light"), TEXT("whitelight")};
    for (const TCHAR* const Word : NotLamps) if (Name.Contains(Word)) return false;
    return true;
}

float FRedFactionLampHaloDefinition::CoronaOpacity(const float DistanceMetres, const float AngleDegrees, const float Centring) const
{
    float Opacity = (Centring + 1.0f) * 0.5f * 40.0f / FMath::Max(DistanceMetres, 0.01f);
    if (AngleDegrees > HalfConeDegrees) Opacity *= 1.0f - (AngleDegrees - HalfConeDegrees) / 10.0f;
    return FMath::Clamp(Opacity * Intensity, 0.0f, 1.0f);
}

float FRedFactionLampHaloDefinition::CoronaRadiusMetres(const float DistanceMetres, const float AngleDegrees, const float Centring) const
{
    float Radius = (FMath::Sqrt(FMath::Max(DistanceMetres, 0.0f)) * DistanceFactor - DiminishDistance) * RadiusScale * (Centring + 1.0f) * 0.5f;
    if (AngleDegrees > HalfConeDegrees) Radius *= 1.0f - (AngleDegrees - HalfConeDegrees) / 20.0f;
    return FMath::Max(Radius, 0.0f);
}

float FRedFactionLampHaloDefinition::FlashRadiusMetres(const float AngleDegrees, const float Centring) const
{
    float Radius = (Centring + 1.0f) * 0.5f * RadiusScale;
    if (AngleDegrees > HalfConeDegrees) Radius *= 1.0f - (AngleDegrees - HalfConeDegrees) / 20.0f;
    return FMath::Max(Radius, 0.0f);
}

float FRedFactionLampHaloDefinition::BeamOpacity(const float AngleDegrees) const
{
    return 0.5f * (FMath::Clamp((AngleDegrees - HalfConeDegrees) / 25.0f, -1.0f, 1.0f) + 1.0f);
}

void FRedFactionLampHaloDefinition::ParseEffects(
    const FRedFactionTableDocument& Effects, TMap<FString, FRedFactionLampHaloDefinition>& OutHalos)
{
    using namespace RedFactionLampHaloPrivate;
    OutHalos.Reset();
    for (const FRedFactionTableSection& Section : Effects.Sections)
    {
        if (!SectionIs(Section, TEXT("Glares"))) continue;
        FRedFactionLampHaloDefinition Halo;
        const auto Store = [&]
        {
            if (!Halo.Name.IsEmpty()) OutHalos.Add(Halo.Name.ToLower(), Halo);
        };
        for (const FRedFactionTableEntry& Entry : Section.Entries)
        {
            const float Number = FCString::Atof(*Entry.Value);
            if (Is(Entry, TEXT("$Name")))
            {
                Store();
                Halo = FRedFactionLampHaloDefinition();
                Halo.Name = Unquoted(Entry.Value);
            }
            else if (Is(Entry, TEXT("$Corona Bitmap"))) Halo.CoronaTexture = Unquoted(Entry.Value);
            else if (Is(Entry, TEXT("$Cone Angle"))) Halo.HalfConeDegrees = Number * 0.5f;
            else if (Is(Entry, TEXT("$Intensity"))) Halo.Intensity = Number;
            else if (Is(Entry, TEXT("$Radius Distance Factor"))) Halo.DistanceFactor = Number;
            else if (Is(Entry, TEXT("$Radius Scale Factor"))) Halo.RadiusScale = Number;
            else if (Is(Entry, TEXT("$Diminish Distance"))) Halo.DiminishDistance = Number;
            else if (Is(Entry, TEXT("$Volumetric Bitmap"))) Halo.BeamTexture = Unquoted(Entry.Value);
            else if (Is(Entry, TEXT("$Volumetric Height"))) Halo.BeamHeight = Number;
            else if (Is(Entry, TEXT("$Volumetric Length"))) Halo.BeamLength = Number;
        }
        Store();
    }
}

const FString& FRedFactionLampHaloClass::Select(const int32 SkinIndex) const
{
    return SkinHalos.IsValidIndex(SkinIndex) && !SkinHalos[SkinIndex].IsEmpty() ? SkinHalos[SkinIndex] : Halo;
}

void FRedFactionLampHaloClass::ParseClutter(
    const FRedFactionTableDocument& Clutter, TMap<FString, FRedFactionLampHaloClass>& OutClasses)
{
    using namespace RedFactionLampHaloPrivate;
    OutClasses.Reset();
    for (const FRedFactionTableSection& Section : Clutter.Sections)
    {
        FString ClassName;
        FRedFactionLampHaloClass Class;
        const auto Store = [&]
        {
            const bool bAny = !Class.Halo.IsEmpty() ||
                Class.SkinHalos.ContainsByPredicate([](const FString& Name) { return !Name.IsEmpty(); });
            if (!ClassName.IsEmpty() && bAny) OutClasses.Add(ClassName.ToLower(), Class);
        };
        for (const FRedFactionTableEntry& Entry : Section.Entries)
        {
            if (Is(Entry, TEXT("$Class Name")))
            {
                Store();
                Class = FRedFactionLampHaloClass();
                ClassName = Unquoted(Entry.Value);
            }
            else if (Is(Entry, TEXT("$Glare"))) Class.Halo = Unquoted(Entry.Value);
            else if (Is(Entry, TEXT("$Skin"))) Class.SkinHalos.AddDefaulted();
            else if (Is(Entry, TEXT("+Glare")) && !Class.SkinHalos.IsEmpty()) Class.SkinHalos.Last() = Unquoted(Entry.Value);
        }
        Store();
    }
}

bool URedFactionLampHaloSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionLampHaloSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionLampHaloSubsystem, STATGROUP_Tickables);
}

void URedFactionLampHaloSubsystem::Deinitialize()
{
    Lamps.Reset();
    SurfaceLamps.Reset();
    Quads.Reset();
    Super::Deinitialize();
}

bool URedFactionLampHaloSubsystem::LoadTables()
{
    if (bTablesLoaded) return !Halos.IsEmpty();
    bTablesLoaded = true;
    FRedFactionTableDocument Effects, Clutter;
    FString Error;
    if (!URedFactionImportLibrary::LoadVirtualTable(GetWorld(), TEXT("effects.tbl"), Effects, Error) ||
        !URedFactionImportLibrary::LoadVirtualTable(GetWorld(), TEXT("clutter.tbl"), Clutter, Error))
    {
        UE_LOG(LogTemp, Warning, TEXT("Lamp halos are unavailable: %s"), *Error);
        return false;
    }
    FRedFactionLampHaloDefinition::ParseEffects(Effects, Halos);
    FRedFactionLampHaloClass::ParseClutter(Clutter, Classes);
    return !Halos.IsEmpty();
}

void URedFactionLampHaloSubsystem::AddLamp(
    ARedFactionImportedMeshActor& Lamp, const FString& ClassName, const FRedFactionMeshAsset& Mesh)
{
    if (GetWorld()->GetNetMode() == NM_DedicatedServer || !LoadTables() || !Classes.Contains(ClassName.ToLower())) return;
    for (int32 Number = 1;; ++Number)
    {
        const FString Name = FString::Printf(TEXT("corona_%d"), Number);
        const FRedFactionMeshPropPoint* Point = nullptr;
        for (const FRedFactionMeshSubmesh& Submesh : Mesh.Submeshes)
            if (!Point && !Submesh.Lods.IsEmpty())
                Point = Submesh.Lods[0].PropPoints.FindByPredicate(
                    [&Name](const FRedFactionMeshPropPoint& Candidate) { return Candidate.Name.Equals(Name, ESearchCase::IgnoreCase); });
        if (!Point) break;
        FLamp& Added = Lamps.AddDefaulted_GetRef();
        Added.Actor = &Lamp;
        Added.ClassName = ClassName.ToLower();
        Added.MeshName = Lamp.VirtualMeshFileName;
        Added.Point = Point->Position;
        // Converted models face -Y.
        Added.Direction = Point->Rotation.RotateVector(FVector(0.0, -1.0, 0.0));
    }
}

TArray<FRedFactionSurfaceLamp> FRedFactionSurfaceLamp::Find(
    const TArray<FRedFactionMeshSection>& Sections, const TArray<FRedFactionLevelLight>& Lights, const FTransform& Frame)
{
    using namespace RedFactionLampHaloPrivate;
    struct FGroup
    {
        FBox Bounds = FBox(ForceInit);
        FVector Normal;
        FVector Weighted = FVector::ZeroVector;
        double Area = 0.0;
    };
    TArray<FRedFactionSurfaceLamp> Result;
    for (const FRedFactionMeshSection& Section : Sections)
    {
        if (!IsRedFactionLampTextureName(Section.TextureName)) continue;
        TArray<FGroup> Groups;
        for (int32 First = 0; First + 2 < Section.Indices.Num(); First += 3)
        {
            FVector Corner[3];
            bool bValid = true;
            for (int32 Index = 0; Index < 3; ++Index)
            {
                bValid &= Section.Positions.IsValidIndex(Section.Indices[First + Index]);
                if (bValid) Corner[Index] = Section.Positions[Section.Indices[First + Index]];
            }
            if (!bValid || !Section.Normals.IsValidIndex(Section.Indices[First])) continue;
            const double Area = FVector::CrossProduct(Corner[1] - Corner[0], Corner[2] - Corner[0]).Size() * 0.5;
            if (Area < 1.0) continue;
            FGroup Own;
            Own.Normal = FVector(Section.Normals[Section.Indices[First]]).GetSafeNormal();
            Own.Bounds = FBox(Corner, 3);
            Own.Weighted = (Corner[0] + Corner[1] + Corner[2]) / 3.0 * Area;
            Own.Area = Area;
            // A face can join groups that were apart until now.
            for (int32 Index = Groups.Num() - 1; Index >= 0; --Index)
            {
                const FGroup& Other = Groups[Index];
                if ((Other.Normal | Own.Normal) < 0.95 || !Other.Bounds.ExpandBy(SurfaceLampGap).Intersect(Own.Bounds)) continue;
                Own.Bounds += Other.Bounds;
                Own.Weighted += Other.Weighted;
                Own.Area += Other.Area;
                Groups.RemoveAtSwap(Index);
            }
            Groups.Add(Own);
        }
        for (const FGroup& Group : Groups)
        {
            if (Group.Area < SurfaceLampMinimumArea) continue;
            FRedFactionSurfaceLamp& Lamp = Result.AddDefaulted_GetRef();
            Lamp.Center = Frame.TransformPosition(Group.Weighted / Group.Area);
            Lamp.Normal = Frame.TransformVectorNoScale(Group.Normal);
            Lamp.RadiusCentimeters = static_cast<float>(FMath::Clamp(FMath::Sqrt(Group.Area) * 0.9 + 25.0, 35.0, 140.0));
            double Nearest = FMath::Square(SurfaceLampLightDistance);
            for (const FRedFactionLevelLight& Light : Lights)
            {
                const double Distance = FVector::DistSquared(Light.Position, Lamp.Center);
                if (!Light.bEnabled || Distance >= Nearest) continue;
                Nearest = Distance;
                const FLinearColor Color = FLinearColor::FromSRGBColor(Light.Color);
                Lamp.Color = Color / FMath::Max(Color.GetMax(), 0.01f);
            }
        }
    }
    return Result;
}

void URedFactionLampHaloSubsystem::SetSurfaceLamps(const AActor& Level, TArray<FRedFactionSurfaceLamp> InLamps)
{
    SurfaceLamps.RemoveAllSwap([](const FSurfaceLamp& Lamp) { return !Lamp.bOnModel; });
    SurfaceLampLevel = &Level;
    if (GetWorld()->GetNetMode() == NM_DedicatedServer) return;
    for (const FRedFactionSurfaceLamp& Lamp : InLamps)
        static_cast<FRedFactionSurfaceLamp&>(SurfaceLamps.AddDefaulted_GetRef()) = Lamp;
}

void URedFactionLampHaloSubsystem::AddModelSurfaceLamps(ARedFactionImportedMeshActor& Model, const FString& ClassName,
    const FRedFactionMeshAsset& Mesh, const TArray<FRedFactionLevelLight>& Lights)
{
    if (GetWorld()->GetNetMode() == NM_DedicatedServer || !LoadTables() || Classes.Contains(ClassName.ToLower())) return;
    for (const FRedFactionMeshSubmesh& Submesh : Mesh.Submeshes)
    {
        if (Submesh.Lods.IsEmpty()) continue;
        for (const FRedFactionSurfaceLamp& Lamp :
            FRedFactionSurfaceLamp::Find(Submesh.Lods[0].Sections, Lights, Model.GetActorTransform()))
        {
            FSurfaceLamp& Added = SurfaceLamps.AddDefaulted_GetRef();
            static_cast<FRedFactionSurfaceLamp&>(Added) = Lamp;
            Added.Model = &Model;
            Added.bOnModel = true;
        }
    }
}

void URedFactionLampHaloSubsystem::AddSurfaceGlows(const APlayerController& Player, const FVector& Eye,
    const FRotator& View, const float Follow, FRedFactionGlowQuads::FBatches& Glows)
{
    using namespace RedFactionLampHaloPrivate;
    const FVector Forward = View.Vector();
    const FVector Right = FRotationMatrix(View).GetUnitAxis(EAxis::Y);
    const FVector Up = FRotationMatrix(View).GetUnitAxis(EAxis::Z);
    for (int32 Index = 0; Index < SurfaceLamps.Num(); ++Index)
    {
        FSurfaceLamp& Lamp = SurfaceLamps[Index];
        const ARedFactionImportedMeshActor* Model = Lamp.Model.Get();
        if (Model && (Model->IsHidden() || Model->IsClutterDestroyed()))
        {
            Lamp.Opacity = 0.0f;
            continue;
        }
        const FVector ToEye = Eye - Lamp.Center;
        const double Distance = ToEye.Size();
        const double Facing = Distance > 1.0 ? (Lamp.Normal | ToEye) / Distance : 0.0;
        if (Distance > SurfaceGlowDistance || Facing <= 0.02 || (Forward | ToEye) > 0.0)
        {
            Lamp.Opacity = 0.0f;
            continue;
        }
        if ((Index + FrameCounter) % SightCheckInterval == 0)
        {
            FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionSurfaceGlow), false, Player.GetPawn());
            if (Model) Query.AddIgnoredActor(Model);
            Lamp.bSeen = IsInSight(*GetWorld(), Eye, Lamp.Center + Lamp.Normal * 8.0, Query);
        }
        // Fades with distance, and close up, where the lamp itself fills the view.
        const double Reach = FMath::Min(1.0, (SurfaceGlowDistance - Distance) / 1500.0) * FMath::Min(1.0, Distance / 250.0);
        const float Wanted = Lamp.bSeen ? static_cast<float>(FMath::Sqrt(Facing) * Reach) : 0.0f;
        Lamp.Opacity = FMath::Lerp(Lamp.Opacity, Wanted, Follow);
        if (Lamp.Opacity < 0.02f) continue;
        FVector Center = Lamp.Center;
        const double Radius = Lamp.RadiusCentimeters * (1.0 + Distance / 4000.0);
        const double Size = Radius * FRedFactionGlowQuads::PullToEye(Center, Eye, Radius);
        Glows.FindOrAdd(SurfaceGlowTexture).Add(
            Center, Right * Size, Up * Size, Lamp.Opacity * SurfaceGlowStrength, Lamp.Color);
        ++VisibleCount;
    }
}

void URedFactionLampHaloSubsystem::HideAll()
{
    Quads.HideAll();
    VisibleCount = 0;
}

void URedFactionLampHaloSubsystem::Tick(const float DeltaTime)
{
    using namespace RedFactionLampHaloPrivate;
    Super::Tick(DeltaTime);
    Lamps.RemoveAllSwap([](const FLamp& Lamp) { return !Lamp.Actor.IsValid(); });
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    SurfaceLamps.RemoveAllSwap([bNoLevel = !SurfaceLampLevel.IsValid()](const FSurfaceLamp& Lamp)
        { return Lamp.bOnModel ? !Lamp.Model.IsValid() : bNoLevel; });
    if ((Lamps.IsEmpty() && SurfaceLamps.IsEmpty()) || !Player || !Player->PlayerCameraManager ||
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) != ERedFactionGraphicsPipeline::Unreal)
    {
        if (VisibleCount > 0) HideAll();
        return;
    }

    ++FrameCounter;
    const FVector Eye = Player->PlayerCameraManager->GetCameraLocation();
    const FRotator View = Player->PlayerCameraManager->GetCameraRotation();
    const FVector Forward = View.Vector();
    const FVector Right = FRotationMatrix(View).GetUnitAxis(EAxis::Y);
    const FVector Up = FRotationMatrix(View).GetUnitAxis(EAxis::Z);
    const float HalfView = FMath::Max(Player->PlayerCameraManager->GetFOVAngle() * 0.5f, 1.0f);
    // The original blends halfway to the new value each frame, at 30 per second.
    const float Follow = 1.0f - FMath::Pow(0.5f, DeltaTime * 30.0f);

    FRedFactionGlowQuads::FBatches Coronas, Beams;
    VisibleCount = 0;
    for (int32 Index = 0; Index < Lamps.Num(); ++Index)
    {
        FLamp& Lamp = Lamps[Index];
        const ARedFactionImportedMeshActor& Actor = *Lamp.Actor;
        if (Actor.IsHidden() || Actor.IsClutterDestroyed() || Actor.VirtualMeshFileName != Lamp.MeshName)
        {
            Lamp.Opacity = 0.0f;
            continue;
        }
        const FTransform& Frame = Actor.GetActorTransform();
        const FVector Position = Frame.TransformPosition(Lamp.Point);
        const FVector ToEye = Eye - Position;
        const float Metres = static_cast<float>(ToEye.Size()) / 100.0f;
        if (Metres > DrawDistanceMetres || Metres < 0.05f)
        {
            Lamp.Opacity = 0.0f;
            continue;
        }
        const FRedFactionLampHaloClass* Class = Classes.Find(Lamp.ClassName);
        const FRedFactionLampHaloDefinition* Halo = Class ? Halos.Find(Class->Select(Actor.GetActiveClutterSkinIndex()).ToLower()) : nullptr;
        if (!Halo) continue;

        const FVector Direction = Frame.TransformVectorNoScale(Lamp.Direction);
        const FVector EyeDirection = ToEye.GetSafeNormal();
        const float Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(Direction | EyeDirection), -1.0f, 1.0f)));
        const float ViewAngle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(Forward | -EyeDirection), -1.0f, 1.0f)));
        const float Centring = FMath::Clamp((HalfView - ViewAngle) / HalfView, -1.0f, 1.0f);

        if (!Halo->BeamTexture.IsEmpty() && ViewAngle < 120.0f)
        {
            const float Opacity = Halo->BeamOpacity(Angle);
            if (Opacity >= MinimumBeamOpacity)
                Beams.FindOrAdd(Halo->BeamTexture).AddBeam(Position, Position + Direction * (Halo->BeamLength * 100.0),
                    Halo->BeamHeight * 100.0f, Eye, Opacity * BeamStrength);
        }

        if (Halo->CoronaTexture.IsEmpty()) continue;
        const float Opacity = Halo->CoronaOpacity(Metres, Angle, Centring);
        if (Opacity > 0.0f && (Index + FrameCounter) % SightCheckInterval == 0)
        {
            FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionLampHalo), false, &Actor);
            Query.AddIgnoredActor(Player->GetPawn());
            Lamp.bSeen = IsInSight(*GetWorld(), Eye, Position + EyeDirection * MountingDepth, Query);
        }
        const bool bShown = Lamp.bSeen && Opacity > 0.0f;
        Lamp.Opacity = FMath::Lerp(Lamp.Opacity, bShown ? Opacity : 0.0f, Follow);
        Lamp.Radius = FMath::Lerp(Lamp.Radius, Halo->CoronaRadiusMetres(Metres, Angle, Centring), Follow);
        if (Lamp.Opacity < MinimumOpacity * Halo->Intensity || Lamp.Radius <= 0.0f || ViewAngle > 90.0f) continue;
        const double Roll = (1.0 - Centring) * 0.5;
        const FVector Across = (Right * FMath::Cos(Roll) + Up * FMath::Sin(Roll)) * (Lamp.Radius * 100.0);
        const FVector Above = (Up * FMath::Cos(Roll) - Right * FMath::Sin(Roll)) * (Lamp.Radius * 100.0);
        Coronas.FindOrAdd(Halo->CoronaTexture).Add(Position, Across, Above, Lamp.Opacity * CoronaStrength);
        ++VisibleCount;
    }

    AddSurfaceGlows(*Player, Eye, View, Follow, Coronas);

    // The line of sight decides about a halo, or the wall behind would cut it.
    Quads.Present(this, Beams, Coronas);
}
