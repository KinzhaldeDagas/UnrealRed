#include "RedFactionMovingGeometryActor.h"
#include "RedFactionVisibilityQuery.h"
#include "RedFactionNativeGeometryScene.h"
#include "RedFactionNativeGeometryShapeSweep.h"
#include "RedFactionNativeGeometryWorldContacts.h"
#include "RedFactionNativeMovingSolidBirth.h"
#include "RedFactionNativeMissionImportLease.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"

#include "Components/SceneComponent.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWaveProcedural.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "Engine/World.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionImportLibrary.h"


namespace RedFactionMovingNativePickupPrivate
{
    //5198B0: exact original vertex-order sphere producer. The importer admits
    //finite binary32 coordinates; nonfinite/overflow has no supported host path.
    bool RebuildNativeSphere(const TArray<FVector3f>& Vertices, FVector3f& OutCenter, float& OutRadius)
    {
        if (Vertices.IsEmpty()) { OutCenter = FVector3f::ZeroVector; OutRadius = 0.0f; return true; }
        FVector3f Extreme[6] = {Vertices[0], Vertices[0], Vertices[0], Vertices[0], Vertices[0], Vertices[0]};
        const auto Squared = [](const FVector3f& V)
        { return static_cast<float>(static_cast<double>(V.X) * V.X + static_cast<double>(V.Y) * V.Y + static_cast<double>(V.Z) * V.Z); };
        for (int32 Index = 1; Index < Vertices.Num(); ++Index)
        {
            const auto& Point = Vertices[Index];
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                if (Extreme[Axis * 2][Axis] > Point[Axis]) Extreme[Axis * 2] = Point;
                if (Extreme[Axis * 2 + 1][Axis] < Point[Axis]) Extreme[Axis * 2 + 1] = Point;
            }
        }
        int32 Pair = 0;
        float Span = Squared(Extreme[1] - Extreme[0]);
        const float YSpan = Squared(Extreme[3] - Extreme[2]);
        const float ZSpan = Squared(Extreme[5] - Extreme[4]);
        if (Span < YSpan) { Pair = 2; Span = YSpan; }
        if (Span < ZSpan) Pair = 4; // Native's dead assignment to Span has no later read.
        FVector3f Center = (Extreme[Pair] + Extreme[Pair + 1]) * 0.5f;
        float RadiusSquared = Squared(Extreme[Pair + 1] - Center);
        float Radius = FMath::Sqrt(RadiusSquared);
        for (const auto& Point : Vertices)
        {
            const float DistanceSquared = Squared(Point - Center);
            if (RadiusSquared < DistanceSquared)
            {
                const float Distance = FMath::Sqrt(DistanceSquared);
                Radius = static_cast<float>((static_cast<double>(Radius) + Distance) / 2.0);
                RadiusSquared = static_cast<float>(static_cast<double>(Radius) * Radius);
                const float Gap = static_cast<float>(static_cast<double>(Distance) - Radius);
                for (int32 Axis = 0; Axis < 3; ++Axis)
                    Center[Axis] = static_cast<float>((static_cast<double>(Radius) * Center[Axis] +
                        static_cast<double>(Gap) * Point[Axis]) / Distance);
            }
        }
        if (Center.ContainsNaN() || !FMath::IsFinite(Radius)) return false;
        OutCenter = Center; OutRadius = Radius; return true;
    }

    bool NativeCommonRadius(const TArray<FVector3f>& Vertices, float& OutRadius)
    {
        FVector3f Center; float Radius = 0.0f;
        if (!RebuildNativeSphere(Vertices, Center, Radius)) return false;
        //48A2B0 setup+84 =40CFA0(solid+64) +solid+60.40CFA0's squared
        //sum/sqrt are binary32 stores before the final binary32 sum.
        const float Squared = static_cast<float>(static_cast<double>(Center.X) * Center.X +
            static_cast<double>(Center.Y) * Center.Y + static_cast<double>(Center.Z) * Center.Z);
        const float Length = FMath::Sqrt(Squared);
        OutRadius = static_cast<float>(static_cast<double>(Length) + Radius);
        return FMath::IsFinite(OutRadius) && OutRadius >= 0.0f;
    }

    void BuildCommonBounds(const FVector3f& Current, const FVector3f& Predicted,
        float Radius, FVector3f& OutMin, FVector3f& OutMax)
    {
        //48B500→rf_segment_bounds_build then483900/4838C0: float component min/max,
        //then scalar expansion.4BC330 startup has Current==Predicted.
        OutMin = Current.ComponentMin(Predicted) - FVector3f(Radius);
        OutMax = Current.ComponentMax(Predicted) + FVector3f(Radius);
    }

    FVector3f RawPoint(const FVector& LocalCM)
    {
        return FVector3f(static_cast<float>(LocalCM.X * 0.01),
            static_cast<float>(LocalCM.Z * 0.01), static_cast<float>(-LocalCM.Y * 0.01));
    }

    FVector3f RawDirection(const FVector& Value)
    {
        return FVector3f(static_cast<float>(Value.X), static_cast<float>(Value.Z), static_cast<float>(-Value.Y));
    }

    bool BuildScene(const FRedFactionMovingSolid& Source,
        TSharedPtr<const FRedFactionNativeGeometryScene>& OutScene, FString& OutError)
    {
        auto Scene = MakeShared<FRedFactionNativeGeometryScene>();
        for (const FVector& Vertex : Source.RawVertices)
        {
            const FVector3f Raw(Vertex);
            if (!FMath::IsFinite(Raw.X) || !FMath::IsFinite(Raw.Y) || !FMath::IsFinite(Raw.Z))
            { OutError = TEXT("Moving-solid native query vertices are unavailable."); return false; }
            Scene->Vertices.Add(Raw);
        }
        for (const auto& SourceFace : Source.Faces)
        {
            const int32 Index = Scene->Faces.AddDefaulted();
            auto& Face = Scene->Faces[Index];
            Face.Normal = FVector3f(SourceFace.RawPlane.X, SourceFace.RawPlane.Y, SourceFace.RawPlane.Z);
            Face.Distance = static_cast<float>(SourceFace.RawPlane.W);
            Face.Flags = static_cast<uint32>(SourceFace.Flags);
            Face.PortalValue = SourceFace.PortalValue;
            Face.Vertices = SourceFace.VertexIndices;
            Face.SourceFaceIndex = Index;
            if (!FinalizeRedFactionNativeGeometryFace(*Scene, Index))
            { OutError = TEXT("Moving-solid native query face rings/planes are unavailable."); return false; }
            Scene->GlobalFaces.Add(Index);
        }
        // Moving RFL solids retain a flat face list, not invented room records.
        OutScene = MoveTemp(Scene);
        OutError.Reset();
        return true;
    }

    bool ToSolidLocal(const FTransform& Pose, const FVector3f& Start,
        const FVector3f& End, FVector3f& OutStart, FVector3f& OutEnd)
    {
        if (Pose.ContainsNaN() || !Pose.GetScale3D().Equals(FVector::OneVector, 0.0)) return false;
        const FVector3f Position = RawPoint(Pose.GetLocation());
        // The mesh pose is an explicit current mover-frame adapter. RF axes
        // X/Y/Z correspond to UE X/Z/-Y; rows are local axes in level RF space.
        const FVector3f Rows[] = {RawDirection(Pose.TransformVectorNoScale(FVector(1,0,0))),
            RawDirection(Pose.TransformVectorNoScale(FVector(0,0,1))),
            RawDirection(Pose.TransformVectorNoScale(FVector(0,-1,0)))};
        const auto Rotate = [&Rows](const FVector3f& Value)
        {
            FVector3f Result;
            for (int32 Index = 0; Index < 3; ++Index)
                Result[Index] = static_cast<float>(static_cast<double>(Rows[Index].X) * Value.X +
                    static_cast<double>(Rows[Index].Y) * Value.Y + static_cast<double>(Rows[Index].Z) * Value.Z);
            return Result;
        };
        //52F8D0 stores world delta, relative vectors and each matrix result to
        //float at these stages. Do not inverse-transform a render triangle.
        const FVector3f Delta = End - Start;
        OutStart = Rotate(Start - Position);
        OutEnd = Rotate((Start + Delta) - Position);
        return !OutStart.ContainsNaN() && !OutEnd.ContainsNaN();
    }
}

bool ARedFactionMovingGeometryActor::QueryNativePickupSegmentObstruction(
    const FVector& Start, const FVector& End, const int64 ExpectedGeneration,
    bool& OutObstructed, FString& OutError) const
{
    OutObstructed = false;
    const FTransform Frame = GetActorTransform();
    const FVector Scale = Frame.GetScale3D();
    if (ExpectedGeneration <= 0 || LevelGeneration != ExpectedGeneration || IsActorBeingDestroyed() ||
        Frame.ContainsNaN() || Scale.X <= 0.0 || Scale.X != Scale.Y || Scale.X != Scale.Z ||
        Start.ContainsNaN() || End.ContainsNaN())
    { OutError = TEXT("The current native moving-solid query frame is unavailable."); return false; }
    const FVector3f RawStart = RedFactionMovingNativePickupPrivate::RawPoint(Frame.InverseTransformPosition(Start));
    const FVector3f RawEnd = RedFactionMovingNativePickupPrivate::RawPoint(Frame.InverseTransformPosition(End));
    if (RawStart.ContainsNaN() || RawEnd.ContainsNaN() || (RawEnd - RawStart).ContainsNaN())
    { OutError = TEXT("Native type9 query coordinates overflow the RF float domain."); return false; }
    return QueryNativeSegmentObstructionRF(RawStart, RawEnd, ExpectedGeneration, ESegmentQuery::Pickup,
        OutObstructed, OutError);
}

bool ARedFactionMovingGeometryActor::QueryNativeAISightSegmentObstructionRF(
    const FVector3f& RawStart, const FVector3f& RawEnd, const int64 ExpectedGeneration,
    bool& OutObstructed, FString& OutError) const
{
    return QueryNativeSegmentObstructionRF(RawStart, RawEnd, ExpectedGeneration, ESegmentQuery::Sight,
        OutObstructed, OutError);
}

bool ARedFactionMovingGeometryActor::IsNativeBirthCurrent(FString& OutError) const
{
    const auto Birth = NativeBirthCohort;
    const uint64 Revision = RuntimeRevision;
    if (!bNativeBirthRequired) { OutError.Reset(); return true; }
    const auto* Level = Birth ? Birth->Level.Get() : nullptr;
    const bool SourceCurrent = Level && Level->IsNativeMovingSolidBirthCurrent(*Birth, OutError);
    const UWorld* ActualWorld = GetWorld();
    //All provider/World calls precede the final original-source fences.
    if (!Birth || !SourceCurrent || !Birth->World.IsValid() || Birth->World->bIsTearingDown || ActualWorld != Birth->World.Get() ||
        RuntimeRevision != Revision || NativeBirthCohort.Get() != Birth.Get() ||
        !Birth->Install.IsValid() || !Birth->Level.IsValid() ||
        Level->GetImportedRuntimeGeometryPublicationEpoch() != Birth->Publication ||
        Level->CaptureNativeMissionImportLease().Get() != Birth->ImportLease.Get() ||
        Birth->SourceIdentity.SubsystemIdentity != reinterpret_cast<UPTRINT>(Birth->Install.Get()) ||
        Birth->SourceIdentity.Generation != Birth->Install->GetVirtualFileSourceGeneration())
    { OutError = TEXT("The moving-solid allocation cohort was retired or is unavailable."); return false; }
    return true;
}

bool ARedFactionMovingGeometryActor::CaptureNativeWorldContactFramesRF(
    const int64 ExpectedGeneration, TArray<FRedFactionNativeGeometryWorldContactMover>& OutFrames, FString& OutError) const
{
    const uint64 Revision = RuntimeRevision;
    if (!NativeBirthCohort && !Solids.IsEmpty())
    { OutError = TEXT("This legacy moving-solid owner has no native allocation-admission cohort."); return false; }
    TArray<FRedFactionNativeGeometryMoverSweepFrame> Shapes;
    if (!CaptureNativeShapeSweepFramesRF(ExpectedGeneration, Shapes, OutError)) return false;
    TArray<FRedFactionNativeGeometryWorldContactMover> Pending;
    for (const auto& Shape : Shapes)
    {
        FRedFactionNativeGeometryWorldContactMover Value;
        Value.Solid.Scene = Shape.Scene;
        Value.CurrentPosition228 = Shape.CurrentPosition; Value.Common72 = Shape.CommonRows;
        Value.bCurrentPoseKnown = true;
        Value.BoundsMinimum400 = Shape.BoundsMinimum; Value.BoundsMaximum412 = Shape.BoundsMaximum;
        Value.bBoundsKnown = true;
        Value.CommonFlags124 = Shape.CommonFlags; Value.CommonFlagsKnownMask = Shape.CommonFlagsKnownMask;
        Value.LinearVelocity324 = Shape.LinearVelocity; Value.bLinearVelocityKnown = Shape.bLinearVelocityKnown;
        Value.NativeHandle44 = Shape.NativeHandle; Value.bNativeHandleKnown = Shape.bNativeHandleKnown;
        //No native predicted240/remaining432 producer is represented here.
        //Authored/unchanged pose does not imply either field or its clock.
        Pending.Add(MoveTemp(Value));
    }
    if (!IsNativeBirthCurrent(OutError) || RuntimeRevision != Revision || LevelGeneration != ExpectedGeneration) return false;
    OutFrames = MoveTemp(Pending); OutError.Reset(); return true;
}

bool ARedFactionMovingGeometryActor::CaptureNativeShapeSweepFramesRF(
    const int64 ExpectedGeneration, TArray<FRedFactionNativeGeometryMoverSweepFrame>& OutFrames, FString& OutError) const
{
    const uint64 Revision = RuntimeRevision;
    if (!IsNativeBirthCurrent(OutError) || RuntimeRevision != Revision) return false;
    const FTransform Frame = GetActorTransform();
    const FVector Scale = Frame.GetScale3D();
    if (ExpectedGeneration <= 0 || ExpectedGeneration != LevelGeneration || IsActorBeingDestroyed() ||
        Frame.ContainsNaN() || Scale.X <= 0.0 || Scale.X != Scale.Y || Scale.X != Scale.Z)
    { OutError = TEXT("The native type9 shape-query cohort is unavailable."); return false; }
    TArray<FRedFactionNativeGeometryMoverSweepFrame> Pending;
    for (const auto& Solid : Solids)
    {
        if (!Solid.NativePickupScene || !Solid.bNativePickupBoundsReady || !IsValid(Solid.Mesh) ||
            !Solid.Mesh->IsRegistered() || Solid.Mesh->IsBeingDestroyed())
        { OutError = TEXT("A native type9 shape/pose provider is unavailable."); return false; }
        const FTransform Pose = Solid.Mesh->GetRelativeTransform();
        if (RuntimeRevision != Revision || LevelGeneration != ExpectedGeneration || IsActorBeingDestroyed() ||
            !GetActorTransform().Equals(Frame, 0.0) || !Pose.Equals(Solid.NativePickupPose, 0.0) ||
            Pose.ContainsNaN() || !Pose.GetScale3D().Equals(FVector::OneVector, 0.0))
        { OutError = TEXT("A type9 shape-query pose changed or is outside the rigid adapter domain."); return false; }
        FRedFactionNativeGeometryMoverSweepFrame Value;
        Value.Scene = Solid.NativePickupScene;
        Value.BoundsMinimum = Solid.NativePickupBoundsMinRF; Value.BoundsMaximum = Solid.NativePickupBoundsMaxRF;
        Value.CommonFlags = Solid.NativeCommonFlags124; Value.CommonFlagsKnownMask = Solid.NativeCommonFlags124KnownMask;
        //48A2B0 calls4B7E00(type9,flags0):40000 starts clear. Mission
        //inactive4000 and UE collision/hidden state are separate predicates.
        if (Solid.Contributors.IsEmpty() && Solid.NativeComposedPose.Equals(Solid.AuthoredPose, 0.0) && Solid.NativeAuthoredBasisRF.Num() == 9)
        {
            const auto& B = Solid.NativeAuthoredBasisRF;
            Value.CurrentPosition = Solid.NativeAuthoredPositionRF;
            Value.CommonRows.Right = {B[3], B[4], B[5]};
            Value.CommonRows.Up = {B[6], B[7], B[8]};
            Value.CommonRows.Forward = {B[0], B[1], B[2]};
            Value.bLinearVelocityKnown = true; //untouched initial4D7A00 zero
        }
        else
        {
            //Existing current mover-pose adapter remains explicit; never use
            //UE ComponentVelocity or cast an authored UID into handle44.
            Value.CurrentPosition = RedFactionMovingNativePickupPrivate::RawPoint(Pose.GetLocation());
            Value.CommonRows.Right = RedFactionMovingNativePickupPrivate::RawDirection(Pose.GetUnitAxis(EAxis::X));
            Value.CommonRows.Up = RedFactionMovingNativePickupPrivate::RawDirection(Pose.GetUnitAxis(EAxis::Z));
            Value.CommonRows.Forward = -RedFactionMovingNativePickupPrivate::RawDirection(Pose.GetUnitAxis(EAxis::Y));
        }
        Pending.Add(MoveTemp(Value));
    }
    if (!IsNativeBirthCurrent(OutError) || RuntimeRevision != Revision || LevelGeneration != ExpectedGeneration || IsActorBeingDestroyed() ||
        !GetActorTransform().Equals(Frame, 0.0))
    { OutError = TEXT("The native type9 shape-query cohort changed before publication."); return false; }
    OutFrames = MoveTemp(Pending); OutError.Reset(); return true;
}

bool ARedFactionMovingGeometryActor::QueryNativeMode12CoverRF(
    const FVector3f& Start, const FVector3f& End, int64 Generation, bool& Blocked, FString& Error, uint32 Mask) const
{
    return QueryNativeSegmentObstructionRF(Start, End, Generation, ESegmentQuery::Cover, Blocked, Error, Mask);
}

bool ARedFactionMovingGeometryActor::QueryNativeSegmentObstructionRF(
    const FVector3f& RawStart, const FVector3f& RawEnd, const int64 ExpectedGeneration,
    const ESegmentQuery Query, bool& OutObstructed, FString& OutError, uint32 Mask) const
{
    OutObstructed = false;
    const uint64 Revision = RuntimeRevision;
    const FTransform Frame = GetActorTransform();
    const FVector Scale = Frame.GetScale3D();
    if (ExpectedGeneration <= 0 || LevelGeneration != ExpectedGeneration || IsActorBeingDestroyed() ||
        Frame.ContainsNaN() || Scale.X <= 0.0 || Scale.X != Scale.Y || Scale.X != Scale.Z ||
        RawStart.ContainsNaN() || RawEnd.ContainsNaN() || (RawEnd - RawStart).ContainsNaN())
    { OutError = TEXT("The current native moving-solid query frame/points are unavailable."); return false; }
    for (const auto& Solid : Solids)
    {
        //4D0220 does not filter common-inactive/collision-disabled solids.
        if (!Solid.NativePickupScene.IsValid() || !Solid.bNativePickupBoundsReady || !IsValid(Solid.Mesh) ||
            !Solid.Mesh->IsRegistered() || Solid.Mesh->IsBeingDestroyed())
        { OutError = Solid.NativePickupError.IsEmpty() ? TEXT("A native type9 solid provider is unavailable.") : Solid.NativePickupError; return false; }
        const auto Scene = Solid.NativePickupScene;
        const FTransform Pose = Solid.Mesh->GetRelativeTransform();
        if (RuntimeRevision != Revision || LevelGeneration != ExpectedGeneration || IsActorBeingDestroyed() ||
            !GetActorTransform().Equals(Frame, 0.0))
        { OutError = TEXT("The native type9 query source changed before traversal."); return false; }
        if (!Pose.Equals(Solid.NativePickupPose, 0.0))
        { OutError = TEXT("Native type9 bounds do not belong to the current pose provider."); return false; }
        //4D0220 tests retained common+190/+19C before local-space sweep.
        if (!DoesRedFactionNativeGeometrySegmentTouchBounds(Solid.NativePickupBoundsMinRF,
            Solid.NativePickupBoundsMaxRF, RawStart, RawEnd)) continue;
        FVector3f LocalStart, LocalEnd;
        if (!RedFactionMovingNativePickupPrivate::ToSolidLocal(Pose, RawStart, RawEnd, LocalStart, LocalEnd))
        { OutError = TEXT("A native type9 solid has an unsupported current rigid pose."); return false; }
        bool bHit = false;
        if (Query == ESegmentQuery::Cover)
        {
            if (!QueryRedFactionMode12Cover(Scene, LocalStart, LocalEnd, bHit, OutError, Mask)) return false;
        }
        else bHit = Query == ESegmentQuery::Sight ?
            IsRedFactionNativeGeometrySightSegmentObstructed(*Scene, LocalStart, LocalEnd) :
            IsRedFactionNativeGeometryPickupSegmentObstructed(*Scene, LocalStart, LocalEnd);
        if (RuntimeRevision != Revision || LevelGeneration != ExpectedGeneration || IsActorBeingDestroyed() ||
            !GetActorTransform().Equals(Frame, 0.0) || !IsValid(Solid.Mesh) ||
            !Solid.Mesh->GetRelativeTransform().Equals(Pose, 0.0))
        { OutError = TEXT("The native type9 query source changed during traversal."); return false; }
        if (bHit) { OutObstructed = true; OutError.Reset(); return true; }
    }
    OutError.Reset();
    return true;
}

bool ARedFactionMovingGeometryActor::IsVisibilitySegmentObstructed(const FVector& Start, const FVector& End) const
{
    for (const auto& Solid : Solids)
        if (IsValid(Solid.Mesh) && IsRedFactionVisibilitySegmentObstructed(
            Solid.Sections, Solid.Mesh->GetComponentTransform(), Start, End)) return true;
    return false;
}

void ARedFactionMovingGeometryActor::SetSolidMissionInactive(const int64 Uid, const bool bInactive)
{
    const int32* Index = SolidIndexByUid.Find(Uid);
    if (!Index) return;
    auto& Solid = Solids[*Index];
    if (!IsValid(Solid.Mesh)) return;
    if (bInactive && !Solid.bMissionInactive) Solid.ActiveCollisionMode = uint8(Solid.Mesh->GetCollisionEnabled());
    if (bInactive || Solid.bMissionInactive)
        Solid.Mesh->SetCollisionEnabled(bInactive ? ECollisionEnabled::NoCollision : ECollisionEnabled::Type(Solid.ActiveCollisionMode));
    Solid.bMissionInactive = bInactive;
    Solid.Mesh->SetHiddenInGame(bInactive);
}

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionMovingGeometry, Log, All);

namespace
{
    void DestroySolids(AActor* Owner, TArray<FRedFactionMovingSolidRuntime>& Solids)
    {
        for (auto& Solid : Solids)
        {
            if (Solid.Mesh)
            {
                Solid.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Solid.Mesh->ClearAllMeshSections();
                Solid.Mesh->EmptyOverrideMaterials();
                Owner->RemoveInstanceComponent(Solid.Mesh);
                Solid.Mesh->DestroyComponent();
            }
        }
        Solids.Empty();
    }
}

ARedFactionMovingGeometryActor::ARedFactionMovingGeometryActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
    PrimaryActorTick.EndTickGroup = TG_PrePhysics;
    // Geometry is deterministically imported per peer. Runtime mover replication
    // is not implemented; activation below is deliberately standalone-only.
    bReplicates = false;
    auto* Root = CreateDefaultSubobject<USceneComponent>(TEXT("MovingGeometryRoot"));
    Root->SetMobility(EComponentMobility::Movable);
    SetRootComponent(Root);
}

bool ARedFactionMovingGeometryActor::IsShieldedFromCompatibilityLights(
    const TArray<FRedFactionMeshSection>& Sections, const ERedFactionGraphicsPipeline Pipeline)
{
    return Pipeline == ERedFactionGraphicsPipeline::Original &&
        Sections.ContainsByPredicate([](const FRedFactionMeshSection& Section)
        {
            return Section.SourceLightmapTexture != nullptr ||
                (Section.Positions.Num() > 0 && Section.VertexColors.Num() == Section.Positions.Num());
        });
}

static void ApplySolidLightingChannels(FRedFactionMovingSolidRuntime& Solid, const ERedFactionGraphicsPipeline Pipeline)
{
    // Same dedicated channel as the walls in SetOriginalWorldLightOverlayOwnership.
    const bool bShielded = ARedFactionMovingGeometryActor::IsShieldedFromCompatibilityLights(Solid.Sections, Pipeline);
    if (Solid.Mesh) Solid.Mesh->SetLightingChannels(!bShielded, bShielded, false);
}

bool ARedFactionMovingGeometryActor::Initialize(const FRedFactionLevelGeometry& Level,
    bool bCreateCollision, ERedFactionGraphicsPipeline Pipeline, FString& OutError, bool bDeferStartupBinding,
    const TSharedPtr<const FRedFactionNativeMovingSolidBirthCohort>& NativeBirth,
    const TFunction<bool()>& IsCurrent)
{
    //Own every source array before the first callback-capable World/material
    //provider. The original Level may be replaced during nested construction.
    const FRedFactionLevelGeometry SourceLevel = Level;
    const auto Birth = NativeBirth;
    if (InitializationSequence >= MAX_uint64 - 1)
    { OutError = TEXT("The moving-solid initialization operation domain is exhausted."); return false; }
    uint64 ExpectedSequence = ++InitializationSequence;
    const TWeakObjectPtr<UWorld> World = GetWorld();
    const bool NativeRequired = Pipeline == ERedFactionGraphicsPipeline::Original;
    const auto Current = [&]()
    {
        const bool ExternalCurrent = !IsCurrent || IsCurrent();
        const UWorld* ActualWorld = GetWorld();
        return ExternalCurrent && World.IsValid() && !World->bIsTearingDown && ActualWorld == World.Get() &&
            !IsActorBeingDestroyed() && InitializationSequence == ExpectedSequence &&
            (!Birth || (Birth->World.Get() == ActualWorld && Birth->Level.IsValid() &&
                Birth->Level->GetImportedRuntimeGeometryPublicationEpoch() == Birth->Publication &&
                Birth->Level->CaptureNativeMissionImportLease().Get() == Birth->ImportLease.Get() &&
                Birth->Install.IsValid() && Birth->ImportLease &&
                Birth->SourceIdentity.SubsystemIdentity == reinterpret_cast<UPTRINT>(Birth->Install.Get()) &&
                Birth->SourceIdentity.Generation == Birth->Install->GetVirtualFileSourceGeneration()));
    };
    if (!Current() || (NativeRequired && (!Birth || !Birth->Level.IsValid() ||
        !Birth->Level->IsNativeMovingSolidBirthCurrent(*Birth, OutError) || !Current() ||
        Birth->Rows.Num() != SourceLevel.MovingSolids.Num())))
    { OutError = TEXT("Moving geometry requires its original native constructor allocation cohort."); return false; }
    TArray<FRedFactionMoverRuntime> NewMovers;
    TMap<int64, int32> NewMoverIndices, NewSolidIndices;
    TArray<FRedFactionMovingSolidRuntime> NewSolids;
    const auto Fail = [&]() { DestroySolids(this, NewSolids); return false; };
    for (const auto& Group : SourceLevel.MovingGroups)
    {
        // RF's constructor returns no common owner for a group without keys.
        if (Group.Keys.IsEmpty()) continue;
        const int64 Uid = Group.GetMoverUid();
        if (NewMoverIndices.Contains(Uid))
        {
            OutError = FString::Printf(TEXT("Duplicate mover uid=%lld."), Uid); return Fail();
        }
        auto& Mover = NewMovers.AddDefaulted_GetRef();
        if (!Mover.Initialize(Group, OutError)) return Fail();
        NewMoverIndices.Add(Uid, NewMovers.Num() - 1);
    }
    for (int32 SourceIndex = 0; SourceIndex < SourceLevel.MovingSolids.Num(); ++SourceIndex)
    {
        const auto& Source = SourceLevel.MovingSolids[SourceIndex];
        const FRedFactionNativeMovingSolidBirthRow* BirthRow = nullptr;
        if (NativeRequired)
        {
            BirthRow = &Birth->Rows[SourceIndex];
            const FVector3f RawPoint(Source.RawPosition);
            if (BirthRow->SourceOrdinal != SourceIndex || BirthRow->SourceUid != Source.ObjectUid ||
                !BirthRow->bRoomKnown || FMemory::Memcmp(&BirthRow->InitialPositionRF, &RawPoint, sizeof(RawPoint)) != 0 ||
                BirthRow->InitialBasisRF.Num() != Source.RawBasis.Num() ||
                (Source.RawBasis.Num() && FMemory::Memcmp(BirthRow->InitialBasisRF.GetData(), Source.RawBasis.GetData(),
                    Source.RawBasis.Num() * sizeof(float)) != 0))
            { OutError = TEXT("A type9 birth receipt does not match its original source row."); return Fail(); }
            if (BirthRow->bNativeRejected)
            {
                if (BirthRow->RoomIndex != INDEX_NONE)
                { OutError = TEXT("An inconsistent native type9 rejection receipt cannot be consumed."); return Fail(); }
                continue; //No solid/model/component/UID-map allocation for nativeNULL.
            }
            if (BirthRow->RoomIndex == INDEX_NONE)
            { OutError = TEXT("Type9 cannot admit a NULL initial room."); return Fail(); }
        }
        if (NewSolidIndices.Contains(Source.ObjectUid) || NewMoverIndices.Contains(Source.ObjectUid))
        {
            OutError = FString::Printf(TEXT("Ambiguous moving-solid uid=%lld."), Source.ObjectUid); return Fail();
        }
        auto& Solid = NewSolids.AddDefaulted_GetRef(); Solid.Uid = Source.ObjectUid;
        Solid.NativeAuthoredBasisRF = Source.RawBasis;
        Solid.NativeAuthoredPositionRF = FVector3f(Source.RawPosition);
        if (BirthRow) { Solid.NativeInitialRoom = BirthRow->RoomIndex; Solid.bNativeInitialRoomKnown = true; }
        // Keep query admission independent of the visual importer/hidden state.
        RedFactionMovingNativePickupPrivate::BuildScene(Source, Solid.NativePickupScene, Solid.NativePickupError);
        if (!URedFactionImportLibrary::ExtractMeshSectionsFromMovingSolid(Source, SourceLevel, Solid.Sections, Solid.AuthoredPose, OutError)) return Fail();
        // RF 0x512C50 consumes complete local face rings and tests raw local
        // plane Y before transforming survivors. Preserve that source contract.
        auto& Topology = Solid.ShadowReceiverTopology;
        for (const FVector& Raw : Source.RawVertices)
        {
            auto& Vertex = Topology.Vertices.AddDefaulted_GetRef();
            Vertex.Position = FVector(Raw.X, -Raw.Z, Raw.Y) * 100.0;
        }
        for (const auto& Face : Source.Faces)
        {
            const int32 PolygonIndex = Topology.Polygons.Num();
            auto& Polygon = Topology.Polygons.AddDefaulted_GetRef();
            Polygon.FirstHalfEdgeIndex = Topology.HalfEdges.Num();
            Polygon.HalfEdgeCount = Face.VertexIndices.Num();
            Polygon.RfPlaneNormalY = float(Face.RawPlane.Y);
            Polygon.Normal = FVector(Face.RawPlane.X, -Face.RawPlane.Z, Face.RawPlane.Y).GetSafeNormal();
            Polygon.PortalValue = Face.PortalValue;
            Polygon.RfFaceFlags = Face.Flags;
            for (int32 Corner = 0; Corner < Face.VertexIndices.Num(); ++Corner)
            {
                auto& Edge = Topology.HalfEdges.AddDefaulted_GetRef();
                Edge.OriginVertexIndex = Face.VertexIndices[Corner];
                Edge.NextHalfEdgeIndex = Polygon.FirstHalfEdgeIndex + (Corner + 1) % Face.VertexIndices.Num();
                Edge.PolygonIndex = PolygonIndex;
                Polygon.Bounds += Topology.Vertices[Edge.OriginVertexIndex].Position;
            }
        }
        NewSolidIndices.Add(Solid.Uid, NewSolids.Num() - 1);
    }
    // RF appends movers in source order, then visits solid links before common
    // links (0x48B500). A common link may also resolve to a type-9 solid.
    // Missing/wrong-type solid links are discarded by RF 0x48AC40.
    for (int32 Index = 0; Index < NewMovers.Num(); ++Index)
    {
        const auto& Group = NewMovers[Index].GetSource();
        for (const auto* Links : {&Group.LinkedObjectUids1, &Group.LinkedObjectUids0})
            for (int64 Uid : *Links)
                if (const int32* SolidIndex = NewSolidIndices.Find(Uid)) NewSolids[*SolidIndex].Contributors.Add(Index);
    }
    if (!bDeferStartupBinding)
        for (auto& Mover : NewMovers)
            for (int64 Uid : Mover.GetSource().LinkedObjectUids1)
                if (NewSolidIndices.Contains(Uid)) Mover.ApplyNewLevelSolidBinding();
    // Stage every pose and mesh before replacing the previous live scene.
    for (auto& Solid : NewSolids)
    {
        TArray<const FRedFactionMoverRuntime*> Contributors;
        if (!bDeferStartupBinding)
            for (int32 Index : Solid.Contributors) Contributors.Add(&NewMovers[Index]);
        FTransform Pose;
        if (!FRedFactionMoverRuntime::ComposeChildPose(Solid.AuthoredPose, Contributors, Pose, OutError)) return Fail();
        Solid.Mesh = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        AddInstanceComponent(Solid.Mesh);
        Solid.Mesh->SetupAttachment(GetRootComponent());
        Solid.Mesh->bUseAsyncCooking = false;
        Solid.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Solid.Mesh->SetGenerateOverlapEvents(false);
        Solid.Mesh->SetCanEverAffectNavigation(false);
        if (!Solid.Sections.IsEmpty() && !URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this, Solid.Mesh, Solid.Sections, bCreateCollision, OutError, Pipeline, Current)) return Fail();
        if (!Current()) { OutError = TEXT("The moving-solid render preparation was superseded."); return Fail(); }
        ApplySolidLightingChannels(Solid, Pipeline);
        Solid.Mesh->SetMobility(EComponentMobility::Movable);
        Solid.Mesh->SetRelativeTransform(Pose);
        Solid.NativeComposedPose = Pose;
        Solid.NativePickupPose = Solid.Mesh->GetRelativeTransform();
        //519E60 leaves the empty-source sphere untouched. Its constructor's
        //empty metadata owner is not represented; do not invent zero bounds.
        if (Solid.NativePickupScene.IsValid() && !Solid.NativePickupScene->Vertices.IsEmpty() &&
            RedFactionMovingNativePickupPrivate::NativeCommonRadius(
                Solid.NativePickupScene->Vertices, Solid.NativePickupCommonRadiusRF))
        {
            const FVector3f Point = RedFactionMovingNativePickupPrivate::RawPoint(Pose.GetLocation());
            RedFactionMovingNativePickupPrivate::BuildCommonBounds(Point, Point,
                Solid.NativePickupCommonRadiusRF, Solid.NativePickupBoundsMinRF, Solid.NativePickupBoundsMaxRF);
            Solid.bNativePickupBoundsReady = !Solid.NativePickupBoundsMinRF.ContainsNaN() &&
                !Solid.NativePickupBoundsMaxRF.ContainsNaN();
        }
        if (!Solid.bNativePickupBoundsReady && Solid.NativePickupError.IsEmpty())
            Solid.NativePickupError = TEXT("Native type9 source radius/bounds are unavailable.");
    }
    for (auto& Solid : NewSolids)
    {
        Solid.Mesh->RegisterComponent();
        if (!Current()) { OutError = TEXT("The moving-solid registration was superseded."); return Fail(); }
    }
    const uint64 BeforeClear = ExpectedSequence;
    ClearRuntime();
    if (InitializationSequence != BeforeClear + 1 || (IsCurrent && !IsCurrent()))
    { OutError = TEXT("The moving-solid replacement was superseded during old-owner cleanup."); return Fail(); }
    ExpectedSequence = BeforeClear + 1;
    if (!Current()) return Fail();
    Movers = MoveTemp(NewMovers); Solids = MoveTemp(NewSolids);
    NativeBirthCohort = Birth;
    bNativeBirthRequired = NativeRequired;
    bChildrenBound = !bDeferStartupBinding;
    SoundMinimumDistance = SourceLevel.LogicalFileName.Equals(TEXT("L14S2.rfl"), ESearchCase::IgnoreCase) ? 10.0f : 5.0f;
    MoverIndexByUid = MoveTemp(NewMoverIndices); SolidIndexByUid = MoveTemp(NewSolidIndices);
    if (bChildrenBound) for (const auto& Mover : Movers)
    {
        TArray<FRedFactionMoverEffect> Initial; Mover.AppendInitialEffects(Initial);
        for (const auto& Effect : Initial) PickupEnabledByUid.Add(Effect.Uid, false);
    }
    if (!Current()) { OutError = TEXT("The moving-solid owner changed after publication."); return false; }
    OutError.Reset(); return true;
}

void ARedFactionMovingGeometryActor::ClearRuntime()
{
    //Revoke every live logical view before component/audio callbacks. Nested
    //initialization may publish a new owner; cleanup touches only owned copies.
    if (InitializationSequence != MAX_uint64) ++InitializationSequence;
    ++RuntimeRevision;
    NativeBirthCohort.Reset(); bNativeBirthRequired = false;
    auto RetiringSolids = MoveTemp(Solids);
    auto RetiringVoices = MoveTemp(AudioVoices);
    Solids.Reset(); AudioVoices.Reset();
    OnEffect.Unbind(); QueryOccupancy.Unbind(); PickupEnabledByUid.Empty();
    LevelGeneration = 0; MotionTimeSeconds = 0; bImportedWorldPaused = false; bChildrenBound = true;
    PendingEffects.Empty(); TriggerOccupancy.Empty();
    Movers.Empty(); MoverIndexByUid.Empty(); SolidIndexByUid.Empty();
    SetActorTickEnabled(false);
    for (auto& Voice : RetiringVoices)
        if (Voice.Component) { Voice.Component->Stop(); Voice.Component->DestroyComponent(); }
    DestroySolids(this, RetiringSolids);
}

void ARedFactionMovingGeometryActor::GatherOriginalShadowReceivers(
    TArray<FRedFactionShadowReceiverView>& OutReceivers) const
{
    OutReceivers.Reset();
    if (LevelGeneration <= 0 || IsActorBeingDestroyed()) return;
    for (const auto& Solid : Solids)
    {
        if (!IsValid(Solid.Mesh) || !Solid.Mesh->IsRegistered() ||
            Solid.Mesh->IsBeingDestroyed() || Solid.ShadowReceiverTopology.Polygons.IsEmpty()) continue;
        // The native shadow loop has no collision/common-inactive admission.
        auto& Receiver = OutReceivers.AddDefaulted_GetRef();
        Receiver.State.Component = Solid.Mesh;
        Receiver.State.WorldTransform = Solid.Mesh->GetComponentTransform();
        Receiver.Topology = &Solid.ShadowReceiverTopology;
    }
}

void ARedFactionMovingGeometryActor::BindLevelGeneration(int64 Generation)
{
    if (Generation <= 0 || LevelGeneration == Generation) return;
    // Rebinding an already live scene to another generation cannot legitimize
    // stale state. A new generation must first pass Initialize.
    if (LevelGeneration != 0) return;
    LevelGeneration = Generation;
    if (bChildrenBound) for (const auto& Mover : Movers)
    {
        TArray<FRedFactionMoverEffect> Effects; Mover.AppendInitialEffects(Effects);
        AppendEffects(Mover.GetSource().GetMoverUid(), Effects);
    }
    SetActorTickEnabled(bChildrenBound && GetNetMode() == NM_Standalone && !Movers.IsEmpty());
    DispatchPendingEffects();
}

bool ARedFactionMovingGeometryActor::CompleteStartupBinding(int64 Generation, FString& OutError)
{
    if (Generation <= 0 || Generation != LevelGeneration) return false;
    if (bChildrenBound) { OutError.Reset(); return true; }
    const uint64 Revision = RuntimeRevision;
    for (auto& Mover : Movers)
        for (int64 Uid : Mover.GetSource().LinkedObjectUids1)
            if (SolidIndexByUid.Contains(Uid)) Mover.ApplyNewLevelSolidBinding();
    bChildrenBound = true;
    if (!ApplyPoses(0, OutError)) return false;
    for (const auto& Mover : Movers)
    {
        TArray<FRedFactionMoverEffect> Effects; Mover.AppendInitialEffects(Effects);
        AppendEffects(Mover.GetSource().GetMoverUid(), Effects);
    }
    DispatchPendingEffects();
    if (RuntimeRevision != Revision || IsActorBeingDestroyed()) return false;
    SetActorTickEnabled(GetNetMode() == NM_Standalone && !Movers.IsEmpty());
    return true;
}

void ARedFactionMovingGeometryActor::SetImportedWorldPaused(bool bPaused)
{
    bImportedWorldPaused = bPaused;
    for (auto& Voice : AudioVoices) if (Voice.Component) Voice.Component->SetPaused(bPaused);
    if (bPaused) ZeroVelocities();
}

bool ARedFactionMovingGeometryActor::ActivateMover(int64 Uid, int64 TriggerUid, int64 ExpectedGeneration)
{
    const int32* Index = MoverIndexByUid.Find(Uid);
    if (LevelGeneration <= 0 || ExpectedGeneration != LevelGeneration || GetNetMode() != NM_Standalone || !Index) return false;
    TArray<FRedFactionMoverEffect> Effects;
    const bool bActivated = Movers[*Index].Activate(TriggerUid, Effects);
    AppendEffects(Uid, Effects); DispatchPendingEffects(); return bActivated;
}

bool ARedFactionMovingGeometryActor::SetTriggerOccupancy(int64 Uid, bool bEndpointOccupied, bool bClosingOccupied, int64 ExpectedGeneration)
{
    if (LevelGeneration <= 0 || ExpectedGeneration != LevelGeneration || Uid == -1) return false;
    TriggerOccupancy.Add(Uid, {bEndpointOccupied, bClosingOccupied}); return true;
}

bool ARedFactionMovingGeometryActor::StopMover(int64 Uid, int64 ExpectedGeneration)
{
    if (LevelGeneration <= 0 || LevelGeneration != ExpectedGeneration || GetNetMode() != NM_Standalone) return false;
    const int32* Index = MoverIndexByUid.Find(Uid);
    return Index && Movers[*Index].Stop();
}

bool ARedFactionMovingGeometryActor::ReverseMoverForEvent(int64 Uid, bool bReverseForwardDirection, int64 ExpectedGeneration)
{
    if (LevelGeneration <= 0 || LevelGeneration != ExpectedGeneration || GetNetMode() != NM_Standalone) return false;
    const int32* Index = MoverIndexByUid.Find(Uid);
    return Index && Movers[*Index].ReverseForEvent(bReverseForwardDirection);
}

bool ARedFactionMovingGeometryActor::SetMoverPausedForEvent(int64 Uid, bool bPaused, int64 ExpectedGeneration)
{
    if (LevelGeneration <= 0 || LevelGeneration != ExpectedGeneration || GetNetMode() != NM_Standalone) return false;
    const int32* Index = MoverIndexByUid.Find(Uid);
    return Index && Movers[*Index].SetPausedForEvent(bPaused);
}

bool ARedFactionMovingGeometryActor::ModifyMoverTravelTimesForEvent(int64 Uid, bool bIncrease, float Percent, int64 ExpectedGeneration)
{
    if (LevelGeneration <= 0 || LevelGeneration != ExpectedGeneration || GetNetMode() != NM_Standalone) return false;
    const int32* Index = MoverIndexByUid.Find(Uid);
    return Index && Movers[*Index].ModifyTravelTimesForEvent(bIncrease, Percent);
}

void ARedFactionMovingGeometryActor::AppendEffects(int64 Uid, const TArray<FRedFactionMoverEffect>& Effects)
{
    for (const auto& Effect : Effects)
    {
        PendingEffects.Add({Uid, Effect});
    }
}

bool ARedFactionMovingGeometryActor::IsLinkedPickupEnabled(int64 Uid) const
{
    const bool* Enabled = PickupEnabledByUid.Find(Uid); return !Enabled || *Enabled;
}

bool ARedFactionMovingGeometryActor::TryReadLinkedPickupEnabled(int64 Uid, bool& OutEnabled) const
{
    const bool* Enabled = PickupEnabledByUid.Find(Uid);
    if (!Enabled) return false;
    OutEnabled = *Enabled;
    return true;
}

void ARedFactionMovingGeometryActor::DispatchPendingEffects()
{
    if (!OnEffect.IsBound() || bDispatchingEffects || LevelGeneration <= 0) return;
    TGuardValue<bool> DispatchGuard(bDispatchingEffects, true);
    const uint64 Revision = RuntimeRevision;
    const int64 Generation = LevelGeneration;
    // Nested activation appends behind the current effect. Bound callback may
    // rebuild/destroy this host; never retain an array reference across it.
    for (int32 Count = 0; Count < 256 && !PendingEffects.IsEmpty(); ++Count)
    {
        const FRedFactionOwnedMoverEffect Effect = PendingEffects[0];
        PendingEffects.RemoveAt(0, 1, EAllowShrinking::No);
        if (Effect.Effect.Kind == ERedFactionMoverEffect::SetLinkedPickupEnabled)
            PickupEnabledByUid.Add(Effect.Effect.Uid, Effect.Effect.bForward);
        OnEffect.ExecuteIfBound(Generation, Effect.MoverUid, Effect.Effect);
        if (RuntimeRevision != Revision || LevelGeneration != Generation || IsActorBeingDestroyed() || !OnEffect.IsBound()) return;
    }
}

bool ARedFactionMovingGeometryActor::TakePendingEffects(int64 ExpectedGeneration, TArray<FRedFactionOwnedMoverEffect>& OutEffects)
{
    OutEffects.Reset();
    if (LevelGeneration <= 0 || ExpectedGeneration != LevelGeneration) return false;
    OutEffects = MoveTemp(PendingEffects); PendingEffects.Reset();
    for (const auto& Effect : OutEffects)
        if (Effect.Effect.Kind == ERedFactionMoverEffect::SetLinkedPickupEnabled) PickupEnabledByUid.Add(Effect.Effect.Uid, Effect.Effect.bForward);
    return true;
}

bool ARedFactionMovingGeometryActor::ApplyPoses(float DeltaSeconds, FString& OutError)
{
    // Validate the whole batch before committing any collision transform.
    TArray<FTransform> Poses; Poses.Reserve(Solids.Num());
    for (const auto& Solid : Solids)
    {
        TArray<const FRedFactionMoverRuntime*> Contributors;
        for (int32 Index : Solid.Contributors) Contributors.Add(&Movers[Index]);
        FTransform Pose;
        if (!FRedFactionMoverRuntime::ComposeChildPose(Solid.AuthoredPose, Contributors, Pose, OutError)) return false;
        Poses.Add(Pose);
    }
    for (int32 Index = 0; Index < Solids.Num(); ++Index)
    {
        auto* Mesh = Solids[Index].Mesh.Get();
        const FVector Before = Mesh->GetComponentLocation();
        // Movable query/physics triangle meshes are kinematic. Preserve the
        // source surfaces instead of replacing lifts/doors with simple boxes.
        auto& Solid = Solids[Index];
        if (Solid.bNativePickupBoundsReady && !Solid.NativeComposedPose.Equals(Poses[Index], 0.0))
        {
            //48B500 creates swept common bounds from E4/F0, then expands by
            //the native source radius. Prior/current UE poses are the explicit
            //host physics-phase adapter; no mesh bounds or triangle AABB.
            RedFactionMovingNativePickupPrivate::BuildCommonBounds(
                RedFactionMovingNativePickupPrivate::RawPoint(Solid.NativeComposedPose.GetLocation()),
                RedFactionMovingNativePickupPrivate::RawPoint(Poses[Index].GetLocation()),
                Solid.NativePickupCommonRadiusRF, Solid.NativePickupBoundsMinRF, Solid.NativePickupBoundsMaxRF);
            Solid.bNativePickupBoundsReady = !Solid.NativePickupBoundsMinRF.ContainsNaN() &&
                !Solid.NativePickupBoundsMaxRF.ContainsNaN();
        }
        Solid.NativeComposedPose = Poses[Index];
        Mesh->SetRelativeTransform(Poses[Index], false, nullptr, ETeleportType::None);
        Solid.NativePickupPose = Mesh->GetRelativeTransform();
        Mesh->ComponentVelocity = DeltaSeconds > 0 ? (Mesh->GetComponentLocation() - Before) / DeltaSeconds : FVector::ZeroVector;
    }
    return true;
}

void ARedFactionMovingGeometryActor::ZeroVelocities()
{
    for (auto& Solid : Solids) if (Solid.Mesh) Solid.Mesh->ComponentVelocity = FVector::ZeroVector;
}

void ARedFactionMovingGeometryActor::AdvanceMotion(float DeltaSeconds)
{
    if (!bChildrenBound || LevelGeneration <= 0 || GetNetMode() != NM_Standalone || bImportedWorldPaused ||
        !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0) { ZeroVelocities(); return; }
    const uint64 Revision = RuntimeRevision;
    PruneFinishedVoices();
    DispatchPendingEffects();
    if (RuntimeRevision != Revision || IsActorBeingDestroyed()) return;
    MotionTimeSeconds += static_cast<double>(DeltaSeconds);
    if (!Movers.ContainsByPredicate([](const auto& Mover) { return Mover.IsActive(); }))
    { ZeroVelocities(); return; }
    FRedFactionMoverFrameContext Context;
    Context.DeltaSeconds = DeltaSeconds;
    Context.NowMilliseconds = FMath::FloorToInt64(MotionTimeSeconds * 1000.0 + 0.0001);
    for (int32 MoverIndex = 0; MoverIndex < Movers.Num(); ++MoverIndex)
    {
        auto& Mover = Movers[MoverIndex];
        UpdateMovementVoice(Mover.GetSource().GetMoverUid());
        const auto* Occupancy = TriggerOccupancy.Find(Mover.TriggerUid);
        Context.bEndpointTriggerOccupied = Occupancy && Occupancy->Key;
        Context.bClosingTriggerOccupied = Occupancy && Occupancy->Value;
        if (QueryOccupancy.IsBound())
        {
            Context.bEndpointTriggerOccupied = false;
            Context.bClosingTriggerOccupied = false;
            const bool bDoorCanCheck = Mover.IsActive() && (Mover.Flags & 2) && !(Mover.Flags & (4 | 0x80)) &&
                Mover.GetSource().GetMovementMode() != 1;
            const bool bEndpointCheck = bDoorCanCheck && (Mover.Flags & 1) && (Mover.Flags & 0x2000) &&
                Context.NowMilliseconds >= Mover.WaitDeadlineMilliseconds;
            if (bEndpointCheck || (bDoorCanCheck && Mover.TargetKey == 0))
            {
                const auto Result = QueryOccupancy.Execute(LevelGeneration, Mover.GetSource().GetMoverUid(), Mover.TriggerUid, bEndpointCheck);
                // Corpse retirement may broadcast engine callbacks. Do not use
                // the old motion reference after a callback replaced the host.
                if (RuntimeRevision != Revision || IsActorBeingDestroyed()) return;
                Context.bEndpointTriggerOccupied = Result.bEndpointOccupied;
                Context.bClosingTriggerOccupied = Result.bClosingOccupied;
            }
        }
        TArray<FRedFactionMoverEffect> Effects; Mover.Step(Context, Effects);
        AppendEffects(Mover.GetSource().GetMoverUid(), Effects);
        DispatchPendingEffects();
        if (RuntimeRevision != Revision || IsActorBeingDestroyed()) return;
    }
    FString Error;
    if (!ApplyPoses(DeltaSeconds, Error))
    {
        SetImportedWorldPaused(true);
        UE_LOG(LogRedFactionMovingGeometry, Error, TEXT("Moving geometry pose rejected: %s"), *Error);
    }
}

FVector ARedFactionMovingGeometryActor::GetMoverSoundPosition(const FRedFactionMoverRuntime& Mover) const
{
    const FVector P(Mover.RawPosition);
    return GetActorTransform().TransformPosition(FVector(P.X, -P.Z, P.Y) * 100.0);
}

void ARedFactionMovingGeometryActor::PruneFinishedVoices()
{
    for (int32 I = AudioVoices.Num() - 1; I >= 0; --I)
    {
        auto& Voice = AudioVoices[I];
        if (!Voice.Component || (!Voice.Component->IsPlaying() && !Voice.Component->bIsPaused))
        {
            if (Voice.Component) Voice.Component->DestroyComponent();
            AudioVoices.RemoveAt(I);
        }
    }
}

void ARedFactionMovingGeometryActor::UpdateMovementVoice(int64 Uid)
{
    const auto* Mover = FindMover(Uid);
    if (!Mover || !Mover->IsActive() || (!Mover->GetSource().IsRotating() && (Mover->Flags & 0x80))) return;
    for (auto& Voice : AudioVoices)
        if (Voice.MoverUid == Uid && Voice.Slot == 1 && Voice.bCurrentHandle && Voice.Component)
            Voice.Component->SetWorldLocation(GetMoverSoundPosition(*Mover));
}

void ARedFactionMovingGeometryActor::StopMovementVoice(int64 Uid)
{
    for (int32 I = AudioVoices.Num() - 1; I >= 0; --I)
    {
        auto& Voice = AudioVoices[I];
        if (Voice.MoverUid == Uid && Voice.Slot == 1 && Voice.bCurrentHandle)
        {
            if (Voice.Component) { Voice.Component->Stop(); Voice.Component->DestroyComponent(); }
            AudioVoices.RemoveAt(I);
        }
    }
}

bool ARedFactionMovingGeometryActor::StartSound(int64 Uid, int32 Slot, FString& OutError)
{
    const auto* Mover = FindMover(Uid);
    if (!Mover || !Mover->GetSource().Sounds.IsValidIndex(Slot)) { OutError.Reset(); return true; }
    const auto& Sound = Mover->GetSource().Sounds[Slot];
    // Some levels hold a single blank where a mover has no sound.
    if (Sound.Name.TrimStartAndEnd().IsEmpty()) { OutError.Reset(); return true; }
    PruneFinishedVoices();
    USoundWaveProcedural* Wave = nullptr;
    // RF derives backend looping from bluebeard.bty, independent of slot.
    bool bLooping=false;
    if (!FRedFactionGlobalSoundRuntime::ResolveLoopingMetadata(this,Sound.Name,bLooping,OutError)) return false;
    if (!FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(this, Sound.Name, Wave, OutError, bLooping, this)) return false;
    auto* Component = NewObject<UAudioComponent>(this, NAME_None, RF_Transient);
    Component->bAutoActivate = false; Component->bAutoDestroy = false;
    Component->bStopWhenOwnerDestroyed = true;
    Component->SetSound(Wave);
    FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(Component, SoundMinimumDistance, Sound.Volume, 1.0f);
    Component->SetWorldLocation(GetMoverSoundPosition(*Mover));
    Component->RegisterComponent();
    // Replaying a slot overwrites its retained handle without stopping an
    // earlier one-shot. Only the newest slot1 follows the controller.
    for (auto& Voice : AudioVoices)
        if (Voice.MoverUid == Uid && Voice.Slot == Slot) Voice.bCurrentHandle = false;
    auto& Voice = AudioVoices.AddDefaulted_GetRef();
    Voice.MoverUid = Uid; Voice.Slot = Slot; Voice.Component = Component; Voice.Wave = Wave;
    Component->Play(); Component->SetPaused(bImportedWorldPaused);
    OutError.Reset(); return true;
}

bool ARedFactionMovingGeometryActor::PresentAudioEffect(int64 Uid, const FRedFactionMoverEffect& Effect, int64 ExpectedGeneration, FString& OutError)
{
    const auto* Mover = FindMover(Uid);
    if (LevelGeneration <= 0 || LevelGeneration != ExpectedGeneration || !Mover || GetNetMode() != NM_Standalone)
    { OutError = TEXT("Mover audio owner or generation is not current."); return false; }
    if (Effect.Kind == ERedFactionMoverEffect::StopAudio || Effect.Kind == ERedFactionMoverEffect::StopLoopAudio)
    {
        StopMovementVoice(Uid);
        return Effect.Kind == ERedFactionMoverEffect::StopAudio ? StartSound(Uid,2,OutError) : (OutError.Reset(),true);
    }
    if (Effect.Kind == ERedFactionMoverEffect::DepartAudio)
    {
        const bool bClosing = ((Mover->Flags & 2) && Effect.TargetKey == 0) || (Mover->GetSource().IsRotating() && !Effect.bForward);
        FString FirstError, MoveError;
        const bool bFirst = StartSound(Uid,bClosing ? 3 : 0,FirstError);
        const bool bMove = StartSound(Uid,1,MoveError);
        OutError = !bFirst ? FirstError : MoveError;
        return bFirst && bMove;
    }
    OutError.Reset(); return true;
}

void ARedFactionMovingGeometryActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds); AdvanceMotion(DeltaSeconds);
}

bool ARedFactionMovingGeometryActor::RefreshMaterials(ERedFactionGraphicsPipeline Pipeline, FString& OutError)
{
    for (auto& Solid : Solids)
    {
        if (!Solid.Sections.IsEmpty() && !URedFactionImportLibrary::RefreshProceduralMeshMaterials(
            this, Solid.Mesh, Solid.Sections, OutError, Pipeline)) return false;
        ApplySolidLightingChannels(Solid, Pipeline);
    }
    OutError.Reset(); return true;
}

UProceduralMeshComponent* ARedFactionMovingGeometryActor::FindSolid(int64 Uid) const
{
    const int32* Index = SolidIndexByUid.Find(Uid); return Index ? Solids[*Index].Mesh.Get() : nullptr;
}
const FRedFactionMoverRuntime* ARedFactionMovingGeometryActor::FindMover(int64 Uid) const
{
    const int32* Index = MoverIndexByUid.Find(Uid); return Index ? &Movers[*Index] : nullptr;
}
void ARedFactionMovingGeometryActor::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Reason != EEndPlayReason::RemovedFromWorld) ClearRuntime();
    Super::EndPlay(Reason);
}
void ARedFactionMovingGeometryActor::Destroyed()
{
    ClearRuntime(); Super::Destroyed();
}

bool ARedFactionMovingGeometryActor::CarriesObject(const int64 Uid) const
{
    return !SolidIndexByUid.Contains(Uid) && Movers.ContainsByPredicate([Uid](const FRedFactionMoverRuntime& Mover)
        { return Mover.GetSource().LinkedObjectUids1.Contains(Uid) || Mover.GetSource().LinkedObjectUids0.Contains(Uid); });
}

bool ARedFactionMovingGeometryActor::ComposeRiderPose(const int64 Uid, const FTransform& AuthoredPose, FTransform& OutPose) const
{
    TArray<const FRedFactionMoverRuntime*> Contributors;
    for (const FRedFactionMoverRuntime& Mover : Movers)
        for (const auto* Links : {&Mover.GetSource().LinkedObjectUids1, &Mover.GetSource().LinkedObjectUids0})
            if (Links->Contains(Uid)) Contributors.Add(&Mover);
    FString Error;
    return bChildrenBound && !Contributors.IsEmpty() && FRedFactionMoverRuntime::ComposeChildPose(AuthoredPose, Contributors, OutPose, Error);
}
