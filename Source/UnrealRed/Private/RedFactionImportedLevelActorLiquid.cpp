// Liquid rooms: pass-through surfaces and swimming for players (both
// pipelines), and Unreal-pipeline water and lava surfaces. The surface shape
// comes from the decoded liquid polygons the runtime geometry already builds;
// shading and swim tuning are not RF.exe reconstructions.
#include "RedFactionLevelMeshComponent.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionNativeGeometryScene.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PhysicsVolume.h"
#include "GameFramework/PlayerController.h"
#include "EngineUtils.h"
#include "GeomTools.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace
{
namespace RedFactionLiquidSurfacePrivate
{
    // Retail liquid texture density is not decoded; one repeat per four meters.
    constexpr float TextureTileCentimeters = 400.0f;
    constexpr int32 LavaLiquidType = 2;
    constexpr float SwimSpeed = 360.0f;
    // Enough to carry a player from the surface onto a low ledge.
    constexpr float LeapSpeed = 650.0f;

    bool IsOnSurface(const FRedFactionRoomGeometry& Room, const FVector& Point)
    {
        return Room.bLiquidRoom &&
            FMath::Abs(Point.Z - (Room.BoundsMin.Z + Room.LiquidDepth)) <= 1.0 &&
            Point.X >= Room.BoundsMin.X - 1.0 && Point.X <= Room.BoundsMax.X + 1.0 &&
            Point.Y >= Room.BoundsMin.Y - 1.0 && Point.Y <= Room.BoundsMax.Y + 1.0;
    }

    FVector ToLevel(const FVector3f& Raw)
    {
        return FVector(Raw.X, -Raw.Z, Raw.Y) * 100.0;
    }
}
}

bool ARedFactionImportedLevelActor::IsLiquidSurfaceSection(const int32 SectionIndex) const
{
    using namespace RedFactionLiquidSurfacePrivate;
    if (!ImportedMeshSections.IsValidIndex(SectionIndex)) return false;
    const TArray<FVector>& Positions = ImportedMeshSections[SectionIndex].Positions;
    return !Positions.IsEmpty() && !Positions.ContainsByPredicate([&](const FVector& Point)
    {
        return !ImportedLevel.Rooms.ContainsByPredicate(
            [&](const FRedFactionRoomGeometry& Room) { return IsOnSurface(Room, Point); });
    });
}

void ARedFactionImportedLevelActor::UpdateLiquidCollision()
{
    const uint64 Key = IsImportedRuntimeGeometryPublished()
        ? HashCombineFast(GetTypeHash(GetImportedRuntimeGeometryPublicationEpoch()),
            GetTypeHash(UnrealGeoTopologySnapshot.TopologyHash)) | 1ull
        : 0ull;
    if (Key != LiquidCollisionKey)
    {
        LiquidCollisionKey = Key;
        LiquidCollisionSections.Reset();
        if (LiquidCollisionComponent) LiquidCollisionComponent->ClearAllMeshSections();
        for (int32 Index = 0; Key != 0 && Index < ImportedMeshSections.Num(); ++Index)
        {
            const FProcMeshSection* Section = ProceduralMeshComponent->GetProcMeshSection(Index);
            if (Section && Section->bEnableCollision && IsLiquidSurfaceSection(Index))
            {
                LiquidCollisionSections.Add(Index);
            }
        }
    }

    // Also catches a level section that has since been rebuilt as solid.
    int32 Moved = INDEX_NONE;
    for (const int32 Index : LiquidCollisionSections)
    {
        FProcMeshSection* Section = ProceduralMeshComponent->GetProcMeshSection(Index);
        if (!Section || !Section->bEnableCollision) continue;
        if (!LiquidCollisionComponent)
        {
            LiquidCollisionComponent = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
            LiquidCollisionComponent->SetupAttachment(GetRootComponent());
            LiquidCollisionComponent->bUseComplexAsSimpleCollision = true;
            LiquidCollisionComponent->SetCollisionEnabled(ProceduralMeshComponent->GetCollisionEnabled());
            LiquidCollisionComponent->SetCollisionObjectType(ProceduralMeshComponent->GetCollisionObjectType());
            LiquidCollisionComponent->SetCollisionResponseToChannels(
                ProceduralMeshComponent->GetCollisionResponseToChannels());
            LiquidCollisionComponent->SetCanEverAffectNavigation(ProceduralMeshComponent->CanEverAffectNavigation());
            LiquidCollisionComponent->SetVisibility(false);
            LiquidCollisionComponent->RegisterComponent();
        }
        FProcMeshSection Copy = *Section;
        Copy.bSectionVisible = false;
        LiquidCollisionComponent->SetProcMeshSection(Index, Copy);
        Section->bEnableCollision = false;
        Moved = Index;
    }
    if (Moved != INDEX_NONE)
    {
        // Recook the level collision once for all the sections changed above.
        const FProcMeshSection Copy = *ProceduralMeshComponent->GetProcMeshSection(Moved);
        ProceduralMeshComponent->SetProcMeshSection(Moved, Copy);
    }
}

void ARedFactionImportedLevelActor::MoveImportedLiquid(const int64 RoomUid, const float Depth, const float Seconds)
{
    const int32 Index = ImportedLevel.Rooms.IndexOfByPredicate(
        [RoomUid](const FRedFactionRoomGeometry& Room) { return Room.RoomId == RoomUid && Room.bLiquidRoom; });
    if (Index == INDEX_NONE || !FMath::IsFinite(Depth) || !FMath::IsFinite(Seconds)) return;
    StopImportedLiquid(RoomUid);
    const FRedFactionRoomGeometry& Room = ImportedLevel.Rooms[Index];
    FImportedLiquidMove& Move = ImportedLiquidMoves.AddDefaulted_GetRef();
    Move.Generation = GetImportedLevelGeneration();
    Move.RoomIndex = Index;
    Move.From = Room.LiquidDepth;
    // The original leaves ten centimeters under the ceiling.
    Move.To = FMath::Clamp(Depth, 0.0f, FMath::Max(static_cast<float>(Room.BoundsMax.Z - Room.BoundsMin.Z) - 10.0f, 0.0f));
    Move.Seconds = FMath::Max(Seconds, 0.0f);
}

void ARedFactionImportedLevelActor::StopImportedLiquid(const int64 RoomUid)
{
    for (FImportedLiquidMove& Move : ImportedLiquidMoves)
    {
        if (!ImportedLevel.Rooms.IsValidIndex(Move.RoomIndex) || ImportedLevel.Rooms[Move.RoomIndex].RoomId != RoomUid) continue;
        Move.To = ImportedLevel.Rooms[Move.RoomIndex].LiquidDepth;
        Move.Seconds = 0.0f;
    }
    UpdateImportedLiquidMoves(0.0f);
}

void ARedFactionImportedLevelActor::UpdateImportedLiquidMoves(const float DeltaSeconds)
{
    if (MovedLiquidGeneration != GetImportedLevelGeneration())
    {
        MovedLiquidGeneration = GetImportedLevelGeneration();
        MovedLiquidDepths.Reset();
    }
    if (ImportedLiquidMoves.IsEmpty() || !IsImportedRuntimeGeometryPublished()) return;
    for (int32 Index = ImportedLiquidMoves.Num() - 1; Index >= 0; --Index)
    {
        FImportedLiquidMove& Move = ImportedLiquidMoves[Index];
        if (Move.Generation != GetImportedLevelGeneration() || !ImportedLevel.Rooms.IsValidIndex(Move.RoomIndex))
        {
            ImportedLiquidMoves.RemoveAt(Index);
            continue;
        }
        Move.Elapsed += DeltaSeconds;
        const bool bDone = Move.Elapsed >= Move.Seconds;
        FRedFactionRoomGeometry& Room = ImportedLevel.Rooms[Move.RoomIndex];
        Room.LiquidDepth = bDone ? Move.To : FMath::Lerp(Move.From, Move.To, Move.Elapsed / Move.Seconds);
        const double Surface = Room.BoundsMin.Z + Room.LiquidDepth;

        const int32 Drawn = UnrealLiquidRooms.Find(Move.RoomIndex);
        const FProcMeshSection* Section = UnrealLiquidMeshComponent && Drawn != INDEX_NONE
            ? UnrealLiquidMeshComponent->GetProcMeshSection(Drawn) : nullptr;
        if (Section)
        {
            FProcMeshSection Copy = *Section;
            Copy.SectionLocalBox.Init();
            for (FProcMeshVertex& Vertex : Copy.ProcVertexBuffer)
            {
                Vertex.Position.Z = Surface;
                Copy.SectionLocalBox += Vertex.Position;
            }
            UnrealLiquidMeshComponent->SetProcMeshSection(Drawn, Copy);
        }
        if (!bDone) continue;

        // The authored faces and what shots hit follow once it has settled.
        FRedFactionRoomGeometry Before = Room;
        Before.LiquidDepth = Move.From;
        const auto Lift = [&](UProceduralMeshComponent* Mesh, const int32 SectionIndex)
        {
            const FProcMeshSection* Old = Mesh ? Mesh->GetProcMeshSection(SectionIndex) : nullptr;
            if (!Old || Old->ProcVertexBuffer.IsEmpty()) return;
            FProcMeshSection Copy = *Old;
            for (FProcMeshVertex& Vertex : Copy.ProcVertexBuffer)
            {
                if (!RedFactionLiquidSurfacePrivate::IsOnSurface(Before, Vertex.Position)) continue;
                Vertex.Position.Z = Surface;
                Copy.SectionLocalBox += Vertex.Position;
            }
            Mesh->SetProcMeshSection(SectionIndex, Copy);
        };
        for (const int32 SectionIndex : LiquidCollisionSections)
        {
            if (!ImportedMeshSections.IsValidIndex(SectionIndex)) continue;
            bool bTouched = false;
            for (FVector& Point : ImportedMeshSections[SectionIndex].Positions)
            {
                if (!RedFactionLiquidSurfacePrivate::IsOnSurface(Before, Point)) continue;
                Point.Z = Surface;
                bTouched = true;
            }
            if (!bTouched) continue;
            Lift(ProceduralMeshComponent, SectionIndex);
            Lift(LiquidCollisionComponent, SectionIndex);
        }
        MovedLiquidDepths.Add(Room.RoomId, Room.LiquidDepth);
        ImportedLiquidMoves.RemoveAt(Index);
    }
}

void ARedFactionImportedLevelActor::UpdateLiquidSwimming()
{
    using namespace RedFactionLiquidSurfacePrivate;
    UWorld* World = GetWorld();
    if (!World || !IsImportedRuntimeGeometryPublished()) return;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
    {
        ARedFactionBrowserCharacter* Character =
            It->IsValid() ? Cast<ARedFactionBrowserCharacter>((*It)->GetPawn()) : nullptr;
        UCapsuleComponent* Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
        UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
        if (!Capsule || !Movement) continue;
        if (LiquidCollisionComponent)
        {
            Capsule->IgnoreComponentWhenMoving(LiquidCollisionComponent, true);
        }

        const bool bInWater = LiquidWaterVolume && Capsule->GetPhysicsVolume() == LiquidWaterVolume;
        const FVector Location = Character->GetActorLocation();
        const double Height = GetActorTransform().InverseTransformPosition(Location).Z;
        double Surface = 0.0;
        bool bLiquid = false;
        int32 Room = INDEX_NONE;
        if (!Character->IsCombatDead() && !Character->IsDeveloperNoClipEnabled() && Character->MaySwimNow() &&
            FindImportedGeometryRoom(Location, Room) && ImportedLevel.Rooms.IsValidIndex(Room) &&
            ImportedLevel.Rooms[Room].bLiquidRoom)
        {
            Surface = ImportedLevel.Rooms[Room].BoundsMin.Z + ImportedLevel.Rooms[Room].LiquidDepth;
            bLiquid = true;
        }
        const bool bAscend = Character->IsLocallyControlled() && Character->bSwimAscendHeld;
        const bool bLeap = bInWater && bLiquid && bAscend && Height > Surface - 35.0;
        const auto LeaveWater = [&]()
        {
            Capsule->SetShouldUpdatePhysicsVolume(true);
            Capsule->SetPhysicsVolume(World->GetDefaultPhysicsVolume(), true);
        };

        if (bInWater)
        {
            if (!bLiquid || Height > Surface + 5.0 || bLeap)
            {
                LeaveWater();
                if (bLeap) Movement->Velocity.Z = LeapSpeed;
                continue;
            }
        }
        else if (bLiquid && Height < Surface - 10.0 &&
            (Movement->IsMovingOnGround() || (Movement->IsFalling() && Movement->Velocity.Z <= 0.0)))
        {
            if (!LiquidWaterVolume)
            {
                FActorSpawnParameters Parameters;
                Parameters.Owner = this;
                Parameters.ObjectFlags |= RF_Transient;
                LiquidWaterVolume = World->SpawnActor<APhysicsVolume>(Parameters);
                if (!LiquidWaterVolume) continue;
                LiquidWaterVolume->bWaterVolume = true;
                LiquidWaterVolume->FluidFriction = 2.0f;
            }
            Movement->GetNavAgentPropertiesRef().bCanSwim = true;
            Movement->MaxSwimSpeed = SwimSpeed;
            Movement->BrakingDecelerationSwimming = 400.0f;
            Movement->Velocity.Z *= 0.25;
            Capsule->SetShouldUpdatePhysicsVolume(false);
            Capsule->SetPhysicsVolume(LiquidWaterVolume, true);
        }
        else
        {
            continue;
        }

        // Float just under the surface instead of bobbing out of it.
        if (!bAscend && Height > Surface - 20.0 && Movement->Velocity.Z > 0.0)
        {
            Movement->Velocity.Z = 0.0;
        }
        if (Character->IsLocallyControlled())
        {
            if (bAscend) Character->AddMovementInput(FVector::UpVector, 1.0f);
            if (Movement->bWantsToCrouch) Character->AddMovementInput(FVector::UpVector, -1.0f);
        }
    }
}

void ARedFactionImportedLevelActor::UpdateLiquidSounds()
{
    UWorld* World = GetWorld();
    if (!World || GetNetMode() == NM_DedicatedServer || !IsImportedRuntimeGeometryPublished() ||
        !ImportedLevel.Rooms.ContainsByPredicate([](const FRedFactionRoomGeometry& Room) { return Room.bLiquidRoom; })) return;
    // Height above the liquid of the room that holds the point; positive when dry.
    const auto Above = [this](const FVector& Point)
    {
        int32 Room = INDEX_NONE;
        if (!FindImportedGeometryRoom(Point, Room) || !ImportedLevel.Rooms.IsValidIndex(Room) ||
            !ImportedLevel.Rooms[Room].bLiquidRoom) return TNumericLimits<float>::Max();
        return static_cast<float>(GetActorTransform().InverseTransformPosition(Point).Z -
            ImportedLevel.Rooms[Room].BoundsMin.Z - ImportedLevel.Rooms[Room].LiquidDepth);
    };
    for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
    {
        if (It->IsCombatDead() || It->IsHidden() || !It->GetCapsuleComponent())
        {
            It->UpdateLiquidSounds(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
            continue;
        }
        const float HalfHeight = It->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const float Feet = Above(It->GetActorLocation() - FVector(0.0f, 0.0f, HalfHeight));
        float Eye = TNumericLimits<float>::Max();
        const auto* Player = Cast<APlayerController>(It->GetController());
        if (Player && Player->IsLocalController())
        {
            FVector View;
            FRotator Rotation;
            Player->GetPlayerViewPoint(View, Rotation);
            Eye = Above(View);
        }
        It->UpdateLiquidSounds(Feet, Eye);
    }
}

void ARedFactionImportedLevelActor::UpdateUnrealLiquidSurfaces()
{
    using namespace RedFactionLiquidSurfacePrivate;
    const bool bWanted = GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal &&
        GetNetMode() != NM_DedicatedServer && IsImportedRuntimeGeometryPublished();
    // Rebuild only for a new publication or a committed terrain change.
    const uint64 Key = bWanted
        ? HashCombineFast(GetTypeHash(GetImportedRuntimeGeometryPublicationEpoch()),
            GetTypeHash(UnrealGeoTopologySnapshot.TopologyHash)) | 1ull
        : 0ull;
    if (Key == UnrealLiquidSurfaceKey)
    {
        // A material refresh can recreate a level section as visible.
        for (const int32 Index : UnrealLiquidHiddenSections)
        {
            if (ProceduralMeshComponent->IsMeshSectionVisible(Index))
            {
                URedFactionLevelMeshComponent::SetSectionVisible(*ProceduralMeshComponent, Index, false);
            }
        }
        return;
    }
    UnrealLiquidSurfaceKey = Key;
    for (const int32 Index : UnrealLiquidHiddenSections)
    {
        URedFactionLevelMeshComponent::SetSectionVisible(*ProceduralMeshComponent, Index, true);
    }
    UnrealLiquidHiddenSections.Reset();
    if (UnrealLiquidMeshComponent) UnrealLiquidMeshComponent->ClearAllMeshSections();
    UnrealLiquidRooms.Reset();
    if (!bWanted || !ImportedLevel.Rooms.ContainsByPredicate(
            [](const FRedFactionRoomGeometry& Room) { return Room.bLiquidRoom; })) return;

    TSharedPtr<const FRedFactionNativeGeometryScene> Scene;
    if (!EnsureImportedRuntimeGeometry() || !RuntimeGeometry.CaptureNativeScene(Scene)) return;
    UMaterialInterface* Material = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/RedFaction/Materials/M_RFUnrealLiquid.M_RFUnrealLiquid"));
    if (!Material) return;

    struct FSection
    {
        TArray<FVector> Positions;
        TArray<FVector> Normals;
        TArray<int32> Indices;
    };
    TMap<int32, FSection> Sections;
    for (const int32 FaceIndex : Scene->GlobalFaces)
    {
        const FRedFactionNativeGeometryFace& Face = Scene->Faces[FaceIndex];
        if (!Face.bActive || !Face.bGeneratedLiquid || Face.Vertices.Num() < 3 ||
            !ImportedLevel.Rooms.IsValidIndex(Face.RoomIndex)) continue;
        // Liquid polygons are horizontal, so triangulate them in plan view.
        // Splitting against the walls can leave them concave.
        TArray<FVector2D> Ring;
        double Height = 0.0;
        for (const int32 Vertex : Face.Vertices)
        {
            const FVector Point = ToLevel(Scene->Vertices[Vertex]);
            Ring.Emplace(Point.X, Point.Y);
            Height = Point.Z;
        }
        const FRedFactionRoomGeometry& Wet = ImportedLevel.Rooms[Face.RoomIndex];
        if (MovedLiquidDepths.Contains(Wet.RoomId)) Height = Wet.BoundsMin.Z + Wet.LiquidDepth;
        TArray<FVector2D> Triangles;
        if (!FGeomTools2D::TriangulatePoly(Triangles, Ring)) continue;
        const FVector Normal(0.0, 0.0, Face.Normal.Y >= 0.0f ? 1.0 : -1.0);
        FSection& Section = Sections.FindOrAdd(Face.RoomIndex);
        for (int32 Corner = 0; Corner + 2 < Triangles.Num(); Corner += 3)
        {
            FVector A(Triangles[Corner], Height);
            FVector B(Triangles[Corner + 1], Height);
            FVector C(Triangles[Corner + 2], Height);
            // UE front faces satisfy (C-A)x(B-A) along the normal.
            if (FVector::DotProduct(FVector::CrossProduct(C - A, B - A), Normal) < 0.0) Swap(B, C);
            for (const FVector& Point : {A, B, C})
            {
                Section.Indices.Add(Section.Positions.Add(Point));
                Section.Normals.Add(Normal);
            }
        }
    }
    if (Sections.IsEmpty()) return;

    if (!UnrealLiquidMeshComponent)
    {
        UnrealLiquidMeshComponent = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        UnrealLiquidMeshComponent->SetupAttachment(GetRootComponent());
        UnrealLiquidMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        UnrealLiquidMeshComponent->SetCastShadow(false);
        UnrealLiquidMeshComponent->RegisterComponent();
    }

    int32 SectionIndex = 0;
    for (const TPair<int32, FSection>& Pair : Sections)
    {
        const FRedFactionRoomGeometry& Room = ImportedLevel.Rooms[Pair.Key];
        UnrealLiquidRooms.Add(Pair.Key);
        UnrealLiquidMeshComponent->CreateMeshSection_LinearColor(SectionIndex, Pair.Value.Positions,
            Pair.Value.Indices, Pair.Value.Normals, TArray<FVector2D>(), TArray<FLinearColor>(),
            TArray<FProcMeshTangent>(), false);
        UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Material, this);
        UTexture2D* Texture = nullptr;
        bool bHasAlpha = false;
        FString ResolvedName, Error;
        if (URedFactionImportLibrary::LoadVirtualAnimatedTexturePreview(
                this, Room.LiquidSurfaceTexture, Texture, bHasAlpha, ResolvedName, Error) ||
            URedFactionImportLibrary::LoadVirtualTexturePreview(
                this, Room.LiquidSurfaceTexture, Texture, bHasAlpha, ResolvedName, Error))
        {
            Instance->SetTextureParameterValue(TEXT("LiquidTexture"), Texture);
        }
        const FVector2D Scroll = Room.LiquidSurfaceTextureScroll.ContainsNaN()
            ? FVector2D::ZeroVector : Room.LiquidSurfaceTextureScroll;
        Instance->SetVectorParameterValue(TEXT("LiquidScroll"), FLinearColor(Scroll.X, Scroll.Y, 0.0f));
        Instance->SetScalarParameterValue(TEXT("LiquidTileSize"), TextureTileCentimeters);
        Instance->SetScalarParameterValue(TEXT("LiquidLava"), Room.LiquidType == LavaLiquidType ? 1.0f : 0.0f);
        UnrealLiquidMeshComponent->SetMaterial(SectionIndex++, Instance);
    }

    // The level mesh also carries each surface as opaque faces, some with the
    // USERBMAP placeholder. Hide sections made only of them.
    for (int32 Index = 0; Index < ImportedMeshSections.Num(); ++Index)
    {
        if (!ProceduralMeshComponent->GetProcMeshSection(Index) ||
            !ProceduralMeshComponent->IsMeshSectionVisible(Index) ||
            !IsLiquidSurfaceSection(Index)) continue;
        URedFactionLevelMeshComponent::SetSectionVisible(*ProceduralMeshComponent, Index, false);
        UnrealLiquidHiddenSections.Add(Index);
    }
}
