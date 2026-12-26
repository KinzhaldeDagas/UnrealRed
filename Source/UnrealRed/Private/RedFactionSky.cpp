#include "RedFactionSky.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportTypes.h"

namespace
{
    bool GRealSky = true;
    bool GDayNightCycle = true;
    bool GClouds = true;
    float GDayMinutes = 24.0f;
    float GClockShift = 0.0f;

    // Far outside every level, so the level always covers it.
    constexpr double DomeRadiusCentimeters = 2000000.0;
    // Bright enough that the air scatters the brightness RF painted.
    constexpr float SunIlluminance = 6.0f;
    constexpr float MoonIlluminance = 0.12f;
    constexpr double OutdoorSkyArea = 2.0e6;

    struct FSkyAir
    {
        FLinearColor Rayleigh;
        float RayleighScale;
        FLinearColor Mie;
        float MieScale;
        FLinearColor MieAbsorption;
        float MieAbsorptionScale;
        float MieAnisotropy;
        FLinearColor CloudTint;
        float CloudCover;
        FColor Ground;
    };

    // Every level lies on Mars, whatever colour its painted sky had. Dust, not
    // gas, colours that air: tan by day, blue only right around the low sun.
    const FSkyAir MarsAir{FLinearColor(1.0f, 0.60f, 0.30f), 0.022f,
        FLinearColor(1.0f, 0.72f, 0.45f), 0.012f,
        FLinearColor(0.15f, 0.42f, 1.0f), 0.004f, 0.72f,
        FLinearColor(0.80f, 0.56f, 0.38f), 0.32f, FColor(150, 92, 58)};
}

namespace
{
    // The tan of RF's Sandstorm_side.tga, as bright as the sky behind it.
    FLinearColor DustColor(const FRedFactionSkyMoment& Moment)
    {
        return FLinearColor(0.53f, 0.285f, 0.122f) * (0.50f * Moment.Daylight * (1.0f - 0.85f * Moment.Dusk)) +
        FLinearColor(0.27f, 0.066f, 0.013f) * Moment.Dusk +
        FLinearColor(0.004f, 0.004f, 0.006f);
    }
}

bool FRedFactionSky::IsPaintedSkyTexture(const FString& TextureName)
{
    const FString Name = FPaths::GetBaseFilename(TextureName).ToLower();
    return Name.StartsWith(TEXT("sky_")) || Name.StartsWith(TEXT("redsky")) ||
        Name.StartsWith(TEXT("sandstorm")) || Name.StartsWith(TEXT("starbox")) ||
        Name.StartsWith(TEXT("starfield")) || Name.StartsWith(TEXT("lightcorona_skybox")) ||
        Name == TEXT("bluemist");
}

ERedFactionSkyKind FRedFactionSky::ResolveKind(const TArray<FRedFactionMeshSection>& PaintedSky)
{
    ERedFactionSkyKind Kind = ERedFactionSkyKind::None;
    for (const FRedFactionMeshSection& Section : PaintedSky)
    {
        const FString Name = FPaths::GetBaseFilename(Section.TextureName).ToLower();
        if (Name.StartsWith(TEXT("starbox"))) return ERedFactionSkyKind::Space;
        if (Name.StartsWith(TEXT("starfield")) || Name.StartsWith(TEXT("sky_night")) ||
            Name.StartsWith(TEXT("sky_space"))) return ERedFactionSkyKind::MarsNight;
        if (Name.StartsWith(TEXT("sky_tower")) || Name.StartsWith(TEXT("redsky")))
            Kind = ERedFactionSkyKind::MarsDusk;
        else if (Name.StartsWith(TEXT("sandstorm"))) Kind = ERedFactionSkyKind::MarsDay;
        else if (Name.StartsWith(TEXT("sky_blu"))) Kind = ERedFactionSkyKind::MarsMorning;
    }
    return Kind;
}

float FRedFactionSky::StartHour(const ERedFactionSkyKind Kind)
{
    switch (Kind)
    {
    case ERedFactionSkyKind::MarsDusk: return 17.4f;
    case ERedFactionSkyKind::MarsMorning: return 10.0f;
    case ERedFactionSkyKind::MarsNight: return 22.0f;
    default: return 14.5f;
    }
}

FRedFactionSkyMoment FRedFactionSky::Resolve(const ERedFactionSkyKind Kind, const float Hour)
{
    FRedFactionSkyMoment Moment;
    Moment.Hour = FMath::Fmod(FMath::Fmod(Hour, 24.0f) + 24.0f, 24.0f);
    // The sun rises at 6, stands highest at 12 and sets at 18. In the afternoon
    // it comes from where the levels' fixed sun used to stand.
    const double Turn = (Moment.Hour - 6.0) / 24.0 * UE_DOUBLE_TWO_PI;
    const FVector East = FVector(1.0, -1.0, 0.0).GetSafeNormal();
    const FVector Noon = FVector(0.36, 0.36, 0.86).GetSafeNormal();
    Moment.ToSun = East * FMath::Cos(Turn) + Noon * FMath::Sin(Turn);
    Moment.ToMoon = FQuat(East, FMath::DegreesToRadians(14.0)).RotateVector(-Moment.ToSun);
    if (Kind == ERedFactionSkyKind::Space)
    {
        // No air, no day: the stars always shine and so does the sun.
        Moment.ToLight = Moment.ToSun = FVector(-0.5, 0.5, 0.7).GetSafeNormal();
        Moment.Stars = 1.0f;
        return Moment;
    }

    const float SunHeight = Moment.ToSun.Z;
    const float Sun = FMath::SmoothStep(-0.02f, 0.30f, SunHeight);
    const float Moon = FMath::SmoothStep(0.12f, 0.35f, static_cast<float>(-SunHeight));
    Moment.Dusk = FMath::Exp(-FMath::Square((SunHeight - 0.06f) / 0.17f));
    const float Daylight = FMath::SmoothStep(-0.18f, 0.25f, SunHeight);
    Moment.bMoonlight = SunHeight < -0.12f;
    Moment.ToLight = Moment.bMoonlight ? Moment.ToMoon : Moment.ToSun;
    Moment.LightScale = Moment.bMoonlight ? 0.22f * Moon : Sun;
    Moment.AmbientScale = FMath::Lerp(0.55f, 1.0f, Daylight);
    Moment.Daylight = Daylight;
    Moment.Stars = 1.0f - FMath::SmoothStep(-0.22f, -0.02f, SunHeight);

    const FLinearColor High = FLinearColor(1.0f, 0.88f, 0.72f);
    const FLinearColor Low = FLinearColor(1.0f, 0.66f, 0.46f);
    Moment.LightTint = Moment.bMoonlight ? FLinearColor(0.55f, 0.70f, 1.0f)
        : FMath::Lerp(Low, High, FMath::SmoothStep(0.02f, 0.45f, SunHeight));
    // The low sun still lights the air.
    Moment.Illuminance = Moment.bMoonlight ? MoonIlluminance * Moon
        : SunIlluminance * (1.0f - 0.72f * Moment.Dusk);
    Moment.PaintedShare = FMath::Lerp(0.14f, 0.35f, Daylight);
    return Moment;
}

TSet<int32> FRedFactionSky::ResolveOutdoorRooms(const TArray<FRedFactionMeshSection>& Sections)
{
    TMap<int32, double> Area;
    for (const FRedFactionMeshSection& Section : Sections)
    {
        const TArray<FVector>& P = Section.Positions;
        for (int32 T = 0; Section.bShowSky && T + 2 < Section.Indices.Num(); T += 3)
        {
            const int32 A = Section.Indices[T], B = Section.Indices[T + 1], C = Section.Indices[T + 2];
            if (P.IsValidIndex(A) && P.IsValidIndex(B) && P.IsValidIndex(C))
                Area.FindOrAdd(Section.SourceRoomIndex) += FVector::CrossProduct(P[B] - P[A], P[C] - P[A]).Size() * 0.5;
        }
    }
    TSet<int32> Rooms;
    for (const TPair<int32, double>& Room : Area) if (Room.Value >= OutdoorSkyArea) Rooms.Add(Room.Key);
    return Rooms;
}

TArray<FVector4> FRedFactionSky::ResolveRim(const TArray<FRedFactionMeshSection>& Sections)
{
    // Rock meets sky where a sky opening ends without another one beside it.
    struct FEdge { FVector A, B, Inward; int32 Uses = 0; };
    TMap<int32, double> RoomArea;
    TMap<TPair<FIntVector, FIntVector>, FEdge> Edges;
    const auto Key = [](const FVector& P) { return FIntVector(FMath::RoundToInt(P.X / 2.0), FMath::RoundToInt(P.Y / 2.0), FMath::RoundToInt(P.Z / 2.0)); };
    const auto Before = [](const FIntVector& L, const FIntVector& R)
    {
        return L.X != R.X ? L.X < R.X : L.Y != R.Y ? L.Y < R.Y : L.Z < R.Z;
    };
    const auto Area = [](const FRedFactionMeshSection& Section, const int32 T)
    {
        const TArray<FVector>& P = Section.Positions;
        return FVector::CrossProduct(P[Section.Indices[T + 1]] - P[Section.Indices[T]],
            P[Section.Indices[T + 2]] - P[Section.Indices[T]]).Size() * 0.5;
    };
    const auto Visit = [&Sections](const auto& Do)
    {
        for (const FRedFactionMeshSection& Section : Sections)
        {
            for (int32 T = 0; Section.bShowSky && T + 2 < Section.Indices.Num(); T += 3)
            {
                if (Section.Positions.IsValidIndex(Section.Indices[T]) &&
                    Section.Positions.IsValidIndex(Section.Indices[T + 1]) &&
                    Section.Positions.IsValidIndex(Section.Indices[T + 2])) Do(Section, T);
            }
        }
    };
    Visit([&](const FRedFactionMeshSection& Section, const int32 T)
    {
        RoomArea.FindOrAdd(Section.SourceRoomIndex) += Area(Section, T);
    });
    Visit([&](const FRedFactionMeshSection& Section, const int32 T)
    {
        // A skylight or a window is no place for blowing dust.
        if (RoomArea[Section.SourceRoomIndex] < OutdoorSkyArea) return;
        for (int32 Side = 0; Side < 3; ++Side)
        {
            const FVector A = Section.Positions[Section.Indices[T + Side]];
            const FVector B = Section.Positions[Section.Indices[T + (Side + 1) % 3]];
            FIntVector KA = Key(A), KB = Key(B);
            if (KA == KB) continue;
            if (Before(KB, KA)) Swap(KA, KB);
            FEdge& Edge = Edges.FindOrAdd({KA, KB});
            Edge.A = A;
            Edge.B = B;
            const FVector C = Section.Positions[Section.Indices[T + (Side + 2) % 3]];
            const FVector Along = (B - A).GetSafeNormal();
            Edge.Inward = ((C - A) - Along * FVector::DotProduct(C - A, Along)).GetSafeNormal();
            ++Edge.Uses;
        }
    });

    double Length = 0.0;
    for (const auto& Entry : Edges) if (Entry.Value.Uses == 1) Length += FVector::Dist(Entry.Value.A, Entry.Value.B);
    TArray<FVector4> Rim;
    if (Length <= 0.0) return Rim;
    constexpr int32 MostPuffs = 160;
    const double Radius = FMath::Clamp(Length / MostPuffs * 1.5, 540.0, 1200.0);
    for (const auto& Entry : Edges)
    {
        if (Entry.Value.Uses != 1) continue;
        const FVector Along = Entry.Value.B - Entry.Value.A;
        const int32 Steps = FMath::Max(1, FMath::CeilToInt(Along.Size() / (Radius * 0.6)));
        for (int32 Step = 0; Step < Steps && Rim.Num() < MostPuffs; ++Step)
        {
            // Out in the open a little and lower, so that it rolls over the edge.
            const FVector Point = Entry.Value.A + Along * ((Step + 0.5) / Steps) +
                Entry.Value.Inward * (Radius * 0.35) - FVector(0.0, 0.0, Radius * 0.12);
            if (!Rim.ContainsByPredicate([&](const FVector4& Other)
                { return FVector::DistSquared(FVector(Other), Point) < FMath::Square(Radius * 0.6); }))
            {
                Rim.Add(FVector4(Point, Radius * (0.85 + 0.35 * FMath::Frac(Rim.Num() * 0.618))));
            }
        }
    }
    return Rim;
}

bool FRedFactionSky::IsEnabled() { return GRealSky; }
void FRedFactionSky::SetEnabled(const bool bEnabled) { GRealSky = bEnabled; }
bool FRedFactionSky::IsCycleEnabled() { return GDayNightCycle; }
void FRedFactionSky::SetCycleEnabled(const bool bEnabled) { GDayNightCycle = bEnabled; }
bool FRedFactionSky::AreCloudsEnabled() { return GClouds; }
void FRedFactionSky::SetCloudsEnabled(const bool bEnabled) { GClouds = bEnabled; }
float FRedFactionSky::DayMinutes() { return GDayMinutes; }
void FRedFactionSky::SetDayMinutes(const float Minutes)
{
    GDayMinutes = FMath::IsFinite(Minutes) ? FMath::Clamp(Minutes, 1.0f, 120.0f) : 24.0f;
}
float FRedFactionSky::ClockShift() { return GClockShift; }
void FRedFactionSky::SetClockShift(const float Hours)
{
    GClockShift = FMath::IsFinite(Hours) ? FMath::Fmod(Hours, 24.0f) : 0.0f;
}

void FRedFactionSky::ResetFromCommandLine()
{
    const auto IsOn = [](const TCHAR* Name)
    {
        FString Value;
        FParse::Value(FCommandLine::Get(), Name, Value);
        return !Value.Equals(TEXT("Off"), ESearchCase::IgnoreCase);
    };
    GRealSky = IsOn(TEXT("RFRealSky="));
    GDayNightCycle = IsOn(TEXT("RFDayNight="));
    GClouds = IsOn(TEXT("RFClouds="));
    GClockShift = 0.0f;
    float Minutes = 24.0f;
    FParse::Value(FCommandLine::Get(), TEXT("RFDayMinutes="), Minutes);
    SetDayMinutes(Minutes);
}

ARedFactionSkyActor::ARedFactionSkyActor()
{
    PrimaryActorTick.bCanEverTick = false;
    SetReplicates(false);
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    RootComponent->SetMobility(EComponentMobility::Movable);

    Dome = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Dome"));
    Dome->SetupAttachment(RootComponent);
    Dome->SetUsingAbsoluteLocation(true);
    Dome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Dome->SetGenerateOverlapEvents(false);
    Dome->SetCanEverAffectNavigation(false);
    Dome->SetCastShadow(false);
    Dome->SetReceivesDecals(false);
    Dome->bVisibleInRayTracing = false;
    Dome->bAffectDynamicIndirectLighting = false;
    Dome->bAffectDistanceFieldLighting = false;

    Clouds = CreateDefaultSubobject<UVolumetricCloudComponent>(TEXT("Clouds"));
    Clouds->SetupAttachment(RootComponent);

    RimDust = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("RimDust"));
    RimDust->SetupAttachment(RootComponent);
    RimDust->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    RimDust->SetGenerateOverlapEvents(false);
    RimDust->SetCanEverAffectNavigation(false);
    RimDust->SetCastShadow(false);
    RimDust->SetReceivesDecals(false);
    RimDust->bVisibleInRayTracing = false;
    RimDust->bAffectDynamicIndirectLighting = false;
    RimDust->bAffectDistanceFieldLighting = false;
    RimDust->SetVisibility(false);
}

bool ARedFactionSkyActor::Configure(
    const ERedFactionSkyKind InKind, ASkyAtmosphere* InAtmosphere, const double GroundHeight)
{
    Kind = InKind;
    UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EngineSky/SM_SkySphere.SM_SkySphere"));
    UMaterialInterface* SkyMaterial = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/RedFaction/Materials/M_RFUnrealSky.M_RFUnrealSky"));
    UMaterialInterface* CloudParent = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/RedFaction/Materials/M_RFUnrealCloud.M_RFUnrealCloud"));
    if (Kind == ERedFactionSkyKind::None || !Sphere || !SkyMaterial || !CloudParent)
    {
        return false;
    }

    Dome->SetStaticMesh(Sphere);
    Dome->SetWorldScale3D(FVector(DomeRadiusCentimeters / FMath::Max(Sphere->GetBounds().SphereRadius, 1.0)));
    DomeMaterial = UMaterialInstanceDynamic::Create(SkyMaterial, this);
    Dome->SetMaterial(0, DomeMaterial);
    CloudMaterial = UMaterialInstanceDynamic::Create(CloudParent, this);

    const FSkyAir& Air = MarsAir;
    CloudMaterial->SetVectorParameterValue(TEXT("CloudTint"), Air.CloudTint);
    CloudMaterial->SetScalarParameterValue(TEXT("CloudCover"),
        Kind == ERedFactionSkyKind::MarsDusk ? Air.CloudCover * 0.8f : Air.CloudCover);
    Clouds->SetLayerBottomAltitude(2.5f);
    Clouds->SetLayerHeight(3.5f);
    Clouds->SetTracingMaxDistance(18.0f);
    Clouds->SetTracingStartMaxDistance(36.0f);
    Clouds->SetViewSampleCountScale(0.8f);
    Clouds->SetReflectionViewSampleCountScale(0.3f);
    Clouds->SetShadowViewSampleCountScale(0.8f);
    Clouds->SetStopTracingTransmittanceThreshold(0.03f);
    Clouds->SetMaterial(CloudMaterial);

    if (USkyAtmosphereComponent* Atmosphere = InAtmosphere ? InAtmosphere->GetComponent() : nullptr)
    {
        // Measured from below the level, or a deep level lies under the ground.
        InAtmosphere->SetActorLocation(FVector(0.0, 0.0, GroundHeight));
        Atmosphere->TransformMode = ESkyAtmosphereTransformMode::PlanetTopAtComponentTransform;
        Atmosphere->SetGroundAlbedo(Air.Ground);
        Atmosphere->SetRayleighScatteringScale(Air.RayleighScale);
        Atmosphere->SetRayleighScattering(Air.Rayleigh);
        Atmosphere->SetMieScatteringScale(Air.MieScale);
        Atmosphere->SetMieScattering(Air.Mie);
        Atmosphere->SetMieAbsorptionScale(Air.MieAbsorptionScale);
        Atmosphere->SetMieAbsorption(Air.MieAbsorption);
        Atmosphere->SetMieAnisotropy(Air.MieAnisotropy);
        // The air between player and wall is the level's own fog.
        Atmosphere->SetAerialPespectiveViewDistanceScale(0.0f);
        Atmosphere->MarkRenderStateDirty();
    }
    return true;
}

void ARedFactionSkyActor::Present(
    const FRedFactionSkyMoment& Moment, const FVector& ViewLocation, const FQuat& StarRotation, const bool bSeen)
{
    if (!DomeMaterial) return;
    Dome->SetVisibility(bSeen);
    const bool bAir = Kind != ERedFactionSkyKind::Space;
    const bool bClouds = bSeen && bAir && FRedFactionSky::AreCloudsEnabled();
    if (Clouds->IsVisible() != bClouds) Clouds->SetVisibility(bClouds);
    if (!bSeen)
    {
        PresentRimDust(Moment, false);
        return;
    }

    Dome->SetWorldLocation(ViewLocation);
    const auto Direction = [](const FVector& V) { return FLinearColor(V.X, V.Y, V.Z, 0.0f); };
    DomeMaterial->SetVectorParameterValue(TEXT("ToSun"), Direction(Moment.ToSun));
    DomeMaterial->SetVectorParameterValue(TEXT("ToMoon"), Direction(Moment.ToMoon));
    DomeMaterial->SetVectorParameterValue(TEXT("SunColor"), Moment.LightTint * (bAir ? 14.0f : 30.0f));
    DomeMaterial->SetScalarParameterValue(TEXT("Stars"), Moment.Stars);
    DomeMaterial->SetScalarParameterValue(TEXT("Air"), bAir ? 1.0f : 0.0f);
    DomeMaterial->SetScalarParameterValue(TEXT("Dusk"), Moment.Dusk);
    // The colours RF painted on sky_towersky.
    const FLinearColor DuskLow(0.78f, 0.235f, 0.016f);
    DomeMaterial->SetVectorParameterValue(TEXT("DuskLow"), DuskLow);
    DomeMaterial->SetVectorParameterValue(TEXT("Desert"), DustColor(Moment) * 0.8f);
    CloudMaterial->SetVectorParameterValue(TEXT("CloudTint"),
        FMath::Lerp(MarsAir.CloudTint, FLinearColor(0.95f, 0.30f, 0.08f), Moment.Dusk * 0.9f));
    CloudMaterial->SetVectorParameterValue(TEXT("CloudGlow"), DuskLow * (0.10f * Moment.Dusk) +
        (FLinearColor(0.05f, 0.034f, 0.022f)) * Moment.Daylight +
        FLinearColor(0.0035f, 0.0045f, 0.007f));
    DomeMaterial->SetVectorParameterValue(TEXT("DuskHigh"),
        FLinearColor(0.105f, 0.013f, 0.010f));
    PresentRimDust(Moment, true);
    // The stars turn with the hour, as sun and moon do.
    const FQuat Wheel = bAir
        ? FQuat(FVector(0.6, 0.6, -0.5).GetSafeNormal(), Moment.Hour / 24.0 * UE_DOUBLE_TWO_PI)
        : StarRotation.Inverse();
    DomeMaterial->SetVectorParameterValue(TEXT("StarTurn"),
        FLinearColor(Wheel.X, Wheel.Y, Wheel.Z, Wheel.W));
}

void ARedFactionSkyActor::SetRim(const TArray<FVector4>& Points)
{
    RimDust->ClearInstances();
    RimDust->SetVisibility(false);
    if (Kind == ERedFactionSkyKind::Space || Points.IsEmpty()) return;
    UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    UMaterialInterface* Parent = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/RedFaction/Materials/M_RFUnrealRimDust.M_RFUnrealRimDust"));
    // RF's own drifting clouds give the dust its shape. They repeat seamlessly.
    UTexture2D* Shape = nullptr;
    bool bHasAlpha = false;
    FString Resolved, Error;
    if (!Ball || !Parent || !URedFactionImportLibrary::LoadVirtualTexturePreview(
            this, TEXT("red_clouds1.tga"), Shape, bHasAlpha, Resolved, Error) || !Shape || !bHasAlpha) return;
    RimMaterial = UMaterialInstanceDynamic::Create(Parent, this);
    RimMaterial->SetTextureParameterValue(TEXT("DustShape"), Shape);
    RimDust->SetStaticMesh(Ball);
    RimDust->SetMaterial(0, RimMaterial);
    RimDust->SetNumCustomDataFloats(4);
    for (const FVector4& Point : Points)
    {
        // Flatter than a ball, as the material reckons it.
        const FVector Size = FVector(1.0, 1.0, 1.0 / 2.2) * (Point.W * 1.04 / FMath::Max(Ball->GetBounds().BoxExtent.X, 1.0));
        const int32 Index = RimDust->AddInstance(FTransform(FQuat::Identity, FVector(Point), Size), true);
        const float Data[4] = {static_cast<float>(Point.X), static_cast<float>(Point.Y),
            static_cast<float>(Point.Z), static_cast<float>(Point.W)};
        RimDust->SetCustomData(Index, MakeArrayView(Data), false);
    }
    RimDust->MarkRenderStateDirty();
}

void ARedFactionSkyActor::PresentRimDust(
    const FRedFactionSkyMoment& Moment, const bool bSeen)
{
    const bool bShow = bSeen && RimMaterial && RimDust->GetInstanceCount() > 0 && FRedFactionSky::AreCloudsEnabled();
    if (RimDust->IsVisible() != bShow) RimDust->SetVisibility(bShow);
    if (!bShow) return;
    RimMaterial->SetScalarParameterValue(TEXT("DustDensity"), FMath::Lerp(0.5f, 1.2f, Moment.Daylight) * (1.0f - 0.3f * Moment.Dusk));
    RimMaterial->SetVectorParameterValue(TEXT("DustColor"), DustColor(Moment));
}
