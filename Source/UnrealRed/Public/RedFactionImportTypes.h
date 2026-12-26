#pragma once

#include "CoreMinimal.h"
#include "RedFactionUnrealGeoPipeline.h"
#include "RedFactionOriginalLightingMath.h"
#include "RedFactionLevelEffects.h"
#include "RedFactionImportTypes.generated.h"

class UTexture2D;

UENUM(BlueprintType)
enum class ERedFactionSurfaceProvenance : uint8
{
    OriginalWorld,
    GeneratedCutter,
    GeneratedRepair,
};

UENUM(BlueprintType)
enum class ERedFactionAnimationRotationInterpretation : uint8
{
    Absolute = 0,
    ReferenceTimesTrack = 1,
    TrackTimesReference = 2,
};

UENUM(BlueprintType)
enum class ERedFactionAnimationPositionInterpretation : uint8
{
    Absolute = 0,
    ReferencePlusTrack = 1,
    ReferencePlusRotatedTrack = 2,
    RotatedAbsolute = 3,
    InverseRotatedAbsolute = 4,
};

// RF.i64 rf_material_texture_slot_select_frame @ 0x005C90F0. Modes 0 and 2
// share the same modulo behavior; their higher-level semantic distinction is
// not required by frame selection.
UENUM(BlueprintType)
enum class ERedFactionMaterialTexturePlaybackMode : uint8
{
    Loop = 0,
    HoldFinalFrame = 1,
    LoopMode2 = 2,
};

USTRUCT(BlueprintType)
struct FRedFactionMeshMaterialFlags
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBit0 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBit3 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBit4 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UnknownMask = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshMaterial
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString DiffuseMapName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float SelfIllumination = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float SpecularStrength = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float SpecularAlignmentCutoff = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ReflectionAmount = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ReflectionMapName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Flags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionMeshMaterialFlags DecodedFlags;

    // RF.i64 rf_renderer_compute_mesh_vertex_specular_rgb8 @ 0x0052A1E0.
    // The singular cutoff==1 case is rejected here because retail performs no
    // guard and would otherwise propagate a non-finite value into UE.
    bool TryEvaluateRetailSpecularWeight(
        float ReflectedViewAlignment,
        float LightAttenuation,
        float& OutWeight) const;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshRenderMode
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TextureSource = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TextureSourceName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ColorOp = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ColorOpName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AlphaOp = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AlphaOpName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AlphaBlend = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AlphaBlendName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ZBufferType = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ZBufferTypeName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FogType = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString FogTypeName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UnknownMask = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshChunkHeaderRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RuntimeRenderFlags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeDataBaseAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimePositionsAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeNormalsAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeTexCoordsAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimePlaneDataAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeFaceIndicesAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeSamePositionOffsetsAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeBoneLinksAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TextureRefIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeMorphVertexMapAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedVerticesCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedTrianglesCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedPositionBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedIndexBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedWeightBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedTexcoordBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedSamePositionOffsetsBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PackedTrailingHighWord = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ResolvedMaterialIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ResolvedTextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> ReservedBeforeTextureIndex;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> ReservedAfterTextureIndex;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ReservedBeforeNonZeroByteCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ReservedAfterNonZeroByteCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRuntimePointersMatchBatchLayout = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bPackedBatchInfoMatchesChunkInfo = false;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshSection
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MaterialIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RenderFlags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionMeshRenderMode DecodedRenderMode;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TextureName;

    // INDEX_NONE retains the shared preview ticker. Particle billboards set an
    // explicit frame because RF selects VBM frames independently per particle.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PreviewTextureFrameIndex = INDEX_NONE;

    // RF runtime material texture slots store an absolute 15-Hz start tick,
    // playback-speed multiplier, and mode. These defaults reproduce the
    // ordinary looping VBM behavior; callers with decoded slot state can carry
    // that state without replacing shared animated-texture ownership.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float PreviewTextureAnimationStartTick = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float PreviewTextureAnimationSpeed = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    ERedFactionMaterialTexturePlaybackMode PreviewTextureAnimationPlaybackMode =
        ERedFactionMaterialTexturePlaybackMode::Loop;

    // Optional RF runtime-material state. Static V3D/V3C material records do
    // not contain these curves, but runtime material owners can transport the
    // decoded type-1 second slot and the shared 15-Hz curve rate explicitly.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PreviewRuntimeMaterialType = 0;

    // Runtime material type 2 applies these exact RGBA8 bytes after the
    // self-illumination floor. RGB is decoded; alpha remains separately owned
    // by the common material-alpha curve.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FColor PreviewRuntimeMaterialTint = FColor::White;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString PreviewSecondaryTextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float PreviewSecondaryTextureAnimationStartTick = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float PreviewSecondaryTextureAnimationSpeed = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    ERedFactionMaterialTexturePlaybackMode PreviewSecondaryTextureAnimationPlaybackMode =
        ERedFactionMaterialTexturePlaybackMode::Loop;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float PreviewMaterialCurveRate = 15.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> PreviewTextureCrossfadeKeys;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> PreviewSelfIlluminationKeys;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> PreviewMaterialAlphaKeys;

    // V3D/V3C material records are declared after their LOD payloads. The
    // resolved record is copied onto each section after parsing so animated,
    // skinned, weapon, and procedural rebuild paths cannot lose its channels.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasSourceMeshMaterial = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionMeshMaterial SourceMeshMaterial;

    // V3D/V3C material tables can retain reflection bitmaps even when the
    // selected LOD explicitly disables its reflecting-material stage. Keep the
    // LOD gate on each section so Original does not reinterpret dormant source
    // metadata as a live environment reflection.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSourceLodUsesReflectingMaterials = false;

    // RF.i64 rf_d3d8_submit_mesh_faces @ 0x005D8346 gives source LOD flag
    // 0x8 priority over the type-0 material and texture state branches.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSourceLodUsesType0StateOverride = false;

    // RF.i64 rf_renderer_compute_nonworld_diffuse_rgb8 @ 0x0052A000 and
    // rf_d3d8_submit_mesh_faces @ 0x005D78B0. Character/viewmodel owners set
    // this runtime transport bit so Original consumes the decoded per-vertex
    // RGB8 result instead of evaluating Unreal's Default Lit BRDF. Unreal
    // deliberately ignores it and retains the source colors for PBR shading.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Lighting")
    bool bOriginalNonWorldVertexLighting = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LightmapIndex = INDEX_NONE;

    // RFL lightmaps are shared by every spatial chunk derived from a section.
    // The texture is transient; VertexColors remain populated as a safe fallback.
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> SourceLightmapTexture = nullptr;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SourceLightmapCacheKey;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bFullBright = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bTransparent = false;

    // RF retains hidden portal/ShowSky/invisible faces in world topology while
    // excluding them from solid rendering.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRfSurfaceRenderable = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bShowSky = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bAdditive = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bDisableDepthTest = false;

    // RF's world-light pass redraws receiver polygons with glograd.tga rather
    // than asking the base material to evaluate a conventional light model.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Lighting")
    bool bOriginalDynamicLightOverlay = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Lighting")
    int32 OriginalDynamicLightIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Lighting")
    float OriginalDynamicLightIntensityMultiplier = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSkinned = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 SourceRoomIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 SourceRoomId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bSourceOutsideRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bSourceSkyRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> SourceLinkedRoomIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> Positions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> Indices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> Normals;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector2D> UV0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector2D> UV1;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FLinearColor> VertexColors;

    // Generated surfaces retain RF ambient shading data; the active graphics
    // pipeline decides whether the material consumes it.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bUseVertexColorsAsSurfaceShading = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bUnrealGeoInteriorSurface = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bUnrealGeoDebrisSurface = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> TriangleFlags;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> TriangleSourceFaceIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FVector> TriangleSourceNormals;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> TrianglePortalValues;

    // Original RFL face flags remain separate from model triangle flags. RF's
    // terrain-component predicate reads bits 0x04/0x08 from this face field.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> TriangleSourceFaceFlags;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<ERedFactionSurfaceProvenance> TriangleProvenance;

    // Generated and subsequently clipped triangles retain the immutable
    // UnrealGeo operation that authored them. Baseline RF triangles use
    // Unspecified/INDEX_NONE.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<EUnrealGeoDestructionPipeline> TriangleUnrealGeoPipelines;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> TriangleUnrealGeoOperationSequences;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 DoubleSidedTriangleCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TriangleUnknownFlagMask = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector4> TrianglePlanes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> SamePositionVertexOffsets;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> OriginalVertexIndexMap;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> MorphVertexMap;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector2D> RawTailFloatPairs;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> RawTailBytes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRawTailDecodedAsFloatPairs = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bTailRepresentsMorphVertexMap = false;

    UPROPERTY()
    TArray<FColor> BoneIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FColor> RawBoneWeightBytes;

    UPROPERTY()
    TArray<FVector4> BoneWeights;

    UPROPERTY()
    TArray<int32> BonePalette;

    UPROPERTY()
    TArray<FColor> PaletteBoneIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 WeightedBoneInfluenceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 InvalidWeightedBoneInfluenceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MaxVertexInfluenceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 WeightByteSumMin = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 WeightByteSumMax = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Non255WeightByteSumVertexCount = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshBone
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ParentIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector InverseBindTranslation = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FQuat InverseBindRotation = FQuat::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasReconstructedBindPose = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BindModelTranslation = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FQuat BindModelRotation = FQuat::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BindLocalTranslation = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FQuat BindLocalRotation = FQuat::Identity;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshPropPoint
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FQuat Rotation = FQuat::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ParentBoneIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> RawTransformValues;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshCollisionSphere
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 BoneIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float Radius = 0.0f;

    // Original CSPH XYZ, promoted directly from binary32 without axis or
    // centimeter conversion. Physical class caches consume these RF values.
    UPROPERTY() FVector RawPositionRF = FVector::ZeroVector;
    UPROPERTY() bool bHasRawPositionRF = false;

    // CSPH+40 is an RF-unit float. Keep it before the compatibility cm
    // conversion so native consumers retain its range and source precision.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RawRadiusRF = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasRawRadiusRF = false;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshSubmeshNameRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ReferencedName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float Value = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMatchesSubmeshName = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bValueIsZero = false;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshPreCcrunchDumbSection
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString GroupName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> RawValues;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshTextureBindingRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MaterialIndex = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString DiffuseMapName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMatchesReferencedMaterialDiffuseMap = false;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshBatchInfoRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 VerticesCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TrianglesCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 VertexPositionsSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FaceIndicesSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SamePositionOffsetsSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 WeightIndicesSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TexCoordsSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RenderFlags = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshBatchLayoutRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 PositionsOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 NormalsOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 TexCoordsOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 IndicesOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 PlaneDataOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 SamePositionOffsetsOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 BoneLinksOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 MorphTailOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 MorphTailSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMorphTailDecodedAsFloatPairs = false;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshLodFlags
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMorphVerticesMap = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bCharacter = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bReflection = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBit0x08 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bDetailedCollision = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bFacePlanes = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBit0x40 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBit0x80 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UnknownMask = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshLodModel
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float MinDistance = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Flags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionMeshLodFlags DecodedFlags;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 DeclaredVertexCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 DeclaredDataSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasOriginalVertexIndexMap = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasMorphVertexMap = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bCharacterWeights = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bUsesReflectingMaterials = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasFacePlanes = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 BatchCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 PropCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TextureBindingCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SeparatorMarker = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSeparatorMarkerMatchesObservedValues = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMatchesObservedV3cLayout = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 PropDataOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 LayoutRemainderBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RuntimeDataBaseAddress = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRuntimeDataBaseAddressConsistent = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshChunkHeaderRecord> ChunkHeaders;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshTextureBindingRecord> TextureBindings;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshBatchInfoRecord> BatchInfos;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshBatchLayoutRecord> BatchLayouts;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshPropPoint> PropPoints;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshSection> Sections;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshSubmesh
{
    GENERATED_BODY()

    // Raw MSUB header values used by RF model/AI bounds. Keep these before
    // centimeter conversion, which can round the binary32 sphere radius.
    UPROPERTY() FVector NativeBoundsOriginRF = FVector::ZeroVector;
    UPROPERTY() float NativeBoundsRadiusRF = 0.0f;
    UPROPERTY() FVector NativeBoundsMinRF = FVector::ZeroVector;
    UPROPERTY() FVector NativeBoundsMaxRF = FVector::ZeroVector;
    UPROPERTY() bool bHasNativeBounds = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString GroupName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Version = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsOrigin = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float BoundsRadius = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMin = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMax = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshMaterial> Materials;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshSubmeshNameRecord> NameRecords;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshLodModel> Lods;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshContainerSection
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SectionIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Type = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TypeName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TypeTag;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 HeaderOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 PayloadOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 DeclaredPayloadSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 ConsumedPayloadSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 SkippedPayloadSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 EndOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bParsed = false;
};

USTRUCT(BlueprintType)
struct FRedFactionMeshAsset
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bAnimatedSource = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SourceArchivePath;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 SourceArchiveOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 SourceArchiveSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SourceByteCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ContainerSignature = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ContainerTypeName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ContainerVersion = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ContainerHeaderSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ContainerSectionAlignment = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasExplicitEndSection = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 ContainerBytesConsumed = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderSubmeshCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderMeshVertexCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderMeshFaceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderMeshNormalCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderMeshMaterialCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderLodMeshCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderPreCcrunchDumbSectionCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 HeaderCollisionSphereCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshContainerSection> ContainerSections;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshBone> Bones;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RootBoneIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshCollisionSphere> CollisionSpheres;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshPreCcrunchDumbSection> PreCcrunchDumbSections;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionMeshSubmesh> Submeshes;
};

USTRUCT(BlueprintType)
struct FRedFactionAnimationPackedQuaternion
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 X = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Y = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Z = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 W = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionAnimationBoneTrack
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float BlendWeight = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SourceOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> RotationTimeTicks;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> RotationTimes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FQuat> Rotations;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionAnimationPackedQuaternion> PackedRotations;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> RotationIncomingEaseControlValues;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> RotationOutgoingEaseControlValues;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> RotationTrailingWordValues;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> PositionTimeTicks;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> PositionTimes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> Positions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> PositionInTangents;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> PositionOutTangents;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> AlternativePositions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> AlternativePositionInTangents;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> AlternativePositionOutTangents;
};

USTRUCT(BlueprintType)
struct FRedFactionAnimationMorphKeyframe
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TimeTicks = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float TimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasExplicitTime = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> Positions;
};

USTRUCT(BlueprintType)
struct FRedFactionAnimationAsset
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Version = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 StartTimeTicks = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 EndTimeTicks = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RampInTimeTicks = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RampOutTimeTicks = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float StartTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float EndTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float DurationSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RampInTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RampOutTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float PositionReduction = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RotationReduction = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FQuat TotalRotation = FQuat::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector TotalTranslation = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRotationKeysUseSignedEncoding = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RotationKeysWithHighBitComponents = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RotationKeysWithNonZeroEaseControls = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RotationKeysWithNonZeroTrailingWords = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ZeroBlendWeightTrackCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 NonZeroBlendWeightTrackCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bAllBlendWeightsZero = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float MinBlendWeight = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float MaxBlendWeight = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MorphVerticesCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MorphKeyframesCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MorphVertexMappingsOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MorphKeyframeDataOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SourceByteCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ParsedPayloadEndOffset = 0;

    // Exact 72-byte on-disk header, retained before quaternion normalization
    // and coordinate conversion so diagnostic writers can reproduce its bits.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> RawHeaderBytes;

    // Exact contiguous bone-track region. This preserves source float bits,
    // packed keys, and any fields that also have decoded runtime projections.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> RawBoneTrackPayloadBytes;

    // Retail files align the morph-keyframe region independently from the
    // int16 morph-vertex mapping table. Preserve those otherwise opaque bytes.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> MorphMappingPaddingBytes;

    // Exact version-specific morph-keyframe region: version 7 float samples,
    // or version 8 times, bounds, and quantized samples.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> RawMorphKeyframePayloadBytes;

    // Preserve any future/unknown payload after the currently decoded RFA
    // regions rather than silently discarding it.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> TrailingPayloadBytes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMorphKeyframesHaveExplicitTimes = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMorphKeyframesUseQuantizedBounds = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector MorphBoundsMin = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector MorphBoundsMax = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> MorphVertexMappings;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionAnimationMorphKeyframe> MorphKeyframes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> BoneTrackOffsets;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionAnimationBoneTrack> BoneTracks;
};

USTRUCT(BlueprintType)
struct FRedFactionFaithfulAnimationPlaybackSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    bool bUseLocalSpace = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    bool bUseAlternativePositionDecode = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    ERedFactionAnimationPositionInterpretation PositionInterpretation = ERedFactionAnimationPositionInterpretation::Absolute;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    ERedFactionAnimationRotationInterpretation RotationInterpretation = ERedFactionAnimationRotationInterpretation::Absolute;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    // RF.exe stores total motion and contains unreferenced utility helpers for
    // it, but retail pose evaluation never applies it to the root track. Keep
    // this as an explicit Unreal-only extension rather than the RF default.
    bool bApplyHeaderTotalMotionToRoot = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    bool bLooping = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    TArray<ERedFactionAnimationPositionInterpretation> PerBonePositionInterpretations;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Animation")
    TArray<ERedFactionAnimationRotationInterpretation> PerBoneRotationInterpretations;
};

USTRUCT(BlueprintType)
struct FRedFactionFaithfulBoneSystem
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bIsValid = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bUsedReconstructedBindPose = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bBuiltFromStoredInverseBindTransforms = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<FString> BoneNames;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<int32> ParentIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    int32 RootBoneIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<int32> BoneEvaluationOrder;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<FTransform> BindModelTransforms;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<FTransform> BindLocalTransforms;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<FTransform> InverseBindTransforms;
};

USTRUCT(BlueprintType)
struct FRedFactionFaithfulAnimationPose
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bIsValid = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    float RequestedSampleTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    float ResolvedSampleTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bLoopedSampleTime = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    float LocalSampleTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    float NormalizedSamplePhase01 = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    float RampAlpha = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bAppliedHeaderTotalMotionToRoot = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    float HeaderMotionAlpha = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    FTransform HeaderRootMotionTransform = FTransform::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bHasMorphSample = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bUsedVersion7MorphTiming = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<FVector> MorphPositions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<ERedFactionAnimationPositionInterpretation> AppliedPositionInterpretations;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<ERedFactionAnimationRotationInterpretation> AppliedRotationInterpretations;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<float> TrackBlendAlphas;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bAllTrackBlendAlphasZero = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    bool bHasMixedTrackBlendAlphas = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<FTransform> LocalBoneTransforms;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    TArray<FTransform> ModelBoneTransforms;
};

struct FRedFactionFaithfulPoseValidationMetrics
{
    uint64 PoseFingerprint = 0;
    double MaxModelRecompositionTranslationError = 0.0;
    double MaxModelRecompositionAngularError = 0.0;
    double MaxLocalTranslationLengthRatio = 1.0;
    int32 MaxLocalTranslationRatioBoneIndex = INDEX_NONE;
};

struct FRedFactionFaithfulRenderedPoseValidationMetrics
{
    uint64 GeometryFingerprint = 0;
    uint64 PropPointFingerprint = 0;
    uint64 CombinedFingerprint = 0;
    int32 SectionCount = 0;
    int32 VertexCount = 0;
    int32 IndexCount = 0;
    int32 PropPointCount = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionFaithfulPropPointTransform
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    int32 SubmeshIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    int32 LodIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    int32 PropPointIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    int32 ParentBoneIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    FTransform LocalTransform = FTransform::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Animation")
    FTransform ModelTransform = FTransform::Identity;
};

USTRUCT(BlueprintType)
struct FRedFactionTableEntry
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Value;
};

USTRUCT(BlueprintType)
struct FRedFactionTableSection
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionTableEntry> Entries;
};

USTRUCT(BlueprintType)
struct FRedFactionTableDocument
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionTableSection> Sections;
};

USTRUCT(BlueprintType)
struct FRedFactionStringEntry
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Id = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString English;
};

USTRUCT(BlueprintType)
struct FRedFactionItemClassDefinition
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Id = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString MeshFilename;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString V3dType;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString GivesWeapon;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AmmoFor;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Count = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 CountSinglePlayer = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 CountMultiplayer = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RespawnTimeSeconds = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Flags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> FlagNames;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bWeaponPickup = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bAmmoPickup = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bLifePickup = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bArmorRepairPickup = false;
};

USTRUCT(BlueprintType)
struct FRedFactionClutterSkinDefinition
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SkinName;

    // Retail applies these positionally to the live model material slots.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> TextureFilenames;
};

USTRUCT(BlueprintType)
struct FRedFactionClutterClassDefinition
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString MeshFilename;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionClutterSkinDefinition> Skins;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bUsesVfx = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString DebrisFilename;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString DebrisSoundSetName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString CorpseClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString MaterialName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float Life = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ObjectRadius = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TMap<FString, float> DamageTypeFactors;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ExplodeAnimationName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ExplodeAnimationRadius = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ExplodeDamage = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector ExplodeOffset = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float DebrisVelocity = 8.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Flags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> FlagNames;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bCollideWeapon = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bCollideObject = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bShatters = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bCollectable = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bIsScreen = false;

    // Size of the picture on an is_screen object.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ScreenWidth = 64;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ScreenHeight = 64;

    // The player can look through its camera.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bUsableMonitor = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasAlpha = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bIsSwitch = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bCanCarry = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bIsClock = false;
};

USTRUCT(BlueprintType)
struct FRedFactionSourcePolygon
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 SourceFaceIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RoomIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RoomId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    FVector Normal = FVector::ZeroVector;

    // Raw-normal UE plane: dot(N, positionCm) - W. RF stores dot(N,p)+d,
    // so W=-100*d; normal magnitude is preserved with its plane constant.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    FVector4 Plane = FVector4(0.0, 0.0, 0.0, 0.0);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 PortalValue = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 Flags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 TextureIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    FString TextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 LightmapIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bTransparent = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bRfSurfaceRenderable = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bShowSky = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bFullBright = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FVector> Positions;

    // Serialized solid vertex identity; equal positions can be distinct RF vertices.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> SourceVertexIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FVector2D> UV0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FVector2D> UV1;
};

USTRUCT(BlueprintType)
struct FRedFactionGeometrySection
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TextureIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LightmapIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bTransparent = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRfSurfaceRenderable = true;

    // A drawn, non-liquid see-through face (grates, catwalks, fences). These are
    // part of the world even when preview transparency is switched off.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRfWorldSeeThrough = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bShowSky = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bFullBright = false;

    // RF Boolean terrain eligibility is independent of render transparency.
    // ShowSky faces may still participate in GeoMod while detail/portal faces do not.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bRfGeomodTerrainEligible = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> Positions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> Indices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector> Normals;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector2D> UV0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FVector2D> UV1;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> TriangleSourceFaceIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FVector> TriangleSourceNormals;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> TrianglePortalValues;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<int32> TriangleSourceFaceFlags;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<ERedFactionSurfaceProvenance> TriangleProvenance;
};

// RF545B30/557C80: ordered portal records join two runtime room indices.
// This is distinct from the serialized room visibility-link lists.
USTRUCT(BlueprintType)
struct FRedFactionRoomPortal
{
    GENERATED_BODY()
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RoomA = INDEX_NONE;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RoomB = INDEX_NONE;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMin = FVector::ZeroVector;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMax = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FRedFactionRoomGeometry
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RoomIndex = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RoomId = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSkyRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bColdRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bOutsideRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bAirlockRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bLiquidRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bAmbientLight = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bDetailRoom = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UnknownFlag = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float Life = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString EaxEffect;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float LiquidDepth = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LiquidColor = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LiquidSurfaceTexture;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float LiquidVisibility = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LiquidType = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LiquidAlpha = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float LiquidWaveform = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector2D LiquidSurfaceTextureScroll = FVector2D::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AmbientColor = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Center = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> LinkedRooms;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMin = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMax = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionGeometrySection> Sections;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FRedFactionSourcePolygon> SourcePolygons;
};

USTRUCT(BlueprintType)
struct FRedFactionTextureScrollAnimation
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FaceIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector2D ScrollVelocity = FVector2D::ZeroVector;
};

USTRUCT(BlueprintType)
struct FRedFactionLightmapBinding
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 BindingIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LightmapIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FaceIndex = INDEX_NONE;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelLightmap
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LightmapIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Width = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Height = 0;

    UPROPERTY()
    TArray<uint8> RgbPixels;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelProperties
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bIsValid = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString GeomodTexture;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Hardness = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FColor AmbientColor = FColor::White;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawAmbientColor = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FColor FogColor = FColor::Black;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawFogColor = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawUnknownByte = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float FogNearPlane = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float FogFarPlane = 0.0f;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bIsValid = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UnknownValue = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString DisplayName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Author;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Date;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bMultiplayerLevel = false;

    // Preserves the authored level-info byte. bMultiplayerLevel is the
    // effective runtime classification and is also enabled by an exact MP
    // respawn section, covering stock dm12/dm14 metadata omissions.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRawMultiplayerLevel = false;
};

USTRUCT(BlueprintType)
struct FRedFactionOrientation
{
    GENERATED_BODY()

    //Exact RF binary32 matrix rows (right,up,forward), before axis conversion,
    //normalization or Rotator projection.59FBC0 reads FILE forward,right,up
    //into native rows2,0,1. Empty means no native matrix was decoded.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> NativeRawBasisRF;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Forward = FVector::ForwardVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Right = FVector::RightVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Up = FVector::UpVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRotator Rotation = FRotator::ZeroRotator;
};

UENUM(BlueprintType)
enum class ERedFactionGeomodRegionShape : uint8
{
    Unsupported = 0,
    Sphere = 2,
    OrientedBox = 4,
};

USTRUCT(BlueprintType)
struct FRedFactionGeomodRegion
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int64 Uid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    ERedFactionGeomodRegionShape Shape = ERedFactionGeomodRegionShape::Unsupported;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 Hardness = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bDirectional = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bIce = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    float DirectionalDistance = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    FVector Center = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    float SphereRadius = 0.0f;

    // RF serializes full box dimensions; containment compares against +/- Dimensions / 2.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    FVector BoxDimensions = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RawPackedFlags = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionPlayerStart
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bIsValid = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;
};

USTRUCT(BlueprintType)
struct FRedFactionRespawnPoint
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RespawnId = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Team = 0;

    // Preserves the currently undecoded four-byte value between Team and the
    // three spawn-eligibility bytes. Stock PC captures currently store zero.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawUnknownTailValue = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRedTeam = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBlueTeam = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBot = false;
};

UENUM(BlueprintType)
enum class ERedFactionNonWorldLightAttenuationCurve : uint8
{
    Linear = 0 UMETA(DisplayName="Linear Remaining Range"),
    Squared = 1 UMETA(DisplayName="Squared Remaining Range"),
    Cosine = 2 UMETA(DisplayName="Cosine Range"),
    SquareRoot = 3 UMETA(DisplayName="Square-Root Remaining Range"),
    Unknown = 255 UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct FRedFactionLevelLight
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 LightUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bEnabled = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawEnabledByte = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FColor Color = FColor::White;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawColorValue = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float Brightness = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float AttenuationRadius = 1500.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float AuthoredRangeSourceUnits = 15.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RuntimeRangeSourceUnits = 15.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float SourceRadius = 100.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float SourceLength = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float UnrealCompatibilityFalloffExponent = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bFixtureLight = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bTubeLight = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBroadLight = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSpotLight = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float InnerConeAngle = 22.5f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float OuterConeAngle = 42.5f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float AuthoredInnerConeAngleDegrees = 45.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float AuthoredOuterConeAngleDegrees = 85.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawProfileId = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawProfileLightType = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawProfileIntensityMode = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bProfileCategoryFlag0x1 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bInterpolateChangingIntensity = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bProfileFlag0x4 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bProfileFlag0x2000 = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawParameter4Value = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    ERedFactionNonWorldLightAttenuationCurve NonWorldAttenuationCurve =
        ERedFactionNonWorldLightAttenuationCurve::Linear;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float SpotNonWorldDistanceScaleParameter = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString RuntimeShapeHint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<float> RawParameters;

    bool TryGetNativeTubeEndpointsRF(FVector3f& OutFirst, FVector3f& OutSecond) const
    {
        if (Orientation.NativeRawBasisRF.Num() != 9 || !RawParameters.IsValidIndex(5) ||
            !FMath::IsFinite(RawParameters[5])) return false;
        const FVector3f Center = RedFactionOriginalLightingMath::PositionFromUnrealCentimeters(Position);
        const FVector3f Right(Orientation.NativeRawBasisRF[0],
            Orientation.NativeRawBasisRF[1], Orientation.NativeRawBasisRF[2]);
        if (Center.ContainsNaN() || Right.ContainsNaN()) return false;
        FVector3f First, Second;
        RedFactionOriginalLightingMath::TubeEndpoints(Center, Right, RawParameters[5], First, Second);
        if (First.ContainsNaN() || Second.ContainsNaN()) return false;
        OutFirst = First;
        OutSecond = Second;
        return true;
    }

    bool TryGetNativeTubeEndpoints(FVector& OutFirst, FVector& OutSecond) const
    {
        FVector3f First, Second;
        if (!TryGetNativeTubeEndpointsRF(First, Second)) return false;
        OutFirst = RedFactionOriginalLightingMath::PositionToUnrealCentimeters(First);
        OutSecond = RedFactionOriginalLightingMath::PositionToUnrealCentimeters(Second);
        return true;
    }

    bool TryGetNativeRendererPosition(FVector& OutPosition) const
    {
        if (bTubeLight || RawProfileLightType == 3)
        {
            // 527670 stores the FIRST endpoint at renderer+12, not the center.
            FVector Second;
            return TryGetNativeTubeEndpoints(OutPosition, Second);
        }
        if (Position.ContainsNaN()) return false;
        OutPosition = Position;
        return true;
    }

    bool TryGetNativeSpotParameters(FVector3f& OutDirection,
        float& OutInnerNegativeCosine, float& OutOuterNegativeCosine) const
    {
        if (Orientation.NativeRawBasisRF.Num() != 9 || !RawParameters.IsValidIndex(2) ||
            !FMath::IsFinite(RawParameters[1]) || !FMath::IsFinite(RawParameters[2])) return false;
        const FVector3f Direction(Orientation.NativeRawBasisRF[6],
            Orientation.NativeRawBasisRF[7], Orientation.NativeRawBasisRF[8]);
        if (Direction.ContainsNaN()) return false;
        float Inner, Outer;
        RedFactionOriginalLightingMath::SpotNegativeCosines(RawParameters[1], RawParameters[2], Inner, Outer);
        if (!FMath::IsFinite(Inner) || !FMath::IsFinite(Outer)) return false;
        OutDirection = Direction;
        OutInnerNegativeCosine = Inner;
        OutOuterNegativeCosine = Outer;
        return true;
    }

    static ERedFactionNonWorldLightAttenuationCurve DecodeNonWorldAttenuationCurve(
        const int32 RawSelector)
    {
        switch (RawSelector)
        {
        case 0:
            return ERedFactionNonWorldLightAttenuationCurve::Linear;
        case 1:
            return ERedFactionNonWorldLightAttenuationCurve::Squared;
        case 2:
            return ERedFactionNonWorldLightAttenuationCurve::Cosine;
        case 3:
            return ERedFactionNonWorldLightAttenuationCurve::SquareRoot;
        default:
            return ERedFactionNonWorldLightAttenuationCurve::Unknown;
        }
    }

    static bool TryEvaluateNonWorldAttenuation(
        const ERedFactionNonWorldLightAttenuationCurve Curve,
        const float Distance,
        const float Range,
        float& OutAttenuation)
    {
        OutAttenuation = 0.0f;
        if (!FMath::IsFinite(Distance) || !FMath::IsFinite(Range) || Range <= KINDA_SMALL_NUMBER)
        {
            return false;
        }

        const float NormalizedDistance = FMath::Clamp(FMath::Abs(Distance) / Range, 0.0f, 1.0f);
        const float RemainingRange = 1.0f - NormalizedDistance;
        switch (Curve)
        {
        case ERedFactionNonWorldLightAttenuationCurve::Linear:
            OutAttenuation = RemainingRange;
            return true;
        case ERedFactionNonWorldLightAttenuationCurve::Squared:
            OutAttenuation = RemainingRange * RemainingRange;
            return true;
        case ERedFactionNonWorldLightAttenuationCurve::Cosine:
            OutAttenuation = FMath::Cos(NormalizedDistance * UE_HALF_PI);
            return true;
        case ERedFactionNonWorldLightAttenuationCurve::SquareRoot:
            OutAttenuation = FMath::Sqrt(RemainingRange);
            return true;
        default:
            return false;
        }
    }

    // Caller-admitted RF 528D80..528E10 arithmetic. The bounded convenience
    // function above remains for host falloff fitting; this path must retain
    // RF's range-minus-distance operation and explicit binary32 stores.
    static bool TryEvaluateNativeNonWorldAttenuation(
        const ERedFactionNonWorldLightAttenuationCurve Curve,
        const float Distance,
        const float Range,
        float& OutAttenuation)
    {
        OutAttenuation = 0.0f;
        if (!FMath::IsFinite(Distance) || !FMath::IsFinite(Range) || Range <= 0.0f)
            return false;
        volatile float RemainingStore = static_cast<float>(
            (static_cast<double>(Range) - Distance) / Range);
        const float Remaining = RemainingStore;
        switch (Curve)
        {
        case ERedFactionNonWorldLightAttenuationCurve::Linear:
            OutAttenuation = Remaining;
            return true;
        case ERedFactionNonWorldLightAttenuationCurve::Squared:
            OutAttenuation = static_cast<float>(static_cast<double>(Remaining) * Remaining);
            return true;
        case ERedFactionNonWorldLightAttenuationCurve::Cosine:
        {
            volatile float PhaseStore = static_cast<float>(1.0 - Remaining);
            volatile float AngleStore = static_cast<float>(
                static_cast<double>(PhaseStore) * 1.57079637050628662109375);
            OutAttenuation = FMath::Cos(static_cast<float>(AngleStore));
            return true;
        }
        case ERedFactionNonWorldLightAttenuationCurve::SquareRoot:
            OutAttenuation = FMath::Sqrt(Remaining);
            return true;
        default:
            return false;
        }
    }

    static float ResolveUnrealCompatibilityFalloffExponent(
        const ERedFactionNonWorldLightAttenuationCurve Curve)
    {
        // UE's non-inverse radial light equation is
        // pow(1 - normalized_distance_squared, exponent), whereas RF.exe's
        // decoded object-light curves operate on normalized linear distance.
        // These constants are minimax fits over [0, 1]. They keep the maximum
        // curve error bounded while allowing the Original channel-0 lights to
        // follow the authored selector. Unknown selectors fail back to the
        // previous linear-compatibility exponent instead of inventing policy.
        switch (Curve)
        {
        case ERedFactionNonWorldLightAttenuationCurve::Linear:
            return 2.352847f;
        case ERedFactionNonWorldLightAttenuationCurve::Squared:
            return 7.193335f;
        case ERedFactionNonWorldLightAttenuationCurve::Cosine:
            return 1.153874f;
        case ERedFactionNonWorldLightAttenuationCurve::SquareRoot:
            return 0.857503f;
        default:
            return 1.0f;
        }
    }

    bool TryGetEffectiveNonWorldDistanceSourceUnits(
        const float DistanceSourceUnits,
        float& OutDistanceSourceUnits) const
    {
        OutDistanceSourceUnits = 0.0f;
        if (!FMath::IsFinite(DistanceSourceUnits))
        {
            return false;
        }

        if (!bSpotLight)
        {
            OutDistanceSourceUnits = FMath::Abs(DistanceSourceUnits);
            return true;
        }

        if (!FMath::IsFinite(SpotNonWorldDistanceScaleParameter))
        {
            return false;
        }

        OutDistanceSourceUnits =
            static_cast<float>((1.0 - SpotNonWorldDistanceScaleParameter) *
                static_cast<double>(FMath::Abs(DistanceSourceUnits)));
        return true;
    }

    bool TryEvaluateNonWorldAttenuationSourceUnits(
        const float DistanceSourceUnits,
        float& OutAttenuation) const
    {
        float EffectiveDistanceSourceUnits = 0.0f;
        return TryGetEffectiveNonWorldDistanceSourceUnits(
                DistanceSourceUnits,
                EffectiveDistanceSourceUnits) &&
            TryEvaluateNativeNonWorldAttenuation(
                NonWorldAttenuationCurve,
                EffectiveDistanceSourceUnits,
                RuntimeRangeSourceUnits,
                OutAttenuation);
    }

    bool TryEvaluateWorldPolygonPlaneLightingSourceUnits(
        const float SignedPlaneDistanceSourceUnits,
        float& OutLinearAttenuation,
        float& OutProjectedRadiusSourceUnits) const
    {
        OutLinearAttenuation = 0.0f;
        OutProjectedRadiusSourceUnits = 0.0f;
        if (!FMath::IsFinite(SignedPlaneDistanceSourceUnits) ||
            !FMath::IsFinite(RuntimeRangeSourceUnits) ||
            RuntimeRangeSourceUnits <= KINDA_SMALL_NUMBER)
        {
            return false;
        }

        const float NormalizedPlaneDistance = FMath::Clamp(
            FMath::Abs(SignedPlaneDistanceSourceUnits) / RuntimeRangeSourceUnits,
            0.0f,
            1.0f);
        OutLinearAttenuation = 1.0f - NormalizedPlaneDistance;
        OutProjectedRadiusSourceUnits = FMath::Max(
            FMath::Cos(NormalizedPlaneDistance * UE_HALF_PI) *
                RuntimeRangeSourceUnits,
            0.0f);
        return true;
    }
};

USTRUCT(BlueprintType)
struct FRedFactionLevelAmbientSound
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    int64 SoundUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    FVector Position = FVector::ZeroVector;

    // RF.exe consumes this authored boolean but does not pass it to the
    // ambient runtime owner. Retain it without assigning speculative meaning.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    int32 RawBooleanByte = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    FString FileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    float MinimumDistanceSourceUnits = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    float Volume = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    float Rolloff = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    int32 StartDelayMilliseconds = 0;
};

UENUM(BlueprintType)
enum class ERedFactionLevelEventKind : uint8
{
    Other,
    SetLightState,
    Switch,
    Delay,
    Message,
    CountdownBegin,
    CountdownEnd,
    LoadLevel,
    SkyboxState,
    SetFriendliness,
    SetAIMode,
    Goto,
    HolsterWeapon,
    DropWeapon,
    RemoveObject,
    PlayAnimation,
    WhenDead,
    ReverseMover,
    MoverPause,
    ModifyRotatingMover,
    Invert,
    MakeInvulnerable,
    UnHide,
    PushRegionState,
    IgniteEntity,
    Alarm,
    // Applied by RedFactionImportedLevelActorMissionEvents.cpp. Keep this block
    // contiguous: IsRedFactionMissionEffectKind tests the range.
    PlaySound,
    MusicStart,
    MusicStop,
    SlayObject,
    ContinuousDamage,
    Heal,
    Armor,
    Explode,
    GiveItemToPlayer,
    StripPlayerWeapons,
    ItemPickupState,
    ShakePlayer,
    PlayVclip,
    Teleport,
    TeleportPlayer,
    SetGravity,
    BlackOutPlayer,
    GotoPlayer,
    Attack,
    ShootOnce,
    ShootAt,
    LookAt,
    FollowWaypoints,
    EnableNavpoint,
    CyclicTimer,
    WhenCountdownReaches,
    WhenCountdownOver,
    WhenLifeReaches,
    WhenArmorReaches,
    WhenHit,
    GoalCreate,
    GoalSet,
    MonitorState,
    ForceMonitorUpdate,
    ParticleState,
    BoltState,
    Cutscene,
    WhenCutsceneOver,
    WhenEnterVehicle,
    WhenTryExitVehicle,
    NeverLeaveVehicle,
    Endgame,
    ClearEndgameIfKilled,
    AlarmSiren,
    HeadlampState,
    SetLiquidDepth,
    TurnOffPhysics,
    FireWeaponNoAnim,
    GoUndercover,
    MakeFly,
    Detach,
    SpawnObject,
    DefuseNuke,
    ActivateCapekShield,
    GoalCheck
};

inline bool IsRedFactionMissionEffectKind(const ERedFactionLevelEventKind Kind)
{
    return Kind >= ERedFactionLevelEventKind::PlaySound && Kind <= ERedFactionLevelEventKind::GoalCheck;
}

USTRUCT(BlueprintType)
struct FRedFactionLevelEvent
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 EventUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TypeName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    ERedFactionLevelEventKind Kind = ERedFactionLevelEventKind::Other;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LegacyScriptName;

    // These generic fields are retained with deliberately raw names. Their
    // storage is verified in RF.exe, but most event-specific meanings are not.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawBooleanBeforeDelay = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float DelaySeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawBooleanParameter0 = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawBooleanParameter1 = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawState = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawIntegerParameter1 = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RawFloatParameter0 = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RawFloatParameter1 = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString RawStringParameter0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString RawStringParameter1;

    // Message events resolve RawState through the sibling <level>_text.tbl.
    // These remain empty when the selected installation has no matching row.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ResolvedMessageText;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ResolvedMessageAudioFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int64> TargetUids;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasOrientationTail = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RawColorValue = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelEntity
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 EntityUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    int32 FriendlinessCode = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    int32 FieldOfViewDegrees = 180;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    uint8 RawAIModeOption = 0;

    // RFL v150 tail signed alarm-event handle; absent older versions use-1.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    int32 AlarmEventUid = INDEX_NONE;

    // A security camera that alerts this guard.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    int32 AlertCameraUid = INDEX_NONE;

    // How far a security camera turns from its placement. Positive is left.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    int32 SweepMinimumDegrees = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    int32 SweepMaximumDegrees = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    bool bInitialReadyState = false;

    // Initial-state prefix[1] -> entity+0x810 bit0x10000 (0x4811C0).
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    bool bInitialRuntimeAIEnabled = true;

    // Initial-state prefix[3] -> AI+0x530 bit0x80 target-write restriction.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    bool bInitialPlayerOnlyTargets = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    bool bInitialWeaponHolstered = false;

    // RFL v130 tail boolean: entity-create option2 -> common+0x7C bit0x4000.
    // This is separate from ready/holstered state and from actor retirement.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bInitialInactive = false;

    // The route of the entity is run, not walked.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bRunsWaypoints = false;

    // The mission is lost when this one dies.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Mission")
    bool bEndsGameIfKilled = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString WaypointListName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString WaypointMethod;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    // RF entity loader uses -1 when the version-gated override is absent.
    float Life = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float Armor = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString PrimaryWeapon;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SecondaryWeapon;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ItemDrop;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString StateAnimation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString CorpsePose;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SkinName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString DeathAnimation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bUseCustomAttackRange = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float CustomAttackRange = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LeftHandHolding;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString RightHandHolding;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelItem
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 ItemUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Count = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RespawnTimeSeconds = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TeamId = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelClutter
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 ClutterUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SkinName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> LinkedIds;
};

// RFL section 0x00000F00. Retail loads these as type-0x1B world marker
// objects; they are distinct from the switch-clutter registry used by the HUD
// target brackets.
USTRUCT(BlueprintType)
struct FRedFactionLevelTargetMarker
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 TargetUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    uint8 RawTailByte = 0;
};

/** A picture the level designer put on a wall or floor: signs, dirt, blood. */
USTRUCT(BlueprintType)
struct FRedFactionLevelDecal
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 DecalUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    // Forward points into the surface that carries the picture.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    uint8 RawEditorByte = 0;

    // Whole width, height and depth in centimetres.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Size = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Alpha = 255;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSelfIlluminated = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Tiling = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float Scale = 1.0f;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelTrigger
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 TriggerUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ScriptName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bUseBoxVolume = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    // RF trigger flag 0x01: activation requires mode 1 from the player Use scan.
    // KeyName independently names an inventory key checked during commit.
    bool bUseKeyRequired = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString KeyName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bWeaponActivates = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNpcActivates = false;

    // RF trigger +0x2C4 is a byte policy, not a boolean or runtime flag.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    uint8 NpcActivationMode = 0;

    // Runtime flag 0x08: commit once during new-level finalization; excluded
    // from ordinary activation eligibility and preserved after exhaustion.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bActivateOnLevelStart = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    // RF trigger flag 0x04. Retail routes this only through the player Use
    // scan against live linked entities, never through collision/volume scans.
    bool bAutoTrigger = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bVehicleActivates = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoxExtent = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float SphereRadius = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bOneWay = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AirlockRoomUid = -1;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AttachedToUid = -1;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UseClutterUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bDisabled = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ResetTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ResetsCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ButtonActiveTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float InsideTimeSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> LinkedIds;
};

USTRUCT(BlueprintType)
struct FRedFactionMovingSolidFace
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FVector4 RawPlane = FVector4(0, 0, 0, 0);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 TextureIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 LightmapDescriptorIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<int32> LegacyTextureParameters;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 PortalValue = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 Flags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 SmoothingGroups = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 RoomIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<int32> VertexIndices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FVector2D> RawUV0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FVector2D> RawUV1;

};

USTRUCT(BlueprintType)
struct FRedFactionMovingSolid
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int64 ObjectUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FVector RawPosition = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<float> RawBasis;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FString GeometryName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 GeometryFlags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FString> TextureNames;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FVector> RawVertices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FRedFactionMovingSolidFace> Faces;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FRedFactionLightmapBinding> LightmapBindings;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<uint8> RawLightmapBindings;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<int32> FooterValues;

};

USTRUCT(BlueprintType)
struct FRedFactionPackedGeometryRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RecordIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SourceSectionType = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SourceSectionName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RecordId = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 ByteOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ByteSize = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionOrientation Orientation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float UnknownTransformValue = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UnknownHeaderValue0 = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 UnknownHeaderValue1 = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 VertexCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FaceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LightmappedFaceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LightmapBindingCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<int32> FooterValues;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> TextureNames;
};

USTRUCT(BlueprintType)
struct FRedFactionMovingGroupTransform
{
    GENERATED_BODY()

    // Authored UID, not a runtime generation-bearing handle.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int64 ObjectUid = 0;

    // RF units and axes, retained independently of the converted position.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FVector RawPosition = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FVector Position = FVector::ZeroVector;

    // All nine serialized floats, before normalization.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<float> RawBasis;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FRedFactionOrientation Orientation;

};

USTRUCT(BlueprintType)
struct FRedFactionMovingGroupKey
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FRedFactionMovingGroupTransform Transform;

    // Consumed but not retained by RF runtime construction.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FString EditorName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    uint8 RawEditorBoolean = 0;

    // Five serialized values mapped to runtime key +0x34..+0x44.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<float> RawFloatParameters;

    // Three serialized values mapped to runtime key +0x48..+0x50.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<int32> RawIntegerParameters;

    // RF converts this final angle to negative radians at runtime key +0x54.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    float RawRotationDegrees = 0.0f;

};

USTRUCT(BlueprintType)
struct FRedFactionMovingGroupSound
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FString Name;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    float Volume = 1.0f;

};

USTRUCT(BlueprintType)
struct FRedFactionLevelMovingGroup
{
    GENERATED_BODY()

    // Editor group name; RF consumes this without assigning mover identity.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    FString Name;

    // Two editor-only serialized bytes.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<uint8> RawEditorBooleans;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FRedFactionMovingGroupKey> Keys;

    // Member placements consumed but not retained by RF section loader.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FRedFactionMovingGroupTransform> EditorMembers;

    // Six normalized-at-use flags. Index 1 selects rotating movement.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<uint8> RawBehaviorBooleans;

    // RF maps values >=6 to 1; retain the original value here.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 RawMovementMode = 1;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    int32 InitialKeyIndex = 0;

    // Four sound/volume pairs in serialized order.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FRedFactionMovingGroupSound> Sounds;

    // First runtime UID list, retained without reordering or deduplication.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<int64> LinkedObjectUids0;

    // Second runtime UID list; distinct from editor member placements.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<int64> LinkedObjectUids1;

    // 0x487630 copies the FIRST key UID into common object +0x20.
    int64 GetMoverUid() const { return Keys.IsEmpty() ? 0 : Keys[0].Transform.ObjectUid; }
    int32 GetMovementMode() const { return RawMovementMode >= 6 ? 1 : RawMovementMode; }
    bool IsRotating() const { return RawBehaviorBooleans.IsValidIndex(1) && RawBehaviorBooleans[1] != 0; }
};

// RF 0x486EA0 / section 0x10000. Indices address the level point pool,
// not point UIDs. Preserve invalid authored references for route-time rejection.
USTRUCT(BlueprintType)
struct FRedFactionWaypointList
{
    GENERATED_BODY()
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") FString Name;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") TArray<int32> PointIndices;
};

// RF 0x480E80 / section 0x20000. Fields without recovered gameplay meanings
// remain raw; retaining them does not claim that their runtime behavior exists.
USTRUCT(BlueprintType)
struct FRedFactionNavigationPoint
{
    GENERATED_BODY()
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") int32 PointUid = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") FVector Position = FVector::ZeroVector;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") uint8 RawLeadingFlag = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") float RawFloatBeforePosition = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") float RawFloatAfterPosition = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") int32 RawPointValue = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") bool bHasOrientation = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") FRedFactionOrientation Orientation;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") TArray<uint8> RawFlagsAfterOrientation;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") float RawTrailingFloat = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") TArray<int32> EventUids;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI") TArray<int32> LinkedPointIndices;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelPushRegion
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") int32 RegionUid = INDEX_NONE;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") FString ClassName;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") FString ScriptName;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") FVector Position = FVector::ZeroVector;
    // Raw converted axes: RF does not normalize the serialized matrix.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") FRedFactionOrientation Orientation;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") uint8 RawPlacementFlag = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") int32 Shape = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") float Radius = 100.0f;
    //47FC70 stores the source radius then squares it in native float. The
    //centimeter float above cannot always be inverted without losing bits.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") float NativeRadiusRF = 0.0f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") bool bNativeRadiusRFKnown = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") FVector FullDimensions = FVector::ZeroVector;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") float StrengthSourceUnits = 0.0f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") int64 RawFlags = 0;
    // Native creation enables every record, independently of the placement flag.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction") bool bEnabled = true;
};

USTRUCT(BlueprintType)
struct FRedFactionLevelGeometry
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Version = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LevelName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ModName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionLevelProperties LevelProperties;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FRedFactionGeomodRegion> GeomodRegions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelPushRegion> PushRegions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionLevelInfo LevelInfo;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionPlayerStart PlayerStart;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionRespawnPoint> RespawnPoints;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    TArray<FRedFactionWaypointList> WaypointLists;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|AI")
    TArray<FRedFactionNavigationPoint> NavigationPoints;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelLight> Lights;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    TArray<FRedFactionLevelAmbientSound> AmbientSounds;

    // Their UID registries precede ambient/light targets in Remove_Object.
    // Until those record owners are implemented, their presence makes a
    // fallback to a lower-priority auxiliary registry ambiguous.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Mission")
    bool bHasUnownedParticleOrBoltEmitters = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelEvent> Events;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelEntity> Entities;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelItem> Items;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelClutter> Clutters;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelTargetMarker> TargetMarkers;

    // Emitters, bolts and cutscenes.
    FRedFactionLevelEffects Effects;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelDecal> Decals;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FRedFactionLevelMovingGroup> MovingGroups;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Movers")
    TArray<FRedFactionMovingSolid> MovingSolids;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelTrigger> Triggers;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> TextureNames;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> StreamingTextureNames;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionPackedGeometryRecord> PackedGeometryRecords;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionTextureScrollAnimation> TextureScrollAnimations;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLightmapBinding> LightmapBindings;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionLevelLightmap> Lightmaps;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMin = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FVector BoundsMax = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 VertexCount = 0;

    // Complete serialized pool, including unused vertices. Retained by the
    // compact runtime query owner before optional diagnostic geometry release.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TArray<FVector> SourceVertices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FaceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionRoomGeometry> Rooms;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionRoomPortal> RoomPortals;
};
