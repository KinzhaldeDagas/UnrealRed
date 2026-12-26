#include "RedFactionRoomVisibilitySubsystem.h"
#include "RedFactionNativeRoomVisibility.h"
#include "RedFactionImportedLevelActor.h"
#include "SceneViewExtension.h"
#include "SceneView.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/PrimitiveComponent.h"
#include "RHI.h"
#include "UnrealClient.h"

namespace
{
// 57EBF0 clips six quads, so a box straddling the near plane can
// contribute an aperture even if some corners cannot be projected.
// UE supplies homogeneous view coordinates (0 <= Z <= W).
bool ProjectPortal(const FSceneView &View, const FTransform &Frame, const FVector &Min, const FVector &Max,
                   bool &Reject, FVector4f &Rect)
{
    const FBox Box = FBox(Min, Max).TransformBy(Frame);
    Reject = !View.ViewFrustum.IntersectBox(Box.GetCenter(), Box.GetExtent());
    if (Reject)
        return true;

    FVector4 Corners[8];
    for (int32 I = 0; I < 8; ++I)
    {
        const FVector Local((I & 1) ? Max.X : Min.X, (I & 2) ? Max.Y : Min.Y, (I & 4) ? Max.Z : Min.Z);
        Corners[I] = View.ViewMatrices.GetViewProjectionMatrix().TransformPosition(Frame.TransformPosition(Local));
        if (Corners[I].ContainsNaN())
            return false;
    }
    static constexpr int32 Faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                          {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    const auto Side = [](const FVector4 &P, int32 Plane) {
        switch (Plane)
        {
        case 0:
            return P.W - P.Z;
        case 1:
            return P.Z;
        case 2:
            return P.W + P.X;
        case 3:
            return P.W - P.X;
        case 4:
            return P.W + P.Y;
        default:
            return P.W - P.Y;
        }
    };
    const FIntRect &Viewport = View.UnscaledViewRect;
    FVector2D Lo(MAX_dbl, MAX_dbl), Hi(-MAX_dbl, -MAX_dbl);
    Reject = true;
    for (const auto &Face : Faces)
    {
        TArray<FVector4, TInlineAllocator<16>> Poly, Clipped;
        for (int32 Index : Face)
            Poly.Add(Corners[Index]);
        for (int32 Plane = 0; Plane < 6 && !Poly.IsEmpty(); ++Plane)
        {
            Clipped.Reset();
            FVector4 A = Poly.Last();
            double DA = Side(A, Plane);
            for (const FVector4 &B : Poly)
            {
                const double DB = Side(B, Plane);
                if ((DA < 0) != (DB < 0))
                    Clipped.Add(A + (B - A) * (DA / (DA - DB)));
                if (DB >= 0)
                    Clipped.Add(B);
                A = B;
                DA = DB;
            }
            Swap(Poly, Clipped);
        }
        for (const FVector4 &P : Poly)
        {
            if (P.W <= 0 || P.ContainsNaN())
                return false;
            const double X = Viewport.Min.X + (1 + P.X / P.W) * 0.5 * Viewport.Width();
            const double Y = Viewport.Min.Y + (1 - P.Y / P.W) * 0.5 * Viewport.Height();
            Lo.X = FMath::Min(Lo.X, X);
            Lo.Y = FMath::Min(Lo.Y, Y);
            Hi.X = FMath::Max(Hi.X, X);
            Hi.Y = FMath::Max(Hi.Y, Y);
            Reject = false;
        }
    }
    if (!Reject)
        Rect = FVector4f(Lo.X, Lo.Y, Hi.X, Hi.Y);
    return true;
}
} // namespace

struct FRedFactionRoomRendererState
{
    FRedFactionNativeRoomVisibility Visibility;
    int64 Generation = 0;
    uint64 Publication = 0;
    FTransform Frame = FTransform::Identity;
    double LastSeenSeconds = -1000.0;
};
class FRedFactionRoomViewExtension : public FSceneViewExtensionBase
{
    TWeakObjectPtr<URedFactionRoomVisibilitySubsystem> Owner;

  public:
    FRedFactionRoomViewExtension(const FAutoRegister &Auto, URedFactionRoomVisibilitySubsystem *In)
        : FSceneViewExtensionBase(Auto), Owner(In)
    {
    }
    virtual void BeginRenderViewFamily(FSceneViewFamily &Family) override
    {
        if (auto *O = Owner.Get())
            O->RenderViewFamily(Family);
    }
};
void URedFactionRoomVisibilitySubsystem::Initialize(FSubsystemCollectionBase &C)
{
    Super::Initialize(C);
    if (GetWorld() && GetWorld()->IsGameWorld())
        Extension = FSceneViewExtensions::NewExtension<FRedFactionRoomViewExtension>(this);
}
void URedFactionRoomVisibilitySubsystem::Deinitialize()
{
    Extension.Reset();
    States.Empty();
    Super::Deinitialize();
}
bool URedFactionRoomVisibilitySubsystem::Read352(const ARedFactionImportedLevelActor *Level, int32 Room,
                                                 uint8 &Out) const
{
    if (!IsInGameThread() || !IsValid(Level) || Level->GetWorld() != GetWorld() ||
        !Level->IsImportedRuntimeGeometryPublished())
        return false;
    const auto *Found =
        States.Find(TWeakObjectPtr<ARedFactionImportedLevelActor>(const_cast<ARedFactionImportedLevelActor *>(Level)));
    return Found && Found->IsValid() && (*Found)->Generation == Level->GetImportedLevelGeneration() &&
           (*Found)->Publication == Level->GetImportedRuntimeGeometryPublicationEpoch() &&
           (*Found)->Frame.Equals(Level->GetActorTransform(), 0.0) && (*Found)->Visibility.Read352(Room, Out);
}
void URedFactionRoomVisibilitySubsystem::DrawAllLampsFor(const float Seconds)
{
    DrawAllLampsUntil = FMath::Max(DrawAllLampsUntil, GetWorld()->GetRealTimeSeconds() + Seconds);
}
void URedFactionRoomVisibilitySubsystem::RenderViewFamily(FSceneViewFamily &Family)
{
    UWorld *World = GetWorld();
    if (!IsInGameThread() || GUsingNullRHI || !World || Family.Scene != World->Scene || !Family.RenderTarget)
        return;
    for (auto It = States.CreateIterator(); It; ++It)
        if (!It.Key().IsValid() || !It.Key()->IsImportedRuntimeGeometryPublished())
            It.RemoveCurrent();
    const FIntPoint Screen = Family.RenderTarget->GetSizeXY();
    if (Screen.X <= 0 || Screen.Y <= 0)
        return;
    for (TActorIterator<ARedFactionImportedLevelActor> It(World); It; ++It)
    {
        auto *Level = *It;
        if (!Level->IsImportedRuntimeGeometryPublished())
            continue;
        auto &Slot = States.FindOrAdd(Level);
        if (!Slot || Slot->Generation != Level->GetImportedLevelGeneration() ||
            Slot->Publication != Level->GetImportedRuntimeGeometryPublicationEpoch() ||
            !Slot->Frame.Equals(Level->GetActorTransform(), 0.0))
        {
            Slot = MakeShared<FRedFactionRoomRendererState>();
            Slot->Generation = Level->GetImportedLevelGeneration();
            Slot->Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
            Slot->Frame = Level->GetActorTransform();
            if (!Slot->Visibility.Initialize(Level->ImportedLevel))
            {
                Slot.Reset();
                continue;
            }
        }
        const auto State = Slot;
        const auto *Primitive = Cast<UPrimitiveComponent>(Level->GetRootComponent());
        if (Level->IsHidden() || !Primitive || !Primitive->IsRegistered() || !Primitive->IsVisible())
        {
            Slot.Reset();
            continue;
        }
        const FTransform Frame = State->Frame;
        int32 ViewRoom = INDEX_NONE;
        bool bPlayerView = false;
        for (const FSceneView *View : Family.Views)
        {
            // Only renderer world views containing this world primitive publish.
            // Arbitrary show-only thermal/scanner/entity captures are excluded.
            if (!View || View->bIsSceneCapture || View->bIsReflectionCapture)
                continue;
            State->Visibility.BeginGroup(GFrameCounter);
            if (View->HiddenPrimitives.Contains(Primitive->GetPrimitiveSceneId()) ||
                (View->ShowOnlyPrimitives.IsSet() &&
                 !View->ShowOnlyPrimitives->Contains(Primitive->GetPrimitiveSceneId())))
                continue;
            const FVector Eye = View->ViewMatrices.GetViewOrigin();
            int32 Start = INDEX_NONE;
            bPlayerView = true;
            if (!Level->QueryImportedNativeRoomAtWorldPoint(Eye, Start))
            {
                State->Visibility.InvalidateGroup();
                break;
            }
            ViewRoom = Start;
            const auto Project = [&](const FVector &Min, const FVector &Max, bool &Reject, FVector4f &Rect) {
                return ProjectPortal(*View, Frame, Min, Max, Reject, Rect);
            };
            if (!State->Visibility.RenderWorldPass(Start, Frame.InverseTransformPosition(Eye), Screen.X, Screen.Y,
                                                   Project))
                break;
        }
        if (!bPlayerView)
            continue;
        const double Now = World->GetRealTimeSeconds();
        TBitArray<> Seen(false, Level->ImportedLevel.Rooms.Num());
        uint8 bSeen = 0;
        bool bKnown = ViewRoom != INDEX_NONE;
        for (int32 Room = 0; bKnown && Room < Seen.Num(); ++Room)
        {
            bKnown = State->Visibility.Read352(Room, bSeen);
            Seen[Room] = bSeen != 0;
        }
        if (bKnown)
            State->LastSeenSeconds = Now;
        if (Now < DrawAllLampsUntil)
            Level->PresentLampsForView(nullptr, INDEX_NONE);
        else if (bKnown)
            Level->PresentLampsForView(&Seen, ViewRoom);
        else if (Now - State->LastSeenSeconds > 0.25) // A camera brushing a wall is outside for a moment.
            Level->PresentLampsForView(nullptr, INDEX_NONE);
    }
}
