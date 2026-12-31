#include "RedFactionImportedLevelActor.h"

#include "Components/SpotLightComponent.h"
#include "Engine/Light.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBouncedLight.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionLightingPhase1.h"
#include "RedFactionLightingPhysical.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionLevelBouncedLight, Log, All);

namespace
{
    // Rest between updates for lamps, as flickering ones change all the time.
    constexpr double BouncedLightLampSeconds = 0.25;

    // More than a flicker that nobody sees.
    bool LampsDiffer(const TArray<RedFactionBouncedLight::FLamp>& Old, const TArray<RedFactionBouncedLight::FLamp>& New)
    {
        if (Old.Num() != New.Num()) return true;
        TMap<int32, const RedFactionBouncedLight::FLamp*> Known;
        Known.Reserve(Old.Num());
        for (const RedFactionBouncedLight::FLamp& Lamp : Old) Known.Add(Lamp.Id, &Lamp);
        for (const RedFactionBouncedLight::FLamp& Lamp : New)
        {
            const RedFactionBouncedLight::FLamp* const Before = Known.FindRef(Lamp.Id);
            if (!Before || !Before->ShinesAlike(Lamp) ||
                (Lamp.Color - Before->Color).GetAbsMax() > 0.03f * FMath::Max(Lamp.Color.GetMax(), Before->Color.GetMax())) return true;
        }
        return false;
    }
}

void ARedFactionImportedLevelActor::RefreshBouncedLight()
{
    UWorld* World = GetWorld();
    const bool bWanted = RedFactionBouncedLight::IsWanted() && World && World->Scene && IsStaticLightingAllowed() &&
        FApp::CanEverRender() && !GUsingNullRHI &&
        GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal && (BouncedLight || ActiveRuntimeLightCount > 0) &&
        ProceduralMeshComponent && ProceduralMeshComponent->GetNumSections() > 0;
    if (!bWanted)
    {
        ClearBouncedLight();
        return;
    }
    uint32 Key = HashCombineFast(GetTypeHash(ImportedLevel.LogicalFileName), GetTypeHash(GetImportedLevelGeneration()));
    Key = HashCombineFast(Key, (RedFactionLightingPhase1::IsEnabled() ? 1u : 0u) + (RedFactionLightingPhysical::IsEnabled() ? 2u : 0u));
    if (BouncedLight && BouncedLight->Key != Key) ClearBouncedLight();
    if (BouncedLight && BouncedLight->ShowWhenReady(*World))
    {
        // The glow of the original lightmaps stays: without it, places that
        // no lamp reaches are far too dark.
        ApplyImportedModernEnvironmentPresentationState();
    }
    // Changes add up until the last update is done.
    const double Now = FPlatformTime::Seconds();
    if (BouncedLight && BouncedLight->IsBusy()) NextBouncedLightLampCheck = Now + BouncedLightLampSeconds;
    if (BouncedLight && (BouncedLight->IsBusy() || (!bBouncedLightShapeChanged && Now < NextBouncedLightLampCheck))) return;
    NextBouncedLightLampCheck = Now + BouncedLightLampSeconds;
    RedFactionBouncedLight::FRequest Request;
    if (!GatherBouncedLightLamps(Request.Scene.Lamps)) { NextBouncedLightLampCheck = 0.0; return; }
    const bool bLamps = !BouncedLight || LampsDiffer(BouncedLight->SentLamps, Request.Scene.Lamps);
    if (!bLamps && !bBouncedLightShapeChanged) return;
    if (!BouncedLight || bBouncedLightShapeChanged) GatherBouncedLightShape(Request.Scene);
    bBouncedLightShapeChanged = false;
    UE_LOG(LogRedFactionLevelBouncedLight, Verbose, TEXT("Working out bounced light for %d triangles and %d lamps; gathering them took %.1f ms."),
        Request.Scene.Normals.Num(), Request.Scene.Lamps.Num(), (FPlatformTime::Seconds() - Now) * 1000.0);
    if (BouncedLight) BouncedLight->Update(MoveTemp(Request));
    else BouncedLight = MakeShared<FRedFactionBouncedLight>(MoveTemp(Request), Key);
}

void ARedFactionImportedLevelActor::GatherBouncedLightShape(RedFactionBouncedLight::FLevelShape& Scene)
{
    const FTransform& Place = ProceduralMeshComponent->GetComponentTransform();
    for (int32 Index = 0; Index < ProceduralMeshComponent->GetNumSections(); ++Index)
    {
        const FProcMeshSection* Section = ProceduralMeshComponent->GetProcMeshSection(Index);
        const UMaterialInterface* Material = ProceduralMeshComponent->GetMaterial(Index);
        // Light passes through panes and the holes of grates.
        if (!Section || !Section->bSectionVisible || !ImportedMeshSections.IsValidIndex(Index) ||
            (Material && Material->GetBlendMode() != BLEND_Opaque)) continue;
        FLinearColor Color(0.2f, 0.2f, 0.2f);
        URedFactionImportLibrary::FindTextureMeanColor(this, ImportedMeshSections[Index].TextureName, Color);
        const bool bTwoSided = Material && Material->IsTwoSided();
        for (int32 Corner = 0; Corner + 2 < Section->ProcIndexBuffer.Num(); Corner += 3)
        {
            const FProcMeshVertex* V[3];
            FVector3f P[3];
            for (int32 Side = 0; Side < 3; ++Side)
            {
                V[Side] = &Section->ProcVertexBuffer[Section->ProcIndexBuffer[Corner + Side]];
                P[Side] = FVector3f(Place.TransformPosition(V[Side]->Position));
            }
            FVector3f Normal = FVector3f::CrossProduct(P[1] - P[0], P[2] - P[0]);
            if (!Normal.Normalize(1.e-6f)) continue;
            if (FVector3f::DotProduct(Normal, FVector3f(Place.TransformVectorNoScale(V[0]->Normal + V[1]->Normal + V[2]->Normal))) < 0.0f) Normal = -Normal;
            Scene.Corners.Append({P[0], P[1], P[2]});
            Scene.Normals.Add(Normal);
            Scene.Colors.Emplace(Color.R, Color.G, Color.B);
            Scene.TwoSided.Add(bTwoSided);
        }
    }
}

// False while a lamp has yet to start easing to its strength.
bool ARedFactionImportedLevelActor::GatherBouncedLightLamps(TArray<RedFactionBouncedLight::FLamp>& Lamps) const
{
    for (const auto& Pair : RuntimeLightPresentationByIndex)
    {
        const ALight* Actor = Cast<ALight>(Pair.Value.LightActor.Get());
        const auto* Light = Actor ? Cast<UPointLightComponent>(Actor->GetLightComponent()) : nullptr;
        if (!Light || !Light->IsVisible() || Light->AttenuationRadius <= 0.0f) continue;
        // Lamps ease to a new strength; take the one they are heading for.
        const FRuntimeLightFade* const Fade = RuntimeLightFadesByIndex.Find(Pair.Key);
        if (Fade && Fade->TargetIntensity > 0.0f && Light->Intensity <= 0.0f) return false;
        if (Light->Intensity <= 0.0f || (Fade && Fade->TargetIntensity <= 0.0f)) continue;
        RedFactionBouncedLight::FLamp& Lamp = Lamps.AddDefaulted_GetRef();
        Lamp.Id = Pair.Key;
        const FLinearColor Color = Light->GetLightColor() *
            ((Fade ? Fade->TargetIntensity / Light->Intensity : 1.0f) * Light->ComputeLightBrightness() / (Light->bUseInverseSquaredFalloff ? 10000.0f : 1.0f));
        Lamp.At = FVector3f(Light->GetComponentLocation());
        Lamp.Color = FVector3f(Color.R, Color.G, Color.B);
        Lamp.Aim = FVector3f(Light->GetForwardVector());
        Lamp.Along = FVector3f(Light->GetUpVector());
        Lamp.Reach = Light->AttenuationRadius;
        Lamp.Radius = Light->SourceRadius;
        Lamp.Length = Light->SourceLength;
        Lamp.Exponent = Light->bUseInverseSquaredFalloff ? 0.0f : FMath::Max(Light->LightFalloffExponent, 0.01f);
        if (const auto* Spot = Cast<USpotLightComponent>(Light))
        {
            Lamp.CosInner = FMath::Cos(FMath::DegreesToRadians(Spot->InnerConeAngle));
            Lamp.CosOuter = FMath::Cos(FMath::DegreesToRadians(Spot->OuterConeAngle));
        }
    }
    return true;
}

void ARedFactionImportedLevelActor::ClearBouncedLight()
{
    if (!BouncedLight) return;
    const bool bShown = BouncedLight->IsShown();
    BouncedLight.Reset();
    if (bShown) ApplyImportedModernEnvironmentPresentationState();
}

bool ARedFactionImportedLevelActor::IsBouncedLightShown() const
{
    return BouncedLight && BouncedLight->IsShown();
}

bool ARedFactionImportedLevelActor::IsBouncedLightPending() const
{
    if (!RedFactionBouncedLight::IsWanted() || GraphicsPipeline != ERedFactionGraphicsPipeline::Unreal || ActiveRuntimeLightCount == 0 || GUsingNullRHI) return false;
    return !BouncedLight || BouncedLight->IsPending();
}

#if !UE_BUILD_SHIPPING
// Grid, then the probe of every grid point; for Tools/LightingReference.
bool ARedFactionImportedLevelActor::SaveBouncedLight(const FString& Path) const
{
    const RedFactionBouncedLight::FVolume* Volume = BouncedLight ? BouncedLight->GetVolume() : nullptr;
    if (!Volume) return false;
    TArray<float> Out = {Volume->Origin.X, Volume->Origin.Y, Volume->Origin.Z, Volume->Spacing,
        static_cast<float>(Volume->Points.X), static_cast<float>(Volume->Points.Y), static_cast<float>(Volume->Points.Z)};
    for (const int32 Probe : Volume->ProbeAt)
    {
        for (int32 Index = 0; Index < 9; ++Index)
        {
            const FVector3f C = Probe == INDEX_NONE ? FVector3f::ZeroVector : Volume->Probes[Probe].C[Index];
            Out.Append({C.X, C.Y, C.Z});
        }
    }
    return FFileHelper::SaveArrayToFile(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Out.GetData()), Out.Num() * sizeof(float)), *Path);
}

bool ARedFactionImportedLevelActor::CheckBouncedLightChanges(const FTransform& Eye, const FString& PictureBase)
{
    static const TCHAR* const Names[] = {TEXT("quiet"), TEXT("lamp off"), TEXT("lamp on"), TEXT("blast 1"), TEXT("blast 2"), TEXT("blast 3"), TEXT("flicker"), TEXT("quiet again")};
    static TMap<int32, float> Steady;
    static double NextFlicker = 0.0;
    static int32 Step = -1, Lamp = INDEX_NONE;
    static double Since = 0.0, Arrived = 0.0;
    static bool bWasBusy = false;
    static TArray<float> Times;
    const double Now = FPlatformTime::Seconds();
    if (Step >= 0)
    {
        // The frame of the change itself is slow with or without bounced light.
        if (Now > Since + 0.001) Times.Add(FApp::GetDeltaTime() * 1000.0);
        const bool bBusy = BouncedLight && (BouncedLight->IsBusy() || bBouncedLightShapeChanged);
        if (bWasBusy && !bBusy && Arrived == 0.0) Arrived = Now;
        bWasBusy = bBusy;
        if (Step == 6 && Now < Since + 4.0)
        {
            // Twenty lamps at once, ten times a second.
            if (Now < NextFlicker) return false;
            NextFlicker = Now + 0.1;
            TArray<int32> Changed;
            for (const auto& Pair : RuntimeLightPresentationByIndex)
            {
                if (Changed.Num() == 20 || !RuntimeLightStates.IsValidIndex(Pair.Key)) break;
                float& Multiplier = RuntimeLightStates[Pair.Key].CurrentIntensityMultiplier;
                Multiplier = Steady.FindOrAdd(Pair.Key, Multiplier) * FMath::FRandRange(0.2f, 1.0f);
                Changed.Add(Pair.Key);
            }
            ApplyRuntimeLightIntensityPresentation(Changed);
            return false;
        }
        if (!Steady.IsEmpty())
        {
            TArray<int32> Changed;
            for (const auto& Pair : Steady) { RuntimeLightStates[Pair.Key].CurrentIntensityMultiplier = Pair.Value; Changed.Add(Pair.Key); }
            ApplyRuntimeLightIntensityPresentation(Changed);
            Steady.Reset();
        }
        if (Now < Since + 2.0 || (bBusy && Step != 6)) return false;
        if (Times.Num() > 2) Times.RemoveAt(0, 2);
        Times.Sort();
        UE_LOG(LogRedFactionLevelBouncedLight, Display, TEXT("CHANGE %s: bounced light after %.2f s; frames median %.1f ms, 95%% %.1f ms, worst %.1f ms, %d frames"),
            Names[Step], Arrived > 0.0 ? Arrived - Since : 0.0, Times[Times.Num() / 2], Times[Times.Num() * 95 / 100], Times.Last(), Times.Num());
        if (Step >= 2) FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("%s_change%d.png"), *PictureBase, Step), false, false);
    }
    if (++Step == UE_ARRAY_COUNT(Names))
    {
        Step = -1;
        if (BouncedLight && BouncedLight->GetVolume())
        {
            RedFactionBouncedLight::FRequest Request;
            Request.Scene.Lamps = BouncedLight->SentLamps;
            const double Started = FPlatformTime::Seconds();
            GatherBouncedLightShape(Request.Scene);
            const double Gathered = FPlatformTime::Seconds();
            const std::atomic<bool> bNever{false};
            const auto Fresh = RedFactionBouncedLight::Solve(*RedFactionBouncedLight::MakeSolver(), MoveTemp(Request), bNever);
            const RedFactionBouncedLight::FDifference Off = Fresh ? RedFactionBouncedLight::Differ(*BouncedLight->GetVolume(), *Fresh) : RedFactionBouncedLight::FDifference();
            UE_LOG(LogRedFactionLevelBouncedLight, Display, TEXT("CHANGE result: worst error %.6f, brightest %.6f, %d probes differ; a fresh start takes %.2f s; gathering the shape %.1f ms"),
                Off.Worst, Off.Most, Off.Missing, Fresh ? Fresh->Seconds : -1.0, (Gathered - Started) * 1000.0);
        }
        return true;
    }
    if (Step == 1)
    {
        double Nearest = UE_MAX_FLT;
        for (const auto& Pair : RuntimeLightPresentationByIndex)
        {
            const AActor* Light = Pair.Value.LightActor.Get();
            const double Distance = Light ? FVector::Dist(Light->GetActorLocation(), Eye.GetLocation()) : UE_MAX_FLT;
            if (Distance < Nearest) { Nearest = Distance; Lamp = Pair.Key; }
        }
    }
    if (Step == 1 || Step == 2)
    {
        if (SetRuntimeLightEnabledByIndex(Lamp, Step == 2)) CommitRuntimeLightStateChanges();
    }
    if (Step >= 3 && Step <= 5)
    {
        const FVector Way = Eye.TransformVectorNoScale(FRotator(0.0, (Step - 4) * 25.0, 0.0).Vector());
        FHitResult Hit;
        FString Error;
        const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Eye.GetLocation(), Eye.GetLocation() + Way * 10000.0, ECC_Visibility);
        const bool bBroke = bHit && ApplyGeomodSphereDamageDetailed(Hit.ImpactPoint, 300.0f, 0.0f, INDEX_NONE, Error).bRetailAdmissionSucceeded;
        UE_LOG(LogRedFactionLevelBouncedLight, Display, TEXT("CHANGE %s: hit %d broke %d %s"), Names[Step], bHit, bBroke, *Error);
    }
    Since = FPlatformTime::Seconds();
    Arrived = 0.0;
    bWasBusy = false;
    Times.Reset();
    return false;
}
#endif
