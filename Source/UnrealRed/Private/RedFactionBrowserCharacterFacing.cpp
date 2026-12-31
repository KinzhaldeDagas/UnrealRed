#include "RedFactionBrowserCharacter.h"
#include "RedFactionNativeMaterialTable.h"
#include "RedFactionNativeGameConstants.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionNativeEmitterClockSubsystem.h"
#include "RedFactionNativeMissionImportLease.h"
#include "RedFactionNativeConstructorRoom.h"
#include "RedFactionNativeGeometryShapeSweep.h"
#include "RedFactionNativeGeometryWorldContacts.h"
#include "RedFactionOriginalPhysicalSpheres.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionOriginalFacing.h"
#include "RedFactionOriginalSpring.h"
#include "RedFactionOriginalContactResponse.h"
#include "RedFactionPushRegion.h"
#include "RedFactionOriginalContactDispatch.h"
#include "RedFactionOriginalFacingPhase.h"
#include "RedFactionVirtualFileSourceIdentity.h"

// This is one COMMON-body resource, independent of AI, audio, inventory and
// render-wrapper resets. The core cell is the sole mutable native pose owner.
struct FRedFactionCharacterNativeFacingOwner
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TWeakObjectPtr<URedFactionBurnWorldSubsystem> Registry;
    TWeakObjectPtr<URedFactionInstallSubsystem> Install;
    TSharedPtr<const FRedFactionNativeMissionImportLease> Import;
    FRedFactionVirtualFileSourceIdentity Source;
    FString ClassName, LogicalMesh;
    uint64 RegistryIdentity = 0, CommonIdentity = 0, Publication = 0;
    int64 Generation = 0, SourceUid = 0;
    bool bImported = false, bPreparing = false, bRetired = false, bLateSeedReady = false;
    RedFactionOriginalFacing::TKnown<float> AuthoredFieldOfView840;
    bool bAuthoredFieldOfViewApplied = false;
    RedFactionOriginalFacing::TKnown<FVector3f> ConstructorPositionRF;
    RedFactionOriginalFacing::TKnown<bool> ConstructorPositionFinal;
    bool bConstructorHostPositionPending = false;
    FVector3f ConstructorHostPositionRF = FVector3f::ZeroVector;
    bool bConstructorSweepCompleted = false, bConstructorSweepHit = false;
    uint64 ConstructorSweepRevision = 0;
    FVector3f ConstructorSweepPositionRF = FVector3f::ZeroVector;
    TSharedPtr<const FRedFactionNativeConstructorRoomReceipt> ConstructorSweepRoom;
    uint64 AcknowledgedPhysicalAttempt = 0, BirthPhysicalAttempt = 0;
    bool bBirthPhaseKnown = false;
    TSharedPtr<const RedFactionNativeMaterials::FTable> MaterialTable;
    bool bMaterialReadActive = false;
    TSharedPtr<const RedFactionNativeGameConstants::FValues> GameConstants;
    bool bGameConstantsReadActive = false;
    TSharedPtr<RedFactionOriginalFacing::FState> Cell;
    TSharedPtr<RedFactionOriginalFacing::FSteeringRequest> Steering;
    FVector3f SteeringDestination = FVector3f::ZeroVector;
};

//A completed native flag write belongs to COMMON, independently of lazy
//physical/view construction. Never recapture an old write into a new body ID.
struct FRedFactionCharacterNativeCommonProtectionOwner
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<URedFactionBurnWorldSubsystem> Registry;
    uint64 RegistryIdentity=0, CommonIdentity=0;
    bool Protected=false, bKnown=false;
};

// One constructor flag seed belongs to one COMMON allocation. This receipt
// contains ownership only: bMissionDamageProtected remains the presenter value.
struct FRedFactionCharacterNativeClassProtectionSeed
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<URedFactionBurnWorldSubsystem> Registry;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    uint64 RegistryIdentity=0, CommonIdentity=0;
    int64 SourceUid=0, LevelGeneration=0;
    FString ClassName;
    float ClassLife=0;
    bool bImported=false;
    TSharedPtr<FRedFactionCharacterNativeCommonProtectionOwner> ProtectionRequestAtSeed;
};

bool ARedFactionBrowserCharacter::RefreshDecodedClassDamageProtection(
    const bool bAllowUnregisteredBirth, FString& OutError, const bool bRequireCommonOwner)
{
    return RefreshDecodedCommonProtection(bAllowUnregisteredBirth,OutError,bRequireCommonOwner,false);
}

bool ARedFactionBrowserCharacter::RefreshDecodedCommonDamageAdmission(FString& OutError)
{
    return RefreshDecodedCommonProtection(false,OutError,true,true);
}

bool ARedFactionBrowserCharacter::RefreshDecodedCommonProtection(
    const bool bAllowUnregisteredBirth, FString& OutError, const bool bRequireCommonOwner,
    const bool bAdmissionRead)
{
    if (IsMultiplayerCorpse() || MultiplayerCorpsePresentationSnapshot.bDedicatedType7)
    {
        OutError=TEXT("Entity constructor protection does not own dedicated corpse flags.");
        return false;
    }
    const auto Request=NativeCommonProtectionOwner;
    const auto Seed=NativeClassProtectionSeed;
    const auto Facing=NativeFacingOwner;
    const auto FlagCell=Facing?Facing->Cell:TSharedPtr<RedFactionOriginalFacing::FState>();
    const uint64 FlagRevision=FlagCell?FlagCell->Revision:0;
    const uint64 FlagIdentity=FlagCell?FlagCell->Identity:0;
    const bool FlagConstructed=FlagCell && FlagCell->bConstructed;
    const bool FlagRetired=FlagCell && FlagCell->bRetired;
    const uint32 FlagKnownMask=FlagCell?FlagCell->Values.CommonFlags124KnownMask:0;
    const uint32 FlagValue=FlagCell?FlagCell->Values.CommonFlags124:0;
    const auto FlagLevel=Facing?Facing->Level:TWeakObjectPtr<ARedFactionImportedLevelActor>();
    const int64 FlagGeneration=Facing?Facing->Generation:0;
    const int64 FlagSourceUid=Facing?Facing->SourceUid:0;
    const bool FlagImported=Facing && Facing->bImported;
    const FString FlagClassName=Facing?Facing->ClassName:FString();
    const uint64 Visual=CharacterVisualLoadSerial;
    const auto BoundLevel=PreviewEnemyLevelActor;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> RespawnLevel=RespawnPresentationSnapshot.LevelActor.Get();
    const bool Imported=bPreviewEnemyHasOriginalSourceEntity;
    const int64 SourceUid=PreviewEnemySourceEntityUid;
    const FString ClassName=CharacterMetadata.NativeEntityClassName;
    const float ClassLife=CharacterMetadata.ClassMaximumLife;
    const bool ClassKnown=CharacterMetadata.bHasNativeClassMaximumLife;
    const bool ClassAvailable=ClassKnown && !ClassName.IsEmpty() && FMath::IsFinite(ClassLife);
    const bool BeforeProtected=bMissionDamageProtected;
    const TWeakObjectPtr<UWorld> World=GetWorld();
    const auto Current=[&]()
    {
        return NativeCommonProtectionOwner.Get()==Request.Get() &&
            NativeClassProtectionSeed.Get()==Seed.Get() && NativeFacingOwner.Get()==Facing.Get() &&
            CharacterVisualLoadSerial==Visual && PreviewEnemyLevelActor.Get()==BoundLevel.Get() &&
            RespawnPresentationSnapshot.LevelActor.Get()==RespawnLevel.Get() && bPreviewEnemyHasOriginalSourceEntity==Imported &&
            PreviewEnemySourceEntityUid==SourceUid && CharacterMetadata.NativeEntityClassName==ClassName &&
            CharacterMetadata.bHasNativeClassMaximumLife==ClassKnown &&
            FMemory::Memcmp(&CharacterMetadata.ClassMaximumLife,&ClassLife,sizeof(ClassLife))==0 &&
            bMissionDamageProtected==BeforeProtected && !IsMultiplayerCorpse() &&
            !MultiplayerCorpsePresentationSnapshot.bDedicatedType7 && !bRuntimeMemoryReleased && !IsActorBeingDestroyed() &&
            World.IsValid() && !World->bIsTearingDown;
    };
    const auto Fail=[&](const TCHAR* Diagnostic) { OutError=Diagnostic; return false; };
    if (!Current() || (!bAdmissionRead && !ClassAvailable))
        return Fail(TEXT("The class-protection constructor source or actor was superseded/unavailable."));
    const TWeakObjectPtr<URedFactionBurnWorldSubsystem> RegistryOwner=URedFactionBurnWorldSubsystem::Find(this);
    auto* Registry=RegistryOwner.Get();
    if (!Current())return Fail(TEXT("The class-protection registry read superseded its constructor owner."));
    const uint64 Incarnation=Registry?Registry->GetCommonBodyRegistryIdentity():0;
    uint64 Identity=0;
    const bool Captured=Registry && Registry->CaptureCommonBodyIdentity(this,Identity);
    if (!Current())return Fail(TEXT("The class-protection identity read superseded its constructor owner."));
    const auto SameRegistry=[&](const auto& Owner)
    {
        return Owner && Owner->World.Get()==World.Get() && Owner->Registry.Get()==Registry &&
            RegistryOwner.IsValid() && IsValid(Registry) && Incarnation && Owner->RegistryIdentity==Incarnation;
    };
    const auto CurrentIdentity=[&](const uint64 Value)
    {
        return RegistryOwner.IsValid() && IsValid(Registry) && Incarnation && Value &&
            Registry->GetCommonBodyRegistryIdentity()==Incarnation &&
            Registry->IsCommonBodyIdentityCurrent(this,Value);
    };
    // Capture can temporarily fail at a callback provider while the pure
    // registry mapping still proves an already held allocation identity.
    if (!Captured)
    {
        if (SameRegistry(Request) && Request->bKnown && CurrentIdentity(Request->CommonIdentity))
            Identity=Request->CommonIdentity;
        else if (SameRegistry(Seed) && CurrentIdentity(Seed->CommonIdentity))
            Identity=Seed->CommonIdentity;
        else if (SameRegistry(Facing) && !Facing->bRetired && CurrentIdentity(Facing->CommonIdentity))
            Identity=Facing->CommonIdentity;
    }
    if (Captured && !CurrentIdentity(Identity))
        return Fail(TEXT("The captured class-protection COMMON identity is no longer current."));

    const TWeakObjectPtr<ARedFactionImportedLevelActor> LevelOwner=Imported?GetDecodedBurnLevelActor():nullptr;
    auto* Level=LevelOwner.Get();
    if (!Current())return Fail(TEXT("The class-protection level read superseded its constructor owner."));
    const int64 Generation=Level?Level->GetImportedLevelGeneration():0;
    bool HasOverride=false,Protected=false;
    const bool Canonical=Imported && Level &&
        Level->CaptureImportedCommonProtectionOverride(this,HasOverride,Protected);
    if (!Current())return Fail(TEXT("The canonical class-protection read superseded its constructor owner."));
    // Complete all callback-capable World reads before checking the canonical
    // last writer again. A callback may replace a UID/generation binding.
    const auto* ActualLevel=Imported?GetDecodedBurnLevelActor():nullptr;
    if (!Current() || ActualLevel!=Level ||
        (Level && (!LevelOwner.IsValid() || Level->IsActorBeingDestroyed())) ||
        (Registry && (!RegistryOwner.IsValid() || !IsValid(Registry))))
        return Fail(TEXT("The class-protection providers changed before their final World read."));
    const auto* ActualWorld=GetWorld();
    if (!Current() || ActualWorld!=World.Get() ||
        (Registry && (!RegistryOwner.IsValid() || !IsValid(Registry) ||
            Registry->GetCommonBodyRegistryIdentity()!=Incarnation)) ||
        (Identity && !CurrentIdentity(Identity)) ||
        (Level && (!LevelOwner.IsValid() || Level->IsActorBeingDestroyed() ||
            Level->GetImportedLevelGeneration()!=Generation)))
        return Fail(TEXT("The class-protection constructor cohort changed before publication."));
    if (Canonical && !Level->IsImportedCommonProtectionOverrideCurrent(this,HasOverride,Protected))
        return Fail(TEXT("The canonical class-protection last writer changed before publication."));
    if (Imported && Identity && !Canonical)
        return Fail(TEXT("The registered imported COMMON has no current canonical protection owner."));

    if (bRequireCommonOwner && !Identity && !Canonical)
        return Fail(TEXT("The class-protection gameplay gate requires a current COMMON owner."));

    const bool MatchingSeed=SameRegistry(Seed) && Identity && Seed->CommonIdentity==Identity;
    const bool CompletedWrite=SameRegistry(Request) && Request->bKnown && Identity &&
        Request->CommonIdentity==Identity && CurrentIdentity(Identity);
    if (bAdmissionRead)
    {
        // COMMON bit4 is mutable independently of constructor/class resources.
        // Reading a proven last writer must not create a constructor receipt or
        // pretend that missing class metadata has become available.
        bool HaveValue=false;
        bool KnownValue=BeforeProtected;
        if (Canonical && HasOverride) { HaveValue=true;KnownValue=Protected; }
        else if (CompletedWrite) { HaveValue=true;KnownValue=Request->Protected; }
        else if (SameRegistry(Facing) && !Facing->bRetired && Identity &&
            Facing->CommonIdentity==Identity && FlagSourceUid==SourceUid && FlagImported==Imported &&
            (ClassName.IsEmpty() || FlagClassName==ClassName) && FlagLevel.IsValid() &&
            !FlagLevel->IsActorBeingDestroyed() && FlagLevel->GetImportedLevelGeneration()==FlagGeneration &&
            (!Imported || (FlagLevel.Get()==Level && FlagGeneration==Generation)))
        {
            // The native cell is the mutable COMMON flag owner. Read only its
            // ingress value; callback-completed/replaced cells require retry.
            if (Facing->Cell.Get()!=FlagCell.Get() || Facing->Level.Get()!=FlagLevel.Get() ||
                Facing->Generation!=FlagGeneration || Facing->SourceUid!=FlagSourceUid ||
                Facing->bImported!=FlagImported || Facing->ClassName!=FlagClassName ||
                (FlagCell && (FlagCell->Revision!=FlagRevision || FlagCell->Identity!=FlagIdentity ||
                    FlagCell->bConstructed!=FlagConstructed || FlagCell->bRetired!=FlagRetired ||
                    FlagCell->Values.CommonFlags124KnownMask!=FlagKnownMask ||
                    FlagCell->Values.CommonFlags124!=FlagValue)))
                return Fail(TEXT("The native COMMON flag cell changed during its admission read."));
            if (FlagCell && FlagConstructed && !FlagRetired && FlagIdentity==Identity && (FlagKnownMask&4u))
            {
                HaveValue=true;
                KnownValue=(FlagValue&4u)!=0;
            }
            else if (FlagCell && FlagConstructed && Request && !Request->bKnown)
                return Fail(TEXT("The constructed COMMON flag was invalidated by an unproven write."));
        }
        if (!HaveValue && !ClassAvailable && MatchingSeed && Seed->bImported==Imported &&
            Seed->SourceUid==SourceUid && Seed->Level.Get()==Level && Seed->LevelGeneration==Generation &&
            (ClassName.IsEmpty() || Seed->ClassName==ClassName) &&
            Request.Get()==Seed->ProtectionRequestAtSeed.Get())
        {
            HaveValue=true;
        }
        if (HaveValue)
        {
            if (!Current() || (Canonical &&
                !Level->IsImportedCommonProtectionOverrideCurrent(this,HasOverride,Protected)))
                return Fail(TEXT("The COMMON damage-admission last writer changed before publication."));
            bMissionDamageProtected=KnownValue;
            OutError.Reset();
            return true;
        }
        if (!ClassAvailable)
            return Fail(TEXT("COMMON damage admission has no proven flag value or available constructor class."));
    }
    if (!ClassAvailable)
        return Fail(TEXT("The class-protection constructor resources are unavailable."));

    if (MatchingSeed && (Seed->ClassName!=ClassName || Seed->ClassLife!=ClassLife ||
        Seed->bImported!=Imported || Seed->SourceUid!=SourceUid ||
        Seed->Level.Get()!=Level || Seed->LevelGeneration!=Generation))
        return Fail(TEXT("A seeded COMMON cannot adopt another class/source constructor."));
    bool Value=BeforeProtected;
    if (Canonical && HasOverride)
    {
        Value=Protected;
    }
    else if (CompletedWrite)
    {
        Value=Request->Protected;
    }
    else if (Identity)
    {
        if (!MatchingSeed) Value=ClassLife<0.0f;
        else if (Request && !Request->bKnown && Request.Get()!=Seed->ProtectionRequestAtSeed.Get())
            return Fail(TEXT("A failed protection request leaves the existing COMMON flag unavailable."));
        // A repeated visual/registry refresh never replays the constructor.
    }
    else
    {
        // Resource bootstrap can precede both BeginPlay registration and the
        // imported UID binding. This is a provisional constructor presenter,
        // never proof that a native COMMON has been allocated/published.
        const bool SameProvisional=Seed && Seed->CommonIdentity==0 &&
            Seed->World.Get()==World.Get() && Seed->Registry.Get()==Registry &&
            Seed->RegistryIdentity==Incarnation && Seed->ClassName==ClassName && Seed->ClassLife==ClassLife &&
            Seed->bImported==Imported && Seed->SourceUid==SourceUid && Seed->Level.Get()==Level &&
            Seed->LevelGeneration==Generation;
        if (SameProvisional && Request.Get()==Seed->ProtectionRequestAtSeed.Get())
        {
            Value=BeforeProtected;
        }
        else
        {
            if (!bAllowUnregisteredBirth || Seed || (Request && Request->bKnown) ||
                (Facing && Facing->Cell && Facing->Cell->bConstructed))
                return Fail(TEXT("The class-protection seed has no proven fresh unregistered birth."));
            Value=ClassLife<0.0f;
        }
    }
    // A canonical logical COMMON override can be valid before physical capture.
    // It is re-read on the registered allocation instead of becoming a fake ID.
    if (!Current() || (Canonical &&
        !Level->IsImportedCommonProtectionOverrideCurrent(this,HasOverride,Protected)))
        return Fail(TEXT("The class-protection constructor changed at its publication fence."));
    if (!MatchingSeed && (Identity || !Seed))
    {
        auto Next=MakeShared<FRedFactionCharacterNativeClassProtectionSeed>();
        Next->World=World;Next->Registry=Registry;Next->Level=Level;
        Next->RegistryIdentity=Incarnation;Next->CommonIdentity=Identity;
        Next->SourceUid=SourceUid;Next->LevelGeneration=Generation;
        Next->ClassName=ClassName;Next->ClassLife=ClassLife;Next->bImported=Imported;
        Next->ProtectionRequestAtSeed=Request;
        NativeClassProtectionSeed=MoveTemp(Next);
    }
    bMissionDamageProtected=Value;
    OutError.Reset();
    return true;
}

void ARedFactionBrowserCharacter::SetMissionDamageProtected(const bool Protected)
{
    const auto Previous=NativeCommonProtectionOwner;
    const auto Seed=NativeClassProtectionSeed;
    const auto BoundLevel=PreviewEnemyLevelActor;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> RespawnLevel=RespawnPresentationSnapshot.LevelActor.Get();
    bMissionDamageProtected=Protected;
    const TSharedPtr<FRedFactionCharacterNativeCommonProtectionOwner> Request=MakeShared<FRedFactionCharacterNativeCommonProtectionOwner>();
    NativeCommonProtectionOwner=Request; //Cancel earlier reentrant captures.
    const auto Expected=NativeFacingOwner;
    const bool Imported=bPreviewEnemyHasOriginalSourceEntity;
    const int64 SourceUid=PreviewEnemySourceEntityUid;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> ProtectionLevelOwner=Imported?GetDecodedBurnLevelActor():nullptr;
    auto* ProtectionLevel=ProtectionLevelOwner.Get();
    const int64 ProtectionGeneration=ProtectionLevel?ProtectionLevel->GetImportedLevelGeneration():0;
    const bool CanonicalWrite=!Imported || (NativeCommonProtectionOwner.Get()==Request.Get() &&
        NativeFacingOwner.Get()==Expected.Get() && NativeClassProtectionSeed.Get()==Seed.Get() &&
        bPreviewEnemyHasOriginalSourceEntity==Imported &&
        PreviewEnemySourceEntityUid==SourceUid && !bRuntimeMemoryReleased && !IsActorBeingDestroyed() &&
        ProtectionLevel && ProtectionLevel->RecordImportedCommonProtectionWrite(this,Protected));
    const TWeakObjectPtr<UWorld> World=GetWorld();
    const TWeakObjectPtr<URedFactionBurnWorldSubsystem> RegistryOwner=URedFactionBurnWorldSubsystem::Find(this);
    auto* Registry=RegistryOwner.Get();
    const uint64 Incarnation=Registry?Registry->GetCommonBodyRegistryIdentity():0;
    uint64 Identity=0;
    const bool Captured=Registry && Registry->CaptureCommonBodyIdentity(this,Identity);
    // A missing callback capture is not loss of the COMMON allocation when
    // a held receipt and the registry's pure mapping still prove its identity.
    // Flag writes therefore do not depend on lazy facing-cell construction.
    const auto HeldCurrent=[&](const auto& Owner)
    {
        return Owner && Owner->World.Get()==World.Get() && Owner->Registry.Get()==Registry &&
            RegistryOwner.IsValid() && IsValid(Registry) && Incarnation &&
            Owner->RegistryIdentity==Incarnation && Owner->CommonIdentity &&
            Registry->GetCommonBodyRegistryIdentity()==Incarnation &&
            Registry->IsCommonBodyIdentityCurrent(this,Owner->CommonIdentity);
    };
    bool HeldScope=false;
    if (!Captured && CanonicalWrite)
    {
        if (Expected && !Expected->bRetired && HeldCurrent(Expected))
            Identity=Expected->CommonIdentity;
        else if (HeldCurrent(Seed))Identity=Seed->CommonIdentity;
        else if (Previous && Previous->bKnown && HeldCurrent(Previous))Identity=Previous->CommonIdentity;
        HeldScope=Identity!=0;
    }
    const auto Current=[&]()
    {
        return NativeCommonProtectionOwner.Get()==Request.Get() && NativeFacingOwner.Get()==Expected.Get() &&
            NativeClassProtectionSeed.Get()==Seed.Get() && PreviewEnemyLevelActor.Get()==BoundLevel.Get() &&
            RespawnPresentationSnapshot.LevelActor.Get()==RespawnLevel.Get() && bPreviewEnemyHasOriginalSourceEntity==Imported &&
            PreviewEnemySourceEntityUid==SourceUid &&
            !bRuntimeMemoryReleased && !IsActorBeingDestroyed() && World.IsValid() && !World->bIsTearingDown &&
            RegistryOwner.IsValid() && IsValid(Registry) && Incarnation &&
            Registry->GetCommonBodyRegistryIdentity()==Incarnation &&
            CanonicalWrite && (Captured || HeldScope) && Identity && Registry->IsCommonBodyIdentityCurrent(this,Identity) &&
            (!Expected || (!Expected->bRetired && Expected->CommonIdentity==Identity &&
                Expected->Registry.Get()==Registry && Expected->RegistryIdentity==Incarnation &&
                Expected->World.Get()==World.Get() && Expected->Cell && Expected->Cell->Identity==Identity && !Expected->Cell->bRetired));
    };
    const auto* ActualLevel=Imported?GetDecodedBurnLevelActor():nullptr;
    const auto* ActualWorld=GetWorld();
    // The registry allocation can survive an imported UID/generation rebind.
    // Recheck the logical last writer only after all callback-capable reads.
    const bool CanonicalCurrent=!Imported || (ActualLevel==ProtectionLevel &&
        ProtectionLevelOwner.IsValid() && !ProtectionLevel->IsActorBeingDestroyed() &&
        ProtectionLevel->GetImportedLevelGeneration()==ProtectionGeneration &&
        ProtectionLevel->IsImportedCommonProtectionOverrideCurrent(this,true,Protected));
    if (!Current() || ActualWorld!=World.Get() || !CanonicalCurrent)
    {
        //An attempted write without its current COMMON cannot leave an old
        //known flag usable when a temporary provider later recovers. A nested
        //newer write owns its own receipt and must not be invalidated here.
        if (NativeCommonProtectionOwner.Get()==Request.Get() && NativeFacingOwner.Get()==Expected.Get() &&
            NativeClassProtectionSeed.Get()==Seed.Get() &&
            Expected && Expected->Cell && Expected->Cell->Identity==Expected->CommonIdentity && Expected->Cell->bConstructed)
            RedFactionOriginalFacing::InvalidateCommonDamageProtection(*Expected->Cell);
        return;
    }
    Request->World=World;Request->Registry=Registry;Request->RegistryIdentity=Incarnation;
    Request->CommonIdentity=Identity;Request->Protected=Protected;Request->bKnown=true;
    bMissionDamageProtected=Protected;
    if (Expected && Expected->Cell->bConstructed)
        RedFactionOriginalFacing::WriteCommonDamageProtection(*Expected->Cell,Protected);
}

namespace RedFactionCharacterFacingPrivate
{
    using namespace RedFactionOriginalFacing;
    FResult Result(EStatus Status, const FString& Diagnostic, bool Complete = false)
    { FResult R; R.Status = Status; R.Diagnostic = Diagnostic; R.bCompleted = Complete; return R; }
    bool EqualAsciiLiteral(const FString& Value, const TCHAR* Literal)
    {
        int32 Index = 0;
        for (; Literal[Index]; ++Index)
        {
            if (Index >= Value.Len()) return false;
            const auto Fold = [](TCHAR C) { return C >= TEXT('A') && C <= TEXT('Z') ? C + (TEXT('a') - TEXT('A')) : C; };
            if (Fold(Value[Index]) != Fold(Literal[Index])) return false;
        }
        return Index == Value.Len();
    }
    template<class TSource, class TMesh>
    bool PureOwner(const ARedFactionBrowserCharacter* Body,
        const TSharedPtr<FRedFactionCharacterNativeFacingOwner>& Held,
        const TSharedPtr<FRedFactionCharacterNativeFacingOwner>& CurrentOwner,
        const FState& Cell, bool Released, bool Destroying, int64 SourceUid, bool Imported,
        const FString& ClassName, const TSource& VisualSource, const TMesh& VisualMesh)
    {
        const auto* SourceLevel = Held ? Held->Level.Get() : nullptr;
        return Held && CurrentOwner.Get() == Held.Get() && !Held->bRetired &&
            Held->Cell.Get() == &Cell && !Cell.bRetired && Cell.Identity == Held->CommonIdentity &&
            !Released && !Destroying && Held->World.IsValid() &&
            !Held->World->bIsTearingDown && Held->Registry.IsValid() && Held->RegistryIdentity &&
            Held->Registry->GetCommonBodyRegistryIdentity() == Held->RegistryIdentity &&
            Held->Registry->IsCommonBodyIdentityCurrent(Body, Held->CommonIdentity) &&
            Held->Install.IsValid() && Held->Source.SubsystemIdentity == reinterpret_cast<UPTRINT>(Held->Install.Get()) &&
            Held->Source.Generation == Held->Install->GetVirtualFileSourceGeneration() &&
            SourceLevel && !SourceLevel->IsActorBeingDestroyed() &&
            SourceLevel->GetImportedLevelGeneration() == Held->Generation &&
            SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == Held->Publication &&
            SourceLevel->CaptureNativeMissionImportLease().Get() == Held->Import.Get() &&
            SourceUid == Held->SourceUid &&
            Imported == Held->bImported &&
            (ClassName.IsEmpty() || ClassName == Held->ClassName) &&
            (!VisualSource || Held->Source.Matches(*VisualSource)) &&
            (!VisualMesh || VisualMesh->LogicalFileName == Held->LogicalMesh);
    }

}

RedFactionOriginalFacing::EStatus ARedFactionBrowserCharacter::CheckDecodedOriginalAIFacingCell(
    const RedFactionOriginalFacing::FState& Cell, FString& OutError) const
{
    using namespace RedFactionOriginalFacing;
    const auto Held = NativeFacingOwner;
    const auto Pure = [&]()
    {
        return RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, Cell,
            bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
            bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
            LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset);
    };
    if (!Pure())
    { OutError = TEXT("The retained native facing COMMON/source owner was replaced."); return EStatus::OwnerChanged; }
    const auto* ActorWorld = GetWorld();
    const auto* SourceLevel = Held->Level.Get();
    const auto* LevelWorld = SourceLevel ? SourceLevel->GetWorld() : nullptr;
    auto* CurrentRegistry = URedFactionBurnWorldSubsystem::Find(this);
    const auto* CurrentLevel = GetDecodedBurnLevelActor();
    const bool SourceCurrent = IsDecodedOriginalDropBodySourceCurrent() &&
        SourceLevel && SourceLevel->IsNativeMissionImportSourceCurrent();
    uint64 Identity = 0;
    const bool BodyCurrent = Held->Registry.IsValid() &&
        Held->Registry->CaptureCommonBodyIdentity(this, Identity);
    // All virtual World/source/common queries finish before this pure fence.
    // In particular a final GetWorld callback cannot restamp a newer VFS epoch.
    if (!Pure() || ActorWorld != Held->World.Get() || LevelWorld != ActorWorld ||
        CurrentRegistry != Held->Registry.Get() || CurrentLevel != SourceLevel ||
        (BodyCurrent && Identity != Held->CommonIdentity))
    { OutError = TEXT("The retained native facing body lifetime changed during validation."); return EStatus::OwnerChanged; }
    if (!SourceCurrent || !BodyCurrent || !LoadedVisualMeshSourceIdentity || !LoadedVisualMeshAsset ||
        !bCharacterVisualLoaded || CharacterMetadata.NativeEntityClassName.IsEmpty() ||
        !SourceLevel->IsImportedRuntimeGeometryPublished())
    { OutError = TEXT("The original native facing body/class publication is temporarily unavailable."); return EStatus::Unavailable; }
    OutError.Reset(); return EStatus::Ready;
}

RedFactionOriginalFacing::FResult ARedFactionBrowserCharacter::PrepareDecodedOriginalAIFacingBody(FString& OutError)
{
    using namespace RedFactionOriginalFacing;
    using RedFactionCharacterFacingPrivate::Result;
    if (NativeFacingOwner)
    {
        const auto Held = NativeFacingOwner;
        if (Held->bPreparing)
        { OutError = TEXT("This native facing body constructor is already preparing."); return Result(EStatus::Unavailable, OutError); }
        if (Held->Cell && Held->Cell->bConstructed && Held->bLateSeedReady)
        {
            auto Status = CheckDecodedOriginalAIFacingCell(*Held->Cell, OutError);
            if (Status != EStatus::Ready) return Result(Status, OutError);
            TGuardValue<bool> Preparing(Held->bPreparing, true);
            if (!Held->Cell->Values.Physics.bKnown)
            {
                FConstructInputs LateInputs;
                FString PhysicsError;
                const bool Captured = CaptureDecodedOriginalAIFacingConstructInputs(LateInputs, PhysicsError);
                Status = CheckDecodedOriginalAIFacingCell(*Held->Cell, OutError);
                if (Status != EStatus::Ready) return Result(Status, OutError);
                if (Captured && LateInputs.Identity != Held->CommonIdentity)
                { OutError = TEXT("The deferred physical setup belongs to another COMMON lifetime."); return Result(EStatus::OwnerChanged, OutError); }
                if (Captured && LateInputs.Physics.bKnown)
                {
                    const auto Bound = BindPhysicsInitialization(*Held->Cell, LateInputs.Physics);
                    if (!Bound.bCompleted) { OutError = Bound.Diagnostic; return Bound; }
                }
                //A missing physical resource does not erase an independently
                //known constructor view. Binding later cannot acknowledge an
                //earlier unresolved physical frame or reseed any matrix/FOV.
            }
            return CompleteDecodedOriginalAIFacingConstructorPosition(OutError);
        }
    }
    const auto Expected = NativeFacingOwner;
    const auto Source = LoadedVisualMeshSourceIdentity;
    const auto Mesh = LoadedVisualMeshAsset;
    const FString ClassName = CharacterMetadata.NativeEntityClassName;
    const int64 SourceUid = PreviewEnemySourceEntityUid;
    const bool Imported = bPreviewEnemyHasOriginalSourceEntity;
    const TWeakObjectPtr<UWorld> World = GetWorld();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> SourceLevel = GetDecodedBurnLevelActor();
    auto* Registry = URedFactionBurnWorldSubsystem::Find(this);
    const uint64 RegistryIdentity = Registry ? Registry->GetCommonBodyRegistryIdentity() : 0;
    const auto* Instance = GetGameInstance();
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const auto Import = SourceLevel.IsValid() ? SourceLevel->CaptureNativeMissionImportLease() : nullptr;
    const int64 Generation = SourceLevel.IsValid() ? SourceLevel->GetImportedLevelGeneration() : 0;
    const uint64 Publication = SourceLevel.IsValid() ? SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    uint64 Identity = 0;
    const bool BodyCurrent = Registry && Registry->CaptureCommonBodyIdentity(this, Identity);
    uint64 BirthAttempt = 0; bool BirthPhaseActive = false;
    const bool BirthPhaseKnown = GetNativeFacingPhysicalPhase(World.Get(), BirthAttempt, BirthPhaseActive);
    const auto InitialCurrent = [&]()
    {
        return NativeFacingOwner.Get() == Expected.Get() && !bRuntimeMemoryReleased && !IsActorBeingDestroyed() &&
            Source.IsValid() && Source->IsValid() && Mesh.IsValid() && LoadedVisualMeshSourceIdentity.Get() == Source.Get() &&
            LoadedVisualMeshAsset.Get() == Mesh.Get() && CharacterMetadata.NativeEntityClassName == ClassName &&
            PreviewEnemySourceEntityUid == SourceUid && bPreviewEnemyHasOriginalSourceEntity == Imported &&
            World.IsValid() && !World->bIsTearingDown && SourceLevel.IsValid() &&
            SourceLevel->GetImportedLevelGeneration() == Generation &&
            SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            SourceLevel->CaptureNativeMissionImportLease().Get() == Import.Get() &&
            Registry && RegistryIdentity && Registry->GetCommonBodyRegistryIdentity() == RegistryIdentity &&
            BodyCurrent && Identity && Registry->IsCommonBodyIdentityCurrent(this, Identity) &&
            Install.IsValid() && Source->SubsystemIdentity == reinterpret_cast<UPTRINT>(Install.Get()) &&
            Source->Generation == Install->GetVirtualFileSourceGeneration();
    };
    if (!InitialCurrent())
    {
        OutError = TEXT("The native facing constructor has no captured current COMMON/source cohort.");
        return Result(NativeFacingOwner.Get() != Expected.Get() ? EStatus::OwnerChanged : EStatus::Unavailable, OutError);
    }
    auto Held = Expected;
    if (!Held)
    {
        Held = MakeShared<FRedFactionCharacterNativeFacingOwner>();
        Held->World = World; Held->Level = SourceLevel; Held->Registry = Registry; Held->Install = Install;
        Held->Import = Import; Held->Source = *Source; Held->ClassName = ClassName; Held->LogicalMesh = Mesh->LogicalFileName;
        Held->RegistryIdentity = RegistryIdentity; Held->CommonIdentity = Identity;
        Held->Generation = Generation; Held->Publication = Publication; Held->SourceUid = SourceUid; Held->bImported = Imported;
        Held->BirthPhysicalAttempt = BirthAttempt; Held->bBirthPhaseKnown = BirthPhaseKnown && !BirthPhaseActive;
        Held->Cell = MakeShared<FState>(); Held->Cell->Identity = Identity;
        NativeFacingOwner = Held;
    }
    else if (Held->CommonIdentity != Identity || Held->RegistryIdentity != RegistryIdentity ||
        !Held->Source.Matches(*Source) || Held->ClassName != ClassName || Held->LogicalMesh != Mesh->LogicalFileName)
    { OutError = TEXT("An existing native facing owner cannot adopt another body/source constructor."); return Result(EStatus::OwnerChanged, OutError); }
    TGuardValue<bool> Preparing(Held->bPreparing, true);
    FResult Built;
    if (!Held->Cell->bConstructed)
    {
        FConstructInputs Inputs;
        const bool Captured = CaptureDecodedOriginalAIFacingConstructInputs(Inputs, OutError);
        if (NativeFacingOwner.Get() != Held.Get() || Held->bRetired || !Held->Registry.IsValid() ||
            Held->Registry->GetCommonBodyRegistryIdentity() != Held->RegistryIdentity ||
            !Held->Registry->IsCommonBodyIdentityCurrent(this, Held->CommonIdentity))
        { OutError = TEXT("The native facing constructor was superseded."); return Result(EStatus::OwnerChanged, OutError); }
        if (!Captured) return Result(EStatus::Unavailable, OutError);
        if (!Held->ConstructorPositionRF.bKnown && Inputs.PositionRF.bKnown) Held->ConstructorPositionRF = Inputs.PositionRF;
        if (!Held->ConstructorPositionFinal.bKnown && Inputs.ConstructorPositionFinal.bKnown)
            Held->ConstructorPositionFinal = Inputs.ConstructorPositionFinal;
        //The Level COMMON can exist before native physical publication. Its
        //last writer is scoped to UID/generation/current binding, not a queued
        //Actor boolean. Its validated value supersedes older presenter receipts.
        if (Held->bImported)
        {
            bool HasOverride=false,Protected=false;
            const bool Read=Held->Level->CaptureImportedCommonProtectionOverride(this,HasOverride,Protected);
            const auto Checked=CheckDecodedOriginalAIFacingCell(*Held->Cell,OutError);
            if (Checked!=EStatus::Ready)return Result(Checked,OutError);
            if (!Read || !Held->Level->IsImportedCommonProtectionOverrideCurrent(this,HasOverride,Protected))
            {OutError=TEXT("The imported COMMON protection last-writer owner is unavailable or changed.");return Result(EStatus::Unavailable,OutError);}
            if (HasOverride)Inputs.CommonDamageProtectionOverride={true,Protected};
        }
        Built = Construct(Inputs, *Held->Cell);
        if (!Built.bCompleted)
        {
            OutError = Built.Diagnostic;
            //Absent source rows cannot be reconstructed from a host quaternion.
            if (Inputs.NativeRawBasisRF.Num() != 9) Built.Status = EStatus::Unsupported;
            return Built;
        }
        const auto Protection=NativeCommonProtectionOwner;
        if (!Inputs.CommonDamageProtectionOverride.bKnown && Protection && Protection->bKnown && Protection->World.Get()==Held->World.Get() && Protection->Registry.Get()==Held->Registry.Get() &&
            Protection->RegistryIdentity==Held->RegistryIdentity && Protection->CommonIdentity==Held->CommonIdentity &&
            Held->Registry->GetCommonBodyRegistryIdentity()==Protection->RegistryIdentity &&
            Held->Registry->IsCommonBodyIdentityCurrent(this,Protection->CommonIdentity))
        {
            const auto Written=WriteCommonDamageProtection(*Held->Cell,Protection->Protected);
            if (!Written.bCompleted) {OutError=Written.Diagnostic;return Written;}
        }
        if (Held->Cell->Values.CommonFlags124KnownMask&4u)
            bMissionDamageProtected=(Held->Cell->Values.CommonFlags124&4u)!=0;
        Held->AuthoredFieldOfView840 = Inputs.AuthoredFieldOfView840;
    }
    const auto Current = CheckDecodedOriginalAIFacingCell(*Held->Cell, OutError);
    if (Current != EStatus::Ready) return Result(Current, OutError);
    uint64 Attempt = 0; bool Active = false;
    if (!GetNativeFacingPhysicalPhase(Held->World.Get(), Attempt, Active))
    { OutError = TEXT("The native facing physical phase receipt is unavailable."); return Result(EStatus::Unavailable, OutError); }
    if (!RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, *Held->Cell,
        bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
        bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
        LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset))
    { OutError = TEXT("The native constructor changed at the final phase read."); return Result(EStatus::OwnerChanged, OutError); }
    if (!Held->bBirthPhaseKnown || Active || Attempt != Held->BirthPhysicalAttempt)
    { OutError = TEXT("The late native constructor view seed crossed an unresolved physical phase."); return Result(EStatus::Unsupported, OutError); }
    //This represented constructor publication follows native pose/resource
    //preparation. Only the explicit late copy seeds view2016, not Construct.
    Built = SeedViewAfterNativePose(*Held->Cell);
    if (Built.bCompleted)
    {
        Held->AcknowledgedPhysicalAttempt = Attempt;
        Held->bLateSeedReady = true;
    }
    if (!Built.bCompleted) { OutError = Built.Diagnostic; return Built; }
    return CompleteDecodedOriginalAIFacingConstructorPosition(OutError);
}

RedFactionOriginalFacing::FResult ARedFactionBrowserCharacter::CompleteDecodedOriginalAIFacingConstructorPosition(
    FString& OutError)
{
    using namespace RedFactionOriginalFacing;
    using RedFactionCharacterFacingPrivate::Result;
    const auto Held = NativeFacingOwner;
    if (!Held || !Held->Cell || !Held->Cell->bConstructed || !Held->bLateSeedReady)
    { OutError = TEXT("The native constructor position tail has no completed pose prefix."); return Result(EStatus::Unavailable, OutError); }
    const auto Cell = Held->Cell;
    const auto Room = NativeConstructorRoomReceipt;
    const auto Pure = [&]()
    {
        return RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, *Cell,
            bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
            bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
            LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset) &&
            NativeConstructorRoomReceipt.Get() == Room.Get();
    };
    const auto PhaseCurrent = [&]()
    {
        uint64 Attempt = 0; bool Active = false;
        return GetNativeFacingPhysicalPhase(Held->World.Get(), Attempt, Active) && !Active &&
            Held->bBirthPhaseKnown && Attempt == Held->BirthPhysicalAttempt &&
            !Cell->bBatchPending && Cell->bPhysicalContinuityKnown;
    };
    auto Status = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
    if (Status != EStatus::Ready) return Result(Status, OutError);
    if (Held->ConstructorPositionFinal.bKnown && Held->ConstructorPositionFinal.Value &&
        Held->bAuthoredFieldOfViewApplied && !Held->bConstructorHostPositionPending)
    { OutError.Reset(); return Result(EStatus::Ready, OutError, true); }
    if (!PhaseCurrent() || !Pure())
    { OutError = TEXT("The native constructor position tail crossed its original physical phase."); return Result(EStatus::Unsupported, OutError); }
    if (!Held->ConstructorPositionFinal.bKnown || !Held->ConstructorPositionFinal.Value)
    {
        const auto FinishUnchanged = [&]()
        {
            Held->ConstructorPositionFinal = TKnown<bool>(true, true);
            //Complete the source caller's authored overwrite only after the
            //native42CB80 position tail has returned, even on a no-sweep gate.
            if (!Held->bAuthoredFieldOfViewApplied)
            {
                if (Held->AuthoredFieldOfView840.bKnown)
                {
                    const auto Written = WriteFieldOfView840(*Cell, Held->AuthoredFieldOfView840.Value);
                    if (!Written.bCompleted) { OutError = Written.Diagnostic; return Written; }
                }
                Held->bAuthoredFieldOfViewApplied = true;
            }
            OutError.Reset(); return Result(EStatus::Ready, OutError, true);
        };
        if (!Held->bConstructorSweepCompleted)
        {
            //438010 is a pure descriptor test. A known false result makes the
            //earlier cached-room value irrelevant to this no-sweep branch.
            if (!Cell->Values.Descriptor.bKnown)
            { OutError = TEXT("The native constructor snapdown descriptor is unavailable."); return Result(EStatus::Unavailable, OutError); }
            if (Cell->Values.Descriptor.Index != 1 && Cell->Values.Descriptor.Index != 5)
                return FinishUnchanged();
            if (!Room)
            { OutError = TEXT("This constructor has no original 4B7E00/4BC210 room receipt; a later point query cannot reconstruct it."); return Result(EStatus::Unsupported, OutError); }
            const uint64 BeforeRoom = Cell->Revision;
            const bool RoomCurrent = Held->Level->IsNativeConstructorRoomReceiptCurrent(*Room);
            Status = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
            if (Status != EStatus::Ready) return Result(Status, OutError);
            if (!Pure() || Cell->Revision != BeforeRoom)
            { OutError = TEXT("The constructor cell or cached-room receipt changed during validation."); return Result(EStatus::OwnerChanged, OutError); }
            if (!PhaseCurrent())
            { OutError = TEXT("The constructor room validation missed its original physical phase."); return Result(EStatus::Unsupported, OutError); }
            if (!RoomCurrent || !Room->bRoomKnown || !Room->bWorldSolidPresenceKnown)
            { OutError = TEXT("The original constructor room/admission receipt is unavailable."); return Result(EStatus::Unavailable, OutError); }
            if (Room->SourceUid != Held->SourceUid || Room->InitialPositionRF != Cell->Values.CommonPosition3C)
            { OutError = TEXT("The constructor room cache and current point do not belong to the same original source placement."); return Result(EStatus::OwnerChanged, OutError); }
            if (Room->RoomIndex == INDEX_NONE && Room->bNativeWorldSolidPresent && !Room->bNativeMultiplayerKnown)
            { OutError = TEXT("A native NULL-room admission requires its original multiplayer operand."); return Result(EStatus::Unavailable, OutError); }
            if (Room->bNativeRejected || (Room->RoomIndex == INDEX_NONE &&
                Room->bNativeWorldSolidPresent && Room->bNativeMultiplayerKnown && Room->NativeMultiplayerMode == 0))
            { OutError = TEXT("A native-rejected SP constructor cannot publish an admitted body position."); return Result(EStatus::Unsupported, OutError); }
            if (Room->RoomIndex == INDEX_NONE) return FinishUnchanged();
            if (RedFactionCharacterFacingPrivate::EqualAsciiLiteral(Room->LogicalLevelFileName, TEXT("L11S3.rfl")) &&
                RedFactionCharacterFacingPrivate::EqualAsciiLiteral(Room->ScriptName, TEXT("cs_parker")))
                return FinishUnchanged();
            if (!Cell->Values.Physics.bKnown)
            { OutError = TEXT("The native constructor sweep radius/shape initialization is unavailable."); return Result(EStatus::Unavailable, OutError); }
            if ((Cell->Values.Physics.FlagsKnownMask & 0x70u) != 0x70u)
            { OutError = TEXT("The native constructor runtime shape-array admission bits are unavailable."); return Result(EStatus::Unavailable, OutError); }
            TArray<RedFactionOriginalPhysicalSpheres::FBodySphere> Body;
            if (Cell->Values.Physics.Flags424 & 0x70u)
            {
                const uint64 BeforeBody = Cell->Revision;
                const bool BodyKnown = CaptureDecodedPhysicalSphereConstructorStandingBody(Body, OutError);
                Status = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
                if (Status != EStatus::Ready) return Result(Status, OutError);
                if (!Pure() || Cell->Revision != BeforeBody)
                { OutError = TEXT("The constructor physical sphere query replaced its native body cell."); return Result(EStatus::OwnerChanged, OutError); }
                if (!PhaseCurrent())
                { OutError = TEXT("The constructor sphere query missed its original physical phase."); return Result(EStatus::Unsupported, OutError); }
                if (!BodyKnown)
                { if (OutError.IsEmpty()) OutError = TEXT("The actual constructor standing BODY24 input is unavailable."); return Result(EStatus::Unavailable, OutError); }
            }
            //4D7A00 copies the standing array only when424&70 is nonzero. A
            //proved no-shape body therefore supplies a known empty runtime array.
            FRedFactionNativeGeometryShapeSweepInput Input;
            Input.Start = Input.End = Cell->Values.CommonPosition3C;
            Input.Start.Y = static_cast<float>(double(Input.Start.Y) + 0.25);
            Input.End.Y = static_cast<float>(double(Input.End.Y) - 2.0);
            const auto& Rows = Cell->Values.Current252;
            Input.CurrentRows = {Rows.Right, Rows.Up, Rows.Forward};
            Input.BroadphaseRadius = Cell->Values.Physics.Radius384;
            Input.QueryFlags = Cell->Values.Flags428 | 4u;
            if (double(Input.BroadphaseRadius) < 0.0500000007450580596923828125) Input.QueryFlags |= 0x100u;
            for (const auto& Sphere : Body)
                Input.Spheres.Add({Sphere.OffsetRF, Sphere.RadiusRF});
            FRedFactionNativeGeometryShapeSweepResult Query;
            Query.Contact.Fraction = 1.0f;
            const uint64 BeforeQuery = Cell->Revision;
            const auto QueryStatus = Held->Level->QueryImportedNativeShapeRF(Input, Query, OutError);
            //The completed value query has no native side effect. Accept its
            //result only under the original cell/phase/source tuple, then commit
            //the position prefix before any host Actor callbacks.
            if (!Pure() || Cell->Revision != BeforeQuery)
            { OutError = TEXT("The native constructor sweep lost its original body revision."); return Result(EStatus::OwnerChanged, OutError); }
            if (!PhaseCurrent())
            { OutError = TEXT("The native constructor sweep crossed its original physical phase."); return Result(EStatus::Unsupported, OutError); }
            if (!Pure())
            { OutError = TEXT("The native constructor query source changed at its final phase sample."); return Result(EStatus::OwnerChanged, OutError); }
            if (QueryStatus != ERedFactionNativeGeometrySweepStatus::Ready)
            {
                const auto Mapped = QueryStatus == ERedFactionNativeGeometrySweepStatus::OwnerChanged ? EStatus::OwnerChanged :
                    QueryStatus == ERedFactionNativeGeometrySweepStatus::Unsupported ? EStatus::Unsupported : EStatus::Unavailable;
                return Result(Mapped, OutError);
            }
            //Single-assignment completed query value. A later provider outage
            //must not rerun it against a newer geometry frame on recovery.
            Held->bConstructorSweepHit = Query.bHit;
            Held->ConstructorSweepPositionRF = Query.bHit ?
                RedFactionNativeGeometrySnapdownPosition(Input.Start, Input.End, Query.Contact.Fraction) : Input.Start;
            Held->ConstructorSweepRevision = BeforeQuery;
            Held->ConstructorSweepRoom = Room;
            Held->bConstructorSweepCompleted = true;
        }
        if (Held->ConstructorSweepRoom.Get() != Room.Get() || Cell->Revision != Held->ConstructorSweepRevision || !Pure())
        { OutError = TEXT("The completed constructor sweep lost its exact input/body revision."); return Result(EStatus::OwnerChanged, OutError); }
        //The Level query validates its own scene. This separate whole-body
        //check fences the Actor/COMMON owner before native point publication.
        Status = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
        if (Status != EStatus::Ready)
        {
            auto Suspended = Result(Status, OutError);
            Suspended.bRequestRetained = Status == EStatus::Unavailable;
            return Suspended;
        }
        const bool SamePhase = PhaseCurrent();
        if (!Pure() || Cell->Revision != Held->ConstructorSweepRevision ||
            Held->ConstructorSweepRoom.Get() != Room.Get())
        { OutError = TEXT("The completed constructor sweep was replaced at its final body/phase fence."); return Result(EStatus::OwnerChanged, OutError); }
        if (!SamePhase)
        { OutError = TEXT("The completed constructor sweep missed its original physical phase."); return Result(EStatus::Unsupported, OutError); }
        if (!Held->bConstructorSweepHit) return FinishUnchanged();
        const FVector3f Position = Held->ConstructorSweepPositionRF;
        const auto Published = PublishCommonPositionRF(*Cell, Position);
        if (!Published.bCompleted) { OutError = Published.Diagnostic; return Published; }
        Held->ConstructorPositionFinal = TKnown<bool>(true, true);
        Held->ConstructorHostPositionRF = Position;
        Held->bConstructorHostPositionPending = true;
    }
    if (!Held->bAuthoredFieldOfViewApplied)
    {
        //481B13 is outside42CB80: it follows the completed native snapdown,
        //not merely the earlier7E0 matrix seed. Never replay it on host retry.
        if (Held->AuthoredFieldOfView840.bKnown)
        {
            const auto Written = WriteFieldOfView840(*Cell, Held->AuthoredFieldOfView840.Value);
            if (!Written.bCompleted) { OutError = Written.Diagnostic; return Written; }
        }
        Held->bAuthoredFieldOfViewApplied = true;
    }
    if (Held->bConstructorHostPositionPending)
    {
        //This suffix is the host scene adapter. Native point/bounds/dirty
        //publication is already complete and cannot be replayed on failure.
        const bool Applied = ApplyDecodedNativeCommonPositionToHost(Held->ConstructorHostPositionRF, OutError);
        if (!Pure())
        { OutError = TEXT("The native position host adapter replaced its constructor owner."); return Result(EStatus::OwnerChanged, OutError); }
        if (Applied) Held->bConstructorHostPositionPending = false;
        Status = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
        if (Status != EStatus::Ready) return Result(Status, OutError, true);
        if (!PhaseCurrent())
        { OutError = TEXT("The host position adapter crossed the original constructor phase."); return Result(EStatus::Unsupported, OutError, true); }
        if (!Applied)
        {
            if (OutError.IsEmpty()) OutError = TEXT("The completed native position awaits its host scene application.");
            auto Pending = Result(EStatus::Unavailable, OutError, true); Pending.bRequestRetained = true; return Pending;
        }
    }
    OutError.Reset(); return Result(EStatus::Ready, OutError, true);
}

RedFactionOriginalFacing::EStatus ARedFactionBrowserCharacter::CaptureDecodedOriginalAIFacingCell(
    TSharedPtr<RedFactionOriginalFacing::FState>& OutCell, FString& OutError) const
{
    using namespace RedFactionOriginalFacing;
    OutCell.Reset();
    auto Held = NativeFacingOwner;
    if (!Held || !Held->Cell || !Held->Cell->bConstructed || !Held->bLateSeedReady || !Held->Cell->Values.Physics.bKnown ||
        !Held->ConstructorPositionFinal.bKnown || !Held->ConstructorPositionFinal.Value)
    {
        const auto Prepared = const_cast<ARedFactionBrowserCharacter*>(this)->PrepareDecodedOriginalAIFacingBody(OutError);
        if (Prepared.Status != EStatus::Ready) return Prepared.Status;
        Held = NativeFacingOwner;
    }
    if (!Held || !Held->Cell)
    { OutError = TEXT("The native facing body cell is unavailable."); return EStatus::Unavailable; }
    const auto Status = CheckDecodedOriginalAIFacingCell(*Held->Cell, OutError);
    if (Status == EStatus::Ready) OutCell = Held->Cell;
    return Status;
}

RedFactionOriginalFacing::FResult ARedFactionBrowserCharacter::CaptureDecodedOriginalAIFacingView(
    RedFactionOriginalFacing::FViewSnapshot& OutView) const
{
    using namespace RedFactionOriginalFacing;
    using RedFactionCharacterFacingPrivate::Result;
    TSharedPtr<FState> Cell; FString Error;
    const auto Status = CaptureDecodedOriginalAIFacingCell(Cell, Error);
    if (Status != EStatus::Ready) return Result(Status, Error);
    const auto Held = NativeFacingOwner;
    uint64 Attempt = 0; bool Active = false;
    const auto Current = CheckDecodedOriginalAIFacingCell(*Cell, Error);
    if (Current != EStatus::Ready) return Result(Current, Error);
    const bool PhaseKnown = GetNativeFacingPhysicalPhase(Held->World.Get(), Attempt, Active);
    if (!RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, *Cell,
        bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
        bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
        LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset))
        return Result(EStatus::OwnerChanged, TEXT("The native facing query owner changed at the final phase read."));
    if (!PhaseKnown) return Result(EStatus::Unavailable, TEXT("The native physical phase owner is unavailable."));
    if (Active || Attempt != Held->AcknowledgedPhysicalAttempt)
        return Result(EStatus::Unsupported, TEXT("The retained native view has an unresolved global physical phase; the birth view cannot be reused."));
    if (!Held->ConstructorPositionFinal.bKnown || !Held->ConstructorPositionFinal.Value)
        return Result(EStatus::Unsupported, TEXT("The native constructor snapdown/current COMMON position is unresolved; its matrix seed remains independent."));
    if (!Cell->Values.bFieldOfViewKnown)
        return Result(EStatus::Unsupported, TEXT("The native body has no captured class/authored FOV source operand."));
    const auto Captured = CaptureView(*Cell, OutView);
    if (Captured.Status == EStatus::Ready && Captured.bCompleted) OutView.PhysicalAttempt = Attempt;
    return Captured;
}

bool ARedFactionBrowserCharacter::ReadDecodedOriginalAICachedRoom(int32& OutRoom) const
{
    // 486DE0 reads the retained assignment. Once physics can replace it,
    // a birth receipt alone no longer proves the current COMMON room.
    const auto Room = NativeConstructorRoomReceipt;
    const auto Held = NativeFacingOwner;
    uint64 Attempt = 0;
    bool Active = false;
    if (!Room || !Room->bRoomKnown || Room->bNativeRejected || !Held || !Held->bBirthPhaseKnown ||
        Room->SourceUid != PreviewEnemySourceEntityUid || !Held->Level.IsValid() ||
        Room->Level != Held->Level || !Held->Level->IsNativeConstructorRoomReceiptCurrent(*Room) ||
        !GetNativeFacingPhysicalPhase(Held->World.Get(), Attempt, Active) || Active ||
        Attempt != Held->BirthPhysicalAttempt || NativeFacingOwner != Held || NativeConstructorRoomReceipt != Room)
        return false;
    OutRoom = Room->RoomIndex;
    return true;
}

RedFactionOriginalFacing::FResult ARedFactionBrowserCharacter::CaptureDecodedOriginalAICommonPositionRF(
    FVector3f& OutPosition, uint64* OutPhysicalAttempt) const
{
    using namespace RedFactionOriginalFacing;
    using RedFactionCharacterFacingPrivate::Result;
    auto Held = NativeFacingOwner; FString Error;
    if (!Held || !Held->ConstructorPositionRF.bKnown || !Held->ConstructorPositionFinal.bKnown ||
        !Held->ConstructorPositionFinal.Value)
    {
        const auto Prepared = const_cast<ARedFactionBrowserCharacter*>(this)->PrepareDecodedOriginalAIFacingBody(Error);
        Held = NativeFacingOwner;
        if (Prepared.Status == EStatus::OwnerChanged ||
            ((!Held || !Held->ConstructorPositionRF.bKnown) && Prepared.Status == EStatus::Unavailable)) return Prepared;
    }
    if (!Held || !Held->Cell || !Held->ConstructorPositionRF.bKnown)
        return Result(EStatus::Unsupported, TEXT("The native COMMON constructor position source is not represented."));
    const auto Cell = Held->Cell;
    uint64 Attempt = 0; bool Active = false;
    const auto Current = CheckDecodedOriginalAIFacingCell(*Cell, Error);
    if (Current != EStatus::Ready) return Result(Current, Error);
    const bool PhaseKnown = GetNativeFacingPhysicalPhase(Held->World.Get(), Attempt, Active);
    if (!RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, *Cell,
        bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
        bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
        LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset))
        return Result(EStatus::OwnerChanged, TEXT("The native facing query owner changed at the final phase read."));
    if (!PhaseKnown) return Result(EStatus::Unavailable, TEXT("The native common-position phase receipt is unavailable."));
    const uint64 Accepted = Held->bLateSeedReady ? Held->AcknowledgedPhysicalAttempt : Held->BirthPhysicalAttempt;
    if (!Held->bBirthPhaseKnown || Active || Cell->bBatchPending || !Cell->bPhysicalContinuityKnown || Attempt != Accepted)
        return Result(EStatus::Unsupported, TEXT("The native COMMON position has an unresolved physical publication phase."));
    if (!Held->ConstructorPositionFinal.bKnown || !Held->ConstructorPositionFinal.Value)
        return Result(EStatus::Unsupported, TEXT("The native constructor current-position snapdown receipt is unavailable."));
    //Position is independent of matrix/FOV availability. An authored point can
    //be known even if an unsupported synthetic record omitted its raw rows.
    OutPosition = Cell->bConstructed ? Cell->Values.CommonPosition3C : Held->ConstructorPositionRF.Value;
    if (OutPhysicalAttempt) *OutPhysicalAttempt = Attempt;
    return Result(EStatus::Ready, TEXT(""), true);
}

RedFactionOriginalFacing::FResult ARedFactionBrowserCharacter::RequestDecodedOriginalAIFacingRF(const FVector3f& DestinationRF)
{
    using namespace RedFactionOriginalFacing;
    using RedFactionCharacterFacingPrivate::Result;
    //410920's signed nonpositive prefix precedes every raw matrix, position,
    //view, reference and frame read. Source-free bodies can prove this prefix.
    if (!NativeFacingOwner || !NativeFacingOwner->Steering)
    {
        float Maximum = 0.0f; FString SourceError;
        if (CaptureDecodedOriginalAIClassMaximumRotationalVelocity(Maximum, SourceError) && Maximum <= 0.0f)
            return Result(EStatus::Ready, TEXT(""), true);
    }
    TSharedPtr<FState> Cell; FString Error;
    const auto Status = CaptureDecodedOriginalAIFacingCell(Cell, Error);
    if (Status != EStatus::Ready) return Result(Status, Error);
    const auto Held = NativeFacingOwner;
    if (Held->Steering && Held->SteeringDestination != DestinationRF)
        return Result(EStatus::Unsupported, TEXT("An unfinished native steering prefix retains its original destination; a later request cannot replace it."));
    FSteeringInputs Inputs;
    Inputs.DestinationRF = {true, Held->Steering ? Held->SteeringDestination : DestinationRF};
    //410920's nonpositive maximum prefix reads no target/view/frame inputs.
    const bool NeedsInputs = !Cell->Values.Class.MaxRotVel96.bKnown || !(Cell->Values.Class.MaxRotVel96.Value <= 0.0f);
    if (NeedsInputs)
    {
        const bool UsesReference = Cell->Values.Descriptor.RotationReferences[0] == 1 ||
            Cell->Values.Descriptor.RotationReferences[1] == 1;
        if (!UsesReference && (!Held->ConstructorPositionFinal.bKnown || !Held->ConstructorPositionFinal.Value))
            return Result(EStatus::Unsupported, TEXT("Native steering's current228 origin requires the unresolved constructor snapdown."));
        //The native function consumes its origin before reading division
        //delta or the later activity timestamp. A query callback must not
        //freeze those clock values before the reference it is supplying.
        if (Cell->Values.Descriptor.RotationReferences[0] == 1 || Cell->Values.Descriptor.RotationReferences[1] == 1)
        {
            FVector3f Reference;
            if (CaptureDecodedEntitySpeechReferencePointRF(Reference, Error)) Inputs.ReferencePoint7D4RF = {true, Reference};
        }
        FRedFactionNativeEmitterClockSample Clock;
        if (TryCaptureRedFactionNativeEmitterClock(this, Clock, Error) && Clock.bEffectiveDeltaKnown)
            Inputs.GlobalFrameDelta = {true, Clock.EffectiveDeltaSeconds};
        float Seconds = 0.0f;
        if (Held->Level.IsValid() && Held->Level->TryReadNativeAISeconds(Seconds)) Inputs.SharedSeconds6FC428 = {true, Seconds};
        if (Cell->Values.Class.Flags724.bKnown)
            Inputs.JeepOrContactGeomod = {true, (Cell->Values.Class.Flags724.Value & 0x00400200u) != 0};
    }
    const auto Current = CheckDecodedOriginalAIFacingCell(*Cell, Error);
    if (Current != EStatus::Ready) return Result(Current, Error);
    if (NeedsInputs)
    {
        uint64 Attempt = 0; bool Active = false;
        const bool PhaseKnown = GetNativeFacingPhysicalPhase(Held->World.Get(), Attempt, Active);
        if (!RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, *Cell,
        bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
        bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
        LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset))
            return Result(EStatus::OwnerChanged, TEXT("The native steering body changed at the final phase read."));
        if (!PhaseKnown) return Result(EStatus::Unavailable, TEXT("The native steering physical phase is unavailable."));
        if (Active || !Cell->bPhysicalContinuityKnown || Attempt != Held->AcknowledgedPhysicalAttempt)
            return Result(EStatus::Unsupported, TEXT("Native steering cannot read a view after an unresolved physical attempt."));
    }
    float NativeError = 0.0f;
    FResult Applied;
    if (Held->Steering) Applied = ContinueSteering(*Cell, Inputs, Held->Steering, NativeError);
    else
    {
        Held->SteeringDestination = DestinationRF;
        Applied = BeginSteering(*Cell, Inputs, Held->Steering, NativeError);
    }
    //The pure core owns its completed angular prefix. No quaternion/view write
    //or UE controller update is substituted for the later physical batch.
    if (Applied.bCompleted || Applied.Status == EStatus::OwnerChanged) Held->Steering.Reset();
    return Applied;
}

RedFactionOriginalFacing::FResult ARedFactionBrowserCharacter::TurnOriginalAIBodyToward(const FVector3f& DestinationRF)
{
    const auto Result = RequestDecodedOriginalAIFacingRF(DestinationRF);
    if (!IsValid(this) || Result.Status == RedFactionOriginalFacing::EStatus::OwnerChanged || IsCombatDead()) return Result;
    // The request above only computes the original's angular velocity. Nothing
    // else turns the visible body, and one that faces away gets no forward input.
    // So turn it here, no faster than its class can.
    const UWorld* World = GetWorld();
    const ARedFactionImportedLevelActor* Level = PreviewEnemyLevelActor.Get();
    float RadiansPerSecond = 0.0f;
    FString Error;
    FTransform Model;
    if (!World || !Level || !CanRequestPreviewEnemyHostSteering() ||
        !CaptureDecodedOriginalAIClassMaximumRotationalVelocity(RadiansPerSecond, Error) ||
        !GetDecodedBurnModelWorldFrame(Model)) return Result;
    const FVector Goal = Level->GetActorTransform().TransformPosition(
        FVector(DestinationRF.X, -DestinationRF.Z, DestinationRF.Y) * 100.0);
    const FVector Wanted = (Goal - Model.GetLocation()).GetSafeNormal2D();
    const FVector Forward = Model.TransformVectorNoScale(FVector(0, -1, 0)).GetSafeNormal2D();
    if (Wanted.IsNearlyZero() || Forward.IsNearlyZero() || Wanted.ContainsNaN()) return Result;
    const double Most = FMath::RadiansToDegrees(RadiansPerSecond) * World->GetDeltaSeconds();
    const double Turn = FMath::Clamp(FMath::FindDeltaAngleDegrees(Forward.Rotation().Yaw, Wanted.Rotation().Yaw), -Most, Most);
    if (FMath::Abs(Turn) > UE_KINDA_SMALL_NUMBER) AddActorWorldRotation(FRotator(0, Turn, 0));
    return Result;
}

RedFactionOriginalFacing::FEffectResult ARedFactionBrowserCharacter::PrepareDecodedOriginalAISpringForces(
    const RedFactionOriginalFacing::FBodySnapshot& Body, RedFactionOriginalFacing::FMutation& Out) const
{
    using namespace RedFactionOriginalFacing;
    Out={};
    const auto Failure=[](EStatus Status,const FString& Error)
    {FEffectResult R;R.Status=Status;R.Diagnostic=Error;return R;};
    const auto Held=NativeFacingOwner;
    const auto Cell=Held ? Held->Cell : nullptr;
    if (!Cell || Body.Identity!=Cell->Identity || Body.Revision!=Cell->Revision)
        return Failure(EStatus::OwnerChanged,TEXT("The spring input has no matching native body revision."));
    TSharedPtr<FRedFactionCharacterPhysicalSphereOwner> SphereOwner;
    uint64 SphereRevision=0;bool SphereCaptured=false;
    const auto Pure=[&]()
    {
        return RedFactionCharacterFacingPrivate::PureOwner(this,Held,NativeFacingOwner,*Cell,
            bRuntimeMemoryReleased,IsActorBeingDestroyed(),PreviewEnemySourceEntityUid,
            bPreviewEnemyHasOriginalSourceEntity,CharacterMetadata.NativeEntityClassName,
            LoadedVisualMeshSourceIdentity,LoadedVisualMeshAsset) &&
            Cell->Identity==Body.Identity && Cell->Revision==Body.Revision &&
            Cell->bBatchPending && Cell->bPhysicalContinuityKnown &&
            Held->ConstructorPositionFinal.bKnown && Held->ConstructorPositionFinal.Value &&
            (!SphereCaptured || IsDecodedPhysicalSphereBodyValueCurrent(SphereOwner,SphereRevision));
    };
    FString Error;
    auto Status=CheckDecodedOriginalAIFacingCell(*Cell,Error);
    if (Status!=EStatus::Ready)return Failure(Status,Error);
    uint64 Attempt=0;bool Active=false;
    if (!GetNativeFacingPhysicalPhase(Held->World.Get(),Attempt,Active) || !Active || !Pure())
        return Failure(EStatus::Unavailable,TEXT("Native springs require the current active physical phase."));
    const auto Validate=[&]()
    {
        FString CheckError;
        const auto Checked=CheckDecodedOriginalAIFacingCell(*Cell,CheckError);
        uint64 CurrentAttempt=0;bool CurrentActive=false;
        const bool SamePhase=GetNativeFacingPhysicalPhase(Held->World.Get(),CurrentAttempt,CurrentActive) &&
            CurrentActive && CurrentAttempt==Attempt;
        if (!Pure() || !SamePhase)return EStatus::OwnerChanged;
        if (Checked!=EStatus::Ready)Error=CheckError;
        return Checked;
    };
    if ((Status=Validate())!=EStatus::Ready)return Failure(Status,Error);
    struct FSpringBackend final : ISpringBackend
    {
        TFunction<bool()> Current;
        TFunction<EStatus(TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>&,FString&)> Capture;
        TFunction<EStatus(const FRedFactionNativeGeometryShapeSweepInput&,FSpringContact&,FString&)> Query;
        virtual bool IsCurrent() const override {return Current();}
        virtual EStatus CaptureSpheres(TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& S,FString& E) override
        {return Capture(S,E);}
        virtual EStatus Sweep(const FRedFactionNativeGeometryShapeSweepInput& Q,FSpringContact& R,FString& E) override
        {return Query(Q,R,E);}
        virtual EStatus ResolveSupport(int32,bool&,int32&,FString& E) override
        {E=TEXT("The native spring generation-handle resolver owner is unavailable.");return EStatus::Unsupported;}
    } Backend;
    Backend.Current=Pure;
    Backend.Capture=[&](TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& S,FString& E)
    {
        const auto Before=Validate();if(Before!=EStatus::Ready){E=Error;return Before;}
        const bool Captured=CaptureDecodedPhysicalSphereBodyFrame(S,SphereOwner,SphereRevision,E);
        SphereCaptured=Captured;
        const auto After=Validate();if(After!=EStatus::Ready){E=Error;return After;}
        return Captured ? EStatus::Ready : EStatus::Unavailable;
    };
    Backend.Query=[&](const FRedFactionNativeGeometryShapeSweepInput& Q,FSpringContact& R,FString& E)
    {
        const auto Before=Validate();if(Before!=EStatus::Ready){E=Error;return Before;}
        FRedFactionNativeGeometryShapeSweepResult Hit;Hit.Contact.Fraction=1.0f;
        const auto QueryStatus=Held->Level->QueryImportedNativeShapeRF(Q,Hit,E);
        const auto After=Validate();
        if (After==EStatus::OwnerChanged || QueryStatus==ERedFactionNativeGeometrySweepStatus::OwnerChanged)
            return EStatus::OwnerChanged;
        if (QueryStatus==ERedFactionNativeGeometrySweepStatus::Ready)
        {
            R.bGeometryKnown=true;R.Contact.bHit=Hit.bHit;R.Contact.Fraction=Hit.Contact.Fraction;
            R.Contact.PointRF=Hit.Contact.Position;R.Contact.NormalRF=Hit.Contact.Normal;
            //The real geometry producer does not yet own all68 native payload
            //bytes. Preserve geometric force/torque prefixes; do not invent a
            //face pointer, bitmap handle, material id or support generation.
            R.Contact.bKnown=!Hit.bHit;
        }
        if (After!=EStatus::Ready){E=Error;return After;}
        if (QueryStatus==ERedFactionNativeGeometrySweepStatus::Ready)return EStatus::Ready;
        return QueryStatus==ERedFactionNativeGeometrySweepStatus::Unsupported ? EStatus::Unsupported : EStatus::Unavailable;
    };
    //Only the actual retained cell may supply values; copied ID/revision pairs
    //cannot inject caller-authored poses or forces into this native operation.
    FBodySnapshot Actual{Cell->Identity,Cell->Revision,Cell->Values};
    FMutation Pending;
    auto Result=PrepareNativeSpringForces(Actual,Backend,Pending);
    const auto After=Validate();
    if (After==EStatus::OwnerChanged)return Failure(After,TEXT("The spring source/body/phase changed before publication."));
    if (After!=EStatus::Ready)
    {
        if (Pending.bWritten && !Result.bCompleted)Result.Status=EStatus::Unsupported;
        else Result.Status=After;
        Result.Diagnostic=Error;
    }
    Out=MoveTemp(Pending);return Result;
}

RedFactionOriginalFacing::FEffectResult ARedFactionBrowserCharacter::ApplyDecodedOriginalAIContactResponse(
    const RedFactionOriginalFacing::FBodySnapshot& Body, RedFactionOriginalFacing::FMutation& Out) const
{
    using namespace RedFactionOriginalFacing;
    Out={};
    const auto Failure=[](EStatus Status,const FString& Error)
    {FEffectResult R;R.Status=Status;R.Diagnostic=Error;return R;};
    const auto Held=NativeFacingOwner;
    const auto Cell=Held ? Held->Cell : nullptr;
    if (!Cell || Body.Identity!=Cell->Identity || Body.Revision!=Cell->Revision)
        return Failure(EStatus::OwnerChanged,TEXT("The contact-response input has no matching native body revision."));
    TSharedPtr<FRedFactionCharacterPhysicalSphereOwner> SphereOwner;
    uint64 SphereRevision=0;bool SphereCaptured=false;
    const auto Pure=[&]()
    {
        return RedFactionCharacterFacingPrivate::PureOwner(this,Held,NativeFacingOwner,*Cell,
            bRuntimeMemoryReleased,IsActorBeingDestroyed(),PreviewEnemySourceEntityUid,
            bPreviewEnemyHasOriginalSourceEntity,CharacterMetadata.NativeEntityClassName,
            LoadedVisualMeshSourceIdentity,LoadedVisualMeshAsset) &&
            Cell->Identity==Body.Identity && Cell->Revision==Body.Revision &&
            Cell->bBatchPending && Cell->bPhysicalContinuityKnown &&
            Held->ConstructorPositionFinal.bKnown && Held->ConstructorPositionFinal.Value &&
            (!SphereCaptured || IsDecodedPhysicalSphereBodyValueCurrent(SphereOwner,SphereRevision));
    };
    FString Error;
    auto Status=CheckDecodedOriginalAIFacingCell(*Cell,Error);
    if (Status!=EStatus::Ready)return Failure(Status,Error);
    uint64 Attempt=0;bool Active=false;
    if (!GetNativeFacingPhysicalPhase(Held->World.Get(),Attempt,Active) || !Active || !Pure())
        return Failure(EStatus::Unavailable,TEXT("Native contact responses require the current active physical phase."));
    const auto Validate=[&]()
    {
        FString CheckError;
        const auto Checked=CheckDecodedOriginalAIFacingCell(*Cell,CheckError);
        uint64 CurrentAttempt=0;bool CurrentActive=false;
        const bool SamePhase=GetNativeFacingPhysicalPhase(Held->World.Get(),CurrentAttempt,CurrentActive) &&
            CurrentActive && CurrentAttempt==Attempt;
        if (!Pure() || !SamePhase)return EStatus::OwnerChanged;
        if (Checked!=EStatus::Ready)Error=CheckError;
        return Checked;
    };
    if ((Status=Validate())!=EStatus::Ready)return Failure(Status,Error);
    FResponseInputs Inputs;
    Inputs.SelfHasPlayerFlag={true,bNativeBurnPlayerFlag};
    const auto* Instance=GetGameInstance();
    const auto* ActorWorld=GetWorld();
    if (ActorWorld && (!Instance || Instance->GetLocalPlayers().Num()<=1))
    {
        const auto* Game=ActorWorld->GetGameState<ARedFactionMultiplayerGameState>();
        if (Game && Game->IsLocalMultiplayerSession()) Inputs.MultiplayerRuntime={true,1};
        else if (GetNetMode()==NM_Standalone) Inputs.MultiplayerRuntime={true,0};
    }
    //Native2420/2404 and810 belong to unported record/state owners. Their
    //unknown predicates must stop a reached crushing branch, never use host crouch.
    if ((Status=Validate())!=EStatus::Ready)return Failure(Status,Error);
    struct FResponseBackend final : IContactResponseBackend
    {
        TFunction<bool()> Current;
        TFunction<EStatus(int32&,FString&)> Capture;
        TFunction<EStatus(const FVector3f&,bool&,FString&)> Region;
        virtual bool IsCurrent() const override {return Current();}
        static FEffectResult Missing(const TCHAR* E)
        {FEffectResult R;R.Status=EStatus::Unsupported;R.Diagnostic=E;return R;}
        virtual EStatus ResolveObject(int32,FResponseObject&,FString& E) override
        {E=TEXT("The native contact generation-handle table owner is unavailable.");return EStatus::Unsupported;}
        virtual EStatus CaptureSphereCount(int32& N,FString& E) override {return Capture(N,E);}
        virtual FEffectResult EnterCrushBodyState(const FBodySnapshot&) override
        {return Missing(TEXT("The native crush body-state9/player177 transition is not ported."));}
        virtual FEffectResult DispatchCrushDamage(const FBodySnapshot&) override
        {return Missing(TEXT("The native9999 crush damage/source-handle dispatcher is not ported."));}
        virtual EStatus IsInPushRegionFlag40(const FVector3f& P,bool& R,FString& E) override
        {return Region(P,R,E);}
        virtual FEffectResult DispatchFallDamageAndPresentation(const FBodySnapshot&,float,uint8) override
        {return Missing(TEXT("The native fall damage/packet49/presentation effect subtree is not ported."));}
    } Backend;
    Backend.Current=Pure;
    Backend.Capture=[&](int32& N,FString& E)
    {
        const auto Before=Validate();if(Before!=EStatus::Ready){E=Error;return Before;}
        TArray<RedFactionOriginalPhysicalSpheres::FBodySphere> S;
        const bool Captured=CaptureDecodedPhysicalSphereBodyFrame(S,SphereOwner,SphereRevision,E);
        SphereCaptured=Captured;
        const auto After=Validate();if(After!=EStatus::Ready){E=Error;return After;}
        if (!Captured)return EStatus::Unavailable;
        N=S.Num();return EStatus::Ready;
    };
    Backend.Region=[&](const FVector3f& P,bool& R,FString& E)
    {
        const auto Before=Validate();if(Before!=EStatus::Ready){E=Error;return Before;}
        bool Pending=false;
        const auto Query=Held->Level->QueryImportedNativePushRegionFlag40RF(P,Pending,E);
        const auto After=Validate();
        if (After==EStatus::OwnerChanged || Query==ERedFactionNativePushRegionStatus::OwnerChanged)return EStatus::OwnerChanged;
        //A completed membership value remains valid across same-owner host
        //readiness loss. The outer adapter preserves the completed leaf receipt;
        //a reached external damage effect still has its own guarded owner.
        if (Query==ERedFactionNativePushRegionStatus::Ready) {R=Pending;return EStatus::Ready;}
        if (After!=EStatus::Ready)E=Error;
        return EStatus::Unavailable;
    };
    //Only the actual retained cell may supply values; copied ID/revision pairs
    //cannot inject caller-authored poses or forces into this native operation.
    FBodySnapshot Actual{Cell->Identity,Cell->Revision,Cell->Values};
    FMutation Pending;
    auto Result=ApplyNativeEntityContactResponse(Actual,Inputs,Backend,Pending);
    const auto After=Validate();
    if (After==EStatus::OwnerChanged)return Failure(After,TEXT("The contact-response source/body/phase changed before publication."));
    if (After!=EStatus::Ready)
    {
        if (Pending.bWritten && !Result.bCompleted)Result.Status=EStatus::Unsupported;
        else Result.Status=After;
        Result.Diagnostic=Error;
    }
    Out=MoveTemp(Pending);return Result;
}

RedFactionOriginalFacing::FEffectResult ARedFactionBrowserCharacter::DispatchDecodedOriginalAIContact(
    const RedFactionOriginalFacing::FBodySnapshot& Body) const
{
    using namespace RedFactionOriginalFacing;
    const auto Failure=[](EStatus Status,const FString& Error)
    {FEffectResult R;R.Status=Status;R.Diagnostic=Error;return R;};
    const auto Held=NativeFacingOwner;
    const auto Cell=Held ? Held->Cell : nullptr;
    if (!Cell || Body.Identity!=Cell->Identity || Body.Revision!=Cell->Revision)
        return Failure(EStatus::OwnerChanged,TEXT("The contact-dispatch input has no matching native body revision."));
    const auto Pure=[&]()
    {
        return RedFactionCharacterFacingPrivate::PureOwner(this,Held,NativeFacingOwner,*Cell,
            bRuntimeMemoryReleased,IsActorBeingDestroyed(),PreviewEnemySourceEntityUid,
            bPreviewEnemyHasOriginalSourceEntity,CharacterMetadata.NativeEntityClassName,
            LoadedVisualMeshSourceIdentity,LoadedVisualMeshAsset) &&
            Cell->Identity==Body.Identity && Cell->Revision==Body.Revision &&
            Cell->bBatchPending && Cell->bPhysicalContinuityKnown &&
            Held->ConstructorPositionFinal.bKnown && Held->ConstructorPositionFinal.Value;
    };
    FString Error;
    auto Status=CheckDecodedOriginalAIFacingCell(*Cell,Error);
    if (Status!=EStatus::Ready)return Failure(Status,Error);
    uint64 Attempt=0;bool Active=false;
    if (!GetNativeFacingPhysicalPhase(Held->World.Get(),Attempt,Active) || !Active || !Pure())
        return Failure(EStatus::Unavailable,TEXT("Native contact dispatch require the current active physical phase."));
    const auto Validate=[&]()
    {
        FString CheckError;
        const auto Checked=CheckDecodedOriginalAIFacingCell(*Cell,CheckError);
        uint64 CurrentAttempt=0;bool CurrentActive=false;
        const bool SamePhase=GetNativeFacingPhysicalPhase(Held->World.Get(),CurrentAttempt,CurrentActive) &&
            CurrentActive && CurrentAttempt==Attempt;
        if (!Pure() || !SamePhase)return EStatus::OwnerChanged;
        if (Checked!=EStatus::Ready)Error=CheckError;
        return Checked;
    };
    if ((Status=Validate())!=EStatus::Ready)return Failure(Status,Error);
    FDispatchInputs Inputs;
    Inputs.SelfHasPlayerFlag={true,bNativeBurnPlayerFlag};
    //COMMON120 and entity0x810 are separate native owners; physical384 and
    //host capsule/crouch flags do not establish their values.
    struct FDispatchBackend final : IContactDispatchBackend
    {
        TFunction<bool()> Current;
        TFunction<EStatus(float&,FString&)> Speed;
        virtual bool IsCurrent() const override {return Current();}
        static FEffectResult Missing(const TCHAR* E)
        {FEffectResult R;R.Status=EStatus::Unsupported;R.Diagnostic=E;return R;}
        virtual EStatus CaptureSpeed2240(float& V,FString& E) override {return Speed(V,E);}
        virtual EStatus ReadLiquidTimerElapsed5140(uint8&,FString& E) override
        {E=TEXT("The native liquid-effect deadline5140 owner is unavailable.");return EStatus::Unsupported;}
        virtual EStatus ResolveObject(int32,FDispatchObject&,FString& E) override
        {E=TEXT("The native contact generation-handle table owner is unavailable.");return EStatus::Unsupported;}
        virtual EStatus IsSpecialClutter(int32,bool&,FString& E) override
        {E=TEXT("The native clutter664/global666B64 identity query is unavailable.");return EStatus::Unsupported;}
        virtual EStatus IsVehicleImpactVoicePlaying5240(bool&,FString& E) override
        {E=TEXT("The native impact voice5240/backend-generation owner is unavailable.");return EStatus::Unsupported;}
        virtual FEffectResult SpawnLiquidEffectAndArm5140(const FBodySnapshot&,float,bool) override
        {return Missing(TEXT("The native liquid VClip/global90B828-or90B834/deadline subtree is not ported."));}
        virtual FEffectResult ApplyAPCGeomodAndDamage75(const FBodySnapshot&,float) override
        {return Missing(TEXT("The native bumper_1/Holey_APC.v3d GeoMod and damage75 subtree is not ported."));}
        virtual FEffectResult ApplySubGeomodDamage100AndPlayerEffects(const FBodySnapshot&,float) override
        {return Missing(TEXT("The native sub contact GeoMod/damage100/local-player effect subtree is not ported."));}
        virtual FEffectResult PlayVehicleImpactAndStoreVoice5240(const FBodySnapshot&) override
        {return Missing(TEXT("The native global681E18 impact Foley and voice5240 publication are not ported."));}
        virtual FEffectResult ApplyEntityType9DamageAndSound(const FBodySnapshot&,int32) override
        {return Missing(TEXT("The native contact entity type9 damage/sound subtree is not ported."));}
        virtual FEffectResult TryItemPickup(const FBodySnapshot&,int32) override
        {return Missing(TEXT("The native contact item-pickup dispatcher is not ported."));}
    } Backend;
    Backend.Current=Pure;
    Backend.Speed=[&](float& V,FString& E)
    {
        const auto Before=Validate();if(Before!=EStatus::Ready){E=Error;return Before;}
        float Pending=0;
        const bool Captured=CaptureDecodedOriginalAIFacingSpeed(Pending,E);
        const auto After=Validate();if(After!=EStatus::Ready){E=Error;return After;}
        if (!Captured)return EStatus::Unavailable;
        V=Pending;return EStatus::Ready;
    };
    const FBodySnapshot Actual{Cell->Identity,Cell->Revision,Cell->Values};
    auto Result=DispatchNativeEntityContact(Actual,Inputs,Backend);
    const auto After=Validate();
    if (After==EStatus::OwnerChanged)return Failure(After,TEXT("The contact-dispatch source/body/phase changed before publication."));
    if (After!=EStatus::Ready) {Result.Status=After;Result.Diagnostic=Error;}
    return Result;
}

RedFactionOriginalFacing::EStatus ARedFactionBrowserCharacter::SweepDecodedOriginalAIWorldContacts(
    const RedFactionOriginalFacing::FBodySnapshot& Body,
    RedFactionOriginalFacing::FContact& OutContact, FString& OutError) const
{
    using namespace RedFactionOriginalFacing;
    const auto Held = NativeFacingOwner;
    const auto Cell = Held ? Held->Cell : nullptr;
    if (!Cell || Body.Identity != Cell->Identity || Body.Revision != Cell->Revision)
    { OutError = TEXT("The continuous sweep has no matching native body revision."); return EStatus::OwnerChanged; }
    TSharedPtr<FRedFactionCharacterPhysicalSphereOwner> SphereOwner;
    uint64 SphereRevision = 0;
    bool SphereValueCaptured = false;
    const auto Pure = [&]()
    {
        return RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, *Cell,
            bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
            bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
            LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset) &&
            Cell->Revision == Body.Revision && Cell->Identity == Body.Identity &&
            Cell->bBatchPending && Cell->bPhysicalContinuityKnown &&
            Held->ConstructorPositionFinal.bKnown && Held->ConstructorPositionFinal.Value &&
            (!SphereValueCaptured || IsDecodedPhysicalSphereBodyValueCurrent(SphereOwner, SphereRevision));
    };
    auto Status = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
    if (Status != EStatus::Ready) return Status;
    uint64 Attempt = 0; bool Active = false;
    if (!GetNativeFacingPhysicalPhase(Held->World.Get(), Attempt, Active) || !Active || !Pure())
    { OutError = TEXT("Continuous native contacts require the current active physical phase."); return EStatus::Unavailable; }
    const auto Validate = [&]()
    {
        FString CheckError;
        const auto Checked = CheckDecodedOriginalAIFacingCell(*Cell, CheckError);
        uint64 CurrentAttempt = 0; bool CurrentActive = false;
        const bool SamePhase = GetNativeFacingPhysicalPhase(Held->World.Get(), CurrentAttempt, CurrentActive) &&
            CurrentActive && CurrentAttempt == Attempt;
        if (!Pure() || !SamePhase) return EStatus::OwnerChanged;
        if (Checked != EStatus::Ready) { OutError = CheckError; return Checked; }
        return EStatus::Ready;
    };
    if ((Status = Validate()) != EStatus::Ready) return Status;
    //Use the actual retained cell, not caller-supplied Values with a copied ID.
    const FValues Values = Cell->Values;
    if (!(Values.Physics.FlagsKnownMask & 0x10u))
    { OutError = TEXT("Native world-contact admission bit10 is unavailable."); return EStatus::Unavailable; }
    if (!(Values.Physics.Flags424 & 0x10u))
    {
        FContact Miss; Miss.bKnown = true;
        OutContact = Miss; OutError.Reset(); return EStatus::Ready;
    }
    if (!Values.Physics.bKnown || !Values.bFractionKnown ||
        (Values.Physics.FlagsKnownMask & 0x70u) != 0x70u)
    { OutError = TEXT("The native sweep radius/fraction/body-array frame is unavailable."); return EStatus::Unavailable; }
    TArray<RedFactionOriginalPhysicalSpheres::FBodySphere> Spheres;
    const bool BodyKnown = !(Values.Physics.Flags424 & 0x70u) ||
        CaptureDecodedPhysicalSphereBodyFrame(Spheres, SphereOwner, SphereRevision, OutError);
    SphereValueCaptured = BodyKnown && (Values.Physics.Flags424 & 0x70u) != 0;
    if ((Status = Validate()) != EStatus::Ready) return Status;
    if (!BodyKnown) return EStatus::Unavailable;
    FRedFactionNativeGeometryWorldContactInput Input;
    Input.bSourceKnown = true;
    Input.CommonType36 = 0; //42CB80's actual entity COMMON constructor type.
    Input.PhysicsFlags424 = Values.Physics.Flags424;
    Input.PhysicsFlagsKnownMask = Values.Physics.FlagsKnownMask;
    Input.CurrentPosition228 = Values.CurrentPosition228;
    Input.PredictedPosition240 = Values.PredictedPosition240;
    Input.Current252 = {Values.Current252.Right, Values.Current252.Up, Values.Current252.Forward};
    Input.Predicted288 = {Values.Predicted288.Right, Values.Predicted288.Up, Values.Predicted288.Forward};
    Input.EnclosingRadius384 = Values.Physics.Radius384;
    Input.QueryFlags428 = Values.Flags428;
    Input.Remaining432 = Values.Remaining432;
    Input.MaximumFraction460 = Values.Fraction460;
    Input.BoundsMinimum400 = Values.BoundsMinimum400;
    Input.BoundsMaximum412 = Values.BoundsMaximum412;
    for (const auto& Sphere : Spheres) Input.Spheres.Add({Sphere.OffsetRF, Sphere.RadiusRF});
    FRedFactionNativeGeometryWorldContactResult Query;
    const auto QueryStatus = Held->Level->QueryImportedNativeWorldContactsRF(Input, Query, OutError);
    Status = Validate();
    if (Status == EStatus::OwnerChanged || QueryStatus == ERedFactionNativeGeometrySweepStatus::OwnerChanged)
        return EStatus::OwnerChanged;
    FContact Pending;
    Pending.bBoundsChanged = Query.bBoundsChanged;
    Pending.BoundsMinimum400 = Query.BoundsMinimum400;
    Pending.BoundsMaximum412 = Query.BoundsMaximum412;
    if (Status != EStatus::Ready)
    {
        //Temporary host readiness loss cannot erase an already completed
        //native query/prefix and allow a later query against newer geometry.
        if (Query.bGeometryComplete || Query.bBoundsChanged)
        {
            OutContact = Pending;
            OutError = TEXT("A completed native contact query lost host readiness; its bounds prefix is retained and the frame cannot be replayed.");
            return EStatus::Unsupported;
        }
        return Status;
    }
    if (QueryStatus != ERedFactionNativeGeometrySweepStatus::Ready)
    {
        if (Query.bBoundsChanged) OutContact = Pending;
        return QueryStatus == ERedFactionNativeGeometrySweepStatus::Unsupported || Query.bBoundsChanged
            ? EStatus::Unsupported : EStatus::Unavailable;
    }
    if (!Query.bGeometryComplete || !Query.HasCompleteNativePayload())
    {
        OutContact = Pending;
        OutError = TEXT("Native contact geometry completed without its bitmap/face/handle payload owner; this sweep cannot be replayed as a new query.");
        return EStatus::Unsupported;
    }
    Pending.bKnown = true; Pending.bHit = Query.bHit;
    if (Query.bHit)
    {
        Pending.Fraction = Query.Contact.Fraction; Pending.PointRF = Query.Contact.Position;
        Pending.NormalRF = Query.Contact.Normal; Pending.Reciprocal = Query.Reciprocal468;
        Pending.OtherVelocity = Query.OtherVelocity472;
        FMemory::Memcpy(&Pending.OtherHandle, &Query.OtherHandle484, sizeof(Pending.OtherHandle));
        Pending.Material = Query.Material464; Pending.RawMaterial = Query.RawMaterial488;
        Pending.Liquid = Query.Liquid492; Pending.Face = Query.NativeFace496; Pending.Extra = Query.Extra500;
    }
    OutContact = Pending; OutError.Reset(); return EStatus::Ready;
}

RedFactionOriginalFacing::EStatus ARedFactionBrowserCharacter::CaptureDecodedOriginalAIFacingFrameInputs(
    RedFactionOriginalFacing::FFrameInputs& OutInputs, FString& OutError) const
{
    using namespace RedFactionOriginalFacing;
    TSharedPtr<FState> Cell;
    const auto Status = CaptureDecodedOriginalAIFacingCell(Cell, OutError);
    if (Status != EStatus::Ready) return Status;
    const auto FrameOwner = NativeFacingOwner;
    const uint64 FrameRevision = Cell->Revision;
    FFrameInputs Inputs;
    FRedFactionNativeEmitterClockSample Clock;
    if (TryCaptureRedFactionNativeEmitterClock(this, Clock, OutError) && Clock.bEffectiveDeltaKnown)
        Inputs.GlobalFrameDelta = {true, Clock.EffectiveDeltaSeconds};
    //The session mapping is the existing explicit host MP adapter. Related
    //player association still requires its native producer.
    const auto* Instance = GetGameInstance();
    const auto* ActorWorld = GetWorld();
    if (ActorWorld && (!Instance || Instance->GetLocalPlayers().Num() <= 1))
    {
        const auto* Game = ActorWorld->GetGameState<ARedFactionMultiplayerGameState>();
        if (Game && Game->IsLocalMultiplayerSession()) Inputs.MultiplayerMode = {true, 1};
        else if (GetNetMode() == NM_Standalone) Inputs.MultiplayerMode = {true, 0};
    }
    Inputs.HasPlayerFlag = {true, bNativeBurnPlayerFlag};
    const auto Held = NativeFacingOwner;
    if (Cell->Values.Descriptor.bKnown &&
        (Cell->Values.Descriptor.Index == 1 || Cell->Values.Descriptor.Index == 5))
    {
        //The body/source owner pins this table. Never reuse another install's
        //snapshot or substitute the compile-time retail material catalog.
        if (Held && !Held->MaterialTable && !Held->bMaterialReadActive && Held->Install.IsValid())
        {
            TGuardValue<bool> Reading(Held->bMaterialReadActive, true);
            const uint64 Revision = Cell->Revision;
            TArray<uint8> Bytes; FString MaterialError;
            const bool Read = Held->Install->ReadVirtualFileBytesCached(TEXT("materials.tbl"), true, Bytes, MaterialError);
            const auto Checked = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
            if (Checked != EStatus::Ready) return Checked;
            if (NativeFacingOwner.Get() != Held.Get() || Held->Cell.Get() != Cell.Get() || Cell->Revision != Revision)
                return EStatus::OwnerChanged;
            if (Read)
            {
                std::vector<uint8_t> Raw; Raw.reserve(static_cast<size_t>(Bytes.Num()));
                for (const uint8 Byte : Bytes) Raw.push_back(Byte);
                auto Parsed = RedFactionNativeMaterials::Parse(Raw);
                if (Parsed.Status == RedFactionNativeMaterials::EStatus::Ready)
                    Held->MaterialTable = MakeShared<RedFactionNativeMaterials::FTable>(MoveTemp(Parsed.Table));
            }
        }
        float Traction = 0.0f;
        if (Held && Held->MaterialTable &&
            RedFactionNativeMaterials::ReadTraction(*Held->MaterialTable, Cell->Values.Material4992, Traction))
            Inputs.CurrentMaterialTraction = {true, Traction};
    }

    if (Inputs.MultiplayerMode.bKnown && Inputs.MultiplayerMode.Value != 0 &&
        Cell->Values.Descriptor.bKnown &&
        (Cell->Values.Descriptor.Index == 1 || Cell->Values.Descriptor.Index == 5))
    {
        if (Held && !Held->GameConstants && !Held->bGameConstantsReadActive && Held->Install.IsValid())
        {
            TGuardValue<bool> Reading(Held->bGameConstantsReadActive, true);
            const uint64 Revision = Cell->Revision;
            TArray<uint8> Bytes; FString GameError;
            const bool Read = Held->Install->ReadVirtualFileBytesCached(TEXT("game.tbl"), true, Bytes, GameError);
            const auto Checked = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
            if (Checked != EStatus::Ready) return Checked;
            if (NativeFacingOwner.Get() != Held.Get() || Held->Cell.Get() != Cell.Get() || Cell->Revision != Revision)
                return EStatus::OwnerChanged;
            if (Read)
            {
                std::vector<uint8_t> Raw; Raw.reserve(static_cast<size_t>(Bytes.Num()));
                for (const uint8 Byte : Bytes) Raw.push_back(Byte);
                auto Parsed = RedFactionNativeGameConstants::Parse(Raw);
                if (Parsed.Status == RedFactionNativeGameConstants::EStatus::Ready)
                    Held->GameConstants = MakeShared<RedFactionNativeGameConstants::FValues>(MoveTemp(Parsed.Values));
            }
        }
        if (Held && Held->GameConstants)
            Inputs.MultiplayerAcceleration87BF44 = {true, Held->GameConstants->MultiplayerAcceleration87BF44};
    }

    float Speed = 0.0f; FString SpeedError;
    if (CaptureDecodedOriginalAIFacingSpeed(Speed, SpeedError)) Inputs.Speed2240 = {true, Speed};
    //RF.exe662E20 is the independently verified resident minimum-drag0.5.
    Inputs.MinimumDrag662E20 = {true, 0.5f};
    //CRT table630B94 invokes62CE90:40CF70 stores native vector87BF48=(0,1,0).
    //This is RF coordinates, independent of actor pose or Unreal world up.
    Inputs.ReferenceDirection87BF48 = {true, FVector3f(0.0f, 1.0f, 0.0f)};
    const auto Current = CheckDecodedOriginalAIFacingCell(*Cell, OutError);
    if (Current != EStatus::Ready) return Current;
    if (!FrameOwner || NativeFacingOwner.Get() != FrameOwner.Get() ||
        FrameOwner->Cell.Get() != Cell.Get() || Cell->Revision != FrameRevision)
    { OutError = TEXT("The native frame-input body changed during provider capture."); return EStatus::OwnerChanged; }
    OutInputs = Inputs; OutError.Reset(); return EStatus::Ready;
}

bool ARedFactionBrowserCharacter::CanBeginDecodedOriginalAIFacingFrame(
    const RedFactionOriginalFacing::FState& Cell, const uint64 PreviousPhysicalAttempt, FString& OutError) const
{
    const auto Held = NativeFacingOwner;
    if (!RedFactionCharacterFacingPrivate::PureOwner(this, Held, NativeFacingOwner, Cell,
        bRuntimeMemoryReleased, IsActorBeingDestroyed(), PreviewEnemySourceEntityUid,
        bPreviewEnemyHasOriginalSourceEntity, CharacterMetadata.NativeEntityClassName,
        LoadedVisualMeshSourceIdentity, LoadedVisualMeshAsset) || !Held->bLateSeedReady ||
        !Cell.bConstructed || Cell.bBatchPending || !Cell.bPhysicalContinuityKnown ||
        Held->AcknowledgedPhysicalAttempt != PreviousPhysicalAttempt)
    { OutError = TEXT("The native physical body missed its previous phase; a later batch cannot repair that trajectory."); return false; }
    if (!Held->ConstructorPositionFinal.bKnown || !Held->ConstructorPositionFinal.Value)
    { OutError = TEXT("The native physical body has no completed constructor snapdown/current-position receipt."); return false; }
    OutError.Reset(); return true;
}

bool ARedFactionBrowserCharacter::AcknowledgeDecodedOriginalAIFacingFrame(
    const RedFactionOriginalFacing::FState& Cell, const uint64 Attempt)
{
    const auto Held = NativeFacingOwner;
    if (!Held || Held->bRetired || Held->Cell.Get() != &Cell || Cell.bRetired || Cell.bBatchPending ||
        !Cell.bConstructed || !Held->bLateSeedReady || !Cell.bPhysicalContinuityKnown ||
        !Held->ConstructorPositionFinal.bKnown || !Held->ConstructorPositionFinal.Value ||
        Cell.Identity != Held->CommonIdentity || !Held->Registry.IsValid() ||
        Held->Registry->GetCommonBodyRegistryIdentity() != Held->RegistryIdentity ||
        !Held->Registry->IsCommonBodyIdentityCurrent(this, Held->CommonIdentity) ||
        !Held->Install.IsValid() || Held->Source.Generation != Held->Install->GetVirtualFileSourceGeneration() ||
        Held->Source.SubsystemIdentity != reinterpret_cast<UPTRINT>(Held->Install.Get()) ||
        bRuntimeMemoryReleased || IsActorBeingDestroyed() || Attempt < Held->AcknowledgedPhysicalAttempt) return false;
    //Called only by the successful same-cell global batch. No callback provider
    //may lose the exact completed prefix before this acknowledgment is stored.
    Held->AcknowledgedPhysicalAttempt = Attempt;
    return true;
}

void ARedFactionBrowserCharacter::RetireDecodedOriginalAIFacingBody()
{
    const auto Held = NativeFacingOwner;
    NativeFacingOwner.Reset(); //revoke publication before any future callbacks
    NativeCommonProtectionOwner.Reset();
    NativeClassProtectionSeed.Reset();
    bMissionDamageProtected=false;
    NativeConstructorRoomReceipt.Reset(); //the cached initial room belongs to this COMMON birth only
    if (Held)
    {
        Held->bRetired = true;
        if (Held->Cell) Held->Cell->Revoke();
        Held->Steering.Reset();
    }
}
