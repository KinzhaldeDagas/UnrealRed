#include "RedFactionCasingLitter.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionClutterDebrisActor.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionMultiplayerState.h"

namespace RedFactionCasingLitterPrivate
{
    constexpr double UpdateSeconds = 0.1;
    constexpr double PileSize = 800.0;
    constexpr double LongestFallSeconds = 6.0;
    constexpr float RestingSpeed = 15.0f;
    constexpr int32 GroundChecksPerUpdate = 60;

    bool FindGround(const UWorld& World, const FVector& From, const double Up, const double Down, FHitResult& Hit)
    {
        return World.LineTraceSingleByObjectType(Hit, From + FVector(0.0, 0.0, Up), From - FVector(0.0, 0.0, Down),
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(CasingGround), true));
    }
}

struct URedFactionCasingLitterSubsystem::FModel
{
    TArray<FProcMeshSection> Sections;
    FBox Bounds = FBox(ForceInit);
};

URedFactionCasingLitterSubsystem* URedFactionCasingLitterSubsystem::Find(const UObject* WorldContext)
{
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    return World ? World->GetSubsystem<URedFactionCasingLitterSubsystem>() : nullptr;
}

bool URedFactionCasingLitterSubsystem::IsEnabled(const UObject* WorldContext)
{
    return URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(WorldContext) == ERedFactionGraphicsPipeline::Unreal;
}

bool URedFactionCasingLitterSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionCasingLitterSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionCasingLitterSubsystem, STATGROUP_Tickables);
}

void URedFactionCasingLitterSubsystem::Deinitialize()
{
    FallingCasings.Reset();
    Piles.Reset();
    Models.Reset();
    Super::Deinitialize();
}

float URedFactionCasingLitterSubsystem::GetStaySeconds() const
{
    const auto* State = GetWorld()->GetGameState<ARedFactionMultiplayerGameState>();
    const FRedFactionLocalMultiplayerMatchState Match = State && State->IsLocalMultiplayerSession()
        ? State->GetLocalMultiplayerMatchState() : FRedFactionLocalMultiplayerMatchState();
    return FMath::Max(Match.TimeLimitMinutes, 1) * 60.0f * 0.5f;
}

int32 URedFactionCasingLitterSubsystem::Num() const
{
    int32 Count = 0;
    for (const FPile& Pile : Piles) Count += Pile.Casings.Num();
    return Count;
}

void URedFactionCasingLitterSubsystem::Clear()
{
    for (const FPile& Pile : Piles) if (Pile.Mesh.IsValid()) Pile.Mesh->DestroyComponent();
    Piles.Reset();
    Models.Reset();
    NextPile = NextCasing = 0;
}

void URedFactionCasingLitterSubsystem::Track(ARedFactionClutterDebrisActor* Casing, const FString& ModelName)
{
    if (!IsValid(Casing)) return;
    // Stairs and shafts take longer than the short life of the original.
    Casing->SetLifeSpan(RedFactionCasingLitterPrivate::LongestFallSeconds + 2.0f);
    FallingCasings.Add({Casing, ModelName, GetWorld()->GetTimeSeconds(), Casing->GetActorLocation()});
}

bool URedFactionCasingLitterSubsystem::LevelChanged()
{
    ARedFactionImportedLevelActor* Current = nullptr;
    for (TActorIterator<ARedFactionImportedLevelActor> It(GetWorld()); It; ++It)
        if (!It->IsActorBeingDestroyed()) Current = *It;
    const int64 Generation = Current ? Current->GetImportedLevelGeneration() : 0;
    if (Level == Current && LevelGeneration == Generation) return false;
    Level = Current;
    LevelGeneration = Generation;
    return true;
}

void URedFactionCasingLitterSubsystem::Tick(const float DeltaTime)
{
    Super::Tick(DeltaTime);
    const double Now = GetWorld()->GetTimeSeconds();
    for (FFalling& Falling : FallingCasings) KeepAboveGround(Falling);
    if (Now < NextUpdateSeconds || (FallingCasings.IsEmpty() && Piles.IsEmpty())) return;
    NextUpdateSeconds = Now + RedFactionCasingLitterPrivate::UpdateSeconds;

    if (LevelChanged() || !IsEnabled(this)) Clear();
    if (!IsEnabled(this)) FallingCasings.Reset();
    for (int32 Index = FallingCasings.Num() - 1; Index >= 0; --Index)
        if (TrySettle(FallingCasings[Index], Now)) FallingCasings.RemoveAtSwap(Index);

    for (FPile& Pile : Piles)
    {
        int32 Expired = 0;
        while (Expired < Pile.Casings.Num() && Pile.Casings[Expired].ExpirySeconds <= Now) ++Expired;
        if (Expired == 0) continue;
        Pile.Casings.RemoveAt(0, Expired);
        Pile.bChanged = true;
    }
    for (int32 Excess = Num() - MaximumCasings; Excess > 0; --Excess)
    {
        FPile* Oldest = nullptr;
        for (FPile& Pile : Piles)
            if (!Pile.Casings.IsEmpty() && (!Oldest || Pile.Casings[0].ExpirySeconds < Oldest->Casings[0].ExpirySeconds)) Oldest = &Pile;
        Oldest->Casings.RemoveAt(0);
        Oldest->bChanged = true;
    }
    CheckGround(Now);
    for (FPile& Pile : Piles) if (Pile.bChanged) RebuildPile(Pile);
    RemoveEmptyPiles();
}

// Puts a casing back that slipped through a floor or a wall in one frame.
void URedFactionCasingLitterSubsystem::KeepAboveGround(FFalling& Falling)
{
    UProceduralMeshComponent* Mesh = Falling.Casing.IsValid() ? Falling.Casing->ProceduralMeshComponent.Get() : nullptr;
    if (!Mesh) return;
    const FVector Position = Mesh->Bounds.Origin;
    FHitResult Hit;
    if (GetWorld()->LineTraceSingleByObjectType(Hit, Falling.LastPosition, Position,
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(CasingPath), true)) &&
        !Hit.bStartPenetrating)
    {
        const FVector Velocity = Mesh->GetPhysicsLinearVelocity();
        Mesh->AddWorldOffset(Hit.ImpactPoint + Hit.ImpactNormal * 2.0 - Position, false, nullptr, ETeleportType::TeleportPhysics);
        Mesh->SetPhysicsLinearVelocity(Velocity.MirrorByVector(Hit.ImpactNormal) * 0.3);
        Falling.LastPosition = Hit.ImpactPoint + Hit.ImpactNormal * 2.0;
        return;
    }
    Falling.LastPosition = Position;
}

// True when the casing needs no more attention.
bool URedFactionCasingLitterSubsystem::TrySettle(const FFalling& Falling, const double Now)
{
    using namespace RedFactionCasingLitterPrivate;
    ARedFactionClutterDebrisActor* Casing = Falling.Casing.Get();
    UProceduralMeshComponent* Mesh = Casing ? Casing->ProceduralMeshComponent.Get() : nullptr;
    if (!Mesh || Mesh->GetNumSections() == 0) return true;
    const double Age = Now - Falling.StartSeconds;
    const bool bResting = Age > 0.4 && (!Mesh->IsAnyRigidBodyAwake() || Mesh->GetPhysicsLinearVelocity().Size() < RestingSpeed);
    if (!bResting && Age < LongestFallSeconds) return false;

    FHitResult Hit;
    if (!FindGround(*GetWorld(), Mesh->Bounds.Origin, 5.0, 25.0, Hit))
    {
        if (Age < LongestFallSeconds)
        {
            Mesh->WakeRigidBody(); // Stopped against a wall or on an edge.
            return false;
        }
        Casing->Destroy();
        return true;
    }

    TSharedPtr<FModel>& Model = Models.FindOrAdd(Falling.ModelName);
    if (!Model.IsValid())
    {
        Model = MakeShared<FModel>();
        for (int32 Index = 0; Index < Mesh->GetNumSections(); ++Index)
        {
            FProcMeshSection& Section = Model->Sections.Add_GetRef(*Mesh->GetProcMeshSection(Index));
            for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer) Model->Bounds += Vertex.Position;
        }
    }

    // Physics stops a casing at any angle. Lay its long side on the floor.
    FCasing Resting;
    Resting.Model = Model;
    Resting.Transform = Mesh->GetComponentTransform();
    const FVector Size = Model->Bounds.GetSize();
    const FVector LongSide = Size.X >= Size.Y && Size.X >= Size.Z ? FVector::ForwardVector
        : Size.Y >= Size.Z ? FVector::RightVector : FVector::UpVector;
    const FVector Normal = Hit.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    const FVector Along = Resting.Transform.TransformVectorNoScale(LongSide);
    const FVector Flat = FVector::VectorPlaneProject(Along, Normal).GetSafeNormal(UE_SMALL_NUMBER, FVector::CrossProduct(Normal, FVector::ForwardVector));
    Resting.Transform.SetRotation(FQuat::FindBetweenNormals(Along, Flat) * Resting.Transform.GetRotation());
    double Lowest = TNumericLimits<double>::Max();
    for (const FProcMeshSection& Section : Model->Sections)
        for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
            Lowest = FMath::Min(Lowest, FVector::DotProduct(Resting.Transform.TransformPosition(Vertex.Position) - Hit.ImpactPoint, Normal));
    Resting.Transform.AddToTranslation(Normal * (0.1 - Lowest));

    Resting.ExpirySeconds = Now + GetStaySeconds();
    Resting.Ground = Hit.GetComponent();
    Resting.GroundTransform = Hit.GetComponent() ? Hit.GetComponent()->GetComponentTransform() : FTransform::Identity;
    AddToPile(Falling.ModelName, MoveTemp(Resting), Mesh);
    Casing->Destroy();
    return true;
}

void URedFactionCasingLitterSubsystem::AddToPile(const FString& ModelName, FCasing&& Casing, UProceduralMeshComponent* Source)
{
    using namespace RedFactionCasingLitterPrivate;
    const FVector Position = Casing.Transform.GetLocation() / PileSize;
    const FIntVector Cell(FMath::FloorToInt32(Position.X), FMath::FloorToInt32(Position.Y), FMath::FloorToInt32(Position.Z));
    FPile* Pile = Piles.FindByPredicate([&](const FPile& Other)
    { return Other.Cell == Cell && Other.ModelName == ModelName && Other.Casings.Num() < CasingsPerMesh && Other.Mesh.IsValid(); });
    if (!Pile)
    {
        if (!Holder.IsValid())
        {
            FActorSpawnParameters Parameters;
            Parameters.ObjectFlags |= RF_Transient;
            AActor* NewHolder = GetWorld()->SpawnActor<AActor>(Parameters);
            if (!NewHolder) return;
            NewHolder->SetRootComponent(NewObject<USceneComponent>(NewHolder));
            NewHolder->GetRootComponent()->RegisterComponent();
            Holder = NewHolder;
        }
        auto* Mesh = NewObject<UProceduralMeshComponent>(Holder.Get());
        // Positions stay small when the mesh starts at its own cell.
        Mesh->SetWorldLocation(FVector(Cell) * PileSize);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
        Mesh->LightingChannels = Source->LightingChannels;
        Mesh->SetCullDistance(WatchDistance * 1.6f);
        Mesh->RegisterComponent();
        for (int32 Index = 0; Index < Source->GetNumSections(); ++Index) Mesh->SetMaterial(Index, Source->GetMaterial(Index));
        Pile = &Piles.AddDefaulted_GetRef();
        Pile->Mesh = Mesh;
        Pile->ModelName = ModelName;
        Pile->Cell = Cell;
    }
    Pile->Casings.Add(MoveTemp(Casing));
    Pile->bChanged = true;
}

// Blasted floors, moving lifts and opened doors take the ground away.
void URedFactionCasingLitterSubsystem::CheckGround(const double Now)
{
    using namespace RedFactionCasingLitterPrivate;
    for (int32 Checks = FMath::Min(GroundChecksPerUpdate, Num()); Checks > 0; --Checks)
    {
        while (!Piles.IsValidIndex(NextPile) || !Piles[NextPile].Casings.IsValidIndex(NextCasing))
        {
            NextPile = Piles.IsValidIndex(NextPile + 1) ? NextPile + 1 : 0;
            NextCasing = 0;
            if (Num() == 0) return;
        }
        FPile& Pile = Piles[NextPile];
        FCasing& Casing = Pile.Casings[NextCasing];
        const FVector Position = Casing.Transform.GetLocation();
        const UPrimitiveComponent* Ground = Casing.Ground.Get();
        const bool bGroundMoved = Ground && !Ground->GetComponentTransform().Equals(Casing.GroundTransform, 0.1);
        FHitResult Hit;
        if (Ground && !bGroundMoved && FindGround(*GetWorld(), Position, 3.0, 8.0, Hit))
        {
            ++NextCasing;
            continue;
        }
        if (!bGroundMoved && FindGround(*GetWorld(), Position, 3.0, 5000.0, Hit) && Hit.GetComponent())
        {
            Casing.Transform.AddToTranslation(FVector(0.0, 0.0, Hit.ImpactPoint.Z + 1.0 - Position.Z));
            Casing.Ground = Hit.GetComponent();
            Casing.GroundTransform = Hit.GetComponent()->GetComponentTransform();
            ++NextCasing;
        }
        else Pile.Casings.RemoveAt(NextCasing);
        Pile.bChanged = true;
    }
}

void URedFactionCasingLitterSubsystem::RebuildPile(FPile& Pile)
{
    Pile.bChanged = false;
    UProceduralMeshComponent* Mesh = Pile.Mesh.Get();
    if (!Mesh || Pile.Casings.IsEmpty()) return;
    const FTransform ToPile = Mesh->GetComponentTransform().Inverse();
    const int32 SectionCount = Pile.Casings[0].Model->Sections.Num();
    for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex)
    {
        FProcMeshSection Combined;
        for (const FCasing& Casing : Pile.Casings)
        {
            const FProcMeshSection& Source = Casing.Model->Sections[SectionIndex];
            const FTransform Transform = Casing.Transform * ToPile;
            const uint32 FirstVertex = Combined.ProcVertexBuffer.Num();
            for (FProcMeshVertex Vertex : Source.ProcVertexBuffer)
            {
                Vertex.Position = Transform.TransformPosition(Vertex.Position);
                Vertex.Normal = Transform.TransformVectorNoScale(Vertex.Normal);
                Vertex.Tangent.TangentX = Transform.TransformVectorNoScale(Vertex.Tangent.TangentX);
                Combined.SectionLocalBox += Vertex.Position;
                Combined.ProcVertexBuffer.Add(Vertex);
            }
            for (const uint32 Index : Source.ProcIndexBuffer) Combined.ProcIndexBuffer.Add(FirstVertex + Index);
        }
        Mesh->SetProcMeshSection(SectionIndex, Combined);
    }
}

void URedFactionCasingLitterSubsystem::RemoveEmptyPiles()
{
    for (int32 Index = Piles.Num() - 1; Index >= 0; --Index)
    {
        if (!Piles[Index].Casings.IsEmpty() && Piles[Index].Mesh.IsValid()) continue;
        if (Piles[Index].Mesh.IsValid()) Piles[Index].Mesh->DestroyComponent();
        Piles.RemoveAt(Index);
    }
}
