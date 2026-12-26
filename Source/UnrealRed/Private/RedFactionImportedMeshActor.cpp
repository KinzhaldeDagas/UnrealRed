#include "RedFactionImportedMeshActor.h"

#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionClutterDebrisActor.h"
#include "RedFactionGlassPipeline.h"
#include "RedFactionGlassShardActor.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionMaterialPhysics.h"
#include "RedFactionSourceFractureActor.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionWeaponProjectileActor.h"
#include "TimerManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    constexpr float RetailUnitsToUnrealCentimeters = 100.0f;
    constexpr float RetailClutterCorpseSwapDelaySeconds = 0.075f;

    // Level lights sit inside or against their fixture model, so a fixture
    // that casts shadows blacks out the wall behind it. Stock fixtures say what
    // they are in their file name (the wide wedge lamp is the exception).
    bool IsLampFixtureModel(const FString& VirtualMeshFileName)
    {
        const FString Name = FPaths::GetBaseFilename(VirtualMeshFileName);
        return Name.Contains(TEXT("light"), ESearchCase::IgnoreCase) ||
            Name.StartsWith(TEXT("wedge_wide"), ESearchCase::IgnoreCase);
    }

    bool IsValidDecodedCollisionSphere(const FRedFactionMeshCollisionSphere& CollisionSphere)
    {
        return FMath::IsFinite(CollisionSphere.Radius) &&
            CollisionSphere.Radius > KINDA_SMALL_NUMBER &&
            !CollisionSphere.Position.ContainsNaN();
    }

    int32 CountValidDecodedCollisionSpheres(const FRedFactionMeshAsset& MeshAsset)
    {
        int32 ValidSphereCount = 0;
        for (const FRedFactionMeshCollisionSphere& CollisionSphere : MeshAsset.CollisionSpheres)
        {
            if (IsValidDecodedCollisionSphere(CollisionSphere))
            {
                ++ValidSphereCount;
            }
        }

        return ValidSphereCount;
    }

    float ResolveDecodedMeshCollisionRadius(const FRedFactionMeshAsset& MeshAsset)
    {
        float Radius = 0.0f;
        for (const FRedFactionMeshSubmesh& Submesh : MeshAsset.Submeshes)
        {
            if (!Submesh.BoundsOrigin.ContainsNaN() &&
                FMath::IsFinite(Submesh.BoundsRadius) &&
                Submesh.BoundsRadius > KINDA_SMALL_NUMBER)
            {
                Radius = FMath::Max(
                    Radius,
                    Submesh.BoundsOrigin.Size() + Submesh.BoundsRadius);
            }
        }

        for (const FRedFactionMeshCollisionSphere& CollisionSphere :
             MeshAsset.CollisionSpheres)
        {
            if (IsValidDecodedCollisionSphere(CollisionSphere))
            {
                Radius = FMath::Max(
                    Radius,
                    CollisionSphere.Position.Size() + CollisionSphere.Radius);
            }
        }
        return Radius;
    }

    void ExtractDecodedClutterVisualSections(
        const FRedFactionMeshAsset& MeshAsset,
        const int32 LodIndex,
        const FRedFactionClutterSkinDefinition* Skin,
        TArray<FRedFactionMeshSection>& OutSections)
    {
        OutSections.Reset();
        for (const FRedFactionMeshSubmesh& Submesh : MeshAsset.Submeshes)
        {
            if (Submesh.Lods.IsEmpty())
            {
                continue;
            }

            const int32 ClampedLodIndex = FMath::Clamp(
                LodIndex,
                0,
                Submesh.Lods.Num() - 1);
            for (const FRedFactionMeshSection& SourceSection :
                 Submesh.Lods[ClampedLodIndex].Sections)
            {
                FRedFactionMeshSection& Section =
                    OutSections.Add_GetRef(SourceSection);
                if (Section.TextureName.IsEmpty() &&
                    Submesh.Materials.IsValidIndex(Section.MaterialIndex) &&
                    !Submesh.Materials[Section.MaterialIndex]
                         .DiffuseMapName.IsEmpty())
                {
                    Section.TextureName =
                        Submesh.Materials[Section.MaterialIndex]
                            .DiffuseMapName;
                }
                if (Skin &&
                    Skin->TextureFilenames.IsValidIndex(
                        Section.MaterialIndex) &&
                    !Skin->TextureFilenames[Section.MaterialIndex].IsEmpty())
                {
                    Section.TextureName =
                        Skin->TextureFilenames[Section.MaterialIndex];
                    if (Section.bHasSourceMeshMaterial)
                    {
                        Section.SourceMeshMaterial.DiffuseMapName =
                            Section.TextureName;
                    }
                }
            }
        }
    }

    void ClearDecodedCollisionSpheres(ARedFactionImportedMeshActor& Actor)
    {
        for (USphereComponent* SphereComponent : Actor.CollisionSphereComponents)
        {
            if (SphereComponent)
            {
                SphereComponent->DestroyComponent();
            }
        }

        Actor.CollisionSphereComponents.Reset();
    }

    int32 BuildDecodedCollisionSpheres(ARedFactionImportedMeshActor& Actor, const FRedFactionMeshAsset& MeshAsset)
    {
        int32 CreatedSphereCount = 0;
        for (int32 SphereIndex = 0; SphereIndex < MeshAsset.CollisionSpheres.Num(); ++SphereIndex)
        {
            const FRedFactionMeshCollisionSphere& CollisionSphere = MeshAsset.CollisionSpheres[SphereIndex];
            if (!IsValidDecodedCollisionSphere(CollisionSphere))
            {
                continue;
            }

            const FName ComponentName = MakeUniqueObjectName(
                &Actor,
                USphereComponent::StaticClass(),
                *FString::Printf(TEXT("RfCollisionSphere_%d"), SphereIndex));

            USphereComponent* SphereComponent = NewObject<USphereComponent>(&Actor, ComponentName);
            if (!SphereComponent)
            {
                continue;
            }

            SphereComponent->SetupAttachment(Actor.ProceduralMeshComponent);
            SphereComponent->SetRelativeLocation(CollisionSphere.Position);
            SphereComponent->SetSphereRadius(CollisionSphere.Radius);
            SphereComponent->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            SphereComponent->SetCollisionObjectType(ECC_WorldDynamic);
            SphereComponent->SetCollisionResponseToAllChannels(ECR_Block);
            SphereComponent->SetGenerateOverlapEvents(false);
            SphereComponent->SetMobility(EComponentMobility::Movable);
            SphereComponent->SetCanEverAffectNavigation(true);
            SphereComponent->ComponentTags.Add(FName(TEXT("RedFactionDecodedCollisionSphere")));
            if (!CollisionSphere.Name.IsEmpty())
            {
                SphereComponent->ComponentTags.Add(FName(*CollisionSphere.Name));
            }
            SphereComponent->RegisterComponent();

            Actor.CollisionSphereComponents.Add(SphereComponent);
            ++CreatedSphereCount;
        }

        return CreatedSphereCount;
    }

    FString NormalizeClutterDamageTypeName(const FString& DamageTypeName)
    {
        FString Normalized = DamageTypeName;
        Normalized.TrimStartAndEndInline();
        Normalized.ToLowerInline();
        return Normalized;
    }

    float ResolveClutterDamageFactor(
        const TMap<FString, float>& DamageTypeFactors,
        const FString& DamageTypeName)
    {
        const float* Factor = DamageTypeFactors.Find(
            NormalizeClutterDamageTypeName(DamageTypeName));
        return Factor ? FMath::Max(*Factor, 0.0f) : 1.0f;
    }

    bool UsesDecodedGlassParticleDamageType(const FString& DamageTypeName);

    FString ResolveDestroyedClutterVisual(
        const bool bShatters,
        const FString& DamageTypeName,
        const FString& CorpseMeshFilename,
        const FString& DebrisMeshFilename,
        const ERedFactionGlassPipeline GlassPipeline =
            ERedFactionGlassPipeline::Original)
    {
        if (bShatters &&
            ResolveRedFactionGlassPipeline(GlassPipeline) ==
                ERedFactionGlassPipeline::Unreal)
        {
            // Unreal Glass fractures the source mesh into Chaos bodies. Do not
            // place a corpse/debris substitute underneath those fragments.
            return FString();
        }
        if (bShatters && !UsesDecodedGlassParticleDamageType(DamageTypeName))
        {
            return DebrisMeshFilename;
        }
        if (!CorpseMeshFilename.IsEmpty())
        {
            return CorpseMeshFilename;
        }
        return DebrisMeshFilename;
    }

    bool UsesDecodedGlassParticleDamageType(const FString& DamageTypeName)
    {
        const FString Normalized = NormalizeClutterDamageTypeName(DamageTypeName);
        return Normalized.Equals(TEXT("bash"), ESearchCase::CaseSensitive) ||
            Normalized.Equals(TEXT("bullet"), ESearchCase::CaseSensitive) ||
            Normalized.Equals(
                TEXT("armor piercing bullet"),
            ESearchCase::CaseSensitive);
    }

    ERedFactionGlassPipeline ResolveClutterGlassPipeline(
        const ARedFactionImportedMeshActor& Actor)
    {
        if (const ARedFactionImportedLevelActor* LevelActor =
                Cast<ARedFactionImportedLevelActor>(Actor.GetOwner()))
        {
            return LevelActor->GetGlassPipeline();
        }
        return URedFactionGlassPipelineSubsystem::ResolveGlassPipeline(&Actor);
    }

    ERedFactionAssetDestructionPipeline ResolveClutterAssetDestructionPipeline(
        const ARedFactionImportedMeshActor& Actor)
    {
        if (const ARedFactionImportedLevelActor* LevelActor =
                Cast<ARedFactionImportedLevelActor>(Actor.GetOwner()))
        {
            return LevelActor->GetAssetDestructionPipeline();
        }
        return URedFactionAssetDestructionPipelineSubsystem::
            ResolveAssetDestructionPipeline(&Actor);
    }

    float ResolveRetailClutterExplosionBaseDamage(
        const float ExplodeDamage,
        const float ExplodeRadius,
        const float VclipDamagePerMeterRadius)
    {
        if (!FMath::IsFinite(ExplodeDamage) ||
            !FMath::IsFinite(ExplodeRadius) ||
            !FMath::IsFinite(VclipDamagePerMeterRadius))
        {
            return 0.0f;
        }
        return FMath::Max(ExplodeDamage, 0.0f) *
            FMath::Max(ExplodeRadius, 0.0f) *
            FMath::Max(VclipDamagePerMeterRadius, 0.0f);
    }

    bool ShouldDelayRetailClutterCorpseSwap(
        const FString& DestroyedVisual,
        const FString& CorpseMeshFilename)
    {
        return !DestroyedVisual.IsEmpty() &&
            !CorpseMeshFilename.IsEmpty() &&
            DestroyedVisual.Equals(CorpseMeshFilename, ESearchCase::IgnoreCase);
    }

    FVector ConvertRetailLocalOffsetToUnrealCentimeters(const FVector& SourceOffset)
    {
        // Red Faction is Y-up and Unreal is Z-up; source +Z maps to Unreal -Y.
        return FVector(SourceOffset.X, -SourceOffset.Z, SourceOffset.Y) *
            RetailUnitsToUnrealCentimeters;
    }

#if WITH_DEV_AUTOMATION_TESTS
    void AppendUnrealGeoAssetTestQuad(
        FRedFactionMeshSection& Section,
        const FVector& A,
        const FVector& B,
        const FVector& C,
        const FVector& D,
        const FVector& Normal)
    {
        const int32 BaseVertex = Section.Positions.Num();
        Section.Positions.Append({A, B, C, D});
        Section.Indices.Append({
            BaseVertex,
            BaseVertex + 1,
            BaseVertex + 2,
            BaseVertex,
            BaseVertex + 2,
            BaseVertex + 3});
        Section.Normals.Append({Normal, Normal, Normal, Normal});
        Section.UV0.Append({
            FVector2D(0.0, 0.0),
            FVector2D(1.0, 0.0),
            FVector2D(1.0, 1.0),
            FVector2D(0.0, 1.0)});
        Section.VertexColors.Append({
            FLinearColor::White,
            FLinearColor::White,
            FLinearColor::White,
            FLinearColor::White});
    }

    FRedFactionMeshAsset BuildUnrealGeoAssetRouteTestMesh(
        const FString& LogicalFileName,
        const bool bClosed)
    {
        FRedFactionMeshSection Section;
        Section.TextureName = TEXT("mtl_crate.tga");
        const FVector Minimum(-50.0, -50.0, -50.0);
        const FVector Maximum(50.0, 50.0, 50.0);
        AppendUnrealGeoAssetTestQuad(
            Section,
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector::ForwardVector);
        AppendUnrealGeoAssetTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            -FVector::ForwardVector);
        AppendUnrealGeoAssetTestQuad(
            Section,
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector::RightVector);
        AppendUnrealGeoAssetTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            -FVector::RightVector);
        AppendUnrealGeoAssetTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector::UpVector);
        AppendUnrealGeoAssetTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            -FVector::UpVector);
        if (!bClosed)
        {
            Section.Indices.RemoveAt(
                Section.Indices.Num() - 6,
                6,
                EAllowShrinking::No);
        }

        FRedFactionMeshAsset MeshAsset;
        MeshAsset.LogicalFileName = LogicalFileName;
        FRedFactionMeshSubmesh& Submesh =
            MeshAsset.Submeshes.AddDefaulted_GetRef();
        Submesh.Name = TEXT("source");
        Submesh.Lods.AddDefaulted_GetRef().Sections.Add(MoveTemp(Section));
        return MeshAsset;
    }
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionClutterSkinMaterialOverrideTest,
    "UnrealRed.Scene.ClutterSkinMaterialOverride",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionClutterSkinMaterialOverrideTest::RunTest(
    const FString& Parameters)
{
    FRedFactionMeshAsset MeshAsset;
    FRedFactionMeshSubmesh& Submesh = MeshAsset.Submeshes.AddDefaulted_GetRef();
    Submesh.Materials.AddDefaulted_GetRef().DiffuseMapName = TEXT("base_0.tga");
    Submesh.Materials.AddDefaulted_GetRef().DiffuseMapName = TEXT("base_1.tga");
    FRedFactionMeshLodModel& Lod = Submesh.Lods.AddDefaulted_GetRef();
    FRedFactionMeshSection& Section0 = Lod.Sections.AddDefaulted_GetRef();
    Section0.MaterialIndex = 0;
    Section0.Positions.Add(FVector(1.0, 2.0, 3.0));
    Section0.Indices.Add(0);
    FRedFactionMeshSection& Section1 = Lod.Sections.AddDefaulted_GetRef();
    Section1.MaterialIndex = 1;
    Section1.TextureName = TEXT("explicit_base_1.tga");
    Section1.Positions.Add(FVector(4.0, 5.0, 6.0));
    Section1.Indices.Add(0);

    FRedFactionClutterSkinDefinition Skin;
    Skin.SkinName = TEXT("On");
    Skin.TextureFilenames = {TEXT("skin_0.tga"), TEXT("skin_1.tga")};
    TArray<FRedFactionMeshSection> SkinnedSections;
    ExtractDecodedClutterVisualSections(
        MeshAsset,
        0,
        &Skin,
        SkinnedSections);

    TestEqual(TEXT("Every source section remains present"), SkinnedSections.Num(), 2);
    if (SkinnedSections.Num() == 2)
    {
        TestEqual(TEXT("Skin slot zero replaces material zero"), SkinnedSections[0].TextureName, FString(TEXT("skin_0.tga")));
        TestEqual(TEXT("Skin slot one replaces material one"), SkinnedSections[1].TextureName, FString(TEXT("skin_1.tga")));
        TestTrue(TEXT("Skin refresh preserves section-zero vertices"), SkinnedSections[0].Positions == Section0.Positions);
        TestTrue(TEXT("Skin refresh preserves section-one indices"), SkinnedSections[1].Indices == Section1.Indices);
    }

    TArray<FRedFactionMeshSection> BaseSections;
    ExtractDecodedClutterVisualSections(MeshAsset, 0, nullptr, BaseSections);
    if (BaseSections.Num() == 2)
    {
        TestEqual(TEXT("No skin uses the decoded material fallback"), BaseSections[0].TextureName, FString(TEXT("base_0.tga")));
        TestEqual(TEXT("No skin preserves an explicit section texture"), BaseSections[1].TextureName, FString(TEXT("explicit_base_1.tga")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionClutterDamageContractTest,
    "UnrealRed.Combat.ClutterDamageContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionClutterDamageContractTest::RunTest(const FString& Parameters)
{
    TMap<FString, float> Factors;
    Factors.Add(TEXT("bullet"), 0.0f);
    Factors.Add(TEXT("explosive"), 1.5f);
    TestEqual(
        TEXT("Authored bullet immunity is retained"),
        ResolveClutterDamageFactor(Factors, TEXT("Bullet")),
        0.0f);
    TestEqual(
        TEXT("Authored explosive amplification is retained"),
        ResolveClutterDamageFactor(Factors, TEXT(" explosive ")),
        1.5f);
    TestEqual(
        TEXT("Unknown damage types retain retail factor one"),
        ResolveClutterDamageFactor(Factors, TEXT("unknown")),
        1.0f);
    TestEqual(
        TEXT("Ordinary destruction prefers the authored corpse class"),
        ResolveDestroyedClutterVisual(
            false,
            TEXT("explosive"),
            TEXT("corpse.v3d"),
            TEXT("debris.v3d")),
        FString(TEXT("corpse.v3d")));
    TestEqual(
        TEXT("Explosive shatter destruction selects debris"),
        ResolveDestroyedClutterVisual(
            true,
            TEXT("explosive"),
            TEXT("corpse.v3d"),
            TEXT("debris.v3d")),
        FString(TEXT("debris.v3d")));
    TestTrue(
        TEXT("Unreal Glass source fracture does not swap to a corpse or debris model"),
        ResolveDestroyedClutterVisual(
            true,
            TEXT("explosive"),
            TEXT("corpse.v3d"),
            TEXT("debris.v3d"),
            ERedFactionGlassPipeline::Unreal).IsEmpty());
    TestTrue(
        TEXT("RF's low-index bullet family emits the decoded glass particle branch"),
        UsesDecodedGlassParticleDamageType(TEXT("Armor Piercing Bullet")));
    TestFalse(
        TEXT("RF explosive shatter bypasses the sixteen-particle branch"),
        UsesDecodedGlassParticleDamageType(TEXT("explosive")));
    TestEqual(TEXT("RF shattering fire damage skips the corpse just like other damage indices above two"),
        ResolveDestroyedClutterVisual(true, TEXT("fire"), TEXT("corpse.v3d"), TEXT("debris.v3d")), FString(TEXT("debris.v3d")));
    TestTrue(TEXT("RF high-index shatter damage with no debris removes the source without corpse fallback"),
        ResolveDestroyedClutterVisual(true, TEXT("energy"), TEXT("corpse.v3d"), FString()).IsEmpty());
    TestEqual(
        TEXT("Retail clutter explosion damage multiplies class damage, radius, and vclip damage"),
        ResolveRetailClutterExplosionBaseDamage(1.5f, 4.0f, 20.0f),
        120.0f);
    TestTrue(
        TEXT("An authored corpse replacement waits for the retail 75 ms timer"),
        ShouldDelayRetailClutterCorpseSwap(TEXT("corpse.v3d"), TEXT("CORPSE.V3D")));
    TestFalse(
        TEXT("A debris replacement remains immediate"),
        ShouldDelayRetailClutterCorpseSwap(TEXT("debris.v3d"), TEXT("corpse.v3d")));
    TestEqual(
        TEXT("Retail local Y-up offsets map into Unreal Z-up centimeters"),
        ConvertRetailLocalOffsetToUnrealCentimeters(FVector(1.0, 2.0, -3.0)),
        FVector(100.0, 300.0, 200.0));

    FRedFactionMeshAsset RadiusFixture;
    FRedFactionMeshSubmesh& RadiusSubmesh =
        RadiusFixture.Submeshes.AddDefaulted_GetRef();
    RadiusSubmesh.BoundsOrigin = FVector(3.0f, 4.0f, 0.0f);
    RadiusSubmesh.BoundsRadius = 2.0f;
    FRedFactionMeshCollisionSphere& RadiusSphere =
        RadiusFixture.CollisionSpheres.AddDefaulted_GetRef();
    RadiusSphere.Position = FVector(10.0f, 0.0f, 0.0f);
    RadiusSphere.Radius = 1.0f;
    TestEqual(
        TEXT("Decoded V3D fallback retains the furthest object-space collision extent"),
        ResolveDecodedMeshCollisionRadius(RadiusFixture),
        11.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionImportedMeshRuntimeMemoryReleaseTest,
    "UnrealRed.Memory.ImportedMeshActor.ImmediateRuntimeRelease",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionImportedMeshRuntimeMemoryReleaseTest::RunTest(
    const FString& Parameters)
{
    ARedFactionImportedMeshActor* Actor =
        NewObject<ARedFactionImportedMeshActor>();
    if (!TestNotNull(TEXT("The imported-mesh teardown fixture exists"), Actor) ||
        !TestNotNull(
            TEXT("The imported-mesh teardown fixture owns a procedural mesh"),
            Actor->ProceduralMeshComponent.Get()))
    {
        return false;
    }

    Actor->CollisionSphereComponents.Reserve(8);
    Actor->CollisionSphereComponents.Add(nullptr);
    Actor->ClutterDamageTypeFactors.Reserve(8);
    Actor->ClutterDamageTypeFactors.Add(TEXT("bullet"), 1.0f);
    Actor->VirtualMeshFileName = TEXT("meshes/streamed-clutter.v3d");
    Actor->SourceClutterClassName = FString::ChrN(256, TCHAR('c'));
    Actor->OriginalClutterMeshFilename = FString::ChrN(256, TCHAR('m'));

    const TArray<FVector> Positions = {
        FVector::ZeroVector,
        FVector(100.0, 0.0, 0.0),
        FVector(0.0, 100.0, 0.0)};
    const TArray<int32> Triangles = {0, 1, 2};
    const TArray<FVector> Normals = {
        FVector::UpVector,
        FVector::UpVector,
        FVector::UpVector};
    const TArray<FVector2D> Uv0 = {
        FVector2D::ZeroVector,
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0)};
    const TArray<FLinearColor> Colors = {
        FLinearColor::White,
        FLinearColor::White,
        FLinearColor::White};
    const TArray<FProcMeshTangent> Tangents;
    Actor->ProceduralMeshComponent->CreateMeshSection_LinearColor(
        0,
        Positions,
        Triangles,
        Normals,
        Uv0,
        Colors,
        Tangents,
        false);
    Actor->ProceduralMeshComponent->SetCollisionEnabled(
        ECollisionEnabled::QueryAndPhysics);

    TestTrue(
        TEXT("The fixture owns collision-component array capacity"),
        Actor->CollisionSphereComponents.GetAllocatedSize() > 0);
    TestTrue(
        TEXT("The fixture owns clutter-factor map capacity"),
        Actor->ClutterDamageTypeFactors.GetAllocatedSize() > 0);
    TestEqual(
        TEXT("The fixture owns one procedural mesh section"),
        Actor->ProceduralMeshComponent->GetNumSections(),
        1);

    const auto VerifyReleased = [this, Actor]()
    {
        TestEqual(
            TEXT("Collision-component array capacity releases immediately"),
            Actor->CollisionSphereComponents.GetAllocatedSize(),
            SIZE_T{0});
        TestEqual(
            TEXT("Clutter-factor map returns to the engine's empty-container allocation baseline"),
            Actor->ClutterDamageTypeFactors.GetAllocatedSize(),
            TMap<FString, float>().GetAllocatedSize());
        TestTrue(
            TEXT("Mesh configuration and clutter identity strings release their content"),
            Actor->VirtualMeshFileName.IsEmpty() &&
                Actor->SourceClutterClassName.IsEmpty() &&
                Actor->OriginalClutterMeshFilename.IsEmpty());
        TestEqual(
            TEXT("Procedural mesh sections release immediately"),
            Actor->ProceduralMeshComponent->GetNumSections(),
            0);
        TestEqual(
            TEXT("Procedural collision disables during teardown"),
            Actor->ProceduralMeshComponent->GetCollisionEnabled(),
            ECollisionEnabled::NoCollision);
        TestFalse(
            TEXT("Terminal teardown clears the pending world-reentry graphics refresh"),
            Actor->bPendingWorldReentryGraphicsRefresh);
    };

    Actor->GraphicsPipelineChangedHandle =
        FDelegateHandle(FDelegateHandle::GenerateNewHandle);
    Actor->EndPlay(EEndPlayReason::RemovedFromWorld);

    TestFalse(
        TEXT("Removed-from-world teardown still invalidates the graphics delegate handle"),
        Actor->GraphicsPipelineChangedHandle.IsValid());
    TestTrue(
        TEXT("Removed-from-world teardown schedules a graphics refresh for world re-entry"),
        Actor->bPendingWorldReentryGraphicsRefresh);
    TestEqual(
        TEXT("Removed-from-world teardown preserves collision-component state for re-entry"),
        Actor->CollisionSphereComponents.Num(),
        1);
    TestEqual(
        TEXT("Removed-from-world teardown preserves decoded clutter damage factors"),
        Actor->ClutterDamageTypeFactors.Num(),
        1);
    TestFalse(
        TEXT("Removed-from-world teardown preserves clutter identity strings"),
        Actor->SourceClutterClassName.IsEmpty());
    TestEqual(
        TEXT("Removed-from-world teardown preserves the imported-mesh configuration"),
        Actor->VirtualMeshFileName,
        FString(TEXT("meshes/streamed-clutter.v3d")));
    TestEqual(
        TEXT("Removed-from-world teardown preserves procedural presentation"),
        Actor->ProceduralMeshComponent->GetNumSections(),
        1);
    TestEqual(
        TEXT("Removed-from-world teardown preserves procedural collision configuration"),
        Actor->ProceduralMeshComponent->GetCollisionEnabled(),
        ECollisionEnabled::QueryAndPhysics);

    Actor->EndPlay(EEndPlayReason::Quit);
    VerifyReleased();
    Actor->ReleaseRuntimeMemory();
    VerifyReleased();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealGeoAssetDeathRouteTest,
    "UnrealRed.UnrealGeo.Assets.SourceMeshDeathRoute",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealGeoAssetDeathRouteTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    AddExpectedError(
        TEXT("Preview texture 'mtl_crate.tga' could not be loaded"),
        EAutomationExpectedErrorFlags::Contains,
        -1);
    AddExpectedError(
        TEXT("Preview texture 'rck_default.tga' could not be loaded"),
        EAutomationExpectedErrorFlags::Contains,
        -1);
    struct FScopedUnrealGeoAssetTestWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;

        ~FScopedUnrealGeoAssetTestWorld()
        {
            if (GameInstance)
            {
                GameInstance->Shutdown();
            }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;

    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(
        FName(*FString::Printf(
            TEXT("UnrealGeoAssetRoute_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(
            TEXT("The source-fracture route fixture has a game world"),
            Fixture.World))
    {
        return false;
    }

    ARedFactionImportedLevelActor* LevelActor =
        Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(
            TEXT("The source-fracture route fixture has a level owner"),
            LevelActor))
    {
        return false;
    }
    LevelActor->SetActorTickEnabled(false);
    LevelActor->SetAssetDestructionPipeline(
        ERedFactionAssetDestructionPipeline::UnrealGeo);

    FRedFactionClutterClassDefinition Definition;
    Definition.ClassName = TEXT("unrealgeo_route_source");
    Definition.MeshFilename = TEXT("unrealgeo_route_source.v3d");
    Definition.CorpseClassName = TEXT("forbidden_replacement");
    Definition.DebrisFilename = TEXT("forbidden_debris.v3d");
    Definition.MaterialName = TEXT("metal");
    Definition.Life = 10.0f;
    Definition.ObjectRadius = 1.0f;
    Definition.DebrisVelocity = 8.0f;
    Definition.bCollideWeapon = true;
    Definition.bCollideObject = true;

    FRedFactionClutterClassDefinition CorpseDefinition;
    CorpseDefinition.ClassName = Definition.CorpseClassName;
    CorpseDefinition.MeshFilename = TEXT("forbidden_replacement.v3d");
    CorpseDefinition.bCollideWeapon = true;
    CorpseDefinition.bCollideObject = true;

    const FRedFactionMeshAsset ClosedMesh =
        BuildUnrealGeoAssetRouteTestMesh(
            Definition.MeshFilename,
            true);
    const FRedFactionMeshAsset OpenMesh =
        BuildUnrealGeoAssetRouteTestMesh(
            Definition.MeshFilename,
            false);

    int32 NextSourceIndex = 0;
    const auto SpawnConfiguredSource = [
        this,
        &Fixture,
        LevelActor,
        &Definition,
        &CorpseDefinition,
        &NextSourceIndex](
            const FRedFactionMeshAsset& MeshAsset,
            FString& OutError)
        -> ARedFactionImportedMeshActor*
    {
        const FTransform SpawnTransform(
            FVector(static_cast<double>(NextSourceIndex) * 300.0, 0.0, 500.0));
        ARedFactionImportedMeshActor* Actor =
            Fixture.World->SpawnActorDeferred<ARedFactionImportedMeshActor>(
                ARedFactionImportedMeshActor::StaticClass(),
                SpawnTransform,
                LevelActor,
                nullptr,
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Actor)
        {
            AddError(TEXT("Unable to stage a source-fracture clutter actor."));
            return nullptr;
        }
        Actor->bImportOnBeginPlay = false;
        Actor->VirtualMeshFileName = Definition.MeshFilename;
        UGameplayStatics::FinishSpawningActor(Actor, SpawnTransform);

        const int32 SourceIndex = NextSourceIndex++;
        if (!Actor->ConfigureDecodedClutter(
                SourceIndex,
                7000 + SourceIndex,
                Definition,
                &CorpseDefinition,
                Definition.Life,
                false,
                Definition.MeshFilename,
                INDEX_NONE,
                OutError) ||
            !Actor->BuildFromDecodedMeshAsset(MeshAsset, OutError))
        {
            Actor->Destroy();
            return nullptr;
        }
        return Actor;
    };

    FString Error;
    ARedFactionImportedMeshActor* AuthoritySource =
        SpawnConfiguredSource(ClosedMesh, Error);
    if (!TestNotNull(
            *FString::Printf(
                TEXT("A closed live source builds for authority fracture: %s"),
                *Error),
            AuthoritySource))
    {
        return false;
    }
    TestTrue(
        TEXT("The live source is authenticated before death"),
        AuthoritySource->GetSourceGeometryHash() > 0);
    if (!TestTrue(
            *FString::Printf(
                TEXT("Fatal damage commits the source-only route: %s"),
                *Error),
            AuthoritySource->ApplyDecodedWeaponDamage(
                Definition.Life,
                TEXT("explosive"),
                nullptr,
                AuthoritySource->GetActorLocation(),
                Error)))
    {
        AddError(Error);
        return false;
    }

    TestTrue(
        TEXT("The source-only route commits destruction"),
        AuthoritySource->bCombatDestroyed);
    TestEqual(
        TEXT("UnrealGeo Assets retains the original source filename"),
        AuthoritySource->VirtualMeshFileName,
        Definition.MeshFilename);
    TestFalse(
        TEXT("UnrealGeo Assets never selects the authored corpse replacement"),
        AuthoritySource->VirtualMeshFileName.Equals(
            CorpseDefinition.MeshFilename,
            ESearchCase::IgnoreCase));
    TestFalse(
        TEXT("UnrealGeo Assets never selects the authored debris replacement"),
        AuthoritySource->VirtualMeshFileName.Equals(
            Definition.DebrisFilename,
            ESearchCase::IgnoreCase));
    TestTrue(
        TEXT("Ownership transfers only after the intact source is hidden"),
        AuthoritySource->IsHidden());
    TestEqual(
        TEXT("The resident source mesh remains available for rollback"),
        AuthoritySource->ProceduralMeshComponent->GetNumSections(),
        1);
    TestEqual(
        TEXT("Every conserved source triangle owns one staged Chaos piece"),
        AuthoritySource->SpawnedSourceFractureActors.Num(),
        12);

    FRedFactionSourceFractureState CapturedState;
    if (!TestTrue(
            TEXT("Authority captures a complete persistent piece payload"),
            AuthoritySource->CaptureSourceFractureState(CapturedState)))
    {
        return false;
    }
    FString ValidationError;
    TestTrue(
        TEXT("The captured persistent payload remains exact"),
        ValidateRedFactionSourceFractureState(
            CapturedState,
            ValidationError));

    ARedFactionImportedMeshActor* LateJoinSource =
        SpawnConfiguredSource(ClosedMesh, Error);
    if (!TestNotNull(
            TEXT("A matching late-join source builds intact first"),
            LateJoinSource))
    {
        return false;
    }
    TestTrue(
        TEXT("A matching late join reconstructs all pieces atomically"),
        LateJoinSource->ApplyReplicatedClutterState(
            0.0f,
            true,
            Definition.MeshFilename,
            INDEX_NONE,
            ERedFactionAssetDestructionPipeline::UnrealGeo,
            CapturedState,
            false,
            Error));
    TestTrue(
        TEXT("Late-join source ownership transfers after reconstruction"),
        LateJoinSource->IsHidden());
    TestEqual(
        TEXT("Late join reconstructs the complete bounded piece set"),
        LateJoinSource->SpawnedSourceFractureActors.Num(),
        CapturedState.Pieces.Num());

    ARedFactionSourceFractureActor* StableLateJoinPiece =
        LateJoinSource->SpawnedSourceFractureActors[0];
    FRedFactionSourceFractureState MotionCorrectionState = CapturedState;
    MotionCorrectionState.Pieces[0].LocalCenter += FVector(7.25, -3.5, 2.0);
    MotionCorrectionState.Pieces[0].LinearVelocity = FVector::ZeroVector;
    MotionCorrectionState.Pieces[0].AngularVelocityDegrees = FVector::ZeroVector;
    MotionCorrectionState.Pieces[0].bSleeping = true;
    TestTrue(
        TEXT("A matching replicated motion snapshot applies without geometry reconstruction"),
        LateJoinSource->ApplyReplicatedClutterState(
            0.0f,
            true,
            Definition.MeshFilename,
            INDEX_NONE,
            ERedFactionAssetDestructionPipeline::UnrealGeo,
            MotionCorrectionState,
            false,
            Error));
    TestTrue(
        TEXT("Replicated motion correction preserves the resident Chaos actor"),
        LateJoinSource->SpawnedSourceFractureActors[0] ==
            StableLateJoinPiece);
    TestTrue(
        TEXT("Replicated motion correction teleports the resident piece exactly"),
        StableLateJoinPiece->GetActorLocation().Equals(
            LateJoinSource->GetActorTransform().TransformPosition(
                MotionCorrectionState.Pieces[0].LocalCenter),
            0.01));

    ARedFactionImportedMeshActor* RejectedSource =
        SpawnConfiguredSource(ClosedMesh, Error);
    if (!TestNotNull(
            TEXT("A rejection fixture builds its local source"),
            RejectedSource))
    {
        return false;
    }
    FRedFactionSourceFractureState TamperedState = CapturedState;
    ++TamperedState.SourceGeometryHash;
    TestFalse(
        TEXT("A mismatched replicated source hash is rejected"),
        RejectedSource->ApplyReplicatedClutterState(
            0.0f,
            true,
            Definition.MeshFilename,
            INDEX_NONE,
            ERedFactionAssetDestructionPipeline::UnrealGeo,
            TamperedState,
            false,
            Error));
    TestFalse(
        TEXT("Rejected replicated fracture leaves the source visible"),
        RejectedSource->IsHidden());
    TestFalse(
        TEXT("Rejected replicated fracture leaves the source alive"),
        RejectedSource->bCombatDestroyed);
    TestEqual(
        TEXT("Rejected replicated fracture publishes no partial pieces"),
        RejectedSource->SpawnedSourceFractureActors.Num(),
        0);

    ARedFactionImportedMeshActor* UnsupportedSource =
        SpawnConfiguredSource(OpenMesh, Error);
    if (!TestNotNull(
            TEXT("An open source still renders intact"),
            UnsupportedSource))
    {
        return false;
    }
    TestEqual(
        TEXT("Open source geometry cannot receive an authenticated fracture hash"),
        UnsupportedSource->GetSourceGeometryHash(),
        int64{0});
    TestFalse(
        TEXT("Fatal damage fails instead of deleting or replacing an open source"),
        UnsupportedSource->ApplyDecodedWeaponDamage(
            Definition.Life,
            TEXT("explosive"),
            nullptr,
            UnsupportedSource->GetActorLocation(),
            Error));
    TestFalse(
        TEXT("Unsupported source remains visible after failed fracture"),
        UnsupportedSource->IsHidden());
    TestFalse(
        TEXT("Unsupported source remains alive after failed fracture"),
        UnsupportedSource->bCombatDestroyed);
    TestEqual(
        TEXT("Unsupported source restores its authoritative life"),
        UnsupportedSource->CurrentClutterLife,
        Definition.Life);
    TestEqual(
        TEXT("Unsupported source retains its original visual identity"),
        UnsupportedSource->VirtualMeshFileName,
        Definition.MeshFilename);
    TestEqual(
        TEXT("Unsupported source publishes no fracture pieces"),
        UnsupportedSource->SpawnedSourceFractureActors.Num(),
        0);
    return !HasAnyErrors();
}
#endif

ARedFactionImportedMeshActor::ARedFactionImportedMeshActor()
{
    PrimaryActorTick.bCanEverTick = false;

    ProceduralMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ProceduralMesh"));
    SetRootComponent(ProceduralMeshComponent);

    VirtualMeshFileName = TEXT("driller01.v3m");
    LodIndex = 0;
    bCreateCollision = true;
    bPreferDecodedCollisionSpheres = true;
    bImportOnBeginPlay = true;
}

void ARedFactionImportedMeshActor::BeginPlay()
{
    Super::BeginPlay();

    const bool bRefreshGraphicsAfterWorldReentry =
        bPendingWorldReentryGraphicsRefresh;
    bPendingWorldReentryGraphicsRefresh = false;

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionImportedMeshActor::HandleGraphicsPipelineChanged);
        }
    }

    if (bImportOnBeginPlay)
    {
        FString Error;
        if (!ImportNow(Error))
        {
            UE_LOG(LogTemp, Warning, TEXT("RedFactionImportedMeshActor: %s"), *Error);
        }
    }
    else if (bRefreshGraphicsAfterWorldReentry &&
        ProceduralMeshComponent &&
        ProceduralMeshComponent->GetNumSections() > 0)
    {
        RefreshGraphicsPipelineVisual();
    }
}

void ARedFactionImportedMeshActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }

    // Streaming removal is reversible. The same actor instance can re-enter
    // the world without receiving another replication notification for
    // unchanged state, so retain its decoded presentation and clutter data.
    if (EndPlayReason == EEndPlayReason::RemovedFromWorld)
    {
        bPendingWorldReentryGraphicsRefresh = true;
    }
    else
    {
        ReleaseRuntimeMemory();
    }
    Super::EndPlay(EndPlayReason);
}

void ARedFactionImportedMeshActor::Destroyed()
{
    ReleaseRuntimeMemory();
    Super::Destroyed();
}

void ARedFactionImportedMeshActor::ReleaseRuntimeMemory()
{
    bPendingWorldReentryGraphicsRefresh = false;

    bClutterDestructionPending = false;
    bClutterDeathEffectUpdatesPending = false;
    bPresentPendingClutterDeathEffects = false;
    ClutterDeathEffectDeadline = -1;
    ClutterDeathEffectGeneration = -1;
    bClutterDebrisPresented = false;
    bGlassShatterPresented = false;
    PendingClutterDamageTypeName.Empty();

    ClearSourceFractureActors();
    DecodedVisualSections.Empty();
    SourceFractureSections.Empty();
    SourceFractureState = FRedFactionSourceFractureState();
    SourceGeometryHash = 0;
    DecodedMeshCollisionRadius = 0.0f;
    CommittedAssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;

    ClearDecodedCollisionSpheres(*this);
    CollisionSphereComponents.Empty();

    if (ProceduralMeshComponent)
    {
        // Derived streamed actors can own an actively simulated procedural
        // body. Stop it before disabling collision so Chaos never observes an
        // incompatible simulate/no-collision state during teardown.
        ProceduralMeshComponent->SetSimulatePhysics(false);
        ProceduralMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ProceduralMeshComponent->SetGenerateOverlapEvents(false);
        ProceduralMeshComponent->SetCanEverAffectNavigation(false);
        ProceduralMeshComponent->ClearAllMeshSections();
        ProceduralMeshComponent->EmptyOverrideMaterials();
    }

    // Replacing the populated map with a fresh container drops all capacity;
    // UE's set-backed map still reports its fixed empty hash bookkeeping.
    ClutterDamageTypeFactors = TMap<FString, float>();
    ClutterSkins.Empty();
    VirtualMeshFileName.Empty();
    SourceClutterClassName.Empty();
    ClutterMaterialName.Empty();
    OriginalClutterMeshFilename.Empty();
    CorpseClutterClassName.Empty();
    CorpseClutterMeshFilename.Empty();
    DebrisClutterMeshFilename.Empty();
    DebrisSoundSetName.Empty();
    ExplodeAnimationName.Empty();
    ActiveClutterSkinIndex = INDEX_NONE;
}

bool ARedFactionImportedMeshActor::ImportNow(FString& OutError)
{
    if (VirtualMeshFileName.IsEmpty())
    {
        OutError = TEXT("VirtualMeshFileName is empty.");
        return false;
    }

    FRedFactionMeshAsset MeshAsset;
    if (!URedFactionImportLibrary::LoadVirtualMesh(this, VirtualMeshFileName, MeshAsset, OutError))
    {
        return false;
    }

    return BuildFromDecodedMeshAsset(MeshAsset, OutError);
}

bool ARedFactionImportedMeshActor::BuildFromDecodedMeshAsset(
    const FRedFactionMeshAsset& MeshAsset,
    FString& OutError,
    TArray<FRedFactionMeshSection>* OutVisualSections)
{
    if (!ProceduralMeshComponent)
    {
        OutError = TEXT("The imported mesh actor has no procedural mesh component.");
        return false;
    }

    const bool bUseDecodedCollisionSpheres =
        bCreateCollision &&
        bPreferDecodedCollisionSpheres &&
        CountValidDecodedCollisionSpheres(MeshAsset) > 0;
    const float CandidateCollisionRadius =
        ResolveDecodedMeshCollisionRadius(MeshAsset);

    ClearDecodedCollisionSpheres(*this);
    const FRedFactionClutterSkinDefinition* ActiveSkin =
        VirtualMeshFileName.Equals(
            OriginalClutterMeshFilename,
            ESearchCase::IgnoreCase) &&
            ClutterSkins.IsValidIndex(ActiveClutterSkinIndex)
        ? &ClutterSkins[ActiveClutterSkinIndex]
        : nullptr;
    TArray<FRedFactionMeshSection> VisualSections;
    ExtractDecodedClutterVisualSections(
        MeshAsset,
        LodIndex,
        ActiveSkin,
        VisualSections);
    for (FRedFactionMeshSection& Section : VisualSections)
    {
        Section.bOriginalNonWorldVertexLighting = !Section.bFullBright;
    }
    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            ProceduralMeshComponent,
            VisualSections,
            !bUseDecodedCollisionSpheres && bCreateCollision,
            OutError))
    {
        return false;
    }
    DecodedVisualSections = VisualSections;
    // Only ever switch shadows off: debris pieces set their own per pipeline.
    if (IsLampFixtureModel(VirtualMeshFileName))
    {
        ProceduralMeshComponent->SetCastShadow(false);
    }
    if (OutVisualSections)
    {
        *OutVisualSections = VisualSections;
    }

    if (bUseDecodedCollisionSpheres)
    {
        ProceduralMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ProceduralMeshComponent->bUseComplexAsSimpleCollision = false;

        const int32 CreatedSphereCount = BuildDecodedCollisionSpheres(*this, MeshAsset);
        UE_LOG(
            LogTemp,
            Log,
            TEXT("RedFactionImportedMeshActor: Applied %d/%d decoded collision spheres for %s."),
            CreatedSphereCount,
            MeshAsset.CollisionSpheres.Num(),
            *MeshAsset.LogicalFileName);
    }

    DecodedMeshCollisionRadius = CandidateCollisionRadius;

    ConfigureCurrentCollision(bCreateCollision);
    SetActorHiddenInGame(false);
    const bool bBuiltOriginalClutterSource =
        SourceClutterIndex != INDEX_NONE &&
        !OriginalClutterMeshFilename.IsEmpty() &&
        (VirtualMeshFileName.Equals(
                OriginalClutterMeshFilename,
                ESearchCase::IgnoreCase) ||
            MeshAsset.LogicalFileName.Equals(
                OriginalClutterMeshFilename,
                ESearchCase::IgnoreCase));
    if (bBuiltOriginalClutterSource)
    {
        FString FracturePreparationError;
        if (!PrepareSourceFractureSnapshot(
                MeshAsset,
                FracturePreparationError))
        {
            UE_LOG(
                LogTemp,
                Verbose,
                TEXT("UnrealGeo Assets retained unsupported intact source %s (%s): %s"),
                *GetNameSafe(this),
                *OriginalClutterMeshFilename,
                *FracturePreparationError);
        }
    }
    OutError.Reset();

    return true;
}

bool ARedFactionImportedMeshActor::ConfigureDecodedClutter(
    const int32 InSourceClutterIndex,
    const int64 InSourceClutterUid,
    const FRedFactionClutterClassDefinition& Definition,
    const FRedFactionClutterClassDefinition* CorpseDefinition,
    const float InCurrentLife,
    const bool bInDestroyed,
    const FString& InActiveVisualMeshFilename,
    const int32 InActiveSkinIndex,
    FString& OutError)
{
    if (InSourceClutterIndex < 0 || Definition.ClassName.IsEmpty())
    {
        OutError = TEXT("Decoded clutter configuration is missing its placement identity or class.");
        return false;
    }
    if (InActiveSkinIndex < INDEX_NONE ||
        (InActiveSkinIndex != INDEX_NONE &&
            !Definition.Skins.IsValidIndex(InActiveSkinIndex)))
    {
        OutError = FString::Printf(
            TEXT("Decoded clutter skin index %d is invalid for class %s."),
            InActiveSkinIndex,
            *Definition.ClassName);
        return false;
    }

    SourceClutterIndex = InSourceClutterIndex;
    SourceClutterUid = InSourceClutterUid;
    SourceClutterClassName = Definition.ClassName;
    ClutterMaterialName = Definition.MaterialName;
    MaximumClutterLife = Definition.Life;
    CurrentClutterLife = InCurrentLife;
    bClutterInvulnerable = Definition.Life < 0.0f;
    ClutterDamageTypeFactors = Definition.DamageTypeFactors;
    ClutterSkins = Definition.Skins;
    ActiveClutterSkinIndex = InActiveSkinIndex;
    OriginalClutterMeshFilename = Definition.MeshFilename;
    CorpseClutterClassName = Definition.CorpseClassName;
    CorpseClutterMeshFilename = CorpseDefinition
        ? CorpseDefinition->MeshFilename
        : FString();
    DebrisClutterMeshFilename = Definition.DebrisFilename;
    DebrisSoundSetName = Definition.DebrisSoundSetName;
    AuthoredClutterObjectRadius = Definition.ObjectRadius;
    CorpseClutterObjectRadius = CorpseDefinition
        ? CorpseDefinition->ObjectRadius
        : -1.0f;
    ExplodeAnimationName = Definition.ExplodeAnimationName;
    ExplodeAnimationRadius = Definition.ExplodeAnimationRadius;
    ExplodeDamage = Definition.ExplodeDamage;
    ExplodeOffsetSourceUnits = Definition.ExplodeOffset;
    DebrisVelocity = Definition.DebrisVelocity;
    bOriginalClutterCollision = Definition.bCollideWeapon || Definition.bCollideObject;
    bOriginalClutterObjectCollision = Definition.bCollideObject;
    bCorpseClutterCollision = CorpseDefinition &&
        (CorpseDefinition->bCollideWeapon || CorpseDefinition->bCollideObject);
    bCorpseClutterObjectCollision = CorpseDefinition && CorpseDefinition->bCollideObject;
    bClutterShatters = Definition.bShatters;
    bCombatDestroyed = bInDestroyed;
    CommittedAssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;
    SourceFractureState = FRedFactionSourceFractureState();
    bClutterDestructionPending = false;
    bClutterDeathEffectUpdatesPending = false;
    bPresentPendingClutterDeathEffects = false;
    ClutterDeathEffectDeadline = -1;
    ClutterDeathEffectGeneration = -1;
    // Loading an already-destroyed persistent state must not replay its
    // transient 0.4-4.0 second type-3 debris presentation.
    bClutterDebrisPresented = bInDestroyed;
    bGlassShatterPresented = bInDestroyed;
    PendingClutterDamageTypeName.Empty();

    VirtualMeshFileName = InActiveVisualMeshFilename.IsEmpty()
        ? (bInDestroyed ? FString() : OriginalClutterMeshFilename)
        : InActiveVisualMeshFilename;
    const bool bUsingCorpseMesh =
        bInDestroyed &&
        !CorpseClutterMeshFilename.IsEmpty() &&
        VirtualMeshFileName.Equals(CorpseClutterMeshFilename, ESearchCase::IgnoreCase);
    bCreateCollision = bInDestroyed
        ? (bUsingCorpseMesh && bCorpseClutterCollision)
        : bOriginalClutterCollision;
    bCurrentClutterObjectCollision = bInDestroyed
        ? (bUsingCorpseMesh && bCorpseClutterObjectCollision)
        : bOriginalClutterObjectCollision;
    SetCanBeDamaged(!bCombatDestroyed && !bClutterInvulnerable);
    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner()))
    {
        LevelActor->RegisterDecodedClutterExplosionClass(this);
    }
    OutError.Reset();
    return true;
}

bool ARedFactionImportedMeshActor::ApplyDecodedWeaponDamage(
    const float Damage,
    const FString& DamageTypeName,
    AActor* DamageSource,
    const FVector& WorldImpactPoint,
    FString& OutError)
{
    if (!HasAuthority())
    {
        OutError = TEXT("Decoded clutter damage must be applied by authority.");
        return false;
    }
    if (SourceClutterIndex == INDEX_NONE)
    {
        OutError = TEXT("The imported mesh is not a decoded clutter combat target.");
        return false;
    }
    if (bCombatDestroyed || bClutterDestructionPending)
    {
        OutError = TEXT("The decoded clutter object is already destroyed or awaiting finalization.");
        return false;
    }
    if (bClutterInvulnerable)
    {
        OutError.Reset();
        return true;
    }
    if (!FMath::IsFinite(Damage) || Damage < 0.001f)
    {
        OutError = TEXT("Decoded clutter damage must be positive and finite.");
        return false;
    }

    const float DamageFactor = ResolveClutterDamageFactor(
        ClutterDamageTypeFactors,
        DamageTypeName);
    const float AppliedDamage = Damage * DamageFactor * GetHitFactor(DamageTypeName, WorldImpactPoint);
    if (!FMath::IsFinite(AppliedDamage) || AppliedDamage < 0.001f)
    {
        OutError.Reset();
        return true;
    }

    const float PreviousClutterLife = CurrentClutterLife;
    CurrentClutterLife = FMath::Max(CurrentClutterLife - AppliedDamage, 0.0f);
    HandleHurt(AppliedDamage, DamageSource);
    if (CurrentClutterLife <= 0.0f)
    {
        if (BeginDecodedClutterDestruction(
            DamageTypeName,
            DamageSource,
            WorldImpactPoint,
            true,
            OutError))
        {
            if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner()))
            {
                // Mission handle lifetime follows RF's class/damage branch,
                // even when a different frontend finishes its fracture now.
                const bool bUsesCorpse = !CorpseClutterMeshFilename.IsEmpty() &&
                    (!bClutterShatters || UsesDecodedGlassParticleDamageType(DamageTypeName));
                LevelActor->QueueImportedClutterCommonObjectRemoval(this,
                    bUsesCorpse ? RetailClutterCorpseSwapDelaySeconds : 0.0f);
            }
            return true;
        }

        // UnrealGeo Assets is fail-intact. A preparation/publication failure
        // cannot leave an invisible, collisionless, or permanently dead prop.
        CurrentClutterLife = PreviousClutterLife;
        bCombatDestroyed = false;
        bClutterDestructionPending = false;
        SetCanBeDamaged(!bClutterInvulnerable);
        ConfigureCurrentCollision(bOriginalClutterCollision);
        SetActorHiddenInGame(false);
        if (ARedFactionImportedLevelActor* LevelActor =
                Cast<ARedFactionImportedLevelActor>(GetOwner()))
        {
            LevelActor->CommitDecodedClutterState(this);
        }
        return false;
    }

    if (ARedFactionImportedLevelActor* LevelActor =
            Cast<ARedFactionImportedLevelActor>(GetOwner()))
    {
        LevelActor->CommitDecodedClutterState(this);
    }
    OutError.Reset();
    return true;
}

bool ARedFactionImportedMeshActor::ApplyReplicatedClutterState(
    const float InCurrentLife,
    const bool bInDestroyed,
    const FString& InActiveVisualMeshFilename,
    const int32 InActiveSkinIndex,
    const ERedFactionAssetDestructionPipeline InAssetPipeline,
    const FRedFactionSourceFractureState& InSourceFractureState,
    const bool bPresentDestruction,
    FString& OutError)
{
    // Applying our own unchanged visual state must not cancel an active
    // native death update. Replacement/restoration and clients retire it.
    if (!HasAuthority() || GetNetMode() == NM_Client ||
        bInDestroyed != bCombatDestroyed || InCurrentLife > 0.0f)
    {
        bClutterDestructionPending = false;
        bClutterDeathEffectUpdatesPending = false;
        bPresentPendingClutterDeathEffects = false;
        ClutterDeathEffectDeadline = -1;
        ClutterDeathEffectGeneration = -1;
        PendingClutterDamageTypeName.Empty();
    }

    const ERedFactionAssetDestructionPipeline ResolvedAssetPipeline =
        ResolveRedFactionAssetDestructionPipeline(InAssetPipeline);
    if (InActiveSkinIndex < INDEX_NONE ||
        (InActiveSkinIndex != INDEX_NONE &&
            !ClutterSkins.IsValidIndex(InActiveSkinIndex)))
    {
        OutError = FString::Printf(
            TEXT("Replicated clutter skin index %d is invalid for %s."),
            InActiveSkinIndex,
            *GetNameSafe(this));
        return false;
    }
    const bool bSkinChanged = ActiveClutterSkinIndex != InActiveSkinIndex;
    ActiveClutterSkinIndex = InActiveSkinIndex;
    const bool bTransitionedToDestroyed = !bCombatDestroyed && bInDestroyed;
    if (bInDestroyed &&
        ResolvedAssetPipeline ==
            ERedFactionAssetDestructionPipeline::UnrealGeo)
    {
        FString FractureValidationError;
        if (SourceGeometryHash <= 0 ||
            InSourceFractureState.SourceGeometryHash != SourceGeometryHash ||
            !ValidateRedFactionSourceFractureState(
                InSourceFractureState,
                FractureValidationError) ||
            !SpawnSourceFractureActors(
                InSourceFractureState,
                FractureValidationError))
        {
            // Clients and save restores fail visibly intact if their local
            // source does not authenticate the authoritative fracture payload.
            ClearSourceFractureActors();
            SourceFractureState = FRedFactionSourceFractureState();
            CommittedAssetDestructionPipeline =
                ERedFactionAssetDestructionPipeline::Original;
            CurrentClutterLife = FMath::Max(MaximumClutterLife, 1.0f);
            bCombatDestroyed = false;
            SetCanBeDamaged(!bClutterInvulnerable);
            VirtualMeshFileName = OriginalClutterMeshFilename;
            bCreateCollision = bOriginalClutterCollision;
            bCurrentClutterObjectCollision =
                bOriginalClutterObjectCollision;
            ConfigureCurrentCollision(bCreateCollision);
            SetActorHiddenInGame(false);
            OutError = FString::Printf(
                TEXT("UnrealGeo Assets retained intact clutter %s because replicated fracture validation failed: %s"),
                *GetNameSafe(this),
                *FractureValidationError);
            return false;
        }

        CurrentClutterLife = 0.0f;
        bCombatDestroyed = true;
        SetCanBeDamaged(false);
        VirtualMeshFileName = OriginalClutterMeshFilename;
        CommittedAssetDestructionPipeline = ResolvedAssetPipeline;
        SourceFractureState = InSourceFractureState;
        bCreateCollision = false;
        bCurrentClutterObjectCollision = false;
        ConfigureCurrentCollision(false);
        SetActorHiddenInGame(true);
        if (bTransitionedToDestroyed && bPresentDestruction)
        {
            PresentDecodedClutterDestruction(nullptr, GetActorLocation());
        }
        OutError.Reset();
        return true;
    }

    ClearSourceFractureActors();
    SourceFractureState = FRedFactionSourceFractureState();
    CommittedAssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;
    const bool bVisualChanged =
        !VirtualMeshFileName.Equals(InActiveVisualMeshFilename, ESearchCase::IgnoreCase);
    CurrentClutterLife = InCurrentLife;
    bCombatDestroyed = bInDestroyed;
    SetCanBeDamaged(!bCombatDestroyed && !bClutterInvulnerable);

    FString DesiredVisual = InActiveVisualMeshFilename;
    if (!bCombatDestroyed && DesiredVisual.IsEmpty())
    {
        DesiredVisual = OriginalClutterMeshFilename;
    }
    VirtualMeshFileName = DesiredVisual;
    const bool bUsingCorpseMesh =
        bCombatDestroyed &&
        !CorpseClutterMeshFilename.IsEmpty() &&
        DesiredVisual.Equals(CorpseClutterMeshFilename, ESearchCase::IgnoreCase);
    const bool bUsingDebrisVisual =
        bCombatDestroyed && IsUsingDecodedDebrisVisual(DesiredVisual);
    bCreateCollision = bCombatDestroyed
        ? (bUsingCorpseMesh && bCorpseClutterCollision)
        : bOriginalClutterCollision;
    bCurrentClutterObjectCollision = bCombatDestroyed
        ? (bUsingCorpseMesh && bCorpseClutterObjectCollision)
        : bOriginalClutterObjectCollision;

    if (DesiredVisual.IsEmpty() || bUsingDebrisVisual)
    {
        ClearDecodedClutterVisual();
    }
    else if (bVisualChanged || bTransitionedToDestroyed)
    {
        FString ImportError;
        if (!ImportNow(ImportError))
        {
            UE_LOG(
                LogTemp,
                Warning,
                TEXT("Unable to apply decoded clutter visual %s to %s: %s"),
                *DesiredVisual,
                *GetNameSafe(this),
                *ImportError);
            ConfigureCurrentCollision(false);
            SetActorHiddenInGame(true);
        }
    }
    else
    {
        ConfigureCurrentCollision(bCreateCollision);
        SetActorHiddenInGame(false);
    }

    if (!bCombatDestroyed && !bVisualChanged && bSkinChanged)
    {
        FString SkinError;
        if (!ApplyDecodedClutterSkinIndex(InActiveSkinIndex, SkinError))
        {
            UE_LOG(
                LogTemp,
                Warning,
                TEXT("Unable to apply replicated clutter skin index %d to %s: %s"),
                InActiveSkinIndex,
                *GetNameSafe(this),
                *SkinError);
        }
    }

    if (bTransitionedToDestroyed && bPresentDestruction)
    {
        PresentDecodedClutterDestruction(nullptr, GetActorLocation());
        if (bUsingDebrisVisual)
        {
            PresentDecodedClutterDebris();
        }
    }
    OutError.Reset();
    return true;
}

bool ARedFactionImportedMeshActor::ApplyDecodedClutterSkinIndex(
    const int32 SkinIndex,
    FString& OutError)
{
    if (SkinIndex < INDEX_NONE ||
        (SkinIndex != INDEX_NONE && !ClutterSkins.IsValidIndex(SkinIndex)))
    {
        OutError = FString::Printf(
            TEXT("Clutter skin index %d is invalid for %s."),
            SkinIndex,
            *GetNameSafe(this));
        return false;
    }

    ActiveClutterSkinIndex = SkinIndex;
    if (bCombatDestroyed ||
        VirtualMeshFileName.IsEmpty() ||
        !VirtualMeshFileName.Equals(
            OriginalClutterMeshFilename,
            ESearchCase::IgnoreCase))
    {
        OutError.Reset();
        return true;
    }

    FRedFactionMeshAsset MeshAsset;
    if (!URedFactionImportLibrary::LoadVirtualMesh(
            this,
            VirtualMeshFileName,
            MeshAsset,
            OutError))
    {
        return false;
    }

    const FRedFactionClutterSkinDefinition* Skin =
        ClutterSkins.IsValidIndex(SkinIndex)
        ? &ClutterSkins[SkinIndex]
        : nullptr;
    TArray<FRedFactionMeshSection> VisualSections;
    ExtractDecodedClutterVisualSections(
        MeshAsset,
        LodIndex,
        Skin,
        VisualSections);
    if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
        this,
        ProceduralMeshComponent,
        VisualSections,
        OutError))
    {
        return false;
    }
    DecodedVisualSections = MoveTemp(VisualSections);
    return true;
}

bool ARedFactionImportedMeshActor::ToggleDecodedClutterSkin(
    FString& OutError)
{
    if (ClutterSkins.Num() < 2)
    {
        OutError.Reset();
        return true;
    }

    // RF object +0x2BC flips 0 to 1 and every nonzero value to 0.
    return ApplyDecodedClutterSkinIndex(
        ActiveClutterSkinIndex == 0 ? 1 : 0,
        OutError);
}

bool ARedFactionImportedMeshActor::BeginDecodedClutterDestruction(
    const FString& DamageTypeName,
    AActor* DamageSource,
    const FVector& WorldImpactPoint,
    const bool bPresentDestruction,
    FString& OutError)
{
    if (bCombatDestroyed || bClutterDestructionPending)
    {
        OutError = TEXT("The decoded clutter destruction transition is already active.");
        return false;
    }
    if ((!ExplodeAnimationName.IsEmpty() || !CorpseClutterMeshFilename.IsEmpty()) &&
        !IsValid(Cast<ARedFactionImportedLevelActor>(GetOwner())))
    {
        OutError = TEXT("Clutter explosion and corpse timing require an owning streamed level.");
        return false;
    }

    const bool bHasPieces = SourceGeometryHash > 0 && !SourceFractureSections.IsEmpty();
    if (ResolveClutterAssetDestructionPipeline(*this) ==
            ERedFactionAssetDestructionPipeline::UnrealGeo && !LeavesBody() &&
        (bHasPieces || !BreaksWithoutPieces()))
    {
        return EnterUnrealGeoAssetDestroyedState(
            DamageTypeName,
            DamageSource,
            WorldImpactPoint,
            bPresentDestruction,
            OutError);
    }

    bClutterDestructionPending = true;
    CurrentClutterLife = 0.0f;
    SetCanBeDamaged(false);
    PendingClutterDamageTypeName = DamageTypeName;

    ScheduleDecodedClutterDeathEffects(bPresentDestruction);

    if (bPresentDestruction)
    {
        // RF class arbitration runs before the separate corpse deadline.
        PresentDecodedClutterDestruction(DamageSource, WorldImpactPoint);
    }

    const FString DestroyedVisual = ResolveDestroyedClutterVisual(
        bClutterShatters,
        DamageTypeName,
        CorpseClutterMeshFilename,
        DebrisClutterMeshFilename,
        ResolveClutterGlassPipeline(*this));
    if (ShouldDelayRetailClutterCorpseSwap(
            DestroyedVisual,
            CorpseClutterMeshFilename) && bClutterDeathEffectUpdatesPending)
    {
        OutError.Reset();
        return true;
    }

    return EnterDecodedClutterDestroyedState(
        DamageTypeName,
        DamageSource,
        WorldImpactPoint,
        false,
        OutError);
}

void ARedFactionImportedMeshActor::ScheduleDecodedClutterDeathEffects(const bool bPresentDestruction)
{
    auto* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner());
    // Native source lifetime is independent of the selected fracture frontend.
    const bool bNativeCorpseDelay = !CorpseClutterMeshFilename.IsEmpty() &&
        (!bClutterShatters || UsesDecodedGlassParticleDamageType(PendingClutterDamageTypeName));
    bClutterDeathEffectUpdatesPending = HasAuthority() && GetNetMode() != NM_Client && IsValid(LevelActor) &&
        (bNativeCorpseDelay || (bPresentDestruction && LevelActor->IsImportedWorldPaused()));
    bPresentPendingClutterDeathEffects = bPresentDestruction;
    ClutterDeathEffectGeneration = LevelActor ? LevelActor->GetImportedLevelGeneration() : -1;
    ClutterDeathEffectDeadline = bClutterDeathEffectUpdatesPending
        ? FRedFactionClutterExplosionClock::Arm(LevelActor->GetClutterExplosionClockMilliseconds(),
            bNativeCorpseDelay ? 75 : 0) : -1;
}

void ARedFactionImportedMeshActor::UpdateDecodedClutterDeath()
{
    auto* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner());
    if (!HasAuthority() || GetNetMode() == NM_Client ||
        !bClutterDeathEffectUpdatesPending || !IsValid(LevelActor) ||
        LevelActor->IsImportedWorldPaused()) return;
    if (ClutterDeathEffectGeneration != LevelActor->GetImportedLevelGeneration())
    {
        bClutterDeathEffectUpdatesPending = false;
        return;
    }
    if (bPresentPendingClutterDeathEffects)
        PresentDecodedClutterDestruction(nullptr, GetActorLocation());
    // Effects can synchronously replace the source generation.
    if (!IsValid(LevelActor) || !bClutterDeathEffectUpdatesPending ||
        ClutterDeathEffectGeneration != LevelActor->GetImportedLevelGeneration()) return;
    if (FRedFactionClutterExplosionClock::Elapsed(
            LevelActor->GetClutterExplosionClockMilliseconds(), ClutterDeathEffectDeadline))
    {
        bClutterDeathEffectUpdatesPending = false;
        CompletePendingDecodedClutterDestruction();
    }
}

void ARedFactionImportedMeshActor::PresentReplicatedClutterExplosion()
{
    // These presentation meshes are locally spawned even on network clients.
    if (GetNetMode() == NM_Client)
        PresentDecodedClutterDestruction(nullptr, GetActorLocation(), true);
}

void ARedFactionImportedMeshActor::CompletePendingDecodedClutterDestruction()
{
    if (!bClutterDestructionPending || bCombatDestroyed)
    {
        return;
    }

    FString FinalizationError;
    if (!EnterDecodedClutterDestroyedState(
            PendingClutterDamageTypeName,
            nullptr,
            GetActorLocation(),
            false,
            FinalizationError))
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("Unable to finalize the delayed clutter corpse swap for %s: %s"),
            *GetNameSafe(this),
            *FinalizationError);
    }
}

bool ARedFactionImportedMeshActor::EnterDecodedClutterDestroyedState(
    const FString& DamageTypeName,
    AActor* DamageSource,
    const FVector& WorldImpactPoint,
    const bool bPresentDestruction,
    FString& OutError)
{
    bClutterDestructionPending = false;

    const FString DestroyedVisual = ResolveDestroyedClutterVisual(
        bClutterShatters,
        DamageTypeName,
        CorpseClutterMeshFilename,
        DebrisClutterMeshFilename,
        ResolveClutterGlassPipeline(*this));
    ClearSourceFractureActors();
    SourceFractureState = FRedFactionSourceFractureState();
    CommittedAssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;
    bCombatDestroyed = true;
    CurrentClutterLife = 0.0f;
    SetCanBeDamaged(false);
    if (!LeavesBody()) VirtualMeshFileName = DestroyedVisual;

    const bool bUsingCorpseMesh =
        !CorpseClutterMeshFilename.IsEmpty() &&
        DestroyedVisual.Equals(CorpseClutterMeshFilename, ESearchCase::IgnoreCase);
    const bool bUsingDebrisVisual =
        IsUsingDecodedDebrisVisual(DestroyedVisual);
    bCreateCollision = bUsingCorpseMesh && bCorpseClutterCollision;
    bCurrentClutterObjectCollision =
        bUsingCorpseMesh && bCorpseClutterObjectCollision;
    if (LeavesBody())
    {
        ConfigureCurrentCollision(false);
    }
    else if (DestroyedVisual.IsEmpty() || bUsingDebrisVisual)
    {
        ClearDecodedClutterVisual();
    }
    else
    {
        FString ImportError;
        if (!ImportNow(ImportError))
        {
            UE_LOG(
                LogTemp,
                Warning,
                TEXT("Unable to build destroyed clutter visual %s for %s: %s"),
                *DestroyedVisual,
                *GetNameSafe(this),
                *ImportError);
            ConfigureCurrentCollision(false);
            SetActorHiddenInGame(true);
        }
    }

    if (bPresentDestruction)
    {
        PresentDecodedClutterDestruction(DamageSource, WorldImpactPoint);
    }
    if (bUsingDebrisVisual)
    {
        PresentDecodedClutterDebris();
    }
    if (ARedFactionImportedLevelActor* LevelActor =
            Cast<ARedFactionImportedLevelActor>(GetOwner()))
    {
        LevelActor->CommitDecodedClutterState(this);
    }

    PendingClutterDamageTypeName.Empty();
    OutError.Reset();
    return true;
}

bool ARedFactionImportedMeshActor::PrepareSourceFractureSnapshot(
    const FRedFactionMeshAsset& MeshAsset,
    FString& OutError)
{
    TArray<FRedFactionMeshSection> CandidateSections;
    ExtractRedFactionSourceFractureSections(
        MeshAsset,
        LodIndex,
        CandidateSections);
    ERedFactionMaterialId PhysicsMaterialId =
        ResolveRedFactionMaterialName(ClutterMaterialName);
    if (PhysicsMaterialId == ERedFactionMaterialId::Default &&
        !CandidateSections.IsEmpty())
    {
        PhysicsMaterialId = ResolveRedFactionBitmapMaterialId(
            CandidateSections[0].TextureName);
    }

    FRedFactionSourceFractureState CandidateState;
    if (!BuildRedFactionSourceFractureState(
            CandidateSections,
            GetActorTransform(),
            GetActorLocation(),
            GetActorForwardVector(),
            0.0f,
            TEXT("rck_default.tga"),
            PhysicsMaterialId,
            1,
            0,
            CandidateState,
            OutError))
    {
        SourceFractureSections.Reset();
        SourceGeometryHash = 0;
        return false;
    }

    SourceFractureSections = MoveTemp(CandidateSections);
    SourceGeometryHash = CandidateState.SourceGeometryHash;
    OutError.Reset();
    return true;
}

bool ARedFactionImportedMeshActor::EnterUnrealGeoAssetDestroyedState(
    const FString& DamageTypeName,
    AActor* DamageSource,
    const FVector& WorldImpactPoint,
    const bool bPresentDestruction,
    FString& OutError)
{
    if (SourceGeometryHash <= 0 || SourceFractureSections.IsEmpty())
    {
        OutError = FString::Printf(
            TEXT("UnrealGeo Assets cannot fracture clutter %s because its live source mesh was not prepared; the intact object is retained."),
            *GetNameSafe(this));
        return false;
    }

    bClutterDestructionPending = true;
    PendingClutterDamageTypeName = DamageTypeName;
    ERedFactionMaterialId PhysicsMaterialId =
        ResolveRedFactionMaterialName(ClutterMaterialName);
    if (PhysicsMaterialId == ERedFactionMaterialId::Default &&
        !SourceFractureSections.IsEmpty())
    {
        PhysicsMaterialId = ResolveRedFactionBitmapMaterialId(
            SourceFractureSections[0].TextureName);
    }
    FVector ImpulseDirection = DamageSource
        ? (WorldImpactPoint - DamageSource->GetActorLocation()).GetSafeNormal()
        : (WorldImpactPoint - GetActorLocation()).GetSafeNormal();
    if (ImpulseDirection.IsNearlyZero())
    {
        ImpulseDirection = GetActorForwardVector();
    }
    const int32 FractureRevision = FMath::Max(
        SourceFractureState.FractureRevision + 1,
        1);
    const int32 RandomSeed = HashCombineFast(
        HashCombineFast(GetTypeHash(SourceClutterUid), GetTypeHash(SourceClutterIndex)),
        FractureRevision);
    FRedFactionSourceFractureState CandidateState;
    if (!BuildRedFactionSourceFractureState(
            SourceFractureSections,
            GetActorTransform(),
            WorldImpactPoint.ContainsNaN()
                ? GetActorLocation()
                : WorldImpactPoint,
            ImpulseDirection,
            FMath::Max(DebrisVelocity, 0.0f) *
                RetailUnitsToUnrealCentimeters,
            TEXT("rck_default.tga"),
            PhysicsMaterialId,
            FractureRevision,
            RandomSeed,
            CandidateState,
            OutError) ||
        CandidateState.SourceGeometryHash != SourceGeometryHash ||
        !SpawnSourceFractureActors(CandidateState, OutError))
    {
        bClutterDestructionPending = false;
        PendingClutterDamageTypeName.Empty();
        ClearSourceFractureActors();
        if (OutError.IsEmpty())
        {
            OutError = TEXT("UnrealGeo Assets source hash changed during fracture staging; the intact object is retained.");
        }
        return false;
    }

    SourceFractureState = MoveTemp(CandidateState);
    CommittedAssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::UnrealGeo;
    bCombatDestroyed = true;
    bClutterDestructionPending = false;
    bClutterDebrisPresented = true;
    bGlassShatterPresented = true;
    CurrentClutterLife = 0.0f;
    SetCanBeDamaged(false);
    // Preserve source identity and resident geometry for rollback/recovery;
    // only ownership of rendering and collision transfers to validated pieces.
    VirtualMeshFileName = OriginalClutterMeshFilename;
    bCreateCollision = false;
    bCurrentClutterObjectCollision = false;
    ConfigureCurrentCollision(false);
    SetActorHiddenInGame(true);

    ScheduleDecodedClutterDeathEffects(bPresentDestruction);

    if (bPresentDestruction)
    {
        PresentDecodedClutterDestruction(DamageSource, WorldImpactPoint);
    }
    if (ARedFactionImportedLevelActor* LevelActor =
            Cast<ARedFactionImportedLevelActor>(GetOwner()))
    {
        LevelActor->CommitDecodedClutterState(this);
    }
    PendingClutterDamageTypeName.Empty();
    OutError.Reset();
    return true;
}

bool ARedFactionImportedMeshActor::SpawnSourceFractureActors(
    const FRedFactionSourceFractureState& FractureState,
    FString& OutError)
{
    if (FractureState.SourceGeometryHash != SourceGeometryHash ||
        !ValidateRedFactionSourceFractureState(FractureState, OutError))
    {
        return false;
    }
    UWorld* World = GetWorld();
    if (!World)
    {
        OutError = TEXT("UnrealGeo Assets cannot publish source pieces without a world.");
        return false;
    }
    const FTransform SourceTransform = GetActorTransform();
    if (SourceTransform.ContainsNaN())
    {
        OutError = TEXT("UnrealGeo Assets cannot publish source pieces from a non-finite source transform.");
        return false;
    }

    if (SpawnedSourceFractureActors.Num() == FractureState.Pieces.Num())
    {
        TArray<ARedFactionSourceFractureActor*> ExistingActorsByPieceId;
        ExistingActorsByPieceId.Init(
            nullptr,
            FractureState.Pieces.Num());
        bool bCanApplyInPlace = true;
        for (ARedFactionSourceFractureActor* ExistingActor :
             SpawnedSourceFractureActors)
        {
            const int32 PieceId = IsValid(ExistingActor)
                ? ExistingActor->GetPieceId()
                : INDEX_NONE;
            if (!ExistingActorsByPieceId.IsValidIndex(PieceId) ||
                ExistingActorsByPieceId[PieceId] != nullptr ||
                !ExistingActor->CanApplyAuthenticatedRuntimeState(
                    FractureState.Pieces[PieceId]))
            {
                bCanApplyInPlace = false;
                break;
            }
            ExistingActorsByPieceId[PieceId] = ExistingActor;
        }
        if (bCanApplyInPlace &&
            !ExistingActorsByPieceId.Contains(nullptr))
        {
            for (const FRedFactionSourceFracturePieceState& Piece :
                 FractureState.Pieces)
            {
                ExistingActorsByPieceId[Piece.PieceId]->
                    ApplyAuthenticatedRuntimeState(Piece, SourceTransform);
            }
            OutError.Reset();
            return true;
        }
    }

    TArray<TObjectPtr<ARedFactionSourceFractureActor>> StagedActors;
    StagedActors.Reserve(FractureState.Pieces.Num());
    for (const FRedFactionSourceFracturePieceState& Piece :
         FractureState.Pieces)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Owner = this;
        SpawnParameters.SpawnCollisionHandlingOverride =
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ARedFactionSourceFractureActor* PieceActor =
            World->SpawnActor<ARedFactionSourceFractureActor>(
                ARedFactionSourceFractureActor::StaticClass(),
                SourceTransform,
                SpawnParameters);
        FString ConfigureError;
        if (!PieceActor ||
            !PieceActor->ConfigurePiece(
                Piece,
                SourceTransform,
                ConfigureError))
        {
            if (PieceActor)
            {
                PieceActor->Destroy();
            }
            for (ARedFactionSourceFractureActor* StagedActor : StagedActors)
            {
                if (IsValid(StagedActor))
                {
                    StagedActor->Destroy();
                }
            }
            OutError = FString::Printf(
                TEXT("UnrealGeo Assets could not construct piece %d before source ownership transfer: %s"),
                Piece.PieceId,
                *ConfigureError);
            return false;
        }
        PieceActor->Tags.Add(FName(TEXT("UnrealGeoSourceFracture")));
        PieceActor->Tags.Add(FName(*FString::Printf(
            TEXT("ClutterUid_%lld"),
            static_cast<long long>(SourceClutterUid))));
        StagedActors.Add(PieceActor);
    }

    ClearSourceFractureActors();
    SpawnedSourceFractureActors = MoveTemp(StagedActors);
    OutError.Reset();
    return true;
}

bool ARedFactionImportedMeshActor::CaptureSourceFractureState(
    FRedFactionSourceFractureState& OutState) const
{
    if (CommittedAssetDestructionPipeline !=
            ERedFactionAssetDestructionPipeline::UnrealGeo ||
        !SourceFractureState.bCommitted ||
        SpawnedSourceFractureActors.Num() !=
            SourceFractureState.Pieces.Num())
    {
        return false;
    }
    OutState = SourceFractureState;
    for (ARedFactionSourceFractureActor* PieceActor :
         SpawnedSourceFractureActors)
    {
        if (!IsValid(PieceActor) ||
            !OutState.Pieces.IsValidIndex(PieceActor->GetPieceId()) ||
            !PieceActor->CapturePieceState(
                OutState.Pieces[PieceActor->GetPieceId()]))
        {
            return false;
        }
    }
    FString ValidationError;
    return ValidateRedFactionSourceFractureState(
        OutState,
        ValidationError);
}

void ARedFactionImportedMeshActor::SetSourceFracturePaused(
    const bool bPaused)
{
    for (ARedFactionSourceFractureActor* PieceActor :
         SpawnedSourceFractureActors)
    {
        if (IsValid(PieceActor))
        {
            PieceActor->SetPiecePaused(bPaused);
        }
    }
}

void ARedFactionImportedMeshActor::ClearSourceFractureActors()
{
    for (ARedFactionSourceFractureActor* PieceActor :
         SpawnedSourceFractureActors)
    {
        if (IsValid(PieceActor))
        {
            PieceActor->Destroy();
        }
    }
    SpawnedSourceFractureActors.Reset();
}

float ARedFactionImportedMeshActor::GetDirectionalDeathClearanceRadius() const
{
    return GetRetailCollisionRadius();
}

float ARedFactionImportedMeshActor::GetRetailCollisionRadius() const
{
    const bool bUsingCorpseMesh =
        bCombatDestroyed &&
        !CorpseClutterMeshFilename.IsEmpty() &&
        VirtualMeshFileName.Equals(
            CorpseClutterMeshFilename,
            ESearchCase::IgnoreCase);
    const float AuthoredRadius = bUsingCorpseMesh
        ? CorpseClutterObjectRadius
        : AuthoredClutterObjectRadius;
    if (AuthoredRadius > KINDA_SMALL_NUMBER && FMath::IsFinite(AuthoredRadius))
    {
        return AuthoredRadius * RetailUnitsToUnrealCentimeters;
    }

    if (DecodedMeshCollisionRadius > KINDA_SMALL_NUMBER &&
        FMath::IsFinite(DecodedMeshCollisionRadius))
    {
        return DecodedMeshCollisionRadius;
    }

    const FBox ComponentsBounds = GetComponentsBoundingBox(true);
    if (ComponentsBounds.IsValid)
    {
        const float BoundsRadius = ComponentsBounds.GetExtent().Size();
        if (FMath::IsFinite(BoundsRadius) && BoundsRadius > KINDA_SMALL_NUMBER)
        {
            return BoundsRadius;
        }
    }
    return 0.0f;
}

void ARedFactionImportedMeshActor::SetActorHiddenInGame(const bool bNewHidden)
{
    bRequestedActorHidden = bNewHidden;
    Super::SetActorHiddenInGame(bNewHidden || bMissionInactive);
}

void ARedFactionImportedMeshActor::SetMissionInactive(const bool bInactive)
{
    if (IsActorBeingDestroyed()) return;
    if (bInactive && !bMissionInactive) bRequestedActorHidden = IsHidden();
    bMissionInactive = bInactive;
    Super::SetActorHiddenInGame(bRequestedActorHidden || bInactive);
    ConfigureCurrentCollision(bRequestedWeaponCollision);
}

void ARedFactionImportedMeshActor::ConfigureCurrentCollision(
    const bool bEnableWeaponCollision)
{
    bRequestedWeaponCollision = bEnableWeaponCollision;
    const bool bUseObjectCollision =
        SourceClutterIndex == INDEX_NONE || bCurrentClutterObjectCollision;
    const ECollisionEnabled::Type CollisionMode = bEnableWeaponCollision && !bMissionInactive
        ? (bUseObjectCollision
            ? ECollisionEnabled::QueryAndPhysics
            : ECollisionEnabled::QueryOnly)
        : ECollisionEnabled::NoCollision;
    if (ProceduralMeshComponent)
    {
        ProceduralMeshComponent->SetCollisionObjectType(ECC_WorldDynamic);
        ProceduralMeshComponent->SetCollisionResponseToAllChannels(
            bUseObjectCollision ? ECR_Block : ECR_Ignore);
        if (bEnableWeaponCollision && !bUseObjectCollision)
        {
            ProceduralMeshComponent->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
            ProceduralMeshComponent->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
        }
        ProceduralMeshComponent->SetCollisionEnabled(
            CollisionSphereComponents.Num() > 0
                ? ECollisionEnabled::NoCollision
                : CollisionMode);
    }
    for (USphereComponent* SphereComponent : CollisionSphereComponents)
    {
        if (SphereComponent)
        {
            SphereComponent->SetCollisionObjectType(ECC_WorldDynamic);
            SphereComponent->SetCollisionResponseToAllChannels(
                bUseObjectCollision ? ECR_Block : ECR_Ignore);
            if (bEnableWeaponCollision && !bUseObjectCollision)
            {
                SphereComponent->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
                SphereComponent->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
            }
            SphereComponent->SetCollisionEnabled(CollisionMode);
        }
    }
}

void ARedFactionImportedMeshActor::PresentDecodedClutterDestruction(
    AActor* DamageSource,
    const FVector& WorldImpactPoint,
    const bool bReplicatedExplosion)
{
    ARedFactionImportedLevelActor* LevelActor =
        Cast<ARedFactionImportedLevelActor>(GetOwner());
    if (!bReplicatedExplosion && CommittedAssetDestructionPipeline !=
            ERedFactionAssetDestructionPipeline::UnrealGeo &&
        bClutterShatters && !bGlassShatterPresented && LevelActor &&
        GetNetMode() != NM_DedicatedServer)
    {
        const ERedFactionGlassPipeline ActiveGlassPipeline =
            ResolveClutterGlassPipeline(*this);
        const bool bShouldPresentDecodedBurst =
            ActiveGlassPipeline == ERedFactionGlassPipeline::Original &&
            UsesDecodedGlassParticleDamageType(PendingClutterDamageTypeName);
        const bool bShouldPresentChaosFracture =
            ActiveGlassPipeline == ERedFactionGlassPipeline::Unreal;
        if (bShouldPresentDecodedBurst || bShouldPresentChaosFracture)
        {
            bGlassShatterPresented = true;
            const FVector ImpactPoint = WorldImpactPoint.ContainsNaN()
                ? GetActorLocation()
                : WorldImpactPoint;
            FVector ImpulseDirection = DamageSource
                ? (ImpactPoint - DamageSource->GetActorLocation()).GetSafeNormal()
                : (ImpactPoint - GetActorLocation()).GetSafeNormal();
            if (ImpulseDirection.IsNearlyZero())
            {
                ImpulseDirection = GetActorForwardVector().GetSafeNormal();
            }
            FVector ImpactNormal =
                (ImpactPoint - GetActorLocation()).GetSafeNormal();
            if (ImpactNormal.IsNearlyZero())
            {
                ImpactNormal = FVector::UpVector;
            }
            const int32 RandomSeed = HashCombineFast(
                GetTypeHash(SourceClutterUid),
                GetTypeHash(SourceClutterIndex));
            if (bShouldPresentDecodedBurst)
            {
                ARedFactionGlassShardActor::SpawnOriginalBurst(
                    this,
                    LevelActor,
                    ImpactPoint,
                    ImpactNormal,
                    ImpulseDirection,
                    SourceClutterIndex,
                    RandomSeed);
            }
            else
            {
                FRedFactionMeshAsset SourceMeshAsset;
                FString SourceMeshError;
                if (URedFactionImportLibrary::LoadVirtualMesh(
                        this,
                        OriginalClutterMeshFilename,
                        SourceMeshAsset,
                        SourceMeshError))
                {
                    ARedFactionGlassShardActor::SpawnUnrealMeshFragments(
                        this,
                        LevelActor,
                        SourceMeshAsset,
                        GetActorTransform(),
                        ImpactPoint,
                        ImpulseDirection,
                        FMath::Max(DebrisVelocity, 0.0f) *
                            RetailUnitsToUnrealCentimeters,
                        SourceClutterIndex,
                        RandomSeed);
                }
                else
                {
                    UE_LOG(
                        LogTemp,
                        Warning,
                        TEXT("Unable to source-fracture shattering clutter %s: %s"),
                        *GetNameSafe(this),
                        *SourceMeshError);
                }
            }
        }
    }

    if (ExplodeAnimationName.IsEmpty())
    {
        return;
    }

    // Persistent destroyed-state replication owns glass/debris only. A
    // separate authority event owns each admitted transient VClip explosion.
    // Locally spawned client meshes can report HasAuthority(), so the world
    // net mode must select presentation-only handling before that actor flag.
    if (GetNetMode() == NM_Client)
    {
        if (!bReplicatedExplosion) return;
    }
    else
    {
        if (!HasAuthority() || !LevelActor ||
            !LevelActor->TryAdmitDecodedClutterExplosion(this)) return;
    }

    FVector PresentationLocation = GetActorTransform().TransformPosition(
        ConvertRetailLocalOffsetToUnrealCentimeters(ExplodeOffsetSourceUnits));
    if (PresentationLocation.ContainsNaN())
    {
        PresentationLocation = WorldImpactPoint.ContainsNaN()
            ? GetActorLocation()
            : WorldImpactPoint;
    }
    const float ExplosionRadiusCentimeters =
        FMath::Max(ExplodeAnimationRadius, 0.0f) *
        RetailUnitsToUnrealCentimeters;

    if (HasAuthority() && GetNetMode() != NM_Client)
    {
        float VclipDamagePerMeterRadius = 0.0f;
        FString DamageResolutionError;
        if (ARedFactionWeaponParticleFxActor::ResolveImpactVclipDamagePerMeter(
                this,
                ExplodeAnimationName,
                VclipDamagePerMeterRadius,
                DamageResolutionError))
        {
            const float RadialBaseDamage = ResolveRetailClutterExplosionBaseDamage(
                ExplodeDamage,
                ExplodeAnimationRadius,
                VclipDamagePerMeterRadius);
            ARedFactionWeaponProjectileActor::ApplyDecodedRadialDamage(
                GetWorld(),
                this,
                // RF 0x414950 -> 0x448DC0 supplies anonymous source -1,
                // independently of the hit that destroyed this clutter.
                nullptr,
                PresentationLocation,
                ExplosionRadiusCentimeters,
                RadialBaseDamage,
                TEXT("explosive"),
                1.0f,
                FMath::Max(DebrisVelocity, 0.0f) *
                    RetailUnitsToUnrealCentimeters);
        }
        else if (!DamageResolutionError.IsEmpty())
        {
            UE_LOG(
                LogTemp,
                Verbose,
                TEXT("Unable to resolve clutter explosion damage for vclip %s on %s: %s"),
                *ExplodeAnimationName,
                *GetNameSafe(this),
                *DamageResolutionError);
        }
    }

    if (GetNetMode() == NM_DedicatedServer)
    {
        return;
    }

    if (!LevelActor)
    {
        return;
    }

    TArray<FString> VclipNames = { ExplodeAnimationName };
    TArray<float> VclipRadii = {
        FMath::Max(ExplosionRadiusCentimeters, 1.0f) };
    FString PresentationError;
    if (!ARedFactionWeaponParticleFxActor::SpawnImpact(
            this,
            this,
            Cast<APawn>(DamageSource),
            LevelActor,
            PresentationLocation,
            VclipNames,
            VclipRadii,
            FVector::UpVector,
            FVector::UpVector,
            PresentationError,
            true) && // RF 0x414950 supplies no inline direction override.
        !PresentationError.IsEmpty())
    {
        UE_LOG(
            LogTemp,
            Verbose,
            TEXT("Unable to present clutter destruction vclip %s for %s: %s"),
            *ExplodeAnimationName,
            *GetNameSafe(this),
            *PresentationError);
    }
}

bool ARedFactionImportedMeshActor::IsUsingDecodedDebrisVisual(
    const FString& VisualMeshFilename) const
{
    return !DebrisClutterMeshFilename.IsEmpty() &&
        VisualMeshFilename.Equals(
            DebrisClutterMeshFilename,
            ESearchCase::IgnoreCase);
}

void ARedFactionImportedMeshActor::ClearDecodedClutterVisual()
{
    if (ProceduralMeshComponent)
    {
        ProceduralMeshComponent->ClearAllMeshSections();
    }
    ClearDecodedCollisionSpheres(*this);
    ConfigureCurrentCollision(false);
    SetActorHiddenInGame(true);
}

void ARedFactionImportedMeshActor::PresentDecodedClutterDebris()
{
    if (bClutterDebrisPresented ||
        !IsUsingDecodedDebrisVisual(VirtualMeshFileName) ||
        GetNetMode() == NM_DedicatedServer)
    {
        return;
    }
    bClutterDebrisPresented = true;

    // RF 0x414950 suppresses authored mesh debris when the class VClip's
    // particle count is positive, independently of the shared explosion gate.
    if (!ExplodeAnimationName.IsEmpty())
    {
        int32 VclipParticleCount = 0;
        FString ResolutionError;
        if (!ARedFactionWeaponParticleFxActor::ResolveImpactVclipParticleCount(
                this, ExplodeAnimationName, VclipParticleCount, ResolutionError))
        {
            UE_LOG(
                LogTemp,
                Warning,
                TEXT("Unable to resolve debris policy for clutter %s VClip %s: %s"),
                *GetNameSafe(this),
                *ExplodeAnimationName,
                *ResolutionError);
            return;
        }
        if (VclipParticleCount > 0)
        {
            return;
        }
    }

    FRedFactionMeshAsset DebrisMeshAsset;
    FString LoadError;
    if (!URedFactionImportLibrary::LoadVirtualMesh(
            this,
            DebrisClutterMeshFilename,
            DebrisMeshAsset,
            LoadError))
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("Unable to load authored clutter debris %s for %s: %s"),
            *DebrisClutterMeshFilename,
            *GetNameSafe(this),
            *LoadError);
        return;
    }

    const int32 SpawnedPieceCount =
        ARedFactionClutterDebrisActor::SpawnDecodedPieces(
            this,
            DebrisMeshAsset,
            DebrisVelocity,
            SourceClutterUid,
            DebrisSoundSetName,
            ClutterMaterialName);
    UE_LOG(
        LogTemp,
        Verbose,
        TEXT("Presented %d/%d authored clutter debris pieces for %s."),
        SpawnedPieceCount,
        DebrisMeshAsset.Submeshes.Num(),
        *GetNameSafe(this));
}

void ARedFactionImportedMeshActor::RefreshGraphicsPipelineVisual()
{
    RefreshGraphicsPipelineVisual(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

void ARedFactionImportedMeshActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (bCombatDestroyed &&
        CommittedAssetDestructionPipeline ==
            ERedFactionAssetDestructionPipeline::UnrealGeo)
    {
        for (ARedFactionSourceFractureActor* PieceActor :
             SpawnedSourceFractureActors)
        {
            if (IsValid(PieceActor))
            {
                PieceActor->RefreshGraphicsPipelineVisual(GraphicsPipeline);
            }
        }
        ConfigureCurrentCollision(false);
        SetActorHiddenInGame(true);
        return;
    }
    if (bCombatDestroyed && IsUsingDecodedDebrisVisual(VirtualMeshFileName))
    {
        ClearDecodedClutterVisual();
        return;
    }
    FString Error;
    const bool bRefreshed = !DecodedVisualSections.IsEmpty()
        ? URedFactionImportLibrary::RefreshProceduralMeshMaterials(
            this,
            ProceduralMeshComponent,
            DecodedVisualSections,
            Error,
            GraphicsPipeline)
        : ImportNow(Error);
    if (!bRefreshed)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("RedFactionImportedMeshActor: Unable to refresh %s graphics-pipeline materials transactionally: %s"),
            *GetNameSafe(this),
            *Error);
    }
    else if (GraphicsPipeline != ERedFactionGraphicsPipeline::Original)
    {
        ApplyNonWorldLighting(nullptr);
    }
}

void ARedFactionImportedMeshActor::ApplyNonWorldLighting(
    const ARedFactionImportedLevelActor* OriginalLighting)
{
    ARedFactionImportedLevelActor::ApplyNonWorldVertexColors(
        ProceduralMeshComponent, DecodedVisualSections, OriginalLighting);
}

void ARedFactionImportedMeshActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    if (bCombatDestroyed &&
        CommittedAssetDestructionPipeline ==
            ERedFactionAssetDestructionPipeline::UnrealGeo)
    {
        // Each live source-fracture piece owns a graphics-subsystem delegate
        // and consumes this broadcast directly. Avoid a second material rebind
        // through the hidden parent. The public refresh path still traverses
        // the pieces when an already-selected Experience is reasserted.
        ConfigureCurrentCollision(false);
        SetActorHiddenInGame(true);
        return;
    }

    RefreshGraphicsPipelineVisual(NewPipeline);
}
