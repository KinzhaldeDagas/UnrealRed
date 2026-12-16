#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"
#include "RedFactionSelectedWeaponDropRuntime.h"

// Value calculations for42F6C0's class records, the body24 collection and
//569C10. The caller owns first-model-class claim, exact pose/phase preparation,
//source/body lifetime, native stance admission and geometry/contact effects.
namespace RedFactionOriginalPhysicalSpheres
{
    //SP/MP factors are mandatory parser-supplied operands. DTO defaults do
    //not admit a missing factor or initialize unmatched native profile slots.
    struct FOverride
    {
        FString Name;
        float RadiusRF = -1.0f;
        float SPFactor = 1.0f;
        float MPFactor = 1.0f;
        float SpringConstant = -1.0f;
        TOptional<float> SpringLengthRF;
    };

    struct FClassInputs
    {
        uint32 GameplayProjectionMask = 0;
        uint32 ModelProjectionMask = 0;
        bool bHasFallbackModelRadiusRF = false;
        float FallbackModelRadiusRF = 0.0f;
        bool bHasCrouch = false; // Actual4354D0 slot8/9 admission, not UE crouch.
        uint8 NativeMultiplayerMode = 0;
        TArray<FOverride> Overrides;
    };

    // Typed knownness preserves unwritten native40-byte slots. In particular,
    //unmatched SP/MP factors and inactive spring length are not invented zeroes.
    struct FClassSphere
    {
        float RadiusRF = 0.0f;
        float ActiveFactor = 1.0f;
        TOptional<float> SPFactor;
        TOptional<float> MPFactor;
        float SpringConstant = -1.0f;
        TOptional<float> SpringLengthRF;
        FVector3f OffsetRF = FVector3f::ZeroVector;
        int32 ModelSphereIndex = INDEX_NONE;
    };

    struct FClassCache
    {
        TArray<FClassSphere> Standing;
        //Cloned BEFORE standing overrides, then only centerXYZ is changed.
        TArray<FClassSphere> Crouch;
        float StandClearanceRF = 0.0f;
        bool bStandClearanceKnown = false;
        bool bStandingReady = false;
        bool bCrouchReady = false;
        bool bHasCrouch = false;
        int32 NativeModelKind = 0;
        int32 NativeModelSphereCount = 0;
    };

    struct FBodySphere
    {
        FVector3f OffsetRF = FVector3f::ZeroVector;
        float RadiusRF = 0.0f;
        float SpringConstant = -1.0f;
        TOptional<float> SpringLengthRF;
    };

    struct FSegmentResult
    {
        bool bHit = false;
        bool bPointWritten = false;
        FVector3f PointRF = FVector3f::ZeroVector;
    };

    //Kind1 copies rawCSPH center/radius. Kind2 composes exact supplied raw RF
    //primary frames through the existing decoded node resolver. Unknown aux
    //parents are unavailable; absent poses do not become bind poses.
    //Outputs publish only on supported completion. Standing remains usable
    //when a later independently prepared crouch pose is unavailable.
    UNREALRED_API bool PrepareStanding(
        const FClassInputs& Inputs, const FRedFactionMeshAsset& Mesh,
        int32 NativeModelKind,
        TConstArrayView<FRedFactionSelectedWeaponDropFrame> StandingPrimaryFrames,
        FClassCache& OutCache, FString& OutError);

    UNREALRED_API bool PrepareCrouch(
        const FClassInputs& Inputs, const FRedFactionMeshAsset& Mesh,
        int32 NativeModelKind,
        TConstArrayView<FRedFactionSelectedWeaponDropFrame> CrouchPrimaryFrames,
        FClassCache& InOutCache, FString& OutError);

    //Always takes radius/K/length from STANDING; chosen stance suppliesXYZ.
    //These are value copies only: no436100/4361B0 admission is implied.
    UNREALRED_API bool CopyBody(const FClassCache& Cache, bool bUseCrouch,
        TArray<FBodySphere>& OutBody, bool& OutActiveSprings, FString& OutError);
    UNREALRED_API bool UpdateBodyCenters(const FClassCache& Cache,
        bool bUseCrouch, TArray<FBodySphere>& InOutBody, FString& OutError);

    //Supported finite native domain. Ready=false is provider/domain absence,
    //not a native miss. On native misses, bPointWritten preserves569C10's
    //distinct degenerate-write and ordinary-no-write branches.
    UNREALRED_API bool SegmentSphere(const FVector3f& StartRF,
        const FVector3f& EndRF, const FVector3f& CenterRF, float RadiusRF,
        FSegmentResult& OutResult, FString& OutError);
}
