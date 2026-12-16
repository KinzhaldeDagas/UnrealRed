#pragma once

#include "CoreMinimal.h"
#include "RedFactionVirtualFileSourceIdentity.h"

class UWorld;
class URedFactionInstallSubsystem;
class ARedFactionImportedLevelActor;
struct FRedFactionNativeMissionImportLease;

// Owned value of 4B7E00's initial room lookup and 4BC210 cache prefix. This is
// not a live point query or ROOM352 visibility. A later GeoMod operation does
// not undo an already completed native room assignment. Query topology fields
// fence the original lookup only, not the lifetime of the committed value.
struct FRedFactionNativeConstructorRoomReceipt
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TWeakObjectPtr<URedFactionInstallSubsystem> Install;
    TSharedPtr<const FRedFactionNativeMissionImportLease> ImportLease;
    FRedFactionVirtualFileSourceIdentity SourceIdentity;
    int64 Generation = 0;
    uint64 PublicationEpoch = 0;
    int32 SourceOrdinal = INDEX_NONE;
    int64 SourceUid = 0;
    FString ClassName;
    FString ScriptName;
    FString LogicalLevelFileName;
    FVector3f InitialPositionRF = FVector3f::ZeroVector;
    int64 TopologyGenerationAtQuery = 0;
    int64 TopologyHashAtQuery = 0;
    bool bWorldSolidPresenceKnown = false;
    bool bNativeWorldSolidPresent = false;
    bool bNativeMultiplayerKnown = false;
    uint8 NativeMultiplayerMode = 0;
    bool bRoomKnown = false;
    int32 RoomIndex = INDEX_NONE; // Known INDEX_NONE is native NULL, not unavailable.
    bool bNativeRejected = false; // Present worldsolid + SP type0 + NULL room.
};
