#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "RedFactionNativeMissionImportLease.h"
#include "RedFactionNativeMissionGlobalsRuntime.h"
#include "RedFactionOriginalFacing.h"
#include "RedFactionOriginalFacingPhase.h"
#include "RedFactionOriginalPositionPublication.h"
#include "RedFactionBrowserCharacter.h"
#include "Misc/ScopeExit.h"
#include "RedFactionNativeEmitterClockSubsystem.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionEntitySpeechResources.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "CoreGlobals.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/StrongObjectPtr.h"
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionNativeMissionGlobals, Log, All);
namespace RedFactionNativeMissionGlobalsPrivate
{
    // Host observation receipts must never be reused after subsystem/World
    // replacement. These are not RF clock values or physical state.
    uint64 NextFacingObservationToken()
    {
        static std::atomic<uint64> Serial{0};
        uint64 Prior = Serial.load(std::memory_order_relaxed);
        while (Prior != MAX_uint64)
            if (Serial.compare_exchange_weak(Prior, Prior + 1, std::memory_order_relaxed)) return Prior + 1;
        return 0;
    }

    bool SourceCurrent(const UObject* Context, const FRedFactionVirtualFileSourceIdentity& Expected)
    {
        const auto* World = Context ? Context->GetWorld() : nullptr;
        const auto* Instance = World ? World->GetGameInstance() : nullptr;
        const auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
        if (!Install || !Expected.IsValid()) return false;
        const FRedFactionVirtualFileSourceIdentity Current{Install->GetResolvedInstallRoot(),
            Install->GetVirtualFileSourceGeneration(), reinterpret_cast<UPTRINT>(Install)};
        return Expected.Matches(Current);
    }
    void DestroyVoice(UAudioComponent* Audio)
    {
        if (!IsValid(Audio)) return;
        Audio->Stop();
        if (IsValid(Audio)) Audio->DestroyComponent();
    }
}
struct URedFactionNativeMissionGlobalsSubsystem::FState
{
    struct FVoice
    {
        int64 Token = -1;
        bool bFinished = false;
        TWeakObjectPtr<UWorld> World;
        FRedFactionEntitySpeechResourceSnapshot Resources;
        TStrongObjectPtr<UAudioComponent> Audio;
        TStrongObjectPtr<USoundWaveProcedural> Wave;
        FDelegateHandle Finished;
    };
    TWeakObjectPtr<URedFactionNativeMissionGlobalsSubsystem> Owner;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TWeakObjectPtr<UWorld> LeaseWorld;
    FRedFactionVirtualFileSourceIdentity Source;
    uint64 LeaseSerial = 0;
    uint64 Publication = 0;
    int64 Generation = 0;
    bool bPublished = false;
    bool bRetired = false;
    RedFactionNativeMissionGlobals::FValues Values;
    RedFactionNativeMissionGlobals::FDifficulty Difficulty;
    uint8 IgnorePlayer6663D0 = 0; //PE-zero; no decoded code writer among native xrefs.
    // Sole mutable6FC428 clock. Retiring its published level revokes runtime
    // queries but retains continuity until an unbound World tick is observed.
    // Normal load resets it only at publication, after capturing constructor time.
    float NativeAISeconds = 0.0f;
    uint64 NativeAIClockRevision = 0;
    bool bNativeAISecondsKnown = false;
    bool bNativeAIClockTickInProgress = false;
    TWeakObjectPtr<UWorld> NativeAIClockWorld;
    TSharedPtr<const FRedFactionNativeAIConstructorClockSnapshot> ConstructorClock;
    bool bConstructorClockContinuityIntact = false;
    TWeakObjectPtr<URedFactionBurnWorldSubsystem> DeadlineClock;
    TWeakObjectPtr<UWorld> DeadlineWorld;
    int64 NextVoice = 0;
    TArray<TSharedPtr<FVoice>> Voices;
    FString LastDiagnostic;
    FString LastEmitterClockDiagnostic;
    struct FPhysicalPhase
    {
        uint64 Attempt = 0;
        bool bActive = false;
        bool bExhausted = false;
        FString Diagnostic;
        TSharedPtr<RedFactionOriginalFacing::FBatch> Batch;
        ~FPhysicalPhase() { if (Batch) Batch->Retire(); }
    };
    const uint64 InitialPhysicalAttempt = RedFactionNativeMissionGlobalsPrivate::NextFacingObservationToken();
    TMap<TWeakObjectPtr<UWorld>, TSharedPtr<FPhysicalPhase>> PhysicalPhases;


    bool IsCurrent(const ARedFactionImportedLevelActor* ExpectedLevel, bool bRequirePublication = true) const
    {
        const auto CapturedOwner = Owner;
        const auto CapturedLevel = Level;
        const auto CapturedWorld = LeaseWorld;
        const auto CapturedSource = Source;
        const uint64 CapturedSerial = LeaseSerial;
        const uint64 CapturedPublication = Publication;
        const int64 CapturedGeneration = Generation;
        const bool bCapturedPublished = bPublished;
        const auto Fence = [&]()
        {
            const auto* Subsystem = CapturedOwner.Get();
            const auto* BoundLevel = CapturedLevel.Get();
            const auto* BoundWorld = CapturedWorld.Get();
            const auto SameLease = [&]()
            {
                return !bRetired && LeaseSerial == CapturedSerial && Owner == CapturedOwner && Level == CapturedLevel &&
                    LeaseWorld == CapturedWorld &&
                    Publication == CapturedPublication && Generation == CapturedGeneration && bPublished == bCapturedPublished &&
                    Source.Matches(CapturedSource);
            };
            if (!SameLease() || !IsValid(Subsystem) || Subsystem->State.Get() != this ||
                !IsValid(BoundLevel) || BoundLevel != ExpectedLevel || BoundLevel->IsActorBeingDestroyed() ||
                !IsValid(BoundWorld) || BoundWorld->bIsTearingDown || BoundLevel->GetWorld() != BoundWorld) return false;
            const bool bReady = BoundLevel->GetGameInstance() == Subsystem->GetGameInstance() &&
                BoundWorld->GetGameInstance() == Subsystem->GetGameInstance() &&
                BoundLevel->GetImportedRuntimeGeometryPublicationEpoch() == CapturedPublication &&
                (!bRequirePublication || (bCapturedPublished && CapturedGeneration > 0 &&
                    BoundLevel->IsImportedRuntimeGeometryPublished() && BoundLevel->GetImportedLevelGeneration() == CapturedGeneration));
            return bReady && SameLease() && Subsystem->State.Get() == this;
        };
        if (!Fence()) return false;
        const bool bSourceCurrent = RedFactionNativeMissionGlobalsPrivate::SourceCurrent(CapturedLevel.Get(), CapturedSource);
        return bSourceCurrent && Fence();
    }
    void Report(const FString& Diagnostic)
    {
        if (Diagnostic.IsEmpty() || Diagnostic == LastDiagnostic) return;
        LastDiagnostic = Diagnostic;
        UE_LOG(LogRedFactionNativeMissionGlobals, Warning, TEXT("%s"), *Diagnostic);
    }
    void RetireVoice(const TSharedPtr<FVoice>& Voice)
    {
        if (!Voice) return;
        Voices.RemoveSingle(Voice);
        if (Voice->Audio.IsValid()) Voice->Audio->OnAudioFinishedNative.Remove(Voice->Finished);
        RedFactionNativeMissionGlobalsPrivate::DestroyVoice(Voice->Audio.Get());
        Voice->Audio.Reset(); Voice->Wave.Reset();
    }
    struct FBackend final : RedFactionNativeMissionGlobals::IBackend
    {
        TSharedPtr<FState> Held;
        const uint64 Lease;
        const bool bArmClock;
        TWeakObjectPtr<URedFactionBurnWorldSubsystem> PendingClock;
        TWeakObjectPtr<UWorld> PendingClockWorld;
        FString Error;
        FBackend(TSharedPtr<FState> InState, bool bInArmClock)
            : Held(MoveTemp(InState)), Lease(Held->LeaseSerial), bArmClock(bInArmClock) {}
        virtual bool IsCurrent() const override
        {
            if (!Held || Held->LeaseSerial != Lease) return false;
            const auto* BoundLevel = Held->Level.Get();
            const bool bCurrent = Held->IsCurrent(BoundLevel);
            return bCurrent && Held->LeaseSerial == Lease && Held->Level.Get() == BoundLevel;
        }
        void Fail(const FString& Message) { if (Error.IsEmpty()) Error = Message; }
        virtual bool ReadNow(int32& OutNow) override
        {
            auto* BoundLevel = Held->Level.Get();
            auto* Clock = IsCurrent() ? URedFactionBurnWorldSubsystem::Find(BoundLevel) : nullptr;
            if (!Clock || !Clock->GetNativeSimulationMilliseconds(OutNow) || !IsCurrent())
            { Fail(TEXT("The native mission timestamp clock owner is unavailable.")); return false; }
            // Publish the host domain only when Enable actually commits its
            // new deadline. A later callback may supersede this pending arm.
            if (bArmClock) { PendingClock = Clock; PendingClockWorld = BoundLevel->GetWorld(); }
            return true;
        }
        virtual bool IsDeadlineClockDomainCurrent() const override
        {
            const auto* BoundLevel = Held->Level.Get();
            return IsCurrent() && Held->DeadlineWorld.Get() == BoundLevel->GetWorld() &&
                Held->DeadlineClock.IsValid() && Held->DeadlineClock.Get() == URedFactionBurnWorldSubsystem::Find(BoundLevel);
        }
        virtual bool StopVoice(int64 Token, bool bTokenKnown) override
        {
            if (!IsCurrent()) return false;
            TSharedPtr<FVoice> Voice;
            for (const auto& Entry : Held->Voices) if (Entry->Token == Token) { Voice = Entry; break; }
            if (Voice) Held->RetireVoice(Voice);
            if (!IsCurrent()) return false;
            if (!bTokenKnown)
            { Fail(TEXT("The previous native alarm voice result is unavailable; its known host voice was retired.")); return false; }
            // Tokens are retained host voices. RF's unrelated shared thirty-slot
            // pool and its generation reuse are an explicit backend boundary.
            return true;
        }
        virtual bool PlayAlarm51(int64& OutVoiceToken) override
        {
            OutVoiceToken = -1;
            if (!IsCurrent()) return false;
            auto* BoundLevel = Held->Level.Get();
            UWorld* SoundWorld = BoundLevel->GetWorld();
            if (SoundWorld->GetNetMode() == NM_DedicatedServer || !SoundWorld->GetAudioDevice().IsValid()) return true;
            FRedFactionEntitySpeechResourceSnapshot Resources;
            int32 LogicalEvent = INDEX_NONE;
            FString AudioError;
            if (!CaptureRedFactionNativeGlobalSoundEvent(BoundLevel, 51, Resources, LogicalEvent, AudioError) ||
                !IsCurrent() || !Resources.SourceIdentity.Matches(Held->Source))
            { Fail(AudioError.IsEmpty() ? TEXT("Native alarm sound51 source registration is unavailable.") : AudioError); return false; }
            if (LogicalEvent == INDEX_NONE) return true;
            const auto* Definition = Resources.Payload ? Resources.Payload->GetEvent(LogicalEvent) : nullptr;
            if (!Definition || !FMath::IsFinite(Definition->Volume))
            { Fail(TEXT("Native alarm sound51 has no supported registered parameters.")); return false; }
            bool bLooping = false;
            if (!FRedFactionGlobalSoundRuntime::ResolveLoopingMetadata(BoundLevel, Definition->FileName, bLooping, AudioError))
            { Fail(AudioError.IsEmpty() ? TEXT("Native alarm loop metadata source is unavailable.") : AudioError); return false; }
            if (!IsCurrent()) return false;
            USoundWaveProcedural* RawWave = nullptr;
            if (!FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(BoundLevel, Definition->FileName,
                RawWave, AudioError, bLooping, Held->Owner.Get()) || !IsCurrent())
            { Fail(AudioError.IsEmpty() ? TEXT("Native alarm PCM/codec backend is unavailable.") : AudioError); return false; }
            TStrongObjectPtr<USoundWaveProcedural> Wave(RawWave);
            //568050 reclaims finished records after resolving/loading the sample.
            const auto OldVoices = Held->Voices;
            for (const auto& Voice : OldVoices)
            {
                if (Voice->bFinished || !Voice->Audio.IsValid() || !Voice->Audio->IsPlaying()) Held->RetireVoice(Voice);
                if (!IsCurrent()) return false;
            }
            if (Held->Voices.Num() >= 30) return true;
            if (Held->NextVoice == MAX_int64)
            { Fail(TEXT("The retained native alarm host voice-token domain is exhausted.")); return false; }
            const auto Voice = MakeShared<FVoice>();
            Voice->Token = ++Held->NextVoice;
            Voice->World = SoundWorld;
            Voice->Resources = Resources;
            Voice->Wave.Reset(Wave.Get());
            Voice->Audio.Reset(NewObject<UAudioComponent>(SoundWorld));
            if (!IsCurrent()) { Held->RetireVoice(Voice); return false; }
            if (!Voice->Audio.IsValid()) return true;
            auto* Audio = Voice->Audio.Get();
            Audio->bAutoActivate = false; Audio->bAutoDestroy = false;
            Audio->bAllowSpatialization = false; Audio->bIsUISound = true;
            Audio->SetVolumeMultiplier(Definition->Volume);
            if (!IsCurrent()) { Held->RetireVoice(Voice); return false; }
            Audio->SetSound(Wave.Get());
            if (!IsCurrent()) { Held->RetireVoice(Voice); return false; }
            Audio->RegisterComponentWithWorld(SoundWorld);
            if (!IsCurrent()) { Held->RetireVoice(Voice); return false; }
            const TWeakPtr<FState> WeakState(Held);
            const int64 Token = Voice->Token;
            Voice->Finished = Audio->OnAudioFinishedNative.AddWeakLambda(Held->Owner.Get(), [WeakState, Token](UAudioComponent*)
            {
                const auto Pinned = WeakState.Pin();
                if (!Pinned || Pinned->bRetired) return;
                for (const auto& Entry : Pinned->Voices) if (Entry->Token == Token) { Entry->bFinished = true; break; }
                //Native retained alarm handle/deadline/active byte are unchanged.
            });
            Held->Voices.Add(Voice);
            Audio->Play();
            if (!IsCurrent()) { Held->RetireVoice(Voice); return false; }
            OutVoiceToken = Token;
            return true;
        }
    };
};

void URedFactionNativeMissionGlobalsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Collection.InitializeDependency<URedFactionNativeEmitterClockSubsystem>();
    State = MakeShared<FState>(); State->Owner = this;
    WorldPreActorTickHandle = FWorldDelegates::OnWorldPreActorTick.AddUObject(
        this, &URedFactionNativeMissionGlobalsSubsystem::HandleWorldPreActorTick);
    WorldPostActorTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(
        this, &URedFactionNativeMissionGlobalsSubsystem::HandleWorldPostActorTick);
    //4EEFF0 (startup4F18DC) initializes retained voice/deadline to-1 once.
    //The unrelated undercover class/model profile is not synthesized here.
}
void URedFactionNativeMissionGlobalsSubsystem::Deinitialize()
{
    FWorldDelegates::OnWorldPreActorTick.Remove(WorldPreActorTickHandle);
    WorldPreActorTickHandle.Reset();
    FWorldDelegates::OnWorldPostActorTick.Remove(WorldPostActorTickHandle);
    WorldPostActorTickHandle.Reset();
    const auto Retiring = State;
    State.Reset();
    if (Retiring)
    {
        Retiring->bRetired = true;
        for (const auto& Pair : Retiring->PhysicalPhases)
            if (Pair.Value->Batch) Pair.Value->Batch->Retire();
        Retiring->PhysicalPhases.Reset();
        const auto Voices = Retiring->Voices;
        for (const auto& Voice : Voices) Retiring->RetireVoice(Voice);
    }
    Super::Deinitialize();
}
bool URedFactionNativeMissionGlobalsSubsystem::BeginNormalLevelImport(ARedFactionImportedLevelActor* ImportedActor,
    uint64 PublicationEpoch, FRedFactionNativeMissionImportLease& OutLease, FString& OutError)
{
    OutLease = FRedFactionNativeMissionImportLease();
    const auto Held = State;
    UWorld* ImportWorld = IsValid(ImportedActor) ? ImportedActor->GetWorld() : nullptr;
    auto* Instance = ImportWorld ? ImportWorld->GetGameInstance() : nullptr;
    auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!Held || Held->bRetired || !IsValid(ImportedActor) || ImportedActor->IsActorBeingDestroyed() ||
        !IsValid(ImportWorld) || ImportWorld->bIsTearingDown || !IsValid(Instance) || Instance != GetGameInstance() ||
        !IsValid(Install) || PublicationEpoch == 0 || ImportedActor->GetImportedRuntimeGeometryPublicationEpoch() != PublicationEpoch)
    { OutError = TEXT("A normal native mission import requires its live source/level owner."); return false; }
    const TWeakObjectPtr<URedFactionNativeMissionGlobalsSubsystem> ExpectedSubsystem(this);
    const TWeakObjectPtr<ARedFactionImportedLevelActor> ExpectedActor(ImportedActor);
    const TWeakObjectPtr<UWorld> ExpectedWorld(ImportWorld);
    const TWeakObjectPtr<UGameInstance> ExpectedInstance(Instance);
    const TWeakObjectPtr<URedFactionInstallSubsystem> ExpectedInstall(Install);
    const uint64 PriorLease = Held->LeaseSerial;
    const auto ContextCurrent = [&]()
    {
        return ExpectedSubsystem.Get() == this && State.Get() == Held.Get() && !Held->bRetired &&
            Held->Owner.Get() == this && Held->LeaseSerial == PriorLease &&
            ExpectedActor.Get() == ImportedActor && ExpectedWorld.Get() == ImportWorld &&
            ExpectedInstance.Get() == Instance && ExpectedInstall.Get() == Install &&
            !ImportedActor->IsActorBeingDestroyed() && !ImportWorld->bIsTearingDown &&
            ImportedActor->GetWorld() == ImportWorld && ImportedActor->GetGameInstance() == Instance &&
            ImportWorld->GetGameInstance() == Instance && GetGameInstance() == Instance &&
            Instance->GetSubsystem<URedFactionInstallSubsystem>() == Install &&
            ImportedActor->GetImportedRuntimeGeometryPublicationEpoch() == PublicationEpoch;
    };
    const uint64 SourceGeneration = Install->SynchronizeVirtualFileSourceGeneration();
    if (!ContextCurrent())
    { OutError = TEXT("The native mission import context changed during its pre-IO source synchronization."); return false; }
    const FRedFactionVirtualFileSourceIdentity Captured{Install->GetResolvedInstallRoot(), SourceGeneration, reinterpret_cast<UPTRINT>(Install)};
    if (!ContextCurrent() || !RedFactionNativeMissionGlobalsPrivate::SourceCurrent(ImportedActor, Captured) || !ContextCurrent())
    { OutError = TEXT("The native mission import was superseded during its pre-IO source capture."); return false; }
    const auto ConstructorClock = MakeShared<FRedFactionNativeAIConstructorClockSnapshot>();
    ConstructorClock->World = ImportWorld;
    ConstructorClock->Instance = Instance;
    ConstructorClock->ClockRevision = Held->NativeAIClockRevision;
    ConstructorClock->bKnown = Held->bNativeAISecondsKnown && !Held->bNativeAIClockTickInProgress &&
        Held->NativeAIClockWorld.Get() == ImportWorld && Held->Source.Matches(Captured) &&
        FMath::IsFinite(Held->NativeAISeconds) && ImportedActor->HasAuthority() && ImportedActor->GetNetMode() != NM_Client;
    if (ConstructorClock->bKnown) ConstructorClock->Seconds = Held->NativeAISeconds;
    // Do not rebind an old numeric clock to a different source merely because
    // a second Begin occurs before the first request reaches publication.
    if (!ConstructorClock->bKnown) Held->bNativeAISecondsKnown = false;
    if (++Held->LeaseSerial == 0) ++Held->LeaseSerial;
    Held->Level = ImportedActor; Held->LeaseWorld = ImportWorld;
    Held->Source = Captured; Held->Publication = PublicationEpoch;
    Held->Generation = 0; Held->bPublished = false;
    Held->ConstructorClock = ConstructorClock;
    Held->bConstructorClockContinuityIntact = ConstructorClock->bKnown;
    ++Held->NativeAIClockRevision;
    //Host phase adapter: a normal import prepares the current SP/MP weapon
    //profile. Retain exact5085B0/5086D0 difficulty writes in the same GI owner;
    //the configured value survives level retirement and normal mission reset.
    //A full native gameplay UI/profile initialization graph remains separate.
    Held->Difficulty.ApplyWeaponProfile(ImportWorld->GetNetMode() != NM_Standalone);
    RedFactionNativeMissionGlobals::ResetNormalLevel(Held->Values);
    OutLease.SourceIdentity = Captured; OutLease.Serial = Held->LeaseSerial; OutLease.PublicationEpoch = PublicationEpoch;
    OutLease.ConstructorClock = ConstructorClock;
    OutError.Reset(); return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::PublishNormalLevelImport(ARedFactionImportedLevelActor* ImportedActor,
    const FRedFactionNativeMissionImportLease& Lease, int64 PublishedGeneration, FString& OutError)
{
    const auto Held = State;
    if (!Held || Held->LeaseSerial != Lease.Serial || Held->Publication != Lease.PublicationEpoch ||
        !Held->Source.Matches(Lease.SourceIdentity) || Held->ConstructorClock.Get() != Lease.ConstructorClock.Get() ||
        !Held->IsCurrent(ImportedActor, false) || PublishedGeneration <= 0)
    { OutError = TEXT("The completed native mission import does not match its pre-IO source lease."); return false; }
    if (Held->bPublished && Held->Generation != PublishedGeneration)
    { OutError = TEXT("The native mission clock publication was superseded."); return false; }
    if (!Held->bPublished)
    {
        //47C6C0 normal load completion resets6FC428; pre-IO Begin does not.
        Held->NativeAISeconds = 0.0f;
        Held->bNativeAISecondsKnown = ImportedActor->HasAuthority() && ImportedActor->GetNetMode() != NM_Client;
        Held->NativeAIClockWorld = ImportedActor->GetWorld();
        ++Held->NativeAIClockRevision;
    }
    Held->Generation = PublishedGeneration; Held->bPublished = true;
    //Client queries remain unavailable until exact descriptor/history commit
    //makes IsImportedRuntimeGeometryPublished and the applied generation match.
    OutError.Reset(); return true;
}
void URedFactionNativeMissionGlobalsSubsystem::RetireLevel(const ARedFactionImportedLevelActor* ImportedActor)
{
    if (!State || State->Level.Get() != ImportedActor) return;
    if (++State->LeaseSerial == 0) ++State->LeaseSerial;
    State->bPublished = false; State->Level.Reset(); State->LeaseWorld.Reset();
    State->ConstructorClock.Reset();
    State->bConstructorClockContinuityIntact = false;
    ++State->NativeAIClockRevision;
    //Retirement revokes the source lease, not the numeric global clock. A
    //synchronous same-World import may capture it before resetting; an unbound
    //pre-actor tick invalidates that continuity. Native global values and old owned
    //voices persist;4EF150's next normal initialization only resets the bytes.
}
bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeAlarm(const ARedFactionImportedLevelActor* ImportedActor, bool& OutActive) const
{
    OutActive = false;
    if (!State || !State->IsCurrent(ImportedActor)) return false;
    OutActive = State->Values.bAlarm; return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::SetNativeUndercover(const ARedFactionImportedLevelActor* ImportedActor, const bool bUndercover)
{
    if (!State || !State->IsCurrent(ImportedActor)) return false;
    State->Values.bUndercover = bUndercover;
    return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeUndercover(const ARedFactionImportedLevelActor* ImportedActor, bool& OutUndercover) const
{
    OutUndercover = false;
    if (!State || !State->IsCurrent(ImportedActor)) return false;
    OutUndercover = State->Values.bUndercover; return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::EnableNativeAlarm(ARedFactionImportedLevelActor* ImportedActor, FString& OutError)
{
    const auto Held = State;
    if (!Held || !Held->IsCurrent(ImportedActor) || !ImportedActor->HasAuthority() || ImportedActor->GetNetMode() == NM_Client)
    { OutError = TEXT("The native shared alarm has no current authority/source lease."); return false; }
    FState::FBackend Backend(Held, true);
    const auto Result = RedFactionNativeMissionGlobals::Enable(Held->Values, Backend);
    if (Result.Outcome != RedFactionNativeMissionGlobals::EOutcome::OwnerChanged &&
        State.Get() == Held.Get() && Held->LeaseSerial == Backend.Lease &&
        Held->Values.bDeadlineKnown && Backend.PendingClock.IsValid())
    {
        //No callbacks occur between the value kernel's final fence/arm and
        //this publication; never stamp this domain onto an older deadline.
        Held->DeadlineClock = Backend.PendingClock;
        Held->DeadlineWorld = Backend.PendingClockWorld;
    }
    if (Result.Outcome != RedFactionNativeMissionGlobals::EOutcome::Completed)
    {
        OutError = Backend.Error.IsEmpty() ? TEXT("Native alarm enable retained known values but an effect/clock provider is unavailable.") : Backend.Error;
        Held->Report(OutError); return false;
    }
    OutError.Reset(); return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::DisableNativeAlarm(ARedFactionImportedLevelActor* ImportedActor, FString& OutError)
{
    const auto Held = State;
    if (!Held || !Held->IsCurrent(ImportedActor) || !ImportedActor->HasAuthority() || ImportedActor->GetNetMode() == NM_Client)
    { OutError = TEXT("The native shared alarm has no current authority/source lease."); return false; }
    FState::FBackend Backend(Held, false);
    const auto Result = RedFactionNativeMissionGlobals::Disable(Held->Values, Backend);
    if (Result.Outcome != RedFactionNativeMissionGlobals::EOutcome::Completed)
    {
        OutError = Backend.Error.IsEmpty() ? TEXT("Native alarm disable retained its byte/handle writes but a provider is unavailable.") : Backend.Error;
        Held->Report(OutError); return false;
    }
    OutError.Reset(); return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::TickNativeAlarm(ARedFactionImportedLevelActor* ImportedActor, FString& OutError)
{
    const auto Held = State;
    if (!Held || !Held->IsCurrent(ImportedActor) || !ImportedActor->HasAuthority() || ImportedActor->GetNetMode() == NM_Client)
    { OutError = TEXT("The native shared alarm has no current authority/source lease."); return false; }
    if (ImportedActor->IsImportedWorldPaused()) { OutError.Reset(); return true; }
    FState::FBackend Backend(Held, false);
    const auto Result = RedFactionNativeMissionGlobals::Tick(Held->Values, Backend);
    if (Result.Outcome != RedFactionNativeMissionGlobals::EOutcome::Completed)
    {
        OutError = Backend.Error.IsEmpty() ? TEXT("The retained native alarm deadline belongs to an unavailable clock domain.") : Backend.Error;
        Held->Report(OutError); return false;
    }
    OutError.Reset(); return true;
}


bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeAIDifficulty(
    const ARedFactionImportedLevelActor* ImportedActor, int32& OutDifficulty) const
{
    const auto Held = State;
    if (!Held || !Held->IsCurrent(ImportedActor)) return false;
    OutDifficulty = Held->Difficulty.Active;
    return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeAIAcquisitionCadence(
    const ARedFactionImportedLevelActor* ImportedActor, int32& OutMilliseconds) const
{
    const auto Held = State;
    return Held && Held->IsCurrent(ImportedActor) && Held->Difficulty.TryReadAcquisitionCadence(OutMilliseconds);
}
bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeAIIgnorePlayerByte(
    const ARedFactionImportedLevelActor* ImportedActor, uint8& OutByte) const
{
    const auto Held = State;
    if (!Held || !Held->IsCurrent(ImportedActor)) return false;
    OutByte = Held->IgnorePlayer6663D0;
    return true;
}
bool URedFactionNativeMissionGlobalsSubsystem::ApplyNativeAIDifficultyConsoleChoice(
    const int32 Choice, FString& OutError)
{
    const auto Held = State;
    if (!Held || Held->bRetired || Held->Owner.Get() != this)
    { OutError = TEXT("The native AI difficulty owner is unavailable."); return false; }
    Held->Difficulty.ApplyConsoleChoice(Choice);
    OutError.Reset();
    return true;
}

bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeAISeconds(
    const ARedFactionImportedLevelActor* ImportedActor, float& OutSeconds) const
{
    OutSeconds = 0.0f;
    const auto Held = State;
    if (!Held || !Held->bNativeAISecondsKnown) return false;
    const uint64 Lease = Held->LeaseSerial;
    const uint64 Revision = Held->NativeAIClockRevision;
    const float Captured = Held->NativeAISeconds;
    if (!Held->IsCurrent(ImportedActor) || State.Get() != Held.Get() ||
        Held->LeaseSerial != Lease || Held->NativeAIClockRevision != Revision ||
        !Held->bNativeAISecondsKnown || !FMath::IsFinite(Captured) ||
        Held->NativeAIClockWorld.Get() != ImportedActor->GetWorld() ||
        !ImportedActor->HasAuthority() || ImportedActor->GetNetMode() == NM_Client) return false;
    OutSeconds = Captured;
    return true;
}

bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeFacingPhysicalPhase(
    const UWorld* World, uint64& OutAttempt, bool& OutActive) const
{
    const auto Held = State;
    auto* Instance = GetGameInstance();
    if (!Held || Held->bRetired || !IsValid(World) || World->bIsTearingDown || !Instance ||
        World->GetGameInstance() != Instance || Instance->GetWorld() != World ||
        State.Get() != Held.Get() || Held->bRetired) return false;
    const auto* Entry = Held->PhysicalPhases.Find(TWeakObjectPtr<UWorld>(const_cast<UWorld*>(World)));
    if (!Held->InitialPhysicalAttempt || (Entry && (*Entry)->bExhausted)) return false;
    OutAttempt = Entry ? (*Entry)->Attempt : Held->InitialPhysicalAttempt;
    OutActive = Entry && (*Entry)->bActive;
    return true;
}

bool GetNativeFacingPhysicalPhase(UWorld* World, uint64& OutAttempt, bool& OutActive)
{
    auto* Instance = IsValid(World) ? World->GetGameInstance() : nullptr;
    auto* Owner = Instance ? Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr;
    return Owner && Owner->TryReadNativeFacingPhysicalPhase(World, OutAttempt, OutActive);
}

bool URedFactionNativeMissionGlobalsSubsystem::TryReadNativeAISecondsTruncated(
    const ARedFactionImportedLevelActor* ImportedActor, int32& OutSeconds) const
{
    OutSeconds = 0;
    float Seconds = 0.0f;
    if (!TryReadNativeAISeconds(ImportedActor, Seconds) ||
        static_cast<double>(Seconds) < -2147483648.0 || static_cast<double>(Seconds) >= 2147483648.0) return false;
    OutSeconds = static_cast<int32>(Seconds);
    return true;
}

bool URedFactionNativeMissionGlobalsSubsystem::IsNativeMissionImportLeaseCurrent(
    const ARedFactionImportedLevelActor* ImportedActor, const FRedFactionNativeMissionImportLease& Lease) const
{
    const auto Held = State;
    const auto Clock = Lease.ConstructorClock;
    const auto LocalCurrent = [&]()
    {
        return Held && State.Get() == Held.Get() && !Held->bRetired && Clock &&
            Held->LeaseSerial == Lease.Serial && Held->Publication == Lease.PublicationEpoch &&
            Held->Source.Matches(Lease.SourceIdentity) && Held->ConstructorClock.Get() == Clock.Get() &&
            IsValid(ImportedActor) && !ImportedActor->IsActorBeingDestroyed() &&
            ImportedActor->HasAuthority() && ImportedActor->GetNetMode() != NM_Client &&
            Clock->World.IsValid() && !Clock->World->bIsTearingDown &&
            ImportedActor->GetWorld() == Clock->World.Get() && Clock->Instance.IsValid() &&
            GetGameInstance() == Clock->Instance.Get() &&
            Clock->World->GetGameInstance() == Clock->Instance.Get();
    };
    return LocalCurrent() && Held->IsCurrent(ImportedActor) && LocalCurrent();
}

bool URedFactionNativeMissionGlobalsSubsystem::TryReadImportedAIConstructorSecondsTruncated(
    const ARedFactionImportedLevelActor* ImportedActor, const FRedFactionNativeMissionImportLease& Lease,
    int32& OutSeconds, FString& OutError) const
{
    const auto Held = State;
    const auto Clock = Lease.ConstructorClock;
    if (!IsNativeMissionImportLeaseCurrent(ImportedActor, Lease) || State.Get() != Held.Get() ||
        !Held || Held->ConstructorClock.Get() != Clock.Get() || Held->LeaseSerial != Lease.Serial)
    { OutError = TEXT("The imported AI constructor clock does not belong to the current source/import/World lease."); return false; }
    if (!Clock->bKnown || !Held->bConstructorClockContinuityIntact || !FMath::IsFinite(Clock->Seconds) ||
        static_cast<double>(Clock->Seconds) < -2147483648.0 || static_cast<double>(Clock->Seconds) >= 2147483648.0)
    { OutError = TEXT("The pre-reset imported AI constructor seconds were not observed in a continuous native clock domain."); return false; }
    OutSeconds = static_cast<int32>(Clock->Seconds);
    OutError.Reset();
    return true;
}

void URedFactionNativeMissionGlobalsSubsystem::HandleWorldPostActorTick(
    UWorld* TickWorld, const ELevelTick TickType, const float DeltaSeconds)
{
    using namespace RedFactionOriginalFacing;
    (void)TickType; (void)DeltaSeconds;
    const auto Held = State;
    auto* Instance = GetGameInstance();
    if (!Held || Held->bRetired || !IsValid(TickWorld) || TickWorld->bIsTearingDown || !Instance ||
        TickWorld->GetGameInstance() != Instance || Instance->GetWorld() != TickWorld || State.Get() != Held.Get()) return;
    for (auto It = Held->PhysicalPhases.CreateIterator(); It; ++It)
        if (!It.Key().IsValid()) It.RemoveCurrent();
    auto& Slot = Held->PhysicalPhases.FindOrAdd(TWeakObjectPtr<UWorld>(TickWorld));
    if (!Slot) Slot = MakeShared<FState::FPhysicalPhase>();
    const auto Phase = Slot;
    // Ingress invalidates every old observation, including bodies that an
    // unavailable roster query will never visit. Never wrap this domain.
    if (Phase->bExhausted) return;
    const uint64 PreviousPhysicalAttempt = Phase->Attempt ? Phase->Attempt : Held->InitialPhysicalAttempt;
    const uint64 Attempt = RedFactionNativeMissionGlobalsPrivate::NextFacingObservationToken();
    if (!Attempt) { Phase->bExhausted = true; return; }
    Phase->Attempt = Attempt;
    // A recursive ingress invalidates the older frame but runs no second batch.
    if (Phase->bActive) return;
    Phase->bActive = true;
    ON_SCOPE_EXIT { Phase->bActive = false; };
    const auto Level = Held->Level;
    const uint64 Lease = Held->LeaseSerial;
    const auto Current = [&]()
    {
        return State.Get() == Held.Get() && !Held->bRetired && Held->Level == Level && Held->LeaseSerial == Lease &&
            Phase->bActive && Phase->Attempt == Attempt && !Phase->bExhausted && IsValid(TickWorld) &&
            !TickWorld->bIsTearingDown && TickWorld->GetGameInstance() == Instance &&
            Instance->GetWorld() == TickWorld && Level.IsValid() && Level->GetWorld() == TickWorld;
    };
    if (!Current() || !Held->IsCurrent(Level.Get()) || !Current()) return;
    auto* Registry = URedFactionBurnWorldSubsystem::Find(Level.Get());
    FRedFactionNativeEntityRosterLease Roster;
    uint64 Key = 0;
    if (!Registry || Registry->CaptureNativeEntityRoster(Level.Get(), Roster, Key, Phase->Diagnostic) !=
        ERedFactionNativeEntityRosterStatus::Ready || !Current()) return;
    TArray<TSharedPtr<RedFactionOriginalFacing::FState>> Cells;
    TMap<uint64, TWeakObjectPtr<ARedFactionBrowserCharacter>> Actors;
    TSet<uint64> Visited;
    while (Key)
    {
        if (Visited.Contains(Key)) { Phase->Diagnostic = TEXT("Native physical entity roster contains a cycle."); return; }
        Visited.Add(Key);
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        if (Registry->ResolveNativeEntity(Roster, Key, Actor, Phase->Diagnostic) !=
            ERedFactionNativeEntityRosterStatus::Ready || !Current() || !Actor.IsValid()) return;
        TSharedPtr<RedFactionOriginalFacing::FState> Cell;
        if (Actor->CaptureDecodedOriginalAIFacingCell(Cell, Phase->Diagnostic) != EStatus::Ready ||
            !Cell || !Current() || !Registry->IsCommonBodyIdentityCurrent(Actor.Get(), Key) || Cell->Identity != Key) return;
        if (!Actor->CanBeginDecodedOriginalAIFacingFrame(*Cell, PreviousPhysicalAttempt, Phase->Diagnostic) || !Current()) return;
        Cells.Add(Cell); Actors.Add(Key, Actor);
        uint64 Next = 0;
        if (Registry->GetNativeEntityNext(Roster, Key, Next, Phase->Diagnostic) !=
            ERedFactionNativeEntityRosterStatus::Ready || !Current()) return;
        Key = Next;
    }
    // The entity ring is required but does not establish the broader native
    // all-physical-object/pair registry. That absence is an explicit frontier.
    struct FBackend final : IBackend
    {
        TFunction<bool()> IsCurrent;
        TMap<uint64, TWeakObjectPtr<ARedFactionBrowserCharacter>> Actors;
        TMap<uint64, TSharedPtr<RedFactionOriginalFacing::FState>> PositionCells;
        virtual EStatus CheckBody(const RedFactionOriginalFacing::FState& Cell, FString& Error) override
        {
            const auto* Found = Actors.Find(Cell.Identity);
            const auto Actor = Found ? *Found : TWeakObjectPtr<ARedFactionBrowserCharacter>();
            if (!IsCurrent() || !Actor.IsValid()) return EStatus::OwnerChanged;
            const auto Result = Actor->CheckDecodedOriginalAIFacingCell(Cell, Error);
            return IsCurrent() ? Result : EStatus::OwnerChanged;
        }
        virtual EStatus CaptureFrameInputs(const RedFactionOriginalFacing::FState& Cell, FFrameInputs& Out, FString& Error) override
        {
            const auto Before = CheckBody(Cell, Error);
            if (Before != EStatus::Ready) return Before;
            const auto Actor = Actors.FindChecked(Cell.Identity);
            const auto Result = Actor->CaptureDecodedOriginalAIFacingFrameInputs(Out, Error);
            FString CheckError;
            const auto After = CheckBody(Cell, CheckError);
            if (After != EStatus::Ready) { Error = CheckError; return After; }
            if (Result != EStatus::Ready) return Result;
            //4B8C20 receives a prebuilt active physical worklist. The entity
            //ring alone cannot admit this body (or prove absent non-entities).
            //Stop before FrameReset rather than altering an inactive body.
            Error = TEXT("Native active physical worklist admission is not ported.");
            return EStatus::Unsupported;
        }
        static FEffectResult Missing(const TCHAR* Error)
        { FEffectResult R; R.Status = EStatus::Unsupported; R.Diagnostic = Error; return R; }
        virtual FEffectResult PrepareSpringForces(const FBodySnapshot& Body, FMutation& Out) override
        {
            const auto* Found=Actors.Find(Body.Identity);
            const auto Actor=Found ? *Found : TWeakObjectPtr<ARedFactionBrowserCharacter>();
            if (!IsCurrent() || !Actor.IsValid()) {Out={};FEffectResult R;R.Status=EStatus::OwnerChanged;return R;}
            FMutation Pending;
            const auto Result=Actor->PrepareDecodedOriginalAISpringForces(Body,Pending);
            if (!IsCurrent() || !Actor.IsValid()) {Out={};FEffectResult R;R.Status=EStatus::OwnerChanged;return R;}
            Out=MoveTemp(Pending);return Result;
        }
        virtual FEffectResult SolvePairs(TConstArrayView<FBodySnapshot>, TArray<FMutation>&) override
        { return Missing(TEXT("The native all-physical-object association/pair registry is not ported.")); }
        virtual EStatus SweepWorld(const FBodySnapshot& Body, FContact& Out, FString& Error) override
        {
            const auto* Found = Actors.Find(Body.Identity);
            const auto Actor = Found ? *Found : TWeakObjectPtr<ARedFactionBrowserCharacter>();
            if (!IsCurrent() || !Actor.IsValid()) return EStatus::OwnerChanged;
            FContact Pending;
            const auto Status = Actor->SweepDecodedOriginalAIWorldContacts(Body, Pending, Error);
            if (!IsCurrent() || !Actor.IsValid()) return EStatus::OwnerChanged;
            Out = Pending;
            return Status;
        }
        virtual FEffectResult DispatchContact(const FBodySnapshot& Body) override
        {
            const auto* Found=Actors.Find(Body.Identity);
            const auto Actor=Found ? *Found : TWeakObjectPtr<ARedFactionBrowserCharacter>();
            if (!IsCurrent() || !Actor.IsValid()) {FEffectResult R;R.Status=EStatus::OwnerChanged;return R;}
            const auto Result=Actor->DispatchDecodedOriginalAIContact(Body);
            if (!IsCurrent() || !Actor.IsValid()) {FEffectResult R;R.Status=EStatus::OwnerChanged;return R;}
            return Result;
        }
        virtual FEffectResult ApplyContactResponse(const FBodySnapshot& Body, FMutation& Out) override
        {
            const auto* Found=Actors.Find(Body.Identity);
            const auto Actor=Found ? *Found : TWeakObjectPtr<ARedFactionBrowserCharacter>();
            if (!IsCurrent() || !Actor.IsValid()) {Out={};FEffectResult R;R.Status=EStatus::OwnerChanged;return R;}
            FMutation Pending;
            const auto Result=Actor->ApplyDecodedOriginalAIContactResponse(Body,Pending);
            if (!IsCurrent() || !Actor.IsValid()) {Out={};FEffectResult R;R.Status=EStatus::OwnerChanged;return R;}
            Out=MoveTemp(Pending);return Result;
        }
        virtual FEffectResult ApplyCatastrophicSpeedDamage(const FBodySnapshot&) override
        { return Missing(TEXT("The native catastrophic-speed damage dispatcher is not ported.")); }
        virtual FEffectResult PublishPosition(const FBodySnapshot& Body) override
        {
            const auto* Found = Actors.Find(Body.Identity);
            const auto Actor = Found ? *Found : TWeakObjectPtr<ARedFactionBrowserCharacter>();
            const auto* FoundCell = PositionCells.Find(Body.Identity);
            const auto Cell = FoundCell ? *FoundCell : TSharedPtr<RedFactionOriginalFacing::FState>();
            return PublishCommonPositionToHost(Actor.Get(), Cell, Body, IsCurrent);
        }
    } Backend;
    Backend.IsCurrent = Current; Backend.Actors = Actors;
    for (const auto& Cell : Cells) Backend.PositionCells.Add(Cell->Identity, Cell);
    Phase->Batch = MakeShared<FBatch>();
    const auto Result = Phase->Batch->Begin(Cells, Backend);
    Phase->Diagnostic = Result.Diagnostic;
    if (Result.bCompleted && Current())
    {
        for (const auto& Cell : Cells)
        {
            const auto Actor = Actors.FindChecked(Cell->Identity);
            if (!Actor.IsValid() || !Actor->AcknowledgeDecodedOriginalAIFacingFrame(*Cell, Attempt) || !Current()) break;
        }
    }
    // A host frame cannot wait across changing scene/contact inputs without a
    // historical scene snapshot. Retire a missing frame rather than replay its
    // partial prefix against a later World. The phase receipt stays unresolved.
    Phase->Batch->Retire(); Phase->Batch.Reset();
}

void URedFactionNativeMissionGlobalsSubsystem::HandleWorldPreActorTick(
    UWorld* TickWorld, const ELevelTick TickType, const float DeltaSeconds)
{
    const auto Held = State;
    // 663E90/663E94 are process clocks, independent of the imported mission's
    // resettable float6FC428 clock below. One GI represents one RF process.
    // UE supplies the effective binary32 delta here; this does not reproduce
    // native56CFB0 QPC sampling/clamping or its independent18092F4 pause depth.
    // In particular, TickType is not evidence of that native pause counter.
    auto* Instance = GetGameInstance();
    if (IsValid(TickWorld) && Instance && TickWorld->GetGameInstance() == Instance &&
        Instance->GetWorld() == TickWorld && !TickWorld->bIsTearingDown)
    {
        const auto CapturePauseInputs = [this, TickWorld](int32& OutGamePauseDepth, int32& OutFramePauseDepth)
        {
            // The clock invokes this after its World/GI accessor calls. Those
            // can replace a mission binding; native55EE80 reads CURRENT pause
            // state at the counter step, rather than the old AI-clock owner.
            const auto PauseState = State;
            const auto PauseLevel = PauseState ? PauseState->Level : TWeakObjectPtr<ARedFactionImportedLevelActor>();
            const auto PauseWorld = PauseState ? PauseState->LeaseWorld : TWeakObjectPtr<UWorld>();
            const uint64 PauseLease = PauseState ? PauseState->LeaseSerial : 0;
            const bool bRetired = PauseState && PauseState->bRetired;
            const bool bUseLevelPause = PauseState && !bRetired &&
                PauseWorld.Get() == TickWorld && PauseLevel.IsValid();
            const bool bWorldPaused = TickWorld->IsPaused();
            const bool bLevelPaused = bUseLevelPause && PauseLevel->IsImportedWorldPaused();
            if (State.Get() != PauseState.Get() || !IsValid(TickWorld) || TickWorld->bIsTearingDown ||
                TickWorld->IsPaused() != bWorldPaused ||
                (PauseState && (PauseState->Level != PauseLevel || PauseState->LeaseWorld != PauseWorld ||
                    PauseState->LeaseSerial != PauseLease || PauseState->bRetired != bRetired)) ||
                (bUseLevelPause && (!PauseLevel.IsValid() || PauseLevel->IsImportedWorldPaused() != bLevelPaused))) return false;
            OutGamePauseDepth = bWorldPaused || bLevelPaused ? 1 : 0;
            // Native18092F4 has no recovered UE input mapping in this adapter.
            OutFramePauseDepth = 0;
            return true;
        };
        if (auto* Clock = Instance->GetSubsystem<URedFactionNativeEmitterClockSubsystem>())
        {
            FString ClockError;
            if (!Clock->AdvanceHostFrame(TickWorld, GFrameCounter, DeltaSeconds,
                    0, 0, ClockError, CapturePauseInputs))
            {
                const auto DiagnosticOwner = State;
                if (DiagnosticOwner && DiagnosticOwner->LastEmitterClockDiagnostic != ClockError)
                {
                    DiagnosticOwner->LastEmitterClockDiagnostic = ClockError;
                    UE_LOG(LogRedFactionNativeMissionGlobals, Warning,
                        TEXT("Native emitter clock frame unavailable: %s"), *ClockError);
                }
            }
            else if (State) State->LastEmitterClockDiagnostic.Reset();
        }
    }
    if (!Held || !Held->bNativeAISecondsKnown || TickType != LEVELTICK_All ||
        !IsValid(TickWorld) || Held->NativeAIClockWorld.Get() != TickWorld) return;
    TGuardValue<bool> TickScope(Held->bNativeAIClockTickInProgress, true);
    auto* BoundLevel = Held->Level.Get();
    const uint64 Lease = Held->LeaseSerial;
    const uint64 Revision = Held->NativeAIClockRevision;
    const auto Current = [&]()
    {
        const bool Ready = State.Get() == Held.Get() && Held->LeaseSerial == Lease &&
            Held->NativeAIClockRevision == Revision && Held->bNativeAISecondsKnown &&
            Held->LeaseWorld.Get() == TickWorld && Held->Level.Get() == BoundLevel &&
            IsValid(BoundLevel) && BoundLevel->HasAuthority() && BoundLevel->GetNetMode() != NM_Client &&
            Held->IsCurrent(BoundLevel);
        return Ready && State.Get() == Held.Get() && Held->LeaseSerial == Lease &&
            Held->NativeAIClockRevision == Revision && Held->bNativeAISecondsKnown &&
            Held->LeaseWorld.Get() == TickWorld && Held->Level.Get() == BoundLevel;
    };
    const auto InvalidateContinuity = [&]()
    {
        // A query callback can publish a newer import. Retire only this exact
        // raw-clock revision, never that newer owner's reset clock.
        if (State.Get() == Held.Get() && Held->NativeAIClockRevision == Revision &&
            Held->bNativeAISecondsKnown && Held->NativeAIClockWorld.Get() == TickWorld)
        {
            Held->bNativeAISecondsKnown = false;
            if (!Held->bPublished) Held->bConstructorClockContinuityIntact = false;
            ++Held->NativeAIClockRevision;
        }
    };
    if (!Current()) { InvalidateContinuity(); return; }
    const bool bPaused = TickWorld->IsPaused() || BoundLevel->IsImportedWorldPaused();
    if (!Current()) { InvalidateContinuity(); return; }
    if (bPaused) return;
    const float Next = static_cast<float>(static_cast<double>(Held->NativeAISeconds) + static_cast<double>(DeltaSeconds));
    if (!FMath::IsFinite(DeltaSeconds) || !FMath::IsFinite(Next))
    {
        Held->bNativeAISecondsKnown = false;
        ++Held->NativeAIClockRevision;
        return;
    }
    // UE's pre-actor delegate supplies its clamped/dilated delta. This is the
    // explicit host phase/time adapter; each sum retains RF's float store.
    Held->NativeAISeconds = Next;
    ++Held->NativeAIClockRevision;
}
