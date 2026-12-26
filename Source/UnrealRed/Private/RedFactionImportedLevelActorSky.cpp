#include "RedFactionImportedLevelActor.h"

#include "RedFactionLevelMeshComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "GameFramework/GameStateBase.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionSky.h"

bool ARedFactionImportedLevelActor::HasRealSky() const
{
    return IsValid(RealSky);
}

void ARedFactionImportedLevelActor::ResolveSkyOpenings()
{
    RealSkyKind = ERedFactionSkyKind::None;
    SkyOpeningRooms.Reset();
    OutdoorRooms = FRedFactionSky::ResolveOutdoorRooms(ImportedMeshSections);
    PaintedLight.Reset();
    // A sky nobody can look at (dm02) would only change the level's light.
    for (const FRedFactionMeshSection& Section : ImportedMeshSections)
    {
        if (Section.bShowSky) SkyOpeningRooms.AddUnique(Section.SourceRoomIndex);
    }
    if (!SkyOpeningRooms.IsEmpty())
    {
        RealSkyKind = FRedFactionSky::ResolveKind(AuthoredSkyMeshSections);
    }
}

void ARedFactionImportedLevelActor::ClearRealSky()
{
    if (IsValid(RealSky)) RealSky->Destroy();
    RealSky = nullptr;
}

float ARedFactionImportedLevelActor::GetSkyHour() const
{
    float Hour = FRedFactionSky::StartHour(RealSkyKind) + FRedFactionSky::ClockShift();
    if (FRedFactionSky::IsCycleEnabled() && GetWorld())
    {
        // The match clock is the same for everyone in it.
        const AGameStateBase* State = GetWorld()->GetGameState();
        const double Seconds = State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
        Hour += static_cast<float>(FMath::Fmod(Seconds / (FRedFactionSky::DayMinutes() * 60.0), 1.0) * 24.0);
    }
    return Hour;
}

void ARedFactionImportedLevelActor::UpdateRealSky(const FQuat& StarRotation)
{
    UWorld* World = GetWorld();
    const bool bWanted = World && World->GetNetMode() != NM_DedicatedServer &&
        RealSkyKind != ERedFactionSkyKind::None && FRedFactionSky::IsEnabled() &&
        GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal &&
        IsValid(ImportedEnvironmentSkyAtmosphere) && bApplyImportedEnvironmentLighting;
    if (bWanted != HasRealSky())
    {
        if (bWanted)
        {
            FActorSpawnParameters Spawn;
            Spawn.Owner = this;
            Spawn.ObjectFlags |= RF_Transient;
            Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            RealSky = World->SpawnActor<ARedFactionSkyActor>(Spawn);
            const double Ground = ProceduralMeshComponent ? ProceduralMeshComponent->Bounds.GetBox().Min.Z : 0.0;
            if (!RealSky || !RealSky->Configure(RealSkyKind, ImportedEnvironmentSkyAtmosphere, Ground))
            {
                ClearRealSky();
                RealSkyKind = ERedFactionSkyKind::None;
            }
            else
            {
                TArray<FVector4> Rim = FRedFactionSky::ResolveRim(ImportedMeshSections);
                for (FVector4& Point : Rim)
                {
                    Point = FVector4(GetActorTransform().TransformPosition(FVector(Point)), Point.W);
                }
                RealSky->SetRim(Rim);
            }
        }
        else
        {
            ClearRealSky();
            SharePaintedLight(1.0f);
        }
        // The painted sky makes way; painted buildings on the horizon stay.
        for (int32 Index = 0; AuthoredSkyMeshComponent && Index < AuthoredSkyMeshSections.Num(); ++Index)
        {
            const FRedFactionMeshSection& Section = AuthoredSkyMeshSections[Index];
            URedFactionLevelMeshComponent::SetSectionVisible(*AuthoredSkyMeshComponent, Index, Section.bRfSurfaceRenderable &&
                !(HasRealSky() && FRedFactionSky::IsPaintedSkyTexture(Section.TextureName)));
        }
        RefreshImportedEnvironmentLighting();
    }
    if (!HasRealSky()) return;

    const FRedFactionSkyMoment Moment = FRedFactionSky::Resolve(RealSkyKind, GetSkyHour());
    FVector View = GetActorLocation();
    if (const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0))
    {
        View = Camera->GetCameraLocation();
    }
    RealSky->Present(Moment, View, StarRotation, bSkyInView);
    // Outdoors sun, clouds and sky light the walls; the light RF painted on
    // them only stays as what lamps and rock throw back.
    SharePaintedLight(Moment.PaintedShare);
    const int32 Room = ImportedLevel.Rooms.IndexOfByPredicate([Local = GetActorTransform().InverseTransformPosition(View)](
        const FRedFactionRoomGeometry& Candidate)
    {
        return !Candidate.bSkyRoom && FBox(Candidate.BoundsMin, Candidate.BoundsMax).IsInsideOrOn(Local);
    });
    bViewUnderOpenSky = SkyOpeningRooms.Contains(Room);
    UnderSky = FMath::FInterpTo(UnderSky, bViewUnderOpenSky ? 1.0f : 0.0f, World->GetDeltaSeconds(), 1.5f);
    ApplyRealSkyToLevelLight();
}

void ARedFactionImportedLevelActor::ApplyRealSkyToLevelLight()
{
    if (!HasRealSky()) return;
    const FRedFactionSkyMoment Moment = FRedFactionSky::Resolve(RealSkyKind, GetSkyHour());
    const FRedFactionModernEnvironmentPresentationState& State = ImportedModernEnvironmentPresentationState;
    if (ADirectionalLight* Sun = Cast<ADirectionalLight>(ImportedEnvironmentDirectionalLight))
    {
        if (UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
        {
            const bool bAir = RealSkyKind != ERedFactionSkyKind::Space;
            const double Turned = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
                FVector::DotProduct(-Light->GetForwardVector(), Moment.ToLight), -1.0, 1.0)));
            if (Turned > FRedFactionSky::SmallestTurnDegrees)
            {
                Sun->SetActorRotation((-Moment.ToLight).Rotation());
            }
            // One light for air, clouds and walls, so a cloud before the sun
            // darkens the ground too.
            if (Light->bAtmosphereSunLight != bAir) Light->SetAtmosphereSunLight(bAir);
            const bool bCloudShadows = bAir && FRedFactionSky::AreCloudsEnabled() && !Moment.bMoonlight;
            if (Light->bCastCloudShadows != bCloudShadows)
            {
                Light->bCastCloudShadows = bCloudShadows;
                Light->CloudShadowOnSurfaceStrength = 0.8f;
                Light->CloudShadowOnAtmosphereStrength = 0.0f;
                Light->CloudShadowExtent = 12.0f;
                Light->CloudShadowMapResolutionScale = 0.5f;
                Light->MarkRenderStateDirty();
            }
            Light->SetIntensity(bAir ? Moment.Illuminance : State.DirectionalIntensity);
            Light->SetLightColor(Moment.bMoonlight ? FLinearColor(0.62f, 0.75f, 1.0f) : bAir
                ? FMath::Lerp(FLinearColor::White, Moment.LightTint, Moment.Dusk) : Moment.LightTint, true);
        }
    }
    if (AExponentialHeightFog* Fog = Cast<AExponentialHeightFog>(ImportedEnvironmentFog))
    {
        // Volumetric fog cannot tell sky from wall and would hang before the
        // sky. The plain fog of the same colour ends short of it.
        UExponentialHeightFogComponent* Air = Fog->GetComponent();
        if (Air && bViewUnderOpenSky && !bUnrealFogViewSubmerged && Air->bEnableVolumetricFog)
        {
            Air->SetVolumetricFog(false);
            bVolumetricFogHeldBack = true;
        }
        else if (Air && !bViewUnderOpenSky && bVolumetricFogHeldBack)
        {
            Air->SetVolumetricFog(true);
            bVolumetricFogHeldBack = false;
        }
    }
    if (ImportedEnvironmentPostProcessVolume)
    {
        const float Change = (Moment.Daylight -
            FRedFactionSky::Resolve(RealSkyKind, FRedFactionSky::StartHour(RealSkyKind)).Daylight) * UnderSky;
        FPostProcessSettings& Settings = ImportedEnvironmentPostProcessVolume->Settings;
        Settings.AutoExposureBias = State.ExposureBias + 0.5f * Change;
        Settings.bOverride_SceneColorTint = true;
        Settings.SceneColorTint = FMath::Lerp(FLinearColor::White,
            FLinearColor(0.80f, 0.91f, 1.12f), FMath::Clamp(-Change, 0.0f, 1.0f));
    }
    if (ASkyLight* Sky = Cast<ASkyLight>(ImportedEnvironmentSkyLight))
    {
        if (USkyLightComponent* Light = Sky->GetLightComponent())
        {
            // Outdoors the sky as it looks right now is the skylight. More than one,
            // for the light that rock and dust throw into the shade.
            const bool bCapture = RealSkyKind != ERedFactionSkyKind::Space;
            Light->SetIntensity(FMath::Lerp(State.SkyIntensity * Moment.AmbientScale,
                FMath::Lerp(4.0f, 2.6f, Moment.Daylight), bCapture ? UnderSky : 0.0f));
            Light->SetLightColor(FMath::Lerp(State.SkyColor, FLinearColor::White, bCapture ? UnderSky : 0.0f));
        }
    }
}

void ARedFactionImportedLevelActor::NoteSkyRoomsInView(const TBitArray<>* Lit)
{
    bSkyInView = !Lit || SkyOpeningRooms.ContainsByPredicate([Lit](const int32 Room)
    {
        return !Lit->IsValidIndex(Room) || (*Lit)[Room];
    });
}

float ARedFactionImportedLevelActor::PaintedLightShareAt(const FVector& WorldPosition) const
{
    if (!HasRealSky() || OutdoorRooms.IsEmpty()) return 1.0f;
    const FVector Local = GetActorTransform().InverseTransformPosition(WorldPosition);
    const int32 Room = ImportedLevel.Rooms.IndexOfByPredicate([&Local](const FRedFactionRoomGeometry& Candidate)
    {
        return !Candidate.bSkyRoom && FBox(Candidate.BoundsMin, Candidate.BoundsMax).IsInsideOrOn(Local);
    });
    return OutdoorRooms.Contains(Room) ? FRedFactionSky::Resolve(RealSkyKind, GetSkyHour()).PaintedShare : 1.0f;
}

void ARedFactionImportedLevelActor::SharePaintedLight(const float Share)
{
    static const FName Strength(TEXT("PreviewBakedLightmapEmissiveStrength"));
    if (!ProceduralMeshComponent || OutdoorRooms.IsEmpty()) return;
    const bool bChanged = FMath::Abs(Share - PaintedLightShare) > 0.004f || (Share == 1.0f && PaintedLightShare != 1.0f);
    // Sections get new materials now and then, so look again twice a second.
    const double Now = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
    if (!bChanged && Now < NextPaintedLightSeconds) return;
    NextPaintedLightSeconds = Now + 0.5;
    PaintedLightShare = Share;
    TSet<const UMaterialInterface*> Indoors;
    const int32 Count = FMath::Min(ImportedMeshSections.Num(), ProceduralMeshComponent->GetNumSections());
    for (int32 Index = 0; Index < Count; ++Index)
    {
        if (!OutdoorRooms.Contains(ImportedMeshSections[Index].SourceRoomIndex))
            Indoors.Add(ProceduralMeshComponent->GetMaterial(Index));
    }
    for (int32 Index = 0; Index < Count; ++Index)
    {
        if (!OutdoorRooms.Contains(ImportedMeshSections[Index].SourceRoomIndex)) continue;
        UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(ProceduralMeshComponent->GetMaterial(Index));
        if (!Material) continue;
        const float* Full = PaintedLight.Find(Material);
        if (!Full)
        {
            const float Whole = Material->K2_GetScalarParameterValue(Strength);
            if (Whole <= 0.0f) continue;
            if (Indoors.Contains(Material))
            {
                // A room indoors keeps its own light.
                UMaterialInstanceDynamic* Own = UMaterialInstanceDynamic::Create(Material->Parent, GetTransientPackage());
                Own->CopyParameterOverrides(Material);
                ProceduralMeshComponent->SetMaterial(Index, Own);
                Material = Own;
            }
            Full = &PaintedLight.Add(Material, Whole);
        }
        Material->SetScalarParameterValue(Strength, *Full * Share);
    }
}
