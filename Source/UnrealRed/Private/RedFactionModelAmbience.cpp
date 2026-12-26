#include "RedFactionModelAmbience.h"

#include "Components/MeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCaptureTheFlag.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionWeaponPickupActor.h"

namespace RedFactionModelAmbiencePrivate
{
    constexpr double SearchSeconds = 0.5;
    constexpr double UpdateSeconds = 0.1;
    constexpr int32 StillModelsPerUpdate = 24;
    constexpr float Follow = 0.35f;

    bool IsModel(const AActor& Actor)
    {
        return Actor.IsA<ARedFactionBrowserCharacter>() || Actor.IsA<ARedFactionImportedMeshActor>() ||
            Actor.IsA<ARedFactionWeaponPickupActor>() || Actor.IsA<ARedFactionVfxItemActor>();
    }
}

bool URedFactionModelAmbienceSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionModelAmbienceSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionModelAmbienceSubsystem, STATGROUP_Tickables);
}

bool URedFactionModelAmbienceSubsystem::Measure(
    const ARedFactionImportedLevelActor& Level, const FVector& Position, FLinearColor& OutLight)
{
    static const TArray<FVector> Sides = {
        FVector::ForwardVector, FVector::BackwardVector, FVector::RightVector,
        FVector::LeftVector, FVector::UpVector, FVector::DownVector};
    TArray<FVector> Positions;
    Positions.Init(Position, Sides.Num());
    TArray<FLinearColor> Colors;
    if (!Level.BuildOriginalNonWorldVertexColors(Positions, Sides, {}, 0.0f, Colors) || Colors.Num() != Sides.Num()) return false;
    OutLight = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
    // The original multiplies stored picture values, so convert to light.
    for (const FLinearColor& Color : Colors) OutLight += FLinearColor::FromSRGBColor(Color.ToFColor(false)) / Sides.Num();
    OutLight.A = 0.0f;
    return true;
}

void URedFactionModelAmbienceSubsystem::FindModels()
{
    TSet<const AActor*> Known;
    Models.RemoveAllSwap([](const FModel& Model) { return !Model.Actor.IsValid(); });
    for (const FModel& Model : Models) Known.Add(Model.Actor.Get());
    for (TActorIterator<AActor> It(GetWorld()); It; ++It)
        if (RedFactionModelAmbiencePrivate::IsModel(**It) && !Known.Contains(*It)) Models.Add({*It});
}

void URedFactionModelAmbienceSubsystem::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    SpawnedHandle = World.AddOnActorSpawnedHandler(
        FOnActorSpawned::FDelegate::CreateUObject(this, &URedFactionModelAmbienceSubsystem::HandleActorSpawned));
}

void URedFactionModelAmbienceSubsystem::Deinitialize()
{
    if (GetWorld()) GetWorld()->RemoveOnActorSpawnedHandler(SpawnedHandle);
    Super::Deinitialize();
}

void URedFactionModelAmbienceSubsystem::HandleActorSpawned(AActor* const Actor)
{
    // A body or a dropped weapon must not be black until the next search.
    if (!bApplied || !Actor || !RedFactionModelAmbiencePrivate::IsModel(*Actor)) return;
    if (!Models.ContainsByPredicate([Actor](const FModel& Model) { return Model.Actor == Actor; })) Models.Add({Actor});
    bNewModels = true;
}

void URedFactionModelAmbienceSubsystem::Apply(const AActor& Actor, const FLinearColor& Light)
{
    TInlineComponentArray<UMeshComponent*> Meshes(&Actor);
    for (UMeshComponent* Mesh : Meshes) Mesh->SetCustomPrimitiveDataVector4(0, FVector4(Light.R, Light.G, Light.B, 0.0));
}

void URedFactionModelAmbienceSubsystem::Tick(const float DeltaTime)
{
    using namespace RedFactionModelAmbiencePrivate;
    Super::Tick(DeltaTime);
    const double Now = GetWorld()->GetTimeSeconds();
    const bool bOnlyNew = Now < NextUpdateSeconds;
    if ((bOnlyNew && !bNewModels) || GetWorld()->GetNetMode() == NM_DedicatedServer) return;
    bNewModels = false;
    if (!bOnlyNew) NextUpdateSeconds = Now + UpdateSeconds;

    const ARedFactionImportedLevelActor* Level = nullptr;
    if (URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) == ERedFactionGraphicsPipeline::Unreal)
        for (TActorIterator<ARedFactionImportedLevelActor> It(GetWorld()); It; ++It)
            if (It->IsImportedRuntimeGeometryPublished()) Level = *It;
    if (!Level)
    {
        if (bApplied)
            for (const FModel& Model : Models) if (Model.Actor.IsValid()) Apply(*Model.Actor, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
        Models.Reset();
        bApplied = false;
        NextSearchSeconds = 0.0;
        return;
    }
    if (!bOnlyNew && Now >= NextSearchSeconds)
    {
        NextSearchSeconds = Now + SearchSeconds;
        FindModels();
    }

    // Moving models are followed closely. Still ones take turns, because
    // level lights can be switched.
    const int32 Count = Models.Num();
    const int32 FirstStill = Count > 0 ? NextStill % Count : 0;
    for (int32 Index = 0; Index < Count; ++Index)
    {
        FModel& Model = Models[Index];
        const AActor* const Actor = Model.Actor.Get();
        if (!Actor || (bOnlyNew && Model.bLit)) continue;
        const bool bTurn = (Index - FirstStill + Count) % Count < StillModelsPerUpdate;
        if (Model.bLit && !bTurn && !Actor->IsA<ARedFactionBrowserCharacter>() && Actor->GetVelocity().IsNearlyZero()) continue;
        FVector Center, Extent;
        Actor->GetActorBounds(false, Center, Extent);
        if (Extent.IsNearlyZero()) Center = Actor->GetActorLocation();
        FLinearColor Light;
        if (!Measure(*Level, Center, Light)) continue;
        Light *= Strength * Level->PaintedLightShareAt(Center);
        Light.A = 0.0f;
        const FLinearColor Next = Model.bLit ? FMath::Lerp(Model.Light, Light, Follow) : Light;
        // Weapons in hand are swapped, so characters are always written.
        if (!Model.bLit || !Next.Equals(Model.Light, 0.002f) || Actor->IsA<ARedFactionBrowserCharacter>()) Apply(*Actor, Next);
        Model.Light = Next;
        Model.bLit = true;
    }
    if (!bOnlyNew) NextStill = FirstStill + StillModelsPerUpdate;
    bApplied = true;
}
