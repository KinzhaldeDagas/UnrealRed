#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportTypes.h"
#include "RedFactionImportLibrary.generated.h"

class UProceduralMeshComponent;
class UTexture2D;
struct FProcMeshTangent;

UCLASS()
class UNREALRED_API URedFactionImportLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    // Releases process-global transient textures/material instances when the
    // selected RF installation changes. Existing components retain any
    // resources they still reference until their visuals are rebuilt.
    static void ResetRuntimePreviewCaches();

#if WITH_DEV_AUTOMATION_TESTS
    // Seeds one single-frame retail-side texture without requiring a selected
    // RF installation, so cross-pipeline tests can exercise the shipped PBR
    // library while preserving Original/Unreal source isolation.
    static bool PrimeSyntheticRuntimePreviewTextureForAutomation(
        const FString& LogicalName,
        UTexture2D*& OutTexture,
        FString& OutError);
#endif

    static bool FindTextureMeanColor(UObject* WorldContextObject, const FString& TextureName, FLinearColor& OutColor);

    static bool LoadVirtualTexturePreview(
        UObject* WorldContextObject,
        const FString& TextureName,
        UTexture2D*& OutTexture,
        bool& bOutHasAlpha,
        FString& OutResolvedLogicalName,
        FString& OutError);

    static bool LoadVirtualAnimatedTexturePreview(
        UObject* WorldContextObject,
        const FString& TextureName,
        UTexture2D*& OutTexture,
        bool& bOutHasAlpha,
        FString& OutResolvedLogicalName,
        FString& OutError);

    static bool LoadVirtualTexturePreviewFrame(
        UObject* WorldContextObject,
        const FString& TextureName,
        int32 FrameIndex,
        UTexture2D*& OutTexture,
        bool& bOutHasAlpha,
        FString& OutResolvedLogicalName,
        int32& OutFrameCount,
        float& OutFramesPerSecond,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualMesh(UObject* WorldContextObject, const FString& LogicalFileName, FRedFactionMeshAsset& OutMesh, FString& OutError);

    // Native common-model kind1: guard the32-byte authored-name stage, replace
    // its last-dot suffix with .v3m, and load one resource without aliases.
    static bool LoadVirtualMeshExact(UObject* WorldContextObject, const FString& NativeAuthoredFileName,
        FRedFactionMeshAsset& OutMesh, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualAnimation(UObject* WorldContextObject, const FString& LogicalFileName, FRedFactionAnimationAsset& OutAnimation, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool BuildFaithfulBoneSystem(const FRedFactionMeshAsset& MeshAsset, FRedFactionFaithfulBoneSystem& OutBoneSystem, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool BuildFaithfulBindPose(
        const FRedFactionFaithfulBoneSystem& BoneSystem,
        FRedFactionFaithfulAnimationPose& OutPose,
        FString& OutError);

    UFUNCTION(BlueprintPure, Category="Red Faction|Animation")
    static FRedFactionFaithfulAnimationPlaybackSettings MakeFaithfulRfaPlaybackSettings();

    // RF.exe sub_5BA660/sub_5BA870 remap linear segment time with the
    // current key's signed outgoing control and the next key's signed incoming
    // control before packed-quaternion interpolation.
    static float RemapFaithfulRfaRotationSegmentAlpha(
        float LinearAlpha,
        int32 CurrentOutgoingEaseControl,
        int32 NextIncomingEaseControl);

    // Reproduces RF.exe's signed-int16 quaternion interpolation, including
    // the zero-dot negated-next-key tie and component truncation.
    static FQuat InterpolateFaithfulRfaRotationSegment(
        const FRedFactionAnimationBoneTrack& Track,
        int32 CurrentKeyIndex,
        int32 NextKeyIndex,
        float Alpha);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static float ResolveFaithfulRfaSampleTime(
        const FRedFactionAnimationAsset& AnimationAsset,
        float SampleTimeSeconds,
        bool bLooping,
        bool& bOutLoopedSampleTime);

    UFUNCTION(BlueprintPure, Category="Red Faction|Animation")
    static float ComputeFaithfulRfaSamplePhase01(
        const FRedFactionAnimationAsset& AnimationAsset,
        float SampleTimeSeconds);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool SampleFaithfulRfaPose(
        const FRedFactionFaithfulBoneSystem& BoneSystem,
        const FRedFactionAnimationAsset& AnimationAsset,
        float SampleTimeSeconds,
        const FRedFactionFaithfulAnimationPlaybackSettings& PlaybackSettings,
        FRedFactionFaithfulAnimationPose& OutPose,
        FString& OutError);

    static bool ValidateFaithfulRfaPose(
        const FRedFactionFaithfulBoneSystem& BoneSystem,
        const FRedFactionFaithfulAnimationPose& Pose,
        FRedFactionFaithfulPoseValidationMetrics& OutMetrics,
        FString& OutError);

    static bool ValidateFaithfulRenderedPose(
        const TArray<FRedFactionMeshSection>& Sections,
        const TArray<FRedFactionFaithfulPropPointTransform>& PropPointTransforms,
        FRedFactionFaithfulRenderedPoseValidationMetrics& OutMetrics,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool BuildSkinnedMeshSectionsFromFaithfulPose(
        const FRedFactionMeshAsset& MeshAsset,
        const FRedFactionAnimationAsset& AnimationAsset,
        const FRedFactionFaithfulAnimationPose& Pose,
        int32 LodIndex,
        bool bApplyMorphSample,
        TArray<FRedFactionMeshSection>& OutSections,
        FString& OutError);

    static FVector TransformFaithfulSkinnedPosition(
        const FVector& BindPosition,
        const FTransform& AnimatedModelTransform,
        const FTransform& InverseBindTransform);

    // Reuses the importer's UV-derived basis for live Unreal deformation.
    static void GenerateProceduralMeshTangents(
        const TArray<FVector>& Positions, const TArray<int32>& Indices,
        const TArray<FVector>& Normals, const TArray<FVector2D>& UVs,
        TArray<FProcMeshTangent>& OutTangents);

    // Uses the same 15-Hz curve evaluator as the runtime material ticker.
    // Original's CPU-lit character/weapon path needs the value before the
    // material stage so it can apply RF's exact RGB8 self-illumination floor.
    static float ResolveRetailMaterialSelfIlluminationForSection(
        const FRedFactionMeshSection& Section,
        double RenderTimeTicks);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool BuildFaithfulPropPointTransforms(
        const FRedFactionMeshAsset& MeshAsset,
        const FRedFactionFaithfulAnimationPose& Pose,
        int32 LodIndex,
        TArray<FRedFactionFaithfulPropPointTransform>& OutPropPointTransforms,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation", meta=(WorldContext="WorldContextObject"))
    static bool BuildProceduralMeshFromFaithfulPose(
        UObject* WorldContextObject,
        UProceduralMeshComponent* ProceduralMeshComponent,
        const FRedFactionMeshAsset& MeshAsset,
        const FRedFactionAnimationAsset& AnimationAsset,
        const FRedFactionFaithfulAnimationPose& Pose,
        int32 LodIndex,
        bool bApplyMorphSample,
        bool bCreateCollision,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool SampleFaithfulRfaBoneTrackTransform(
        const FRedFactionAnimationAsset& AnimationAsset,
        const FRedFactionAnimationBoneTrack& Track,
        const FTransform& ReferenceTransform,
        float SampleTimeSeconds,
        bool bIsRootBone,
        const FRedFactionFaithfulAnimationPlaybackSettings& PlaybackSettings,
        FTransform& OutTransform,
        bool& bOutAppliedHeaderTotalMotionToRoot,
        float& OutHeaderMotionAlpha,
        FTransform& OutHeaderRootMotionTransform,
        FString& OutError);

    UFUNCTION(BlueprintPure, Category="Red Faction|Animation")
    static float ComputeFaithfulRfaRampAlpha(
        const FRedFactionAnimationAsset& AnimationAsset,
        float SampleTimeSeconds);

    UFUNCTION(BlueprintPure, Category="Red Faction|Animation")
    static float ComputeFaithfulRfaStateTransitionBlendAlpha(
        const FRedFactionAnimationAsset& PreviousAnimation,
        const FRedFactionAnimationAsset& NextAnimation,
        float ElapsedTransitionTimeSeconds);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool ExtractFaithfulRfaHeaderRootMotionDelta(
        const FRedFactionAnimationAsset& AnimationAsset,
        float FromSampleTimeSeconds,
        float ToSampleTimeSeconds,
        FTransform& OutDeltaTransform,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Animation")
    static bool SampleFaithfulRfaMorphPositions(
        const FRedFactionAnimationAsset& AnimationAsset,
        float SampleTimeSeconds,
        TArray<FVector>& OutPositions,
        bool& bOutUsedVersion7Timing,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool BuildProceduralMeshFromVirtualMesh(UObject* WorldContextObject, UProceduralMeshComponent* ProceduralMeshComponent, const FString& LogicalFileName, int32 LodIndex, bool bCreateCollision, FString& OutError);

    // Retail projectile VSFX 3.13/3.14 uses embedded-material SFXO records.
    // Respawn presentation uses the verified VSFX 4.6 SFXO + external MATL
    // layout; other 4.x particle/object families remain separate concerns.
    static bool BuildProceduralMeshFromVirtualVfx(
        UObject* WorldContextObject,
        UProceduralMeshComponent* ProceduralMeshComponent,
        const FString& LogicalFileName,
        bool bCreateCollision,
        FString& OutError);

    // A still model of several parts, each at its place, its glowing panes
    // marked additive.
    static bool LoadVirtualVfxModelSections(
        UObject* WorldContextObject,
        const FString& LogicalFileName,
        TArray<FRedFactionMeshSection>& OutSections,
        FString& OutError);

    // Only the parts of a cockpit that show numbers, gauges and lamps.
    static bool LoadVirtualVfxDialSections(
        UObject* WorldContextObject,
        const FString& LogicalFileName,
        TArray<FRedFactionMeshSection>& OutSections,
        FString& OutError);

    static bool BuildProceduralMeshFromVirtualVfxFrame(
        UObject* WorldContextObject,
        UProceduralMeshComponent* ProceduralMeshComponent,
        const FString& LogicalFileName,
        int32 FrameIndex,
        bool bCreateCollision,
        int32& OutFrameCount,
        float& OutFramesPerSecond,
        float& OutDurationSeconds,
        FString& OutError);

    static bool LoadVirtualVfxFrameSections(
        UObject* WorldContextObject,
        const FString& LogicalFileName,
        int32 FrameIndex,
        TArray<FRedFactionMeshSection>& OutSections,
        int32& OutFrameCount,
        float& OutFramesPerSecond,
        float& OutDurationSeconds,
        FString& OutError);

    static bool ParseTableText(
        const FString& LogicalFileName,
        const FString& Text,
        FRedFactionTableDocument& OutDocument,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualTable(UObject* WorldContextObject, const FString& LogicalFileName, FRedFactionTableDocument& OutDocument, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualStringsTable(UObject* WorldContextObject, const FString& LogicalFileName, TArray<FRedFactionStringEntry>& OutEntries, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualItemsTable(UObject* WorldContextObject, const FString& LogicalFileName, TArray<FRedFactionItemClassDefinition>& OutItems, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualClutterTable(UObject* WorldContextObject, const FString& LogicalFileName, TArray<FRedFactionClutterClassDefinition>& OutClutterDefinitions, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualLevel(UObject* WorldContextObject, const FString& LogicalLevelName, FRedFactionLevelGeometry& OutGeometry, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool LoadVirtualLevelStaticGeometry(UObject* WorldContextObject, const FString& LogicalLevelName, FRedFactionLevelGeometry& OutGeometry, FString& OutError);

    static void ExtractMeshSectionsFromLevelData(const FRedFactionLevelGeometry& Geometry, int32 RoomIndex, bool bIncludeTransparent, bool bIncludeSkyRooms, TArray<FRedFactionMeshSection>& OutSections, bool bIncludeRfGeomodEligibleTransparent = false);

    // Local RF solid geometry with an independently owned authored rigid pose.
    static bool ExtractMeshSectionsFromMovingSolid(const FRedFactionMovingSolid& Solid,
        const FRedFactionLevelGeometry& ContainingLevel, TArray<FRedFactionMeshSection>& OutSections,
        FTransform& OutAuthoredTransform, FString& OutError);

    static void PartitionMeshSectionsForUnrealGeo(const TArray<FRedFactionMeshSection>& SourceSections, float ChunkSize, int32 MaxTrianglesPerChunk, TArray<FRedFactionMeshSection>& OutSections);

    static bool BuildProceduralMeshFromSections(UObject* WorldContextObject, UProceduralMeshComponent* ProceduralMeshComponent, const TArray<FRedFactionMeshSection>& Sections, bool bCreateCollision, FString& OutError, TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride = {}, const TFunction<bool()>& IsCurrent = {});

    static bool RefreshProceduralMeshMaterials(UObject* WorldContextObject, UProceduralMeshComponent* ProceduralMeshComponent, const TArray<FRedFactionMeshSection>& Sections, FString& OutError, TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride = {});

    static bool UpdateProceduralMeshSections(UObject* WorldContextObject, UProceduralMeshComponent* ProceduralMeshComponent, const TArray<FRedFactionMeshSection>& Sections, const TArray<int32>& SectionIndices, bool bCreateCollision, FString& OutError, TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride = {});

    static bool ExtractMeshSectionsFromMeshAsset(
        const FRedFactionMeshAsset& MeshAsset,
        int32 LodIndex,
        TArray<FRedFactionMeshSection>& OutSections,
        FString& OutError);

    static bool BuildProceduralMeshFromMeshAsset(UObject* WorldContextObject, UProceduralMeshComponent* ProceduralMeshComponent, const FRedFactionMeshAsset& MeshAsset, int32 LodIndex, bool bCreateCollision, FString& OutError);

    static bool BuildProceduralMeshFromLevelData(UObject* WorldContextObject, UProceduralMeshComponent* ProceduralMeshComponent, const FRedFactionLevelGeometry& Geometry, int32 RoomIndex, bool bIncludeTransparent, bool bIncludeSkyRooms, bool bCreateCollision, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import", meta=(WorldContext="WorldContextObject"))
    static bool BuildProceduralMeshFromVirtualLevel(UObject* WorldContextObject, UProceduralMeshComponent* ProceduralMeshComponent, const FString& LogicalLevelName, int32 RoomIndex, bool bIncludeTransparent, bool bIncludeSkyRooms, bool bCreateCollision, FString& OutError);
};
