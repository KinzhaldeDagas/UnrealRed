#include "RedFactionCombatLight.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"

namespace RedFactionCombatLightPrivate
{
    constexpr float FlashIntensity = 7.5f;
    // The pale table colours come out golden on the walls of the original.
    const FLinearColor FlashWarmth(1.0f, 0.88f, 0.7f);
    // The light outlasts the picture a little, which takes the flicker out of
    // automatic fire.
    constexpr double LightFadeSeconds = 0.05;
    constexpr double MergeDistance = 150.0;

    FString Unquoted(const FString& Value)
    {
        FString Rest;
        if (!Value.Split(TEXT("\""), nullptr, &Rest)) return Value.TrimStartAndEnd();
        FString Text;
        return Rest.Split(TEXT("\""), &Text, nullptr) ? Text : Rest;
    }

    FLinearColor ByteColor(const FString& Value)
    {
        TArray<FString> Parts;
        Value.Replace(TEXT("{"), TEXT("")).Replace(TEXT("}"), TEXT("")).ParseIntoArray(Parts, TEXT(","));
        if (Parts.Num() < 3) return FLinearColor::White;
        const auto Channel = [&Parts](const int32 Index) { return FMath::Clamp(FCString::Atof(*Parts[Index]) / 255.0f, 0.0f, 1.0f); };
        return FLinearColor(Channel(0), Channel(1), Channel(2));
    }

    bool Is(const FRedFactionTableEntry& Entry, const TCHAR* Name)
    {
        return Entry.Name.Equals(Name, ESearchCase::IgnoreCase);
    }
}

void FRedFactionMuzzleFlashDefinition::ParseWeapons(
    const FRedFactionTableDocument& Weapons, TMap<FString, FRedFactionMuzzleFlashDefinition>& OutFlashes)
{
    using namespace RedFactionCombatLightPrivate;
    OutFlashes.Reset();
    for (const FRedFactionTableSection& Section : Weapons.Sections)
    {
        FRedFactionMuzzleFlashDefinition* Flash = nullptr;
        bool bLight = false;
        for (const FRedFactionTableEntry& Entry : Section.Entries)
        {
            if (Is(Entry, TEXT("$Name")))
            {
                Flash = &OutFlashes.Add(Unquoted(Entry.Value).ToLower());
                bLight = false;
                continue;
            }
            if (!Flash) continue;
            // The light block and $Glow use the same field names.
            if (Entry.Name.StartsWith(TEXT("$")))
                bLight = Is(Entry, TEXT("$Muzzle Flash Light")) && Entry.Value.TrimStart().StartsWith(TEXT("true"));
            if (Is(Entry, TEXT("$Flags"))) Flash->bFixedRoll = Entry.Value.Contains(TEXT("\"fixed_muz_flash\""));
            else if (Is(Entry, TEXT("$1st Person Muzzle Flash Bitmap"))) Flash->Texture = Unquoted(Entry.Value);
            else if (Is(Entry, TEXT("$1st Person Muzzle Flash Radius"))) Flash->Radius = FCString::Atof(*Entry.Value);
            else if (Is(Entry, TEXT("$1st Person Alt Muzzle Flash Bitmap"))) Flash->AltTexture = Unquoted(Entry.Value);
            else if (Is(Entry, TEXT("$1st Person Alt Muzzle Flash Radius"))) Flash->AltRadius = FCString::Atof(*Entry.Value);
            else if (Is(Entry, TEXT("$3rd Person Muzzle Flash Glare"))) Flash->Halo = Unquoted(Entry.Value);
            else if (bLight && Is(Entry, TEXT("+Inner Radius"))) Flash->LightInnerRadius = FCString::Atof(*Entry.Value);
            else if (bLight && Is(Entry, TEXT("+Outer Radius"))) Flash->LightOuterRadius = FCString::Atof(*Entry.Value);
            else if (bLight && Is(Entry, TEXT("+Color"))) Flash->LightColor = ByteColor(Entry.Value);
        }
    }
}

void FRedFactionMuzzleFlashDefinition::ParseEntities(
    const FRedFactionTableDocument& Entities, TMap<FString, FString>& OutHalos)
{
    using namespace RedFactionCombatLightPrivate;
    OutHalos.Reset();
    for (const FRedFactionTableSection& Section : Entities.Sections)
    {
        FString Name;
        for (const FRedFactionTableEntry& Entry : Section.Entries)
        {
            if (Is(Entry, TEXT("$Name"))) Name = Unquoted(Entry.Value).ToLower();
            else if (Is(Entry, TEXT("$Primary Muzzle Glare Name")) && !Name.IsEmpty()) OutHalos.Add(Name, Unquoted(Entry.Value));
        }
    }
}

URedFactionCombatLightSubsystem* URedFactionCombatLightSubsystem::Find(const UObject* WorldContext)
{
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    URedFactionCombatLightSubsystem* Lights = World ? World->GetSubsystem<URedFactionCombatLightSubsystem>() : nullptr;
    return Lights && World->GetNetMode() != NM_DedicatedServer &&
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(WorldContext) == ERedFactionGraphicsPipeline::Unreal
        ? Lights : nullptr;
}

bool URedFactionCombatLightSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionCombatLightSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionCombatLightSubsystem, STATGROUP_Tickables);
}

void URedFactionCombatLightSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() != NM_DedicatedServer) Blast.Prepare();
}

void URedFactionCombatLightSubsystem::Deinitialize()
{
    Barrels.Reset();
    Blast.Clear();
    Flashes.Reset();
    Requests.Reset();
    Lights.Reset();
    Quads.Reset();
    Super::Deinitialize();
}

bool URedFactionCombatLightSubsystem::LoadTables()
{
    if (bTablesLoaded) return !Definitions.IsEmpty();
    bTablesLoaded = true;
    FRedFactionTableDocument Weapons, Effects, Entities;
    FString Error;
    if (!URedFactionImportLibrary::LoadVirtualTable(GetWorld(), TEXT("weapons.tbl"), Weapons, Error) ||
        !URedFactionImportLibrary::LoadVirtualTable(GetWorld(), TEXT("effects.tbl"), Effects, Error) ||
        !URedFactionImportLibrary::LoadVirtualTable(GetWorld(), TEXT("entity.tbl"), Entities, Error))
    {
        UE_LOG(LogTemp, Warning, TEXT("Muzzle flashes are unavailable: %s"), *Error);
        return false;
    }
    FRedFactionMuzzleFlashDefinition::ParseWeapons(Weapons, Definitions);
    FRedFactionMuzzleFlashDefinition::ParseEntities(Entities, EntityHalos);
    FRedFactionLampHaloDefinition::ParseEffects(Effects, Halos);
    return !Definitions.IsEmpty();
}

void URedFactionCombatLightSubsystem::AddMuzzleFlash(ARedFactionBrowserCharacter& Shooter, const bool bAltFire)
{
    const double Now = GetWorld()->GetTimeSeconds();
    FFlash* Flash = Flashes.FindByPredicate([&Shooter](const FFlash& Entry) { return Entry.Shooter == &Shooter; });
    if (!Flash)
    {
        Flash = &Flashes.AddDefaulted_GetRef();
        Flash->Shooter = &Shooter;
    }
    else if (Now - Flash->StartSeconds < FlashSeconds)
    {
        return; // Pellets and very fast fire do not restart a flash.
    }
    Flash->StartSeconds = Now;
    Flash->bAltFire = bAltFire;
    Flash->bDrawn = false;
    Flash->Seed = ++ShotCount * 2654435761u;
}

void URedFactionCombatLightSubsystem::Request(const FRedFactionCombatLightRequest& Light)
{
    if (Light.RadiusCentimeters > 1.0f && Light.Intensity > 0.0f && !Light.Location.ContainsNaN()) Requests.Add(Light);
}

FLinearColor URedFactionCombatLightSubsystem::GetGlow(const FString& Texture)
{
    if (const FLinearColor* Known = Glows.Find(Texture)) return *Known;
    FLinearColor Glow = FLinearColor::Black;
    UTexture2D* Picture = nullptr;
    bool bHasAlpha = false;
    FString Name, Error;
    int32 Frames = 0;
    float Rate = 0.0f;
    if (URedFactionImportLibrary::LoadVirtualTexturePreviewFrame(
            GetWorld(), Texture, 0, Picture, bHasAlpha, Name, Frames, Rate, Error) && Picture &&
        Picture->GetPlatformData() && Picture->GetPixelFormat() == PF_B8G8R8A8 && !Picture->GetPlatformData()->Mips.IsEmpty())
    {
        // The last mip holds the mean, but VBM files may stop earlier.
        FTexture2DMipMap& Mip = Picture->GetPlatformData()->Mips.Last();
        const int32 Count = Mip.SizeX * Mip.SizeY;
        if (Mip.BulkData.GetBulkDataSize() >= Count * 4)
        {
            if (const FColor* Pixels = static_cast<const FColor*>(Mip.BulkData.LockReadOnly()))
                for (int32 Index = 0; Index < Count; ++Index) Glow += FLinearColor::FromSRGBColor(Pixels[Index]) / Count;
            Mip.BulkData.Unlock();
        }
    }
    Glow.A = 1.0f;
    return Glows.Add(Texture, Glow);
}

void URedFactionCombatLightSubsystem::DrawFlash(FFlash& Flash, const double Age, const FVector& Eye, const FRotator& View,
    const float HalfView, FRedFactionGlowQuads::FBatches& Hidden, FRedFactionGlowQuads::FBatches& OnTop)
{
    using namespace RedFactionCombatLightPrivate;
    FRedFactionMuzzlePose Pose;
    const ARedFactionBrowserCharacter* Shooter = Flash.Shooter.Get();
    if (!Shooter || !Shooter->CaptureMuzzlePose(Flash.bAltFire, Pose)) return;
    const FRedFactionMuzzleFlashDefinition* Definition = Definitions.Find(Pose.WeaponName.ToLower());
    if (!Definition || FVector::DistSquared(Eye, Pose.Location) > FMath::Square(double(DrawDistanceCentimeters))) return;

    if (Definition->LightOuterRadius > 0.0f)
    {
        FRedFactionCombatLightRequest Light;
        Light.Location = Pose.Location + Pose.Direction * 15.0;
        Light.Color = Definition->LightColor;
        if (Light.Color.R > Light.Color.B) Light.Color *= FlashWarmth;
        Light.RadiusCentimeters = Definition->LightOuterRadius * 100.0f;
        const double Fade = FMath::Clamp((Age - FlashSeconds) / LightFadeSeconds, 0.0, 1.0);
        Light.Intensity = FlashIntensity * static_cast<float>(FMath::Square(1.0 - Fade));
        Request(Light);
    }

    // A slow frame still shows each flash once.
    if (Pose.bGunHidden || (Flash.bDrawn && Age >= FlashSeconds)) return;
    if (FRedFactionMuzzleBlast::IsEnabled() && Blast.IsReady())
    {
        // Machines are named after their own gun, which decides how it burns.
        const FRedFactionBlastStyle Style = FRedFactionBlastStyle::Find(Pose.WeaponName);
        if (Style.Kind != ERedFactionBlastKind::None)
        {
            DrawBlast(Flash, Age, Eye, Pose, *Definition, Style);
            Flash.bDrawn = true;
            return;
        }
    }
    Flash.bDrawn = true;
    const FVector Right = FRotationMatrix(View).GetUnitAxis(EAxis::Y);
    const FVector Up = FRotationMatrix(View).GetUnitAxis(EAxis::Z);
    const float Roll = Definition->bFixedRoll ? 0.0f : FMath::FRandRange(0.0f, UE_TWO_PI);
    const FVector Across = Right * FMath::Cos(Roll) + Up * FMath::Sin(Roll);
    const FVector Above = Up * FMath::Cos(Roll) - Right * FMath::Sin(Roll);
    if (Pose.bFirstPerson)
    {
        // rf_player_get_visible_muzzle_flash_parameters only looks at the primary picture.
        if (!Definition->Texture.IsEmpty() && Definition->Radius > 0.0f)
            // The table's "radius" is the whole width of this one.
            OnTop.FindOrAdd(Definition->Texture).Add(Pose.Location, Across * (Definition->Radius * 50.0), Above * (Definition->Radius * 50.0), 1.0f);
        return;
    }

    // rf_glare_render_definition_beam_and_corona: the flame from the side,
    // the star when the gun points at or away from the eye.
    const FString* EntityHalo = EntityHalos.Find(Pose.EntityClassName.ToLower());
    const FRedFactionLampHaloDefinition* Halo = Halos.Find((EntityHalo ? *EntityHalo : Definition->Halo).ToLower());
    if (!Halo) return;
    const FVector ToEye = (Eye - Pose.Location).GetSafeNormal();
    float Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(Pose.Direction | ToEye), -1.0f, 1.0f)));
    if (Angle > 90.0f) Angle = 180.0f - Angle;
    if (!Halo->BeamTexture.IsEmpty())
        if (const float Opacity = Halo->BeamOpacity(Angle); Opacity > 0.0f)
            Hidden.FindOrAdd(Halo->BeamTexture).AddBeam(Pose.Location, Pose.Location + Pose.Direction * (Halo->BeamLength * 100.0),
                Halo->BeamHeight * 100.0f, Eye, Opacity);
    const float ViewAngle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(View.Vector() | -ToEye), -1.0f, 1.0f)));
    const float Centring = FMath::Clamp((HalfView - ViewAngle) / HalfView, -1.0f, 1.0f);
    const float Opacity = Halo->CoronaOpacity(static_cast<float>(FVector::Dist(Eye, Pose.Location)) / 100.0f, Angle, Centring);
    const float Radius = Halo->FlashRadiusMetres(Angle, Centring) * 100.0f;
    if (!Halo->CoronaTexture.IsEmpty() && Opacity > 0.0f && Radius > 0.0f)
    {
        FVector Center = Pose.Location;
        const double Scale = Radius * FRedFactionGlowQuads::PullToEye(Center, Eye, Radius);
        Hidden.FindOrAdd(Halo->CoronaTexture).Add(Center, Across * Scale, Above * Scale, Opacity);
    }
}

void URedFactionCombatLightSubsystem::DrawBlast(FFlash& Flash, const double Age, const FVector& Eye, const FRedFactionMuzzlePose& Pose,
    const FRedFactionMuzzleFlashDefinition& Definition, const FRedFactionBlastStyle& Style)
{
    using namespace RedFactionCombatLightPrivate;
    FRedFactionBlastShot Shot;
    Shot.Style = Style;
    Shot.Muzzle = Pose.Location;
    Shot.Direction = Pose.Direction;
    Shot.Age = static_cast<float>(Age / FlashSeconds);
    Shot.Seed = Flash.Seed;
    Shot.bFixedRoll = Definition.bFixedRoll;
    Shot.bHeldGun = Pose.bFirstPerson;
    // As wide as the picture of the original.
    Shot.Width = Definition.Radius > 0.0f ? Definition.Radius * 100.0f : 45.0f;
    const FString* EntityHalo = EntityHalos.Find(Pose.EntityClassName.ToLower());
    const FRedFactionLampHaloDefinition* Halo = Halos.Find((EntityHalo ? *EntityHalo : Definition.Halo).ToLower());
    if (!Pose.bFirstPerson && Halo) Shot.Width = Halo->FlashRadiusMetres(0.0f, 1.0f) * 200.0f;
    Shot.Width = FMath::Clamp(Shot.Width, 18.0f, 140.0f);
    // Powder burns in the orange of the original's pictures, whose mean colour
    // is too pale to use. A discharge takes the colour of its light.
    Shot.Tint = FLinearColor(1.0f, 0.72f, 0.42f);
    if (Style.Kind == ERedFactionBlastKind::Energy && Definition.LightColor.GetMax() > 0.02f)
        Shot.Tint = Definition.LightColor / Definition.LightColor.GetMax();
    Shot.Tint.A = 1.0f;
    Blast.DrawFlame(Shot, Eye);

    if (Flash.bDrawn || FVector::DistSquared(Eye, Pose.Location) > FMath::Square(double(FRedFactionMuzzleBlast::DetailDistance))) return;
    Blast.Throw(Shot, Flash.Shooter->GetVelocity());
    if (Style.Heat <= 0.0f) return;
    FBarrel* Barrel = Barrels.FindByPredicate([&Flash](const FBarrel& Entry) { return Entry.Shooter == Flash.Shooter; });
    if (!Barrel)
    {
        Barrel = &Barrels.AddDefaulted_GetRef();
        Barrel->Shooter = Flash.Shooter;
    }
    if (Barrel->WeaponName != Pose.WeaponName) Barrel->Heat = 0.0f;
    Barrel->WeaponName = Pose.WeaponName;
    Barrel->Heat = FMath::Min(Barrel->Heat + Style.Heat, 1.0f);
    Barrel->LastShotSeconds = Flash.StartSeconds;
}

void URedFactionCombatLightSubsystem::SmokeBarrels(const double Now, const float DeltaTime, const FVector& Eye)
{
    constexpr float SmokingHeat = 0.2f;
    for (FBarrel& Barrel : Barrels)
    {
        Barrel.Heat -= DeltaTime * 0.3f;
        const ARedFactionBrowserCharacter* Shooter = Barrel.Shooter.Get();
        if (!Shooter || Barrel.Heat < SmokingHeat || Now - Barrel.LastShotSeconds < 0.18 || Now < Barrel.NextWispSeconds) continue;
        Barrel.NextWispSeconds = Now + 0.05;
        FRedFactionMuzzlePose Pose;
        if (Shooter->CaptureMuzzlePose(false, Pose) && !Pose.bGunHidden && Pose.WeaponName == Barrel.WeaponName &&
            FVector::DistSquared(Eye, Pose.Location) < FMath::Square(double(FRedFactionMuzzleBlast::DetailDistance)))
            Blast.AddWisp(Pose.Location, Pose.bFirstPerson, (Barrel.Heat - SmokingHeat) / 0.4f);
    }
    Barrels.RemoveAllSwap([](const FBarrel& Barrel) { return !Barrel.Shooter.IsValid() || Barrel.Heat <= 0.0f; });
}

void URedFactionCombatLightSubsystem::Select(TArray<FRedFactionCombatLightRequest>& InOutLights, const FVector& View)
{
    using namespace RedFactionCombatLightPrivate;
    const auto Weight = [](const FRedFactionCombatLightRequest& Light) { return Light.Intensity * FMath::Square(Light.RadiusCentimeters); };
    InOutLights.StableSort([&](const auto& A, const auto& B) { return Weight(A) > Weight(B); });
    TArray<FRedFactionCombatLightRequest> Kept;
    for (const FRedFactionCombatLightRequest& Light : InOutLights)
    {
        FRedFactionCombatLightRequest* Near = Kept.FindByPredicate([&Light](const auto& Other)
            { return FVector::DistSquared(Other.Location, Light.Location) < FMath::Square(MergeDistance); });
        if (!Near)
        {
            Kept.Add(Light);
            continue;
        }
        const float Own = Weight(*Near), Added = Weight(Light), Share = Added / FMath::Max(Own + Added, KINDA_SMALL_NUMBER);
        Near->Location = FMath::Lerp(Near->Location, Light.Location, Share);
        Near->Color = FMath::Lerp(Near->Color, Light.Color, Share);
        // Twice the fire reaches further instead of burning the wall white.
        Near->RadiusCentimeters = FMath::Min(Near->RadiusCentimeters * FMath::Pow(1.0f + Share, 0.5f), 1400.0f);
        Near->Intensity = FMath::Max(Near->Intensity, Light.Intensity);
        Near->Fog = FMath::Max(Near->Fog, Light.Fog);
    }
    const auto Score = [&](const FRedFactionCombatLightRequest& Light)
        { return Weight(Light) / (FMath::Square(double(Light.RadiusCentimeters)) + FVector::DistSquared(Light.Location, View)); };
    Kept.StableSort([&](const auto& A, const auto& B) { return Score(A) > Score(B); });
    if (Kept.Num() > MaximumLights) Kept.SetNum(MaximumLights);
    InOutLights = MoveTemp(Kept);
}

void URedFactionCombatLightSubsystem::UpdateLights(const FVector& Eye)
{
    Requests.RemoveAll([&Eye](const FRedFactionCombatLightRequest& Light)
        { return FVector::DistSquared(Light.Location, Eye) > FMath::Square(double(DrawDistanceCentimeters)); });
    Select(Requests, Eye);
    if (!Requests.IsEmpty() && !Holder.IsValid())
    {
        FActorSpawnParameters Parameters;
        Parameters.ObjectFlags |= RF_Transient;
        AActor* Actor = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
        if (!Actor) return;
        Holder = Actor;
        USceneComponent* Root = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(Root);
        Root->RegisterComponent();
        Lights.Reset();
        for (int32 Index = 0; Index < MaximumLights; ++Index)
        {
            UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
            Light->SetupAttachment(Root);
            Light->SetMobility(EComponentMobility::Movable);
            Light->SetVisibility(false);
            // A bounded curve: gunfire next to a wall must not burn a white spot into it.
            Light->SetUseInverseSquaredFalloff(false);
            Light->SetLightFalloffExponent(2.5f);
            Light->SetSpecularScale(0.15f);
            Light->SetSourceRadius(8.0f);
            // Bounced light lingers for several frames, long after a flash is gone.
            Light->SetIndirectLightingIntensity(0.0f);
            Light->SetLightingChannels(true, false, false);
            Light->SetCastShadows(Index < MaximumShadowedLights);
#if PLATFORM_MAC
            Light->bAllowMegaLights = false;
#endif
            Light->RegisterComponent();
            Lights.Add(Light);
        }
    }
    LitCount = 0;
    for (int32 Index = 0; Index < Lights.Num(); ++Index)
    {
        UPointLightComponent* Light = Lights[Index].Get();
        if (!Light) continue;
        if (!Requests.IsValidIndex(Index))
        {
            if (Light->IsVisible()) Light->SetVisibility(false);
            continue;
        }
        const FRedFactionCombatLightRequest& Wanted = Requests[Index];
        Light->SetWorldLocation(Wanted.Location);
        Light->SetLightColor(Wanted.Color, true);
        Light->SetAttenuationRadius(Wanted.RadiusCentimeters);
        Light->SetIntensity(Wanted.Intensity);
        Light->SetVolumetricScatteringIntensity(Wanted.Fog);
        if (!Light->IsVisible()) Light->SetVisibility(true);
        ++LitCount;
    }
    Requests.Reset();
}

void URedFactionCombatLightSubsystem::TurnOff()
{
    Flashes.Reset();
    Requests.Reset();
    Barrels.Reset();
    Blast.Clear();
    Quads.HideAll();
    for (const TWeakObjectPtr<UPointLightComponent>& Light : Lights) if (Light.IsValid()) Light->SetVisibility(false);
    LitCount = 0;
}

void URedFactionCombatLightSubsystem::Tick(const float DeltaTime)
{
    using namespace RedFactionCombatLightPrivate;
    Super::Tick(DeltaTime);
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Player || !Player->PlayerCameraManager || Find(this) != this)
    {
        if (LitCount > 0 || !Flashes.IsEmpty() || !Requests.IsEmpty() || Blast.NumPuffs() > 0 || Blast.NumSparks() > 0) TurnOff();
        return;
    }
    FVector Eye;
    FRotator View;
    Player->GetPlayerViewPoint(Eye, View);
    const float HalfView = FMath::Max(Player->PlayerCameraManager->GetFOVAngle() * 0.5f, 1.0f);
    const double Now = GetWorld()->GetTimeSeconds();
    FRedFactionGlowQuads::FBatches Hidden, OnTop;
    if (!Flashes.IsEmpty() && LoadTables())
        for (FFlash& Flash : Flashes) DrawFlash(Flash, Now - Flash.StartSeconds, Eye, View, HalfView, Hidden, OnTop);
    Flashes.RemoveAllSwap([Now](const FFlash& Flash)
        { return !Flash.Shooter.IsValid() || Now - Flash.StartSeconds > FlashSeconds + LightFadeSeconds; });
    // rf_player_render_fpgun draws flash and gun with $1st Person FOV, the flash first.
    Quads.Present(this, Hidden, OnTop, true);
    if (FRedFactionMuzzleBlast::IsEnabled()) SmokeBarrels(Now, DeltaTime, Eye);
    Blast.Present(this, Eye, View, DeltaTime);
    if (LitCount > 0 || !Requests.IsEmpty()) UpdateLights(Eye);
}
