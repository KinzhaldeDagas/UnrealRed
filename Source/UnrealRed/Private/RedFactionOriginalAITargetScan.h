#pragma once

#include "CoreMinimal.h"

// Keys name the host's retained full COMMON identity. Zero represents native
// handle-1/known NULL. They are not serialized RFL UIDs or RF heap pointers.
using FRedFactionOriginalAITargetKey = uint64;
enum class ERedFactionOriginalAITargetScanStatus : uint8
{
    Ready, Unavailable, OwnerChanged, Unsupported
};
enum class ERedFactionOriginalAITargetInt : uint8
{
    CommonFlags7C, NumericMode520, Friendliness1F8, Flags7D0,
    CarriedHandle75C, AlarmEventHandleAI4CC, ClassAcquireFoley168,
    ScanDeadlineAI2DC
};
enum class ERedFactionOriginalAITargetFloat : uint8
{
    Activity7B0, Activity7B4, Activity7B8, Health34
};
enum class ERedFactionOriginalAITargetVector : uint8 { Common3C, Reference7D4 };
enum class ERedFactionOriginalAITargetGlobal : uint8
{
    Difficulty6612A4, Multiplayer, SplitScreen, IgnorePlayer6663D0,
    CadenceMilliseconds, AlarmActive
};
enum class ERedFactionOriginalAITargetPredicate : uint8
{
    PlayerAssociated, Dead, Inactive, Holstered, Facing,
    NonPlayerSentientOrRuntimeEnabled
};
enum class ERedFactionOriginalAITargetAction : uint8
{
    ChooseFoleyAndDiscard, ReplaceVoice, PropagateStimulus,
    AcquisitionSpeech404900, SetTarget40BA80, React40B2D0,
    WriteScanDeadlineAI2DC, WriteOverrideSpeechDeadlineAI4A4
};
struct FRedFactionOriginalAITargetActionRequest
{
    ERedFactionOriginalAITargetAction Action = ERedFactionOriginalAITargetAction::React40B2D0;
    FRedFactionOriginalAITargetKey Target = 0;
    int32 Value = 0;
    FVector3f Position = FVector3f::ZeroVector;
};
struct FRedFactionOriginalAITargetActionResult
{
    ERedFactionOriginalAITargetScanStatus Status = ERedFactionOriginalAITargetScanStatus::Unavailable;
    // True means the ENTIRE native leaf completed (including known native
    // rejection/NONE), never a partial prefix or a missing required effect.
    // Ready requires true. Unavailable+true is only a post-completion host
    // fence loss; retry skips that whole leaf. Partial leaves retain their own
    // exact frontier and return false until every required phase completes.
    bool bCompleted = false;
    FString Diagnostic;
};
struct FRedFactionOriginalAITargetScanResult
{
    ERedFactionOriginalAITargetScanStatus Status = ERedFactionOriginalAITargetScanStatus::Unavailable;
    bool bNativeResultKnown = false;
    FRedFactionOriginalAITargetKey Target = 0;
    float BestScore = 0.0f;
    bool bEffectsComplete = false;
    FString Diagnostic;
};

class IRedFactionOriginalAITargetScanBackend
{
public:
    virtual ~IRedFactionOriginalAITargetScanBackend() = default;
    virtual ERedFactionOriginalAITargetScanStatus CaptureOperationOwner(
        FRedFactionOriginalAITargetKey& OutOwner, uint64& OutToken) = 0;
    virtual ERedFactionOriginalAITargetScanStatus CheckOperationOwner(
        FRedFactionOriginalAITargetKey Owner, uint64 Token) = 0;
    // Actual intrusive entity-list order. Next is read AFTER candidate work;
    // valid tail append is not an owner/source revocation or a roster snapshot.
    virtual ERedFactionOriginalAITargetScanStatus FirstEntity(FRedFactionOriginalAITargetKey&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus NextEntity(FRedFactionOriginalAITargetKey, FRedFactionOriginalAITargetKey&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ReadInt(FRedFactionOriginalAITargetKey, ERedFactionOriginalAITargetInt, int32&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ReadFloat(FRedFactionOriginalAITargetKey, ERedFactionOriginalAITargetFloat, float&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ReadVector(FRedFactionOriginalAITargetKey, ERedFactionOriginalAITargetVector, FVector3f&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ReadRetainedTarget(FRedFactionOriginalAITargetKey, FRedFactionOriginalAITargetKey&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ReadGlobal(ERedFactionOriginalAITargetGlobal, int32&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ReadSeconds(float&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ReadNativeNow(int32&) = 0;
    // Preserve byte EXACT1 versus any-nonzero tests at their native callsites.
    // Facing has owner first, candidate second; other predicates use first.
    virtual ERedFactionOriginalAITargetScanStatus Predicate(
        ERedFactionOriginalAITargetPredicate, FRedFactionOriginalAITargetKey, FRedFactionOriginalAITargetKey, uint8&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus HistoryCount(FRedFactionOriginalAITargetKey, int32&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus HistoryEntry(FRedFactionOriginalAITargetKey, int32, FRedFactionOriginalAITargetKey&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus ResolveCommon(FRedFactionOriginalAITargetKey, FRedFactionOriginalAITargetKey&) = 0;
    virtual FRedFactionOriginalAITargetActionResult EraseHistory(FRedFactionOriginalAITargetKey, int32) = 0;
    virtual ERedFactionOriginalAITargetScanStatus SignedElapsed13FC(FRedFactionOriginalAITargetKey, int32&) = 0;
    // Native4D0220 mask3: type9/world ONLY. No UE visibility/model trace.
    virtual ERedFactionOriginalAITargetScanStatus GeometryObstructed(
        const FVector3f&, const FVector3f&, uint8&) = 0;
    virtual FRedFactionOriginalAITargetActionResult MutateOwnerFlags(uint32 ClearMask, uint32 SetMask) = 0;
    virtual ERedFactionOriginalAITargetScanStatus RawRandom15(uint32&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus MaximumAttackRange(float&) = 0;
    virtual ERedFactionOriginalAITargetScanStatus SoundDuration(int32 NativeEvent, float&) = 0;
    virtual FRedFactionOriginalAITargetActionResult Action(const FRedFactionOriginalAITargetActionRequest&) = 0;
};
struct FRedFactionOriginalAITargetScanFrame;
struct FRedFactionOriginalAITargetCoordinatorFrame;
class FRedFactionOriginalAITargetScan
{
public:
    FRedFactionOriginalAITargetScan() = default;
    FRedFactionOriginalAITargetScan(const FRedFactionOriginalAITargetScan&) = delete;
    FRedFactionOriginalAITargetScan& operator=(const FRedFactionOriginalAITargetScan&) = delete;
    FRedFactionOriginalAITargetScan(FRedFactionOriginalAITargetScan&&) = delete;
    FRedFactionOriginalAITargetScan& operator=(FRedFactionOriginalAITargetScan&&) = delete;
    FRedFactionOriginalAITargetScanResult Begin(IRedFactionOriginalAITargetScanBackend&, float Threshold);
    FRedFactionOriginalAITargetScanResult Continue(IRedFactionOriginalAITargetScanBackend&);
    void Retire();
    static float FastDistance(const FVector3f&, const FVector3f&);
    static float LatestActivity(float At7B0, float At7B4, float At7B8);
    //404AC0 is a side-effect-free predicate. Out is written only when all
    //operands actually reached by the native short-circuit path are known.
    static ERedFactionOriginalAITargetScanStatus ShouldSeekReplacement(
        IRedFactionOriginalAITargetScanBackend&, bool& Out, FString& OutError);
private:
    TSharedPtr<FRedFactionOriginalAITargetScanFrame> Pending;
};
class FRedFactionOriginalAITargetScanCoordinator
{
public:
    FRedFactionOriginalAITargetScanCoordinator() = default;
    FRedFactionOriginalAITargetScanCoordinator(const FRedFactionOriginalAITargetScanCoordinator&) = delete;
    FRedFactionOriginalAITargetScanCoordinator& operator=(const FRedFactionOriginalAITargetScanCoordinator&) = delete;
    FRedFactionOriginalAITargetScanResult Begin(IRedFactionOriginalAITargetScanBackend&);
    FRedFactionOriginalAITargetScanResult Continue(IRedFactionOriginalAITargetScanBackend&);
    void Retire();
private:
    TSharedPtr<FRedFactionOriginalAITargetCoordinatorFrame> Pending;
};
