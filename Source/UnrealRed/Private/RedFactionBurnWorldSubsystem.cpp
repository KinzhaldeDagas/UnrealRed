#include "RedFactionBurnWorldSubsystem.h"

#include "RedFactionBrowserCharacter.h"
#include "RedFactionCorpseActor.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "Engine/GameInstance.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionNativeDeadline.h"
#include "RedFactionNativeEmitterClockSubsystem.h"
#include "RedFactionNativeEmitterPool.h"
#include "RedFactionNativeEmitterPoolSubsystem.h"
#include "RedFactionNativeMissionImportLease.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Sound/SoundWaveProcedural.h"
#include "Stats/Stats.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionBurn, Log, All);

namespace RedFactionNativeEntityRosterPrivate
{
    uint64 AllocateLifetime()
    {
        //World subsystem reinitialization must not rebind old CommonID values.
        static uint64 NextLifetime = 1;
        const uint64 Result = NextLifetime++;
        if (NextLifetime == 0) ++NextLifetime;
        return Result;
    }
}


// Immutable host continuation provenance, not RF emitter-pool state. The
// original import source is retained before any resource or geometry callback.
struct FRedFactionBurnInitializationContext
{
    FRedFactionBurnBodyId BodyId = 0;
    int64 AuthoredUid = 0;
    TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<UGameInstance> Instance;
    TSharedPtr<const FRedFactionNativeMissionImportLease> ImportLease;
    FTransform LevelFrame = FTransform::Identity;
    int64 Generation = 0;
    uint64 Epoch = 0;
    bool bClientPresentation = false;
    bool bCorpseLifetime = false;
    //The first available sample is captured before model/definition work;
    //once known, all initialization frontiers retain this original time.
    mutable FRedFactionNativeEmitterClockSample InitializationClock;
    mutable bool bInitializationClockKnown = false;
    // The authority factory owner is acquired once for this original cohort.
    // Client presentation copies leave this empty and never reserve a slot.
    mutable TSharedPtr<FRedFactionNativeEmitterPool> EmitterPool;
};

bool FRedFactionBurnEmitterPresentation::operator==(const FRedFactionBurnEmitterPresentation& B) const
{
    return MinimumRadius == B.MinimumRadius && MaximumRadius == B.MaximumRadius &&
        MinimumVelocity == B.MinimumVelocity && MaximumVelocity == B.MaximumVelocity &&
        MinimumDelay == B.MinimumDelay && MaximumDelay == B.MaximumDelay &&
        StartAlpha == B.StartAlpha && bEnabled == B.bEnabled;
}

bool FRedFactionBurnPresentationRecord::operator==(const FRedFactionBurnPresentationRecord& B) const
{
    return Slot == B.Slot && Serial == B.Serial && Body == B.Body && LevelActor == B.LevelActor &&
        LevelGeneration == B.LevelGeneration && bFading == B.bFading && FadeAge == B.FadeAge &&
        VoiceGain == B.VoiceGain && Bones == B.Bones && Emitters == B.Emitters;
}

// Native common-object handles, evaluated primary model poses and room caches
// are represented by stable body lifetimes and the existing imported actors.
// This is a UE ownership/pose/network adapter, not RF's object or wire layout.
struct URedFactionBurnWorldSubsystem::FImpl final : IRedFactionBurnBackend
{
    struct FBody
    {
        FRedFactionBurnBodyId Id = 0;
        int64 AuthoredUid = 0;
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
        int64 Generation = 0;
        uint64 Epoch = 0;
        uint64 RoomFrame = MAX_uint64;
        FVector3f CachedRoomPointRF = FVector3f::ZeroVector;
        int32 Room = INDEX_NONE;
        bool bRoomKnown = false;
        bool bCachedRoomPointKnown = false;
        uint64 RoomRevision = 0;
        TWeakObjectPtr<URedFactionInstallSubsystem> RoomInstall;
        uint64 RoomSourceGeneration = 0;
        FString RoomDiagnostic;
        float OriginalAILateralOffset = 0.0f;
        bool bOriginalAIInitialized = false;
        bool bCorpseLifetime = false;
        //Same common ID owns this explicit entity-list view. Common allocation
        //order is not the42EE37 append order. Pending requests drain in order.
        FRedFactionBurnBodyId EntityNext = 0, EntityPrevious = 0;
        bool bEntityAppendRequested = false, bEntityCompletionRequested = false;
        bool bEntityLinked = false;
    };
    struct FParentRoomContext
    {
        FBody State;
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<URedFactionInstallSubsystem> Install;
        uint64 SourceGeneration = 0;
        FTransform LevelFrame = FTransform::Identity;
        uint64 RequestFrame = 0;
    };
    struct FVisual
    {
        uint64 Serial = 0;
        TWeakObjectPtr<ARedFactionWeaponParticleFxActor> Actor;
    };
    struct FVoice
    {
        TWeakObjectPtr<UAudioComponent> Component;
        TWeakObjectPtr<USoundWaveProcedural> Stream;
        float BaseVolume = 1.0f;
    };
    struct FClientControl : FRedFactionBurnRecord
    {
        // Network reconstruction is an inline presentation adapter, separate
        // from the four authority pool handles in the base metadata.
        FRedFactionWeaponParticleEmitterState Emitters[4];
    };
    struct FClientSlot
    {
        FClientControl Control;
        FRedFactionBurnPresentationRecord Payload;
        FRedFactionBurnPresentationRecord InitializationPayload;
        uint64 Epoch = 0;
        bool bPresentationAttempted = false;
        bool bVoiceAttempted = false;
        bool bInitializing = false;
        bool bReady = false;
    };

    explicit FImpl(URedFactionBurnWorldSubsystem& InOwner) : Owner(InOwner)
    {
        // RF's global RNG and particle-pool pressure are not yet represented.
        // Authority timing/damage must not depend on optional GPU/audio success.
        NativeEntityRosterIdentity = RedFactionNativeEntityRosterPrivate::AllocateLifetime();
        Random.Initialize(InOwner.GetUniqueID());
        ClientRandom.Initialize(InOwner.GetUniqueID() ^ 0x1b347);
    }
    URedFactionBurnWorldSubsystem& Owner;
    FRedFactionBurnRuntime Runtime;
    TArray<FBody> Bodies; // Common allocation order, not native entity-list order.
    uint64 NativeEntityRosterIdentity = 0;
    FRedFactionBurnBodyId NativeEntityHead = 0, NativeEntityTail = 0;
    TArray<FRedFactionBurnBodyId> NativeEntityAppendRequests;
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> PendingBodies;
    TMap<TWeakObjectPtr<ARedFactionBrowserCharacter>, FRedFactionBurnBodyId> BodyIds;
    FRedFactionBurnBodyId NextBodyId = 1;
    FVisual Visuals[FRedFactionBurnRuntime::Capacity];
    uint64 EmitterRequests[FRedFactionBurnRuntime::Capacity][4] = {};
    TArray<TWeakObjectPtr<ARedFactionWeaponParticleFxActor>> DetachedVisuals;
    TMap<int32, FVoice> Voices;
    int32 NextVoice = 0;
    FRandomStream Random;
    FRandomStream ClientRandom;
    TWeakObjectPtr<ARedFactionImportedLevelActor> ClockLevel;
    uint64 Frame = 0;
    uint8 OriginalAIBirthIndex = 0;
    bool bShuttingDown = false;
    TWeakObjectPtr<ARedFactionImportedLevelActor> ResettingLevel;
    int64 ClientRevisionFloor = 0;
    FRedFactionBurnPresentationState ClientState;
    FClientSlot ClientSlots[FRedFactionBurnRuntime::Capacity];
    uint64 ClientRequests[FRedFactionBurnRuntime::Capacity] = {};

    bool IsAuthority() const { return Owner.GetWorld() && Owner.GetWorld()->GetNetMode() != NM_Client; }
    void AssignOriginalAILateral(const FRedFactionBurnBodyId Key)
    {
        const auto* Found = Body(Key);
        if (!Found) return;
        const FBody Snapshot = *Found;
        auto* Character = Snapshot.Actor.Get();
        if (Snapshot.bOriginalAIInitialized || !IsValid(Character) ||
            Character->IsA<ARedFactionCorpseActor>()) return;
        FRedFactionBurnSubject Subject;
        if (!Character->GetDecodedBurnSubject(Subject) || !Subject.bIsEntity || !Subject.bHasModel) return;
        auto* B = Body(Key);
        if (!B || B->bOriginalAIInitialized || B->Actor != Snapshot.Actor || B->Level != Snapshot.Level ||
            B->Generation != Snapshot.Generation || B->Epoch != Snapshot.Epoch ||
            B->AuthoredUid != Snapshot.AuthoredUid || Id(Character) != Key) return;
        static constexpr float NativeOffsets[] = {-0.5f, 0.0f, 0.5f};
        B->OriginalAILateralOffset = NativeOffsets[OriginalAIBirthIndex];
        OriginalAIBirthIndex = (OriginalAIBirthIndex + 1) % 3;
        B->bOriginalAIInitialized = true;
    }
    FBody* Body(FRedFactionBurnBodyId Id)
    {
        return Id ? Bodies.FindByPredicate([Id](const FBody& B) { return B.Id == Id; }) : nullptr;
    }
    const FBody* Body(FRedFactionBurnBodyId Id) const
    {
        return Id ? Bodies.FindByPredicate([Id](const FBody& B) { return B.Id == Id; }) : nullptr;
    }
    FRedFactionBurnBodyId Id(const ARedFactionBrowserCharacter* Actor) const
    {
        const auto* Found = BodyIds.Find(const_cast<ARedFactionBrowserCharacter*>(Actor));
        return Found ? *Found : 0;
    }
    void DrainNativeEntityAppendRequests()
    {
        //Pure local publication: no Actor/World/source query while a body
        //pointer is held. Later ready requests never overtake a pending one.
        while (!NativeEntityAppendRequests.IsEmpty())
        {
            const auto Key = NativeEntityAppendRequests[0];
            auto* B = Body(Key);
            if (!B || !B->Actor.IsValid())
            { NativeEntityAppendRequests.RemoveAt(0, 1, EAllowShrinking::No); continue; }
            if (!B->bEntityCompletionRequested) break;
            if (!B->bEntityLinked)
            {
                B->EntityPrevious = NativeEntityTail; B->EntityNext = 0;
                if (auto* Previous = Body(NativeEntityTail)) Previous->EntityNext = Key;
                else NativeEntityHead = Key;
                NativeEntityTail = Key; B->bEntityLinked = true;
            }
            NativeEntityAppendRequests.RemoveAt(0, 1, EAllowShrinking::No);
        }
    }
    void UnlinkNativeEntity(const FRedFactionBurnBodyId Key)
    {
        auto* B = Body(Key);
        if (B && B->bEntityLinked)
        {
            if (auto* Previous = Body(B->EntityPrevious)) Previous->EntityNext = B->EntityNext;
            else NativeEntityHead = B->EntityNext;
            if (auto* Next = Body(B->EntityNext)) Next->EntityPrevious = B->EntityPrevious;
            else NativeEntityTail = B->EntityPrevious;
            B->EntityNext = B->EntityPrevious = 0; B->bEntityLinked = false;
        }
        if (B) { B->bEntityAppendRequested = false; B->bEntityCompletionRequested = false; }
        NativeEntityAppendRequests.Remove(Key);
    }
    ERedFactionNativeEntityRosterStatus CheckNativeEntityRosterLease(
        const FRedFactionNativeEntityRosterLease& Lease, FString& Error) const
    {
        using E = ERedFactionNativeEntityRosterStatus;
        if (bShuttingDown || Owner.Impl.Get() != this || Lease.Registry.Get() != &Owner ||
            !Lease.RegistryIdentity || Lease.RegistryIdentity != NativeEntityRosterIdentity ||
            !Lease.World.IsValid() || Lease.World->bIsTearingDown || !Lease.Level.IsValid())
        { Error = TEXT("The native entity-list lifetime was replaced."); return E::OwnerChanged; }
        const auto* Level = Lease.Level.Get();
        if (Level->GetImportedLevelGeneration() != Lease.Generation ||
            Level->GetImportedRuntimeGeometryPublicationEpoch() != Lease.Publication ||
            Level->CaptureNativeMissionImportLease().Get() != Lease.ImportLease.Get())
        { Error = TEXT("The native entity-list source/publication was replaced."); return E::OwnerChanged; }
        const UWorld* World = Owner.GetWorld();
        const UWorld* LevelWorld = Level->GetWorld();
        const bool SourceCurrent = Level->IsNativeMissionImportSourceCurrent();
        FString CoverageError;
        bool PermanentConstructionGap = false;
        const bool ConstructionReady = Level->IsImportedNativeEntityRosterConstructionReady(CoverageError, &PermanentConstructionGap);
        const bool Authority = World && World->GetNetMode() != NM_Client;
        if (Owner.Impl.Get() != this || bShuttingDown || NativeEntityRosterIdentity != Lease.RegistryIdentity ||
            Level->GetImportedLevelGeneration() != Lease.Generation ||
            Level->GetImportedRuntimeGeometryPublicationEpoch() != Lease.Publication ||
            Level->CaptureNativeMissionImportLease().Get() != Lease.ImportLease.Get())
        { Error = TEXT("The native entity-list source changed during validation."); return E::OwnerChanged; }
        if (!Lease.ImportLease || !Lease.Install.IsValid())
        { Error = TEXT("The native entity-list original import/install owner is unavailable."); return E::Unavailable; }
        if (reinterpret_cast<UPTRINT>(Lease.Install.Get()) != Lease.ImportLease->SourceIdentity.SubsystemIdentity ||
            Lease.Install->GetVirtualFileSourceGeneration() != Lease.ImportLease->SourceIdentity.Generation)
        { Error = TEXT("The native entity-list original install epoch is unavailable or retired."); return E::OwnerChanged; }
        if (!Authority || World != Lease.World.Get() || LevelWorld != World ||
            !Level->IsImportedRuntimeGeometryPublished() || !SourceCurrent)
        { Error = TEXT("The native entity-list source/world provider is unavailable."); return E::Unavailable; }
        if (!ConstructionReady)
        { Error = CoverageError.IsEmpty() ? TEXT("The imported native entity constructor coverage is unavailable.") : CoverageError;
          return PermanentConstructionGap ? E::Unsupported : E::Unavailable; }
        if (!NativeEntityAppendRequests.IsEmpty())
        { Error = TEXT("A represented entity constructor append phase is still pending."); return E::Unavailable; }
        //Register can retain a body before it has a CommonID. Omitting that
        //body would falsely turn an unavailable constructor into an empty
        //native list. Owned weak values survive callbacks/array reallocation.
        const auto PendingSnapshot = PendingBodies;
        for (const auto& Pending : PendingSnapshot)
        {
            const auto* Character = Pending.Get();
            if (!IsValid(Character) || Character->IsA<ARedFactionCorpseActor>()) continue;
            //An unresolved cohort is itself unavailable; a different live
            //cohort cannot establish this process-wide native list either.
            Error = TEXT("A live pending common-body registration has no represented entity-list publication.");
            return E::Unavailable;
        }
        const auto Snapshot = Bodies;
        for (const auto& B : Snapshot)
        {
            if (!B.Actor.IsValid()) continue;
            //Dedicated type7 uses its separate native ring, even when a
            //retained corpse presentation belongs to an older level cohort.
            if (B.Actor->IsA<ARedFactionCorpseActor>()) continue;
            if (B.Level != Lease.Level)
            {
                Error = TEXT("Multiple live level cohorts have no represented single native entity list.");
                return E::Unavailable;
            }
            //41D2D0 appends dedicated type7 to681AF8, not entity681E90.
            //bCorpseLifetime also covers logical MP presentation and cannot
            //stand in for that proved dedicated native type.
            if (B.bCorpseLifetime || B.Actor->IsMultiplayerCorpse())
            { Error = TEXT("Native type7 entity-list membership is not yet represented."); return E::Unavailable; }
            if (!B.bEntityAppendRequested || !B.bEntityCompletionRequested || !B.bEntityLinked)
            { Error = TEXT("A live common body's native entity-list publication is unknown."); return E::Unavailable; }
        }
        Error.Reset(); return E::Ready;
    }
    bool HasCurrentCommonIdentity(const ARedFactionBrowserCharacter* Character,
        const ARedFactionImportedLevelActor* Level) const
    {
        const int64 Uid = Character->GetOriginalAISourceEntityUid();
        // Standalone imported entities have a real retained common-object
        // table. A held UE death/visual actor must not revive a retired handle.
        return Owner.GetWorld()->GetNetMode() != NM_Standalone || Uid == 0 ||
            Character->IsMultiplayerCorpse() || Level->ResolveRuntimeCharacterForImportedEntity(Uid) == Character;
    }
    ARedFactionBrowserCharacter* Actor(FRedFactionBurnBodyId BodyId) const
    {
        FBody Snapshot;
        {
            const FBody* Found = Body(BodyId);
            if (!Found) return nullptr;
            Snapshot = *Found;
        }
        auto* Character = Snapshot.Actor.Get();
        const auto* Level = Snapshot.Level.Get();
        if (!IsValid(Character) || !IsValid(Level)) return nullptr;
        const bool bPublished = Level->IsImportedRuntimeGeometryPublished();
        const bool bRegistered = HasCurrentCommonIdentity(Character, Level);
        const UWorld* World = Owner.GetWorld();
        const UWorld* ActorWorld = Character->GetWorld();
        const UWorld* LevelWorld = Level->GetWorld();
        const UWorld* FinalActorWorld = Character->GetWorld();
        const UWorld* FinalWorld = Owner.GetWorld();
        const FBody* Current = Body(BodyId); //No retained array element spans a callback.
        return Current && IsValid(Character) && !Character->IsActorBeingDestroyed() &&
            IsValid(Level) && !Level->IsActorBeingDestroyed() &&
            Current->Actor.Get() == Character && Current->Level.Get() == Level &&
            Current->AuthoredUid == Snapshot.AuthoredUid && Character->GetOriginalAISourceEntityUid() == Snapshot.AuthoredUid &&
            Current->Generation == Snapshot.Generation && Current->Epoch == Snapshot.Epoch && Id(Character) == BodyId &&
            World && ActorWorld == World && LevelWorld == World && FinalActorWorld == World && FinalWorld == World &&
            bPublished && bRegistered &&
            Level->GetImportedLevelGeneration() == Snapshot.Generation &&
            Level->GetImportedRuntimeGeometryPublicationEpoch() == Snapshot.Epoch ? Character : nullptr;
    }
    FRedFactionBurnBodyId Register(ARedFactionBrowserCharacter* Character)
    {
        if (bShuttingDown || !IsValid(Character)) return 0;
        auto* Level = Character->GetDecodedBurnLevelActor();
        if (ResettingLevel.IsValid() && Level == ResettingLevel.Get()) return 0;
        //Keep missing geometry/UID/source admission visible to the same
        //registry until this exact body can acquire a real CommonID.
        PendingBodies.AddUnique(Character);
        if (!IsValid(Level) || !Level->IsImportedRuntimeGeometryPublished())
        {
            // Authored actors finish model initialization during ImportNow,
            // before the geometry publication barrier opens.
            PendingBodies.AddUnique(Character);
            return 0;
        }
        const FRedFactionBurnBodyId Existing = Id(Character);
        if (Existing && Actor(Existing))
        {
            PendingBodies.Remove(Character);
            AssignOriginalAILateral(Existing);
            return Existing;
        }
        if (Existing)
        {
            Retire(Character, true);
            if (!bShuttingDown && IsValid(Character)) PendingBodies.AddUnique(Character);
            // Release/audio callbacks may have installed a fresh lifetime.
            // Reuse it instead of hiding its active record behind a second ID.
            const auto Replacement = Id(Character);
            if (Replacement)
            {
                if (!Actor(Replacement)) return 0;
                PendingBodies.Remove(Character); return Replacement;
            }
            if (bShuttingDown || !IsValid(Character)) return 0;
            Level = Character->GetDecodedBurnLevelActor();
            if (!IsValid(Level) || !Level->IsImportedRuntimeGeometryPublished() || ResettingLevel == Level) return 0;
        }
        if (!HasCurrentCommonIdentity(Character, Level)) return 0;
        FBody& B = Bodies.AddDefaulted_GetRef();
        B.Id = NextBodyId++;
        B.AuthoredUid = Character->GetOriginalAISourceEntityUid();
        B.Actor = Character; B.Level = Level;
        B.Generation = Level->GetImportedLevelGeneration();
        B.Epoch = Level->GetImportedRuntimeGeometryPublicationEpoch();
        B.bCorpseLifetime = Character->IsA<ARedFactionCorpseActor>() || Character->IsMultiplayerCorpse();
        const auto NewIdentity = B.Id;
        BodyIds.Add(Character, NewIdentity);
        PendingBodies.Remove(Character);
        // Identity registration is not complete entity/physical construction.
        // Seed the class COMMON flag as soon as its actual birth is available;
        // a resource/owner outage remains pending and is retried by publication.
        FString ProtectionError;
        if (!B.bCorpseLifetime && !Character->RefreshDecodedClassDamageProtection(false, ProtectionError))
            UE_LOG(LogRedFactionBurn, Verbose, TEXT("Native class protection pending: %s"), *ProtectionError);
        if (bShuttingDown || !IsValid(Character) || Id(Character) != NewIdentity) return 0;
        AssignOriginalAILateral(NewIdentity);
        if (!ClockLevel.IsValid()) ClockLevel = Level;
        return Id(Character) == NewIdentity ? NewIdentity : 0;
    }
    void Retire(ARedFactionBrowserCharacter* Character, bool bIdentity)
    {
        if (bIdentity) PendingBodies.Remove(Character);
        const auto BodyId = Id(Character);
        if (!BodyId) return;
        if (bIdentity)
        {
            UnlinkNativeEntity(BodyId);
            if (FBody* B = Body(BodyId)) B->Actor.Reset();
            BodyIds.Remove(Character);
            DrainNativeEntityAppendRequests();
        }
        Runtime.Remove(BodyId, *this);
    }
    virtual bool Resolve(FRedFactionBurnBodyId BodyId, FRedFactionBurnSubject& Subject) override
    {
        auto* Character = Actor(BodyId);
        return Character && Character->GetDecodedBurnSubject(Subject);
    }
    bool IsParentRoomTupleCurrent(const FParentRoomContext& Context) const
    {
        const FBody* Current = Body(Context.State.Id);
        const auto* Character = Context.State.Actor.Get();
        const auto* Level = Context.State.Level.Get();
        return Current && !bShuttingDown && Context.World.IsValid() && !Context.World->bIsTearingDown &&
            Context.Install.IsValid() && Context.Install->GetVirtualFileSourceGeneration() == Context.SourceGeneration &&
            IsValid(Character) && !Character->IsActorBeingDestroyed() && IsValid(Level) && !Level->IsActorBeingDestroyed() &&
            Frame == Context.RequestFrame && Id(Character) == Context.State.Id &&
            Current->Actor.Get() == Character && Current->Level.Get() == Level &&
            Current->AuthoredUid == Context.State.AuthoredUid && Character->GetOriginalAISourceEntityUid() == Context.State.AuthoredUid &&
            Current->Generation == Context.State.Generation && Current->Epoch == Context.State.Epoch &&
            Current->RoomRevision == Context.State.RoomRevision &&
            Level->GetImportedLevelGeneration() == Context.State.Generation &&
            Level->GetImportedRuntimeGeometryPublicationEpoch() == Context.State.Epoch &&
            Level->GetActorTransform().Equals(Context.LevelFrame, 0.0);
    }
    bool IsParentRoomContextCurrent(const FParentRoomContext& Context) const
    {
        auto* Character = Context.State.Actor.Get();
        auto* Level = Context.State.Level.Get();
        if (!IsValid(Character) || !IsValid(Level)) return false;
        const UWorld* World = Owner.GetWorld();
        const UWorld* ActorWorld = Character->GetWorld();
        const UWorld* LevelWorld = Level->GetWorld();
        const auto* ActorLevel = Character->GetDecodedBurnLevelActor();
        const bool bPublished = Level->IsImportedRuntimeGeometryPublished();
        const bool bSourceCurrent = Level->IsNativeMissionImportSourceCurrent();
        const bool bRegistered = World && (World->GetNetMode() != NM_Standalone || Context.State.AuthoredUid == 0 ||
            Character->IsMultiplayerCorpse() || Level->ResolveRuntimeCharacterForImportedEntity(Context.State.AuthoredUid) == Character);
        const UWorld* FinalActorWorld = Character->GetWorld();
        const UWorld* FinalWorld = Owner.GetWorld();
        return World == Context.World.Get() && ActorWorld == World && LevelWorld == World &&
            FinalActorWorld == World && FinalWorld == World && ActorLevel == Level && bPublished && bSourceCurrent && bRegistered &&
            IsParentRoomTupleCurrent(Context);
    }
    bool CaptureParentRoomContext(FRedFactionBurnBodyId BodyId, FParentRoomContext& OutContext, FString& Error) const
    {
        //Copy before any UObject/context query: callbacks can reallocate Bodies.
        FParentRoomContext Candidate;
        {
            const FBody* Found = Body(BodyId);
            if (!Found) { Error = TEXT("The burn parent common lifetime is unavailable."); return false; }
            Candidate.State = *Found;
        }
        Candidate.RequestFrame = Frame;
        //A failed capture still supplies only a diagnostic identity tuple;
        //the false result conveys no available room/provider.
        OutContext.State = Candidate.State;
        OutContext.RequestFrame = Candidate.RequestFrame;
        Candidate.World = Owner.GetWorld();
        const auto* Level = Candidate.State.Level.Get();
        if (!Candidate.World.IsValid() || !IsValid(Level))
        { Error = TEXT("The burn parent World/Level context is unavailable."); return false; }
        const auto* Instance = Candidate.World->GetGameInstance();
        Candidate.Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
        if (!Candidate.Install.IsValid())
        { Error = TEXT("The burn parent room source provider is unavailable."); return false; }
        Candidate.SourceGeneration = Candidate.Install->GetVirtualFileSourceGeneration();
        Candidate.LevelFrame = Level->GetActorTransform();
        if (Candidate.State.bRoomKnown &&
            (Candidate.State.RoomInstall.Get() != Candidate.Install.Get() ||
             Candidate.State.RoomSourceGeneration != Candidate.SourceGeneration))
        { Error = TEXT("The retained burn parent room belongs to an unavailable source epoch."); return false; }
        if (!IsParentRoomContextCurrent(Candidate))
        { Error = TEXT("The burn parent common/source context changed during capture."); return false; }
        OutContext = MoveTemp(Candidate);
        Error.Reset();
        return true;
    }
    bool TryParentRoom(FParentRoomContext& Context, const FRedFactionBurnSubject& Subject,
        int32& OutRoom, FString& Error)
    {
        if (!IsParentRoomContextCurrent(Context))
        { Error = TEXT("The burn parent room receiver is unavailable."); return false; }
        if (Context.State.bRoomKnown && Context.State.bCachedRoomPointKnown && Context.State.RoomFrame == Context.RequestFrame)
        { OutRoom = Context.State.Room; Error.Reset(); return true; }
        const FVector Local = Context.LevelFrame.InverseTransformPosition(Subject.CommonPosition) / 100.0;
        const FVector3f Point(static_cast<float>(Local.X), static_cast<float>(Local.Z), static_cast<float>(-Local.Y));
        if (Context.State.bRoomKnown && !Context.State.bCachedRoomPointKnown)
        { Error = TEXT("The retained burn parent room has no known cached RF point."); return false; }
        bool bQuery = !Context.State.bRoomKnown || Context.State.Room == INDEX_NONE;
        if (!bQuery)
        {
            //5598C0 stores each component subtraction to float before40D1C0
            //returns its extended squared value. Do not underflow a tiny
            //positive comparison by storing that final sum back to float.
            const float X = static_cast<float>(double(Point.X) - Context.State.CachedRoomPointRF.X);
            const float Y = static_cast<float>(double(Point.Y) - Context.State.CachedRoomPointRF.Y);
            const float Z = static_cast<float>(double(Point.Z) - Context.State.CachedRoomPointRF.Z);
            const double Squared = double(X) * X + double(Y) * Y + double(Z) * Z;
            bQuery = Squared > 0.0; //Ordered: NaN, signed zero and zero do not query.
        }
        int32 NewRoom = INDEX_NONE;
        if (bQuery)
        {
            if (!FMath::IsFinite(Point.X) || !FMath::IsFinite(Point.Y) || !FMath::IsFinite(Point.Z))
            { Error = TEXT("The requested burn parent room point is outside the finite RF domain."); return false; }
            const auto* Level = Context.State.Level.Get();
            const bool bAvailable = Level->FindImportedGeometryRoom(Subject.CommonPosition, NewRoom);
            if (!IsParentRoomContextCurrent(Context))
            { Error = TEXT("The burn parent common/source changed during its point query."); return false; }
            if (!bAvailable)
            { Error = TEXT("The burn parent room point-query provider is unavailable."); return false; }
            if (NewRoom == INDEX_NONE && !Context.State.bRoomKnown)
            {
                Error = TEXT("A completed null room query cannot initialize an unknown burn parent cache.");
                return false;
            }
        }
        if (!IsParentRoomContextCurrent(Context))
        { Error = TEXT("The burn parent room receiver changed before commit."); return false; }
        FBody* Current = Body(Context.State.Id); //Pure reacquisition after callbacks.
        if (!Current || !IsParentRoomTupleCurrent(Context))
        { Error = TEXT("A newer burn parent room update superseded this query."); return false; }
        if (bQuery && NewRoom != INDEX_NONE)
        {
            Current->Room = NewRoom;
            Current->CachedRoomPointRF = Point;
            Current->bRoomKnown = true;
            Current->bCachedRoomPointKnown = true;
            Current->RoomInstall = Context.Install;
            Current->RoomSourceGeneration = Context.SourceGeneration;
        }
        //An available NULL leaves BOTH old room and old cached point intact.
        //This is still the preexisting host burn-request/frame coalescing,
        //not native common ctor/dirty/global late publication or ROOM352.
        Current->RoomFrame = Context.RequestFrame;
        if (++Current->RoomRevision == 0) ++Current->RoomRevision;
        Current->RoomDiagnostic.Reset();
        Context.State = *Current;
        OutRoom = Current->Room;
        Error.Reset();
        return true;
    }
    void ReportParentRoomUnavailable(const FParentRoomContext& Context, const FString& Error)
    {
        FBody* Current = Body(Context.State.Id);
        if (!Current || Current->Actor.Get() != Context.State.Actor.Get() ||
            Current->AuthoredUid != Context.State.AuthoredUid || Current->Generation != Context.State.Generation ||
            Current->Epoch != Context.State.Epoch || Current->RoomRevision != Context.State.RoomRevision ||
            Error.IsEmpty() || Current->RoomDiagnostic == Error) return;
        Current->RoomDiagnostic = Error;
        UE_LOG(LogRedFactionBurn, Warning, TEXT("Burn parent room unavailable for body %llu: %s"),
            static_cast<unsigned long long>(Context.State.Id), *Error);
    }
    bool IsInitializationIdentityCurrent(const FRedFactionBurnInitializationContext& Context) const
    {
        const auto* Character = Context.Actor.Get();
        const auto* Level = Context.Level.Get();
        if (bShuttingDown || !Context.World.IsValid() || Context.World->bIsTearingDown ||
            !IsValid(Character) || Character->IsActorBeingDestroyed() ||
            !IsValid(Level) || Level->IsActorBeingDestroyed() ||
            Character->GetOriginalAISourceEntityUid() != Context.AuthoredUid ||
            Level->GetImportedLevelGeneration() != Context.Generation ||
            Level->GetImportedRuntimeGeometryPublicationEpoch() != Context.Epoch ||
            Level->CaptureNativeMissionImportLease().Get() != Context.ImportLease.Get() ||
            !Level->GetActorTransform().Equals(Context.LevelFrame, 0.0)) return false;
        if (Context.bClientPresentation)
            return Character->IsMultiplayerCorpse() == Context.bCorpseLifetime;
        const FBody* Current = Body(Context.BodyId);
        return Current && Id(Character) == Context.BodyId && Current->Actor.Get() == Character &&
            Current->Level.Get() == Level && Current->AuthoredUid == Context.AuthoredUid &&
            Current->Generation == Context.Generation && Current->Epoch == Context.Epoch &&
            Current->bCorpseLifetime == Context.bCorpseLifetime;
    }
    ERedFactionEmitterInitializationStatus CheckInitializationLease(
        const TSharedPtr<const FRedFactionBurnInitializationContext>& Held, FString& Error) const
    {
        using EStatus = ERedFactionEmitterInitializationStatus;
        if (!Held || !IsInitializationIdentityCurrent(*Held))
        { Error = TEXT("The original burn initialization lifetime was replaced."); return EStatus::OwnerChanged; }
        auto* Character = Held->Actor.Get();
        auto* Level = Held->Level.Get();
        FRedFactionNativeEmitterClockSample FirstClock;
        FString ClockError;
        const bool bFirstClockReady = !Held->bInitializationClockKnown &&
            TryCaptureRedFactionNativeEmitterClock(Level, FirstClock, ClockError);
        if (bFirstClockReady)
        {
            // Claim the first successful sample before another ownership
            // callback can recursively validate this same continuation.
            if (!IsInitializationIdentityCurrent(*Held))
            { Error = TEXT("The original burn owner changed during clock capture."); return EStatus::OwnerChanged; }
            if (!Held->bInitializationClockKnown)
            {
                Held->InitializationClock = FirstClock;
                Held->bInitializationClockKnown = true;
            }
        }
        FString PoolError;
        if (!Held->bClientPresentation && !Held->EmitterPool)
        {
            TSharedPtr<FRedFactionNativeEmitterPool> CapturedPool;
            const bool bPoolReady = TryCaptureRedFactionNativeEmitterPool(Level, CapturedPool, PoolError);
            if (!IsInitializationIdentityCurrent(*Held))
            { Error = TEXT("The original burn owner changed during emitter-pool capture."); return EStatus::OwnerChanged; }
            if (bPoolReady && !Held->EmitterPool) Held->EmitterPool = MoveTemp(CapturedPool);
        }
        const UWorld* World = Owner.GetWorld();
        const UWorld* ActorWorld = Character->GetWorld();
        const UWorld* LevelWorld = Level->GetWorld();
        const auto* ActorLevel = Character->GetDecodedBurnLevelActor();
        const auto* Instance = World ? World->GetGameInstance() : nullptr;
        const TWeakObjectPtr<URedFactionInstallSubsystem> Install = Instance
            ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
        const bool bPublished = Level->IsImportedRuntimeGeometryPublished();
        const bool bSourceCurrent = Level->IsNativeMissionImportSourceCurrent();
        const bool bRegistered = Held->bClientPresentation ||
            (World && (World->GetNetMode() != NM_Standalone || Held->AuthoredUid == 0 ||
             Held->bCorpseLifetime || Level->ResolveRuntimeCharacterForImportedEntity(Held->AuthoredUid) == Character));
        const UWorld* FinalActorWorld = Character->GetWorld();
        const UWorld* FinalWorld = Owner.GetWorld();
        if (!IsInitializationIdentityCurrent(*Held) || World != Held->World.Get() ||
            ActorWorld != World || LevelWorld != World || FinalActorWorld != World || FinalWorld != World ||
            ActorLevel != Level || Instance != Held->Instance.Get() ||
            (World && ((World->GetNetMode() == NM_Client) != Held->bClientPresentation)) || !bRegistered)
        { Error = TEXT("The original burn initialization World/body owner was replaced."); return EStatus::OwnerChanged; }
        if (!Held->ImportLease || !Held->ImportLease->SourceIdentity.IsValid())
        { Error = TEXT("The original burn import source is unavailable."); return EStatus::Unavailable; }
        const auto& Source = Held->ImportLease->SourceIdentity;
        if (Install.IsValid() && (Source.SubsystemIdentity != reinterpret_cast<UPTRINT>(Install.Get()) ||
            Source.Generation != Install->GetVirtualFileSourceGeneration()))
        { Error = TEXT("The original burn initialization source epoch was retired."); return EStatus::OwnerChanged; }
        const bool bClockCurrent = Held->bInitializationClockKnown &&
            IsRedFactionNativeEmitterClockDomainCurrent(Level, Held->InitializationClock.Domain);
        if (!IsInitializationIdentityCurrent(*Held) ||
            (Install.IsValid() && (Source.SubsystemIdentity != reinterpret_cast<UPTRINT>(Install.Get()) ||
             Source.Generation != Install->GetVirtualFileSourceGeneration())))
        { Error = TEXT("The original burn owner/source changed during clock validation."); return EStatus::OwnerChanged; }
        if (!Held->bClientPresentation && Held->EmitterPool && !Held->EmitterPool->IsAlive())
        { Error = TEXT("The original burn emitter-pool lifetime was revoked."); return EStatus::OwnerChanged; }
        if (!Install.IsValid() || !bPublished || !bSourceCurrent)
        { Error = TEXT("The original burn initialization source provider is unavailable."); return EStatus::Unavailable; }
        if (!bClockCurrent)
        { Error = ClockError.IsEmpty() ? TEXT("The original burn initialization clock is unavailable.") : ClockError; return EStatus::Unavailable; }
        if (!Held->bClientPresentation && !Held->EmitterPool)
        { Error = PoolError.IsEmpty() ? TEXT("The original burn emitter-pool provider is unavailable.") : PoolError; return EStatus::Unavailable; }
        Error.Reset();
        return EStatus::Ready;
    }
    ERedFactionEmitterInitializationStatus CaptureInitializationLease(
        ARedFactionBrowserCharacter* Character, ARedFactionImportedLevelActor* Level,
        FRedFactionBurnBodyId BodyId, bool bClientPresentation,
        TSharedPtr<const FRedFactionBurnInitializationContext>& OutContext, FString& Error) const
    {
        using EStatus = ERedFactionEmitterInitializationStatus;
        if (OutContext) return CheckInitializationLease(OutContext, Error);
        if (!IsValid(Character) || !IsValid(Level))
        { Error = TEXT("The original burn initialization body is unavailable."); return EStatus::OwnerChanged; }
        auto Candidate = MakeShared<FRedFactionBurnInitializationContext>();
        Candidate->BodyId = BodyId;
        Candidate->Actor = Character;
        Candidate->Level = Level;
        Candidate->AuthoredUid = Character->GetOriginalAISourceEntityUid();
        Candidate->Generation = Level->GetImportedLevelGeneration();
        Candidate->Epoch = Level->GetImportedRuntimeGeometryPublicationEpoch();
        Candidate->ImportLease = Level->CaptureNativeMissionImportLease();
        Candidate->LevelFrame = Level->GetActorTransform();
        Candidate->bClientPresentation = bClientPresentation;
        Candidate->bCorpseLifetime = bClientPresentation ? Character->IsMultiplayerCorpse() : false;
        if (!bClientPresentation)
        {
            const FBody* Found = Body(BodyId);
            if (!Found || Found->Actor.Get() != Character || Found->Level.Get() != Level)
            { Error = TEXT("The original burn common identity was replaced."); return EStatus::OwnerChanged; }
            Candidate->AuthoredUid = Found->AuthoredUid;
            Candidate->Generation = Found->Generation;
            Candidate->Epoch = Found->Epoch;
            Candidate->bCorpseLifetime = Found->bCorpseLifetime;
        }
        // Publish the cold tuple/source once; a failed provider may not cause
        // a later attempt to adopt another import or resample the phase time.
        OutContext = Candidate;
        Candidate->World = Owner.GetWorld();
        Candidate->Instance = Candidate->World.IsValid() ? Candidate->World->GetGameInstance() : nullptr;
        return CheckInitializationLease(OutContext, Error);
    }
    virtual ERedFactionEmitterInitializationStatus CaptureInitializationContext(FRedFactionBurnBodyId BodyId,
        TSharedPtr<const FRedFactionBurnInitializationContext>& OutContext, FString& Error) override
    {
        FBody Snapshot;
        {
            const FBody* Found = Body(BodyId);
            if (!Found) { Error = TEXT("The original burn common identity is unavailable."); return ERedFactionEmitterInitializationStatus::OwnerChanged; }
            Snapshot = *Found;
        }
        return CaptureInitializationLease(Snapshot.Actor.Get(), Snapshot.Level.Get(), BodyId,
            false, OutContext, Error);
    }
    virtual ERedFactionEmitterInitializationStatus CheckInitializationContext(
        const FRedFactionBurnRecord& R, FString& Error) override
    {
        return CheckInitializationLease(R.InitializationContext, Error);
    }
    virtual bool FindPrimaryBone(FRedFactionBurnBodyId BodyId, const TCHAR* Name, int32& Bone) override
    {
        auto* Character = Actor(BodyId);
        return Character && Character->FindDecodedBurnPrimaryBone(Name, Bone);
    }
    virtual bool GetBoneModelPosition(FRedFactionBurnBodyId BodyId, int32 Bone, FVector& Point) override
    {
        auto* Character = Actor(BodyId);
        return Character && Character->GetDecodedBurnBoneModelPosition(Bone, Point);
    }
    virtual void EnumerateEntities(TArray<FRedFactionBurnBodyId>& Out) override
    {
        Out.Reset();
        const auto Snapshot = Bodies;
        for (const FBody& B : Snapshot) if (Actor(B.Id)) Out.Add(B.Id);
    }
    virtual float RandomRange(float A, float B) override { return Random.FRandRange(A, B); }
    virtual int32 RandomThree() override { return Random.RandRange(0, 2); }
    virtual bool LoadDefinitions(FRedFactionWeaponParticleEmitterDefinition& Flame,
        FRedFactionWeaponParticleEmitterDefinition& Smoke, FString& Error) override
    {
        return ARedFactionWeaponParticleFxActor::LoadEmitterDefinition(&Owner, TEXT("humanoid fire 1"), Flame, Error) &&
            ARedFactionWeaponParticleFxActor::LoadEmitterDefinition(&Owner, TEXT("humanoid fire 2"), Smoke, Error);
    }
    void CreateVisual(int32 Slot, uint64 Serial, const FRedFactionWeaponParticleEmitterState* FourControls,
        ARedFactionImportedLevelActor* Level,
        const TFunction<bool()>& IsCurrent = {})
    {
        if (!FourControls) return;
        FRedFactionWeaponParticleEmitterState Controls[4];
        for (int32 I = 0; I < 4; ++I) Controls[I] = FourControls[I];
        const TWeakObjectPtr<UWorld> World = Owner.GetWorld();
        if (!World.IsValid() || World->bIsTearingDown || (IsCurrent && !IsCurrent()) ||
            World->GetNetMode() == NM_DedicatedServer) return;
        auto* Fx = World->SpawnActor<ARedFactionWeaponParticleFxActor>();
        FString Error;
        if (IsCurrent && !IsCurrent())
        { if (IsValid(Fx)) Fx->Destroy(); return; }
        const bool bConfigured = Fx && Fx->ConfigureManualBurnPresentation(Level, Controls, Error);
        if ((IsCurrent && !IsCurrent()) || !World.IsValid() || World->bIsTearingDown)
        { if (IsValid(Fx)) Fx->Destroy(); return; }
        if (!bConfigured)
        {
            if (Fx) Fx->Destroy();
            UE_LOG(LogRedFactionBurn, Warning, TEXT("Burn presentation unavailable: %s"), *Error);
            return;
        }
        Visuals[Slot].Serial = Serial; Visuals[Slot].Actor = Fx;
    }
    virtual void BeginPresentation(int32 Slot, FRedFactionBurnRecord& R, const FRedFactionBurnSubject&) override
    {
        const uint64 Serial = R.Serial;
        const auto BodyId = R.Owner;
        const auto Held = R.InitializationContext;
        const auto Current = [&]()
        {
            FString Error;
            const bool bReady = CheckInitializationLease(Held, Error) == ERedFactionEmitterInitializationStatus::Ready;
            const auto* Record = Runtime.Get(Slot);
            return bReady && Record == &R && Record && Record->Serial == Serial &&
                Record->Owner == BodyId && Record->InitializationContext.Get() == Held.Get();
        };
        if (Held && Current())
        {
            FRedFactionWeaponParticleEmitterState Controls[4];
            for (int32 I = 0; I < 4; ++I) Controls[I].Definition = R.EmitterDefinitions[I];
            CreateVisual(Slot, Serial, Controls, Held->Level.Get(), Current);
        }
    }
    void Emit(int32 Slot, int32 Emitter, const FRedFactionBurnRecord& R,
        const FRedFactionBurnSubject& Subject, const FRedFactionWeaponParticleEmitterState& Control)
    {
        const FVisual V = Visuals[Slot];
        if (V.Serial == R.Serial && V.Actor.IsValid())
            V.Actor->EmitManualBurnParticle(Emitter, Control, Subject.ModelToWorld, Subject.Velocity);
    }
    virtual bool CaptureEmitterControl(const FRedFactionBurnRecord& R, int32 Emitter,
        FRedFactionWeaponParticleEmitterState& OutControl, uint64& OutRevision) const override
    {
        if (Emitter < 0 || Emitter >= 4 || !R.InitializationContext) return false;
        const auto Pool = R.InitializationContext->EmitterPool;
        FRedFactionNativeEmitterSnapshot Snapshot;
        if (!Pool || !Pool->Capture(R.EmitterRefs[Emitter], Snapshot) ||
            Snapshot.State != ERedFactionNativeEmitterSlotState::Active) return false;
        OutControl = Snapshot.Payload.Control;
        OutRevision = Snapshot.Revision;
        return true;
    }
    virtual bool CommitEmitterControl(const FRedFactionBurnRecord& R, int32 Emitter,
        uint64 ExpectedRevision, const FRedFactionWeaponParticleEmitterState& Control) override
    {
        if (Emitter < 0 || Emitter >= 4 || !R.InitializationContext) return false;
        const auto Pool = R.InitializationContext->EmitterPool;
        FRedFactionNativeEmitterSnapshot Snapshot;
        if (!Pool || !Pool->Capture(R.EmitterRefs[Emitter], Snapshot) ||
            Snapshot.State != ERedFactionNativeEmitterSlotState::Active ||
            Snapshot.Revision != ExpectedRevision) return false;
        Snapshot.Payload.Control = Control;
        uint64 Revision = 0;
        return Pool->Commit(Snapshot.Ref, ExpectedRevision, Snapshot.Payload, Revision);
    }
    virtual void ReleaseEmitters(const FRedFactionBurnRecord& Snapshot) override
    {
        const auto Pool = Snapshot.InitializationContext ? Snapshot.InitializationContext->EmitterPool : TSharedPtr<FRedFactionNativeEmitterPool>();
        if (!Pool) return;
        for (const auto& Ref : Snapshot.EmitterRefs)
        {
            FRedFactionNativeEmitterSnapshot Emitter;
            if (!Pool->Capture(Ref, Emitter)) continue;
            if (Emitter.State == ERedFactionNativeEmitterSlotState::Reserved)
            {
                Pool->CancelReserved(Ref);
                continue;
            }
            Emitter.Payload.Control.bCanEmit = false; //43EFD0 before 4CEDE0.
            uint64 DisabledRevision = 0;
            if (!Pool->Commit(Ref, Emitter.Revision, Emitter.Payload, DisabledRevision)) continue;
            FRedFactionNativeEmitterDestroyTicket Ticket;
            if (Pool->BeginDestroy(Ref, Ticket))
            {
                // Host visual particles have no native emitter-pointer link.
                // Their separate presentation is retired after these refs.
                Pool->FinishDestroy(Ticket);
            }
        }
    }
    virtual FRedFactionBurnEmitterInitializationResult InitializeEmitter(int32 Slot, int32 Emitter, FRedFactionBurnRecord& R,
        const FRedFactionBurnSubject& Subject) override
    {
        using EStatus = ERedFactionEmitterInitializationStatus;
        FRedFactionBurnEmitterInitializationResult Result;
        if (Slot < 0 || Slot >= FRedFactionBurnRuntime::Capacity || Emitter < 0 || Emitter >= 4)
        { Result.Status = EStatus::OwnerChanged; Result.Diagnostic = TEXT("The burn emitter receiver is invalid."); return Result; }
        const auto Held = R.InitializationContext;
        auto Pool = Held ? Held->EmitterPool : TSharedPtr<FRedFactionNativeEmitterPool>();
        FRedFactionNativeEmitterSnapshot Existing;
        if (Pool && Pool->Capture(R.EmitterRefs[Emitter], Existing) &&
            Existing.State == ERedFactionNativeEmitterSlotState::NativeInFlight)
        { Result.Diagnostic = TEXT("The burn native initializer is already in flight."); return Result; }
        const uint64 Serial = R.Serial;
        const FRedFactionBurnBodyId BodyId = R.Owner;
        const uint64 RequestFrame = Frame;
        uint64& Request = EmitterRequests[Slot][Emitter];
        if (++Request == 0) ++Request;
        const uint64 ExpectedRequest = Request;
        auto ExpectedRef = R.EmitterRefs[Emitter];
        const FRedFactionBurnSubject SubjectSnapshot = Subject;
        const auto CurrentRecord = [&]()
        {
            const auto* Current = Runtime.Get(Slot);
            return EmitterRequests[Slot][Emitter] == ExpectedRequest && Current == &R && Current &&
                Current->Owner == BodyId && Current->Serial == Serial &&
                Current->InitializationContext.Get() == Held.Get() && Current->EmitterRefs[Emitter] == ExpectedRef;
        };
        if (!CurrentRecord()) { Result.Status = EStatus::OwnerChanged; return Result; }
        Result.Status = CheckInitializationLease(Held, Result.Diagnostic);
        if (!CurrentRecord()) { Result.Status = EStatus::OwnerChanged; return Result; }
        if (Result.Status != EStatus::Ready) return Result;
        Pool = Held->EmitterPool;
        if (!ExpectedRef.IsSet())
        {
            const auto Reservation = Pool->Reserve();
            if (Reservation.Outcome == ERedFactionNativeEmitterPoolOutcome::NativeNull)
            {
                Result.Status = EStatus::Ready;
                Result.bCreateAttemptCompleted = true;
                // The free pool is truly exhausted; the native factory never
                // enters its initializer or draws emitter RNG in this branch.
                return Result;
            }
            if (Reservation.Outcome != ERedFactionNativeEmitterPoolOutcome::Ready)
            { Result.Status = EStatus::Unavailable; Result.Diagnostic = Reservation.Diagnostic; return Result; }
            ExpectedRef = Reservation.Ref;
            R.EmitterRefs[Emitter] = ExpectedRef;
        }
        FRedFactionNativeEmitterSnapshot Snapshot;
        if (!Pool->Capture(ExpectedRef, Snapshot))
        { Result.Status = EStatus::OwnerChanged; Result.Diagnostic = TEXT("The reserved native emitter was retired."); return Result; }
        if (Snapshot.State == ERedFactionNativeEmitterSlotState::Active)
        {
            // A completed leaf may outlive temporary source availability. It
            // is a continuation frontier, never permission to initialize twice.
            Result.bCreateAttemptCompleted = true;
            Result.bEmitterPresent = true;
            return Result;
        }
        uint64 Revision = 0;
        if (!Pool->BeginNativeInitialization(ExpectedRef, Snapshot.Revision, Revision))
        { Result.Status = EStatus::Unavailable; Result.Diagnostic = TEXT("The reserved native emitter cannot begin initialization."); return Result; }
        const auto CurrentReceiver = [&]()
        {
            if (!CurrentRecord() || Frame != RequestFrame || !Pool->IsAlive()) return false;
            FString Error;
            return CheckInitializationLease(Held, Error) == EStatus::Ready && CurrentRecord() &&
                Frame == RequestFrame && Pool->IsAlive();
        };
        // Native factory reuse preserves +340. Other host calculation flags
        // belong to this definition/input, not to the preceding slot owner.
        FRedFactionWeaponParticleEmitterState Control;
        Control.Definition = R.EmitterDefinitions[Emitter];
        Control.SpawnDeadlineMilliseconds = Snapshot.Payload.Control.SpawnDeadlineMilliseconds;
        Control.SpawnClockDomain = Snapshot.Payload.Control.SpawnClockDomain;
        Control.bFollowSourceActor = true;
        const auto ParticleResult = ARedFactionWeaponParticleFxActor::TryInitializeExternalEmitterControl(
            Control, Held->Level.Get(), true, INDEX_NONE, nullptr, Random,
            [&](const auto& State)
            {
                if (CurrentReceiver()) Emit(Slot, Emitter, R, SubjectSnapshot, State);
            }, CurrentReceiver, &Held->InitializationClock);
        if (!CurrentRecord())
        { Result.Status = EStatus::OwnerChanged; Result.Diagnostic = TEXT("A newer burn emitter operation replaced initialization."); return Result; }
        if (ParticleResult.bPhaseCompleted)
        {
            auto Payload = Snapshot.Payload;
            Payload.Control = MoveTemp(Control);
            // RF supplies the body's full32 handle. The represented common
            // identity is64-bit; its raw native handle mapping remains unknown.
            Payload.ParentHandle = 0;
            Payload.bParentHandleKnown = false;
            uint64 CommittedRevision = 0, ActivatedRevision = 0;
            if (!Pool->Commit(ExpectedRef, Revision, Payload, CommittedRevision) ||
                !Pool->Activate(ExpectedRef, CommittedRevision, ActivatedRevision))
            { Result.Status = EStatus::OwnerChanged; Result.Diagnostic = TEXT("The completed native emitter prefix was retired before activation."); return Result; }
            Result.bCreateAttemptCompleted = true;
            Result.bEmitterPresent = true;
        }
        else
        {
            uint64 DeferredRevision = 0;
            if (!Pool->DeferNativeInitialization(ExpectedRef, Revision, DeferredRevision))
            { Result.Status = EStatus::OwnerChanged; Result.Diagnostic = TEXT("The pending native emitter reservation was retired."); return Result; }
        }
        // Commit a completed leaf by local record/ref/revision only. A late
        // provider failure cannot erase effects or make this leaf replayable.
        Result.Status = CheckInitializationLease(Held, Result.Diagnostic);
        if (!CurrentRecord()) { Result.Status = EStatus::OwnerChanged; return Result; }
        if (Result.Status == EStatus::Ready && (!ParticleResult.bPhaseCompleted || Frame != RequestFrame))
        {
            Result.Status = EStatus::Unavailable;
            Result.Diagnostic = ParticleResult.Diagnostic.IsEmpty()
                ? TEXT("Burn initialization is waiting for its original receiver.") : ParticleResult.Diagnostic;
        }
        return Result;
    }
    virtual void ProcessEmitter(int32 Slot, int32 Emitter, FRedFactionBurnRecord& R,
        const FRedFactionBurnSubject& Subject, const FVector& LocalPoint, float /*Delta*/) override
    {
        if (Slot < 0 || Slot >= FRedFactionBurnRuntime::Capacity || Emitter < 0 || Emitter >= 4) return;
        const uint64 Serial = R.Serial;
        const FRedFactionBurnBodyId BodyId = R.Owner;
        const auto Held = R.InitializationContext;
        const auto ExpectedRef = R.EmitterRefs[Emitter];
        const auto SameRecord = [&]()
        {
            const auto* Current = Runtime.Get(Slot);
            return Current == &R && Current && Current->Serial == Serial && Current->Owner == BodyId &&
                Current->InitializationContext.Get() == Held.Get() && Current->EmitterRefs[Emitter] == ExpectedRef;
        };
        const auto RetireHardLoss = [&]()
        {
            if (!SameRecord() || !ExpectedRef.IsSet()) return;
            const auto Pool = Held ? Held->EmitterPool : TSharedPtr<FRedFactionNativeEmitterPool>();
            FRedFactionNativeEmitterSnapshot CurrentEmitter;
            if (!Pool || !Pool->IsAlive() || !Pool->Capture(ExpectedRef, CurrentEmitter))
            {
                UE_LOG(LogRedFactionBurn, Warning, TEXT("Burn emitter pool/ref retired for slot %d emitter %d."), Slot, Emitter);
                if (SameRecord()) Runtime.Remove(BodyId, *this, true);
            }
        };
        FRedFactionWeaponParticleEmitterState Control;
        uint64 ControlRevision = 0;
        // Do not supersede a still-in-flight factory call with a process
        // request that has no active control to consume.
        if (!CaptureEmitterControl(R, Emitter, Control, ControlRevision))
        { RetireHardLoss(); return; }
        uint64& Request = EmitterRequests[Slot][Emitter];
        if (++Request == 0) ++Request;
        const uint64 ExpectedRequest = Request;
        const FRedFactionBurnSubject SubjectSnapshot = Subject;
        const auto CurrentRecord = [&]()
        {
            return EmitterRequests[Slot][Emitter] == ExpectedRequest && SameRecord();
        };
        if (!CurrentRecord()) return;
        FParentRoomContext Context;
        FString Error;
        const bool bContextReady = CaptureParentRoomContext(BodyId, Context, Error);
        if (!CurrentRecord()) return;
        RetireHardLoss();
        if (!CurrentRecord()) return;
        int32 ParentRoomIndex = INDEX_NONE;
        if (!bContextReady || !TryParentRoom(Context, SubjectSnapshot, ParentRoomIndex, Error))
        {
            if (CurrentRecord())
            {
                ReportParentRoomUnavailable(Context, Error);
                RetireHardLoss();
            }
            return; //No emitter phase, control mutation or RNG draw on unavailable room input.
        }
        if (!IsParentRoomContextCurrent(Context) || !CurrentRecord())
        { if (CurrentRecord()) RetireHardLoss(); return; }
        RetireHardLoss();
        if (!CurrentRecord()) return;
        ARedFactionWeaponParticleFxActor::SetExternalEmitterFrame(Control, Context.State.Level.Get(),
            LocalPoint, Control.RuntimeSourceDirection);
        if (!IsParentRoomContextCurrent(Context) || !CurrentRecord())
        { if (CurrentRecord()) RetireHardLoss(); return; }
        RetireHardLoss();
        if (!CurrentRecord()) return;
        const auto ReceiverCurrent = [&]()
        {
            if (!CurrentRecord() || !IsParentRoomContextCurrent(Context) || !CurrentRecord()) return false;
            const auto Pool = Held ? Held->EmitterPool : TSharedPtr<FRedFactionNativeEmitterPool>();
            FRedFactionNativeEmitterSnapshot CurrentEmitter;
            return Pool && Pool->IsAlive() && Pool->Capture(ExpectedRef, CurrentEmitter) &&
                CurrentEmitter.State == ERedFactionNativeEmitterSlotState::Active;
        };
        const auto Phase = ARedFactionWeaponParticleFxActor::ProcessExternalEmitterControl(Control, true,
            R.FadeAge, Random, ParentRoomIndex,
            [&](const auto& State)
            {
                if (ReceiverCurrent())
                    Emit(Slot, Emitter, R, SubjectSnapshot, State);
            }, Context.State.Level.Get(), ReceiverCurrent);
        if (!CurrentRecord()) return;
        if (!Phase.bPhaseCompleted) { RetireHardLoss(); return; }
        //The typed completed phase may already have drawn RNG/spawned
        //before a callback revokes this receiver. Preserve that real prefix,
        //but never overwrite a reused or reentrantly processed control.
        if (!CommitEmitterControl(R, Emitter, ControlRevision, Control))
        {
            UE_LOG(LogRedFactionBurn, Warning, TEXT("Burn emitter control commit superseded for slot %d emitter %d."), Slot, Emitter);
            if (CurrentRecord()) RetireHardLoss();
        }
    }
    void RetireRevokedEmitterPools()
    {
        struct FRetirement
        {
            int32 Slot = INDEX_NONE;
            uint64 Serial = 0;
            FRedFactionBurnBodyId Owner = 0;
            TSharedPtr<FRedFactionNativeEmitterPool> Pool;
        };
        TArray<FRetirement> Retired;
        for (int32 Slot = 0; Slot < FRedFactionBurnRuntime::Capacity; ++Slot)
        {
            const auto* R = Runtime.Get(Slot);
            const auto Pool = R && R->InitializationContext ? R->InitializationContext->EmitterPool
                : TSharedPtr<FRedFactionNativeEmitterPool>();
            if (Pool && !Pool->IsAlive())
            {
                auto& Entry = Retired.AddDefaulted_GetRef();
                Entry.Slot = Slot; Entry.Serial = R->Serial; Entry.Owner = R->Owner; Entry.Pool = Pool;
            }
        }
        for (const auto& Entry : Retired)
        {
            const auto* Current = Runtime.Get(Entry.Slot);
            if (Current && Current->Serial == Entry.Serial && Current->Owner == Entry.Owner &&
                Current->InitializationContext && Current->InitializationContext->EmitterPool.Get() == Entry.Pool.Get() &&
                !Entry.Pool->IsAlive())
                Runtime.Remove(Entry.Owner, *this, true);
        }
    }
    virtual void ReleasePresentation(int32 Slot, uint64 Serial, bool bReset) override
    {
        FVisual& V = Visuals[Slot];
        if (V.Serial != Serial) return;
        auto* Fx = V.Actor.Get();
        V = FVisual();
        if (!IsValid(Fx)) return;
        if (bReset) Fx->Destroy();
        else
        {
            Fx->DetachManualBurnPresentation();
            DetachedVisuals.Add(Fx); // Normal actor Tick ages detached particles.
        }
    }
    virtual int32 BeginVoice(const FRedFactionBurnSubject& Subject) override
    {
        FString File, Error;
        float MinimumDistance = 0, Volume = 0;
        bool bLooping = false;
        FRandomStream& Stream = IsAuthority() ? Random : ClientRandom;
        // Consume the decoded variant selection even on a dedicated authority.
        if (!ARedFactionBrowserCharacter::ResolveDecodedBurnFoley(&Owner, Stream, File,
            MinimumDistance, Volume, bLooping, Error))
        {
            UE_LOG(LogRedFactionBurn, Warning, TEXT("BurnEntity foley unavailable: %s"), *Error);
            return INDEX_NONE;
        }
        if (Owner.GetWorld()->GetNetMode() == NM_DedicatedServer) return INDEX_NONE;
        USoundWaveProcedural* Wave = nullptr;
        if (!FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(&Owner, File, Wave, Error, bLooping, &Owner))
        {
            UE_LOG(LogRedFactionBurn, Warning, TEXT("BurnEntity stream unavailable: %s"), *Error);
            return INDEX_NONE;
        }
        UAudioComponent* Component = NewObject<UAudioComponent>(&Owner);
        Component->bAutoDestroy = false;
        Component->RegisterComponentWithWorld(Owner.GetWorld());
        Component->SetWorldLocation(Subject.CommonPosition);
        FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(Component, MinimumDistance, Volume);
        Component->SetSound(Wave);
        Component->SetVolumeMultiplier(FMath::Clamp(Volume, 0.0f, 1.0f));
        Owner.VoiceComponents.Add(Component); Owner.VoiceStreams.Add(Wave);
        const int32 Handle = NextVoice++;
        FVoice Voice; Voice.Component = Component; Voice.Stream = Wave; Voice.BaseVolume = Volume;
        Voices.Add(Handle, Voice);
        Component->Play();
        return Handle;
    }
    virtual void UpdateVoice(int32 Handle, const FRedFactionBurnSubject& Subject, float Gain) override
    {
        if (const FVoice* Voice = Voices.Find(Handle); Voice && Voice->Component.IsValid())
        {
            Voice->Component->SetWorldLocation(Subject.CommonPosition);
            Voice->Component->SetVolumeMultiplier(FMath::Clamp(Voice->BaseVolume, 0.0f, 1.0f) * Gain);
        }
    }
    virtual void StopVoice(int32 Handle) override
    {
        FVoice Voice;
        if (!Voices.RemoveAndCopyValue(Handle, Voice)) return;
        if (auto* Component = Voice.Component.Get())
        {
            Component->Stop(); Component->SetSound(nullptr); Component->DestroyComponent();
            Owner.VoiceComponents.Remove(Component);
        }
        if (auto* Wave = Voice.Stream.Get())
        {
            Wave->OnSoundWaveProceduralUnderflow.Unbind(); Wave->ResetAudio();
            Owner.VoiceStreams.Remove(Wave);
        }
    }
    virtual void Damage(FRedFactionBurnBodyId Target, float Amount, FRedFactionBurnBodyId Source, bool bSpread) override
    {
        auto* Character = Actor(Target);
        if (!Character || !IsAuthority()) return;
        AActor* SourceActor = bSpread ? Actor(Source) : nullptr;
        FRedFactionDecodedDamageContext Context;
        Context.SourceBodyIdentity = SourceActor;
        Context.WeaponName = bSpread ? TEXT("flamethrower") : TEXT("");
        Context.bNativeBurnSpread = bSpread; Context.bNativeBurnSelf = !bSpread;
        FString Error;
        Character->ApplyDecodedWeaponDamage(Amount, TEXT("fire"), SourceActor, Context, Error);
    }
    virtual void SelectPostDamageDeathSlot(FRedFactionBurnBodyId Target, int32 Slot) override
    {
        if (auto* Character = Actor(Target)) Character->SetDecodedBurnPostDamageDeathSlot(Slot);
    }
    virtual void Ignited(FRedFactionBurnBodyId Target, bool bRunPanic, float Duration) override
    {
        if (auto* Character = Actor(Target); Character && !Character->ApplyDecodedBurnIgnition(bRunPanic, Duration))
            UE_LOG(LogRedFactionBurn, Warning, TEXT("Burn owner created; native panic entry still requires unsupported turret, body-state or speech ownership for %s."), *Character->GetName());
    }
    virtual void SpreadArmorReaction(FRedFactionBurnBodyId Target, FRedFactionBurnBodyId Source, float Duration) override
    {
        if (auto* Character = Actor(Target); Character && !Character->ApplyDecodedBurnSpreadArmorReaction(Actor(Source), Duration))
            UE_LOG(LogRedFactionBurn, Verbose, TEXT("Native high-armor fire reaction requires unresolved AI goal/timer ownership for %s."), *Character->GetName());
    }

    void Publish()
    {
        auto* State = Owner.GetWorld()->GetGameState<ARedFactionMultiplayerGameState>();
        if (!State || !IsAuthority()) return;
        FRedFactionBurnPresentationState Payload;
        for (int32 Slot = 0; Slot < FRedFactionBurnRuntime::Capacity; ++Slot)
        {
            FRedFactionBurnRecord Snapshot;
            FBody BodySnapshot;
            {
                const auto* Found = Runtime.Get(Slot);
                if (!Found || !Found->bActive || Found->EmitterMask != 15 ||
                    Found->InitializationPhase != ERedFactionBurnInitializationPhase::Complete) continue;
                Snapshot = *Found;
                const FBody* FoundBody = Body(Snapshot.Owner);
                if (!FoundBody) continue;
                BodySnapshot = *FoundBody;
            }
            //A completed native transfer changes the body but retains its
            //original source cohort. Do not reapply the old initialization body gate.
            const auto Held = Snapshot.InitializationContext;
            auto* Level = BodySnapshot.Level.Get();
            const bool bBodyCurrent = Actor(Snapshot.Owner) != nullptr;
            const bool bSourceCurrent = Level && Level->IsNativeMissionImportSourceCurrent();
            const auto* Instance = Held && Held->Instance.IsValid() ? Held->Instance.Get() : nullptr;
            const auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
            if (!bBodyCurrent || !bSourceCurrent || !Held || !Held->ImportLease || !Install ||
                Level->CaptureNativeMissionImportLease().Get() != Held->ImportLease.Get() ||
                Held->ImportLease->SourceIdentity.SubsystemIdentity != reinterpret_cast<UPTRINT>(Install) ||
                Held->ImportLease->SourceIdentity.Generation != Install->GetVirtualFileSourceGeneration()) continue;
            const auto* Current = Runtime.Get(Slot);
            if (!Current || !Current->bActive || Current->Serial != Snapshot.Serial || Current->Owner != Snapshot.Owner ||
                Current->InitializationContext.Get() != Snapshot.InitializationContext.Get()) continue;
            FRedFactionWeaponParticleEmitterState Controls[4];
            bool bControlsReady = true;
            for (int32 I = 0; I < 4 && bControlsReady; ++I)
            {
                uint64 Revision = 0;
                bControlsReady = CaptureEmitterControl(Snapshot, I, Controls[I], Revision);
            }
            if (!bControlsReady) continue;
            const auto* R = &Snapshot;
            const auto* B = &BodySnapshot;
            auto& P = Payload.Records.AddDefaulted_GetRef();
            P.Slot = Slot; P.Serial = R->Serial; P.Body = B->Actor.Get(); P.LevelActor = B->Level.Get();
            P.LevelGeneration = B->Generation; P.bFading = R->bFading; P.FadeAge = R->FadeAge; P.VoiceGain = R->VoiceGain;
            for (int32 I = 0; I < 4; ++I)
            {
                P.Bones.Add(R->Bones[I]);
                auto& E = P.Emitters.AddDefaulted_GetRef(); const auto& D = Controls[I].Definition;
                E.MinimumRadius = D.MinimumParticleRadius; E.MaximumRadius = D.MaximumParticleRadius;
                E.MinimumVelocity = D.MinimumVelocity; E.MaximumVelocity = D.MaximumVelocity;
                E.MinimumDelay = D.MinimumSpawnDelay; E.MaximumDelay = D.MaximumSpawnDelay;
                E.StartAlpha = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(D.StartColor.A * 255.0f), 0, 255));
                E.bEnabled = Controls[I].bCanEmit;
            }
        }
        State->SetBurnPresentationState(Payload);
    }
    static bool ValidPayload(const FRedFactionBurnPresentationState& State)
    {
        if (State.Revision <= 0 || State.Records.Num() > FRedFactionBurnRuntime::Capacity) return false;
        uint32 Slots = 0;
        for (const auto& P : State.Records)
        {
            if (P.Slot < 0 || P.Slot >= FRedFactionBurnRuntime::Capacity || (Slots & (1u << P.Slot)) ||
                !P.Serial || P.LevelGeneration < 0 || P.Bones.Num() != 4 || P.Emitters.Num() != 4 ||
                !FMath::IsFinite(P.FadeAge) || P.FadeAge < 0 || !FMath::IsFinite(P.VoiceGain) ||
                P.VoiceGain < 0 || P.VoiceGain > 1) return false;
            Slots |= 1u << P.Slot;
            for (const auto& E : P.Emitters)
                if (!FMath::IsFinite(E.MinimumRadius) || !FMath::IsFinite(E.MaximumRadius) ||
                    !FMath::IsFinite(E.MinimumVelocity) || !FMath::IsFinite(E.MaximumVelocity) ||
                    !FMath::IsFinite(E.MinimumDelay) || !FMath::IsFinite(E.MaximumDelay) ||
                    E.MinimumRadius < 0 || E.MaximumRadius < E.MinimumRadius ||
                    E.MinimumVelocity < 0 || E.MaximumVelocity < E.MinimumVelocity ||
                    E.MinimumDelay < 0 || E.MaximumDelay < E.MinimumDelay) return false;
        }
        return true;
    }
    bool IsClientPayloadCurrent(const FRedFactionBurnPresentationRecord& Payload) const
    {
        const auto* Current = ClientState.Records.FindByPredicate(
            [&](const auto& Value) { return Value.Slot == Payload.Slot; });
        return Current && Current->Serial == Payload.Serial && Current->Body == Payload.Body &&
            Current->LevelActor == Payload.LevelActor && Current->LevelGeneration == Payload.LevelGeneration &&
            Current->Bones == Payload.Bones;
    }
    void ReleaseClient(int32 Slot, bool bReset)
    {
        if (++ClientRequests[Slot] == 0) ++ClientRequests[Slot];
        const FClientSlot Previous = ClientSlots[Slot];
        ClientSlots[Slot] = FClientSlot(); //Revoke before callbacks; never clear a newer replacement afterward.
        if (Previous.Control.bReserved || Previous.bReady)
        {
            ReleasePresentation(Slot, Previous.Control.Serial, bReset);
            if (Previous.Control.VoiceHandle != INDEX_NONE) StopVoice(Previous.Control.VoiceHandle);
        }
    }
    void ContinueClientInitialization(int32 Slot, const FRedFactionBurnPresentationRecord& Payload)
    {
        using EStatus = ERedFactionEmitterInitializationStatus;
        if (!IsClientPayloadCurrent(Payload)) return;
        if (ClientSlots[Slot].Control.bReserved &&
            (ClientSlots[Slot].Control.Serial != Payload.Serial ||
             ClientSlots[Slot].InitializationPayload.Body != Payload.Body ||
             ClientSlots[Slot].InitializationPayload.LevelActor != Payload.LevelActor ||
             ClientSlots[Slot].InitializationPayload.LevelGeneration != Payload.LevelGeneration ||
             ClientSlots[Slot].InitializationPayload.Bones != Payload.Bones)) ReleaseClient(Slot, true);
        if (!IsClientPayloadCurrent(Payload)) return;
        auto* Character = Payload.Body.Get();
        auto* Level = Payload.LevelActor.Get();
        if (!IsValid(Character) || !IsValid(Level) ||
            Level->GetImportedLevelGeneration() != Payload.LevelGeneration)
        {
            //The same retained packet can outlive its body/import. Revoke the
            //owned slot before cleanup callbacks, rather than leave it pending.
            if (ClientSlots[Slot].Control.bReserved || ClientSlots[Slot].bReady)
                ReleaseClient(Slot, true);
            return;
        }
        auto& C = ClientSlots[Slot];
        if (C.bInitializing) return;
        if (!C.Control.bReserved)
        {
            C.Control.bReserved = true;
            C.Control.Serial = Payload.Serial;
            C.Payload = Payload;
            C.InitializationPayload = Payload;
        }
        if (++ClientRequests[Slot] == 0) ++ClientRequests[Slot];
        const uint64 Request = ClientRequests[Slot];
        const uint64 Serial = C.Control.Serial;
        auto Held = C.Control.InitializationContext;
        C.bInitializing = true;
        const auto LocalCurrent = [&]()
        {
            const auto& Current = ClientSlots[Slot];
            return ClientRequests[Slot] == Request && Current.Control.bReserved &&
                Current.Control.Serial == Serial && Current.Control.InitializationContext.Get() == Held.Get();
        };
        const auto Stop = [&](EStatus Status, const FString& Error)
        {
            if (!LocalCurrent()) return;
            if (Status == EStatus::OwnerChanged) { ReleaseClient(Slot, true); return; }
            C.bInitializing = false;
            if (!Error.IsEmpty() && C.Control.InitializationDiagnostic != Error)
            {
                C.Control.InitializationDiagnostic = Error;
                UE_LOG(LogRedFactionBurn, Warning, TEXT("Client burn initialization pending: %s"), *Error);
            }
        };
        FString Error;
        if (!Held)
        {
            auto Captured = Held;
            const auto Status = CaptureInitializationLease(Character, Level, 0, true, Captured, Error);
            if (!LocalCurrent()) return;
            C.Control.InitializationContext = Captured;
            Held = Captured;
            if (Status != EStatus::Ready) { Stop(Status, Error); return; }
        }
        const auto Check = [&]()
        {
            const auto Status = CheckInitializationLease(Held, Error);
            return LocalCurrent() && IsClientPayloadCurrent(Payload) ? Status : EStatus::OwnerChanged;
        };
        auto Status = Check();
        if (Status != EStatus::Ready) { Stop(Status, Error); return; }
        if (!C.Control.bInitializationSubjectCaptured)
        {
            FRedFactionBurnSubject Subject;
            const bool bAvailable = Character->GetDecodedBurnSubject(Subject);
            Status = Check();
            if (Status != EStatus::Ready) { Stop(Status, Error); return; }
            if (!bAvailable) { Stop(EStatus::Unavailable, TEXT("The original client burn model pose is unavailable.")); return; }
            C.Control.InitializationSubject = Subject;
            C.Control.bInitializationSubjectCaptured = true;
            C.Control.InitializationPhase = ERedFactionBurnInitializationPhase::Definitions;
        }
        if (C.Control.InitializationPhase == ERedFactionBurnInitializationPhase::Definitions)
        {
            FRedFactionWeaponParticleEmitterDefinition Flame, Smoke;
            const bool bDefinitions = LoadDefinitions(Flame, Smoke, Error);
            Status = Check();
            if (Status != EStatus::Ready) { Stop(Status, Error); return; }
            if (!bDefinitions) { Stop(EStatus::Unavailable, TEXT("The original client burn definitions are unavailable.")); return; }
            for (int32 I = 0; I < 4; ++I)
            {
                C.Control.Bones[I] = C.InitializationPayload.Bones[I];
                auto& Control = C.Control.Emitters[I];
                Control.Definition = I == 3 ? Smoke : Flame;
                auto& D = Control.Definition;
                const auto& E = C.InitializationPayload.Emitters[I];
                D.MinimumParticleRadius = E.MinimumRadius; D.MaximumParticleRadius = E.MaximumRadius;
                D.MinimumVelocity = E.MinimumVelocity; D.MaximumVelocity = E.MaximumVelocity;
                D.MinimumSpawnDelay = E.MinimumDelay; D.MaximumSpawnDelay = E.MaximumDelay;
                D.StartColor.A = float(E.StartAlpha) / 255.0f;
                Control.bCanEmit = E.bEnabled;
            }
            C.Epoch = Held->Epoch;
            C.Control.InitializationPhase = ERedFactionBurnInitializationPhase::Presentation;
        }
        const auto ReceiverCurrent = [&]()
        {
            return Check() == EStatus::Ready;
        };
        if (!C.bPresentationAttempted)
        {
            C.bPresentationAttempted = true;
            C.Control.InitializationPhase = ERedFactionBurnInitializationPhase::Emitters;
            CreateVisual(Slot, C.Control.Serial, C.Control.Emitters, Level, ReceiverCurrent);
            Status = Check();
            if (Status != EStatus::Ready) { Stop(Status, Error); return; }
        }
        while (C.Control.CreateFrontier < 4)
        {
            const int32 I = C.Control.CreateFrontier;
            const uint8 Bit = static_cast<uint8>(1u << I);
            if ((C.Control.CompletedCreateMask & Bit) != 0) { ++C.Control.CreateFrontier; continue; }
            auto Control = C.Control.Emitters[I];
            Control.bFollowSourceActor = true;
            const bool bEnabled = C.InitializationPayload.Emitters[I].bEnabled;
            const FRedFactionBurnSubject Subject = C.Control.InitializationSubject;
            const auto Result = ARedFactionWeaponParticleFxActor::TryInitializeExternalEmitterControl(
                Control, Level, bEnabled, INDEX_NONE, nullptr, ClientRandom,
                [&](const auto& State)
                {
                    if (bEnabled && ReceiverCurrent()) Emit(Slot, I, C.Control, Subject, State);
                }, ReceiverCurrent, &Held->InitializationClock);
            if (!LocalCurrent()) return;
            if (Result.bPhaseCompleted)
            {
                //Completed effects survive provider loss, under the local operation token only.
                C.Control.Emitters[I] = MoveTemp(Control);
                C.Control.CompletedCreateMask |= Bit;
                C.Control.EmitterMask |= Bit;
                ++C.Control.CreateFrontier;
            }
            Status = Check();
            if (Status != EStatus::Ready) { Stop(Status, Error); return; }
            if (!Result.bPhaseCompleted) { Stop(EStatus::Unavailable, Result.Diagnostic); return; }
        }
        if (!C.bVoiceAttempted)
        {
            C.bVoiceAttempted = true;
            C.Control.InitializationPhase = ERedFactionBurnInitializationPhase::Commit;
            const FRedFactionBurnSubject Subject = C.Control.InitializationSubject;
            const int32 Voice = BeginVoice(Subject);
            if (!LocalCurrent()) { if (Voice != INDEX_NONE) StopVoice(Voice); return; }
            C.Control.VoiceHandle = Voice;
            Status = Check();
            if (Status != EStatus::Ready) { Stop(Status, Error); return; }
        }
        Status = Check();
        if (Status != EStatus::Ready) { Stop(Status, Error); return; }
        C.Control.InitializationPhase = ERedFactionBurnInitializationPhase::Complete;
        C.Control.bActive = true;
        C.bReady = true;
        C.bInitializing = false;
        C.Control.InitializationDiagnostic.Reset();
        C.Payload = Payload;
        for (int32 I = 0; I < 4; ++I)
        {
            auto& Control = C.Control.Emitters[I]; auto& D = Control.Definition; const auto& E = Payload.Emitters[I];
            D.MinimumParticleRadius = E.MinimumRadius; D.MaximumParticleRadius = E.MaximumRadius;
            D.MinimumVelocity = E.MinimumVelocity; D.MaximumVelocity = E.MaximumVelocity;
            D.MinimumSpawnDelay = E.MinimumDelay; D.MaximumSpawnDelay = E.MaximumDelay;
            D.StartColor.A = float(E.StartAlpha) / 255.0f; Control.bCanEmit = E.bEnabled;
        }
        if (!ClockLevel.IsValid()) ClockLevel = Level;
    }
    void ApplyClientState()
    {
        //Owned values: receiving a newer network packet during callbacks may reallocate the array.
        const auto Payloads = ClientState.Records;
        for (int32 Slot = 0; Slot < FRedFactionBurnRuntime::Capacity; ++Slot)
        {
            const auto* Found = Payloads.FindByPredicate([Slot](const auto& Value) { return Value.Slot == Slot; });
            if (!Found)
            {
                if (!ClientState.Records.ContainsByPredicate([Slot](const auto& Value) { return Value.Slot == Slot; }))
                    ReleaseClient(Slot, false);
                continue;
            }
            const FRedFactionBurnPresentationRecord Payload = *Found;
            ContinueClientInitialization(Slot, Payload);
        }
    }
    void TickClient(float /*Delta*/)
    {
        ApplyClientState();
        for (int32 Slot = 0; Slot < FRedFactionBurnRuntime::Capacity; ++Slot)
        {
            const FClientSlot Snapshot = ClientSlots[Slot];
            if (!Snapshot.bReady) continue;
            const uint64 Request = ClientRequests[Slot];
            const auto Held = Snapshot.Control.InitializationContext;
            const auto LocalCurrent = [&]()
            {
                const auto& Current = ClientSlots[Slot];
                return ClientRequests[Slot] == Request && Current.bReady &&
                    Current.Control.Serial == Snapshot.Control.Serial &&
                    Current.Control.InitializationContext.Get() == Held.Get();
            };
            const auto ReceiverCurrent = [&]()
            {
                FString Error;
                const auto Status = CheckInitializationLease(Held, Error);
                if (!LocalCurrent()) return false;
                if (Status == ERedFactionEmitterInitializationStatus::OwnerChanged)
                {
                    ReleaseClient(Slot, true);
                    return false;
                }
                //Temporary source/query unavailability suspends this same
                //continuation without discarding completed effects/resources.
                return Status == ERedFactionEmitterInitializationStatus::Ready &&
                    IsClientPayloadCurrent(Snapshot.Payload);
            };
            if (!ReceiverCurrent()) continue;
            auto* Character = Snapshot.Payload.Body.Get();
            auto* Level = Snapshot.Payload.LevelActor.Get();
            FRedFactionBurnSubject Subject;
            if (!Character || !Level || Level->IsImportedWorldPaused() ||
                !Character->GetDecodedBurnSubject(Subject) || !ReceiverCurrent()) continue;
            int32 Room = INDEX_NONE;
            if (!Level->FindImportedGeometryRoom(Subject.CommonPosition, Room) || !ReceiverCurrent()) continue;
            //Client reconstruction is presentation only, with a held source cohort.
            FVector Points[4]; bool bPose = true;
            for (int32 I = 0; I < 4 && bPose; ++I)
                bPose = Character->GetDecodedBurnBoneModelPosition(Snapshot.Control.Bones[I], Points[I]) && ReceiverCurrent();
            if (!bPose) continue;
            const FVector Sources[4] = {(Points[0] + Points[1]) * .5, Points[2], Points[3], Points[2]};
            const int32 Order[4] = {3, 0, 1, 2};
            for (const int32 I : Order)
            {
                if (!ReceiverCurrent()) break;
                if (I != 3 && Snapshot.Payload.FadeAge > 12.0f) continue;
                auto Control = ClientSlots[Slot].Control.Emitters[I];
                ARedFactionWeaponParticleFxActor::SetExternalEmitterFrame(Control, Level, Sources[I], Control.RuntimeSourceDirection);
                if (!ReceiverCurrent()) break;
                const auto Phase = ARedFactionWeaponParticleFxActor::ProcessExternalEmitterControl(Control, true,
                    Snapshot.Payload.FadeAge, ClientRandom, Room,
                    [&](const auto& State)
                    {
                        if (ReceiverCurrent()) Emit(Slot, I, ClientSlots[Slot].Control, Subject, State);
                    }, Level, ReceiverCurrent);
                //Do not replay a completed control phase after a late provider loss.
                if (!LocalCurrent() || !Phase.bPhaseCompleted) break;
                ClientSlots[Slot].Control.Emitters[I] = MoveTemp(Control);
            }
            if (ReceiverCurrent()) UpdateVoice(Snapshot.Control.VoiceHandle, Subject, Snapshot.Payload.VoiceGain);
        }
    }
    void PurgeVisuals()
    {
        for (auto& V : Visuals) { if (V.Actor.IsValid()) V.Actor->Destroy(); V = FVisual(); }
        for (auto& V : DetachedVisuals) if (V.IsValid()) V->Destroy();
        DetachedVisuals.Reset();
    }
};

URedFactionBurnWorldSubsystem::URedFactionBurnWorldSubsystem() = default;
URedFactionBurnWorldSubsystem::URedFactionBurnWorldSubsystem(FVTableHelper& Helper) : Super(Helper) {}
URedFactionBurnWorldSubsystem::~URedFactionBurnWorldSubsystem() = default;
void URedFactionBurnWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection); Impl = MakeUnique<FImpl>(*this);
}
void URedFactionBurnWorldSubsystem::Deinitialize()
{
    if (Impl)
    {
        Impl->bShuttingDown = true;
        Impl->NativeEntityRosterIdentity = 0;
        Impl->NativeEntityHead = Impl->NativeEntityTail = 0;
        Impl->NativeEntityAppendRequests.Reset();
        Impl->Runtime.Reset(*Impl);
        for (int32 I = 0; I < FRedFactionBurnRuntime::Capacity; ++I) Impl->ReleaseClient(I, true);
        Impl->PurgeVisuals();
        TArray<int32> Handles; Impl->Voices.GetKeys(Handles);
        for (int32 Handle : Handles) Impl->StopVoice(Handle);
        Impl.Reset();
    }
    VoiceComponents.Reset(); VoiceStreams.Reset(); Super::Deinitialize();
}
TStatId URedFactionBurnWorldSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionBurnWorldSubsystem, STATGROUP_Tickables);
}
bool URedFactionBurnWorldSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}
URedFactionBurnWorldSubsystem* URedFactionBurnWorldSubsystem::Find(const UObject* Context)
{
    UWorld* World = Context ? Context->GetWorld() : nullptr;
    return World ? World->GetSubsystem<URedFactionBurnWorldSubsystem>() : nullptr;
}
void URedFactionBurnWorldSubsystem::RegisterBody(ARedFactionBrowserCharacter* Body)
{
    if (Impl && Impl->IsAuthority()) Impl->Register(Body);
}
void URedFactionBurnWorldSubsystem::RemoveBody(ARedFactionBrowserCharacter* Body, bool bRetireIdentity)
{
    if (Impl && Impl->IsAuthority())
    {
        Impl->Retire(Body, bRetireIdentity);
        // Cleanup also occurs while the imported simulation clock is paused.
        Impl->Publish();
    }
}
void URedFactionBurnWorldSubsystem::ResetLevel(ARedFactionImportedLevelActor* Level)
{
    if (!Impl || !Level) return;
    if (Impl->ResettingLevel == Level) return;
    Impl->ResettingLevel = Level;
    bool bRetirePublishedLifetime = Level->IsImportedRuntimeGeometryPublished() || Impl->ClockLevel == Level;
    TArray<FRedFactionBurnBodyId> Retiring;
    // Invalidate identities before release callbacks, and never retain array
    // references across callbacks that may register another body.
    for (auto& B : Impl->Bodies)
        if (B.Level == Level)
        {
            Retiring.Add(B.Id);
            Impl->UnlinkNativeEntity(B.Id);
            if (B.Actor.IsValid()) Impl->BodyIds.Remove(B.Actor);
            B.Actor.Reset();
        }
    Impl->DrainNativeEntityAppendRequests();
    Impl->PendingBodies.RemoveAll([Level](const auto& B)
        { return !B.IsValid() || B->GetDecodedBurnLevelActor() == Level; });
    if (Impl->ClockLevel == Level)
    {
        Impl->Runtime.Reset(*Impl); Impl->ClockLevel.Reset();
    }
    for (const auto BodyId : Retiring) Impl->Runtime.Remove(BodyId, *Impl, true);
    for (int32 I = 0; I < FRedFactionBurnRuntime::Capacity; ++I)
        if (Impl->ClientSlots[I].Payload.LevelActor == Level)
        { bRetirePublishedLifetime |= Impl->ClientSlots[I].bReady; Impl->ReleaseClient(I, true); }
    if (bRetirePublishedLifetime && !Impl->IsAuthority())
    {
        Impl->ClientRevisionFloor = FMath::Max(Impl->ClientRevisionFloor, Impl->ClientState.Revision);
        Impl->ClientState.Records.RemoveAll([Level](const auto& P) { return P.LevelActor == Level; });
    }
    // Owned effects also include detached particles whose emitters were freed.
    ARedFactionWeaponParticleFxActor::DestroyOwnedEffects(Level);
    Impl->DetachedVisuals.RemoveAll([](const auto& V) { return !V.IsValid(); });
    Impl->ResettingLevel.Reset();
    Impl->Publish();
}
bool URedFactionBurnWorldSubsystem::IgniteExplicit(ARedFactionBrowserCharacter* Body, AActor* Source, FString& Error)
{
    if (!Impl || !Impl->IsAuthority()) { Error = TEXT("Burn ignition requires world authority."); return false; }
    const auto Target = Impl->Register(Body);
    const auto SourceId = Impl->Register(Cast<ARedFactionBrowserCharacter>(Source));
    const bool Result = Impl->Runtime.IgniteExplicit(Target, SourceId, *Impl, Error);
    Impl->Publish(); return Result;
}
void URedFactionBurnWorldSubsystem::OnFireDamage(ARedFactionBrowserCharacter* Body, AActor* Source, bool bSpread, bool bForced)
{
    if (!Impl || !Impl->IsAuthority()) return;
    const auto Target = Impl->Register(Body);
    const auto SourceId = Impl->Register(Cast<ARedFactionBrowserCharacter>(Source));
    FString Error; Impl->Runtime.OnFireDamage(Target, SourceId, bSpread, bForced, *Impl, Error);
    if (!Error.IsEmpty()) UE_LOG(LogRedFactionBurn, Verbose, TEXT("Burn ignition readiness: %s"), *Error);
    Impl->Publish();
}
void URedFactionBurnWorldSubsystem::TransferAtDeath(ARedFactionBrowserCharacter* Source, ARedFactionBrowserCharacter* Corpse)
{
    if (!Impl || !Impl->IsAuthority()) return;
    const auto Old = Impl->Id(Source);
    if (Source == Corpse)
    {
        const auto* Previous = Impl->Body(Old);
        if (Previous && Previous->bCorpseLifetime) return;
        // In-place logical corpse conversion has a new common-object lifetime.
        // This ownership change also occurs for NONBURNING entities. Burn
        // record availability must not let the old entity ID follow its corpse.
        Impl->BodyIds.Remove(Source);
        if (auto* B = Impl->Body(Old)) B->Actor.Reset();
    }
    const auto Replacement = Impl->Register(Corpse);
    if (Old && Impl->Runtime.Find(Old) != INDEX_NONE)
        Impl->Runtime.Transfer(Old, Replacement, *Impl);
    Impl->Publish();
}
AActor* URedFactionBurnWorldSubsystem::GetIgnitionSource(ARedFactionBrowserCharacter* Body) const
{
    return Impl ? Impl->Actor(Impl->Runtime.GetIgnitionSource(Impl->Id(Body))) : nullptr;
}
bool URedFactionBurnWorldSubsystem::IsBurning(ARedFactionBrowserCharacter* Body) const
{
    return Impl && Impl->Runtime.Find(Impl->Id(Body)) != INDEX_NONE;
}
bool URedFactionBurnWorldSubsystem::GetNativeSimulationMilliseconds(int32& OutMilliseconds) const
{
    FRedFactionNativeEmitterClockSample Clock;
    FString Error;
    if (!TryCaptureRedFactionNativeEmitterClock(this, Clock, Error)) return false;
    OutMilliseconds = Clock.GameMilliseconds;
    return true;
}
bool URedFactionBurnWorldSubsystem::GetOriginalAILateralOffset(ARedFactionBrowserCharacter* Character, float& OutOffset)
{
    if (!Impl || Impl->bShuttingDown || !Impl->IsAuthority()) return false;
    // 4033C0 consumes the literal table at661218 once per Entity AI creation.
    // This world lifetime is an explicit host owner for RF's process global
    // counter; level teardown does not restart the sequence in the same world.
    const auto Id = Impl->Register(Character);
    const auto* Body = Impl->Body(Id);
    if (!Body || !Body->bOriginalAIInitialized) return false;
    OutOffset = Body->OriginalAILateralOffset;
    return true;
}
bool URedFactionBurnWorldSubsystem::CaptureCommonBodyIdentity(
    const ARedFactionBrowserCharacter* Character, uint64& OutIdentity) const
{
    OutIdentity = 0;
    if (!Impl || Impl->bShuttingDown || !Impl->IsAuthority() || !IsValid(Character) ||
        Character->GetWorld() != GetWorld()) return false;
    const auto Identity = Impl->Id(Character);
    if (!Identity || Impl->Actor(Identity) != Character) return false;
    OutIdentity = Identity;
    return true;
}

uint64 URedFactionBurnWorldSubsystem::GetCommonBodyRegistryIdentity() const
{
    return Impl && !Impl->bShuttingDown ? Impl->NativeEntityRosterIdentity : 0;
}

bool URedFactionBurnWorldSubsystem::IsCommonBodyIdentityCurrent(
    const ARedFactionBrowserCharacter* Character, const uint64 Identity) const
{
    if (!Impl || Impl->bShuttingDown || !Impl->NativeEntityRosterIdentity || !Character || !Identity) return false;
    const auto* Current = Impl->Body(Identity);
    return Current && Current->Actor.Get() == Character && Impl->Id(Character) == Identity;
}

bool URedFactionBurnWorldSubsystem::ResolveCommonBodyIdentity(
    const uint64 Identity, ARedFactionBrowserCharacter*& OutBody, int32& OutNativeType) const
{
    OutBody = nullptr;
    OutNativeType = INDEX_NONE;
    if (!Impl || Impl->bShuttingDown || !Impl->IsAuthority() || !Identity) return false;
    // Issued IDs remain known after Tick prunes retired records. The monotonic
    // allocation frontier supplies that history without retaining actor shells.
    // Never look up a retired actor's replacement ID.
    if (Identity >= Impl->NextBodyId) return false;
    OutBody = Impl->Actor(Identity);
    if (OutBody)
    {
        if (OutBody->IsA<ARedFactionCorpseActor>()) OutNativeType = 7;
        else if (OutBody->IsMultiplayerCorpse())
        {
            // In-place logical conversion has a fresh lifetime, but lacks the
            // dedicated native type7 ownership represented by CorpseActor.
            OutBody = nullptr;
            return false;
        }
        else OutNativeType = 0;
    }
    return true;
}
ERedFactionNativeEntityRosterStatus URedFactionBurnWorldSubsystem::MarkNativeEntityConstructionPending(
    ARedFactionBrowserCharacter* Character, const uint64 ExpectedIdentity, FString& Error)
{
    using E = ERedFactionNativeEntityRosterStatus;
    if (!Impl || !Impl->IsAuthority() || !ExpectedIdentity || !IsValid(Character))
    { Error = TEXT("Native entity construction requires a registered authority common lifetime."); return E::Unavailable; }
    const uint64 Registry = Impl->NativeEntityRosterIdentity;
    if (Impl->Actor(ExpectedIdentity) != Character || !Impl || Impl->NativeEntityRosterIdentity != Registry)
    { Error = TEXT("The entity constructor's common lifetime changed."); return E::OwnerChanged; }
    auto* B = Impl->Body(ExpectedIdentity);
    if (!B || Impl->Id(Character) != ExpectedIdentity)
    { Error = TEXT("The entity constructor's common identity is no longer current."); return E::OwnerChanged; }
    if (B->bCorpseLifetime || Character->IsA<ARedFactionCorpseActor>() || Character->IsMultiplayerCorpse())
    { Error = TEXT("Type7 has no admitted native entity-list constructor hook."); return E::Unavailable; }
    if (!B->bEntityAppendRequested)
    { B->bEntityAppendRequested = true; Impl->NativeEntityAppendRequests.Add(ExpectedIdentity); }
    Error.Reset(); return E::Ready;
}

ERedFactionNativeEntityRosterStatus URedFactionBurnWorldSubsystem::CompleteNativeEntityConstruction(
    ARedFactionBrowserCharacter* Character, const uint64 ExpectedIdentity, FString& Error)
{
    using E = ERedFactionNativeEntityRosterStatus;
    if (!Impl || !Impl->IsAuthority() || !ExpectedIdentity || !IsValid(Character))
    { Error = TEXT("Native entity completion requires its registered authority common lifetime."); return E::Unavailable; }
    const uint64 Registry = Impl->NativeEntityRosterIdentity;
    if (Impl->Actor(ExpectedIdentity) != Character || !Impl || Impl->NativeEntityRosterIdentity != Registry)
    { Error = TEXT("The entity completion common lifetime changed."); return E::OwnerChanged; }
    auto* B = Impl->Body(ExpectedIdentity);
    if (!B || Impl->Id(Character) != ExpectedIdentity)
    { Error = TEXT("The completed native entity identity was retired."); return E::OwnerChanged; }
    if (!B->bEntityAppendRequested)
    { Error = TEXT("The native entity append request order was never captured."); return E::Unavailable; }
    if (B->bCorpseLifetime || Character->IsA<ARedFactionCorpseActor>() || Character->IsMultiplayerCorpse())
    { Error = TEXT("Type7 entity-list completion is unavailable."); return E::Unavailable; }
    B->bEntityCompletionRequested = true;
    Impl->DrainNativeEntityAppendRequests();
    Error.Reset(); return E::Ready;
}

ERedFactionNativeEntityRosterStatus URedFactionBurnWorldSubsystem::CaptureNativeEntityRoster(
    ARedFactionImportedLevelActor* Level, FRedFactionNativeEntityRosterLease& OutLease,
    uint64& First, FString& Error) const
{
    using E = ERedFactionNativeEntityRosterStatus;
    First = 0;
    if (!Impl || !Impl->IsAuthority() || !IsValid(Level))
    { Error = TEXT("The native entity-list authority/source owner is unavailable."); return E::Unavailable; }
    if (!OutLease.RegistryIdentity)
    {
        OutLease.Registry = const_cast<URedFactionBurnWorldSubsystem*>(this);
        OutLease.RegistryIdentity = Impl->NativeEntityRosterIdentity;
        OutLease.Level = Level; OutLease.World = GetWorld();
        OutLease.Generation = Level->GetImportedLevelGeneration();
        OutLease.Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
        OutLease.ImportLease = Level->CaptureNativeMissionImportLease();
    }
    if (OutLease.Level.Get() != Level || OutLease.Registry.Get() != this)
    { Error = TEXT("An entity scan cannot adopt a different roster cohort."); return E::OwnerChanged; }
    if (!OutLease.Install.IsValid() && OutLease.World.IsValid())
    {
        auto* Instance = OutLease.World->GetGameInstance();
        auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
        if (IsValid(Install) && OutLease.ImportLease &&
            reinterpret_cast<UPTRINT>(Install) == OutLease.ImportLease->SourceIdentity.SubsystemIdentity)
            OutLease.Install = Install;
    }
    const auto Status = Impl->CheckNativeEntityRosterLease(OutLease, Error);
    if (Status != E::Ready) return Status;
    First = Impl->NativeEntityHead;
    Error.Reset(); return E::Ready;
}

ERedFactionNativeEntityRosterStatus URedFactionBurnWorldSubsystem::ResolveNativeEntity(
    const FRedFactionNativeEntityRosterLease& Lease, const uint64 Key,
    TWeakObjectPtr<ARedFactionBrowserCharacter>& OutActor, FString& Error) const
{
    using E = ERedFactionNativeEntityRosterStatus;
    OutActor.Reset();
    if (!Impl) { Error = TEXT("The entity registry was retired."); return E::OwnerChanged; }
    auto Status = Impl->CheckNativeEntityRosterLease(Lease, Error);
    if (Status != E::Ready) return Status;
    const auto* Found = Impl->Body(Key);
    if (!Found || !Found->bEntityLinked || !Key)
    { Error = TEXT("The current native entity-list node was retired."); return E::OwnerChanged; }
    const auto Snapshot = *Found;
    auto* Character = Impl->Actor(Key);
    if (!Impl) { Error = TEXT("The entity registry changed during resolution."); return E::OwnerChanged; }
    Status = Impl->CheckNativeEntityRosterLease(Lease, Error);
    if (Status != E::Ready) return Status;
    const auto* Current = Impl->Body(Key);
    if (!Current || !Current->bEntityLinked || Current->Actor != Snapshot.Actor || Current->Level != Snapshot.Level ||
        Current->AuthoredUid != Snapshot.AuthoredUid || Impl->Id(Character) != Key)
    { Error = TEXT("The native entity node/common lifetime changed during resolution."); return E::OwnerChanged; }
    if (!IsValid(Character) || Character != Snapshot.Actor.Get())
    { Error = TEXT("The native entity body/source provider is unavailable."); return E::Unavailable; }
    OutActor = Character; Error.Reset(); return E::Ready;
}

ERedFactionNativeEntityRosterStatus URedFactionBurnWorldSubsystem::GetNativeEntityNext(
    const FRedFactionNativeEntityRosterLease& Lease, const uint64 CurrentKey,
    uint64& Next, FString& Error) const
{
    using E = ERedFactionNativeEntityRosterStatus;
    Next = 0;
    TWeakObjectPtr<ARedFactionBrowserCharacter> Character;
    const auto Status = ResolveNativeEntity(Lease, CurrentKey, Character, Error);
    if (Status != E::Ready) return Status;
    const auto* Current = Impl ? Impl->Body(CurrentKey) : nullptr;
    if (!Current || !Current->bEntityLinked || Current->Actor != Character)
    { Error = TEXT("The native entity cursor lifetime changed at loop bottom."); return E::OwnerChanged; }
    Next = Current->EntityNext; //AFTER all candidate work/callbacks, not a cached array successor.
    if (Next)
    {
        const auto* Following = Impl->Body(Next);
        if (!Following || !Following->bEntityLinked || Following->EntityPrevious != CurrentKey)
        { Error = TEXT("The native entity-list successor is unavailable."); return E::OwnerChanged; }
    }
    Error.Reset(); return E::Ready;
}

void URedFactionBurnWorldSubsystem::ReceivePresentation(const FRedFactionBurnPresentationState& State)
{
    if (!Impl || Impl->IsAuthority() || State.Revision <= Impl->ClientRevisionFloor ||
        State.Revision < Impl->ClientState.Revision || !FImpl::ValidPayload(State)) return;
    if (State.Revision == Impl->ClientState.Revision && State.Records == Impl->ClientState.Records) return;
    Impl->ClientState = State;
}
void URedFactionBurnWorldSubsystem::Tick(float Delta)
{
    if (!Impl || !FMath::IsFinite(Delta) || Delta < 0) return;
    if (!Impl->IsAuthority())
        if (const auto* State = GetWorld()->GetGameState<ARedFactionMultiplayerGameState>())
            ReceivePresentation(State->GetBurnPresentationState());
    if (Impl->IsAuthority())
    {
        //Keep every unprocessed request visible during registration callbacks;
        //a moved/cleared queue would expose a false known-empty entity list.
        const auto Pending = Impl->PendingBodies;
        for (const auto& Body : Pending) if (Body.IsValid()) Impl->Register(Body.Get());
        Impl->PendingBodies.RemoveAll([](const auto& Body) { return !Body.IsValid(); });
        // Retired identities never resolve again. Their numeric IDs need no
        // tombstone allocation: ignition-source handles resolve as anonymous.
        TArray<FRedFactionBurnBodyId> RetiredEntityNodes;
        for (const auto& B : Impl->Bodies) if (!B.Actor.IsValid()) RetiredEntityNodes.Add(B.Id);
        for (const auto Key : RetiredEntityNodes) Impl->UnlinkNativeEntity(Key);
        Impl->DrainNativeEntityAppendRequests();
        Impl->Bodies.RemoveAll([](const auto& B) { return !B.Actor.IsValid(); });
        for (auto It = Impl->BodyIds.CreateIterator(); It; ++It)
            if (!It.Key().IsValid()) It.RemoveCurrent();
        // Host GI teardown is independent of native room/time availability.
        // Revoke logical records before either pause or clock can defer Tick.
        Impl->RetireRevokedEmitterPools();
    }
    if (Impl->ClockLevel.IsValid() && Impl->ClockLevel->IsImportedWorldPaused()) return;
    if (!Impl->IsAuthority())
        for (const auto& P : Impl->ClientState.Records)
            if (IsValid(P.LevelActor.Get()) && P.LevelActor->IsImportedWorldPaused()) return;
    ++Impl->Frame;
    if (Impl->IsAuthority())
    {
        int32 NowMilliseconds = 0;
        if (GetNativeSimulationMilliseconds(NowMilliseconds)) Impl->Runtime.Tick(Delta, NowMilliseconds, *Impl);
        Impl->Publish();
    }
    else
    {
        Impl->TickClient(Delta);
    }
    for (auto& V : Impl->Visuals) if (V.Actor.IsValid()) V.Actor->AdvanceManualBurnParticles(Delta);
    Impl->DetachedVisuals.RemoveAll([](const auto& V) { return !V.IsValid(); });
}
