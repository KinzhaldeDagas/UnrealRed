#include "RedFactionBrowserCharacter.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionOriginalWeaponResources.h"
#include "RedFactionSelectedWeaponDropRuntime.h"
#include "RedFactionNativeInventory.h"
#include "RedFactionWeaponPickupActor.h"

namespace RedFactionCharacterWeaponDropPrivate
{
    FVector3f ToRaw(const FTransform& Frame, const FVector& World)
    {
        const FVector Local = Frame.InverseTransformPosition(World) / 100.0;
        return FVector3f(static_cast<float>(Local.X), static_cast<float>(Local.Z), static_cast<float>(-Local.Y));
    }

    FVector ToLocalUE(const FVector3f& Raw)
    {
        return FVector(Raw.X, -Raw.Z, Raw.Y);
    }

    bool MakeWorldTransform(const FRedFactionSelectedWeaponDropFrame& Raw,
        const FTransform& LevelFrame, FTransform& OutTransform)
    {
        // RF rows are local basis axes, not column-vector matrix rows. C maps
        // RF(x,y,z) to UE(x,-z,y); conjugate the local axes as well as position.
        const FVector X = LevelFrame.TransformVector(ToLocalUE(Raw.Rows[0]));
        const FVector Y = LevelFrame.TransformVector(-ToLocalUE(Raw.Rows[2]));
        const FVector Z = LevelFrame.TransformVector(ToLocalUE(Raw.Rows[1]));
        const FVector Position = LevelFrame.TransformPosition(ToLocalUE(Raw.Position) * 100.0);
        if (X.ContainsNaN() || Y.ContainsNaN() || Z.ContainsNaN() || Position.ContainsNaN()) return false;
        const double XX = X.SizeSquared(), YY = Y.SizeSquared(), ZZ = Z.SizeSquared();
        if (XX <= 0.0 || YY <= 0.0 || ZZ <= 0.0) return false;
        // FTransform cannot carry a sheared/degenerate native affine. Reject
        // that host representation boundary instead of inventing a rotation.
        if (FMath::Abs(FVector::DotProduct(X,Y)) > 0.0001 * FMath::Sqrt(XX*YY) ||
            FMath::Abs(FVector::DotProduct(X,Z)) > 0.0001 * FMath::Sqrt(XX*ZZ) ||
            FMath::Abs(FVector::DotProduct(Y,Z)) > 0.0001 * FMath::Sqrt(YY*ZZ)) return false;
        const FMatrix Matrix(FPlane(X,0), FPlane(Y,0), FPlane(Z,0), FPlane(Position,1));
        OutTransform = FTransform(Matrix);
        return !OutTransform.ContainsNaN();
    }
}

struct ARedFactionBrowserCharacter::FDecodedSelectedWeaponDropBackend final : IRedFactionSelectedWeaponDropBackend
{
    TWeakObjectPtr<ARedFactionBrowserCharacter> Owner;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TWeakObjectPtr<ARedFactionWeaponPickupActor> SpawnedActor;
    FTransform LevelFrame;
    FRedFactionSelectedWeaponDropResourceSnapshot ResourceSnapshot;
    uint64 LifeSerial = 0;
    uint64 Directive = 0;
    uint64 Publication = 0;
    int64 Generation = INDEX_NONE;
    int64 SourceUid = 0;
    const void* PanicOwner = nullptr;
    float Height = 0.0f;
    bool bWeaponRules = false;
    bool bRemoved = false;
    bool bRemovalLeaseLost = false;
    FString Error;

    FDecodedSelectedWeaponDropBackend(ARedFactionBrowserCharacter& Body, float NativeHeight)
        : Owner(&Body), Level(Body.GetDecodedBurnLevelActor()),
          LifeSerial(Body.OriginalAIPanicLifeSerial), Directive(Body.PreviewEnemyOriginalDirectiveRevision),
          SourceUid(Body.PreviewEnemySourceEntityUid), PanicOwner(Body.OriginalAIPanicState.Get()),
          Height(NativeHeight), bWeaponRules(Body.bUseMultiplayerWeaponRules)
    {
        if (const auto* SourceLevel = Level.Get())
        {
            LevelFrame = SourceLevel->GetActorTransform();
            Generation = SourceLevel->GetImportedLevelGeneration();
            Publication = SourceLevel->GetImportedRuntimeGeometryPublicationEpoch();
        }
    }

    bool OwnerCurrent() const
    {
        const auto* Body = Owner.Get();
        const auto* SourceLevel = Level.Get();
        return IsValid(Body) && IsValid(SourceLevel) && !Body->IsActorBeingDestroyed() &&
            !Body->bRuntimeMemoryReleased && !Body->bMultiplayerCorpsePresentation && !Body->bCombatDead &&
            Body->HasAuthority() && Body->AIPipeline == ERedFactionAIPipeline::Original &&
            Body->bPreviewEnemy && Body->bPreviewEnemyHasOriginalSourceEntity &&
            Body->PreviewEnemySourceEntityUid == SourceUid && Body->OriginalAIPanicLifeSerial == LifeSerial &&
            Body->OriginalAIPanicState.Get() == PanicOwner && PanicOwner &&
            Body->IsDecodedOriginalDropBodySourceCurrent() &&
            Body->PreviewEnemyOriginalDirectiveRevision == Directive && Body->bUseMultiplayerWeaponRules == bWeaponRules &&
            Body->GetWorld() == SourceLevel->GetWorld() && SourceLevel->IsImportedRuntimeGeometryPublished() &&
            SourceLevel->GetImportedLevelGeneration() == Generation &&
            SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            SourceLevel->GetActorTransform().Equals(LevelFrame, 0.0) &&
            SourceLevel->ResolveRuntimeCharacterForImportedEntity(SourceUid) == Body &&
            (!ResourceSnapshot.PublicationToken || Body->ValidateDecodedSelectedWeaponDropResourceSnapshot(ResourceSnapshot));
    }

    virtual ERedFactionSelectedWeaponDropAccess ReadSelection(FRedFactionSelectedWeaponDropSelection& Out) override
    {
        if (!OwnerCurrent()) return ERedFactionSelectedWeaponDropAccess::Unavailable;
        auto* Body = Owner.Get();
        Out.OwnerToken = LifeSerial;
        const auto Access = Body->CaptureDecodedSelectedWeaponDropSelection(Out, Error);
        if (Access != ERedFactionSelectedWeaponDropAccess::Ready) return Access;
        // These native early rejections do not need a pose, resource or floor
        // provider. Preserve their precedence over missing host dependencies.
        const int32 Ammo = RedFactionNativeInventory::WrapAdd(Out.LoadedAmmo, Out.ReserveAmmo);
        if (Out.bGrenade || Ammo <= 0) return Access;
        const auto* Movement = Body->GetCharacterMovement();
        bool bSupportObject = false;
        if (!Movement || !Movement->IsMovingOnGround() || !Movement->CurrentFloor.IsWalkableFloor() ||
            !Level->ResolveWeaponDropSupportFromHostFloor(Movement->CurrentFloor.HitResult.Component.Get(), bSupportObject))
        {
            Error = TEXT("Native support-object state is unavailable from this host floor provider.");
            return ERedFactionSelectedWeaponDropAccess::Unavailable;
        }
        Out.bNoDrop = bSupportObject;
        if (bSupportObject) return Access;
        const FVector Scale = LevelFrame.GetScale3D();
        if (LevelFrame.ContainsNaN() || Scale.X <= 0.0 ||
            !FMath::IsNearlyEqual(Scale.X,Scale.Y) || !FMath::IsNearlyEqual(Scale.X,Scale.Z))
            return ERedFactionSelectedWeaponDropAccess::Unavailable;
        FTransform BodyFrame;
        if (!Body->GetDecodedBurnModelWorldFrame(BodyFrame)) return ERedFactionSelectedWeaponDropAccess::Unavailable;
        Out.BodyPosition = RedFactionCharacterWeaponDropPrivate::ToRaw(LevelFrame, BodyFrame.GetLocation());
        Out.AIHeight = Height;
        const UGameInstance* Instance = Body->GetGameInstance();
        if (Instance && Instance->GetLocalPlayers().Num() > 1) return ERedFactionSelectedWeaponDropAccess::Unavailable;
        const auto* State = Body->GetWorld()->GetGameState<ARedFactionMultiplayerGameState>();
        if (State && State->IsLocalMultiplayerSession()) Out.NativeMultiplayerMode = 1;
        else if (Body->GetNetMode() == NM_Standalone) Out.NativeMultiplayerMode = 0;
        else return ERedFactionSelectedWeaponDropAccess::Unavailable;
        return ERedFactionSelectedWeaponDropAccess::Ready;
    }

    virtual bool IsCurrent(const FRedFactionSelectedWeaponDropSelection& Selection) const override
    {
        if (bRemovalLeaseLost || !OwnerCurrent() || Selection.OwnerToken != LifeSerial) return false;
        return Owner->IsDecodedSelectedWeaponDropSelectionCurrent(Selection,bRemoved);
    }

    virtual ERedFactionSelectedWeaponDropAccess ResolveResources(
        const FRedFactionSelectedWeaponDropSelection& Selection, FRedFactionSelectedWeaponDropResources& Out) override
    {
        if (!IsCurrent(Selection)) return ERedFactionSelectedWeaponDropAccess::Unavailable;
        return Owner->CaptureDecodedSelectedWeaponDropResources(Selection, Out, ResourceSnapshot, Error);
    }
    virtual float RandomRange(float Minimum, float Maximum) override { return FMath::FRandRange(Minimum,Maximum); }
    virtual bool ResolveRemoteChargeItem(const FRedFactionSelectedWeaponDropSelection& Selection,
        uint64 InitialItemToken, uint64& OutItemToken) override
    {
        if (!IsCurrent(Selection) || InitialItemToken == 0) return false;
        if (!ResourceSnapshot.NativeItems.IsValid()) return false;
        const int32 Index = RedFactionNativeItems::FindClass(ResourceSnapshot.NativeItems->Rows, "Remote Charge");
        OutItemToken = Index == INDEX_NONE ? 0u : static_cast<uint64>(Index) + 1u;
        return true;
    }
    virtual bool RemoveSelected(const FRedFactionSelectedWeaponDropSelection& Selection) override
    {
        if (!IsCurrent(Selection)) return false;
        bRemoved = Owner->RemoveDecodedSelectedWeaponOwnership(Selection.HostInventoryIndex,Selection.WeaponName);
        if (bRemoved && (!OwnerCurrent() || !Owner->IsDecodedSelectedWeaponDropSelectionCurrent(Selection,true)))
            bRemovalLeaseLost = true;
        // Preserve the actual no-rollback removal prefix. The runtime's next
        // IsCurrent observes a permanently retired lease after any callback.
        return bRemoved;
    }
    virtual bool QueryGround(const FRedFactionSelectedWeaponDropSelection& Selection,
        const FVector3f& Start, const FVector3f& End, float Radius, uint32 Flags,
        FRedFactionSelectedWeaponDropContact& Out) override
    {
        if (!IsCurrent(Selection) || Flags != 0x2000u) return false;
        FRedFactionRuntimeGeometrySphereContact Contact;
        const bool Available = Level->TraceImportedWeaponDropSphere(
            LevelFrame.TransformPosition(RedFactionCharacterWeaponDropPrivate::ToLocalUE(Start)*100.0),
            LevelFrame.TransformPosition(RedFactionCharacterWeaponDropPrivate::ToLocalUE(End)*100.0),
            Radius*100.0f*static_cast<float>(LevelFrame.GetScale3D().X),Contact);
        if (!Available)
        {
            Error = TEXT("The retained native ground-contact provider is unavailable.");
            return false;
        }
        Out.Fraction = Contact.Fraction;
        Out.HitCount = Contact.HitCount;
        if (Contact.HitCount > 0)
        {
            Out.Position = RedFactionCharacterWeaponDropPrivate::ToRaw(LevelFrame,Contact.Position);
            const FVector Normal = LevelFrame.InverseTransformVectorNoScale(Contact.Normal);
            Out.Normal = FVector3f(static_cast<float>(Normal.X),static_cast<float>(Normal.Z),static_cast<float>(-Normal.Y));
        }
        return true;
    }
    virtual bool Spawn(const FRedFactionSelectedWeaponDropSelection& Selection,
        const FRedFactionSelectedWeaponDropSpawnRequest& Request, FRedFactionSelectedWeaponDropSpawned& Out) override
    {
        Out = FRedFactionSelectedWeaponDropSpawned();
        if (!IsCurrent(Selection) || Request.ResourceToken != ResourceSnapshot.PublicationToken) return false;
        const auto Items = ResourceSnapshot.NativeItems;
        if (!Items.IsValid()) return false;
        if (!Request.ItemDefinitionToken || Request.ItemDefinitionToken > static_cast<uint64>(Items->Rows.size())) return true;
        const int32 ItemIndex = static_cast<int32>(Request.ItemDefinitionToken - 1u);
        const auto Definition = Items->Rows[static_cast<size_t>(ItemIndex)];
        if (Definition.ModelKind != 1)
        {
            Error = TEXT("Original selected drop only represents the native static item model provider.");
            return false;
        }
        FRedFactionDroppedWeaponPickup Drop;
        Drop.WeaponName = RedFactionNativeItemBytesToString(Definition.GivesWeapon);
        Drop.ItemClassName = RedFactionNativeItemBytesToString(Definition.ClassName);
        Drop.MeshFileName = RedFactionNativeItemBytesToString(Definition.MeshFilename);
        Drop.PickupCount = Request.Count;
        Drop.bMultiplayerRules = bWeaponRules;
        Drop.NativeConstructorFlags = Definition.Flags & 1u;
        Drop.NativeExpectedSource = MakeShared<FRedFactionVirtualFileSourceIdentity>(ResourceSnapshot.SourceIdentity);
        Drop.NativeItems = Items;
        Drop.NativeItemDefinitionIndex = ItemIndex;
        if (!RedFactionCharacterWeaponDropPrivate::MakeWorldTransform(Request.Frame,LevelFrame,Drop.SpawnTransform))
        {
            Error = TEXT("The native drop affine cannot be represented by the host item transform.");
            return false;
        }
        auto* Item = Level->SpawnDecodedSelectedWeaponPickup(Drop,Owner.Get(),Error);
        SpawnedActor = Item;
        if (IsValid(Item))
        {
            Out.Token = Item->GetUniqueID();
            Out.ActualPosition = RedFactionCharacterWeaponDropPrivate::ToRaw(LevelFrame,Item->GetActorLocation());
        }
        return true;
    }
    virtual bool IsSpawnCurrent(const FRedFactionSelectedWeaponDropSelection& Selection,
        const FRedFactionSelectedWeaponDropSpawned& Item) const override
    {
        const auto* Actor = SpawnedActor.Get();
        return IsCurrent(Selection) && IsValid(Actor) && !Actor->IsActorBeingDestroyed() &&
            Item.Token == Actor->GetUniqueID() && Actor->IsDecodedSelectedWeaponDrop() &&
            Level->IsCurrentDroppedWeaponPickup(Actor);
    }
    virtual bool MarkDroppedFlag8(const FRedFactionSelectedWeaponDropSelection& Selection,
        const FRedFactionSelectedWeaponDropSpawned& Item) override
    {
        return IsSpawnCurrent(Selection,Item) && SpawnedActor->MarkDecodedDropFlag8();
    }
    virtual bool GetSpawnedModelMaxX(const FRedFactionSelectedWeaponDropSelection& Selection,
        FRedFactionSelectedWeaponDropSpawned& Item, float& OutMaxX) override
    {
        if (!IsSpawnCurrent(Selection,Item)) return false;
        Item.ActualPosition = RedFactionCharacterWeaponDropPrivate::ToRaw(LevelFrame,SpawnedActor->GetActorLocation());
        return SpawnedActor->GetDecodedDropModelMaximumX(OutMaxX);
    }
    virtual bool SetFinalPosition(const FRedFactionSelectedWeaponDropSelection& Selection,
        const FRedFactionSelectedWeaponDropSpawned& Item, const FVector3f& Position) override
    {
        return IsSpawnCurrent(Selection,Item) && SpawnedActor->FinalizeDecodedDropPosition(
            LevelFrame.TransformPosition(RedFactionCharacterWeaponDropPrivate::ToLocalUE(Position)*100.0));
    }
};

FRedFactionSelectedWeaponDropResult ARedFactionBrowserCharacter::ApplyDecodedPanicSelectedWeaponDrop(float NativeHeightRF)
{
    FDecodedSelectedWeaponDropBackend Backend(*this,NativeHeightRF);
    const auto Result = FRedFactionSelectedWeaponDropRuntime::Execute(Backend);
    if (Result.Outcome == ERedFactionSelectedWeaponDropOutcome::Unavailable)
        UE_LOG(LogTemp,Warning,TEXT("Original selected weapon drop is incomplete for %s: %s"),*GetName(),*Backend.Error);
    return Result;
}
