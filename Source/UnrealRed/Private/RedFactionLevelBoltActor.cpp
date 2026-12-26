#include "RedFactionLevelBoltActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionCombatLight.h"
#include "RedFactionImportLibrary.h"

namespace RedFactionLevelBoltPrivate
{
    constexpr float Centimeters = 100.0f;
    constexpr int32 DoubleSidedTriangleFlag = 0x20;
    constexpr int32 MaximumArcs = 24;
}

ARedFactionLevelBoltActor::ARedFactionLevelBoltActor()
{
    PrimaryActorTick.bCanEverTick = true;
    bReplicates = false;
    Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Bolts"));
    SetRootComponent(Mesh);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetMobility(EComponentMobility::Movable);
    Mesh->SetCastShadow(false);
}

void ARedFactionLevelBoltActor::Configure(const FRedFactionLevelBoltEmitter& InBolt, const FTransform& LevelFrame,
    const FVector& TargetPosition, const FVector& TargetDirection, const bool bInEnabled)
{
    using namespace RedFactionLevelBoltPrivate;
    Bolt = InBolt;
    bEnabled = bInEnabled;
    Random.Initialize(GetTypeHash(Bolt.Uid));
    Ends[0] = LevelFrame.TransformPosition(Bolt.Position);
    Ends[3] = LevelFrame.TransformPosition(TargetPosition);
    Ends[1] = Ends[0] + LevelFrame.TransformVectorNoScale(Bolt.Direction) * Bolt.SourceControlDistance * Centimeters;
    Ends[2] = Ends[3] + LevelFrame.TransformVectorNoScale(TargetDirection) * Bolt.TargetControlDistance * Centimeters;
    SetActorLocation(Ends[0]);
    FRedFactionMeshSection& Section = Sections.AddDefaulted_GetRef();
    Section.TextureName = Bolt.TextureName;
    Section.bFullBright = true;
    Section.bTransparent = true;
    Section.bAdditive = Bolt.Glows();
}

TArray<FVector> ARedFactionLevelBoltActor::MakeArc(const FVector& From, const FVector& FromControl, const FVector& ToControl,
    const FVector& To, const int32 Segments, const float JitterCentimeters, FRandomStream& Random)
{
    const int32 Count = FMath::Clamp(Segments, 1, 64);
    TArray<FVector> Points;
    Points.Reserve(Count + 1);
    for (int32 Index = 0; Index <= Count; ++Index)
    {
        const double T = static_cast<double>(Index) / Count, Rest = 1.0 - T;
        FVector Point = From * (Rest * Rest * Rest) + FromControl * (3.0 * Rest * Rest * T) +
            ToControl * (3.0 * Rest * T * T) + To * (T * T * T);
        if (Index > 0 && Index < Count) Point += Random.VRand() * Random.FRand() * JitterCentimeters;
        Points.Add(Point);
    }
    return Points;
}

void ARedFactionLevelBoltActor::Tick(const float DeltaSeconds)
{
    using namespace RedFactionLevelBoltPrivate;
    Super::Tick(DeltaSeconds);
    const auto Spread = [this](const FVector2f& Pair)
    { return FMath::Max(Pair.X + Random.FRandRange(-Pair.Y, Pair.Y), 0.0f); };

    for (FArc& Arc : Arcs) Arc.Age += DeltaSeconds;
    Arcs.RemoveAll([](const FArc& Arc) { return Arc.Age >= Arc.Life; });
    if (bEnabled && (NextArcSeconds -= DeltaSeconds) <= 0.0f && Arcs.Num() < MaximumArcs)
    {
        FArc& Arc = Arcs.AddDefaulted_GetRef();
        Arc.Points = MakeArc(Ends[0], Ends[1], Ends[2], Ends[3], Bolt.Segments, Bolt.Jitter * Centimeters, Random);
        Arc.Life = FMath::Max(Spread(Bolt.Life), 0.02f);
        NextArcSeconds = Spread(Bolt.SpawnDelay);
    }
    if (Sections.IsEmpty() || (Arcs.IsEmpty() && !bDrawn)) return;

    const APlayerController* Viewer = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    const FVector Camera = Viewer && Viewer->PlayerCameraManager ? Viewer->PlayerCameraManager->GetCameraLocation() : GetActorLocation();
    FRedFactionMeshSection& Section = Sections[0];
    Section.Positions.Reset(); Section.Indices.Reset(); Section.Normals.Reset(); Section.UV0.Reset();
    Section.VertexColors.Reset(); Section.TriangleFlags.Reset();
    Section.DoubleSidedTriangleCount = 0;
    const FVector Origin = GetActorLocation();
    const FLinearColor Color(Bolt.Color.R / 255.0f, Bolt.Color.G / 255.0f, Bolt.Color.B / 255.0f, Bolt.Color.A / 255.0f);
    float Brightest = 0.0f;
    for (const FArc& Arc : Arcs)
    {
        FLinearColor Shade = Color;
        if (Bolt.Fades()) Shade.A *= 1.0f - Arc.Age / Arc.Life;
        Brightest = FMath::Max(Brightest, Shade.A);
        // One strip whose joints are shared, so that the bends stay closed.
        const int32 First = Section.Positions.Num();
        for (int32 Index = 0; Index < Arc.Points.Num(); ++Index)
        {
            const FVector Along = Arc.Points[FMath::Min(Index + 1, Arc.Points.Num() - 1)] - Arc.Points[FMath::Max(Index - 1, 0)];
            const FVector ToCamera = (Camera - Arc.Points[Index]).GetSafeNormal();
            const FVector Side = FVector::CrossProduct(Along, ToCamera).GetSafeNormal() * Bolt.Thickness * 0.5 * Centimeters;
            const double V = static_cast<double>(Index) / FMath::Max(Arc.Points.Num() - 1, 1);
            Section.Positions.Append({Arc.Points[Index] - Side - Origin, Arc.Points[Index] + Side - Origin});
            Section.Normals.Append({ToCamera, ToCamera});
            Section.UV0.Append({FVector2D(0.0, V), FVector2D(1.0, V)});
            Section.VertexColors.Append({Shade, Shade});
            if (Index == 0) continue;
            const int32 A = First + Index * 2 - 2;
            Section.Indices.Append({A, A + 2, A + 1, A + 1, A + 2, A + 3});
            Section.TriangleFlags.Append({DoubleSidedTriangleFlag, DoubleSidedTriangleFlag});
            Section.DoubleSidedTriangleCount += 2;
        }
    }
    bDrawn = !Arcs.IsEmpty();
    FString Error;
    URedFactionImportLibrary::UpdateProceduralMeshSections(this, Mesh, Sections, {0}, false, Error);

    URedFactionCombatLightSubsystem* Lights = URedFactionCombatLightSubsystem::Find(this);
    if (!Lights || Brightest <= 0.0f) return;
    FRedFactionCombatLightRequest Light;
    Light.Location = (Ends[0] + Ends[3]) * 0.5;
    Light.Color = Color / FMath::Max3(Color.R, Color.G, FMath::Max(Color.B, 0.01f));
    Light.Color.A = 1.0f;
    Light.RadiusCentimeters = FMath::Clamp(300.0f + static_cast<float>(FVector::Dist(Ends[0], Ends[3])), 300.0f, 1200.0f);
    Light.Intensity = 4.0f * Brightest;
    Light.Fog = 0.15f;
    Lights->Request(Light);
}
