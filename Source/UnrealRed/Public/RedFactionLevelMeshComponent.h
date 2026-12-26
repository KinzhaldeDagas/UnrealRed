#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionLevelMeshComponent.generated.h"

// A procedural mesh whose sections stay as they are between rebuilds, such as
// a level. The plug-in's own mesh is recorded again for every view and every
// shadowed light in every frame; this one is recorded once and kept by the
// renderer. UpdateMeshSection must not be used on it: the plug-in would treat
// this class's render data as its own. Creating and clearing sections is fine.
namespace RedFactionLevelMesh
{
    struct FSection;
    // For tests: what the renderer would keep.
    UNREALRED_API bool IsEveryMeshDrawn(FPrimitiveSceneProxy& Proxy, int32 Expected);
}

UCLASS()
class UNREALRED_API URedFactionLevelMeshComponent : public UProceduralMeshComponent
{
    GENERATED_BODY()

public:
    // For either kind of mesh.
    static void SetSectionVisible(UProceduralMeshComponent& Mesh, int32 Section, bool bVisible);
    virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
    virtual void BeginDestroy() override;

    // After a rebuild: how many sections had to be sent to the graphics card.
    int32 GetNewSectionCount() const { return NewSections; }

private:
    // What is on the graphics card, by section. A crater changes a few of
    // them; the others are used again by the next scene proxy.
    TArray<TSharedPtr<RedFactionLevelMesh::FSection>> Resident;
    int32 NewSections = 0;
};
