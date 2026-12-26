#include "RedFactionVehicleActor.h"

#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionCombatMath.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionTableText.h"
#include "RedFactionWeaponGeomod.h"
#include "RedFactionWeaponImpactRouting.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionWeaponProjectileActor.h"
#include "RedFactionWeaponTrace.h"
#include "Sound/SoundWaveProcedural.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionVehicle, Log, All);

namespace RedFactionVehiclePrivate
{
    using namespace RedFactionTableText;
    // Placements face +X, converted models face -Y.
    const FQuat ModelTurn = FRotator(0.0, 90.0, 0.0).Quaternion();
    constexpr float RangeCentimeters = 20000.0f;
    constexpr float HuntDistance = 6000.0f;

    TArray<FRedFactionMeshPropPoint> CollectPoints(const FRedFactionMeshAsset& Model)
    {
        TArray<FRedFactionMeshPropPoint> Points;
        for (const FRedFactionMeshSubmesh& Submesh : Model.Submeshes)
            if (!Submesh.Lods.IsEmpty()) Points.Append(Submesh.Lods[0].PropPoints);
        return Points;
    }

    const FRedFactionMeshPropPoint* FindPoint(const TArray<FRedFactionMeshPropPoint>& Points, const TCHAR* Name)
    {
        return Points.FindByPredicate(
            [Name](const FRedFactionMeshPropPoint& Point) { return Point.Name.Equals(Name, ESearchCase::IgnoreCase); });
    }
}

ARedFactionVehicleActor::ARedFactionVehicleActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostPhysics;
}

bool ARedFactionVehicleActor::IsVehicleClass(const FString& ClassName)
{
    for (const TCHAR* Name : {TEXT("sub"), TEXT("APC"), TEXT("Jeep01"), TEXT("Fighter01"), TEXT("masako_fighter"),
            TEXT("Shuttle"), TEXT("Driller01"), TEXT("Stationary Turret"), TEXT("Stationary Turret_Plain")})
        if (ClassName.Equals(Name, ESearchCase::IgnoreCase)) return true;
    return false;
}

bool ARedFactionVehicleActor::ReadClass(const FString& EntityTable, const FString& ClassName, FRedFactionVehicleClass& Out)
{
    using namespace RedFactionVehiclePrivate;
    TArray<FString> Lines;
    if (!FindEntry(EntityTable, ClassName, Lines)) return false;
    const FString Use = Text(Lines, TEXT("$Use:"));
    const bool bTurret = Use.Equals(TEXT("turret"), ESearchCase::IgnoreCase);
    if (!bTurret && !Use.Equals(TEXT("vehicle"), ESearchCase::IgnoreCase)) return false;
    Out = FRedFactionVehicleClass();
    Out.bTurret = bTurret;
    Out.CorpseFilename = Text(Lines, TEXT("$Corpse V3D Filename:"));
    Out.RotateSoundSet = Text(Lines, TEXT("$RotateSnd:"));
    Out.DeathSoundSet = Text(Lines, TEXT("$DeathSnd:"));
    Out.ClassName = ClassName;
    Out.MeshFilename = Text(Lines, TEXT("$V3D Filename:"));
    Out.CockpitFilename = Text(Lines, TEXT("$Cockpit VFX:"));
    const FString Move = Text(Lines, TEXT("$Movemode:"));
    Out.Move = Move.Equals(TEXT("fighter"), ESearchCase::IgnoreCase) ? ERedFactionVehicleMove::Fly
        : Move.Equals(TEXT("sub"), ESearchCase::IgnoreCase) ? ERedFactionVehicleMove::Dive : ERedFactionVehicleMove::Ground;
    Out.Life = Number(Lines, TEXT("$Life:"), 400.0f);
    Out.Speed = Number(Lines, TEXT("$Max Vel:"), 6.0f) * 100.0f;
    Out.Acceleration = Number(Lines, TEXT("$Acceleration:"), 3.0f) * 100.0f;
    Out.TurnDegreesPerSecond = FMath::RadiansToDegrees(Number(Lines, TEXT("$Max Rot Vel:"), 1.5f));
    Out.CollisionRadius = Number(Lines, TEXT("$Collision Radius:"), 1.0f) * 100.0f;
    Out.UseRadius = Number(Lines, TEXT("+radius:"), 5.0f) * 100.0f;
    Out.MoveSoundSet = Text(Lines, TEXT("$Move Sound:"));
    Out.EnterSoundSet = Text(Lines, TEXT("$AttachSnd:"));
    Out.LeaveSoundSet = Text(Lines, TEXT("$DetachSnd:"));
    Out.HurtSoundSet = Text(Lines, TEXT("$Low_Pain Sounds:"));
    Out.ExplodeAnimation = Text(Lines, TEXT("$Explode Anim:"));
    Out.ExplodeRadius = Number(Lines, TEXT("$Explode Anim Radius:"), 4.0f);
    Out.PrimaryWeapon = Text(Lines, TEXT("$Default Primary:"));
    Out.SecondaryWeapon = Text(Lines, TEXT("$Default Secondary:"));
    FString Fly;
    if (Find(Lines, TEXT("$FlySnd:"), Fly))
    {
        const TArray<FString> Words = Quoted(Fly);
        if (!Words.IsEmpty()) Out.EngineSound = Words[0];
        TArray<FString> Numbers;
        Fly.Mid(Fly.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1).ParseIntoArrayWS(Numbers);
        if (Numbers.Num() > 0) Out.EngineSoundDistance = FCString::Atof(*Numbers[0]);
        if (Numbers.Num() > 1) Out.EngineSoundVolume = FCString::Atof(*Numbers[1]);
    }
    for (const FString& Line : Lines)
    {
        if (!Line.StartsWith(TEXT("$Damage Type Factor:"), ESearchCase::IgnoreCase)) continue;
        const TArray<FString> Words = Quoted(Line);
        if (!Words.IsEmpty())
            Out.DamageTypeFactors.Add(Words[0], FCString::Atof(*Line.Mid(Line.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1).TrimStart()));
    }
    return !Out.MeshFilename.IsEmpty() && (Out.Speed > 0.0f || bTurret);
}

bool ARedFactionVehicleActor::ReadWeapon(const FString& WeaponTable, const FString& WeaponName, FRedFactionVehicleWeapon& Out)
{
    using namespace RedFactionVehiclePrivate;
    Out = FRedFactionVehicleWeapon();
    TArray<FString> Lines;
    if (WeaponName.IsEmpty() || !FindEntry(WeaponTable, WeaponName, Lines)) return false;
    FRedFactionWeaponRuntimeProfile& Weapon = Out.Profile;
    Weapon.WeaponName = WeaponName;
    Weapon.DamageTypeName = Text(Lines, TEXT("$Damage Type:"));
    Weapon.Damage = Number(Lines, TEXT("$Damage:"), 10.0f);
    FString Scale;
    if (Find(Lines, TEXT("$AI Damage Scale:"), Scale)) Weapon.AIDamageScale = FCString::Atof(*Scale);
    Weapon.PrimaryCooldownSeconds = FMath::Max(Number(Lines, TEXT("$Fire Wait:"), 0.2f), 0.04f);
    Weapon.SpreadDegrees = Number(Lines, TEXT("$Spread Degrees:"), 0.0f);
    Weapon.AISpreadDegrees = FMath::Max(Number(Lines, TEXT("$AI Spread Degrees:"), Weapon.SpreadDegrees), 1.0f);
    Weapon.LaunchSoundSet = Text(Lines, TEXT("$Launch:"));
    if (Weapon.LaunchSoundSet.IsEmpty()) Weapon.LaunchSoundSet = Text(Lines, TEXT("$Start Sound:"));
    Weapon.ProjectileCollisionRadius = Number(Lines, TEXT("$Collision Radius:"), 0.02f) * 100.0f;
    Weapon.ProjectileSpeed = Number(Lines, TEXT("$Velocity:"), 0.0f) * 100.0f;
    Weapon.ProjectileLifetimeSeconds = Number(Lines, TEXT("$Lifetime:"), 2.0f);
    FString Value;
    if (Find(Lines, TEXT("$Impact Vclips:"), Value)) Weapon.ImpactVclipNames = Quoted(Value);
    if (Find(Lines, TEXT("$Impact Vclips Radius:"), Value))
    {
        TArray<FString> Numbers;
        Value.Replace(TEXT("("), TEXT(" ")).Replace(TEXT(")"), TEXT(" ")).ParseIntoArrayWS(Numbers);
        for (const FString& Part : Numbers) Weapon.ImpactVclipRadii.Add(FCString::Atof(*Part));
    }
    while (Weapon.ImpactVclipRadii.Num() < Weapon.ImpactVclipNames.Num()) Weapon.ImpactVclipRadii.Add(1.0f);
    for (const FString& Line : Lines)
    {
        if (!Line.StartsWith(TEXT("$Impact Sound:"), ESearchCase::IgnoreCase)) continue;
        if (const TArray<FString> Words = Quoted(Line); Words.Num() > 1) Weapon.ImpactSoundSetNamesByMaterial.Add(Words[0], Words[1]);
    }
    const TArray<FString> Flags = Find(Lines, TEXT("$Flags:"), Value) ? Quoted(Value) : TArray<FString>();
    Out.bDrill = Flags.Contains(TEXT("melee"));
    Out.AttackRange = Number(Lines, TEXT("$AI attack range:"), 30.0f) * 100.0f;
    Out.Reach = FMath::Max(Number(Lines, TEXT("$Velocity:"), 4.0f), 1.5f) * 100.0f;
    Out.bContinuous = Flags.Contains(TEXT("continuous_fire"));
    for (const FString& Line : Lines)
        if (Line.StartsWith(TEXT("$Impact Delay:"), ESearchCase::IgnoreCase)) Out.ImpactDelays.Add(FCString::Atof(*Line.Mid(14).TrimStart()));
    if (Find(Lines, TEXT("$Burst Mode:"), Value) && Value.StartsWith(TEXT("true"), ESearchCase::IgnoreCase))
    {
        Out.BurstCount = FMath::Clamp(FMath::TruncToInt(Number(Lines, TEXT("+Burst Count:"), 1.0f)), 1, 60);
        Out.BurstDelay = FMath::Max(Number(Lines, TEXT("+Burst Delay:"), 0.1f), 0.03f);
    }
    const float CraterRadius = Number(Lines, TEXT("+Crater Radius:"), 0.0f) * 100.0f;
    if (Out.bDrill)
    {
        Weapon.ImpactMode = ERedFactionWeaponImpactMode::MeleeStrike;
    }
    else if (!Text(Lines, TEXT("$V3D Filename:")).IsEmpty())
    {
        Weapon.ImpactMode = ERedFactionWeaponImpactMode::TimedExplosiveProjectile;
        Weapon.ProjectileMeshFileName = Text(Lines, TEXT("$V3D Filename:"));
        Weapon.bProjectileExplodesOnImpact = true;
        // Spit and laser bolts hurt only what they touch.
        Weapon.Radius = Number(Lines, TEXT("$Damage Radius:"), 3.0f) * 100.0f;
        if (Weapon.DamageTypeName.Equals(TEXT("explosive"), ESearchCase::IgnoreCase)) Weapon.Radius = FMath::Max(Weapon.Radius, 100.0f);
        // The table's crater belongs to open rock; one rocket must not open a hall.
        Weapon.GeomodRadius = FMath::Min(CraterRadius, 400.0f);
        Weapon.GeomodMode = CraterRadius > 0.0f ? ERedFactionWeaponGeomodMode::HoleyCavity : ERedFactionWeaponGeomodMode::None;
        Weapon.GeomodSoundSet = Text(Lines, TEXT("$Geomod Sound:"));
        Weapon.TrailEmitterName = Text(Lines, TEXT("$Trail emitter:"));
        Weapon.bProjectileGlow = Flags.Contains(TEXT("thruster"));
        Weapon.bProjectileHoming = Find(Lines, TEXT("$Homing:"), Value) && Value.StartsWith(TEXT("true"), ESearchCase::IgnoreCase);
        Weapon.ProjectileHomingTurnTime = Number(Lines, TEXT("+Turn Time:"), 0.0f);
        Weapon.ProjectileHomingViewConeDegrees = Number(Lines, TEXT("+View Cone:"), 0.0f);
        Weapon.ProjectileHomingScanRange = Number(Lines, TEXT("+Scanning Range:"), 0.0f) * 100.0f;
        Weapon.ProjectileHomingWakeupTimeSeconds = Number(Lines, TEXT("+Wakeup Time:"), 0.0f);
        if (Find(Lines, TEXT("$Fly Sound:"), Value))
        {
            const TArray<FString> Words = Quoted(Value);
            if (!Words.IsEmpty()) Weapon.FlySoundFileName = Words[0];
            Weapon.FlySoundMinimumDistance = 10.0f;
        }
        Out.Rounds = FMath::TruncToInt(Number(Lines, TEXT("$Max Ammo:"), 20.0f));
    }
    Out.MaximumRounds = FMath::TruncToInt(Number(Lines, TEXT("$Max Ammo:"), 0.0f));
    return Out.bValid = true;
}

void ARedFactionVehicleActor::Configure(const FRedFactionVehicleClass& InClass, const FRedFactionVehicleWeapon& InPrimary,
    const FRedFactionVehicleWeapon& InSecondary, const FRedFactionMeshAsset& Model, const int32 InFriendliness)
{
    using namespace RedFactionVehiclePrivate;
    Class = InClass;
    Primary = InPrimary;
    Secondary = InSecondary;
    Friendliness = InFriendliness;
    ModelBox = FBox(ForceInit);
    for (const FRedFactionMeshSection& Section : GetDecodedVisualSections())
        for (const FVector& Position : Section.Positions) ModelBox += ModelTurn.RotateVector(Position);
    if (!ModelBox.IsValid) ModelBox = FBox(FVector(-150, -100, 0), FVector(150, 100, 150));
    const auto Local = [](const FRedFactionMeshPropPoint& Point) { return ModelTurn.RotateVector(Point.Position); };
    const TArray<FRedFactionMeshPropPoint> Points = CollectPoints(Model);
    const FRedFactionMeshPropPoint* Seat = FindPoint(Points, TEXT("view_forward"));
    if (!Seat) Seat = FindPoint(Points, TEXT("interface_1"));
    EyePoint = Seat ? Local(*Seat) : FVector(ModelBox.Max.X * 0.4, 0.0, ModelBox.Max.Z);
    // The jeep's point is its seat, not the driver's eye.
    if (InClass.ClassName.Equals(TEXT("Jeep01"), ESearchCase::IgnoreCase))
    {
        DriverSeat = EyePoint;
        EyePoint.Z += 85.0;
        if (const FRedFactionMeshPropPoint* Mount = FindPoint(Points, TEXT("interface_2")))
        {
            bHasGunner = true;
            GunnerEye = Local(*Mount) + FVector(0, 0, 70);
        }
    }
    if (Class.bTurret)
    {
        // The point is where the hands are; the eyes look over the gun.
        StandDistance = static_cast<float>(FMath::Max(-EyePoint.X, 60.0));
        // The model is the gun alone; the level places the tripod. It tilts
        // about the barrel, and the hands are at the height of the barrel.
        const FRedFactionMeshPropPoint* Barrel = FindPoint(Points, TEXT("primary_1"));
        const FRedFactionMeshPropPoint* End = FindPoint(Points, TEXT("muzzle_1"));
        const FVector Axis = Barrel ? Local(*Barrel) : FVector(0.0, 0.0, EyePoint.Z);
        GunHeight = static_cast<float>(Axis.Z);
        GunnerEye = FVector(-StandDistance - 10.0, 0.0, Axis.Z + 82.0);
        PrimaryMuzzles.Add((End ? Local(*End) : Axis + FVector(93.0, 0.0, 0.0)) - FVector(0.0, 0.0, Axis.Z));
        Primary.Rounds = Secondary.Rounds = -1;
        return;
    }
    for (const FRedFactionMeshPropPoint& Point : Points)
    {
        if (Point.Name.StartsWith(TEXT("corona"), ESearchCase::IgnoreCase)) Lamps.Add(Local(Point));
        else if (Point.Name.StartsWith(TEXT("primary"), ESearchCase::IgnoreCase)) PrimaryMuzzles.Add(Local(Point));
        else if (Point.Name.StartsWith(TEXT("secondary"), ESearchCase::IgnoreCase)) SecondaryMuzzles.Add(Local(Point));
    }
}

FTransform ARedFactionVehicleActor::GetFrame() const
{
    return FTransform(GetActorQuat() * RedFactionVehiclePrivate::ModelTurn.Inverse(), GetActorLocation());
}

void ARedFactionVehicleActor::PlaceFrame(const FVector& Location, const FQuat& Rotation)
{
    SetActorLocationAndRotation(Location, Rotation * RedFactionVehiclePrivate::ModelTurn, false, nullptr, ETeleportType::TeleportPhysics);
}

FVector ARedFactionVehicleActor::GetEye() const
{
    return GetFrame().TransformPosition(EyePoint);
}

FVector2D ARedFactionVehicleActor::GetBodySize() const
{
    const double Radius = FMath::Clamp<double>(Class.CollisionRadius, 90.0, 150.0);
    return FVector2D(Radius, FMath::Clamp(ModelBox.GetSize().Z * 0.5, Radius, 170.0));
}

void ARedFactionVehicleActor::SetRider(ARedFactionBrowserCharacter* NewRider, const bool bGunner)
{
    Rider = NewRider;
    bRiderGuns = NewRider && bGunner;
    RouteVelocity = FVector::ZeroVector;
    bFiring = false;
    HuntVelocity = FVector::ZeroVector;
    const bool bLocal = NewRider && NewRider->IsLocallyControlled();
    // The rider's body stands in for the hull, and the player sees the cockpit.
    const bool bHull = NewRider && !Class.bTurret;
    ProceduralMeshComponent->SetCollisionEnabled(bHull ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryAndPhysics);
    // From the gun one looks over the whole jeep.
    const bool bInside = bLocal && !bRiderGuns;
    ProceduralMeshComponent->SetVisibility(!bInside);
    ProceduralMeshComponent->SetCastHiddenShadow(bInside);
    for (USphereComponent* Sphere : CollisionSphereComponents)
        if (Sphere) Sphere->SetCollisionEnabled(bHull ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
    if (bInside && !Cockpit && !Class.CockpitFilename.IsEmpty())
    {
        Cockpit = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        Cockpit->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Cockpit->SetCastShadow(false);
        Cockpit->SetUsingAbsoluteLocation(true);
        Cockpit->SetUsingAbsoluteRotation(true);
        Cockpit->SetupAttachment(GetRootComponent());
        Cockpit->RegisterComponent();
        FString Error;
        if (!URedFactionImportLibrary::BuildProceduralMeshFromVirtualVfx(this, Cockpit, Class.CockpitFilename, false, Error))
            UE_LOG(LogRedFactionVehicle, Warning, TEXT("No cockpit for %s: %s"), *Class.ClassName, *Error);
        // The numbers change, so they are a mesh of their own.
        if (URedFactionImportLibrary::LoadVirtualVfxDialSections(this, Class.CockpitFilename, DialSections, Error) && !DialSections.IsEmpty())
        {
            Dials = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
            Dials->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Dials->SetCastShadow(false);
            Dials->SetupAttachment(Cockpit);
            Dials->RegisterComponent();
        }
    }
    if (bLocal && bRiderGuns && !Gun && !Class.bTurret) LoadGun();
    if (Gun) Gun->SetVisibility(bLocal && bRiderGuns);
    if (Cockpit) Cockpit->SetVisibility(bInside, true);
    ShownDials = FIntVector4(-1, -1, -1, -1);
    if (bInside) UpdateDials();
    UpdateEngine();
}

void ARedFactionVehicleActor::PlaceCockpit(const FVector& Eye, const FQuat& Rotation)
{
    if (Cockpit) Cockpit->SetWorldLocationAndRotation(Eye, Rotation * RedFactionVehiclePrivate::ModelTurn);
}

void ARedFactionVehicleActor::UpdateEngine()
{
    const bool bWanted = (Rider.IsValid() || Order.IsActive()) && !IsClutterDestroyed() && !IsMissionInactive();
    if (!bWanted)
    {
        if (Engine) { Engine->Stop(); Engine->DestroyComponent(); Engine = nullptr; }
        return;
    }
    if (Engine || Class.EngineSound.IsEmpty()) return;
    USoundWaveProcedural* Wave = nullptr;
    FString Error;
    if (!FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(this, Class.EngineSound, Wave, Error, true, this) || !Wave) return;
    Engine = NewObject<UAudioComponent>(this, NAME_None, RF_Transient);
    Engine->bAutoActivate = false;
    Engine->bStopWhenOwnerDestroyed = true;
    Engine->SetSound(Wave);
    FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(Engine, Class.EngineSoundDistance, Class.EngineSoundVolume);
    Engine->SetupAttachment(GetRootComponent());
    Engine->RegisterComponent();
    Engine->Play();
}

FVector ARedFactionVehicleActor::GetMuzzle(FRedFactionVehicleWeapon& Weapon) const
{
    if (Class.bTurret) return GetGunFrame().TransformPosition(PrimaryMuzzles.IsEmpty() ? FVector(90.0, 0.0, 0.0) : PrimaryMuzzles[0]);
    const TArray<FVector>& Muzzles = &Weapon == &Secondary ? SecondaryMuzzles : PrimaryMuzzles;
    return GetFrame().TransformPosition(Muzzles.IsEmpty() ? EyePoint : Muzzles[Weapon.NextMuzzle++ % Muzzles.Num()]);
}

void ARedFactionVehicleActor::Fire(const bool bSecondary, const FVector& AimFrom, const FVector& AimDirection, ARedFactionBrowserCharacter* Listener)
{
    using namespace RedFactionVehiclePrivate;
    FRedFactionVehicleWeapon& Weapon = bSecondary ? Secondary : Primary;
    UWorld* World = GetWorld();
    if (!World || !Weapon.bValid || Weapon.WaitSeconds > 0.0f || Weapon.Rounds == 0 || IsClutterDestroyed()) return;
    const FRedFactionWeaponRuntimeProfile& Profile = Weapon.Profile;
    Weapon.WaitSeconds = Profile.PrimaryCooldownSeconds;
    if (Weapon.Rounds > 0) --Weapon.Rounds;
    Shoot(*this, Rider.Get(), Weapon, AimFrom, AimDirection, GetMuzzle(Weapon), Listener, Weapon.bDrill && bFiring);
    bFiring = true;
}

void ARedFactionVehicleActor::Shoot(AActor& Body, ARedFactionBrowserCharacter* Shooter, const FRedFactionVehicleWeapon& Weapon,
    const FVector& AimFrom, const FVector& AimDirection, const FVector& Muzzle, ARedFactionBrowserCharacter* Listener, const bool bQuiet)
{
    using namespace RedFactionVehiclePrivate;
    UWorld* World = Body.GetWorld();
    const FRedFactionWeaponRuntimeProfile& Profile = Weapon.Profile;
    auto* Level = Cast<ARedFactionImportedLevelActor>(Body.GetOwner());
    AActor* Source = Shooter ? static_cast<AActor*>(Shooter) : &Body;
    const float Damage = Profile.Damage * (Shooter && Shooter->IsPlayerControlled() ? 1.0f : Profile.AIDamageScale);
    FString Error;
    if (Listener && !bQuiet) Listener->PlayStreamedFoleySoundSetAtLocation(Profile.LaunchSoundSet, Muzzle, Error);

    FCollisionQueryParams Params(TEXT("RedFactionVehicleShot"), true, &Body);
    if (Shooter) Params.AddIgnoredActor(Shooter);
    FHitResult Hit;
    const FVector Direction = AimDirection.GetSafeNormal();
    FVector Goal = AimFrom + Direction * RangeCentimeters;
    if (World->LineTraceSingleByChannel(Hit, AimFrom, Goal, ECC_Visibility, Params) && Hit.Distance > 300.0f) Goal = Hit.ImpactPoint;

    if (Profile.ImpactMode == ERedFactionWeaponImpactMode::TimedExplosiveProjectile)
    {
        FActorSpawnParameters Spawn;
        Spawn.Owner = Source;
        Spawn.Instigator = Shooter;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const FVector Aim = (Goal - Muzzle).GetSafeNormal();
        auto* Projectile = World->SpawnActor<ARedFactionWeaponProjectileActor>(
            ARedFactionWeaponProjectileActor::StaticClass(), Muzzle, Aim.Rotation(), Spawn);
        if (Projectile && !Projectile->ConfigureProjectile(Profile, Level, Aim, nullptr, Error))
        {
            UE_LOG(LogRedFactionVehicle, Warning, TEXT("%s: %s"), *Profile.WeaponName, *Error);
            Projectile->Destroy();
        }
        return;
    }

    FVector From = Weapon.bDrill ? AimFrom : Muzzle;
    const FVector Aim = Weapon.bDrill ? Direction : RedFactionCombat::SampleSpreadDirection(
        (Goal - Muzzle).GetSafeNormal(), Shooter ? Profile.SpreadDegrees : Profile.AISpreadDegrees);
    const float Reach = Weapon.bDrill ? 420.0f : RangeCentimeters;
    if (!RedFactionWeaponTrace::TraceWeaponShot(World, From, From + Aim * Reach, Profile, Params, Hit)) return;
    AActor* HitActor = Hit.GetActor();
    auto* Character = Cast<ARedFactionBrowserCharacter>(HitActor);
    if (!Character && HitActor) Character = Cast<ARedFactionBrowserCharacter>(HitActor->GetOwner());
    const bool bHitLevel = Level && HitActor && (HitActor == Level || Hit.Component.Get() == Level->ProceduralMeshComponent);
    const FString Surface = bHitLevel ? Level->ResolveImpactTextureName(Hit) : FString();
    const bool bLiquid = bHitLevel && RedFactionWeaponImpactRouting::IsLiquidSurfaceTexture(Surface);
    TArray<FString> ClipNames;
    TArray<float> ClipRadii;
    RedFactionWeaponImpactRouting::ResolveImpactVclips(bLiquid, true, Profile.ProjectileCollisionRadius,
        Profile.ImpactVclipNames, Profile.ImpactVclipRadii, ClipNames, ClipRadii);
    if (Listener)
    {
        Listener->PresentWeaponMaterialImpactFoley(Profile.ImpactSoundSetNamesByMaterial, Surface, Character != nullptr, Hit.ImpactPoint);
        Listener->PresentImpactVclipFoley(ClipNames, Hit.ImpactPoint);
    }
    if (!ClipNames.IsEmpty())
        ARedFactionWeaponParticleFxActor::SpawnImpact(&Body, Source, Shooter, Level, Hit.ImpactPoint, ClipNames, ClipRadii,
            Hit.ImpactNormal, Aim, Error, bLiquid, bLiquid ? nullptr : Shooter);
    if (Character && Character != Shooter)
    {
        Character->ApplyDecodedWeaponDamage(Damage, Profile.DamageTypeName, Source,
            FRedFactionDecodedDamageContext::DirectImpact(Hit.ImpactPoint, Profile.WeaponName, Aim, false), Error);
    }
    else if (auto* Object = Cast<ARedFactionImportedMeshActor>(HitActor); Object && Object->GetSourceClutterIndex() != INDEX_NONE)
    {
        Object->ApplyDecodedWeaponDamage(Damage, Profile.DamageTypeName, Source, Hit.ImpactPoint, Error);
    }
    else if (Weapon.bDrill && bHitLevel && !bLiquid && Level->bEnableGeomod)
    {
        // The drill cuts a tunnel its own hull fits through.
        FRedFactionGeomodImpactIdentity Identity;
        RedFactionWeaponGeomod::ResolveImpactIdentity(Level, Hit, Identity);
        RedFactionWeaponGeomod::ApplyImpact(Level, ERedFactionWeaponGeomodMode::HoleyCavity, 260.0f, 145.0f, 1, 0.0f,
            Hit.ImpactPoint, Aim, Error, &Identity, Shooter);
    }
}

void ARedFactionVehicleActor::Hunt(const float DeltaSeconds, const bool bMove)
{
    using namespace RedFactionVehiclePrivate;
    // Someone hostile sits inside. They turn to the player, keep their
    // distance and shoot. On an errand they only shoot at what lies ahead.
    auto* Player = Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
    if (!Player || Player->IsCombatDead() || Player->IsMissionInactive()) { bFiring = false; return; }
    const FVector Eye = GetFrame().TransformPosition(ModelBox.GetCenter());
    const FVector Target = Player->GetActorLocation();
    const float Distance = static_cast<float>(FVector::Dist(Eye, Target));
    SecondsUntilLook -= DeltaSeconds;
    if (SecondsUntilLook <= 0.0f)
    {
        SecondsUntilLook = 0.4f;
        FCollisionQueryParams Params(TEXT("RedFactionVehicleSight"), true, this);
        Params.AddIgnoredActor(Player);
        bSeesPlayer = Distance < HuntDistance && !GetWorld()->LineTraceTestByChannel(Eye, Target, ECC_Visibility, Params);
    }
    const FTransform Frame = GetFrame();
    FRotator Turn = Frame.Rotator();
    FVector Wanted = FVector::ZeroVector;
    if (bSeesPlayer && bMove)
    {
        const FRotator Aim = (Target - Eye).Rotation();
        Turn.Yaw = FMath::FixedTurn(Turn.Yaw, Aim.Yaw, Class.TurnDegreesPerSecond * DeltaSeconds);
        if (Class.Move != ERedFactionVehicleMove::Ground)
        {
            Turn.Pitch = FMath::FixedTurn(Turn.Pitch, FMath::Clamp(Aim.Pitch, -45.0, 45.0), Class.TurnDegreesPerSecond * DeltaSeconds);
            const FVector Flat = (Target - Eye).GetSafeNormal2D();
            if (Distance > 2800.0f) Wanted = Flat;
            else if (Distance < 1400.0f) Wanted = -Flat;
            else Wanted = FVector::CrossProduct(FVector::UpVector, Flat) * (GetUniqueID() % 2 ? 0.5 : -0.5);
            Wanted.Z = FMath::Clamp((Target.Z + 350.0 - Eye.Z) / 600.0, -0.5, 0.5);
            Wanted *= Class.Speed * 0.6f;
        }
    }
    HuntVelocity = bMove ? FMath::VInterpConstantTo(HuntVelocity, Wanted, DeltaSeconds, Class.Acceleration) : FVector::ZeroVector;
    FVector Location = Frame.GetLocation();
    if (!HuntVelocity.IsNearlyZero(1.0))
    {
        const FVector Step = HuntVelocity * DeltaSeconds;
        FCollisionQueryParams Params(TEXT("RedFactionVehicleMove"), false, this);
        FHitResult Hit;
        if (GetWorld()->SweepSingleByChannel(Hit, Eye, Eye + Step, FQuat::Identity, ECC_Pawn,
                FCollisionShape::MakeSphere(FMath::Min(Class.CollisionRadius, 180.0f)), Params))
            HuntVelocity = FVector::VectorPlaneProject(HuntVelocity, Hit.ImpactNormal) * 0.8;
        else Location += Step;
    }
    if (bMove) PlaceFrame(Location, Turn.Quaternion());
    const FVector Ahead = GetFrame().GetUnitAxis(EAxis::X);
    if (bSeesPlayer && Distance < 4500.0f && FVector::DotProduct(Ahead.GetSafeNormal2D(), (Target - Eye).GetSafeNormal2D()) > 0.96)
    {
        const FVector From = GetEye();
        Fire(false, From, Target - From, Player);
        if (Distance > 900.0f && !Player->IsCombatDead()) Fire(true, From, Target - From, Player);
    }
    else bFiring = false;
}

void ARedFactionVehicleActor::EndPlay(const EEndPlayReason::Type Reason)
{
    // A wreck takes its driver along; a level that goes away does not.
    if (ARedFactionBrowserCharacter* Body = Rider.Get(); Body && !Body->IsActorBeingDestroyed() && Reason == EEndPlayReason::Destroyed)
    {
        if (IsClutterDestroyed()) Body->TickVehicle(0.0f);
        else Body->LeaveVehicle(true);
    }
    if (Reason == EEndPlayReason::Destroyed) SetDriver(nullptr);
    Super::EndPlay(Reason);
}

void ARedFactionVehicleActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    for (FRedFactionVehicleWeapon* Weapon : {&Primary, &Secondary}) Weapon->WaitSeconds = FMath::Max(Weapon->WaitSeconds - DeltaSeconds, 0.0f);
    if (IsClutterDestroyed())
    {
        if (!bDeathTold)
        {
            bDeathTold = true;
            FString Error;
            auto* Listener = Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
            if (Listener) Listener->PlayStreamedFoleySoundSetAtLocation(Class.DeathSoundSet.IsEmpty() ? FString(TEXT("Veh Death")) : Class.DeathSoundSet, GetActorLocation(), Error);
            UpdateEngine();
            SetHeadlamps(false);
            SetDriver(nullptr);
        }
        return;
    }
    if (Engine)
    {
        const ARedFactionBrowserCharacter* Body = Rider.Get();
        const double Speed = bRiderGuns || !Body ? RouteVelocity.Size() : Body->GetVelocity().Size();
        const float Share = FMath::Clamp(static_cast<float>(Speed) / Class.Speed, 0.0f, 1.0f);
        Engine->SetPitchMultiplier(FMath::Lerp(0.9f, 1.35f, Share));
        UpdateEngine();
    }
    const auto* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
    if (IsMissionInactive() || !Level || Level->IsImportedWorldPaused()) return;
    if (Class.bTurret)
    {
        if (!Rider.IsValid()) ManTurret(DeltaSeconds);
        return;
    }
    if (Rider.IsValid() && !bRiderGuns) UpdateDials();
    if (Rider.IsValid() && bRiderGuns) PoseGun(DeltaSeconds);
    const bool bFree = !IsHeld() && (!Rider.IsValid() || bRiderGuns);
    const bool bUnderway = bFree && FollowOrder(DeltaSeconds);
    if (bUnderway) UpdateEngine();
    else RouteVelocity = FVector::ZeroVector;
    if (bFree && !Rider.IsValid() && bOccupied && Friendliness == 0) Hunt(DeltaSeconds, !bUnderway);
    PlaceDriver();
}

bool ARedFactionVehicleActor::IsNearerGunnerSeat(const FVector& Place) const
{
    if (!bHasGunner) return false;
    const FVector Local = GetFrame().InverseTransformPosition(Place);
    return FVector::DistSquared2D(Local, GunnerEye) < FVector::DistSquared2D(Local, DriverSeat);
}

// ---- The person at the wheel ------------------------------------------------

void ARedFactionVehicleActor::SetDriver(ARedFactionBrowserCharacter* NewDriver)
{
    ARedFactionBrowserCharacter* Former = Driver.Get();
    if (Former == NewDriver) return;
    Driver = NewDriver;
    // Nobody drives on without a driver.
    if (Former) ClearOrder();
    if (Former && !Former->IsActorBeingDestroyed()) Former->SitInVehicle(nullptr);
    if (NewDriver) NewDriver->SitInVehicle(this);
    PlaceDriver();
}

void ARedFactionVehicleActor::PlaceDriver()
{
    ARedFactionBrowserCharacter* Body = Driver.Get();
    if (!Body) return;
    if (Body->IsCombatDead()) { SetDriver(nullptr); return; }
    const FTransform Frame = GetFrame();
    if (Class.bTurret)
    {
        Body->SetActorLocationAndRotation(GetStandPlace(Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()),
            FRotator(0.0, Frame.Rotator().Yaw, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
        return;
    }
    Body->SetActorLocationAndRotation(Frame.TransformPosition(DriverSeat), Frame.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
}

// ---- Guns on a stand --------------------------------------------------------

void ARedFactionVehicleActor::AimTurret(const FVector& Direction, const float DeltaSeconds)
{
    const FRotator Now(GunPitch, GetFrame().Rotator().Yaw, 0.0);
    const FRotator Aim = Direction.Rotation();
    const float Step = Class.TurnDegreesPerSecond * DeltaSeconds;
    // entity.tbl: +-25 degrees up and down, all the way around.
    const FRotator Next(FMath::FixedTurn(Now.Pitch, FMath::Clamp(FRotator::NormalizeAxis(Aim.Pitch), -25.0, 25.0), Step),
        FMath::FixedTurn(Now.Yaw, Aim.Yaw, Step), 0.0);
    RotateSoundSeconds -= DeltaSeconds;
    if (FMath::Abs(FRotator::NormalizeAxis(Next.Yaw - Now.Yaw)) > 20.0 * DeltaSeconds && RotateSoundSeconds <= 0.0f)
    {
        RotateSoundSeconds = 0.9f;
        FString Error;
        if (auto* Listener = Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, 0)))
            Listener->PlayStreamedFoleySoundSetAtLocation(Class.RotateSoundSet, GetActorLocation(), Error);
    }
    PlaceFrame(GetActorLocation(), FRotator(0.0, Next.Yaw, 0.0).Quaternion());
    GunPitch = static_cast<float>(Next.Pitch);
    if (FMath::Abs(GunPitch - ShownGunPitch) > 0.1f) PoseTurret();
}

FTransform ARedFactionVehicleActor::GetGunFrame() const
{
    const FTransform Frame = GetFrame();
    return FTransform(Frame.GetRotation() * FRotator(GunPitch, 0.0, 0.0).Quaternion(),
        Frame.TransformPosition(FVector(0.0, 0.0, GunHeight)));
}

void ARedFactionVehicleActor::PoseTurret()
{
    using namespace RedFactionVehiclePrivate;
    if (IsClutterDestroyed()) return;
    ShownGunPitch = GunPitch;
    const FQuat Tilt = ModelTurn.Inverse() * FRotator(GunPitch, 0.0, 0.0).Quaternion() * ModelTurn;
    const FVector Pivot(0.0, 0.0, GunHeight);
    const TArray<FVector2D> NoUVs;
    const TArray<FLinearColor> NoColors;
    const TArray<FProcMeshTangent> NoTangents;
    const TArray<FRedFactionMeshSection>& Sections = GetDecodedVisualSections();
    for (int32 Index = 0; Index < Sections.Num(); ++Index)
    {
        TArray<FVector> Positions = Sections[Index].Positions;
        TArray<FVector> Normals = Sections[Index].Normals;
        const FProcMeshSection* Live = ProceduralMeshComponent->GetProcMeshSection(Index);
        if (!Live || Live->ProcVertexBuffer.Num() != Positions.Num() || Normals.Num() != Positions.Num()) continue;
        for (int32 Vertex = 0; Vertex < Positions.Num(); ++Vertex)
        {
            Positions[Vertex] = Pivot + Tilt.RotateVector(Positions[Vertex] - Pivot);
            Normals[Vertex] = Tilt.RotateVector(Normals[Vertex]);
        }
        ProceduralMeshComponent->UpdateMeshSection_LinearColor(Index, Positions, Normals, NoUVs, NoUVs, NoUVs, NoUVs, NoColors, NoTangents, false);
    }
}

FVector ARedFactionVehicleActor::GetStandPlace(const float HalfHeight) const
{
    const FTransform Frame = GetFrame();
    const FVector Behind = Frame.GetLocation() - FRotator(0.0, Frame.Rotator().Yaw, 0.0).Vector() * (StandDistance + 20.0);
    FCollisionQueryParams Params(TEXT("RedFactionTurretStand"), false, this);
    FHitResult Hit;
    for (int32 Try = 0; Try < 4 && GetWorld()->LineTraceSingleByChannel(Hit, Behind, Behind - FVector(0, 0, 400.0), ECC_Pawn, Params); ++Try)
        if (Cast<APawn>(Hit.GetActor())) Params.AddIgnoredActor(Hit.GetActor());
        else break;
    return (Hit.bBlockingHit ? FVector(Hit.ImpactPoint) : Behind - FVector(0, 0, 100.0)) + FVector(0, 0, HalfHeight + 2.0);
}

void ARedFactionVehicleActor::CallTurretCrew(const float DeltaSeconds)
{
    ClaimSeconds -= DeltaSeconds;
    if (ARedFactionBrowserCharacter* Person = Claimant.Get())
    {
        const bool bAble = !Person->IsCombatDead() && !Person->IsMissionInactive() && !Person->IsSeatedAsCrew();
        const FVector Stand = GetStandPlace(Person->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        if (bAble && FVector::Dist(Person->GetActorLocation(), Stand) < 130.0)
        {
            Claimant.Reset();
            UnseenSeconds = 0.0f;
            SetDriver(Person);
            FString Error;
            if (auto* Listener = Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, 0)))
                Listener->PlayStreamedFoleySoundSetAtLocation(Class.EnterSoundSet, GetActorLocation(), Error);
            return;
        }
        if (bAble && ClaimSeconds > 0.0f && Person->GetMissionOrder().IsActive()) return;
        // Somebody or something is in the way. Back to the fight.
        if (bAble && Person->GetMissionOrder().bIgnoresCombat) Person->ClearMissionOrder();
        Claimant.Reset();
        CallSeconds = 12.0f;
        return;
    }
    if (Friendliness != 0 || (CallSeconds -= DeltaSeconds) > 0.0f) return;
    CallSeconds = 0.5f;
    ARedFactionBrowserCharacter* Best = nullptr;
    double Nearest = 1100.0;
    for (TActorIterator<ARedFactionBrowserCharacter> It(GetWorld()); It; ++It)
    {
        if (It->IsPlayerControlled() || It->IsCombatDead() || It->IsMissionInactive() || It->IsSeatedAsCrew() || It->IsPlacedByLevel() ||
            It->GetOriginalAIFriendlinessCode() != 0 || !It->GetAltAICombatTarget() || It->GetMissionOrder().IsActive()) continue;
        const FVector Place = It->GetActorLocation();
        const double Distance = FVector::Dist(Place, GetActorLocation());
        if (Distance >= Nearest || FMath::Abs(Place.Z - GetActorLocation().Z) > 200.0) continue;
        FCollisionQueryParams Params(TEXT("RedFactionTurretCall"), false, this);
        Params.AddIgnoredActor(*It);
        if (GetWorld()->LineTraceTestByChannel(Place, GetActorLocation(), ECC_Visibility, Params)) continue;
        Nearest = Distance;
        Best = *It;
    }
    if (!Best) return;
    FRedFactionMissionOrder Way;
    Way.Kind = ERedFactionMissionOrder::Waypoints;
    Way.bRun = Way.bIgnoresCombat = true;
    Way.Points.Add(GetStandPlace(Best->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
    Best->GiveMissionOrder(MoveTemp(Way));
    Claimant = Best;
    ClaimSeconds = 7.0f;
}

void ARedFactionVehicleActor::ManTurret(const float DeltaSeconds)
{
    if (!Driver.IsValid()) { CallTurretCrew(DeltaSeconds); return; }
    PlaceDriver();
    if (!Driver.IsValid()) return;
    auto* Player = Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
    const bool bEnemy = Player && !Player->IsCombatDead() && !Player->IsMissionInactive();
    const FVector Muzzle = GetMuzzle(Primary);
    if ((SecondsUntilLook -= DeltaSeconds) <= 0.0f)
    {
        SecondsUntilLook = 0.25f;
        FCollisionQueryParams Params(TEXT("RedFactionTurretSight"), true, this);
        Params.AddIgnoredActor(Driver.Get());
        if (Player) Params.AddIgnoredActor(Player);
        bSeesPlayer = bEnemy && FVector::Dist(Muzzle, Player->GetActorLocation()) < 6000.0 &&
            !GetWorld()->LineTraceTestByChannel(Muzzle, Player->GetPawnViewLocation(), ECC_Visibility, Params);
    }
    UnseenSeconds = bSeesPlayer ? 0.0f : UnseenSeconds + DeltaSeconds;
    if (!bEnemy || UnseenSeconds > 12.0f || Friendliness != 0)
    {
        // Nobody left to shoot at: back on foot.
        SetDriver(nullptr);
        CallSeconds = 6.0f;
        bFiring = false;
        return;
    }
    if (!bSeesPlayer) { bFiring = false; return; }
    const FVector To = Player->GetActorLocation() - Muzzle;
    AimTurret(To, DeltaSeconds);
    const FVector Ahead = GetGunFrame().GetUnitAxis(EAxis::X);
    BurstSeconds -= DeltaSeconds;
    if (BurstSeconds < -0.8f) BurstSeconds = FMath::FRandRange(1.0f, 1.8f);
    if (BurstSeconds > 0.0f && FVector::DotProduct(Ahead, To.GetSafeNormal()) > 0.97) Fire(false, Muzzle, To, Player);
    else bFiring = false;
}

// ---- Routes -----------------------------------------------------------------

void ARedFactionVehicleActor::GiveOrder(FRedFactionMissionOrder&& NewOrder)
{
    if (IsClutterDestroyed() || Class.bTurret) return;
    Order = MoveTemp(NewOrder);
    HuntVelocity = FVector::ZeroVector;
    if (Order.Points.IsValidIndex(0)) Order.PointIndex = FMath::Clamp(Order.PointIndex, 0, Order.Points.Num() - 1);
}

bool ARedFactionVehicleActor::FollowOrder(const float DeltaSeconds)
{
    if (!Order.IsActive() || DeltaSeconds <= 0.0f) return Order.IsActive();
    const bool bGround = Class.Move == ERedFactionVehicleMove::Ground;
    const FTransform Frame = GetFrame();
    const FVector Here = Frame.GetLocation();
    const auto DistanceTo = [&](const FVector& Point) { return bGround ? FVector::Dist2D(Here, Point) : FVector::Dist(Here, Point); };
    FVector Goal;
    if (Order.Kind == ERedFactionMissionOrder::GoToActor)
    {
        const AActor* Target = Order.Target.Get();
        // Close enough to be of use, not on top of them.
        if (!Target || DistanceTo(Target->GetActorLocation()) < (bGround ? 900.0 : 1500.0)) { ClearOrder(); return false; }
        Goal = Target->GetActorLocation() + FVector(0, 0, Class.Move == ERedFactionVehicleMove::Fly ? 300.0 : 0.0);
    }
    else if (Order.Kind == ERedFactionMissionOrder::Waypoints && Order.Points.IsValidIndex(Order.PointIndex))
    {
        Goal = Order.Points[Order.PointIndex];
        const float Distance = static_cast<float>(DistanceTo(Goal));
        Order.BlockedSeconds = Distance < Order.ClosestDistance - 5.0f ? 0.0f : Order.BlockedSeconds + DeltaSeconds;
        Order.ClosestDistance = FMath::Min(Order.ClosestDistance, Distance);
        // Bends are cut; the end of the way is where it says.
        const bool bLast = Order.Method == ERedFactionWaypointMethod::OneWay && Order.PointIndex == Order.Points.Num() - 1;
        if (Distance < (bLast ? 100.0f : bGround ? 250.0f : 300.0f) || Order.BlockedSeconds > 6.0f)
        {
            Order.SelectNextPoint();
            if (!Order.IsActive() || !Order.Points.IsValidIndex(Order.PointIndex)) { ClearOrder(); return false; }
            Goal = Order.Points[Order.PointIndex];
        }
    }
    else { ClearOrder(); return false; }

    FRotator Turn = Frame.Rotator();
    const FRotator Aim = (Goal - Here).Rotation();
    const float Step = Class.TurnDegreesPerSecond * DeltaSeconds;
    Turn.Yaw = FMath::FixedTurn(Turn.Yaw, Aim.Yaw, Step);
    Turn.Pitch = bGround ? 0.0 : FMath::FixedTurn(Turn.Pitch, FMath::Clamp(Aim.Pitch, -60.0, 60.0), Step);
    Turn.Roll = 0.0;
    // Slow in the bends, or a point beside the way would be circled for ever.
    const double Facing = FMath::Max(FMath::Cos(FMath::DegreesToRadians(FRotator::NormalizeAxis(Aim.Yaw - Turn.Yaw))), 0.0);
    const double Pace = Class.Speed * (Order.bRun ? 1.0 : 0.7) * FMath::Lerp(0.12, 1.0, Facing * Facing);
    const FVector Wanted = (bGround ? FRotator(0.0, Turn.Yaw, 0.0).Vector() : (Goal - Here).GetSafeNormal()) * Pace;
    RouteVelocity = FMath::VInterpConstantTo(RouteVelocity, Wanted, DeltaSeconds, Class.Acceleration * 2.0f);

    FCollisionQueryParams Params(TEXT("RedFactionVehicleRoute"), false, this);
    if (Rider.IsValid()) Params.AddIgnoredActor(Rider.Get());
    if (Driver.IsValid()) Params.AddIgnoredActor(Driver.Get());
    FVector Place = Here + RouteVelocity * DeltaSeconds;
    // The way is the level's own. Something that has come into it holds the
    // vehicle up for a moment, not for ever.
    const FVector Up(0, 0, ModelBox.GetCenter().Z + (bGround ? 30.0 : 0.0));
    FHitResult Hit;
    if (Order.BlockedSeconds < 2.5f && GetWorld()->SweepSingleByChannel(Hit, Here + Up, Place + Up, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(FMath::Clamp(Class.CollisionRadius * 0.6f, 60.0f, 120.0f)), Params) && !Hit.bStartPenetrating &&
        (!bGround || Hit.ImpactNormal.Z < 0.6))
    {
        FVector Slide = FVector::VectorPlaneProject(RouteVelocity, Hit.ImpactNormal);
        if (bGround) Slide.Z = 0.0;
        Place = Here + (RouteVelocity * Hit.Time + Slide * (1.0 - Hit.Time)) * DeltaSeconds;
    }
    FVector Slope = FVector::UpVector;
    if (bGround)
    {
        // Wheels on the floor. People on the road are not part of it.
        const FVector Top = Place + FVector(0, 0, ModelBox.Min.Z + 180.0);
        for (int32 Try = 0; Try < 5 && GetWorld()->LineTraceSingleByChannel(Hit, Top, Top - FVector(0, 0, 1500.0), ECC_Pawn, Params); ++Try)
        {
            if (Cast<APawn>(Hit.GetActor())) { Params.AddIgnoredActor(Hit.GetActor()); continue; }
            const double Floor = Hit.ImpactPoint.Z - ModelBox.Min.Z;
            // It falls off a ledge, it does not jump down.
            Place.Z = Floor > Here.Z ? FMath::FInterpTo(Here.Z, Floor, DeltaSeconds, 14.0f) : FMath::Max(Floor, Here.Z - 900.0 * DeltaSeconds);
            if (Hit.ImpactNormal.Z > 0.6) Slope = Hit.ImpactNormal;
            break;
        }
    }
    const FQuat Lean = FQuat::Slerp(FQuat::FindBetweenNormals(FVector::UpVector, Frame.GetUnitAxis(EAxis::Z)),
        FQuat::FindBetweenNormals(FVector::UpVector, Slope), bGround ? FMath::Min(DeltaSeconds * 5.0f, 1.0f) : 1.0f);
    PlaceFrame(Place, Lean * Turn.Quaternion());
    return true;
}

// ---- Lamps and dials --------------------------------------------------------

void ARedFactionVehicleActor::SetHeadlamps(const bool bOn)
{
    if (bHeadlamps == bOn) return;
    bHeadlamps = bOn;
    if (!bOn)
    {
        for (USpotLightComponent* Lamp : Headlamps) if (Lamp) Lamp->DestroyComponent();
        Headlamps.Reset();
        return;
    }
    // Lamps close to one another shine as one beam.
    TArray<FVector> Beams;
    for (const FVector& Lamp : Lamps)
        if (!Beams.ContainsByPredicate([&Lamp](const FVector& Other) { return FVector::Dist(Lamp, Other) < 40.0; })) Beams.Add(Lamp);
    if (Beams.IsEmpty()) Beams.Add(FVector(ModelBox.Max.X, 0.0, ModelBox.GetCenter().Z));
    for (int32 Index = 0; Index < FMath::Min(Beams.Num(), 2); ++Index)
    {
        auto* Lamp = NewObject<USpotLightComponent>(this, NAME_None, RF_Transient);
        Lamp->SetMobility(EComponentMobility::Movable);
        Lamp->SetIntensityUnits(ELightUnits::Candelas);
        Lamp->SetIntensity(900.0f);
        Lamp->SetLightColor(FLinearColor(FColor(140, 215, 255)));
        Lamp->SetAttenuationRadius(4500.0f);
        Lamp->SetInnerConeAngle(16.0f);
        Lamp->SetOuterConeAngle(38.0f);
        Lamp->SetCastShadows(Index == 0);
        Lamp->SetVolumetricScatteringIntensity(2.0f);
        Lamp->SetupAttachment(GetRootComponent());
        Lamp->RegisterComponent();
        // The actor's own frame is the model's, which faces -Y.
        Lamp->SetRelativeLocationAndRotation(RedFactionVehiclePrivate::ModelTurn.UnrotateVector(Beams[Index] + FVector(12, 0, 0)),
            FRotator(-6.0, -90.0, 0.0));
        Headlamps.Add(Lamp);
    }
}

void ARedFactionVehicleActor::UpdateDials()
{
    if (!Dials || DialSections.IsEmpty()) return;
    const auto Shown = [](const FRedFactionVehicleWeapon& Weapon) { return Weapon.Rounds >= 0 ? Weapon.Rounds : Weapon.MaximumRounds; };
    const int32 Life = FMath::TruncToInt(CurrentClutterLife);
    // The tubes take turns; the lamp of the one that is ready burns.
    const FRedFactionVehicleWeapon& Tubes = SecondaryMuzzles.Num() > 1 ? Secondary : Primary;
    const int32 Ready = Tubes.WaitSeconds > 0.0f || Tubes.Rounds == 0 ? 0 : 1 + Tubes.NextMuzzle % 2;
    const FIntVector4 Now(Life, Shown(Primary), Shown(Secondary), Ready);
    if (Now == ShownDials) return;
    ShownDials = Now;
    const auto Gauge = [](const int32 Value, const int32 Maximum) { return FMath::Clamp(Value * 11 / FMath::Max(Maximum, 1), 0, 11); };
    TArray<FRedFactionMeshSection> Sections = DialSections;
    for (FRedFactionMeshSection& Section : Sections)
    {
        // Numbers on glass are light, those on a board are paint.
        Section.bAdditive = Section.bTransparent;
        FString Name = Section.TextureName;
        const int32 Value = Name.Contains(TEXT("armor")) ? Life : Name.Contains(TEXT("second")) ? Now.Z : Now.Y;
        const int32 Maximum = Name.Contains(TEXT("armor")) ? FMath::TruncToInt(MaximumClutterLife)
            : Name.Contains(TEXT("second")) ? Secondary.MaximumRounds : Primary.MaximumRounds;
        const FString Kind = Class.CockpitFilename.StartsWith(TEXT("fighter"), ESearchCase::IgnoreCase) ? TEXT("fighter01")
            : Class.CockpitFilename.StartsWith(TEXT("sub"), ESearchCase::IgnoreCase) ? TEXT("sub") : TEXT("apc");
        if (const int32 Digit = Name.Find(TEXT("_digit")); Digit != INDEX_NONE)
        {
            int32 Power = 1;
            for (int32 Place = FCString::Atoi(*Name.Mid(Digit + 6)); Place < (Name.Contains(TEXT("primary")) && Kind != TEXT("sub") ? 4 : 3); ++Place) Power *= 10;
            Section.TextureName = Kind + TEXT("_digits.vbm");
            Section.PreviewTextureFrameIndex = Value / Power % 10;
        }
        else if (Name.EndsWith(TEXT("_Bank.tga")))
        {
            const bool bLeft = Name.Contains(TEXT("_L_"));
            Section.TextureName = Kind + (bLeft ? TEXT("_lb.vbm") : TEXT("_rb.vbm"));
            Section.PreviewTextureFrameIndex = Ready == (bLeft ? 1 : 2) ? 0 : 1;
        }
        else
        {
            Section.TextureName = Kind + (Name.Contains(TEXT("armor")) ? TEXT("_armor.vbm") : Name.Contains(TEXT("second")) ? TEXT("_secondary.vbm") : TEXT("_primary.vbm"));
            Section.PreviewTextureFrameIndex = Gauge(Value, Maximum);
        }
    }
    FString Error;
    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(this, Dials, Sections, false, Error))
        UE_LOG(LogRedFactionVehicle, Warning, TEXT("No dials for %s: %s"), *Class.ClassName, *Error);
}

// ---- The gun of the jeep ----------------------------------------------------

void ARedFactionVehicleActor::LoadGun()
{
    FString Error;
    if (!URedFactionImportLibrary::LoadVirtualMesh(this, TEXT("fp_jgun.vcm"), GunModel, Error) ||
        !URedFactionImportLibrary::BuildFaithfulBoneSystem(GunModel, GunBones, Error) ||
        !URedFactionImportLibrary::LoadVirtualAnimation(this, TEXT("fp_jgun_idle.mvf"), GunRest, Error) ||
        !URedFactionImportLibrary::LoadVirtualAnimation(this, TEXT("fp_jgun_fire.mvf"), GunShot, Error))
    {
        UE_LOG(LogRedFactionVehicle, Warning, TEXT("No gun for %s: %s"), *Class.ClassName, *Error);
        return;
    }
    Gun = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
    Gun->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Gun->SetCastShadow(false);
    Gun->SetUsingAbsoluteLocation(true);
    Gun->SetUsingAbsoluteRotation(true);
    Gun->SetupAttachment(GetRootComponent());
    Gun->RegisterComponent();
    bGunMoving = true; // Paints the first pose.
    PoseGun(0.0f);
}

void ARedFactionVehicleActor::PoseGun(const float DeltaSeconds)
{
    if (!Gun || (!bFiring && !bGunMoving)) return;
    const bool bFirst = Gun->GetNumSections() == 0;
    GunSeconds = bFiring ? GunSeconds + DeltaSeconds : 0.0f;
    bGunMoving = bFiring;
    const FRedFactionAnimationAsset& Animation = bFiring ? GunShot : GunRest;
    FRedFactionFaithfulAnimationPlaybackSettings Playback;
    Playback.bLooping = true;
    FRedFactionFaithfulAnimationPose Pose;
    TArray<FRedFactionMeshSection> Sections;
    FString Error;
    bool bBuilt = URedFactionImportLibrary::SampleFaithfulRfaPose(GunBones, Animation, GunSeconds, Playback, Pose, Error) &&
        URedFactionImportLibrary::BuildSkinnedMeshSectionsFromFaithfulPose(GunModel, Animation, Pose, 0, true, Sections, Error);
    if (bBuilt && bFirst) bBuilt = URedFactionImportLibrary::BuildProceduralMeshFromSections(this, Gun, Sections, false, Error);
    else if (bBuilt)
    {
        TArray<int32> All;
        for (int32 Index = 0; Index < Sections.Num(); ++Index) All.Add(Index);
        bBuilt = URedFactionImportLibrary::UpdateProceduralMeshSections(this, Gun, Sections, All, false, Error);
    }
    if (!bBuilt)
    {
        UE_LOG(LogRedFactionVehicle, Warning, TEXT("The gun of %s has no pose: %s"), *Class.ClassName, *Error);
        Gun->DestroyComponent();
        Gun = nullptr;
    }
}

void ARedFactionVehicleActor::PlaceGun(const FVector& Eye, const FQuat& View)
{
    // weapons.tbl: $1st Person offset <0.192, 0.228, 0.885>, right, up and ahead.
    if (Gun) Gun->SetWorldLocationAndRotation(Eye + View.RotateVector(FVector(88.5, 19.2, 22.8)), View * RedFactionVehiclePrivate::ModelTurn);
}
