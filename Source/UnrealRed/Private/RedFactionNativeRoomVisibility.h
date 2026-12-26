#pragma once
#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// Renderer-owned values:352 is a render-group union;353/depth/apertures are
// per-world-pass scratch. No AI trace or component-visibility value owns352.
class FRedFactionNativeRoomVisibility
{
  public:
    struct FRoom
    {
        bool Sky = false, Detail = false, Stop64 = false, Visible352 = false, Visited353 = false;
        int32 Depth = 255;
        FVector4f Rect = FVector4f(0, 0, 0, 0);
        TArray<int32> Portals;
    };
    struct FPortal
    {
        int32 A = INDEX_NONE, B = INDEX_NONE;
        FVector Min = FVector::ZeroVector, Max = FVector::ZeroVector;
        bool Checked = false, Rejected = false;
        FVector4f Rect = FVector4f(0, 0, 0, 0);
    };
    // Projection adapter returns availability separately from a native reject.
    using FProject = TFunctionRef<bool(const FVector &, const FVector &, bool &, FVector4f &)>;
    bool Initialize(const FRedFactionLevelGeometry &Geometry);
    void BeginGroup(uint64 Group);
    bool RenderWorldPass(int32 StartRoom, const FVector &ViewPoint, float Width, float Height, FProject Project);
    bool Read352(int32 Room, uint8 &Out) const;
    void InvalidateGroup()
    {
        if (!bBusy)
        {
            bPassComplete = false;
            bGroupFailed = true;
        }
    }
    bool IsInitialized() const
    {
        return bInitialized;
    }

  private:
    bool bInitialized = false, bGroupKnown = false, bGroupFailed = false, bPassComplete = false, bBusy = false;
    uint64 GroupId = 0;
    TArray<FRoom> Rooms;
    TArray<FPortal> Portals;
    TArray<int32> VisibleOrder;
};
