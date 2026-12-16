#include "RedFactionSelectedWeaponDropRuntime.h"
#include "RedFactionNativeInventory.h"

namespace RedFactionSelectedWeaponDropPrivate
{
    FVector3f Add(const FVector3f& A, const FVector3f& B)
    {
        return FVector3f(A.X+B.X, A.Y+B.Y, A.Z+B.Z);
    }

    FVector3f Multiply(const FVector3f& A, float Scale)
    {
        return FVector3f(A.X*Scale, A.Y*Scale, A.Z*Scale);
    }

    float Dot(const FVector3f& A, const FVector3f& B)
    {
        // 40D110 rounds its returned dot sum to a binary32 local.
        return static_cast<float>(static_cast<double>(A.X)*B.X + static_cast<double>(A.Y)*B.Y +
            static_cast<double>(A.Z)*B.Z);
    }

    FVector3f Cross(const FVector3f& A, const FVector3f& B)
    {
        return FVector3f(
            static_cast<float>(static_cast<double>(A.Y)*B.Z - static_cast<double>(A.Z)*B.Y),
            static_cast<float>(static_cast<double>(A.Z)*B.X - static_cast<double>(A.X)*B.Z),
            static_cast<float>(static_cast<double>(A.X)*B.Y - static_cast<double>(A.Y)*B.X));
    }

    FVector3f NormalizeOrUnitX(const FVector3f& Value)
    {
        const float SquaredLength = static_cast<float>(Dot(Value, Value));
        const float Length = FMath::Sqrt(SquaredLength);
        // 559300's ordered comparison also chooses unit X for NaN length.
        return Length > 0.0f ? Multiply(Value, 1.0f/Length) : FVector3f(1,0,0);
    }

    bool InInt32Range(int64 Value)
    {
        return Value >= MIN_int32 && Value <= MAX_int32;
    }
}

FRedFactionSelectedWeaponDropResult FRedFactionSelectedWeaponDropRuntime::Execute(
    IRedFactionSelectedWeaponDropBackend& Backend)
{
    using namespace RedFactionSelectedWeaponDropPrivate;
    FRedFactionSelectedWeaponDropResult Result;
    FRedFactionSelectedWeaponDropSelection Selection;
    const auto Access = Backend.ReadSelection(Selection);
    if (Access != ERedFactionSelectedWeaponDropAccess::Ready)
    {
        Result.Outcome = Access == ERedFactionSelectedWeaponDropAccess::NativeRejected
            ? ERedFactionSelectedWeaponDropOutcome::NativeRejected
            : ERedFactionSelectedWeaponDropOutcome::Unavailable;
        return Result;
    }
    const auto Current = [&]() { return Backend.IsCurrent(Selection); };
    const auto Changed = [&]()
    {
        Result.Outcome = ERedFactionSelectedWeaponDropOutcome::OwnerChanged;
        return Result;
    };
    if (!Current()) return Changed();
    if (Selection.OwnerToken == 0) return Result;
    if (Selection.HostInventoryIndex < 0 || Selection.NativeWeaponIndex < 0 ||
        Selection.bGrenade || Selection.bNoDrop)
    {
        Result.Outcome = ERedFactionSelectedWeaponDropOutcome::NativeRejected;
        return Result;
    }
    const int32 TotalAmmo = RedFactionNativeInventory::WrapAdd(Selection.LoadedAmmo, Selection.ReserveAmmo);
    if (TotalAmmo <= 0)
    {
        Result.Outcome = ERedFactionSelectedWeaponDropOutcome::NativeRejected;
        return Result;
    }
    FRedFactionSelectedWeaponDropResources Resources;
    const auto ResourceAccess = Backend.ResolveResources(Selection, Resources);
    if (!Current()) return Changed();
    if (ResourceAccess != ERedFactionSelectedWeaponDropAccess::Ready)
    {
        Result.Outcome = ResourceAccess == ERedFactionSelectedWeaponDropAccess::NativeRejected
            ? ERedFactionSelectedWeaponDropOutcome::NativeRejected
            : ERedFactionSelectedWeaponDropOutcome::Unavailable;
        return Result;
    }
    if (Resources.ItemDefinitionToken == 0)
    {
        Result.Outcome = ERedFactionSelectedWeaponDropOutcome::NativeRejected;
        return Result;
    }
    if (Resources.ResourceToken == 0) return Result;
    if (Selection.NativeMultiplayerMode == 1)
    {
        Result.Count = static_cast<int32>(TotalAmmo);
    }
    else
    {
        const float Fraction = Backend.RandomRange(0.0f, 0.20000000298023224f);
        if (!Current()) return Changed();
        const double Reduction = static_cast<double>(Fraction) * Selection.ActiveClipSize;
        if (!FMath::IsFinite(Fraction) || Fraction < 0.0f || Fraction > 0.20000000298023224f ||
            !FMath::IsFinite(Reduction) || Reduction < MIN_int32 || Reduction > MAX_int32) return Result;
        const int64 Count = static_cast<int64>(Selection.ActiveClipSize) - static_cast<int32>(Reduction);
        if (!InInt32Range(Count)) return Result;
        Result.Count = FMath::Max(static_cast<int32>(Count), 4);
    }
    uint64 ItemToken = Resources.ItemDefinitionToken;
    if (Resources.bRemoteCharges)
    {
        const bool bAvailable = Backend.ResolveRemoteChargeItem(Selection, ItemToken, ItemToken);
        if (!Current()) return Changed();
        if (!bAvailable) return Result;
    }
    const FVector3f Start = Selection.BodyPosition;
    const FVector3f End(Start.X,
        static_cast<float>(static_cast<double>(Start.Y) - static_cast<double>(Selection.AIHeight)*4.0), Start.Z);
    const bool bRemoved = Backend.RemoveSelected(Selection);
    if (bRemoved) Result.bSelectionRemoved = true;
    if (!Current() || !bRemoved) return Changed();
    FRedFactionSelectedWeaponDropContact Contact;
    const bool bGroundAvailable = Backend.QueryGround(Selection, Start, End, 0.10000000149011612f, 0x2000u, Contact);
    if (!Current()) return Changed();
    if (!bGroundAvailable) return Result;
    if (Contact.HitCount <= 0)
    {
        Result.Outcome = ERedFactionSelectedWeaponDropOutcome::RemovedNoGround;
        return Result;
    }
    FRedFactionSelectedWeaponDropFrame Frame = Resources.InitialFrame;
    Frame.Position = Contact.Position;
    if (Dot(Frame.Rows[0], Contact.Normal) > 0.0)
    {
        Frame.Rows[1] = NormalizeOrUnitX(Cross(Frame.Rows[2], Contact.Normal));
        Frame.Rows[2] = Cross(Contact.Normal, Frame.Rows[1]);
    }
    else
    {
        Frame.Rows[1] = NormalizeOrUnitX(Cross(Contact.Normal, Frame.Rows[2]));
        Frame.Rows[2] = Cross(Frame.Rows[1], Contact.Normal);
    }
    Frame.Rows[0] = Cross(Frame.Rows[1], Frame.Rows[2]);
    if (Selection.NativeMultiplayerMode != 0)
        Frame.Position = Add(Frame.Position, Multiply(Contact.Normal, 0.5f));
    FRedFactionSelectedWeaponDropSpawnRequest Request;
    Request.OwnerToken = Selection.OwnerToken;
    Request.ResourceToken = Resources.ResourceToken;
    Request.ItemDefinitionToken = ItemToken;
    Request.Count = Result.Count;
    Request.Frame = Frame;
    FRedFactionSelectedWeaponDropSpawned Spawned;
    const bool bSpawnAvailable = Backend.Spawn(Selection, Request, Spawned);
    Result.SpawnedToken = Spawned.Token;
    Result.bSpawned = Spawned.Token != 0;
    if (!Current()) return Changed();
    if (!bSpawnAvailable) return Result;
    if (!Result.bSpawned)
    {
        Result.Outcome = ERedFactionSelectedWeaponDropOutcome::SpawnFailed;
        return Result;
    }
    const auto SpawnCurrent = [&]()
    {
        return Spawned.Token == Result.SpawnedToken && Current() &&
            Backend.IsSpawnCurrent(Selection, Spawned);
    };
    if (!SpawnCurrent()) return Changed();
    const bool bMarked = Backend.MarkDroppedFlag8(Selection, Spawned);
    if (!SpawnCurrent()) return Changed();
    if (!bMarked) return Result;
    float MaximumX = 0.0f;
    const bool bBoundsAvailable = Backend.GetSpawnedModelMaxX(Selection, Spawned, MaximumX);
    if (!SpawnCurrent()) return Changed();
    if (!bBoundsAvailable) return Result;
    const FVector3f FinalPosition = Add(Spawned.ActualPosition, Multiply(Contact.Normal, MaximumX));
    const bool bPositioned = Backend.SetFinalPosition(Selection, Spawned, FinalPosition);
    if (!SpawnCurrent()) return Changed();
    if (!bPositioned) return Result;
    Result.Outcome = ERedFactionSelectedWeaponDropOutcome::Spawned;
    return Result;
}
