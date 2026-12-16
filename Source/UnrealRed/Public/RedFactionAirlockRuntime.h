#pragma once
#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// RF room lookup uses eligible oriented faces, including portals, not room AABBs.
int32 FindRedFactionRoomForPoint(const FRedFactionLevelGeometry& Level, const FVector& LocalPoint);
TArray<int32> GetRedFactionRoomPortalIndices(const FRedFactionLevelGeometry& Level, int32 RoomIndex);
void InitializeRedFactionRoomPressure(const FRedFactionLevelGeometry& Level, TArray<bool>& OutPressurized);
int32 ResolveRedFactionAirlockAdjacentRoom(const FRedFactionLevelGeometry& Level,
    int32 AirlockRoom, int32 PlayerRoom, int32 MoverRoom, bool& bOutSinglePortal);

struct FRedFactionAirlockCycle
{
    int64 CycleDeadline = -1;
    int64 PressureDeadline = -1;
    bool IsArmed() const { return CycleDeadline >= 0; }
    void Arm(int64 Now);
    // Returns true only on the later pressure-stage update, never both stages
    // in one large frame. Caller toggles room pressure before dispatch.
    bool Step(int64 Now);
    void Reset() { CycleDeadline = PressureDeadline = -1; }
};
