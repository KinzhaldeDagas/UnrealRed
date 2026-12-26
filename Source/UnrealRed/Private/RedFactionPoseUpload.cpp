#include "RedFactionPoseUpload.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "RedFactionWeaponPickupActor.h"

namespace
{
    // Somebody this close can throw a shadow into the picture from behind the player.
    constexpr double NearCentimeters = 1000.0;
    // How far the view can turn before the next pose arrives.
    constexpr double TurnDegrees = 25.0;
    // A pose reaching further than this past the last one drawn is always sent:
    // the engine's bounds, used to find what a bullet can hit, come with it.
    constexpr double PoseSlackCentimeters = 6.0;

    // Weapons, ammunition and health lying around are too small for their lamp
    // shadow to be noticed from further away.
    constexpr double PickupShadowCentimeters = 1500.0;
    constexpr double PickupShadowReleaseCentimeters = 3000.0;
    // Each change builds the mesh anew.
    constexpr int32 PickupChangesPerInterval = 2;
    constexpr double PickupShadowIntervalSeconds = 0.1;

    TAutoConsoleVariable<int32> CVarPickupShadowsNearViewOnly(
        TEXT("RF.PickupShadowsNearViewOnly"), 1,
        TEXT("1: pickups are ray traced only near the player and in view. 0: always."));

    TAutoConsoleVariable<int32> CVarDrawPosesInViewOnly(
        TEXT("RF.DrawPosesInViewOnly"), 1,
        TEXT("1: characters outside the player's view move and can be hit, but are not redrawn. 0: redraw all."));
}

bool URedFactionPoseUploadSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionPoseUploadSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionPoseUploadSubsystem, STATGROUP_Tickables);
}

bool URedFactionPoseUploadSubsystem::IsNearView(const FVector& Eye, const FVector& Forward,
    const float WidestFieldOfViewDegrees, const FVector& Center, const float Radius)
{
    const FVector Away = Center - Eye;
    const double Distance = Away.Size();
    if (Distance <= NearCentimeters + Radius)
    {
        return true;
    }
    const double Limit = WidestFieldOfViewDegrees * 0.5 + TurnDegrees +
        FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Radius / Distance, 0.0, 1.0)));
    return Limit >= 180.0 || FVector::DotProduct(Away / Distance, Forward) >= FMath::Cos(FMath::DegreesToRadians(Limit));
}

bool URedFactionPoseUploadSubsystem::IsWanted(const UProceduralMeshComponent& Mesh) const
{
    const UWorld* World = GetWorld();
    if (CVarDrawPosesInViewOnly.GetValueOnGameThread() == 0 ||
        World->GetRealTimeSeconds() < DrawEverythingUntil)
    {
        return true;
    }
    bool bAnyView = false;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
    {
        const APlayerController* Player = It->Get();
        if (!Player || !Player->IsLocalController() || !Player->PlayerCameraManager)
        {
            continue;
        }
        bAnyView = true;
        FVector Eye;
        FRotator View;
        Player->GetPlayerViewPoint(Eye, View);
        // The corner of a wide screen lies further out than its side.
        const double Side = FMath::Tan(FMath::DegreesToRadians(
            FMath::Clamp(Player->PlayerCameraManager->GetFOVAngle(), 5.0f, 170.0f) * 0.5));
        const float Corner = 2.0 * FMath::RadiansToDegrees(FMath::Atan(Side * 1.25));
        if (IsNearView(Eye, View.Vector(), Corner, Mesh.Bounds.Origin, Mesh.Bounds.SphereRadius))
        {
            return true;
        }
    }
    return !bAnyView;
}

void URedFactionPoseUploadSubsystem::Present(UProceduralMeshComponent& Mesh, const int32 SectionIndex,
    const TArray<FVector>& Positions, const TArray<FVector>& Normals,
    const TArray<FVector2D>& UV0, const TArray<FVector2D>& UV1,
    const TArray<FLinearColor>& Colors, const TArray<FProcMeshTangent>& Tangents)
{
    UWorld* World = Mesh.GetWorld();
    URedFactionPoseUploadSubsystem* Subsystem =
        World ? World->GetSubsystem<URedFactionPoseUploadSubsystem>() : nullptr;
    FProcMeshSection* Section = Mesh.GetProcMeshSection(SectionIndex);
    if (Subsystem && Section && !Section->bEnableCollision && !Positions.IsEmpty() &&
        Section->ProcVertexBuffer.Num() == Positions.Num() &&
        Section->SectionLocalBox.ExpandBy(PoseSlackCentimeters).IsInsideOrOn(FBox(Positions)) &&
        !Subsystem->IsWanted(Mesh))
    {
        for (int32 Index = 0; Index < Positions.Num(); ++Index)
        {
            FProcMeshVertex& Vertex = Section->ProcVertexBuffer[Index];
            Vertex.Position = Positions[Index];
            if (Normals.Num() == Positions.Num()) Vertex.Normal = Normals[Index];
            if (Tangents.Num() == Positions.Num()) Vertex.Tangent = Tangents[Index];
        }
        Subsystem->Held.FindOrAdd(&Mesh).Add(SectionIndex);
        return;
    }
    const TArray<FVector2D> NoUVs;
    Mesh.UpdateMeshSection_LinearColor(
        SectionIndex, Positions, Normals, UV0, UV1, NoUVs, NoUVs, Colors, Tangents);
    if (Subsystem)
    {
        if (TSet<int32>* Sections = Subsystem->Held.Find(&Mesh))
        {
            Sections->Remove(SectionIndex);
            if (Sections->IsEmpty()) Subsystem->Held.Remove(&Mesh);
        }
    }
}

void URedFactionPoseUploadSubsystem::DrawEverythingFor(const float Seconds)
{
    DrawEverythingUntil = FMath::Max(DrawEverythingUntil, GetWorld()->GetRealTimeSeconds() + Seconds);
}

void URedFactionPoseUploadSubsystem::Send(UProceduralMeshComponent& Mesh, const int32 SectionIndex)
{
    const FProcMeshSection* Section = Mesh.GetProcMeshSection(SectionIndex);
    if (!Section) return;
    TArray<FVector> Positions;
    Positions.Reserve(Section->ProcVertexBuffer.Num());
    for (const FProcMeshVertex& Vertex : Section->ProcVertexBuffer) Positions.Add(Vertex.Position);
    const TArray<FVector> NoNormals;
    const TArray<FVector2D> NoUVs;
    const TArray<FColor> NoColors;
    const TArray<FProcMeshTangent> NoTangents;
    // The mesh already holds everything else of the held pose.
    Mesh.UpdateMeshSection(SectionIndex, Positions, NoNormals, NoUVs, NoUVs, NoUVs, NoUVs, NoColors, NoTangents);
}

void URedFactionPoseUploadSubsystem::UpdatePickupShadows()
{
    const double Now = GetWorld()->GetRealTimeSeconds();
    if (Now < NextPickupShadowSeconds) return;
    NextPickupShadowSeconds = Now + PickupShadowIntervalSeconds;
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Player || !Player->IsLocalController()) return;
    const bool bAll = CVarPickupShadowsNearViewOnly.GetValueOnGameThread() == 0;
    FVector Eye;
    FRotator View;
    Player->GetPlayerViewPoint(Eye, View);
    int32 ChangesLeft = bAll ? MAX_int32 : PickupChangesPerInterval;
    for (TActorIterator<ARedFactionWeaponPickupActor> It(GetWorld()); It; ++It)
    {
        It->ForEachComponent<UProceduralMeshComponent>(false, [&](UProceduralMeshComponent* Mesh)
        {
            const double Distance = FVector::Dist(Eye, Mesh->Bounds.Origin);
            const bool bShadow = bAll || (Mesh->bVisibleInRayTracing
                ? Distance < PickupShadowReleaseCentimeters
                : Distance < PickupShadowCentimeters && IsWanted(*Mesh));
            if (bShadow == static_cast<bool>(Mesh->bVisibleInRayTracing) || ChangesLeft == 0) return;
            --ChangesLeft;
            Mesh->SetVisibleInRayTracing(bShadow);
        });
    }
}

void URedFactionPoseUploadSubsystem::Tick(const float DeltaTime)
{
    Super::Tick(DeltaTime);
    UpdatePickupShadows();
    // A body that has come to rest sends no further pose, so whatever comes
    // into view gets the one it was denied.
    for (auto It = Held.CreateIterator(); It; ++It)
    {
        UProceduralMeshComponent* Mesh = It.Key().Get();
        if (Mesh && !IsWanted(*Mesh)) continue;
        if (Mesh) for (const int32 SectionIndex : It.Value()) Send(*Mesh, SectionIndex);
        It.RemoveCurrent();
    }
}
