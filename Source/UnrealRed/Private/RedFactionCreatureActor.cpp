#include "RedFactionCreatureActor.h"

#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionTableText.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "Sound/SoundWaveProcedural.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionCreature, Log, All);

namespace RedFactionCreaturePrivate
{
    // Placements face +X, converted models face -Y.
    const FQuat ModelTurn = FRotator(0.0, 90.0, 0.0).Quaternion();
    constexpr double SightDistance = 6000.0;
    constexpr float BlendTime = 0.18f;
    constexpr float NearViewer = 3000.0f;

    float PlayerDistance(const AActor& Body)
    {
        const APawn* Pawn = UGameplayStatics::GetPlayerPawn(&Body, 0);
        return Pawn ? static_cast<float>(FVector::Dist(Pawn->GetActorLocation(), Body.GetActorLocation())) : 0.0f;
    }

    void Sections(const FRedFactionMeshAsset& Mesh, TArray<FRedFactionMeshSection>& Out)
    {
        for (const FRedFactionMeshSubmesh& Submesh : Mesh.Submeshes)
        {
            if (Submesh.Lods.IsEmpty()) continue;
            for (const FRedFactionMeshSection& Source : Submesh.Lods[0].Sections)
            {
                FRedFactionMeshSection& Section = Out.Add_GetRef(Source);
                if (Section.TextureName.IsEmpty() && Submesh.Materials.IsValidIndex(Section.MaterialIndex))
                    Section.TextureName = Submesh.Materials[Section.MaterialIndex].DiffuseMapName;
                Section.bOriginalNonWorldVertexLighting = !Section.bFullBright;
            }
        }
    }

    // The eyes are the only file of the oldest format: one square that turns
    // to the viewer.
    void EyeGlow(TArray<FRedFactionMeshSection>& Out)
    {
        FRedFactionMeshSection& Section = Out.AddDefaulted_GetRef();
        Section.TextureName = TEXT("reeper_eyes.tga");
        Section.bAdditive = Section.bTransparent = Section.bFullBright = true;
        Section.RenderFlags = 1;
        for (const FVector2D& Corner : {FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1)})
        {
            Section.Positions.Add(FVector((Corner.X - 0.5) * 16.4, 0.0, (0.5 - Corner.Y) * 16.4));
            Section.Normals.Add(FVector(0, -1, 0));
            Section.UV0.Add(Corner);
            Section.VertexColors.Add(FLinearColor::White);
        }
        Section.Indices = {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0};
    }

    // Object flag 0x1: a part looks at the viewer. 0x800: it turns about its long axis.
    bool FaceViewer(const FRedFactionMeshSection& Section, const FVector& Viewer, TArray<FVector>& OutPositions, TArray<FVector>& OutNormals)
    {
        if ((Section.RenderFlags & 0x801) == 0 || Section.Positions.Num() < 3 || Section.Normals.Num() != Section.Positions.Num()) return false;
        FVector Centre = FVector::ZeroVector, Normal = FVector::ZeroVector;
        for (const FVector& Position : Section.Positions) Centre += Position / Section.Positions.Num();
        for (const FVector& Row : Section.Normals) Normal += Row;
        if (!Normal.Normalize()) return false;
        FVector To = Viewer - Centre;
        if ((Section.RenderFlags & 0x800) != 0)
        {
            FVector Axis = FVector::ZeroVector;
            for (int32 Index = 1; Index < Section.Positions.Num(); ++Index)
            {
                // The sides of a square are shorter than its diagonal, those of a strip are not the shortest.
                const FVector Edge = Section.Positions[Index] - Section.Positions[Index - 1];
                if (Edge.SizeSquared() > Axis.SizeSquared()) Axis = Edge;
            }
            if (!Axis.Normalize()) return false;
            To = FVector::VectorPlaneProject(To, Axis);
            Normal = FVector::VectorPlaneProject(Normal, Axis).GetSafeNormal();
        }
        if (!To.Normalize() || Normal.IsZero()) return false;
        const FQuat Turn = FQuat::FindBetweenNormals(Normal, To);
        OutPositions.Reset();
        OutNormals.Init(To, Section.Positions.Num());
        for (const FVector& Position : Section.Positions) OutPositions.Add(Centre + Turn.RotateVector(Position - Centre));
        return true;
    }
}

const FRedFactionAnimationAsset* FRedFactionCreatureModel::FindAnimation(UObject* World, const FString& FileName)
{
    if (FileName.IsEmpty() || !bSkinned) return nullptr;
    const FString Key = FileName.ToLower();
    if (const TSharedPtr<FRedFactionAnimationAsset>* Known = Animations.Find(Key)) return Known->Get();
    TSharedPtr<FRedFactionAnimationAsset> Loaded = MakeShared<FRedFactionAnimationAsset>();
    FString Error;
    FRedFactionFaithfulAnimationPose Pose;
    if (!URedFactionImportLibrary::LoadVirtualAnimation(World, FileName, *Loaded, Error) ||
        !URedFactionImportLibrary::SampleFaithfulRfaPose(Bones, *Loaded, 0.0f, FRedFactionFaithfulAnimationPlaybackSettings(), Pose, Error))
    {
        UE_LOG(LogRedFactionCreature, Warning, TEXT("%s cannot play %s: %s"), *Class.ClassName, *FileName, *Error);
        Loaded.Reset();
    }
    return Animations.Add(Key, Loaded).Get();
}

ARedFactionCreatureActor::ARedFactionCreatureActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostPhysics;
}

bool ARedFactionCreatureActor::IsCreatureClass(const FString& ClassName)
{
    for (const TCHAR* Name : {TEXT("baby_reeper"), TEXT("reeper"), TEXT("bat"), TEXT("fish"), TEXT("Sea_Creature"), TEXT("Rock Snake"),
            TEXT("Big Snake"), TEXT("Grabber"), TEXT("Cutter"), TEXT("Meca Turret"), TEXT("Spike"), TEXT("Drone"), TEXT("Tankbot"),
            TEXT("admin_bot"), TEXT("miner4"), TEXT("Auto Turret"), TEXT("Transport"), TEXT("Transport_rockets")})
        if (ClassName.Equals(Name, ESearchCase::IgnoreCase)) return true;
    return false;
}

bool ARedFactionCreatureActor::ReadClass(const FString& EntityTable, const FString& ClassName, FRedFactionCreatureClass& Out)
{
    using namespace RedFactionTableText;
    TArray<FString> Lines;
    if (!FindEntry(EntityTable, ClassName, Lines)) return false;
    Out = FRedFactionCreatureClass();
    Out.ClassName = ClassName;
    Out.MeshFilename = Text(Lines, TEXT("$V3D Filename:"));
    Out.MaterialName = Text(Lines, TEXT("$Material:"));
    FString Value;
    const TArray<FString> Flags = Find(Lines, TEXT("$Flags:"), Value) ? Quoted(Value) : TArray<FString>();
    const TArray<FString> Flags2 = Find(Lines, TEXT("$Flags2:"), Value) ? Quoted(Value) : TArray<FString>();
    Out.bAmbient = Flags.Contains(TEXT("ambient"));
    Out.bCollides = !Flags.Contains(TEXT("no_collide"));
    Out.bFiresOutsideRange = Flags.Contains(TEXT("fire_outside_range"));
    Out.bCollidesWithPlayer = Flags2.Contains(TEXT("collide_player"));
    Out.Life = Number(Lines, TEXT("$Life:"), 100.0f);
    Out.Speed = Number(Lines, TEXT("$Max Vel:"), 0.0f) * 100.0f;
    Out.SlowSpeed = Out.Speed * Number(Lines, TEXT("+slow factor:"), 0.5f);
    Out.Acceleration = FMath::Max(Number(Lines, TEXT("$Acceleration:"), 5.0f), 1.0f) * 100.0f;
    Out.TurnDegreesPerSecond = FMath::Min(FMath::RadiansToDegrees(Number(Lines, TEXT("$Max Rot Vel:"), 0.0f)), 360.0f);
    Out.CollisionRadius = Number(Lines, TEXT("$Collision Radius:"), 0.5f) * 100.0f;
    Out.FieldOfView = Number(Lines, TEXT("$FOV:"), 180.0f);
    Out.PursuitSeconds = Number(Lines, TEXT("$Blind Pursuit Time:"), 5.0f);
    Out.PrimaryWeapon = Text(Lines, TEXT("$Default Primary:"));
    Out.SecondaryWeapon = Text(Lines, TEXT("$Default Secondary:"));
    Out.MeleeWeapon = Text(Lines, TEXT("$Default Melee:"));
    Out.PainSoundSet = Text(Lines, TEXT("$Low_Pain Sounds:"));
    Out.DeathSoundSet = Text(Lines, TEXT("$DeathSnd:"));
    Out.ExplodeAnimation = Text(Lines, TEXT("$Explode Anim:"));
    Out.ExplodeRadius = Number(Lines, TEXT("$Explode Anim Radius:"), 1.0f);
    Out.WarmupEffect = Text(Lines, TEXT("$Primary Warmup FX:"));
    const FString MoveMode = Text(Lines, TEXT("$Movemode:"));
    Out.Move = Out.Speed <= 0.0f ? ERedFactionCreatureMove::Fixed
        : MoveMode.Equals(TEXT("sub"), ESearchCase::IgnoreCase) || MoveMode.Equals(TEXT("swim"), ESearchCase::IgnoreCase) ? ERedFactionCreatureMove::Swim
        : Flags.Contains(TEXT("fly")) ? ERedFactionCreatureMove::Fly : ERedFactionCreatureMove::Walk;
    Out.bTurretHead = ClassName.Equals(TEXT("Auto Turret"), ESearchCase::IgnoreCase);
    if (Find(Lines, TEXT("$FlySnd:"), Value))
    {
        if (const TArray<FString> Words = Quoted(Value); !Words.IsEmpty()) Out.MoveSound = Words[0];
        TArray<FString> Numbers;
        Value.Mid(Value.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1).ParseIntoArrayWS(Numbers);
        if (Numbers.Num() > 0) Out.MoveSoundDistance = FCString::Atof(*Numbers[0]);
        if (Numbers.Num() > 1) Out.MoveSoundVolume = FCString::Atof(*Numbers[1]);
    }
    FString Weapon;
    bool bSphere = false;
    for (const FString& Line : Lines)
    {
        const TArray<FString> Words = Quoted(Line);
        const FString Tail = Line.Mid(Line.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1).TrimStartAndEnd();
        if (Line.StartsWith(TEXT("$Damage Type Factor:"), ESearchCase::IgnoreCase) && Words.Num() > 0)
            Out.DamageTypeFactors.Add(Words[0], FCString::Atof(*Tail));
        else if (Line.StartsWith(TEXT("$Thruster VFX"), ESearchCase::IgnoreCase) && Words.Num() > 0)
        {
            const int32 Index = FCString::Atoi(*Line.Mid(13).TrimStart()) - 1;
            if (Index < 0 || Index > 63) continue;
            Out.Thrusters.SetNum(FMath::Max(Out.Thrusters.Num(), Index + 1));
            Out.Thrusters[Index] = Words[0];
        }
        else if (Line.StartsWith(TEXT("+State:"), ESearchCase::IgnoreCase) && Words.Num() > 1) Out.States.Add(Words[0].ToLower(), Words[1]);
        else if (Line.StartsWith(TEXT("+Weapon Specific:"), ESearchCase::IgnoreCase) && Words.Num() > 0) Weapon = Words[0];
        else if (Line.StartsWith(TEXT("+Action:"), ESearchCase::IgnoreCase) && Words.Num() > 1)
        {
            FRedFactionCreatureAction Action{Words[1], Words.Num() > 2 ? Words[2] : FString()};
            if (Weapon.IsEmpty()) Out.Actions.Add(Words[0].ToLower(), MoveTemp(Action));
            else if (Words[0].Equals(TEXT("fire_stand"), ESearchCase::IgnoreCase)) Out.WeaponActions.Add(Weapon.ToLower(), MoveTemp(Action));
        }
        else if (Line.StartsWith(TEXT("$Skin:"), ESearchCase::IgnoreCase) && Words.Num() > 1)
        {
            FRedFactionClutterSkinDefinition& Skin = Out.Skins.AddDefaulted_GetRef();
            Skin.SkinName = Words[0];
            for (int32 Index = 1; Index < Words.Num(); ++Index) Skin.TextureFilenames.Add(Words[Index]);
        }
        if (Line.StartsWith(TEXT("$Collision Sphere:"), ESearchCase::IgnoreCase) && Words.Num() > 0)
        {
            Out.Spheres.Add({Words[0], FCString::Atof(*Tail), 0.0f});
            bSphere = true;
        }
        else if (bSphere && Line.StartsWith(TEXT("+radius:"), ESearchCase::IgnoreCase))
            Out.Spheres.Last().Radius = FCString::Atof(*Line.Mid(8).TrimStart()) * 100.0f;
        else bSphere = false;
    }
    return !Out.MeshFilename.IsEmpty();
}

ARedFactionImportedLevelActor* ARedFactionCreatureActor::GetLevel() const { return Cast<ARedFactionImportedLevelActor>(GetOwner()); }

ARedFactionBrowserCharacter* ARedFactionCreatureActor::GetListener() const
{
    return Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
}

FTransform ARedFactionCreatureActor::GetFrame() const
{
    return FTransform(GetActorQuat() * RedFactionCreaturePrivate::ModelTurn.Inverse(), GetActorLocation());
}

void ARedFactionCreatureActor::PlaceFrame(const FVector& Location, const FQuat& Rotation)
{
    const FRotator Facing = Rotation.Rotator();
    Home = Location;
    bSettled = false;
    if (Model->Class.Move == ERedFactionCreatureMove::Fixed)
    {
        Rest = Rotation;
        Yaw = Pitch = 0.0;
    }
    else
    {
        Rest = FQuat::Identity;
        Yaw = Facing.Yaw;
        Pitch = Model->Class.Move == ERedFactionCreatureMove::Walk ? 0.0 : Facing.Pitch;
    }
    HeadAim = Rotation.GetAxisX();
    Motion = Wanted = FVector::ZeroVector;
    Path.Reset();
    PathSeconds = 0.0f;
    SetActorLocationAndRotation(Location, Rest * FRotator(Pitch, Yaw, 0.0).Quaternion() * RedFactionCreaturePrivate::ModelTurn, false, nullptr,
        ETeleportType::TeleportPhysics);
}

FVector ARedFactionCreatureActor::GetMiddle() const
{
    if (Head) return Head->GetComponentLocation();
    return GetFrame().TransformPosition(ModelBox.GetCenter());
}

void ARedFactionCreatureActor::Configure(const TSharedRef<FRedFactionCreatureModel>& InModel, const FRedFactionVehicleWeapon& InPrimary,
    const FRedFactionVehicleWeapon& InSecondary, const FRedFactionVehicleWeapon& InMelee, const int32 InFriendliness, const int32 InMode,
    const float InFieldOfView)
{
    using namespace RedFactionCreaturePrivate;
    Model = InModel;
    Primary = InPrimary;
    Secondary = InSecondary;
    Melee = InMelee;
    // Nobody of the level runs out of ammunition.
    for (FRedFactionVehicleWeapon* Weapon : {&Primary, &Secondary, &Melee}) Weapon->Rounds = -1;
    Friendliness = InFriendliness;
    Mode = InMode;
    const FRedFactionCreatureClass& Class = Model->Class;
    FieldOfView = InFieldOfView > 0.0f ? InFieldOfView : Class.FieldOfView;
    LookSeconds = FMath::FRand() * 0.3f;
    PoseSeconds = FMath::FRand() * 0.1f;

    for (int32 Index = 0; Index < CollisionSphereComponents.Num(); ++Index)
    {
        USphereComponent* Sphere = CollisionSphereComponents[Index];
        if (!Sphere) continue;
        // It moves all the time; the paths of others must not be made anew for it.
        Sphere->SetCanEverAffectNavigation(false);
        const auto* Row = Class.Spheres.FindByPredicate([Sphere](const auto& Entry) { return Sphere->ComponentHasTag(FName(*Entry.Name)); });
        if (Row && Row->Radius > 0.0f) Sphere->SetSphereRadius(Row->Radius);
    }
    if (CollisionSphereComponents.IsEmpty() && Class.bCollides && !Class.bTurretHead)
    {
        auto* Sphere = NewObject<USphereComponent>(this, NAME_None, RF_Transient);
        Sphere->SetupAttachment(ProceduralMeshComponent);
        Sphere->SetSphereRadius(FMath::Max(Class.CollisionRadius, 12.0f));
        Sphere->SetGenerateOverlapEvents(false);
        Sphere->SetCanEverAffectNavigation(false);
        Sphere->RegisterComponent();
        CollisionSphereComponents.Add(Sphere);
        ConfigureCurrentCollision(true);
    }
    ProceduralMeshComponent->SetCanEverAffectNavigation(false);
    if (Class.ClassName.Equals(TEXT("Tankbot"), ESearchCase::IgnoreCase))
    {
        // The original lights a body evenly with the light of its room. This one
        // is dark and stands with its back to every lamp of its hall.
        Fill = NewObject<UPointLightComponent>(this, NAME_None, RF_Transient);
        Fill->SetMobility(EComponentMobility::Movable);
        Fill->SetIntensityUnits(ELightUnits::Candelas);
        Fill->SetIntensity(70.0f);
        Fill->SetAttenuationRadius(1500.0f);
        Fill->SetSourceRadius(80.0f);
        Fill->SetSpecularScale(0.2f);
        Fill->SetCastShadows(false);
        Fill->SetVolumetricScatteringIntensity(0.0f);
        Fill->SetLightingChannels(false, true, false);
        Fill->SetupAttachment(ProceduralMeshComponent);
        Fill->RegisterComponent();
        Fill->SetRelativeLocation(FVector(0.0, -600.0, 250.0));
        ProceduralMeshComponent->SetLightingChannels(true, true, false);
    }

    // The box of the way it stands, not of the way it was drawn.
    if (const FString* Stand = Class.States.Find(TEXT("stand")))
        if (const FRedFactionAnimationAsset* Clip = Model->FindAnimation(this, *Stand))
        {
            ShownClip = Clip;
            ShownAnimation = *Stand;
            Pose(0.0f);
        }
    if (!ModelBox.IsValid)
        for (const FRedFactionMeshSection& Section : GetDecodedVisualSections())
            for (const FVector& Position : Section.Positions) ModelBox += ModelTurn.RotateVector(Position);
    if (!ModelBox.IsValid) ModelBox = FBox(FVector(-50.0), FVector(50.0));
    Height = static_cast<float>(-ModelBox.Min.Z);
    BodyRadius = Class.Move == ERedFactionCreatureMove::Walk ? FMath::Clamp(Class.CollisionRadius * 0.6f, 20.0f, 110.0f)
        : FMath::Clamp(Class.CollisionRadius * 0.75f, 10.0f, 130.0f);

    FString Error;
    for (int32 Index = 0; Index < Class.Thrusters.Num(); ++Index)
    {
        if (Class.Thrusters[Index].IsEmpty()) continue;
        // This one is a file without a picture: a light only.
        const FString Key = Class.Thrusters[Index].ToLower().Replace(TEXT("flarelight.vfx"), TEXT("flare.vfx"));
        TArray<FRedFactionMeshSection>* Known = Model->Effects.Find(Key);
        if (!Known)
        {
            Known = &Model->Effects.Add(Key);
            if (Key == TEXT("reeper_eyes.vfx")) EyeGlow(*Known);
            else if (!URedFactionImportLibrary::LoadVirtualVfxModelSections(this, Key, *Known, Error))
                UE_LOG(LogRedFactionCreature, Warning, TEXT("%s: no %s: %s"), *Class.ClassName, *Class.Thrusters[Index], *Error);
        }
        for (FRedFactionMeshSection& Section : *Known) Section.bFullBright = true;
        if (Known->IsEmpty()) continue;
        auto* Mesh = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetupAttachment(ProceduralMeshComponent);
        Mesh->RegisterComponent();
        if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(this, Mesh, *Known, false, Error)) { Mesh->DestroyComponent(); continue; }
        Mesh->SetCullDistance(6000.0f);
        Mesh->SetCastShadow(false);
        ThrusterMeshes.Add(Mesh);
        ThrusterSections.Add(*Known);
        ThrusterPoints.Add(FString::Printf(TEXT("thruster_%d"), Index + 1));
    }
    if (Class.bTurretHead && !Model->Head.Submeshes.IsEmpty())
    {
        Sections(Model->Head, HeadSections);
        for (const FRedFactionMeshSubmesh& Submesh : Model->Head.Submeshes)
            if (!Submesh.Lods.IsEmpty())
                for (const FRedFactionMeshPropPoint& Point : Submesh.Lods[0].PropPoints)
                    if (Point.Name.StartsWith(TEXT("primary"), ESearchCase::IgnoreCase)) HeadMuzzles.Add(Point.Position);
        Head = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        Head->SetupAttachment(ProceduralMeshComponent);
        Head->SetCanEverAffectNavigation(false);
        Head->RegisterComponent();
        if (URedFactionImportLibrary::BuildProceduralMeshFromSections(this, Head, HeadSections, true, Error))
        {
            Head->SetCollisionObjectType(ECC_WorldDynamic);
            Head->SetCollisionResponseToAllChannels(ECR_Ignore);
            Head->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
            Head->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
            Head->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        }
        else
        {
            UE_LOG(LogRedFactionCreature, Warning, TEXT("The turret has no head: %s"), *Error);
            Head->DestroyComponent();
            Head = nullptr;
        }
    }
    ShowThrusters();
}

// ---- What events do to it ---------------------------------------------------

void ARedFactionCreatureActor::SetFriendliness(const int32 Code)
{
    Friendliness = Code;
    if (Code != 0) CalmDown();
}

void ARedFactionCreatureActor::SetMode(const int32 NewMode)
{
    Mode = NewMode;
    Order = FRedFactionMissionOrder();
    if (Mode == 0) CalmDown();
}

void ARedFactionCreatureActor::GiveOrder(FRedFactionMissionOrder&& NewOrder)
{
    if (IsClutterDestroyed()) return;
    Order = MoveTemp(NewOrder);
    Path.Reset();
    PathSeconds = 0.0f;
    if (Order.Points.IsValidIndex(0)) Order.PointIndex = FMath::Clamp(Order.PointIndex, 0, Order.Points.Num() - 1);
}

bool ARedFactionCreatureActor::PlayMissionAnimation(const FString& Token, const bool bHold, const FString& FileName, const bool bAction)
{
    if (IsClutterDestroyed()) return false;
    const FRedFactionCreatureClass& Class = Model->Class;
    if (!FileName.IsEmpty())
    {
        if (!Model->FindAnimation(this, FileName)) return false;
        if (bAction) PlayAction({FileName, FString()}, bHold);
        else CustomState = FileName;
        return true;
    }
    if (const FRedFactionCreatureAction* Action = Class.Actions.Find(Token.ToLower())) { PlayAction(*Action, bHold); return true; }
    if (const FString* State = Class.States.Find(Token.ToLower())) { CustomState = *State; return true; }
    return false;
}

void ARedFactionCreatureActor::FireMissionShot(const bool bSecondary)
{
    if (IsClutterDestroyed() || IsMissionInactive()) return;
    if (!Target.IsValid()) Target = GetListener();
    BeginAttack(bSecondary && Secondary.bValid ? 1 : 0);
}

void ARedFactionCreatureActor::LieDead()
{
    bCombatDestroyed = true;
    CurrentClutterLife = 0.0f;
    SetCanBeDamaged(false);
    ConfigureCurrentCollision(false);
    bDead = true;
    if (const FRedFactionCreatureAction* Death = Model->Class.Actions.Find(TEXT("death_generic")))
    {
        PlayAction(*Death, true, true);
        ActionTime = ActionClip ? ActionClip->DurationSeconds : 0.0f;
    }
}

// ---- Wounds -----------------------------------------------------------------

float ARedFactionCreatureActor::GetHitFactor(const FString& DamageTypeName, const FVector& WorldPoint) const
{
    if (!Model.IsValid() || DamageTypeName.Equals(TEXT("explosive"), ESearchCase::IgnoreCase)) return 1.0f;
    const USphereComponent* Nearest = nullptr;
    double Best = 40.0;
    for (const USphereComponent* Sphere : CollisionSphereComponents)
    {
        if (!Sphere) continue;
        const double Distance = FMath::Abs(FVector::Dist(Sphere->GetComponentLocation(), WorldPoint) - Sphere->GetScaledSphereRadius());
        if (Distance < Best) { Best = Distance; Nearest = Sphere; }
    }
    if (!Nearest) return 1.0f;
    const auto* Row = Model->Class.Spheres.FindByPredicate([Nearest](const auto& Entry) { return Nearest->ComponentHasTag(FName(*Entry.Name)); });
    return Row ? FMath::Max(Row->Factor, 0.0f) : 1.0f;
}

void ARedFactionCreatureActor::HandleHurt(const float Damage, AActor* DamageSource)
{
    if (!Model.IsValid() || CurrentClutterLife <= 0.0f || Mode == 0) return;
    const FRedFactionCreatureClass& Class = Model->Class;
    if (Damage > 1.0f && PainSeconds <= 0.0f)
    {
        PainSeconds = 0.7f;
        PlaySound(Class.PainSoundSet);
    }
    if (Damage > 5.0f && FlinchSeconds <= 0.0f && AttackSeconds <= 0.0f && !ActionClip)
    {
        FlinchSeconds = FMath::FRandRange(1.0f, 2.0f);
        const FRedFactionCreatureAction* Flinch = bAlert ? Class.Actions.Find(TEXT("flinch_attack_stand")) : nullptr;
        if (!Flinch) Flinch = Class.Actions.Find(TEXT("flinch_stand"));
        if (!Flinch) Flinch = Class.Actions.Find(TEXT("flinch_chest"));
        if (Flinch) PlayAction(*Flinch);
    }
    if (Class.bAmbient)
    {
        FrightSeconds = 4.0f;
        RoamSeconds = 0.0f;
        return;
    }
    auto* Culprit = Cast<ARedFactionBrowserCharacter>(DamageSource);
    if (!Culprit || (!Primary.bValid && !Melee.bValid)) return;
    // What only lies there bites when it is hurt.
    if (Friendliness == 1 && Culprit->IsPlayerControlled()) Friendliness = 0;
    if (Friendliness == 0) BecomeAlert(Culprit);
}

// ---- Senses -----------------------------------------------------------------

bool ARedFactionCreatureActor::Sees(const AActor& Other, const bool bAnyDirection) const
{
    using namespace RedFactionCreaturePrivate;
    // An automatic turret looks out of its housing, which hangs from the ceiling.
    const FVector Eye = Head ? GetFrame().TransformPosition(FVector(0.0, 0.0, ModelBox.Min.Z - 8.0)) : GetMiddle();
    const FVector To = Other.GetActorLocation() - Eye;
    if (To.SizeSquared() > FMath::Square(SightDistance)) return false;
    if (!bAnyDirection && FieldOfView < 359.0f && To.SizeSquared() > FMath::Square(150.0) &&
        FVector::DotProduct(GetFrame().GetUnitAxis(EAxis::X), To.GetSafeNormal()) < FMath::Cos(FMath::DegreesToRadians(FieldOfView * 0.5f)))
        return false;
    FCollisionQueryParams Params(TEXT("RedFactionCreatureSight"), true, this);
    Params.AddIgnoredActor(&Other);
    if (const auto* Rider = Cast<ARedFactionBrowserCharacter>(&Other))
        if (const AActor* Vehicle = Rider->GetVehicle()) Params.AddIgnoredActor(Vehicle);
    // Whoever can look over an edge can be seen behind it.
    const APawn* Person = Cast<APawn>(&Other);
    return !GetWorld()->LineTraceTestByChannel(Eye, Person ? Person->GetPawnViewLocation() : Other.GetActorLocation(), ECC_Visibility, Params);
}

void ARedFactionCreatureActor::BecomeAlert(AActor* NewTarget)
{
    Target = NewTarget;
    UnseenSeconds = 0.0f;
    if (NewTarget) LastSeen = NewTarget->GetActorLocation();
    if (bAlert) return;
    bAlert = true;
    AlertSeconds = 0.0f;
    if (const FRedFactionCreatureAction* Ready = Model->Class.Actions.Find(TEXT("idle_to_ready"))) PlayAction(*Ready);
}

void ARedFactionCreatureActor::CalmDown()
{
    Target.Reset();
    bSeesTarget = false;
    Shots.Reset();
    if (!bAlert) return;
    bAlert = false;
    if (const FRedFactionCreatureAction* Rest2 = Model->Class.Actions.Find(TEXT("ready_to_idle")); Rest2 && !IsClutterDestroyed()) PlayAction(*Rest2);
}

void ARedFactionCreatureActor::Look(const float DeltaSeconds)
{
    if (Friendliness != 0 || (!Primary.bValid && !Melee.bValid)) return;
    AlertSeconds += DeltaSeconds;
    if ((LookSeconds -= DeltaSeconds) > 0.0f) return;
    LookSeconds = bAlert ? 0.2f : 0.35f;
    const auto Alive = [](const AActor* Actor)
    {
        const auto* Person = Cast<ARedFactionBrowserCharacter>(Actor);
        return IsValid(Person) && !Person->IsCombatDead() && !Person->IsMissionInactive();
    };
    if (Target.IsValid() && !Alive(Target.Get())) { CalmDown(); return; }
    if (AActor* Known = Target.Get())
    {
        bSeesTarget = Sees(*Known, true);
        if (bSeesTarget)
        {
            LastSeen = Known->GetActorLocation();
            UnseenSeconds = 0.0f;
            return;
        }
        UnseenSeconds += LookSeconds;
        if (UnseenSeconds > Model->Class.PursuitSeconds) CalmDown();
    }
    ARedFactionBrowserCharacter* Player = GetListener();
    if (Alive(Player) && Player != Target.Get() && Sees(*Player, bAlert)) { bSeesTarget = true; BecomeAlert(Player); return; }
    if (Target.IsValid()) return;
    // The player's friends are its enemies too.
    for (TActorIterator<ARedFactionBrowserCharacter> It(GetWorld()); It; ++It)
    {
        if (*It == Player || !Alive(*It) || It->GetOriginalAIFriendlinessCode() != 2 ||
            FVector::DistSquared(It->GetActorLocation(), GetActorLocation()) > FMath::Square(2500.0) || !Sees(**It, false)) continue;
        bSeesTarget = true;
        BecomeAlert(*It);
        return;
    }
}

// ---- What it does about it --------------------------------------------------

void ARedFactionCreatureActor::Think(const float DeltaSeconds)
{
    Wanted = FVector::ZeroVector;
    LookAt.Reset();
    if (Mode == 0 && !Order.IsActive()) return;
    Look(DeltaSeconds);
    if (Order.IsActive() && (!Target.IsValid() || Order.PrecedesCombat()) && FollowOrder(DeltaSeconds)) return;
    if (Target.IsValid()) Fight(DeltaSeconds);
    else if (Model->Class.bAmbient && Mode != 0) Roam(DeltaSeconds);
}

void ARedFactionCreatureActor::Fight(const float DeltaSeconds)
{
    const FRedFactionCreatureClass& Class = Model->Class;
    const FVector Middle = GetMiddle();
    const FVector Aim = bSeesTarget ? Target->GetActorLocation() : LastSeen;
    const FVector To = Aim - Middle;
    const double Distance = To.Size();
    LookAt = Aim;
    const bool bBites = Primary.bValid && Primary.bDrill;
    const FRedFactionVehicleWeapon* Close = Melee.bValid ? &Melee : bBites ? &Primary : nullptr;
    const FVector Ahead = Head ? HeadAim : GetFrame().GetUnitAxis(EAxis::X);
    const double Facing = Class.Move == ERedFactionCreatureMove::Walk ? FVector::DotProduct(Ahead.GetSafeNormal2D(), To.GetSafeNormal2D())
        : FVector::DotProduct(Ahead, To.GetSafeNormal());
    const bool bReady = AttackSeconds <= 0.0f && AttackPause <= 0.0f && bSeesTarget && AlertSeconds > (Head ? 0.8f : 0.4f);

    if (Close && Distance < Close->AttackRange && Close->WaitSeconds <= 0.0f && bReady && Facing > 0.7)
        BeginAttack(Close == &Melee ? 2 : 0);
    else if (bReady && !bBites)
    {
        const auto Reaches = [&](const FRedFactionVehicleWeapon& Weapon)
        {
            return Weapon.bValid && !Weapon.bDrill && Weapon.WaitSeconds <= 0.0f &&
                Distance < (Class.bFiresOutsideRange ? FMath::Max(Weapon.AttackRange * 1.5f, 2500.0f) : Weapon.AttackRange);
        };
        const bool bAimed = Facing > (Head ? 0.985 : 0.94);
        // Not a rocket into its own face.
        if (bAimed && Distance > 700.0 && Reaches(Secondary)) BeginAttack(1);
        else if (bAimed && Reaches(Primary)) BeginAttack(0);
    }
    if (Class.Move == ERedFactionCreatureMove::Fixed) return;

    const FRedFactionVehicleWeapon& Main = Primary.bValid ? Primary : Melee;
    const double Keep = Main.bDrill ? Main.AttackRange * 0.55 : FMath::Clamp(Main.AttackRange * 0.45, 350.0, 1400.0);
    FVector Goal = Aim;
    if (Class.Move != ERedFactionCreatureMove::Walk) Goal.Z += Main.bDrill ? 0.0 : 60.0;
    if (AttackSeconds > 0.0f && (Main.bDrill || Class.Move == ERedFactionCreatureMove::Walk)) return;
    if (!bSeesTarget || Distance > Keep * 1.25)
    {
        // The last place it knew. If nobody is there, it stands and looks.
        if (bSeesTarget || Distance > 150.0) SteerTo(Goal, Class.Speed, DeltaSeconds);
        LookAt = Path.IsValidIndex(PathIndex) && !bSeesTarget ? Path[PathIndex] : Aim;
        return;
    }
    const FVector Flat = To.GetSafeNormal2D();
    if (Distance < Keep * 0.55 && !Main.bDrill) Wanted = -Flat * Class.Speed * 0.6;
    else if (Class.Move != ERedFactionCreatureMove::Walk && !Main.bDrill)
    {
        // Circles around whom it shoots at, and turns back at walls.
        const double Side = FMath::Sin(GetWorld()->GetTimeSeconds() * 0.45 + GetUniqueID() % 7) > 0.0 ? 1.0 : -1.0;
        Wanted = FVector::CrossProduct(FVector::UpVector, Flat) * Side * Class.Speed * 0.35;
        Wanted.Z = FMath::Clamp((Goal.Z - Middle.Z) * 0.8, -Class.Speed * 0.4, Class.Speed * 0.4);
    }
}

void ARedFactionCreatureActor::Roam(const float DeltaSeconds)
{
    const FRedFactionCreatureClass& Class = Model->Class;
    if (Class.Move == ERedFactionCreatureMove::Fixed) return;
    const FVector Here = GetMiddle();
    const bool bFish = Class.Move == ERedFactionCreatureMove::Swim;
    // They do not care to be near people.
    if (const APawn* Player = GetListener(); Player && FrightSeconds <= 0.0f && FVector::DistSquared(Player->GetActorLocation(), Here) < FMath::Square(220.0))
    {
        FrightSeconds = 1.5f;
        RoamSeconds = 0.0f;
    }
    if ((RoamSeconds -= DeltaSeconds) <= 0.0f || FVector::DistSquared(Here, RoamGoal) < FMath::Square(45.0))
    {
        RoamSeconds = 0.4f;
        RoamGoal = Here;
        const double Reach = bFish ? 500.0 : 900.0;
        FCollisionQueryParams Params(TEXT("RedFactionCreatureRoam"), false, this);
        for (int32 Try = 0; Try < 4; ++Try)
        {
            FVector Offset = FMath::VRand() * FMath::FRandRange(Reach * 0.3, Reach);
            Offset.Z *= 0.3;
            const FVector Goal = Home + Offset;
            double Surface = 0.0;
            if (bFish && (!GetLevel()->FindLiquidSurface(Goal, Surface) || Goal.Z > Surface - 30.0)) continue;
            if (GetWorld()->SweepTestByChannel(Here, Goal, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(BodyRadius + 5.0f), Params)) continue;
            RoamGoal = Goal;
            RoamSeconds = FMath::FRandRange(2.0f, 6.0f);
            break;
        }
    }
    const FVector To = RoamGoal - Here;
    if (To.SizeSquared() < 100.0) return;
    Wanted = To.GetSafeNormal() * Class.Speed * (FrightSeconds > 0.0f ? 0.8 : bFish ? 0.14 : 0.4);
    LookAt = RoamGoal;
}

void ARedFactionCreatureActor::SteerTo(const FVector& Goal, const float Pace, const float DeltaSeconds)
{
    const ERedFactionCreatureMove Move2 = Model->Class.Move;
    const bool bWalks = Move2 == ERedFactionCreatureMove::Walk;
    const FVector Here = bWalks ? GetActorLocation() - FVector(0, 0, Height) : GetMiddle();
    PathSeconds -= DeltaSeconds;
    if (PathSeconds <= 0.0f || FVector::DistSquared(Goal, PathGoal) > FMath::Square(250.0))
    {
        PathSeconds = FMath::FRandRange(0.7f, 1.1f);
        PathGoal = Goal;
        Path.Reset();
        PathIndex = 0;
        if (bWalks)
        {
            if (const UNavigationPath* Found = UNavigationSystemV1::FindPathToLocationSynchronously(GetWorld(), Here, Goal, this);
                Found && Found->IsValid() && Found->PathPoints.Num() > 1)
            {
                Path = Found->PathPoints;
                PathIndex = 1;
            }
        }
        else
        {
            FCollisionQueryParams Params(TEXT("RedFactionCreatureWay"), false, this);
            if (const AActor* Known = Target.Get()) Params.AddIgnoredActor(Known);
            if (GetWorld()->SweepTestByChannel(Here, Goal, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(BodyRadius * 0.8f), Params))
            {
                GetLevel()->FindImportedRoute(Here, Goal, BodyRadius * 0.7f, Path);
                PathSeconds = FMath::FRandRange(1.5f, 2.2f);
            }
        }
    }
    const double Near = bWalks ? 55.0 : 110.0;
    const auto DistanceTo = [&](const FVector& Point) { return bWalks ? FVector::Dist2D(Here, Point) : FVector::Dist(Here, Point); };
    while (Path.IsValidIndex(PathIndex) && DistanceTo(Path[PathIndex]) < Near) ++PathIndex;
    const FVector Next = Path.IsValidIndex(PathIndex) ? Path[PathIndex] : Goal;
    FVector Direction = Next - Here;
    if (bWalks) Direction.Z = 0.0;
    const double Left = Direction.Size();
    if (Left < 5.0) return;
    // Something in the way that is not on the map: around it.
    if (StuckSeconds > 0.7f) Direction = Direction.RotateAngleAxis((GetUniqueID() + FMath::FloorToInt(StuckSeconds * 0.8f)) % 2 ? 70.0 : -70.0, FVector::UpVector);
    Wanted = Direction.GetSafeNormal() * Pace * (Path.IsValidIndex(PathIndex + 1) ? 1.0 : FMath::Clamp(Left / 120.0, 0.25, 1.0));
    LookAt = GetMiddle() + Direction.GetSafeNormal() * 500.0;
}

bool ARedFactionCreatureActor::FollowOrder(const float DeltaSeconds)
{
    const FRedFactionCreatureClass& Class = Model->Class;
    if (Class.Move == ERedFactionCreatureMove::Fixed) return false;
    const bool bWalks = Class.Move == ERedFactionCreatureMove::Walk;
    const FVector Here = GetActorLocation();
    const auto DistanceTo = [&](const FVector& Point) { return bWalks ? FVector::Dist2D(Here, Point) : FVector::Dist(Here, Point); };
    FVector Goal;
    if (Order.Kind == ERedFactionMissionOrder::GoToActor)
    {
        const AActor* To = Order.Target.Get();
        if (!To || DistanceTo(To->GetActorLocation()) < 250.0) { Order = FRedFactionMissionOrder(); return false; }
        Goal = To->GetActorLocation();
    }
    else if (Order.Kind == ERedFactionMissionOrder::Waypoints && Order.Points.IsValidIndex(Order.PointIndex))
    {
        Goal = Order.Points[Order.PointIndex];
        const float Distance = static_cast<float>(DistanceTo(Goal));
        Order.BlockedSeconds = Distance < Order.ClosestDistance - 5.0f ? 0.0f : Order.BlockedSeconds + DeltaSeconds;
        Order.ClosestDistance = FMath::Min(Order.ClosestDistance, Distance);
        if (Distance < (bWalks ? 50.0f : FMath::Max(BodyRadius, 60.0f)) || Order.BlockedSeconds > 8.0f)
        {
            Order.SelectNextPoint();
            PathSeconds = 0.0f;
            if (!Order.IsActive() || !Order.Points.IsValidIndex(Order.PointIndex)) { Order = FRedFactionMissionOrder(); return false; }
            Goal = Order.Points[Order.PointIndex];
        }
    }
    else { Order = FRedFactionMissionOrder(); return false; }
    SteerTo(Goal, Order.bRun ? Class.Speed : Class.SlowSpeed, DeltaSeconds);
    return true;
}

// ---- Weapons ----------------------------------------------------------------

void ARedFactionCreatureActor::BeginAttack(const int32 Index)
{
    FRedFactionVehicleWeapon& Weapon = GetWeapon(Index);
    if (!Weapon.bValid) return;
    const FRedFactionCreatureClass& Class = Model->Class;
    const FRedFactionCreatureAction* Action = Class.WeaponActions.Find(Weapon.Profile.WeaponName.ToLower());
    if (!Action) Action = Class.Actions.Find(Index == 1 ? TEXT("alt_fire_stand") : TEXT("fire_stand"));
    Shots.Reset();
    float Last = 0.0f;
    const auto Plan = [&](const float Seconds) { Shots.Add({Seconds, Index, Shots.IsEmpty()}); Last = Seconds; };
    if (!Weapon.ImpactDelays.IsEmpty()) for (const float Delay : Weapon.ImpactDelays) Plan(Delay);
    else if (Weapon.BurstCount > 1) for (int32 Shot = 0; Shot < Weapon.BurstCount; ++Shot) Plan(Shot * Weapon.BurstDelay);
    else if (Weapon.bContinuous) for (float Seconds = 0.0f; Seconds < 1.0f; Seconds += Weapon.Profile.PrimaryCooldownSeconds) Plan(Seconds);
    else Plan(0.05f);
    Weapon.WaitSeconds = Last + (Weapon.bContinuous && Weapon.BurstCount <= 1 ? FMath::FRandRange(0.7f, 1.3f) : Weapon.Profile.PrimaryCooldownSeconds);
    AttackSeconds = Last + 0.2f;
    if (Action)
    {
        PlayAction(*Action);
        if (Weapon.bDrill && ActionClip) AttackSeconds = FMath::Max(AttackSeconds, ActionClip->DurationSeconds * 0.8f);
    }
    // Something gathers at the muzzle before a slow shot.
    if (Index == 0 && Last > 1.0f && !Weapon.bDrill && !Class.WarmupEffect.IsEmpty() && !Warmup)
    {
        FString Error;
        Warmup = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        Warmup->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Warmup->SetCanEverAffectNavigation(false);
        Warmup->SetupAttachment(ProceduralMeshComponent);
        Warmup->RegisterComponent();
        URedFactionImportLibrary::BuildProceduralMeshFromVirtualVfx(this, Warmup, Class.WarmupEffect, false, Error);
        Warmup->SetCastShadow(false);
    }
    if (Warmup) Warmup->SetVisibility(Index == 0);
}

void ARedFactionCreatureActor::UpdateAttack(const float DeltaSeconds)
{
    for (FRedFactionVehicleWeapon* Weapon : {&Primary, &Secondary, &Melee}) Weapon->WaitSeconds = FMath::Max(Weapon->WaitSeconds - DeltaSeconds, 0.0f);
    for (float* Timer : {&PainSeconds, &FlinchSeconds, &FrightSeconds, &AttackPause}) *Timer = FMath::Max(*Timer - DeltaSeconds, 0.0f);
    if (Flash && (FlashSeconds -= DeltaSeconds) <= 0.0f) Flash->SetVisibility(false);
    if (AttackSeconds > 0.0f && (AttackSeconds -= DeltaSeconds) <= 0.0f) AttackPause = 0.2f;
    if (Shots.IsEmpty()) return;
    for (FPlannedShot& Shot : Shots) Shot.Seconds -= DeltaSeconds;
    while (!Shots.IsEmpty() && Shots[0].Seconds <= 0.0f)
    {
        const FPlannedShot Shot = Shots[0];
        Shots.RemoveAt(0);
        Discharge(Shot);
        if (IsActorBeingDestroyed() || IsClutterDestroyed()) return;
    }
    if (Shots.IsEmpty() && Warmup) Warmup->SetVisibility(false);
}

FVector ARedFactionCreatureActor::GetMuzzle(const int32 Index)
{
    if (Head)
        return HeadMuzzles.IsEmpty() ? Head->GetComponentLocation() + HeadAim * 60.0
            : Head->GetComponentTransform().TransformPosition(HeadMuzzles[NextMuzzle++ % HeadMuzzles.Num()]);
    const TCHAR* Prefix = Index == 1 ? TEXT("secondary") : TEXT("primary");
    TArray<FVector, TInlineAllocator<4>> Muzzles;
    for (const FRedFactionFaithfulPropPointTransform& Point : Points)
        if (Point.Name.StartsWith(Prefix, ESearchCase::IgnoreCase)) Muzzles.Add(Point.ModelTransform.GetLocation());
    return Muzzles.IsEmpty() ? GetMiddle() + GetFrame().GetUnitAxis(EAxis::X) * BodyRadius
        : GetActorTransform().TransformPosition(Muzzles[NextMuzzle++ % Muzzles.Num()]);
}

void ARedFactionCreatureActor::Discharge(const FPlannedShot& Shot)
{
    FRedFactionVehicleWeapon& Weapon = GetWeapon(Shot.Weapon);
    ARedFactionBrowserCharacter* Listener = GetListener();
    ARedFactionBrowserCharacter* Victim = Cast<ARedFactionBrowserCharacter>(Target.Get());
    FString Error;
    if (Weapon.bDrill)
    {
        if (!Victim || Victim->IsCombatDead()) return;
        const FVector Middle = GetMiddle();
        const FVector To = Victim->GetActorLocation() - Middle;
        // Whoever has jumped aside in time is not hit.
        if (To.Size() > Weapon.AttackRange + 40.0f ||
            FVector::DotProduct(GetFrame().GetUnitAxis(EAxis::X).GetSafeNormal2D(), To.GetSafeNormal2D()) < 0.35 || !Sees(*Victim, true)) return;
        const FVector Place = Victim->GetActorLocation() - To.GetSafeNormal() * 30.0;
        if (Listener)
            Listener->PresentWeaponMaterialImpactFoley(Weapon.Profile.ImpactSoundSetNamesByMaterial, FString(), true, Place);
        Victim->ApplyDecodedWeaponDamage(Weapon.Profile.Damage * Weapon.Profile.AIDamageScale, Weapon.Profile.DamageTypeName, this,
            FRedFactionDecodedDamageContext::DirectImpact(Place, Weapon.Profile.WeaponName, To.GetSafeNormal(), false), Error);
        return;
    }
    const FVector Muzzle = GetMuzzle(Shot.Weapon);
    FVector Direction = Head ? HeadAim : GetFrame().GetUnitAxis(EAxis::X);
    if (Victim)
    {
        const FVector To = (Victim->GetActorLocation() + FVector(0, 0, 10) - Muzzle).GetSafeNormal();
        // It shoots where it looks, not around the corner.
        if (FVector::DotProduct(To, Direction) > (Head ? 0.97 : 0.75)) Direction = To;
    }
    const FString Action = Model->Class.Actions.FindRef(Shot.Weapon == 1 ? TEXT("alt_fire_stand") : TEXT("fire_stand")).SoundSet;
    const bool bQuiet = Weapon.BurstCount > 1 ? !Shot.bFirst : Action.Equals(Weapon.Profile.LaunchSoundSet, ESearchCase::IgnoreCase);
    ARedFactionVehicleActor::Shoot(*this, nullptr, Weapon, Muzzle, Direction, Muzzle, Listener, bQuiet);
    if (IsActorBeingDestroyed() || Weapon.Profile.ImpactMode != ERedFactionWeaponImpactMode::Hitscan) return;
    if (!Flash)
    {
        Flash = NewObject<UPointLightComponent>(this, NAME_None, RF_Transient);
        Flash->SetMobility(EComponentMobility::Movable);
        Flash->SetIntensityUnits(ELightUnits::Candelas);
        Flash->SetIntensity(35.0f);
        Flash->SetLightColor(FLinearColor(FColor(255, 255, 128)));
        Flash->SetAttenuationRadius(500.0f);
        Flash->SetCastShadows(false);
        Flash->SetupAttachment(GetRootComponent());
        Flash->RegisterComponent();
    }
    Flash->SetWorldLocation(Muzzle + Direction * 15.0);
    Flash->SetVisibility(true);
    FlashSeconds = 0.05f;
    ARedFactionWeaponParticleFxActor::SpawnOneShotParticle(this, this, nullptr, GetLevel(), Muzzle + Direction * 12.0,
        Head ? TEXT("muzzleflash04.tga") : TEXT("muzzleflash07.tga"), Head ? 18.0f : 26.0f, 0.05f, FLinearColor::White, Error, true);
}

// ---- Movement ---------------------------------------------------------------

void ARedFactionCreatureActor::Move(const float DeltaSeconds)
{
    const FRedFactionCreatureClass& Class = Model->Class;
    if (Class.Move == ERedFactionCreatureMove::Fixed) return;
    const bool bWalks = Class.Move == ERedFactionCreatureMove::Walk;
    Motion = FMath::VInterpConstantTo(Motion, Wanted, DeltaSeconds, Class.Acceleration);
    if (bWalks) Motion.Z = 0.0;
    const FVector Here = GetActorLocation();
    if (bWalks && Motion.IsNearlyZero(1.0) && bSettled && FallSpeed <= 0.0f) { StuckSeconds = 0.0f; return; }
    const double Above = bWalks ? BodyRadius + 35.0 : 0.0;
    const FVector Offset = bWalks ? FVector(0, 0, Above - Height) : GetMiddle() - Here;
    FCollisionQueryParams Params(TEXT("RedFactionCreatureMove"), false, this);
    const FCollisionShape Shape = FCollisionShape::MakeSphere(BodyRadius);
    FVector Centre = Here + Offset;
    FVector Step = Motion * DeltaSeconds;
    FHitResult Hit;
    for (int32 Slide = 0; Slide < 3 && !Step.IsNearlyZero(0.01); ++Slide)
    {
        if (!GetWorld()->SweepSingleByChannel(Hit, Centre, Centre + Step, FQuat::Identity, ECC_Pawn, Shape, Params)) { Centre += Step; break; }
        if (Hit.bStartPenetrating)
        {
            FVector Out = Hit.Normal * FMath::Min(Hit.PenetrationDepth + 1.0, 200.0 * DeltaSeconds);
            if (bWalks) Out.Z = 0.0;
            Centre += Out;
            // Away from what it sticks in it may always go.
            if (FVector::DotProduct(Step, Hit.Normal) >= 0.0) Centre += Step;
            break;
        }
        const FVector Taken = Step * Hit.Time;
        Centre += Taken + Hit.ImpactNormal * 0.3;
        Step = FVector::VectorPlaneProject(Step - Taken, Hit.ImpactNormal);
        if (bWalks) Step.Z = 0.0;
        if (FVector::DotProduct(Motion, Hit.ImpactNormal) < 0.0) Motion = FVector::VectorPlaneProject(Motion, Hit.ImpactNormal);
        if (bWalks) Motion.Z = 0.0;
    }
    FVector Place = Centre - Offset;
    if (Class.Move == ERedFactionCreatureMove::Swim)
    {
        double Surface = 0.0;
        if (!GetLevel()->FindLiquidSurface(Place, Surface)) { Place = Here; Motion *= 0.5; RoamSeconds = 0.0f; }
        else if (const double Top = Surface - BodyRadius - 15.0; Place.Z > Top) Place.Z = FMath::Max(FMath::Min(Here.Z, Place.Z), Top);
    }
    else if (bWalks)
    {
        for (int32 Try = 0; Try < 4 && GetWorld()->LineTraceSingleByChannel(Hit, Centre, Centre - FVector(0, 0, 3000.0), ECC_Pawn, Params); ++Try)
            if (Cast<APawn>(Hit.GetActor())) Params.AddIgnoredActor(Hit.GetActor());
            else break;
        const double Floor = Hit.bBlockingHit ? Hit.ImpactPoint.Z + Height : Here.Z;
        const double Drop = Here.Z - Floor;
        if (Drop > 250.0 && !Target.IsValid() && FallSpeed <= 0.0f)
        {
            // Nobody walks off a cliff of their own accord.
            Place = Here;
            Motion = FVector::ZeroVector;
        }
        else if (Drop > 45.0 || FallSpeed > 0.0f)
        {
            FallSpeed += 981.0f * DeltaSeconds;
            Place.Z = Here.Z - FallSpeed * DeltaSeconds;
            if (Place.Z <= Floor) { Place.Z = Floor; FallSpeed = 0.0f; }
        }
        else Place.Z = FMath::FInterpTo(Here.Z, Floor, DeltaSeconds, 15.0f);
        bSettled = FallSpeed <= 0.0f && FMath::Abs(Place.Z - Floor) < 0.5;
    }
    const double Asked = Wanted.Size() * DeltaSeconds;
    StuckSeconds = Asked > 0.1 && FVector::Dist2D(Place, Here) < Asked * 0.15 ? StuckSeconds + DeltaSeconds : FMath::Max(StuckSeconds - DeltaSeconds * 2.0f, 0.0f);
    SetActorLocation(Place, false, nullptr, ETeleportType::TeleportPhysics);
}

void ARedFactionCreatureActor::Turn(const float DeltaSeconds)
{
    const FRedFactionCreatureClass& Class = Model->Class;
    if (Class.bTurretHead || Class.TurnDegreesPerSecond <= 0.0f || !LookAt.IsSet()) return;
    const FVector To = Rest.UnrotateVector(LookAt.GetValue() - GetMiddle());
    if (To.SizeSquared2D() < 100.0) return;
    const FRotator Aim = To.Rotation();
    // Heavy things do not spin on the spot.
    const float Step = Class.TurnDegreesPerSecond * DeltaSeconds * (Class.CollisionRadius > 140.0f ? 0.4f : 0.8f);
    Yaw = FMath::FixedTurn(Yaw, Aim.Yaw, Step);
    const bool bTilts = Class.Move == ERedFactionCreatureMove::Fly || Class.Move == ERedFactionCreatureMove::Swim;
    Pitch = bTilts ? FMath::FixedTurn(Pitch, FMath::Clamp(Aim.Pitch, -35.0, 35.0), Step * 0.5f) : 0.0;
    SetActorRotation(Rest * FRotator(Pitch, Yaw, 0.0).Quaternion() * RedFactionCreaturePrivate::ModelTurn, ETeleportType::TeleportPhysics);
}

void ARedFactionCreatureActor::TurnHead(const float DeltaSeconds)
{
    if (!Head) return;
    const FTransform Frame = GetFrame();
    const auto* Mount = Points.FindByPredicate([](const auto& Point) { return Point.Name.Equals(TEXT("interface_1"), ESearchCase::IgnoreCase); });
    const FVector Place = Mount ? GetActorTransform().TransformPosition(Mount->ModelTransform.GetLocation()) : Frame.GetLocation();
    const FVector Calm = Frame.GetUnitAxis(EAxis::X);
    const FVector Goal = Target.IsValid() && (bSeesTarget || UnseenSeconds < 2.0f)
        ? (LastSeen + FVector(0, 0, 10) - Place).GetSafeNormal() : Calm;
    HeadAim = FMath::VInterpNormalRotationTo(HeadAim, Goal, DeltaSeconds, 300.0f).GetSafeNormal(UE_SMALL_NUMBER, Calm);
    const FQuat Turned = FRotationMatrix::MakeFromXZ(HeadAim, Frame.GetUnitAxis(EAxis::Z)).ToQuat();
    Head->SetWorldLocationAndRotation(Place, Turned * RedFactionCreaturePrivate::ModelTurn, false, nullptr, ETeleportType::TeleportPhysics);
    if ((HeadLightSeconds -= DeltaSeconds) > 0.0f ||
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) != ERedFactionGraphicsPipeline::Original) return;
    HeadLightSeconds = 0.15f;
    ARedFactionImportedLevelActor::ApplyNonWorldVertexColors(Head, HeadSections, GetLevel());
}

void ARedFactionCreatureActor::Fall(const float DeltaSeconds)
{
    const ERedFactionCreatureMove Move2 = Model->Class.Move;
    if (bSettled || Move2 == ERedFactionCreatureMove::Fixed) { bSettled = true; return; }
    const FVector Here = GetActorLocation();
    FCollisionQueryParams Params(TEXT("RedFactionCreatureFall"), false, this);
    FHitResult Hit;
    for (int32 Try = 0; Try < 4 && GetWorld()->LineTraceSingleByChannel(Hit, Here + FVector(0, 0, 30), Here - FVector(0, 0, 5000), ECC_Pawn, Params); ++Try)
        if (Cast<APawn>(Hit.GetActor())) Params.AddIgnoredActor(Hit.GetActor());
        else break;
    if (!Hit.bBlockingHit) { bSettled = true; return; }
    const double Floor = Hit.ImpactPoint.Z + (Move2 == ERedFactionCreatureMove::Walk ? Height : FMath::Min(BodyRadius, 60.0f) * 0.6f);
    double Surface = 0.0;
    const bool bWet = GetLevel()->FindLiquidSurface(Here, Surface) && Here.Z < Surface;
    FallSpeed = bWet ? 45.0f : FallSpeed + 981.0f * DeltaSeconds;
    const double Down = Here.Z - FallSpeed * DeltaSeconds;
    SetActorLocation(FVector(Here.X, Here.Y, FMath::Max(Down, Floor)), false, nullptr, ETeleportType::TeleportPhysics);
    bSettled = Down <= Floor;
}

// ---- Looks and sounds -------------------------------------------------------

void ARedFactionCreatureActor::PlaySound(const FString& SoundSet) const
{
    if (SoundSet.IsEmpty()) return;
    FString Error;
    if (ARedFactionBrowserCharacter* Listener = GetListener()) Listener->PlayStreamedFoleySoundSetAtLocation(SoundSet, GetMiddle(), Error);
}

void ARedFactionCreatureActor::PlayAction(const FRedFactionCreatureAction& Action, const bool bHold, const bool bSilent)
{
    if (!bSilent) PlaySound(Action.SoundSet);
    ActionClip = Model->FindAnimation(this, Action.Animation);
    ActionName = Action.Animation;
    ActionTime = 0.0f;
    bActionHolds = bHold;
}

FString ARedFactionCreatureActor::ChooseState() const
{
    if (!CustomState.IsEmpty()) return CustomState;
    const FRedFactionCreatureClass& Class = Model->Class;
    const double Pace = Motion.Size();
    const TCHAR* Names[4] = {TEXT("stand"), TEXT("stand"), TEXT("stand"), TEXT("stand")};
    if (Pace > 25.0)
    {
        const bool bRuns = Pace > Class.Speed * 0.55;
        Names[0] = bAlert ? (bRuns ? TEXT("attack_run") : TEXT("attack_walk")) : (bRuns ? TEXT("run") : TEXT("walk"));
        Names[1] = bRuns ? TEXT("run") : TEXT("walk");
        Names[2] = bAlert ? TEXT("attack_stand") : TEXT("walk");
    }
    else if (bAlert) Names[0] = Names[1] = Names[2] = TEXT("attack_stand");
    for (const TCHAR* Name : Names)
        if (const FString* State = Class.States.Find(Name)) return *State;
    return FString();
}

void ARedFactionCreatureActor::Pose(const float DeltaSeconds)
{
    using namespace RedFactionCreaturePrivate;
    if (!Model->bSkinned) return;
    PoseSeconds -= DeltaSeconds;
    ActionTime += DeltaSeconds;
    StateTime += DeltaSeconds;
    BlendSeconds = FMath::Max(BlendSeconds - DeltaSeconds, 0.0f);
    if (ActionClip && !bActionHolds && ActionTime >= ActionClip->DurationSeconds) ActionClip = nullptr;
    // What nobody sees still moves its limbs, only not on every frame.
    if (PoseSeconds > 0.0f && DeltaSeconds > 0.0f) return;
    const float Distance = PlayerDistance(*this);
    PoseSeconds = !ProceduralMeshComponent->WasRecentlyRendered(0.3f) ? 0.2f : Distance < NearViewer ? 0.0f : Distance < 6000.0f ? 0.03f : 0.066f;

    const FRedFactionAnimationAsset* Clip = ActionClip;
    if (Clip) ShownAnimation = ActionName;
    else
    {
        const FString State = bDead ? ShownAnimation : ChooseState();
        Clip = Model->FindAnimation(this, State);
        if (Clip) ShownAnimation = State;
    }
    if (!Clip) return;
    if (Clip != ShownClip)
    {
        ShownClip = Clip;
        StateTime = 0.0f;
        BlendFrom = LastLocal;
        BlendSeconds = BlendTime;
    }
    FRedFactionFaithfulAnimationPlaybackSettings Playback;
    Playback.bLooping = !ActionClip;
    FRedFactionFaithfulAnimationPose Now;
    FString Error;
    // A clip that is over keeps its last picture.
    const float Time = ActionClip ? FMath::Min(ActionTime, FMath::Max(Clip->DurationSeconds - 0.001f, 0.0f)) : StateTime;
    if (!URedFactionImportLibrary::SampleFaithfulRfaPose(Model->Bones, *Clip, Time, Playback, Now, Error)) return;
    if (BlendSeconds > 0.0f && BlendFrom.Num() == Now.LocalBoneTransforms.Num())
    {
        const double Alpha = 1.0 - BlendSeconds / BlendTime;
        for (int32 Bone = 0; Bone < BlendFrom.Num(); ++Bone)
        {
            FTransform& Local = Now.LocalBoneTransforms[Bone];
            Local.SetLocation(FMath::Lerp(BlendFrom[Bone].GetLocation(), Local.GetLocation(), Alpha));
            Local.SetRotation(FQuat::Slerp(BlendFrom[Bone].GetRotation(), Local.GetRotation(), Alpha));
        }
        for (const int32 Bone : Model->Bones.BoneEvaluationOrder)
        {
            const int32 Parent = Model->Bones.ParentIndices[Bone];
            Now.ModelBoneTransforms[Bone] = Now.ModelBoneTransforms.IsValidIndex(Parent)
                ? Now.LocalBoneTransforms[Bone] * Now.ModelBoneTransforms[Parent] : Now.LocalBoneTransforms[Bone];
        }
    }
    LastLocal = Now.LocalBoneTransforms;
    ApplyPose(Now, *Clip);
}

void ARedFactionCreatureActor::ApplyPose(const FRedFactionFaithfulAnimationPose& Shown, const FRedFactionAnimationAsset& Animation)
{
    using namespace RedFactionCreaturePrivate;
    FString Error;
    TArray<FRedFactionMeshSection> Skinned;
    if (!URedFactionImportLibrary::BuildSkinnedMeshSectionsFromFaithfulPose(Model->Mesh, Animation, Shown, 0, true, Skinned, Error)) return;
    const bool bTangents = PoseSeconds <= 0.0f && URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) != ERedFactionGraphicsPipeline::Original;
    const TArray<FVector2D> NoUVs;
    const TArray<FLinearColor> NoColors;
    TArray<FProcMeshTangent> Tangents;
    const bool bFirst = !ModelBox.IsValid;
    for (int32 Index = 0; Index < Skinned.Num(); ++Index)
    {
        const FRedFactionMeshSection& Section = Skinned[Index];
        const FProcMeshSection* Live = ProceduralMeshComponent->GetProcMeshSection(Index);
        if (!Live || Live->ProcVertexBuffer.Num() != Section.Positions.Num()) continue;
        Tangents.Reset();
        if (bTangents) URedFactionImportLibrary::GenerateProceduralMeshTangents(Section.Positions, Section.Indices, Section.Normals, Section.UV0, Tangents);
        ProceduralMeshComponent->UpdateMeshSection_LinearColor(Index, Section.Positions, Section.Normals, NoUVs, NoUVs, NoUVs, NoUVs, NoColors, Tangents, false);
        if (bFirst) for (const FVector& Position : Section.Positions) ModelBox += ModelTurn.RotateVector(Position);
    }
    URedFactionImportLibrary::BuildFaithfulPropPointTransforms(Model->Mesh, Shown, 0, Points, Error);
    for (USphereComponent* Sphere : CollisionSphereComponents)
    {
        if (!Sphere) continue;
        const FRedFactionMeshCollisionSphere* Source = Model->Mesh.CollisionSpheres.FindByPredicate(
            [Sphere](const FRedFactionMeshCollisionSphere& Row) { return !Row.Name.IsEmpty() && Sphere->ComponentHasTag(FName(*Row.Name)); });
        if (Source && Shown.ModelBoneTransforms.IsValidIndex(Source->BoneIndex))
            Sphere->SetRelativeLocation(Shown.ModelBoneTransforms[Source->BoneIndex].TransformPosition(Source->Position), false, nullptr, ETeleportType::TeleportPhysics);
    }
    ShowThrusters();
}

void ARedFactionCreatureActor::ShowThrusters()
{
    const auto Attach = [this](UProceduralMeshComponent* Mesh, const FString& Name)
    {
        const auto* Point = Points.FindByPredicate([&Name](const auto& Row) { return Row.Name.Equals(Name, ESearchCase::IgnoreCase); });
        if (!Mesh || !Point) return;
        Mesh->SetRelativeLocationAndRotation(Point->ModelTransform.GetLocation(), Point->ModelTransform.GetRotation());
    };
    for (int32 Index = 0; Index < ThrusterMeshes.Num(); ++Index) Attach(ThrusterMeshes[Index], ThrusterPoints[Index]);
    Attach(Warmup, TEXT("primary_1"));
}

void ARedFactionCreatureActor::FaceThrusters()
{
    using namespace RedFactionCreaturePrivate;
    if (ThrusterMeshes.IsEmpty() || PlayerDistance(*this) > 4500.0f || !ProceduralMeshComponent->WasRecentlyRendered(0.3f)) return;
    const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
    if (!Camera) return;
    const TArray<FVector2D> NoUVs;
    const TArray<FLinearColor> NoColors;
    const TArray<FProcMeshTangent> NoTangents;
    TArray<FVector> Positions, Normals;
    for (int32 Index = 0; Index < ThrusterMeshes.Num(); ++Index)
    {
        if (!ThrusterMeshes[Index]) continue;
        const FVector Viewer = ThrusterMeshes[Index]->GetComponentTransform().InverseTransformPosition(Camera->GetCameraLocation());
        for (int32 Part = 0; Part < ThrusterSections[Index].Num(); ++Part)
            if (FaceViewer(ThrusterSections[Index][Part], Viewer, Positions, Normals))
                ThrusterMeshes[Index]->UpdateMeshSection_LinearColor(Part, Positions, Normals, NoUVs, NoUVs, NoUVs, NoUVs, NoColors, NoTangents, false);
    }
}

void ARedFactionCreatureActor::RefreshGraphicsPipelineVisual(const ERedFactionGraphicsPipeline Pipeline)
{
    Super::RefreshGraphicsPipelineVisual(Pipeline);
    FString Error;
    for (int32 Index = 0; Index < ThrusterMeshes.Num(); ++Index)
        if (ThrusterMeshes[Index])
            URedFactionImportLibrary::RefreshProceduralMeshMaterials(this, ThrusterMeshes[Index], ThrusterSections[Index], Error, Pipeline);
    if (Head)
    {
        URedFactionImportLibrary::RefreshProceduralMeshMaterials(this, Head, HeadSections, Error, Pipeline);
        if (Pipeline != ERedFactionGraphicsPipeline::Original) ARedFactionImportedLevelActor::ApplyNonWorldVertexColors(Head, HeadSections, nullptr);
    }
}

void ARedFactionCreatureActor::UpdateMoveSound(const bool bWanted)
{
    const FRedFactionCreatureClass& Class = Model->Class;
    const float Audible = FMath::Clamp(Class.MoveSoundDistance * 1000.0f, 1500.0f, 5000.0f);
    const bool bPlay = bWanted && !Class.MoveSound.IsEmpty() && RedFactionCreaturePrivate::PlayerDistance(*this) < Audible * (MoveSound ? 1.1f : 1.0f);
    if (!bPlay)
    {
        if (MoveSound) { MoveSound->Stop(); MoveSound->DestroyComponent(); MoveSound = nullptr; }
        return;
    }
    if (MoveSound) return;
    USoundWaveProcedural* Wave = nullptr;
    FString Error;
    if (!FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(this, Class.MoveSound, Wave, Error, true, this) || !Wave) return;
    MoveSound = NewObject<UAudioComponent>(this, NAME_None, RF_Transient);
    MoveSound->bAutoActivate = false;
    MoveSound->bStopWhenOwnerDestroyed = true;
    MoveSound->SetSound(Wave);
    FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(MoveSound, Class.MoveSoundDistance, Class.MoveSoundVolume);
    MoveSound->SetupAttachment(GetRootComponent());
    MoveSound->RegisterComponent();
    MoveSound->Play();
}

void ARedFactionCreatureActor::EndPlay(const EEndPlayReason::Type Reason)
{
    if (MoveSound) MoveSound->Stop();
    Super::EndPlay(Reason);
}

void ARedFactionCreatureActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const ARedFactionImportedLevelActor* Level = GetLevel();
    if (!Model.IsValid() || !Level || Level->IsImportedWorldPaused()) return;
    if (IsClutterDestroyed())
    {
        if (!bDead)
        {
            bDead = true;
            bSettled = false;
            Target.Reset();
            Shots.Reset();
            UpdateMoveSound(false);
            if (Flash) Flash->SetVisibility(false);
            if (Warmup) Warmup->SetVisibility(false);
            const FRedFactionCreatureAction* Death = Model->Class.Actions.Find(TEXT("death_generic"));
            PlaySound(Model->Class.DeathSoundSet.IsEmpty() && Death ? Death->SoundSet : Model->Class.DeathSoundSet);
            if (LeavesBody() && Death) PlayAction(*Death, true, true);
            else if (Head) Head->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
        if (LeavesBody()) { Pose(DeltaSeconds); Fall(DeltaSeconds); }
        if (!LeavesBody() || (bSettled && (!ActionClip || ActionTime > ActionClip->DurationSeconds + 0.3f))) SetActorTickEnabled(false);
        return;
    }
    if (IsMissionInactive()) { UpdateMoveSound(false); return; }
    if (DeltaSeconds <= 0.0f) return;
    // A long hitch must not throw anybody through a wall.
    const float Step = FMath::Min(DeltaSeconds, 0.1f);
    Think(Step);
    UpdateAttack(Step);
    if (IsActorBeingDestroyed() || IsClutterDestroyed()) return;
    Move(Step);
    Turn(Step);
    Pose(DeltaSeconds);
    FaceThrusters();
    TurnHead(Step);
    UpdateMoveSound(true);
}
