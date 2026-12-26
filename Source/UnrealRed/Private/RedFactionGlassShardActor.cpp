#include "RedFactionGlassShardActor.h"

#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionMaterialPhysics.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "TimerManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionGlassShard, Log, All);

namespace
{
    constexpr TCHAR GlassShardTag[] = TEXT("RedFactionGlassShard");
    constexpr TCHAR OriginalWorldGlassTexture[] = TEXT("big_glassblast_A.tga");
    constexpr float MinimumChaosShardAreaSquareCentimeters = 0.25f;
    constexpr float MinimumOriginalShardAreaSquareCentimeters = 0.01f;
    constexpr float GlassPaneVertexMergeToleranceCentimeters = 0.1f;
    constexpr int32 OriginalGlassContactCadence = 32;
    constexpr float OriginalGlassContactDamageUnitScale = 0.00003f;
    constexpr float OriginalGlassContactParticleLifeSeconds = 0.5f;
    constexpr float OriginalGlassContactVclipRadiusCentimeters = 25.0f;
    constexpr float OriginalGlassSmallWaterSplashRadiusCentimeters = 20.0f;
    constexpr float OriginalGlassLiquidSurfaceHitToleranceCentimeters = 1.0f;
    constexpr float UnrealGlassMinimumImpactSpeedCentimeters = 125.0f;
    constexpr float UnrealGlassFullVolumeImpactSpeedCentimeters = 1000.0f;
    constexpr float UnrealGlassMinimumImpactVolume = 0.2f;
    constexpr float UnrealGlassImpactSoundCooldownSeconds = 0.08f;

    struct FOriginalGlassContactFrameState
    {
        uint64 FrameNumber = MAX_uint64;
        int32 ActiveShardCounter = 0;
    };

    struct FOriginalGlassDropPresentation
    {
        bool bShouldPlay = false;
        FVector WorldLocation = FVector::ZeroVector;
        float VolumeMultiplier = 0.0f;
        float CooldownSeconds = 0.0f;
    };

    struct FOriginalGlassDropAccumulator
    {
        FVector ImpactLocationSum = FVector::ZeroVector;
        float ImpactSpeedSumCentimeters = 0.0f;
        double NextAllowedWorldTimeSeconds = 0.0;
        int32 ImpactCount = 0;
        bool bFlushScheduled = false;
    };

    struct FOriginalGlassLiquidSurfaceEntry
    {
        bool bEntered = false;
        FVector WorldPoint = FVector::ZeroVector;
        FVector WorldNormal = FVector::UpVector;
        float SegmentAlpha = 1.0f;
    };

    TMap<TWeakObjectPtr<ARedFactionImportedLevelActor>,
        FOriginalGlassDropAccumulator> GOriginalGlassDropAccumulators;
    TMap<TWeakObjectPtr<ARedFactionImportedLevelActor>,
        FOriginalGlassContactFrameState> GOriginalGlassContactFrameStates;
    TMap<TWeakObjectPtr<ARedFactionImportedLevelActor>, double>
        GUnrealGlassNextImpactSoundTimes;

    bool ShouldSampleOriginalGlassContact(
        FOriginalGlassContactFrameState& State,
        const uint64 FrameNumber)
    {
        if (State.FrameNumber != FrameNumber)
        {
            State.FrameNumber = FrameNumber;
            State.ActiveShardCounter = 0;
        }
        ++State.ActiveShardCounter;
        if (State.ActiveShardCounter != OriginalGlassContactCadence)
        {
            return false;
        }
        State.ActiveShardCounter = 0;
        return true;
    }

    float ResolveOriginalGlassContactDamage(
        const float SpeedCentimetersPerSecond,
        const float ShardRadiusCentimeters)
    {
        if (!FMath::IsFinite(SpeedCentimetersPerSecond) ||
            !FMath::IsFinite(ShardRadiusCentimeters) ||
            SpeedCentimetersPerSecond <= 0.0f ||
            ShardRadiusCentimeters <= 0.0f)
        {
            return 0.0f;
        }
        // RF stores both operands in meters and multiplies speed * radius * 0.3.
        return SpeedCentimetersPerSecond * ShardRadiusCentimeters *
            OriginalGlassContactDamageUnitScale;
    }

    bool DoOriginalGlassContactSpheresOverlap(
        const FVector& TargetCenter,
        const float TargetRadiusCentimeters,
        const FVector& ShardCenter,
        const float ShardRadiusCentimeters)
    {
        if (TargetCenter.ContainsNaN() || ShardCenter.ContainsNaN() ||
            !FMath::IsFinite(TargetRadiusCentimeters) ||
            !FMath::IsFinite(ShardRadiusCentimeters) ||
            TargetRadiusCentimeters <= 0.0f ||
            ShardRadiusCentimeters < 0.0f)
        {
            return false;
        }
        const double CombinedRadius =
            static_cast<double>(TargetRadiusCentimeters) +
            static_cast<double>(ShardRadiusCentimeters);
        return FVector::DistSquared(TargetCenter, ShardCenter) <
            CombinedRadius * CombinedRadius;
    }

    FVector SafeGlassDirection(const FVector& Direction, const FVector& Fallback)
    {
        const FVector Result = Direction.GetSafeNormal();
        return Result.IsNearlyZero() ? Fallback.GetSafeNormal() : Result;
    }

    bool IsValidDecodedLiquidRoom(const FRedFactionRoomGeometry& Room)
    {
        return Room.bLiquidRoom &&
            !Room.BoundsMin.ContainsNaN() &&
            !Room.BoundsMax.ContainsNaN() &&
            FMath::IsFinite(Room.LiquidDepth) &&
            Room.LiquidDepth >= 0.0f &&
            Room.BoundsMin.X <= Room.BoundsMax.X &&
            Room.BoundsMin.Y <= Room.BoundsMax.Y &&
            Room.BoundsMin.Z <= Room.BoundsMax.Z;
    }

    bool IsPointInsideDecodedGlassLiquid(
        const TArray<FRedFactionRoomGeometry>& Rooms,
        const FVector& LocalPoint)
    {
        if (LocalPoint.ContainsNaN())
        {
            return false;
        }
        for (const FRedFactionRoomGeometry& Room : Rooms)
        {
            if (!IsValidDecodedLiquidRoom(Room))
            {
                continue;
            }
            const FBox RoomBounds(Room.BoundsMin, Room.BoundsMax);
            const double LiquidSurfaceZ = FMath::Min(
                static_cast<double>(Room.BoundsMin.Z) +
                    static_cast<double>(Room.LiquidDepth),
                static_cast<double>(Room.BoundsMax.Z));
            if (RoomBounds.IsInsideOrOn(LocalPoint) &&
                static_cast<double>(LocalPoint.Z) <= LiquidSurfaceZ)
            {
                return true;
            }
        }
        return false;
    }

    bool ResolveDecodedGlassLiquidSurfaceEntry(
        const TArray<FRedFactionRoomGeometry>& Rooms,
        const FVector& LocalStart,
        const FVector& LocalEnd,
        FVector& OutLocalEntryPoint,
        float& OutSegmentAlpha)
    {
        OutLocalEntryPoint = FVector::ZeroVector;
        OutSegmentAlpha = 1.0f;
        if (LocalStart.ContainsNaN() || LocalEnd.ContainsNaN() ||
            LocalEnd.Z >= LocalStart.Z)
        {
            return false;
        }

        bool bFoundEntry = false;
        for (const FRedFactionRoomGeometry& Room : Rooms)
        {
            if (!IsValidDecodedLiquidRoom(Room))
            {
                continue;
            }
            const double LiquidSurfaceZ = FMath::Min(
                static_cast<double>(Room.BoundsMin.Z) +
                    static_cast<double>(Room.LiquidDepth),
                static_cast<double>(Room.BoundsMax.Z));
            // A pane cell already on or below the surface is submerged, not
            // entering it. RF only presents this vclip on the downward face
            // crossing discovered by its recursive world sweep.
            if (static_cast<double>(LocalStart.Z) <= LiquidSurfaceZ ||
                static_cast<double>(LocalEnd.Z) > LiquidSurfaceZ)
            {
                continue;
            }
            const double SegmentAlpha =
                (LiquidSurfaceZ - static_cast<double>(LocalStart.Z)) /
                (static_cast<double>(LocalEnd.Z) -
                    static_cast<double>(LocalStart.Z));
            if (!FMath::IsFinite(SegmentAlpha) ||
                SegmentAlpha < 0.0 || SegmentAlpha > 1.0 ||
                (bFoundEntry &&
                    SegmentAlpha >= static_cast<double>(OutSegmentAlpha)))
            {
                continue;
            }
            const FVector EntryPoint = FMath::Lerp(
                LocalStart,
                LocalEnd,
                static_cast<float>(SegmentAlpha));
            if (EntryPoint.X < Room.BoundsMin.X ||
                EntryPoint.X > Room.BoundsMax.X ||
                EntryPoint.Y < Room.BoundsMin.Y ||
                EntryPoint.Y > Room.BoundsMax.Y)
            {
                continue;
            }
            bFoundEntry = true;
            OutLocalEntryPoint = EntryPoint;
            OutSegmentAlpha = static_cast<float>(SegmentAlpha);
        }
        return bFoundEntry;
    }

    FOriginalGlassLiquidSurfaceEntry ResolveOriginalGlassLiquidSurfaceEntry(
        const ARedFactionImportedLevelActor* LevelActor,
        const FVector& WorldStart,
        const FVector& WorldEnd)
    {
        FOriginalGlassLiquidSurfaceEntry Result;
        if (!IsValid(LevelActor) ||
            WorldStart.ContainsNaN() || WorldEnd.ContainsNaN())
        {
            return Result;
        }
        const FTransform& LevelTransform = LevelActor->GetActorTransform();
        FVector LocalEntryPoint = FVector::ZeroVector;
        if (!ResolveDecodedGlassLiquidSurfaceEntry(
                LevelActor->ImportedLevel.Rooms,
                LevelTransform.InverseTransformPosition(WorldStart),
                LevelTransform.InverseTransformPosition(WorldEnd),
                LocalEntryPoint,
                Result.SegmentAlpha))
        {
            return Result;
        }
        Result.bEntered = true;
        Result.WorldPoint = LevelTransform.TransformPosition(LocalEntryPoint);
        Result.WorldNormal = SafeGlassDirection(
            LevelTransform.TransformVectorNoScale(FVector::UpVector),
            FVector::UpVector);
        return Result;
    }

    bool DoesOriginalGlassLiquidEntryPrecedeBlockingHit(
        const FOriginalGlassLiquidSurfaceEntry& Entry,
        const bool bBlockingHit,
        const float BlockingHitSegmentAlpha)
    {
        return Entry.bEntered &&
            (!bBlockingHit ||
                (FMath::IsFinite(BlockingHitSegmentAlpha) &&
                    Entry.SegmentAlpha <=
                        BlockingHitSegmentAlpha + KINDA_SMALL_NUMBER));
    }

    bool IsOriginalGlassLiquidSurfaceBlockingHit(
        const FOriginalGlassLiquidSurfaceEntry& Entry,
        const bool bBlockingHit,
        const FVector& BlockingHitPoint)
    {
        return Entry.bEntered && bBlockingHit &&
            !BlockingHitPoint.ContainsNaN() &&
            FVector::DistSquared(Entry.WorldPoint, BlockingHitPoint) <=
                FMath::Square(
                    OriginalGlassLiquidSurfaceHitToleranceCentimeters);
    }

    bool IsOriginalGlassPointInsideLiquid(
        const ARedFactionImportedLevelActor* LevelActor,
        const FVector& WorldPoint)
    {
        return IsValid(LevelActor) &&
            IsPointInsideDecodedGlassLiquid(
                LevelActor->ImportedLevel.Rooms,
                LevelActor->GetActorTransform().InverseTransformPosition(
                    WorldPoint));
    }

    bool IsOriginalGlassDropImpactEligible(
        const bool bImpactInsideLiquid,
        const float ImpactSpeedCentimeters,
        const FRedFactionGlassPipelineProfile& Profile)
    {
        return !bImpactInsideLiquid &&
            FMath::IsFinite(ImpactSpeedCentimeters) &&
            ImpactSpeedCentimeters >
                Profile.OriginalDropMinimumImpactSpeedCentimeters;
    }

    FVector ResolveOriginalGlassTravelEnd(
        const FVector& Start,
        const FVector& Velocity,
        const FVector& Gravity,
        const float DeltaSeconds,
        const float MotionScale)
    {
        return Start +
            (Velocity * DeltaSeconds +
                Gravity * (0.5f * DeltaSeconds * DeltaSeconds)) *
                MotionScale;
    }

    FOriginalGlassDropPresentation ResolveOriginalGlassDropPresentation(
        const int32 ImpactCount,
        const float ImpactSpeedSumCentimeters,
        const FVector& ImpactLocationSum,
        const float RandomFraction,
        const FRedFactionGlassPipelineProfile& Profile)
    {
        FOriginalGlassDropPresentation Result;
        if (ImpactCount < Profile.OriginalDropMinimumImpactCount ||
            !FMath::IsFinite(ImpactSpeedSumCentimeters) ||
            ImpactLocationSum.ContainsNaN())
        {
            return Result;
        }

        const float SafeImpactCount = static_cast<float>(ImpactCount);
        const float AverageImpactSpeedCentimeters =
            ImpactSpeedSumCentimeters / SafeImpactCount;
        const float NormalizedImpactSpeed = FMath::Clamp(
            AverageImpactSpeedCentimeters /
                FMath::Max(
                    Profile.OriginalDropMaximumImpactSpeedCentimeters,
                    1.0f),
            0.0f,
            1.0f);
        const float ContactDensity = FMath::Clamp(
            SafeImpactCount /
                static_cast<float>(FMath::Max(
                    Profile.OriginalDropFullDensityImpactCount,
                    1)),
            0.0f,
            1.0f);
        Result.bShouldPlay = true;
        Result.WorldLocation = ImpactLocationSum / SafeImpactCount;
        Result.VolumeMultiplier = FMath::Clamp(
            Profile.OriginalDropBaseVolume +
                Profile.OriginalDropImpactVolumeScale *
                    NormalizedImpactSpeed,
            0.0f,
            1.0f);
        Result.CooldownSeconds =
            Profile.OriginalDropMaximumCooldownSeconds *
            FMath::Clamp(RandomFraction, 0.0f, 1.0f) *
            (1.0f - ContactDensity);
        return Result;
    }

    void FlushOriginalGlassDropAccumulator(
        TWeakObjectPtr<ARedFactionImportedLevelActor> WeakLevelActor);

    void ScheduleOriginalGlassDropFlush(
        ARedFactionImportedLevelActor* LevelActor,
        const float DelaySeconds)
    {
        UWorld* World = IsValid(LevelActor) ? LevelActor->GetWorld() : nullptr;
        FOriginalGlassDropAccumulator* Accumulator =
            GOriginalGlassDropAccumulators.Find(LevelActor);
        if (!World || !Accumulator || Accumulator->bFlushScheduled)
        {
            return;
        }

        Accumulator->bFlushScheduled = true;
        const TWeakObjectPtr<ARedFactionImportedLevelActor> WeakLevelActor(
            LevelActor);
        FTimerDelegate FlushDelegate = FTimerDelegate::CreateLambda(
            [WeakLevelActor]()
            {
                FlushOriginalGlassDropAccumulator(WeakLevelActor);
            });
        if (DelaySeconds <= 0.0f)
        {
            World->GetTimerManager().SetTimerForNextTick(FlushDelegate);
        }
        else
        {
            FTimerHandle FlushTimerHandle;
            World->GetTimerManager().SetTimer(
                FlushTimerHandle,
                FlushDelegate,
                DelaySeconds,
                false);
        }
    }

    void FlushOriginalGlassDropAccumulator(
        const TWeakObjectPtr<ARedFactionImportedLevelActor> WeakLevelActor)
    {
        ARedFactionImportedLevelActor* LevelActor = WeakLevelActor.Get();
        FOriginalGlassDropAccumulator* Accumulator =
            GOriginalGlassDropAccumulators.Find(WeakLevelActor);
        if (!IsValid(LevelActor) || !Accumulator)
        {
            GOriginalGlassDropAccumulators.Remove(WeakLevelActor);
            return;
        }
        Accumulator->bFlushScheduled = false;

        UWorld* World = LevelActor->GetWorld();
        if (!World)
        {
            GOriginalGlassDropAccumulators.Remove(WeakLevelActor);
            return;
        }
        if (LevelActor->IsImportedWorldPaused())
        {
            ScheduleOriginalGlassDropFlush(LevelActor, 0.05f);
            return;
        }
        const FRedFactionGlassPipelineProfile Profile =
            FRedFactionGlassPipelineProfile::ForPipeline(
                ERedFactionGlassPipeline::Original);
        if (Accumulator->ImpactCount <
            Profile.OriginalDropMinimumImpactCount)
        {
            return;
        }

        const double WorldTimeSeconds = World->GetTimeSeconds();
        if (WorldTimeSeconds < Accumulator->NextAllowedWorldTimeSeconds)
        {
            ScheduleOriginalGlassDropFlush(
                LevelActor,
                static_cast<float>(
                    Accumulator->NextAllowedWorldTimeSeconds -
                    WorldTimeSeconds));
            return;
        }

        const FOriginalGlassDropPresentation Presentation =
            ResolveOriginalGlassDropPresentation(
                Accumulator->ImpactCount,
                Accumulator->ImpactSpeedSumCentimeters,
                Accumulator->ImpactLocationSum,
                FMath::FRand(),
                Profile);
        Accumulator->ImpactCount = 0;
        Accumulator->ImpactSpeedSumCentimeters = 0.0f;
        Accumulator->ImpactLocationSum = FVector::ZeroVector;
        if (!Presentation.bShouldPlay)
        {
            return;
        }
        Accumulator->NextAllowedWorldTimeSeconds =
            WorldTimeSeconds + Presentation.CooldownSeconds;
        ARedFactionGlassShardActor::PlayOriginalGlassFoley(
            World,
            TEXT("Glass Drop"),
            Presentation.WorldLocation,
            Presentation.VolumeMultiplier);
    }

    void AccumulateOriginalGlassDropImpact(
        ARedFactionImportedLevelActor* LevelActor,
        const FVector& WorldImpactLocation,
        const float ImpactSpeedCentimeters)
    {
        if (!IsValid(LevelActor) || WorldImpactLocation.ContainsNaN())
        {
            return;
        }
        const FRedFactionGlassPipelineProfile Profile =
            FRedFactionGlassPipelineProfile::ForPipeline(
                ERedFactionGlassPipeline::Original);
        FOriginalGlassDropAccumulator& Accumulator =
            GOriginalGlassDropAccumulators.FindOrAdd(LevelActor);
        ++Accumulator.ImpactCount;
        Accumulator.ImpactSpeedSumCentimeters += FMath::Min(
            ImpactSpeedCentimeters,
            Profile.OriginalDropMaximumImpactSpeedCentimeters);
        Accumulator.ImpactLocationSum += WorldImpactLocation;
        ScheduleOriginalGlassDropFlush(LevelActor, 0.0f);
    }

    FVector AverageTrianglePosition(const FRedFactionGlassTriangle& Triangle)
    {
        return (Triangle.WorldPositions[0] +
            Triangle.WorldPositions[1] +
            Triangle.WorldPositions[2]) / 3.0;
    }

    FVector2D AverageTriangleUv(const FRedFactionGlassTriangle& Triangle)
    {
        return (Triangle.UV0[0] + Triangle.UV0[1] + Triangle.UV0[2]) / 3.0;
    }

    FLinearColor AverageTriangleColor(const FRedFactionGlassTriangle& Triangle)
    {
        return (Triangle.VertexColors[0] +
            Triangle.VertexColors[1] +
            Triangle.VertexColors[2]) / 3.0f;
    }

    float TriangleArea(const FRedFactionGlassTriangle& Triangle)
    {
        return 0.5f * FVector::CrossProduct(
            Triangle.WorldPositions[1] - Triangle.WorldPositions[0],
            Triangle.WorldPositions[2] - Triangle.WorldPositions[0]).Size();
    }

    void BuildOriginalTransientPrismSection(
        const FRedFactionGlassTriangle& Triangle,
        const FVector& WorldCenter,
        const float ThicknessCentimeters,
        FRedFactionMeshSection& OutSection,
        TArray<FVector>& OutCollisionConvex)
    {
        const FVector FaceNormal = SafeGlassDirection(
            FVector::CrossProduct(
                Triangle.WorldPositions[1] - Triangle.WorldPositions[0],
                Triangle.WorldPositions[2] - Triangle.WorldPositions[0]),
            FVector::UpVector);
        const FVector HalfThicknessOffset =
            FaceNormal * FMath::Max(ThicknessCentimeters, 0.2f) * 0.5f;

        OutSection = FRedFactionMeshSection();
        OutSection.TextureName = Triangle.TextureName;
        OutSection.bTransparent = true;
        OutSection.DoubleSidedTriangleCount = 8;
        OutSection.Positions.Reserve(6);
        OutSection.Normals.Reserve(6);
        OutSection.UV0.Reserve(6);
        OutSection.VertexColors.Reserve(6);
        OutCollisionConvex.Reserve(6);
        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            const FVector Front =
                Triangle.WorldPositions[VertexIndex] - WorldCenter + HalfThicknessOffset;
            OutSection.Positions.Add(Front);
            OutSection.Normals.Add(FaceNormal);
            OutSection.UV0.Add(Triangle.UV0[VertexIndex]);
            OutSection.VertexColors.Add(Triangle.VertexColors[VertexIndex]);
            OutCollisionConvex.Add(Front);
        }
        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            const FVector Back =
                Triangle.WorldPositions[VertexIndex] - WorldCenter - HalfThicknessOffset;
            OutSection.Positions.Add(Back);
            OutSection.Normals.Add(-FaceNormal);
            OutSection.UV0.Add(Triangle.UV0[VertexIndex]);
            OutSection.VertexColors.Add(Triangle.VertexColors[VertexIndex]);
            OutCollisionConvex.Add(Back);
        }

        OutSection.Indices = {
            0, 1, 2,
            5, 4, 3,
            0, 3, 4, 0, 4, 1,
            1, 4, 5, 1, 5, 2,
            2, 5, 3, 2, 3, 0};
    }

    void BuildUnrealChaosPrismSection(
        const FRedFactionGlassTriangle& Triangle,
        const FVector& WorldCenter,
        const float ThicknessCentimeters,
        FRedFactionMeshSection& OutSection,
        TArray<FVector>& OutCollisionConvex)
    {
        const FVector FaceNormal = SafeGlassDirection(
            FVector::CrossProduct(
                Triangle.WorldPositions[1] - Triangle.WorldPositions[0],
                Triangle.WorldPositions[2] - Triangle.WorldPositions[0]),
            FVector::UpVector);
        const float SafeThicknessCentimeters =
            FMath::Max(ThicknessCentimeters, 0.2f);
        const FVector HalfThicknessOffset =
            FaceNormal * SafeThicknessCentimeters * 0.5f;

        FVector Front[3];
        FVector Back[3];
        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            const FVector LocalPosition =
                Triangle.WorldPositions[VertexIndex] - WorldCenter;
            Front[VertexIndex] = LocalPosition + HalfThicknessOffset;
            Back[VertexIndex] = LocalPosition - HalfThicknessOffset;
        }

        OutSection = FRedFactionMeshSection();
        OutSection.TextureName = Triangle.TextureName;
        OutSection.bTransparent = true;
        // Every face of this closed solid has explicit outward winding. Keeping
        // the material one-sided avoids drawing both sides of all eight faces.
        OutSection.DoubleSidedTriangleCount = 0;
        OutSection.Positions.Reserve(18);
        OutSection.Normals.Reserve(18);
        OutSection.UV0.Reserve(18);
        OutSection.VertexColors.Reserve(18);
        OutSection.Indices.Reserve(24);
        OutCollisionConvex.Reset(6);

        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            OutSection.Positions.Add(Front[VertexIndex]);
            OutSection.Normals.Add(FaceNormal);
            OutSection.UV0.Add(Triangle.UV0[VertexIndex]);
            OutSection.VertexColors.Add(Triangle.VertexColors[VertexIndex]);
            OutCollisionConvex.Add(Front[VertexIndex]);
        }
        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            OutSection.Positions.Add(Back[VertexIndex]);
            OutSection.Normals.Add(-FaceNormal);
            OutSection.UV0.Add(Triangle.UV0[VertexIndex]);
            OutSection.VertexColors.Add(Triangle.VertexColors[VertexIndex]);
            OutCollisionConvex.Add(Back[VertexIndex]);
        }
        OutSection.Indices.Append({0, 1, 2, 5, 4, 3});

        for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
        {
            const int32 NextIndex = (EdgeIndex + 1) % 3;
            const FVector Edge =
                Triangle.WorldPositions[NextIndex] -
                Triangle.WorldPositions[EdgeIndex];
            const FVector SideNormal = SafeGlassDirection(
                FVector::CrossProduct(Edge, FaceNormal),
                FVector::ForwardVector);
            // The cut edge continues the pane's own texels: the face UVs run
            // along it and step slightly into the triangle across the
            // thickness, instead of sampling an unrelated part of the texture.
            const int32 OppositeIndex = (EdgeIndex + 2) % 3;
            const double Inset = FMath::Min(
                0.25,
                SafeThicknessCentimeters / FMath::Max(
                    FVector::Distance(
                        Triangle.WorldPositions[OppositeIndex],
                        Triangle.WorldPositions[EdgeIndex]),
                    1.0));
            const FVector2D FirstUv = Triangle.UV0[EdgeIndex];
            const FVector2D SecondUv = Triangle.UV0[NextIndex];
            const FVector2D InsetOffset =
                (Triangle.UV0[OppositeIndex] - FirstUv) * Inset;
            const int32 BaseVertex = OutSection.Positions.Num();

            OutSection.Positions.Append({
                Front[EdgeIndex],
                Back[EdgeIndex],
                Back[NextIndex],
                Front[NextIndex]});
            OutSection.Normals.Append({
                SideNormal,
                SideNormal,
                SideNormal,
                SideNormal});
            OutSection.UV0.Append({
                FirstUv,
                FirstUv + InsetOffset,
                SecondUv + InsetOffset,
                SecondUv});
            OutSection.VertexColors.Append({
                Triangle.VertexColors[EdgeIndex],
                Triangle.VertexColors[EdgeIndex],
                Triangle.VertexColors[NextIndex],
                Triangle.VertexColors[NextIndex]});
            OutSection.Indices.Append({
                BaseVertex,
                BaseVertex + 1,
                BaseVertex + 2,
                BaseVertex,
                BaseVertex + 2,
                BaseVertex + 3});
        }
    }

    float ResolveUnrealGlassImpactVolume(
        const float ImpactSpeedCentimeters)
    {
        if (!FMath::IsFinite(ImpactSpeedCentimeters) ||
            ImpactSpeedCentimeters < UnrealGlassMinimumImpactSpeedCentimeters)
        {
            return 0.0f;
        }
        const float SpeedAlpha = FMath::GetMappedRangeValueClamped(
            FVector2D(
                UnrealGlassMinimumImpactSpeedCentimeters,
                UnrealGlassFullVolumeImpactSpeedCentimeters),
            FVector2D(0.0, 1.0),
            ImpactSpeedCentimeters);
        return FMath::Lerp(
            UnrealGlassMinimumImpactVolume,
            1.0f,
            SpeedAlpha);
    }

    bool ShouldSettleUnrealGlassShard(
        const float CurrentRestitution,
        const FVector& LinearVelocityCentimeters,
        const FVector& AngularVelocityDegrees)
    {
        if (!FMath::IsFinite(CurrentRestitution) ||
            LinearVelocityCentimeters.ContainsNaN() ||
            AngularVelocityDegrees.ContainsNaN())
        {
            return true;
        }
        const FVector AngularVelocityRadians =
            AngularVelocityDegrees * (PI / 180.0);
        return CurrentRestitution < RedFactionDebrisMinimumRestitution ||
            (LinearVelocityCentimeters.SizeSquared() <
                    FMath::Square(
                        RedFactionDebrisSleepLinearSpeedCentimeters) &&
                AngularVelocityRadians.SizeSquared() <
                    FMath::Square(
                        RedFactionDebrisSleepAngularSpeedRadians));
    }

    struct FGlassPaneVertex
    {
        FVector Position = FVector::ZeroVector;
        FVector2D UV = FVector2D::ZeroVector;
        FLinearColor Color = FLinearColor::White;
    };

    FVector AverageFragmentPosition(
        const FRedFactionOriginalGlassFragment& Fragment)
    {
        FVector Center = FVector::ZeroVector;
        const int32 VertexCount = FMath::Clamp(Fragment.VertexCount, 0, 4);
        for (int32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
        {
            Center += Fragment.WorldPositions[VertexIndex];
        }
        return VertexCount > 0 ? Center / VertexCount : FVector::ZeroVector;
    }

    float OriginalFragmentArea(
        const FRedFactionOriginalGlassFragment& Fragment)
    {
        if (Fragment.VertexCount < 3)
        {
            return 0.0f;
        }
        float Area = 0.5f * FVector::CrossProduct(
            Fragment.WorldPositions[1] - Fragment.WorldPositions[0],
            Fragment.WorldPositions[2] - Fragment.WorldPositions[0]).Size();
        if (Fragment.VertexCount == 4)
        {
            Area += 0.5f * FVector::CrossProduct(
                Fragment.WorldPositions[2] - Fragment.WorldPositions[0],
                Fragment.WorldPositions[3] - Fragment.WorldPositions[0]).Size();
        }
        return Area;
    }

    void BuildOriginalFragmentSection(
        const FRedFactionOriginalGlassFragment& Fragment,
        const FVector& WorldCenter,
        FRedFactionMeshSection& OutSection)
    {
        const int32 VertexCount = FMath::Clamp(Fragment.VertexCount, 3, 4);
        const FVector FaceNormal = SafeGlassDirection(
            FVector::CrossProduct(
                Fragment.WorldPositions[1] - Fragment.WorldPositions[0],
                Fragment.WorldPositions[2] - Fragment.WorldPositions[0]),
            FVector::UpVector);

        OutSection = FRedFactionMeshSection();
        OutSection.TextureName = OriginalWorldGlassTexture;
        OutSection.bTransparent = true;
        OutSection.bFullBright = true;
        OutSection.DoubleSidedTriangleCount = VertexCount - 2;
        OutSection.Positions.Reserve(VertexCount);
        OutSection.Normals.Reserve(VertexCount);
        OutSection.UV0.Reserve(VertexCount);
        OutSection.VertexColors.Reserve(VertexCount);
        for (int32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
        {
            OutSection.Positions.Add(
                Fragment.WorldPositions[VertexIndex] - WorldCenter);
            OutSection.Normals.Add(FaceNormal);
            OutSection.UV0.Add(Fragment.UV0[VertexIndex]);
            OutSection.VertexColors.Add(FLinearColor::White);
        }
        OutSection.Indices = VertexCount == 4
            ? TArray<int32>({0, 1, 2, 0, 2, 3})
            : TArray<int32>({0, 1, 2});
    }

    FVector SampleDirectionInCone(
        FRandomStream& Stream,
        const FVector& Direction,
        const float MinimumDot)
    {
        const FVector SafeDirection = SafeGlassDirection(
            Direction,
            FVector::UpVector);
        FVector AxisX = FVector::ZeroVector;
        FVector AxisY = FVector::ZeroVector;
        SafeDirection.FindBestAxisVectors(AxisX, AxisY);
        const float Dot = Stream.FRandRange(
            FMath::Clamp(MinimumDot, -1.0f, 1.0f),
            1.0f);
        const float RadialMagnitude = FMath::Sqrt(
            FMath::Max(1.0f - Dot * Dot, 0.0f));
        const float Azimuth = Stream.FRandRange(0.0f, 2.0f * PI);
        return SafeGlassDirection(
            SafeDirection * Dot +
                AxisX * (RadialMagnitude * FMath::Cos(Azimuth)) +
                AxisY * (RadialMagnitude * FMath::Sin(Azimuth)),
            SafeDirection);
    }

    bool IsOriginalGlassRadialReactivationEligible(
        const ERedFactionGlassPipeline Pipeline,
        const bool bUseRetailPanePhysics,
        const int32 SourceBreakSequence,
        const int32 MaximumBreakSequenceExclusive,
        const double DistanceSquared,
        const double RadiusSquared)
    {
        return Pipeline == ERedFactionGlassPipeline::Original &&
            bUseRetailPanePhysics &&
            (MaximumBreakSequenceExclusive == INDEX_NONE ||
                SourceBreakSequence < MaximumBreakSequenceExclusive) &&
            DistanceSquared < RadiusSquared;
    }

    FGlassPaneVertex InterpolateQuadVertex(
        const FGlassPaneVertex Corners[4],
        const float U,
        const float V,
        const bool bUseGeneratedUv)
    {
        const float OneMinusU = 1.0f - U;
        const float OneMinusV = 1.0f - V;
        const float Weights[4] = {
            OneMinusU * OneMinusV,
            U * OneMinusV,
            U * V,
            OneMinusU * V};
        FGlassPaneVertex Result;
        Result.Position = FVector::ZeroVector;
        Result.UV = FVector2D::ZeroVector;
        Result.Color = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
        for (int32 CornerIndex = 0; CornerIndex < 4; ++CornerIndex)
        {
            Result.Position += Corners[CornerIndex].Position * Weights[CornerIndex];
            Result.UV += Corners[CornerIndex].UV * Weights[CornerIndex];
            Result.Color += Corners[CornerIndex].Color * Weights[CornerIndex];
        }
        if (bUseGeneratedUv)
        {
            Result.UV = FVector2D(U, V);
        }
        return Result;
    }

    bool ResolveOrderedGlassQuad(
        const TArray<FRedFactionGlassTriangle>& SourceTriangles,
        FGlassPaneVertex OutCorners[4])
    {
        TArray<FGlassPaneVertex> UniqueVertices;
        FVector FaceNormal = FVector::ZeroVector;
        for (const FRedFactionGlassTriangle& Triangle : SourceTriangles)
        {
            FaceNormal += FVector::CrossProduct(
                Triangle.WorldPositions[1] - Triangle.WorldPositions[0],
                Triangle.WorldPositions[2] - Triangle.WorldPositions[0]);
            for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
            {
                const FVector& Position = Triangle.WorldPositions[CornerIndex];
                if (Position.ContainsNaN() ||
                    UniqueVertices.ContainsByPredicate(
                        [&Position](const FGlassPaneVertex& Existing)
                        {
                            return Existing.Position.Equals(
                                Position,
                                GlassPaneVertexMergeToleranceCentimeters);
                        }))
                {
                    continue;
                }
                FGlassPaneVertex& Vertex = UniqueVertices.AddDefaulted_GetRef();
                Vertex.Position = Position;
                Vertex.UV = Triangle.UV0[CornerIndex];
                Vertex.Color = Triangle.VertexColors[CornerIndex];
            }
        }
        FaceNormal = FaceNormal.GetSafeNormal();
        if (UniqueVertices.Num() < 4 || FaceNormal.IsNearlyZero())
        {
            return false;
        }

        FVector Center = FVector::ZeroVector;
        for (const FGlassPaneVertex& Vertex : UniqueVertices)
        {
            Center += Vertex.Position;
        }
        Center /= UniqueVertices.Num();

        FVector AxisX = FVector::ZeroVector;
        double FarthestDistanceSquared = 0.0;
        for (const FGlassPaneVertex& Vertex : UniqueVertices)
        {
            const FVector Offset = Vertex.Position - Center;
            if (Offset.SizeSquared() > FarthestDistanceSquared)
            {
                FarthestDistanceSquared = Offset.SizeSquared();
                AxisX = Offset.GetSafeNormal();
            }
        }
        if (AxisX.IsNearlyZero())
        {
            return false;
        }
        const FVector AxisY = FVector::CrossProduct(FaceNormal, AxisX).GetSafeNormal();
        UniqueVertices.Sort(
            [&Center, &AxisX, &AxisY](
                const FGlassPaneVertex& A,
                const FGlassPaneVertex& B)
            {
                const FVector AOffset = A.Position - Center;
                const FVector BOffset = B.Position - Center;
                const double AAngle = FMath::Atan2(
                    FVector::DotProduct(AOffset, AxisY),
                    FVector::DotProduct(AOffset, AxisX));
                const double BAngle = FMath::Atan2(
                    FVector::DotProduct(BOffset, AxisY),
                    FVector::DotProduct(BOffset, AxisX));
                if (!FMath::IsNearlyEqual(AAngle, BAngle))
                {
                    return AAngle < BAngle;
                }
                return AOffset.SizeSquared() < BOffset.SizeSquared();
            });

        while (UniqueVertices.Num() > 4)
        {
            int32 BestIndex = INDEX_NONE;
            double BestCollinearity = TNumericLimits<double>::Max();
            for (int32 VertexIndex = 0;
                 VertexIndex < UniqueVertices.Num();
                 ++VertexIndex)
            {
                const FVector Previous =
                    UniqueVertices[(VertexIndex - 1 + UniqueVertices.Num()) %
                        UniqueVertices.Num()].Position;
                const FVector Current = UniqueVertices[VertexIndex].Position;
                const FVector Next =
                    UniqueVertices[(VertexIndex + 1) % UniqueVertices.Num()].Position;
                const FVector Incoming = Current - Previous;
                const FVector Outgoing = Next - Current;
                const double Denominator = FMath::Max(
                    Incoming.Size() * Outgoing.Size(),
                    UE_DOUBLE_SMALL_NUMBER);
                const double Collinearity = FVector::CrossProduct(
                    Incoming,
                    Outgoing).Size() / Denominator;
                if (Collinearity < BestCollinearity)
                {
                    BestCollinearity = Collinearity;
                    BestIndex = VertexIndex;
                }
            }
            if (BestIndex == INDEX_NONE || BestCollinearity > 0.01)
            {
                return false;
            }
            UniqueVertices.RemoveAt(BestIndex, EAllowShrinking::No);
        }

        if (UniqueVertices.Num() != 4)
        {
            return false;
        }
        if (FVector::DotProduct(
                FVector::CrossProduct(
                    UniqueVertices[1].Position - UniqueVertices[0].Position,
                    UniqueVertices[2].Position - UniqueVertices[0].Position),
                FaceNormal) < 0.0f)
        {
            Swap(UniqueVertices[1], UniqueVertices[3]);
        }
        for (int32 CornerIndex = 0; CornerIndex < 4; ++CornerIndex)
        {
            OutCorners[CornerIndex] = UniqueVertices[CornerIndex];
        }
        return true;
    }

    void BuildOriginalGlassFragments(
        const TArray<FRedFactionGlassTriangle>& SourceTriangles,
        const FRedFactionGlassPipelineProfile& Profile,
        FRandomStream& Stream,
        TArray<FRedFactionOriginalGlassFragment>& OutFragments)
    {
        OutFragments.Reset();
        FGlassPaneVertex Corners[4];
        if (!ResolveOrderedGlassQuad(SourceTriangles, Corners))
        {
            OutFragments.Reserve(SourceTriangles.Num());
            for (const FRedFactionGlassTriangle& Triangle : SourceTriangles)
            {
                if (TriangleArea(Triangle) <
                    MinimumOriginalShardAreaSquareCentimeters)
                {
                    continue;
                }
                FRedFactionOriginalGlassFragment& Fragment =
                    OutFragments.AddDefaulted_GetRef();
                Fragment.VertexCount = 3;
                for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
                {
                    Fragment.WorldPositions[VertexIndex] =
                        Triangle.WorldPositions[VertexIndex];
                    Fragment.UV0[VertexIndex] = Triangle.UV0[VertexIndex];
                    Fragment.VertexColors[VertexIndex] = FLinearColor::White;
                }
            }
            return;
        }

        const float ULengthCentimeters = FMath::Max(
            FVector::Distance(Corners[0].Position, Corners[1].Position),
            FVector::Distance(Corners[3].Position, Corners[2].Position));
        const float VLengthCentimeters = FMath::Max(
            FVector::Distance(Corners[0].Position, Corners[3].Position),
            FVector::Distance(Corners[1].Position, Corners[2].Position));
        const int32 UVertexCount = FMath::Clamp(
            FMath::FloorToInt(
                ULengthCentimeters *
                Profile.OriginalGridDivisionsPerMeter / 100.0f) + 2,
            2,
            Profile.MaximumOriginalGridVerticesPerAxis);
        const int32 VVertexCount = FMath::Clamp(
            FMath::FloorToInt(
                VLengthCentimeters *
                Profile.OriginalGridDivisionsPerMeter / 100.0f) + 2,
            2,
            Profile.MaximumOriginalGridVerticesPerAxis);
        const int32 USegmentCount = UVertexCount - 1;
        const int32 VSegmentCount = VVertexCount - 1;
        const bool bUseGeneratedUv =
            Corners[0].UV.Equals(Corners[1].UV) &&
            Corners[0].UV.Equals(Corners[2].UV) &&
            Corners[0].UV.Equals(Corners[3].UV);

        TArray<FGlassPaneVertex> Grid;
        Grid.SetNum(UVertexCount * VVertexCount);
        for (int32 VIndex = 0; VIndex < VVertexCount; ++VIndex)
        {
            for (int32 UIndex = 0; UIndex < UVertexCount; ++UIndex)
            {
                float U = static_cast<float>(UIndex) / USegmentCount;
                float V = static_cast<float>(VIndex) / VSegmentCount;
                if (UIndex > 0 && UIndex < UVertexCount - 1)
                {
                    U += Stream.FRandRange(
                        -Profile.OriginalGridJitterFraction,
                        Profile.OriginalGridJitterFraction) / USegmentCount;
                }
                if (VIndex > 0 && VIndex < VVertexCount - 1)
                {
                    V += Stream.FRandRange(
                        -Profile.OriginalGridJitterFraction,
                        Profile.OriginalGridJitterFraction) / VSegmentCount;
                }
                Grid[VIndex * UVertexCount + UIndex] = InterpolateQuadVertex(
                    Corners,
                    FMath::Clamp(U, 0.0f, 1.0f),
                    FMath::Clamp(V, 0.0f, 1.0f),
                    bUseGeneratedUv);
            }
        }

        OutFragments.Reserve(USegmentCount * VSegmentCount);
        for (int32 VIndex = 0; VIndex < VSegmentCount; ++VIndex)
        {
            for (int32 UIndex = 0; UIndex < USegmentCount; ++UIndex)
            {
                const int32 GridIndices[4] = {
                    VIndex * UVertexCount + UIndex,
                    VIndex * UVertexCount + UIndex + 1,
                    (VIndex + 1) * UVertexCount + UIndex + 1,
                    (VIndex + 1) * UVertexCount + UIndex};
                FRedFactionOriginalGlassFragment Fragment;
                for (int32 CornerIndex = 0; CornerIndex < 4; ++CornerIndex)
                {
                    const FGlassPaneVertex& Vertex = Grid[GridIndices[CornerIndex]];
                    Fragment.WorldPositions[CornerIndex] = Vertex.Position;
                    Fragment.UV0[CornerIndex] = Vertex.UV;
                    Fragment.VertexColors[CornerIndex] = FLinearColor::White;
                }
                if (OriginalFragmentArea(Fragment) >=
                    MinimumOriginalShardAreaSquareCentimeters)
                {
                    OutFragments.Add(MoveTemp(Fragment));
                }
            }
        }
    }

    void GatherOwnedGlassShards(
        UWorld* World,
        const ARedFactionImportedLevelActor* LevelActor,
        const bool bBoundedRegistryOnly,
        TArray<ARedFactionGlassShardActor*>& OutShards)
    {
        OutShards.Reset();
        if (!World || !LevelActor)
        {
            return;
        }
        for (TActorIterator<ARedFactionGlassShardActor> It(World); It; ++It)
        {
            ARedFactionGlassShardActor* Shard = *It;
            if (IsValid(Shard) && Shard->GetOwner() == LevelActor &&
                (!bBoundedRegistryOnly || Shard->UsesBoundedGlassRegistry()))
            {
                OutShards.Add(Shard);
            }
        }
        OutShards.Sort([](
            const ARedFactionGlassShardActor& A,
            const ARedFactionGlassShardActor& B)
        {
            return A.GetGameTimeSinceCreation() > B.GetGameTimeSinceCreation();
        });
    }

    void ReserveGlassShardCapacity(
        UWorld* World,
        ARedFactionImportedLevelActor* LevelActor,
        const int32 RequestedShardCount,
        const int32 NewBucketId,
        const FRedFactionGlassPipelineProfile& Profile)
    {
        TArray<ARedFactionGlassShardActor*> ExistingShards;
        GatherOwnedGlassShards(World, LevelActor, true, ExistingShards);

        TSet<int32> ActiveBuckets;
        for (const ARedFactionGlassShardActor* Shard : ExistingShards)
        {
            if (Shard->GetBucketId() != INDEX_NONE)
            {
                ActiveBuckets.Add(Shard->GetBucketId());
            }
        }
        if (NewBucketId != INDEX_NONE &&
            !ActiveBuckets.Contains(NewBucketId) &&
            ActiveBuckets.Num() >= Profile.MaximumShardBuckets)
        {
            const int32 OldestBucket = ExistingShards.IsEmpty()
                ? INDEX_NONE
                : ExistingShards[0]->GetBucketId();
            for (ARedFactionGlassShardActor* Shard : ExistingShards)
            {
                if (IsValid(Shard) && Shard->GetBucketId() == OldestBucket)
                {
                    Shard->Destroy();
                }
            }
            GatherOwnedGlassShards(World, LevelActor, true, ExistingShards);
        }

        const int32 RequiredEvictions = FMath::Max(
            ExistingShards.Num() + RequestedShardCount -
                Profile.MaximumActiveShards,
            0);
        int32 EvictedShardCount = 0;
        for (int32 Pass = 0;
             Pass < 2 && EvictedShardCount < RequiredEvictions;
             ++Pass)
        {
            for (ARedFactionGlassShardActor* Shard : ExistingShards)
            {
                if (EvictedShardCount >= RequiredEvictions)
                {
                    break;
                }
                const bool bMatchesRequestedBucket =
                    Shard && Shard->GetBucketId() == NewBucketId;
                if (!IsValid(Shard) ||
                    (Pass == 0 && bMatchesRequestedBucket) ||
                    (Pass == 1 && !bMatchesRequestedBucket))
                {
                    continue;
                }
                Shard->Destroy();
                ++EvictedShardCount;
            }
        }
    }

    FRedFactionGlassTriangle MakeGlassTriangleWedge(
        const FRedFactionGlassTriangle& Source,
        const int32 EdgeIndex)
    {
        FRedFactionGlassTriangle Result;
        const int32 NextIndex = (EdgeIndex + 1) % 3;
        Result.WorldPositions[0] = Source.WorldPositions[EdgeIndex];
        Result.WorldPositions[1] = Source.WorldPositions[NextIndex];
        Result.WorldPositions[2] = AverageTrianglePosition(Source);
        Result.UV0[0] = Source.UV0[EdgeIndex];
        Result.UV0[1] = Source.UV0[NextIndex];
        Result.UV0[2] = AverageTriangleUv(Source);
        Result.VertexColors[0] = Source.VertexColors[EdgeIndex];
        Result.VertexColors[1] = Source.VertexColors[NextIndex];
        Result.VertexColors[2] = AverageTriangleColor(Source);
        Result.TextureName = Source.TextureName;
        return Result;
    }

    void SplitGlassTriangleAlongLongestEdge(
        const FRedFactionGlassTriangle& Source,
        const float EdgeFraction,
        FRedFactionGlassTriangle& OutFirst,
        FRedFactionGlassTriangle& OutSecond)
    {
        int32 LongestEdgeIndex = 0;
        double LongestEdgeLengthSquared = -1.0;
        for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
        {
            const int32 NextIndex = (EdgeIndex + 1) % 3;
            const double EdgeLengthSquared = FVector::DistSquared(
                Source.WorldPositions[EdgeIndex],
                Source.WorldPositions[NextIndex]);
            if (EdgeLengthSquared > LongestEdgeLengthSquared)
            {
                LongestEdgeLengthSquared = EdgeLengthSquared;
                LongestEdgeIndex = EdgeIndex;
            }
        }

        const int32 NextIndex = (LongestEdgeIndex + 1) % 3;
        const int32 OppositeIndex = (LongestEdgeIndex + 2) % 3;
        const float SafeFraction = FMath::Clamp(EdgeFraction, 0.25f, 0.75f);
        const FVector SplitPosition = FMath::Lerp(
            Source.WorldPositions[LongestEdgeIndex],
            Source.WorldPositions[NextIndex],
            SafeFraction);
        const FVector2D SplitUv = FMath::Lerp(
            Source.UV0[LongestEdgeIndex],
            Source.UV0[NextIndex],
            SafeFraction);
        const FLinearColor SplitColor = FMath::Lerp(
            Source.VertexColors[LongestEdgeIndex],
            Source.VertexColors[NextIndex],
            SafeFraction);

        OutFirst = FRedFactionGlassTriangle();
        OutFirst.WorldPositions[0] =
            Source.WorldPositions[LongestEdgeIndex];
        OutFirst.WorldPositions[1] = SplitPosition;
        OutFirst.WorldPositions[2] = Source.WorldPositions[OppositeIndex];
        OutFirst.UV0[0] = Source.UV0[LongestEdgeIndex];
        OutFirst.UV0[1] = SplitUv;
        OutFirst.UV0[2] = Source.UV0[OppositeIndex];
        OutFirst.VertexColors[0] = Source.VertexColors[LongestEdgeIndex];
        OutFirst.VertexColors[1] = SplitColor;
        OutFirst.VertexColors[2] = Source.VertexColors[OppositeIndex];
        OutFirst.TextureName = Source.TextureName;

        OutSecond = FRedFactionGlassTriangle();
        OutSecond.WorldPositions[0] = SplitPosition;
        OutSecond.WorldPositions[1] = Source.WorldPositions[NextIndex];
        OutSecond.WorldPositions[2] = Source.WorldPositions[OppositeIndex];
        OutSecond.UV0[0] = SplitUv;
        OutSecond.UV0[1] = Source.UV0[NextIndex];
        OutSecond.UV0[2] = Source.UV0[OppositeIndex];
        OutSecond.VertexColors[0] = SplitColor;
        OutSecond.VertexColors[1] = Source.VertexColors[NextIndex];
        OutSecond.VertexColors[2] = Source.VertexColors[OppositeIndex];
        OutSecond.TextureName = Source.TextureName;
    }

    void BuildAdaptiveUnrealGlassFragments(
        const TArray<FRedFactionGlassTriangle>& SourceTriangles,
        const FRedFactionGlassPipelineProfile& Profile,
        const int32 RandomSeed,
        TArray<FRedFactionGlassTriangle>& OutFragments)
    {
        OutFragments.Reset();
        if (Profile.MaximumChaosShardsPerBreak <= 0)
        {
            return;
        }

        TArray<FRedFactionGlassTriangle> InitialFragments;
        InitialFragments.Reserve(SourceTriangles.Num() * 3);
        double TotalPaneAreaSquareCentimeters = 0.0;
        for (const FRedFactionGlassTriangle& SourceTriangle : SourceTriangles)
        {
            const float SourceArea = TriangleArea(SourceTriangle);
            if (!FMath::IsFinite(SourceArea) ||
                SourceArea < MinimumChaosShardAreaSquareCentimeters)
            {
                continue;
            }
            TotalPaneAreaSquareCentimeters += SourceArea;
            for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
            {
                InitialFragments.Add(
                    MakeGlassTriangleWedge(SourceTriangle, EdgeIndex));
            }
        }
        if (InitialFragments.IsEmpty())
        {
            return;
        }

        const int32 MaximumFragmentCount =
            Profile.MaximumChaosShardsPerBreak;
        if (InitialFragments.Num() > MaximumFragmentCount)
        {
            // Preserve the old bounded presentation contract while sampling
            // the entire pane instead of biasing the first decoded faces.
            OutFragments.Reserve(MaximumFragmentCount);
            if (MaximumFragmentCount == 1)
            {
                OutFragments.Add(InitialFragments[0]);
                return;
            }
            for (int32 FragmentIndex = 0;
                 FragmentIndex < MaximumFragmentCount;
                 ++FragmentIndex)
            {
                const int32 SourceIndex = static_cast<int32>(
                    static_cast<int64>(FragmentIndex) *
                        (InitialFragments.Num() - 1) /
                    (MaximumFragmentCount - 1));
                OutFragments.Add(InitialFragments[SourceIndex]);
            }
            return;
        }

        OutFragments = MoveTemp(InitialFragments);
        const double TargetAreaSquareCentimeters = FMath::Max(
            static_cast<double>(
                Profile.UnrealTargetShardAreaSquareCentimeters),
            static_cast<double>(MinimumChaosShardAreaSquareCentimeters));
        const int32 DesiredFragmentCount = FMath::Clamp(
            FMath::CeilToInt(
                TotalPaneAreaSquareCentimeters /
                TargetAreaSquareCentimeters),
            OutFragments.Num(),
            MaximumFragmentCount);
        OutFragments.Reserve(DesiredFragmentCount);

        // A dedicated fracture stream means changing shard motion later cannot
        // alter the generated topology for the same replicated break seed.
        FRandomStream FractureStream(
            HashCombineFast(RandomSeed, 0x47534C53u));
        while (OutFragments.Num() < DesiredFragmentCount)
        {
            int32 LargestFragmentIndex = INDEX_NONE;
            float LargestFragmentArea = -1.0f;
            for (int32 FragmentIndex = 0;
                 FragmentIndex < OutFragments.Num();
                 ++FragmentIndex)
            {
                const float FragmentArea =
                    TriangleArea(OutFragments[FragmentIndex]);
                if (FMath::IsFinite(FragmentArea) &&
                    FragmentArea > LargestFragmentArea)
                {
                    LargestFragmentArea = FragmentArea;
                    LargestFragmentIndex = FragmentIndex;
                }
            }
            if (LargestFragmentIndex == INDEX_NONE ||
                LargestFragmentArea <= 0.0f)
            {
                break;
            }

            FRedFactionGlassTriangle First;
            FRedFactionGlassTriangle Second;
            SplitGlassTriangleAlongLongestEdge(
                OutFragments[LargestFragmentIndex],
                FractureStream.FRandRange(0.38f, 0.62f),
                First,
                Second);
            OutFragments[LargestFragmentIndex] = MoveTemp(First);
            OutFragments.Add(MoveTemp(Second));
        }
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealChaosGlassShardContractTest,
    "UnrealRed.Glass.UnrealChaosShardContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealChaosGlassShardContractTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);

    FRedFactionGlassTriangle Triangle;
    Triangle.WorldPositions[0] = FVector(0.0, 0.0, 100.0);
    Triangle.WorldPositions[1] = FVector(100.0, 0.0, 100.0);
    Triangle.WorldPositions[2] = FVector(0.0, 100.0, 100.0);
    Triangle.UV0[0] = FVector2D(0.0, 0.0);
    Triangle.UV0[1] = FVector2D(1.0, 0.0);
    Triangle.UV0[2] = FVector2D(0.0, 1.0);
    Triangle.VertexColors[0] = FLinearColor::Red;
    Triangle.VertexColors[1] = FLinearColor::Green;
    Triangle.VertexColors[2] = FLinearColor::Blue;
    Triangle.TextureName = TEXT("unreal_glass_contract.tga");

    FRedFactionGlassTriangle OppositeTriangle;
    OppositeTriangle.WorldPositions[0] = FVector(100.0, 0.0, 100.0);
    OppositeTriangle.WorldPositions[1] = FVector(100.0, 100.0, 100.0);
    OppositeTriangle.WorldPositions[2] = FVector(0.0, 100.0, 100.0);
    OppositeTriangle.UV0[0] = FVector2D(1.0, 0.0);
    OppositeTriangle.UV0[1] = FVector2D(1.0, 1.0);
    OppositeTriangle.UV0[2] = FVector2D(0.0, 1.0);
    OppositeTriangle.VertexColors[0] = FLinearColor::Green;
    OppositeTriangle.VertexColors[1] = FLinearColor::White;
    OppositeTriangle.VertexColors[2] = FLinearColor::Blue;
    OppositeTriangle.TextureName = Triangle.TextureName;

    const FRedFactionGlassPipelineProfile UnrealProfile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Unreal);
    const TArray<FRedFactionGlassTriangle> PaneTriangles = {
        Triangle,
        OppositeTriangle};
    TArray<FRedFactionGlassTriangle> AdaptiveFragments;
    BuildAdaptiveUnrealGlassFragments(
        PaneTriangles,
        UnrealProfile,
        8675309,
        AdaptiveFragments);
    TestEqual(
        TEXT("A one-square-meter pane adaptively fractures into sixteen shards"),
        AdaptiveFragments.Num(),
        16);

    double AdaptiveArea = 0.0;
    bool bAllFragmentsRemainOnPane = true;
    bool bAllFragmentsRetainSourceAttributes = true;
    for (const FRedFactionGlassTriangle& Fragment : AdaptiveFragments)
    {
        AdaptiveArea += TriangleArea(Fragment);
        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            const FVector& Position = Fragment.WorldPositions[VertexIndex];
            const FVector2D& Uv = Fragment.UV0[VertexIndex];
            bAllFragmentsRemainOnPane &=
                Position.X >= -KINDA_SMALL_NUMBER &&
                Position.X <= 100.0 + KINDA_SMALL_NUMBER &&
                Position.Y >= -KINDA_SMALL_NUMBER &&
                Position.Y <= 100.0 + KINDA_SMALL_NUMBER &&
                FMath::IsNearlyEqual(Position.Z, 100.0);
            bAllFragmentsRetainSourceAttributes &=
                Uv.X >= -KINDA_SMALL_NUMBER &&
                Uv.X <= 1.0 + KINDA_SMALL_NUMBER &&
                Uv.Y >= -KINDA_SMALL_NUMBER &&
                Uv.Y <= 1.0 + KINDA_SMALL_NUMBER &&
                Fragment.TextureName == Triangle.TextureName;
        }
        bAllFragmentsRetainSourceAttributes &=
            TriangleArea(Fragment) > 0.0f;
    }
    TestTrue(
        TEXT("Adaptive subdivision exactly conserves the source pane area"),
        FMath::IsNearlyEqual(AdaptiveArea, 10000.0, 0.01));
    TestTrue(
        TEXT("Every adaptive shard remains inside the source pane"),
        bAllFragmentsRemainOnPane);
    TestTrue(
        TEXT("Every adaptive shard retains valid source UVs and texture"),
        bAllFragmentsRetainSourceAttributes);

    TArray<FRedFactionGlassTriangle> RepeatedFragments;
    BuildAdaptiveUnrealGlassFragments(
        PaneTriangles,
        UnrealProfile,
        8675309,
        RepeatedFragments);
    bool bRepeatedSeedMatches =
        RepeatedFragments.Num() == AdaptiveFragments.Num();
    for (int32 FragmentIndex = 0;
         bRepeatedSeedMatches && FragmentIndex < AdaptiveFragments.Num();
         ++FragmentIndex)
    {
        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            bRepeatedSeedMatches &=
                RepeatedFragments[FragmentIndex]
                    .WorldPositions[VertexIndex]
                    .Equals(
                        AdaptiveFragments[FragmentIndex]
                            .WorldPositions[VertexIndex],
                        0.0);
        }
    }
    TestTrue(
        TEXT("The same break seed reproduces identical shard topology"),
        bRepeatedSeedMatches);

    TArray<FRedFactionGlassTriangle> AlternateSeedFragments;
    BuildAdaptiveUnrealGlassFragments(
        PaneTriangles,
        UnrealProfile,
        8675310,
        AlternateSeedFragments);
    bool bAlternateSeedChangesTopology =
        AlternateSeedFragments.Num() == AdaptiveFragments.Num();
    bool bFoundAlternateVertex = false;
    for (int32 FragmentIndex = 0;
         bAlternateSeedChangesTopology &&
             !bFoundAlternateVertex &&
             FragmentIndex < AdaptiveFragments.Num();
         ++FragmentIndex)
    {
        for (int32 VertexIndex = 0; VertexIndex < 3; ++VertexIndex)
        {
            if (!AlternateSeedFragments[FragmentIndex]
                    .WorldPositions[VertexIndex]
                    .Equals(
                        AdaptiveFragments[FragmentIndex]
                            .WorldPositions[VertexIndex],
                        KINDA_SMALL_NUMBER))
            {
                bFoundAlternateVertex = true;
                break;
            }
        }
    }
    TestTrue(
        TEXT("A different break seed changes the irregular fracture topology"),
        bAlternateSeedChangesTopology && bFoundAlternateVertex);

    FRedFactionGlassTriangle SmallTriangle = Triangle;
    SmallTriangle.WorldPositions[1] = FVector(1.0, 0.0, 100.0);
    SmallTriangle.WorldPositions[2] = FVector(0.0, 1.0, 100.0);
    TArray<FRedFactionGlassTriangle> SmallFragments;
    BuildAdaptiveUnrealGlassFragments(
        {SmallTriangle},
        UnrealProfile,
        7,
        SmallFragments);
    TestEqual(
        TEXT("A small valid pane retains the three-shard minimum fracture"),
        SmallFragments.Num(),
        3);

    TArray<FRedFactionGlassTriangle> OversizedSourceSet;
    OversizedSourceSet.Reserve(65);
    for (int32 SourceIndex = 0; SourceIndex < 65; ++SourceIndex)
    {
        FRedFactionGlassTriangle ShiftedTriangle = Triangle;
        for (FVector& Position : ShiftedTriangle.WorldPositions)
        {
            Position.X += SourceIndex * 200.0;
        }
        OversizedSourceSet.Add(MoveTemp(ShiftedTriangle));
    }
    TArray<FRedFactionGlassTriangle> CappedFragments;
    BuildAdaptiveUnrealGlassFragments(
        OversizedSourceSet,
        UnrealProfile,
        42,
        CappedFragments);
    TestEqual(
        TEXT("An oversized pane presentation fills but never exceeds the Chaos shard cap"),
        CappedFragments.Num(),
        UnrealProfile.MaximumChaosShardsPerBreak);

    FRedFactionMeshSection Section;
    TArray<FVector> CollisionConvex;
    BuildUnrealChaosPrismSection(
        Triangle,
        AverageTrianglePosition(Triangle),
        1.5f,
        Section,
        CollisionConvex);
    TestEqual(
        TEXT("A hard-edged Chaos prism owns distinct face vertices"),
        Section.Positions.Num(),
        18);
    TestEqual(
        TEXT("Every hard-edge vertex owns a face normal"),
        Section.Normals.Num(),
        18);
    TestEqual(
        TEXT("Every hard-edge vertex owns a stable UV"),
        Section.UV0.Num(),
        18);
    TestEqual(
        TEXT("Every hard-edge vertex retains a source color"),
        Section.VertexColors.Num(),
        18);
    TestEqual(
        TEXT("The closed triangular prism uses eight triangles"),
        Section.Indices.Num(),
        24);
    TestEqual(
        TEXT("Chaos collision remains a six-corner convex prism"),
        CollisionConvex.Num(),
        6);
    TestEqual(
        TEXT("Explicitly closed Chaos glass does not use a two-sided material"),
        Section.DoubleSidedTriangleCount,
        0);
    TestTrue(
        TEXT("The source-facing vertices retain the pane normal"),
        Section.Normals[0].Equals(FVector::UpVector) &&
            Section.Normals[1].Equals(FVector::UpVector) &&
            Section.Normals[2].Equals(FVector::UpVector));
    TestTrue(
        TEXT("The rear-facing vertices retain the opposite pane normal"),
        Section.Normals[3].Equals(-FVector::UpVector) &&
            Section.Normals[4].Equals(-FVector::UpVector) &&
            Section.Normals[5].Equals(-FVector::UpVector));

    bool bAllFaceWindingsMatchNormals = true;
    for (int32 IndexOffset = 0;
         IndexOffset + 2 < Section.Indices.Num();
         IndexOffset += 3)
    {
        const int32 I0 = Section.Indices[IndexOffset];
        const int32 I1 = Section.Indices[IndexOffset + 1];
        const int32 I2 = Section.Indices[IndexOffset + 2];
        const FVector WindingNormal = FVector::CrossProduct(
            Section.Positions[I1] - Section.Positions[I0],
            Section.Positions[I2] - Section.Positions[I0]).GetSafeNormal();
        bAllFaceWindingsMatchNormals &= FVector::DotProduct(
            WindingNormal,
            Section.Normals[I0]) > 0.999f;
    }
    TestTrue(
        TEXT("Every closed-prism face winds toward its authored hard normal"),
        bAllFaceWindingsMatchNormals);

    bool bAllSideFacesAreHardEdged = true;
    bool bAllSideUvsHaveArea = true;
    for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
    {
        const int32 BaseVertex = 6 + EdgeIndex * 4;
        const FVector& SideNormal = Section.Normals[BaseVertex];
        bAllSideFacesAreHardEdged &=
            !SideNormal.IsNearlyZero() &&
            FMath::IsNearlyZero(
                FVector::DotProduct(SideNormal, FVector::UpVector),
                KINDA_SMALL_NUMBER);
        bAllSideUvsHaveArea &= !FMath::IsNearlyZero(
            FVector2D::CrossProduct(
                Section.UV0[BaseVertex + 3] - Section.UV0[BaseVertex],
                Section.UV0[BaseVertex + 1] - Section.UV0[BaseVertex]));
    }
    TestTrue(
        TEXT("Cut edges use independent normals perpendicular to the pane"),
        bAllSideFacesAreHardEdged);
    TestTrue(
        TEXT("Cut edges continue the pane texels with non-degenerate UVs"),
        bAllSideUvsHaveArea);

    TestTrue(
        TEXT("Sub-threshold Unreal glass contacts remain silent"),
        FMath::IsNearlyZero(ResolveUnrealGlassImpactVolume(124.99f)));
    TestTrue(
        TEXT("The Unreal glass impact threshold starts at bounded volume"),
        FMath::IsNearlyEqual(
            ResolveUnrealGlassImpactVolume(125.0f),
            UnrealGlassMinimumImpactVolume));
    TestTrue(
        TEXT("A one-thousand-centimeter impact reaches full volume"),
        FMath::IsNearlyEqual(
            ResolveUnrealGlassImpactVolume(1000.0f),
            1.0f));
    TestFalse(
        TEXT("Fast moving Chaos glass remains awake after an early bounce"),
        ShouldSettleUnrealGlassShard(
            0.4f,
            FVector(100.0, 0.0, 0.0),
            FVector(90.0, 0.0, 0.0)));
    TestTrue(
        TEXT("Slow linear and angular Chaos motion settles immediately"),
        ShouldSettleUnrealGlassShard(
            0.4f,
            FVector(49.0, 0.0, 0.0),
            FVector(30.0, 0.0, 0.0)));
    TestTrue(
        TEXT("Repeated bounces settle after restitution decays below RF's floor"),
        ShouldSettleUnrealGlassShard(
            0.049f,
            FVector(1000.0, 0.0, 0.0),
            FVector(720.0, 0.0, 0.0)));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalGlassLiquidAndDropContractTest,
    "UnrealRed.Glass.OriginalLiquidAndDropContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalGlassLiquidAndDropContractTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    const FRedFactionGlassPipelineProfile Profile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);

    TArray<FRedFactionRoomGeometry> Rooms;
    FRedFactionRoomGeometry& LiquidRoom = Rooms.AddDefaulted_GetRef();
    LiquidRoom.bLiquidRoom = true;
    LiquidRoom.BoundsMin = FVector(0.0f, 0.0f, 0.0f);
    LiquidRoom.BoundsMax = FVector(1000.0f, 800.0f, 700.0f);
    LiquidRoom.LiquidDepth = 400.0f;
    TestTrue(
        TEXT("A decoded liquid-room point below its surface is submerged"),
        IsPointInsideDecodedGlassLiquid(
            Rooms,
            FVector(500.0f, 400.0f, 399.0f)));
    TestTrue(
        TEXT("The decoded liquid surface itself remains submerged"),
        IsPointInsideDecodedGlassLiquid(
            Rooms,
            FVector(500.0f, 400.0f, 400.0f)));
    TestFalse(
        TEXT("A point above the decoded liquid surface is not submerged"),
        IsPointInsideDecodedGlassLiquid(
            Rooms,
            FVector(500.0f, 400.0f, 401.0f)));
    TestFalse(
        TEXT("A point outside the liquid room bounds is not submerged"),
        IsPointInsideDecodedGlassLiquid(
            Rooms,
            FVector(1001.0f, 400.0f, 200.0f)));

    FVector LiquidEntryPoint = FVector::ZeroVector;
    float LiquidEntryAlpha = 0.0f;
    TestTrue(
        TEXT("A downward pane-cell segment resolves the decoded liquid surface entry"),
        ResolveDecodedGlassLiquidSurfaceEntry(
            Rooms,
            FVector(500.0f, 400.0f, 500.0f),
            FVector(500.0f, 400.0f, 300.0f),
            LiquidEntryPoint,
            LiquidEntryAlpha));
    TestTrue(
        TEXT("The liquid entry point lies on the room's decoded depth plane"),
        LiquidEntryPoint.Equals(
            FVector(500.0f, 400.0f, 400.0f),
            0.0001f));
    TestTrue(
        TEXT("The liquid entry retains its position along the pane-cell sweep"),
        FMath::IsNearlyEqual(LiquidEntryAlpha, 0.5f, 0.0001f));
    TestTrue(
        TEXT("A segment ending exactly on the liquid surface still enters it"),
        ResolveDecodedGlassLiquidSurfaceEntry(
            Rooms,
            FVector(500.0f, 400.0f, 500.0f),
            FVector(500.0f, 400.0f, 400.0f),
            LiquidEntryPoint,
            LiquidEntryAlpha));
    TestTrue(
        TEXT("An exact-end liquid entry retains segment alpha one"),
        FMath::IsNearlyEqual(LiquidEntryAlpha, 1.0f, 0.0001f));
    TestFalse(
        TEXT("A pane cell already on the liquid surface does not enter it again"),
        ResolveDecodedGlassLiquidSurfaceEntry(
            Rooms,
            FVector(500.0f, 400.0f, 400.0f),
            FVector(500.0f, 400.0f, 300.0f),
            LiquidEntryPoint,
            LiquidEntryAlpha));
    TestFalse(
        TEXT("An upward liquid exit does not present an entry splash"),
        ResolveDecodedGlassLiquidSurfaceEntry(
            Rooms,
            FVector(500.0f, 400.0f, 300.0f),
            FVector(500.0f, 400.0f, 500.0f),
            LiquidEntryPoint,
            LiquidEntryAlpha));
    TestFalse(
        TEXT("A downward crossing outside the room footprint is ignored"),
        ResolveDecodedGlassLiquidSurfaceEntry(
            Rooms,
            FVector(1001.0f, 400.0f, 500.0f),
            FVector(1001.0f, 400.0f, 300.0f),
            LiquidEntryPoint,
            LiquidEntryAlpha));

    FRedFactionRoomGeometry& HigherLiquidRoom =
        Rooms.AddDefaulted_GetRef();
    HigherLiquidRoom.bLiquidRoom = true;
    HigherLiquidRoom.BoundsMin = FVector(0.0f, 0.0f, 0.0f);
    HigherLiquidRoom.BoundsMax = FVector(1000.0f, 800.0f, 700.0f);
    HigherLiquidRoom.LiquidDepth = 450.0f;
    TestTrue(
        TEXT("Overlapping decoded liquid rooms still resolve an entry"),
        ResolveDecodedGlassLiquidSurfaceEntry(
            Rooms,
            FVector(500.0f, 400.0f, 500.0f),
            FVector(500.0f, 400.0f, 300.0f),
            LiquidEntryPoint,
            LiquidEntryAlpha));
    TestTrue(
        TEXT("The earliest liquid surface wins an overlapping-room sweep"),
        LiquidEntryPoint.Equals(
            FVector(500.0f, 400.0f, 450.0f),
            0.0001f) &&
            FMath::IsNearlyEqual(LiquidEntryAlpha, 0.25f, 0.0001f));

    FOriginalGlassLiquidSurfaceEntry EntryContract;
    EntryContract.bEntered = true;
    EntryContract.WorldPoint = FVector(100.0f, 200.0f, 300.0f);
    EntryContract.SegmentAlpha = 0.5f;
    TestTrue(
        TEXT("A liquid entry without a solid hit remains presentable"),
        DoesOriginalGlassLiquidEntryPrecedeBlockingHit(
            EntryContract,
            false,
            1.0f));
    TestFalse(
        TEXT("A nearer ordinary solid suppresses a splash behind it"),
        DoesOriginalGlassLiquidEntryPrecedeBlockingHit(
            EntryContract,
            true,
            0.25f));
    TestTrue(
        TEXT("A liquid entry before a deeper solid remains presentable"),
        DoesOriginalGlassLiquidEntryPrecedeBlockingHit(
            EntryContract,
            true,
            0.75f));
    TestTrue(
        TEXT("A coincident decoded entry identifies the liquid surface trace hit"),
        IsOriginalGlassLiquidSurfaceBlockingHit(
            EntryContract,
            true,
            FVector(100.0f, 200.0f, 300.5f)));
    TestFalse(
        TEXT("A deeper ordinary solid is not mistaken for the liquid surface"),
        IsOriginalGlassLiquidSurfaceBlockingHit(
            EntryContract,
            true,
            FVector(100.0f, 200.0f, 302.0f)));

    TestFalse(
        TEXT("RF excludes the exact 200 cm/s boundary from Glass Drop accumulation"),
        IsOriginalGlassDropImpactEligible(false, 200.0f, Profile));
    TestTrue(
        TEXT("RF accumulates a non-liquid hard contact above 200 cm/s"),
        IsOriginalGlassDropImpactEligible(false, 200.01f, Profile));
    TestFalse(
        TEXT("RF excludes submerged hard contacts from Glass Drop accumulation"),
        IsOriginalGlassDropImpactEligible(true, 1000.0f, Profile));

    const FVector DryTravelEnd = ResolveOriginalGlassTravelEnd(
        FVector::ZeroVector,
        FVector(1000.0f, 0.0f, 0.0f),
        FVector(0.0f, 0.0f, -980.0f),
        0.1f,
        1.0f);
    const FVector SubmergedTravelEnd = ResolveOriginalGlassTravelEnd(
        FVector::ZeroVector,
        FVector(1000.0f, 0.0f, 0.0f),
        FVector(0.0f, 0.0f, -980.0f),
        0.1f,
        Profile.OriginalLiquidMotionScale);
    TestTrue(
        TEXT("Submerged Original cells travel exactly one fifth of the dry displacement"),
        SubmergedTravelEnd.Equals(
            DryTravelEnd * 0.2f,
            0.0001f));

    const FVector ExpectedLocation(100.0f, 200.0f, 300.0f);
    const FOriginalGlassDropPresentation FiveContactPresentation =
        ResolveOriginalGlassDropPresentation(
            5,
            3000.0f,
            ExpectedLocation * 5.0f,
            0.25f,
            Profile);
    TestFalse(
        TEXT("Five hard contacts do not trigger Glass Drop"),
        FiveContactPresentation.bShouldPlay);

    const FOriginalGlassDropPresentation SixContactPresentation =
        ResolveOriginalGlassDropPresentation(
            6,
            3600.0f,
            ExpectedLocation * 6.0f,
            0.25f,
            Profile);
    TestTrue(
        TEXT("Six hard contacts trigger one aggregate Glass Drop"),
        SixContactPresentation.bShouldPlay);
    TestTrue(
        TEXT("Glass Drop uses the average hard-contact position"),
        SixContactPresentation.WorldLocation.Equals(
            ExpectedLocation,
            0.001f));
    TestTrue(
        TEXT("Glass Drop volume is half plus half normalized average speed"),
        FMath::IsNearlyEqual(
            SixContactPresentation.VolumeMultiplier,
            0.8f,
            0.0001f));
    TestTrue(
        TEXT("Glass Drop cooldown shrinks with aggregate contact density"),
        FMath::IsNearlyEqual(
            SixContactPresentation.CooldownSeconds,
            0.0484375f,
            0.0001f));

    const FOriginalGlassDropPresentation FullDensityPresentation =
        ResolveOriginalGlassDropPresentation(
            192,
            192000.0f,
            ExpectedLocation * 192.0f,
            1.0f,
            Profile);
    TestTrue(
        TEXT("The RF speed cap bounds aggregate Glass Drop volume at one"),
        FMath::IsNearlyEqual(
            FullDensityPresentation.VolumeMultiplier,
            1.0f));
    TestTrue(
        TEXT("A 192-contact aggregate removes the randomized cooldown"),
        FMath::IsNearlyZero(
            FullDensityPresentation.CooldownSeconds));

    FOriginalGlassContactFrameState ContactFrameState;
    for (int32 ShardIndex = 1;
         ShardIndex < OriginalGlassContactCadence;
         ++ShardIndex)
    {
        TestFalse(
            TEXT("RF defers contact sampling before active pane cell 32"),
            ShouldSampleOriginalGlassContact(ContactFrameState, 100));
    }
    TestTrue(
        TEXT("RF samples exactly active pane cell 32"),
        ShouldSampleOriginalGlassContact(ContactFrameState, 100));
    TestFalse(
        TEXT("RF resets the cadence after sampling cell 32"),
        ShouldSampleOriginalGlassContact(ContactFrameState, 100));
    TestFalse(
        TEXT("A new frame resets the shared pane traversal counter"),
        ShouldSampleOriginalGlassContact(ContactFrameState, 101));

    TestTrue(
        TEXT("Pane contact damage converts UE centimeters to RF meters before the 0.3 scale"),
        FMath::IsNearlyEqual(
            ResolveOriginalGlassContactDamage(300.0f, 20.0f),
            0.18f,
            0.0001f));
    TestTrue(
        TEXT("RF's strict combined contact spheres admit an interior point"),
        DoOriginalGlassContactSpheresOverlap(
            FVector::ZeroVector,
            50.0f,
            FVector(69.0f, 0.0f, 0.0f),
            20.0f));
    TestFalse(
        TEXT("RF's strict combined contact spheres reject the exact boundary"),
        DoOriginalGlassContactSpheresOverlap(
            FVector::ZeroVector,
            50.0f,
            FVector(70.0f, 0.0f, 0.0f),
            20.0f));
    TestFalse(
        TEXT("The settled-footstep sphere rejects its exact radius boundary"),
        DoOriginalGlassContactSpheresOverlap(
            FVector::ZeroVector,
            50.0f,
            FVector(50.0f, 0.0f, 0.0f),
            0.0f));
    return !HasAnyErrors();
}
#endif

ARedFactionGlassShardActor::ARedFactionGlassShardActor()
{
    PrimaryActorTick.bCanEverTick = true;
    SetReplicates(false);
    SetCanBeDamaged(false);
    Tags.Add(GlassShardTag);

    ShardMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(
        TEXT("GlassShardMesh"));
    SetRootComponent(ShardMeshComponent);
    ShardMeshComponent->SetMobility(EComponentMobility::Movable);
    ShardMeshComponent->SetGenerateOverlapEvents(false);
    ShardMeshComponent->SetCanEverAffectNavigation(false);
}

void ARedFactionGlassShardActor::BeginPlay()
{
    Super::BeginPlay();

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<
                    URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle =
                GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                    this,
                    &ARedFactionGlassShardActor::
                        HandleGraphicsPipelineChanged);
        }
    }

    if (ShardMeshComponent)
    {
        ShardMeshComponent->OnComponentHit.AddUniqueDynamic(
            this,
            &ARedFactionGlassShardActor::HandleChaosShardHit);
    }

    if (bShardConfigured)
    {
        RefreshGraphicsPipelineVisual(
            URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(
                this));
    }
}

void ARedFactionGlassShardActor::PlayOriginalGlassFoley(
    UWorld* World,
    const FString& SoundSetName,
    const FVector& WorldLocation,
    const float VolumeMultiplier)
{
    if (!World || World->GetNetMode() == NM_DedicatedServer)
    {
        return;
    }
    for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
    {
        ARedFactionBrowserCharacter* Character = *It;
        if (!IsValid(Character) || !Character->IsLocallyControlled())
        {
            continue;
        }
        FString SoundError;
        Character->PlayStreamedFoleySoundSetAtLocation(
            SoundSetName,
            WorldLocation,
            SoundError,
            VolumeMultiplier);
        if (!SoundError.IsEmpty())
        {
            UE_LOG(
                LogRedFactionGlassShard,
                Verbose,
                TEXT("Unable to play %s: %s"),
                *SoundSetName,
                *SoundError);
        }
        break;
    }
}

int32 ARedFactionGlassShardActor::SpawnOriginalBurst(
    UObject* WorldContextObject,
    ARedFactionImportedLevelActor* LevelActor,
    const FVector& WorldImpactPoint,
    const FVector& WorldImpactNormal,
    const FVector& WorldImpulseDirection,
    const int32 InBucketId,
    const int32 RandomSeed)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !IsValid(LevelActor) || World->GetNetMode() == NM_DedicatedServer)
    {
        return 0;
    }

    const FRedFactionGlassPipelineProfile Profile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);

    const FVector SafeNormal = SafeGlassDirection(
        WorldImpactNormal,
        FVector::UpVector);
    const FVector SafeImpulse = SafeGlassDirection(
        WorldImpulseDirection,
        SafeNormal);
    FRandomStream Stream(RandomSeed);
    int32 SpawnedShardCount = 0;
    for (int32 ShardIndex = 0;
         ShardIndex < Profile.ShardsPerOriginalBurst;
         ++ShardIndex)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Owner = LevelActor;
        SpawnParameters.SpawnCollisionHandlingOverride =
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const FVector RandomOffset = Stream.VRand() * Stream.FRandRange(0.0f, 10.0f);
        ARedFactionGlassShardActor* Shard =
            World->SpawnActor<ARedFactionGlassShardActor>(
                ARedFactionGlassShardActor::StaticClass(),
                WorldImpactPoint + SafeNormal * 1.0f + RandomOffset,
                Stream.VRand().Rotation(),
                SpawnParameters);
        if (!Shard)
        {
            continue;
        }

        Shard->Pipeline = ERedFactionGlassPipeline::Original;
        Shard->OwningLevelActor = LevelActor;
        Shard->BucketId = InBucketId;
        Shard->SpawnWorldTimeSeconds = World->GetTimeSeconds();
        const FVector RandomDirection = SafeGlassDirection(
            SafeImpulse * 0.65f +
                SafeNormal * Stream.FRandRange(0.15f, 0.8f) +
                Stream.VRand() * 0.75f,
            SafeNormal);
        const FVector Velocity = RandomDirection * Stream.FRandRange(
            Profile.MinimumLaunchSpeedCentimeters,
            Profile.MaximumLaunchSpeedCentimeters);
        const FVector AngularVelocity(
            Stream.FRandRange(-720.0f, 720.0f),
            Stream.FRandRange(-720.0f, 720.0f),
            Stream.FRandRange(-720.0f, 720.0f));
        FString ConfigureError;
        if (!Shard->ConfigureOriginalShard(
                Profile.ShardSizeCentimeters,
                Velocity,
                AngularVelocity,
                Profile.ShardLifetimeSeconds,
                ConfigureError))
        {
            UE_LOG(
                LogRedFactionGlassShard,
                Verbose,
                TEXT("Unable to configure decoded glass shard: %s"),
                *ConfigureError);
            Shard->Destroy();
            continue;
        }
        ++SpawnedShardCount;
    }
    return SpawnedShardCount;
}

int32 ARedFactionGlassShardActor::SpawnOriginalPaneFragments(
    UObject* WorldContextObject,
    ARedFactionImportedLevelActor* LevelActor,
    const TArray<FRedFactionGlassTriangle>& SourceTriangles,
    const FVector& WorldImpactPoint,
    const FVector& WorldImpulseDirection,
    const bool bUseDirectionalLaunch,
    const int32 InBucketId,
    const int32 RandomSeed)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !IsValid(LevelActor) || SourceTriangles.IsEmpty() ||
        World->GetNetMode() == NM_DedicatedServer)
    {
        return 0;
    }

    const FRedFactionGlassPipelineProfile Profile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);
    FRandomStream Stream(RandomSeed);
    TArray<FRedFactionOriginalGlassFragment> Fragments;
    BuildOriginalGlassFragments(
        SourceTriangles,
        Profile,
        Stream,
        Fragments);
    if (Fragments.IsEmpty())
    {
        return 0;
    }

    ReserveGlassShardCapacity(
        World,
        LevelActor,
        Fragments.Num(),
        InBucketId,
        Profile);
    PlayOriginalGlassFoley(
        World,
        TEXT("Glass Smash"),
        WorldImpactPoint);

    const FVector SafeImpulseDirection = SafeGlassDirection(
        WorldImpulseDirection,
        FVector::UpVector);
    int32 SpawnedShardCount = 0;
    for (int32 FragmentIndex = 0;
         FragmentIndex < Fragments.Num();
         ++FragmentIndex)
    {
        const FRedFactionOriginalGlassFragment& Fragment =
            Fragments[FragmentIndex];
        const FVector WorldCenter = AverageFragmentPosition(Fragment);
        FVector InitialVelocity = FVector::ZeroVector;
        float LaunchDelaySeconds = 0.0f;
        if (bUseDirectionalLaunch)
        {
            const FVector LaunchDirection = SampleDirectionInCone(
                Stream,
                SafeImpulseDirection,
                Profile.OriginalLaunchConeMinimumDot);
            const float DistanceFromImpactCentimeters = FVector::Distance(
                WorldImpactPoint,
                WorldCenter);
            if (DistanceFromImpactCentimeters <
                Profile.OriginalDirectionalActivationRadiusCentimeters)
            {
                InitialVelocity = LaunchDirection * Stream.FRandRange(
                    Profile.OriginalDirectionalMinimumLaunchSpeedCentimeters,
                    Profile.OriginalDirectionalMaximumLaunchSpeedCentimeters);
            }
            else
            {
                LaunchDelaySeconds =
                    DistanceFromImpactCentimeters *
                        Profile.OriginalDirectionalDelaySecondsPerCentimeter +
                    Stream.FRandRange(
                        Profile.OriginalDirectionalDelayMinimumSeconds,
                        Profile.OriginalDirectionalDelayMaximumSeconds);
            }
        }
        else
        {
            const FVector RadialDirection = SampleDirectionInCone(
                Stream,
                SafeGlassDirection(
                    WorldCenter - WorldImpactPoint,
                    SafeImpulseDirection),
                Profile.OriginalLaunchConeMinimumDot);
            InitialVelocity = RadialDirection *
                Profile.OriginalPaneRadialLaunchSpeedCentimeters;
        }

        const FVector AngularVelocity = SafeGlassDirection(
            Stream.VRand(),
            FVector::UpVector) * Stream.FRandRange(
                Profile.OriginalMinimumAngularSpeedDegrees,
                Profile.OriginalMaximumAngularSpeedDegrees);
        const int32 CollisionCount = Stream.RandRange(
            Profile.MinimumOriginalCollisionCount,
            Profile.MaximumOriginalCollisionCount);

        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Owner = LevelActor;
        SpawnParameters.SpawnCollisionHandlingOverride =
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ARedFactionGlassShardActor* Shard =
            World->SpawnActor<ARedFactionGlassShardActor>(
                ARedFactionGlassShardActor::StaticClass(),
                WorldCenter,
                FRotator::ZeroRotator,
                SpawnParameters);
        if (!Shard)
        {
            continue;
        }

        Shard->Pipeline = ERedFactionGlassPipeline::Original;
        Shard->OwningLevelActor = LevelActor;
        Shard->BucketId = InBucketId;
        Shard->SourceBreakSequence = RandomSeed;
        Shard->SpawnWorldTimeSeconds = World->GetTimeSeconds();
        Shard->bUsesBoundedGlassRegistry = true;
        FString ConfigureError;
        if (!Shard->ConfigureOriginalPaneShard(
                Fragment,
                InitialVelocity,
                AngularVelocity,
                LaunchDelaySeconds,
                CollisionCount,
                HashCombineFast(RandomSeed, FragmentIndex + 1),
                ConfigureError))
        {
            UE_LOG(
                LogRedFactionGlassShard,
                Verbose,
                TEXT("Unable to configure RF world-glass shard: %s"),
                *ConfigureError);
            Shard->Destroy();
            continue;
        }
        ++SpawnedShardCount;
    }
    return SpawnedShardCount;
}

int32 ARedFactionGlassShardActor::SpawnUnrealFragments(
    UObject* WorldContextObject,
    ARedFactionImportedLevelActor* LevelActor,
    const TArray<FRedFactionGlassTriangle>& SourceTriangles,
    const FVector& WorldImpactPoint,
    const FVector& WorldImpulseDirection,
    const float ImpulseStrength,
    const int32 InBucketId,
    const int32 RandomSeed)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !IsValid(LevelActor) || SourceTriangles.IsEmpty() ||
        World->GetNetMode() == NM_DedicatedServer)
    {
        return 0;
    }

    const FRedFactionGlassPipelineProfile Profile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Unreal);
    TArray<FRedFactionGlassTriangle> Fragments;
    BuildAdaptiveUnrealGlassFragments(
        SourceTriangles,
        Profile,
        RandomSeed,
        Fragments);
    if (Fragments.IsEmpty())
    {
        return 0;
    }

    const int32 RequestedShardCount = Fragments.Num();
    ReserveGlassShardCapacity(
        World,
        LevelActor,
        RequestedShardCount,
        InBucketId,
        Profile);

    const FVector SafeImpulse = SafeGlassDirection(
        WorldImpulseDirection,
        FVector::UpVector);
    FRandomStream Stream(RandomSeed);
    int32 SpawnedShardCount = 0;
    for (const FRedFactionGlassTriangle& Fragment : Fragments)
    {
        const FVector WorldCenter = AverageTrianglePosition(Fragment);
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Owner = LevelActor;
        SpawnParameters.SpawnCollisionHandlingOverride =
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ARedFactionGlassShardActor* Shard =
            World->SpawnActor<ARedFactionGlassShardActor>(
                ARedFactionGlassShardActor::StaticClass(),
                WorldCenter,
                FRotator::ZeroRotator,
                SpawnParameters);
        if (!Shard)
        {
            continue;
        }

        Shard->Pipeline = ERedFactionGlassPipeline::Unreal;
        Shard->OwningLevelActor = LevelActor;
        Shard->BucketId = InBucketId;
        Shard->SpawnWorldTimeSeconds = World->GetTimeSeconds();
        Shard->bUsesBoundedGlassRegistry = true;
        const FVector RadialDirection = SafeGlassDirection(
            WorldCenter - WorldImpactPoint,
            SafeImpulse);
        const FVector LaunchDirection = SafeGlassDirection(
            SafeImpulse * 0.75f +
                RadialDirection * 0.45f +
                Stream.VRand() * 0.25f,
            SafeImpulse);
        const float Speed = FMath::Clamp(
            220.0f + FMath::Max(ImpulseStrength, 0.0f) * 0.025f +
                Stream.FRandRange(0.0f, 260.0f),
            180.0f,
            1800.0f);
        const FVector AngularVelocity(
            Stream.FRandRange(-540.0f, 540.0f),
            Stream.FRandRange(-540.0f, 540.0f),
            Stream.FRandRange(-540.0f, 540.0f));
        FString ConfigureError;
        if (!Shard->ConfigureChaosShard(
                Fragment,
                Profile.PaneThicknessCentimeters,
                LaunchDirection * Speed,
                AngularVelocity,
                Profile.ShardLifetimeSeconds,
                ConfigureError))
        {
            UE_LOG(
                LogRedFactionGlassShard,
                Verbose,
                TEXT("Unable to configure Chaos glass shard: %s"),
                *ConfigureError);
            Shard->Destroy();
            continue;
        }
        ++SpawnedShardCount;
    }
    return SpawnedShardCount;
}

int32 ARedFactionGlassShardActor::SpawnUnrealMeshFragments(
    UObject* WorldContextObject,
    ARedFactionImportedLevelActor* LevelActor,
    const FRedFactionMeshAsset& MeshAsset,
    const FTransform& SourceTransform,
    const FVector& WorldImpactPoint,
    const FVector& WorldImpulseDirection,
    const float ImpulseStrength,
    const int32 InBucketId,
    const int32 RandomSeed)
{
    TArray<FRedFactionGlassTriangle> SourceTriangles;
    for (const FRedFactionMeshSubmesh& Submesh : MeshAsset.Submeshes)
    {
        if (Submesh.Lods.IsEmpty())
        {
            continue;
        }
        for (const FRedFactionMeshSection& Section : Submesh.Lods[0].Sections)
        {
            for (int32 IndexOffset = 0;
                 IndexOffset + 2 < Section.Indices.Num();
                 IndexOffset += 3)
            {
                const int32 I0 = Section.Indices[IndexOffset];
                const int32 I1 = Section.Indices[IndexOffset + 1];
                const int32 I2 = Section.Indices[IndexOffset + 2];
                if (!Section.Positions.IsValidIndex(I0) ||
                    !Section.Positions.IsValidIndex(I1) ||
                    !Section.Positions.IsValidIndex(I2))
                {
                    continue;
                }
                FRedFactionGlassTriangle& Triangle =
                    SourceTriangles.AddDefaulted_GetRef();
                const int32 Indices[3] = {I0, I1, I2};
                for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
                {
                    const int32 VertexIndex = Indices[CornerIndex];
                    Triangle.WorldPositions[CornerIndex] =
                        SourceTransform.TransformPosition(
                            Section.Positions[VertexIndex]);
                    Triangle.UV0[CornerIndex] = Section.UV0.IsValidIndex(VertexIndex)
                        ? Section.UV0[VertexIndex]
                        : FVector2D::ZeroVector;
                    Triangle.VertexColors[CornerIndex] =
                        Section.VertexColors.IsValidIndex(VertexIndex)
                        ? Section.VertexColors[VertexIndex]
                        : FLinearColor::White;
                }
                Triangle.TextureName = Section.TextureName;
            }
        }
    }
    return SpawnUnrealFragments(
        WorldContextObject,
        LevelActor,
        SourceTriangles,
        WorldImpactPoint,
        WorldImpulseDirection,
        ImpulseStrength,
        InBucketId,
        RandomSeed);
}

void ARedFactionGlassShardActor::DestroyOwnedShards(
    ARedFactionImportedLevelActor* LevelActor)
{
    if (LevelActor)
    {
        GOriginalGlassDropAccumulators.Remove(LevelActor);
        GOriginalGlassContactFrameStates.Remove(LevelActor);
        GUnrealGlassNextImpactSoundTimes.Remove(LevelActor);
    }
    UWorld* World = IsValid(LevelActor) ? LevelActor->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    if (auto* Glass = URedFactionGlassPhysicsSubsystem::Find(World))
    {
        Glass->Clear();
    }
    TArray<ARedFactionGlassShardActor*> OwnedShards;
    GatherOwnedGlassShards(World, LevelActor, false, OwnedShards);
    for (ARedFactionGlassShardActor* Shard : OwnedShards)
    {
        if (IsValid(Shard))
        {
            Shard->Destroy();
        }
    }
}

int32 ARedFactionGlassShardActor::DestroyOwnedShardsInsideCutters(
    ARedFactionImportedLevelActor* LevelActor,
    const TArray<FVector>& WorldCutterOrigins,
    const float CutterRadiusCentimeters)
{
    UWorld* World = IsValid(LevelActor) ? LevelActor->GetWorld() : nullptr;
    if (!World || WorldCutterOrigins.IsEmpty() ||
        !FMath::IsFinite(CutterRadiusCentimeters) ||
        CutterRadiusCentimeters <= 0.0f)
    {
        return 0;
    }
    if (auto* Glass = URedFactionGlassPhysicsSubsystem::Find(World))
    {
        Glass->RemoveInside(WorldCutterOrigins, CutterRadiusCentimeters);
    }

    TArray<ARedFactionGlassShardActor*> OwnedShards;
    GatherOwnedGlassShards(World, LevelActor, true, OwnedShards);
    const double RadiusSquared = FMath::Square(
        static_cast<double>(CutterRadiusCentimeters));
    int32 DestroyedShardCount = 0;
    for (ARedFactionGlassShardActor* Shard : OwnedShards)
    {
        if (!IsValid(Shard) || Shard->bShardAtRest)
        {
            continue;
        }
        const FVector ShardCenter = Shard->GetActorLocation();
        const bool bInsideCutter = WorldCutterOrigins.ContainsByPredicate(
            [&ShardCenter, RadiusSquared](const FVector& CutterOrigin)
            {
                return !CutterOrigin.ContainsNaN() &&
                    FVector::DistSquared(ShardCenter, CutterOrigin) <
                        RadiusSquared;
            });
        if (bInsideCutter && Shard->Destroy())
        {
            ++DestroyedShardCount;
        }
    }
    return DestroyedShardCount;
}

int32 ARedFactionGlassShardActor::ReactivateOriginalShardsForRadialDamage(
    ARedFactionImportedLevelActor* LevelActor,
    const FVector& WorldOrigin,
    const float RadiusCentimeters,
    const int32 RandomSeed,
    const int32 MaximumBreakSequenceExclusive)
{
    UWorld* World = IsValid(LevelActor) ? LevelActor->GetWorld() : nullptr;
    if (!World || WorldOrigin.ContainsNaN() ||
        !FMath::IsFinite(RadiusCentimeters) ||
        RadiusCentimeters <= 0.0f)
    {
        return 0;
    }

    const FRedFactionGlassPipelineProfile Profile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);
    TArray<ARedFactionGlassShardActor*> OwnedShards;
    GatherOwnedGlassShards(World, LevelActor, true, OwnedShards);
    const double RadiusSquared = FMath::Square(
        static_cast<double>(RadiusCentimeters));
    FRandomStream Stream(RandomSeed);
    int32 ReactivatedShardCount = 0;
    for (ARedFactionGlassShardActor* Shard : OwnedShards)
    {
        if (!IsValid(Shard) ||
            !IsOriginalGlassRadialReactivationEligible(
                Shard->Pipeline,
                Shard->bUseRetailPanePhysics,
                Shard->SourceBreakSequence,
                MaximumBreakSequenceExclusive,
                FVector::DistSquared(
                    Shard->GetActorLocation(),
                    WorldOrigin),
                RadiusSquared))
        {
            continue;
        }

        Shard->RemainingCollisionCount = Stream.RandRange(
            Profile.MinimumOriginalCollisionCount,
            Profile.MaximumOriginalRadialCollisionCount);
        Shard->RemainingLaunchDelaySeconds = 0.0f;
        Shard->ManualVelocity = SampleDirectionInCone(
            Stream,
            SafeGlassDirection(
                Shard->GetActorLocation() - WorldOrigin,
                FVector::UpVector),
            Profile.OriginalLaunchConeMinimumDot) *
            Profile.OriginalRadialReactivationSpeedCentimeters;
        Shard->bShardAtRest = false;
        Shard->SetActorTickEnabled(true);
        ++ReactivatedShardCount;
    }
    return ReactivatedShardCount;
}

bool ARedFactionGlassShardActor::HasRestingOriginalPaneShardContact(
    UWorld* World,
    const FVector& WorldPosition,
    const float ContactRadiusCentimeters)
{
    if (!World || WorldPosition.ContainsNaN() ||
        !FMath::IsFinite(ContactRadiusCentimeters) ||
        ContactRadiusCentimeters <= 0.0f)
    {
        return false;
    }

    struct FResolvedLevelRoom
    {
        bool bResolved = false;
        int32 RoomIndex = INDEX_NONE;
    };
    TMap<TWeakObjectPtr<ARedFactionImportedLevelActor>, FResolvedLevelRoom>
        ResolvedRooms;
    for (TActorIterator<ARedFactionGlassShardActor> It(World); It; ++It)
    {
        const ARedFactionGlassShardActor* Shard = *It;
        if (!IsValid(Shard) ||
            Shard->Pipeline != ERedFactionGlassPipeline::Original ||
            !Shard->bUseRetailPanePhysics ||
            !Shard->bShardAtRest)
        {
            continue;
        }

        ARedFactionImportedLevelActor* LevelActor =
            Shard->OwningLevelActor.Get();
        if (!IsValid(LevelActor))
        {
            continue;
        }
        FResolvedLevelRoom* ResolvedRoom = ResolvedRooms.Find(LevelActor);
        if (!ResolvedRoom)
        {
            FResolvedLevelRoom NewResolvedRoom;
            int32 IgnoredRoomId = INDEX_NONE;
            NewResolvedRoom.bResolved =
                LevelActor->ResolveGeomodSpatialContext(
                    WorldPosition,
                    IgnoredRoomId,
                    NewResolvedRoom.RoomIndex);
            ResolvedRoom = &ResolvedRooms.Add(LevelActor, NewResolvedRoom);
        }
        if (!ResolvedRoom->bResolved ||
            Shard->BucketId != ResolvedRoom->RoomIndex)
        {
            continue;
        }

        // rf_glass_resting_shard_overlap_test (0x004C7670) tests the
        // settled cell center against the entity radius; the shard radius is
        // intentionally not added on this footstep-only route.
        if (DoOriginalGlassContactSpheresOverlap(
                WorldPosition,
                ContactRadiusCentimeters,
                Shard->GetActorLocation(),
                0.0f))
        {
            return true;
        }
    }
    return false;
}

void ARedFactionGlassShardActor::ApplyOriginalPaneContactDamage()
{
    ARedFactionImportedLevelActor* LevelActor = OwningLevelActor.Get();
    UWorld* World = GetWorld();
    if (!bUseRetailPanePhysics || bShardAtRest ||
        !IsValid(LevelActor) || !World ||
        World->GetNetMode() != NM_Standalone ||
        !LevelActor->HasAuthority())
    {
        return;
    }

    FOriginalGlassContactFrameState& FrameState =
        GOriginalGlassContactFrameStates.FindOrAdd(LevelActor);
    if (!ShouldSampleOriginalGlassContact(FrameState, GFrameCounter) ||
        bOriginalContactDamageConsumed)
    {
        return;
    }

    const FVector ShardCenter = GetActorLocation();
    const float Damage = ResolveOriginalGlassContactDamage(
        ManualVelocity.Size(),
        OriginalContactRadiusCentimeters);
    bool bOverlappedAnyPlayer = false;
    for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
    {
        ARedFactionBrowserCharacter* Target = *It;
        if (!IsValid(Target) ||
            !Target->HasAuthority() ||
            !Target->IsPlayerControlled() ||
            Target->IsCombatDead() ||
            !DoOriginalGlassContactSpheresOverlap(
                Target->GetActorLocation(),
                Target->GetRetailCollisionRadiusCentimeters(),
                ShardCenter,
                OriginalContactRadiusCentimeters))
        {
            continue;
        }

        bOverlappedAnyPlayer = true;
        // sub_43E0F0 creates both presentations before dispatching damage: a
        // grey bloodsplat.vbm particle whose RF radius is sqrt(damage)*0.05,
        // followed by a quarter-scale, world-aligned bloodsplat vclip.
        const float ContactParticleRadiusCentimeters =
            FMath::Sqrt(FMath::Max(Damage, 0.0f)) * 5.0f;
        if (ContactParticleRadiusCentimeters > KINDA_SMALL_NUMBER)
        {
            FString ParticleError;
            if (!ARedFactionWeaponParticleFxActor::SpawnOneShotParticle(
                    this,
                    this,
                    Target,
                    LevelActor,
                    ShardCenter,
                    TEXT("bloodsplat.vbm"),
                    ContactParticleRadiusCentimeters,
                    OriginalGlassContactParticleLifeSeconds,
                    FLinearColor(
                        127.0f / 255.0f,
                        127.0f / 255.0f,
                        127.0f / 255.0f,
                        1.0f),
                    ParticleError))
            {
                UE_LOG(
                    LogRedFactionGlassShard,
                    Verbose,
                    TEXT("Unable to present the Original glass contact particle: %s"),
                    *ParticleError);
            }
        }

        FString VclipError;
        if (!ARedFactionWeaponParticleFxActor::SpawnImpact(
                this,
                this,
                Target,
                LevelActor,
                ShardCenter,
                {TEXT("bloodsplat")},
                {OriginalGlassContactVclipRadiusCentimeters},
                FVector::UpVector,
                FVector::ForwardVector,
                VclipError,
                true))
        {
            UE_LOG(
                LogRedFactionGlassShard,
                Verbose,
                TEXT("Unable to present the Original glass contact vclip: %s"),
                *VclipError);
        }

        if (Damage < 0.001f)
        {
            continue;
        }

        FRedFactionDecodedDamageContext DamageContext;
        DamageContext.WorldPoint = ShardCenter;
        DamageContext.WorldDirection = ManualVelocity.GetSafeNormal();
        DamageContext.WeaponName = TEXT("12mm handgun");
        FString DamageError;
        if (!Target->ApplyDecodedWeaponDamage(
                Damage,
                TEXT("bullet"),
                nullptr,
                DamageContext,
                DamageError))
        {
            UE_LOG(
                LogRedFactionGlassShard,
                Verbose,
                TEXT("Unable to apply Original pane-cell contact damage to %s: %s"),
                *GetNameSafe(Target),
                *DamageError);
        }
    }

    if (bOverlappedAnyPlayer)
    {
        // RF sets cell +0xC4 bit 2 at the first admitted overlap. The flag is
        // retained if radial glass damage later reactivates this resting cell.
        bOriginalContactDamageConsumed = true;
    }
}

bool ARedFactionGlassShardActor::ConfigureOriginalShard(
    const float ShardSizeCentimeters,
    const FVector& InitialVelocity,
    const FVector& InitialAngularVelocityDegrees,
    const float LifetimeSeconds,
    FString& OutError)
{
    const float HalfSize = FMath::Max(ShardSizeCentimeters, 1.0f) * 0.5f;
    FRedFactionGlassTriangle Triangle;
    Triangle.WorldPositions[0] = GetActorLocation() + FVector(0.0f, -HalfSize, -HalfSize);
    Triangle.WorldPositions[1] = GetActorLocation() + FVector(0.0f, HalfSize, -HalfSize);
    Triangle.WorldPositions[2] = GetActorLocation() + FVector(0.0f, 0.0f, HalfSize);
    Triangle.UV0[0] = FVector2D(0.0, 1.0);
    Triangle.UV0[1] = FVector2D(1.0, 1.0);
    Triangle.UV0[2] = FVector2D(0.5, 0.0);
    Triangle.TextureName = TEXT("glasshard_A.tga");

    FRedFactionMeshSection Section;
    TArray<FVector> IgnoredCollisionConvex;
    BuildOriginalTransientPrismSection(
        Triangle,
        GetActorLocation(),
        0.4f,
        Section,
        IgnoredCollisionConvex);
    if (!BuildShardVisual(Section, OutError))
    {
        return false;
    }

    const FRedFactionGlassPipelineProfile Profile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);
    CurrentElasticity = Profile.Elasticity;
    CurrentFriction = Profile.Friction;
    ManualVelocity = InitialVelocity;
    ManualAngularVelocityDegrees = InitialAngularVelocityDegrees;
    RemainingLifetimeSeconds = FMath::Max(LifetimeSeconds, 0.05f);
    RemainingLaunchDelaySeconds = 0.0f;
    RemainingCollisionCount = 0;
    OriginalContactRadiusCentimeters = 0.0f;
    bUseRetailPanePhysics = false;
    bShardAtRest = false;
    bOriginalContactDamageConsumed = false;
    ShardMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    bShardConfigured = true;
    OutError.Reset();
    return true;
}

bool ARedFactionGlassShardActor::ConfigureOriginalPaneShard(
    const FRedFactionOriginalGlassFragment& Fragment,
    const FVector& InitialVelocity,
    const FVector& InitialAngularVelocityDegrees,
    const float LaunchDelaySeconds,
    const int32 CollisionCount,
    const int32 MotionRandomSeed,
    FString& OutError)
{
    if (Fragment.VertexCount < 3 || Fragment.VertexCount > 4 ||
        OriginalFragmentArea(Fragment) <
            MinimumOriginalShardAreaSquareCentimeters)
    {
        OutError = TEXT("The decoded world-glass fragment is degenerate.");
        return false;
    }

    const FVector WorldCenter = AverageFragmentPosition(Fragment);
    SetActorLocation(WorldCenter);
    FRedFactionMeshSection Section;
    BuildOriginalFragmentSection(Fragment, WorldCenter, Section);
    if (!BuildShardVisual(Section, OutError))
    {
        return false;
    }

    ManualVelocity = InitialVelocity;
    ManualAngularVelocityDegrees = InitialAngularVelocityDegrees;
    RemainingLifetimeSeconds = -1.0f;
    RemainingLaunchDelaySeconds = FMath::Max(LaunchDelaySeconds, 0.0f);
    RemainingCollisionCount = FMath::Max(CollisionCount, 1);
    OriginalContactRadiusCentimeters = 0.0f;
    for (int32 VertexIndex = 0;
         VertexIndex < Fragment.VertexCount;
         ++VertexIndex)
    {
        OriginalContactRadiusCentimeters = FMath::Max(
            OriginalContactRadiusCentimeters,
            FVector::Distance(
                Fragment.WorldPositions[VertexIndex],
                WorldCenter));
    }
    ManualMotionRandomStream.Initialize(MotionRandomSeed);
    bUseRetailPanePhysics = true;
    bShardAtRest = false;
    bOriginalContactDamageConsumed = false;
    bUsesBoundedGlassRegistry = true;
    ShardMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    bShardConfigured = true;
    OutError.Reset();
    return true;
}

bool ARedFactionGlassShardActor::ConfigureChaosShard(
    const FRedFactionGlassTriangle& Triangle,
    const float ThicknessCentimeters,
    const FVector& InitialVelocity,
    const FVector& InitialAngularVelocityDegrees,
    const float LifetimeSeconds,
    FString& OutError)
{
    OriginalContactRadiusCentimeters = 0.0f;
    bOriginalContactDamageConsumed = false;
    const FVector WorldCenter = AverageTrianglePosition(Triangle);
    SetActorLocation(WorldCenter);
    FRedFactionMeshSection Section;
    TArray<FVector> CollisionConvex;
    BuildUnrealChaosPrismSection(
        Triangle,
        WorldCenter,
        ThicknessCentimeters,
        Section,
        CollisionConvex);
    if (!BuildShardVisual(Section, OutError))
    {
        return false;
    }
    StartChaosBody(CollisionConvex, TriangleArea(Triangle), ThicknessCentimeters,
        InitialVelocity, InitialAngularVelocityDegrees, LifetimeSeconds);
    OutError.Reset();
    return true;
}

ARedFactionGlassShardActor* ARedFactionGlassShardActor::SpawnPiece(
    ARedFactionImportedLevelActor* LevelActor,
    const FRedFactionGlassShape& Shape,
    const FRedFactionGlassPiece& InPiece,
    const float ThicknessCentimeters,
    const FVector& InitialVelocity,
    const FVector& InitialAngularVelocityDegrees,
    const float LifetimeSeconds,
    const int32 InBucketId,
    const int32 Generation)
{
    UWorld* World = IsValid(LevelActor) ? LevelActor->GetWorld() : nullptr;
    if (!World || InPiece.Corners.Num() < 3) return nullptr;
    FActorSpawnParameters Parameters;
    Parameters.Owner = LevelActor;
    Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FVector Center = Shape.ToWorld(InPiece.Center);
    auto* Shard = World->SpawnActor<ARedFactionGlassShardActor>(StaticClass(), Center, FRotator::ZeroRotator, Parameters);
    if (!Shard) return nullptr;
    Shard->Pipeline = ERedFactionGlassPipeline::Unreal;
    Shard->OwningLevelActor = LevelActor;
    Shard->BucketId = InBucketId;
    Shard->SpawnWorldTimeSeconds = World->GetTimeSeconds();
    Shard->bUsesBoundedGlassRegistry = true;
    Shard->PieceShape = Shape;
    Shard->Piece = InPiece;
    Shard->PieceGeneration = Generation;

    FRedFactionMeshSection Section;
    Section.TextureName = Shape.TextureName;
    Section.bTransparent = true;
    TArray<FVector> Convex;
    RedFactionGlassFracture::BuildPiece(Shape, InPiece, ThicknessCentimeters, 0.05, FQuat::Identity, Center, Section, Shard->EdgeSection, &Convex);
    FString Error;
    if (!Shard->BuildShardVisual(Section, Error))
    {
        Shard->Destroy();
        return nullptr;
    }
    if (auto* Glass = URedFactionGlassPhysicsSubsystem::Find(World))
    {
        const FRedFactionMeshSection& Edges = Shard->EdgeSection;
        Shard->ShardMeshComponent->CreateMeshSection_LinearColor(1, Edges.Positions, Edges.Indices, Edges.Normals, Edges.UV0,
            Edges.VertexColors, TArray<FProcMeshTangent>(), false);
        Shard->ShardMeshComponent->SetMaterial(1, Glass->GetEdgeMaterial(Shard->ShardMeshComponent->GetMaterial(0)));
    }
    Shard->StartChaosBody(Convex, static_cast<float>(InPiece.Area), ThicknessCentimeters,
        InitialVelocity, InitialAngularVelocityDegrees, LifetimeSeconds);
    return Shard;
}

void ARedFactionGlassShardActor::StartChaosBody(
    const TArray<FVector>& CollisionConvex,
    const float AreaSquareCentimeters,
    const float ThicknessCentimeters,
    const FVector& InitialVelocity,
    const FVector& InitialAngularVelocityDegrees,
    const float LifetimeSeconds)
{
    ShardMeshComponent->bUseComplexAsSimpleCollision = false;
    ShardMeshComponent->ClearCollisionConvexMeshes();
    ShardMeshComponent->AddCollisionConvexMesh(CollisionConvex);
    ShardMeshComponent->SetCollisionProfileName(TEXT("PhysicsActor"));
    ShardMeshComponent->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    ShardMeshComponent->SetGenerateOverlapEvents(false);
    ShardMeshComponent->SetNotifyRigidBodyCollision(true);
    ShardMeshComponent->SetUseCCD(true);
    ShardMeshComponent->SetEnableGravity(true);
    ShardMeshComponent->SetLinearDamping(0.08f);
    ShardMeshComponent->SetAngularDamping(0.12f);
    ShardMeshComponent->SetPhysicsMaxAngularVelocityInDegrees(
        FMath::RadiansToDegrees(RedFactionDebrisMaximumAngularSpeedRadians));

    const FRedFactionMaterialPhysics& GlassPhysics =
        GetRedFactionMaterialPhysics(ERedFactionMaterialId::Glass);
    CurrentElasticity = FMath::Clamp(
        GlassPhysics.Elasticity,
        0.0f,
        1.0f);
    CurrentFriction = FMath::Max(GlassPhysics.Friction, 0.0f);
    GlassPhysicalMaterial = NewObject<UPhysicalMaterial>(this);
    ApplyChaosPhysicalMaterial();
    ShardMeshComponent->OnComponentHit.AddUniqueDynamic(
        this,
        &ARedFactionGlassShardActor::HandleChaosShardHit);

    ShardMeshComponent->SetSimulatePhysics(true);
    const float VolumeCubicMeters =
        AreaSquareCentimeters * FMath::Max(ThicknessCentimeters, 0.2f) /
        1000000.0f;
    const float MassKilograms = FMath::Max(
        VolumeCubicMeters * GlassPhysics.DensityKilogramsPerCubicMeter,
        0.02f);
    ShardMeshComponent->SetMassOverrideInKg(NAME_None, MassKilograms, true);
    ShardMeshComponent->SetPhysicsLinearVelocity(InitialVelocity);
    ShardMeshComponent->SetPhysicsAngularVelocityInDegrees(
        InitialAngularVelocityDegrees);
    RemainingLifetimeSeconds = FMath::Max(LifetimeSeconds, 0.05f);
    bShardConfigured = true;
}

void ARedFactionGlassShardActor::HandleChaosShardHit(
    UPrimitiveComponent* HitComponent,
    AActor* OtherActor,
    UPrimitiveComponent* OtherComponent,
    const FVector NormalImpulse,
    const FHitResult& Hit)
{
    static_cast<void>(OtherActor);
    static_cast<void>(OtherComponent);

    if (Pipeline != ERedFactionGlassPipeline::Unreal ||
        !ShardMeshComponent ||
        HitComponent != ShardMeshComponent ||
        NormalImpulse.IsNearlyZero())
    {
        return;
    }

    const FVector LinearVelocity =
        ShardMeshComponent->GetPhysicsLinearVelocity();
    const float ShardMassKilograms = ShardMeshComponent->GetMass();
    const float NormalImpulseSpeed = ShardMassKilograms > SMALL_NUMBER
        ? NormalImpulse.Size() / ShardMassKilograms
        : 0.0f;
    const float ImpactSpeedCentimeters = FMath::Max(
        LinearVelocity.Size(),
        NormalImpulseSpeed);
    const FVector DecodedImpactPoint(
        Hit.ImpactPoint.X,
        Hit.ImpactPoint.Y,
        Hit.ImpactPoint.Z);
    const FVector ImpactPoint = DecodedImpactPoint.ContainsNaN()
        ? GetActorLocation()
        : DecodedImpactPoint;
    PresentUnrealGlassImpact(ImpactPoint, ImpactSpeedCentimeters);
    if (PieceGeneration >= 0 && ShardMassKilograms > SMALL_NUMBER)
    {
        if (auto* Glass = URedFactionGlassPhysicsSubsystem::Find(this))
            Glass->QueueShatter(this, ImpactPoint, NormalImpulse / -ShardMassKilograms);
    }

    CurrentElasticity = FMath::Clamp(
        CurrentElasticity * RedFactionDebrisRestitutionDecay,
        0.0f,
        1.0f);
    ApplyChaosPhysicalMaterial();
    if (ShouldSettleUnrealGlassShard(
            CurrentElasticity,
            LinearVelocity,
            ShardMeshComponent->GetPhysicsAngularVelocityInDegrees()))
    {
        ShardMeshComponent->SetPhysicsLinearVelocity(FVector::ZeroVector);
        ShardMeshComponent->SetPhysicsAngularVelocityInDegrees(
            FVector::ZeroVector);
        ShardMeshComponent->PutRigidBodyToSleep();
    }
}

void ARedFactionGlassShardActor::ApplyChaosPhysicalMaterial()
{
    if (!ShardMeshComponent || !GlassPhysicalMaterial)
    {
        return;
    }

    const FRedFactionMaterialPhysics& GlassPhysics =
        GetRedFactionMaterialPhysics(ERedFactionMaterialId::Glass);
    GlassPhysicalMaterial->Friction = FMath::Max(CurrentFriction, 0.0f);
    GlassPhysicalMaterial->Restitution = FMath::Clamp(
        CurrentElasticity,
        0.0f,
        1.0f);
    GlassPhysicalMaterial->Density = FMath::Max(
        GlassPhysics.DensityKilogramsPerCubicMeter / 1000.0f,
        0.001f);
    GlassPhysicalMaterial->bOverrideFrictionCombineMode = true;
    GlassPhysicalMaterial->FrictionCombineMode = EFrictionCombineMode::Average;
    GlassPhysicalMaterial->bOverrideRestitutionCombineMode = true;
    GlassPhysicalMaterial->RestitutionCombineMode = EFrictionCombineMode::Multiply;
    GlassPhysicalMaterial->SleepLinearVelocityThreshold =
        RedFactionDebrisSleepLinearSpeedCentimeters;
    GlassPhysicalMaterial->SleepAngularVelocityThreshold =
        FMath::RadiansToDegrees(
            RedFactionDebrisSleepAngularSpeedRadians);
    ShardMeshComponent->SetPhysMaterialOverride(GlassPhysicalMaterial);
}

void ARedFactionGlassShardActor::PresentUnrealGlassImpact(
    const FVector& WorldLocation,
    const float ImpactSpeedCentimeters)
{
    UWorld* World = GetWorld();
    ARedFactionImportedLevelActor* LevelActor = OwningLevelActor.Get();
    const float VolumeMultiplier = ResolveUnrealGlassImpactVolume(
        ImpactSpeedCentimeters);
    if (!World || !IsValid(LevelActor) ||
        WorldLocation.ContainsNaN() || VolumeMultiplier <= 0.0f)
    {
        return;
    }

    for (auto Iterator = GUnrealGlassNextImpactSoundTimes.CreateIterator();
         Iterator;
         ++Iterator)
    {
        if (!Iterator.Key().IsValid())
        {
            Iterator.RemoveCurrent();
        }
    }

    const double WorldTimeSeconds = World->GetTimeSeconds();
    double& NextImpactSoundTimeSeconds =
        GUnrealGlassNextImpactSoundTimes.FindOrAdd(LevelActor);
    if (WorldTimeSeconds + KINDA_SMALL_NUMBER <
        NextImpactSoundTimeSeconds)
    {
        return;
    }
    NextImpactSoundTimeSeconds =
        WorldTimeSeconds + UnrealGlassImpactSoundCooldownSeconds;
    PlayOriginalGlassFoley(
        World,
        TEXT("Glass Drop"),
        WorldLocation,
        VolumeMultiplier);
}

bool ARedFactionGlassShardActor::BuildShardVisual(
    const FRedFactionMeshSection& Section,
    FString& OutError)
{
    if (!ShardMeshComponent)
    {
        OutError = TEXT("The glass shard has no procedural mesh component.");
        return false;
    }

    TArray<FRedFactionMeshSection> Sections = {Section};
    const TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride =
        OwningLevelActor.IsValid()
        ? TOptional<ERedFactionGraphicsPipeline>(
            OwningLevelActor->GetGraphicsPipeline())
        : TOptional<ERedFactionGraphicsPipeline>();
    const bool bBuiltVisual =
        URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            ShardMeshComponent,
            Sections,
            false,
            OutError,
            GraphicsPipelineOverride);
    if (bBuiltVisual)
    {
        ShardVisualSection = Section;
    }
    return bBuiltVisual;
}

void ARedFactionGlassShardActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (!bShardConfigured ||
        !ShardMeshComponent ||
        ShardVisualSection.Indices.Num() < 3)
    {
        return;
    }

    FString RefreshError;
    if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
            this,
            ShardMeshComponent,
            {ShardVisualSection},
            RefreshError,
            GraphicsPipeline))
    {
        UE_LOG(
            LogRedFactionGlassShard,
            Warning,
            TEXT("Unable to refresh glass shard %s for the %s graphics pipeline: %s"),
            *GetNameSafe(this),
            *URedFactionGraphicsPipelineSubsystem::DescribeGraphicsPipeline(
                GraphicsPipeline),
            *RefreshError);
    }
}

void ARedFactionGlassShardActor::RefreshOwnedShardGraphicsPipeline(
    ARedFactionImportedLevelActor* LevelActor,
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    UWorld* World = IsValid(LevelActor) ? LevelActor->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }

    TArray<ARedFactionGlassShardActor*> OwnedShards;
    GatherOwnedGlassShards(World, LevelActor, false, OwnedShards);
    for (ARedFactionGlassShardActor* Shard : OwnedShards)
    {
        if (IsValid(Shard))
        {
            Shard->RefreshGraphicsPipelineVisual(GraphicsPipeline);
        }
    }
}

void ARedFactionGlassShardActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    RefreshGraphicsPipelineVisual(NewPipeline);
}

void ARedFactionGlassShardActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bShardConfigured || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0f)
    {
        return;
    }

    const bool bOwnerPaused = OwningLevelActor.IsValid() &&
        OwningLevelActor->IsImportedWorldPaused();
    if (bOwnerPaused != bShardPaused)
    {
        SetShardPaused(bOwnerPaused);
    }
    if (bOwnerPaused)
    {
        return;
    }

    if (RemainingLifetimeSeconds > 0.0f)
    {
        RemainingLifetimeSeconds -= DeltaSeconds;
        if (RemainingLifetimeSeconds <= 0.0f)
        {
            Destroy();
            return;
        }
    }

    if (Pipeline != ERedFactionGlassPipeline::Original || bShardAtRest)
    {
        return;
    }

    float MovementDeltaSeconds = DeltaSeconds;
    if (RemainingLaunchDelaySeconds > 0.0f)
    {
        if (RemainingLaunchDelaySeconds >= MovementDeltaSeconds)
        {
            RemainingLaunchDelaySeconds -= MovementDeltaSeconds;
            return;
        }
        MovementDeltaSeconds -= RemainingLaunchDelaySeconds;
        RemainingLaunchDelaySeconds = 0.0f;
    }

    const FVector Start = GetActorLocation();
    const FVector Gravity(0.0, 0.0, GetWorld() ? GetWorld()->GetGravityZ() : -980.0f);
    const FRedFactionGlassPipelineProfile OriginalProfile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);
    const bool bTravelingInsideLiquid = bUseRetailPanePhysics &&
        IsOriginalGlassPointInsideLiquid(OwningLevelActor.Get(), Start);
    const float MotionScale = bTravelingInsideLiquid
        ? OriginalProfile.OriginalLiquidMotionScale
        : 1.0f;
    const FVector End = ResolveOriginalGlassTravelEnd(
        Start,
        ManualVelocity,
        Gravity,
        MovementDeltaSeconds,
        MotionScale);
    FHitResult Hit;
    FCollisionQueryParams QueryParams(TEXT("RedFactionOriginalGlassShard"), true, this);
    QueryParams.AddIgnoredActor(this);
    const bool bWorldHit = GetWorld() && GetWorld()->LineTraceSingleByChannel(
        Hit,
        Start,
        End,
        ECC_Visibility,
        QueryParams);
    const FOriginalGlassLiquidSurfaceEntry LiquidSurfaceEntry =
        bUseRetailPanePhysics
            ? ResolveOriginalGlassLiquidSurfaceEntry(
                OwningLevelActor.Get(),
                Start,
                End)
            : FOriginalGlassLiquidSurfaceEntry();
    const bool bPresentLiquidEntry =
        DoesOriginalGlassLiquidEntryPrecedeBlockingHit(
            LiquidSurfaceEntry,
            bWorldHit,
            Hit.Time);
    if (bPresentLiquidEntry)
    {
        PlayOriginalGlassFoley(
            GetWorld(),
            TEXT("Small Water Splash"),
            LiquidSurfaceEntry.WorldPoint);
        FString SplashError;
        if (!ARedFactionWeaponParticleFxActor::SpawnImpact(
                this,
                this,
                nullptr,
                OwningLevelActor.Get(),
                LiquidSurfaceEntry.WorldPoint,
                {TEXT("water_splash_small")},
                {OriginalGlassSmallWaterSplashRadiusCentimeters},
                LiquidSurfaceEntry.WorldNormal,
                SafeGlassDirection(
                    ManualVelocity,
                    FVector::ForwardVector),
                SplashError,
                true))
        {
            UE_LOG(
                LogRedFactionGlassShard,
                Verbose,
                TEXT("Unable to present the Original glass liquid-entry vclip: %s"),
                *SplashError);
        }
    }
    // The retail sweep classifies the liquid face before returning a solid
    // contact. Its small splash is pass-through: no bounce and no collision
    // budget decrement. Preserve deeper or nearer ordinary solid hits.
    const bool bLiquidSurfaceHit = bPresentLiquidEntry &&
        IsOriginalGlassLiquidSurfaceBlockingHit(
            LiquidSurfaceEntry,
            bWorldHit,
            Hit.ImpactPoint);
    const bool bHit = bWorldHit && !bLiquidSurfaceHit;
    ManualVelocity += Gravity * MovementDeltaSeconds;
    if (bHit)
    {
        const FVector HitNormal = SafeGlassDirection(
            Hit.ImpactNormal,
            FVector::UpVector);
        const float NormalSpeed = FVector::DotProduct(ManualVelocity, HitNormal);
        if (NormalSpeed < 0.0f)
        {
            if (bUseRetailPanePhysics)
            {
                --RemainingCollisionCount;
                const float ImpactSpeedCentimeters = ManualVelocity.Size();
                if (IsOriginalGlassDropImpactEligible(
                        IsOriginalGlassPointInsideLiquid(
                            OwningLevelActor.Get(),
                            Hit.ImpactPoint),
                        ImpactSpeedCentimeters,
                        OriginalProfile))
                {
                    AccumulateOriginalGlassDropImpact(
                        OwningLevelActor.Get(),
                        Hit.ImpactPoint,
                        ImpactSpeedCentimeters);
                }
                if (RemainingCollisionCount <= 0)
                {
                    SetActorLocation(Hit.ImpactPoint + HitNormal * 0.5f);
                    ApplyOriginalPaneContactDamage();
                    ManualVelocity = FVector::ZeroVector;
                    ManualAngularVelocityDegrees = FVector::ZeroVector;
                    bShardAtRest = true;
                    SetActorTickEnabled(false);
                    return;
                }

                const float Response = ManualMotionRandomStream.FRandRange(
                    OriginalProfile.OriginalBounceResponseMinimum,
                    OriginalProfile.OriginalBounceResponseMaximum);
                const FVector BounceDirection = SampleDirectionInCone(
                    ManualMotionRandomStream,
                    HitNormal,
                    OriginalProfile.OriginalBounceConeMinimumDot);
                ManualVelocity += BounceDirection *
                    ((1.0f + Response) * -NormalSpeed);
                ManualAngularVelocityDegrees = SafeGlassDirection(
                    ManualMotionRandomStream.VRand(),
                    FVector::UpVector) *
                    ManualMotionRandomStream.FRandRange(
                        OriginalProfile.OriginalMinimumAngularSpeedDegrees,
                        OriginalProfile.OriginalMaximumAngularSpeedDegrees);
            }
            else
            {
                const FVector NormalVelocity = HitNormal * NormalSpeed;
                const FVector TangentVelocity = ManualVelocity - NormalVelocity;
                ManualVelocity =
                    TangentVelocity *
                        FMath::Clamp(1.0f - CurrentFriction, 0.0f, 1.0f) -
                    NormalVelocity * CurrentElasticity;
                CurrentElasticity *= RedFactionDebrisRestitutionDecay;
            }
        }
        SetActorLocation(Hit.ImpactPoint + HitNormal * 0.5f);
    }
    else
    {
        SetActorLocation(End);
    }
    AddActorWorldRotation(FRotator(
        ManualAngularVelocityDegrees.Y * MovementDeltaSeconds,
        ManualAngularVelocityDegrees.Z * MovementDeltaSeconds,
        ManualAngularVelocityDegrees.X * MovementDeltaSeconds));
    ApplyOriginalPaneContactDamage();
}

void ARedFactionGlassShardActor::SetShardPaused(const bool bPaused)
{
    if (bShardPaused == bPaused)
    {
        return;
    }
    if (Pipeline == ERedFactionGlassPipeline::Unreal && ShardMeshComponent)
    {
        if (bPaused)
        {
            bWasSleepingBeforePause =
                !ShardMeshComponent->IsAnyRigidBodyAwake();
            PausedLinearVelocity = ShardMeshComponent->GetPhysicsLinearVelocity();
            PausedAngularVelocityDegrees =
                ShardMeshComponent->GetPhysicsAngularVelocityInDegrees();
            ShardMeshComponent->SetSimulatePhysics(false);
        }
        else
        {
            ShardMeshComponent->SetSimulatePhysics(true);
            ShardMeshComponent->SetPhysicsLinearVelocity(PausedLinearVelocity);
            ShardMeshComponent->SetPhysicsAngularVelocityInDegrees(
                PausedAngularVelocityDegrees);
            if (bWasSleepingBeforePause)
            {
                ShardMeshComponent->PutRigidBodyToSleep();
            }
        }
    }
    bShardPaused = bPaused;
}

void ARedFactionGlassShardActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason)
{
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<
                        URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(
                    GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }

    if (ShardMeshComponent)
    {
        ShardMeshComponent->OnComponentHit.RemoveDynamic(
            this,
            &ARedFactionGlassShardActor::HandleChaosShardHit);
        ShardMeshComponent->SetSimulatePhysics(false);
        ShardMeshComponent->SetUseCCD(false);
        ShardMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ShardMeshComponent->ClearCollisionConvexMeshes();
        ShardMeshComponent->ClearAllMeshSections();
        ShardMeshComponent->EmptyOverrideMaterials();
        ShardMeshComponent->SetPhysMaterialOverride(nullptr);
    }
    GlassPhysicalMaterial = nullptr;
    ShardVisualSection = FRedFactionMeshSection();
    Super::EndPlay(EndPlayReason);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionGlassShardGraphicsPipelineTransitionTest,
    "UnrealRed.Graphics.GlassShardPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGlassShardGraphicsPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    URedFactionImportLibrary::ResetRuntimePreviewCaches();

    struct FScopedGlassGraphicsWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionImportedLevelActor* LevelActor = nullptr;

        ~FScopedGlassGraphicsWorld()
        {
            if (IsValid(LevelActor))
            {
                ARedFactionGlassShardActor::DestroyOwnedShards(LevelActor);
                LevelActor->Destroy();
            }
            if (GameInstance)
            {
                GameInstance->Shutdown();
            }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;

    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(
        FName(*FString::Printf(
            TEXT("rf_glass_graphics_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("The glass graphics fixture has a game world"),
            Fixture.World))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
        Fixture.GameInstance->GetSubsystem<
            URedFactionGraphicsPipelineSubsystem>();
    if (!TestNotNull(TEXT("The glass graphics fixture has a pipeline subsystem"),
            GraphicsSubsystem))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }
    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);

    Fixture.LevelActor =
        Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(TEXT("The glass graphics fixture spawns a level actor"),
            Fixture.LevelActor))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }
    Fixture.LevelActor->bImportOnBeginPlay = false;
    Fixture.LevelActor->bSpawnLevelLights = false;
    Fixture.LevelActor->bApplyImportedEnvironmentLighting = false;
    Fixture.LevelActor->bBuildNavMeshOnImport = false;
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    if (!Fixture.LevelActor->HasActorBegunPlay())
    {
        // Commandlet dummy worlds do not always dispatch placed actors.
        Fixture.LevelActor->DispatchBeginPlay();
    }
    TestEqual(TEXT("The level resolves Original graphics before shards spawn"),
        Fixture.LevelActor->GetGraphicsPipeline(),
        ERedFactionGraphicsPipeline::Original);

    const FString TextureName(TEXT("gls_pipeline_fixture.tga"));
    UTexture2D* OriginalSurfaceTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            TEXT("The glass fixture creates isolated Original and Unreal texture variants"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                TextureName,
                OriginalSurfaceTexture,
                PrimeError)) ||
        !TestNotNull(TEXT("The glass fixture retains its Original texture variant"),
            OriginalSurfaceTexture))
    {
        if (!PrimeError.IsEmpty())
        {
            AddError(PrimeError);
        }
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }
    UTexture2D* OriginalDetailTexture = nullptr;
    FString DetailPrimeError;
    if (!TestTrue(
            TEXT("The Original glass fixture creates the decoded detail sampler"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                TEXT("ground_detailmap01.tga"),
                OriginalDetailTexture,
                DetailPrimeError)))
    {
        if (!DetailPrimeError.IsEmpty())
        {
            AddError(DetailPrimeError);
        }
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    FRedFactionGlassTriangle Triangle;
    Triangle.WorldPositions[0] = FVector(0.0, 0.0, 100.0);
    Triangle.WorldPositions[1] = FVector(100.0, 0.0, 100.0);
    Triangle.WorldPositions[2] = FVector(0.0, 100.0, 100.0);
    Triangle.UV0[0] = FVector2D(0.0, 0.0);
    Triangle.UV0[1] = FVector2D(1.0, 0.0);
    Triangle.UV0[2] = FVector2D(0.0, 1.0);
    Triangle.TextureName = TextureName;
    TestTrue(
        TEXT("The fixture spawns live Chaos shards while Original graphics is active"),
        ARedFactionGlassShardActor::SpawnUnrealFragments(
            Fixture.World,
            Fixture.LevelActor,
            {Triangle},
            FVector(25.0, 25.0, 100.0),
            FVector::UpVector,
            1000.0f,
            77,
            0x47525850) > 0);

    TArray<ARedFactionGlassShardActor*> Shards;
    GatherOwnedGlassShards(
        Fixture.World,
        Fixture.LevelActor,
        false,
        Shards);
    if (!TestTrue(TEXT("At least one owned glass shard is available"),
            !Shards.IsEmpty()))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    ARedFactionGlassShardActor* Shard = Shards[0];
    for (ARedFactionGlassShardActor* OwnedShard : Shards)
    {
        if (IsValid(OwnedShard) && !OwnedShard->HasActorBegunPlay())
        {
            // Exercise the production subscription/initial reconciliation in
            // commandlet worlds that do not automatically begin new actors.
            OwnedShard->DispatchBeginPlay();
        }
    }
    UMaterialInstanceDynamic* OriginalMaterial =
        Cast<UMaterialInstanceDynamic>(
            Shard->ShardMeshComponent->GetMaterial(0));
    UTexture* OriginalTexture = OriginalMaterial
        ? OriginalMaterial->K2_GetTextureParameterValue(
            TEXT("PreviewTexture"))
        : nullptr;
    TestNotNull(TEXT("Original glass uses a dynamic source material"),
        OriginalMaterial);
    TestNotNull(TEXT("Original glass binds a source texture variant"),
        OriginalTexture);
    const UMaterial* OriginalGlassParent = OriginalMaterial
        ? Cast<UMaterial>(OriginalMaterial->Parent)
        : nullptr;
    TestNotNull(
        TEXT("Original glass resolves its cooked generic translucent parent"),
        OriginalGlassParent);
    if (OriginalGlassParent)
    {
        TestEqual(
            TEXT("Original glass keeps refraction disabled"),
            OriginalGlassParent->RefractionMethod.GetValue(),
            RM_None);
        TestFalse(
            TEXT("Original glass does not enable translucent SSR"),
            OriginalGlassParent->bScreenSpaceReflections != 0);
    }
    if (OriginalTexture)
    {
        TestEqual(TEXT("Original glass uses bilinear RF filtering"),
            OriginalTexture->Filter,
            TF_Bilinear);
    }

    const FProcMeshSection* OriginalMeshSection =
        Shard->ShardMeshComponent->GetProcMeshSection(0);
    const int32 OriginalVertexCount = OriginalMeshSection
        ? OriginalMeshSection->ProcVertexBuffer.Num()
        : 0;
    const int32 OriginalIndexCount = OriginalMeshSection
        ? OriginalMeshSection->ProcIndexBuffer.Num()
        : 0;
    TestEqual(
        TEXT("A live Unreal glass wedge uses eighteen hard-edge vertices"),
        OriginalVertexCount,
        18);
    TestEqual(
        TEXT("A live Unreal glass wedge uses eight closed-prism triangles"),
        OriginalIndexCount,
        24);
    TestEqual(
        TEXT("A live Unreal glass wedge owns query-and-physics collision"),
        Shard->ShardMeshComponent->GetCollisionEnabled(),
        ECollisionEnabled::QueryAndPhysics);
    TestTrue(
        TEXT("Thin high-speed Unreal glass enables continuous collision detection"),
        Shard->ShardMeshComponent->BodyInstance.bUseCCD);
    TestTrue(
        TEXT("Unreal glass keeps Chaos gravity enabled"),
        Shard->ShardMeshComponent->IsGravityEnabled());
    TestTrue(
        TEXT("Unreal glass listens for Chaos contact events"),
        Shard->ShardMeshComponent->OnComponentHit.IsBound());
    const UPhysicalMaterial* ChaosGlassMaterial =
        Shard->ShardMeshComponent->BodyInstance.GetPhysMaterialOverride();
    TestNotNull(
        TEXT("Unreal glass installs an authored physical material"),
        ChaosGlassMaterial);
    if (ChaosGlassMaterial)
    {
        const FRedFactionMaterialPhysics& ExpectedGlassPhysics =
            GetRedFactionMaterialPhysics(ERedFactionMaterialId::Glass);
        TestTrue(
            TEXT("Chaos glass retains decoded friction"),
            FMath::IsNearlyEqual(
                ChaosGlassMaterial->Friction,
                ExpectedGlassPhysics.Friction));
        TestTrue(
            TEXT("Chaos glass retains decoded restitution"),
            FMath::IsNearlyEqual(
                ChaosGlassMaterial->Restitution,
                ExpectedGlassPhysics.Elasticity));
        TestTrue(
            TEXT("Chaos glass converts RF density to grams per cubic centimeter"),
            FMath::IsNearlyEqual(
                ChaosGlassMaterial->Density,
                ExpectedGlassPhysics.DensityKilogramsPerCubicMeter /
                    1000.0f));
        TestTrue(
            TEXT("Chaos glass carries the bounded linear sleep threshold"),
            FMath::IsNearlyEqual(
                ChaosGlassMaterial->SleepLinearVelocityThreshold,
                RedFactionDebrisSleepLinearSpeedCentimeters));
    }
    const FVector OriginalFirstPosition =
        OriginalMeshSection && OriginalVertexCount > 0
            ? OriginalMeshSection->ProcVertexBuffer[0].Position
            : FVector::ZeroVector;
    const bool bWasSimulatingPhysics =
        Shard->ShardMeshComponent->IsSimulatingPhysics();
    const FVector OriginalVelocity =
        Shard->ShardMeshComponent->GetPhysicsLinearVelocity();

    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Unreal);

    UMaterialInstanceDynamic* UnrealMaterial =
        Cast<UMaterialInstanceDynamic>(
            Shard->ShardMeshComponent->GetMaterial(0));
    UTexture* UnrealTexture = UnrealMaterial
        ? UnrealMaterial->K2_GetTextureParameterValue(TEXT("PreviewTexture"))
        : nullptr;
    TestNotNull(TEXT("The live shard receives an Unreal material"),
        UnrealMaterial);
    TestNotNull(TEXT("The live shard receives an Unreal texture variant"),
        UnrealTexture);
    TestNotEqual(TEXT("The Unreal switch replaces the shard material instance"),
        UnrealMaterial,
        OriginalMaterial);
    TestNotEqual(TEXT("The Unreal switch selects an immutable texture variant"),
        UnrealTexture,
        OriginalTexture);
    const UMaterial* UnrealGlassParent = UnrealMaterial
        ? Cast<UMaterial>(UnrealMaterial->Parent)
        : nullptr;
    TestNotNull(
        TEXT("Unreal glass resolves its cooked physical parent"),
        UnrealGlassParent);
    if (UnrealGlassParent)
    {
        TestEqual(
            TEXT("Unreal glass uses per-pixel forward surface lighting"),
            UnrealGlassParent->TranslucencyLightingMode.GetValue(),
            TLM_SurfacePerPixelLighting);
        TestEqual(
            TEXT("Unreal glass uses physical IOR refraction"),
            UnrealGlassParent->RefractionMethod.GetValue(),
            RM_IndexOfRefraction);
        TestTrue(
            TEXT("Unreal glass enables translucent SSR"),
            UnrealGlassParent->bScreenSpaceReflections != 0);
        TestTrue(
            TEXT("Unreal glass writes motion vectors while flying"),
            UnrealGlassParent->bOutputTranslucentVelocity != 0);
    }
    const FRedFactionGlassPipelineProfile UnrealGlassProfile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Unreal);
    if (UnrealMaterial)
    {
        TestTrue(
            TEXT("Unreal glass applies the optical roughness profile"),
            FMath::IsNearlyEqual(
                UnrealMaterial->K2_GetScalarParameterValue(
                    TEXT("PreviewRoughness")),
                UnrealGlassProfile.UnrealSurfaceRoughness));
        TestTrue(
            TEXT("Unreal glass applies the dielectric specular profile"),
            FMath::IsNearlyEqual(
                UnrealMaterial->K2_GetScalarParameterValue(
                    TEXT("PreviewSpecular")),
                UnrealGlassProfile.UnrealSurfaceSpecular));
        TestTrue(
            TEXT("Unreal glass applies the soda-lime IOR profile"),
            FMath::IsNearlyEqual(
                UnrealMaterial->K2_GetScalarParameterValue(
                    TEXT("PreviewGlassRefractionIndex")),
                UnrealGlassProfile.UnrealIndexOfRefraction));
        TestTrue(
            TEXT("Translucent glass does not misuse opaque StableMaterials maps"),
            FMath::IsNearlyZero(
                UnrealMaterial->K2_GetScalarParameterValue(
                    TEXT("PreviewPBREnabled"))));
    }
    if (UnrealTexture)
    {
        TestEqual(TEXT("Unreal glass follows texture-group filtering"),
            UnrealTexture->Filter,
            TF_Default);
    }
    TestTrue(TEXT("Unreal glass enables dynamic mesh shadows"),
        Shard->ShardMeshComponent->CastShadow);

    const FProcMeshSection* UnrealMeshSection =
        Shard->ShardMeshComponent->GetProcMeshSection(0);
    TestTrue(
        TEXT("The graphics switch preserves shard geometry and stable indexing"),
        UnrealMeshSection &&
            UnrealMeshSection->ProcVertexBuffer.Num() == OriginalVertexCount &&
            UnrealMeshSection->ProcIndexBuffer.Num() == OriginalIndexCount &&
            OriginalVertexCount > 0 &&
            UnrealMeshSection->ProcVertexBuffer[0].Position.Equals(
                OriginalFirstPosition));
    TestEqual(TEXT("The material-only switch preserves physics simulation"),
        Shard->ShardMeshComponent->IsSimulatingPhysics(),
        bWasSimulatingPhysics);
    TestTrue(TEXT("The material-only switch preserves shard velocity"),
        Shard->ShardMeshComponent->GetPhysicsLinearVelocity().Equals(
            OriginalVelocity,
            KINDA_SMALL_NUMBER));

    Shard->ShardMeshComponent->PutRigidBodyToSleep();
    TestFalse(
        TEXT("The pause fixture starts with a settled Unreal glass shard"),
        Shard->ShardMeshComponent->IsAnyRigidBodyAwake());
    Shard->SetShardPaused(true);
    TestFalse(
        TEXT("Imported-world pause suspends Chaos simulation"),
        Shard->ShardMeshComponent->IsSimulatingPhysics());
    Shard->SetShardPaused(false);
    TestTrue(
        TEXT("Imported-world resume restores Chaos simulation"),
        Shard->ShardMeshComponent->IsSimulatingPhysics());
    TestFalse(
        TEXT("Imported-world resume does not wake settled glass"),
        Shard->ShardMeshComponent->IsAnyRigidBodyAwake());

    const FVector MovingPauseVelocity(111.0, -37.0, 283.0);
    Shard->ShardMeshComponent->WakeAllRigidBodies();
    Shard->ShardMeshComponent->SetPhysicsLinearVelocity(
        MovingPauseVelocity);
    Shard->SetShardPaused(true);
    Shard->SetShardPaused(false);
    TestTrue(
        TEXT("A moving shard remains awake after imported-world resume"),
        Shard->ShardMeshComponent->IsAnyRigidBodyAwake());
    TestTrue(
        TEXT("A moving shard resumes with its captured velocity"),
        Shard->ShardMeshComponent->GetPhysicsLinearVelocity().Equals(
            MovingPauseVelocity,
            KINDA_SMALL_NUMBER));

    // Deliberately stale one shard, then prove a same-value Experience
    // reassertion reaches persistent owned fragments as well as level meshes.
    Shard->RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline::Original);
    UMaterialInstanceDynamic* StaleMaterial =
        Cast<UMaterialInstanceDynamic>(
            Shard->ShardMeshComponent->GetMaterial(0));
    UTexture* StaleTexture = StaleMaterial
        ? StaleMaterial->K2_GetTextureParameterValue(TEXT("PreviewTexture"))
        : nullptr;
    TestTrue(TEXT("The repair fixture creates a stale Original shard binding"),
        StaleTexture && StaleTexture->Filter == TF_Bilinear);
    Fixture.LevelActor->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Unreal);
    UMaterialInstanceDynamic* RepairedMaterial =
        Cast<UMaterialInstanceDynamic>(
            Shard->ShardMeshComponent->GetMaterial(0));
    UTexture* RepairedTexture = RepairedMaterial
        ? RepairedMaterial->K2_GetTextureParameterValue(
            TEXT("PreviewTexture"))
        : nullptr;
    TestTrue(TEXT("Reasserting Unreal repairs the persistent shard binding"),
        RepairedTexture && RepairedTexture->Filter == TF_Default);

    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalGlassPaneTessellationTest,
    "UnrealRed.Glass.OriginalPaneTessellation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalGlassPaneTessellationTest::RunTest(
    const FString& Parameters)
{
    const auto BuildSquare = [](
        const float SizeCentimeters,
        TArray<FRedFactionGlassTriangle>& OutTriangles)
    {
        OutTriangles.SetNum(2);
        const FVector Positions[4] = {
            FVector(0.0f, 0.0f, 0.0f),
            FVector(SizeCentimeters, 0.0f, 0.0f),
            FVector(SizeCentimeters, SizeCentimeters, 0.0f),
            FVector(0.0f, SizeCentimeters, 0.0f)};
        const FVector2D Uvs[4] = {
            FVector2D(0.0f, 0.0f),
            FVector2D(1.0f, 0.0f),
            FVector2D(1.0f, 1.0f),
            FVector2D(0.0f, 1.0f)};
        const int32 Indices[2][3] = {{0, 1, 2}, {0, 2, 3}};
        for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
        {
            for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
            {
                OutTriangles[TriangleIndex].WorldPositions[CornerIndex] =
                    Positions[Indices[TriangleIndex][CornerIndex]];
                OutTriangles[TriangleIndex].UV0[CornerIndex] =
                    Uvs[Indices[TriangleIndex][CornerIndex]];
                OutTriangles[TriangleIndex].VertexColors[CornerIndex] =
                    FLinearColor::White;
            }
            OutTriangles[TriangleIndex].TextureName = TEXT("gls_test.tga");
        }
    };

    const FRedFactionGlassPipelineProfile Profile =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);
    TArray<FRedFactionGlassTriangle> MeterPane;
    BuildSquare(100.0f, MeterPane);
    FRandomStream MeterStream(0x474C4153);
    TArray<FRedFactionOriginalGlassFragment> MeterFragments;
    BuildOriginalGlassFragments(
        MeterPane,
        Profile,
        MeterStream,
        MeterFragments);
    TestEqual(
        TEXT("A one-meter RF pane becomes a 5x5 cell grid"),
        MeterFragments.Num(),
        25);
    if (!MeterFragments.IsEmpty())
    {
        FRedFactionMeshSection RenderSection;
        BuildOriginalFragmentSection(
            MeterFragments[0],
            AverageFragmentPosition(MeterFragments[0]),
            RenderSection);
        TestEqual(
            TEXT("RF world cells use the decoded crack bitmap"),
            RenderSection.TextureName,
            FString(OriginalWorldGlassTexture));
        TestEqual(
            TEXT("RF world cells render as four-corner source quads"),
            RenderSection.Positions.Num(),
            4);
        TestEqual(
            TEXT("RF world quads use two source-bounded triangles"),
            RenderSection.Indices.Num(),
            6);
        TestTrue(
            TEXT("RF immediate-mode glass cells remain unlit/full-bright"),
            RenderSection.bFullBright);
        TestTrue(
            TEXT("RF glass cells use alpha-blended texture rendering"),
            RenderSection.bTransparent);
        TestEqual(
            TEXT("RF glass cells remain two-sided while tumbling"),
            RenderSection.DoubleSidedTriangleCount,
            2);
        TestFalse(
            TEXT("RF world cells render with decoded white vertices"),
            RenderSection.VertexColors.ContainsByPredicate(
                [](const FLinearColor& Color)
                {
                    return !Color.Equals(FLinearColor::White);
                }));
    }
    for (const FRedFactionOriginalGlassFragment& Fragment : MeterFragments)
    {
        TestEqual(TEXT("Rectangular pane cells retain four corners"), Fragment.VertexCount, 4);
        TestTrue(TEXT("Every pane cell has positive area"), OriginalFragmentArea(Fragment) > 0.0f);
        for (int32 VertexIndex = 0; VertexIndex < Fragment.VertexCount; ++VertexIndex)
        {
            const FVector& Position = Fragment.WorldPositions[VertexIndex];
            TestTrue(
                TEXT("Jittered cell positions remain on the source pane"),
                Position.X >= -KINDA_SMALL_NUMBER &&
                    Position.X <= 100.0f + KINDA_SMALL_NUMBER &&
                    Position.Y >= -KINDA_SMALL_NUMBER &&
                    Position.Y <= 100.0f + KINDA_SMALL_NUMBER &&
                    FMath::IsNearlyZero(Position.Z, KINDA_SMALL_NUMBER));
            const FVector2D& Uv = Fragment.UV0[VertexIndex];
            TestTrue(
                TEXT("Interpolated RF crack UVs remain in the authored pane range"),
                Uv.X >= -KINDA_SMALL_NUMBER &&
                    Uv.X <= 1.0 + KINDA_SMALL_NUMBER &&
                    Uv.Y >= -KINDA_SMALL_NUMBER &&
                    Uv.Y <= 1.0 + KINDA_SMALL_NUMBER);
        }
    }

    TArray<FRedFactionGlassTriangle> LargePane;
    BuildSquare(1000.0f, LargePane);
    FRandomStream LargeStream(0x474C4153);
    TArray<FRedFactionOriginalGlassFragment> LargeFragments;
    BuildOriginalGlassFragments(
        LargePane,
        Profile,
        LargeStream,
        LargeFragments);
    TestEqual(
        TEXT("RF's 16x16 vertex cap limits a pane to 225 cells"),
        LargeFragments.Num(),
        225);

    TArray<FRedFactionGlassTriangle> TriangularPane;
    TriangularPane.Add(MeterPane[0]);
    FRandomStream TriangleStream(0x474C4153);
    TArray<FRedFactionOriginalGlassFragment> TriangleFragments;
    BuildOriginalGlassFragments(
        TriangularPane,
        Profile,
        TriangleStream,
        TriangleFragments);
    TestEqual(
        TEXT("A non-quad pane remains source-shaped instead of becoming a circle"),
        TriangleFragments.Num(),
        1);
    TestEqual(
        TEXT("The non-quad fallback retains its three source corners"),
        TriangleFragments.IsEmpty() ? 0 : TriangleFragments[0].VertexCount,
        3);

    TestTrue(
        TEXT("RF radial damage reactivates older source-pane cells inside its radius"),
        IsOriginalGlassRadialReactivationEligible(
            ERedFactionGlassPipeline::Original,
            true,
            4,
            5,
            99.0,
            100.0));
    TestFalse(
        TEXT("RF radial damage cannot re-launch cells created by the same event"),
        IsOriginalGlassRadialReactivationEligible(
            ERedFactionGlassPipeline::Original,
            true,
            5,
            5,
            99.0,
            100.0));
    TestFalse(
        TEXT("RF radial damage does not consume the clutter-particle lane"),
        IsOriginalGlassRadialReactivationEligible(
            ERedFactionGlassPipeline::Original,
            false,
            4,
            5,
            99.0,
            100.0));
    TestFalse(
        TEXT("RF radial damage does not rewrite Unreal Glass Chaos motion"),
        IsOriginalGlassRadialReactivationEligible(
            ERedFactionGlassPipeline::Unreal,
            true,
            4,
            5,
            99.0,
            100.0));
    return TestFalse(
        TEXT("RF radial shard tests use a strict inside-radius comparison"),
        IsOriginalGlassRadialReactivationEligible(
            ERedFactionGlassPipeline::Original,
            true,
            4,
            5,
            100.0,
            100.0));
}
#endif
