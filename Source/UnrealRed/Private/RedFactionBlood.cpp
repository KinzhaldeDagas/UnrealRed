#include "RedFactionBlood.h"

#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportTypes.h"
#include "Components/CapsuleComponent.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace RedFactionBloodPrivate
{
    constexpr int32 ShapeSize = 256;
    constexpr int32 Variants = 3;
    constexpr float StainDepth = 7.0f;

    void Dab(TArray<float>& Depth, const int32 Size, const FVector2f& Center, const float Radius, const float Strength)
    {
        // Overlapping drops flow into each other, so depths add up smoothly.
        const float Reach = Radius * 1.9f;
        const int32 X0 = FMath::Max(FMath::FloorToInt32((Center.X - Reach) * Size), 0);
        const int32 X1 = FMath::Min(FMath::CeilToInt32((Center.X + Reach) * Size), Size - 1);
        const int32 Y0 = FMath::Max(FMath::FloorToInt32((Center.Y - Reach) * Size), 0);
        const int32 Y1 = FMath::Min(FMath::CeilToInt32((Center.Y + Reach) * Size), Size - 1);
        for (int32 Y = Y0; Y <= Y1; ++Y)
            for (int32 X = X0; X <= X1; ++X)
            {
                const float Far = (FVector2f((X + 0.5f) / Size, (Y + 0.5f) / Size) - Center).Size() / Reach;
                if (Far >= 1.0f) continue;
                const float Falloff = FMath::Square(1.0f - Far * Far);
                Depth[Y * Size + X] += Strength * Falloff;
            }
    }

    void Streak(TArray<float>& Depth, const int32 Size, const FVector2f& From, const FVector2f& To,
        const float RadiusFrom, const float RadiusTo, const float Strength)
    {
        const float Length = (To - From).Size();
        const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Length / FMath::Max(FMath::Min(RadiusFrom, RadiusTo) * 0.6f, 0.002f)), 1, 200);
        for (int32 Step = 0; Step <= Steps; ++Step)
        {
            const float T = static_cast<float>(Step) / Steps;
            Dab(Depth, Size, FMath::Lerp(From, To, T), FMath::Lerp(RadiusFrom, RadiusTo, T), Strength);
        }
    }

    UTexture2D* CreateShapeTexture(const ERedFactionBloodShape Shape, const int32 Variant)
    {
        TArray<float> Depth;
        if (!BuildRedFactionBloodShape(Shape, Variant, ShapeSize, Depth)) return nullptr;
        UTexture2D* Texture = UTexture2D::CreateTransient(ShapeSize, ShapeSize, PF_B8G8R8A8);
        if (!Texture) return nullptr;
        Texture->SRGB = false;
        Texture->CompressionSettings = TC_VectorDisplacementmap;
        Texture->Filter = TF_Trilinear;
        Texture->AddressX = Texture->AddressY = TA_Clamp;
        FTexturePlatformData* Data = Texture->GetPlatformData();
        for (int32 Size = ShapeSize, Level = 0; Size >= 4; Size /= 2, ++Level)
        {
            if (Level > 0)
            {
                TArray<float> Smaller;
                Smaller.SetNumUninitialized(Size * Size);
                for (int32 Y = 0; Y < Size; ++Y)
                    for (int32 X = 0; X < Size; ++X)
                    {
                        const float* Row = Depth.GetData() + Y * 2 * Size * 2 + X * 2;
                        Smaller[Y * Size + X] = 0.25f * (Row[0] + Row[1] + Row[Size * 2] + Row[Size * 2 + 1]);
                    }
                Depth = MoveTemp(Smaller);
                FTexture2DMipMap* Mip = new FTexture2DMipMap(Size, Size);
                Data->Mips.Add(Mip);
                Mip->BulkData.Lock(LOCK_READ_WRITE);
                Mip->BulkData.Realloc(static_cast<int64>(Size) * Size * 4);
                Mip->BulkData.Unlock();
            }
            FTexture2DMipMap& Mip = Data->Mips[Level];
            uint8* Texels = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
            for (int32 Index = 0; Index < Size * Size; ++Index)
            {
                const uint8 Value = static_cast<uint8>(FMath::RoundToInt32(FMath::Clamp(Depth[Index], 0.0f, 1.0f) * 255.0f));
                Texels[Index * 4] = Texels[Index * 4 + 1] = Texels[Index * 4 + 2] = Texels[Index * 4 + 3] = Value;
            }
            Mip.BulkData.Unlock();
        }
        Texture->UpdateResource();
        return Texture;
    }

    UTexture2D* GetShapeTexture(const ERedFactionBloodShape Shape, const int32 Variant)
    {
        // Small, and shared by every level of a session.
        static TStrongObjectPtr<UTexture2D> Textures[static_cast<int32>(ERedFactionBloodShape::Count)][Variants];
        TStrongObjectPtr<UTexture2D>& Texture = Textures[static_cast<int32>(Shape)][Variant % Variants];
        if (!Texture.IsValid()) Texture.Reset(CreateShapeTexture(Shape, Variant % Variants));
        return Texture.Get();
    }

    UMaterialInterface* LoadBloodMaterial(const TCHAR* Name)
    {
        return LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/RedFaction/Materials/%s.%s"), Name, Name));
    }

    // A decal looks along its X axis. The engine draws the picture's right along
    // Z and its down along Y. Along points to the right of the picture.
    FQuat FaceSurface(const FVector& Normal, const FVector& Along)
    {
        FVector Right = FVector::VectorPlaneProject(Along, Normal).GetSafeNormal();
        if (Right.IsNearlyZero())
        {
            FVector Other;
            Normal.FindBestAxisVectors(Right, Other);
        }
        return FRotationMatrix::MakeFromXZ(-Normal, Right).ToQuat();
    }
}

bool BuildRedFactionBloodShape(
    const ERedFactionBloodShape Shape, const int32 Variant, const int32 Size, TArray<float>& OutDepth)
{
    using namespace RedFactionBloodPrivate;
    if (Size < 16 || Size > 1024 || Shape >= ERedFactionBloodShape::Count) return false;
    OutDepth.Init(0.0f, Size * Size);
    FRandomStream Random(1301 + Variant * 977 + static_cast<int32>(Shape) * 7723);
    const FVector2f Middle(0.5f, 0.5f);
    const auto Ray = [](const float Angle) { return FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)); };
    switch (Shape)
    {
        case ERedFactionBloodShape::Splat:
        case ERedFactionBloodShape::Drip:
        {
            const FVector2f Core = Shape == ERedFactionBloodShape::Drip ? FVector2f(0.5f, 0.24f) : Middle;
            const float Scale = Shape == ERedFactionBloodShape::Drip ? 0.48f : 1.0f;
            for (int32 Blob = 0; Blob < 16; ++Blob)
                Dab(OutDepth, Size, Core + Ray(Random.FRandRange(0.0f, UE_TWO_PI)) * Random.FRandRange(0.0f, 0.13f) * Scale,
                    Random.FRandRange(0.04f, 0.10f) * Scale, 0.32f);
            for (int32 Index = 0; Index < 34; ++Index)
            {
                const FVector2f Way = Ray(Random.FRandRange(0.0f, UE_TWO_PI));
                const float Reach = FMath::Lerp(0.16f, 0.44f, FMath::Square(Random.FRand())) * Scale;
                const float Width = Random.FRandRange(0.006f, 0.017f) * Scale;
                Streak(OutDepth, Size, Core + Way * 0.10f * Scale, Core + Way * Reach, Width, Width * 0.35f, 0.17f);
                Dab(OutDepth, Size, Core + Way * (Reach + 0.012f * Scale), Width * Random.FRandRange(0.8f, 1.6f), 0.55f);
            }
            for (int32 Index = 0; Index < 90; ++Index)
                Dab(OutDepth, Size, Core + Ray(Random.FRandRange(0.0f, UE_TWO_PI)) * Random.FRandRange(0.12f, 0.46f) * Scale,
                    Random.FRandRange(0.0025f, 0.008f), 0.6f);
            if (Shape == ERedFactionBloodShape::Drip)
                for (int32 Index = 0; Index < 7; ++Index)
                {
                    FVector2f At = Core + FVector2f(Random.FRandRange(-0.13f, 0.13f), Random.FRandRange(0.02f, 0.07f));
                    const float Width = Random.FRandRange(0.007f, 0.013f);
                    const float End = Random.FRandRange(0.45f, 0.93f);
                    while (At.Y < End)
                    {
                        const FVector2f Next(At.X + Random.FRandRange(-0.004f, 0.004f), At.Y + 0.02f);
                        Streak(OutDepth, Size, At, Next, Width, Width, 0.15f);
                        At = Next;
                    }
                    // The run ends in a bead.
                    Dab(OutDepth, Size, At, Width * 1.7f, 0.6f);
                }
            break;
        }
        case ERedFactionBloodShape::Spray:
            for (int32 Index = 0; Index < 170; ++Index)
            {
                const float T = FMath::Pow(Random.FRand(), 1.4f);
                const float Side = (Random.FRand() - Random.FRand()) * FMath::Lerp(0.05f, 0.40f, T);
                const FVector2f At(FMath::Lerp(0.05f, 0.93f, T), 0.5f + Side);
                const float Radius = FMath::Lerp(0.024f, 0.005f, T) * Random.FRandRange(0.5f, 1.4f);
                const FVector2f Way = FVector2f(1.0f, Side * 1.2f).GetSafeNormal();
                // Drops that strike at a slant leave tails.
                Streak(OutDepth, Size, At, At + Way * Radius * Random.FRandRange(1.5f, 5.0f), Radius, Radius * 0.35f, 0.30f);
            }
            break;
        case ERedFactionBloodShape::Pool:
        {
            float Phase[5];
            for (float& Value : Phase) Value = Random.FRandRange(0.0f, UE_TWO_PI);
            for (int32 Y = 0; Y < Size; ++Y)
                for (int32 X = 0; X < Size; ++X)
                {
                    const FVector2f Offset = FVector2f((X + 0.5f) / Size, (Y + 0.5f) / Size) - Middle;
                    const float Angle = FMath::Atan2(Offset.Y, Offset.X);
                    float Edge = 0.38f;
                    for (int32 Wave = 0; Wave < 5; ++Wave)
                        Edge += FMath::Sin(Angle * (Wave + 2) + Phase[Wave]) * 0.045f / (1.0f + 0.7f * Wave);
                    OutDepth[Y * Size + X] = FMath::Clamp(1.0f - Offset.Size() / Edge, 0.0f, 1.0f);
                }
            break;
        }
        case ERedFactionBloodShape::Smear:
            // A wet patch that is dragged out: broad and closed where it starts,
            // torn into thin waving lines where it ends.
            for (int32 Blob = 0; Blob < 14; ++Blob)
                Dab(OutDepth, Size, FVector2f(Random.FRandRange(0.20f, 0.42f), 0.5f + Random.FRandRange(-0.13f, 0.13f)), Random.FRandRange(0.05f, 0.09f), 0.22f);
            for (int32 Index = 0; Index < 22; ++Index)
            {
                const float Off = Random.FRand() + Random.FRand() - 1.0f;
                const float From = Random.FRandRange(0.22f, 0.45f), To = Random.FRandRange(0.50f, 0.90f) - 0.18f * FMath::Abs(Off);
                const float Phase = Random.FRandRange(0.0f, UE_TWO_PI), Width = Random.FRandRange(0.006f, 0.022f);
                FVector2f At(From, 0.5f + Off * 0.24f);
                for (int32 Part = 1; Part <= 8; ++Part)
                {
                    const float T = Part / 8.0f;
                    const FVector2f Next(FMath::Lerp(From, To, T), 0.5f + Off * (0.24f - 0.05f * T) + 0.012f * FMath::Sin(Phase + T * 5.0f));
                    // The line breaks off now and then.
                    if (Random.FRand() > 0.18f * T) Streak(OutDepth, Size, At, Next, Width * (1.0f - 0.6f * T), Width * (0.9f - 0.6f * T), 0.16f);
                    At = Next;
                }
            }
            for (int32 Index = 0; Index < 34; ++Index)
                Dab(OutDepth, Size, FVector2f(Random.FRandRange(0.10f, 0.90f), Random.FRandRange(0.15f, 0.85f)), Random.FRandRange(0.003f, 0.010f), 0.6f);
            break;
        case ERedFactionBloodShape::Print:
            for (int32 Y = 0; Y < Size; ++Y)
                for (int32 X = 0; X < Size; ++X)
                {
                    const FVector2f At((X + 0.5f) / Size, (Y + 0.5f) / Size);
                    const FVector2f Sole((At.X - 0.65f) / 0.26f, (At.Y - 0.5f) / 0.155f), Heel((At.X - 0.21f) / 0.13f, (At.Y - 0.5f) / 0.125f);
                    const float Inside = 1.0f - FMath::Min(FMath::Pow(FMath::Abs(Sole.X), 2.6f) + FMath::Pow(FMath::Abs(Sole.Y), 2.6f),
                        FMath::Pow(FMath::Abs(Heel.X), 2.6f) + FMath::Pow(FMath::Abs(Heel.Y), 2.6f));
                    // The tread keeps gaps, and no step carries blood everywhere.
                    const float Tread = FMath::Sin(At.X * 95.0f + Variant) > -0.35f ? 1.0f : 0.25f;
                    const float Patchy = 0.65f + 0.35f * FMath::Sin(At.X * 21.0f + Variant * 2.0f) * FMath::Sin(At.Y * 27.0f + Variant * 3.0f);
                    OutDepth[Y * Size + X] = FMath::Clamp(Inside * 3.0f, 0.0f, 1.0f) * Tread * Patchy;
                }
            break;
        case ERedFactionBloodShape::Soak:
            for (int32 Blob = 0; Blob < 26; ++Blob)
                Dab(OutDepth, Size, Middle + Ray(Random.FRandRange(0.0f, UE_TWO_PI)) * Random.FRandRange(0.0f, 0.17f),
                    Random.FRandRange(0.05f, 0.13f), 0.20f);
            // It runs down the cloth.
            for (int32 Index = 0; Index < 5; ++Index)
            {
                const float Side = 0.5f + Random.FRandRange(-0.13f, 0.13f), Width = Random.FRandRange(0.012f, 0.026f);
                Streak(OutDepth, Size, FVector2f(Side, 0.55f), FVector2f(Side + Random.FRandRange(-0.03f, 0.03f), Random.FRandRange(0.70f, 0.93f)),
                    Width, Width * 0.7f, 0.22f);
            }
            for (int32 Index = 0; Index < 40; ++Index)
                Dab(OutDepth, Size, Middle + Ray(Random.FRandRange(0.0f, UE_TWO_PI)) * Random.FRandRange(0.15f, 0.44f), Random.FRandRange(0.004f, 0.014f), 0.6f);
            break;
        default:
            for (int32 Index = 0; Index < 9; ++Index)
                Dab(OutDepth, Size, Middle + Ray(Random.FRandRange(0.0f, UE_TWO_PI)) * Random.FRandRange(0.0f, Index == 0 ? 0.02f : 0.38f),
                    Index == 0 ? 0.14f : Random.FRandRange(0.012f, 0.045f), 0.9f);
            break;
    }
    // Nothing may touch the border, or the picture would end in a line.
    for (int32 Y = 0; Y < Size; ++Y)
        for (int32 X = 0; X < Size; ++X)
        {
            const float Rim = static_cast<float>(FMath::Min(FMath::Min(X, Size - 1 - X), FMath::Min(Y, Size - 1 - Y))) / Size;
            OutDepth[Y * Size + X] = FMath::Clamp(OutDepth[Y * Size + X], 0.0f, 1.0f) * FMath::SmoothStep(0.0f, 0.03f, Rim);
        }
    return true;
}

URedFactionBloodSubsystem* URedFactionBloodSubsystem::Find(const UObject* WorldContext)
{
    UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    return World && World->GetNetMode() != NM_DedicatedServer &&
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(WorldContext) == ERedFactionGraphicsPipeline::Unreal
        ? World->GetSubsystem<URedFactionBloodSubsystem>() : nullptr;
}

bool URedFactionBloodSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionBloodSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionBloodSubsystem, STATGROUP_Tickables);
}

void URedFactionBloodSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() == NM_DedicatedServer) return;
    for (const TCHAR* Name : {TEXT("M_RFUnrealBlood"), TEXT("M_RFUnrealBloodDrop"), TEXT("M_RFUnrealFlesh"), TEXT("M_RFUnrealWound"), TEXT("M_RFUnrealBloodMist")})
        ReadyMaterials.Add(RedFactionBloodPrivate::LoadBloodMaterial(Name));
    // Made now, once per session: a picture that is still on its way to the
    // graphics card would show the first blood as dark squares.
    for (int32 Shape = 0; Shape < static_cast<int32>(ERedFactionBloodShape::Count); ++Shape)
        for (int32 Variant = 0; Variant < RedFactionBloodPrivate::Variants; ++Variant)
            RedFactionBloodPrivate::GetShapeTexture(static_cast<ERedFactionBloodShape>(Shape), Variant);
    ReadyDrop = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
}

void URedFactionBloodSubsystem::Deinitialize()
{
    Clear();
    Super::Deinitialize();
}

void URedFactionBloodSubsystem::Clear()
{
    for (UDecalComponent* Stain : Stains) if (IsValid(Stain)) Stain->DestroyComponent();
    Stains.Reset();
    StainEnds.Reset();
    SmallStains.Reset();
    Drops.Reset();
    Wounds.Reset();
    MistCount = 0;
    Puffs.Reset();
    Soles.Reset();
    PrintCount = SmearCount = 0;
    if (IsValid(PuffMesh)) PuffMesh->ClearInstances();
    Chunks.Reset();
    if (IsValid(ChunkMesh)) ChunkMesh->ClearAllMeshSections();
    if (IsValid(DropMesh)) DropMesh->ClearInstances();
}

AActor* URedFactionBloodSubsystem::GetHolder()
{
    if (!IsValid(Holder))
    {
        FActorSpawnParameters Parameters;
        Parameters.ObjectFlags |= RF_Transient;
        Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Holder = GetWorld()->SpawnActor<AActor>(Parameters);
        if (!Holder) return nullptr;
        USceneComponent* Root = NewObject<USceneComponent>(Holder);
        Holder->SetRootComponent(Root);
        Root->RegisterComponent();
    }
    return Holder;
}

bool URedFactionBloodSubsystem::Trace(
    const FVector& From, const FVector& To, const AActor* Ignore, FHitResult& OutHit) const
{
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionBlood), true);
    if (Ignore) Query.AddIgnoredActor(Ignore);
    FCollisionObjectQueryParams Objects(ECC_WorldStatic);
    Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    TArray<FHitResult> Hits;
    GetWorld()->LineTraceMultiByObjectType(Hits, From, To, Objects, Query);
    for (const FHitResult& Hit : Hits)
    {
        // Trigger zones and pickup ranges are not there to be bled on, and bodies carry their own blood.
        const UPrimitiveComponent* Component = Hit.GetComponent();
        if (!Component || Component->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block || Cast<APawn>(Hit.GetActor())) continue;
        if (Hit.ImpactNormal.IsNearlyZero()) return false;
        if (const auto* Level = Cast<ARedFactionImportedLevelActor>(Hit.GetActor()); Level && Level->IsSkyImpact(Hit)) return false;
        OutHit = Hit;
        return true;
    }
    return false;
}

bool URedFactionBloodSubsystem::AddStain(
    const ERedFactionBloodShape Shape, const FHitResult& Surface, const FVector& Along, const FVector2D& Size,
    const float Strength)
{
    using namespace RedFactionBloodPrivate;
    UMaterialInterface* Material = LoadBloodMaterial(TEXT("M_RFUnrealBlood"));
    UTexture2D* Texture = GetShapeTexture(Shape, Random.RandRange(0, Variants - 1));
    AActor* Owner = GetHolder();
    if (!Material || !Texture || !Owner) return false;
    const bool bSmall = Size.GetMax() < 28.0;
    int32 SmallCount = 0;
    for (const bool bOther : SmallStains) SmallCount += bOther;
    if (Stains.Num() >= MaximumStains || (bSmall && SmallCount >= MaximumStains / 2))
    {
        const int32 Oldest = FMath::Max(SmallStains.Find(true), 0);
        if (IsValid(Stains[Oldest])) Stains[Oldest]->DestroyComponent();
        Stains.RemoveAt(Oldest);
        StainEnds.RemoveAt(Oldest);
        SmallStains.RemoveAt(Oldest);
    }
    UDecalComponent* Stain = NewObject<UDecalComponent>(Owner, NAME_None, RF_Transient);
    Stain->SetUsingAbsoluteScale(true);
    Stain->DecalSize = FVector(StainDepth, Size.Y * 0.5, Size.X * 0.5);
    Stain->SortOrder = NextSortOrder++;
    Stain->SetFadeScreenSize(0.002f);
    Stain->SetWorldLocationAndRotation(Surface.ImpactPoint, FaceSurface(Surface.ImpactNormal, Along));
    Stain->SetupAttachment(Owner->GetRootComponent());
    Stain->RegisterComponent();
    Stain->SetWorldLocationAndRotation(Surface.ImpactPoint, FaceSurface(Surface.ImpactNormal, Along));
    // Doors and lifts carry their stains along.
    if (Surface.GetComponent()->Mobility == EComponentMobility::Movable)
        Stain->AttachToComponent(Surface.GetComponent(), FAttachmentTransformRules::KeepWorldTransform);

    UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Material, Stain);
    const bool bPool = Shape == ERedFactionBloodShape::Pool;
    Instance->SetTextureParameterValue(TEXT("BloodShape"), Texture);
    Instance->SetVectorParameterValue(TEXT("BloodFace"), FLinearColor(Surface.ImpactNormal));
    Instance->SetScalarParameterValue(TEXT("BloodBirth"), GetWorld()->GetTimeSeconds());
    Instance->SetScalarParameterValue(TEXT("BloodSpreadSeconds"), bPool ? 14.0f : (Shape == ERedFactionBloodShape::Drip ? 2.5f : 0.12f));
    Instance->SetScalarParameterValue(TEXT("BloodStartDepth"), bPool ? 0.92f : 0.75f);
    Instance->SetScalarParameterValue(TEXT("BloodEndDepth"), FMath::Lerp(0.78f, bPool ? 0.04f : 0.20f, FMath::Clamp(Strength, 0.0f, 1.0f)));
    Instance->SetScalarParameterValue(TEXT("BloodSoftness"), bPool ? 0.10f : 0.35f);
    Instance->SetScalarParameterValue(TEXT("BloodDrySeconds"), bPool ? 110.0f : 45.0f);
    Stain->SetDecalMaterial(Instance);
    Stain->SetFadeOut(StainSeconds - 10.0f, 10.0f, false);
    Stains.Add(Stain);
    SmallStains.Add(bSmall);
    StainEnds.Add(GetWorld()->GetTimeSeconds() + StainSeconds);
    return true;
}

UDecalComponent* URedFactionBloodSubsystem::CreateLevelBlood(
    AActor* Owner, const FRedFactionLevelDecal& Decal, const FVector& Center, const FVector& Normal)
{
    using namespace RedFactionBloodPrivate;
    UMaterialInterface* Material = LoadBloodMaterial(TEXT("M_RFUnrealBlood"));
    UTexture2D* Texture = nullptr;
    bool bHasAlpha = false;
    FString ResolvedName, Error;
    if (!Owner || !Material || !URedFactionImportLibrary::LoadVirtualTexturePreview(
            Owner, Decal.TextureName, Texture, bHasAlpha, ResolvedName, Error) || !Texture) return nullptr;
    UDecalComponent* Stain = NewObject<UDecalComponent>(Owner, NAME_None, RF_Transient);
    Stain->DecalSize = FVector(FMath::Min(Decal.Size.Z * 0.5, 12.0), Decal.Size.Y * 0.5, Decal.Size.X * 0.5);
    Stain->SetFadeScreenSize(0.002f);
    Stain->SetupAttachment(Owner->GetRootComponent());
    Stain->RegisterComponent();
    // The picture's own right and down, as the designer turned it.
    Stain->SetWorldLocationAndRotation(Center,
        FRotationMatrix::MakeFromXZ(Decal.Orientation.Forward, Decal.Orientation.Right).ToQuat());
    static_cast<void>(Normal);
    UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Material, Stain);
    Instance->SetTextureParameterValue(TEXT("BloodShape"), Texture);
    Instance->SetScalarParameterValue(TEXT("BloodFromAlpha"), 1.0f);
    Instance->SetScalarParameterValue(TEXT("BloodTexel"), 1.0f / FMath::Max(Texture->GetSizeX(), 32));
    Instance->SetScalarParameterValue(TEXT("BloodBirth"), -1000.0f);
    Instance->SetScalarParameterValue(TEXT("BloodEndDepth"), 0.10f);
    Instance->SetScalarParameterValue(TEXT("BloodSoftness"), 0.60f);
    // Old, but not yet quite dry.
    Instance->SetScalarParameterValue(TEXT("BloodDryLimit"), 0.55f);
    Stain->SetDecalMaterial(Instance);
    return Stain;
}

void URedFactionBloodSubsystem::AddDrop(
    const FVector& Position, const FVector& Velocity, const float Radius, const bool bStains)
{
    if (Drops.Num() - MistCount >= MaximumDrops - MaximumMist || Position.ContainsNaN() || Velocity.ContainsNaN()) return;
    Drops.Add({Position, Velocity, Radius, 0.0f, bStains, false});
}

void URedFactionBloodSubsystem::Hit(
    const FVector& Point, const FVector& Direction, const float Damage, const bool bBlast, const AActor* Victim)
{
    if (Point.ContainsNaN() || Direction.ContainsNaN() || !FMath::IsFinite(Damage) || Damage < 1.0f) return;
    const float Force = FMath::Clamp(Damage / 100.0f, 0.15f, 1.6f);
    const FVector Way = Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    // A blast has no single wound: the body itself sprays.
    const FVector Source = bBlast && Victim ? Victim->GetActorLocation() : Point;
    const int32 Count = FMath::RoundToInt32(FMath::Lerp(16.0f, 64.0f, Force / 1.6f));
    for (int32 Index = 0; Index < Count; ++Index)
    {
        FVector Aim;
        float Speed;
        if (bBlast)
        {
            Aim = (Way + Random.VRand() * 0.9 + FVector(0.0, 0.0, 0.5)).GetSafeNormal();
            Speed = Random.FRandRange(150.0f, 650.0f);
        }
        else if (Index % 4 == 0)
        {
            // A little comes back towards the shooter.
            Aim = Random.VRandCone(-Way, 0.7f);
            Speed = Random.FRandRange(60.0f, 180.0f);
        }
        else
        {
            Aim = Random.VRandCone(Way, 0.45f);
            Speed = Random.FRandRange(180.0f, 620.0f) * FMath::Lerp(0.7f, 1.2f, Force / 1.6f);
        }
        AddDrop(Source + Aim * 6.0, Aim * Speed + FVector(0.0, 0.0, Random.FRandRange(20.0f, 120.0f)),
            Random.FRandRange(0.35f, 1.1f), Index % 3 == 0);
    }

    AddMist(Source, Way, FMath::RoundToInt32(14.0f + 26.0f * Force), 160.0f + 160.0f * Force);
    AddPuff(Source + Way * 5.0, Way * (90.0f + 110.0f * Force), 9.0f + 9.0f * Force, 0.45f + 0.2f * Force);
    if (Force > 1.0f || (bBlast && Force > 0.6f))
        for (int32 Index = bBlast ? 5 : 2; Index > 0; --Index)
            AddChunk(Source, Random.VRandCone(Way, bBlast ? 1.2f : 0.5f) * Random.FRandRange(180.0f, 480.0f) + FVector(0.0, 0.0, 140.0), false);

    // What leaves the body on the far side paints the wall behind it.
    const int32 Rays = bBlast ? 7 : (Force > 0.5f ? 3 : 2);
    for (int32 Index = 0; Index < Rays; ++Index)
    {
        const FVector Aim = Random.VRandCone(Way, bBlast ? 0.9f : 0.10f);
        FHitResult Surface;
        constexpr double Reach = 380.0;
        if (!Trace(Source, Source + Aim * Reach, Victim, Surface)) continue;
        const double Away = Surface.Distance / Reach;
        const double Size = FMath::Lerp(44.0, 125.0, FMath::Min(Force, 1.0f)) * (1.0 + 0.5 * Away) * Random.FRandRange(0.8f, 1.2f);
        const double Slant = -(Aim | Surface.ImpactNormal);
        const bool bWall = FMath::Abs(Surface.ImpactNormal.Z) < 0.4;
        if (Slant < 0.45)
        {
            AddStain(ERedFactionBloodShape::Spray, Surface, Aim, FVector2D(Size * 1.6, Size * 0.8));
        }
        else if (bWall && Force > 0.3f)
        {
            // Right of the picture, so that its runs point down.
            AddStain(ERedFactionBloodShape::Drip, Surface,
                FVector::CrossProduct(Surface.ImpactNormal, FVector::UpVector), FVector2D(Size * 1.5, Size * 1.5));
        }
        else
        {
            AddStain(ERedFactionBloodShape::Splat, Surface, Random.VRand(), FVector2D(Size, Size));
        }
    }
}

void URedFactionBloodSubsystem::AddMist(
    const FVector& Position, const FVector& Direction, const int32 Count, const float Speed)
{
    for (int32 Index = 0; Index < Count && MistCount < MaximumMist; ++Index, ++MistCount)
    {
        FDrop& Drop = Drops.AddDefaulted_GetRef();
        Drop.Position = Position + Random.VRand() * Random.FRandRange(0.0f, 7.0f);
        Drop.Velocity = Random.VRandCone(Direction, 1.1f) * Speed * Random.FRandRange(0.3f, 1.6f);
        Drop.Radius = Random.FRandRange(0.12f, 0.32f);
        Drop.Age = Random.FRandRange(0.0f, 0.35f);
        Drop.bStains = false;
        Drop.bMist = true;
    }
}

void URedFactionBloodSubsystem::Burst(
    const FVector& Point, const FVector& Direction, const float Force, const AActor* Victim)
{
    if (Point.ContainsNaN() || Direction.ContainsNaN() || !(Force > 0.0f)) return;
    const FVector Way = Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    Hit(Point, Way, 95.0f * FMath::Min(Force, 1.6f), false, Victim);
    AddMist(Point, Way, 40, 330.0f * Force);
    AddPuff(Point, Way * 120.0f * Force, 20.0f * Force, 0.8f);
    for (int32 Index = 0; Index < 2; ++Index)
        AddChunk(Point, Random.VRandCone(Way, 0.9f) * Random.FRandRange(90.0f, 260.0f) * Force + FVector(0.0, 0.0, 90.0), false,
            Random.FRandRange(0.8f, 1.2f), Random.FRandRange(0.5f, 1.4f));
    const int32 Scraps = FMath::RoundToInt32(6.0f + 6.0f * Force);
    for (int32 Index = 0; Index < Scraps; ++Index)
    {
        AddChunk(Point + Random.VRand() * 4.0, Random.VRandCone(Way, 0.8f) * Random.FRandRange(110.0f, 430.0f) * Force +
            FVector(0.0, 0.0, Random.FRandRange(60.0f, 230.0f)), Index % 4 == 3);
    }
    // The floor around catches the rest.
    for (int32 Index = 0; Index < 5; ++Index)
    {
        FHitResult Floor;
        const FVector Beside = Point + FVector(Random.FRandRange(-60.0f, 60.0f), Random.FRandRange(-60.0f, 60.0f), 0.0) + Way * 40.0;
        if (Trace(Beside, Beside - FVector(0.0, 0.0, 260.0), Victim, Floor) && Floor.ImpactNormal.Z > 0.6)
            AddStain(Index == 0 ? ERedFactionBloodShape::Splat : ERedFactionBloodShape::Spray, Floor, Way,
                FVector2D(1.5, 1.0) * Random.FRandRange(38.0f, 70.0f));
    }
}

void URedFactionBloodSubsystem::Gib(const FVector& Point, const FVector& Direction, const float Size, const float Force,
    const bool bSkull, const AActor* Victim)
{
    if (Point.ContainsNaN() || Direction.ContainsNaN() || !(Force > 0.0f) || !(Size > 0.0f)) return;
    const FVector Way = Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    Burst(Point, Way, Force, Victim);
    for (int32 Index = 0; Index < 3; ++Index)
        AddPuff(Point + Random.VRand() * Size * 0.6, (Way + Random.VRand() * 0.8) * 110.0f * Force, Size * Random.FRandRange(1.6f, 2.8f), Random.FRandRange(0.6f, 1.1f));
    const int32 Pieces = FMath::Clamp(FMath::RoundToInt32(Size * 1.3f), 8, 20);
    for (int32 Index = 0; Index < Pieces; ++Index)
    {
        const FVector Out = (Way * 0.8 + Random.VRand()).GetSafeNormal();
        const bool bBone = Index % (bSkull ? 2 : 3) == 0;
        AddChunk(Point + Random.VRand() * Size * 0.5, Out * Random.FRandRange(120.0f, 520.0f) * Force + FVector(0.0, 0.0, Random.FRandRange(60.0f, 260.0f)),
            bBone, Random.FRandRange(0.9f, 1.7f), !bBone && Index % 4 == 1 ? Random.FRandRange(0.6f, 1.5f) : 0.0f);
    }
    // Everything near is painted.
    for (int32 Index = 0; Index < 6; ++Index)
    {
        FHitResult Surface;
        const FVector Aim = (Way * 0.7 + Random.VRand()).GetSafeNormal();
        if (!Trace(Point, Point + Aim * 330.0, Victim, Surface)) continue;
        const double Wide = Random.FRandRange(45.0f, 105.0f);
        const bool bWall = FMath::Abs(Surface.ImpactNormal.Z) < 0.4;
        AddStain(bWall ? ERedFactionBloodShape::Drip : (Index % 2 ? ERedFactionBloodShape::Spray : ERedFactionBloodShape::Splat), Surface,
            bWall ? FVector::CrossProduct(Surface.ImpactNormal, FVector::UpVector) : Aim, FVector2D(Wide * (bWall ? 1.3 : 1.2), Wide));
    }
}

void URedFactionBloodSubsystem::AddPuff(const FVector& Position, const FVector& Velocity, const float Radius, const float Seconds)
{
    if (Puffs.Num() >= 28 || Position.ContainsNaN() || Velocity.ContainsNaN()) return;
    Puffs.Add({Position, Velocity, Radius, 0.0f, Seconds});
}

void URedFactionBloodSubsystem::Step(const AActor* Walker, const FVector& Foot, const FVector& Forward, const bool bLeft)
{
    if (!Walker || Stains.IsEmpty() || Foot.ContainsNaN()) return;
    Soles.RemoveAll([](const FSole& Sole) { return !Sole.Walker.IsValid(); });
    FSole* Sole = Soles.FindByPredicate([Walker](const FSole& Known) { return Known.Walker.Get() == Walker; });
    const double Now = GetWorld()->GetTimeSeconds();
    bool bInBlood = false;
    for (int32 Index = 0; Index < Stains.Num() && !bInBlood; ++Index)
    {
        const UDecalComponent* Stain = Stains[Index];
        // Large, on a floor, and still wet.
        if (SmallStains[Index] || !IsValid(Stain) || Stain->GetForwardVector().Z > -0.7 || StainEnds[Index] - StainSeconds + 60.0 < Now) continue;
        const FVector Offset = Foot - Stain->GetComponentLocation();
        bInBlood = FMath::Abs(Offset.Z) < 25.0 && Offset.Size2D() < 0.55 * FMath::Min(Stain->DecalSize.Y, Stain->DecalSize.Z);
    }
    if (bInBlood)
    {
        if (!Sole)
        {
            Sole = &Soles.AddDefaulted_GetRef();
            Sole->Walker = Walker;
        }
        Sole->Wet = 1.0f;
        return;
    }
    if (!Sole || Sole->Wet < 0.12f) return;
    FHitResult Floor;
    if (!Trace(Foot + FVector(0.0, 0.0, 25.0), Foot - FVector(0.0, 0.0, 30.0), Walker, Floor) || Floor.ImpactNormal.Z < 0.6) return;
    if (AddStain(ERedFactionBloodShape::Print, Floor, FRotator(0.0, bLeft ? -7.0 : 7.0, 0.0).RotateVector(Forward), FVector2D(27.5, 27.5), Sole->Wet))
        ++PrintCount;
    Sole->Wet *= 0.80f;
}

UTexture2D* URedFactionBloodSubsystem::GetSoakTexture(const int32 Variant)
{
    return RedFactionBloodPrivate::GetShapeTexture(ERedFactionBloodShape::Soak, Variant);
}

void URedFactionBloodSubsystem::SmearFloor(FWound& Wound, const USceneComponent& From)
{
    const FVector Here = From.GetComponentLocation();
    if (!Wound.bMarked)
    {
        Wound.bMarked = true;
        Wound.LastMark = Here;
        return;
    }
    const FVector Moved = Here - Wound.LastMark;
    const double Length = Moved.Size();
    if (Length < 26.0) return;
    const FVector Middle = Wound.LastMark + Moved * 0.5;
    Wound.LastMark = Here;
    FHitResult Floor;
    // Only what touches the floor smears it, and a jump leaves nothing.
    // A body does not smear faster than it soaks the floor.
    const double Now = GetWorld()->GetTimeSeconds();
    if (Length > 75.0 || Now - LastSmearSeconds < 0.05) return;
    const UCapsuleComponent* Part = Cast<UCapsuleComponent>(&From);
    if (!Trace(Middle, Middle - FVector(0.0, 0.0, (Part ? Part->GetScaledCapsuleRadius() : 10.0f) + 6.0), From.GetOwner(), Floor) || Floor.ImpactNormal.Z < 0.6) return;
    const float Left = 1.0f - Wound.Age / Wound.Seconds;
    if (AddStain(ERedFactionBloodShape::Smear, Floor, Moved, FVector2D(Length + 34.0, Random.FRandRange(26.0f, 38.0f)), 0.45f + 0.55f * Left))
    {
        ++SmearCount;
        LastSmearSeconds = Now;
    }
}

void URedFactionBloodSubsystem::AddChunk(const FVector& Position, const FVector& Velocity, const bool bBone,
    const float LargeScale, const float Bend)
{
    if (Position.ContainsNaN() || Velocity.ContainsNaN()) return;
    if (Chunks.Num() >= MaximumChunks) Chunks.RemoveAt(0);
    FChunk& Chunk = Chunks.AddDefaulted_GetRef();
    Chunk.Position = Position;
    Chunk.Velocity = Velocity;
    Chunk.Turn = FQuat(Random.VRand(), Random.FRandRange(0.0f, UE_TWO_PI));
    Chunk.Spin = Random.VRand() * Random.FRandRange(4.0f, 16.0f);
    const float Large = Random.FRandRange(1.0f, 3.4f) * LargeScale;
    Chunk.Size = bBone ? FVector(Random.FRandRange(1.6f, 3.4f), 0.5, 0.35)
        : FVector(Large, Large * Random.FRandRange(0.55f, 0.9f), Large * Random.FRandRange(0.35f, 0.65f));
    Chunk.End = GetWorld()->GetTimeSeconds() + ChunkSeconds;
    if (bBone) Chunk.Size *= LargeScale;
    if (Bend != 0.0f && !bBone) Chunk.Size = FVector(Random.FRandRange(6.0f, 13.0f), 0.9, 0.8) * LargeScale;
    Chunk.Bend = Bend;
    Chunk.bBone = bBone;
}

void URedFactionBloodSubsystem::MoveChunks(const float Step)
{
    if (Chunks.IsEmpty() && (!IsValid(ChunkMesh) || ChunkMesh->GetNumSections() == 0)) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const int32 Before = Chunks.Num();
    while (!Chunks.IsEmpty() && Chunks[0].End <= Now) Chunks.RemoveAt(0);
    bool bMoved = false;
    const FVector Gravity(0.0, 0.0, GetWorld()->GetGravityZ());
    for (FChunk& Chunk : Chunks)
    {
        if (Chunk.bResting) continue;
        bMoved = true;
        Chunk.Velocity += Gravity * Step;
        const FVector Next = Chunk.Position + Chunk.Velocity * Step;
        FHitResult Surface;
        if (Trace(Chunk.Position, Next, nullptr, Surface))
        {
            const double Into = Chunk.Velocity | Surface.ImpactNormal;
            // Wet flesh hardly bounces; bone does a little.
            Chunk.Velocity = (Chunk.Velocity - Surface.ImpactNormal * Into * (Chunk.bBone ? 1.35 : 1.15)) * (Chunk.bBone ? 0.6 : 0.4);
            Chunk.Position = Surface.ImpactPoint + Surface.ImpactNormal * Chunk.Size.Z * 0.7;
            Chunk.Spin *= 0.4;
            if (Chunk.Bounces++ == 0 && !Chunk.bBone)
                AddStain(ERedFactionBloodShape::Splat, Surface, Chunk.Velocity, FVector2D(1.0, 1.0) * Chunk.Size.X * Random.FRandRange(5.0f, 9.0f));
            if ((Surface.ImpactNormal.Z > 0.6 && Chunk.Velocity.Size() < 45.0) || Chunk.Bounces > 8)
            {
                Chunk.bResting = true;
                // It lies on its flat side.
                Chunk.Turn = FRotationMatrix::MakeFromZX(Surface.ImpactNormal, Chunk.Turn.GetAxisX()).ToQuat();
            }
            continue;
        }
        Chunk.Position = Next;
        Chunk.Turn = FQuat(Chunk.Spin.GetSafeNormal(), Chunk.Spin.Size() * Step) * Chunk.Turn;
        if (Chunk.End - Now < ChunkSeconds - 4.0f) Chunk.bResting = true;
    }
    if (bMoved || Chunks.Num() != Before) DrawChunks();
}

void URedFactionBloodSubsystem::DrawChunks()
{
    if (!IsValid(ChunkMesh))
    {
        AActor* Owner = GetHolder();
        if (!Owner) return;
        ChunkMesh = NewObject<UProceduralMeshComponent>(Owner, NAME_None, RF_Transient);
        ChunkMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ChunkMesh->SetCanEverAffectNavigation(false);
        ChunkMesh->SetReceivesDecals(false);
        ChunkMesh->SetVisibleInRayTracing(false);
        ChunkMesh->SetupAttachment(Owner->GetRootComponent());
        ChunkMesh->RegisterComponent();
    }
    // A lump: rings between two poles, dented differently for every scrap.
    constexpr int32 Rings = 4, Around = 7, Corners = 2 + Rings * Around;
    static TArray<FVector> Ball;
    static TArray<int32> Faces;
    if (Ball.IsEmpty())
    {
        Ball.Add(FVector(0, 0, 1));
        for (int32 Ring = 1; Ring <= Rings; ++Ring)
            for (int32 Side = 0; Side < Around; ++Side)
            {
                const double Down = UE_DOUBLE_PI * Ring / (Rings + 1), Turn = UE_DOUBLE_TWO_PI * (Side + 0.5 * (Ring % 2)) / Around;
                Ball.Add(FVector(FMath::Sin(Down) * FMath::Cos(Turn), FMath::Sin(Down) * FMath::Sin(Turn), FMath::Cos(Down)));
            }
        Ball.Add(FVector(0, 0, -1));
        const auto At = [](const int32 Ring, const int32 Side) { return 1 + (Ring - 1) * Around + Side % Around; };
        for (int32 Side = 0; Side < Around; ++Side)
        {
            Faces.Append({0, At(1, Side), At(1, Side + 1), Corners - 1, At(Rings, Side + 1), At(Rings, Side)});
            for (int32 Ring = 1; Ring < Rings; ++Ring)
                Faces.Append({At(Ring, Side), At(Ring + 1, Side), At(Ring + 1, Side + 1), At(Ring, Side), At(Ring + 1, Side + 1), At(Ring, Side + 1)});
        }
    }
    TArray<FVector> Positions, Normals;
    TArray<FVector2D> UVs;
    TArray<int32> Indices;
    Positions.Reserve(Chunks.Num() * Corners);
    for (const FChunk& Chunk : Chunks)
    {
        const int32 First = Positions.Num();
        const FVector Dent = Chunk.Size * 2.3 + FVector(Chunk.End * 0.7);
        for (const FVector& Corner : Ball)
        {
            const double Lump = 1.0 + 0.22 * FMath::Sin(Corner.X * 4.0 + Dent.X) + 0.18 * FMath::Sin(Corner.Y * 5.0 + Dent.Y) +
                0.14 * FMath::Sin(Corner.Z * 6.0 + Dent.Z);
            // Splinters run to a point.
            const double Point = Chunk.bBone ? 1.0 - 0.7 * FMath::Square(Corner.X) : 1.0;
            FVector Local = Corner * Lump * FVector(1.0, Point, Point) * Chunk.Size;
            Local.Y += Chunk.Bend * Chunk.Size.X * 0.45 * (FMath::Square(Corner.X) - 0.4 + 0.35 * FMath::Sin(Corner.X * 4.0));
            Positions.Add(Chunk.Position + Chunk.Turn.RotateVector(Local));
            Normals.Add(Chunk.Turn.RotateVector((Corner / Chunk.Size).GetSafeNormal()));
            // The picture has bone in a ring near the middle and muscle around it.
            const FVector2D Way = FVector2D(Corner.X + 0.01, Corner.Y + 0.4 * Corner.Z).GetSafeNormal();
            UVs.Add(FVector2D(0.5, 0.5) + Way * (Chunk.bBone ? 0.095 : 0.20 + 0.20 * FMath::Abs(Corner.Z)));
        }
        for (const int32 Face : Faces) Indices.Add(First + Face);
    }
    const FProcMeshSection* Drawn = ChunkMesh->GetProcMeshSection(0);
    if (Positions.IsEmpty())
    {
        ChunkMesh->ClearAllMeshSections();
    }
    else if (Drawn && Drawn->ProcVertexBuffer.Num() == Positions.Num())
    {
        ChunkMesh->UpdateMeshSection(0, Positions, Normals, UVs, {}, TArray<FProcMeshTangent>());
    }
    else
    {
        ChunkMesh->CreateMeshSection(0, Positions, Indices, Normals, UVs, {}, TArray<FProcMeshTangent>(), false);
        ChunkMesh->SetMaterial(0, RedFactionBloodPrivate::LoadBloodMaterial(TEXT("M_RFUnrealFlesh")));
    }
}

void URedFactionBloodSubsystem::Bleed(
    USceneComponent* From, const FVector& LocalPoint, const FVector& LocalDirection, const float Seconds,
    const float Rate)
{
    if (!IsValid(From) || Wounds.Num() >= 32 || !(Seconds > 0.0f)) return;
    Wounds.Add({From, LocalPoint, LocalDirection.GetSafeNormal(), 0.0f, Seconds, 1.0f, Rate});
}

bool URedFactionBloodSubsystem::AddPool(const FVector& Above, const float Radius, const AActor* Ignore)
{
    FHitResult Floor;
    if (Above.ContainsNaN() || !Trace(Above + FVector(0.0, 0.0, 10.0), Above - FVector(0.0, 0.0, 140.0), Ignore, Floor) ||
        Floor.ImpactNormal.Z < 0.7) return false;
    return AddStain(ERedFactionBloodShape::Pool, Floor, Random.VRand(), FVector2D(Radius, Radius) * 2.6);
}

void URedFactionBloodSubsystem::ClearInside(const TArray<FVector>& Centers, const float Radius)
{
    // Scraps whose floor is gone fall on.
    for (FChunk& Chunk : Chunks)
        if (Centers.ContainsByPredicate([&](const FVector& Center) { return FVector::Dist(Center, Chunk.Position) < Radius + 30.0f; }))
        {
            Chunk.bResting = false;
            Chunk.Bounces = 0;
            Chunk.End = GetWorld()->GetTimeSeconds() + ChunkSeconds;
        }
    for (int32 Index = Stains.Num() - 1; Index >= 0; --Index)
    {
        const UDecalComponent* Stain = Stains[Index];
        if (IsValid(Stain) && !Centers.ContainsByPredicate([&](const FVector& Center)
            { return FVector::Dist(Center, Stain->GetComponentLocation()) < Radius + Stain->DecalSize.Y; })) continue;
        if (IsValid(Stains[Index])) Stains[Index]->DestroyComponent();
        Stains.RemoveAt(Index);
        StainEnds.RemoveAt(Index);
        SmallStains.RemoveAt(Index);
    }
}

void URedFactionBloodSubsystem::Tick(const float DeltaTime)
{
    Super::Tick(DeltaTime);
    if (Stains.IsEmpty() && Drops.IsEmpty() && Wounds.IsEmpty() && Chunks.IsEmpty() && Puffs.IsEmpty()) return;
    if (!Find(GetWorld()))
    {
        Clear();
        return;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    while (!Stains.IsEmpty() && (StainEnds[0] <= Now || !IsValid(Stains[0])))
    {
        if (IsValid(Stains[0])) Stains[0]->DestroyComponent();
        Stains.RemoveAt(0);
        StainEnds.RemoveAt(0);
        SmallStains.RemoveAt(0);
    }
    const float Step = FMath::Min(DeltaTime, 0.05f);
    for (int32 Index = Wounds.Num() - 1; Index >= 0; --Index)
    {
        FWound& Wound = Wounds[Index];
        Wound.Age += Step;
        const USceneComponent* From = Wound.From.Get();
        if (!From || Wound.Age > Wound.Seconds)
        {
            Wounds.RemoveAtSwap(Index);
            continue;
        }
        // The heart still beats once or twice.
        const float Left = 1.0f - Wound.Age / Wound.Seconds;
        const float Beat = 0.35f + 0.65f * FMath::Square(FMath::Max(FMath::Sin(Wound.Age * 9.0f), 0.0f));
        Wound.Debt += Step * 95.0f * Wound.Rate * Left * Beat;
        if (From->IsSimulatingPhysics()) SmearFloor(Wound, *From);
        const FTransform Frame = From->GetComponentTransform();
        for (; Wound.Debt >= 1.0f; Wound.Debt -= 1.0f)
        {
            const FVector Aim = Random.VRandCone(Frame.TransformVectorNoScale(Wound.LocalDirection), 0.30f);
            AddDrop(Frame.TransformPositionNoScale(Wound.LocalPoint), Aim * Random.FRandRange(90.0f, 360.0f) * (0.4f + 0.6f * Left * Beat) * FMath::Min(0.25f + Wound.Rate, 1.0f),
                Random.FRandRange(0.5f, 1.5f), Random.FRand() < 0.20f);
        }
    }

    const FVector Gravity(0.0, 0.0, GetWorld()->GetGravityZ());
    for (int32 Index = Drops.Num() - 1; Index >= 0; --Index)
    {
        FDrop& Drop = Drops[Index];
        if (Drop.bMist)
        {
            // Air stops it at once.
            Drop.Age += Step;
            Drop.Velocity = Drop.Velocity * FMath::Exp(-7.0f * Step) + Gravity * (0.12 * Step);
            Drop.Position += Drop.Velocity * Step;
            if (Drop.Age > 0.65f)
            {
                Drops.RemoveAtSwap(Index);
                --MistCount;
            }
            continue;
        }
        const FVector Next = Drop.Position + Drop.Velocity * Step + Gravity * (0.5 * Step * Step);
        FHitResult Surface;
        const bool bLanded = Trace(Drop.Position, Next, nullptr, Surface);
        if (bLanded && Drop.bStains)
        {
            const double Size = Drop.Radius * Random.FRandRange(12.0f, 22.0f);
            const bool bSlant = -(Drop.Velocity.GetSafeNormal() | Surface.ImpactNormal) < 0.55;
            AddStain(bSlant ? ERedFactionBloodShape::Spray : ERedFactionBloodShape::Drops, Surface, Drop.Velocity,
                FVector2D(bSlant ? Size * 1.8 : Size, Size));
        }
        Drop.Age += Step;
        if (bLanded || Drop.Age > 3.0f)
        {
            Drops.RemoveAtSwap(Index);
            continue;
        }
        Drop.Position = Next;
        Drop.Velocity += Gravity * Step;
    }
    MoveChunks(Step);
    DrawDrops();
    for (int32 Index = Puffs.Num() - 1; Index >= 0; --Index)
    {
        FPuff& Puff = Puffs[Index];
        Puff.Age += Step;
        Puff.Velocity = Puff.Velocity * FMath::Exp(-4.0f * Step) + Gravity * (0.05 * Step);
        Puff.Position += Puff.Velocity * Step;
        if (Puff.Age >= Puff.Seconds) Puffs.RemoveAtSwap(Index);
    }
    DrawPuffs();
}

void URedFactionBloodSubsystem::DrawPuffs()
{
    if (Puffs.IsEmpty() && (!IsValid(PuffMesh) || PuffMesh->GetInstanceCount() == 0)) return;
    if (!IsValid(PuffMesh))
    {
        UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        UMaterialInterface* Material = RedFactionBloodPrivate::LoadBloodMaterial(TEXT("M_RFUnrealBloodMist"));
        AActor* Owner = GetHolder();
        if (!Ball || !Material || !Owner) return;
        PuffMesh = NewObject<UInstancedStaticMeshComponent>(Owner, NAME_None, RF_Transient);
        PuffMesh->SetNumCustomDataFloats(1);
        PuffMesh->SetStaticMesh(Ball);
        PuffMesh->SetMaterial(0, Material);
        PuffMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        PuffMesh->SetCanEverAffectNavigation(false);
        PuffMesh->SetCastShadow(false);
        PuffMesh->SetVisibleInRayTracing(false);
        PuffMesh->SetReceivesDecals(false);
        PuffMesh->SetupAttachment(Owner->GetRootComponent());
        PuffMesh->RegisterComponent();
    }
    TArray<FTransform> Places;
    TArray<float> Fades;
    for (const FPuff& Puff : Puffs)
    {
        const float T = Puff.Age / Puff.Seconds;
        Places.Emplace(FQuat::Identity, Puff.Position, FVector(Puff.Radius * 0.02 * (0.6 + 1.3 * FMath::Sqrt(T))));
        Fades.Add(FMath::Min(T * 8.0f, 1.0f) * FMath::Square(1.0f - T));
    }
    if (PuffMesh->GetInstanceCount() != Places.Num())
    {
        PuffMesh->ClearInstances();
        if (!Places.IsEmpty()) PuffMesh->AddInstances(Places, false, true);
    }
    else
    {
        PuffMesh->BatchUpdateInstancesTransforms(0, Places, true, true, true);
    }
    for (int32 Index = 0; Index < Fades.Num(); ++Index) PuffMesh->SetCustomDataValue(Index, 0, Fades[Index], Index + 1 == Fades.Num());
}

void URedFactionBloodSubsystem::DrawDrops()
{
    using namespace RedFactionBloodPrivate;
    if (!IsValid(DropMesh))
    {
        UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        UMaterialInterface* Material = LoadBloodMaterial(TEXT("M_RFUnrealBloodDrop"));
        AActor* Owner = GetHolder();
        if (!Ball || !Material || !Owner) return;
        DropMesh = NewObject<UInstancedStaticMeshComponent>(Owner, NAME_None, RF_Transient);
        DropMesh->SetStaticMesh(Ball);
        DropMesh->SetMaterial(0, Material);
        DropMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        DropMesh->SetCanEverAffectNavigation(false);
        DropMesh->SetCastShadow(false);
        DropMesh->SetVisibleInRayTracing(false);
        DropMesh->SetReceivesDecals(false);
        DropMesh->SetupAttachment(Owner->GetRootComponent());
        DropMesh->RegisterComponent();
    }
    TArray<FTransform> Places;
    Places.Reserve(Drops.Num());
    for (const FDrop& Drop : Drops)
    {
        // Fast drops stretch along their flight. The ball is one metre wide.
        const double Speed = Drop.Velocity.Size();
        const double Stretch = 1.0 + FMath::Min(Speed / 160.0, 5.0);
        const double Width = Drop.Radius * 0.02 / FMath::Sqrt(Stretch);
        Places.Emplace(FRotationMatrix::MakeFromX(Drop.Velocity).ToQuat(), Drop.Position,
            FVector(Drop.Radius * 0.02 * Stretch, Width, Width));
    }
    if (DropMesh->GetInstanceCount() != Places.Num())
    {
        DropMesh->ClearInstances();
        if (!Places.IsEmpty()) DropMesh->AddInstances(Places, false, true);
    }
    else if (!Places.IsEmpty())
    {
        DropMesh->BatchUpdateInstancesTransforms(0, Places, true, true, true);
    }
}
