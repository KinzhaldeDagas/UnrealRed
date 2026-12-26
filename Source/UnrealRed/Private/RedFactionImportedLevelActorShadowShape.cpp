#include "RedFactionImportedLevelActor.h"

#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "RenderUtils.h"

// A level is drawn in hundreds of pieces, one per picture and lightmap. Lamp
// shadows only need its shape, and their rays get through one piece much faster
// than through hundreds of overlapping ones.
namespace
{
    TAutoConsoleVariable<int32> CVarMergedShadowShape(
        TEXT("RF.MergedShadowShape"), 1,
        TEXT("1: lamp shadows see the solid parts of a level as one piece (Unreal look). 0: every piece on its own."));

    // Changes whenever a wall is blown open, a pane breaks or the level is replaced.
    uint32 Fingerprint(UProceduralMeshComponent& Mesh)
    {
        uint32 Hash = GetTypeHash(Mesh.GetNumSections());
        for (int32 Index = 0; Index < Mesh.GetNumSections(); ++Index)
        {
            const FProcMeshSection* Section = Mesh.GetProcMeshSection(Index);
            Hash = HashCombineFast(Hash, GetTypeHash(Section->ProcVertexBuffer.GetData()));
            Hash = HashCombineFast(Hash, GetTypeHash(Section->ProcVertexBuffer.Num()));
            Hash = HashCombineFast(Hash, GetTypeHash(Section->ProcIndexBuffer.Num()));
            Hash = HashCombineFast(Hash, GetTypeHash(Section->SectionLocalBox.Min));
            Hash = HashCombineFast(Hash, GetTypeHash(Section->SectionLocalBox.Max));
            Hash = HashCombineFast(Hash, GetTypeHash(Section->bSectionVisible));
            // Not the material itself: moving pictures change it all the time.
            const UMaterialInterface* Material = Mesh.GetMaterial(Index);
            Hash = HashCombineFast(Hash, Material ? Material->GetBlendMode() * 2 + Material->IsTwoSided() : 99);
        }
        return Hash;
    }
}

void ARedFactionImportedLevelActor::RefreshShadowShape()
{
    if (!ProceduralMeshComponent || !ProceduralMeshComponent->IsRegistered()) return;
    const bool bWanted = GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal && IsRayTracingEnabled() &&
        CVarMergedShadowShape.GetValueOnGameThread() != 0 && ProceduralMeshComponent->GetNumSections() > 0;
    if (!bWanted)
    {
        if (ShadowShapeMeshComponent)
        {
            ShadowShapeMeshComponent->DestroyComponent();
            ShadowShapeMeshComponent = nullptr;
            ProceduralMeshComponent->SetVisibleInRayTracing(true);
        }
        return;
    }
    const uint32 Now = Fingerprint(*ProceduralMeshComponent);
    if (ShadowShapeMeshComponent && Now == ShadowShapeFingerprint) return;
    ShadowShapeFingerprint = Now;

    if (!ShadowShapeMeshComponent)
    {
        ShadowShapeMeshComponent = NewObject<UProceduralMeshComponent>(
            this, MakeUniqueObjectName(this, UProceduralMeshComponent::StaticClass(), TEXT("ShadowShape")), RF_Transient);
        ShadowShapeMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ShadowShapeMeshComponent->SetCanEverAffectNavigation(false);
        // Only rays ever see it.
        ShadowShapeMeshComponent->SetRenderInMainPass(false);
        ShadowShapeMeshComponent->SetRenderInDepthPass(false);
        ShadowShapeMeshComponent->SetupAttachment(ProceduralMeshComponent);
        ShadowShapeMeshComponent->RegisterComponent();
    }
    ShadowShapeMeshComponent->ClearAllMeshSections();
    ShadowShapeMeshComponent->EmptyOverrideMaterials();

    // Solid walls seen from one side, and those seen from both.
    struct FSolid
    {
        TArray<FVector> Positions;
        TArray<int32> Indices;
        UMaterialInterface* Material = nullptr;
    } Solids[2];
    int32 Next = 0;
    for (int32 Index = 0; Index < ProceduralMeshComponent->GetNumSections(); ++Index)
    {
        const FProcMeshSection* Section = ProceduralMeshComponent->GetProcMeshSection(Index);
        UMaterialInterface* Material = ProceduralMeshComponent->GetMaterial(Index);
        if (!Section->bSectionVisible || Section->ProcIndexBuffer.IsEmpty()) continue;
        if (Material && Material->GetBlendMode() == BLEND_Opaque)
        {
            FSolid& Solid = Solids[Material->IsTwoSided() ? 1 : 0];
            Solid.Material = Material;
            const int32 First = Solid.Positions.Num();
            for (const FProcMeshVertex& Vertex : Section->ProcVertexBuffer) Solid.Positions.Add(Vertex.Position);
            for (const uint32 Corner : Section->ProcIndexBuffer) Solid.Indices.Add(First + static_cast<int32>(Corner));
        }
        else
        {
            // Light falls through the holes of a grate, so its picture is needed.
            FProcMeshSection Copy = *Section;
            Copy.bEnableCollision = false;
            ShadowShapeMeshComponent->SetProcMeshSection(Next, Copy);
            ShadowShapeMeshComponent->SetMaterial(Next++, Material);
        }
    }
    for (const FSolid& Solid : Solids)
    {
        if (Solid.Indices.IsEmpty()) continue;
        ShadowShapeMeshComponent->CreateMeshSection(
            Next, Solid.Positions, Solid.Indices, {}, {}, {}, TArray<FProcMeshTangent>(), false);
        ShadowShapeMeshComponent->SetMaterial(Next++, Solid.Material);
    }
    ShadowShapeMeshComponent->SetCastShadow(ProceduralMeshComponent->CastShadow);
    ProceduralMeshComponent->SetVisibleInRayTracing(false);
}
