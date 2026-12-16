#pragma once

#include "CoreMinimal.h"

// RF values use native matrix order: right/up/forward. Serialized orientation
// vectors have ALREADY been permuted by59FBC0's reader at the import boundary.
// This module never obtains a native matrix from an Unreal quaternion.
namespace RedFactionOriginalPhysicalSpheres { struct FBodySphere; }

namespace RedFactionOriginalFacing
{
    template<class T> struct TKnown
    {
        bool bKnown = false;
        T Value{};
        TKnown() = default;
        TKnown(bool Known, const T& InValue) : bKnown(Known), Value(InValue) {}
    };
    enum class EStatus : uint8 { Ready, Unavailable, OwnerChanged, Unsupported };
    struct FResult
    {
        EStatus Status = EStatus::Unavailable;
        bool bCompleted = false;
        bool bChanged = false;
        bool bRequestRetained = false;
        FString Diagnostic;
    };
    struct FMatrixRF
    {
        FVector3f Right = FVector3f::ZeroVector;
        FVector3f Up = FVector3f::ZeroVector;
        FVector3f Forward = FVector3f::ZeroVector;
    };
    struct FDescriptor
    {
        bool bKnown = false;
        int32 Index = INDEX_NONE;
        int32 MoveReferences[3] = {0,0,0};
        int32 RotationReferences[3] = {0,0,0};
    };
    struct FClassInputs
    {
        TKnown<FString> NativeName;
        TKnown<uint32> Flags724, Flags728;
        TKnown<int32> Use436, Material152;
        TKnown<float> FieldOfView764, MaxRotVel96, RotAcceleration100;
        TKnown<float> MaximumVelocity80, Acceleration92, Mass104;
        TKnown<float> MaximumLife68;
        TKnown<FVector3f> MinimumEye108, MaximumEye120;
    };
    struct FPhysicsInitialization
    {
        //Actual4D7580/4D7A00 resource outputs, never nominal mass/radius defaults.
        bool bKnown = false;
        float Scalar152 = 0.0f;
        float Drag140 = 0.0f;
        float Radius384 = 0.0f;
        uint32 Flags424 = 0;
        uint32 FlagsKnownMask = 0;
        float Friction144 = 0.0f, Restitution136 = 0.0f;
        FMatrixRF InverseInertia;
        FMatrixRF RotatedInverseInertia;
    };
    struct FPhysicsMaterialInputs
    {
        TKnown<float> Density, Friction, Restitution;
    };
    struct FValues
    {
        FClassInputs Class;
        FDescriptor Descriptor;
        //Partial ownership of COMMON124: only bits in KnownMask are represented.
        //The position publisher owns dirty04000000, independently of physics428.
        uint32 CommonFlags124 = 0, CommonFlags124KnownMask = 0;
        FVector3f CommonPosition3C = FVector3f::ZeroVector;
        FVector3f CurrentPosition228 = FVector3f::ZeroVector;
        FVector3f PredictedPosition240 = FVector3f::ZeroVector;
        FMatrixRF Common72, Current252, Predicted288, View2016;
        bool bViewKnown = false;
        float FieldOfView840 = 0.0f;
        bool bFieldOfViewKnown = false;
        FVector3f Linear324 = FVector3f::ZeroVector;
        FVector3f Angular336 = FVector3f::ZeroVector;
        FVector3f Angular348 = FVector3f::ZeroVector;
        FVector3f Force360 = FVector3f::ZeroVector;
        FVector3f Torque372 = FVector3f::ZeroVector;
        FVector3f BodyEuler2148 = FVector3f::ZeroVector;
        FVector3f BodyDelta2160 = FVector3f::ZeroVector;
        FVector3f ViewOffset2172 = FVector3f::ZeroVector;
        FVector3f ViewDelta2184 = FVector3f::ZeroVector;
        FVector3f DecayOffset2196 = FVector3f::ZeroVector;
        FVector3f ExtraVelocity2208 = FVector3f::ZeroVector;
        FVector3f RotationInput1800 = FVector3f::ZeroVector;
        FVector3f TranslationInput1812 = FVector3f::ZeroVector;
        float HeadingInput1828 = 0.0f, PitchInput1832 = 0.0f;
        uint8 PitchInputMode1824 = 0;
        bool bPitchInputModeKnown = false;
        FPhysicsInitialization Physics;
        uint32 Flags428 = 0;
        bool bConstructorDragKnown = false;
        float Remaining432 = 0.0f;
        float Fraction460 = 0.0f;
        bool bFractionKnown = false;
        FVector3f ContactPoint436 = FVector3f::ZeroVector;
        FVector3f ContactNormal448 = FVector3f::ZeroVector;
        int32 ContactMaterial464 = INDEX_NONE;
        float ContactReciprocal468 = 0.0f;
        FVector3f OtherVelocity472 = FVector3f::ZeroVector;
        int32 ContactHandle484 = INDEX_NONE;
        int32 ContactRawMaterial488 = INDEX_NONE;
        uint32 Liquid492 = 0, ContactFace496 = 0;
        uint32 ContactExtra500 = 0;
        bool bContactMetadataKnown = false;
        //Entity4992 is the current-ground material, not hit-record464.
        int32 Material4992 = INDEX_NONE;
        int32 SupportHandle2220 = 0;
        bool bSupportHandle2220Known = false;
        FVector3f BoundsMinimum400 = FVector3f::ZeroVector;
        FVector3f BoundsMaximum412 = FVector3f::ZeroVector;
        float Activity1968 = 0.0f;
        bool bActivityKnown = false;
    };
    //The actor's COMMON-body owner retains this cell independently of AI,
    //audio and inventory resets. Revoke it before retirement callbacks.
    struct FState
    {
        FState() = default;
        FState(const FState&) = delete;
        FState& operator=(const FState&) = delete;
        FState(FState&&) = delete;
        FState& operator=(FState&&) = delete;
        uint64 Identity = 0, Revision = 1, BatchToken = 0;
        bool bRetired = false, bConstructed = false, bBatchPending = false, bPhysicalContinuityKnown = true;
        FValues Values;
        void Revoke();
    };
    struct FConstructInputs
    {
        uint64 Identity = 0;
        TArray<float> NativeRawBasisRF; //Exactly9, native order, not stream order.
        TKnown<FVector3f> PositionRF;
        //Actor bridge admission for the later native constructor snap-down.
        //Initial placement remains a valid input to this pure birth math.
        TKnown<bool> ConstructorPositionFinal;
        FClassInputs Class;
        FDescriptor Descriptor;
        FPhysicsInitialization Physics;
        TKnown<uint8> NativePlayerOption;
        //Applied once by the real authored bridge AFTER late view seed.
        TKnown<float> AuthoredFieldOfView840;
        //A verified last writer on an already-live imported COMMON, captured
        //before this lazy physical constructor. Absent means no override.
        TKnown<bool> CommonDamageProtectionOverride;
    };
    struct FSteeringInputs
    {
        TKnown<FVector3f> DestinationRF;
        TKnown<FVector3f> ReferencePoint7D4RF;
        TKnown<float> GlobalFrameDelta;
        TKnown<float> SharedSeconds6FC428;
        TKnown<bool> JeepOrContactGeomod;
    };
    struct FSteeringRequest;
    struct FFrameInputs
    {
        TKnown<float> GlobalFrameDelta;
        TKnown<float> Speed2240;
        TKnown<FMatrixRF> ExternalRows2140;
        TKnown<uint8> MultiplayerMode;
        TKnown<uint8> MultiplayerWorldSweepAll;
        TKnown<bool> IsGlobalPlayer, IsLocalPlayerOrRelated, HasPlayerFlag;
        TKnown<float> MinimumDrag662E20, MultiplayerAcceleration87BF44;
        TKnown<FVector3f> ReferenceDirection87BF48;
        TKnown<float> CurrentMaterialTraction;
    };
    struct FContact
    {
        //Ready no-hit is an actual completed query. Unknown does not mean1.
        bool bKnown = false, bHit = false;
        //4D36F0 shrinks stored bounds even when its candidate bucket discards
        //the hit. A completed prefix is distinct from a complete hit record.
        bool bBoundsChanged = false;
        FVector3f BoundsMinimum400 = FVector3f::ZeroVector;
        FVector3f BoundsMaximum412 = FVector3f::ZeroVector;
        float Fraction = 0.0f;
        FVector3f PointRF = FVector3f::ZeroVector, NormalRF = FVector3f::ZeroVector;
        float Reciprocal = 0.0f;
        FVector3f OtherVelocity = FVector3f::ZeroVector;
        int32 OtherHandle = INDEX_NONE, Material = INDEX_NONE;
        int32 RawMaterial = INDEX_NONE;
        uint32 Liquid = 0, Face = 0;
        uint32 Extra = 0;
    };
    struct FEffectResult
    {
        EStatus Status = EStatus::Unavailable;
        //Entire native leaf completed, not a partially executed callback.
        bool bCompleted = false;
        int32 NativeCode = 0;
        FString Diagnostic;
    };
    struct FBodySnapshot
    {
        uint64 Identity = 0, Revision = 0;
        FValues Values;
    };
    struct FMutation
    {
        uint64 Identity = 0, ExpectedRevision = 0;
        bool bWritten = false;
        FValues Values;
    };
    struct FViewSnapshot
    {
        FMatrixRF Matrix;
        FVector3f CommonPositionRF = FVector3f::ZeroVector;
        float Threshold840 = 0.0f;
        uint64 Identity = 0, Revision = 0;
        uint64 PhysicalAttempt = 0; //Host glue stamps its accepted global phase.
    };
    class IBackend
    {
    public:
        virtual ~IBackend() = default;
        virtual EStatus CheckBody(const FState& State, FString& Error) = 0;
        virtual EStatus CaptureFrameInputs(const FState& State, FFrameInputs& Out, FString& Error) = 0;
        virtual FEffectResult PrepareSpringForces(const FBodySnapshot& State, FMutation& Out) = 0;
        virtual FEffectResult SolvePairs(TConstArrayView<FBodySnapshot> States, TArray<FMutation>& Out) = 0;
        virtual EStatus SweepWorld(const FBodySnapshot& State, FContact& Out, FString& Error) = 0;
        virtual FEffectResult DispatchContact(const FBodySnapshot& State) = 0;
        virtual FEffectResult ApplyContactResponse(const FBodySnapshot& State, FMutation& Out) = 0;
        virtual FEffectResult ApplyCatastrophicSpeedDamage(const FBodySnapshot& State) = 0;
        virtual FEffectResult PublishPosition(const FBodySnapshot& State) = 0;
    };
    enum class ECommitPhase : uint8 { UnobstructedPosition, UnobstructedOffsets, UnobstructedMatrices, PartialPose, Dispatch, Response, Finish, Complete };
    struct FCommitRequest
    {
        FState* Cell = nullptr;
        uint64 Identity = 0, ExpectedRevision = 0;
        ECommitPhase Phase = ECommitPhase::UnobstructedPosition;
        float OldRemaining = 0.0f, OldFraction = 0.0f, NewRemaining = 0.0f;
        bool bBusy = false;
    };
    //Includes4D5060 or the partial4D8D00 pose prefix. A Ready incomplete
    //request at Dispatch/Response requires the corresponding WHOLE native
    //backend leaf; retries never repeat already committed pose/clock fields.
    UNREALRED_API FResult BeginCommit(FState& State, const FFrameInputs& Inputs,
        TSharedPtr<FCommitRequest>& OutRequest);
    UNREALRED_API FResult ContinueCommit(FState& State, const FFrameInputs& Inputs,
        const TSharedPtr<FCommitRequest>& Request);
    UNREALRED_API FResult CompleteContactDispatch(FState& State,
        const TSharedPtr<FCommitRequest>& Request, int32 NativeCode);
    UNREALRED_API FResult CompleteContactResponse(FState& State,
        const TSharedPtr<FCommitRequest>& Request, const FMutation& Mutation);
    struct FBatchFrame;
    class FBatch
    {
    public:
        FBatch() = default;
        ~FBatch();
        FBatch(const FBatch&) = delete;
        FBatch& operator=(const FBatch&) = delete;
        FBatch(FBatch&&) = delete;
        FBatch& operator=(FBatch&&) = delete;
        FResult Begin(TConstArrayView<TSharedPtr<FState>> States, IBackend& Backend);
        FResult Continue(IBackend& Backend);
        void Retire();
        bool HasPending() const;
    private:
        TSharedPtr<FBatchFrame> Pending;
    };
    //Body24 must be the actual constructor STANDING value frame, not a later
    //crouch/current-body snapshot. No sampled-solid/empty-radius guess is made.
    UNREALRED_API FResult InitializePhysics(const FClassInputs& Class,
        const TKnown<uint8>& NativePlayerOption, const TKnown<uint8>& MultiplayerMode,
        const FPhysicsMaterialInputs& Material, bool bStandingBodyKnown,
        TConstArrayView<RedFactionOriginalPhysicalSpheres::FBodySphere> StandingBody,
        FPhysicsInitialization& OutPhysics);
    UNREALRED_API FResult Construct(const FConstructInputs& Inputs, FState& State);
    //COMMON124 bit4 is one last-writer value, not stacked protection leases.
    UNREALRED_API FResult WriteCommonDamageProtection(FState& State, bool Protected);
    //Host ownership loss forgets knowledge, without inventing a native bit write.
    UNREALRED_API FResult InvalidateCommonDamageProtection(FState& State);
    //42E651 happens after native pose/reference setup, separately from Euler birth.
    UNREALRED_API FResult SeedViewAfterNativePose(FState& State);
    UNREALRED_API FResult BindPhysicsInitialization(FState& State, const FPhysicsInitialization& Physics);
    UNREALRED_API FResult BeginSteering(FState& State, const FSteeringInputs& Inputs,
        TSharedPtr<FSteeringRequest>& InOutRequest, float& OutNativeError);
    UNREALRED_API FResult ContinueSteering(FState& State, const FSteeringInputs& Inputs,
        const TSharedPtr<FSteeringRequest>& Request, float& OutNativeError);
    UNREALRED_API FResult FrameReset(FState& State, float GlobalFrameDelta);
    UNREALRED_API FResult Predict(FState& State, const FFrameInputs& Inputs);
    UNREALRED_API FResult CaptureView(const FState& State, FViewSnapshot& Out);
    UNREALRED_API FResult WriteFieldOfView840(FState& State, float Threshold);
    //4BC330: position/current/predicted/bounds+COMMON dirty prefix. Does not
    //refresh cached room or alter any orientation; host scene application separate.
    UNREALRED_API FResult PublishCommonPositionRF(FState& State, const FVector3f& Position);
    //Native unordered threshold/dot comparison is TRUE. No safe-normal policy.
    UNREALRED_API FResult TestFacing(const FState& State, const FVector3f& CandidateCommonRF,
        bool& OutFacing);
}
