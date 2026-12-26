#include "RedFactionLevelMeshComponent.h"

#include "DynamicMeshBuilder.h"
#include "Hash/CityHash.h"
#include "Engine/Engine.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialRelevance.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshBatch.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RayTracingGeometry.h"
#include "RayTracingInstance.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "StaticMeshResources.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#endif

namespace RedFactionLevelMesh
{
    struct FSection
    {
        explicit FSection(const ERHIFeatureLevel::Type Level) : VertexFactory(Level, "RedFactionLevelMesh") {}
        ~FSection()
        {
            Buffers.PositionVertexBuffer.ReleaseResource();
            Buffers.StaticMeshVertexBuffer.ReleaseResource();
            Buffers.ColorVertexBuffer.ReleaseResource();
            Indices.ReleaseResource();
            VertexFactory.ReleaseResource();
#if RHI_RAYTRACING
            RayTracing.ReleaseResource();
#endif
        }
        FStaticMeshVertexBuffers Buffers;
        FDynamicMeshIndexBuffer32 Indices;
        FLocalVertexFactory VertexFactory;
        uint64 Contents = 0;
#if RHI_RAYTRACING
        FRayTracingGeometry RayTracing;
#endif
    };

    // The padding inside a vertex is part of this; it does not move while the
    // section is left alone, and a needless rebuild is the worst it can cause.
    uint64 Hash(const FProcMeshSection& Source)
    {
        return CityHash64WithSeed(reinterpret_cast<const char*>(Source.ProcVertexBuffer.GetData()),
            Source.ProcVertexBuffer.Num() * sizeof(FProcMeshVertex),
            CityHash64(reinterpret_cast<const char*>(Source.ProcIndexBuffer.GetData()), Source.ProcIndexBuffer.Num() * sizeof(uint32)));
    }

    // The buffers have to be given back on the render thread.
    void Release(TSharedPtr<FSection>&& Section)
    {
        if (!Section.IsValid()) return;
        ENQUEUE_RENDER_COMMAND(ReleaseRedFactionLevelMeshSection)([Old = MoveTemp(Section)](FRHICommandListImmediate&) mutable { Old.Reset(); });
    }

    struct FDrawn
    {
        TSharedPtr<FSection> Section;
        UMaterialInterface* Material = nullptr;
        int32 Index = 0;
    };

    class FProxy final : public FPrimitiveSceneProxy
    {
    public:
        FProxy(URedFactionLevelMeshComponent& Component, TArray<TSharedPtr<FSection>>& Resident, int32& NewSections)
            : FPrimitiveSceneProxy(&Component), Relevance(Component.GetMaterialRelevance(GetScene().GetShaderPlatform()))
        {
            NewSections = 0;
            for (int32 Index = Component.GetNumSections(); Index < Resident.Num(); ++Index) Release(MoveTemp(Resident[Index]));
            Resident.SetNum(Component.GetNumSections());
            for (int32 Index = 0; Index < Component.GetNumSections(); ++Index)
            {
                const FProcMeshSection& Source = *Component.GetProcMeshSection(Index);
                if (!Source.bSectionVisible || Source.ProcIndexBuffer.IsEmpty() || Source.ProcVertexBuffer.IsEmpty()) continue;
                FDrawn& Drawn = Sections.AddDefaulted_GetRef();
                Drawn.Index = Index;
                Drawn.Material = Component.GetMaterial(Index);
                if (!Drawn.Material) Drawn.Material = UMaterial::GetDefaultMaterial(MD_Surface);
                const uint64 Contents = Hash(Source);
                if (Resident[Index].IsValid() && Resident[Index]->Contents == Contents)
                {
                    Drawn.Section = Resident[Index];
                    continue;
                }
                Release(MoveTemp(Resident[Index]));
                Drawn.Section = Resident[Index] = MakeShared<FSection>(GetScene().GetFeatureLevel());
                ++NewSections;
                TArray<FDynamicMeshVertex> Vertices;
                Vertices.Reserve(Source.ProcVertexBuffer.Num());
                for (const FProcMeshVertex& From : Source.ProcVertexBuffer)
                {
                    FDynamicMeshVertex& To = Vertices.AddDefaulted_GetRef();
                    To.Position = FVector3f(From.Position);
                    To.Color = From.Color;
                    To.TextureCoordinate[0] = FVector2f(From.UV0);
                    To.TextureCoordinate[1] = FVector2f(From.UV1);
                    To.TextureCoordinate[2] = FVector2f(From.UV2);
                    To.TextureCoordinate[3] = FVector2f(From.UV3);
                    To.TangentX = From.Tangent.TangentX;
                    To.TangentZ = From.Normal;
                    To.TangentZ.Vector.W = From.Tangent.bFlipTangentY ? -127 : 127;
                }
                FSection& New = *Drawn.Section;
                New.Contents = Contents;
                New.Indices.Indices = Source.ProcIndexBuffer;
                New.Buffers.InitFromDynamicVertex(&New.VertexFactory, Vertices, 4);
                BeginInitResource(&New.Buffers.PositionVertexBuffer);
                BeginInitResource(&New.Buffers.StaticMeshVertexBuffer);
                BeginInitResource(&New.Buffers.ColorVertexBuffer);
                BeginInitResource(&New.Indices);
                BeginInitResource(&New.VertexFactory);
#if RHI_RAYTRACING
                if (IsRayTracingEnabled())
                {
                    ENQUEUE_RENDER_COMMAND(InitRedFactionLevelMeshRayTracing)(
                        [Keep = Drawn.Section, &New, Name = Component.GetFName()](FRHICommandListImmediate& RHICmdList)
                    {
                        FRayTracingGeometryInitializer Start;
                        Start.DebugName = Name;
                        Start.IndexBuffer = New.Indices.IndexBufferRHI;
                        Start.TotalPrimitiveCount = New.Indices.Indices.Num() / 3;
                        Start.GeometryType = RTGT_Triangles;
                        Start.bFastBuild = true;
                        Start.bAllowUpdate = false;
                        FRayTracingGeometrySegment Segment;
                        Segment.VertexBuffer = New.Buffers.PositionVertexBuffer.VertexBufferRHI;
                        Segment.MaxVertices = New.Buffers.PositionVertexBuffer.GetNumVertices();
                        Segment.NumPrimitives = Start.TotalPrimitiveCount;
                        Start.Segments.Add(Segment);
                        New.RayTracing.SetInitializer(Start);
                        New.RayTracing.InitResource(RHICmdList);
                    });
                }
#endif
            }
        }

        virtual SIZE_T GetTypeHash() const override { static size_t Unique; return reinterpret_cast<size_t>(&Unique); }
        virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }
        virtual bool CanBeOccluded() const override { return !Relevance.bDisableDepthTest; }

        virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
        {
            FPrimitiveViewRelevance Result;
            const bool bDebug = View->Family->EngineShowFlags.Wireframe || View->Family->EngineShowFlags.Collision;
            Result.bDrawRelevance = IsShown(View);
            Result.bShadowRelevance = IsShadowCast(View);
            Result.bStaticRelevance = !bDebug;
            Result.bDynamicRelevance = bDebug;
            Result.bRenderInMainPass = ShouldRenderInMainPass();
            Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
            Result.bRenderCustomDepth = ShouldRenderCustomDepth();
            Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
            Relevance.SetPrimitiveViewRelevance(Result);
            Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
            return Result;
        }

        virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override
        {
            PDI->ReserveMemoryForMeshes(Sections.Num());
            for (const FDrawn& Drawn : Sections)
            {
                FMeshBatch Mesh = MakeMesh(Drawn);
                Mesh.Elements[0].PrimitiveUniformBuffer = GetUniformBuffer();
                PDI->DrawMesh(Mesh, FLT_MAX);
            }
        }

        virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& Family,
            const uint32 VisibilityMap, FMeshElementCollector& Collector) const override
        {
            FMaterialRenderProxy* Lines = nullptr;
            if (AllowDebugViewmodes() && Family.EngineShowFlags.Wireframe)
            {
                FColoredMaterialRenderProxy* New = new FColoredMaterialRenderProxy(
                    GEngine->WireframeMaterial ? GEngine->WireframeMaterial->GetRenderProxy() : nullptr, FLinearColor(0.0f, 0.5f, 1.0f));
                Collector.RegisterOneFrameMaterialProxy(New);
                Lines = New;
            }
            for (const FDrawn& Drawn : Sections)
                for (int32 View = 0; View < Views.Num(); ++View)
                    if (VisibilityMap & 1u << View)
                    {
                        FMeshBatch& Mesh = Collector.AllocateMesh();
                        Mesh = MakeMesh(Drawn);
                        if (Lines) { Mesh.MaterialRenderProxy = Lines; Mesh.bWireframe = true; }
                        Mesh.Elements[0].PrimitiveUniformBufferResource = &OneFrame(Collector);
                        Collector.AddMesh(View, Mesh);
                    }
        }

#if RHI_RAYTRACING
        virtual bool IsRayTracingRelevant() const override { return true; }
        virtual bool HasRayTracingRepresentation() const override { return true; }
        virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override
        {
            static const auto* Enabled = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.ProceduralMeshes"));
            if (Enabled && !Enabled->GetValueOnRenderThread()) return;
            const uint32 VisibilityMap = Collector.GetVisibilityMap();
            const TConstArrayView<const FSceneView*> Views = Collector.GetViews();
            const int32 First = FMath::CountTrailingZeros(VisibilityMap);
            if (!Views.IsValidIndex(First)) return;
            const TUniformBuffer<FPrimitiveUniformShaderParameters>* Shared = nullptr;
            for (const FDrawn& Drawn : Sections)
            {
                if (!Drawn.Section->RayTracing.IsValid()) continue;
                if (!Shared) Shared = &OneFrame(Collector);
                FMeshBatch Mesh = MakeMesh(Drawn);
                Mesh.CastRayTracedShadow = IsShadowCast(Views[First]);
                Mesh.Elements[0].PrimitiveUniformBufferResource = Shared;
                FRayTracingInstance Instance;
                Instance.Geometry = &Drawn.Section->RayTracing;
                Instance.InstanceTransforms.Add(GetLocalToWorld());
                Instance.Materials.Add(Mesh);
                for (int32 View = 0; View < Views.Num(); ++View)
                    if (VisibilityMap & 1u << View) Collector.AddRayTracingInstance(View, Instance);
            }
        }
#endif

    private:
        FMeshBatch MakeMesh(const FDrawn& Drawn) const
        {
            const FSection& Section = *Drawn.Section;
            FMeshBatch Mesh;
            Mesh.VertexFactory = &Section.VertexFactory;
            Mesh.MaterialRenderProxy = Drawn.Material->GetRenderProxy();
            Mesh.ReverseCulling = IsLocalToWorldDeterminantNegative();
            Mesh.Type = PT_TriangleList;
            Mesh.DepthPriorityGroup = SDPG_World;
            Mesh.bCanApplyViewModeOverrides = false;
            Mesh.SegmentIndex = 0;
            // Without a level of detail the renderer never picks a kept mesh.
            Mesh.LODIndex = 0;
            // Glass and other see-through sections keep their order.
            Mesh.MeshIdInPrimitive = static_cast<uint16>(Drawn.Index);
            FMeshBatchElement& Element = Mesh.Elements[0];
            Element.IndexBuffer = &Section.Indices;
            Element.FirstIndex = 0;
            Element.NumPrimitives = Section.Indices.Indices.Num() / 3;
            Element.MinVertexIndex = 0;
            Element.MaxVertexIndex = Section.Buffers.PositionVertexBuffer.GetNumVertices() - 1;
            return Mesh;
        }
        template <typename FCollector>
        const TUniformBuffer<FPrimitiveUniformShaderParameters>& OneFrame(FCollector& Collector) const
        {
            auto& Buffer = Collector.template AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
            FPrimitiveUniformShaderParametersBuilder Builder;
            BuildUniformShaderParameters(Builder);
            Buffer.Set(Collector.GetRHICommandList(), Builder);
            return Buffer.UniformBuffer;
        }

        TArray<FDrawn> Sections;
        FMaterialRelevance Relevance;
    };
}

bool RedFactionLevelMesh::IsEveryMeshDrawn(FPrimitiveSceneProxy& Proxy, const int32 Expected)
{
    struct FCollect final : FStaticPrimitiveDrawInterface
    {
        int32 Drawn = 0;
        virtual void SetHitProxy(HHitProxy*) override {}
        virtual void ReserveMemoryForMeshes(int32) override {}
        virtual void DrawMesh(const FMeshBatch& Mesh, const float ScreenSize) override
        {
            Drawn += Mesh.LODIndex == 0 && ScreenSize == FLT_MAX && Mesh.HasAnyDrawCalls() && Mesh.VertexFactory && Mesh.MaterialRenderProxy;
        }
    } Collect;
    Proxy.DrawStaticElements(&Collect);
    return Collect.Drawn == Expected;
}

FPrimitiveSceneProxy* URedFactionLevelMeshComponent::CreateSceneProxy()
{
    return GetNumSections() > 0 ? new RedFactionLevelMesh::FProxy(*this, Resident, NewSections) : nullptr;
}

void URedFactionLevelMeshComponent::BeginDestroy()
{
    for (TSharedPtr<RedFactionLevelMesh::FSection>& Section : Resident) RedFactionLevelMesh::Release(MoveTemp(Section));
    Resident.Reset();
    Super::BeginDestroy();
}

void URedFactionLevelMeshComponent::SetSectionVisible(UProceduralMeshComponent& Mesh, const int32 Section, const bool bVisible)
{
    if (!Mesh.IsA<URedFactionLevelMeshComponent>()) { Mesh.SetMeshSectionVisible(Section, bVisible); return; }
    FProcMeshSection* Found = Mesh.GetProcMeshSection(Section);
    if (!Found || Found->bSectionVisible == bVisible) return;
    Found->bSectionVisible = bVisible;
    Mesh.MarkRenderStateDirty();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLevelMeshTest, "UnrealRed.Scene.LevelMeshIsKept",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionLevelMeshTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
    Context.SetCurrentWorld(World);
    auto* Mesh = NewObject<URedFactionLevelMeshComponent>(World->GetWorldSettings());
    const auto Section = [Mesh](const int32 Index, const double Size)
    {
        Mesh->CreateMeshSection(Index, {FVector::ZeroVector, FVector(Size, 0, 0), FVector(0, Size, 0)}, {0, 1, 2},
            {FVector::UpVector, FVector::UpVector, FVector::UpVector}, {}, TArray<FColor>(), {}, false);
    };
    for (int32 Index = 0; Index < 3; ++Index) Section(Index, 10.0 + Index);
    Mesh->RegisterComponentWithWorld(World);
    const auto Draws = [&](const int32 Expected)
    {
        FPrimitiveSceneProxy* Proxy = Mesh->CreateSceneProxy();
        if (!Proxy) return false;
        FlushRenderingCommands();
        const bool bAll = RedFactionLevelMesh::IsEveryMeshDrawn(*Proxy, Expected);
        ENQUEUE_RENDER_COMMAND(DeleteRedFactionTestProxy)([Proxy](FRHICommandListImmediate&) { delete Proxy; });
        FlushRenderingCommands();
        return bAll;
    };
    TestTrue(TEXT("Every section is offered to the renderer in a way it draws"), Draws(3));
    Section(1, 40.0);
    TestTrue(TEXT("So it is after one of them has changed"), Draws(3));
    TestEqual(TEXT("and only that one is sent again"), Mesh->GetNewSectionCount(), 1);
    URedFactionLevelMeshComponent::SetSectionVisible(*Mesh, 0, false);
    TestTrue(TEXT("A hidden section is left out"), Draws(2));
    URedFactionLevelMeshComponent::SetSectionVisible(*Mesh, 0, true);
    TestTrue(TEXT("and comes back"), Draws(3));
    Mesh->DestroyComponent();
    GEngine->DestroyWorldContext(World);
    World->DestroyWorld(false);
    return !HasAnyErrors();
}
#endif
