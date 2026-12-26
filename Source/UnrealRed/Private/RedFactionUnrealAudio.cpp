#include "RedFactionUnrealAudio.h"

#include "RedFactionGameSettings.h"
#include "AudioDevice.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionMovingGeometryActor.h"
#include "Sound/ReverbEffect.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundWaveProcedural.h"
#include "SubmixEffects/AudioMixerSubmixEffectEQ.h"
#include "UObject/UObjectIterator.h"

bool FRedFactionUnrealAudio::bActive = false;

namespace
{
    bool GUnrealAudio = true;
    const FName EchoTag(TEXT("RedFactionRoom"));
    // The presets carry EAX's own -10 dB, so nothing more is taken off here.
    constexpr float EchoVolume = 1.0f;
    constexpr float LongestEchoSeconds = 6.0f;

    struct FNamedEcho { const TCHAR* Name; FRedFactionRoomEcho Echo; };
    // RF.exe 0x641000 names these; the values are Creative's published presets.
    const FNamedEcho NamedEchoes[] = {
        {TEXT("generic"), {}},
        {TEXT("paddedcell"), {0.1715f, 1.0f, 0.001f, 0.17f, 0.10f, 0.25f, 0.001f, 1.2691f, 0.002f}},
        {TEXT("room"), {0.4287f, 1.0f, 0.5929f, 0.40f, 0.83f, 0.1503f, 0.002f, 1.0629f, 0.003f}},
        {TEXT("bathroom"), {0.1715f, 1.0f, 0.2512f, 1.49f, 0.54f, 0.6531f, 0.007f, 3.2734f, 0.011f}},
        {TEXT("livingroom"), {0.9766f, 1.0f, 0.001f, 0.50f, 0.10f, 0.2051f, 0.003f, 0.2805f, 0.004f}},
        {TEXT("stoneroom"), {1.0f, 1.0f, 0.7079f, 2.31f, 0.64f, 0.4411f, 0.012f, 1.1003f, 0.017f}},
        {TEXT("auditorium"), {1.0f, 1.0f, 0.5781f, 4.32f, 0.59f, 0.4032f, 0.020f, 0.7170f, 0.030f}},
        {TEXT("concerthall"), {1.0f, 1.0f, 0.5623f, 3.92f, 0.70f, 0.2427f, 0.020f, 0.9977f, 0.029f}},
        {TEXT("cave"), {1.0f, 1.0f, 1.0f, 2.91f, 1.30f, 0.5000f, 0.015f, 0.7063f, 0.022f}},
        {TEXT("arena"), {1.0f, 1.0f, 0.4477f, 7.24f, 0.33f, 0.2612f, 0.020f, 1.0186f, 0.030f}},
        {TEXT("hangar"), {1.0f, 1.0f, 0.3162f, 10.05f, 0.23f, 0.5000f, 0.020f, 1.2560f, 0.030f}},
        {TEXT("carpetedhallway"), {0.4287f, 1.0f, 0.010f, 0.30f, 0.10f, 0.1215f, 0.002f, 0.1531f, 0.030f}},
        {TEXT("hallway"), {0.3645f, 1.0f, 0.7079f, 1.49f, 0.59f, 0.2458f, 0.007f, 1.6615f, 0.011f}},
        {TEXT("stonecorridor"), {1.0f, 1.0f, 0.7612f, 2.70f, 0.79f, 0.2472f, 0.013f, 1.5758f, 0.020f}},
        {TEXT("alley"), {1.0f, 0.30f, 0.7328f, 1.49f, 0.86f, 0.2500f, 0.007f, 0.9954f, 0.011f}},
        {TEXT("forest"), {1.0f, 0.30f, 0.0224f, 1.49f, 0.54f, 0.0525f, 0.162f, 0.7682f, 0.088f}},
        {TEXT("city"), {1.0f, 0.50f, 0.3981f, 1.49f, 0.67f, 0.0730f, 0.007f, 0.1427f, 0.011f}},
        {TEXT("mountains"), {1.0f, 0.27f, 0.0562f, 1.49f, 0.21f, 0.0407f, 0.300f, 0.1919f, 0.100f}},
        {TEXT("quarry"), {1.0f, 1.0f, 0.3162f, 1.49f, 0.83f, 0.0f, 0.061f, 1.7783f, 0.025f}},
        {TEXT("plain"), {1.0f, 0.21f, 0.1000f, 1.49f, 0.50f, 0.0585f, 0.179f, 0.1089f, 0.100f}},
        {TEXT("parkinglot"), {1.0f, 1.0f, 1.0f, 1.65f, 1.50f, 0.2082f, 0.008f, 0.2652f, 0.012f}},
        {TEXT("sewerpipe"), {0.3071f, 0.80f, 0.3162f, 2.81f, 0.14f, 1.6387f, 0.014f, 3.2471f, 0.021f}},
        {TEXT("underwater"), {0.3645f, 1.0f, 0.0100f, 1.49f, 0.10f, 0.5963f, 0.007f, 7.0795f, 0.011f}},
        {TEXT("drugged"), {0.4287f, 0.50f, 1.0f, 8.39f, 1.39f, 0.8760f, 0.002f, 3.1081f, 0.030f}},
        {TEXT("dizzy"), {0.3645f, 0.60f, 0.6310f, 17.24f, 0.56f, 0.1392f, 0.020f, 0.4937f, 0.030f}},
        {TEXT("psychotic"), {0.0625f, 0.50f, 0.8404f, 7.56f, 0.91f, 0.4864f, 0.020f, 2.4378f, 0.030f}}};

    struct FNamedGunshot { const TCHAR* FileName; FRedFactionGunshot Gun; };
    // RF gives nearly every gun 10 m and 80 %. Loudness follows the real ones:
    // a silencer takes most of a shot away, a rifle carries across the level.
    const FNamedGunshot NamedGunshots[] = {
        {TEXT("handgun_fire01.wav"), {1.10f, 1.5f, 0.55f}},
        {TEXT("silencer_01.wav"), {0.60f, 0.35f, 0.0f}},
        {TEXT("machine_loop.wav"), {1.05f, 1.6f, 0.50f}},
        {TEXT("machine_loop_02.wav"), {0.95f, 1.6f, 0.50f}},
        {TEXT("assault_loop.wav"), {1.15f, 2.0f, 0.65f}},
        {TEXT("assault_burst.wav"), {1.05f, 2.0f, 0.65f}},
        {TEXT("heavymachinegun.wav"), {1.10f, 2.4f, 0.80f}},
        {TEXT("heavymachinegun_02.wav"), {1.10f, 2.4f, 0.80f}},
        {TEXT("shotgun_01.wav"), {1.25f, 2.0f, 0.85f}},
        {TEXT("shotgun_02.wav"), {1.25f, 2.1f, 0.90f}},
        {TEXT("sniper_fire_01.wav"), {1.25f, 2.6f, 0.95f}},
        {TEXT("sniper_fire_02.wav"), {1.25f, 2.6f, 0.95f}},
        {TEXT("rail_fire_01.wav"), {1.20f, 2.6f, 0.90f}},
        {TEXT("rocket_launch_01.wav"), {1.10f, 1.8f, 0.75f}},
        {TEXT("rocket_lob.wav"), {1.10f, 1.8f, 0.75f}}};
    constexpr float DelayFrom = 1200.0f; // Closer, the delay cannot be heard.
    constexpr int32 MaximumTravelling = 24;
    constexpr double EchoPauseSeconds = 0.18;

    // Water swallows the high notes; the bands lie side by side.
    FSubmixEffectSubmixEQSettings WaterSettings(const float Share)
    {
        FSubmixEffectSubmixEQSettings Settings;
        const auto Band = [&Settings, Share](const float Frequency, const float GainDb)
        {
            FSubmixEffectEQBand& Added = Settings.EQBands.AddDefaulted_GetRef();
            Added.Frequency = Frequency;
            Added.Bandwidth = 2.0f;
            Added.GainDb = GainDb * Share;
            Added.bEnabled = Share > 0.0f;
        };
        Band(1600.0f, -10.0f);
        Band(4000.0f, -24.0f);
        Band(11000.0f, -36.0f);
        return Settings;
    }
}

bool FRedFactionUnrealAudio::IsEnabled() { return GUnrealAudio; }
void FRedFactionUnrealAudio::SetEnabled(const bool bEnabled) { GUnrealAudio = bEnabled; }
bool FRedFactionUnrealAudio::IsActive() { return bActive; }

void FRedFactionUnrealAudio::ResetFromCommandLine()
{
    FString Value;
    FParse::Value(FCommandLine::Get(), TEXT("RFUnrealAudio="), Value);
    GUnrealAudio = !Value.Equals(TEXT("Off"), ESearchCase::IgnoreCase);
}

FRedFactionRoomEcho FRedFactionUnrealAudio::ResolveEcho(const FString& EaxEffect)
{
    for (const FNamedEcho& Named : NamedEchoes)
    {
        if (EaxEffect.Equals(Named.Name, ESearchCase::IgnoreCase)) return Named.Echo;
    }
    return NamedEchoes[0].Echo;
}

void FRedFactionUnrealAudio::Dress(FSoundAttenuationSettings& Settings, const bool bUnreal)
{
    // How far a sound carries stays as RF made it; this only colours it.
    const bool bDress = bUnreal && Settings.bAttenuate && Settings.bSpatialize;
    Settings.bEnableOcclusion = bDress;
    Settings.bUseComplexCollisionForOcclusion = true;
    Settings.OcclusionTraceChannel = WallChannel;
    Settings.OcclusionLowPassFilterFrequency = 1400.0f;
    Settings.OcclusionVolumeAttenuation = 0.6f;
    Settings.OcclusionInterpolationTime = 0.25f;
    Settings.bAttenuateWithLPF = bDress;
    Settings.AbsorptionMethod = EAirAbsorptionMethod::Linear;
    Settings.LPFRadiusMin = 1500.0f;
    Settings.LPFRadiusMax = FMath::Max(3000.0f, static_cast<float>(Settings.AttenuationShapeExtents.X) + Settings.FalloffDistance);
    Settings.LPFFrequencyAtMin = 20000.0f;
    Settings.LPFFrequencyAtMax = 3000.0f;
    // Near sounds are heard directly, far ones mostly from the walls.
    Settings.bEnableReverbSend = bDress;
    Settings.ReverbSendMethod = EReverbSendMethod::Linear;
    Settings.ReverbWetLevelMin = 0.6f;
    Settings.ReverbWetLevelMax = 1.0f;
    Settings.ReverbDistanceMin = 300.0f;
    Settings.ReverbDistanceMax = 6000.0f;
}

FVector FRedFactionUnrealAudio::ClearOfWall(const UObject* Context, const FVector& Location)
{
    const APlayerCameraManager* Camera = bActive && Context ? UGameplayStatics::GetPlayerCameraManager(Context, 0) : nullptr;
    if (!Camera) return Location;
    const FVector ToEar = Camera->GetCameraLocation() - Location;
    return Location + ToEar.GetClampedToMaxSize(FMath::Min(15.0, ToEar.Size() * 0.5));
}

const FRedFactionGunshot* FRedFactionUnrealAudio::FindGunshot(const FString& FileName)
{
    for (const FNamedGunshot& Named : NamedGunshots)
    {
        if (FileName.Equals(Named.FileName, ESearchCase::IgnoreCase)) return &Named.Gun;
    }
    return nullptr;
}

bool FRedFactionUnrealAudio::PlayGunshot(const AActor* Shooter, UAudioComponent* Voice, const FString& FileName,
    const float Volume, const float MinimumDistance, const bool bLooping)
{
    UWorld* World = Shooter ? Shooter->GetWorld() : nullptr;
    auto* Audio = World ? World->GetSubsystem<URedFactionUnrealAudioSubsystem>() : nullptr;
    const FRedFactionGunshot* Gun = bActive && Audio && Voice ? FindGunshot(FileName) : nullptr;
    const APlayerCameraManager* Camera = Gun ? UGameplayStatics::GetPlayerCameraManager(World, 0) : nullptr;
    if (!Camera)
    {
        if (Voice) Voice->SoundClassOverride = nullptr;
        return false;
    }
    const FVector Ear = Camera->GetCameraLocation();
    URedFactionUnrealAudioSubsystem::FTravellingShot Shot;
    Shot.FileName = FileName;
    Shot.Location = Shooter->GetActorLocation() + FVector(0, 0, 40);
    Shot.Volume = FMath::Min(Volume * Gun->Loudness, 1.0f);
    Shot.MinimumDistance = MinimumDistance * Gun->Reach;
    const float Distance = FVector::Dist(Ear, Shot.Location);
    Shot.Time = World->GetTimeSeconds() + Distance / SoundSpeed;
    if (Distance < 2500.0f) Audio->MakeOthersGiveWay(Gun->Force * (1.0f - Distance / 2500.0f));
    if (bLooping || Distance < DelayFrom)
    {
        FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(Voice, Shot.MinimumDistance, Shot.Volume);
        Voice->SoundClassOverride = Audio->GunClass;
        Voice->SetVolumeMultiplier(Shot.Volume);
        Voice->Play();
    }
    else if (Audio->Travelling.Num() < MaximumTravelling)
    {
        // Light first, then the bang.
        Audio->Travelling.Add(Shot);
    }
    if (!bLooping) Audio->EchoGunshot(Shooter, Shot, *Gun, Ear);
    return true;
}

void URedFactionUnrealAudioSubsystem::EchoGunshot(
    const AActor* Shooter, const FTravellingShot& Shot, const FRedFactionGunshot& Gun, const FVector& Ear)
{
    UWorld* World = GetWorld();
    const double Now = World->GetTimeSeconds();
    double& NextEcho = NextEchoes.FindOrAdd(Shooter);
    const float Reach = Shot.MinimumDistance * 100.0f;
    if (Gun.Force <= 0.0f || Now < NextEcho || FVector::Dist(Ear, Shot.Location) > Reach * 6.0f) return;
    NextEcho = Now + EchoPauseSeconds;
    if (NextEchoes.Num() > 64)
    {
        for (auto It = NextEchoes.CreateIterator(); It; ++It) if (!It.Key().IsValid()) It.RemoveCurrent();
    }

    // The two walls that answer loudest, and late enough to be heard apart
    // from the shot. The room's own reverb has everything nearer.
    TArray<FTravellingShot, TInlineAllocator<8>> Answers;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionGunshotEcho), true);
    for (int32 Direction = 0; Direction < 8; ++Direction)
    {
        FHitResult Hit;
        const FVector Way = FRotator(0.0, Direction * 45.0, 0.0).Vector();
        if (!World->LineTraceSingleByChannel(Hit, Shot.Location, Shot.Location + Way * 9000.0,
            FRedFactionUnrealAudio::WallChannel, Query)) continue;
        const FVector Wall = Hit.Location + Hit.ImpactNormal * 30.0;
        const float Travelled = Hit.Distance + FVector::Dist(Wall, Ear);
        const float Late = (Travelled - FVector::Dist(Shot.Location, Ear)) / FRedFactionUnrealAudio::SoundSpeed;
        if (Late < 0.05f) continue;
        FTravellingShot& Answer = Answers.Add_GetRef(Shot);
        Answer.Time = Now + Travelled / FRedFactionUnrealAudio::SoundSpeed;
        Answer.Location = Wall;
        Answer.Volume = Shot.Volume * 0.55f * Gun.Force * FMath::Min(1.0f, Reach / FMath::Max(Hit.Distance, 1.0f));
        // Every metre and the stone itself take the sharpness away.
        Answer.LowPass = FMath::GetMappedRangeValueClamped(FVector2f(1700.0f, 12000.0f), FVector2f(4500.0f, 1500.0f), Travelled);
    }
    Answers.Sort([](const FTravellingShot& Left, const FTravellingShot& Right) { return Left.Volume > Right.Volume; });
    for (int32 Index = 0; Index < FMath::Min(Answers.Num(), 2) && Travelling.Num() < MaximumTravelling; ++Index)
    {
        if (Answers[Index].Volume >= 0.04f) Travelling.Add(Answers[Index]);
    }
}

void URedFactionUnrealAudioSubsystem::PlayArrivedShots()
{
    const double Now = GetWorld()->GetTimeSeconds();
    for (int32 Index = Travelling.Num() - 1; Index >= 0; --Index)
    {
        if (Travelling[Index].Time > Now) continue;
        const FTravellingShot Shot = MoveTemp(Travelling[Index]);
        Travelling.RemoveAtSwap(Index);
        USoundWaveProcedural* Wave = nullptr;
        FString Error;
        if (!FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(this, Shot.FileName, Wave, Error, false, GetWorld()) || !Wave) continue;
        USoundAttenuation* Attenuation = NewObject<USoundAttenuation>(Wave);
        Attenuation->Attenuation = FRedFactionGlobalSoundRuntime::BuildRetailPositionedAttenuation(Shot.MinimumDistance, Shot.Volume);
        Wave->SoundClassObject = GunClass;
        UAudioComponent* Voice = UGameplayStatics::SpawnSoundAtLocation(this, Wave,
            FRedFactionUnrealAudio::ClearOfWall(this, Shot.Location), FRotator::ZeroRotator, Shot.Volume, 1.0f, 0.0f, Attenuation, nullptr, true);
        if (Voice && Shot.LowPass > 0.0f)
        {
            Voice->SetLowPassFilterEnabled(true);
            Voice->SetLowPassFilterFrequency(Shot.LowPass);
        }
    }
}

void URedFactionUnrealAudioSubsystem::SetOthersVolume(const float Volume)
{
    FAudioDevice* Device = GetWorld() ? GetWorld()->GetAudioDeviceRaw() : nullptr;
    if (!Device || !GunMix || !OtherClass || FMath::IsNearlyEqual(Volume, OthersVolume, 0.01f)) return;
    // Down at once, back as slowly as an ear recovers.
    Device->SetSoundMixClassOverride(GunMix, OtherClass, Volume, 1.0f, Volume < OthersVolume ? 0.02f : 0.7f, false);
    OthersVolume = Volume;
}

void URedFactionUnrealAudioSubsystem::MakeOthersGiveWay(const float Force)
{
    FAudioDevice* Device = GetWorld() ? GetWorld()->GetAudioDeviceRaw() : nullptr;
    if (!Device) return;
    if (!GunMix)
    {
        GunClass = NewObject<USoundClass>(this, TEXT("RedFactionGuns"));
        OtherClass = NewObject<USoundWaveProcedural>(this)->GetSoundClass();
        GunMix = NewObject<USoundMix>(this, TEXT("RedFactionGunMix"));
        GunMix->InitialDelay = 0.0f;
        GunMix->FadeInTime = 0.0f;
        GunMix->FadeOutTime = 0.3f;
        GunMix->Duration = -1.0f;
        Device->RegisterSoundClass(GunClass);
        Device->PushSoundMixModifier(GunMix);
        FRedFactionGameSettings::ApplyVolumes(GetWorld(), GunClass);
    }
    const float Wanted = 1.0f - 0.5f * FMath::Clamp(Force, 0.0f, 1.0f);
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < OthersHushedUntil && Wanted >= OthersVolume) { OthersHushedUntil = FMath::Max(OthersHushedUntil, Now + 0.15); return; }
    OthersHushedUntil = Now + 0.15;
    SetOthersVolume(Wanted);
}

bool URedFactionUnrealAudioSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionUnrealAudioSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionUnrealAudioSubsystem, STATGROUP_Tickables);
}

void URedFactionUnrealAudioSubsystem::Deinitialize()
{
    SetActive(false);
    Super::Deinitialize();
}

void URedFactionUnrealAudioSubsystem::SetActive(const bool bWanted)
{
    if (bApplied == bWanted) return;
    bApplied = bWanted;
    FRedFactionUnrealAudio::bActive = bWanted;
    UWorld* World = GetWorld();
    // Sounds that already play follow, such as machines that never stop.
    for (TObjectIterator<UAudioComponent> It; It; ++It)
    {
        if (It->GetWorld() != World || !It->bOverrideAttenuation || It->IsTemplate()) continue;
        FSoundAttenuationSettings Settings = It->AttenuationOverrides;
        FRedFactionUnrealAudio::Dress(Settings, bWanted);
        It->AdjustAttenuation(Settings);
    }
    CurrentEcho.Reset();
    NextRoomSeconds = NextWallSeconds = 0.0;
    if (!bWanted)
    {
        if (World)
        {
            if (FAudioDevice* Device = World->GetAudioDeviceRaw())
            {
                Device->DeactivateReverbEffect(EchoTag);
                SetOthersVolume(1.0f);
                if (GunMix) Device->PopSoundMixModifier(GunMix);
            }
            if (Water) UAudioMixerBlueprintLibrary::RemoveMasterSubmixEffect(World, Water);
        }
        Water = nullptr;
        WaterShare = 0.0f;
        GunMix = nullptr;
        GunClass = OtherClass = nullptr;
        OthersVolume = 1.0f;
        Travelling.Reset();
        NextEchoes.Reset();
    }
}

void URedFactionUnrealAudioSubsystem::Tick(const float DeltaTime)
{
    Super::Tick(DeltaTime);
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_DedicatedServer) return;
    SetActive(FRedFactionUnrealAudio::IsEnabled() &&
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) == ERedFactionGraphicsPipeline::Unreal);
    if (!bApplied) return;
    PlayArrivedShots();
    if (OthersVolume < 1.0f && World->GetTimeSeconds() >= OthersHushedUntil) SetOthersVolume(1.0f);

    const double Now = World->GetRealTimeSeconds();
    if (Now >= NextWallSeconds)
    {
        NextWallSeconds = Now + 1.0;
        CurrentLevel.Reset();
        for (TActorIterator<ARedFactionImportedLevelActor> It(World); It; ++It)
            if (It->IsImportedRuntimeGeometryPublished()) CurrentLevel = *It;
        LetWallsBlockSound();
    }
    if (Now >= NextRoomSeconds)
    {
        NextRoomSeconds = Now + 0.2;
        UpdateRoom(CurrentLevel.Get());
    }
    UpdateWater(CurrentLevel.IsValid() && CurrentLevel->IsViewUnderLiquid(), DeltaTime);
}

void URedFactionUnrealAudioSubsystem::LetWallsBlockSound()
{
    const auto Block = [](UPrimitiveComponent* Mesh)
    {
        if (Mesh && Mesh->GetCollisionResponseToChannel(FRedFactionUnrealAudio::WallChannel) != ECR_Block)
            Mesh->SetCollisionResponseToChannel(FRedFactionUnrealAudio::WallChannel, ECR_Block);
    };
    if (CurrentLevel.IsValid()) Block(CurrentLevel->ProceduralMeshComponent);
    // Doors and lifts shut sound out too, and let it through once they open.
    for (TActorIterator<ARedFactionMovingGeometryActor> It(GetWorld()); It; ++It)
    {
        TInlineComponentArray<UProceduralMeshComponent*> Solids(*It);
        for (UProceduralMeshComponent* Solid : Solids) Block(Solid);
    }
}

void URedFactionUnrealAudioSubsystem::UpdateRoom(const ARedFactionImportedLevelActor* Level)
{
    FAudioDevice* Device = GetWorld()->GetAudioDeviceRaw();
    const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
    if (!Device || !Camera) return;
    FString Wanted;
    if (Level)
    {
        if (Level->IsViewUnderLiquid()) Wanted = TEXT("underwater");
        else
        {
            const FVector Ear = Level->GetActorTransform().InverseTransformPosition(Camera->GetCameraLocation());
            // The smallest room around the ear; small rooms lie inside large bounds.
            double Smallest = TNumericLimits<double>::Max();
            for (const FRedFactionRoomGeometry& Room : Level->ImportedLevel.Rooms)
            {
                const FBox Bounds(Room.BoundsMin, Room.BoundsMax);
                if (Room.bSkyRoom || Room.bDetailRoom || !Bounds.IsInsideOrOn(Ear) || Bounds.GetVolume() >= Smallest) continue;
                Smallest = Bounds.GetVolume();
                Wanted = Room.EaxEffect.IsEmpty() ? FString(TEXT("generic")) : Room.EaxEffect.ToLower();
            }
            // Between rooms, as in a doorway, the last echo goes on.
            if (Wanted.IsEmpty()) Wanted = CurrentEcho.IsEmpty() ? FString(TEXT("generic")) : CurrentEcho;
        }
    }
    if (Wanted == CurrentEcho) return;
    CurrentEcho = Wanted;
    if (Wanted.IsEmpty())
    {
        Device->DeactivateReverbEffect(EchoTag);
        return;
    }
    TObjectPtr<UReverbEffect>& Effect = Echoes.FindOrAdd(Wanted);
    if (!Effect)
    {
        const FRedFactionRoomEcho Echo = FRedFactionUnrealAudio::ResolveEcho(Wanted);
        Effect = NewObject<UReverbEffect>(this);
        Effect->Density = Echo.Density;
        Effect->Diffusion = Echo.Diffusion;
        // Unreal ignores LateGain, so it goes into the one gain it does use.
        Effect->Gain = FMath::Min(1.0f, 0.3162f * Echo.LateGain);
        Effect->GainHF = Echo.GainHF;
        Effect->DecayTime = FMath::Min(Echo.DecaySeconds, LongestEchoSeconds);
        Effect->DecayHFRatio = Echo.DecayHFRatio;
        Effect->ReflectionsGain = Echo.ReflectionsGain;
        Effect->ReflectionsDelay = Echo.ReflectionsDelay;
        Effect->LateGain = Echo.LateGain;
        Effect->LateDelay = Echo.LateDelay;
        Effect->AirAbsorptionGainHF = 0.994f;
    }
    Device->ActivateReverbEffect(Effect, EchoTag, 1.0f, EchoVolume, 0.6f);
}

void URedFactionUnrealAudioSubsystem::UpdateWater(const bool bUnderwater, const float DeltaTime)
{
    const float Next = FMath::FInterpConstantTo(WaterShare, bUnderwater ? 1.0f : 0.0f, DeltaTime, 5.0f);
    if (Next == WaterShare && (Water || Next == 0.0f)) return;
    WaterShare = Next;
    if (!Water)
    {
        Water = NewObject<USubmixEffectSubmixEQPreset>(this);
        Water->SetSettings(WaterSettings(WaterShare));
        UAudioMixerBlueprintLibrary::AddMasterSubmixEffect(this, Water);
        return;
    }
    Water->SetSettings(WaterSettings(WaterShare));
}
