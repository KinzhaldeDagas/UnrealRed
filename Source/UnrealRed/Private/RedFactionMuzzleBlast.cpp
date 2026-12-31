#include "RedFactionMuzzleBlast.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"

namespace RedFactionMuzzleBlastPrivate
{
    bool bBlastEnabled = true;

    UMaterialInterface* LoadBlastMaterial(const TCHAR* Name)
    {
        return LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/RedFaction/Materials/%s.%s"), Name, Name));
    }
}

bool FRedFactionMuzzleBlast::IsEnabled() { return RedFactionMuzzleBlastPrivate::bBlastEnabled; }
void FRedFactionMuzzleBlast::SetEnabled(const bool bEnabled) { RedFactionMuzzleBlastPrivate::bBlastEnabled = bEnabled; }

void FRedFactionMuzzleBlast::ResetFromCommandLine()
{
    FString Value;
    FParse::Value(FCommandLine::Get(), TEXT("RFMuzzleFlash="), Value);
    SetEnabled(!Value.Equals(TEXT("Off"), ESearchCase::IgnoreCase) && !Value.Equals(TEXT("Original"), ESearchCase::IgnoreCase));
}

FRedFactionBlastStyle FRedFactionBlastStyle::Find(const FString& WeaponName)
{
    const FString Name = WeaponName.ToLower();
    const auto Has = [&Name](const TCHAR* Part) { return Name.Contains(Part, ESearchCase::CaseSensitive); };
    FRedFactionBlastStyle Style;
    const auto Make = [&Style](const ERedFactionBlastKind Kind, const int32 Petals, const float Star, const float Tongue, const int32 Jets,
        const float Jet, const int32 Sparks, const float Speed, const float Smoke, const float Heat)
    {
        Style.Kind = Kind; Style.Petals = Petals; Style.Star = Star; Style.Tongue = Tongue;
        Style.SideJets = Jets; Style.SideJet = Jet; Style.Sparks = Sparks; Style.SparkSpeed = Speed;
        Style.Smoke = Smoke; Style.Heat = Heat;
    };
    // Order matters: the scoped rifle is not the assault rifle, and missiles are no guns.
    if (Has(TEXT("missile")) || Has(TEXT("stick")) || Has(TEXT("flame")) || Has(TEXT("grenade")) || Has(TEXT("charge")) || Has(TEXT("shield"))) return Style;
    if (Has(TEXT("rail"))) Make(ERedFactionBlastKind::Energy, 7, 1.0f, 1.8f, 0, 0.0f, 10, 1500.0f, 0.25f, 0.35f);
    else if (Has(TEXT("rocket")) || Has(TEXT("cannon"))) Make(ERedFactionBlastKind::Launcher, 6, 1.0f, 1.1f, 0, 0.0f, 9, 700.0f, 1.0f, 0.3f);
    else if (Has(TEXT("shotgun"))) Make(ERedFactionBlastKind::Shotgun, 7, 1.0f, 1.15f, 0, 0.0f, 14, 1300.0f, 1.5f, 0.22f);
    else if (Has(TEXT("sniper")) || Has(TEXT("scope"))) Make(ERedFactionBlastKind::Rifle, 5, 0.8f, 0.9f, 2, 0.75f, 6, 1500.0f, 1.0f, 0.25f);
    else if (Has(TEXT("assault"))) Make(ERedFactionBlastKind::Rifle, 5, 1.45f, 1.3f, 3, 0.7f, 3, 1300.0f, 0.4f, 0.075f);
    else if (Has(TEXT("heavy")) || Has(TEXT("minigun")) || Has(TEXT("chaingun")) || Has(TEXT("jeep")) || Has(TEXT("vauss")))
        Make(ERedFactionBlastKind::Heavy, 6, 1.0f, 1.5f, 4, 0.55f, 4, 1500.0f, 0.4f, 0.05f);
    else if (Has(TEXT("machine pistol"))) Make(ERedFactionBlastKind::Automatic, 5, 1.3f, 1.0f, 0, 0.0f, 2, 1000.0f, 0.3f, 0.06f);
    else if (Has(TEXT("handgun"))) Make(ERedFactionBlastKind::Pistol, 5, 1.15f, 0.9f, 0, 0.0f, 3, 900.0f, 0.5f, 0.1f);
    return Style;
}

void FRedFactionMuzzleBlast::FBatch::Add(const FVector& Center, const FVector& Right, const FVector& Up, const FLinearColor& Color,
    const float Kind, const float Seed, const float Petals, const float Extra)
{
    Positions.Append({Center - Right + Up, Center + Right + Up, Center + Right - Up, Center - Right - Up});
    UV0.Append({FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0), FVector2D(0.0, 1.0)});
    for (int32 Corner = 0; Corner < 4; ++Corner)
    {
        UV1.Emplace(Kind, Seed);
        UV2.Emplace(Petals, Extra);
        Colors.Add(Color);
    }
}

void FRedFactionMuzzleBlast::Prepare()
{
    using namespace RedFactionMuzzleBlastPrivate;
    if (IsReady()) return;
    FireMaterial.Reset(LoadBlastMaterial(TEXT("M_RFUnrealMuzzleFire")));
    SmokeMaterial.Reset(LoadBlastMaterial(TEXT("M_RFUnrealGunSmoke")));
}

void FRedFactionMuzzleBlast::AddBeam(FBatch& Batch, const FVector& Start, const FVector& Along, const float Width, const FVector& Eye,
    const FLinearColor& Color, const float Kind, const float Seed, const bool bDischarge) const
{
    const FVector Center = Start + Along * 0.5;
    const FVector Side = FVector::CrossProduct(Along, Eye - Center).GetSafeNormal();
    // The bottom of the picture lies at the muzzle.
    if (!Side.IsNearlyZero()) Batch.Add(Center, Side * (Width * 0.5), Along * 0.5, Color, Kind, Seed, 0.0f, bDischarge ? 1.0f : 0.0f);
}

void FRedFactionMuzzleBlast::DrawFlame(const FRedFactionBlastShot& Shot, const FVector& Eye)
{
    if (Shot.Style.Kind == ERedFactionBlastKind::None || Shot.Width <= 0.0f || Shot.Muzzle.ContainsNaN()) return;
    FBatch& Batch = Fire[Shot.bHeldGun ? 1 : 0];
    FRandomStream Shape(static_cast<int32>(Shot.Seed));
    const float Age = FMath::Clamp(Shot.Age, 0.0f, 1.0f);
    // Gas leaves fast and burns out: it grows quickly, then dims.
    const float Grown = 0.72f + 0.28f * (1.0f - FMath::Square(1.0f - Age));
    const float Size = Shot.Width * Grown * Shape.FRandRange(0.86f, 1.14f);
    const float Seed = Shape.FRandRange(0.0f, 64.0f);
    FLinearColor Color = Shot.Tint;
    // Somebody else's gun right before the eye must not cover the picture.
    const float Near = Shot.bHeldGun ? 1.0f : FMath::Clamp((static_cast<float>(FVector::Dist(Eye, Shot.Muzzle)) - Size * 0.5f) / 80.0f, 0.0f, 1.0f);
    Color.A = (1.0f - 0.65f * Age) * Near;

    const FVector Forward = Shot.Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
    const FVector ToEye = (Eye - Shot.Muzzle).GetSafeNormal();
    FVector Right, Up;
    ToEye.FindBestAxisVectors(Up, Right);
    const float Roll = Shot.bFixedRoll ? UE_HALF_PI : Shape.FRandRange(0.0f, UE_TWO_PI);
    const FVector Across = Right * FMath::Cos(Roll) + Up * FMath::Sin(Roll);
    const FVector Above = Up * FMath::Cos(Roll) - Right * FMath::Sin(Roll);
    // The star is what one sees along the barrel, from either end.
    const float Facing = static_cast<float>(FMath::Abs(Forward | ToEye));
    const bool bDischarge = Shot.Style.Kind == ERedFactionBlastKind::Energy;
    const float Half = Size * 0.5f * Shot.Style.Star * FMath::Lerp(0.6f, 1.0f, Facing);
    Batch.Add(Shot.Muzzle + Forward * (Size * 0.06), Across * Half, Above * Half, Color, 0.0f, Seed, Shot.Style.Petals, bDischarge ? 1.0f : 0.0f);

    if (Shot.Style.Tongue > 0.0f)
        AddBeam(Batch, Shot.Muzzle - Forward * (Size * 0.04), Forward * (Size * Shot.Style.Tongue), Size * 0.42f, Eye, Color, 1.0f, Seed + 3.0f, bDischarge);

    // Gas from a muzzle brake: left and right first, then up.
    FVector Side = FVector::CrossProduct(FVector::UpVector, Forward).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
    const FVector Top = FVector::CrossProduct(Forward, Side);
    for (int32 Jet = 0; Jet < Shot.Style.SideJets; ++Jet)
    {
        const FVector Out = Shot.Style.SideJets == 4 ? (Jet & 1 ? -Side : Side) * 0.75 + (Jet & 2 ? -Top : Top) * 0.65
            : Jet == 2 ? Top : Jet == 1 ? -Side : Side;
        const float Length = Size * Shot.Style.SideJet * Shape.FRandRange(0.7f, 1.1f);
        AddBeam(Batch, Shot.Muzzle, (Out + Forward * 0.45).GetSafeNormal() * Length, Length * 0.4f, Eye,
            FLinearColor(Color.R, Color.G, Color.B, Color.A * 0.8f), 1.0f, Seed + 7.0f * (Jet + 1), bDischarge);
    }
}

void FRedFactionMuzzleBlast::Throw(const FRedFactionBlastShot& Shot, const FVector& ShooterVelocity)
{
    if (Shot.Style.Kind == ERedFactionBlastKind::None || Shot.Muzzle.ContainsNaN() || Shot.Direction.ContainsNaN()) return;
    const FVector Forward = Shot.Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
    const float Scale = FMath::Clamp(Shot.Width / 40.0f, 0.6f, 2.0f);
    const int32 Count = FMath::Min(Shot.Style.Sparks, MaximumSparks - Sparks.Num());
    for (int32 Index = 0; Index < Count; ++Index)
    {
        FSpark& Spark = Sparks.AddDefaulted_GetRef();
        Spark.Position = Shot.Muzzle;
        Spark.Velocity = Random.VRandCone(Forward, FMath::DegreesToRadians(Shot.Style.Kind == ERedFactionBlastKind::Shotgun ? 20.0f : 13.0f))
            * (Shot.Style.SparkSpeed * Random.FRandRange(0.35f, 1.0f)) + ShooterVelocity;
        Spark.Tint = Shot.Tint;
        Spark.Seconds = Random.FRandRange(0.06f, 0.22f);
        Spark.bDischarge = Shot.Style.Kind == ERedFactionBlastKind::Energy;
        Spark.Width = Random.FRandRange(0.5f, 1.0f) * Scale * (Spark.bDischarge ? 0.5f : 1.0f);
        Spark.bHeldGun = Shot.bHeldGun;
    }
    if (Shot.Style.Smoke <= 0.0f) return;
    const int32 Wanted = Shot.Style.Smoke >= 1.0f ? 3 : 1;
    for (int32 Index = 0; Index < Wanted; ++Index)
    {
        // The newest smoke matters most.
        if (Puffs.Num() >= MaximumPuffs) Puffs.RemoveAt(0, 1, EAllowShrinking::No);
        FPuff& Puff = Puffs.AddDefaulted_GetRef();
        Puff.Position = Shot.Muzzle + Forward * (4.0f + 7.0f * Index);
        Puff.Velocity = Random.VRandCone(Forward, 0.35f) * (Random.FRandRange(130.0f, 260.0f) * (1.0f + 0.6f * Index)) + ShooterVelocity;
        Puff.Seconds = Random.FRandRange(0.55f, 0.95f) * (0.8f + 0.4f * FMath::Min(Shot.Style.Smoke, 2.5f));
        Puff.Radius = Random.FRandRange(2.5f, 4.0f) * Scale;
        Puff.Growth = Random.FRandRange(14.0f, 24.0f) * (0.7f + 0.5f * Shot.Style.Smoke);
        // Rapid fire lays many thin puffs over each other.
        Puff.Opacity = Shot.Style.Kind == ERedFactionBlastKind::Energy ? 0.13f : FMath::Min(0.28f + 0.14f * Shot.Style.Smoke, 0.46f);
        Puff.Seed = Random.FRandRange(0.0f, 64.0f);
        Puff.Roll = Random.FRandRange(0.0f, UE_TWO_PI);
        Puff.Turn = Random.FRandRange(-0.9f, 0.9f);
        Puff.bHeldGun = Shot.bHeldGun;
    }
}

void FRedFactionMuzzleBlast::AddWisp(const FVector& Muzzle, const bool bHeldGun, const float Strength)
{
    if (Puffs.Num() >= MaximumPuffs || Muzzle.ContainsNaN()) return;
    FPuff& Puff = Puffs.AddDefaulted_GetRef();
    Puff.Position = Muzzle;
    Puff.Velocity = FVector(Random.FRandRange(-4.0f, 4.0f), Random.FRandRange(-4.0f, 4.0f), Random.FRandRange(16.0f, 26.0f));
    Puff.Seconds = Random.FRandRange(0.7f, 1.2f);
    Puff.Radius = 0.7f;
    Puff.Growth = 5.0f;
    Puff.Opacity = 0.45f * FMath::Clamp(Strength, 0.0f, 1.0f);
    Puff.Seed = Random.FRandRange(0.0f, 64.0f);
    Puff.Roll = Random.FRandRange(0.0f, UE_TWO_PI);
    Puff.Turn = Random.FRandRange(-1.2f, 1.2f);
    Puff.bHeldGun = bHeldGun;
}

void FRedFactionMuzzleBlast::DrawLayer(UObject* Context, const int32 Index, FBatch& Batch, UMaterialInterface* Material)
{
    FLayer& Layer = Layers[Index];
    UProceduralMeshComponent* Mesh = Layer.Mesh.Get();
    const int32 Quads = Batch.Positions.Num() / 4;
    if (Quads == 0)
    {
        if (Mesh && Mesh->IsVisible()) Mesh->SetVisibility(false);
        return;
    }
    if (!Mesh)
    {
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
        Mesh = NewObject<UProceduralMeshComponent>(Holder.Get());
        Mesh->SetupAttachment(Holder->GetRootComponent());
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
        Mesh->SetVisibleInRayTracing(false);
        Mesh->SetReceivesDecals(false);
        Mesh->bAffectDistanceFieldLighting = false;
        Mesh->bUseAsyncCooking = false;
        // Smoke in front of a flash would otherwise be drawn in any order.
        Mesh->SetTranslucentSortPriority(Index < 2 ? 1 : 0);
        if (Index & 1) Mesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
        Mesh->RegisterComponent();
        Layer.Mesh = Mesh;
        Layer.Capacity = 0;
    }
    const bool bGrow = Quads > Layer.Capacity;
    if (bGrow) Layer.Capacity = FMath::RoundUpToPowerOfTwo(FMath::Max(Quads, 16));
    // Quads that are not needed this frame have no area, which spares the mesh a rebuild.
    const FVector Spare = Batch.Positions[0];
    while (Batch.Positions.Num() < Layer.Capacity * 4)
    {
        Batch.Positions.Add(Spare);
        Batch.UV0.Add(FVector2D::ZeroVector);
        Batch.UV1.Add(FVector2D::ZeroVector);
        Batch.UV2.Add(FVector2D::ZeroVector);
        Batch.Colors.Add(FLinearColor::Transparent);
    }
    if (bGrow)
    {
        TArray<int32> Indices;
        for (int32 Quad = 0; Quad < Layer.Capacity; ++Quad)
            for (const int32 Corner : {0, 1, 2, 0, 2, 3}) Indices.Add(Quad * 4 + Corner);
        Mesh->CreateMeshSection_LinearColor(0, Batch.Positions, Indices, {}, Batch.UV0, Batch.UV1, Batch.UV2, {}, Batch.Colors, {}, false, false);
        Mesh->SetMaterial(0, Material);
    }
    else
    {
        Mesh->UpdateMeshSection_LinearColor(0, Batch.Positions, {}, Batch.UV0, Batch.UV1, Batch.UV2, {}, Batch.Colors, {}, false);
    }
    if (!Mesh->IsVisible()) Mesh->SetVisibility(true);
}

void FRedFactionMuzzleBlast::Present(UObject* Context, const FVector& Eye, const FRotator& View, float Step)
{
    Step = FMath::Clamp(Step, 0.0f, 0.1f);
    LastFlameQuads = (Fire[0].Positions.Num() + Fire[1].Positions.Num()) / 4;
    for (int32 Index = Sparks.Num() - 1; Index >= 0; --Index)
    {
        FSpark& Spark = Sparks[Index];
        // A streak covers the way of about one frame.
        const float Left = 1.0f - Spark.Age / Spark.Seconds;
        const FVector Trail = Spark.Velocity * 0.014;
        FLinearColor Color = Spark.Tint;
        Color.A = Left;
        AddBeam(Fire[Spark.bHeldGun ? 1 : 0], Spark.Position, Trail, Spark.Width, Eye, Color, 2.0f, 0.0f, Spark.bDischarge);
        Spark.Position += Spark.Velocity * Step;
        Spark.Velocity = Spark.Velocity * FMath::Exp(-3.5f * Step) + FVector(0, 0, -600.0 * Step);
        Spark.Age += Step;
        if (Spark.Age >= Spark.Seconds) Sparks.RemoveAtSwap(Index);
    }

    FBatch Smoke[2];
    // The far ones first.
    Puffs.StableSort([&Eye](const FPuff& A, const FPuff& B)
        { return FVector::DistSquared(A.Position, Eye) > FVector::DistSquared(B.Position, Eye); });
    const FVector Right = FRotationMatrix(View).GetUnitAxis(EAxis::Y), Up = FRotationMatrix(View).GetUnitAxis(EAxis::Z);
    for (FPuff& Puff : Puffs)
    {
        const float T = Puff.Age / Puff.Seconds;
        const float Radius = Puff.Radius + Puff.Growth * FMath::Sqrt(T);
        const float Roll = Puff.Roll + Puff.Turn * Puff.Age;
        const float Distance = static_cast<float>(FVector::Dist(Puff.Position, Eye));
        // Smoke right before the eye must not cover the picture.
        const float Near = Puff.bHeldGun ? 1.0f : FMath::Clamp((Distance - Radius) / 60.0f, 0.0f, 1.0f);
        const float Opacity = Puff.Opacity * FMath::Min(T * 12.0f, 1.0f) * FMath::Square(1.0f - T) * Near;
        Smoke[Puff.bHeldGun ? 1 : 0].Add(Puff.Position, (Right * FMath::Cos(Roll) + Up * FMath::Sin(Roll)) * Radius,
            (Up * FMath::Cos(Roll) - Right * FMath::Sin(Roll)) * Radius, FLinearColor(1.0f, 1.0f, 1.0f, Opacity),
            0.0f, Puff.Seed, T, Puff.bHeldGun ? 0.0f : 12.0f);
        Puff.Velocity = Puff.Velocity * FMath::Exp(-5.0f * Step) + FVector(0, 0, 45.0 * Step);
        Puff.Position += Puff.Velocity * Step;
        Puff.Age += Step;
    }
    Puffs.RemoveAll([](const FPuff& Puff) { return Puff.Age >= Puff.Seconds; });

    if (IsReady())
        for (int32 Index = 0; Index < 2; ++Index)
        {
            DrawLayer(Context, Index, Fire[Index], FireMaterial.Get());
            DrawLayer(Context, Index + 2, Smoke[Index], SmokeMaterial.Get());
        }
    Fire[0] = FBatch();
    Fire[1] = FBatch();
}

void FRedFactionMuzzleBlast::Clear()
{
    Sparks.Reset();
    Puffs.Reset();
    Fire[0] = FBatch();
    Fire[1] = FBatch();
    LastFlameQuads = 0;
    for (FLayer& Layer : Layers) if (UProceduralMeshComponent* Mesh = Layer.Mesh.Get()) Mesh->SetVisibility(false);
}
