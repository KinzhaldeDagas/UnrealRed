#include "RedFactionGlowQuads.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"

namespace RedFactionGlowQuadsPrivate
{
    FString LayerKey(const FString& Texture, const bool bOnTop)
    {
        return (bOnTop ? TEXT("top|") : TEXT("deep|")) + Texture;
    }
}

void FRedFactionGlowQuads::FBatch::Add(
    const FVector& Center, const FVector& Right, const FVector& Up, const float Opacity, const FLinearColor& Tint)
{
    Positions.Append({Center - Right + Up, Center + Right + Up, Center + Right - Up, Center - Right - Up});
    UVs.Append({FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0), FVector2D(0.0, 1.0)});
    const FLinearColor Color(Tint.R, Tint.G, Tint.B, Opacity);
    Colors.Append({Color, Color, Color, Color});
}

bool FRedFactionGlowQuads::FBatch::AddBeam(
    const FVector& Start, const FVector& End, const float Width, const FVector& Eye, const float Opacity)
{
    const FVector Center = (Start + End) * 0.5;
    const FVector Side = FVector::CrossProduct(End - Start, Eye - Center).GetSafeNormal();
    if (Side.IsNearlyZero()) return false;
    Add(Center, Side * (Width * 0.5), (End - Start) * 0.5, Opacity);
    return true;
}

double FRedFactionGlowQuads::PullToEye(FVector& Center, const FVector& Eye, const double HalfWidth)
{
    const FVector ToEye = Eye - Center;
    const double Distance = ToEye.Size();
    // The original draws the player's own gun last. Here a sprite has to stay
    // behind it, so it never comes closer than the gun reaches.
    const double Pull = FMath::Min(HalfWidth, Distance - 130.0);
    if (Pull <= 0.0) return 1.0;
    Center += ToEye * (Pull / Distance);
    return 1.0 - Pull / Distance;
}

void FRedFactionGlowQuads::Present(UObject* Context, const FBatches& Hidden, const FBatches& OnTop, const bool bHeldGun)
{
    using namespace RedFactionGlowQuadsPrivate;
    TSet<FString> Used;
    for (const TPair<FString, FBatch>& Batch : Hidden) Used.Add(LayerKey(Batch.Key, false));
    for (const TPair<FString, FBatch>& Batch : OnTop) Used.Add(LayerKey(Batch.Key, true));
    for (TPair<FString, FLayer>& Layer : Layers)
        if (!Used.Contains(Layer.Key))
            if (UProceduralMeshComponent* Mesh = Layer.Value.Mesh.Get()) Mesh->SetVisibility(false);
    for (const TPair<FString, FBatch>& Batch : Hidden)
        if (!Batch.Value.Positions.IsEmpty()) Draw(Context, Batch.Key, false, false, Batch.Value);
    for (const TPair<FString, FBatch>& Batch : OnTop)
        if (!Batch.Value.Positions.IsEmpty()) Draw(Context, Batch.Key, true, bHeldGun, Batch.Value);
}

void FRedFactionGlowQuads::HideAll()
{
    for (TPair<FString, FLayer>& Layer : Layers)
        if (UProceduralMeshComponent* Mesh = Layer.Value.Mesh.Get()) Mesh->SetVisibility(false);
}

void FRedFactionGlowQuads::Reset()
{
    Layers.Reset();
    Holder.Reset();
}

void FRedFactionGlowQuads::Draw(UObject* Context, const FString& Texture, const bool bOnTop, const bool bHeldGun, const FBatch& Batch)
{
    FLayer& Layer = Layers.FindOrAdd(RedFactionGlowQuadsPrivate::LayerKey(Texture, bOnTop));
    if (Layer.bUnavailable) return;
    if (!Holder.IsValid())
    {
        FActorSpawnParameters Parameters;
        Parameters.ObjectFlags |= RF_Transient;
        Holder = Context->GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
        if (!Holder.IsValid()) return;
        USceneComponent* Root = NewObject<USceneComponent>(Holder.Get());
        Holder->SetRootComponent(Root);
        Root->RegisterComponent();
    }

    const int32 Count = Batch.Positions.Num() / 4;
    UProceduralMeshComponent* Mesh = Layer.Mesh.Get();
    if (Mesh && Layer.QuadCount == Count)
    {
        Mesh->UpdateMeshSection_LinearColor(0, Batch.Positions, {}, Batch.UVs, Batch.Colors, {});
        Mesh->SetVisibility(true);
        return;
    }

    TArray<int32> Indices;
    for (int32 Quad = 0; Quad < Count; ++Quad)
        for (const int32 Corner : {0, 1, 2, 0, 2, 3}) Indices.Add(Quad * 4 + Corner);
    if (Mesh)
    {
        Mesh->CreateMeshSection_LinearColor(0, Batch.Positions, Indices, {}, Batch.UVs, Batch.Colors, {}, false);
        Mesh->SetVisibility(true);
        Layer.QuadCount = Count;
        return;
    }

    FRedFactionMeshSection Section;
    Section.TextureName = Texture;
    Section.Positions = Batch.Positions;
    Section.Indices = Indices;
    Section.Normals.Init(FVector::UpVector, Batch.Positions.Num());
    Section.UV0 = Batch.UVs;
    Section.VertexColors = Batch.Colors;
    Section.bFullBright = true;
    Section.bTransparent = true;
    Section.bAdditive = true;
    Section.bDisableDepthTest = bOnTop && !bHeldGun;
    Section.TriangleFlags.Init(0x20, Count * 2);
    Section.DoubleSidedTriangleCount = Count * 2;

    Mesh = NewObject<UProceduralMeshComponent>(Holder.Get());
    Mesh->SetupAttachment(Holder->GetRootComponent());
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(false);
    Mesh->bAffectDistanceFieldLighting = false;
    Mesh->bUseAsyncCooking = false;
    if (bHeldGun) Mesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
    Mesh->RegisterComponent();
    FString Error;
    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(
            Context, Mesh, {Section}, false, Error, ERedFactionGraphicsPipeline::Unreal))
    {
        UE_LOG(LogTemp, Warning, TEXT("Glow %s is unavailable: %s"), *Texture, *Error);
        Mesh->DestroyComponent();
        Layer.bUnavailable = true;
        return;
    }
    // Glows keep their brightness on screen while the camera adapts. The
    // shared material stays as it is for other users of the picture.
    if (UMaterialInstanceDynamic* Shared = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)))
    {
        UMaterialInstanceDynamic* Own = UMaterialInstanceDynamic::Create(Shared->Parent, Mesh);
        Own->CopyMaterialUniformParameters(Shared);
        Own->SetScalarParameterValue(TEXT("PreviewExposureIndependence"), 1.0f);
        Mesh->SetMaterial(0, Own);
    }
    Layer.Mesh = Mesh;
    Layer.QuadCount = Count;
}
