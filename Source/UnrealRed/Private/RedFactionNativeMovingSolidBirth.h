#pragma once

#include "CoreMinimal.h"
#include "RedFactionVirtualFileSourceIdentity.h"

class UWorld;
class URedFactionInstallSubsystem;
class ARedFactionImportedLevelActor;
struct FRedFactionNativeMissionImportLease;

//48A2B0 ->4B7E00(type9,roomNULL) consumes the ORIGINAL static world.
//A known NULL room rejects type9 in both SP and MP. Later topology changes
//cannot retry that allocation or replace an admitted4BC210 initial cache.
struct FRedFactionNativeMovingSolidBirthRow
{
    int32 SourceOrdinal = INDEX_NONE;
    int64 SourceUid = -1;
    FVector3f InitialPositionRF = FVector3f::ZeroVector;
    TArray<float> InitialBasisRF; //serialized forward/right/up, retained verbatim
    bool bRoomKnown = false;
    int32 RoomIndex = INDEX_NONE;
    bool bNativeRejected = false;
};

struct FRedFactionNativeMovingSolidBirthCohort
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TWeakObjectPtr<URedFactionInstallSubsystem> Install;
    TSharedPtr<const FRedFactionNativeMissionImportLease> ImportLease;
    FRedFactionVirtualFileSourceIdentity SourceIdentity;
    uint64 Publication = 0;
    FString LogicalLevelFileName;
    bool bWorldSolidPresenceKnown = false;
    bool bWorldSolidPresent = false;
    TArray<FRedFactionNativeMovingSolidBirthRow> Rows;
};
