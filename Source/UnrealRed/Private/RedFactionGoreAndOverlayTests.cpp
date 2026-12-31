#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionBlood.h"
#include "RedFactionSeverPower.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionLevelOverlay.h"
#include "RedFactionLimbCut.h"
#include "RedFactionRagdollRig.h"
#include "RedFactionRealLevelTestFixture.h"
#include "RedFactionSurfaceDetail.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"
#include "ProceduralMeshComponent.h"

namespace RedFactionGoreTests
{
    // A wall facing -X, 4 m square, winding as the importer makes it.
    FRedFactionMeshSection MakeWall(const TCHAR* Texture)
    {
        FRedFactionMeshSection Wall;
        Wall.TextureName = Texture;
        Wall.Positions = {FVector(0, -200, -200), FVector(0, 200, -200), FVector(0, 200, 200), FVector(0, -200, 200)};
        Wall.Normals.Init(FVector(-1, 0, 0), 4);
        Wall.UV0 = {FVector2D(0, 0), FVector2D(4, 0), FVector2D(4, 9), FVector2D(0, 9)};
        Wall.UV1 = {FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1)};
        Wall.VertexColors.Init(FLinearColor::White, 4);
        Wall.Indices = {0, 1, 2, 0, 2, 3};
        return Wall;
    }

    double AreaOf(const FRedFactionMeshSection& Section)
    {
        double Area = 0.0;
        for (int32 First = 0; First + 2 < Section.Indices.Num(); First += 3)
            Area += 0.5 * FVector::CrossProduct(
                Section.Positions[Section.Indices[First + 1]] - Section.Positions[Section.Indices[First]],
                Section.Positions[Section.Indices[First + 2]] - Section.Positions[Section.Indices[First]]).Size();
        return Area;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLevelDecalClipTest, "UnrealRed.Graphics.LevelDecalClip",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLevelDecalClipTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    using namespace RedFactionGoreTests;
    TArray<FRedFactionMeshSection> Level{MakeWall(TEXT("wall.tga"))};
    FRedFactionLevelDecal Decal;
    Decal.TextureName = TEXT("sign.tga");
    Decal.Orientation.Forward = FVector(1, 0, 0);
    Decal.Orientation.Right = FVector(0, 1, 0);
    Decal.Orientation.Up = FVector(0, 0, 1);
    Decal.Size = FVector(100, 50, 20);
    Decal.Alpha = 128;
    TArray<FRedFactionMeshSection> Sections;
    TArray<FRedFactionPlacedDecal> Placed;
    const auto Build = [&]() { BuildRedFactionLevelDecalSections({Decal}, Level,
        [](const FRedFactionLevelDecal&) { return true; }, Sections, Placed); };
    Build();
    if (!TestEqual(TEXT("One picture makes one section"), Sections.Num(), 1) ||
        !TestEqual(TEXT("It found its wall"), Placed.Num(), 1)) return false;
    TestEqual(TEXT("It covers its own size"), AreaOf(Sections[0]), 5000.0, 1.0);
    TestTrue(TEXT("It stands in front of the wall"), Sections[0].Positions[0].X < 0.0);
    TestTrue(TEXT("Its strength carries over"), Sections[0].PreviewMaterialAlphaKeys.Num() == 1 &&
        FMath::IsNearlyEqual(Sections[0].PreviewMaterialAlphaKeys[0], 128.0f / 255.0f, 0.001f));
    for (int32 Index = 0; Index < Sections[0].Positions.Num(); ++Index)
    {
        const FVector& Position = Sections[0].Positions[Index];
        TestEqual(TEXT("U runs right"), Sections[0].UV0[Index].X, Position.Y / 100.0 + 0.5, 0.001);
        TestEqual(TEXT("V runs down"), Sections[0].UV0[Index].Y, 0.5 - Position.Z / 50.0, 0.001);
    }
    Decal.Position = FVector(0, 200, 0);
    Build();
    TestEqual(TEXT("Half of it hangs over the edge"), Sections.Num() == 1 ? AreaOf(Sections[0]) : 0.0, 2500.0, 1.0);
    Decal.Position = FVector(-50, 0, 0);
    Build();
    TestEqual(TEXT("Out of reach it draws nothing"), Sections.Num(), 0);
    Decal.Position = FVector::ZeroVector;
    Decal.Orientation.Forward = FVector(-1, 0, 0);
    Build();
    TestEqual(TEXT("The back of a wall takes no picture"), Sections.Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionSandbagShapeTest, "UnrealRed.Graphics.SandbagShape",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSandbagShapeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    using namespace RedFactionGoreTests;
    TArray<FRedFactionMeshSection> Bags;
    BuildRedFactionSandbagSections({MakeWall(TEXT("wall.tga"))}, Bags);
    TestEqual(TEXT("Other walls stay flat"), Bags.Num(), 0);
    BuildRedFactionSandbagSections({MakeWall(TEXT("snd_sandbag01.tga"))}, Bags);
    if (!TestEqual(TEXT("A sandbag wall gets bags"), Bags.Num(), 1)) return false;
    double Out = 0.0, In = 100.0;
    int32 Away = 0;
    for (int32 Index = 0; Index < Bags[0].Positions.Num(); ++Index)
    {
        Out = FMath::Max(Out, -Bags[0].Positions[Index].X);
        In = FMath::Min(In, -Bags[0].Positions[Index].X);
        Away += Bags[0].Normals[Index].X < 0.0;
    }
    TestTrue(TEXT("Bags bulge several centimetres"), Out > 6.0 && Out < 10.0);
    TestTrue(TEXT("Joints stay at the wall, never behind it"), In > 0.0 && In < 0.6);
    TestEqual(TEXT("Every normal faces the room"), Away, Bags[0].Normals.Num());
    TestTrue(TEXT("The bags cover the whole wall"), AreaOf(Bags[0]) >= 160000.0);

    FRedFactionSurfaceDetail Detail;
    TArray<uint8> Picture;
    for (int32 Index = 0; Index < 64 * 32; ++Index) Picture.Append({110, 150, 175, 255});
    TestTrue(TEXT("The cloth is made"), BuildRedFactionSandbagDetail(false, 64, 32, Picture, Detail));
    const int32 Texels = Detail.Size.X * Detail.Size.Y;
    if (!TestTrue(TEXT("The cloth is finer than the picture"), Texels > 64 * 32 && Detail.Color.Num() == Texels * 4 &&
        Detail.Normal.Num() == Texels * 4 && Detail.Properties.Num() == Texels * 4)) return false;
    double Rough = 0.0, Red = 0.0, Blue = 0.0;
    for (int32 Index = 0; Index < Texels; ++Index)
    {
        Rough += Detail.Properties[Index * 4 + 2] / 255.0;
        Red += Detail.Color[Index * 4 + 2];
        Blue += Detail.Color[Index * 4];
    }
    TestTrue(TEXT("Cloth never shines"), Rough / Texels > 0.85);
    TestTrue(TEXT("It keeps the warm colour of the picture"), Red > Blue * 1.2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLimbCutTest, "UnrealRed.Graphics.LimbCut",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLimbCutTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // A tube along X: bone 0 holds one end, bone 1 the other.
    FRedFactionMeshSection Tube;
    Tube.bSkinned = true;
    constexpr int32 Around = 8, Rings = 5;
    for (int32 Ring = 0; Ring < Rings; ++Ring)
        for (int32 Index = 0; Index < Around; ++Index)
        {
            const double Angle = UE_DOUBLE_TWO_PI * Index / Around;
            Tube.Positions.Add(FVector(Ring * 10.0, 5.0 * FMath::Cos(Angle), 5.0 * FMath::Sin(Angle)));
            Tube.Normals.Add(FVector(0, FMath::Cos(Angle), FMath::Sin(Angle)));
            Tube.UV0.Add(FVector2D(Ring, Index));
            if (Ring + 1 == Rings) continue;
            const int32 A = Ring * Around + Index, B = Ring * Around + (Index + 1) % Around;
            Tube.Indices.Append({A, B, A + Around, B, B + Around, A + Around});
        }
    const auto Read = [](const FRedFactionMeshSection& Section, const int32 Vertex, FVector& Position, FVector& Normal,
        FRedFactionSkinWeights& Weights)
    {
        Position = Section.Positions[Vertex];
        Normal = Section.Normals[Vertex];
        const double Limb = FMath::Clamp((Position.X - 8.0) / 20.0, 0.0, 1.0);
        Weights.Reset();
        if (Limb < 1.0) Weights.Emplace(0, 1.0 - Limb);
        if (Limb > 0.0) Weights.Emplace(1, Limb);
        return true;
    };
    TArray<FRedFactionMeshSection> Sections{Tube};
    const double Before = RedFactionGoreTests::AreaOf(Tube);
    TBitArray<> Limb(false, 2);
    Limb[1] = true;
    FRedFactionLimbCap Body, Part;
    if (!TestTrue(TEXT("The tube is cut"), CutRedFactionLimb(Sections, Limb, Read, Body, Part))) return false;
    TestEqual(TEXT("No skin is lost"), RedFactionGoreTests::AreaOf(Sections[0]), Before, 0.5);
    int32 Mixed = 0;
    for (int32 First = 0; First < Sections[0].Indices.Num(); First += 3)
        for (int32 Side = 1; Side < 3; ++Side)
            Mixed += Sections[0].BoneIndices[Sections[0].Indices[First]].R !=
                Sections[0].BoneIndices[Sections[0].Indices[First + Side]].R;
    TestEqual(TEXT("No triangle hangs between body and limb"), Mixed, 0);
    TestTrue(TEXT("Both ends are closed"), Body.Indices.Num() >= Around * 9 && Part.Indices.Num() == Body.Indices.Num());
    TestTrue(TEXT("The body end faces the limb"), Body.Normal.X > 0.9 && Part.Normal.X < -0.9);
    TestEqual(TEXT("The cut lies where the weights are even"), Body.Positions[1].X, 18.0, 0.6);
    TBitArray<> None(false, 2);
    TArray<FRedFactionMeshSection> Whole{Tube};
    TestFalse(TEXT("Bones without skin cut nothing"), CutRedFactionLimb(Whole, None, Read, Body, Part));
    TestEqual(TEXT("An uncut mesh is untouched"), Whole[0].Positions.Num(), Tube.Positions.Num());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLevelOverlayRetailTest, "UnrealRed.Integration.LevelOverlayRetail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLevelOverlayRetailTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l1s1.rfl"), Error, false)) { AddError(Error); return false; }
    ARedFactionImportedLevelActor* Level = Fixture.Level;
    Level->DispatchBeginPlay();
    const auto Look = [&](const ERedFactionGraphicsPipeline Pipeline)
    {
        Level->SetGraphicsPipeline(Pipeline);
        ++GFrameCounter;
        Fixture.World->Tick(LEVELTICK_All, 0.02f);
    };
    const auto Pictures = [&]() { return Level->LevelDecalMeshComponent ? Level->LevelDecalMeshComponent->GetNumSections() : 0; };
    int32 Blood = 0;
    for (const FRedFactionLevelDecal& Decal : Level->ImportedLevel.Decals) Blood += IsRedFactionBloodTextureName(Decal.TextureName);
    TestTrue(TEXT("The stock level has placed pictures, some of them blood"),
        Blood > 0 && Level->ImportedLevel.Decals.Num() > Blood);
    Look(ERedFactionGraphicsPipeline::Original);
    TestTrue(TEXT("Original shows the pictures"), Pictures() > 0);
    TestEqual(TEXT("Original has no wet blood"), Level->LevelBloodDecals.Num(), 0);
    Look(ERedFactionGraphicsPipeline::Unreal);
    TestTrue(TEXT("Unreal shows the pictures"), Pictures() > 0);
    TestTrue(TEXT("Unreal draws the placed blood wet"), Level->LevelBloodDecals.Num() > 0 && Level->LevelBloodDecals.Num() <= Blood);
    Look(ERedFactionGraphicsPipeline::Original);
    TestEqual(TEXT("Returning to Original removes the wet blood"), Level->LevelBloodDecals.Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionDismembermentTest, "UnrealRed.Graphics.Dismemberment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionDismembermentTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot, Error;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("Dismemberment requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }
    UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone(FName(*FString::Printf(TEXT("rf_gore_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    UWorld* World = GameInstance->GetWorld();
    ON_SCOPE_EXIT
    {
        GameInstance->Shutdown();
        GEngine->ShutdownWorldNetDriver(World);
        World->DestroyWorld(true);
        World->SetPhysicsScene(nullptr);
        GEngine->DestroyWorldContext(World);
    };
    URedFactionGraphicsPipelineSubsystem* Graphics = GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    if (!GameInstance->GetSubsystem<URedFactionInstallSubsystem>()->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error);
        return false;
    }
    const bool bEnabledBefore = URedFactionGraphicsPipelineSubsystem::IsDismembermentEnabled();
    ON_SCOPE_EXIT { Graphics->SetDismembermentEnabled(bEnabledBefore); };
    Graphics->SetDismembermentEnabled(true);
    Graphics->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    if (!RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, Error)) { AddError(Error); return false; }
    URedFactionBloodSubsystem* Blood = World->GetSubsystem<URedFactionBloodSubsystem>();
    if (!TestNotNull(TEXT("The world has a blood system"), Blood)) return false;

    const auto Kill = [&](const ERedFactionGraphicsPipeline Pipeline, const float Damage, const bool bBlast,
        const TCHAR* Weapon = TEXT("sniper rifle"), const double Height = 88.0)
        -> ARedFactionBrowserCharacter*
    {
        Graphics->SetGraphicsPipeline(Pipeline);
        Blood->Clear();
        ++GFrameCounter;
        World->Tick(LEVELTICK_All, 0.1f);
        ARedFactionBrowserCharacter* Victim = World->SpawnActor<ARedFactionBrowserCharacter>();
        if (!Victim || !Victim->RefreshRedFactionVisual(true)) { AddError(TEXT("The victim did not load.")); return nullptr; }
        TestTrue(TEXT("The miner is made of flesh"), Victim->CharacterMetadata.bFleshEntityClass);
        Victim->CurrentArmor = 0.0f;
        Victim->CurrentLife = FMath::Min(Victim->CurrentLife, Damage * 0.5f);
        const FVector Head = Victim->GetActorLocation() + FVector(0.0, 0.0, Height);
        Victim->ApplyDecodedWeaponDamage(Damage, bBlast ? TEXT("explosive") : TEXT("bullet"), Victim, bBlast
            ? FRedFactionDecodedDamageContext::RadialExplosion(Victim->GetActorLocation() + FVector(-80.0, 0.0, -40.0))
            : FRedFactionDecodedDamageContext::DirectImpact(Head, Weapon, FVector(1.0, 0.0, 0.0)), Error);
        ARedFactionBrowserCharacter* Corpse = Victim->RetainedDeathCorpseActor.Get();
        // The Original look keeps the body on the character itself.
        if (Pipeline == ERedFactionGraphicsPipeline::Original && !Corpse) return Victim;
        if (!Corpse || !Corpse->RefreshRedFactionVisual(true)) { AddError(TEXT("The body did not appear. ") + Error); return nullptr; }
        Corpse->ApplyMultiplayerCorpsePresentationSnapshot();
        Corpse->RefreshUnrealRagdollPresentation(Pipeline);
        return Corpse;
    };
    const auto BrokenJoints = [](const ARedFactionBrowserCharacter* Corpse)
    {
        int32 Count = 0;
        for (const UPhysicsConstraintComponent* Joint : Corpse->UnrealRagdollConstraints) Count += Joint == nullptr;
        return Count;
    };

    ARedFactionBrowserCharacter* Corpse = Kill(ERedFactionGraphicsPipeline::Unreal, 40.0f, false, TEXT("12mm handgun"));
    if (!Corpse) return false;
    TestEqual(TEXT("A pistol shot takes nothing off"), Corpse->UnrealRagdollSeveredBodies.Num(), 0);
    TestTrue(TEXT("But it bleeds"), Blood->GetDropCount() > 0);
    const int32 WholeJoints = BrokenJoints(Corpse);
    TestTrue(TEXT("The body shows the hole"), Corpse->UnrealWounds.Num() >= 1 && Corpse->UnrealWoundComponent &&
        Corpse->UnrealWoundComponent->GetNumSections() == Corpse->UnrealWounds.Num());
    for (int32 Shot = 0; Shot < 30; ++Shot)
    {
        ++GFrameCounter;
        Corpse->AddUnrealWounds(Corpse->UnrealRagdollBodies[0]->GetComponentLocation(), FVector::ForwardVector, 40.0f, false);
    }
    TestEqual(TEXT("Holes have a limit"), Corpse->UnrealWounds.Num(), ARedFactionBrowserCharacter::MaximumUnrealWounds);
    const double WoundStart = FPlatformTime::Seconds();
    for (int32 Shot = 0; Shot < 20; ++Shot)
    {
        ++GFrameCounter;
        Corpse->AddUnrealWounds(Corpse->UnrealRagdollBodies[0]->GetComponentLocation(), FVector::ForwardVector, 20.0f, false);
    }
    AddInfo(FString::Printf(TEXT("A wound takes %.2f ms."), (FPlatformTime::Seconds() - WoundStart) * 50.0));
    Corpse->RefreshUnrealRagdollPresentation(ERedFactionGraphicsPipeline::Original);
    TestEqual(TEXT("The Original look has no wounds"), Corpse->UnrealWounds.Num(), 0);

    Corpse = Kill(ERedFactionGraphicsPipeline::Unreal, 250.0f, false);
    if (!Corpse) return false;
    if (TestEqual(TEXT("A sniper shot takes one part off"), Corpse->UnrealRagdollSeveredBodies.Num(), 1))
    {
        TestTrue(TEXT("It is the head that was struck"),
            Corpse->UnrealRagdollRig->Bodies[Corpse->UnrealRagdollSeveredBodies[0]].Part == ERedFactionRagdollPart::Head);
        TestEqual(TEXT("Its joint is gone"), BrokenJoints(Corpse), WholeJoints + 1);
        // A skull that flies to pieces leaves only the neck.
        const int32 Ends = 2 - Corpse->UnrealRagdollBurstBodies.Num();
        TestEqual(TEXT("Every end that is left is closed"), Corpse->UnrealRagdollCaps.Num(), Ends);
        TestTrue(TEXT("The closed ends are drawn"), Corpse->UnrealRagdollCapComponent &&
            Corpse->UnrealRagdollCapComponent->GetNumSections() == Ends);
    }
    // Fall for a while: physics must stay sound without the joint.
    for (int32 Frame = 0; Frame < 60; ++Frame)
    {
        ++GFrameCounter;
        World->Tick(LEVELTICK_All, 1.0f / 60.0f);
    }
    for (const UCapsuleComponent* Part : Corpse->UnrealRagdollBodies)
        TestTrue(TEXT("Every part keeps a valid place"), !Part || !Part->GetComponentLocation().ContainsNaN());

    Corpse = Kill(ERedFactionGraphicsPipeline::Unreal, 400.0f, true);
    if (!Corpse) return false;
    TestTrue(TEXT("A rocket takes several parts off"), Corpse->UnrealRagdollSeveredBodies.Num() >= 2);
    const int32 CutVertices = Corpse->UnrealRagdollCaps.Num();
    TestTrue(TEXT("Every cut has two ends, unless the limb flew to pieces"),
        CutVertices == Corpse->UnrealRagdollSeveredBodies.Num() * 2 - Corpse->UnrealRagdollBurstBodies.Num());
    for (const int32 Lost : Corpse->UnrealRagdollBurstBodies)
        TestTrue(TEXT("What flew to pieces is no longer there to touch"), !Corpse->UnrealRagdollBodies[Lost]->IsSimulatingPhysics() &&
            Corpse->UnrealRagdollBodies[Lost]->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    for (const FRedFactionLimbCap& Cap : Corpse->UnrealRagdollCaps)
        for (const FRedFactionSkinWeights& Weights : Cap.Weights)
        {
            // No end of a cut may stretch across another cut.
            bool bOneSide = true;
            for (const int32 Severed : Corpse->UnrealRagdollSeveredBodies)
            {
                int32 Below = 0;
                for (const TPair<int32, double>& Weight : Weights)
                {
                    int32 Body = Corpse->UnrealRagdollRig->BodyOfBone[Weight.Key];
                    while (Body != INDEX_NONE && Body != Severed) Body = Corpse->UnrealRagdollRig->Bodies[Body].ParentBody;
                    Below += Body == Severed;
                }
                bOneSide &= Below == 0 || Below == Weights.Num();
            }
            if (!bOneSide) { AddError(TEXT("The end of a cut follows two parts that came apart.")); break; }
        }
    Graphics->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Corpse->RefreshUnrealRagdollPresentation(ERedFactionGraphicsPipeline::Original);
    TestEqual(TEXT("The Original look shows the body whole"), Corpse->UnrealRagdollSeveredBodies.Num() + Corpse->UnrealRagdollCaps.Num(), 0);

    Corpse = Kill(ERedFactionGraphicsPipeline::Unreal, 35.0f, false, TEXT("Shotgun"), 45.0);
    if (!Corpse) return false;
    TestTrue(TEXT("A single shotgun pellet up close tears limbs off, even from the chest"),
        Corpse->UnrealRagdollSeveredBodies.Num() >= 2);
    TestTrue(TEXT("Scraps fly"), Blood->GetChunkCount() > 0);

    Corpse = Kill(ERedFactionGraphicsPipeline::Unreal, 25.0f, false, TEXT("12mm handgun"), 88.0);
    if (!Corpse) return false;
    const FVector Skull = Corpse->UnrealRagdollBodies[Corpse->UnrealRagdollRig->Bodies.IndexOfByPredicate(
        [](const FRedFactionRagdollBody& Part) { return Part.Part == ERedFactionRagdollPart::Head; })]->GetComponentLocation();
    Corpse->ShoveUnrealCorpse(25.0f, TEXT("bullet"), Corpse, FRedFactionDecodedDamageContext::DirectImpact(Skull, TEXT("12mm handgun"), FVector::ForwardVector));
    TestEqual(TEXT("One more pistol shot does not cut a dead body"), Corpse->UnrealRagdollSeveredBodies.Num(), 0);
    Corpse->ShoveUnrealCorpse(150.0f, TEXT("bullet"), Corpse, FRedFactionDecodedDamageContext::DirectImpact(Skull, TEXT("Sniper Rifle"), FVector::ForwardVector));
    TestEqual(TEXT("A sniper shot does"), Corpse->UnrealRagdollSeveredBodies.Num(), 1);
    const uint8 Cut = Corpse->MultiplayerCorpsePresentationSnapshot.RagdollImpulseSeverCount;
    Corpse->ShoveUnrealCorpse(20.0f, TEXT("bullet"), Corpse, FRedFactionDecodedDamageContext::DirectImpact(Skull, TEXT("12mm handgun"), FVector::ForwardVector));
    TestTrue(TEXT("A harmless hit right behind does not hide the cut from other players"),
        Cut != 0 && Corpse->MultiplayerCorpsePresentationSnapshot.RagdollImpulseSeverCount == Cut);

    Graphics->SetDismembermentEnabled(false);
    Corpse = Kill(ERedFactionGraphicsPipeline::Unreal, 400.0f, true);
    if (!Corpse) return false;
    TestEqual(TEXT("Switched off, nothing comes off"), Corpse->UnrealRagdollSeveredBodies.Num(), 0);
    Graphics->SetDismembermentEnabled(true);
    Corpse = Kill(ERedFactionGraphicsPipeline::Original, 400.0f, true);
    if (!Corpse) return false;
    TestEqual(TEXT("The Original look never cuts"), Corpse->UnrealRagdollSeveredBodies.Num(), 0);
    TestEqual(TEXT("The Original look has no new blood"), Blood->GetDropCount() + Blood->GetStainCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionSeverPowerTest, "UnrealRed.Graphics.SeverPower",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSeverPowerTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // Limbs per deadly hit, averaged over even luck.
    const auto Mean = [](const TCHAR* Weapon, const TCHAR* Type, const float Damage, const bool bBlast, const float Meters)
    {
        const FRedFactionSeverPower Power = GetRedFactionSeverPower(Weapon, Type, Damage, bBlast);
        int32 Sum = 0;
        for (int32 Roll = 0; Roll < 100; ++Roll) Sum += CountRedFactionSeveredLimbs(Power, Meters * 100.0f, (Roll + 0.5f) / 100.0f);
        return Sum / 100.0f;
    };
    const TCHAR* Bullet = TEXT("bullet");
    const float Shotgun = Mean(TEXT("Shotgun"), Bullet, 35.0f, false, 3.0f);
    TestTrue(TEXT("A shotgun up close takes two or three limbs"), Shotgun > 2.0f && Shotgun < 3.0f);
    TestTrue(TEXT("Never none up close"), CountRedFactionSeveredLimbs(GetRedFactionSeverPower(TEXT("Shotgun"), Bullet, 35.0f, false), 300.0f, 0.0f) >= 2);
    const float Middle = Mean(TEXT("Shotgun"), Bullet, 35.0f, false, 12.0f);
    TestTrue(TEXT("Fewer across a room"), Middle < Shotgun && Middle > 0.8f);
    TestTrue(TEXT("Hardly any far away"), Mean(TEXT("Shotgun"), Bullet, 35.0f, false, 30.0f) < 0.2f);
    TestEqual(TEXT("A pistol only makes holes"), Mean(TEXT("12mm handgun"), Bullet, 25.0f, false, 1.0f), 0.0f);
    TestEqual(TEXT("A riot stick breaks but does not cut"), Mean(TEXT("Riot Stick"), TEXT("bash"), 120.0f, false, 1.0f), 0.0f);
    TestEqual(TEXT("Fire does not cut"), Mean(TEXT("Flamethrower"), TEXT("fire"), 60.0f, false, 1.0f), 0.0f);
    const float Pistol = Mean(TEXT("Machine Pistol"), Bullet, 30.0f, false, 5.0f);
    const float Rifle = Mean(TEXT("Assault Rifle"), Bullet, 40.0f, false, 5.0f);
    const float Scoped = Mean(TEXT("scope_assault_rifle"), Bullet, 60.0f, false, 5.0f);
    const float Heavy = Mean(TEXT("heavy_machine_gun"), Bullet, 45.0f, false, 5.0f);
    const float Rail = Mean(TEXT("rail_gun"), TEXT("armor piercing bullet"), 587.0f, false, 50.0f);
    TestTrue(TEXT("Heavier rounds cut more"), 0.0f < Pistol && Pistol < Rifle && Rifle < Scoped && Scoped < Heavy && Heavy < Rail);
    TestEqual(TEXT("A sniper round always cuts what it strikes"), Mean(TEXT("Sniper Rifle"), Bullet, 150.0f, false, 80.0f), 1.0f);
    const float Grenade = Mean(TEXT("Grenade"), TEXT("explosive"), 250.0f, true, 0.0f);
    const float Rocket = Mean(TEXT("Rocket Launcher"), TEXT("explosive"), 275.0f, true, 0.0f);
    const float Charge = Mean(TEXT("Remote Charge"), TEXT("explosive"), 350.0f, true, 0.0f);
    TestTrue(TEXT("Explosives cut most"), Rail < Grenade && Grenade < Rocket && Rocket < Charge);
    TestTrue(TEXT("Their edge cuts less"), Mean(TEXT("Rocket Launcher"), TEXT("explosive"), 90.0f, true, 0.0f) < Rocket * 0.6f);
    TestEqual(TEXT("A fall or a bump never cuts"), Mean(TEXT(""), TEXT("bash"), 200.0f, false, 0.0f), 0.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionBloodStainTest, "UnrealRed.Graphics.BloodStains",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionBloodStainTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    for (int32 Shape = 0; Shape < static_cast<int32>(ERedFactionBloodShape::Count); ++Shape)
    {
        TArray<float> Depth;
        TestTrue(TEXT("Every shape is made"), BuildRedFactionBloodShape(static_cast<ERedFactionBloodShape>(Shape), 1, 128, Depth));
        float Border = 0.0f, Deepest = 0.0f;
        for (int32 Index = 0; Index < Depth.Num(); ++Index)
        {
            const int32 X = Index % 128, Y = Index / 128;
            Deepest = FMath::Max(Deepest, Depth[Index]);
            if (X == 0 || Y == 0 || X == 127 || Y == 127) Border = FMath::Max(Border, Depth[Index]);
        }
        TestTrue(TEXT("It holds blood"), Deepest > 0.5f);
        TestTrue(TEXT("It never touches its border"), Border < 0.05f);
    }

    UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone(FName(*FString::Printf(TEXT("rf_blood_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    UWorld* World = GameInstance->GetWorld();
    ON_SCOPE_EXIT
    {
        GameInstance->Shutdown();
        GEngine->ShutdownWorldNetDriver(World);
        World->DestroyWorld(true);
        World->SetPhysicsScene(nullptr);
        GEngine->DestroyWorldContext(World);
    };
    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>()->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    const auto AddBox = [&](const FVector& Location, const FVector& Scale)
    {
        AStaticMeshActor* Box = World->SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator);
        Box->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        Box->GetStaticMeshComponent()->SetStaticMesh(Cube);
        Box->SetActorScale3D(Scale);
    };
    AddBox(FVector(0, 0, -50), FVector(20, 20, 1));
    AddBox(FVector(250, 0, 150), FVector(1, 20, 4));
    URedFactionBloodSubsystem* Blood = URedFactionBloodSubsystem::Find(World);
    if (!TestNotNull(TEXT("The Unreal look has blood"), Blood)) return false;
    Blood->Hit(FVector(0, 0, 120), FVector(1, 0, 0), 80.0f, false, nullptr);
    TestTrue(TEXT("The wall behind is painted at once"), Blood->GetStainCount() >= 1);
    TestTrue(TEXT("Drops fly"), Blood->GetDropCount() > 5);
    const auto Run = [&](const int32 Frames)
    {
        for (int32 Frame = 0; Frame < Frames; ++Frame) { ++GFrameCounter; World->Tick(LEVELTICK_All, 0.03f); }
    };
    Run(120);
    TestEqual(TEXT("All drops land"), Blood->GetDropCount(), 0);
    TestTrue(TEXT("Some leave stains"), Blood->GetStainCount() > 2);
    TestTrue(TEXT("A puddle needs a floor"), Blood->AddPool(FVector(0, 0, 30), 40.0f, nullptr) &&
        !Blood->AddPool(FVector(0, 0, 900), 40.0f, nullptr));
    // Boots carry blood out of a puddle, less with every step.
    AActor* Walker = World->SpawnActor<AActor>();
    Blood->Step(Walker, FVector(-300, 0, 0), FVector::ForwardVector, true);
    TestEqual(TEXT("Clean soles leave nothing"), Blood->GetPrintCount(), 0);
    Blood->Step(Walker, FVector(0, 0, 0), FVector::ForwardVector, true);
    for (int32 Foot = 1; Foot <= 20; ++Foot) Blood->Step(Walker, FVector(-120.0 - Foot * 30.0, 0, 0), FVector::ForwardVector, Foot % 2 == 0);
    TestTrue(TEXT("Bloody soles print a few steps and are clean again"), Blood->GetPrintCount() >= 6 && Blood->GetPrintCount() <= 12);
    // Trigger zones are invisible, and nothing sticks to them.
    AActor* Zone = World->SpawnActor<AActor>();
    UBoxComponent* Box = NewObject<UBoxComponent>(Zone);
    Zone->SetRootComponent(Box);
    Box->SetBoxExtent(FVector(200, 200, 30));
    Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Box->SetCollisionObjectType(ECC_WorldDynamic);
    Box->SetCollisionResponseToAllChannels(ECR_Overlap);
    Box->RegisterComponent();
    Zone->SetActorLocation(FVector(-600, 600, 60));
    FHitResult Landed;
    TestTrue(TEXT("Blood falls through a trigger zone to the floor"),
        Blood->Trace(FVector(-600, 600, 130), FVector(-600, 600, -40), nullptr, Landed) && FMath::Abs(Landed.ImpactPoint.Z) < 1.0);
    // The picture's down points down a wall, or runs would run sideways.
    Blood->Clear();
    FHitResult Wall;
    if (TestTrue(TEXT("There is a wall"), Blood->Trace(FVector(0, 0, 120), FVector(300, 0, 120), nullptr, Wall)))
    {
        Blood->AddStain(ERedFactionBloodShape::Drip, Wall, FVector::CrossProduct(Wall.ImpactNormal, FVector::UpVector), FVector2D(60, 60));
        TestTrue(TEXT("Blood runs down a wall"), Blood->Stains.Num() == 1 && Blood->Stains[0]->GetRightVector().Z < -0.99);
    }
    for (int32 Shot = 0; Shot < 150; ++Shot) Blood->Hit(FVector(0, 0, 120), FVector(1, 0, 0), 80.0f, false, nullptr);
    TestTrue(TEXT("Stains and drops stay within their limits"),
        Blood->GetStainCount() <= URedFactionBloodSubsystem::MaximumStains && Blood->GetDropCount() <= URedFactionBloodSubsystem::MaximumDrops);
    Blood->ClearInside({FVector(200, 0, 120)}, 150.0f);
    const int32 Left = Blood->GetStainCount();
    TestTrue(TEXT("A hole in the wall takes its stains"), Left < URedFactionBloodSubsystem::MaximumStains);
    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>()->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Run(1);
    TestEqual(TEXT("The Original look clears it"), Blood->GetStainCount() + Blood->GetDropCount(), 0);
    return true;
}
#endif
