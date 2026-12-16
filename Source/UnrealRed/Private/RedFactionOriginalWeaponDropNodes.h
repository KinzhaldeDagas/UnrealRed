#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"
#include "RedFactionSelectedWeaponDropRuntime.h"

// Rows are local RF basis axes in the parent RF frame. A row vector rotates
// as v.X*Rows[0]+v.Y*Rows[1]+v.Z*Rows[2]; composition is Local*Parent.
namespace RedFactionOriginalWeaponDropNodes
{
    FRedFactionSelectedWeaponDropFrame Compose(
        const FRedFactionSelectedWeaponDropFrame& Local,
        const FRedFactionSelectedWeaponDropFrame& Parent);

    ERedFactionSelectedWeaponDropAccess FindCharacterNodeByName(
        const FRedFactionMeshAsset& Mesh, const FString& NodeName,
        int32& OutNativeNodeIndex, FString& OutError);

    ERedFactionSelectedWeaponDropAccess FindCharacterPrimaryAnchorNode(
        const FRedFactionMeshAsset& Mesh, int32& OutNativeNodeIndex, FString& OutError);

    ERedFactionSelectedWeaponDropAccess ResolveCharacterNodeFrame(
        const FRedFactionMeshAsset& Mesh, int32 NativeNodeIndex,
        TConstArrayView<FRedFactionSelectedWeaponDropFrame> CurrentPrimaryBoneFrames,
        FRedFactionSelectedWeaponDropFrame& OutModelFrame, FString& OutError);

    ERedFactionSelectedWeaponDropAccess ResolveCharacterPrimaryAnchor(
        const FRedFactionMeshAsset& Mesh,
        TConstArrayView<FRedFactionSelectedWeaponDropFrame> CurrentPrimaryBoneFrames,
        FRedFactionSelectedWeaponDropFrame& OutModelFrame, FString& OutError);

    ERedFactionSelectedWeaponDropAccess ResolveStaticWeaponGripOffset(
        const FRedFactionMeshAsset& Mesh, bool& OutHasGrip,
        FVector3f& OutOffsetRF, FString& OutError);
}
