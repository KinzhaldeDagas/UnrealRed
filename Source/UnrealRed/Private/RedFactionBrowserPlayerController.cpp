#include "RedFactionBrowserPlayerController.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
#include "RedFactionGlassPhysics.h"
#include "RedFactionMuzzleBlast.h"
#include "RedFactionRealLevelTestFixture.h"
#endif
#include "Misc/ScopeExit.h"
#include "RedFactionBrowserHUD.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "RedFactionBrowserGameMode.h"
#include "RedFactionCaptureTheFlag.h"
#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "RedFactionNativeRandomSubsystem.h"
#include "RedFactionVRSubsystem.h"
#include "RedFactionInstallFolderPicker.h"
#include "RedFactionMultiplayerSpawnSlots.h"

#include "SRedFactionAssetBrowser.h"
#include "SRedFactionMainMenu.h"
#include "RedFactionSavedInstall.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "MediaPlayer.h"
#include "IMediaEventSink.h"
#include "MediaSoundComponent.h"
#include "MediaTexture.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Damage.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionAIController.h"
#include "RedFactionCampaign.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCorpseActor.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionCombatMath.h"
#include "RedFactionGlassPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionCreatureActor.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionSecurityCameraActor.h"
#include "RedFactionNativeConstructorRoom.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionInstallSourceSnapshot.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionSky.h"
#include "RedFactionUnrealAudio.h"
#include "RedFactionWeaponImpactDecalActor.h"
#include "RedFactionWeaponImpactRouting.h"
#include "RedFactionWeaponGeomod.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionWeaponProjectileActor.h"
#include "RedFactionWeaponTrace.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "TimerManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/ChildConnection.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "UObject/UnrealType.h"
#if PLATFORM_MAC || PLATFORM_LINUX
#include <fcntl.h>
#endif
#endif

#if WITH_EDITOR
#include "DesktopPlatformModule.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionBrowser, Log, All);

namespace
{
    URedFactionLocalMultiplayerSubsystem* ResolveLocalMultiplayerSubsystem(
        const ARedFactionBrowserPlayerController* Controller)
    {
        UGameInstance* Instance = Controller ? Controller->GetGameInstance() : nullptr;
        return Instance ? Instance->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    }

    bool IsRetailLockParticipantEligible(const ARedFactionBrowserCharacter* Candidate,
        const bool bLanMatch)
    {
        if (!Candidate) { return false; }
        if (!Candidate->IsPlayerControlled() && !Candidate->GetPlayerState()) { return true; }
        // RF 0x4BCE50 excludes local viewport entries, not every network player.
        // This LAN mode has one viewport; the caller separately excludes self.
        const AController* Owner = Candidate->GetController();
        return bLanMatch && IsValid(Owner) && Owner->GetPawn() == Candidate;
    }

    constexpr float RetailRocketLockRangeCentimeters = 100.0f * 100.0f;
    constexpr float RetailRocketLockHalfAngleDegrees = 30.0f;
    constexpr double RetailRocketLockDurationSeconds = 2.75;
    constexpr double RetailRocketLockScanIntervalSeconds = 0.075;
    constexpr float RetailRocketHomingTurnTime = 5.0f;
    constexpr float RetailRocketHomingViewConeDegrees = 45.0f;
    constexpr float RetailRocketHomingScanRangeCentimeters = 150.0f * 100.0f;
    constexpr float RetailRocketHomingWakeupTimeSeconds = 0.33333f;
    constexpr double StartupLogoDecodeTimeoutSeconds = 30.0;
    constexpr double OptionalMovieDecodeTimeoutSeconds = 300.0;
    constexpr double PreviewEnemyRespawnDelaySeconds = 1.0;
    constexpr double RetailWeaponSelectorInputGateSeconds = 0.4;
    constexpr int32 ImportedLevelTransitionMaxAttempts = 3;
    constexpr double ImportedLevelTransitionBaseRetryDelaySeconds = 0.5;

    struct FRedFactionExperienceProfile
    {
        ERedFactionGraphicsPipeline GraphicsPipeline =
            ERedFactionGraphicsPipeline::Unreal;
        ERedFactionGlassPipeline GlassPipeline =
            ERedFactionGlassPipeline::Unreal;
        ERedFactionAssetDestructionPipeline AssetDestructionPipeline =
            ERedFactionAssetDestructionPipeline::UnrealGeo;
        EUnrealGeoDestructionPipeline UnrealGeoDestructionPipeline =
            EUnrealGeoDestructionPipeline::Unreal;
        ERedFactionRespawnPipeline RespawnPipeline =
            ERedFactionRespawnPipeline::Unreal;

        static FRedFactionExperienceProfile ForExperience(
            const ERedFactionExperience Experience)
        {
            FRedFactionExperienceProfile Profile;
            if (Experience == ERedFactionExperience::Original)
            {
                Profile.GraphicsPipeline =
                    ERedFactionGraphicsPipeline::Original;
                Profile.GlassPipeline = ERedFactionGlassPipeline::Original;
                Profile.AssetDestructionPipeline =
                    ERedFactionAssetDestructionPipeline::Original;
                Profile.UnrealGeoDestructionPipeline =
                    EUnrealGeoDestructionPipeline::Original;
                Profile.RespawnPipeline =
                    ERedFactionRespawnPipeline::Original;
            }
            return Profile;
        }
    };

    ERedFactionExperience ResolveExperienceFromGraphicsPipeline(
        const ERedFactionGraphicsPipeline GraphicsPipeline)
    {
        return GraphicsPipeline == ERedFactionGraphicsPipeline::Original
            ? ERedFactionExperience::Original
            : ERedFactionExperience::Unreal;
    }

    enum class ERedFactionImportedLevelTransitionAttemptOutcome : uint8
    {
        Success,
        PlayerUnavailable,
        ReplacementFailed
    };

    struct FRedFactionImportedLevelTransitionRetryDecision
    {
        bool bShouldRetry = false;
        bool bTerminalFailure = false;
        double NextAttemptTimeSeconds = 0.0;
    };

    FRedFactionImportedLevelTransitionRetryDecision ResolveImportedLevelTransitionRetryDecision(
        const ERedFactionImportedLevelTransitionAttemptOutcome Outcome,
        const int32 AttemptsPerformed,
        const double CurrentTimeSeconds)
    {
        if (Outcome == ERedFactionImportedLevelTransitionAttemptOutcome::Success)
        {
            return {};
        }

        if (AttemptsPerformed >= ImportedLevelTransitionMaxAttempts)
        {
            return { false, true, 0.0 };
        }

        const int32 RetryExponent = FMath::Max(AttemptsPerformed - 1, 0);
        const double RetryDelaySeconds =
            ImportedLevelTransitionBaseRetryDelaySeconds *
            FMath::Pow(2.0, static_cast<double>(RetryExponent));
        return { true, false, CurrentTimeSeconds + RetryDelaySeconds };
    }

    bool IsImportedLevelTransitionRetryReady(
        const double CurrentTimeSeconds,
        const double NextAttemptTimeSeconds)
    {
        return CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) >=
            NextAttemptTimeSeconds;
    }

    bool ShouldHandoffStandaloneEnemyCorpse(
        const bool bHasAuthority,
        const bool bMultiplayerLevel,
        const bool bCombatDead,
        const bool bDeathPresentationFinalized,
        const bool bAlreadyDedicatedCorpse)
    {
        // entity_update_death (0x004283B0) reaches sub_420140 only after the
        // death action has completed. Ordinary standalone entities then hand
        // their presentation to a separately allocated type-7 object; they do
        // not retain and mutate the dying type-4 entity in place.
        return bHasAuthority &&
            !bMultiplayerLevel &&
            bCombatDead &&
            bDeathPresentationFinalized &&
            !bAlreadyDedicatedCorpse;
    }

    enum class ERedFactionMovieContinuation : uint8
    {
        None,
        ShowLegalLoading,
        EnterLoadedLevel,
        ResumeMenuPanel,
        ShowCredits
    };

    ERedFactionMovieContinuation ResolveMovieContinuation(const ERedFactionMoviePurpose Purpose)
    {
        switch (Purpose)
        {
        case ERedFactionMoviePurpose::StartupLogo:
            return ERedFactionMovieContinuation::ShowLegalLoading;
        case ERedFactionMoviePurpose::CampaignIntro:
            return ERedFactionMovieContinuation::EnterLoadedLevel;
        case ERedFactionMoviePurpose::MenuTrailer:
            return ERedFactionMovieContinuation::ResumeMenuPanel;
        case ERedFactionMoviePurpose::CampaignEnd:
            return ERedFactionMovieContinuation::ShowCredits;
        default:
            return ERedFactionMovieContinuation::None;
        }
    }

    double ResolveMovieDecodeTimeoutSeconds(const ERedFactionMoviePurpose Purpose)
    {
        return Purpose == ERedFactionMoviePurpose::StartupLogo
            ? StartupLogoDecodeTimeoutSeconds
            : OptionalMovieDecodeTimeoutSeconds;
    }

    FString QuoteProcessArgument(const FString& Argument)
    {
        FString Escaped = Argument;
        Escaped.ReplaceInline(TEXT("\""), TEXT("\\\""));
        return FString::Printf(TEXT("\"%s\""), *Escaped);
    }

    FString FindFfmpegExecutable()
    {
        TArray<FString> Candidates;
        const FString ConfiguredPath = FPlatformMisc::GetEnvironmentVariable(TEXT("UNREALRED_FFMPEG"));
        if (!ConfiguredPath.IsEmpty())
        {
            Candidates.Add(ConfiguredPath);
        }

#if PLATFORM_MAC
        Candidates.Add(FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries/ThirdParty/FFmpeg/Mac/ffmpeg")));
        Candidates.Add(TEXT("/opt/homebrew/bin/ffmpeg"));
        Candidates.Add(TEXT("/usr/local/bin/ffmpeg"));
#elif PLATFORM_WINDOWS
        Candidates.Add(FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries/ThirdParty/FFmpeg/Win64/ffmpeg.exe")));
#elif PLATFORM_LINUX
        Candidates.Add(FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries/ThirdParty/FFmpeg/Linux/ffmpeg")));
        Candidates.Add(TEXT("/usr/bin/ffmpeg"));
        Candidates.Add(TEXT("/usr/local/bin/ffmpeg"));
#endif

        for (FString Candidate : Candidates)
        {
            Candidate.TrimStartAndEndInline();
            FPaths::NormalizeFilename(Candidate);
            if (IFileManager::Get().FileExists(*Candidate))
            {
                return FPaths::ConvertRelativePathToFull(Candidate);
            }
        }
        return FString();
    }

    bool IsBinkOneMovie(const FString& MoviePath)
    {
        TUniquePtr<IFileHandle> FileHandle(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*MoviePath));
        uint8 Signature[4] = {};
        return FileHandle &&
            FileHandle->Size() >= UE_ARRAY_COUNT(Signature) &&
            FileHandle->Read(Signature, UE_ARRAY_COUNT(Signature)) &&
            Signature[0] == 'B' &&
            Signature[1] == 'I' &&
            Signature[2] == 'K';
    }

    FString BuildDecodedMovieCachePath(const FString& MoviePath)
    {
        IFileManager& FileManager = IFileManager::Get();
        const FRedFactionInstallSourceFileStamp Stamp = RedFactionInstallSource::ReadPhysicalFileStamp(MoviePath);
        if (!Stamp.bValid || Stamp.bDirectory || Stamp.Size <= 0)
        {
            return FString();
        }
        // The decoder recipe is part of persistent ownership. Preserve physical
        // path case and subsecond source stamps, just as the install byte cache does.
        const FString FingerprintInput = FString::Printf(
            TEXT("bink1-h264-crf18-aac192-v2|%s|%lld|%lld|%lld"),
            *FPaths::ConvertRelativePathToFull(MoviePath),
            Stamp.Size,
            Stamp.ModificationTime.GetTicks(),
            Stamp.CreationTime.GetTicks());
        const FTCHARToUTF8 Utf8Fingerprint(*FingerprintInput);
        FSHAHash Fingerprint;
        FSHA1::HashBuffer(Utf8Fingerprint.Get(), Utf8Fingerprint.Length(), Fingerprint.Hash);
        const FString CacheDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("RedFactionMovieCache"));
        FileManager.MakeDirectory(*CacheDirectory, true);
        return FPaths::Combine(
            CacheDirectory,
            FString::Printf(TEXT("%s_%s.mp4"), *FPaths::GetBaseFilename(MoviePath), *Fingerprint.ToString()));
    }

    bool HasNonEmptyTrimmedValue(const FString& Value)
    {
        FString TrimmedValue = Value;
        TrimmedValue.TrimStartAndEndInline();
        return !TrimmedValue.IsEmpty();
    }

    bool LevelEntityHasWeaponLoadout(const FRedFactionLevelEntity& Entity)
    {
        return
            HasNonEmptyTrimmedValue(Entity.PrimaryWeapon) ||
            HasNonEmptyTrimmedValue(Entity.SecondaryWeapon) ||
            HasNonEmptyTrimmedValue(Entity.ItemDrop);
    }

    bool RequiresOriginalSourceWeaponLoadout(
        const ERedFactionAIPipeline Pipeline,
        const bool bHasSourceEntity)
    {
        return Pipeline == ERedFactionAIPipeline::Original && bHasSourceEntity;
    }

    bool TryFindBestWeaponLoadoutEntityIndex(
        const FRedFactionLevelGeometry& ImportedLevel,
        const FVector& DesiredLocation,
        const TSet<int32>& UsedEntityIndices,
        int32& OutEntityIndex)
    {
        auto FindBestIndex = [&ImportedLevel, &DesiredLocation](const TSet<int32>* ExcludedIndices) -> int32
        {
            double BestDistanceSquared = TNumericLimits<double>::Max();
            int32 BestEntityIndex = INDEX_NONE;
            for (int32 EntityIndex = 0; EntityIndex < ImportedLevel.Entities.Num(); ++EntityIndex)
            {
                if (ExcludedIndices && ExcludedIndices->Contains(EntityIndex))
                {
                    continue;
                }

                const FRedFactionLevelEntity& Entity = ImportedLevel.Entities[EntityIndex];
                if (!LevelEntityHasWeaponLoadout(Entity) || Entity.Position.ContainsNaN())
                {
                    continue;
                }

                const double DistanceSquared = FVector::DistSquared(DesiredLocation, Entity.Position);
                if (DistanceSquared < BestDistanceSquared)
                {
                    BestDistanceSquared = DistanceSquared;
                    BestEntityIndex = EntityIndex;
                }
            }

            return BestEntityIndex;
        };

        OutEntityIndex = FindBestIndex(&UsedEntityIndices);
        if (OutEntityIndex == INDEX_NONE && UsedEntityIndices.Num() > 0)
        {
            OutEntityIndex = FindBestIndex(nullptr);
        }

        return OutEntityIndex != INDEX_NONE;
    }

    bool ShouldRepeatHeldWeaponFire(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        return
            !WeaponProfile.bSemiAutomatic &&
            !WeaponProfile.bRemoteCharge &&
            !WeaponProfile.bRemoteChargeDetonator &&
            !(bAltFire && WeaponProfile.bAltZoom) &&
            !(bAltFire && WeaponProfile.bAltLock) &&
            !(bAltFire && WeaponProfile.bHasScanner) &&
            !(bAltFire && WeaponProfile.bAltCustomMode) &&
            (!bAltFire || WeaponProfile.bSupportsAltFire);
    }

    bool IsRetailWeaponSelectorInputGateActive(
        const double CurrentTimeSeconds,
        const double ExpirationTimeSeconds)
    {
        return CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) <
            ExpirationTimeSeconds;
    }

    int32 ApplyOwnedRemoteChargeCommand(
        UWorld* World,
        const AActor* ChargeOwner,
        const bool bDetonate)
    {
        if (!World || !IsValid(ChargeOwner))
        {
            return 0;
        }

        TArray<TWeakObjectPtr<ARedFactionWeaponProjectileActor>> MatchingCharges;
        for (TActorIterator<ARedFactionWeaponProjectileActor> ProjectileIterator(World);
             ProjectileIterator;
             ++ProjectileIterator)
        {
            ARedFactionWeaponProjectileActor* ProjectileActor = *ProjectileIterator;
            if (IsValid(ProjectileActor) && ProjectileActor->IsLiveRemoteChargeOwnedBy(ChargeOwner))
            {
                MatchingCharges.Add(ProjectileActor);
            }
        }

        int32 AppliedChargeCount = 0;
        for (const TWeakObjectPtr<ARedFactionWeaponProjectileActor>& WeakCharge : MatchingCharges)
        {
            ARedFactionWeaponProjectileActor* Charge = WeakCharge.Get();
            if (!IsValid(Charge))
            {
                continue;
            }

            const bool bApplied = bDetonate
                ? Charge->DetonateRemoteCharge(ChargeOwner)
                : Charge->DiscardRemoteCharge(ChargeOwner);
            if (bApplied)
            {
                ++AppliedChargeCount;
            }
        }

        return AppliedChargeCount;
    }

    bool IsWeaponAltZoomToggleSelected(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        return bAltFire && WeaponProfile.bAltZoom;
    }

    bool IsWeaponAltCustomModeToggleSelected(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        return bAltFire && WeaponProfile.bAltCustomMode;
    }

    bool IsWeaponScannerToggleSelected(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        return bAltFire && WeaponProfile.bHasScanner;
    }

    bool IsWeaponAltLockSelected(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        return bAltFire && WeaponProfile.bAltLock;
    }

    bool IsRetailRocketLockCandidateGeometry(
        const FVector& ViewLocation,
        const FVector& ViewForward,
        const FVector& CandidateAimLocation,
        float& OutAlignmentScore)
    {
        const FVector ToCandidate = CandidateAimLocation - ViewLocation;
        const float Distance = ToCandidate.Size();
        if (Distance <= KINDA_SMALL_NUMBER || Distance >= RetailRocketLockRangeCentimeters)
        {
            return false;
        }

        const FVector NormalizedForward = ViewForward.GetSafeNormal();
        if (NormalizedForward.IsNearlyZero())
        {
            return false;
        }

        const float Alignment = FVector::DotProduct(NormalizedForward, ToCandidate / Distance);
        const float MinimumAlignment = FMath::Cos(FMath::DegreesToRadians(RetailRocketLockHalfAngleDegrees));
        if (Alignment < MinimumAlignment)
        {
            return false;
        }

        // sub_4EB390 returns dot(view_forward, target_direction) - cos(30 deg),
        // and sub_4EB210 retains the largest score rather than the nearest target.
        OutAlignmentScore = Alignment - MinimumAlignment;
        return true;
    }

    bool IsRetailRocketLockReady(
        const bool bHasTarget,
        const double TargetStartTimeSeconds,
        const double CurrentTimeSeconds)
    {
        return bHasTarget &&
            TargetStartTimeSeconds >= 0.0 &&
            CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) >=
                TargetStartTimeSeconds + RetailRocketLockDurationSeconds;
    }

    int32 ResolveRetailRocketLockBeepDelayMilliseconds(
        const int32 RemainingLockMilliseconds)
    {
        // sub_4EAF20 rearms player +4012 with integer remaining_time / 5.
        return FMath::Max(RemainingLockMilliseconds, 0) / 5;
    }

    float ResolveInitialHeldWeaponFireDelay(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        const bool bContinuousMode = bAltFire
            ? WeaponProfile.bAltContinuousFire
            : WeaponProfile.bPrimaryContinuousFire;
        const bool bBurstMode = bAltFire
            ? WeaponProfile.bAltBurstFire
            : WeaponProfile.bPrimaryBurstFire;
        return bContinuousMode &&
            !bBurstMode &&
            !IsWeaponAltZoomToggleSelected(WeaponProfile, bAltFire) &&
            !IsWeaponAltLockSelected(WeaponProfile, bAltFire) &&
            !IsWeaponScannerToggleSelected(WeaponProfile, bAltFire) &&
            !IsWeaponAltCustomModeToggleSelected(WeaponProfile, bAltFire) &&
            (!bAltFire || WeaponProfile.bSupportsAltFire)
            ? FMath::Max(WeaponProfile.StartDelaySeconds, 0.0f)
            : 0.0f;
    }

    bool IsWeaponBurstModeSelected(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        if (bAltFire && !WeaponProfile.bSupportsAltFire)
        {
            return false;
        }
        return bAltFire
            ? WeaponProfile.bAltBurstFire
            : WeaponProfile.bPrimaryBurstFire;
    }

    int32 ResolveWeaponBurstRoundCount(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        return IsWeaponBurstModeSelected(WeaponProfile, bAltFire)
            ? FMath::Max(WeaponProfile.BurstCount, 1)
            : 1;
    }

    float ResolveWeaponBurstRoundDelay(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire)
    {
        return IsWeaponBurstModeSelected(WeaponProfile, bAltFire)
            ? FMath::Max(WeaponProfile.BurstDelaySeconds, 0.0f)
            : 0.0f;
    }

    enum class ERedFactionAuthoritativeFireAdmission : uint8
    {
        Admit,
        RejectActiveBurst,
        RejectNonLaunchAltMode,
        RejectUnprovenLock
    };

    enum class ERedFactionWeaponFireExecutionRole : uint8
    {
        AuthoritySimulation,
        OwningClientPrediction
    };

    enum class ERedFactionPredictedRemoteChargeTransition : uint8
    {
        None,
        SelectBaseWeapon,
        SelectDetonator
    };

    ERedFactionWeaponFireExecutionRole ResolveWeaponFireExecutionRole(
        const bool bHasAuthority)
    {
        return bHasAuthority
            ? ERedFactionWeaponFireExecutionRole::AuthoritySimulation
            : ERedFactionWeaponFireExecutionRole::OwningClientPrediction;
    }

    bool IsImportedLevelRpcGenerationValid(
        const bool bLevelReady,
        const int64 AppliedGeneration,
        const int64 RequestedGeneration)
    {
        return bLevelReady &&
            AppliedGeneration > 0 &&
            RequestedGeneration == AppliedGeneration;
    }

    bool IsImportedLevelGameplayRpcValid(
        const bool bRequestedActorIsResolvedGameplayLevel,
        const bool bLevelReady,
        const int64 AppliedGeneration,
        const int64 RequestedGeneration,
        const bool bConnectionReady)
    {
        return bConnectionReady &&
            bRequestedActorIsResolvedGameplayLevel &&
            IsImportedLevelRpcGenerationValid(
                bLevelReady,
                AppliedGeneration,
                RequestedGeneration);
    }

    bool ShouldSendWeaponFireTriggerRpc(
        const ERedFactionWeaponFireExecutionRole ExecutionRole,
        const bool bBurstContinuation)
    {
        return ExecutionRole == ERedFactionWeaponFireExecutionRole::OwningClientPrediction &&
            !bBurstContinuation;
    }

    ERedFactionPredictedRemoteChargeTransition ResolvePredictedRemoteChargeTransition(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile)
    {
        if (WeaponProfile.bRemoteChargeDetonator)
        {
            return ERedFactionPredictedRemoteChargeTransition::SelectBaseWeapon;
        }
        if (WeaponProfile.bRemoteCharge)
        {
            return ERedFactionPredictedRemoteChargeTransition::SelectDetonator;
        }
        return ERedFactionPredictedRemoteChargeTransition::None;
    }

    ERedFactionAuthoritativeFireAdmission ResolveAuthoritativeFireAdmission(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const bool bAltFire,
        const bool bAuthoritativeBurstActive,
        const bool bHasAuthoritativeHomingLock)
    {
        if (bAuthoritativeBurstActive)
        {
            return ERedFactionAuthoritativeFireAdmission::RejectActiveBurst;
        }

        if (bAltFire &&
            (!WeaponProfile.bSupportsAltFire ||
             WeaponProfile.bAltZoom ||
             WeaponProfile.bHasScanner ||
             WeaponProfile.bAltCustomMode))
        {
            return ERedFactionAuthoritativeFireAdmission::RejectNonLaunchAltMode;
        }

        if (bAltFire && WeaponProfile.bAltLock && !bHasAuthoritativeHomingLock)
        {
            return ERedFactionAuthoritativeFireAdmission::RejectUnprovenLock;
        }

        return ERedFactionAuthoritativeFireAdmission::Admit;
    }

    bool IsRetailManualRespawnReady(
        const double CurrentTimeSeconds,
        const double DeathTimeSeconds,
        const bool bForceRespawn)
    {
        return bForceRespawn ||
            (DeathTimeSeconds >= 0.0 &&
                CurrentTimeSeconds + KINDA_SMALL_NUMBER >= DeathTimeSeconds + 1.0);
    }

    bool IsRetailRespawnAdmissionReady(
        const bool bDeathPresentationFinalized,
        const double CurrentTimeSeconds,
        const double DeathTimeSeconds,
        const bool bForceRespawn)
    {
        // Manual input (0x4E1060) consumes its one-second event independently
        // of the dying body's action. Forced respawn instead originates in
        // the completed death transition (0x4E1D70).
        return bForceRespawn
            ? bDeathPresentationFinalized
            : IsRetailManualRespawnReady(CurrentTimeSeconds, DeathTimeSeconds, false);
    }

    bool ShouldAutomaticallyRequestPlayerRespawn(
        const ERedFactionRespawnPipeline RespawnPipeline,
        const bool bForceRespawn)
    {
        return bForceRespawn ||
            RespawnPipeline == ERedFactionRespawnPipeline::Unreal;
    }

    enum class ERedFactionRespawnTransactionDecision : uint8
    {
        AbortRetryable,
        ReadyForPossession,
        Commit,
    };

    ERedFactionRespawnTransactionDecision ResolveRespawnTransactionDecision(
        const bool bFreshBodyAllocated,
        const bool bFreshBodyResetSucceeded,
        const bool bFreshBodyDead,
        const bool bPossessionAttempted,
        const bool bFreshBodyPossessed)
    {
        if (!bFreshBodyAllocated ||
            !bFreshBodyResetSucceeded ||
            bFreshBodyDead)
        {
            return ERedFactionRespawnTransactionDecision::AbortRetryable;
        }
        if (!bPossessionAttempted)
        {
            return ERedFactionRespawnTransactionDecision::ReadyForPossession;
        }
        return bFreshBodyPossessed
            ? ERedFactionRespawnTransactionDecision::Commit
            : ERedFactionRespawnTransactionDecision::AbortRetryable;
    }

    enum class ERedFactionClientRespawnAckDecision : uint8
    {
        Reject,
        AwaitFreshPossession,
        Commit,
    };

    ERedFactionClientRespawnAckDecision ResolveClientRespawnAckDecision(
        const bool bContextValid,
        const bool bHasPossessedCharacter,
        const bool bPossessedCharacterDead)
    {
        if (!bContextValid)
        {
            return ERedFactionClientRespawnAckDecision::Reject;
        }
        if (!bHasPossessedCharacter || bPossessedCharacterDead)
        {
            return ERedFactionClientRespawnAckDecision::AwaitFreshPossession;
        }
        return ERedFactionClientRespawnAckDecision::Commit;
    }

    // Host controller ownership for corpse handoff/cleanup. The native type7
    // factory and deletion queues remain separate from this LAN adapter.
    struct FPlayerCorpseControllerContext
    {
        TWeakObjectPtr<ARedFactionBrowserPlayerController> Self;
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<APlayerState> Player;
        TWeakObjectPtr<APawn> Pawn;
        TWeakObjectPtr<ARedFactionMultiplayerGameState> State;
        TWeakObjectPtr<AGameStateBase> GeneralState;
        TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
        APlayerState* PlayerRaw = nullptr;
        APawn* PawnRaw = nullptr;
        ARedFactionMultiplayerGameState* StateRaw = nullptr;
        AGameStateBase* GeneralStateRaw = nullptr;
        ARedFactionImportedLevelActor* LevelRaw = nullptr;
        FRedFactionMultiplayerSessionSnapshot Session;
        FTransform Frame;
        int64 Generation = 0;
        uint64 Publication = 0;
        uint64 PawnOperation = 0;
        int32 Life = 0;
        int32 Round = 0;
        ERedFactionMultiplayerHUDMode Mode = ERedFactionMultiplayerHUDMode::Disabled;
        ERedFactionLocalMultiplayerMatchPhase Phase = ERedFactionLocalMultiplayerMatchPhase::Loading;
        bool bLocal = false;

        bool Capture(ARedFactionBrowserPlayerController* Owner)
        {
            Self = Owner;
            if (!Self.IsValid()) return false;
            PlayerRaw = Owner->GetPlayerState<APlayerState>(); Player = PlayerRaw;
            PawnRaw = Owner->GetPawn(); Pawn = PawnRaw;
            if ((PlayerRaw && !Player.IsValid()) || (PawnRaw && !Pawn.IsValid())) return false;
            if (const auto* RfPawn = Cast<ARedFactionBrowserCharacter>(PawnRaw))
                PawnOperation = RfPawn->GetCorpsePresentationOperationSerial();
            if (const auto* RfPlayer = Cast<ARedFactionMultiplayerPlayerState>(PlayerRaw))
                Life = RfPlayer->GetLifeSequence();
            World = Owner->GetWorld();
            if (!Self.IsValid() || !World.IsValid() || World->bIsTearingDown ||
                Owner->GetPawn() != PawnRaw || Owner->GetPlayerState<APlayerState>() != PlayerRaw ||
                (PawnRaw && !Pawn.IsValid()) || (PlayerRaw && !Player.IsValid())) return false;
            GeneralStateRaw = World->GetGameState<AGameStateBase>(); GeneralState = GeneralStateRaw;
            if (GeneralStateRaw && !GeneralState.IsValid()) return false;
            StateRaw = Cast<ARedFactionMultiplayerGameState>(GeneralStateRaw); State = StateRaw;
            if (State.IsValid())
            {
                bLocal = State->IsLocalMultiplayerSession();
                Session = State->GetSessionSnapshot();
                Mode = State->GetRetailHUDPresentation().Mode;
                Phase = State->GetLocalMultiplayerMatchState().Phase;
                Round = State->GetLocalMultiplayerMatchState().RoundSequence;
                LevelRaw = Session.ImportedLevelActor.Get(); Level = LevelRaw;
                if (LevelRaw && !Level.IsValid()) return false;
                if (Level.IsValid())
                {
                    Generation = Level->GetImportedLevelGeneration();
                    Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
                    Frame = Level->GetActorTransform();
                }
            }
            return PureCurrent();
        }

        bool PureCurrent() const
        {
            if (!Self.IsValid() || !World.IsValid() || World->bIsTearingDown ||
                !Self->HasAuthority() || Self->GetPawn() != PawnRaw ||
                Self->GetPlayerState<APlayerState>() != PlayerRaw ||
                (PawnRaw && !Pawn.IsValid()) || (PlayerRaw && !Player.IsValid()) ||
                (GeneralStateRaw && !GeneralState.IsValid()) ||
                World->GetGameState<AGameStateBase>() != GeneralStateRaw) return false;
            if (const auto* RfPawn = Cast<ARedFactionBrowserCharacter>(PawnRaw))
                if (RfPawn->GetCorpsePresentationOperationSerial() != PawnOperation) return false;
            if (const auto* RfPlayer = Cast<ARedFactionMultiplayerPlayerState>(PlayerRaw))
                if (RfPlayer->GetLifeSequence() != Life) return false;
            if (StateRaw)
            {
                if (!State.IsValid() || State->IsLocalMultiplayerSession() != bLocal ||
                    State->GetRetailHUDPresentation().Mode != Mode ||
                    State->GetLocalMultiplayerMatchState().Phase != Phase ||
                    State->GetLocalMultiplayerMatchState().RoundSequence != Round) return false;
                const auto& Current = State->GetSessionSnapshot();
                if (Current.ImportedLevelActor.Get() != LevelRaw ||
                    Current.SessionRevision != Session.SessionRevision ||
                    Current.LevelIdentity.LogicalLevelFileName != Session.LevelIdentity.LogicalLevelFileName ||
                    Current.LevelIdentity.Generation != Session.LevelIdentity.Generation ||
                    Current.LevelIdentity.ContentByteCount != Session.LevelIdentity.ContentByteCount ||
                    Current.LevelIdentity.ContentHash != Session.LevelIdentity.ContentHash ||
                    Current.LevelIdentity.bMultiplayerLevel != Session.LevelIdentity.bMultiplayerLevel) return false;
                if (bLocal && !Session.IsValid()) return false;
                if (LevelRaw && (!Level.IsValid() ||
                    Level->IsActorBeingDestroyed() || Level->GetImportedLevelGeneration() != Generation ||
                    Level->GetImportedRuntimeGeometryPublicationEpoch() != Publication ||
                    !Level->GetActorTransform().Equals(Frame, 0.0))) return false;
            }
            return true;
        }

        bool Current() const
        {
            if (!Self.IsValid() || !World.IsValid() || Self->GetWorld() != World.Get() ||
                !Self.IsValid() || !World.IsValid() || World->bIsTearingDown) return false;
            if (LevelRaw && (!Level.IsValid() || Level->GetWorld() != World.Get()))
                return false;
            return PureCurrent();
        }
    };

    bool TryResolveRetailRespawnNativeMode(const ERedFactionMultiplayerHUDMode Mode, int32& OutMode)
    {
        // Native45DBA0's original name table: DM0, CTF1, TeamDM2.
        switch (Mode)
        {
        // Unscored developer Free Play still uses DM spawn selection.
        case ERedFactionMultiplayerHUDMode::Disabled:
        case ERedFactionMultiplayerHUDMode::Deathmatch: OutMode=0; return true;
        case ERedFactionMultiplayerHUDMode::CaptureTheFlag: OutMode=1; return true;
        case ERedFactionMultiplayerHUDMode::TeamDeathmatch: OutMode=2; return true;
        default: return false;
        }
    }

    bool IsRetailRespawnPointCompatible(
        const FRedFactionRespawnPoint& RespawnPoint,
        const int32 PlayerTeam, const int32 NativeMode,
        const bool bRequireBotEligibility = false)
    {
        // Bot-only filtering is a host extension. Native491A50's team-byte
        // branch is only CTF(mode1), and requires the exact team's point bit.
        if (bRequireBotEligibility && !RespawnPoint.bBot) return false;
        if (NativeMode != 1) return true;
        if (PlayerTeam == 0) return RespawnPoint.bRedTeam;
        if (PlayerTeam == 1) return RespawnPoint.bBlueTeam;
        return true;
    }

    double ScoreRetailRespawnPointSafety(
        const FVector& RespawnLocation,
        const TArray<FVector>& ThreatLocations)
    {
        // All inputs are in the imported level's local C(RF) centimeters.
        // 491940/5598C0 use RF binary32 points, binary32 component differences,
        // one final binary32 squared sum, then an ordered minimum from1e6.
        const FVector3f Point(float(RespawnLocation.X / 100.0),
            float(RespawnLocation.Z / 100.0), float(-RespawnLocation.Y / 100.0));
        float MinimumDistanceSquared = 1000000.0f;
        for (const FVector& ThreatLocation : ThreatLocations)
        {
            const FVector3f Other(float(ThreatLocation.X / 100.0),
                float(ThreatLocation.Z / 100.0), float(-ThreatLocation.Y / 100.0));
            const float X = float(double(Point.X) - Other.X);
            const float Y = float(double(Point.Y) - Other.Y);
            const float Z = float(double(Point.Z) - Other.Z);
            const float Squared = float((double(X)*X + double(Y)*Y) + double(Z)*Z);
            if (MinimumDistanceSquared > Squared) MinimumDistanceSquared = Squared;
        }
        return MinimumDistanceSquared;
    }

    bool TrySelectRetailRespawnPointIndex(
        const TArray<FRedFactionRespawnPoint>& RespawnPoints,
        const int32 PlayerTeam,
        const TArray<FVector>& ThreatLocations,
        const int32 NativeMode,
        TFunctionRef<bool(float&)> ReadUnit,
        TFunctionRef<bool(uint32&)> Read15,
        int32& OutIndex,
        const bool bRequireBotEligibility = false)
    {
        OutIndex=INDEX_NONE;
        struct FRespawnCandidate
        {
            int32 Index = INDEX_NONE;
            double Safety = 0.0;
        };

        TArray<FRespawnCandidate> Candidates;
        TArray<int32> FullArrayFallbackIndices;
        TArray<int32> ValidRespawnIndices;
        for (int32 RespawnIndex = 0; RespawnIndex < RespawnPoints.Num(); ++RespawnIndex)
        {
            const FRedFactionRespawnPoint& RespawnPoint = RespawnPoints[RespawnIndex];
            if (RespawnPoint.Position.ContainsNaN())
            {
                continue;
            }
            FullArrayFallbackIndices.Add(RespawnIndex);
            const bool bCompatibleForSelection =
                IsRetailRespawnPointCompatible(RespawnPoint, PlayerTeam, NativeMode, bRequireBotEligibility);
            if (bCompatibleForSelection)
            {
                ValidRespawnIndices.Add(RespawnIndex);
            }
            if (!bCompatibleForSelection)
            {
                continue;
            }

            const double Safety =
                ScoreRetailRespawnPointSafety(RespawnPoint.Position, ThreatLocations);
            if (Safety > 0.0)
            {
                Candidates.Add({ RespawnIndex, Safety });
            }
        }

        Candidates.Sort([](const FRespawnCandidate& Left, const FRespawnCandidate& Right)
        {
            if (Left.Safety != Right.Safety)
            {
                return Left.Safety < Right.Safety;
            }
            return Left.Index < Right.Index;
        });

        if (Candidates.Num() > 0)
        {
            // Equal-score tie order remains the host's deterministic index
            // order, not a claim of native CRT qsort permutation parity.
            // RF sorts positive scores ascending and selects
            // round((N - 1) * sqrt(random)), biasing toward the safe end.
            // 491A50 consumes one 5677D0(0,1) draw even for a single
            // candidate. A failed shared-owner read must not choose a point.
            float Unit=0.0f;
            if (!ReadUnit(Unit)) return false;
            const float BiasedSample = FMath::Sqrt(Unit);
            const int32 CandidateRank = FMath::Clamp(
                FMath::TruncToInt(double(Candidates.Num() - 1) * BiasedSample + 0.5),
                0,
                Candidates.Num() - 1);
            OutIndex=Candidates[CandidateRank].Index;
            return true;
        }

        // sub_491A50 falls back to a random entry from the complete respawn
        // array when its filtered/scored list is empty. Bot selection remains
        // within the bot-eligible subset; human selection may use every point.
        const TArray<int32>& FallbackIndices = bRequireBotEligibility
            ? ValidRespawnIndices
            : FullArrayFallbackIndices;
        if (FallbackIndices.IsEmpty()) return true;
        // Native fallback is rand()%count, not a float or range mapping.
        uint32 Raw=0;
        if (!Read15(Raw)) return false;
        OutIndex=FallbackIndices[Raw%uint32(FallbackIndices.Num())];
        return true;
    }

#if WITH_DEV_AUTOMATION_TESTS
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionImportedLevelTransitionRetryPolicyTest,
        "UnrealRed.Scene.LoadLevelRetryPolicy",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionImportedLevelTransitionRetryPolicyTest::RunTest(const FString& Parameters)
    {
        const FRedFactionImportedLevelTransitionRetryDecision MissingPawnRetry =
            ResolveImportedLevelTransitionRetryDecision(
                ERedFactionImportedLevelTransitionAttemptOutcome::PlayerUnavailable,
                1,
                10.0);
        TestTrue(
            TEXT("A temporarily unavailable pawn keeps the request pending"),
            MissingPawnRetry.bShouldRetry);
        TestFalse(
            TEXT("The first unavailable-pawn attempt is not terminal"),
            MissingPawnRetry.bTerminalFailure);
        TestEqual(
            TEXT("The first retry is delayed instead of running every tick"),
            MissingPawnRetry.NextAttemptTimeSeconds,
            10.5);
        TestFalse(
            TEXT("A pending request is not ready before its retry deadline"),
            IsImportedLevelTransitionRetryReady(10.499, MissingPawnRetry.NextAttemptTimeSeconds));
        TestTrue(
            TEXT("A pending request becomes ready at its retry deadline"),
            IsImportedLevelTransitionRetryReady(10.5, MissingPawnRetry.NextAttemptTimeSeconds));

        const FRedFactionImportedLevelTransitionRetryDecision ReplacementRetry =
            ResolveImportedLevelTransitionRetryDecision(
                ERedFactionImportedLevelTransitionAttemptOutcome::ReplacementFailed,
                2,
                MissingPawnRetry.NextAttemptTimeSeconds);
        TestTrue(
            TEXT("A transactional replacement failure receives one final retry"),
            ReplacementRetry.bShouldRetry);
        TestEqual(
            TEXT("Replacement retries use bounded exponential backoff"),
            ReplacementRetry.NextAttemptTimeSeconds,
            11.5);

        const FRedFactionImportedLevelTransitionRetryDecision ExhaustedFailure =
            ResolveImportedLevelTransitionRetryDecision(
                ERedFactionImportedLevelTransitionAttemptOutcome::ReplacementFailed,
                ImportedLevelTransitionMaxAttempts,
                ReplacementRetry.NextAttemptTimeSeconds);
        TestFalse(
            TEXT("A third failed attempt is never retried indefinitely"),
            ExhaustedFailure.bShouldRetry);
        TestTrue(
            TEXT("Exhausting the attempt budget is terminal"),
            ExhaustedFailure.bTerminalFailure);

        const FRedFactionImportedLevelTransitionRetryDecision Success =
            ResolveImportedLevelTransitionRetryDecision(
                ERedFactionImportedLevelTransitionAttemptOutcome::Success,
                1,
                20.0);
        TestFalse(TEXT("A successful handoff schedules no retry"), Success.bShouldRetry);
        return TestFalse(TEXT("A successful handoff is not a failure"), Success.bTerminalFailure);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionRespawnSpawnSelectionTest,
        "UnrealRed.Respawn.SpawnSelection",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionRespawnSpawnSelectionTest::RunTest(const FString& Parameters)
    {
        FRedFactionRespawnPoint NeutralPoint;
        NeutralPoint.Position = FVector(100.0f, 0.0f, 0.0f);
        FRedFactionRespawnPoint RedPoint;
        RedPoint.Position = FVector(200.0f, 0.0f, 0.0f);
        RedPoint.bRedTeam = true;
        FRedFactionRespawnPoint BluePoint;
        BluePoint.Position = FVector(300.0f, 0.0f, 0.0f);
        BluePoint.bBlueTeam = true;
        FRedFactionRespawnPoint BotEligiblePoint;
        BotEligiblePoint.Position = FVector(150.0f, 0.0f, 0.0f);
        BotEligiblePoint.bBot = true;

        TestFalse(TEXT("CTF neutral respawns reject red players without the red bit"), IsRetailRespawnPointCompatible(NeutralPoint, 0, 1));
        TestTrue(TEXT("Deathmatch ignores team bits"), IsRetailRespawnPointCompatible(BluePoint, 0, 0));
        TestTrue(TEXT("TeamDM ignores CTF spawn bits"), IsRetailRespawnPointCompatible(BluePoint, 0, 2));
        TestTrue(TEXT("Red respawns accept red players"), IsRetailRespawnPointCompatible(RedPoint, 0, 1));
        TestFalse(TEXT("Blue-only respawns reject red players"), IsRetailRespawnPointCompatible(BluePoint, 0, 1));
        TestFalse(TEXT("Red-only respawns reject blue players"), IsRetailRespawnPointCompatible(RedPoint, 1, 1));
        TestTrue(TEXT("Bot-eligible respawns remain valid for human players"), IsRetailRespawnPointCompatible(BotEligiblePoint, 0, 0, false));
        TestFalse(TEXT("Bot selection rejects a point without bot eligibility"), IsRetailRespawnPointCompatible(NeutralPoint, 0, 0, true));
        TestTrue(TEXT("Bot selection accepts a bot-eligible point"), IsRetailRespawnPointCompatible(BotEligiblePoint, 0, 0, true));

        const TArray<FVector> ThreatLocations = { FVector::ZeroVector };
        TestTrue(
            TEXT("A farther respawn receives a higher safety score"),
            ScoreRetailRespawnPointSafety(BluePoint.Position, ThreatLocations) >
                ScoreRetailRespawnPointSafety(NeutralPoint.Position, ThreatLocations));

        TArray<FRedFactionRespawnPoint> BlueOnlyPoints = { BluePoint };
        const auto ReadUnit=[](float& Value){Value=0.5f;return true;};
        const auto Read15=[](uint32& Value){Value=0;return true;};
        int32 SelectedIndex=INDEX_NONE;
        TestTrue(TEXT("The fallback random read succeeds"),
            TrySelectRetailRespawnPointIndex(BlueOnlyPoints,0,ThreatLocations,1,ReadUnit,Read15,SelectedIndex));
        TestEqual(TEXT("Selection uses retail's full-array fallback when no ranked candidate remains"),SelectedIndex,0);
        TArray<FRedFactionRespawnPoint> BotEligibleOnlyPoints = { BotEligiblePoint };
        TestTrue(TEXT("The human random read succeeds"),
            TrySelectRetailRespawnPointIndex(BotEligibleOnlyPoints,0,ThreatLocations,0,ReadUnit,Read15,SelectedIndex,false));
        TestEqual(TEXT("Human selection can use a bot-eligible retail marker"),SelectedIndex,0);

        TArray<FRedFactionRespawnPoint> MixedPoints = { NeutralPoint, BotEligiblePoint };
        TestTrue(TEXT("The bot random read succeeds"),
            TrySelectRetailRespawnPointIndex(MixedPoints,0,ThreatLocations,0,ReadUnit,Read15,SelectedIndex,true));
        return TestEqual(TEXT("Bot selection stays within the bot-eligible subset"),SelectedIndex,1);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionRespawnManualGateTest,
        "UnrealRed.Respawn.ManualGate",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionRespawnManualGateTest::RunTest(const FString& Parameters)
    {
        TestFalse(TEXT("Manual respawn is blocked before one second"), IsRetailManualRespawnReady(10.999, 10.0, false));
        TestTrue(TEXT("Manual respawn is ready at one second"), IsRetailManualRespawnReady(11.0, 10.0, false));
        TestFalse(TEXT("A missing death timestamp cannot authorize manual respawn"), IsRetailManualRespawnReady(20.0, -1.0, false));
        TestTrue(TEXT("Force Respawn bypasses the manual delay"), IsRetailManualRespawnReady(10.0, 10.0, true));
        TestFalse(
            TEXT("Force Respawn cannot bypass the death-action completion gate"),
            IsRetailRespawnAdmissionReady(false, 10.0, 10.0, true));
        TestTrue(
            TEXT("A finalized death admits immediate forced respawn"),
            IsRetailRespawnAdmissionReady(true, 10.0, 10.0, true));
        TestFalse(
            TEXT("A finalized ordinary death still observes the one-second gate"),
            IsRetailRespawnAdmissionReady(true, 10.999, 10.0, false));
        TestTrue(
            TEXT("Manual respawn may precede death-action completion"),
            IsRetailRespawnAdmissionReady(false, 11.0, 10.0, false));
        TestFalse(
            TEXT("An unfinished death still observes the manual delay"),
            IsRetailRespawnAdmissionReady(false, 10.999, 10.0, false));
        return TestTrue(
            TEXT("A finalized ordinary death is admitted at one second"),
            IsRetailRespawnAdmissionReady(true, 11.0, 10.0, false));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionRespawnPipelinePolicyTest,
        "UnrealRed.Respawn.PipelinePolicy",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionRespawnPipelinePolicyTest::RunTest(
        const FString& Parameters)
    {
        TestFalse(
            TEXT("Original Respawn never automatically retries an ordinary death"),
            ShouldAutomaticallyRequestPlayerRespawn(
                ERedFactionRespawnPipeline::Original,
                false));
        TestTrue(
            TEXT("Unreal Respawn retains automatic ordinary retries"),
            ShouldAutomaticallyRequestPlayerRespawn(
                ERedFactionRespawnPipeline::Unreal,
                false));
        return TestTrue(
            TEXT("Force Respawn remains automatic in Original mode"),
            ShouldAutomaticallyRequestPlayerRespawn(
                ERedFactionRespawnPipeline::Original,
                true));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionRespawnTransactionDecisionTest,
        "UnrealRed.Respawn.TransactionDecision",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionRespawnTransactionDecisionTest::RunTest(
        const FString& Parameters)
    {
        TestEqual(
            TEXT("Allocation failure leaves the dead body retryable"),
            ResolveRespawnTransactionDecision(false, false, false, false, false),
            ERedFactionRespawnTransactionDecision::AbortRetryable);
        TestEqual(
            TEXT("Reset failure cannot advance to possession"),
            ResolveRespawnTransactionDecision(true, false, false, false, false),
            ERedFactionRespawnTransactionDecision::AbortRetryable);
        TestEqual(
            TEXT("A reset body that is still dead cannot commit"),
            ResolveRespawnTransactionDecision(true, true, true, false, false),
            ERedFactionRespawnTransactionDecision::AbortRetryable);
        TestEqual(
            TEXT("A valid reset body is ready but not yet committed"),
            ResolveRespawnTransactionDecision(true, true, false, false, false),
            ERedFactionRespawnTransactionDecision::ReadyForPossession);
        TestEqual(
            TEXT("Possession failure returns to the retryable dead body"),
            ResolveRespawnTransactionDecision(true, true, false, true, false),
            ERedFactionRespawnTransactionDecision::AbortRetryable);
        return TestEqual(
            TEXT("Only a possessed valid fresh body admits commit side effects"),
            ResolveRespawnTransactionDecision(true, true, false, true, true),
            ERedFactionRespawnTransactionDecision::Commit);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionClientRespawnAckConvergenceTest,
        "UnrealRed.Respawn.ClientAckConvergence",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionClientRespawnAckConvergenceTest::RunTest(
        const FString& Parameters)
    {
        TestEqual(
            TEXT("A stale level acknowledgement rejects the pending request"),
            ResolveClientRespawnAckDecision(false, true, false),
            ERedFactionClientRespawnAckDecision::Reject);
        TestEqual(
            TEXT("A valid acknowledgement waits while no pawn channel has arrived"),
            ResolveClientRespawnAckDecision(true, false, false),
            ERedFactionClientRespawnAckDecision::AwaitFreshPossession);
        TestEqual(
            TEXT("A valid acknowledgement waits while the old dead pawn is possessed"),
            ResolveClientRespawnAckDecision(true, true, true),
            ERedFactionClientRespawnAckDecision::AwaitFreshPossession);
        return TestEqual(
            TEXT("Only a living possessed pawn commits client respawn state"),
            ResolveClientRespawnAckDecision(true, true, false),
            ERedFactionClientRespawnAckDecision::Commit);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionStandaloneCorpseHandoffAdmissionTest,
        "UnrealRed.Respawn.StandaloneCorpseHandoffAdmission",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionStandaloneCorpseHandoffAdmissionTest::RunTest(
        const FString& Parameters)
    {
        TestTrue(
            TEXT("Authority hands a finalized standalone enemy to type 7"),
            ShouldHandoffStandaloneEnemyCorpse(true, false, true, true, false));
        TestFalse(
            TEXT("Clients never allocate authoritative standalone corpses"),
            ShouldHandoffStandaloneEnemyCorpse(false, false, true, true, false));
        TestFalse(
            TEXT("Multiplayer enemies remain on the respawn handoff path"),
            ShouldHandoffStandaloneEnemyCorpse(true, true, true, true, false));
        TestFalse(
            TEXT("Living enemies cannot become corpses"),
            ShouldHandoffStandaloneEnemyCorpse(true, false, false, true, false));
        TestFalse(
            TEXT("The source remains visible until its death action finalizes"),
            ShouldHandoffStandaloneEnemyCorpse(true, false, true, false, false));
        return TestFalse(
            TEXT("A dedicated corpse is never handed off recursively"),
            ShouldHandoffStandaloneEnemyCorpse(true, false, true, true, true));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionHeldWeaponFireModeTest,
        "UnrealRed.Weapon.HeldFireMode",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionHeldWeaponFireModeTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = true;
        Profile.bSemiAutomatic = false;
        TestTrue(TEXT("A non-semi primary mode repeats while held"), ShouldRepeatHeldWeaponFire(Profile, false));
        TestTrue(TEXT("An authored non-semi alt mode repeats while held"), ShouldRepeatHeldWeaponFire(Profile, true));

        Profile.bSemiAutomatic = true;
        TestFalse(TEXT("A semi-automatic primary mode requires a fresh press"), ShouldRepeatHeldWeaponFire(Profile, false));
        TestFalse(TEXT("A semi-automatic alternate mode requires a fresh press"), ShouldRepeatHeldWeaponFire(Profile, true));

        Profile.bSemiAutomatic = false;
        Profile.bSupportsAltFire = false;
        TestTrue(TEXT("A non-semi primary remains hold-repeat capable without alt fire"), ShouldRepeatHeldWeaponFire(Profile, false));
        TestFalse(TEXT("A missing alt_fire flag blocks held alternate launch"), ShouldRepeatHeldWeaponFire(Profile, true));

        Profile.bSupportsAltFire = true;
        Profile.bAltCustomMode = true;
        TestFalse(TEXT("A custom-mode alternate press never enters held fire"), ShouldRepeatHeldWeaponFire(Profile, true));

        Profile.bAltCustomMode = false;
        Profile.bHasScanner = true;
        TestFalse(TEXT("A scanner alternate press never enters held fire"), ShouldRepeatHeldWeaponFire(Profile, true));

        Profile.bHasScanner = false;
        Profile.bRemoteCharge = true;
        TestFalse(TEXT("Remote Charge placement requires a fresh press before its mode swap"), ShouldRepeatHeldWeaponFire(Profile, false));
        Profile.bRemoteCharge = false;
        Profile.bRemoteChargeDetonator = true;
        return TestFalse(TEXT("The Remote Charge detonator requires a fresh press"), ShouldRepeatHeldWeaponFire(Profile, false));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionContinuousWeaponStartDelayTest,
        "UnrealRed.Weapon.ContinuousFireStartDelay",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionContinuousWeaponStartDelayTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = true;
        Profile.bPrimaryContinuousFire = true;
        Profile.bAltContinuousFire = true;
        Profile.StartDelaySeconds = 0.1f;

        TestEqual(
            TEXT("A continuous primary mode receives the authored startup delay"),
            ResolveInitialHeldWeaponFireDelay(Profile, false),
            0.1f);
        TestEqual(
            TEXT("A continuous alternate mode receives the authored startup delay"),
            ResolveInitialHeldWeaponFireDelay(Profile, true),
            0.1f);

        Profile.bPrimaryContinuousFire = false;
        TestEqual(
            TEXT("A non-continuous primary mode fires without the startup envelope"),
            ResolveInitialHeldWeaponFireDelay(Profile, false),
            0.0f);

        Profile.bPrimaryContinuousFire = true;
        Profile.bPrimaryBurstFire = true;
        TestEqual(
            TEXT("Burst scheduling takes precedence over the continuous startup envelope"),
            ResolveInitialHeldWeaponFireDelay(Profile, false),
            0.0f);

        Profile.bSupportsAltFire = false;
        TestEqual(
            TEXT("An unavailable alternate mode cannot begin a delayed fire session"),
            ResolveInitialHeldWeaponFireDelay(Profile, true),
            0.0f);

        Profile.bSupportsAltFire = true;
        Profile.bAltCustomMode = true;
        return TestEqual(
            TEXT("A custom-mode toggle bypasses the continuous startup envelope"),
            ResolveInitialHeldWeaponFireDelay(Profile, true),
            0.0f);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponBurstFireModeTest,
        "UnrealRed.Weapon.BurstFireMode",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponBurstFireModeTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = true;
        Profile.bPrimaryBurstFire = true;
        Profile.BurstCount = 3;
        Profile.BurstDelaySeconds = 0.1f;

        TestTrue(TEXT("The authored primary mode selects burst scheduling"), IsWeaponBurstModeSelected(Profile, false));
        TestFalse(TEXT("Primary burst does not also select alternate fire"), IsWeaponBurstModeSelected(Profile, true));
        TestEqual(TEXT("The authored burst count controls emitted rounds"), ResolveWeaponBurstRoundCount(Profile, false), 3);
        TestEqual(TEXT("The authored inter-round delay is retained"), ResolveWeaponBurstRoundDelay(Profile, false), 0.1f);

        Profile.bPrimaryBurstFire = false;
        Profile.bAltBurstFire = true;
        TestTrue(TEXT("The authored alternate mode selects burst scheduling"), IsWeaponBurstModeSelected(Profile, true));
        Profile.bSupportsAltFire = false;
        TestFalse(TEXT("An unavailable alternate launch cannot arm a burst"), IsWeaponBurstModeSelected(Profile, true));
        TestEqual(TEXT("A non-burst mode emits one ordinary round"), ResolveWeaponBurstRoundCount(Profile, false), 1);
        return TestEqual(TEXT("A non-burst mode has no burst delay"), ResolveWeaponBurstRoundDelay(Profile, false), 0.0f);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponAuthoritativeFireAdmissionTest,
        "UnrealRed.Weapon.AuthoritativeFireAdmission",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponAuthoritativeFireAdmissionTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = true;

        TestEqual(
            TEXT("An ordinary trigger is admitted when no server burst is active"),
            static_cast<uint8>(ResolveAuthoritativeFireAdmission(Profile, false, false, false)),
            static_cast<uint8>(ERedFactionAuthoritativeFireAdmission::Admit));
        TestEqual(
            TEXT("Client trigger duplicates cannot continue an active server burst"),
            static_cast<uint8>(ResolveAuthoritativeFireAdmission(Profile, false, true, false)),
            static_cast<uint8>(ERedFactionAuthoritativeFireAdmission::RejectActiveBurst));

        Profile.bAltLock = true;
        TestEqual(
            TEXT("An alternate lock launch requires a lock proven by server state"),
            static_cast<uint8>(ResolveAuthoritativeFireAdmission(Profile, true, false, false)),
            static_cast<uint8>(ERedFactionAuthoritativeFireAdmission::RejectUnprovenLock));
        TestEqual(
            TEXT("A server-proven alternate lock launch is admitted"),
            static_cast<uint8>(ResolveAuthoritativeFireAdmission(Profile, true, false, true)),
            static_cast<uint8>(ERedFactionAuthoritativeFireAdmission::Admit));

        Profile.bAltLock = false;
        Profile.bAltZoom = true;
        return TestEqual(
            TEXT("A malicious fire RPC cannot turn an alternate toggle into a launch"),
            static_cast<uint8>(ResolveAuthoritativeFireAdmission(Profile, true, false, false)),
            static_cast<uint8>(ERedFactionAuthoritativeFireAdmission::RejectNonLaunchAltMode));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponFireRolePolicyTest,
        "UnrealRed.Weapon.FireRolePolicy",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponFireRolePolicyTest::RunTest(const FString& Parameters)
    {
        const ERedFactionWeaponFireExecutionRole AuthorityRole =
            ResolveWeaponFireExecutionRole(true);
        const ERedFactionWeaponFireExecutionRole ClientRole =
            ResolveWeaponFireExecutionRole(false);
        TestEqual(
            TEXT("Authority owns gameplay fire and burst scheduling"),
            static_cast<uint8>(AuthorityRole),
            static_cast<uint8>(ERedFactionWeaponFireExecutionRole::AuthoritySimulation));
        TestEqual(
            TEXT("The owning client is prediction-only"),
            static_cast<uint8>(ClientRole),
            static_cast<uint8>(ERedFactionWeaponFireExecutionRole::OwningClientPrediction));
        TestFalse(
            TEXT("Authority never sends a trigger RPC to itself"),
            ShouldSendWeaponFireTriggerRpc(AuthorityRole, false));
        TestTrue(
            TEXT("The owning client sends exactly the initial trigger request"),
            ShouldSendWeaponFireTriggerRpc(ClientRole, false));
        TestFalse(
            TEXT("A predicted burst continuation never sends an RPC"),
            ShouldSendWeaponFireTriggerRpc(ClientRole, true));

        FRedFactionWeaponRuntimeProfile Profile;
        TestEqual(
            TEXT("Ordinary weapons have no predicted mode transition"),
            static_cast<uint8>(ResolvePredictedRemoteChargeTransition(Profile)),
            static_cast<uint8>(ERedFactionPredictedRemoteChargeTransition::None));
        Profile.bRemoteCharge = true;
        TestEqual(
            TEXT("Predicted Remote Charge placement immediately selects the detonator"),
            static_cast<uint8>(ResolvePredictedRemoteChargeTransition(Profile)),
            static_cast<uint8>(ERedFactionPredictedRemoteChargeTransition::SelectDetonator));
        Profile.bRemoteCharge = false;
        Profile.bRemoteChargeDetonator = true;
        return TestEqual(
            TEXT("Predicted detonation immediately restores the base weapon"),
            static_cast<uint8>(ResolvePredictedRemoteChargeTransition(Profile)),
            static_cast<uint8>(ERedFactionPredictedRemoteChargeTransition::SelectBaseWeapon));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionImportedLevelRpcGenerationPolicyTest,
        "UnrealRed.Network.ImportedLevel.RpcGenerationPolicy",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionImportedLevelRpcGenerationPolicyTest::RunTest(const FString& Parameters)
    {
        TestTrue(
            TEXT("A ready imported level accepts its exact applied generation"),
            IsImportedLevelRpcGenerationValid(true, 7, 7));
        TestFalse(
            TEXT("A level that is still importing cannot admit gameplay RPCs"),
            IsImportedLevelRpcGenerationValid(false, 7, 7));
        TestFalse(
            TEXT("Generation zero is never a published imported level"),
            IsImportedLevelRpcGenerationValid(true, 0, 0));
        TestFalse(
            TEXT("A stale client generation cannot mutate a replacement level"),
            IsImportedLevelRpcGenerationValid(true, 8, 7));
        TestFalse(
            TEXT("A future client generation cannot mutate the current level"),
            IsImportedLevelRpcGenerationValid(true, 8, 9));
        return TestFalse(
            TEXT("A matching generation on a stale level actor is rejected"),
            IsImportedLevelGameplayRpcValid(false, true, 8, 8, true)) &&
            TestFalse(
                TEXT("An unacknowledged connection cannot mutate a ready level"),
                IsImportedLevelGameplayRpcValid(true, true, 8, 8, false));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponAltZoomRoutingTest,
        "UnrealRed.Weapon.AltZoomRouting",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponAltZoomRoutingTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = false;
        Profile.bAltZoom = true;

        TestTrue(
            TEXT("Alternate input selects an authored alt_zoom toggle"),
            IsWeaponAltZoomToggleSelected(Profile, true));
        TestFalse(
            TEXT("Primary input never selects the zoom toggle"),
            IsWeaponAltZoomToggleSelected(Profile, false));
        TestFalse(
            TEXT("A zoom toggle never enters held-fire repetition"),
            ShouldRepeatHeldWeaponFire(Profile, true));
        return TestEqual(
            TEXT("A zoom toggle never inherits a continuous-fire startup delay"),
            ResolveInitialHeldWeaponFireDelay(Profile, true),
            0.0f);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponRailScannerRoutingTest,
        "UnrealRed.Weapon.RailScannerRouting",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponRailScannerRoutingTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = true;
        Profile.bHasScanner = true;
        Profile.bAltContinuousFire = true;
        Profile.StartDelaySeconds = 0.1f;

        TestTrue(
            TEXT("Alternate input selects the authored has_scanner toggle"),
            IsWeaponScannerToggleSelected(Profile, true));
        TestFalse(
            TEXT("Primary input remains the Rail Driver launch path"),
            IsWeaponScannerToggleSelected(Profile, false));
        TestFalse(
            TEXT("A scanner toggle never enters held-fire repetition"),
            ShouldRepeatHeldWeaponFire(Profile, true));
        return TestEqual(
            TEXT("A scanner toggle bypasses the continuous-fire startup envelope"),
            ResolveInitialHeldWeaponFireDelay(Profile, true),
            0.0f);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponAltCustomModeRoutingTest,
        "UnrealRed.Weapon.AltCustomModeRouting",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponAltCustomModeRoutingTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = false;
        Profile.bAltCustomMode = true;
        Profile.bAltContinuousFire = true;
        Profile.StartDelaySeconds = 0.1f;

        TestTrue(
            TEXT("Alternate input selects an authored alt_custom_mode toggle"),
            IsWeaponAltCustomModeToggleSelected(Profile, true));
        TestFalse(
            TEXT("Primary input never selects the custom-mode toggle"),
            IsWeaponAltCustomModeToggleSelected(Profile, false));
        TestFalse(
            TEXT("A custom-mode toggle never enters held-fire repetition"),
            ShouldRepeatHeldWeaponFire(Profile, true));
        return TestEqual(
            TEXT("A custom-mode toggle never inherits a continuous-fire startup delay"),
            ResolveInitialHeldWeaponFireDelay(Profile, true),
            0.0f);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponRocketLockRoutingTest,
        "UnrealRed.Weapon.RocketLockRouting",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponRocketLockRoutingTest::RunTest(const FString& Parameters)
    {
        FRedFactionWeaponRuntimeProfile Profile;
        Profile.bSupportsAltFire = true;
        Profile.bAltLock = true;
        Profile.bAltContinuousFire = true;
        Profile.StartDelaySeconds = 0.1f;

        TestTrue(TEXT("Alternate input selects an authored alt_lock mode"), IsWeaponAltLockSelected(Profile, true));
        TestFalse(TEXT("Primary input never selects target lock"), IsWeaponAltLockSelected(Profile, false));
        TestFalse(TEXT("Target lock never enters ordinary held-fire repetition"), ShouldRepeatHeldWeaponFire(Profile, true));
        TestEqual(
            TEXT("Target lock bypasses the continuous-fire startup envelope"),
            ResolveInitialHeldWeaponFireDelay(Profile, true),
            0.0f);

        float AlignmentScore = 0.0f;
        TestTrue(
            TEXT("A centered target inside 100 retail meters is eligible"),
            IsRetailRocketLockCandidateGeometry(
                FVector::ZeroVector,
                FVector::ForwardVector,
                FVector(9999.0f, 0.0f, 0.0f),
                AlignmentScore));
        TestFalse(
            TEXT("The retail 100 meter boundary is exclusive"),
            IsRetailRocketLockCandidateGeometry(
                FVector::ZeroVector,
                FVector::ForwardVector,
                FVector(RetailRocketLockRangeCentimeters, 0.0f, 0.0f),
                AlignmentScore));
        TestFalse(
            TEXT("A target outside the 30 degree half-angle is rejected"),
            IsRetailRocketLockCandidateGeometry(
                FVector::ZeroVector,
                FVector::ForwardVector,
                FRotator(0.0f, RetailRocketLockHalfAngleDegrees + 0.1f, 0.0f).Vector() * 1000.0f,
                AlignmentScore));
        TestFalse(TEXT("A target is not locked before 2.75 seconds"), IsRetailRocketLockReady(true, 10.0, 12.749));
        TestTrue(TEXT("A stable target locks at 2.75 seconds"), IsRetailRocketLockReady(true, 10.0, 12.75));
        TestFalse(TEXT("No target can complete the lock timer"), IsRetailRocketLockReady(false, 10.0, 20.0));
        TestEqual(TEXT("A fresh lock rearms its scan cue after 550 ms"), ResolveRetailRocketLockBeepDelayMilliseconds(2750), 550);
        TestEqual(TEXT("The scan cue accelerates with the remaining lock time"), ResolveRetailRocketLockBeepDelayMilliseconds(2200), 440);
        TestEqual(TEXT("Integer division reaches a zero-delay final cue"), ResolveRetailRocketLockBeepDelayMilliseconds(1), 0);
        return TestEqual(TEXT("Expired event times clamp before division"), ResolveRetailRocketLockBeepDelayMilliseconds(-1), 0);
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionWeaponSelectorInputGateTest,
        "UnrealRed.Weapon.SelectorInputGate",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionWeaponSelectorInputGateTest::RunTest(const FString& Parameters)
    {
        TestTrue(
            TEXT("The decoded selector decision gate remains active before 400 ms"),
            IsRetailWeaponSelectorInputGateActive(10.399, 10.4));
        TestFalse(
            TEXT("The decoded selector decision gate releases at 400 ms"),
            IsRetailWeaponSelectorInputGateActive(10.4, 10.4));
        return TestFalse(
            TEXT("An expired selector decision gate stays released"),
            IsRetailWeaponSelectorInputGateActive(10.401, 10.4));
    }

    IMPLEMENT_SIMPLE_AUTOMATION_TEST(
        FRedFactionMovieFallbackPolicyTest,
        "UnrealRed.Startup.MovieFallbackPolicy",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FRedFactionMovieFallbackPolicyTest::RunTest(const FString& Parameters)
    {
        TestEqual(
            TEXT("A skipped startup logo continues through the legal/menu bootstrap"),
            static_cast<uint8>(ResolveMovieContinuation(ERedFactionMoviePurpose::StartupLogo)),
            static_cast<uint8>(ERedFactionMovieContinuation::ShowLegalLoading));
        TestEqual(
            TEXT("A skipped campaign intro enters the level that was already loaded"),
            static_cast<uint8>(ResolveMovieContinuation(ERedFactionMoviePurpose::CampaignIntro)),
            static_cast<uint8>(ERedFactionMovieContinuation::EnterLoadedLevel));
        TestEqual(
            TEXT("A skipped extras trailer returns to its active menu panel"),
            static_cast<uint8>(ResolveMovieContinuation(ERedFactionMoviePurpose::MenuTrailer)),
            static_cast<uint8>(ERedFactionMovieContinuation::ResumeMenuPanel));
        TestEqual(
            TEXT("No active movie has no synthetic continuation"),
            static_cast<uint8>(ResolveMovieContinuation(ERedFactionMoviePurpose::None)),
            static_cast<uint8>(ERedFactionMovieContinuation::None));
        TestTrue(
            TEXT("The mandatory startup decode has a finite positive timeout"),
            FMath::IsFinite(ResolveMovieDecodeTimeoutSeconds(ERedFactionMoviePurpose::StartupLogo)) &&
                ResolveMovieDecodeTimeoutSeconds(ERedFactionMoviePurpose::StartupLogo) > 0.0);
        return TestTrue(
            TEXT("Optional movies retain a larger but finite decode window"),
            FMath::IsFinite(ResolveMovieDecodeTimeoutSeconds(ERedFactionMoviePurpose::MenuTrailer)) &&
                ResolveMovieDecodeTimeoutSeconds(ERedFactionMoviePurpose::MenuTrailer) >
                    ResolveMovieDecodeTimeoutSeconds(ERedFactionMoviePurpose::StartupLogo));
    }
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionHeadlessMovieRuntimeTest,
    "UnrealRed.Startup.HeadlessMovieRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionHeadlessMovieRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    if (FApp::CanEverRender())
    {
        AddInfo(TEXT("HeadlessMovieRuntime requires -nullrhi; rendering-capable playback is covered by the packaged Metal smoke test."));
        return true;
    }

    struct FScopedMovieWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ~FScopedMovieWorld()
        {
            if (GameInstance) { GameInstance->Shutdown(); }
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
    Fixture.GameInstance->InitializeStandalone(FName(*FString::Printf(
        TEXT("rf_headless_movie_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("Movie capability fixture has a world"), Fixture.World))
    {
        return false;
    }
    ARedFactionBrowserPlayerController* Controller = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    ARedFactionImportedLevelActor* PreparedLevel = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(TEXT("Movie capability fixture has a controller"), Controller) ||
        !TestNotNull(TEXT("Movie capability fixture retains a prepared level"), PreparedLevel))
    {
        return false;
    }
    Controller->ActivePreviewActor = PreparedLevel;
    Controller->MainMenuWidget = SNew(SRedFactionMainMenu).OwnerController(Controller);
    FString Error;
    for (const ERedFactionMoviePurpose Purpose : {
        ERedFactionMoviePurpose::StartupLogo,
        ERedFactionMoviePurpose::CampaignIntro,
        ERedFactionMoviePurpose::MenuTrailer})
    {
        TestFalse(TEXT("Headless movie admission rejects before resolving or decoding a source"),
            Controller->PlaySelectedInstallMovie(TEXT("unavailable_movie_fixture.bik"), Purpose, Error));
        TestTrue(TEXT("Admission reports rendering capability instead of a missing source/decoder"),
            Error.Contains(TEXT("rendering is unavailable")));
        TestFalse(TEXT("Headless cached/asynchronous entry cannot open a decoded movie"),
            Controller->OpenDecodedMovie(TEXT("unavailable_movie_fixture.mp4"), Purpose, Error));
        TestNull(TEXT("Headless entry creates no media player"), Controller->StartupMoviePlayer.Get());
        TestNull(TEXT("Headless entry creates no media texture"), Controller->StartupMovieTexture.Get());
        TestNull(TEXT("Headless entry creates no media sound"), Controller->StartupMovieSound.Get());
        TestFalse(TEXT("Headless entry launches no decoder process"), Controller->MovieDecodeProcessHandle.IsValid());
        TestTrue(TEXT("Headless admission leaves no active movie"),
            Controller->ActiveMoviePurpose == ERedFactionMoviePurpose::None);

        Controller->MainMenuWidget->ShowMoviePlayback();
        Controller->MainMenuWidget->SetVisibility(EVisibility::Visible);
        Controller->HandleMoviePlaybackFailureForPurpose(Purpose, Error);
        TestTrue(TEXT("Movie failure preserves the prepared campaign level"),
            Controller->ActivePreviewActor.Get() == PreparedLevel);
        TestTrue(TEXT("Movie continuation leaves no active playback purpose"),
            Controller->ActiveMoviePurpose == ERedFactionMoviePurpose::None);
        if (Purpose == ERedFactionMoviePurpose::StartupLogo)
        {
            TestTrue(TEXT("Unavailable startup playback begins the legal-screen continuation"),
                Controller->LegalLoadingStartSeconds > 0.0 && Controller->IsRedFactionMainMenuVisible());
        }
        else if (Purpose == ERedFactionMoviePurpose::CampaignIntro)
        {
            TestFalse(TEXT("Unavailable campaign intro releases the menu for the prepared level"),
                Controller->IsRedFactionMainMenuVisible());
        }
        else
        {
            TestTrue(TEXT("Unavailable trailer keeps the existing menu visible"),
                Controller->IsRedFactionMainMenuVisible());
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMovieSourceOwnershipTest,
    "UnrealRed.Startup.MovieSourceOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMovieSourceOwnershipTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedMovieSourceWorld
    {
        FString Root;
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ~FScopedMovieSourceWorld()
        {
            if (GameInstance) { GameInstance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
            IFileManager::Get().DeleteDirectory(*Root, false, true);
        }
    } Fixture;
    Fixture.Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
        TEXT("Automation/MovieSource"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    const FString RootA = FPaths::Combine(Fixture.Root, TEXT("A"));
    const FString RootB = FPaths::Combine(Fixture.Root, TEXT("B"));
    const FString RelativePath = TEXT("data/movies/source.bik");
    const FString MovieA = FPaths::Combine(RootA, RelativePath);
    const FString MovieB = FPaths::Combine(RootB, RelativePath);
    TArray<uint8> MovieBytes = {'B', 'I', 'K', 'i', 1, 2, 3, 4};
    for (const FString& Root : {RootA, RootB})
    {
        IFileManager::Get().MakeDirectory(*FPaths::Combine(Root, TEXT("data/movies")), true);
        if (!TestTrue(TEXT("Direct movie fixture writes an install marker"),
                FFileHelper::SaveArrayToFile(MovieBytes, *FPaths::Combine(Root, TEXT("RF.exe")))) ||
            !TestTrue(TEXT("Direct movie fixture writes source bytes"),
                FFileHelper::SaveArrayToFile(MovieBytes, *FPaths::Combine(Root, RelativePath))))
        {
            return false;
        }
    }
#if PLATFORM_MAC || PLATFORM_LINUX
    timespec FileTimes[2] = {{1700000000, 100000000}, {1700000000, 100000000}};
    if (!TestEqual(TEXT("Fixture sets a precise original movie timestamp"),
        ::utimensat(AT_FDCWD, TCHAR_TO_UTF8(*MovieA), FileTimes, 0), 0))
    {
        return false;
    }
#endif
    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(FName(*FString::Printf(
        TEXT("rf_movie_source_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("Movie source fixture has a world"), Fixture.World)) { return false; }
    ARedFactionBrowserPlayerController* Controller = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    URedFactionInstallSubsystem* Source = Fixture.GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(TEXT("Movie source fixture has a controller"), Controller) ||
        !TestNotNull(TEXT("Movie source fixture has an install subsystem"), Source)) { return false; }
    FString Error;
    TestTrue(TEXT("Select movie install A"), Source->SetRuntimeInstallRootOverride(RootA, Error));
    TestTrue(TEXT("Capture actual direct-only movie source A"),
        Controller->CaptureSelectedInstallMovieSource(RelativePath, MovieA, Error));
    TestTrue(TEXT("Captured movie source is current"), Controller->IsActiveMovieSourceCurrent());
    const FString OriginalCachePath = BuildDecodedMovieCachePath(MovieA);
    const FDateTime CoarseOriginalTime = IFileManager::Get().GetTimeStamp(*MovieA);
    MovieBytes.Last() = 9;
    TestTrue(TEXT("Replace the actual movie with same-size bytes"), FFileHelper::SaveArrayToFile(MovieBytes, *MovieA));
#if PLATFORM_MAC || PLATFORM_LINUX
    FileTimes[0].tv_nsec = FileTimes[1].tv_nsec = 700000000;
    TestEqual(TEXT("Fixture keeps replacement in the same second"),
        ::utimensat(AT_FDCWD, TCHAR_TO_UTF8(*MovieA), FileTimes, 0), 0);
    TestEqual(TEXT("Legacy UE movie cache timestamp aliases these distinct sources"),
        IFileManager::Get().GetTimeStamp(*MovieA), CoarseOriginalTime);
#else
    IFileManager::Get().SetTimeStamp(*MovieA, CoarseOriginalTime + FTimespan::FromSeconds(2));
#endif
    TestNotEqual(TEXT("Derived cache key distinguishes the actual movie replacement"),
        BuildDecodedMovieCachePath(MovieA), OriginalCachePath);
    TestFalse(TEXT("Pending decoder cannot retain replaced movie bytes"), Controller->IsActiveMovieSourceCurrent());
    TestTrue(TEXT("Capture replacement source"), Controller->CaptureSelectedInstallMovieSource(RelativePath, MovieA, Error));
    Controller->MainMenuWidget = SNew(SRedFactionMainMenu).OwnerController(Controller);
    Controller->MainMenuWidget->ShowMoviePlayback();
    Controller->BrowserWidget = SNew(SRedFactionAssetBrowser).OwnerController(Controller);
    Controller->BrowserWidget->SetVisibility(EVisibility::Collapsed);
    Controller->ActiveMoviePurpose = ERedFactionMoviePurpose::StartupLogo;
    Controller->PendingDecodedMovieTemporaryPath = FPaths::Combine(Fixture.Root, TEXT("unfinished.part.mp4"));
    TestTrue(TEXT("Write pending decoder output"),
        FFileHelper::SaveArrayToFile(MovieBytes, *Controller->PendingDecodedMovieTemporaryPath));
    const FString PendingTemporaryPath = Controller->PendingDecodedMovieTemporaryPath;
    TestTrue(TEXT("Select movie install B"), Source->SetRuntimeInstallRootOverride(RootB, Error));
    TestFalse(TEXT("An old source cannot complete into the new install"), Controller->IsActiveMovieSourceCurrent());
    Controller->PollBinkOneDecode();
    TestTrue(TEXT("Stale startup source restores the install browser"), Controller->BrowserWidget->GetVisibility().IsVisible());
    TestFalse(TEXT("Stale startup source dismisses the old movie overlay"), Controller->MainMenuWidget->GetVisibility().IsVisible());
    TestFalse(TEXT("Source cancellation removes uncommitted decoder output"), IFileManager::Get().FileExists(*PendingTemporaryPath));
    TestEqual(TEXT("Source cancellation suppresses startup continuation"), Controller->LegalLoadingStartSeconds, 0.0);
    Controller->HandleMoviePlaybackFailureForPurpose(ERedFactionMoviePurpose::StartupLogo, TEXT("late old decode failure"));
    TestEqual(TEXT("A delayed old failure cannot restore a discarded continuation"), Controller->LegalLoadingStartSeconds, 0.0);
    TestTrue(TEXT("Capture current movie source B"), Controller->CaptureSelectedInstallMovieSource(RelativePath, MovieB, Error));
    Controller->ActiveMoviePurpose = ERedFactionMoviePurpose::StartupLogo;
    UMediaPlayer* OldPlayer = NewObject<UMediaPlayer>(Controller);
    Controller->StartupMoviePlayer = OldPlayer;
    const uint64 OldRequest = Controller->MoviePlaybackRequestId;
    TestTrue(TEXT("The current sender/request is admitted"), Controller->IsMovieMediaCallbackCurrent(OldPlayer, OldRequest));
    Controller->CloseMovieMediaPlayer();
    UMediaPlayer* CurrentPlayer = NewObject<UMediaPlayer>(Controller);
    Controller->StartupMoviePlayer = CurrentPlayer;
    TestFalse(TEXT("A queued callback from a replaced player is rejected"),
        Controller->IsMovieMediaCallbackCurrent(OldPlayer, OldRequest));
    TestFalse(TEXT("A stale request cannot act on the current player"),
        Controller->IsMovieMediaCallbackCurrent(CurrentPlayer, OldRequest));
    TestTrue(TEXT("The replacement sender/request is admitted"),
        Controller->IsMovieMediaCallbackCurrent(CurrentPlayer, Controller->MoviePlaybackRequestId));
    Controller->EndPlay(EEndPlayReason::RemovedFromWorld);
    TestFalse(TEXT("Teardown rejects callbacks even while the controller UObject survives"),
        Controller->IsMovieMediaCallbackCurrent(CurrentPlayer, Controller->MoviePlaybackRequestId));
    Controller->HandleActiveMovieOpened(TEXT("late-open"));
    Controller->ContinueAfterMoviePurpose(ERedFactionMoviePurpose::StartupLogo);
    Controller->PollBinkOneDecode();
    TestEqual(TEXT("Late callbacks after EndPlay cannot restart legal loading"), Controller->LegalLoadingStartSeconds, 0.0);
    TestNull(TEXT("Late callbacks after EndPlay create no media player"), Controller->StartupMoviePlayer.Get());

    // A stable empty optional movie is unsupported media, not a replacement
    // source. Preserve the ordinary logo failure -> legal-screen continuation.
    const FString EmptyRelativePath = TEXT("data/movies/empty.bik");
    const FString EmptyMoviePath = FPaths::Combine(RootB, EmptyRelativePath);
    TestTrue(TEXT("Write an actual empty optional movie"),
        FFileHelper::SaveArrayToFile(TArray<uint8>(), *EmptyMoviePath));
    ARedFactionBrowserPlayerController* EmptyController = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    if (!TestNotNull(TEXT("Empty-movie fixture has a fresh controller"), EmptyController)) { return false; }
    EmptyController->MainMenuWidget = SNew(SRedFactionMainMenu).OwnerController(EmptyController);
    TestTrue(TEXT("Stable zero-byte movie identity is current"),
        EmptyController->CaptureSelectedInstallMovieSource(EmptyRelativePath, EmptyMoviePath, Error));
    TestFalse(TEXT("The existing Bink signature check rejects empty media"), IsBinkOneMovie(EmptyMoviePath));
    TestFalse(TEXT("Empty media does not mark the source stale"), EmptyController->bMovieSourceInvalidated);
    EmptyController->HandleMoviePlaybackFailureForPurpose(ERedFactionMoviePurpose::StartupLogo, TEXT("empty BIK fixture"));
    TestTrue(TEXT("Empty optional logo continues to legal loading"), EmptyController->LegalLoadingStartSeconds > 0.0);
    EmptyController->EndPlay(EEndPlayReason::RemovedFromWorld);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAuthoredEntityZeroRespawnsTest,
    "UnrealRed.Mission.AuthoredEntityZeroRespawns",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAuthoredEntityZeroRespawnsTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("AuthoredEntityZeroRespawns requires -RFInstallDir=<retail installation>."));
        return false;
    }
    struct FScopedAuthoredWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ~FScopedAuthoredWorld()
        {
            if (GameInstance) { GameInstance->Shutdown(); }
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
    Fixture.GameInstance->InitializeStandalone(FName(*FString::Printf(
        TEXT("rf_authored_entities_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    URedFactionInstallSubsystem* Install = Fixture.GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!TestNotNull(TEXT("The authored fixture has a world"), Fixture.World) ||
        !TestTrue(TEXT("The authored fixture mounts the retail install"),
            Install && Install->SetRuntimeInstallRootOverride(InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    {
        // The native Original spawn phase requires a real import's birth lease
        // and constructor-room receipts; prove it on the first retail mission.
        ARedFactionImportedLevelActor* RealLevel = Fixture.World->SpawnActorDeferred<ARedFactionImportedLevelActor>(
            ARedFactionImportedLevelActor::StaticClass(), FTransform::Identity, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        RealLevel->bImportOnBeginPlay = false;
        RealLevel->VirtualLevelFileName = TEXT("l1s1.rfl");
        UGameplayStatics::FinishSpawningActor(RealLevel, FTransform::Identity);
        FString ImportError;
        if (!TestTrue(TEXT("The retail campaign level imports"), RealLevel->ImportNow(ImportError)))
        {
            AddError(ImportError);
            return false;
        }
        ARedFactionBrowserPlayerController* RealController = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
        TestEqual(TEXT("Retail authored spawning uses the native Original phase"),
            RealController->AIPipeline, ERedFactionAIPipeline::Original);
        RealController->SpawnEnemyCharactersForLevel(RealLevel);
        int32 Bound = 0;
        for (const auto& Entity : RealLevel->ImportedLevel.Entities)
            Bound += RealLevel->ResolveRuntimeCharacterForImportedEntity(Entity.EntityUid) ? 1 : 0;
        TestTrue(TEXT("Retail authored humanoids spawn through the native phase"), RealController->SpawnedEnemyCharacters.Num() > 0);
        TestEqual(TEXT("Every retail authored body binds to its exact source entity"), Bound, RealController->SpawnedEnemyCharacters.Num());
        RealController->ClearSpawnedEnemyCharacters();
        RealLevel->Destroy();
    }
    ARedFactionBrowserCharacter* Reference = Fixture.World->SpawnActorDeferred<ARedFactionBrowserCharacter>(
        ARedFactionBrowserCharacter::StaticClass(), FTransform::Identity, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(TEXT("A reference retail class can be selected"), Reference)) { return false; }
    Reference->RequestedCharacterIndex = 1;
    UGameplayStatics::FinishSpawningActor(Reference, FTransform::Identity);
    if (!TestTrue(TEXT("The reference loads a real streamed humanoid"), Reference->RefreshRedFactionVisual()))
    {
        return false;
    }
    const FString AuthoredClass = Reference->CharacterMetadata.MeshEntityType;
    const float ClassLife = Reference->MaximumLife;
    const float ClassArmor = Reference->MaximumArmor;
    Reference->Destroy();
    ARedFactionImportedLevelActor* Level = Fixture.World->SpawnActorDeferred<ARedFactionImportedLevelActor>(
        ARedFactionImportedLevelActor::StaticClass(), FTransform::Identity, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(TEXT("The campaign fixture has a level owner"), Level)) { return false; }
    Level->bImportOnBeginPlay = false;
    UGameplayStatics::FinishSpawningActor(Level, FTransform::Identity);
    // Spawning requires published imported geometry, so the authored-rule
    // fixtures are appended to a real single-player level's entity list.
    Level->VirtualLevelFileName = TEXT("l1s1.rfl");
    if (!TestTrue(TEXT("The authored-rule base level imports"), Level->ImportNow(Error))) { AddError(Error); return false; }
    TestFalse(TEXT("The authored-rule base level is single-player"), Level->ImportedLevel.LevelInfo.bMultiplayerLevel);
    // Native writes address serialized source ordinals, so each fixture row
    // replaces an existing retail humanoid row instead of being appended.
    TArray<int32> FixtureOrdinals;
    for (int32 Ordinal = 0; Ordinal < Level->ImportedLevel.Entities.Num() && FixtureOrdinals.Num() < 5; ++Ordinal)
    {
        const FString& RowClass = Level->ImportedLevel.Entities[Ordinal].ClassName;
        if (RowClass.Equals(TEXT("env_guard"), ESearchCase::IgnoreCase) ||
            RowClass.Equals(TEXT("miner1"), ESearchCase::IgnoreCase)) FixtureOrdinals.Add(Ordinal);
    }
    if (!TestEqual(TEXT("The base level supplies five retail humanoid rows"), FixtureOrdinals.Num(), 5)) { return false; }
    int32 NextFixtureRow = 0;
    const auto PlaceFixtureRow = [&](const FRedFactionLevelEntity& Row)
    { Level->ImportedLevel.Entities[FixtureOrdinals[NextFixtureRow++]] = Row; };
    FRedFactionLevelEntity First;
    First.EntityUid = 0xF0123456LL;
    First.ClassName = AuthoredClass;
    First.Position = FVector(1000.0f, 2000.0f, 300.0f);
    First.Orientation.Rotation = FRotator(0.0f, 110.0f, 0.0f);
    First.FriendlinessCode = 3;
    First.Life = 17.0f;
    First.Armor = 11.0f;
    First.PrimaryWeapon = TEXT("none");
    First.SecondaryWeapon = TEXT("none");
    PlaceFixtureRow(First);
    FRedFactionLevelEntity Second = First;
    Second.EntityUid = 5002;
    Second.Life = -1.0f;
    Second.Armor = -1.0f;
    Second.Position.X += 1000.0f;
    PlaceFixtureRow(Second);
    FRedFactionLevelEntity MissingClass = First;
    MissingClass.EntityUid = 6003;
    MissingClass.ClassName = TEXT("__rf_missing_authored_class_fixture__");
    PlaceFixtureRow(MissingClass);
    FRedFactionLevelEntity InitialCorpse = First;
    InitialCorpse.EntityUid = 6004;
    InitialCorpse.Life = 0.0f;
    PlaceFixtureRow(InitialCorpse);
    FRedFactionLevelEntity AuthoredPatrol = First;
    AuthoredPatrol.EntityUid = 6005;
    // RF resolves the actual list: a missing name falls back to native startup,
    // while an existing list needs its own route owner, so use a real list.
    if (!TestTrue(TEXT("The base level has an authored waypoint list"), Level->ImportedLevel.WaypointLists.Num() > 0)) { return false; }
    AuthoredPatrol.WaypointListName = Level->ImportedLevel.WaypointLists[0].Name;
    AuthoredPatrol.WaypointMethod = TEXT("Loop");
    AuthoredPatrol.RawAIModeOption = 2;
    PlaceFixtureRow(AuthoredPatrol);
    ARedFactionBrowserPlayerController* Controller = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    if (!TestNotNull(TEXT("The campaign fixture has a spawn controller"), Controller)) { return false; }
    // The synthetic level has no native import lease; admission rules are
    // shared, so exercise them through the non-native Unreal AI phase.
    Controller->AIPipeline = ERedFactionAIPipeline::Unreal;
    Controller->SpawnEnemyCharactersForLevel(Level);
    TestEqual(TEXT("The campaign fixture has zero MP respawns"), Level->ImportedLevel.RespawnPoints.Num(), 0);
    TestNotNull(TEXT("Both authored bodies are created without MP respawns"), Level->ResolveRuntimeCharacterForImportedEntity(5002));
    TestNull(TEXT("An unavailable authored class cannot bind a substitute MP body"), Level->ResolveRuntimeCharacterForImportedEntity(6003));
    TestNull(TEXT("Explicit zero-life source is rejected instead of becoming a live default-health body"), Level->ResolveRuntimeCharacterForImportedEntity(6004));
    const ARedFactionBrowserCharacter* Patrol = Level->ResolveRuntimeCharacterForImportedEntity(6005);
    if (TestNotNull(TEXT("A character with an authored patrol is created"), Patrol))
        TestTrue(TEXT("It walks its own route"), Patrol->GetMissionOrder().Kind == ERedFactionMissionOrder::Waypoints && !Patrol->GetMissionOrder().Points.IsEmpty());
    ARedFactionBrowserCharacter* FirstActor = Level->ResolveRuntimeCharacterForImportedEntity(First.EntityUid);
    ARedFactionBrowserCharacter* SecondActor = Level->ResolveRuntimeCharacterForImportedEntity(Second.EntityUid);
    if (TestNotNull(TEXT("The high-bit authored UID resolves exactly"), FirstActor) &&
        TestNotNull(TEXT("The second UID owns a separate actor"), SecondActor))
    {
        TestTrue(TEXT("Authored entities have distinct actors"), FirstActor != SecondActor);
        TestEqual(TEXT("The authored mesh class is retained"), FirstActor->CharacterMetadata.MeshEntityType, AuthoredClass);
        TestEqual(TEXT("Authored class selection has no multiplayer index"), FirstActor->CharacterMetadata.ResolvedCharacterIndex, INDEX_NONE);
        TestFalse(TEXT("Authored bodies never choose random MP characters"), FirstActor->bUseRandomMultiplayerCharacter);
        TestEqual(TEXT("Source friendliness reaches the live AI"), FirstActor->GetOriginalAIFriendlinessCode(), 3);
        TestEqual(TEXT("Authored Life overrides the class default after visual construction"), FirstActor->CurrentLife, FMath::Min(17.0f, ClassLife));
        TestEqual(TEXT("Authored Armor overrides the class default after visual construction"), FirstActor->CurrentArmor, FMath::Min(11.0f, ClassArmor));
        TestEqual(TEXT("Exact -1 Life keeps the streamed class default"), SecondActor->CurrentLife, ClassLife);
        TestEqual(TEXT("Exact -1 Armor keeps the standalone class default"), SecondActor->CurrentArmor, ClassArmor);
        TestTrue(TEXT("Source transform uses the final class capsule-center offset"),
            FirstActor->GetActorLocation().Equals(First.Position + FVector(0.0f, 0.0f, FirstActor->GetSimpleCollisionHalfHeight()), 0.01));
        TestTrue(TEXT("Source orientation is retained"), FirstActor->GetActorRotation().Equals(First.Orientation.Rotation, 0.01));
        FirstActor->Destroy();
        TestNull(TEXT("Destroy unregisters only that authored body"), Level->ResolveRuntimeCharacterForImportedEntity(First.EntityUid));
        TestTrue(TEXT("Destroy leaves the second UID binding intact"), Level->ResolveRuntimeCharacterForImportedEntity(Second.EntityUid) == SecondActor);
    }
    Controller->ClearSpawnedEnemyCharacters();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMenuInputSuppressionBalanceTest,
    "UnrealRed.Player.Spawn.MenuInputSuppressionBalance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMenuInputSuppressionBalanceTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedControllerWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionBrowserPlayerController* Controller = nullptr;

        ~FScopedControllerWorld()
        {
            if (IsValid(Controller))
            {
                Controller->Destroy();
            }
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
            TEXT("rf_menu_input_balance_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("The input fixture has a game world"), Fixture.World))
    {
        return false;
    }
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.Controller =
        Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    if (!TestNotNull(TEXT("The input fixture spawns a controller"), Fixture.Controller))
    {
        return false;
    }

    Fixture.Controller->ApplyMenuInputSuppression(true);
    Fixture.Controller->ApplyMenuInputSuppression(true);
    TestTrue(
        TEXT("Repeated visible-menu refreshes suppress movement exactly once"),
        Fixture.Controller->IsMoveInputIgnored());
    TestTrue(
        TEXT("Repeated visible-menu refreshes suppress looking exactly once"),
        Fixture.Controller->IsLookInputIgnored());

    Fixture.Controller->ApplyMenuInputSuppression(false);
    TestFalse(
        TEXT("One menu close restores movement after repeated refreshes"),
        Fixture.Controller->IsMoveInputIgnored());
    TestFalse(
        TEXT("One menu close restores looking after repeated refreshes"),
        Fixture.Controller->IsLookInputIgnored());

    Fixture.Controller->SetIgnoreMoveInput(true);
    Fixture.Controller->SetIgnoreLookInput(true);
    Fixture.Controller->ApplyMenuInputSuppression(true);
    Fixture.Controller->ApplyMenuInputSuppression(false);
    TestTrue(
        TEXT("Releasing the menu lock preserves an independent movement lock"),
        Fixture.Controller->IsMoveInputIgnored());
    TestTrue(
        TEXT("Releasing the menu lock preserves an independent look lock"),
        Fixture.Controller->IsLookInputIgnored());

    Fixture.Controller->SetIgnoreMoveInput(false);
    Fixture.Controller->SetIgnoreLookInput(false);
    return TestFalse(
               TEXT("The independent movement lock remains balanced"),
               Fixture.Controller->IsMoveInputIgnored()) &&
        TestFalse(
               TEXT("The independent look lock remains balanced"),
               Fixture.Controller->IsLookInputIgnored());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionExperienceProfileTest,
    "UnrealRed.Experience.PipelineProfile",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionExperienceProfileTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    const FRedFactionExperienceProfile Original =
        FRedFactionExperienceProfile::ForExperience(
            ERedFactionExperience::Original);
    const FRedFactionExperienceProfile Unreal =
        FRedFactionExperienceProfile::ForExperience(
            ERedFactionExperience::Unreal);

    TestEqual(
        TEXT("Original Experience selects Original graphics"),
        Original.GraphicsPipeline,
        ERedFactionGraphicsPipeline::Original);
    TestEqual(
        TEXT("Original Experience selects RF glass"),
        Original.GlassPipeline,
        ERedFactionGlassPipeline::Original);
    TestEqual(
        TEXT("Original Experience selects RF asset destruction"),
        Original.AssetDestructionPipeline,
        ERedFactionAssetDestructionPipeline::Original);
    TestEqual(
        TEXT("Original Experience selects bounded RF GeoMod semantics"),
        Original.UnrealGeoDestructionPipeline,
        EUnrealGeoDestructionPipeline::Original);
    TestEqual(
        TEXT("Original Experience selects manual RF respawn"),
        Original.RespawnPipeline,
        ERedFactionRespawnPipeline::Original);

    TestEqual(
        TEXT("Unreal Experience selects Unreal graphics"),
        Unreal.GraphicsPipeline,
        ERedFactionGraphicsPipeline::Unreal);
    TestEqual(
        TEXT("Unreal Experience selects Chaos glass"),
        Unreal.GlassPipeline,
        ERedFactionGlassPipeline::Unreal);
    TestEqual(
        TEXT("Unreal Experience selects live-source asset fracture"),
        Unreal.AssetDestructionPipeline,
        ERedFactionAssetDestructionPipeline::UnrealGeo);
    TestEqual(
        TEXT("Unreal Experience selects unbounded UnrealGeo semantics"),
        Unreal.UnrealGeoDestructionPipeline,
        EUnrealGeoDestructionPipeline::Unreal);
    TestEqual(
        TEXT("Unreal Experience selects automatic respawn"),
        Unreal.RespawnPipeline,
        ERedFactionRespawnPipeline::Unreal);
    TestEqual(
        TEXT("Original graphics resolves to Original Experience"),
        ResolveExperienceFromGraphicsPipeline(
            ERedFactionGraphicsPipeline::Original),
        ERedFactionExperience::Original);
    TestEqual(
        TEXT("Unreal graphics resolves to Unreal Experience"),
        ResolveExperienceFromGraphicsPipeline(
            ERedFactionGraphicsPipeline::Unreal),
        ERedFactionExperience::Unreal);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalControlMappingsTest,
    "UnrealRed.Player.Controls.OriginalDefaults",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalControlMappingsTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    const UInputSettings* InputSettings = GetDefault<UInputSettings>();
    if (!TestNotNull(TEXT("The project input settings are available"), InputSettings))
    {
        return false;
    }

    const auto HasAction = [InputSettings](const FName ActionName, const FKey Key)
    {
        TArray<FInputActionKeyMapping> Mappings;
        InputSettings->GetActionMappingByName(ActionName, Mappings);
        return Mappings.ContainsByPredicate([&Key](const FInputActionKeyMapping& Mapping)
        {
            return Mapping.Key == Key &&
                !Mapping.bShift &&
                !Mapping.bCtrl &&
                !Mapping.bAlt &&
                !Mapping.bCmd;
        });
    };
    const auto HasAxis = [InputSettings](
        const FName AxisName,
        const FKey Key,
        const float Scale)
    {
        TArray<FInputAxisKeyMapping> Mappings;
        InputSettings->GetAxisMappingByName(AxisName, Mappings);
        return Mappings.ContainsByPredicate([&Key, Scale](const FInputAxisKeyMapping& Mapping)
        {
            return Mapping.Key == Key && FMath::IsNearlyEqual(Mapping.Scale, Scale);
        });
    };
    TestTrue(TEXT("Space is the RF jump default"), HasAction(TEXT("Jump"), EKeys::SpaceBar));
    TestTrue(TEXT("C is the RF crouch default"), HasAction(TEXT("Crouch"), EKeys::C));
    TestTrue(TEXT("Enter is the RF use default"), HasAction(TEXT("SceneInteract"), EKeys::Enter));
    TestTrue(TEXT("H is the RF holster default"), HasAction(TEXT("HideWeapon"), EKeys::H));
    TestTrue(TEXT("R is the RF reload default"), HasAction(TEXT("Reload"), EKeys::R));
    TestTrue(
        TEXT("Tab holds the RF multiplayer stats display"),
        HasAction(TEXT("MultiplayerScoreboard"), EKeys::Tab));
    TestTrue(
        TEXT("Mouse 1 is the RF primary-fire default"),
        HasAction(TEXT("GeomodFire"), EKeys::LeftMouseButton));
    TestTrue(
        TEXT("Mouse 2 is the RF alternate-fire default"),
        HasAction(TEXT("AltGeomodFire"), EKeys::RightMouseButton));
    TestTrue(
        TEXT("Wheel down advances to the next RF weapon"),
        HasAction(TEXT("NextWeapon"), EKeys::MouseScrollDown));
    TestTrue(
        TEXT("Wheel up returns to the previous RF weapon"),
        HasAction(TEXT("PreviousWeapon"), EKeys::MouseScrollUp));

    TestTrue(TEXT("W runs forward"), HasAxis(TEXT("MoveForward"), EKeys::W, 1.0f));
    TestTrue(TEXT("S runs backward"), HasAxis(TEXT("MoveForward"), EKeys::S, -1.0f));
    TestTrue(TEXT("A slides left"), HasAxis(TEXT("MoveRight"), EKeys::A, -1.0f));
    TestTrue(TEXT("D slides right"), HasAxis(TEXT("MoveRight"), EKeys::D, 1.0f));
    TestTrue(TEXT("Keypad plus slides up"), HasAxis(TEXT("MoveVertical"), EKeys::Add, 1.0f));
    TestTrue(
        TEXT("Keypad 4 uses RF's ramped turn-left path"),
        HasAxis(TEXT("RetailKeyboardTurn"), EKeys::NumPadFour, -1.0f));
    TestTrue(
        TEXT("Keypad 6 uses RF's ramped turn-right path"),
        HasAxis(TEXT("RetailKeyboardTurn"), EKeys::NumPadSix, 1.0f));
    TestTrue(
        TEXT("Keypad 2 uses RF's ramped look-down path"),
        HasAxis(TEXT("RetailKeyboardLook"), EKeys::NumPadTwo, 1.0f));
    TestTrue(
        TEXT("Keypad 8 uses RF's ramped look-up path"),
        HasAxis(TEXT("RetailKeyboardLook"), EKeys::NumPadEight, -1.0f));
    TestFalse(
        TEXT("Keypad turn does not inherit mouse zoom or scanner scaling"),
        HasAxis(TEXT("Turn"), EKeys::NumPadFour, -1.0f) ||
            HasAxis(TEXT("Turn"), EKeys::NumPadSix, 1.0f));
    TestFalse(
        TEXT("Keypad pitch does not inherit mouse zoom or scanner scaling"),
        HasAxis(TEXT("LookUp"), EKeys::NumPadTwo, 1.0f) ||
            HasAxis(TEXT("LookUp"), EKeys::NumPadEight, -1.0f));

    TestTrue(
        TEXT("K opens the explicitly requested Slate asset browser"),
        HasAction(TEXT("ToggleBrowser"), EKeys::K));
    TestFalse(
        TEXT("The Slate asset browser does not steal RF's Tab scoreboard default"),
        HasAction(TEXT("ToggleBrowser"), EKeys::Tab));
    TestTrue(
        TEXT("M opens the explicitly requested developer menu"),
        HasAction(TEXT("ToggleDevMenu"), EKeys::M));
    TestFalse(
        TEXT("The non-retail G primary-fire alias is absent"),
        HasAction(TEXT("GeomodFire"), EKeys::G));
    TestFalse(
        TEXT("The non-retail Q previous-weapon alias is absent"),
        HasAction(TEXT("PreviousWeapon"), EKeys::Q));
    TestFalse(
        TEXT("The non-retail arrow-key movement alias is absent"),
        HasAxis(TEXT("MoveForward"), EKeys::Up, 1.0f));
    TestTrue(TEXT("A controller has its own movement"),
        HasAxis(TEXT("PadMoveForward"), EKeys::Gamepad_LeftY, 1.0f) && HasAxis(TEXT("PadMoveRight"), EKeys::Gamepad_LeftX, 1.0f) &&
        HasAxis(TEXT("PadTurn"), EKeys::Gamepad_RightX, 1.0f) && HasAxis(TEXT("PadLookUp"), EKeys::Gamepad_RightY, 1.0f));
    TestTrue(TEXT("The triggers fire"), HasAction(TEXT("GeomodFire"), EKeys::Gamepad_RightTrigger) &&
        HasAction(TEXT("AltGeomodFire"), EKeys::Gamepad_LeftTrigger));
    TestTrue(TEXT("A, B, X and Y jump, crouch, reload and use"), HasAction(TEXT("Jump"), EKeys::Gamepad_FaceButton_Bottom) &&
        HasAction(TEXT("PadCrouch"), EKeys::Gamepad_FaceButton_Right) && HasAction(TEXT("Reload"), EKeys::Gamepad_FaceButton_Left) &&
        HasAction(TEXT("SceneInteract"), EKeys::Gamepad_FaceButton_Top));
    TestTrue(TEXT("Escape and Start open the pause menu"), HasAction(TEXT("PauseMenu"), EKeys::Escape) &&
        HasAction(TEXT("PauseMenu"), EKeys::Gamepad_Special_Right));
    TestFalse(
        TEXT("The non-retail gamepad movement alias is absent"),
        HasAxis(TEXT("MoveForward"), EKeys::Gamepad_LeftY, 1.0f));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionDeveloperAllWeaponsControllerRuntimeTest,
    "UnrealRed.Developer.AllWeaponsControllerRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionDeveloperAllWeaponsControllerRuntimeTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("AllWeaponsControllerRuntime requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }

    struct FScopedAllWeaponsControllerWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionBrowserPlayerController* Controller = nullptr;
        ARedFactionBrowserCharacter* FirstCharacter = nullptr;
        ARedFactionBrowserCharacter* RespawnCharacter = nullptr;

        ~FScopedAllWeaponsControllerWorld()
        {
            if (IsValid(Controller))
            {
                Controller->UnPossess();
                Controller->Destroy();
            }
            if (IsValid(FirstCharacter))
            {
                FirstCharacter->Destroy();
            }
            if (IsValid(RespawnCharacter))
            {
                RespawnCharacter->Destroy();
            }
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
            TEXT("rf_all_weapons_controller_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("The controller fixture has a game world"), Fixture.World))
    {
        return false;
    }

    URedFactionInstallSubsystem* InstallSubsystem =
        Fixture.GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!TestNotNull(TEXT("The controller fixture has an install subsystem"), InstallSubsystem) ||
        !TestTrue(
            TEXT("The controller fixture accepts the retail install"),
            InstallSubsystem->SetRuntimeInstallRootOverride(InstallRoot, Error)))
    {
        if (!Error.IsEmpty())
        {
            AddError(Error);
        }
        return false;
    }

    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.Controller =
        Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    Fixture.FirstCharacter =
        Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!TestNotNull(TEXT("The All Weapons controller spawns"), Fixture.Controller) ||
        !TestNotNull(TEXT("The first controlled player spawns"), Fixture.FirstCharacter))
    {
        return false;
    }

    Fixture.Controller->Possess(Fixture.FirstCharacter);
    Fixture.Controller->SetAllWeaponsEnabled(true);
    TestTrue(
        TEXT("The controller retains the enabled All Weapons setting"),
        Fixture.Controller->bDevAllWeapons);
    TestEqual(
        TEXT("Enabling the UI-backed controller setting grants the live pawn"),
        Fixture.FirstCharacter->OwnedWeapons.Num(),
        17);

    Fixture.Controller->SetAllWeaponsEnabled(false);
    TestFalse(
        TEXT("The controller can disable future All Weapons grants"),
        Fixture.Controller->bDevAllWeapons);
    TestEqual(
        TEXT("Disabling does not erase legitimately held inventory"),
        Fixture.FirstCharacter->OwnedWeapons.Num(),
        17);

    Fixture.Controller->SetAllWeaponsEnabled(true);
    Fixture.RespawnCharacter =
        Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!TestNotNull(TEXT("A fresh respawn pawn is available"), Fixture.RespawnCharacter))
    {
        return false;
    }
    Fixture.Controller->UnPossess();
    Fixture.Controller->Possess(Fixture.RespawnCharacter);
    TestEqual(
        TEXT("Possession reapplies All Weapons to a fresh respawn pawn"),
        Fixture.RespawnCharacter->OwnedWeapons.Num(),
        17);

    // A new round: the living body of the old one may not stay in the level.
    const TWeakObjectPtr<ARedFactionBrowserCharacter> RoundBody = Fixture.RespawnCharacter;
    TestTrue(TEXT("The living body belongs to its player"),
        RoundBody->GetOwner() == Fixture.Controller && !RoundBody->IsCombatDead());
    Fixture.Controller->RetireLocalMultiplayerRoundBodies();
    TestNull(TEXT("A round restart lets go of the old body"), Fixture.Controller->GetPawn());
    TestFalse(TEXT("A round restart leaves no living body standing"),
        RoundBody.IsValid() && !RoundBody->IsActorBeingDestroyed());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionDeveloperAltAIControllerRuntimeTest,
    "UnrealRed.Developer.AltAIControllerRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionDeveloperAltAIControllerRuntimeTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedAltAIControllerWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionImportedLevelActor* LevelActor = nullptr;
        ARedFactionBrowserPlayerController* Controller = nullptr;
        ARedFactionBrowserCharacter* LiveEnemy = nullptr;
        ARedFactionBrowserCharacter* PlayerPawn = nullptr;
        APlayerState* PlayerState = nullptr;

        ~FScopedAltAIControllerWorld()
        {
            if (IsValid(Controller))
            {
                Controller->Destroy();
            }
            if (IsValid(LiveEnemy))
            {
                LiveEnemy->Destroy();
            }
            if (IsValid(PlayerPawn))
            {
                PlayerPawn->Destroy();
            }
            if (IsValid(PlayerState))
            {
                PlayerState->Destroy();
            }
            if (IsValid(LevelActor))
            {
                LevelActor->Destroy();
            }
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
            TEXT("rf_alt_ai_controller_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("The Alt AI fixture has a game world"), Fixture.World))
    {
        return false;
    }

    URedFactionAIPipelineSubsystem* AIPipelineSubsystem =
        Fixture.GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>();
    if (!TestNotNull(
            TEXT("The Alt AI fixture has a game-instance pipeline"),
            AIPipelineSubsystem))
    {
        return false;
    }
    AIPipelineSubsystem->SetAIPipeline(ERedFactionAIPipeline::Original);

    // InitializeStandalone creates a deliberately minimal dummy world. Add
    // the real-game AI system before actors register their perception
    // components so this is a runtime integration fixture rather than a CDO
    // configuration check.
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    // The dummy world has no GameMode to call NotifyBeginPlay. Route that
    // engine dispatch so both current and later spawned actors really begin
    // play, including character life initialization and perception delegates.
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    if (!TestTrue(
            TEXT("The Alt AI fixture world has really begun play"),
            Fixture.World->HasBegunPlay()))
    {
        return false;
    }
    // COMMON body identities need an imported level with published geometry.
    FString InstallRoot;
    FString LevelError;
    auto* Install = Fixture.GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot) || !Install ||
        !Install->SetRuntimeInstallRootOverride(InstallRoot, LevelError) ||
        !RedFactionRealLevelTest::SpawnDisplacedRetailLevel(Fixture.World, LevelError))
    {
        AddError(TEXT("AltAIControllerRuntime requires -RFInstallDir=<retail installation>. ") + LevelError);
        return false;
    }
    Fixture.Controller =
        Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    Fixture.LiveEnemy =
        Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!TestNotNull(TEXT("The Alt AI controller spawns"), Fixture.Controller) ||
        !TestNotNull(TEXT("A live enemy fixture spawns"), Fixture.LiveEnemy))
    {
        return false;
    }

    Fixture.LiveEnemy->ConfigureAsPreviewEnemy(
        ERedFactionAIPipeline::Original);
    Fixture.LiveEnemy->SpawnDefaultController();
    Fixture.LiveEnemy->Tags.AddUnique(TEXT("RedFactionEnemy"));
    ARedFactionAIController* EnemyAIController =
        Cast<ARedFactionAIController>(Fixture.LiveEnemy->GetController());
    if (!TestNotNull(
            TEXT("A preview enemy is possessed by the Red Faction AI controller"),
            EnemyAIController))
    {
        return false;
    }
    TestTrue(
        TEXT("The live enemy completes initial BeginPlay"),
        Fixture.LiveEnemy->HasActorBegunPlay());
    TestTrue(
        TEXT("The initial AI controller completes BeginPlay"),
        EnemyAIController->HasActorBegunPlay());
    TestEqual(
        TEXT("Alt AI defaults off on the decoded Original backend"),
        Fixture.Controller->GetAIPipeline(),
        ERedFactionAIPipeline::Original);
    TestEqual(
        TEXT("The possessed AI controller also defaults to Original"),
        EnemyAIController->GetAIPipeline(),
        ERedFactionAIPipeline::Original);

    ARedFactionBrowserCharacter* const OriginalEnemyIdentity =
        Fixture.LiveEnemy;
    const ERedFactionExperience ExperienceBeforeAltAIToggle =
        Fixture.Controller->GetExperience();
    Fixture.Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    TestEqual(
        TEXT("Turning Alt AI on updates the game-instance selection"),
        AIPipelineSubsystem->GetAIPipeline(),
        ERedFactionAIPipeline::Unreal);
    TestTrue(
        TEXT("Turning Alt AI on preserves the live enemy actor"),
        IsValid(OriginalEnemyIdentity) && Fixture.LiveEnemy == OriginalEnemyIdentity);
    TestEqual(
        TEXT("Turning Alt AI on updates the live enemy backend"),
        Fixture.LiveEnemy->GetAIPipeline(),
        ERedFactionAIPipeline::Unreal);
    TestEqual(
        TEXT("Turning Alt AI on updates the possessed AI controller"),
        EnemyAIController->GetAIPipeline(),
        ERedFactionAIPipeline::Unreal);
    TestEqual(
        TEXT("Turning Alt AI on does not mutate the graphics Experience"),
        Fixture.Controller->GetExperience(),
        ExperienceBeforeAltAIToggle);
    UAIPerceptionComponent* EnemyPerception =
        EnemyAIController->GetPerceptionComponent();
    if (TestNotNull(
            TEXT("The live Alt AI controller exposes perception"),
            EnemyPerception))
    {
        TestTrue(
            TEXT("Alt AI enables Unreal sight"),
            EnemyPerception->IsSenseEnabled(UAISense_Sight::StaticClass()));
        TestTrue(
            TEXT("Alt AI enables Unreal hearing"),
            EnemyPerception->IsSenseEnabled(UAISense_Hearing::StaticClass()));
        TestTrue(
            TEXT("Alt AI enables Unreal damage sensing"),
            EnemyPerception->IsSenseEnabled(UAISense_Damage::StaticClass()));

        // Isolate the production damage-sense route from sight and hearing so
        // the memory assertion below cannot pass because of a coincident
        // visual stimulus in this synthetic world.
        EnemyPerception->SetSenseEnabled(
            UAISense_Sight::StaticClass(),
            false);
        EnemyPerception->SetSenseEnabled(
            UAISense_Hearing::StaticClass(),
            false);
        EnemyPerception->RequestStimuliListenerUpdate();
    }

    Fixture.PlayerPawn = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(
        FVector(-800.0f, 0.0f, 0.0f),
        FRotator::ZeroRotator);
    Fixture.PlayerState = Fixture.World->SpawnActor<APlayerState>();
    if (!TestNotNull(
            TEXT("A player target exists for Alt AI memory verification"),
            Fixture.PlayerPawn) ||
        !TestNotNull(
            TEXT("The synthetic player target has a PlayerState"),
            Fixture.PlayerState))
    {
        return false;
    }
    Fixture.Controller->SetPlayerState(Fixture.PlayerState);
    Fixture.Controller->Possess(Fixture.PlayerPawn);
    Fixture.PlayerPawn->SetPlayerState(Fixture.PlayerState);
    TestTrue(
        TEXT("The memory target is classified as player-controlled"),
        Fixture.PlayerPawn->IsPlayerControlled());
    FString ProductionDamageError;
    const bool bProductionDamageApplied =
        Fixture.LiveEnemy->ApplyDecodedWeaponDamage(
            1.0f,
            TEXT("bullet"),
            Fixture.PlayerPawn,
            ProductionDamageError);
    TestTrue(
        *FString::Printf(
            TEXT("The production character-damage ingress admits a nonlethal Alt AI hit: %s"),
            ProductionDamageError.IsEmpty()
                ? TEXT("no error")
                : *ProductionDamageError),
        bProductionDamageApplied);
    Fixture.World->Tick(LEVELTICK_All, 0.05f);
    Fixture.PlayerPawn->SetActorLocation(FVector(5000.0f, 0.0f, 0.0f));
    TestEqual(
        TEXT("An unseen target is resolved from its remembered damage location"),
        EnemyAIController->ResolveUnrealCombatTarget(1200.0f),
        static_cast<APawn*>(Fixture.PlayerPawn));
    FVector RememberedTargetLocation = FVector::ZeroVector;
    float RememberedTargetAgeSeconds = 0.0f;
    TestTrue(
        TEXT("Alt AI exposes the remembered target observation"),
        EnemyAIController->GetUnrealLastKnownTargetLocation(
            Fixture.PlayerPawn,
            RememberedTargetLocation,
            RememberedTargetAgeSeconds));
    TestTrue(
        TEXT("Silent movement does not move the remembered observation"),
        RememberedTargetLocation.Equals(
            FVector(-800.0f, 0.0f, 0.0f),
            1.0f));

    TWeakObjectPtr<ARedFactionAIController> PreviousEnemyAIController =
        EnemyAIController;
    Fixture.LiveEnemy->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    TestFalse(
        TEXT("A streamed-out Alt AI actor leaves the begun-play state"),
        Fixture.LiveEnemy->HasActorBegunPlay());
    TestFalse(
        TEXT("Streaming removal retires the AI controller for the prior possession"),
        PreviousEnemyAIController.IsValid());
    TestNull(
        TEXT("Streaming removal clears the controller's prior threat memory"),
        EnemyAIController->ResolveUnrealCombatTarget(6000.0f));

    // ULevel::RouteActorInitialize reinitializes components before BeginPlay.
    // APawn's PostInitializeComponents creates the replacement AI controller;
    // querying the destroyed pre-removal controller would test stale state.
    Fixture.LiveEnemy->PreInitializeComponents();
    Fixture.LiveEnemy->InitializeComponents();
    Fixture.LiveEnemy->PostInitializeComponents();
    Fixture.LiveEnemy->DispatchBeginPlay(true);
    EnemyAIController =
        Cast<ARedFactionAIController>(Fixture.LiveEnemy->GetController());
    if (!TestNotNull(
            TEXT("Streaming re-entry restores an AI possession"),
            EnemyAIController))
    {
        return false;
    }
    EnemyPerception = EnemyAIController->GetPerceptionComponent();
    TestTrue(
        TEXT("The Alt AI actor completes a real streaming re-entry"),
        Fixture.LiveEnemy->HasActorBegunPlay());
    TestTrue(
        TEXT("The replacement AI controller completes BeginPlay"),
        EnemyAIController->HasActorBegunPlay());
    TestNull(
        TEXT("The replacement controller starts without the prior body's threat memory"),
        EnemyAIController->ResolveUnrealCombatTarget(1200.0f));
    TestEqual(
        TEXT("Streaming re-entry preserves the selected Alt AI backend"),
        EnemyAIController->GetAIPipeline(),
        ERedFactionAIPipeline::Unreal);
    TestTrue(
        TEXT("Streaming re-entry restores Unreal sight processing"),
        EnemyPerception &&
            EnemyPerception->IsSenseEnabled(UAISense_Sight::StaticClass()));
    TestTrue(
        TEXT("Streaming re-entry restores Unreal hearing processing"),
        EnemyPerception &&
            EnemyPerception->IsSenseEnabled(UAISense_Hearing::StaticClass()));
    TestTrue(
        TEXT("Streaming re-entry restores Unreal damage processing"),
        EnemyPerception &&
            EnemyPerception->IsSenseEnabled(UAISense_Damage::StaticClass()));

    Fixture.Controller->SetExperience(ERedFactionExperience::Original);
    TestEqual(
        TEXT("Original graphics Experience does not turn Alt AI off"),
        Fixture.Controller->GetAIPipeline(),
        ERedFactionAIPipeline::Unreal);
    Fixture.Controller->SetExperience(ERedFactionExperience::Unreal);
    TestEqual(
        TEXT("Unreal graphics Experience leaves Alt AI independently on"),
        Fixture.Controller->GetAIPipeline(),
        ERedFactionAIPipeline::Unreal);

    Fixture.Controller->SetAIPipeline(
        static_cast<ERedFactionAIPipeline>(255));
    TestEqual(
        TEXT("Invalid toggle values fail closed to Original AI"),
        Fixture.Controller->GetAIPipeline(),
        ERedFactionAIPipeline::Original);
    TestEqual(
        TEXT("Turning Alt AI off restores the live enemy backend"),
        Fixture.LiveEnemy->GetAIPipeline(),
        ERedFactionAIPipeline::Original);
    TestFalse(
        TEXT("Original AI disables Unreal sight processing"),
        EnemyPerception &&
            EnemyPerception->IsSenseEnabled(UAISense_Sight::StaticClass()));
    TestFalse(
        TEXT("Original AI disables Unreal hearing processing"),
        EnemyPerception &&
            EnemyPerception->IsSenseEnabled(UAISense_Hearing::StaticClass()));
    TestFalse(
        TEXT("Original AI disables Unreal damage processing"),
        EnemyPerception &&
            EnemyPerception->IsSenseEnabled(UAISense_Damage::StaticClass()));

    Fixture.Controller->SetExperience(ERedFactionExperience::Original);
    TestEqual(
        TEXT("Original graphics Experience leaves Alt AI independently off"),
        Fixture.Controller->GetAIPipeline(),
        ERedFactionAIPipeline::Original);
    Fixture.Controller->SetExperience(ERedFactionExperience::Unreal);
    TestEqual(
        TEXT("Unreal graphics Experience leaves Alt AI independently off"),
        Fixture.Controller->GetAIPipeline(),
        ERedFactionAIPipeline::Original);

    Fixture.Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    TestNull(
        TEXT("A backend reset does not reacquire the prior body's threat memory"),
        EnemyAIController->ResolveUnrealCombatTarget(1200.0f));
    Fixture.LevelActor =
        Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(
            TEXT("A synthetic level is available for future enemy spawns"),
            Fixture.LevelActor))
    {
        return false;
    }
    Fixture.LevelActor->ImportedLevel.LogicalFileName =
        TEXT("synthetic_alt_ai.rfl");
    Fixture.LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel = true;
    Fixture.LevelActor->ImportedLevel.RespawnPoints.SetNum(2);
    Fixture.LevelActor->ImportedLevel.RespawnPoints[0].RespawnId = 1;
    Fixture.LevelActor->ImportedLevel.RespawnPoints[0].Position =
        FVector::ZeroVector;
    Fixture.LevelActor->ImportedLevel.RespawnPoints[1].RespawnId = 2;
    Fixture.LevelActor->ImportedLevel.RespawnPoints[1].Position =
        FVector(500.0f, 0.0f, 0.0f);
    Fixture.Controller->SpawnEnemyCharactersForLevel(Fixture.LevelActor);
    if (TestEqual(
            TEXT("The production spawn path creates one alternate-respawn enemy"),
            Fixture.Controller->SpawnedEnemyCharacters.Num(),
            1) &&
        TestTrue(
            TEXT("The production-spawned enemy remains valid"),
            Fixture.Controller->SpawnedEnemyCharacters[0].IsValid()))
    {
        TestEqual(
            TEXT("Future enemy spawns inherit Alt AI while it is on"),
            Fixture.Controller->SpawnedEnemyCharacters[0]->GetAIPipeline(),
            ERedFactionAIPipeline::Unreal);
    }

    const UFunction* ServerToggleFunction =
        ARedFactionBrowserPlayerController::StaticClass()->FindFunctionByName(
            TEXT("ServerSetAIPipeline"));
    TestTrue(
        TEXT("Client Alt AI changes use a reliable server RPC"),
        ServerToggleFunction &&
            ServerToggleFunction->HasAllFunctionFlags(
                FUNC_Net | FUNC_NetServer | FUNC_NetReliable));
    const UFunction* ClientSyncFunction =
        ARedFactionBrowserPlayerController::StaticClass()->FindFunctionByName(
            TEXT("ClientSynchronizeAIPipeline"));
    TestTrue(
        TEXT("The server reliably synchronizes Alt AI to every owning client"),
        ClientSyncFunction &&
            ClientSyncFunction->HasAllFunctionFlags(
                FUNC_Net | FUNC_NetClient | FUNC_NetReliable));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAIPipelineSynchronizationRuntimeTest,
    "UnrealRed.AI.ActivationSynchronizationRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIPipelineSynchronizationRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
#if WITH_EDITOR
    struct FScopedSynchronizationWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        TArray<ARedFactionBrowserPlayerController*> Controllers;
        ~FScopedSynchronizationWorld()
        {
            // Captures reference arrays declared after this fixture and can
            // already be gone when its destructor runs. Retire them before
            // routing the real world/actor/subsystem EndPlay lifecycle.
            for (ARedFactionBrowserPlayerController* Controller : Controllers)
            {
                if (IsValid(Controller))
                {
                    Controller->AIPipelineRpcCapture = nullptr;
                }
            }
            if (World) { World->EndPlay(EEndPlayReason::Quit); }
            for (ARedFactionBrowserPlayerController* Controller : Controllers)
            {
                if (IsValid(Controller))
                {
                    if (UNetConnection* Connection = Controller->GetNetConnection())
                    {
                        Connection->OwningActor = nullptr;
                        Connection->PlayerController = nullptr;
                    }
                    Controller->Player = nullptr;
                    Controller->NetConnection = nullptr;
                    Controller->Destroy();
                }
            }
            if (GameInstance) { GameInstance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
        bool Initialize(const TCHAR* Prefix, ENetMode NetMode)
        {
            GameInstance = NewObject<UGameInstance>(GEngine);
            GameInstance->InitializeStandalone(FName(*FString::Printf(
                TEXT("%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
            World = GameInstance->GetWorld();
            if (!World) { return false; }
            World->WorldType = EWorldType::PIE;
            World->SetPlayInEditorInitialNetMode(NetMode);
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            return true;
        }
    } Server, Client;
    if (!TestTrue(TEXT("The authority fixture initializes"), Server.Initialize(TEXT("rf_ai_authority"), NM_DedicatedServer)))
    {
        return false;
    }
    TestEqual(TEXT("The authority fixture uses the dedicated-server branch"), Server.World->GetNetMode(), NM_DedicatedServer);
    URedFactionAIPipelineSubsystem* ServerSubsystem = Server.GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>();
    ServerSubsystem->SetAIPipeline(ERedFactionAIPipeline::Unreal);

    struct FCapturedAIMessage
    {
        ARedFactionBrowserPlayerController* Sender = nullptr;
        UNetConnection* Connection = nullptr;
        FName Function;
        ERedFactionAIPipeline Pipeline = ERedFactionAIPipeline::Original;
    };
    TArray<FCapturedAIMessage> ServerMessages;
    const auto SpawnServerController = [&]()
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.bDeferConstruction = true;
        ARedFactionBrowserPlayerController* Controller =
            Server.World->SpawnActor<ARedFactionBrowserPlayerController>(SpawnParameters);
        if (Controller)
        {
            Server.Controllers.Add(Controller);
            Controller->AIPipelineRpcCapture = [&, Controller](FName Function, ERedFactionAIPipeline Pipeline)
            {
                ServerMessages.Add({Controller, Controller->GetNetConnection(), Function, Pipeline});
            };
            UGameplayStatics::FinishSpawningActor(Controller, FTransform::Identity);
        }
        return Controller;
    };
    // The dummy world has no GameMode to dispatch NotifyBeginPlay, allowing
    // the early-login ordering to use the real SetPlayer and BeginPlay paths.
    ARedFactionBrowserPlayerController* EarlyController = SpawnServerController();
    if (!TestNotNull(TEXT("An early controller spawns"), EarlyController)) { return false; }
    TestFalse(TEXT("An early connection precedes actor BeginPlay"), EarlyController->HasActorBegunPlay());
    UChildConnection* EarlyConnection = NewObject<UChildConnection>(Server.GameInstance);
    EarlyController->SetPlayer(EarlyConnection);
    TestEqual(TEXT("SetPlayer establishes the early owning connection"), EarlyController->GetNetConnection(), static_cast<UNetConnection*>(EarlyConnection));
    TestEqual(TEXT("An early controller waits for initialized policy before sending"), ServerMessages.Num(), 0);
    Server.World->GetWorldSettings()->NotifyBeginPlay();
    TestTrue(TEXT("The authority world really enters play"), Server.World->HasBegunPlay());
    TestEqual(TEXT("BeginPlay sends one message to the already-assigned owner"), ServerMessages.Num(), 1);
    if (ServerMessages.Num() == 1)
    {
        TestTrue(TEXT("Early synchronization uses the generated client RPC and current server policy"),
            ServerMessages[0].Function == TEXT("ClientSynchronizeAIPipeline") &&
            ServerMessages[0].Connection == EarlyConnection &&
            ServerMessages[0].Pipeline == ERedFactionAIPipeline::Unreal);
    }

    ServerMessages.Reset();
    ARedFactionBrowserPlayerController* LateController = SpawnServerController();
    if (!TestNotNull(TEXT("A late-joining controller spawns"), LateController)) { return false; }
    TestTrue(TEXT("Login in a playing world dispatches BeginPlay before ownership"), LateController->HasActorBegunPlay());
    TestNull(TEXT("The late controller has no connection before SetPlayer"), LateController->GetNetConnection());
    TestEqual(TEXT("BeginPlay never emits an ownerless AI RPC"), ServerMessages.Num(), 0);
    UChildConnection* LateConnection = NewObject<UChildConnection>(Server.GameInstance);
    LateController->SetPlayer(LateConnection);
    TestEqual(TEXT("SetPlayer synchronizes a late joiner exactly once"), ServerMessages.Num(), 1);
    if (ServerMessages.Num() == 1)
    {
        TestTrue(TEXT("Late synchronization reaches the assigned connection with Alt AI"),
            ServerMessages[0].Sender == LateController &&
            ServerMessages[0].Connection == LateConnection &&
            ServerMessages[0].Function == TEXT("ClientSynchronizeAIPipeline") &&
            ServerMessages[0].Pipeline == ERedFactionAIPipeline::Unreal);
    }
    ServerSubsystem->SetAIPipeline(ERedFactionAIPipeline::Original);
    ServerMessages.Reset();
    UChildConnection* ReassignedConnection = NewObject<UChildConnection>(Server.GameInstance);
    LateController->SetPlayer(ReassignedConnection);
    TestEqual(TEXT("Ownership reassignment also synchronizes the current policy"), ServerMessages.Num(), 1);
    if (ServerMessages.Num() == 1)
    {
        TestTrue(TEXT("Reassignment uses the new connection and latest Original selection"),
            ServerMessages[0].Connection == ReassignedConnection &&
            ServerMessages[0].Pipeline == ERedFactionAIPipeline::Original);
    }
    // This stand-in connection has no driver or socket. Retire its obsolete
    // references explicitly, as a real connection/travel owner would.
    LateConnection->OwningActor = nullptr;
    LateConnection->PlayerController = nullptr;

    if (!TestTrue(TEXT("The client fixture initializes"), Client.Initialize(TEXT("rf_ai_local_players"), NM_Client)))
    {
        return false;
    }
    Client.World->GetWorldSettings()->NotifyBeginPlay();
    URedFactionAIPipelineSubsystem* ClientSubsystem = Client.GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>();
    ClientSubsystem->SetAIPipeline(ERedFactionAIPipeline::Original);
    TArray<FCapturedAIMessage> ClientMessages;
    for (int32 Index = 0; Index < 2; ++Index)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.bDeferConstruction = true;
        ARedFactionBrowserPlayerController* Controller =
            Client.World->SpawnActor<ARedFactionBrowserPlayerController>(SpawnParameters);
        if (!TestNotNull(TEXT("Each local client controller spawns"), Controller)) { return false; }
        Client.Controllers.Add(Controller);
        Controller->SetRole(ROLE_AutonomousProxy);
        Controller->AIPipelineRpcCapture = [&, Controller](FName Function, ERedFactionAIPipeline Pipeline)
        {
            ClientMessages.Add({Controller, Controller->GetNetConnection(), Function, Pipeline});
        };
        UGameplayStatics::FinishSpawningActor(Controller, FTransform::Identity);
        ULocalPlayer* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
        Client.GameInstance->AddLocalPlayer(LocalPlayer, FPlatformUserId::CreateFromInternalId(Index));
        Controller->SetPlayer(LocalPlayer);
        TestTrue(TEXT("The client fixture uses an actual local, non-authority controller"),
            Controller->IsLocalPlayerController() && !Controller->HasAuthority() &&
            Controller->AIPipelineChangedHandle.IsValid());
    }
    ClientMessages.Reset();
    Client.Controllers[0]->ClientSynchronizeAIPipeline_Implementation(ERedFactionAIPipeline::Unreal);
    TestEqual(TEXT("Authority synchronization updates the shared client selection"), ClientSubsystem->GetAIPipeline(), ERedFactionAIPipeline::Unreal);
    for (ARedFactionBrowserPlayerController* Controller : Client.Controllers)
    {
        TestEqual(TEXT("Every local controller adopts the authority's Alt AI selection"), Controller->GetAIPipeline(), ERedFactionAIPipeline::Unreal);
    }
    TestEqual(TEXT("No local controller echoes a server-originated subsystem broadcast"), ClientMessages.Num(), 0);
    TestFalse(TEXT("Authority provenance ends with the synchronous update"), ClientSubsystem->IsApplyingAuthoritativeAIPipeline());
    Client.Controllers[1]->ClientSynchronizeAIPipeline_Implementation(ERedFactionAIPipeline::Unreal);
    TestEqual(TEXT("A duplicate authority update also emits no request"), ClientMessages.Num(), 0);

    Client.Controllers[1]->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestTrue(TEXT("A later deliberate user selection still sends a reliable server request"), ClientMessages.Num() > 0);
    for (const FCapturedAIMessage& Message : ClientMessages)
    {
        TestTrue(TEXT("Local requests carry the requested Original policy through the generated RPC"),
            Message.Function == TEXT("ServerSetAIPipeline") && Message.Pipeline == ERedFactionAIPipeline::Original);
    }
    ClientMessages.Reset();
    Client.Controllers[0]->ClientSynchronizeAIPipeline_Implementation(static_cast<ERedFactionAIPipeline>(255));
    TestEqual(TEXT("Invalid authority values retain the Original fallback"), ClientSubsystem->GetAIPipeline(), ERedFactionAIPipeline::Original);
    TestEqual(TEXT("Invalid authority values do not echo through either local controller"), ClientMessages.Num(), 0);
#endif
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FUnrealGeoControllerPipelineIntegrationTest,
    "UnrealRed.UnrealGeo.Integration.ControllerGameplayLevelPipeline",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealGeoControllerPipelineIntegrationTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedControllerPipelineWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionImportedLevelActor* LevelActor = nullptr;
        ARedFactionBrowserPlayerController* Controller = nullptr;

        ~FScopedControllerPipelineWorld()
        {
            if (IsValid(Controller))
            {
                Controller->Destroy();
            }
            if (IsValid(LevelActor))
            {
                LevelActor->Destroy();
            }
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
            TEXT("rf_unrealgeo_controller_pipeline_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(
            TEXT("The pipeline-integration fixture has a game world"),
            Fixture.World))
    {
        return false;
    }
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();

    Fixture.LevelActor =
        Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Fixture.Controller =
        Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
    if (!TestNotNull(
            TEXT("The fixture spawns a gameplay level actor"),
            Fixture.LevelActor) ||
        !TestNotNull(
            TEXT("The fixture spawns a controller without a preview actor"),
            Fixture.Controller))
    {
        return false;
    }

    Fixture.LevelActor->bCreateCollision = false;
    Fixture.LevelActor->ImportedLevel.LogicalFileName =
        TEXT("synthetic_controller_pipeline.rfl");
    Fixture.LevelActor->ImportedLevelContentByteCount = 4096;
    Fixture.LevelActor->ImportedLevelContentHash = 0x554e524c47454f;
    Fixture.LevelActor->AppliedImportedLevelDescriptor =
        Fixture.LevelActor->BuildImportedLevelDescriptor(1);
    Fixture.LevelActor->ImportedLevelDescriptor =
        Fixture.LevelActor->AppliedImportedLevelDescriptor;
    Fixture.LevelActor->bImportedLevelReadyForNetworkGameplay = true;
    TestTrue(
        TEXT("The synthetic level satisfies the production gameplay-readiness contract"),
        Fixture.LevelActor->IsImportedLevelReadyForNetworkGameplay());
    const FProperty* PipelineProperty = FindFProperty<FProperty>(
        ARedFactionImportedLevelActor::StaticClass(),
        GET_MEMBER_NAME_CHECKED(
            ARedFactionImportedLevelActor,
            UnrealGeoDestructionPipeline));
    TestTrue(
        TEXT("The gameplay level replicates its future-operation pipeline"),
        PipelineProperty && PipelineProperty->HasAnyPropertyFlags(CPF_Net));
    TestEqual(
        TEXT("The gameplay level starts on the Unreal pipeline"),
        Fixture.LevelActor->GetUnrealGeoDestructionPipeline(),
        EUnrealGeoDestructionPipeline::Unreal);

    Fixture.Controller->SetExperience(ERedFactionExperience::Original);
    TestEqual(
        TEXT("Original Experience reaches a ready gameplay level without an ActivePreviewActor"),
        Fixture.LevelActor->GetUnrealGeoDestructionPipeline(),
        EUnrealGeoDestructionPipeline::Original);
    TestEqual(
        TEXT("The controller exposes Original Experience as the single selection"),
        Fixture.Controller->GetExperience(),
        ERedFactionExperience::Original);
    TestEqual(
        TEXT("Original Experience selects Original graphics"),
        Fixture.Controller->GetGraphicsPipeline(),
        ERedFactionGraphicsPipeline::Original);
    TestEqual(
        TEXT("Original Experience selects RF glass"),
        Fixture.Controller->GetGlassPipeline(),
        ERedFactionGlassPipeline::Original);
    TestEqual(
        TEXT("Original Experience selects RF asset destruction"),
        Fixture.Controller->GetAssetDestructionPipeline(),
        ERedFactionAssetDestructionPipeline::Original);
    TestEqual(
        TEXT("Original Experience retains bounded GeoMod semantics"),
        Fixture.Controller->GetUnrealGeoDestructionPipeline(),
        EUnrealGeoDestructionPipeline::Original);
    TestEqual(
        TEXT("Original Experience selects manual respawn"),
        Fixture.Controller->GetRespawnPipeline(),
        ERedFactionRespawnPipeline::Original);

    Fixture.Controller->SetExperience(ERedFactionExperience::Unreal);
    TestEqual(
        TEXT("Unreal Experience reaches the gameplay level"),
        Fixture.LevelActor->GetUnrealGeoDestructionPipeline(),
        EUnrealGeoDestructionPipeline::Unreal);
    TestEqual(
        TEXT("The controller exposes Unreal Experience as the single selection"),
        Fixture.Controller->GetExperience(),
        ERedFactionExperience::Unreal);
    TestEqual(
        TEXT("Unreal Experience selects Unreal graphics"),
        Fixture.Controller->GetGraphicsPipeline(),
        ERedFactionGraphicsPipeline::Unreal);
    TestEqual(
        TEXT("Unreal Experience selects Chaos glass"),
        Fixture.Controller->GetGlassPipeline(),
        ERedFactionGlassPipeline::Unreal);
    TestEqual(
        TEXT("Unreal Experience selects live-source asset fracture"),
        Fixture.Controller->GetAssetDestructionPipeline(),
        ERedFactionAssetDestructionPipeline::UnrealGeo);
    TestEqual(
        TEXT("Unreal Experience retains unbounded UnrealGeo semantics"),
        Fixture.Controller->GetUnrealGeoDestructionPipeline(),
        EUnrealGeoDestructionPipeline::Unreal);
    TestEqual(
        TEXT("Unreal Experience selects automatic respawn"),
        Fixture.Controller->GetRespawnPipeline(),
        ERedFactionRespawnPipeline::Unreal);

    Fixture.Controller->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);
    TestEqual(
        TEXT("The legacy graphics setter converges onto Original Experience"),
        Fixture.Controller->GetExperience(),
        ERedFactionExperience::Original);
    TestEqual(
        TEXT("The legacy setter also converges glass"),
        Fixture.Controller->GetGlassPipeline(),
        ERedFactionGlassPipeline::Original);
    TestEqual(
        TEXT("The legacy setter also converges asset destruction"),
        Fixture.Controller->GetAssetDestructionPipeline(),
        ERedFactionAssetDestructionPipeline::Original);
    TestEqual(
        TEXT("The legacy setter also converges GeoMod semantics"),
        Fixture.LevelActor->GetUnrealGeoDestructionPipeline(),
        EUnrealGeoDestructionPipeline::Original);
    TestEqual(
        TEXT("The legacy setter also converges respawn"),
        Fixture.Controller->GetRespawnPipeline(),
        ERedFactionRespawnPipeline::Original);
    return !HasAnyErrors();
}
#endif

ARedFactionBrowserPlayerController::ARedFactionBrowserPlayerController()
{
    bShowMouseCursor = true;
    bEnableClickEvents = true;
    bEnableMouseOverEvents = true;
}

void ARedFactionBrowserPlayerController::BeginPlay()
{
    Super::BeginPlay();

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipeline = GraphicsSubsystem->GetGraphicsPipeline();
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionBrowserPlayerController::HandleGraphicsPipelineChanged);
        }
        if (URedFactionAIPipelineSubsystem* AIPipelineSubsystem =
                GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>())
        {
            AIPipeline = AIPipelineSubsystem->GetAIPipeline();
            AIPipelineChangedHandle =
                AIPipelineSubsystem->OnAIPipelineChanged().AddUObject(
                    this,
                    &ARedFactionBrowserPlayerController::HandleAIPipelineChanged);
        }
        if (URedFactionGlassPipelineSubsystem* GlassPipelineSubsystem =
                GameInstance->GetSubsystem<URedFactionGlassPipelineSubsystem>())
        {
            GlassPipeline = GlassPipelineSubsystem->GetGlassPipeline();
            GlassPipelineChangedHandle =
                GlassPipelineSubsystem->OnGlassPipelineChanged().AddUObject(
                    this,
                    &ARedFactionBrowserPlayerController::HandleGlassPipelineChanged);
        }
        if (URedFactionAssetDestructionPipelineSubsystem* AssetSubsystem =
                GameInstance->GetSubsystem<
                    URedFactionAssetDestructionPipelineSubsystem>())
        {
            AssetDestructionPipeline =
                AssetSubsystem->GetAssetDestructionPipeline();
            AssetDestructionPipelineChangedHandle =
                AssetSubsystem->OnAssetDestructionPipelineChanged().AddUObject(
                    this,
                    &ARedFactionBrowserPlayerController::
                        HandleAssetDestructionPipelineChanged);
        }
    }

    Experience = ResolveExperienceFromGraphicsPipeline(GraphicsPipeline);
    if (HasAuthority())
    {
        // The server owns AI simulation. Apply the configured selection to any
        // already-present enemies and synchronize a newly joined remote owner.
        HandleAIPipelineChanged(AIPipeline);
    }

    SynchronizeMultiplayerPlayerState();

    if (!IsLocalPlayerController())
    {
        UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Skipping browser setup for non-local player controller: %s"), *GetNameSafe(this));
        return;
    }

    UE_LOG(LogRedFactionBrowser, Log, TEXT("Browser player controller BeginPlay on %s"), *GetNameSafe(this));
    SetExperience(Experience);
    EnsureBrowser();
    FRedFactionGameSettings::ApplySaved(*this);
    UpdateInputModeForMenus();

    if (URedFactionLocalMultiplayerSubsystem* LocalMultiplayer =
            ResolveLocalMultiplayerSubsystem(this);
        LocalMultiplayer && LocalMultiplayer->ConsumeReturnToMenuRequest())
    {
        const FString SoloLevel = LocalMultiplayer->ConsumePendingSoloLevel();
        FString MenuError;
        if (MainMenuWidget.IsValid() &&
            MainMenuWidget->InitializeMenuFromSelectedInstall(MenuError))
        {
            if (BrowserWidget.IsValid())
            {
                BrowserWidget->SetVisibility(EVisibility::Collapsed);
            }
            MainMenuWidget->SetVisibility(EVisibility::Visible);
            MainMenuWidget->ShowLocalMultiplayerReturnToMenu(LocalMultiplayer->GetLastError());
            UpdateInputModeForMenus();
            FocusRedFactionRuntimeWidget();
        }
        else
        {
            RestoreInstallBrowserAfterStartupFailure(MenuError);
        }
        if (!SoloLevel.IsEmpty())
        {
            GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, SoloLevel]()
            {
                BeginRedFactionLevel(SoloLevel);
            }));
        }
    }

    URedFactionInstallSubsystem* InstallSubsystem = GetGameInstance()
        ? GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (InstallSubsystem && InstallSubsystem->ConsumeStartupAutoLoad(
            FApp::IsUnattended() || GIsAutomationTesting, FCommandLine::Get()))
    {
        UE_LOG(LogRedFactionBrowser, Log, TEXT("Loading the saved Red Faction folder %s."),
            *InstallSubsystem->GetSavedInstallRoot());
        StartRedFactionRuntimeNextTick();
    }
#if !UE_BUILD_SHIPPING
    else if (FParse::Param(FCommandLine::Get(), TEXT("RFAutoStart")))
    {
        StartRedFactionRuntimeNextTick();
    }
#endif
}

void ARedFactionBrowserPlayerController::StartRedFactionRuntimeNextTick()
{
    TWeakObjectPtr<ARedFactionBrowserPlayerController> WeakThis(this);
    GetWorldTimerManager().SetTimerForNextTick([WeakThis]()
    {
        if (ARedFactionBrowserPlayerController* Controller = WeakThis.Get())
        {
            FString Error;
            if (!Controller->StartRedFactionRuntime(Error))
            {
                Controller->RestoreInstallBrowserAfterStartupFailure(Error);
            }
        }
    });
}

void ARedFactionBrowserPlayerController::SetPlayer(UPlayer* InPlayer)
{
    Super::SetPlayer(InPlayer);

    // Login finishes spawning a late-joining controller before SetPlayer gives
    // it a connection. BeginPlay alone cannot synchronize that remote owner.
    // Earlier assignments synchronize in BeginPlay; reassignment during play
    // (including seamless travel) must send the current game-instance policy.
    if (HasAuthority() && HasActorBegunPlay())
    {
        AIPipeline = URedFactionAIPipelineSubsystem::ResolveAIPipeline(this);
        SynchronizeAIPipelineToOwningClient();
    }
}

void ARedFactionBrowserPlayerController::OnRep_PlayerState()
{
    Super::OnRep_PlayerState();
    SynchronizeMultiplayerPlayerState();
    LastObservedMultiplayerSessionRevision = 0;
    NextMultiplayerReadyAcknowledgementTimeSeconds = 0.0;
}

void ARedFactionBrowserPlayerController::OnPossess(APawn* InPawn)
{
    LeaveSecurityMonitor();
    Super::OnPossess(InPawn);
    WeaponSelectorInputGateExpirationTimeSeconds = 0.0;
    SynchronizeRespawnLifecycleWithPawn(InPawn);
    ApplyPlayerDeveloperTogglesToPawn();
    if (IsLocalPlayerController())
    {
        UpdateInputModeForMenus();
    }
}

void ARedFactionBrowserPlayerController::AcknowledgePossession(APawn* P)
{
    Super::AcknowledgePossession(P);
    WeaponSelectorInputGateExpirationTimeSeconds = 0.0;
    SynchronizeRespawnLifecycleWithPawn(P);
    ApplyPlayerDeveloperTogglesToPawn();
    if (IsLocalPlayerController())
    {
        UpdateInputModeForMenus();
    }
}

void ARedFactionBrowserPlayerController::SynchronizeRespawnLifecycleWithPawn(
    APawn* InPawn)
{
    const ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(InPawn);
    if (!BrowserCharacter || BrowserCharacter->IsCombatDead())
    {
        return;
    }

    // Possession is the authoritative cross-channel convergence point. A
    // controller RPC may arrive while the client still owns the old corpse.
    bPlayerDeathObserved = false;
    bPlayerRespawnRequestPending = false;
    PlayerRespawnAllowedTimeSeconds = 0.0;
}

void ARedFactionBrowserPlayerController::SynchronizeMultiplayerPlayerState()
{
    ARedFactionMultiplayerPlayerState* RedFactionPlayerState =
        GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!RedFactionPlayerState)
    {
        return;
    }

    if (HasAuthority())
    {
        RedFactionPlayerState->EnsureSessionPlayerIdentity();
        if (RedFactionPlayerState->GetRedFactionTeam() == INDEX_NONE &&
            PlayerRespawnTeam != INDEX_NONE)
        {
            RedFactionPlayerState->SetRedFactionTeam(PlayerRespawnTeam);
        }
        if (const ARedFactionBrowserCharacter* BrowserCharacter =
                Cast<ARedFactionBrowserCharacter>(GetPawn()))
        {
            RedFactionPlayerState->SetSelectedMultiplayerCharacter(
                BrowserCharacter->RequestedCharacterIndex);
        }
    }
    PlayerRespawnTeam = RedFactionPlayerState->GetRedFactionTeam();
    PlayerSelectedCharacterIndex =
        RedFactionPlayerState->GetSelectedMultiplayerCharacter();
}

void ARedFactionBrowserPlayerController::TickMultiplayerLevelReadiness(
    const double CurrentTimeSeconds)
{
    UWorld* World = GetWorld();
    ARedFactionMultiplayerGameState* MultiplayerGameState = World
        ? World->GetGameState<ARedFactionMultiplayerGameState>()
        : nullptr;
    ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
        GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!World || !MultiplayerGameState || !MultiplayerPlayerState)
    {
        return;
    }

    const FRedFactionMultiplayerSessionSnapshot& SessionSnapshot =
        MultiplayerGameState->GetSessionSnapshot();
    if (LastObservedMultiplayerSessionRevision != SessionSnapshot.SessionRevision)
    {
        LastObservedMultiplayerSessionRevision = SessionSnapshot.SessionRevision;
        NextMultiplayerReadyAcknowledgementTimeSeconds = 0.0;
    }
    if (!SessionSnapshot.IsValid())
    {
        return;
    }

    ARedFactionImportedLevelActor* LevelActor =
        SessionSnapshot.ImportedLevelActor.Get();
    if (!IsValid(LevelActor) ||
        LevelActor->GetWorld() != World ||
        !LevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        LevelActor->GetImportedLevelGeneration() !=
            SessionSnapshot.LevelIdentity.Generation ||
        LevelActor->GetImportedLevelContentByteCount() !=
            SessionSnapshot.LevelIdentity.ContentByteCount ||
        LevelActor->GetImportedLevelContentHash() !=
            SessionSnapshot.LevelIdentity.ContentHash)
    {
        return;
    }

    if (!HasAuthority())
    {
        const EUnrealGeoDestructionPipeline ReplicatedPipeline =
            ResolveRecordedUnrealGeoDestructionPipeline(
                LevelActor->GetUnrealGeoDestructionPipeline());
        if (bUnrealGeoPipelineSelectionPendingServer &&
            ReplicatedPipeline == UnrealGeoDestructionPipeline)
        {
            bUnrealGeoPipelineSelectionPendingServer = false;
        }
        if (!bUnrealGeoPipelineSelectionPendingServer)
        {
            UnrealGeoDestructionPipeline = ReplicatedPipeline;
        }
    }
    if (MultiplayerPlayerState->IsReadyForSession(SessionSnapshot))
    {
        return;
    }

    if (HasAuthority())
    {
        MultiplayerGameState->TryAcknowledgePlayerLevelReady(
            MultiplayerPlayerState,
            LevelActor,
            SessionSnapshot.SessionRevision,
            SessionSnapshot.LevelIdentity.Generation,
            SessionSnapshot.LevelIdentity.ContentByteCount,
            SessionSnapshot.LevelIdentity.ContentHash);
        return;
    }

    if (CurrentTimeSeconds + KINDA_SMALL_NUMBER <
        NextMultiplayerReadyAcknowledgementTimeSeconds)
    {
        return;
    }
    NextMultiplayerReadyAcknowledgementTimeSeconds = CurrentTimeSeconds + 0.5;
    ServerAcknowledgeImportedLevelReady(
        LevelActor,
        SessionSnapshot.SessionRevision,
        SessionSnapshot.LevelIdentity.Generation,
        SessionSnapshot.LevelIdentity.ContentByteCount,
        SessionSnapshot.LevelIdentity.ContentHash,
        bUnrealGeoPipelineSelectionPendingServer
            ? UnrealGeoDestructionPipeline
            : EUnrealGeoDestructionPipeline::Unspecified);
}

void ARedFactionBrowserPlayerController::ServerAcknowledgeImportedLevelReady_Implementation(
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedSessionRevision,
    const int64 RequestedLevelGeneration,
    const int64 RequestedContentByteCount,
    const int64 RequestedContentHash,
    const EUnrealGeoDestructionPipeline RequestedUnrealGeoPipeline)
{
    UWorld* World = GetWorld();
    ARedFactionMultiplayerGameState* MultiplayerGameState = World
        ? World->GetGameState<ARedFactionMultiplayerGameState>()
        : nullptr;
    ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
        GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!HasAuthority() ||
        !MultiplayerGameState ||
        !MultiplayerPlayerState ||
        (RequestedUnrealGeoPipeline !=
                EUnrealGeoDestructionPipeline::Unspecified &&
            RequestedUnrealGeoPipeline !=
                EUnrealGeoDestructionPipeline::Original &&
            RequestedUnrealGeoPipeline !=
                EUnrealGeoDestructionPipeline::Unreal) ||
        !MultiplayerGameState->TryAcknowledgePlayerLevelReady(
            MultiplayerPlayerState,
            RequestedLevelActor,
            RequestedSessionRevision,
            RequestedLevelGeneration,
            RequestedContentByteCount,
            RequestedContentHash))
    {
        return;
    }

    // The direct pipeline RPC requires readiness. Carry the same explicit
    // selection through the acknowledgement so a pre-ready dev-menu change
    // cannot be silently lost at the server gate.
    if (RequestedUnrealGeoPipeline !=
        EUnrealGeoDestructionPipeline::Unspecified)
    {
        UnrealGeoDestructionPipeline = RequestedUnrealGeoPipeline;
        RequestedLevelActor->SetUnrealGeoDestructionPipeline(
            RequestedUnrealGeoPipeline);
    }
    UE_LOG(
        LogRedFactionBrowser,
        Verbose,
        TEXT("Accepted imported-level readiness player=%s session=%lld generation=%lld unrealgeo=%s."),
        *MultiplayerPlayerState->GetSessionPlayerIdentity(),
        static_cast<long long>(RequestedSessionRevision),
        static_cast<long long>(RequestedLevelGeneration),
        RequestedUnrealGeoPipeline ==
                EUnrealGeoDestructionPipeline::Unspecified
            ? TEXT("server-current")
            : DescribeUnrealGeoDestructionPipeline(
                RequestedUnrealGeoPipeline));
}

bool ARedFactionBrowserPlayerController::IsMultiplayerLevelConnectionReady(
    const ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration) const
{
    const UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_Standalone)
    {
        return true;
    }

    const ARedFactionMultiplayerGameState* MultiplayerGameState =
        World->GetGameState<ARedFactionMultiplayerGameState>();
    const ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
        GetPlayerState<ARedFactionMultiplayerPlayerState>();
    return MultiplayerGameState &&
        MultiplayerPlayerState &&
        MultiplayerGameState->CanPlayerMutateImportedLevel(
            MultiplayerPlayerState,
            RequestedLevelActor,
            RequestedLevelGeneration);
}

int32 ARedFactionBrowserPlayerController::ResolvePlayerRespawnTeam() const
{
    if (const ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
            GetPlayerState<ARedFactionMultiplayerPlayerState>())
    {
        return MultiplayerPlayerState->GetRedFactionTeam();
    }
    return PlayerRespawnTeam;
}

void ARedFactionBrowserPlayerController::AdvanceMultiplayerLifeSequence()
{
    if (ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
            GetPlayerState<ARedFactionMultiplayerPlayerState>())
    {
        MultiplayerPlayerState->AdvanceLifeSequence();
    }
}

void ARedFactionBrowserPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    CloseBomb();
    bMovieRuntimeEnded = true;
    ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    if (AIPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionAIPipelineSubsystem* AIPipelineSubsystem =
                    GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>())
            {
                AIPipelineSubsystem->OnAIPipelineChanged().Remove(
                    AIPipelineChangedHandle);
            }
        }
        AIPipelineChangedHandle.Reset();
    }

    if (AssetDestructionPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionAssetDestructionPipelineSubsystem* AssetSubsystem =
                    GameInstance->GetSubsystem<
                        URedFactionAssetDestructionPipelineSubsystem>())
            {
                AssetSubsystem->OnAssetDestructionPipelineChanged().Remove(
                    AssetDestructionPipelineChangedHandle);
            }
        }
        AssetDestructionPipelineChangedHandle.Reset();
    }

    if (GlassPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGlassPipelineSubsystem* GlassPipelineSubsystem =
                    GameInstance->GetSubsystem<URedFactionGlassPipelineSubsystem>())
            {
                GlassPipelineSubsystem->OnGlassPipelineChanged().Remove(
                    GlassPipelineChangedHandle);
            }
        }
        GlassPipelineChangedHandle.Reset();
    }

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

    ReleaseAllHeldWeaponFire();
    if (HasAuthority())
    {
        ApplyOwnedRemoteChargeCommand(GetWorld(), GetPawn(), false);
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(StartupTransitionTimerHandle);
        World->GetTimerManager().ClearTimer(MovieDecodePollTimerHandle);
    }
    CancelBinkOneDecode();
    CloseMovieMediaPlayer();
    ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    if (MainMenuWidget.IsValid())
    {
        MainMenuWidget->StopMainMenuMusic();
    }

    ClearPreviewActor();
    ClearRetainedPlayerCorpse();

    if (BrowserOverlayWidget.IsValid() && GEngine && GEngine->GameViewport)
    {
        GEngine->GameViewport->RemoveViewportWidgetContent(BrowserOverlayWidget.ToSharedRef());
    }

    BrowserWidget.Reset();
    MainMenuWidget.Reset();
    BrowserOverlayWidget.Reset();
    DevMenuWidget.Reset();

    Super::EndPlay(EndPlayReason);
}

void ARedFactionBrowserPlayerController::Tick(const float DeltaTime)
{
    const TWeakObjectPtr<ARedFactionBrowserPlayerController> TickSelf = this;
    if (bPlayerCorpseRetirementActive || bPlayerCorpseCleanupActive || IsActorBeingDestroyed()) return;
    Super::Tick(DeltaTime);
    if (!TickSelf.IsValid() || IsActorBeingDestroyed()) return;
    TickPendingImportedAIStartup();
    if (!TickSelf.IsValid() || IsActorBeingDestroyed()) return;
    if (ARedFactionImportedLevelActor* FillLevel = PendingMultiplayerFillLevel.Get();
        FillLevel && !FillLevel->IsImportedCollisionCookPending())
    {
        SpawnEnemyCharactersForLevel(FillLevel);
        if (!TickSelf.IsValid() || IsActorBeingDestroyed()) return;
    }
    UpdateLevelSpawnHold();
    FPlayerCorpseControllerContext CorpseTickContext;
    const bool bOwnCorpseTick = HasAuthority() && !PendingPlayerDeathBodies.IsEmpty();
    if (bOwnCorpseTick && !CorpseTickContext.Capture(this)) return;
    // UE's remote autonomous controller path skips PlayerTick on authority.
    // Actor Tick still runs, including after fresh possession has changed.
    TickPendingPlayerDeathBodies();
    if (!TickSelf.IsValid() || IsActorBeingDestroyed() ||
        (bOwnCorpseTick && !CorpseTickContext.Current())) return;

    if (!IsLocalPlayerController())
    {
        // Remote player controllers do not process local input on the server,
        // but their authored burst and rocket-lock timelines must remain
        // server-owned. Otherwise client RPC cadence becomes the simulation.
        const UWorld* World = GetWorld();
        ARedFactionImportedLevelActor* LevelActor = ResolveGameplayImportedLevelActor();
        if (HasAuthority())
        {
            if (World && LevelActor && LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel)
            {
                TickPreviewEnemyRespawns(World->GetTimeSeconds(), LevelActor);
            }

            ARedFactionBrowserCharacter* BrowserCharacter =
                Cast<ARedFactionBrowserCharacter>(GetPawn());
            if (!BrowserCharacter || !World || BrowserCharacter->IsCombatDead())
            {
                CancelActiveWeaponBurst();
                ResetAuthoritativeWeaponAltLockState();
            }
            else
            {
                const double CurrentTimeSeconds = World->GetTimeSeconds();
                TickAuthoritativeWeaponAltLock(CurrentTimeSeconds, BrowserCharacter);
                TickActiveWeaponBurst(CurrentTimeSeconds, BrowserCharacter);
            }
        }
        return;
    }
}

void ARedFactionBrowserPlayerController::PlayerTick(const float DeltaTime)
{
    Super::PlayerTick(DeltaTime);
    TickSecurityMonitorView();

    if (IsLocalPlayerController())
    {
        if (const UWorld* ReadinessWorld = GetWorld())
        {
            TickMultiplayerLevelReadiness(ReadinessWorld->GetTimeSeconds());
            UpdateLocalMultiplayerMatchPresentation();
            TryEnterLocalMultiplayerGameplay();
            TickMatchAnnouncer();
        }
    }

    if (!IsLocalPlayerController()) { return; }
    TickPadVibration(DeltaTime);

    if (PendingImportedAIStartup)
    {
        ReleaseAllHeldWeaponFire();
        return;
    }

    if (ProcessImportedLevelTransitionRequest())
    {
        return;
    }
    TickCampaign(DeltaTime);

    if (IsAnyMenuVisible())
    {
        ReleaseAllHeldWeaponFire();
        return;
    }

    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    const UWorld* World = GetWorld();
    if (!BrowserCharacter || !World)
    {
        return;
    }

    const double CurrentTimeSeconds = World->GetTimeSeconds();
    if (ARedFactionImportedLevelActor* LevelActor = ResolveGameplayImportedLevelActor(); LevelActor)
    {
        TickPreviewEnemyRespawns(CurrentTimeSeconds, LevelActor);
    }
    if (BrowserCharacter->IsCombatDead())
    {
        ReleaseAllHeldWeaponFire();
        if (!bPlayerDeathObserved)
        {
            bPlayerDeathObserved = true;
            bPlayerRespawnRequestPending = false;
            if (HasAuthority())
            {
                // remote_charge_discard (0x00437AD0) removes an owner's live
                // charges without exploding them when that owner is torn down.
                ApplyOwnedRemoteChargeCommand(GetWorld(), BrowserCharacter, false);
            }
            PlayerRespawnAllowedTimeSeconds = BrowserCharacter->GetCombatDeathTimeSeconds() >= 0.0
                ? BrowserCharacter->GetCombatDeathTimeSeconds() + 1.0
                : CurrentTimeSeconds + 1.0;
        }

        const ARedFactionImportedLevelActor* LevelActor =
            ResolveGameplayImportedLevelActor();
        if (LevelActor &&
            !bPlayerRespawnRequestPending &&
            ShouldAutomaticallyRequestPlayerRespawn(
                RespawnPipeline,
                LevelActor->bForcePlayerRespawn))
        {
            TryRequestPlayerRespawn(LevelActor->bForcePlayerRespawn);
        }
        return;
    }

    bPlayerDeathObserved = false;
    bPlayerRespawnRequestPending = false;
    PlayerRespawnAllowedTimeSeconds = 0.0;
    TickWeaponAltLock(CurrentTimeSeconds, BrowserCharacter);
    if (ResolveWeaponFireExecutionRole(HasAuthority()) ==
        ERedFactionWeaponFireExecutionRole::AuthoritySimulation)
    {
        TickActiveWeaponBurst(CurrentTimeSeconds, BrowserCharacter);
    }
    else
    {
        TickPredictedWeaponBurst(CurrentTimeSeconds, BrowserCharacter);
    }
    auto ContinueHeldFire = [this, BrowserCharacter, CurrentTimeSeconds](
        const bool bAltFire,
        const bool bHeld,
        bool& bPendingInitialAttempt,
        double& NextAttemptTimeSeconds)
    {
        if (!bHeld || CurrentTimeSeconds + KINDA_SMALL_NUMBER < NextAttemptTimeSeconds)
        {
            return;
        }

        if (bPendingInitialAttempt)
        {
            bPendingInitialAttempt = false;
            DispatchWeaponFire(bAltFire);
            ScheduleNextHeldFireAttempt(bAltFire, BrowserCharacter);
            return;
        }

        FRedFactionWeaponRuntimeProfile RuntimeProfile;
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(bAltFire, RuntimeProfile);
        if (!ShouldRepeatHeldWeaponFire(RuntimeProfile, bAltFire))
        {
            return;
        }

        DispatchWeaponFire(bAltFire);
        ScheduleNextHeldFireAttempt(bAltFire, BrowserCharacter);
    };

    // RF.exe's player weapon path receives held input every update and blocks
    // only semi_automatic weapons unless the input is a fresh press.
    ContinueHeldFire(
        true,
        bAltFireHeld,
        bAltFirePendingInitialAttempt,
        NextHeldAltFireAttemptTimeSeconds);
    ContinueHeldFire(
        false,
        bPrimaryFireHeld,
        bPrimaryFirePendingInitialAttempt,
        NextHeldPrimaryFireAttemptTimeSeconds);
}

void ARedFactionBrowserPlayerController::GatherTargetRespawnCharacters(
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>>& OutCharacters) const
{
    OutCharacters.Reset();
    TSet<ARedFactionBrowserCharacter*> UniqueCharacters;

    auto AddCandidate = [&](ARedFactionBrowserCharacter* Candidate)
    {
        if (!IsTargetRespawnCharacter(Candidate) || UniqueCharacters.Contains(Candidate))
        {
            return;
        }

        UniqueCharacters.Add(Candidate);
        OutCharacters.Add(Candidate);
    };

    for (const TWeakObjectPtr<ARedFactionBrowserCharacter>& SpawnedEnemyCharacter : SpawnedEnemyCharacters)
    {
        AddCandidate(SpawnedEnemyCharacter.Get());
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    for (TActorIterator<ARedFactionBrowserCharacter> CharacterIterator(World); CharacterIterator; ++CharacterIterator)
    {
        AddCandidate(*CharacterIterator);
    }
}

bool ARedFactionBrowserPlayerController::IsTargetRespawnCharacter(
    const ARedFactionBrowserCharacter* Character) const
{
    if (!IsValid(Character) || Character->IsPlayerControlled() || Character->GetPlayerState() != nullptr)
    {
        return false;
    }

    return Character->CharacterMetadata.bPreviewEnemy || Character->Tags.Contains(TEXT("RedFactionEnemy"));
}

void ARedFactionBrowserPlayerController::TickPreviewEnemyRespawns(
    const double CurrentTimeSeconds, ARedFactionImportedLevelActor* LevelActor)
{
    if (!IsValid(LevelActor)) return;
    if (!LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel)
    {
        TickStandaloneEnemyCorpseHandoffs(LevelActor);
        return;
    }
    TickPreviewEnemyCorpseHandoffs(CurrentTimeSeconds,LevelActor,true);
}

void ARedFactionBrowserPlayerController::TickStandaloneEnemyCorpseHandoffs(
    ARedFactionImportedLevelActor* LevelActor)
{
    TickPreviewEnemyCorpseHandoffs(0.0,LevelActor,false);
}

void ARedFactionBrowserPlayerController::TickPreviewEnemyCorpseHandoffs(
    const double CurrentTimeSeconds, ARedFactionImportedLevelActor* LevelActor,
    const bool bRespawnAfterHandoff)
{
    const TWeakObjectPtr<ARedFactionBrowserPlayerController> Self=this;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> Level=LevelActor;
    if (!Self.IsValid() || !HasAuthority() || IsActorBeingDestroyed() || bMovieRuntimeEnded ||
        bPlayerCorpseRetirementActive || bPlayerCorpseCleanupActive || !Level.IsValid()) return;
    const uint64 Revision=AuthoredSpawnRevision;
    const int64 Generation=LevelActor->GetImportedLevelGeneration();
    const uint64 Publication=LevelActor->GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform Frame=LevelActor->GetActorTransform();
    if (LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel!=bRespawnAfterHandoff) return;
    if (++PlayerCorpseCleanupSequence==0) ++PlayerCorpseCleanupSequence;
    const uint64 Sequence=PlayerCorpseCleanupSequence;
    bPlayerCorpseRetirementActive=true;
    ON_SCOPE_EXIT
    {
        if (Self.IsValid() && PlayerCorpseCleanupSequence==Sequence) bPlayerCorpseRetirementActive=false;
    };
    FPlayerCorpseControllerContext Context;
    if (!Context.Capture(this)) return;
    const auto PureCurrent=[&]()
    {
        return Self.IsValid() && !IsActorBeingDestroyed() && !bMovieRuntimeEnded &&
            HasAuthority() && bPlayerCorpseRetirementActive && !bPlayerCorpseCleanupActive &&
            PlayerCorpseCleanupSequence==Sequence && AuthoredSpawnRevision==Revision &&
            Context.PureCurrent() && Level.IsValid() && !LevelActor->IsActorBeingDestroyed() &&
            LevelActor->GetImportedLevelGeneration()==Generation &&
            LevelActor->GetImportedRuntimeGeometryPublicationEpoch()==Publication &&
            LevelActor->GetActorTransform().Equals(Frame,0.0) &&
            LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel==bRespawnAfterHandoff;
    };
    const auto Current=[&]()
    {
        return PureCurrent() && Context.Current() && Level.IsValid() &&
            LevelActor->GetWorld()==Context.World.Get() && PureCurrent();
    };
    if (!Current()) return;
    const auto FindEntry=[&](const uint64 Token)->FPendingPreviewEnemyRespawn*
    {
        for (auto& Entry : PendingPreviewEnemyRespawns)
            if (Entry.EntryToken==Token) return &Entry;
        return nullptr;
    };
    const auto RemoveEntry=[&](const uint64 Token)
    {
        PendingPreviewEnemyRespawns.RemoveAllSwap([&](const auto& Entry){return Entry.EntryToken==Token;});
    };
    const auto Abandon=[&](const uint64 Token)
    {
        if (auto* Entry=FindEntry(Token)) Entry->bAbandonedClaim=true;
    };
    const auto PureSource=[&](const FPendingPreviewEnemyRespawn& Entry)
    {
        const auto* Body=Entry.EnemyCharacter.Get();
        return PureCurrent() && Entry.EnemyCharacter.IsValid() && !Body->IsActorBeingDestroyed() &&
            Body!=GetPawn() && !Body->IsA<ARedFactionCorpseActor>() && !Body->IsMultiplayerCorpse() &&
            Body->GetPlayerState()==nullptr && Body->IsCombatDead() &&
            Body->GetCombatDeathTimeSeconds()==Entry.SourceDeathTime &&
            Body->GetOriginalAISourceEntityUid()==Entry.SourceUid &&
            Body->GetCorpsePresentationOperationSerial()==Entry.SourceOperation &&
            Body->GetOwner()==Entry.SourceOwnerRaw &&
            (!Entry.SourceOwnerRaw || Entry.SourceOwner.IsValid()) &&
            (!Entry.SourceOwnerRaw || Entry.SourceOwnerRaw==this || Entry.SourceOwnerRaw==LevelActor) &&
            Body->GetController()==Entry.SourceControllerRaw &&
            (!Entry.SourceControllerRaw || Entry.SourceController.IsValid()) &&
            Entry.SourceLevel==Level && Entry.SourceGeneration==Generation;
    };
    const auto SourceCurrent=[&](const FPendingPreviewEnemyRespawn& Entry)
    {
        if (!PureSource(Entry)) return false;
        auto* Body=Entry.EnemyCharacter.Get();
        UWorld* BodyWorld=Body->GetWorld();
        if (!PureSource(Entry)) return false;
        ARedFactionImportedLevelActor* BodyLevel=Body->GetDecodedBurnLevelActor();
        return Current() && PureSource(Entry) && BodyWorld==Context.World.Get() && BodyLevel==LevelActor;
    };
    // A stale/dead-life claim is never rebound to an arbitrary new operation.
    // Quarantine interrupted/adopted claims until an observed live/new death.
    const auto Existing=PendingPreviewEnemyRespawns;
    for (const auto& Entry : Existing)
    {
        if (!Current()) return;
        if (!Entry.EnemyCharacter.IsValid() || !Entry.EntryToken)
        { RemoveEntry(Entry.EntryToken); continue; }
        const auto* Body=Entry.EnemyCharacter.Get();
        if (!Body->IsCombatDead() || Body->GetCombatDeathTimeSeconds()!=Entry.SourceDeathTime)
        { RemoveEntry(Entry.EntryToken); continue; }
        if (!PureSource(Entry)) Abandon(Entry.EntryToken);
    }
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> Targets;
    if (bRespawnAfterHandoff) GatherTargetRespawnCharacters(Targets);
    else Targets=SpawnedEnemyCharacters;
    if (!Current()) return;
    for (const auto& Target : Targets)
    {
        if (!Current()) return;
        if (!Target.IsValid())
        {
            if (!bRespawnAfterHandoff)
                SpawnedEnemyCharacters.RemoveAllSwap([&](const auto& Item){return Item==Target;});
            continue;
        }
        auto* Body=Target.Get();
        if (!IsTargetRespawnCharacter(Body) || !Body->IsCombatDead() ||
            Body->IsMultiplayerCorpse() || Body->IsA<ARedFactionCorpseActor>()) continue;
        bool Found=false;
        for (const auto& Entry : PendingPreviewEnemyRespawns)
            if (Entry.EnemyCharacter==Target) {Found=true;break;}
        if (Found) continue;
        FPendingPreviewEnemyRespawn Entry;
        Entry.EnemyCharacter=Target;
        if (NextPreviewEnemyRespawnEntryToken==~uint64(0)) continue;
        Entry.EntryToken=++NextPreviewEnemyRespawnEntryToken;
        Entry.SourceOperation=Body->GetCorpsePresentationOperationSerial();
        Entry.SourceUid=Body->GetOriginalAISourceEntityUid();
        Entry.SourceDeathTime=Body->GetCombatDeathTimeSeconds();
        Entry.SourceLevel=Level; Entry.SourceGeneration=Generation;
        Entry.SourceOwnerRaw=Body->GetOwner(); Entry.SourceOwner=Entry.SourceOwnerRaw;
        Entry.SourceControllerRaw=Body->GetController(); Entry.SourceController=Entry.SourceControllerRaw;
        Entry.RespawnTimeSeconds=Entry.SourceDeathTime>=0.0
            ? Entry.SourceDeathTime+PreviewEnemyRespawnDelaySeconds
            : CurrentTimeSeconds+PreviewEnemyRespawnDelaySeconds;
        if (!PureSource(Entry)) continue;
        PendingPreviewEnemyRespawns.Add(Entry);
        if (!SourceCurrent(Entry))
        {
            if (!Current()) return;
            Abandon(Entry.EntryToken);
        }
    }
    const auto Pending=PendingPreviewEnemyRespawns;
    for (auto Entry : Pending)
    {
        if (!Current()) return;
        if (!FindEntry(Entry.EntryToken) || Entry.bAbandonedClaim) continue;
        if (!SourceCurrent(Entry))
        {
            if (!Current()) return;
            Abandon(Entry.EntryToken); continue;
        }
        auto* Body=Entry.EnemyCharacter.Get();
        if (!Body->IsDeathPresentationFinalized()) continue;
        if (!Entry.bCorpseHandoffComplete)
        {
            bool Interrupted=false;
            auto* Corpse=Body->SpawnDedicatedMultiplayerCorpse(&Interrupted);
            const TWeakObjectPtr<ARedFactionBrowserCharacter> CorpseOwner=Corpse;
            const uint64 CorpseOperation=CorpseOwner.IsValid()?Corpse->GetCorpsePresentationOperationSerial():0;
            const uint64 CompletedOperation=Entry.EnemyCharacter.IsValid()?Body->GetCorpsePresentationOperationSerial():0;
            if (!Current()) return;
            if (Interrupted || !Entry.EnemyCharacter.IsValid())
            { Abandon(Entry.EntryToken); continue; }
            // Capture the endpoint's completed increment before any further
            // callback; a later reset cannot be adopted as this handoff.
            Entry.SourceOperation=CompletedOperation;
            if (!SourceCurrent(Entry))
            { if (!Current()) return; Abandon(Entry.EntryToken); continue; }
            if (auto* Stored=FindEntry(Entry.EntryToken)) Stored->SourceOperation=Entry.SourceOperation;
            else continue;
            if (!Corpse) continue; // clean allocation failure never reuses the source
            if (!CorpseOwner.IsValid()) {Abandon(Entry.EntryToken);continue;}
            const auto PureCorpse=[&]()
            {
                return PureSource(Entry) && CorpseOwner.IsValid() && Corpse!=Body &&
                    !Corpse->IsActorBeingDestroyed() && !Corpse->GetOwner() && !Corpse->GetController() &&
                    Corpse->IsMultiplayerCorpse() && Body->GetRetainedDeathCorpseActor()==Corpse &&
                    Corpse->GetCorpsePresentationOperationSerial()==CorpseOperation;
            };
            if (!PureCorpse() || Corpse->GetWorld()!=Context.World.Get() || !Current() || !PureCorpse())
            { if (!Current()) return; Abandon(Entry.EntryToken); continue; }
            const bool Finalized=Body->FinalizeDeathPresentationForRespawn();
            const uint64 FinalizedOperation=Entry.EnemyCharacter.IsValid()?Body->GetCorpsePresentationOperationSerial():0;
            if (!Current()) return;
            if (!Finalized || !Entry.EnemyCharacter.IsValid())
            { Abandon(Entry.EntryToken); continue; }
            Entry.SourceOperation=FinalizedOperation;
            if (!SourceCurrent(Entry) || !PureCorpse() || Corpse->GetWorld()!=Context.World.Get() ||
                !Current() || !PureCorpse())
            { if (!Current()) return; Abandon(Entry.EntryToken); continue; }
            auto* Stored=FindEntry(Entry.EntryToken);
            if (!Stored) continue;
            Stored->SourceOperation=Entry.SourceOperation;
            Stored->bCorpseHandoffComplete=true;
            Entry.bCorpseHandoffComplete=true;
            RetainedPlayerCorpses.AddUnique(CorpseOwner);
        }
        if (bRespawnAfterHandoff)
        {
            if (CurrentTimeSeconds+KINDA_SMALL_NUMBER<Entry.RespawnTimeSeconds || !SourceCurrent(Entry)) continue;
            const bool Respawned=RespawnPreviewEnemy(Body,LevelActor);
            if (!Current()) return;
            if (Respawned) RemoveEntry(Entry.EntryToken);
            else if (!PureSource(Entry)) Abandon(Entry.EntryToken);
            // RespawnPreviewEnemy is the existing host reuse adapter. Its
            // internal resource/constructor lease remains a separate gap; no
            // further raw body access or fallback follows its completed call.
        }
        else
        {
            if (!SourceCurrent(Entry)) continue;
            SpawnedEnemyCharacters.RemoveAllSwap([&](const auto& Item){return Item==Entry.EnemyCharacter;});
            RemoveEntry(Entry.EntryToken);
            if (!Body->Destroy())
            {
                if (!Current()) return;
                if (PureSource(Entry))
                { SpawnedEnemyCharacters.AddUnique(Entry.EnemyCharacter); PendingPreviewEnemyRespawns.Add(Entry); }
            }
            if (!Current()) return;
        }
    }
}

void ARedFactionBrowserPlayerController::RemovePreviewEnemyRespawnSchedule(
    const ARedFactionBrowserCharacter* EnemyCharacter)
{
    if (!EnemyCharacter)
    {
        return;
    }

    for (int32 Index = PendingPreviewEnemyRespawns.Num() - 1; Index >= 0; --Index)
    {
        if (PendingPreviewEnemyRespawns[Index].EnemyCharacter.Get() == EnemyCharacter)
        {
            PendingPreviewEnemyRespawns.RemoveAtSwap(Index);
        }
    }
}

bool ARedFactionBrowserPlayerController::RespawnPreviewEnemy(
    ARedFactionBrowserCharacter* EnemyCharacter,
    ARedFactionImportedLevelActor* LevelActor)
{
    if (!EnemyCharacter || !LevelActor)
    {
        return false;
    }
    if (!EnemyCharacter->IsCombatDead() ||
        !EnemyCharacter->IsDeathPresentationFinalized())
    {
        return false;
    }

    const FRedFactionLevelGeometry& ImportedLevel = LevelActor->ImportedLevel;
    int32 PreferredRespawnIndex =
        !EnemyCharacter->PlaysLikeMatchBot() && ImportedLevel.RespawnPoints.IsValidIndex(EnemyCharacter->RequestedCharacterIndex)
            ? EnemyCharacter->RequestedCharacterIndex
            : FindPreferredLevelRespawnIndex(LevelActor);
    TOptional<FVector> FreeFoot;
    if (EnemyCharacter->PlaysLikeMatchBot())
    {
        // Anywhere in the level, away from everybody, and never inside a body.
        TArray<TPair<float, int32>> Order;
        for (int32 Index = 0; Index < ImportedLevel.RespawnPoints.Num(); ++Index)
        {
            const FVector& Position = ImportedLevel.RespawnPoints[Index].Position;
            if (Position.ContainsNaN()) continue;
            bool bCrowded = false;
            for (TActorIterator<ARedFactionBrowserCharacter> It(GetWorld()); It && !bCrowded; ++It)
                bCrowded = *It != EnemyCharacter && !It->IsCombatDead() && !It->IsMultiplayerCorpse() &&
                    FVector::DistSquared(It->GetActorLocation(), Position) < FMath::Square(1000.0);
            Order.Emplace(FMath::FRand() + (bCrowded ? 1.0f : 0.0f), Index);
        }
        Order.Sort([](const auto& Left, const auto& Right) { return Left.Key < Right.Key; });
        TArray<FVector> Anchors;
        for (const auto& Entry : Order) Anchors.Add(ImportedLevel.RespawnPoints[Entry.Value].Position);
        const auto Slots = RedFactionMultiplayerSpawnSlots::Find(GetWorld(), Anchors, 1, EnemyCharacter);
        if (!Slots.IsEmpty())
        {
            PreferredRespawnIndex = Order[Slots[0].Anchor].Value;
            FreeFoot = Slots[0].Foot;
        }
    }
    if (!ImportedLevel.RespawnPoints.IsValidIndex(PreferredRespawnIndex))
    {
        UE_LOG(
            LogRedFactionBrowser,
            Verbose,
            TEXT("Unable to respawn preview enemy %s because no compatible respawn point exists."),
            *GetNameSafe(EnemyCharacter));
        return false;
    }

    const FRedFactionRespawnPoint& RespawnPoint = ImportedLevel.RespawnPoints[PreferredRespawnIndex];
    if (RespawnPoint.Position.ContainsNaN())
    {
        UE_LOG(
            LogRedFactionBrowser,
            Warning,
            TEXT("Unable to respawn preview enemy %s because respawn point %d has an invalid transform."),
            *GetNameSafe(EnemyCharacter),
            PreferredRespawnIndex);
        return false;
    }

    const FRotator SpawnRotation(0.0f, RespawnPoint.Orientation.Rotation.Yaw, 0.0f);
    const FRotator PawnRotation(0.0f, SpawnRotation.Yaw, 0.0f);
    EnemyCharacter->FinalizeDeathPresentationForRespawn();
    FString RespawnResetError;
    if (!EnemyCharacter->ResetForMultiplayerRespawn(RespawnResetError))
    {
        UE_LOG(
            LogRedFactionBrowser,
            Warning,
            TEXT("Unable to reset preview enemy %s before respawn: %s"),
            *GetNameSafe(EnemyCharacter),
            *RespawnResetError);
        return false;
    }

    const float VerticalOffset = EnemyCharacter->GetSimpleCollisionHalfHeight() + 8.0f;
    const FVector FinalLocation = FreeFoot.Get(RespawnPoint.Position) + FVector(0.0f, 0.0f, VerticalOffset);
    EnemyCharacter->SetActorLocationAndRotation(
        FinalLocation,
        PawnRotation,
        false,
        nullptr,
        ETeleportType::TeleportPhysics);
    EnemyCharacter->SetDecodedWeaponDamageDisabled(bDevDisablePlayerDamage);
    EnemyCharacter->SetMultiplayerRules(LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel);
    EnemyCharacter->SetMultiplayerFallDamageEnabled(LevelActor->bFallDamage);
    EnemyCharacter->RefreshRedFactionVisual();
    EnemyCharacter->ConfigureAsPreviewEnemy(EnemyCharacter->PlaysLikeMatchBot()
        ? URedFactionAIPipelineSubsystem::ResolveMatchBotAIPipeline(this) : AIPipeline);
    EnemyCharacter->ConfigurePreviewEnemyExploration(ImportedLevel, PreferredRespawnIndex, LevelActor);
    if (!EnemyCharacter->PlaysLikeMatchBot()) EnemyCharacter->RequestedCharacterIndex = PreferredRespawnIndex;

    bool bAppliedLoadout = false;
    bool bRequiresOriginalSourceLoadout = false;
    TSet<int32> UsedLoadoutEntities;
    int32 LoadoutEntityIndex = INDEX_NONE;
    if (TryFindBestWeaponLoadoutEntityIndex(
            ImportedLevel,
            RespawnPoint.Position,
            UsedLoadoutEntities,
            LoadoutEntityIndex) &&
        ImportedLevel.Entities.IsValidIndex(LoadoutEntityIndex))
    {
        const FRedFactionLevelEntity& LoadoutEntity = ImportedLevel.Entities[LoadoutEntityIndex];
        bRequiresOriginalSourceLoadout = RequiresOriginalSourceWeaponLoadout(
            EnemyCharacter->GetAIPipeline(), true);
        bAppliedLoadout = EnemyCharacter->ApplyWeaponLoadout(
            LoadoutEntity.PrimaryWeapon,
            LoadoutEntity.SecondaryWeapon,
            LoadoutEntity.ItemDrop,
            RespawnResetError,
            LoadoutEntity.ClassName,
            LoadoutEntityIndex);
    }

    if (!bAppliedLoadout)
    {
        if (bRequiresOriginalSourceLoadout)
        {
            UE_LOG(LogRedFactionBrowser, Warning,
                TEXT("Unable to respawn Original source enemy %s: its authored loadout failed: %s"),
                *GetNameSafe(EnemyCharacter), *RespawnResetError);
            if (IsValid(EnemyCharacter)) EnemyCharacter->Destroy();
            return false;
        }
        EnemyCharacter->EquipRandomKnownWeapon(RespawnResetError);
    }

    if (ImportedLevel.Entities.IsValidIndex(LoadoutEntityIndex))
    {
        const FRedFactionLevelEntity& SourceEntity =
            ImportedLevel.Entities[LoadoutEntityIndex];
        EnemyCharacter->ConfigureOriginalAIFromSourceEntity(SourceEntity);
    }

    if (!EnemyCharacter->BeginDecodedNativeEntityConstruction(RespawnResetError) ||
        !EnemyCharacter->CompleteDecodedNativeEntityConstruction(RespawnResetError))
        UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Native enemy respawn publication pending: %s"), *RespawnResetError);

    EnemyCharacter->SetPreviewWorldPaused(bPauseWorldExceptPlayer);

    if (!EnemyCharacter->Controller)
    {
        EnemyCharacter->SpawnDefaultController();
    }

    EnemyCharacter->PresentMultiplayerEntityCreate(LevelActor);

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Respawned preview enemy %s at respawn %d with fresh live-body animation ownership."),
        *GetNameSafe(EnemyCharacter),
        PreferredRespawnIndex);

    return true;
}

void ARedFactionBrowserPlayerController::QueueImportedLevelTransitionRetry(
    const FRedFactionImportedLevelTransitionRequest& Request,
    ARedFactionImportedLevelActor* SourceLevelActor,
    const double CurrentTimeSeconds)
{
    PendingImportedLevelTransitionRetry = FPendingImportedLevelTransitionRetry();
    PendingImportedLevelTransitionRetry.SourceLevelActor = SourceLevelActor;
    PendingImportedLevelTransitionRetry.SourceEventUid = Request.SourceEventUid;
    PendingImportedLevelTransitionRetry.AuthoredLevelToken = Request.AuthoredLevelToken;
    PendingImportedLevelTransitionRetry.LogicalLevelFileName = Request.LogicalLevelFileName;
    PendingImportedLevelTransitionRetry.SourceEventPosition = Request.SourceEventPosition;
    PendingImportedLevelTransitionRetry.RawBooleanParameter0 = Request.RawBooleanParameter0;
    PendingImportedLevelTransitionRetry.NextAttemptTimeSeconds = CurrentTimeSeconds;
    bHasPendingImportedLevelTransitionRetry = true;
}

void ARedFactionBrowserPlayerController::ResetImportedLevelTransitionRetry()
{
    PendingImportedLevelTransitionRetry = FPendingImportedLevelTransitionRetry();
    bHasPendingImportedLevelTransitionRetry = false;
}

bool ARedFactionBrowserPlayerController::ProcessImportedLevelTransitionRequest()
{
    if (!HasAuthority() || GetNetMode() != NM_Standalone)
    {
        return false;
    }

    UWorld* World = GetWorld();
    ARedFactionImportedLevelActor* LevelActor =
        Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    if (!World || !LevelActor)
    {
        ResetImportedLevelTransitionRetry();
        return false;
    }

    if (bHasPendingImportedLevelTransitionRetry &&
        PendingImportedLevelTransitionRetry.SourceLevelActor.Get() != LevelActor)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Verbose,
            TEXT("Canceled stale Load_Level uid=%lld because its source level is no longer active."),
            static_cast<long long>(PendingImportedLevelTransitionRetry.SourceEventUid));
        ResetImportedLevelTransitionRetry();
    }

    const double CurrentTimeSeconds = World->GetTimeSeconds();
    if (!bHasPendingImportedLevelTransitionRetry)
    {
        FRedFactionImportedLevelTransitionRequest Request;
        if (!LevelActor->ConsumeImportedLevelTransitionRequest(Request))
        {
            return false;
        }
        QueueImportedLevelTransitionRetry(Request, LevelActor, CurrentTimeSeconds);
    }

    if (!IsImportedLevelTransitionRetryReady(
            CurrentTimeSeconds,
            PendingImportedLevelTransitionRetry.NextAttemptTimeSeconds))
    {
        // Do not stall death/respawn or ordinary gameplay while the bounded
        // retry waits for its backoff deadline.
        return false;
    }

    const FPendingImportedLevelTransitionRetry Request =
        PendingImportedLevelTransitionRetry;
    ++PendingImportedLevelTransitionRetry.AttemptsPerformed;
    const int32 AttemptNumber =
        PendingImportedLevelTransitionRetry.AttemptsPerformed;
    const ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!BrowserCharacter || BrowserCharacter->IsCombatDead())
    {
        const FRedFactionImportedLevelTransitionRetryDecision Decision =
            ResolveImportedLevelTransitionRetryDecision(
                ERedFactionImportedLevelTransitionAttemptOutcome::PlayerUnavailable,
                AttemptNumber,
                CurrentTimeSeconds);
        if (Decision.bShouldRetry)
        {
            PendingImportedLevelTransitionRetry.NextAttemptTimeSeconds =
                Decision.NextAttemptTimeSeconds;
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Deferred Load_Level uid=%lld attempt %d/%d because the standalone player is unavailable or dead; retrying in %.2f seconds."),
                static_cast<long long>(Request.SourceEventUid),
                AttemptNumber,
                ImportedLevelTransitionMaxAttempts,
                Decision.NextAttemptTimeSeconds - CurrentTimeSeconds);
            return false;
        }

        const FString Error = FString::Printf(
            TEXT("Load_Level %s was canceled after %d attempts because the standalone player did not become available."),
            *Request.LogicalLevelFileName,
            AttemptNumber);
        UE_LOG(
            LogRedFactionBrowser,
            Warning,
            TEXT("%s uid=%lld"),
            *Error,
            static_cast<long long>(Request.SourceEventUid));
        ResetImportedLevelTransitionRetry();
        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(INDEX_NONE, 8.0f, FColor::Yellow, Error);
        }
        return false;
    }

    FString Error;
    FRedFactionImportedLevelTransitionRequest Walk;
    Walk.SourceEventUid = Request.SourceEventUid;
    Walk.RawBooleanParameter0 = Request.RawBooleanParameter0;
    PrepareCampaignTransition(Walk);
    const bool bWalked = LoadLevelPreview(Request.LogicalLevelFileName, Error, true);
    CampaignEntry = ECampaignEntry::Fresh;
    CampaignArrival.Reset();
    if (!bWalked)
    {
        const FRedFactionImportedLevelTransitionRetryDecision Decision =
            ResolveImportedLevelTransitionRetryDecision(
                ERedFactionImportedLevelTransitionAttemptOutcome::ReplacementFailed,
                AttemptNumber,
                CurrentTimeSeconds);
        if (Decision.bShouldRetry)
        {
            PendingImportedLevelTransitionRetry.NextAttemptTimeSeconds =
                Decision.NextAttemptTimeSeconds;
            UE_LOG(
                LogRedFactionBrowser,
                Warning,
                TEXT("Load_Level uid=%lld attempt %d/%d failed transactionally for %s (opaque_flag=%d); retrying in %.2f seconds: %s"),
                static_cast<long long>(Request.SourceEventUid),
                AttemptNumber,
                ImportedLevelTransitionMaxAttempts,
                *Request.LogicalLevelFileName,
                Request.RawBooleanParameter0,
                Decision.NextAttemptTimeSeconds - CurrentTimeSeconds,
                *Error);
            return true;
        }

        UE_LOG(
            LogRedFactionBrowser,
            Error,
            TEXT("Load_Level uid=%lld exhausted %d transactional attempts for %s (opaque_flag=%d): %s"),
            static_cast<long long>(Request.SourceEventUid),
            AttemptNumber,
            *Request.LogicalLevelFileName,
            Request.RawBooleanParameter0,
            *Error);
        ResetImportedLevelTransitionRetry();
        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(INDEX_NONE, 8.0f, FColor::Red, Error);
        }
        return true;
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Completed bounded standalone Load_Level uid=%lld authored='%s' logical='%s' opaque_flag=%d source_position=%s."),
        static_cast<long long>(Request.SourceEventUid),
        *Request.AuthoredLevelToken,
        *Request.LogicalLevelFileName,
        Request.RawBooleanParameter0,
        *Request.SourceEventPosition.ToCompactString());
    ResetImportedLevelTransitionRetry();
    EnterLoadedRedFactionLevel();
    return true;
}

void ARedFactionBrowserPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();

    if (InputComponent)
    {
        InputComponent->BindAction(TEXT("ToggleBrowser"), IE_Pressed, this, &ARedFactionBrowserPlayerController::ToggleBrowser);
        InputComponent->BindAction(TEXT("PauseMenu"), IE_Pressed, this, &ARedFactionBrowserPlayerController::TogglePauseMenu);
        InputComponent->BindAction(TEXT("QuickSave"), IE_Pressed, this, &ARedFactionBrowserPlayerController::QuickSave);
        InputComponent->BindAction(TEXT("QuickLoad"), IE_Pressed, this, &ARedFactionBrowserPlayerController::QuickLoad);
        InputComponent->BindAction(TEXT("RecenterVR"), IE_Pressed, this, &ARedFactionBrowserPlayerController::RecenterVR);
        InputComponent->BindAction(TEXT("ToggleDevMenu"), IE_Pressed, this, &ARedFactionBrowserPlayerController::ToggleDevMenu);
        InputComponent->BindAction(TEXT("SceneInteract"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleSceneInteract);
        InputComponent->BindAction(TEXT("GeomodFire"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleGeomodFire);
        InputComponent->BindAction(TEXT("GeomodFire"), IE_Released, this, &ARedFactionBrowserPlayerController::HandleGeomodFireReleased);
        InputComponent->BindAction(TEXT("AltGeomodFire"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleAltGeomodFire);
        InputComponent->BindAction(TEXT("AltGeomodFire"), IE_Released, this, &ARedFactionBrowserPlayerController::HandleAltGeomodFireReleased);
        InputComponent->BindAction(TEXT("NextWeapon"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleNextWeapon);
        InputComponent->BindAction(TEXT("PreviousWeapon"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandlePreviousWeapon);
        InputComponent->BindAction(TEXT("WeaponCategory1"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleWeaponCategory1);
        InputComponent->BindAction(TEXT("WeaponCategory2"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleWeaponCategory2);
        InputComponent->BindAction(TEXT("WeaponCategory3"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleWeaponCategory3);
        InputComponent->BindAction(TEXT("WeaponCategory4"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleWeaponCategory4);
        InputComponent->BindAction(TEXT("HideWeapon"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleHideWeapon);
        InputComponent->BindAction(TEXT("Reload"), IE_Pressed, this, &ARedFactionBrowserPlayerController::HandleReload);
        InputComponent->BindAction(TEXT("MultiplayerScoreboard"), IE_Pressed, this, &ARedFactionBrowserPlayerController::BeginRetailMultiplayerScoreboard);
        InputComponent->BindAction(TEXT("MultiplayerScoreboard"), IE_Released, this, &ARedFactionBrowserPlayerController::EndRetailMultiplayerScoreboard);
    }
}

void ARedFactionBrowserPlayerController::BeginRetailMultiplayerScoreboard()
{
    if (IsAnyMenuVisible())
    {
        return;
    }
    bRetailMultiplayerScoreboardHeld = true;
}

void ARedFactionBrowserPlayerController::EndRetailMultiplayerScoreboard()
{
    bRetailMultiplayerScoreboardHeld = false;
}

void ARedFactionBrowserPlayerController::HandleGeomodFire()
{
    BeginHeldWeaponFire(false);
}

void ARedFactionBrowserPlayerController::HandleGeomodFireReleased()
{
    ReleaseHeldWeaponFire(false);
}

void ARedFactionBrowserPlayerController::HandleAltGeomodFire()
{
    BeginHeldWeaponFire(true);
}

void ARedFactionBrowserPlayerController::HandleAltGeomodFireReleased()
{
    ReleaseHeldWeaponFire(true);
}

void ARedFactionBrowserPlayerController::BeginHeldWeaponFire(const bool bAltFire)
{
    if (IsViewingSecurityMonitor())
    {
        LeaveSecurityMonitor();
        return;
    }
    if (PendingImportedAIStartup || IsAnyMenuVisible())
    {
        ReleaseHeldWeaponFire(bAltFire);
        return;
    }

    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (BrowserCharacter && BrowserCharacter->IsMissionInactive())
    {
        ReleaseAllHeldWeaponFire();
        return;
    }
    if (BrowserCharacter && BrowserCharacter->IsCombatDead())
    {
        ReleaseAllHeldWeaponFire();
        TryRequestPlayerRespawn(false);
        return;
    }

    if (BrowserCharacter && BrowserCharacter->GetVehicle())
    {
        BrowserCharacter->HoldVehicleTrigger(bAltFire, true);
        return;
    }

    if (BrowserCharacter && BrowserCharacter->IsWeaponSelectorOpen())
    {
        ReleaseAllHeldWeaponFire();
        if (const UWorld* World = GetWorld())
        {
            // RF player_weapon_input arms Player+0x4B8 for 400 ms after either
            // selector decision so the deciding trigger cannot immediately fire.
            WeaponSelectorInputGateExpirationTimeSeconds =
                static_cast<double>(World->GetTimeSeconds()) +
                RetailWeaponSelectorInputGateSeconds;
        }
        if (bAltFire)
        {
            BrowserCharacter->CancelWeaponSelector();
            return;
        }

        FString ConfirmedWeaponName;
        FString ConfirmError;
        if (!BrowserCharacter->ConfirmWeaponSelector(ConfirmedWeaponName, ConfirmError))
        {
            if (!ConfirmError.IsEmpty())
            {
                UE_LOG(
                    LogRedFactionBrowser,
                    Verbose,
                    TEXT("Weapon selector confirmation ignored: %s"),
                    *ConfirmError);
            }
            return;
        }
        if (!HasAuthority())
        {
            ServerConfirmWeaponSelector(ConfirmedWeaponName);
        }
        return;
    }

    if (const UWorld* World = GetWorld();
        World && IsRetailWeaponSelectorInputGateActive(
            static_cast<double>(World->GetTimeSeconds()),
            WeaponSelectorInputGateExpirationTimeSeconds))
    {
        ReleaseHeldWeaponFire(bAltFire);
        return;
    }

    // RF tracks one continuous weapon session per entity. Switching fire modes
    // closes the previous envelope before starting the new one.
    if (bAltFire && bPrimaryFireHeld)
    {
        ReleaseHeldWeaponFire(false);
    }
    else if (!bAltFire && bAltFireHeld)
    {
        ReleaseHeldWeaponFire(true);
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(bAltFire, RuntimeProfile);
    }
    if (BrowserCharacter && IsWeaponAltZoomToggleSelected(RuntimeProfile, bAltFire))
    {
        ReleaseHeldWeaponFire(true);
        FString ZoomError;
        if (!BrowserCharacter->TryToggleEquippedWeaponZoom(ZoomError) && !ZoomError.IsEmpty())
        {
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Weapon zoom request ignored: %s"), *ZoomError);
        }
        return;
    }
    const bool bAltLockSelected =
        BrowserCharacter && IsWeaponAltLockSelected(RuntimeProfile, bAltFire);
    if (BrowserCharacter &&
        !bAltLockSelected &&
        IsWeaponScannerToggleSelected(RuntimeProfile, bAltFire))
    {
        ReleaseHeldWeaponFire(true);
        FString ScannerError;
        if (!BrowserCharacter->TryToggleEquippedWeaponScanner(ScannerError) && !ScannerError.IsEmpty())
        {
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Weapon scanner request ignored: %s"), *ScannerError);
        }
        return;
    }
    if (BrowserCharacter &&
        !bAltLockSelected &&
        IsWeaponAltCustomModeToggleSelected(RuntimeProfile, bAltFire))
    {
        ReleaseHeldWeaponFire(true);
        FString CustomModeError;
        if (!BrowserCharacter->TryToggleEquippedWeaponCustomMode(CustomModeError) && !CustomModeError.IsEmpty())
        {
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Weapon custom-mode request ignored: %s"), *CustomModeError);
        }
        if (!HasAuthority())
        {
            ServerSetEquippedWeaponCustomMode(
                BrowserCharacter->IsWeaponCustomModeActive(RuntimeProfile.WeaponName));
        }
        return;
    }
    if (bAltFire && !RuntimeProfile.bSupportsAltFire)
    {
        ReleaseHeldWeaponFire(true);
        return;
    }

    bool& bHeld = bAltFire ? bAltFireHeld : bPrimaryFireHeld;
    bool& bPendingInitialAttempt = bAltFire
        ? bAltFirePendingInitialAttempt
        : bPrimaryFirePendingInitialAttempt;
    double& NextAttemptTimeSeconds = bAltFire
        ? NextHeldAltFireAttemptTimeSeconds
        : NextHeldPrimaryFireAttemptTimeSeconds;
    bHeld = true;
    bPendingInitialAttempt = false;
    NextAttemptTimeSeconds = 0.0;

    if (BrowserCharacter)
    {
        BrowserCharacter->NotifyWeaponFireInputStarted(bAltFire);
        if (!HasAuthority() &&
            BrowserCharacter->IsContinuousWeaponFireActiveForMode(bAltFire))
        {
            ServerSetContinuousWeaponFireActive(bAltFire, true);
        }
    }

    if (bAltLockSelected)
    {
        BeginWeaponAltLock(BrowserCharacter);
        return;
    }

    const float StartDelaySeconds = ResolveInitialHeldWeaponFireDelay(RuntimeProfile, bAltFire);
    const UWorld* World = GetWorld();
    if (World && StartDelaySeconds > KINDA_SMALL_NUMBER)
    {
        bPendingInitialAttempt = true;
        NextAttemptTimeSeconds = World->GetTimeSeconds() + StartDelaySeconds;
        return;
    }

    DispatchWeaponFire(bAltFire);
    ScheduleNextHeldFireAttempt(bAltFire, BrowserCharacter);
}

void ARedFactionBrowserPlayerController::ReleaseHeldWeaponFire(const bool bAltFire)
{
    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (BrowserCharacter) BrowserCharacter->HoldVehicleTrigger(bAltFire, false);
    if (bAltFire && bWeaponAltLockActive &&
        !IsWeaponAltLockContextValid(WeaponAltLockLevelActor.Get(), WeaponAltLockLevelGeneration))
    {
        // A release from an old imported level must not synthesize an unguided shot.
        if (!HasAuthority())
        {
            ServerSetWeaponAltLockActive(false, WeaponAltLockRequestId, nullptr, 0);
        }
        ResetWeaponAltLockState();
    }
    const bool bReleasingActiveAltLock = bAltFire && bWeaponAltLockActive;
    const bool bFireCompletedLockRocket =
        bReleasingActiveAltLock &&
        bWeaponAltLockReady;
    const bool bFireUnguidedRocket =
        bReleasingActiveAltLock &&
        !bWeaponAltLockReady;
    AActor* RequestedHomingTarget = bFireCompletedLockRocket
        ? WeaponAltLockTarget.Get()
        : nullptr;

    const bool bWasContinuousWeaponFireActive =
        BrowserCharacter &&
        BrowserCharacter->IsContinuousWeaponFireActiveForMode(bAltFire);
    if (BrowserCharacter)
    {
        BrowserCharacter->NotifyWeaponFireInputReleased(bAltFire);
    }
    if (!HasAuthority() && bWasContinuousWeaponFireActive)
    {
        ServerSetContinuousWeaponFireActive(bAltFire, false);
    }

    if (bAltFire)
    {
        bAltFireHeld = false;
        bAltFirePendingInitialAttempt = false;
        NextHeldAltFireAttemptTimeSeconds = 0.0;
    }
    else
    {
        bPrimaryFireHeld = false;
        bPrimaryFirePendingInitialAttempt = false;
        NextHeldPrimaryFireAttemptTimeSeconds = 0.0;
    }

    if (bAltFire)
    {
        ResetWeaponAltLockState();
    }

    const bool bCanReleaseFire =
        BrowserCharacter &&
        !BrowserCharacter->IsCombatDead() &&
        !PendingImportedAIStartup && !IsAnyMenuVisible();
    if (bCanReleaseFire && bFireCompletedLockRocket)
    {
        DispatchWeaponFire(true, RequestedHomingTarget);
    }
    else if (bCanReleaseFire && bFireUnguidedRocket)
    {
        // player_lock_update (0x004EAF20) routes an early alt-lock release
        // through player_weapon_input(..., primary=0), producing a normal rocket.
        DispatchWeaponFire(false);
    }

    if (bReleasingActiveAltLock && !HasAuthority())
    {
        // Reliable RPC ordering keeps a completed launch request ahead of this
        // release while ensuring cancelled/early locks are retired server-side.
        ServerSetWeaponAltLockActive(false, WeaponAltLockRequestId, nullptr, 0);
    }
}

void ARedFactionBrowserPlayerController::ReleaseAllHeldWeaponFire()
{
    // Menu, death, reload, and weapon-selection cancellation do not synthesize
    // the ordinary rocket that a real alternate-button release produces.
    if (bWeaponAltLockActive && !HasAuthority())
    {
        ServerSetWeaponAltLockActive(false, WeaponAltLockRequestId, nullptr, 0);
    }
    ResetWeaponAltLockState();
    ReleaseHeldWeaponFire(false);
    ReleaseHeldWeaponFire(true);
    if (HasAuthority())
    {
        CancelActiveWeaponBurst();
    }
    else
    {
        CancelPredictedWeaponBurst();
    }
}

void ARedFactionBrowserPlayerController::BeginWeaponAltLock(
    const ARedFactionBrowserCharacter* BrowserCharacter)
{
    ResetWeaponAltLockState();
    if (!BrowserCharacter)
    {
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    BrowserCharacter->GetEquippedWeaponRuntimeProfile(true, RuntimeProfile);
    if (!RuntimeProfile.bAltLock)
    {
        return;
    }

    ARedFactionImportedLevelActor* LevelActor = ResolveGameplayImportedLevelActor();
    const int64 Generation = IsValid(LevelActor) ? LevelActor->GetImportedLevelGeneration() : 0;
    if (!IsWeaponAltLockContextValid(LevelActor, Generation))
    {
        ReleaseAllHeldWeaponFire();
        return;
    }
    WeaponAltLockLevelActor = LevelActor;
    WeaponAltLockLevelGeneration = Generation;

    ++WeaponAltLockRequestId;
    if (WeaponAltLockRequestId == 0) { ++WeaponAltLockRequestId; }
    bWeaponAltLockActive = true;
    WeaponAltLockWeaponName = RuntimeProfile.WeaponName;
    NextWeaponAltLockScanTimeSeconds = 0.0;
    if (!HasAuthority())
    {
        ServerSetWeaponAltLockActive(true, WeaponAltLockRequestId, LevelActor, Generation);
    }
}

void ARedFactionBrowserPlayerController::TickWeaponAltLock(
    const double CurrentTimeSeconds,
    ARedFactionBrowserCharacter* BrowserCharacter)
{
    if (!bWeaponAltLockActive)
    {
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(true, RuntimeProfile);
    }
    if (!bAltFireHeld ||
        !BrowserCharacter ||
        !RuntimeProfile.bAltLock ||
        !RuntimeProfile.WeaponName.Equals(WeaponAltLockWeaponName, ESearchCase::IgnoreCase))
    {
        ResetWeaponAltLockState();
        return;
    }

    if (!IsWeaponAltLockContextValid(WeaponAltLockLevelActor.Get(), WeaponAltLockLevelGeneration))
    {
        ReleaseAllHeldWeaponFire();
        return;
    }

    if (bWeaponAltLockReady)
    {
        AActor* LockedTarget = WeaponAltLockTarget.Get();
        if (DispatchWeaponFire(true, LockedTarget))
        {
            if (!HasAuthority())
            {
                ServerSetWeaponAltLockActive(false, WeaponAltLockRequestId, nullptr, 0);
            }
            bWeaponAltLockActive = false;
            bWeaponAltLockReady = false;
            WeaponAltLockTargetStartTimeSeconds = -1.0;
            NextWeaponAltLockScanTimeSeconds = 0.0;
            NextWeaponAltLockBeepTimeSeconds = 0.0;
            WeaponAltLockWeaponName.Reset();
            WeaponAltLockTarget.Reset();
            ScheduleNextHeldFireAttempt(true, BrowserCharacter);
        }
        return;
    }

    if (WeaponAltLockTarget.IsValid() &&
        WeaponAltLockTargetStartTimeSeconds >= 0.0 &&
        CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) >=
            NextWeaponAltLockBeepTimeSeconds)
    {
        const double RemainingLockSeconds = FMath::Max(
            WeaponAltLockTargetStartTimeSeconds + RetailRocketLockDurationSeconds -
                CurrentTimeSeconds,
            0.0);
        const int32 RemainingLockMilliseconds = FMath::FloorToInt(
            RemainingLockSeconds * 1000.0);
        FString AudioError;
        if (!BrowserCharacter->PlayWeaponAltLockSound(false, AudioError))
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Unable to play Rocket scan cue: %s"),
                *AudioError);
        }
        NextWeaponAltLockBeepTimeSeconds =
            CurrentTimeSeconds +
            static_cast<double>(ResolveRetailRocketLockBeepDelayMilliseconds(
                RemainingLockMilliseconds)) /
                1000.0;
    }

    if (CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) >=
        NextWeaponAltLockScanTimeSeconds)
    {
        AActor* NewTarget = FindBestWeaponAltLockTarget(BrowserCharacter);
        if (NewTarget != WeaponAltLockTarget.Get())
        {
            WeaponAltLockTarget = NewTarget;
            if (ConfirmedWeaponAltLockTarget.Get() != NewTarget)
            {
                ConfirmedWeaponAltLockTarget.Reset();
            }
            bWeaponAltLockReady = false;
            WeaponAltLockTargetStartTimeSeconds = IsValid(NewTarget)
                ? CurrentTimeSeconds
                : -1.0;
            NextWeaponAltLockBeepTimeSeconds = IsValid(NewTarget)
                ? CurrentTimeSeconds
                : 0.0;
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Rocket lock target changed weapon=%s target=%s."),
                *RuntimeProfile.WeaponName,
                *GetNameSafe(NewTarget));
        }
        NextWeaponAltLockScanTimeSeconds =
            CurrentTimeSeconds + RetailRocketLockScanIntervalSeconds;
    }

    if (!bWeaponAltLockReady &&
        (HasAuthority() || ConfirmedWeaponAltLockTarget == WeaponAltLockTarget) &&
        IsRetailRocketLockReady(
            WeaponAltLockTarget.IsValid(),
            WeaponAltLockTargetStartTimeSeconds,
            CurrentTimeSeconds))
    {
        FString AudioError;
        if (!BrowserCharacter->PlayWeaponAltLockSound(true, AudioError))
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Unable to play Rocket lock-complete cue: %s"),
                *AudioError);
        }
        bWeaponAltLockReady = true;
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Rocket target lock acquired target=%s duration=%.2fs."),
            *GetNameSafe(WeaponAltLockTarget.Get()),
            RetailRocketLockDurationSeconds);
        // sub_4EAF20 returns immediately after setting +3997. The completed
        // lock launches on the following player-weapon update.
        return;
    }
}

bool ARedFactionBrowserPlayerController::IsWeaponAltLockContextValid(
    const ARedFactionImportedLevelActor* LevelActor, const int64 Generation) const
{
    return IsValid(LevelActor) && LevelActor->GetWorld() == GetWorld() &&
        IsImportedLevelGameplayRpcValid(
            LevelActor == ResolveGameplayImportedLevelActor(),
            LevelActor->IsImportedLevelReadyForNetworkGameplay(),
            LevelActor->GetImportedLevelGeneration(), Generation,
            IsMultiplayerLevelConnectionReady(LevelActor, Generation));
}

void ARedFactionBrowserPlayerController::ResetWeaponAltLockState()
{
    ConfirmedWeaponAltLockTarget.Reset();
    WeaponAltLockLevelActor.Reset();
    WeaponAltLockLevelGeneration = 0;
    bWeaponAltLockActive = false;
    bWeaponAltLockReady = false;
    WeaponAltLockTargetStartTimeSeconds = -1.0;
    NextWeaponAltLockScanTimeSeconds = 0.0;
    NextWeaponAltLockBeepTimeSeconds = 0.0;
    WeaponAltLockWeaponName.Reset();
    WeaponAltLockTarget.Reset();
}

AActor* ARedFactionBrowserPlayerController::FindBestWeaponAltLockTarget(
    const ARedFactionBrowserCharacter* BrowserCharacter) const
{
    UWorld* World = GetWorld();
    if (!World || !BrowserCharacter)
    {
        return nullptr;
    }

    FVector ViewLocation = FVector::ZeroVector;
    FRotator ViewRotation = FRotator::ZeroRotator;
    GetPlayerViewPoint(ViewLocation, ViewRotation);

    FCollisionQueryParams QueryParams(TEXT("RedFactionRocketLockTrace"), true);
    QueryParams.AddIgnoredActor(BrowserCharacter);
    auto HasClearLine = [World, &QueryParams](
        const FVector& Start,
        const FVector& End,
        const AActor* Candidate) -> bool
    {
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, QueryParams))
        {
            return true;
        }

        const AActor* HitActor = Hit.GetActor();
        return HitActor == Candidate || (HitActor && HitActor->GetOwner() == Candidate);
    };

    ARedFactionBrowserCharacter* BestTarget = nullptr;
    float BestAlignmentScore = -TNumericLimits<float>::Max();
    for (TActorIterator<ARedFactionBrowserCharacter> CandidateIterator(World);
         CandidateIterator;
         ++CandidateIterator)
    {
        ARedFactionBrowserCharacter* Candidate = *CandidateIterator;
        if (!IsValid(Candidate) ||
            Candidate == BrowserCharacter ||
            Candidate->IsCombatDead() ||
            !IsRetailLockParticipantEligible(Candidate,IsLocalMultiplayerSession()))
        {
            continue;
        }

        FVector CandidateAimLocation = Candidate->GetActorLocation();
        FRotator CandidateEyeRotation = FRotator::ZeroRotator;
        Candidate->GetActorEyesViewPoint(CandidateAimLocation, CandidateEyeRotation);

        float AlignmentScore = 0.0f;
        if (!IsRetailRocketLockCandidateGeometry(
                ViewLocation,
                ViewRotation.Vector(),
                CandidateAimLocation,
                AlignmentScore))
        {
            continue;
        }

        const bool bAimPointVisible =
            HasClearLine(ViewLocation, CandidateAimLocation, Candidate);
        const bool bRootPointVisible =
            HasClearLine(ViewLocation, Candidate->GetActorLocation(), Candidate);
        if ((!bAimPointVisible && !bRootPointVisible) || AlignmentScore < BestAlignmentScore)
        {
            continue;
        }

        BestAlignmentScore = AlignmentScore;
        BestTarget = Candidate;
    }

    return BestTarget;
}

bool ARedFactionBrowserPlayerController::TryRequestPlayerRespawn(const bool bBypassManualDelay)
{
    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    ARedFactionImportedLevelActor* LevelActor =
        ResolveGameplayImportedLevelActor();
    UWorld* World = GetWorld();
    const auto* Match = World ? World->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    if (!BrowserCharacter ||
        !BrowserCharacter->IsCombatDead() ||
        !LevelActor ||
        !World || (Match && !Match->IsLocalMultiplayerGameplayActive()))
    {
        return false;
    }

    // CombatDeathTimeSeconds is copied from the authoritative snapshot.
    // A later-joining client's local world epoch cannot measure its age.
    const AGameStateBase* GameState = World->GetGameState();
    const double CurrentTimeSeconds = GameState
        ? GameState->GetServerWorldTimeSeconds()
        : World->GetTimeSeconds();
    if (!bPlayerDeathObserved)
    {
        bPlayerDeathObserved = true;
        PlayerRespawnAllowedTimeSeconds = BrowserCharacter->GetCombatDeathTimeSeconds() >= 0.0
            ? BrowserCharacter->GetCombatDeathTimeSeconds() + 1.0
            : CurrentTimeSeconds + 1.0;
    }
    if (!IsRetailRespawnAdmissionReady(
            BrowserCharacter->IsDeathPresentationFinalized(),
            CurrentTimeSeconds,
            BrowserCharacter->GetCombatDeathTimeSeconds(),
            bBypassManualDelay))
    {
        return false;
    }
    if (bPlayerRespawnRequestPending)
    {
        return false;
    }
    if (TryReloadAfterCampaignDeath()) return true;

    bPlayerRespawnRequestPending = true;
    if (HasAuthority())
    {
        PlayerSelectedCharacterIndex = BrowserCharacter->RequestedCharacterIndex;
        if (ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
                GetPlayerState<ARedFactionMultiplayerPlayerState>())
        {
            MultiplayerPlayerState->SetSelectedMultiplayerCharacter(
                PlayerSelectedCharacterIndex);
            PlayerSelectedCharacterIndex =
                MultiplayerPlayerState->GetSelectedMultiplayerCharacter();
        }
        const bool bRespawned = PerformPlayerRespawn(LevelActor);
        if (!bRespawned)
        {
            bPlayerRespawnRequestPending = false;
        }
        return bRespawned;
    }

    ServerRequestPlayerRespawn(
        LevelActor,
        LevelActor->GetImportedLevelGeneration(),
        BrowserCharacter->RequestedCharacterIndex);
    return true;
}

bool ARedFactionBrowserPlayerController::FindLocalMultiplayerSpawn(
    UWorld* World, ARedFactionImportedLevelActor* LevelActor, const int32 Team,
    const ARedFactionBrowserCharacter* IgnoreCharacter,
    FVector& OutLocation, FRotator& OutRotation, FString& OutError,
    int32* OutRespawnIndex)
{
    OutLocation = FVector::ZeroVector;
    OutRotation = FRotator::ZeroRotator;
    if (OutRespawnIndex) *OutRespawnIndex = INDEX_NONE;
    const TWeakObjectPtr<UWorld> WorldOwner=World;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> LevelOwner=LevelActor;
    if (!WorldOwner.IsValid() || World->bIsTearingDown || !LevelOwner.IsValid())
    {
        OutError = TEXT("A current imported level is required to select a multiplayer spawn.");
        return false;
    }
    const bool LevelWorldCurrent=LevelActor->GetWorld()==World;
    if (!WorldOwner.IsValid() || World->bIsTearingDown || !LevelOwner.IsValid() ||
        !LevelWorldCurrent || LevelActor->IsActorBeingDestroyed())
    {
        OutError = TEXT("The imported level owner changed while resolving its world.");
        return false;
    }
    const TWeakObjectPtr<ARedFactionMultiplayerGameState> State=World->GetGameState<ARedFactionMultiplayerGameState>();
    const auto Mode=State.IsValid()?State->GetRetailHUDPresentation().Mode:ERedFactionMultiplayerHUDMode::Disabled;
    int32 NativeMode=INDEX_NONE;
    if (!TryResolveRetailRespawnNativeMode(Mode,NativeMode))
    {
        OutError=TEXT("Respawn selection requires an owned active multiplayer mode.");
        return false;
    }
    const int64 Generation=LevelActor->GetImportedLevelGeneration();
    const uint64 Publication=LevelActor->GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform LevelFrame=LevelActor->GetActorTransform();
    const FVector Scale=LevelFrame.GetScale3D();
    if (LevelFrame.ContainsNaN() || !LevelFrame.GetRotation().IsNormalized() ||
        Scale.X==0.0 || Scale.Y==0.0 || Scale.Z==0.0)
    {
        OutError=TEXT("The imported respawn coordinate frame is unavailable.");
        return false;
    }
    // World queries are performed in the query phase. Everything in this
    // closure is an existing pure ownership/value read.
    const auto ContextCurrent=[&]()
    {
        return WorldOwner.IsValid() && !World->bIsTearingDown &&
            LevelOwner.IsValid() && !LevelActor->IsActorBeingDestroyed() &&
            LevelActor->GetImportedLevelGeneration()==Generation &&
            LevelActor->GetImportedRuntimeGeometryPublicationEpoch()==Publication &&
            LevelActor->GetActorTransform().Equals(LevelFrame,0.0) && State.IsValid() &&
            World->GetGameState<ARedFactionMultiplayerGameState>()==State.Get() &&
            State->GetRetailHUDPresentation().Mode==Mode;
    };
    const auto Current=[&]()
    {
        return WorldOwner.IsValid() && !World->bIsTearingDown && LevelOwner.IsValid() &&
            LevelActor->GetWorld()==World && ContextCurrent();
    };
    struct FCapturedThreatOwner
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Body;
        TWeakObjectPtr<AController> Controller;
        TWeakObjectPtr<APlayerState> Player;
        TWeakObjectPtr<URedFactionBurnWorldSubsystem> Registry;
        uint64 RegistryIdentity=0;
        uint64 CommonIdentity=0;
        FTransform ModelFrame;
    };
    TArray<FCapturedThreatOwner> ThreatOwners;
    const auto PureAssociationCurrent=[&](const FCapturedThreatOwner& Owner)
    {
        ARedFactionBrowserCharacter* Body=Owner.Body.Get();
        // ResolveCommonBodyIdentity maps dedicated corpses to type7 and all
        // other admitted bodies to type0. These pure predicates preserve that
        // mapping after every callback-capable query has completed.
        return Owner.Body.IsValid() && !Body->IsA<ARedFactionCorpseActor>() && !Body->IsMultiplayerCorpse() &&
            Owner.Controller.IsValid() && Owner.Player.IsValid() &&
            Body->GetController()==Owner.Controller.Get() && Body->GetPlayerState()==Owner.Player.Get() &&
            Owner.Controller->GetPawn()==Body && Owner.Controller->GetPlayerState<APlayerState>()==Owner.Player.Get() &&
            Owner.Registry.IsValid() && Owner.Registry->GetCommonBodyRegistryIdentity()==Owner.RegistryIdentity &&
            Owner.Registry->IsCommonBodyIdentityCurrent(Body,Owner.CommonIdentity);
    };
    const auto PureThreatCurrent=[&](const FCapturedThreatOwner& Owner)
    {
        FTransform ModelFrame;
        // This existing model-frame getter only reads the current mesh frame;
        // it invokes no world/resource/provider callbacks.
        return PureAssociationCurrent(Owner) &&
            Owner.Body->GetDecodedBurnModelWorldFrame(ModelFrame) && ModelFrame.Equals(Owner.ModelFrame,0.0);
    };
    const auto CohortCurrent=[&]()
    {
        if (!Current()) return false;
        // Complete every potentially reentrant query for the entire cohort
        // before any final pure proof; a later query can retire an earlier body.
        for (const FCapturedThreatOwner& Owner : ThreatOwners)
        {
            ARedFactionBrowserCharacter* Resolved=nullptr;
            int32 Type=INDEX_NONE;
            if (!Owner.Body.IsValid() || Owner.Body->GetWorld()!=World || !Owner.Registry.IsValid() ||
                !Owner.Registry->ResolveCommonBodyIdentity(Owner.CommonIdentity,Resolved,Type) ||
                Resolved!=Owner.Body.Get() || Type!=0) return false;
        }
        if (!ContextCurrent()) return false;
        for (const FCapturedThreatOwner& Owner : ThreatOwners)
        {
            if (!PureThreatCurrent(Owner)) return false;
        }
        return true;
    };
    TArray<FVector> ThreatLocations;
    // This is an explicit host player-ring adapter. Native491940 walks player
    // records and resolves type0 handles, with no health/death/visibility gate.
    // Prove current host controller/Pawn/PlayerState + COMMON identity instead
    // of treating arbitrary tagged preview NPCs as native player entries.
    for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
    {
        ARedFactionBrowserCharacter* Character=*It;
        if (!IsValid(Character) || Character==IgnoreCharacter ||
            Character->IsA<ARedFactionCorpseActor>() || Character->IsMultiplayerCorpse()) continue;
        const TWeakObjectPtr<ARedFactionBrowserCharacter> Body=Character;
        const TWeakObjectPtr<AController> Controller=Character->GetController();
        const TWeakObjectPtr<APlayerState> Player=Character->GetPlayerState();
        if (!Controller.IsValid() || !Player.IsValid() || Controller->GetPawn()!=Character ||
            Controller->GetPlayerState<APlayerState>()!=Player.Get()) continue;
        const TWeakObjectPtr<URedFactionBurnWorldSubsystem> Registry=URedFactionBurnWorldSubsystem::Find(Character);
        const uint64 RegistryIdentity=Registry.IsValid()?Registry->GetCommonBodyRegistryIdentity():0;
        uint64 Identity=0;ARedFactionBrowserCharacter* Resolved=nullptr;int32 Type=INDEX_NONE;
        const bool Captured=Registry.IsValid() && Registry->CaptureCommonBodyIdentity(Character,Identity);
        FCapturedThreatOwner Owner{Body,Controller,Player,Registry,RegistryIdentity,Identity,FTransform::Identity};
        if (!Captured || !Current() || !PureAssociationCurrent(Owner))
        {
            OutError=TEXT("An associated player's current COMMON identity is unavailable for respawn scoring.");
            return false;
        }
        const bool ResolvedCurrent=Registry->ResolveCommonBodyIdentity(Identity,Resolved,Type);
        if (!ResolvedCurrent || !Current() || !PureAssociationCurrent(Owner) || Resolved!=Character || Type!=0)
        {
            OutError=TEXT("An associated player's COMMON owner changed during respawn scoring.");
            return false;
        }
        FTransform Model;
        if (!Character->GetDecodedBurnModelWorldFrame(Model))
        {
            OutError=TEXT("An associated player's model origin is unavailable for respawn scoring.");
            return false;
        }
        const FVector LocalPosition=LevelFrame.InverseTransformPosition(Model.GetLocation());
        Owner.ModelFrame=Model;
        if (!Current() || !Body.IsValid() || Character->GetWorld()!=World ||
            !ContextCurrent() || !PureThreatCurrent(Owner) || LocalPosition.ContainsNaN())
        {
            OutError=TEXT("The respawn threat or imported coordinate owner changed during capture.");
            return false;
        }
        ThreatLocations.Add(LocalPosition);
        ThreatOwners.Add(Owner);
    }
    if (!CohortCurrent())
    {
        OutError=TEXT("The respawn mode/source frame changed before selection.");
        return false;
    }
    const FRedFactionLevelGeometry& Level=LevelActor->ImportedLevel;
    // Consume the shared GameInstance RF CRT stream; actor/spawn creation
    // never reseeds it. Other unported native consumers still leave an overall
    // stream-order gap. Keep owner loss distinct from genuine no-point fallback.
    const auto ReadUnit=[&](float& OutValue)
    {
        if (!CohortCurrent())
        { OutError=TEXT("The respawn owners changed before the shared random draw."); return false; }
        float Value=0.0f;
        const bool Ready=TryReadRedFactionNativeRandomUnit(World,Value,OutError);
        if (!CohortCurrent())
        { OutError=TEXT("The respawn owners changed during the shared random draw."); return false; }
        if (!Ready) return false;
        OutValue=Value;
        return true;
    };
    const auto Read15=[&](uint32& OutValue)
    {
        if (!CohortCurrent())
        { OutError=TEXT("The respawn owners changed before the shared random draw."); return false; }
        uint32 Value=0;
        const bool Ready=TryReadRedFactionNativeRandom15(World,Value,OutError);
        if (!CohortCurrent())
        { OutError=TEXT("The respawn owners changed during the shared random draw."); return false; }
        if (!Ready) return false;
        OutValue=Value;
        return true;
    };
    int32 Index=INDEX_NONE;
    if (!TrySelectRetailRespawnPointIndex(Level.RespawnPoints,Team,ThreatLocations,NativeMode,ReadUnit,Read15,Index,false))
        return false;
    if (!CohortCurrent())
    {
        OutError=TEXT("The respawn source changed after selection.");
        return false;
    }
    FVector Selected;FRotator Rotation;
    if (Level.RespawnPoints.IsValidIndex(Index))
    {
        Selected=Level.RespawnPoints[Index].Position;
        Rotation=Level.RespawnPoints[Index].Orientation.Rotation;
    }
    else if (Level.PlayerStart.bIsValid)
    {
        // Existing host no-point PlayerStart fallback is not native491A50.
        Selected=Level.PlayerStart.Position;Rotation=Level.PlayerStart.Orientation.Rotation;
    }
    else
    {
        OutError=FString::Printf(TEXT("Level %s has no compatible authored multiplayer spawn."),*Level.LogicalFileName);
        return false;
    }
    if (!CohortCurrent() || Selected.ContainsNaN() || Rotation.ContainsNaN())
    {
        OutError=TEXT("The authored multiplayer spawn source/transform is invalid or changed.");
        return false;
    }
    OutLocation=LevelFrame.TransformPosition(Selected);
    OutRotation=LevelFrame.TransformRotation(Rotation.Quaternion()).Rotator();
    // Retail selection may name a point a living body still stands on. A free
    // point is returned unchanged; otherwise use connected floor beside it.
    const TArray<RedFactionMultiplayerSpawnSlots::FSlot> Slots =
        RedFactionMultiplayerSpawnSlots::Find(World,{OutLocation},1,IgnoreCharacter);
    if (Slots.Num() > 0) OutLocation=Slots[0].Foot;
    if (OutLocation.ContainsNaN() || OutRotation.ContainsNaN())
    {
        OutLocation=FVector::ZeroVector;OutRotation=FRotator::ZeroRotator;
        OutError=TEXT("The selected multiplayer world transform is unavailable.");
        return false;
    }
    if (OutRespawnIndex) *OutRespawnIndex=Index;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserPlayerController::PerformPlayerRespawn(
    ARedFactionImportedLevelActor* LevelActor,
    const bool bInitialMultiplayerSpawn)
{
    if (bMovieRuntimeEnded || IsActorBeingDestroyed() ||
        bPlayerCorpseRetirementActive || bPlayerCorpseCleanupActive) return false;
    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    UWorld* World = GetWorld();
    if (!HasAuthority() ||
        !World ||
        !LevelActor ||
        (!bInitialMultiplayerSpawn &&
            (!BrowserCharacter || !BrowserCharacter->IsCombatDead())))
    {
        return false;
    }

    ReleaseAllHeldWeaponFire();
    ApplyOwnedRemoteChargeCommand(World, BrowserCharacter, false);

    FVector SpawnLocation = FVector::ZeroVector;
    FRotator SpawnRotation = FRotator::ZeroRotator;
    int32 RespawnIndex = INDEX_NONE;
    FString SpawnError;
    if (!FindLocalMultiplayerSpawn(World,LevelActor,ResolvePlayerRespawnTeam(),
            BrowserCharacter,SpawnLocation,SpawnRotation,SpawnError,&RespawnIndex))
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Unable to spawn multiplayer player: %s"), *SpawnError);
        return false;
    }

    const FRotator PawnRotation(0.0f, SpawnRotation.Yaw, 0.0f);
    const ARedFactionBrowserCharacter* CharacterDefaults =
        GetDefault<ARedFactionBrowserCharacter>();
    const float VerticalOffset = CharacterDefaults
        ? CharacterDefaults->GetSimpleCollisionHalfHeight() + 8.0f
        : 104.0f;
    const FVector FinalLocation =
        SpawnLocation + FVector(0.0f, 0.0f, VerticalOffset);
    const FTransform SpawnTransform(PawnRotation, FinalLocation);
    const ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
        GetPlayerState<ARedFactionMultiplayerPlayerState>();
    const int32 SelectedCharacterIndex = MultiplayerPlayerState
        ? MultiplayerPlayerState->GetSelectedMultiplayerCharacter()
        : PlayerSelectedCharacterIndex;
    ARedFactionBrowserCharacter* FreshRespawnCharacter =
        World->SpawnActorDeferred<ARedFactionBrowserCharacter>(
            ARedFactionBrowserCharacter::StaticClass(),
            SpawnTransform,
            this,
            nullptr,
            ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
    if (FreshRespawnCharacter)
    {
        FreshRespawnCharacter->RequestedCharacterIndex =
            SelectedCharacterIndex;
        FreshRespawnCharacter->bUseRandomMultiplayerCharacter = false;
        FreshRespawnCharacter->SetDecodedWeaponDamageDisabled(bDevDisablePlayerDamage);
        FreshRespawnCharacter->SetDeveloperInfiniteAmmoEnabled(bDevInfiniteAmmo);
        FreshRespawnCharacter->SetDeveloperNoClipEnabled(bDevNoClip);
        FreshRespawnCharacter->SetMultiplayerRules(
            LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel);
        FreshRespawnCharacter->SetMultiplayerFallDamageEnabled(
            LevelActor->bFallDamage);
        UGameplayStatics::FinishSpawningActor(FreshRespawnCharacter, SpawnTransform);
    }

    FString SpawnResetError;
    const bool bFreshBodyAllocated = IsValid(FreshRespawnCharacter);
    const bool bFreshBodyResetSucceeded =
        bFreshBodyAllocated &&
        FreshRespawnCharacter->ResetForMultiplayerRespawn(SpawnResetError);
    const bool bFreshBodyDead =
        bFreshBodyAllocated && FreshRespawnCharacter->IsCombatDead();
    if (ResolveRespawnTransactionDecision(
            bFreshBodyAllocated,
            bFreshBodyResetSucceeded,
            bFreshBodyDead,
            false,
            false) !=
        ERedFactionRespawnTransactionDecision::ReadyForPossession)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Warning,
            TEXT("Respawn fresh-body transaction failed; the dead body remains retryable: %s"),
            SpawnResetError.IsEmpty() ? TEXT("allocation failed") : *SpawnResetError);
        if (IsValid(FreshRespawnCharacter))
        {
            FreshRespawnCharacter->Destroy();
        }
        return false;
    }

    FreshRespawnCharacter->ForceNetUpdate();
    FreshRespawnCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
    SetControlRotation(SpawnRotation);
    UnPossess();
    Possess(FreshRespawnCharacter);
    if (ResolveRespawnTransactionDecision(
            true,
            true,
            false,
            true,
            GetPawn() == FreshRespawnCharacter) !=
        ERedFactionRespawnTransactionDecision::Commit)
    {
        FreshRespawnCharacter->Destroy();
        if (IsValid(BrowserCharacter))
        {
            Possess(BrowserCharacter);
        }
        UE_LOG(
            LogRedFactionBrowser,
            Warning,
            TEXT("Respawn possession failed; retained the original dead body for retry."));
        return false;
    }

    FString EntityConstructionError;
    if (!FreshRespawnCharacter->BeginDecodedNativeEntityConstruction(EntityConstructionError) ||
        !FreshRespawnCharacter->CompleteDecodedNativeEntityConstruction(EntityConstructionError))
        UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Native fresh-player entity publication pending: %s"), *EntityConstructionError);

    if (IsValid(BrowserCharacter))
    {
        LevelActor->ResetWeaponsStayForCharacter(BrowserCharacter);
    }
    if (!bInitialMultiplayerSpawn)
    {
        AdvanceMultiplayerLifeSequence();
    }
    if (ARedFactionMultiplayerPlayerState* MutablePlayerState =
            GetPlayerState<ARedFactionMultiplayerPlayerState>())
    {
        MutablePlayerState->SetSelectedMultiplayerCharacter(
            FMath::Max(FreshRespawnCharacter->CharacterMetadata.ResolvedCharacterIndex, 0));
        PlayerSelectedCharacterIndex =
            MutablePlayerState->GetSelectedMultiplayerCharacter();
    }

    // Corpse handoff can invoke allocation, visual and network callbacks.
    // Its completion does not lease this already-committed new player life.
    const TWeakObjectPtr<ARedFactionBrowserPlayerController> TailSelf = this;
    const TWeakObjectPtr<ARedFactionBrowserCharacter> TailBody = FreshRespawnCharacter;
    const TWeakObjectPtr<ARedFactionBrowserCharacter> TailPrevious = BrowserCharacter;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> TailLevel = LevelActor;
    if (!TailSelf.IsValid() || IsActorBeingDestroyed() || !TailBody.IsValid() || !TailLevel.IsValid()) return false;
    const uint64 TailSerial = TailBody->GetCorpsePresentationOperationSerial();
    const int64 TailGeneration = TailLevel->GetImportedLevelGeneration();
    const uint64 TailPublication = TailLevel->GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform TailFrame = TailLevel->GetActorTransform();
    FPlayerCorpseControllerContext TailContext;
    if (!TailContext.Capture(this)) return false;
    const auto PureTail = [&]()
    {
        return TailSelf.IsValid() && !IsActorBeingDestroyed() && TailContext.PureCurrent() &&
            TailBody.IsValid() && !TailBody->IsActorBeingDestroyed() && GetPawn() == TailBody.Get() &&
            TailBody->GetController() == this && TailBody->GetOwner() == this &&
            TailBody->GetPlayerState<APlayerState>() == TailContext.PlayerRaw &&
            TailBody->GetCorpsePresentationOperationSerial() == TailSerial &&
            TailLevel.IsValid() && !TailLevel->IsActorBeingDestroyed() &&
            TailLevel->GetImportedLevelGeneration() == TailGeneration &&
            TailLevel->GetImportedRuntimeGeometryPublicationEpoch() == TailPublication &&
            TailLevel->GetActorTransform().Equals(TailFrame, 0.0);
    };
    const auto CurrentTail = [&]()
    {
        return PureTail() && TailLevel->GetWorld() == TailContext.World.Get() &&
            TailContext.Current() && PureTail();
    };
    if (!CurrentTail()) return false;
    if (bInitialMultiplayerSpawn)
    {
        if (TailPrevious.IsValid())
        {
            BrowserCharacter->Destroy();
        }
    }
    else if (TailPrevious.IsValid() && BrowserCharacter->IsDeathPresentationFinalized())
    {
        // Preserve a deferred handoff until its owned endpoint completes.
        PendingPlayerDeathBodies.AddUnique(BrowserCharacter);
        RetireRespawnedPlayerBody(BrowserCharacter);
    }
    else if (TailPrevious.IsValid())
    {
        // Fresh possession does not end the old body's death action. The
        // authority keeps updating it until the normal death finalizer runs.
        PendingPlayerDeathBodies.AddUnique(BrowserCharacter);
    }

    if (!CurrentTail()) return false;
    bPlayerDeathObserved = false;
    bPlayerRespawnRequestPending = false;
    PlayerRespawnAllowedTimeSeconds = 0.0;

    if (!IsLocalController())
    {
        ClientApplyPlayerRespawn(
            LevelActor,
            LevelActor->GetImportedLevelGeneration());
    }

    if (!CurrentTail()) return false;
    FreshRespawnCharacter->PresentMultiplayerEntityCreate(LevelActor);
    if (!CurrentTail()) return false;
    if (bInitialMultiplayerSpawn)
    {
        ClientSetRotation(SpawnRotation, true);
        if (!CurrentTail()) return false;
    }
    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Respawned multiplayer player %s at candidate=%d location=%s character=%d."),
        *GetNameSafe(FreshRespawnCharacter),
        RespawnIndex,
        *FreshRespawnCharacter->GetActorLocation().ToCompactString(),
        PlayerSelectedCharacterIndex);
    return true;
}

void ARedFactionBrowserPlayerController::TickPendingPlayerDeathBodies()
{
    const TWeakObjectPtr<ARedFactionBrowserPlayerController> Self = this;
    if (!HasAuthority() || IsActorBeingDestroyed() || bMovieRuntimeEnded ||
        bPlayerCorpseCleanupActive || bPlayerCorpseRetirementActive) return;
    struct FCapturedPendingBody
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Body;
        uint64 Serial = 0;
    };
    TArray<FCapturedPendingBody> Pending;
    for (const auto& Entry : PendingPlayerDeathBodies)
        Pending.Add({Entry, Entry.IsValid() ? Entry->GetCorpsePresentationOperationSerial() : 0});
    const uint64 SpawnRevision = AuthoredSpawnRevision;
    uint64 Sequence = PlayerCorpseCleanupSequence;
    FPlayerCorpseControllerContext Context;
    if (!Context.Capture(this)) return;
    const auto Current = [&]()
    {
        return Self.IsValid() && !IsActorBeingDestroyed() && !bMovieRuntimeEnded &&
            Context.Current() && Self.IsValid() && !IsActorBeingDestroyed() && !bMovieRuntimeEnded &&
            PlayerCorpseCleanupSequence == Sequence && AuthoredSpawnRevision == SpawnRevision;
    };
    for (const auto& Record : Pending)
    {
        const auto& Entry = Record.Body;
        if (!Current() || bPlayerCorpseCleanupActive || bPlayerCorpseRetirementActive) return;
        ARedFactionBrowserCharacter* Body = Entry.Get();
        if (!Entry.IsValid() || Body->GetCorpsePresentationOperationSerial() != Record.Serial)
        {
            PendingPlayerDeathBodies.RemoveAllSwap([&](const auto& Item) { return Item == Entry; });
        }
        else if (Body->IsDeathPresentationFinalized() && !Body->GetController())
        {
            // The endpoint starts one controller operation. A callback that
            // supersedes it must not let this traversal adopt a new session.
            const bool Completed = RetireRespawnedPlayerBody(Body);
            if (++Sequence == 0) ++Sequence;
            if (!Current()) return;
            if (Completed)
                PendingPlayerDeathBodies.RemoveAllSwap([&](const auto& Item) { return Item == Entry; });
        }
    }
}

bool ARedFactionBrowserPlayerController::RetireRespawnedPlayerBody(
    ARedFactionBrowserCharacter* BrowserCharacter)
{
    const TWeakObjectPtr<ARedFactionBrowserPlayerController> Self = this;
    const TWeakObjectPtr<ARedFactionBrowserCharacter> Source = BrowserCharacter;
    if (!HasAuthority() || IsActorBeingDestroyed() || bMovieRuntimeEnded || bPlayerCorpseRetirementActive ||
        bPlayerCorpseCleanupActive || !Source.IsValid()) return false;
    if (++PlayerCorpseCleanupSequence == 0) ++PlayerCorpseCleanupSequence;
    const uint64 Sequence = PlayerCorpseCleanupSequence;
    const uint64 SpawnRevision = AuthoredSpawnRevision;
    bPlayerCorpseRetirementActive = true;
    ON_SCOPE_EXIT
    {
        if (Self.IsValid() && PlayerCorpseCleanupSequence == Sequence)
            bPlayerCorpseRetirementActive = false;
    };
    FPlayerCorpseControllerContext Context;
    AActor* ExpectedOwner = BrowserCharacter->GetOwner();
    uint64 SourceSerial = BrowserCharacter->GetCorpsePresentationOperationSerial();
    if ((ExpectedOwner && ExpectedOwner != this) || !Context.Capture(this) || !Source.IsValid()) return false;
    const auto PureSource = [&]()
    {
        return Self.IsValid() && !IsActorBeingDestroyed() && !bMovieRuntimeEnded && Context.PureCurrent() &&
            PlayerCorpseCleanupSequence == Sequence && AuthoredSpawnRevision == SpawnRevision &&
            Source.IsValid() && !BrowserCharacter->IsActorBeingDestroyed() &&
            !BrowserCharacter->GetController() && BrowserCharacter != GetPawn() &&
            BrowserCharacter->GetOwner() == ExpectedOwner && BrowserCharacter->IsCombatDead() &&
            BrowserCharacter->IsDeathPresentationFinalized() &&
            BrowserCharacter->GetCorpsePresentationOperationSerial() == SourceSerial;
    };
    const auto Current = [&]()
    {
        return PureSource() && BrowserCharacter->GetWorld() == Context.World.Get() &&
            Context.Current() && PureSource();
    };
    if (!Current()) return false;
    PendingPlayerDeathBodies.AddUnique(Source);
    if (!BrowserCharacter->FinalizeDeathPresentationForRespawn()) return false;
    if (!Source.IsValid()) return false;
    SourceSerial = BrowserCharacter->GetCorpsePresentationOperationSerial();
    if (!Current()) return false;
    bool Interrupted = false;
    ARedFactionBrowserCharacter* Corpse = BrowserCharacter->SpawnDedicatedMultiplayerCorpse(&Interrupted);
    if (!Source.IsValid()) return false;
    SourceSerial = BrowserCharacter->GetCorpsePresentationOperationSerial();
    if (Interrupted || !Current()) return false;
    if (Corpse)
    {
        const TWeakObjectPtr<ARedFactionBrowserCharacter> CorpseOwner = Corpse;
        if (!CorpseOwner.IsValid() || Corpse->IsActorBeingDestroyed()) return false;
        const uint64 CorpseSerial = Corpse->GetCorpsePresentationOperationSerial();
        const auto PureCorpse = [&]()
        {
            return PureSource() && CorpseOwner.IsValid() && !Corpse->IsActorBeingDestroyed() &&
                !Corpse->GetController() && !Corpse->GetOwner() && Corpse != GetPawn() && Corpse->IsMultiplayerCorpse() &&
                BrowserCharacter->GetRetainedDeathCorpseActor() == Corpse &&
                Corpse->GetCorpsePresentationOperationSerial() == CorpseSerial;
        };
        if (!PureCorpse() || Corpse->GetWorld() != Context.World.Get() ||
            !Context.Current() || !PureCorpse()) return false;
        RetainedPlayerCorpses.AddUnique(CorpseOwner);
        PendingPlayerDeathBodies.RemoveAllSwap([&](const auto& Item) { return Item == Source; });
        if (!BrowserCharacter->Destroy())
        {
            if (Current()) PendingPlayerDeathBodies.AddUnique(Source);
            return false;
        }
        return Self.IsValid() && Context.PureCurrent() && PlayerCorpseCleanupSequence == Sequence;
    }
    // In-place conversion is the existing host presentation adapter, not RF's
    // allocation-failure behavior. An interrupted prefix never enters it.
    const bool Converted = BrowserCharacter->ConvertToMultiplayerCorpse(&Interrupted);
    if (!Source.IsValid()) return false;
    SourceSerial = BrowserCharacter->GetCorpsePresentationOperationSerial();
    ExpectedOwner = nullptr;
    if (Interrupted || !Converted || !Current() || !BrowserCharacter->IsMultiplayerCorpse()) return false;
    RetainedPlayerCorpses.AddUnique(Source);
    PendingPlayerDeathBodies.RemoveAllSwap([&](const auto& Item) { return Item == Source; });
    // Preserve this completed conversion even if the fade's callbacks replace
    // the owner. Never retry conversion or destroy a partially adopted corpse.
    BrowserCharacter->BeginDecodedCorpseRetirement();
    return Self.IsValid() && Context.PureCurrent() && PlayerCorpseCleanupSequence == Sequence;
}

void ARedFactionBrowserPlayerController::ServerRequestPlayerRespawn_Implementation(
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration,
    const int32 RequestedCharacterIndex)
{
    const ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    const UWorld* World = GetWorld();
    const ARedFactionImportedLevelActor* ActiveLevelActor =
        ResolveGameplayImportedLevelActor();
    const bool bForceRespawn =
        RequestedLevelActor && RequestedLevelActor->bForcePlayerRespawn;
    if (!BrowserCharacter ||
        !World ||
        RequestedLevelActor != ActiveLevelActor ||
        !IsImportedLevelRpcGenerationValid(
            RequestedLevelActor && RequestedLevelActor->IsImportedLevelReadyForNetworkGameplay(),
            RequestedLevelActor ? RequestedLevelActor->GetImportedLevelGeneration() : 0,
            RequestedLevelGeneration) ||
        !IsMultiplayerLevelConnectionReady(
            RequestedLevelActor,
            RequestedLevelGeneration) ||
        !IsRetailRespawnAdmissionReady(
            BrowserCharacter->IsDeathPresentationFinalized(),
            World->GetTimeSeconds(),
            BrowserCharacter->GetCombatDeathTimeSeconds(),
            bForceRespawn))
    {
        bPlayerRespawnRequestPending = false;
        ClientRejectPlayerRespawnRequest();
        return;
    }

    PlayerSelectedCharacterIndex = RequestedCharacterIndex;
    if (ARedFactionMultiplayerPlayerState* MultiplayerPlayerState =
            GetPlayerState<ARedFactionMultiplayerPlayerState>())
    {
        if (!MultiplayerPlayerState->SetSelectedMultiplayerCharacter(
                PlayerSelectedCharacterIndex))
        {
            bPlayerRespawnRequestPending = false;
            ClientRejectPlayerRespawnRequest();
            return;
        }
        PlayerSelectedCharacterIndex =
            MultiplayerPlayerState->GetSelectedMultiplayerCharacter();
    }
    bPlayerRespawnRequestPending = true;
    if (!PerformPlayerRespawn(RequestedLevelActor))
    {
        bPlayerRespawnRequestPending = false;
        ClientRejectPlayerRespawnRequest();
    }
}

void ARedFactionBrowserPlayerController::ClientRejectPlayerRespawnRequest_Implementation()
{
    bPlayerRespawnRequestPending = false;
}

void ARedFactionBrowserPlayerController::ClientApplyPlayerRespawn_Implementation(
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration)
{
    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    ARedFactionImportedLevelActor* ActiveLevelActor = ResolveGameplayImportedLevelActor();
    const bool bContextValid =
        RequestedLevelActor &&
        RequestedLevelActor == ActiveLevelActor &&
        RequestedLevelActor->GetWorld() == GetWorld() &&
        IsImportedLevelRpcGenerationValid(
            RequestedLevelActor->IsImportedLevelReadyForNetworkGameplay(),
            RequestedLevelActor->GetImportedLevelGeneration(),
            RequestedLevelGeneration);
    const ERedFactionClientRespawnAckDecision AckDecision =
        ResolveClientRespawnAckDecision(
            bContextValid,
            BrowserCharacter != nullptr,
            !BrowserCharacter || BrowserCharacter->IsCombatDead());
    if (AckDecision == ERedFactionClientRespawnAckDecision::Reject)
    {
        bPlayerRespawnRequestPending = false;
        return;
    }
    if (AckDecision ==
        ERedFactionClientRespawnAckDecision::AwaitFreshPossession)
    {
        // Controller-channel delivery can precede the fresh pawn's actor
        // channel. Keep the request latched so the old corpse cannot submit a
        // duplicate packet 14; AcknowledgePossession commits the transition.
        return;
    }

    // The authority-owned CharacterMovement stream and combat snapshot own
    // transform and inventory state. This acknowledgement only retires local
    // state after possession has converged on a living fresh body.
    SynchronizeRespawnLifecycleWithPawn(BrowserCharacter);
    ApplyPlayerDeveloperTogglesToPawn();
}

bool ARedFactionBrowserPlayerController::DispatchWeaponFire(
    const bool bAltFire,
    AActor* RequestedHomingTarget,
    ARedFactionImportedLevelActor* RequestedLevelActor)
{
    if (PendingImportedAIStartup) return false;

    ARedFactionImportedLevelActor* LevelActor = IsValid(RequestedLevelActor)
        ? RequestedLevelActor
        : ResolveGameplayImportedLevelActor();
    if (ResolveWeaponFireExecutionRole(HasAuthority()) ==
        ERedFactionWeaponFireExecutionRole::OwningClientPrediction)
    {
        return PredictWeaponFireTrigger(bAltFire, LevelActor);
    }

    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(bAltFire, RuntimeProfile);
    }

    // RF stores one armed primary burst counter on the entity. Held-input
    // updates cannot start another fire sequence while those rounds are pending.
    if (bWeaponBurstActive)
    {
        return false;
    }

    if (!IsWeaponBurstModeSelected(RuntimeProfile, bAltFire))
    {
        return DispatchWeaponFireRound(
            bAltFire,
            false,
            RequestedHomingTarget,
            LevelActor);
    }

    const int32 BurstRoundCount = ResolveWeaponBurstRoundCount(RuntimeProfile, bAltFire);
    bWeaponBurstActive = true;
    bWeaponBurstAltMode = bAltFire;
    WeaponBurstRoundsRemaining = FMath::Max(BurstRoundCount - 1, 0);
    WeaponBurstDelaySeconds = ResolveWeaponBurstRoundDelay(RuntimeProfile, bAltFire);
    ActiveWeaponBurstName = RuntimeProfile.WeaponName;
    ActiveWeaponBurstLevelActor = LevelActor;
    ActiveWeaponBurstLevelGeneration = LevelActor
        ? LevelActor->GetImportedLevelGeneration()
        : 0;
    ActiveWeaponBurstHomingTarget = RequestedHomingTarget;

    const bool bFirstRoundFired = DispatchWeaponFireRound(
        bAltFire,
        false,
        RequestedHomingTarget,
        LevelActor);
    if (!bFirstRoundFired || WeaponBurstRoundsRemaining <= 0)
    {
        CancelActiveWeaponBurst();
        return bFirstRoundFired;
    }

    const UWorld* World = GetWorld();
    NextWeaponBurstRoundTimeSeconds =
        (World ? World->GetTimeSeconds() : 0.0) +
        static_cast<double>(WeaponBurstDelaySeconds);
    return true;
}

bool ARedFactionBrowserPlayerController::DispatchWeaponFireRound(
    const bool bAltFire,
    const bool bBurstContinuation,
    AActor* RequestedHomingTarget,
    ARedFactionImportedLevelActor* RequestedLevelActor)
{
    if (!HasAuthority())
    {
        // Owning clients use PredictWeaponFireTrigger/PredictionBurst. Keeping
        // networking out of this round function makes continuation RPCs
        // structurally impossible.
        return false;
    }

    ARedFactionImportedLevelActor* LevelActor = IsValid(RequestedLevelActor)
        ? RequestedLevelActor
        : ResolveGameplayImportedLevelActor();
    return HandleGeomodFireInternal(
        bAltFire,
        LevelActor,
        bBurstContinuation,
        RequestedHomingTarget);
}

bool ARedFactionBrowserPlayerController::PredictWeaponFireTrigger(
    const bool bAltFire,
    ARedFactionImportedLevelActor* RequestedLevelActor)
{
    const ERedFactionWeaponFireExecutionRole ExecutionRole =
        ResolveWeaponFireExecutionRole(HasAuthority());
    UWorld* World = GetWorld();
    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (ExecutionRole != ERedFactionWeaponFireExecutionRole::OwningClientPrediction ||
        !World ||
        !BrowserCharacter ||
        BrowserCharacter->IsCombatDead() ||
        !IsValid(RequestedLevelActor) ||
        RequestedLevelActor->GetWorld() != World ||
        !RequestedLevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        RequestedLevelActor->GetImportedLevelGeneration() <= 0 ||
        bPredictedWeaponBurstActive)
    {
        return false;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    BrowserCharacter->GetEquippedWeaponRuntimeProfile(bAltFire, RuntimeProfile);
    if (bAltFire &&
        (!RuntimeProfile.bSupportsAltFire ||
         RuntimeProfile.bAltZoom ||
         RuntimeProfile.bHasScanner ||
         RuntimeProfile.bAltCustomMode))
    {
        return false;
    }

    if (!PredictWeaponFireRound(bAltFire, false))
    {
        return false;
    }

    switch (ResolvePredictedRemoteChargeTransition(RuntimeProfile))
    {
    case ERedFactionPredictedRemoteChargeTransition::SelectBaseWeapon:
        ApplyRemoteChargeWeaponMode(false);
        break;
    case ERedFactionPredictedRemoteChargeTransition::SelectDetonator:
        ApplyRemoteChargeWeaponMode(true);
        break;
    case ERedFactionPredictedRemoteChargeTransition::None:
    default:
        break;
    }

    if (ShouldSendWeaponFireTriggerRpc(ExecutionRole, false))
    {
        ServerHandleGeomodFire(
            bAltFire,
            RequestedLevelActor,
            RequestedLevelActor->GetImportedLevelGeneration());
    }

    if (!IsWeaponBurstModeSelected(RuntimeProfile, bAltFire))
    {
        return true;
    }

    const int32 BurstRoundCount = ResolveWeaponBurstRoundCount(RuntimeProfile, bAltFire);
    PredictedWeaponBurstRoundsRemaining = FMath::Max(BurstRoundCount - 1, 0);
    if (PredictedWeaponBurstRoundsRemaining <= 0)
    {
        return true;
    }

    bPredictedWeaponBurstActive = true;
    bPredictedWeaponBurstAltMode = bAltFire;
    PredictedWeaponBurstDelaySeconds = ResolveWeaponBurstRoundDelay(RuntimeProfile, bAltFire);
    PredictedWeaponBurstName = RuntimeProfile.WeaponName;
    NextPredictedWeaponBurstRoundTimeSeconds =
        World->GetTimeSeconds() + static_cast<double>(PredictedWeaponBurstDelaySeconds);
    return true;
}

bool ARedFactionBrowserPlayerController::PredictWeaponFireRound(
    const bool bAltFire,
    const bool bBurstContinuation)
{
    if (HasAuthority())
    {
        return false;
    }

    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!BrowserCharacter || BrowserCharacter->IsCombatDead())
    {
        return false;
    }

    FRedFactionWeaponRuntimeProfile PredictedProfile;
    FString PredictionError;
    if (!BrowserCharacter->ConsumeEquippedWeaponFireCost(
            bAltFire,
            &PredictedProfile,
            PredictionError,
            bBurstContinuation))
    {
        if (!PredictionError.IsEmpty())
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Client weapon prediction blocked: %s"),
                *PredictionError);
        }
        return false;
    }

    BrowserCharacter->NotifyPrimaryFire(bAltFire, bBurstContinuation);
    return true;
}

void ARedFactionBrowserPlayerController::TickPredictedWeaponBurst(
    const double CurrentTimeSeconds,
    ARedFactionBrowserCharacter* BrowserCharacter)
{
    if (!bPredictedWeaponBurstActive)
    {
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(
            bPredictedWeaponBurstAltMode,
            RuntimeProfile);
    }
    if (HasAuthority() ||
        !BrowserCharacter ||
        BrowserCharacter->IsCombatDead() ||
        PredictedWeaponBurstRoundsRemaining <= 0 ||
        !PredictedWeaponBurstName.Equals(RuntimeProfile.WeaponName, ESearchCase::IgnoreCase) ||
        !IsWeaponBurstModeSelected(RuntimeProfile, bPredictedWeaponBurstAltMode))
    {
        CancelPredictedWeaponBurst();
        return;
    }

    if (CurrentTimeSeconds + KINDA_SMALL_NUMBER < NextPredictedWeaponBurstRoundTimeSeconds)
    {
        return;
    }

    if (!PredictWeaponFireRound(bPredictedWeaponBurstAltMode, true))
    {
        CancelPredictedWeaponBurst();
        return;
    }

    --PredictedWeaponBurstRoundsRemaining;
    if (PredictedWeaponBurstRoundsRemaining <= 0)
    {
        CancelPredictedWeaponBurst();
        return;
    }

    NextPredictedWeaponBurstRoundTimeSeconds =
        CurrentTimeSeconds +
        static_cast<double>(FMath::Max(PredictedWeaponBurstDelaySeconds, 0.0f));
}

void ARedFactionBrowserPlayerController::CancelPredictedWeaponBurst()
{
    bPredictedWeaponBurstActive = false;
    bPredictedWeaponBurstAltMode = false;
    PredictedWeaponBurstRoundsRemaining = 0;
    PredictedWeaponBurstDelaySeconds = 0.0f;
    NextPredictedWeaponBurstRoundTimeSeconds = 0.0;
    PredictedWeaponBurstName.Reset();
}

void ARedFactionBrowserPlayerController::TickActiveWeaponBurst(
    const double CurrentTimeSeconds,
    ARedFactionBrowserCharacter* BrowserCharacter)
{
    if (!bWeaponBurstActive)
    {
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(bWeaponBurstAltMode, RuntimeProfile);
    }
    const bool bWeaponChanged =
        !BrowserCharacter ||
        !ActiveWeaponBurstName.Equals(RuntimeProfile.WeaponName, ESearchCase::IgnoreCase) ||
        !IsWeaponBurstModeSelected(RuntimeProfile, bWeaponBurstAltMode);
    const bool bCharacterDead =
        BrowserCharacter &&
        BrowserCharacter->MaximumLife > 0.0f &&
        BrowserCharacter->CurrentLife <= 0.0f;
    ARedFactionImportedLevelActor* BurstLevelActor =
        ActiveWeaponBurstLevelActor.Get();
    const bool bLevelGenerationChanged =
        !IsValid(BurstLevelActor) ||
        !BurstLevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        BurstLevelActor->GetImportedLevelGeneration() !=
            ActiveWeaponBurstLevelGeneration;
    if (bWeaponChanged ||
        bCharacterDead ||
        bLevelGenerationChanged ||
        WeaponBurstRoundsRemaining <= 0)
    {
        if ((bWeaponChanged || bCharacterDead || bLevelGenerationChanged) &&
            BrowserCharacter)
        {
            BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        }
        CancelActiveWeaponBurst();
        return;
    }

    if (CurrentTimeSeconds + KINDA_SMALL_NUMBER < NextWeaponBurstRoundTimeSeconds)
    {
        return;
    }

    if (!DispatchWeaponFireRound(
            bWeaponBurstAltMode,
            true,
            ActiveWeaponBurstHomingTarget.Get(),
            ActiveWeaponBurstLevelActor.Get()))
    {
        // Ammo depletion, reload, death, or a retired level terminates the
        // server-owned sequence instead of continuing a client-shaped burst.
        if (BrowserCharacter)
        {
            BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        }
        CancelActiveWeaponBurst();
        return;
    }
    --WeaponBurstRoundsRemaining;
    if (WeaponBurstRoundsRemaining <= 0)
    {
        if (BrowserCharacter)
        {
            // End the owning client's presentation clock and deliver the
            // final authoritative clip even if its local frame cadence lagged.
            BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        }
        CancelActiveWeaponBurst();
        return;
    }

    NextWeaponBurstRoundTimeSeconds =
        CurrentTimeSeconds + static_cast<double>(FMath::Max(WeaponBurstDelaySeconds, 0.0f));
}

void ARedFactionBrowserPlayerController::CancelActiveWeaponBurst()
{
    bWeaponBurstActive = false;
    bWeaponBurstAltMode = false;
    WeaponBurstRoundsRemaining = 0;
    WeaponBurstDelaySeconds = 0.0f;
    NextWeaponBurstRoundTimeSeconds = 0.0;
    ActiveWeaponBurstName.Reset();
    ActiveWeaponBurstLevelActor.Reset();
    ActiveWeaponBurstLevelGeneration = 0;
    ActiveWeaponBurstHomingTarget.Reset();
}

void ARedFactionBrowserPlayerController::HandleAuthoritativeWeaponFireRejection()
{
    CancelPredictedWeaponBurst();
}

void ARedFactionBrowserPlayerController::TickAuthoritativeWeaponAltLock(
    const double CurrentTimeSeconds,
    ARedFactionBrowserCharacter* BrowserCharacter)
{
    if (!bAuthoritativeWeaponAltLockActive)
    {
        return;
    }

    if (!IsWeaponAltLockContextValid(
            AuthoritativeWeaponAltLockLevelActor.Get(), AuthoritativeWeaponAltLockLevelGeneration))
    {
        ResetAuthoritativeWeaponAltLockState();
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(true, RuntimeProfile);
    }
    if (!BrowserCharacter ||
        BrowserCharacter->IsCombatDead() ||
        !RuntimeProfile.bSupportsAltFire ||
        !RuntimeProfile.bAltLock ||
        !RuntimeProfile.WeaponName.Equals(
            AuthoritativeWeaponAltLockWeaponName,
            ESearchCase::IgnoreCase))
    {
        ResetAuthoritativeWeaponAltLockState();
        return;
    }

    if (CurrentTimeSeconds + static_cast<double>(KINDA_SMALL_NUMBER) >=
        NextAuthoritativeWeaponAltLockScanTimeSeconds)
    {
        AActor* NewTarget = FindBestWeaponAltLockTarget(BrowserCharacter);
        if (NewTarget != AuthoritativeWeaponAltLockTarget.Get())
        {
            AuthoritativeWeaponAltLockTarget = NewTarget;
            bAuthoritativeWeaponAltLockReady = false;
            AuthoritativeWeaponAltLockTargetStartTimeSeconds = IsValid(NewTarget)
                ? CurrentTimeSeconds
                : -1.0;
        }
        NextAuthoritativeWeaponAltLockScanTimeSeconds =
            CurrentTimeSeconds + RetailRocketLockScanIntervalSeconds;
    }

    if (!bAuthoritativeWeaponAltLockReady &&
        IsRetailRocketLockReady(
            AuthoritativeWeaponAltLockTarget.IsValid(),
            AuthoritativeWeaponAltLockTargetStartTimeSeconds,
            CurrentTimeSeconds))
    {
        bAuthoritativeWeaponAltLockReady = true;
        ClientConfirmWeaponAltLockReady(
            AuthoritativeWeaponAltLockRequestId, AuthoritativeWeaponAltLockTarget.Get());
    }
}

void ARedFactionBrowserPlayerController::ResetAuthoritativeWeaponAltLockState()
{
    AuthoritativeWeaponAltLockRequestId = 0;
    AuthoritativeWeaponAltLockLevelActor.Reset();
    AuthoritativeWeaponAltLockLevelGeneration = 0;
    bAuthoritativeWeaponAltLockActive = false;
    bAuthoritativeWeaponAltLockReady = false;
    AuthoritativeWeaponAltLockTargetStartTimeSeconds = -1.0;
    NextAuthoritativeWeaponAltLockScanTimeSeconds = 0.0;
    AuthoritativeWeaponAltLockWeaponName.Reset();
    AuthoritativeWeaponAltLockTarget.Reset();
}

AActor* ARedFactionBrowserPlayerController::ResolveAuthoritativeWeaponHomingTarget(
    const ARedFactionBrowserCharacter* BrowserCharacter,
    const FRedFactionWeaponRuntimeProfile& WeaponProfile) const
{
    if (!BrowserCharacter ||
        !WeaponProfile.bAltLock ||
        !bAuthoritativeWeaponAltLockActive ||
        !bAuthoritativeWeaponAltLockReady ||
        !WeaponProfile.WeaponName.Equals(
            AuthoritativeWeaponAltLockWeaponName,
            ESearchCase::IgnoreCase))
    {
        return nullptr;
    }

    AActor* LockedTarget = AuthoritativeWeaponAltLockTarget.Get();
    return IsValid(LockedTarget) &&
        FindBestWeaponAltLockTarget(BrowserCharacter) == LockedTarget
        ? LockedTarget
        : nullptr;
}

void ARedFactionBrowserPlayerController::ScheduleNextHeldFireAttempt(
    const bool bAltFire,
    const ARedFactionBrowserCharacter* BrowserCharacter)
{
    const UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(bAltFire, RuntimeProfile);
    }
    const float CooldownSeconds = bAltFire
        ? RuntimeProfile.AltCooldownSeconds
        : RuntimeProfile.PrimaryCooldownSeconds;
    const double NextAttemptTimeSeconds =
        World->GetTimeSeconds() + FMath::Max(static_cast<double>(CooldownSeconds), 1.0 / 120.0);
    if (bAltFire)
    {
        NextHeldAltFireAttemptTimeSeconds = NextAttemptTimeSeconds;
    }
    else
    {
        NextHeldPrimaryFireAttemptTimeSeconds = NextAttemptTimeSeconds;
    }
}

void ARedFactionBrowserPlayerController::ServerHandleGeomodFire_Implementation(
    const bool bAltFire,
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration)
{
    UWorld* World = GetWorld();
    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!HasAuthority() ||
        !World ||
        !BrowserCharacter ||
        BrowserCharacter->GetWorld() != World)
    {
        return;
    }

    if (BrowserCharacter->IsCombatDead() ||
        !IsValid(RequestedLevelActor) ||
        RequestedLevelActor->GetWorld() != World ||
        !IsImportedLevelGameplayRpcValid(
            RequestedLevelActor == ResolveGameplayImportedLevelActor(),
            RequestedLevelActor->IsImportedLevelReadyForNetworkGameplay(),
            RequestedLevelActor->GetImportedLevelGeneration(),
            RequestedLevelGeneration,
            IsMultiplayerLevelConnectionReady(
                RequestedLevelActor,
                RequestedLevelGeneration)))
    {
        UE_LOG(
            LogRedFactionBrowser,
            Verbose,
            TEXT("Server rejected weapon trigger context requested_generation=%lld current_generation=%lld dead=%s."),
            static_cast<long long>(RequestedLevelGeneration),
            static_cast<long long>(IsValid(RequestedLevelActor)
                ? RequestedLevelActor->GetImportedLevelGeneration() : INDEX_NONE),
            BrowserCharacter->IsCombatDead() ? TEXT("true") : TEXT("false"));
        BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    BrowserCharacter->GetEquippedWeaponRuntimeProfile(bAltFire, RuntimeProfile);
    if (bAltFire && RuntimeProfile.bAltLock)
    {
        TickAuthoritativeWeaponAltLock(World->GetTimeSeconds(), BrowserCharacter);
    }
    AActor* AuthoritativeHomingTarget = bAltFire
        ? ResolveAuthoritativeWeaponHomingTarget(BrowserCharacter, RuntimeProfile)
        : nullptr;
    const ERedFactionAuthoritativeFireAdmission Admission =
        ResolveAuthoritativeFireAdmission(
            RuntimeProfile,
            bAltFire,
            bWeaponBurstActive,
            AuthoritativeHomingTarget != nullptr);
    if (IsRetailWeaponSelectorInputGateActive(
            static_cast<double>(World->GetTimeSeconds()),
            WeaponSelectorInputGateExpirationTimeSeconds))
    {
        BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        return;
    }
    if (Admission != ERedFactionAuthoritativeFireAdmission::Admit)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Verbose,
            TEXT("Server rejected weapon trigger weapon=%s alt=%s admission=%d."),
            RuntimeProfile.WeaponName.IsEmpty() ? TEXT("<none>") : *RuntimeProfile.WeaponName,
            bAltFire ? TEXT("true") : TEXT("false"),
            static_cast<int32>(Admission));
        BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        return;
    }

    const bool bDispatched = DispatchWeaponFire(
            bAltFire,
            AuthoritativeHomingTarget,
            RequestedLevelActor);
    if (!bDispatched)
    {
        BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        return;
    }

    if (bAltFire && RuntimeProfile.bAltLock)
    {
        ResetAuthoritativeWeaponAltLockState();
    }
}

void ARedFactionBrowserPlayerController::ServerSetUnrealGeoDestructionPipeline_Implementation(
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration,
    const EUnrealGeoDestructionPipeline NewPipeline)
{
    if (!HasAuthority() ||
        !IsValid(RequestedLevelActor) ||
        RequestedLevelActor->GetWorld() != GetWorld() ||
        RequestedLevelActor != ResolveGameplayImportedLevelActor() ||
        !RequestedLevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        RequestedLevelActor->GetImportedLevelGeneration() != RequestedLevelGeneration ||
        !IsMultiplayerLevelConnectionReady(
            RequestedLevelActor,
            RequestedLevelGeneration) ||
        (NewPipeline != EUnrealGeoDestructionPipeline::Original &&
            NewPipeline != EUnrealGeoDestructionPipeline::Unreal))
    {
        return;
    }

    UnrealGeoDestructionPipeline = NewPipeline;
    bUnrealGeoPipelineSelectionPendingServer = false;
    RequestedLevelActor->SetUnrealGeoDestructionPipeline(NewPipeline);
}

void ARedFactionBrowserPlayerController::ServerSetWeaponAltLockActive_Implementation(
    const bool bActive, const uint32 RequestId,
    ARedFactionImportedLevelActor* LevelActor, const int64 Generation)
{
    if (!HasAuthority())
    {
        return;
    }

    if (!bActive && RequestId != AuthoritativeWeaponAltLockRequestId) { return; }
    ResetAuthoritativeWeaponAltLockState();
    if (!bActive || RequestId == 0 || !IsWeaponAltLockContextValid(LevelActor, Generation))
    {
        return;
    }

    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!BrowserCharacter || BrowserCharacter->IsCombatDead())
    {
        return;
    }

    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    BrowserCharacter->GetEquippedWeaponRuntimeProfile(true, RuntimeProfile);
    if (!RuntimeProfile.bSupportsAltFire || !RuntimeProfile.bAltLock)
    {
        return;
    }

    AuthoritativeWeaponAltLockRequestId = RequestId;
    AuthoritativeWeaponAltLockLevelActor = LevelActor;
    AuthoritativeWeaponAltLockLevelGeneration = Generation;
    bAuthoritativeWeaponAltLockActive = true;
    AuthoritativeWeaponAltLockWeaponName = RuntimeProfile.WeaponName;
    NextAuthoritativeWeaponAltLockScanTimeSeconds = 0.0;
}

void ARedFactionBrowserPlayerController::ClientConfirmWeaponAltLockReady_Implementation(
    const uint32 RequestId, AActor* Target)
{
    // A cancelled or superseded hold must not inherit a delayed ready reply.
    if (bWeaponAltLockActive && RequestId == WeaponAltLockRequestId && IsValid(Target) &&
        IsWeaponAltLockContextValid(WeaponAltLockLevelActor.Get(), WeaponAltLockLevelGeneration))
    {
        ConfirmedWeaponAltLockTarget = Target;
    }
}

void ARedFactionBrowserPlayerController::ServerSetContinuousWeaponFireActive_Implementation(
    const bool bAltFire,
    const bool bActive)
{
    if (!HasAuthority())
    {
        return;
    }

    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!BrowserCharacter)
    {
        return;
    }

    if (!bActive)
    {
        if (BrowserCharacter->IsContinuousWeaponFireActiveForMode(bAltFire))
        {
            BrowserCharacter->NotifyWeaponFireInputReleased(bAltFire);
        }
        return;
    }

    if (BrowserCharacter->IsCombatDead())
    {
        BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
        return;
    }

    BrowserCharacter->NotifyWeaponFireInputStarted(bAltFire);
    if (!BrowserCharacter->IsContinuousWeaponFireActiveForMode(bAltFire))
    {
        // The character performs the decoded action/reload/mode admission.
        // Publish its inactive state so an owning client's held-start
        // prediction cannot survive a server rejection.
        BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection(true);
    }
}

void ARedFactionBrowserPlayerController::ApplyRemoteChargeWeaponMode(const bool bUseDetonator)
{
    if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        FString ModeError;
        if (!BrowserCharacter->SelectRemoteChargeWeaponMode(bUseDetonator, ModeError) && !ModeError.IsEmpty())
        {
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Remote Charge mode switch ignored: %s"), *ModeError);
        }
    }

}

void ARedFactionBrowserPlayerController::HandleSceneInteract()
{
    if (IsAnyMenuVisible())
    {
        return;
    }

    ARedFactionImportedLevelActor* LevelActor = ResolveGameplayImportedLevelActor();
    if (!LevelActor || !IsValid(LevelActor))
    {
        return;
    }

    if (!HasAuthority())
    {
        ServerHandleSceneInteract(
            LevelActor,
            LevelActor->GetImportedLevelGeneration());
        return;
    }

    HandleSceneInteractForLevel(LevelActor);
}

ARedFactionImportedLevelActor*
ARedFactionBrowserPlayerController::ResolveGameplayImportedLevelActor() const
{
    UWorld* World = GetWorld();
    if (World)
    {
        if (const ARedFactionMultiplayerGameState* MultiplayerGameState =
                World->GetGameState<ARedFactionMultiplayerGameState>())
        {
            const FRedFactionMultiplayerSessionSnapshot& SessionSnapshot =
                MultiplayerGameState->GetSessionSnapshot();
            if (SessionSnapshot.SessionRevision > 0)
            {
                ARedFactionImportedLevelActor* SessionLevelActor =
                    SessionSnapshot.ImportedLevelActor.Get();
                return IsValid(SessionLevelActor) &&
                    SessionLevelActor->GetWorld() == World &&
                    SessionLevelActor->IsImportedLevelReadyForNetworkGameplay()
                    ? SessionLevelActor
                    : nullptr;
            }
        }
    }

    ARedFactionImportedLevelActor* ActiveLevelActor =
        Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    if (World &&
        IsValid(ActiveLevelActor) &&
        ActiveLevelActor->GetWorld() == World &&
        ActiveLevelActor->IsImportedLevelReadyForNetworkGameplay())
    {
        return ActiveLevelActor;
    }

    if (!World)
    {
        return nullptr;
    }

    ARedFactionImportedLevelActor* ResolvedLevelActor = nullptr;
    for (TActorIterator<ARedFactionImportedLevelActor> Iterator(World); Iterator; ++Iterator)
    {
        ARedFactionImportedLevelActor* Candidate = *Iterator;
        if (!IsValid(Candidate) ||
            !Candidate->IsImportedLevelReadyForNetworkGameplay())
        {
            continue;
        }

        if (ResolvedLevelActor && ResolvedLevelActor != Candidate)
        {
            // A transactional level handoff can briefly expose both actors.
            // Without a controller-owned replicated identity, fail closed
            // rather than guessing which level an RPC should mutate.
            return nullptr;
        }
        ResolvedLevelActor = Candidate;
    }
    return ResolvedLevelActor;
}

void ARedFactionBrowserPlayerController::ServerHandleSceneInteract_Implementation(
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration)
{
    if (!RequestedLevelActor ||
        !IsValid(RequestedLevelActor) ||
        RequestedLevelActor->GetWorld() != GetWorld() ||
        !GetPawn() ||
        !IsImportedLevelGameplayRpcValid(
            RequestedLevelActor == ResolveGameplayImportedLevelActor(),
            RequestedLevelActor->IsImportedLevelReadyForNetworkGameplay(),
            RequestedLevelActor->GetImportedLevelGeneration(),
            RequestedLevelGeneration,
            IsMultiplayerLevelConnectionReady(
                RequestedLevelActor,
                RequestedLevelGeneration)))
    {
        return;
    }

    // The level actor performs the authoritative distance/volume check. Avoid
    // depending on the controller's local preview weak pointer on a dedicated
    // server, where UI preview state is not guaranteed to exist.
    HandleSceneInteractForLevel(RequestedLevelActor);
}

void ARedFactionBrowserPlayerController::HandleSceneInteractForLevel(
    ARedFactionImportedLevelActor* LevelActor)
{
    const ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!HasAuthority() ||
        !LevelActor ||
        !IsValid(LevelActor) ||
        LevelActor->IsImportedWorldPaused() ||
        !BrowserCharacter ||
        BrowserCharacter->IsCombatDead())
    {
        return;
    }

    if (TryUseSecurityMonitor(*LevelActor) || TryUseVehicle(*LevelActor)) return;

    FText StatusText;
    if (!LevelActor->TryUseImportedSceneInteraction(GetPawn(), LevelActor->ImportedSceneInteractionSearchDistance, StatusText))
    {
        UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Imported scene interaction ignored: %s"), *StatusText.ToString());
        return;
    }

    UE_LOG(LogRedFactionBrowser, Log, TEXT("%s"), *StatusText.ToString());
}

void ARedFactionBrowserPlayerController::HandleNextWeapon()
{
    HandleWeaponCycle(+1);
}

void ARedFactionBrowserPlayerController::HandlePreviousWeapon()
{
    HandleWeaponCycle(-1);
}

void ARedFactionBrowserPlayerController::HandleWeaponCategory1()
{
    HandleWeaponCategory(0);
}

void ARedFactionBrowserPlayerController::HandleWeaponCategory2()
{
    HandleWeaponCategory(1);
}

void ARedFactionBrowserPlayerController::HandleWeaponCategory3()
{
    HandleWeaponCategory(2);
}

void ARedFactionBrowserPlayerController::HandleWeaponCategory4()
{
    HandleWeaponCategory(3);
}

void ARedFactionBrowserPlayerController::HandleHideWeapon()
{
    if (const auto* Rider = Cast<ARedFactionBrowserCharacter>(GetPawn()); Rider && Rider->GetVehicle()) return;
    if (IsViewingSecurityMonitor()) return;
    if (IsAnyMenuVisible())
    {
        return;
    }

    ReleaseAllHeldWeaponFire();
    if (ARedFactionBrowserCharacter* BrowserCharacter =
            Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        FString Error;
        if (!BrowserCharacter->TogglePlayerWeaponHolster(Error) && !Error.IsEmpty())
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("RF player holster request ignored: %s"),
                *Error);
        }
    }
}

void ARedFactionBrowserPlayerController::HandleWeaponCycle(const int32 Direction)
{
    if (const auto* Rider = Cast<ARedFactionBrowserCharacter>(GetPawn()); Rider && Rider->GetVehicle()) return;
    if (IsViewingSecurityMonitor()) return;
    if (IsAnyMenuVisible())
    {
        return;
    }

    ReleaseAllHeldWeaponFire();
    if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        FString Error;
        if (!BrowserCharacter->NavigateWeaponSelector(Direction, Error) && !Error.IsEmpty())
        {
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Weapon cycle request ignored: %s"), *Error);
        }
    }
}

void ARedFactionBrowserPlayerController::HandleWeaponCategory(const int32 WeaponCategory)
{
    if (const auto* Rider = Cast<ARedFactionBrowserCharacter>(GetPawn()); Rider && Rider->GetVehicle()) return;
    if (IsViewingSecurityMonitor()) return;
    if (IsAnyMenuVisible())
    {
        return;
    }

    ReleaseAllHeldWeaponFire();
    if (ARedFactionBrowserCharacter* BrowserCharacter =
            Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        FString Error;
        if (!BrowserCharacter->NavigateWeaponSelectorCategory(WeaponCategory, Error) &&
            !Error.IsEmpty())
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Weapon category request ignored: %s"),
                *Error);
        }
    }
}

void ARedFactionBrowserPlayerController::ServerConfirmWeaponSelector_Implementation(
    const FString& WeaponName)
{
    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!HasAuthority() ||
        !BrowserCharacter ||
        BrowserCharacter->GetWorld() != GetWorld() ||
        BrowserCharacter->IsCombatDead())
    {
        return;
    }

    ReleaseAllHeldWeaponFire();
    ResetAuthoritativeWeaponAltLockState();

    FString Error;
    if (!BrowserCharacter->EquipWeaponSelectorChoice(WeaponName, Error))
    {
        BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection();
        if (!Error.IsEmpty())
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Server weapon selector confirmation ignored: %s"),
                *Error);
        }
        return;
    }

    if (const UWorld* World = GetWorld())
    {
        WeaponSelectorInputGateExpirationTimeSeconds =
            static_cast<double>(World->GetTimeSeconds()) +
            RetailWeaponSelectorInputGateSeconds;
    }
}

void ARedFactionBrowserPlayerController::HandleReload()
{
    if (const auto* Rider = Cast<ARedFactionBrowserCharacter>(GetPawn()); Rider && Rider->GetVehicle()) return;
    if (IsViewingSecurityMonitor()) return;
    if (IsAnyMenuVisible())
    {
        return;
    }

    ReleaseAllHeldWeaponFire();
    if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        if (!HasAuthority())
        {
            ServerHandleReload();
        }
        BrowserCharacter->NotifyReload();
    }
}

void ARedFactionBrowserPlayerController::ServerHandleReload_Implementation()
{
    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!HasAuthority() ||
        !BrowserCharacter ||
        BrowserCharacter->GetWorld() != GetWorld() ||
        BrowserCharacter->IsCombatDead())
    {
        return;
    }

    CancelActiveWeaponBurst();
    ResetAuthoritativeWeaponAltLockState();
    BrowserCharacter->NotifyReload();
}

void ARedFactionBrowserPlayerController::ServerSetEquippedWeaponCustomMode_Implementation(
    const bool bEnabled)
{
    ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!HasAuthority() ||
        !BrowserCharacter ||
        BrowserCharacter->GetWorld() != GetWorld() ||
        BrowserCharacter->IsCombatDead())
    {
        return;
    }

    ReleaseAllHeldWeaponFire();
    FRedFactionWeaponRuntimeProfile RuntimeProfile;
    BrowserCharacter->GetEquippedWeaponRuntimeProfile(true, RuntimeProfile);
    const bool bCurrentModeEnabled =
        BrowserCharacter->IsWeaponCustomModeActive(RuntimeProfile.WeaponName);
    if (bCurrentModeEnabled != bEnabled)
    {
        FString Error;
        if (!BrowserCharacter->TryToggleEquippedWeaponCustomMode(Error) &&
            !Error.IsEmpty())
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Server weapon custom-mode request ignored: %s"),
                *Error);
        }
    }
    BrowserCharacter->ForceAuthoritativeCombatSnapshotCorrection();
}

bool ARedFactionBrowserPlayerController::HandleGeomodFireInternal(
    const bool bAltFire,
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const bool bBurstContinuation,
    AActor* RequestedHomingTarget)
{
    if (const auto* Character = Cast<ARedFactionBrowserCharacter>(GetPawn()))
        if (Character->IsMissionInactive()) return false;

    if (IsAnyMenuVisible())
    {
        return false;
    }

    ARedFactionImportedLevelActor* LevelActor = IsValid(RequestedLevelActor)
        ? RequestedLevelActor
        : ResolveGameplayImportedLevelActor();
    if (!LevelActor ||
        !IsValid(LevelActor) ||
        LevelActor != ResolveGameplayImportedLevelActor() ||
        !LevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        LevelActor->IsImportedWorldPaused())
    {
        return false;
    }

    FVector ViewLocation = FVector::ZeroVector;
    FRotator ViewRotation = FRotator::ZeroRotator;
    GetPlayerViewPoint(ViewLocation, ViewRotation);

    FRedFactionWeaponRuntimeProfile WeaponProfile;
    WeaponProfile.Radius = LevelActor->DefaultGeomodRadius;
    WeaponProfile.GeomodRadius = LevelActor->DefaultGeomodRadius;
    WeaponProfile.GeomodMode = ERedFactionWeaponGeomodMode::DrillerTunnel;
    WeaponProfile.StepDistance = LevelActor->DefaultGeomodTunnelStepDistance;
    WeaponProfile.MaxSteps = LevelActor->DefaultGeomodTunnelMaxSteps;
    WeaponProfile.ImpulseStrength = LevelActor->DefaultGeomodImpulseStrength;

    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    FString FireAnchorName;
    FVector FireOrigin = ViewLocation;
    if (BrowserCharacter)
    {
        BrowserCharacter->GetEquippedWeaponRuntimeProfile(bAltFire, WeaponProfile);

        FTransform FireTransform = FTransform::Identity;
        if (BrowserCharacter->GetEquippedWeaponFireTransform(bAltFire, FireTransform, FireAnchorName))
        {
            FireOrigin = FireTransform.GetLocation();
        }
    }

    if (bAltFire && BrowserCharacter && !WeaponProfile.bSupportsAltFire)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Verbose,
            TEXT("Alternate fire ignored for %s because weapons.tbl does not declare alt_fire."),
            WeaponProfile.WeaponName.IsEmpty() ? TEXT("<none>") : *WeaponProfile.WeaponName);
        return false;
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        return false;
    }

    AActor* HomingTarget = nullptr;
    if (bAltFire && WeaponProfile.bAltLock && IsValid(RequestedHomingTarget))
    {
        ARedFactionBrowserCharacter* TargetCharacter =
            Cast<ARedFactionBrowserCharacter>(RequestedHomingTarget);
        if (TargetCharacter &&
            TargetCharacter != BrowserCharacter &&
            TargetCharacter->GetWorld() == World &&
            !TargetCharacter->IsCombatDead() &&
            IsRetailLockParticipantEligible(TargetCharacter,IsLocalMultiplayerSession()))
        {
            HomingTarget = TargetCharacter;
            // player_lock_update (0x004EAF20) writes these values into the
            // Rocket Launcher weapon record immediately after projectile spawn.
            WeaponProfile.bProjectileHoming = true;
            WeaponProfile.ProjectileHomingTurnTime = RetailRocketHomingTurnTime;
            WeaponProfile.ProjectileHomingViewConeDegrees = RetailRocketHomingViewConeDegrees;
            WeaponProfile.ProjectileHomingScanRange = RetailRocketHomingScanRangeCentimeters;
            WeaponProfile.ProjectileHomingWakeupTimeSeconds = RetailRocketHomingWakeupTimeSeconds;
        }
    }

    if (WeaponProfile.bRemoteChargeDetonator)
    {
        if (!BrowserCharacter)
        {
            return false;
        }

        FRedFactionWeaponRuntimeProfile ConsumedFireProfile;
        FString ConsumeError;
        if (!BrowserCharacter->ConsumeEquippedWeaponFireCost(
                bAltFire,
                &ConsumedFireProfile,
                ConsumeError,
                bBurstContinuation))
        {
            if (!ConsumeError.IsEmpty())
            {
                UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Remote Charge detonation blocked: %s"), *ConsumeError);
            }
            return false;
        }

        WeaponProfile = ConsumedFireProfile;
        const int32 DetonatedChargeCount =
            ApplyOwnedRemoteChargeCommand(World, BrowserCharacter, true);
        BrowserCharacter->NotifyPrimaryFire(bAltFire, bBurstContinuation);
        ApplyRemoteChargeWeaponMode(false);
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Activated Red Faction Remote Charge Detonator owner=%s charges=%d alt=%s."),
            *GetNameSafe(BrowserCharacter),
            DetonatedChargeCount,
            bAltFire ? TEXT("true") : TEXT("false"));
        return true;
    }

    if (WeaponProfile.ImpactMode == ERedFactionWeaponImpactMode::TimedExplosiveProjectile)
    {
        if (!BrowserCharacter ||
            WeaponProfile.ProjectileCollisionRadius <= 0.0f ||
            WeaponProfile.ProjectileSpeed <= 0.0f ||
            WeaponProfile.ProjectileLifetimeSeconds <= 0.0f)
        {
            UE_LOG(LogRedFactionBrowser, Warning, TEXT("Timed projectile fire has an incomplete runtime profile."));
            return false;
        }

        const FVector LaunchDirection = RedFactionCombat::SampleSpreadDirection(
            ViewRotation.Vector(),
            WeaponProfile.SpreadDegrees);
        const FVector SpawnLocation = WeaponProfile.bSpawnProjectileFromViewpoint
            ? ViewLocation
            : FireOrigin;
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Owner = BrowserCharacter;
        SpawnParameters.Instigator = BrowserCharacter;
        SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

        ARedFactionWeaponProjectileActor* ProjectileActor = World->SpawnActor<ARedFactionWeaponProjectileActor>(
            ARedFactionWeaponProjectileActor::StaticClass(),
            SpawnLocation,
            LaunchDirection.Rotation(),
            SpawnParameters);
        if (!ProjectileActor)
        {
            UE_LOG(LogRedFactionBrowser, Warning, TEXT("Failed to spawn projectile actor for %s."), *WeaponProfile.WeaponName);
            return false;
        }

        FString ProjectileError;
        if (!ProjectileActor->ConfigureProjectile(
                WeaponProfile,
                LevelActor,
                LaunchDirection,
                HomingTarget,
                ProjectileError))
        {
            UE_LOG(
                LogRedFactionBrowser,
                Warning,
                TEXT("Failed to configure projectile actor for %s: %s"),
                *WeaponProfile.WeaponName,
                *ProjectileError);
            ProjectileActor->Destroy();
            return false;
        }

        FRedFactionWeaponRuntimeProfile ConsumedFireProfile;
        FString ConsumeError;
        if (!BrowserCharacter->ConsumeEquippedWeaponFireCost(
                bAltFire,
                &ConsumedFireProfile,
                ConsumeError,
                bBurstContinuation))
        {
            ProjectileActor->Destroy();
            if (!ConsumeError.IsEmpty())
            {
                UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Weapon fire blocked: %s"), *ConsumeError);
            }
            return false;
        }
        WeaponProfile = ConsumedFireProfile;

        BrowserCharacter->NotifyPrimaryFire(bAltFire, bBurstContinuation);
        if (WeaponProfile.bRemoteCharge)
        {
            ApplyRemoteChargeWeaponMode(true);
        }
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Spawned Red Faction projectile weapon=%s origin=%s speed=%.2f lifetime=%.2f radius=%.2f alt=%s homing=%s."),
            *WeaponProfile.WeaponName,
            *SpawnLocation.ToString(),
            WeaponProfile.ProjectileSpeed,
            WeaponProfile.ProjectileLifetimeSeconds,
            WeaponProfile.Radius,
            bAltFire ? TEXT("true") : TEXT("false"),
            HomingTarget ? TEXT("true") : TEXT("false"));
        return true;
    }

    FCollisionQueryParams QueryParams(TEXT("RedFactionGeomodTrace"), true);
    QueryParams.bReturnFaceIndex = true;
    if (APawn* ControlledPawn = GetPawn())
    {
        QueryParams.AddIgnoredActor(ControlledPawn);
    }

    UPrimitiveComponent* LevelMeshComponent = LevelActor->ProceduralMeshComponent.Get();
    if (BrowserCharacter)
    {
        FRedFactionWeaponRuntimeProfile ConsumedFireProfile;
        FString ConsumeError;
        if (!BrowserCharacter->ConsumeEquippedWeaponFireCost(
                bAltFire,
                &ConsumedFireProfile,
                ConsumeError,
                bBurstContinuation))
        {
            if (!ConsumeError.IsEmpty())
            {
                UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Weapon fire blocked: %s"), *ConsumeError);
            }
            return false;
        }

        WeaponProfile = ConsumedFireProfile;
    }

    const bool bMeleeStrike = WeaponProfile.ImpactMode == ERedFactionWeaponImpactMode::MeleeStrike;
    const int32 ProjectileCount = bMeleeStrike ? 1 : FMath::Max(WeaponProfile.ProjectileCount, 1);
    const FVector BaseDirection = ViewRotation.Vector().GetSafeNormal();
    FVector FinalImpactPoint = FireOrigin;
    FVector TunnelDirection = BaseDirection;
    int32 DamageableImpactCount = 0;
    int32 GeomodImpactCount = 0;
    int32 FailedDamageCount = 0;
    FString LastDamageError;
    FString LastGeomodError;

    const auto ResolveHitCharacter = [](const FHitResult& Hit) -> ARedFactionBrowserCharacter*
    {
        ARedFactionBrowserCharacter* HitCharacter = Cast<ARedFactionBrowserCharacter>(Hit.GetActor());
        if (!HitCharacter && Hit.GetActor())
        {
            HitCharacter = Cast<ARedFactionBrowserCharacter>(Hit.GetActor()->GetOwner());
        }
        return HitCharacter;
    };
    const auto ResolveHitClutter = [](const FHitResult& Hit) -> ARedFactionImportedMeshActor*
    {
        ARedFactionImportedMeshActor* HitClutter =
            Cast<ARedFactionImportedMeshActor>(Hit.GetActor());
        return IsValid(HitClutter) && HitClutter->GetSourceClutterIndex() != INDEX_NONE
            ? HitClutter
            : nullptr;
    };

    for (int32 ProjectileIndex = 0; ProjectileIndex < ProjectileCount; ++ProjectileIndex)
    {
        const FVector ShotDirection = bMeleeStrike
            ? BaseDirection
            : RedFactionCombat::SampleSpreadDirection(BaseDirection, WeaponProfile.SpreadDegrees);
        const FVector TraceStart = bMeleeStrike && !FireOrigin.Equals(ViewLocation, 0.1f)
            ? FireOrigin
            : ViewLocation;
        const float TraceDistance = bMeleeStrike ? 180.0f : 20000.0f;

        FHitResult ViewHit;
        const bool bHasViewHit = bMeleeStrike
            ? World->LineTraceSingleByChannel(
                ViewHit,
                TraceStart,
                TraceStart + ShotDirection * TraceDistance,
                ECC_Visibility,
                QueryParams)
            : RedFactionWeaponTrace::TraceWeaponShot(
                World,
                TraceStart,
                TraceStart + ShotDirection * TraceDistance,
                WeaponProfile,
                QueryParams,
                ViewHit);
        if (!bHasViewHit ||
            !ViewHit.Component.IsValid() ||
            LevelActor->IsSkyImpact(ViewHit))
        {
            continue;
        }

        if (!bMeleeStrike && WeaponProfile.bPiercing && WeaponProfile.PiercingPower > 0.0f)
        {
            const FVector PiercingStart = FireOrigin.Equals(ViewLocation, 0.1f)
                ? TraceStart
                : FireOrigin;
            FVector PiercingDirection = FireOrigin.Equals(ViewLocation, 0.1f)
                ? ShotDirection
                : (ViewHit.ImpactPoint - FireOrigin).GetSafeNormal();
            if (PiercingDirection.IsNearlyZero())
            {
                PiercingDirection = ShotDirection;
            }

            TArray<FRedFactionPiercingContact> PiercingContacts;
            if (!RedFactionWeaponTrace::TracePiercingShot(
                    World,
                    LevelActor,
                    PiercingStart,
                    PiercingDirection,
                    TraceDistance,
                    WeaponProfile,
                    QueryParams,
                    PiercingContacts))
            {
                continue;
            }

            URedFactionGlassPhysicsSubsystem::ReportShot(LevelActor, PiercingStart, PiercingContacts.IsEmpty()
                ? PiercingStart + PiercingDirection * TraceDistance : FVector(PiercingContacts.Last().Hit.ImpactPoint), WeaponProfile.ImpulseStrength);
            for (const FRedFactionPiercingContact& Contact : PiercingContacts)
            {
                ARedFactionBrowserCharacter* HitCharacter = Contact.HitCharacter;
                ARedFactionImportedMeshActor* HitClutter = Contact.HitClutter;
                FinalImpactPoint = Contact.Hit.ImpactPoint;
                TunnelDirection = Contact.IncomingDirection;
                const FString SurfaceTextureName = HitCharacter
                    ? FString()
                    : (HitClutter
                        ? HitClutter->GetDecodedMaterialName()
                        : LevelActor->ResolveImpactTextureName(Contact.Hit));
                const bool bLiquidSurface =
                    !HitCharacter &&
                    !HitClutter &&
                    RedFactionWeaponImpactRouting::IsLiquidSurfaceTexture(
                        SurfaceTextureName);
                TArray<FString> RoutedImpactVclipNames;
                TArray<float> RoutedImpactVclipRadii;
                RedFactionWeaponImpactRouting::ResolveImpactVclips(
                    bLiquidSurface,
                    true,
                    WeaponProfile.ProjectileCollisionRadius,
                    WeaponProfile.ImpactVclipNames,
                    WeaponProfile.ImpactVclipRadii,
                    RoutedImpactVclipNames,
                    RoutedImpactVclipRadii);

                if (BrowserCharacter)
                {
                    BrowserCharacter->PresentWeaponMaterialImpactFoley(
                        WeaponProfile.ImpactSoundSetNamesByMaterial,
                        SurfaceTextureName,
                        HitCharacter != nullptr,
                        FinalImpactPoint);
                    BrowserCharacter->PresentImpactVclipFoley(
                        RoutedImpactVclipNames,
                        FinalImpactPoint);
                }

                FString ImpactPresentationError;
                if (RoutedImpactVclipNames.Num() > 0 &&
                    !ARedFactionWeaponParticleFxActor::SpawnImpact(
                        this,
                        BrowserCharacter,
                        BrowserCharacter,
                        LevelActor,
                        FinalImpactPoint,
                        RoutedImpactVclipNames,
                        RoutedImpactVclipRadii,
                        Contact.Hit.ImpactNormal,
                        TunnelDirection,
                        ImpactPresentationError,
                        bLiquidSurface,
                        bLiquidSurface ? nullptr : BrowserCharacter) &&
                    !ImpactPresentationError.IsEmpty())
                {
                    UE_LOG(
                        LogRedFactionBrowser,
                        Verbose,
                        TEXT("Piercing weapon impact vclip graph was not presented: %s"),
                        *ImpactPresentationError);
                }

                if (Contact.bHitImportedLevel && !bLiquidSurface)
                {
                    FString DecalError;
                    if (!ARedFactionWeaponImpactDecalActor::SpawnImpactDecal(
                            this,
                            BrowserCharacter,
                            BrowserCharacter,
                            LevelActor,
                            FinalImpactPoint,
                            SurfaceTextureName,
                            Contact.Outcome == ERedFactionPiercingContactOutcome::Ricochet,
                            WeaponProfile.ScorchBitmapName,
                            WeaponProfile.ScorchSize,
                            WeaponProfile.GlassDecalBitmapName,
                            WeaponProfile.GlassDecalSize,
                            WeaponProfile.RicochetBitmapName,
                            WeaponProfile.RicochetSize,
                            Contact.Hit.ImpactNormal,
                            TunnelDirection,
                            DecalError) &&
                        !DecalError.IsEmpty())
                    {
                        UE_LOG(
                            LogRedFactionBrowser,
                            Verbose,
                            TEXT("Piercing weapon impact decal was not presented: %s"),
                            *DecalError);
                    }
                }

                if (HitCharacter)
                {
                    FString DamageError;
                    if (WeaponProfile.Damage > 0.0f &&
                        HitCharacter->ApplyDecodedWeaponDamage(
                            WeaponProfile.Damage * Contact.DamageScale,
                            WeaponProfile.DamageTypeName,
                            BrowserCharacter,
                            FRedFactionDecodedDamageContext::DirectImpact(
                                Contact.Hit.ImpactPoint,
                                WeaponProfile.WeaponName,
                                Contact.IncomingDirection,
                                WeaponProfile.bMultiMeshCollide),
                            DamageError))
                    {
                        ++DamageableImpactCount;
                    }
                    else
                    {
                        ++FailedDamageCount;
                        LastDamageError = MoveTemp(DamageError);
                    }
                    continue;
                }

                if (HitClutter)
                {
                    FString DamageError;
                    if (WeaponProfile.Damage > 0.0f &&
                        HitClutter->ApplyDecodedWeaponDamage(
                            WeaponProfile.Damage * Contact.DamageScale,
                            WeaponProfile.DamageTypeName,
                            BrowserCharacter,
                            Contact.Hit.ImpactPoint,
                            DamageError))
                    {
                        ++DamageableImpactCount;
                    }
                    else
                    {
                        ++FailedDamageCount;
                        LastDamageError = MoveTemp(DamageError);
                    }
                    continue;
                }

                if (Contact.bHitImportedLevel &&
                    IsRedFactionGlassTextureName(SurfaceTextureName))
                {
                    if (LevelActor->bEnableGeomod)
                    {
                        FString GlassError;
                        if (LevelActor->ApplyGlassImpact(
                                Contact.Hit,
                                Contact.IncomingDirection,
                                WeaponProfile.ImpulseStrength * Contact.DamageScale,
                                GlassError))
                        {
                            ++DamageableImpactCount;
                        }
                        else if (!GlassError.Contains(TEXT("already absent")))
                        {
                            UE_LOG(
                                LogRedFactionBrowser,
                                Verbose,
                                TEXT("Piercing glass impact was rejected: %s"),
                                *GlassError);
                        }
                    }
                    // Glass is a source-face break, never a radius GeoMod cut.
                    continue;
                }

                if (Contact.bTerminal &&
                    Contact.bHitImportedLevel &&
                    !bLiquidSurface &&
                    LevelActor->bEnableGeomod)
                {
                    FString GeomodError;
                    FRedFactionGeomodImpactIdentity GeomodImpactIdentity;
                    RedFactionWeaponGeomod::ResolveImpactIdentity(
                        LevelActor,
                        Contact.Hit,
                        GeomodImpactIdentity);
                    const ERedFactionWeaponGeomodApplyResult GeomodResult =
                        RedFactionWeaponGeomod::ApplyImpact(
                            LevelActor,
                            WeaponProfile.GeomodMode,
                            WeaponProfile.GeomodRadius,
                            WeaponProfile.StepDistance,
                            WeaponProfile.MaxSteps,
                            WeaponProfile.ImpulseStrength,
                            FinalImpactPoint,
                            TunnelDirection,
                            GeomodError,
                            &GeomodImpactIdentity,
                            BrowserCharacter);
                    if (GeomodResult == ERedFactionWeaponGeomodApplyResult::Applied)
                    {
                        ++GeomodImpactCount;
                    }
                    else if (GeomodResult == ERedFactionWeaponGeomodApplyResult::Rejected)
                    {
                        LastGeomodError = MoveTemp(GeomodError);
                    }
                }
            }
            continue;
        }

        FHitResult FinalHit = ViewHit;
        if (!bMeleeStrike && !FireOrigin.Equals(ViewLocation, 0.1f))
        {
            FHitResult WeaponTraceHit;
            if (RedFactionWeaponTrace::TraceWeaponShot(
                    World,
                    FireOrigin,
                    ViewHit.ImpactPoint,
                    WeaponProfile,
                    QueryParams,
                    WeaponTraceHit) &&
                WeaponTraceHit.Component.IsValid())
            {
                FinalHit = WeaponTraceHit;
            }
        }

        URedFactionGlassPhysicsSubsystem::ReportShot(LevelActor, bMeleeStrike ? TraceStart : FireOrigin, FinalHit.ImpactPoint, WeaponProfile.ImpulseStrength);
        ARedFactionBrowserCharacter* HitCharacter = ResolveHitCharacter(FinalHit);
        ARedFactionImportedMeshActor* HitClutter = ResolveHitClutter(FinalHit);
        const bool bHitImportedLevel =
            FinalHit.GetActor() == LevelActor || FinalHit.Component.Get() == LevelMeshComponent;
        if (!HitCharacter && !HitClutter && !bHitImportedLevel)
        {
            continue;
        }

        FinalImpactPoint = FinalHit.ImpactPoint;
        TunnelDirection = (FinalImpactPoint - FireOrigin).GetSafeNormal();
        if (TunnelDirection.IsNearlyZero())
        {
            TunnelDirection = ShotDirection;
        }

        const FString SurfaceTextureName = HitCharacter
            ? FString()
            : (HitClutter
                ? HitClutter->GetDecodedMaterialName()
                : LevelActor->ResolveImpactTextureName(FinalHit));
        const bool bLiquidSurface =
            !HitCharacter &&
            !HitClutter &&
            RedFactionWeaponImpactRouting::IsLiquidSurfaceTexture(SurfaceTextureName);
        TArray<FString> RoutedImpactVclipNames;
        TArray<float> RoutedImpactVclipRadii;
        RedFactionWeaponImpactRouting::ResolveImpactVclips(
            bLiquidSurface,
            true,
            WeaponProfile.ProjectileCollisionRadius,
            WeaponProfile.ImpactVclipNames,
            WeaponProfile.ImpactVclipRadii,
            RoutedImpactVclipNames,
            RoutedImpactVclipRadii);

        if (BrowserCharacter)
        {
            BrowserCharacter->PresentWeaponMaterialImpactFoley(
                WeaponProfile.ImpactSoundSetNamesByMaterial,
                SurfaceTextureName,
                HitCharacter != nullptr,
                FinalImpactPoint);
            BrowserCharacter->PresentImpactVclipFoley(
                RoutedImpactVclipNames,
                FinalImpactPoint);
        }

        FString ImpactPresentationError;
        if (RoutedImpactVclipNames.Num() > 0 &&
            !ARedFactionWeaponParticleFxActor::SpawnImpact(
                this,
                BrowserCharacter,
                BrowserCharacter,
                LevelActor,
                FinalImpactPoint,
                RoutedImpactVclipNames,
                RoutedImpactVclipRadii,
                FinalHit.ImpactNormal,
                TunnelDirection,
                ImpactPresentationError,
                bLiquidSurface,
                bLiquidSurface ? nullptr : BrowserCharacter) &&
            !ImpactPresentationError.IsEmpty())
        {
            UE_LOG(
                LogRedFactionBrowser,
                Verbose,
                TEXT("Traced weapon impact vclip graph was not presented: %s"),
                *ImpactPresentationError);
        }

        if (bHitImportedLevel && !bLiquidSurface)
        {
            FString DecalError;
            if (!ARedFactionWeaponImpactDecalActor::SpawnImpactDecal(
                    this,
                    BrowserCharacter,
                    BrowserCharacter,
                    LevelActor,
                    FinalImpactPoint,
                    SurfaceTextureName,
                    false,
                    WeaponProfile.ScorchBitmapName,
                    WeaponProfile.ScorchSize,
                    WeaponProfile.GlassDecalBitmapName,
                    WeaponProfile.GlassDecalSize,
                    WeaponProfile.RicochetBitmapName,
                    WeaponProfile.RicochetSize,
                    FinalHit.ImpactNormal,
                    TunnelDirection,
                    DecalError) &&
                !DecalError.IsEmpty())
            {
                UE_LOG(
                    LogRedFactionBrowser,
                    Verbose,
                    TEXT("Traced weapon impact decal was not presented: %s"),
                    *DecalError);
            }
        }

        if (HitCharacter)
        {
            FString DamageError;
            if (WeaponProfile.Damage > 0.0f &&
                HitCharacter->ApplyDecodedWeaponDamage(
                    WeaponProfile.Damage,
                    WeaponProfile.DamageTypeName,
                    BrowserCharacter,
                    FRedFactionDecodedDamageContext::DirectImpact(
                        FinalHit.ImpactPoint,
                        WeaponProfile.WeaponName,
                        TunnelDirection,
                        WeaponProfile.bMultiMeshCollide),
                    DamageError))
            {
                ++DamageableImpactCount;
            }
            else
            {
                ++FailedDamageCount;
                LastDamageError = MoveTemp(DamageError);
            }
            continue;
        }

        if (HitClutter)
        {
            FString DamageError;
            if (WeaponProfile.Damage > 0.0f &&
                HitClutter->ApplyDecodedWeaponDamage(
                    WeaponProfile.Damage,
                    WeaponProfile.DamageTypeName,
                    BrowserCharacter,
                    FinalHit.ImpactPoint,
                    DamageError))
            {
                ++DamageableImpactCount;
            }
            else
            {
                ++FailedDamageCount;
                LastDamageError = MoveTemp(DamageError);
            }
            continue;
        }

        if (bHitImportedLevel &&
            IsRedFactionGlassTextureName(SurfaceTextureName))
        {
            if (LevelActor->bEnableGeomod)
            {
                FString GlassError;
                if (LevelActor->ApplyGlassImpact(
                        FinalHit,
                        TunnelDirection,
                        WeaponProfile.ImpulseStrength,
                        GlassError))
                {
                    ++DamageableImpactCount;
                }
                else if (!GlassError.Contains(TEXT("already absent")))
                {
                    UE_LOG(
                        LogRedFactionBrowser,
                        Verbose,
                        TEXT("Traced glass impact was rejected: %s"),
                        *GlassError);
                }
            }
            continue;
        }

        if (bLiquidSurface || !LevelActor->bEnableGeomod)
        {
            continue;
        }

        FString GeomodError;
        FRedFactionGeomodImpactIdentity GeomodImpactIdentity;
        RedFactionWeaponGeomod::ResolveImpactIdentity(
            LevelActor,
            FinalHit,
            GeomodImpactIdentity);
        const ERedFactionWeaponGeomodApplyResult GeomodResult =
            RedFactionWeaponGeomod::ApplyImpact(
                LevelActor,
                WeaponProfile.GeomodMode,
                WeaponProfile.GeomodRadius,
                WeaponProfile.StepDistance,
                WeaponProfile.MaxSteps,
                WeaponProfile.ImpulseStrength,
                FinalImpactPoint,
                TunnelDirection,
                GeomodError,
                &GeomodImpactIdentity,
                BrowserCharacter);
        if (GeomodResult == ERedFactionWeaponGeomodApplyResult::Applied)
        {
            ++GeomodImpactCount;
        }
        else if (GeomodResult == ERedFactionWeaponGeomodApplyResult::Rejected)
        {
            LastGeomodError = MoveTemp(GeomodError);
        }
    }

    if (BrowserCharacter)
    {
        BrowserCharacter->NotifyPrimaryFire(bAltFire, bBurstContinuation);
    }

    if (FailedDamageCount > 0)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Verbose,
            TEXT("Decoded actor damage failed weapon=%s impacts=%d: %s"),
            *WeaponProfile.WeaponName,
            FailedDamageCount,
            *LastDamageError);
    }
    if (!LastGeomodError.IsEmpty())
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("UnrealGeo fire failed on %s: %s"), *GetNameSafe(LevelActor), *LastGeomodError);
    }
    if (GeomodImpactCount == 0)
    {
        return BrowserCharacter != nullptr || DamageableImpactCount > 0;
    }

    const TCHAR* ImpactModeLabel = TEXT("hitscan");
    switch (WeaponProfile.ImpactMode)
    {
    case ERedFactionWeaponImpactMode::ExplosiveSphere:
        ImpactModeLabel = TEXT("explosive");
        break;

    case ERedFactionWeaponImpactMode::MeleeStrike:
        ImpactModeLabel = TEXT("melee");
        break;

    case ERedFactionWeaponImpactMode::TimedExplosiveProjectile:
        ImpactModeLabel = TEXT("projectile");
        break;

    case ERedFactionWeaponImpactMode::Hitscan:
    default:
        break;
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("UnrealGeo fire applied to %s at %s origin=%s anchor=%s delivery=%s geomod=%s impacts=%d damage_radius=%.2f geomod_radius=%.2f step=%.2f steps=%d impulse=%.2f weapon=%s alt=%s."),
        *LevelActor->ImportedLevel.LogicalFileName,
        *FinalImpactPoint.ToString(),
        *FireOrigin.ToString(),
        FireAnchorName.IsEmpty() ? TEXT("<camera>") : *FireAnchorName,
        ImpactModeLabel,
        RedFactionWeaponGeomod::DescribeMode(WeaponProfile.GeomodMode),
        GeomodImpactCount,
        WeaponProfile.Radius,
        WeaponProfile.GeomodRadius,
        WeaponProfile.StepDistance,
        WeaponProfile.MaxSteps,
        WeaponProfile.ImpulseStrength,
        WeaponProfile.WeaponName.IsEmpty() ? TEXT("<default>") : *WeaponProfile.WeaponName,
        bAltFire ? TEXT("true") : TEXT("false"));

    return true;
}

FString ARedFactionBrowserPlayerController::GetCurrentInstallRoot() const
{
    const UGameInstance* GameInstance = GetGameInstance();
    const URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    return InstallSubsystem ? InstallSubsystem->GetResolvedInstallRoot() : FString();
}

FString ARedFactionBrowserPlayerController::GetSavedInstallRoot() const
{
    const auto* Install = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    return Install ? Install->GetSavedInstallRoot() : FString();
}

bool ARedFactionBrowserPlayerController::RememberInstallRoot(const FString& InstallRoot, FString& OutError) const
{
    const auto* Install = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (Install) return Install->RememberInstallRoot(InstallRoot, OutError);
    OutError = TEXT("RedFactionInstallSubsystem is unavailable.");
    return false;
}

bool ARedFactionBrowserPlayerController::PickInstallRoot(FString& OutInstallRoot, FString& OutError) const
{
    OutInstallRoot.Reset();
    OutError.Reset();

    FString DefaultPath = GetCurrentInstallRoot();
    if (DefaultPath.IsEmpty()) DefaultPath = FPaths::ProjectDir();

#if WITH_EDITOR
    IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::TryGet();
    if (!DesktopPlatform)
    {
        OutError = TEXT("Desktop folder browsing is unavailable in this build.");
        return false;
    }

    const void* ParentWindowHandle = FSlateApplication::IsInitialized()
        ? FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr)
        : nullptr;

    if (!DesktopPlatform->OpenDirectoryDialog(
            ParentWindowHandle,
            TEXT("Select the Red Faction folder or its Data folder"),
            DefaultPath,
            OutInstallRoot))
    {
        OutError = TEXT("Folder selection was canceled.");
        return false;
    }

    OutError.Reset();
    return true;
#elif PLATFORM_MAC
    return RedFactionInstallFolderPicker::Pick(DefaultPath, OutInstallRoot, OutError);
#else
    OutError = TEXT("Folder browsing is only available in editor builds. Enter the install path manually.");
    return false;
#endif
}

bool ARedFactionBrowserPlayerController::ApplyInstallRootOverride(
    const FString& InstallRoot,
    FString& OutError,
    const bool bRefreshCharacterVisual)
{
    UGameInstance* GameInstance = GetGameInstance();
    URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!InstallSubsystem)
    {
        OutError = TEXT("RedFactionInstallSubsystem is unavailable.");
        return false;
    }

    const FString PreviousInstallRoot = InstallSubsystem->GetResolvedInstallRoot();
    if (!InstallSubsystem->SetRuntimeInstallRootOverride(InstallRoot, OutError))
    {
        return false;
    }

    // The setter starts a new source generation even when refreshing the same
    // root. Presentation from the previous selection cannot finish into it.
    if (ActiveMovieSourceGeneration != 0)
    {
        AbortStaleMoviePlayback();
    }
    if (MainMenuWidget.IsValid())
    {
        MainMenuWidget->StopMainMenuMusic();
    }

    const FString CurrentInstallRoot = InstallSubsystem->GetResolvedInstallRoot();
    const bool bInstallRootChanged = PreviousInstallRoot.IsEmpty() ||
        !FPaths::IsSamePath(PreviousInstallRoot, CurrentInstallRoot);
    if (bInstallRootChanged)
    {
        // Cached preview resources belong to the old install. Remove every actor that can
        // still reference them before rebuilding the player visual from the new root.
        ClearPreviewActor();
    }

    if (bRefreshCharacterVisual)
    {
        if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn()))
        {
            BrowserCharacter->RefreshRedFactionVisual(true);
        }
    }

    OutError.Reset();
    return true;
}

bool ARedFactionBrowserPlayerController::ScanImportableAssets(FRedFactionAssetScanResults& OutResults, FString& OutError) const
{
    const UGameInstance* GameInstance = GetGameInstance();
    const URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!InstallSubsystem)
    {
        OutError = TEXT("RedFactionInstallSubsystem is unavailable.");
        return false;
    }

    return InstallSubsystem->ScanImportableAssets(OutResults, OutError);
}

bool ARedFactionBrowserPlayerController::BuildAssetStreamManifest(FRedFactionAssetStreamManifest& OutManifest, FString& OutError) const
{
    const UGameInstance* GameInstance = GetGameInstance();
    const URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!InstallSubsystem)
    {
        OutError = TEXT("RedFactionInstallSubsystem is unavailable.");
        return false;
    }

    return InstallSubsystem->BuildAssetStreamManifest(OutManifest, OutError);
}

void ARedFactionBrowserPlayerController::GetVirtualFileCacheStats(FRedFactionAssetStreamCacheStats& OutStats) const
{
    const UGameInstance* GameInstance = GetGameInstance();
    const URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!InstallSubsystem)
    {
        OutStats = FRedFactionAssetStreamCacheStats();
        return;
    }

    InstallSubsystem->GetVirtualFileCacheStats(OutStats);
}

bool ARedFactionBrowserPlayerController::LoadMeshPreview(const FString& LogicalMeshFileName, FString& OutError)
{
    UWorld* World = GetWorld();
    if (!World)
    {
        OutError = TEXT("A valid world is required to spawn Red Faction previews.");
        return false;
    }

    FActorSpawnParameters SpawnParameters;
    ARedFactionImportedMeshActor* PreviewActor = World->SpawnActor<ARedFactionImportedMeshActor>(
        ARedFactionImportedMeshActor::StaticClass(),
        GetPreviewSpawnLocation(500.0f),
        FRotator::ZeroRotator,
        SpawnParameters);

    if (!PreviewActor)
    {
        OutError = TEXT("Failed to spawn the Red Faction mesh preview actor.");
        return false;
    }

    PreviewActor->VirtualMeshFileName = LogicalMeshFileName;
    PreviewActor->LodIndex = 0;
    PreviewActor->bCreateCollision = false;
    PreviewActor->bImportOnBeginPlay = false;

    if (!PreviewActor->ImportNow(OutError))
    {
        PreviewActor->Destroy();
        return false;
    }

    // Keep the active preview intact until its replacement has imported.
    ClearPreviewActor();
    ActivePreviewActor = PreviewActor;
    FramePreviewActor(PreviewActor);

    if (BrowserWidget.IsValid())
    {
        BrowserWidget->SetVisibility(EVisibility::Collapsed);
        UpdateInputModeForMenus();
    }

    OutError.Reset();
    return true;
}

bool ARedFactionBrowserPlayerController::LoadLevelPreview(
    const FString& LogicalLevelFileName,
    FString& OutError,
    const bool bRequirePlayableSpawn)
{
    UWorld* World = GetWorld();
    if (!World)
    {
        OutError = TEXT("A valid world is required to spawn Red Faction previews.");
        return false;
    }

    FActorSpawnParameters SpawnParameters;
    ARedFactionImportedLevelActor* PreviewActor = World->SpawnActor<ARedFactionImportedLevelActor>(
        ARedFactionImportedLevelActor::StaticClass(),
        FVector::ZeroVector,
        FRotator::ZeroRotator,
        SpawnParameters);

    if (!PreviewActor)
    {
        OutError = TEXT("Failed to spawn the Red Faction level preview actor.");
        return false;
    }

    PreviewActor->VirtualLevelFileName = LogicalLevelFileName;
    // Gameplay sessions always stream the complete visible RFL world into one
    // persistent topology. Original retains RF admission; Unreal can cut every
    // resident terrain, architecture, and wall surface.
    PreviewActor->RoomIndex = INDEX_NONE;
    PreviewActor->bIncludeTransparent = false;
    PreviewActor->bIncludeSkyRooms = true;
    PreviewActor->bCreateCollision = true;
    PreviewActor->bImportOnBeginPlay = false;
    PreviewActor->bEnableUnrealGeo = true;
    PreviewActor->bPartitionLargeUnrealGeoSections = true;
    ApplyDevGraphicsSettingsToLevel(PreviewActor);
    if (const auto* Campaign = URedFactionCampaignSubsystem::Get(this))
        PreviewActor->bOpensFromMemory = CampaignEntry != ECampaignEntry::Fresh &&
            const_cast<URedFactionCampaignSubsystem*>(Campaign)->FindLevel(LogicalLevelFileName) != nullptr;

    if (!PreviewActor->ImportNow(OutError))
    {
        PreviewActor->Destroy();
        return false;
    }

    bool bMovedToPlayableSpawn = false;
    if (bRequirePlayableSpawn)
    {
        FVector StagedSpawnLocation = FVector::ZeroVector;
        FRotator StagedSpawnRotation = FRotator::ZeroRotator;
        // Between death and the reloaded game there can be no body for a moment.
        if (AGameModeBase* GameMode = GetPawn() ? nullptr : World->GetAuthGameMode()) GameMode->RestartPlayer(this);
        if (!GetPawn() ||
            !FindPreferredLevelSpawn(
                PreviewActor,
                StagedSpawnLocation,
                StagedSpawnRotation))
        {
            OutError = FString::Printf(
                TEXT("Load_Level destination %s imported but has no playable spawn for the current pawn."),
                *LogicalLevelFileName);
            PreviewActor->Destroy();
            return false;
        }

        // Complete the playable handoff before retiring the valid session.
        // FindPreferredLevelSpawn and the live-pawn check above make the
        // current relocation path deterministic.
        bMovedToPlayableSpawn = MovePawnToImportedLevelSpawn(PreviewActor);
        if (!bMovedToPlayableSpawn)
        {
            OutError = FString::Printf(
                TEXT("Load_Level destination %s passed spawn preflight but pawn relocation failed."),
                *LogicalLevelFileName);
            PreviewActor->Destroy();
            return false;
        }
    }

    // Keep the active session intact until its replacement has parsed and
    // built successfully. This makes Load_Level failure transactional.
    ClearPreviewActor();
    ClearRetainedPlayerCorpse();
    ActivePreviewActor = PreviewActor;
    if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        BrowserCharacter->SetMultiplayerRules(PreviewActor->ImportedLevel.LevelInfo.bMultiplayerLevel);
        BrowserCharacter->SetMultiplayerFallDamageEnabled(
            PreviewActor->bFallDamage);
        // Publish the player's common lifetime at the level handoff, before
        // authored AI/scripts can store it as a target. BeginPlay may have
        // queued registration while the imported level was still unpublished.
        if (auto* Common = URedFactionBurnWorldSubsystem::Find(this))
            Common->RegisterBody(BrowserCharacter);
        FString EntityConstructionError;
        if (!BrowserCharacter->BeginDecodedNativeEntityConstruction(EntityConstructionError) ||
            !BrowserCharacter->CompleteDecodedNativeEntityConstruction(EntityConstructionError))
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Native player entity publication pending: %s"), *EntityConstructionError);
    }

    const FBox PreviewBounds = PreviewActor->GetComponentsBoundingBox(true);
    if (PreviewBounds.IsValid)
    {
        EnsurePreviewLighting(PreviewActor, PreviewBounds);
    }

    if (!bRequirePlayableSpawn)
    {
        bMovedToPlayableSpawn = MovePawnToImportedLevelSpawn(PreviewActor);
    }
    if (!bMovedToPlayableSpawn)
    {
        FramePreviewActor(PreviewActor);
    }
    ApplyCampaignArrival(PreviewActor);
    EnterCampaignLevel(PreviewActor);

    SpawnEnemyCharactersForLevel(PreviewActor);
    if (bMovedToPlayableSpawn) HoldAtLevelSpawn(PreviewActor);

    if (BrowserWidget.IsValid() && !(bKeepBrowserUntilSpawn && IsHeldAtLevelSpawn()))
    {
        BrowserWidget->SetVisibility(EVisibility::Collapsed);
        UpdateInputModeForMenus();
    }

    OutError.Reset();
    return true;
}

void ARedFactionBrowserPlayerController::HoldAtLevelSpawn(ARedFactionImportedLevelActor* LevelActor)
{
    auto* Body = Cast<ACharacter>(GetPawn());
    if (!Body || !LevelActor || !LevelActor->IsImportedCollisionCookPending()) return;
    SpawnHoldLevel = LevelActor;
    SpawnHoldPawn = Body;
    SpawnHoldLocation = Body->GetActorLocation();
    SpawnHoldDeadline = FPlatformTime::Seconds() + 30.0;
    // Without this the player falls through a floor that has no collision yet.
    SpawnHoldMovementMode = Body->GetCharacterMovement()->MovementMode;
    Body->GetCharacterMovement()->StopMovementImmediately();
    Body->GetCharacterMovement()->DisableMovement();
}

void ARedFactionBrowserPlayerController::UpdateLevelSpawnHold()
{
    if (SpawnHoldPawn.IsExplicitlyNull()) return;
    auto* Level = SpawnHoldLevel.Get();
    if (Level && SpawnHoldPawn.IsValid() && SpawnHoldPawn.Get() == GetPawn() &&
        Level->IsImportedCollisionCookPending() && FPlatformTime::Seconds() < SpawnHoldDeadline) return;
    ReleaseLevelSpawnHold();
}

void ARedFactionBrowserPlayerController::ReleaseLevelSpawnHold()
{
    auto* Body = Cast<ACharacter>(SpawnHoldPawn.Get());
    SpawnHoldLevel.Reset();
    SpawnHoldPawn = nullptr;
    if (Body && Body->GetCharacterMovement()->MovementMode == MOVE_None)
    {
        Body->SetActorLocation(SpawnHoldLocation, false, nullptr, ETeleportType::TeleportPhysics);
        Body->GetCharacterMovement()->SetMovementMode(SpawnHoldMovementMode == MOVE_None ? MOVE_Falling : SpawnHoldMovementMode.GetValue());
    }
    if (bKeepBrowserUntilSpawn)
    {
        bKeepBrowserUntilSpawn = false;
        if (BrowserWidget.IsValid()) BrowserWidget->SetVisibility(EVisibility::Collapsed);
        UpdateInputModeForMenus();
    }
}

void ARedFactionBrowserPlayerController::StopStartupPresentation()
{
    // An intro that ends later would open the main menu over the level.
    if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(StartupTransitionTimerHandle);
    ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    CancelBinkOneDecode();
    CloseMovieMediaPlayer();
    ActiveMovieSourceGeneration = 0;
    ActiveMovieInstallSource.Reset();
}

bool ARedFactionBrowserPlayerController::OpenLevelFromBrowser(const FString& LogicalLevelFileName, FString& OutError)
{
    if (IsLocalMultiplayerSession())
    {
        auto* Session = ResolveLocalMultiplayerSubsystem(this);
        if (!Session || !Session->IsHosting() || Session->IsBusy())
        {
            OutError = TEXT("Only the host can change the level. Leave the match first.");
            return false;
        }
        FRedFactionLevelGeometry Geometry;
        if (!URedFactionImportLibrary::LoadVirtualLevel(this, LogicalLevelFileName, Geometry, OutError)) return false;
        if (!Geometry.LevelInfo.bMultiplayerLevel || Geometry.RespawnPoints.IsEmpty())
            return Session->LeaveGameForLevel(LogicalLevelFileName, OutError);
        auto* Game = GetWorld()->GetAuthGameMode<ARedFactionBrowserGameMode>();
        auto Mode = Session->GetHostOptions().MatchMode;
        if (Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag && !ARedFactionCaptureTheFlagMatch::HasFlags(Geometry))
            Mode = ERedFactionMultiplayerHUDMode::TeamDeathmatch;
        if (!Game || !Game->RestartDeveloperMatch(this, Mode, OutError, LogicalLevelFileName)) return false;
        if (BrowserWidget.IsValid()) BrowserWidget->SetVisibility(EVisibility::Collapsed);
        UpdateInputModeForMenus();
        return true;
    }

    bKeepBrowserUntilSpawn = true;
    if (!LoadLevelPreview(LogicalLevelFileName, OutError))
    {
        bKeepBrowserUntilSpawn = false;
        return false;
    }
    StopStartupPresentation();
    bMainMenuUnderBrowser = false;
    if (!IsHeldAtLevelSpawn()) bKeepBrowserUntilSpawn = false;
    return true;
}

bool ARedFactionBrowserPlayerController::InspectTableAsset(const FString& LogicalTableFileName, FString& OutPreviewText, FString& OutError) const
{
    OutPreviewText.Reset();

    FRedFactionTableDocument TableDocument;
    if (!URedFactionImportLibrary::LoadVirtualTable(const_cast<ARedFactionBrowserPlayerController*>(this), LogicalTableFileName, TableDocument, OutError))
    {
        return false;
    }

    OutPreviewText = FString::Printf(TEXT("%s\nSections: %d\n\n"), *TableDocument.LogicalFileName, TableDocument.Sections.Num());

    const int32 SectionsToShow = FMath::Min(TableDocument.Sections.Num(), 8);
    for (int32 SectionIndex = 0; SectionIndex < SectionsToShow; ++SectionIndex)
    {
        const FRedFactionTableSection& Section = TableDocument.Sections[SectionIndex];
        OutPreviewText += FString::Printf(TEXT("[%s]\n"), *Section.Name);

        const int32 EntriesToShow = FMath::Min(Section.Entries.Num(), 12);
        for (int32 EntryIndex = 0; EntryIndex < EntriesToShow; ++EntryIndex)
        {
            const FRedFactionTableEntry& Entry = Section.Entries[EntryIndex];
            OutPreviewText += FString::Printf(TEXT("%s = %s\n"), *Entry.Name, *Entry.Value);
        }

        if (Section.Entries.Num() > EntriesToShow)
        {
            OutPreviewText += FString::Printf(TEXT("... %d more entries\n"), Section.Entries.Num() - EntriesToShow);
        }

        OutPreviewText += TEXT("\n");
    }

    if (TableDocument.Sections.Num() > SectionsToShow)
    {
        OutPreviewText += FString::Printf(TEXT("... %d more sections\n"), TableDocument.Sections.Num() - SectionsToShow);
    }

    OutError.Reset();
    return true;
}

bool ARedFactionBrowserPlayerController::StartRedFactionRuntime(FString& OutError)
{
    EnsureBrowser();
    if (!MainMenuWidget.IsValid())
    {
        OutError = TEXT("The Red Faction Main Menu widget is unavailable.");
        return false;
    }

    FRedFactionAssetStreamManifest Manifest;
    if (!BuildAssetStreamManifest(Manifest, OutError) || Manifest.EntryCount <= 0)
    {
        if (OutError.IsEmpty())
        {
            OutError = TEXT("The selected Red Faction installation produced an empty stream manifest.");
        }
        return false;
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Starting selected-install preflight from %s with %d streamed assets."),
        *Manifest.InstallRoot,
        Manifest.EntryCount);

    if (!MainMenuWidget->InitializeStartupScreenFromSelectedInstall(OutError))
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Startup legal-screen preflight failed: %s"), *OutError);
        return false;
    }

    BrowserWidget->SetVisibility(EVisibility::Collapsed);
    if (DevMenuWidget.IsValid())
    {
        DevMenuWidget->SetVisibility(EVisibility::Collapsed);
    }
    MainMenuWidget->ShowMoviePlayback();
    MainMenuWidget->SetVisibility(EVisibility::Visible);
    UpdateInputModeForMenus();

    if (!PlaySelectedInstallMovie(TEXT("data/movies/thqlogo.bik"), ERedFactionMoviePurpose::StartupLogo, OutError))
    {
        const FString MovieError = OutError;
        HandleMoviePlaybackFailureForPurpose(ERedFactionMoviePurpose::StartupLogo, MovieError);
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Started selected-install Red Faction runtime without startup-logo playback (%d streamed assets)."),
            Manifest.EntryCount);
        OutError.Reset();
        return true;
    }

    UE_LOG(LogRedFactionBrowser, Log, TEXT("Started selected-install Red Faction runtime with %d streamed assets."), Manifest.EntryCount);
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserPlayerController::PlaySelectedInstallMovie(
    const FString& RelativeMoviePath,
    const ERedFactionMoviePurpose Purpose,
    FString& OutError)
{
    if (!bMovieRuntimeEnded)
    {
        CancelBinkOneDecode();
        CloseMovieMediaPlayer();
        ActiveMoviePurpose = ERedFactionMoviePurpose::None;
        ActiveMovieInstallSource.Reset();
        ActiveMovieSourceGeneration = 0;
        bMovieSourceInvalidated = false;
    }
    // AvfMedia requires a native Metal device on its first video frame.
    // NullRHI can still advertise a Metal shader platform without that device.
    if (bMovieRuntimeEnded || !FApp::CanEverRender())
    {
        OutError = TEXT("Movie rendering is unavailable in this headless runtime.");
        return false;
    }

    FString MoviePath;
    if (!ResolveSelectedInstallMoviePath(RelativeMoviePath, MoviePath, OutError))
    {
        return false;
    }

    if (!CaptureSelectedInstallMovieSource(RelativeMoviePath, MoviePath, OutError))
    {
        return false;
    }

    if (!IsBinkOneMovie(MoviePath))
    {
        OutError = FString::Printf(
            TEXT("The selected-install movie does not have RF.exe's Bink 1 BIK signature: %s"),
            *MoviePath);
        return false;
    }

    return BeginBinkOneDecode(MoviePath, Purpose, OutError);
}

bool ARedFactionBrowserPlayerController::BeginBinkOneDecode(
    const FString& MoviePath,
    const ERedFactionMoviePurpose Purpose,
    FString& OutError)
{
    if (!IsActiveMovieSourceCurrent())
    {
        OutError = TEXT("The selected-install movie source changed before decoding.");
        return false;
    }
    const FString DecodedMoviePath = BuildDecodedMovieCachePath(MoviePath);
    if (DecodedMoviePath.IsEmpty() || !IsActiveMovieSourceCurrent())
    {
        OutError = TEXT("The selected-install movie source changed while preparing its cache.");
        return false;
    }
    if (IFileManager::Get().FileSize(*DecodedMoviePath) > 0)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Opening cached decode of selected-install Bink 1 movie %s."),
            *MoviePath);
        return OpenDecodedMovie(DecodedMoviePath, Purpose, OutError);
    }

    const FString FfmpegExecutable = FindFfmpegExecutable();
    if (FfmpegExecutable.IsEmpty())
    {
        OutError = TEXT(
            "Red Faction uses Bink 1 movies, which UE 5.7 cannot decode. A Bink 1-capable ffmpeg executable "
            "was not found; set UNREALRED_FFMPEG or install it at the project platform decoder path.");
        return false;
    }

    PendingSourceMoviePath = MoviePath;
    PendingDecodedMoviePath = DecodedMoviePath;
    PendingDecodedMovieTemporaryPath = FString::Printf(
        TEXT("%s.%s.part.mp4"),
        *FPaths::ChangeExtension(DecodedMoviePath, TEXT("")),
        *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    IFileManager::Get().Delete(*PendingDecodedMovieTemporaryPath, false, true);

    const FString Arguments = FString::Printf(
        TEXT("-nostdin -y -v error -i %s -map 0:v:0 -map 0:a:0? -c:v libx264 -preset veryfast -crf 18 "
             "-pix_fmt yuv420p -c:a aac -b:a 192k -movflags +faststart %s"),
        *QuoteProcessArgument(MoviePath),
        *QuoteProcessArgument(PendingDecodedMovieTemporaryPath));
    MovieDecodeProcessHandle = FPlatformProcess::CreateProc(
        *FfmpegExecutable,
        *Arguments,
        false,
        true,
        true,
        nullptr,
        0,
        nullptr,
        nullptr);
    if (!MovieDecodeProcessHandle.IsValid())
    {
        PendingSourceMoviePath.Reset();
        PendingDecodedMoviePath.Reset();
        PendingDecodedMovieTemporaryPath.Reset();
        OutError = FString::Printf(TEXT("Failed to launch the Bink 1 decoder: %s"), *FfmpegExecutable);
        return false;
    }

    ActiveMoviePurpose = Purpose;
    MovieDecodeStartSeconds = FPlatformTime::Seconds();
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().SetTimer(
            MovieDecodePollTimerHandle,
            this,
            &ARedFactionBrowserPlayerController::PollBinkOneDecode,
            0.1f,
            true);
    }
    else
    {
        CancelBinkOneDecode();
        ActiveMoviePurpose = ERedFactionMoviePurpose::None;
        OutError = TEXT("A world is required while decoding the selected-install Bink 1 movie.");
        return false;
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Decoding selected-install Bink 1 movie %s with %s."),
        *MoviePath,
        *FfmpegExecutable);
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserPlayerController::OpenDecodedMovie(
    const FString& DecodedMoviePath,
    const ERedFactionMoviePurpose Purpose,
    FString& OutError)
{
    // Recheck at the asynchronous decode/cache boundary before any media
    // player, sound component, or texture resource can enter the backend.
    if (bMovieRuntimeEnded || !FApp::CanEverRender())
    {
        OutError = TEXT("Movie rendering is unavailable in this headless runtime.");
        return false;
    }

    if (!IsActiveMovieSourceCurrent())
    {
        OutError = TEXT("The selected-install movie source changed before media publication.");
        return false;
    }

    CloseMovieMediaPlayer();

    StartupMoviePlayer = NewObject<UMediaPlayer>(this);
    StartupMoviePlayer->SetLooping(false);
    StartupMoviePlayer->PlayOnOpen = false;
    const TWeakObjectPtr<UMediaPlayer> RequestPlayer = StartupMoviePlayer;
    const uint64 RequestId = MoviePlaybackRequestId;
    MovieMediaEventHandle = StartupMoviePlayer->OnMediaEvent().AddWeakLambda(this,
        [this, RequestPlayer, RequestId](const EMediaEvent Event)
        {
            if (!IsMovieMediaCallbackCurrent(RequestPlayer.Get(), RequestId))
            {
                return;
            }
            if (!IsActiveMovieSourceCurrent())
            {
                AbortStaleMoviePlayback();
                return;
            }
            switch (Event)
            {
            case EMediaEvent::MediaOpened:
                HandleActiveMovieOpened(RequestPlayer->GetUrl());
                break;
            case EMediaEvent::MediaOpenFailed:
                HandleActiveMovieOpenFailed(RequestPlayer->GetUrl());
                break;
            case EMediaEvent::PlaybackEndReached:
                HandleActiveMovieReachedEnd();
                break;
            default:
                break;
            }
        });

    StartupMovieTexture = NewObject<UMediaTexture>(this);
    StartupMovieTexture->AutoClear = true;
    StartupMovieTexture->ClearColor = FLinearColor::Black;
    StartupMovieTexture->SetMediaPlayer(StartupMoviePlayer);
    StartupMovieTexture->UpdateResource();

    StartupMovieSound = NewObject<UMediaSoundComponent>(this);
    StartupMovieSound->bIsUISound = true;
    StartupMovieSound->bAllowSpatialization = false;
    StartupMovieSound->SetMediaPlayer(StartupMoviePlayer);
    StartupMovieSound->RegisterComponent();

    if (MainMenuWidget.IsValid())
    {
        MainMenuWidget->SetMovieTexture(StartupMovieTexture);
    }

    ActiveMoviePurpose = Purpose;
    if (!StartupMoviePlayer->OpenFile(DecodedMoviePath))
    {
        CloseMovieMediaPlayer();
        ActiveMoviePurpose = ERedFactionMoviePurpose::None;
        OutError = FString::Printf(TEXT("UE Media failed to open decoded selected-install movie: %s"), *DecodedMoviePath);
        return false;
    }

    if (!IsActiveMovieSourceCurrent())
    {
        AbortStaleMoviePlayback();
        OutError = TEXT("The selected-install movie source changed while opening media.");
        return false;
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().SetTimer(MovieDecodePollTimerHandle, this,
            &ARedFactionBrowserPlayerController::PollBinkOneDecode, 0.1f, true);
    }

    OutError.Reset();
    return true;
}

void ARedFactionBrowserPlayerController::PollBinkOneDecode()
{
    if (bMovieRuntimeEnded || ActiveMoviePurpose == ERedFactionMoviePurpose::None)
    {
        return;
    }
    if (!IsActiveMovieSourceCurrent())
    {
        AbortStaleMoviePlayback();
        return;
    }
    if (StartupMoviePlayer && !MovieDecodeProcessHandle.IsValid())
    {
        return;
    }
    if (!MovieDecodeProcessHandle.IsValid())
    {
        HandleMoviePlaybackFailure(TEXT("The selected-install Bink 1 decoder process became unavailable."));
        return;
    }

    if (FPlatformProcess::IsProcRunning(MovieDecodeProcessHandle))
    {
        const double DecodeTimeoutSeconds = ResolveMovieDecodeTimeoutSeconds(ActiveMoviePurpose);
        const double DecodeElapsedSeconds = FMath::Max(FPlatformTime::Seconds() - MovieDecodeStartSeconds, 0.0);
        if (MovieDecodeStartSeconds > 0.0 && DecodeElapsedSeconds >= DecodeTimeoutSeconds)
        {
            HandleMoviePlaybackFailure(FString::Printf(
                TEXT("Bink 1 decoding exceeded its %.0f second limit for selected-install movie: %s"),
                DecodeTimeoutSeconds,
                *PendingSourceMoviePath));
        }
        return;
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(MovieDecodePollTimerHandle);
    }
    int32 ReturnCode = INDEX_NONE;
    FPlatformProcess::GetProcReturnCode(MovieDecodeProcessHandle, &ReturnCode);
    FPlatformProcess::CloseProc(MovieDecodeProcessHandle);

    const FString SourceMoviePath = PendingSourceMoviePath;
    const FString DecodedMoviePath = PendingDecodedMoviePath;
    const FString TemporaryPath = PendingDecodedMovieTemporaryPath;
    PendingSourceMoviePath.Reset();
    PendingDecodedMoviePath.Reset();
    PendingDecodedMovieTemporaryPath.Reset();
    MovieDecodeStartSeconds = 0.0;

    if (ReturnCode != 0 || IFileManager::Get().FileSize(*TemporaryPath) <= 0)
    {
        IFileManager::Get().Delete(*TemporaryPath, false, true);
        HandleMoviePlaybackFailure(FString::Printf(
            TEXT("Bink 1 decoding failed with exit code %d for selected-install movie: %s"),
            ReturnCode,
            *SourceMoviePath));
        return;
    }
    if (!IsActiveMovieSourceCurrent())
    {
        IFileManager::Get().Delete(*TemporaryPath, false, true);
        AbortStaleMoviePlayback();
        return;
    }
    if (!IFileManager::Get().Move(*DecodedMoviePath, *TemporaryPath, true, true))
    {
        IFileManager::Get().Delete(*TemporaryPath, false, true);
        HandleMoviePlaybackFailure(FString::Printf(
            TEXT("Could not finalize the decoded movie cache: %s"),
            *DecodedMoviePath));
        return;
    }

    UE_LOG(LogRedFactionBrowser, Log, TEXT("Decoded selected-install Bink 1 movie %s."), *SourceMoviePath);
    const ERedFactionMoviePurpose DecodedMoviePurpose = ActiveMoviePurpose;
    FString Error;
    if (!OpenDecodedMovie(DecodedMoviePath, DecodedMoviePurpose, Error))
    {
        HandleMoviePlaybackFailureForPurpose(DecodedMoviePurpose, Error);
    }
}

void ARedFactionBrowserPlayerController::CancelBinkOneDecode()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(MovieDecodePollTimerHandle);
    }
    if (MovieDecodeProcessHandle.IsValid())
    {
        if (FPlatformProcess::IsProcRunning(MovieDecodeProcessHandle))
        {
            FPlatformProcess::TerminateProc(MovieDecodeProcessHandle, true);
        }
        FPlatformProcess::CloseProc(MovieDecodeProcessHandle);
    }
    if (!PendingDecodedMovieTemporaryPath.IsEmpty())
    {
        IFileManager::Get().Delete(*PendingDecodedMovieTemporaryPath, false, true);
    }
    PendingSourceMoviePath.Reset();
    PendingDecodedMoviePath.Reset();
    PendingDecodedMovieTemporaryPath.Reset();
    MovieDecodeStartSeconds = 0.0;
}

void ARedFactionBrowserPlayerController::CloseMovieMediaPlayer()
{
    ++MoviePlaybackRequestId;
    if (StartupMoviePlayer)
    {
        StartupMoviePlayer->OnMediaEvent().Remove(MovieMediaEventHandle);
        StartupMoviePlayer->OnMediaOpened.RemoveAll(this);
        StartupMoviePlayer->OnMediaOpenFailed.RemoveAll(this);
        StartupMoviePlayer->OnEndReached.RemoveAll(this);
        StartupMoviePlayer->Close();
    }
    MovieMediaEventHandle.Reset();
    if (StartupMovieSound)
    {
        StartupMovieSound->SetMediaPlayer(nullptr);
        StartupMovieSound->DestroyComponent();
    }
    if (StartupMovieTexture)
    {
        StartupMovieTexture->SetMediaPlayer(nullptr);
        StartupMovieTexture->UpdateResource();
    }
    if (MainMenuWidget.IsValid())
    {
        MainMenuWidget->SetMovieTexture(nullptr);
    }
    StartupMovieSound = nullptr;
    StartupMovieTexture = nullptr;
    StartupMoviePlayer = nullptr;
}

bool ARedFactionBrowserPlayerController::CaptureSelectedInstallMovieSource(
    const FString& RelativeMoviePath, const FString& MoviePath, FString& OutError)
{
    bMovieSourceInvalidated = false;
    ActiveMovieSourceGeneration = 0;
    ActiveMovieInstallSource.Reset();
    UGameInstance* GameInstance = GetGameInstance();
    URedFactionInstallSubsystem* Source = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!Source || bMovieRuntimeEnded)
    {
        OutError = TEXT("Selected-install movie ownership is unavailable.");
        return false;
    }
    Source->SynchronizeVirtualFileSourceGeneration(true);
    ActiveMovieInstallSource = Source;
    ActiveMovieSourceGeneration = Source->GetVirtualFileSourceGeneration();
    ActiveMovieRelativePath = RelativeMoviePath;
    ActiveMovieSourcePath = MoviePath;
    ActiveMovieSourceStamp = RedFactionInstallSource::ReadPhysicalFileStamp(MoviePath);
    if (!IsActiveMovieSourceCurrent())
    {
        AbortStaleMoviePlayback();
        OutError = TEXT("The selected-install movie source changed while resolving it.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserPlayerController::IsActiveMovieSourceCurrent() const
{
    URedFactionInstallSubsystem* Source = ActiveMovieInstallSource.Get();
    UGameInstance* GameInstance = GetGameInstance();
    return !bMovieRuntimeEnded && Source && GameInstance &&
        GameInstance->GetSubsystem<URedFactionInstallSubsystem>() == Source &&
        ActiveMovieSourceGeneration != 0 && ActiveMovieSourceStamp.bValid &&
        !ActiveMovieSourceStamp.bDirectory && ActiveMovieSourceStamp.Size >= 0 &&
        Source->IsInstallFileLocationCurrent(ActiveMovieRelativePath, ActiveMovieSourcePath, ActiveMovieSourceGeneration) &&
        RedFactionInstallSource::StampsMatch(ActiveMovieSourceStamp,
            RedFactionInstallSource::ReadPhysicalFileStamp(ActiveMovieSourcePath));
}

bool ARedFactionBrowserPlayerController::IsMovieMediaCallbackCurrent(
    const UMediaPlayer* Player, const uint64 RequestId) const
{
    return !bMovieRuntimeEnded && Player && Player == StartupMoviePlayer.Get() &&
        RequestId == MoviePlaybackRequestId && ActiveMoviePurpose != ERedFactionMoviePurpose::None;
}

void ARedFactionBrowserPlayerController::AbortStaleMoviePlayback()
{
    // A completed old-source intro must never enter a level from a new install.
    const bool bAlreadyInvalidated = bMovieSourceInvalidated;
    ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    bMovieSourceInvalidated = true;
    CancelBinkOneDecode();
    CloseMovieMediaPlayer();
    ActiveMovieInstallSource.Reset();
    ActiveMovieSourceGeneration = 0;
    ActiveMovieRelativePath.Reset();
    ActiveMovieSourcePath.Reset();
    if (!bMovieRuntimeEnded && !bAlreadyInvalidated)
    {
        RestoreInstallBrowserAfterStartupFailure(
            TEXT("The selected-install movie source changed. Start the selected installation again to continue."));
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(StartupTransitionTimerHandle);
    }
}

bool ARedFactionBrowserPlayerController::ResolveSelectedInstallMoviePath(
    const FString& RelativeMoviePath,
    FString& OutMoviePath,
    FString& OutError) const
{
    UGameInstance* GameInstance = GetGameInstance();
    URedFactionInstallSubsystem* InstallSubsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!InstallSubsystem)
    {
        OutError = TEXT("RedFactionInstallSubsystem is unavailable for selected-install movie playback.");
        return false;
    }

    if (!InstallSubsystem->ResolveInstallFilePath(RelativeMoviePath, OutMoviePath, &OutError) ||
        !IFileManager::Get().FileExists(*OutMoviePath))
    {
        OutError = FString::Printf(
            TEXT("Required movie %s could not be resolved from the selected installation: %s"),
            *RelativeMoviePath,
            *OutError);
        return false;
    }
    OutError.Reset();
    return true;
}

void ARedFactionBrowserPlayerController::HandleActiveMovieReachedEnd()
{
    if (bMovieRuntimeEnded || ActiveMoviePurpose == ERedFactionMoviePurpose::None)
    {
        return;
    }
    UE_LOG(LogRedFactionBrowser, Log, TEXT("Selected-install movie reached its end."));
    FinishActiveMovie();
}

void ARedFactionBrowserPlayerController::HandleActiveMovieOpened(FString OpenedUrl)
{
    if (!IsActiveMovieSourceCurrent())
    {
        AbortStaleMoviePlayback();
        return;
    }
    UE_LOG(LogRedFactionBrowser, Log, TEXT("Decoded selected-install movie opened: %s"), *OpenedUrl);
    if (StartupMoviePlayer && !StartupMoviePlayer->IsPlaying())
    {
        StartupMoviePlayer->Play();
    }
}

void ARedFactionBrowserPlayerController::HandleActiveMovieOpenFailed(FString FailedUrl)
{
    if (bMovieRuntimeEnded || ActiveMoviePurpose == ERedFactionMoviePurpose::None)
    {
        return;
    }
    HandleMoviePlaybackFailure(FString::Printf(
        TEXT("UE Media failed asynchronously while opening decoded selected-install movie: %s"),
        *FailedUrl));
}

void ARedFactionBrowserPlayerController::SkipRedFactionStartupMovie()
{
    if (ActiveMoviePurpose != ERedFactionMoviePurpose::None)
    {
        FinishActiveMovie();
    }
}

void ARedFactionBrowserPlayerController::PlayRedFactionMenuTrailer()
{
    if (!MainMenuWidget.IsValid())
    {
        return;
    }

    MainMenuWidget->StopMainMenuMusic();
    MainMenuWidget->ShowMoviePlayback();
    MainMenuWidget->SetVisibility(EVisibility::Visible);
    FString Error;
    if (!PlaySelectedInstallMovie(TEXT("data/movies/sumtrailer.bik"), ERedFactionMoviePurpose::MenuTrailer, Error))
    {
        HandleMoviePlaybackFailureForPurpose(ERedFactionMoviePurpose::MenuTrailer, Error);
    }
    UpdateInputModeForMenus();
    FocusRedFactionRuntimeWidget();
}

void ARedFactionBrowserPlayerController::FinishActiveMovie()
{
    if (bMovieRuntimeEnded || (ActiveMovieSourceGeneration != 0 && !IsActiveMovieSourceCurrent()))
    {
        AbortStaleMoviePlayback();
        return;
    }
    const ERedFactionMoviePurpose FinishedPurpose = ActiveMoviePurpose;
    ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    CancelBinkOneDecode();
    CloseMovieMediaPlayer();
    ActiveMovieSourceGeneration = 0;
    ActiveMovieInstallSource.Reset();
    ContinueAfterMoviePurpose(FinishedPurpose);
}

void ARedFactionBrowserPlayerController::ContinueAfterMoviePurpose(const ERedFactionMoviePurpose Purpose)
{
    if (bMovieRuntimeEnded || bMovieSourceInvalidated)
    {
        return;
    }
    // Selected-install movies are presentation gates, not ownership gates for
    // the runtime state prepared on either side of them.
    switch (ResolveMovieContinuation(Purpose))
    {
    case ERedFactionMovieContinuation::ShowLegalLoading:
        ShowRedFactionLegalLoading();
        break;
    case ERedFactionMovieContinuation::EnterLoadedLevel:
        EnterLoadedRedFactionLevel();
        break;
    case ERedFactionMovieContinuation::ShowCredits:
        if (MainMenuWidget.IsValid())
        {
            MainMenuWidget->ShowCreditsPanel();
            UpdateInputModeForMenus();
            FocusRedFactionRuntimeWidget();
        }
        break;
    case ERedFactionMovieContinuation::ResumeMenuPanel:
        if (MainMenuWidget.IsValid())
        {
            MainMenuWidget->ResumeActiveMenuPanel();
            UpdateInputModeForMenus();
            FocusRedFactionRuntimeWidget();
        }
        break;
    default:
        break;
    }
}

void ARedFactionBrowserPlayerController::HandleMoviePlaybackFailure(const FString& Error)
{
    HandleMoviePlaybackFailureForPurpose(ActiveMoviePurpose, Error);
}

void ARedFactionBrowserPlayerController::HandleMoviePlaybackFailureForPurpose(
    const ERedFactionMoviePurpose Purpose,
    const FString& Error)
{
    if (bMovieRuntimeEnded || bMovieSourceInvalidated || (ActiveMovieSourceGeneration != 0 && !IsActiveMovieSourceCurrent()))
    {
        AbortStaleMoviePlayback();
        return;
    }
    ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    CancelBinkOneDecode();
    CloseMovieMediaPlayer();
    ActiveMovieSourceGeneration = 0;
    ActiveMovieInstallSource.Reset();

    const FString Warning = FString::Printf(
        TEXT("Movie playback is unavailable; continuing without it. %s"),
        *Error);
    UE_LOG(LogRedFactionBrowser, Warning, TEXT("%s"), *Warning);
    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(INDEX_NONE, 8.0f, FColor::Yellow, Warning);
    }
    ContinueAfterMoviePurpose(Purpose);
}

void ARedFactionBrowserPlayerController::ShowRedFactionLegalLoading()
{
    if (bMovieRuntimeEnded)
    {
        return;
    }
    CancelBinkOneDecode();
    CloseMovieMediaPlayer();
    ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    if (!MainMenuWidget.IsValid())
    {
        return;
    }

    MainMenuWidget->ShowLegalLoading();
    MainMenuWidget->SetVisibility(EVisibility::Visible);
    LegalLoadingStartSeconds = FPlatformTime::Seconds();
    UE_LOG(LogRedFactionBrowser, Log, TEXT("Displaying selected-install loadinglegal.tga during runtime bootstrap."));
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(StartupTransitionTimerHandle);
        World->GetTimerManager().SetTimer(
            StartupTransitionTimerHandle,
            this,
            &ARedFactionBrowserPlayerController::InitializeRedFactionMenuAfterLegalLoading,
            0.05f,
            false);
    }
    else
    {
        InitializeRedFactionMenuAfterLegalLoading();
    }
}

void ARedFactionBrowserPlayerController::InitializeRedFactionMenuAfterLegalLoading()
{
    if (bMovieRuntimeEnded || !MainMenuWidget.IsValid())
    {
        return;
    }

    FString Error;
    if (!MainMenuWidget->InitializeMenuFromSelectedInstall(Error))
    {
        RestoreInstallBrowserAfterStartupFailure(Error);
        return;
    }
    const double ElapsedSeconds = FMath::Max(FPlatformTime::Seconds() - LegalLoadingStartSeconds, 0.0);
    const float RemainingSeconds = FMath::Max(
        FRedFactionMainMenuModel::StartupLegalMinimumSeconds - static_cast<float>(ElapsedSeconds),
        0.0f);
    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Selected-install menu bootstrap completed; legal screen remains for %.2f seconds."),
        RemainingSeconds);
    if (UWorld* World = GetWorld(); World && RemainingSeconds > 0.0f)
    {
        World->GetTimerManager().SetTimer(
            StartupTransitionTimerHandle,
            this,
            &ARedFactionBrowserPlayerController::EnterRedFactionMainMenu,
            RemainingSeconds,
            false);
    }
    else
    {
        EnterRedFactionMainMenu();
    }
}

void ARedFactionBrowserPlayerController::EnterRedFactionMainMenu()
{
    if (bMovieRuntimeEnded || !MainMenuWidget.IsValid())
    {
        return;
    }
    MainMenuWidget->SetVisibility(EVisibility::Visible);
    MainMenuWidget->ShowMainMenu();
    UE_LOG(LogRedFactionBrowser, Log, TEXT("Entered the selected-install Red Faction Main Menu."));
    UpdateInputModeForMenus();
    FocusRedFactionRuntimeWidget();
}

void ARedFactionBrowserPlayerController::RestoreInstallBrowserAfterStartupFailure(const FString& Error)
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(StartupTransitionTimerHandle);
    }
    if (MainMenuWidget.IsValid())
    {
        MainMenuWidget->StopMainMenuMusic();
        MainMenuWidget->SetVisibility(EVisibility::Collapsed);
    }
    if (BrowserWidget.IsValid())
    {
        BrowserWidget->SetVisibility(EVisibility::Visible);
        BrowserWidget->ShowRuntimeStartError(Error);
    }
    UE_LOG(LogRedFactionBrowser, Warning, TEXT("Selected-install startup failed: %s"), *Error);
    UpdateInputModeForMenus();
}

void ARedFactionBrowserPlayerController::FocusRedFactionRuntimeWidget()
{
    if (MainMenuWidget.IsValid() && FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().SetKeyboardFocus(MainMenuWidget, EFocusCause::SetDirectly);
    }
}

void ARedFactionBrowserPlayerController::BeginRedFactionLevel(const FString& LogicalLevelFileName)
{
    SetGamePausedByMenu(false);
    FString IntroMovieFilename;
    bool bPlayCampaignIntro = false;
    if (MainMenuWidget.IsValid())
    {
        MainMenuWidget->StopMainMenuMusic();
        IntroMovieFilename = MainMenuWidget->GetIntroMovieFilename();
        bPlayCampaignIntro =
            !IntroMovieFilename.IsEmpty() &&
            LogicalLevelFileName.Equals(MainMenuWidget->GetFirstLevelFilename(), ESearchCase::IgnoreCase);
        MainMenuWidget->ShowLegalLoading();
    }

    FString Error;
    if (auto* Globals = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr)
        Globals->SharedMissionGoals.Reset();
    if (!LoadLevelPreview(LogicalLevelFileName, Error))
    {
        UE_LOG(LogRedFactionBrowser, Error, TEXT("Main Menu failed to load %s: %s"), *LogicalLevelFileName, *Error);
        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(INDEX_NONE, 8.0f, FColor::Red, Error);
        }
        if (MainMenuWidget.IsValid())
        {
            MainMenuWidget->ShowMainMenu();
            MainMenuWidget->SetVisibility(EVisibility::Visible);
        }
        UpdateInputModeForMenus();
        FocusRedFactionRuntimeWidget();
        return;
    }

    if (bPlayCampaignIntro && MainMenuWidget.IsValid())
    {
        MainMenuWidget->ShowMoviePlayback();
        MainMenuWidget->SetVisibility(EVisibility::Visible);
        const FString RelativeMoviePath = FPaths::Combine(TEXT("data/movies"), IntroMovieFilename);
        if (!PlaySelectedInstallMovie(RelativeMoviePath, ERedFactionMoviePurpose::CampaignIntro, Error))
        {
            HandleMoviePlaybackFailureForPurpose(ERedFactionMoviePurpose::CampaignIntro, Error);
            return;
        }
        UpdateInputModeForMenus();
        FocusRedFactionRuntimeWidget();
        return;
    }

    EnterLoadedRedFactionLevel();
}

void ARedFactionBrowserPlayerController::EnterLoadedRedFactionLevel()
{
    if (MainMenuWidget.IsValid())
    {
        MainMenuWidget->StopMainMenuMusic();
        MainMenuWidget->SetVisibility(EVisibility::Collapsed);
    }
    UpdateInputModeForMenus();
}

void ARedFactionBrowserPlayerController::ReturnFromRedFactionMainMenu()
{
    if (MainMenuWidget.IsValid() && HasActiveRedFactionSession())
    {
        MainMenuWidget->StopMainMenuMusic();
        MainMenuWidget->SetVisibility(EVisibility::Collapsed);
        UpdateInputModeForMenus();
    }
}

void ARedFactionBrowserPlayerController::QuitFromRedFactionMainMenu(const bool bQuitActiveSession)
{
    SetGamePausedByMenu(false);
    if (bQuitActiveSession)
    {
        if (IsLocalMultiplayerSession())
        {
            FString Error;
            if (!LeaveLocalMultiplayerGame(Error))
            {
                UE_LOG(LogRedFactionBrowser, Warning, TEXT("LAN leave failed: %s"), *Error);
            }
            return;
        }
        ClearPreviewActor();
        if (auto* Campaign = URedFactionCampaignSubsystem::Get(this)) Campaign->End();
        if (MainMenuWidget.IsValid())
        {
            MainMenuWidget->ShowMainMenu();
            MainMenuWidget->SetVisibility(EVisibility::Visible);
        }
        UpdateInputModeForMenus();
        FocusRedFactionRuntimeWidget();
        return;
    }

    UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
}

bool ARedFactionBrowserPlayerController::HasActiveRedFactionSession() const
{
    const ARedFactionMultiplayerGameState* State = GetWorld()
        ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    return ActivePreviewActor.IsValid() ||
        (State && State->IsLocalMultiplayerSession() && State->GetSessionSnapshot().IsValid());
}

bool ARedFactionBrowserPlayerController::HostLocalMultiplayerGame(
    const FString& LogicalLevelFileName, const FString& PlayerName,
    const int32 Port, const int32 MaxPlayers, FString& OutError,
    const int32 BotCount, const ERedFactionMultiplayerBotSkill BotSkill,
    const int32 FragLimit, const int32 TimeLimitMinutes,
    const ERedFactionMultiplayerHUDMode Mode, const int32 CaptureLimit, const bool bOffline)
{
    URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
    if (!IsLocalPlayerController() || !Session)
    {
        OutError = TEXT("A local player is required to host a LAN game.");
        return false;
    }
    FRedFactionLocalMultiplayerHostOptions Options;
    Options.LogicalLevelFileName = LogicalLevelFileName;
    Options.PlayerName = PlayerName;
    Options.Port = Port;
    Options.MaxPlayers = MaxPlayers;
    Options.BotCount = BotCount;
    Options.BotSkill = BotSkill;
    Options.FragLimit = FragLimit;
    Options.TimeLimitMinutes = TimeLimitMinutes;
    Options.MatchMode = Mode;
    Options.CaptureLimit = CaptureLimit;
    Options.bOfflinePractice = bOffline;
    return Session->HostGame(Options, OutError);
}

bool ARedFactionBrowserPlayerController::JoinLocalMultiplayerGame(
    const FString& Address, const FString& PlayerName, FString& OutError)
{
    URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
    if (!IsLocalPlayerController() || !Session)
    {
        OutError = TEXT("A local player is required to join a LAN game.");
        return false;
    }
    return Session->JoinGame(Address, PlayerName, OutError);
}

bool ARedFactionBrowserPlayerController::LeaveLocalMultiplayerGame(FString& OutError)
{
    URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
    if (!IsLocalPlayerController() || !Session)
    {
        OutError = TEXT("A local player is required to leave a LAN game.");
        return false;
    }
    ReleaseAllHeldWeaponFire();
    return Session->LeaveGame(OutError);
}

bool ARedFactionBrowserPlayerController::IsLocalMultiplayerSession() const
{
    const URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
    const ARedFactionMultiplayerGameState* State = GetWorld()
        ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    return (Session && Session->IsSessionActive()) ||
        (State && State->IsLocalMultiplayerSession());
}

bool ARedFactionBrowserPlayerController::IsLocalMultiplayerBusy() const
{
    const URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
    return Session && Session->IsBusy();
}

FString ARedFactionBrowserPlayerController::GetLocalMultiplayerStatusText() const
{
    const URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
    return Session ? Session->GetStatusText() : FString();
}

void ARedFactionBrowserPlayerController::RFOriginalAIDifficulty(const int32 Choice)
{
    auto* Instance = GetGameInstance();
    auto* Globals = Instance ? Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr;
    FString Error;
    if (!Globals || !Globals->ApplyNativeAIDifficultyConsoleChoice(Choice, Error))
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Original AI difficulty unavailable: %s"), *Error);
}

void ARedFactionBrowserPlayerController::RFHostLAN(
    const FString& LogicalLevelFileName, const int32 Port, const int32 MaxPlayers, const int32 GameMode)
{
    FString Error;
    const FString PlayerName = PlayerState ? PlayerState->GetPlayerName() : TEXT("Player");
    URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
    FRedFactionLocalMultiplayerHostOptions Options;
    Options.LogicalLevelFileName = LogicalLevelFileName;
    Options.PlayerName = PlayerName;
    Options.Port = Port;
    Options.MaxPlayers = MaxPlayers;
    Options.MatchMode = GameMode == 3 ? ERedFactionMultiplayerHUDMode::CaptureTheFlag
        : GameMode == 2 ? ERedFactionMultiplayerHUDMode::TeamDeathmatch : ERedFactionMultiplayerHUDMode::Deathmatch;
    if (!IsLocalPlayerController() || !Session || !Session->HostGame(Options, Error))
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("LAN host failed: %s"), *Error);
    }
}

void ARedFactionBrowserPlayerController::RFJoinLAN(const FString& Address)
{
    FString Error;
    const FString PlayerName = PlayerState ? PlayerState->GetPlayerName() : TEXT("Player");
    if (!JoinLocalMultiplayerGame(Address,PlayerName,Error))
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("LAN join failed: %s"), *Error);
    }
}

void ARedFactionBrowserPlayerController::RFLeaveLAN()
{
    FString Error;
    if (!LeaveLocalMultiplayerGame(Error))
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("LAN leave failed: %s"), *Error);
    }
}

void ARedFactionBrowserPlayerController::ClientReturnToMainMenuWithTextReason_Implementation(
    const FText& ReturnReason)
{
    if (URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this);
        Session && Session->IsSessionActive())
    {
        Session->ReportFailure(ReturnReason.ToString());
        return;
    }
    Super::ClientReturnToMainMenuWithTextReason_Implementation(ReturnReason);
}

bool ARedFactionBrowserPlayerController::InitializeLocalMultiplayerPlayer(
    ARedFactionImportedLevelActor* LevelActor, FString& OutError)
{
    const ARedFactionMultiplayerGameState* State = GetWorld()
        ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    const ARedFactionMultiplayerPlayerState* StateForPlayer =
        GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!HasAuthority() || !State || !State->IsLocalMultiplayerSession() ||
        !StateForPlayer || !LevelActor ||
        State->GetSessionSnapshot().ImportedLevelActor != LevelActor ||
        !StateForPlayer->IsReadyForSession(State->GetSessionSnapshot()) ||
        !LevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        !State->IsPlayerReadyForImportedLevel(StateForPlayer,LevelActor,LevelActor->GetImportedLevelGeneration()))
    {
        OutError = TEXT("The player must finish loading the exact LAN level before spawning.");
        return false;
    }
    if (InitializedLocalMultiplayerSessionRevision == State->GetSessionSnapshot().SessionRevision)
    {
        OutError.Reset();
        return true;
    }
    if (!PerformPlayerRespawn(LevelActor,true))
    {
        OutError = TEXT("The LAN player could not be created at an authored Red Faction spawn.");
        return false;
    }
    if (InitializedLocalMultiplayerSessionRevision != 0)
    {
        if (auto* Player = GetPlayerState<ARedFactionMultiplayerPlayerState>()) { Player->AdvanceLifeSequence(); }
    }
    InitializedLocalMultiplayerSessionRevision = State->GetSessionSnapshot().SessionRevision;
    UpdateLocalMultiplayerMatchPresentation();
    OutError.Reset();
    UE_LOG(LogRedFactionBrowser, Log, TEXT("LAN initial player ready name=%s generation=%lld."),
        *StateForPlayer->GetPlayerName(),LevelActor->GetImportedLevelGeneration());
    return true;
}

bool ARedFactionBrowserPlayerController::IsRetailMultiplayerScoreboardVisible() const
{
    const auto* State = GetWorld() ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    return bRetailMultiplayerScoreboardHeld ||
        (State && State->IsLocalMultiplayerSession() &&
         State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Intermission);
}

void ARedFactionBrowserPlayerController::RetireLocalMultiplayerRoundBodies()
{
    const TWeakObjectPtr<ARedFactionBrowserPlayerController> Self = this;
    if (!HasAuthority() || IsActorBeingDestroyed() || bPlayerCorpseCleanupActive) return;
    const TWeakObjectPtr<ARedFactionBrowserCharacter> Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    const uint64 BodySerial = Body.IsValid() ? Body->GetCorpsePresentationOperationSerial() : 0;
    AActor* BodyOwner = Body.IsValid() ? Body->GetOwner() : nullptr;
    FPlayerCorpseControllerContext Context;
    if (!Context.Capture(this) || !Self.IsValid() || IsActorBeingDestroyed()) return;
    const uint64 SpawnRevision = AuthoredSpawnRevision;
    if (++PlayerCorpseCleanupSequence == 0) ++PlayerCorpseCleanupSequence;
    uint64 Sequence = PlayerCorpseCleanupSequence;
    bPlayerCorpseRetirementActive = false;
    const auto PureCurrent = [&]()
    {
        return Self.IsValid() && !IsActorBeingDestroyed() && Context.PureCurrent() &&
            AuthoredSpawnRevision == SpawnRevision && PlayerCorpseCleanupSequence == Sequence;
    };
    ReleaseAllHeldWeaponFire();
    if (!PureCurrent() || !Context.Current() || !PureCurrent()) return;
    ClearRetainedPlayerCorpse();
    if (++Sequence == 0) ++Sequence;
    if (!PureCurrent() || !Context.Current() || !PureCurrent()) return;
    bPlayerCorpseCleanupActive = true;
    ON_SCOPE_EXIT
    {
        if (Self.IsValid() && PlayerCorpseCleanupSequence == Sequence)
            bPlayerCorpseCleanupActive = false;
    };
    if (Body.IsValid())
    {
        if (GetPawn() != Body.Get() || Body->IsActorBeingDestroyed() || Body->GetController() != this) return;
        if (Body->GetCorpsePresentationOperationSerial() != BodySerial || Body->GetOwner() != BodyOwner) return;
        UnPossess();
        Context.PawnRaw = nullptr; Context.Pawn.Reset();
        // UnPossess clears the body's owner. Expecting the old one here left the
        // living body of the last round standing in the level for good.
        const auto BodyCurrent = [&]()
        {
            return PureCurrent() && Body.IsValid() && !Body->IsActorBeingDestroyed() &&
                !Body->GetController() && !Body->GetOwner() &&
                Body->GetCorpsePresentationOperationSerial() == BodySerial;
        };
        if (!BodyCurrent() || Body->GetWorld() != Context.World.Get() ||
            !Context.Current() || !BodyCurrent()) return;
        if (!Body->Destroy())
        {
            // Retain an owned refused-destruction body for the next cleanup.
            if (BodyCurrent()) PendingPlayerDeathBodies.AddUnique(Body);
            return;
        }
    }
    if (!PureCurrent() || !Context.Current() || !PureCurrent()) return;
    MatchPresentationPawn.Reset();
    bMatchPresentationSuppressed = false;
}

void ARedFactionBrowserPlayerController::UpdateLocalMultiplayerMatchPresentation()
{
    const auto* State = GetWorld() ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    const bool bSuppressed = State && State->IsLocalMultiplayerSession() && !State->IsLocalMultiplayerGameplayActive();
    const auto* Player = GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (IsLocalPlayerController() && State && State->IsLocalMultiplayerSession() && Player &&
        State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Intermission &&
        Player->IsReadyForSession(State->GetSessionSnapshot()) &&
        PresentedLocalIntermissionSessionRevision != State->GetSessionSnapshot().SessionRevision)
    {
        if (BrowserWidget.IsValid()) { BrowserWidget->SetVisibility(EVisibility::Collapsed); }
        if (DevMenuWidget.IsValid()) { DevMenuWidget->SetVisibility(EVisibility::Collapsed); }
        EnterLoadedRedFactionLevel();
        PresentedLocalIntermissionSessionRevision = State->GetSessionSnapshot().SessionRevision;
        if (auto* Session = ResolveLocalMultiplayerSubsystem(this)) { Session->MarkPlaying(); }
    }
    if (MatchPresentationPawn.Get() == Body && bMatchPresentationSuppressed == bSuppressed) { return; }
    MatchPresentationPawn = Body;
    bMatchPresentationSuppressed = bSuppressed;
    if (State && State->IsLocalMultiplayerSession())
    {
        if (auto* Level = State->GetSessionSnapshot().ImportedLevelActor.Get())
        { Level->SetImportedWorldPaused(bSuppressed); }
    }
    if (bSuppressed)
    {
        ReleaseAllHeldWeaponFire();
        CancelActiveWeaponBurst();
        ResetAuthoritativeWeaponAltLockState();
        CancelPredictedWeaponBurst();
        bPlayerRespawnRequestPending = false;
    }
    if (Body) { Body->SetPreviewWorldPaused(bSuppressed); }
}

void ARedFactionBrowserPlayerController::TryEnterLocalMultiplayerGameplay()
{
    const ARedFactionMultiplayerGameState* State = GetWorld()
        ? GetWorld()->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    const ARedFactionMultiplayerPlayerState* StateForPlayer =
        GetPlayerState<ARedFactionMultiplayerPlayerState>();
    const ARedFactionBrowserCharacter* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!IsLocalPlayerController() || !State || !State->IsLocalMultiplayerSession() ||
        !StateForPlayer || !StateForPlayer->IsReadyForSession(State->GetSessionSnapshot()) ||
        !Body || Body->IsCombatDead() ||
        !IsMultiplayerLevelConnectionReady(State->GetSessionSnapshot().ImportedLevelActor,
            State->GetSessionSnapshot().LevelIdentity.Generation) ||
        PresentedLocalMultiplayerSessionRevision == State->GetSessionSnapshot().SessionRevision)
    {
        return;
    }
    if (BrowserWidget.IsValid())
    {
        BrowserWidget->SetVisibility(EVisibility::Collapsed);
    }
    if (DevMenuWidget.IsValid())
    {
        DevMenuWidget->SetVisibility(EVisibility::Collapsed);
    }
    EnterLoadedRedFactionLevel();
    PresentedLocalMultiplayerSessionRevision = State->GetSessionSnapshot().SessionRevision;
    if (URedFactionLocalMultiplayerSubsystem* Session = ResolveLocalMultiplayerSubsystem(this))
    {
        Session->MarkPlaying();
    }
    UE_LOG(LogRedFactionBrowser, Log, TEXT("LAN gameplay entered name=%s generation=%lld."),
        *StateForPlayer->GetPlayerName(),State->GetSessionSnapshot().LevelIdentity.Generation);
}

bool ARedFactionBrowserPlayerController::IsRedFactionMainMenuVisible() const
{
    if (!MainMenuWidget.IsValid())
    {
        return false;
    }
    const EVisibility Visibility = MainMenuWidget->GetVisibility();
    return Visibility == EVisibility::Visible || Visibility == EVisibility::SelfHitTestInvisible || Visibility == EVisibility::HitTestInvisible;
}

void ARedFactionBrowserPlayerController::ToggleBrowser()
{
    EnsureBrowser();
    if (!BrowserWidget.IsValid())
    {
        return;
    }

    const EVisibility CurrentVisibility = BrowserWidget->GetVisibility();
    const bool bShouldShow = CurrentVisibility == EVisibility::Collapsed || CurrentVisibility == EVisibility::Hidden;
    if (bShouldShow && DevMenuWidget.IsValid())
    {
        DevMenuWidget->SetVisibility(EVisibility::Collapsed);
    }
    if (bShouldShow && MainMenuWidget.IsValid())
    {
        bMainMenuUnderBrowser = IsRedFactionMainMenuVisible();
        MainMenuWidget->StopMainMenuMusic();
        MainMenuWidget->SetVisibility(EVisibility::Collapsed);
    }

    BrowserWidget->SetVisibility(bShouldShow ? EVisibility::Visible : EVisibility::Collapsed);
    if (!bShouldShow && bMainMenuUnderBrowser && MainMenuWidget.IsValid() && !HasActiveRedFactionSession())
    {
        // Closed without a choice: back to the menu, not into an empty world.
        MainMenuWidget->SetVisibility(EVisibility::Visible);
        if (ActiveMoviePurpose == ERedFactionMoviePurpose::None &&
            !GetWorldTimerManager().IsTimerActive(StartupTransitionTimerHandle)) MainMenuWidget->ShowMainMenu();
    }
    UpdateInputModeForMenus();
}

bool ARedFactionBrowserPlayerController::IsBrowserVisible() const
{
    if (!BrowserWidget.IsValid())
    {
        return false;
    }

    const EVisibility Visibility = BrowserWidget->GetVisibility();
    return Visibility == EVisibility::Visible || Visibility == EVisibility::SelfHitTestInvisible || Visibility == EVisibility::HitTestInvisible;
}

void ARedFactionBrowserPlayerController::ToggleDevMenu()
{
    EnsureBrowser();
    if (!DevMenuWidget.IsValid())
    {
        return;
    }

    const EVisibility CurrentVisibility = DevMenuWidget->GetVisibility();
    const bool bShouldShow = CurrentVisibility == EVisibility::Collapsed || CurrentVisibility == EVisibility::Hidden;
    if (bShouldShow && BrowserWidget.IsValid())
    {
        BrowserWidget->SetVisibility(EVisibility::Collapsed);
    }
    if (bShouldShow && MainMenuWidget.IsValid())
    {
        MainMenuWidget->StopMainMenuMusic();
        MainMenuWidget->SetVisibility(EVisibility::Collapsed);
    }

    DevMenuWidget->SetVisibility(bShouldShow ? EVisibility::Visible : EVisibility::Collapsed);
    UpdateInputModeForMenus();
}

bool ARedFactionBrowserPlayerController::IsDevMenuVisible() const
{
    if (!DevMenuWidget.IsValid())
    {
        return false;
    }

    const EVisibility Visibility = DevMenuWidget->GetVisibility();
    return Visibility == EVisibility::Visible || Visibility == EVisibility::SelfHitTestInvisible || Visibility == EVisibility::HitTestInvisible;
}

void ARedFactionBrowserPlayerController::SetGraphicsPipeline(
    const ERedFactionGraphicsPipeline NewGraphicsPipeline)
{
    // This public compatibility entry point now honors the single Experience
    // contract. Internal graphics-only propagation uses
    // ApplyGraphicsPipelineSelection.
    SetExperience(
        ResolveExperienceFromGraphicsPipeline(NewGraphicsPipeline));
}

void ARedFactionBrowserPlayerController::SetExperience(
    const ERedFactionExperience NewExperience)
{
    Experience = NewExperience == ERedFactionExperience::Original
        ? ERedFactionExperience::Original
        : ERedFactionExperience::Unreal;
    const FRedFactionExperienceProfile ExperienceProfile =
        FRedFactionExperienceProfile::ForExperience(Experience);
    TGuardValue<bool> ApplyingExperienceGuard(
        bApplyingExperienceSelection,
        true);

    // These hidden switches remain feature-availability gates on the level.
    // Keep them enabled so the selected graphics profile, rather than stale
    // menu state, owns the actual Original/Unreal presentation decision.
    bDevSpawnLevelLights = true;
    bDevApplyImportedEnvironmentLighting = true;
    bDevUseLumenForImportedLevels = true;
    bDevSpawnSkyAtmosphereForImportedLevels = true;
    bDevUseVolumetricFogForImportedLevels = true;
    bDevUseRealTimeSkyCapture = true;

    SetGlassPipeline(ExperienceProfile.GlassPipeline);
    SetAssetDestructionPipeline(
        ExperienceProfile.AssetDestructionPipeline);
    SetUnrealGeoDestructionPipeline(
        ExperienceProfile.UnrealGeoDestructionPipeline);
    SetRespawnPipeline(ExperienceProfile.RespawnPipeline);
    ApplyGraphicsPipelineSelection(ExperienceProfile.GraphicsPipeline);

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Experience set to %s (graphics=%s, UnrealGeo=%s, assets=%s, glass=%s, respawn=%s)."),
        Experience == ERedFactionExperience::Original
            ? TEXT("Original")
            : TEXT("Unreal"),
        *URedFactionGraphicsPipelineSubsystem::DescribeGraphicsPipeline(
            GraphicsPipeline),
        DescribeUnrealGeoDestructionPipeline(
            UnrealGeoDestructionPipeline),
        *URedFactionAssetDestructionPipelineSubsystem::
            DescribeAssetDestructionPipeline(AssetDestructionPipeline),
        *URedFactionGlassPipelineSubsystem::DescribeGlassPipeline(
            GlassPipeline),
        RespawnPipeline == ERedFactionRespawnPipeline::Original
            ? TEXT("Original")
            : TEXT("Unreal"));
}

void ARedFactionBrowserPlayerController::ApplyGraphicsPipelineSelection(
    const ERedFactionGraphicsPipeline NewGraphicsPipeline)
{
    GraphicsPipeline = NewGraphicsPipeline;
    bool bBroadcastPipelineChange = false;
    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            if (GraphicsSubsystem->GetGraphicsPipeline() != GraphicsPipeline)
            {
                bBroadcastPipelineChange = true;
                GraphicsSubsystem->SetGraphicsPipeline(GraphicsPipeline);
            }
        }
    }

    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
    {
        if (!bBroadcastPipelineChange)
        {
            ApplyDevGraphicsSettingsToLevel(LevelActor);
        }
    }
    else if (!bBroadcastPipelineChange)
    {
        if (ARedFactionImportedMeshActor* MeshActor = Cast<ARedFactionImportedMeshActor>(ActivePreviewActor.Get()))
        {
            MeshActor->RefreshGraphicsPipelineVisual(GraphicsPipeline);
        }
    }

    if (!bBroadcastPipelineChange)
    {
        if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn()))
        {
            BrowserCharacter->RefreshGraphicsPipelineVisual(GraphicsPipeline);
        }
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> TargetCharacters;
    GatherTargetRespawnCharacters(TargetCharacters);
    for (const TWeakObjectPtr<ARedFactionBrowserCharacter>& SpawnedEnemyCharacter : TargetCharacters)
    {
        if (SpawnedEnemyCharacter.IsValid())
        {
            SpawnedEnemyCharacter->RefreshGraphicsPipelineVisual(GraphicsPipeline);
        }
    }
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Graphics pipeline set to %s."),
        *URedFactionGraphicsPipelineSubsystem::DescribeGraphicsPipeline(GraphicsPipeline));
}

void ARedFactionBrowserPlayerController::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewGraphicsPipeline)
{
    if (IsLocalPlayerController()) FRedFactionGameSettings::ApplyUnrealBrightness(NewGraphicsPipeline == ERedFactionGraphicsPipeline::Unreal);
    GraphicsPipeline = NewGraphicsPipeline;
    Experience = ResolveExperienceFromGraphicsPipeline(GraphicsPipeline);
    if (!bApplyingExperienceSelection && IsLocalPlayerController())
    {
        // Direct subsystem changes (including legacy console/config paths)
        // converge the hidden companion systems onto the same Experience.
        SetExperience(Experience);
    }
}

void ARedFactionBrowserPlayerController::SetAIPipeline(
    const ERedFactionAIPipeline NewAIPipeline)
{
    const ERedFactionAIPipeline ResolvedPipeline =
        ResolveRedFactionAIPipeline(NewAIPipeline);
    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionAIPipelineSubsystem* AIPipelineSubsystem =
                GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>())
        {
            if (AIPipelineSubsystem->GetAIPipeline() != ResolvedPipeline)
            {
                AIPipelineSubsystem->SetAIPipeline(ResolvedPipeline);
                // BeginPlay normally binds the synchronous subsystem delegate.
                // Preserve a useful public setter for pre-BeginPlay fixtures and
                // unusual controller construction paths as well.
                if (!AIPipelineChangedHandle.IsValid())
                {
                    HandleAIPipelineChanged(ResolvedPipeline);
                }
                return;
            }
        }
    }

    // Reasserting the selected mode is a repair boundary for enemies that may
    // have streamed or spawned since the last subsystem broadcast.
    HandleAIPipelineChanged(ResolvedPipeline);
}

void ARedFactionBrowserPlayerController::HandleAIPipelineChanged(
    const ERedFactionAIPipeline NewAIPipeline)
{
    const ERedFactionAIPipeline ResolvedPipeline =
        ResolveRedFactionAIPipeline(NewAIPipeline);
    const bool bPipelineChanged = AIPipeline != ResolvedPipeline;
    AIPipeline = ResolvedPipeline;

    if (HasAuthority())
    {
        ApplyAIPipelineToSpawnedEnemies();
        SynchronizeAIPipelineToOwningClient();
    }
    else if (IsLocalPlayerController() &&
        !bSynchronizingAIPipelineFromAuthority)
    {
        const UGameInstance* GameInstance = GetGameInstance();
        const URedFactionAIPipelineSubsystem* Subsystem = GameInstance
            ? GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>() : nullptr;
        // Authority synchronization broadcasts to every local controller, not
        // just the owner currently executing the client RPC.
        if (!Subsystem || !Subsystem->IsApplyingAuthoritativeAIPipeline())
        {
            ServerSetAIPipeline(AIPipeline);
        }
    }

    if (bPipelineChanged)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Dev menu AI pipeline set to %s."),
            *URedFactionAIPipelineSubsystem::DescribeAIPipeline(AIPipeline));
    }
}

void ARedFactionBrowserPlayerController::SynchronizeAIPipelineToOwningClient()
{
    if (HasAuthority() && GetNetMode() != NM_Standalone &&
        !IsLocalPlayerController() && GetNetConnection())
    {
        ClientSynchronizeAIPipeline(AIPipeline);
    }
}

void ARedFactionBrowserPlayerController::ApplyAIPipelineToSpawnedEnemies()
{
    if (!HasAuthority())
    {
        return;
    }

    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> TargetCharacters;
    GatherTargetRespawnCharacters(TargetCharacters);
    for (const TWeakObjectPtr<ARedFactionBrowserCharacter>& TargetCharacter :
        TargetCharacters)
    {
        ARedFactionBrowserCharacter* Character = TargetCharacter.Get();
        if (!IsValid(Character) ||
            Character->IsCombatDead() ||
            Character->IsMultiplayerCorpse() ||
            Character->GetAIPipeline() == AIPipeline)
        {
            continue;
        }

        // SetAIPipeline changes only backend-owned targeting/movement state;
        // identity, health, inventory, source AI fields, and the actor survive.
        Character->SetAIPipeline(AIPipeline);
    }
}

void ARedFactionBrowserPlayerController::ServerSetAIPipeline_Implementation(
    const ERedFactionAIPipeline NewAIPipeline)
{
    SetAIPipeline(ResolveRedFactionAIPipeline(NewAIPipeline));
}

void ARedFactionBrowserPlayerController::ClientSynchronizeAIPipeline_Implementation(
    const ERedFactionAIPipeline NewAIPipeline)
{
    const ERedFactionAIPipeline ResolvedPipeline =
        ResolveRedFactionAIPipeline(NewAIPipeline);
    TGuardValue<bool> SynchronizationGuard(
        bSynchronizingAIPipelineFromAuthority,
        true);

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionAIPipelineSubsystem* AIPipelineSubsystem =
                GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>())
        {
            if (AIPipelineSubsystem->GetAIPipeline() != ResolvedPipeline)
            {
                AIPipelineSubsystem->ApplyAuthoritativeAIPipeline(ResolvedPipeline);
                if (!AIPipelineChangedHandle.IsValid())
                {
                    HandleAIPipelineChanged(ResolvedPipeline);
                }
                return;
            }
        }
    }

    HandleAIPipelineChanged(ResolvedPipeline);
}

#if WITH_DEV_AUTOMATION_TESTS
int32 ARedFactionBrowserPlayerController::GetFunctionCallspace(UFunction* Function, FFrame* Stack)
{
    if (AIPipelineRpcCapture && Function &&
        (Function->GetFName() == GET_FUNCTION_NAME_CHECKED(ARedFactionBrowserPlayerController, ServerSetAIPipeline) ||
         Function->GetFName() == GET_FUNCTION_NAME_CHECKED(ARedFactionBrowserPlayerController, ClientSynchronizeAIPipeline)))
    {
        return FunctionCallspace::Remote;
    }
    return Super::GetFunctionCallspace(Function, Stack);
}

bool ARedFactionBrowserPlayerController::CallRemoteFunction(
    UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack)
{
    if (AIPipelineRpcCapture && Function &&
        (Function->GetFName() == GET_FUNCTION_NAME_CHECKED(ARedFactionBrowserPlayerController, ServerSetAIPipeline) ||
         Function->GetFName() == GET_FUNCTION_NAME_CHECKED(ARedFactionBrowserPlayerController, ClientSynchronizeAIPipeline)))
    {
        const FEnumProperty* PipelineProperty = FindFProperty<FEnumProperty>(Function, TEXT("NewAIPipeline"));
        check(PipelineProperty);
        const int64 PipelineValue = PipelineProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(
            PipelineProperty->ContainerPtrToValuePtr<void>(Parameters));
        AIPipelineRpcCapture(Function->GetFName(), static_cast<ERedFactionAIPipeline>(PipelineValue));
        return true;
    }
    return Super::CallRemoteFunction(Function, Parameters, OutParms, Stack);
}
#endif

void ARedFactionBrowserPlayerController::SetGlassPipeline(
    const ERedFactionGlassPipeline NewGlassPipeline)
{
    const ERedFactionGlassPipeline ResolvedPipeline =
        ResolveRedFactionGlassPipeline(NewGlassPipeline);
    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGlassPipelineSubsystem* GlassPipelineSubsystem =
                GameInstance->GetSubsystem<URedFactionGlassPipelineSubsystem>())
        {
            if (GlassPipelineSubsystem->GetGlassPipeline() != ResolvedPipeline)
            {
                GlassPipelineSubsystem->SetGlassPipeline(ResolvedPipeline);
                // Normal BeginPlay delegates update the controller
                // synchronously. Preserve convergence for a controller that
                // is spawned into an already-running world before its
                // delegate registration has executed.
                if (GlassPipeline != ResolvedPipeline)
                {
                    HandleGlassPipelineChanged(ResolvedPipeline);
                }
                return;
            }
        }
    }
    HandleGlassPipelineChanged(ResolvedPipeline);
}

void ARedFactionBrowserPlayerController::HandleGlassPipelineChanged(
    const ERedFactionGlassPipeline NewGlassPipeline)
{
    const ERedFactionGlassPipeline ResolvedPipeline =
        ResolveRedFactionGlassPipeline(NewGlassPipeline);
    const bool bPipelineChanged = GlassPipeline != ResolvedPipeline;
    GlassPipeline = ResolvedPipeline;

    if (HasAuthority())
    {
        ApplyGlassPipelineToImportedLevels();
    }
    else if (IsLocalPlayerController())
    {
        ServerSetGlassPipeline(GlassPipeline);
    }

    if (bPipelineChanged)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Dev menu glass pipeline set to %s."),
            *URedFactionGlassPipelineSubsystem::DescribeGlassPipeline(
                GlassPipeline));
    }
}

void ARedFactionBrowserPlayerController::ApplyGlassPipelineToImportedLevels()
{
    if (!HasAuthority() || !GetWorld())
    {
        return;
    }
    for (TActorIterator<ARedFactionImportedLevelActor> It(GetWorld()); It; ++It)
    {
        if (IsValid(*It))
        {
            It->SetGlassPipeline(GlassPipeline);
        }
    }
}

void ARedFactionBrowserPlayerController::ServerSetGlassPipeline_Implementation(
    const ERedFactionGlassPipeline NewGlassPipeline)
{
    // The server owns future pane-break semantics; the level property then
    // replicates the selected mode to every client and late joiner.
    SetGlassPipeline(NewGlassPipeline);
}

void ARedFactionBrowserPlayerController::SetAssetDestructionPipeline(
    const ERedFactionAssetDestructionPipeline NewAssetDestructionPipeline)
{
    const ERedFactionAssetDestructionPipeline ResolvedPipeline =
        ResolveRedFactionAssetDestructionPipeline(
            NewAssetDestructionPipeline);
    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionAssetDestructionPipelineSubsystem* AssetSubsystem =
                GameInstance->GetSubsystem<
                    URedFactionAssetDestructionPipelineSubsystem>())
        {
            if (AssetSubsystem->GetAssetDestructionPipeline() !=
                ResolvedPipeline)
            {
                AssetSubsystem->SetAssetDestructionPipeline(
                    ResolvedPipeline);
                if (AssetDestructionPipeline != ResolvedPipeline)
                {
                    HandleAssetDestructionPipelineChanged(
                        ResolvedPipeline);
                }
                return;
            }
        }
    }
    HandleAssetDestructionPipelineChanged(ResolvedPipeline);
}

void ARedFactionBrowserPlayerController::
HandleAssetDestructionPipelineChanged(
    const ERedFactionAssetDestructionPipeline NewAssetDestructionPipeline)
{
    const ERedFactionAssetDestructionPipeline ResolvedPipeline =
        ResolveRedFactionAssetDestructionPipeline(
            NewAssetDestructionPipeline);
    const bool bPipelineChanged =
        AssetDestructionPipeline != ResolvedPipeline;
    AssetDestructionPipeline = ResolvedPipeline;

    if (HasAuthority())
    {
        ApplyAssetDestructionPipelineToImportedLevels();
    }
    else if (IsLocalPlayerController())
    {
        ServerSetAssetDestructionPipeline(AssetDestructionPipeline);
    }

    if (bPipelineChanged)
    {
        UE_LOG(
            LogRedFactionBrowser,
            Log,
            TEXT("Dev menu asset destruction pipeline set to %s."),
            *URedFactionAssetDestructionPipelineSubsystem::
                DescribeAssetDestructionPipeline(
                    AssetDestructionPipeline));
    }
}

void ARedFactionBrowserPlayerController::
ApplyAssetDestructionPipelineToImportedLevels()
{
    if (!HasAuthority() || !GetWorld())
    {
        return;
    }
    for (TActorIterator<ARedFactionImportedLevelActor> It(GetWorld()); It; ++It)
    {
        if (IsValid(*It))
        {
            It->SetAssetDestructionPipeline(AssetDestructionPipeline);
        }
    }
}

void ARedFactionBrowserPlayerController::
ServerSetAssetDestructionPipeline_Implementation(
    const ERedFactionAssetDestructionPipeline NewAssetDestructionPipeline)
{
    // Future prop deaths are server-owned. Each committed death keeps its own
    // immutable pipeline stamp, so this selection cannot reinterpret history.
    SetAssetDestructionPipeline(NewAssetDestructionPipeline);
}

void ARedFactionBrowserPlayerController::ServerSetPlayerDeveloperToggles_Implementation(
    const bool bAllWeapons,
    const bool bInfiniteAmmo,
    const bool bNoClip)
{
    bDevAllWeapons = bAllWeapons;
    bDevInfiniteAmmo = bInfiniteAmmo;
    bDevNoClip = bNoClip;
    ApplyPlayerDeveloperTogglesToPawn();
}

void ARedFactionBrowserPlayerController::SetUnrealGeoDestructionPipeline(
    const EUnrealGeoDestructionPipeline NewPipeline)
{
    UnrealGeoDestructionPipeline = ResolveRecordedUnrealGeoDestructionPipeline(NewPipeline);
    bUnrealGeoPipelineSelectionPendingServer = !HasAuthority();
    ARedFactionImportedLevelActor* LevelActor =
        ResolveGameplayImportedLevelActor();
    if (!LevelActor && GetNetMode() == NM_Standalone)
    {
        // A standalone import can receive dev settings before it publishes its
        // gameplay descriptor. Network sessions must never fall back to a
        // stale local preview identity.
        LevelActor =
            Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get());
    }
    if (LevelActor)
    {
        if (HasAuthority())
        {
            LevelActor->SetUnrealGeoDestructionPipeline(
                UnrealGeoDestructionPipeline);
        }
        else if (LevelActor->IsImportedLevelReadyForNetworkGameplay())
        {
            ServerSetUnrealGeoDestructionPipeline(
                LevelActor,
                LevelActor->GetImportedLevelGeneration(),
                UnrealGeoDestructionPipeline);
        }
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu UnrealGeo future-operation pipeline set to %s."),
        DescribeUnrealGeoDestructionPipeline(UnrealGeoDestructionPipeline));
}

void ARedFactionBrowserPlayerController::SetRespawnPipeline(
    const ERedFactionRespawnPipeline NewRespawnPipeline)
{
    RespawnPipeline = NewRespawnPipeline;
    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu respawn pipeline set to %s."),
        RespawnPipeline == ERedFactionRespawnPipeline::Original
            ? TEXT("Original Respawn")
            : TEXT("Unreal Respawn"));
}

void ARedFactionBrowserPlayerController::SetHideMarkersEnabled(const bool bEnabled)
{
    bDevHideMarkers = bEnabled;

    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
    {
        ApplyDevGraphicsSettingsToLevel(LevelActor);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu hide markers toggle set to %s."),
        bDevHideMarkers ? TEXT("true") : TEXT("false"));
}

void ARedFactionBrowserPlayerController::SetDamageKeptToGeoRegions(const bool bKept)
{
    bDamageKeptToGeoRegions = bKept;
    if (auto* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get())) LevelActor->SetDamageKeptToGeoRegions(bKept);
}

void ARedFactionBrowserPlayerController::SetVisibleGeoRegionsEnabled(
    const bool bEnabled)
{
    bDevVisibleGeoRegions = bEnabled;

    if (ARedFactionImportedLevelActor* LevelActor =
            Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
    {
        LevelActor->SetGeoRegionsVisible(bDevVisibleGeoRegions);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu Visible GeoRegions toggle set to %s."),
        bDevVisibleGeoRegions ? TEXT("true") : TEXT("false"));
}

void ARedFactionBrowserPlayerController::SetDestructionDisabled(const bool bDisabled)
{
    bDevDisableDestruction = bDisabled;

    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
    {
        ApplyDevGraphicsSettingsToLevel(LevelActor);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu destruction toggle set to %s."),
        bDevDisableDestruction ? TEXT("disabled") : TEXT("enabled"));
}

void ARedFactionBrowserPlayerController::SetPauseWorldEnabled(const bool bEnabled)
{
    bPauseWorldExceptPlayer = bEnabled;

    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
    {
        ApplyDevGraphicsSettingsToLevel(LevelActor);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu pause world toggle set to %s."),
        bPauseWorldExceptPlayer ? TEXT("true") : TEXT("false"));
}

void ARedFactionBrowserPlayerController::SetPlayerDamageDisabled(const bool bDisabled)
{
    bDevDisablePlayerDamage = bDisabled;

    if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        BrowserCharacter->SetDecodedWeaponDamageDisabled(bDevDisablePlayerDamage);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu player damage toggle set to %s."),
        bDevDisablePlayerDamage ? TEXT("disabled") : TEXT("enabled"));
}

void ARedFactionBrowserPlayerController::SetAllWeaponsEnabled(
    const bool bEnabled)
{
    bDevAllWeapons = bEnabled;
    ApplyPlayerDeveloperTogglesToPawn();
    if (!HasAuthority() && IsLocalPlayerController())
    {
        ServerSetPlayerDeveloperToggles(
            bDevAllWeapons,
            bDevInfiniteAmmo,
            bDevNoClip);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu player-only All Weapons set to %s."),
        bDevAllWeapons ? TEXT("true") : TEXT("false"));
}

void ARedFactionBrowserPlayerController::SetInfiniteAmmoEnabled(const bool bEnabled)
{
    bDevInfiniteAmmo = bEnabled;
    ApplyPlayerDeveloperTogglesToPawn();
    if (!HasAuthority() && IsLocalPlayerController())
    {
        ServerSetPlayerDeveloperToggles(
            bDevAllWeapons,
            bDevInfiniteAmmo,
            bDevNoClip);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu player-only infinite ammo set to %s."),
        bDevInfiniteAmmo ? TEXT("true") : TEXT("false"));
}

void ARedFactionBrowserPlayerController::SetNoClipEnabled(const bool bEnabled)
{
    bDevNoClip = bEnabled;
    ApplyPlayerDeveloperTogglesToPawn();
    if (!HasAuthority() && IsLocalPlayerController())
    {
        ServerSetPlayerDeveloperToggles(
            bDevAllWeapons,
            bDevInfiniteAmmo,
            bDevNoClip);
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Dev menu player-only no clip set to %s."),
        bDevNoClip ? TEXT("true") : TEXT("false"));
}

void ARedFactionBrowserPlayerController::SetRetailHUDLayerEnabled(
    const ERedFactionHUDLayer Layer,
    const bool bEnabled)
{
    RetailHUDVisibility.SetLayerEnabled(Layer, bEnabled);
    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Original HUD visibility mask set to 0x%03X."),
        RetailHUDVisibility.ToRetailSaveMask());
}

void ARedFactionBrowserPlayerController::ApplyPlayerDeveloperTogglesToPawn()
{
    if (ARedFactionBrowserCharacter* BrowserCharacter =
            Cast<ARedFactionBrowserCharacter>(GetPawn()))
    {
        BrowserCharacter->SetDeveloperInfiniteAmmoEnabled(bDevInfiniteAmmo);
        BrowserCharacter->SetDeveloperNoClipEnabled(bDevNoClip);
        if (bDevAllWeapons && HasAuthority() && !BrowserCharacter->IsCombatDead())
        {
            FString GrantError;
            if (!BrowserCharacter->GrantDeveloperAllWeapons(GrantError) &&
                !GrantError.IsEmpty())
            {
                UE_LOG(
                    LogRedFactionBrowser,
                    Warning,
                    TEXT("Unable to apply All Weapons to %s: %s"),
                    *GetNameSafe(BrowserCharacter),
                    *GrantError);
            }
        }
    }
}

void ARedFactionBrowserPlayerController::ApplyDevGraphicsSettingsToLevel(ARedFactionImportedLevelActor* LevelActor)
{
    if (!LevelActor)
    {
        return;
    }

    LevelActor->bSpawnLevelLights = bDevSpawnLevelLights;
    LevelActor->bApplyImportedEnvironmentLighting = bDevApplyImportedEnvironmentLighting;
    LevelActor->bUseLumenForImportedLevels = bDevUseLumenForImportedLevels;
    LevelActor->bSpawnSkyAtmosphereForImportedLevels = bDevSpawnSkyAtmosphereForImportedLevels;
    LevelActor->bUseVolumetricFogForImportedLevels = bDevUseVolumetricFogForImportedLevels;
    LevelActor->bUseRealTimeSkyCapture = bDevUseRealTimeSkyCapture;
    // Keep the complete topology resident while destruction is disabled. Only
    // operation admission is toggled, so enabling it later needs no reimport.
    LevelActor->bEnableUnrealGeo = true;
    LevelActor->bEnableGeomod = !bDevDisableDestruction;
    if (HasAuthority())
    {
        LevelActor->SetUnrealGeoDestructionPipeline(
            UnrealGeoDestructionPipeline);
    }
    LevelActor->SetGlassPipeline(GlassPipeline);
    LevelActor->SetAssetDestructionPipeline(AssetDestructionPipeline);
    LevelActor->SetMarkersHidden(bDevHideMarkers);
    LevelActor->SetGeoRegionsVisible(bDevVisibleGeoRegions);
    LevelActor->SetDamageKeptToGeoRegions(bDamageKeptToGeoRegions);
    LevelActor->SetImportedSceneInteractionsEnabled(bDevBuildImportedSceneInteractions);
    LevelActor->SetGraphicsPipeline(GraphicsPipeline);
    LevelActor->SetImportedWorldPaused(bPauseWorldExceptPlayer);

    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> TargetCharacters;
    GatherTargetRespawnCharacters(TargetCharacters);
    for (const TWeakObjectPtr<ARedFactionBrowserCharacter>& SpawnedEnemyCharacter : TargetCharacters)
    {
        if (SpawnedEnemyCharacter.IsValid())
        {
            SpawnedEnemyCharacter->SetPreviewWorldPaused(bPauseWorldExceptPlayer);
        }
    }
}

FText ARedFactionBrowserPlayerController::GetDevMenuExperienceStatusText() const
{
    return FText::FromString(
        Experience == ERedFactionExperience::Unreal
            ? FString::Printf(TEXT("Unreal Experience: PBR materials, %s (quality settings apply), inverse-square dynamic lights, modern shadows and fog, unbounded UnrealGeo operations, live-source asset fracture, Chaos glass, and automatic respawn."),
                FRedFactionModernLightingPolicy::ForRuntime(bDevUseLumenForImportedLevels).Describe())
            : FString(TEXT("Original Experience: RF lightmaps and detail modulation, source-ordered projected lighting with the 32-light budget, original fog and shadows, bounded GeoMod semantics, decoded replacement debris, RF glass particles, and manual respawn.")));
}

FText ARedFactionBrowserPlayerController::GetDevMenuActiveLevelText() const
{
    if (const ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
    {
        return FText::FromString(FString::Printf(
            TEXT("Active Level: %s | Experience: %s | Alt AI: %s | Glass Breaks: %d | All Weapons: %s | Infinite Ammo: %s | No Clip: %s | Pause World: %s | Destruction: %s | Markers: %s | GeoRegions: %s | Scene Interactions: %s"),
            *LevelActor->ImportedLevel.LogicalFileName,
            Experience == ERedFactionExperience::Original
                ? TEXT("Original")
                : TEXT("Unreal"),
            AIPipeline == ERedFactionAIPipeline::Unreal
                ? TEXT("ON")
                : TEXT("OFF"),
            LevelActor->GetGlassBreakCount(),
            bDevAllWeapons ? TEXT("ON") : TEXT("OFF"),
            bDevInfiniteAmmo ? TEXT("ON") : TEXT("OFF"),
            bDevNoClip ? TEXT("ON") : TEXT("OFF"),
            bPauseWorldExceptPlayer ? TEXT("ON") : TEXT("OFF"),
            bDevDisableDestruction ? TEXT("DISABLED") : TEXT("ENABLED"),
            bDevHideMarkers ? TEXT("HIDDEN") : TEXT("VISIBLE"),
            bDevVisibleGeoRegions ? TEXT("VISIBLE") : TEXT("HIDDEN"),
            bDevBuildImportedSceneInteractions ? TEXT("ON") : TEXT("OFF")));
    }

    return FText::FromString(FString::Printf(
        TEXT("Active Level: None loaded | Experience: %s | Alt AI: %s | All Weapons: %s | Infinite Ammo: %s | No Clip: %s | GeoRegions: %s. Settings will apply to the next imported level."),
        Experience == ERedFactionExperience::Original
            ? TEXT("Original")
            : TEXT("Unreal"),
        AIPipeline == ERedFactionAIPipeline::Unreal
            ? TEXT("ON")
            : TEXT("OFF"),
        bDevAllWeapons ? TEXT("ON") : TEXT("OFF"),
        bDevInfiniteAmmo ? TEXT("ON") : TEXT("OFF"),
        bDevNoClip ? TEXT("ON") : TEXT("OFF"),
        bDevVisibleGeoRegions ? TEXT("VISIBLE") : TEXT("HIDDEN")));
}

bool ARedFactionBrowserPlayerController::IsAnyMenuVisible() const
{
    return IsBrowserVisible() || IsDevMenuVisible() || IsRedFactionMainMenuVisible();
}

int32 ARedFactionBrowserPlayerController::FindPreferredLevelRespawnIndex(const ARedFactionImportedLevelActor* LevelActor) const
{
    if (!LevelActor)
    {
        return INDEX_NONE;
    }

    const TArray<FRedFactionRespawnPoint>& RespawnPoints = LevelActor->ImportedLevel.RespawnPoints;
    for (int32 RespawnIndex = 0; RespawnIndex < RespawnPoints.Num(); ++RespawnIndex)
    {
        const FRedFactionRespawnPoint& RespawnPoint = RespawnPoints[RespawnIndex];
        const bool bNeutralRespawn = (!RespawnPoint.bRedTeam && !RespawnPoint.bBlueTeam) || (RespawnPoint.bRedTeam && RespawnPoint.bBlueTeam);
        if (bNeutralRespawn)
        {
            return RespawnIndex;
        }
    }

    return RespawnPoints.Num() > 0 ? 0 : INDEX_NONE;
}

void ARedFactionBrowserPlayerController::EnsureBrowser()
{
    if (!IsLocalPlayerController())
    {
        UE_LOG(LogRedFactionBrowser, Verbose, TEXT("EnsureBrowser skipped because controller is not local."));
        return;
    }

    if (BrowserOverlayWidget.IsValid())
    {
        UE_LOG(LogRedFactionBrowser, Verbose, TEXT("EnsureBrowser skipped because overlay already exists."));
        return;
    }

    if (!GEngine || !GEngine->GameViewport)
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("EnsureBrowser could not attach UI because GameViewport is unavailable."));
        return;
    }

    SAssignNew(BrowserWidget, SRedFactionAssetBrowser)
        .OwnerController(this);

    SAssignNew(MainMenuWidget, SRedFactionMainMenu)
        .OwnerController(this)
        .Visibility(EVisibility::Collapsed);

    auto MakeRetailHUDLayerToggle = [this](
        const ERedFactionHUDLayer Layer,
        const TCHAR* Label) -> TSharedRef<SWidget>
    {
        return SNew(SCheckBox)
            .IsChecked_Lambda([this, Layer]()
            {
                return RetailHUDVisibility.IsLayerEnabled(Layer)
                    ? ECheckBoxState::Checked
                    : ECheckBoxState::Unchecked;
            })
            .OnCheckStateChanged_Lambda([this, Layer](const ECheckBoxState NewState)
            {
                SetRetailHUDLayerEnabled(
                    Layer,
                    NewState == ECheckBoxState::Checked);
            })
            [
                SNew(STextBlock)
                .Text(FText::FromString(Label))
            ];
    };

    SAssignNew(DevMenuWidget, SBorder)
    .Padding(18.0f)
    .Visibility(EVisibility::Collapsed)
    [
        SNew(SBox)
        .WidthOverride(420.0f)
        .MaxDesiredHeight_Lambda([]()
        {
            const auto* Viewport = GEngine && GEngine->GameViewport ? GEngine->GameViewport->Viewport : nullptr;
            return FOptionalSize(Viewport ? FMath::Max(120.0f, Viewport->GetSizeXY().Y - 84.0f) : 640.0f);
        })
        [
            SNew(SScrollBox)
            + SScrollBox::Slot()
            [
            SNew(SVerticalBox)
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("Dev Menu")))
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 6.0f, 0.0f, 12.0f)
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("Press M to close. These options apply to the current imported level and future level loads.")))
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 12.0f)
            [ BuildDevGameModeControls() ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 0.0f, 0.0f, 8.0f)
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("Options")))
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 0.0f, 0.0f, 8.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        auto* Instance = GetGameInstance();
                        auto* VR = Instance ? Instance->GetSubsystem<URedFactionVRSubsystem>() : nullptr;
                        return IsLocalController() && VR && VR->CanToggle();
                    })
                    .IsChecked_Lambda([this]()
                    {
                        auto* Instance = GetGameInstance();
                        auto* VR = Instance ? Instance->GetSubsystem<URedFactionVRSubsystem>() : nullptr;
                        return VR && VR->IsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
                    {
                        if (auto* Instance = GetGameInstance(); IsLocalController() && Instance)
                            if (auto* VR = Instance->GetSubsystem<URedFactionVRSubsystem>())
                                VR->SetEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("VR (DK2VR)"))) ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                [
                    SNew(STextBlock).AutoWrapText(true)
                    .Text(FText::FromString(TEXT("Immersive DK2 stereo with head rotation. An open DK2VR app switches to this game automatically; turning VR off returns its previous view.")))
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(STextBlock).AutoWrapText(true)
                    .Text_Lambda([this]()
                    {
                        auto* Instance = GetGameInstance();
                        auto* VR = Instance ? Instance->GetSubsystem<URedFactionVRSubsystem>() : nullptr;
                        return VR ? VR->GetStatusText() : FText::FromString(TEXT("VR unavailable"));
                    })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
                [
                    SNew(SButton)
                    .Text(FText::FromString(TEXT("Recenter VR")))
                    .IsEnabled_Lambda([this]()
                    {
                        auto* Instance = GetGameInstance();
                        auto* VR = Instance ? Instance->GetSubsystem<URedFactionVRSubsystem>() : nullptr;
                        return IsLocalController() && VR && VR->IsEnabled();
                    })
                    .OnClicked_Lambda([this]()
                    {
                        if (auto* Instance = GetGameInstance(); IsLocalController() && Instance)
                            if (auto* VR = Instance->GetSubsystem<URedFactionVRSubsystem>()) VR->Recenter();
                        return FReply::Handled();
                    })
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 0.0f, 0.0f, 8.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Player Cheats")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this]()
                    {
                        return bDevAllWeapons
                            ? ECheckBoxState::Checked
                            : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                    {
                        SetAllWeaponsEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("All Weapons")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this]()
                    {
                        return bDevInfiniteAmmo
                            ? ECheckBoxState::Checked
                            : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                    {
                        SetInfiniteAmmoEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Infinite Ammo")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this]()
                    {
                        return bDevNoClip
                            ? ECheckBoxState::Checked
                            : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                    {
                        SetNoClipEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("No Clip")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Player only. All Weapons grants missing weapons on enable and future respawns; disabling it does not remove collected inventory. No Clip uses WASD relative to view, Jump to rise, and Crouch to descend.")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 8.0f, 0.0f, 0.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this]()
                    {
                        return AIPipeline == ERedFactionAIPipeline::Unreal
                            ? ECheckBoxState::Checked
                            : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda(
                        [this](const ECheckBoxState NewState)
                        {
                            SetAIPipeline(
                                NewState == ECheckBoxState::Checked
                                    ? ERedFactionAIPipeline::Unreal
                                    : ERedFactionAIPipeline::Original);
                        })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Alt AI")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .Text(FText::FromString(TEXT("Off uses decoded Original AI. On enables advanced Unreal combat intelligence: sight/hearing/damage memory, threat and weapon scoring, NavMesh cover/flanking with squad spacing, blast/friendly-fire safety, and projectile lead. This setting is independent of Experience and applies to live and future enemies.")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([]()
                    {
                        const IConsoleVariable* Shown = IConsoleManager::Get().FindConsoleVariable(TEXT("RF.ShowPathGrid"));
                        return Shown && Shown->GetBool() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        if (IConsoleVariable* Shown = IConsoleManager::Get().FindConsoleVariable(TEXT("RF.ShowPathGrid")))
                            Shown->Set(NewState == ECheckBoxState::Checked, ECVF_SetByConsole);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Show path grid (green: walk, orange: drop or jump pad, yellow: where characters are heading)")))
                    ]
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 8.0f, 0.0f, 0.0f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Original HUD Layers")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([]()
                    {
                        return ARedFactionBrowserHUD::UsesNativePixelHUD() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](ECheckBoxState State)
                    {
                        ARedFactionBrowserHUD::SetNativePixelHUD(State == ECheckBoxState::Checked);
                    })
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("Native HUD pixels (no scaling)"))) ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    MakeRetailHUDLayerToggle(
                        ERedFactionHUDLayer::Master,
                        TEXT("Master HUD"))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    MakeRetailHUDLayerToggle(
                        ERedFactionHUDLayer::WeaponStatus,
                        TEXT("Weapon Status"))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    MakeRetailHUDLayerToggle(
                        ERedFactionHUDLayer::PlayerStatus,
                        TEXT("Player Status"))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    MakeRetailHUDLayerToggle(
                        ERedFactionHUDLayer::PersonaMessages,
                        TEXT("Persona Messages"))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    MakeRetailHUDLayerToggle(
                        ERedFactionHUDLayer::Reticle,
                        TEXT("Reticle"))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .Text(FText::FromString(TEXT("These are RF's five independent per-player HUD flags; scanner and weapon scopes remain presentation owners outside the ordinary HUD gate.")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 8.0f, 0.0f, 0.0f)
            [
                SNew(SVerticalBox)
                .Visibility(EVisibility::Collapsed)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Respawn Policy")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return RespawnPipeline ==
                                    ERedFactionRespawnPipeline::Original
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda(
                            [this](const ECheckBoxState NewState)
                            {
                                if (NewState == ECheckBoxState::Checked)
                                {
                                    SetRespawnPipeline(
                                        ERedFactionRespawnPipeline::Original);
                                }
                            })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Original Respawn")))
                        ]
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .Padding(18.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return RespawnPipeline ==
                                    ERedFactionRespawnPipeline::Unreal
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda(
                            [this](const ECheckBoxState NewState)
                            {
                                if (NewState == ECheckBoxState::Checked)
                                {
                                    SetRespawnPipeline(
                                        ERedFactionRespawnPipeline::Unreal);
                                }
                            })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Unreal Respawn")))
                        ]
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .Text(FText::FromString(TEXT("Original requires primary or alternate fire after one second. Unreal retries automatically. Force Respawn remains automatic in either mode.")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Experience")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return Experience == ERedFactionExperience::Unreal
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                        {
                            if (NewState == ECheckBoxState::Checked)
                            {
                                SetExperience(ERedFactionExperience::Unreal);
                            }
                        })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Unreal")))
                        ]
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .Padding(18.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return Experience == ERedFactionExperience::Original
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                        {
                            if (NewState == ECheckBoxState::Checked)
                            {
                                SetExperience(ERedFactionExperience::Original);
                            }
                        })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Original")))
                        ]
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text_Lambda([this]()
                    {
                        return FText::FromString(FString::Printf(
                            TEXT("Original Gamma: %.2f (RF range 0.7-2.2)"),
                            URedFactionGraphicsPipelineSubsystem::ResolveOriginalGamma(this)));
                    })
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 3.0f, 0.0f, 0.0f)
                [
                    SNew(SBox)
                    .WidthOverride(250.0f)
                    [
                        SNew(SSlider)
                        .IsEnabled_Lambda([this]()
                        {
                            return GraphicsPipeline == ERedFactionGraphicsPipeline::Original;
                        })
                        .Value_Lambda([this]()
                        {
                            const float Gamma =
                                URedFactionGraphicsPipelineSubsystem::ResolveOriginalGamma(this);
                            return FMath::Clamp((Gamma - 0.7f) / 1.5f, 0.0f, 1.0f);
                        })
                        .OnValueChanged_Lambda([this](const float NormalizedValue)
                        {
                            if (UGameInstance* GameInstance = GetGameInstance())
                            {
                                if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                                        GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
                                {
                                    GraphicsSubsystem->SetOriginalGamma(
                                        0.7f + (FMath::Clamp(NormalizedValue, 0.0f, 1.0f) * 1.5f));
                                }
                            }
                        })
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this]()
                    {
                        return URedFactionGraphicsPipelineSubsystem::IsPBREnabledFor(GraphicsPipeline)
                            ? ECheckBoxState::Checked
                            : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                    {
                        if (UGameInstance* GameInstance = GetGameInstance())
                        {
                            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
                            {
                                GraphicsSubsystem->SetPBREnabled(NewState == ECheckBoxState::Checked);
                            }
                        }
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("PBR materials (remembered per Experience)")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return URedFactionGraphicsPipelineSubsystem::IsDismembermentEnabled()
                            ? ECheckBoxState::Checked
                            : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                    {
                        if (UGameInstance* GameInstance = GetGameInstance())
                        {
                            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
                            {
                                GraphicsSubsystem->SetDismembermentEnabled(NewState == ECheckBoxState::Checked);
                            }
                        }
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Dismemberment (Unreal graphics only)")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return FRedFactionGameSettings::IsOn(ERedFactionSetting::UnrealAnimation)
                            ? ECheckBoxState::Checked
                            : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        FRedFactionGameSettings::Set(
                            ERedFactionSetting::UnrealAnimation, NewState == ECheckBoxState::Checked ? 1.0f : 0.0f);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Unreal animation: feet, aim, weight, hits (Unreal graphics only)")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal &&
                            GlassPipeline == ERedFactionGlassPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return URedFactionGlassPhysicsSubsystem::IsSettingOn() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        URedFactionGlassPhysicsSubsystem::SetSetting(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Glass physics: cracks, pieces and shards (Unreal graphics only)")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return FRedFactionMuzzleBlast::IsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        FRedFactionMuzzleBlast::SetEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Advanced muzzle flash: fire, sparks and smoke (Unreal graphics only)")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return FRedFactionUnrealAudio::IsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        FRedFactionUnrealAudio::SetEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Room echo, muffling walls and underwater sound (Unreal graphics only)")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return FRedFactionSky::IsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        FRedFactionSky::SetEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Real sky with sun, moon and stars (Unreal graphics only)")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return FRedFactionSky::AreCloudsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        FRedFactionSky::SetCloudsEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Volumetric clouds and dust")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(SCheckBox)
                    .IsEnabled_Lambda([this]()
                    {
                        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                    })
                    .IsChecked_Lambda([]()
                    {
                        return FRedFactionSky::IsCycleEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                    {
                        FRedFactionSky::SetCycleEnabled(NewState == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("Day and night cycle")))
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text_Lambda([]()
                    {
                        return FText::FromString(FString::Printf(TEXT("Move the sky clock: +%.1f hours"), FRedFactionSky::ClockShift()));
                    })
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 3.0f, 0.0f, 0.0f)
                [
                    SNew(SBox)
                    .WidthOverride(250.0f)
                    [
                        SNew(SSlider)
                        .IsEnabled_Lambda([this]()
                        {
                            return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                        })
                        .Value_Lambda([]() { return FRedFactionSky::ClockShift() / 24.0f; })
                        .OnValueChanged_Lambda([](const float Value) { FRedFactionSky::SetClockShift(FMath::Clamp(Value, 0.0f, 0.999f) * 24.0f); })
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 6.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text_Lambda([]()
                    {
                        return FText::FromString(FString::Printf(TEXT("Length of a full day: %.0f minutes"), FRedFactionSky::DayMinutes()));
                    })
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 3.0f, 0.0f, 0.0f)
                [
                    SNew(SBox)
                    .WidthOverride(250.0f)
                    [
                        SNew(SSlider)
                        .IsEnabled_Lambda([this]()
                        {
                            return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
                        })
                        .Value_Lambda([]() { return (FRedFactionSky::DayMinutes() - 1.0f) / 59.0f; })
                        .OnValueChanged_Lambda([](const float Value) { FRedFactionSky::SetDayMinutes(1.0f + Value * 59.0f); })
                    ]
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 8.0f, 0.0f, 0.0f)
            [
                SNew(SVerticalBox)
                .Visibility(EVisibility::Collapsed)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("UnrealGeo Pipeline (new destruction)")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return UnrealGeoDestructionPipeline == EUnrealGeoDestructionPipeline::Original
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                        {
                            if (NewState == ECheckBoxState::Checked)
                            {
                                SetUnrealGeoDestructionPipeline(EUnrealGeoDestructionPipeline::Original);
                            }
                        })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Original")))
                        ]
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .Padding(18.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return UnrealGeoDestructionPipeline == EUnrealGeoDestructionPipeline::Unreal
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                        {
                            if (NewState == ECheckBoxState::Checked)
                            {
                                SetUnrealGeoDestructionPipeline(EUnrealGeoDestructionPipeline::Unreal);
                            }
                        })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Unreal")))
                        ]
                    ]
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 8.0f, 0.0f, 0.0f)
            [
                SNew(SVerticalBox)
                .Visibility(EVisibility::Collapsed)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Asset Destruction")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return AssetDestructionPipeline ==
                                    ERedFactionAssetDestructionPipeline::Original
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda(
                            [this](const ECheckBoxState NewState)
                            {
                                if (NewState == ECheckBoxState::Checked)
                                {
                                    SetAssetDestructionPipeline(
                                        ERedFactionAssetDestructionPipeline::Original);
                                }
                            })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Original Assets")))
                        ]
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .Padding(18.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return AssetDestructionPipeline ==
                                    ERedFactionAssetDestructionPipeline::UnrealGeo
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda(
                            [this](const ECheckBoxState NewState)
                            {
                                if (NewState == ECheckBoxState::Checked)
                                {
                                    SetAssetDestructionPipeline(
                                        ERedFactionAssetDestructionPipeline::UnrealGeo);
                                }
                            })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("UnrealGeo Assets")))
                        ]
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .Text_Lambda([this]()
                    {
                        return GetDevMenuExperienceStatusText();
                    })
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 8.0f, 0.0f, 0.0f)
            [
                SNew(SVerticalBox)
                .Visibility(EVisibility::Collapsed)
                + SVerticalBox::Slot()
                .AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Glass Physics")))
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return GlassPipeline == ERedFactionGlassPipeline::Original
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                        {
                            if (NewState == ECheckBoxState::Checked)
                            {
                                SetGlassPipeline(ERedFactionGlassPipeline::Original);
                            }
                        })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Original Glass")))
                        ]
                    ]
                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .Padding(18.0f, 0.0f, 0.0f, 0.0f)
                    [
                        SNew(SCheckBox)
                        .IsChecked_Lambda([this]()
                        {
                            return GlassPipeline == ERedFactionGlassPipeline::Unreal
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                        {
                            if (NewState == ECheckBoxState::Checked)
                            {
                                SetGlassPipeline(ERedFactionGlassPipeline::Unreal);
                            }
                        })
                        [
                            SNew(STextBlock)
                            .Text(FText::FromString(TEXT("Unreal Glass")))
                        ]
                    ]
                ]
                + SVerticalBox::Slot()
                .AutoHeight()
                .Padding(0.0f, 4.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .Text_Lambda([this]()
                    {
                        return GetDevMenuExperienceStatusText();
                    })
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 8.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .Visibility(EVisibility::Collapsed)
                .IsChecked_Lambda([this]()
                {
                    return bDevSpawnLevelLights ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    bDevSpawnLevelLights = (NewState == ECheckBoxState::Checked);
                    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
                    {
                        ApplyDevGraphicsSettingsToLevel(LevelActor);
                    }
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Runtime Level Lights")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .Visibility(EVisibility::Collapsed)
                .IsChecked_Lambda([this]()
                {
                    return bDevApplyImportedEnvironmentLighting ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    bDevApplyImportedEnvironmentLighting = (NewState == ECheckBoxState::Checked);
                    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
                    {
                        ApplyDevGraphicsSettingsToLevel(LevelActor);
                    }
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Imported Environment Lighting")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .Visibility(EVisibility::Collapsed)
                .IsChecked_Lambda([this]()
                {
                    return bDevUseLumenForImportedLevels ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    bDevUseLumenForImportedLevels = (NewState == ECheckBoxState::Checked);
                    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
                    {
                        ApplyDevGraphicsSettingsToLevel(LevelActor);
                    }
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Modern Indirect Lighting and Reflections")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .Visibility(EVisibility::Collapsed)
                .IsChecked_Lambda([this]()
                {
                    return bDevSpawnSkyAtmosphereForImportedLevels ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    bDevSpawnSkyAtmosphereForImportedLevels = (NewState == ECheckBoxState::Checked);
                    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
                    {
                        ApplyDevGraphicsSettingsToLevel(LevelActor);
                    }
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Sky Atmosphere")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .Visibility(EVisibility::Collapsed)
                .IsChecked_Lambda([this]()
                {
                    return bDevUseVolumetricFogForImportedLevels ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    bDevUseVolumetricFogForImportedLevels = (NewState == ECheckBoxState::Checked);
                    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
                    {
                        ApplyDevGraphicsSettingsToLevel(LevelActor);
                    }
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Volumetric Fog")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .Visibility(EVisibility::Collapsed)
                .IsChecked_Lambda([this]()
                {
                    return bDevUseRealTimeSkyCapture ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    bDevUseRealTimeSkyCapture = (NewState == ECheckBoxState::Checked);
                    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
                    {
                        ApplyDevGraphicsSettingsToLevel(LevelActor);
                    }
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Real-Time Sky Capture")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this]()
                {
                    return bDevHideMarkers ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    SetHideMarkersEnabled(NewState == ECheckBoxState::Checked);
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Hide Markers")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this]()
                {
                    return bDevVisibleGeoRegions
                        ? ECheckBoxState::Checked
                        : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    SetVisibleGeoRegionsEnabled(
                        NewState == ECheckBoxState::Checked);
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Visible GeoRegions")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this]() { return bDamageKeptToGeoRegions ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    SetMenuSetting(ERedFactionSetting::GeoRegionDamage, NewState == ECheckBoxState::Checked ? 1.0f : 0.0f);
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Keep level damage inside GeoRegions")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this]()
                {
                    return bDevBuildImportedSceneInteractions ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    bDevBuildImportedSceneInteractions = (NewState == ECheckBoxState::Checked);
                    if (ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(ActivePreviewActor.Get()))
                    {
                        ApplyDevGraphicsSettingsToLevel(LevelActor);
                    }
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Scene Interactions (Doors/Ladders)")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .ToolTipText(FText::FromString(TEXT("On: the next start loads the last Red Faction folder you picked and plays the intros into the main menu. Off: the browse panel opens first.")))
                .IsChecked(RedFactionSavedInstall::IsAutoLoadEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
                .OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
                {
                    RedFactionSavedInstall::SetAutoLoadEnabled(NewState == ECheckBoxState::Checked);
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Auto-Load Last Red Faction Folder At Start")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this]()
                {
                    return bDevDisableDestruction ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    SetDestructionDisabled(NewState == ECheckBoxState::Checked);
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Disable Destruction")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this]()
                {
                    return bDevDisablePlayerDamage ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    SetPlayerDamageDisabled(NewState == ECheckBoxState::Checked);
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("No Player Damage")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 4.0f, 0.0f, 0.0f)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this]()
                {
                    return bPauseWorldExceptPlayer ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
                {
                    SetPauseWorldEnabled(NewState == ECheckBoxState::Checked);
                })
                [
                    SNew(STextBlock)
                    .Text(FText::FromString(TEXT("Pause World")))
                ]
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 12.0f, 0.0f, 0.0f)
            [
                SNew(STextBlock)
                .Text_Lambda([this]()
                {
                    return GetDevMenuExperienceStatusText();
                })
            ]
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(0.0f, 6.0f, 0.0f, 0.0f)
            [
                SNew(STextBlock)
                .Text_Lambda([this]()
                {
                    return GetDevMenuActiveLevelText();
                })
            ]
            ]
        ]
    ];

    SAssignNew(BrowserOverlayWidget, SOverlay)
    + SOverlay::Slot()
    [
        MainMenuWidget.ToSharedRef()
    ]
    + SOverlay::Slot()
    .HAlign(HAlign_Left)
    .VAlign(VAlign_Top)
    .Padding(24.0f)
    [
        BrowserWidget.ToSharedRef()
    ]
    + SOverlay::Slot()
    .HAlign(HAlign_Right)
    .VAlign(VAlign_Top)
    .Padding(24.0f)
    [
        DevMenuWidget.ToSharedRef()
    ];

    GEngine->GameViewport->AddViewportWidgetContent(BrowserOverlayWidget.ToSharedRef(), 1000);
    BrowserWidget->RefreshInstallRootFromSubsystem();
    UE_LOG(LogRedFactionBrowser, Log, TEXT("Red Faction browser overlay added to the viewport."));
}

void ARedFactionBrowserPlayerController::ApplyMenuInputSuppression(
    const bool bShouldSuppress)
{
    if (bMenuInputSuppressionApplied == bShouldSuppress)
    {
        return;
    }

    // Controller ignore-input calls are counted, so menu refreshes must own
    // exactly one matching acquire/release pair.
    SetIgnoreMoveInput(bShouldSuppress);
    SetIgnoreLookInput(bShouldSuppress);
    bMenuInputSuppressionApplied = bShouldSuppress;
}

void ARedFactionBrowserPlayerController::UpdateInputModeForMenus()
{
    const bool bMenuVisible = IsAnyMenuVisible();
    if (!IsRedFactionMainMenuVisible()) SetGamePausedByMenu(false);

    ApplyMenuInputSuppression(bMenuVisible);
    SetShowMouseCursor(bMenuVisible);
    bEnableClickEvents = bMenuVisible;
    bEnableMouseOverEvents = bMenuVisible;

    if (bMenuVisible)
    {
        // A menu swallows the release of the scoreboard key.
        bRetailMultiplayerScoreboardHeld = false;
        FInputModeGameAndUI InputMode;
        InputMode.SetHideCursorDuringCapture(false);
        InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        SetInputMode(InputMode);
        if (IsRedFactionMainMenuVisible())
        {
            FocusRedFactionRuntimeWidget();
        }
    }
    else
    {
        FInputModeGameOnly InputMode;
        SetInputMode(InputMode);
    }
}

bool ARedFactionBrowserPlayerController::FindPreferredLevelSpawn(const ARedFactionImportedLevelActor* LevelActor, FVector& OutLocation, FRotator& OutRotation) const
{
    if (!LevelActor)
    {
        return false;
    }

    const FRedFactionLevelGeometry& ImportedLevel = LevelActor->ImportedLevel;
    const int32 PreferredRespawnIndex = FindPreferredLevelRespawnIndex(LevelActor);
    if (ImportedLevel.RespawnPoints.IsValidIndex(PreferredRespawnIndex))
    {
        OutLocation = ImportedLevel.RespawnPoints[PreferredRespawnIndex].Position;
        OutRotation = ImportedLevel.RespawnPoints[PreferredRespawnIndex].Orientation.Rotation;
        return true;
    }

    if (ImportedLevel.PlayerStart.bIsValid)
    {
        OutLocation = ImportedLevel.PlayerStart.Position;
        OutRotation = ImportedLevel.PlayerStart.Orientation.Rotation;
        return true;
    }

    return false;
}

bool ARedFactionBrowserPlayerController::MovePawnToImportedLevelSpawn(ARedFactionImportedLevelActor* LevelActor)
{
    FVector SpawnLocation = FVector::ZeroVector;
    FRotator SpawnRotation = FRotator::ZeroRotator;
    if (!FindPreferredLevelSpawn(LevelActor, SpawnLocation, SpawnRotation))
    {
        UE_LOG(LogRedFactionBrowser, Verbose, TEXT("No imported spawn point was available for level %s."), *GetNameSafe(LevelActor));
        return false;
    }

    if (!GetPawn())
    {
        if (UWorld* World = GetWorld())
        {
            if (AGameModeBase* GameMode = World->GetAuthGameMode())
            {
                GameMode->RestartPlayer(this);
            }
        }
    }

    APawn* ControlledPawn = GetPawn();
    if (!ControlledPawn)
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Unable to move to imported spawn because no pawn is possessed."));
        return false;
    }

    float VerticalOffset = 32.0f;
    if (const ACharacter* Character = Cast<ACharacter>(ControlledPawn))
    {
        VerticalOffset = Character->GetSimpleCollisionHalfHeight() + 8.0f;
    }

    const FVector FinalLocation = SpawnLocation + FVector(0.0f, 0.0f, VerticalOffset);
    const FRotator PawnRotation(0.0f, SpawnRotation.Yaw, 0.0f);

    ControlledPawn->SetActorLocation(FinalLocation, false, nullptr, ETeleportType::TeleportPhysics);
    ControlledPawn->SetActorRotation(PawnRotation, ETeleportType::TeleportPhysics);
    SetControlRotation(SpawnRotation);

    if (ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(ControlledPawn))
    {
        const bool bMultiplayerLevel =
            LevelActor && LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel;
        BrowserCharacter->SetMultiplayerRules(bMultiplayerLevel);
        BrowserCharacter->SetMultiplayerFallDamageEnabled(
            !LevelActor || LevelActor->bFallDamage);
        BrowserCharacter->SetDecodedWeaponDamageDisabled(bDevDisablePlayerDamage);
        BrowserCharacter->SetDeveloperInfiniteAmmoEnabled(bDevInfiniteAmmo);
        BrowserCharacter->SetDeveloperNoClipEnabled(bDevNoClip);
        BrowserCharacter->RefreshRedFactionVisual();
        if (bMultiplayerLevel)
        {
            FString SpawnResetError;
            if (!BrowserCharacter->ResetForMultiplayerRespawn(SpawnResetError))
            {
                UE_LOG(
                    LogRedFactionBrowser,
                    Warning,
                    TEXT("Initial multiplayer spawn has an incomplete fresh-player state: %s"),
                    *SpawnResetError);
            }
            LevelActor->ResetWeaponsStayForCharacter(BrowserCharacter);
            BrowserCharacter->PresentMultiplayerEntityCreate(LevelActor);
            bPlayerDeathObserved = false;
            bPlayerRespawnRequestPending = false;
            PlayerRespawnAllowedTimeSeconds = 0.0;
        }
        // RefreshRedFactionVisual and the multiplayer reset can replace the
        // current inventory. Apply player cheats after both transactions so a
        // toggle selected before level load reaches the final live loadout.
        ApplyPlayerDeveloperTogglesToPawn();
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Moved pawn %s to imported spawn at %s with rotation %s for level %s."),
        *GetNameSafe(ControlledPawn),
        *FinalLocation.ToCompactString(),
        *SpawnRotation.ToCompactString(),
        LevelActor ? *LevelActor->ImportedLevel.LogicalFileName : TEXT("<unknown>"));
    return true;
}

//Host continuation of native synchronous construction. It retains the one
//existing authored Actor batch; retries neither spawn bodies nor replay a
//completed constructor or startup event. Strong opaque tokens prevent ABA.
struct ARedFactionBrowserPlayerController::FPendingImportedAIStartup
{
    struct FBody
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Character;
        TSharedPtr<const ARedFactionBrowserCharacter::FOriginalAIImportedBirthContext> Constructor;
        int64 SourceUid = 0;
    };
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<UGameInstance> Instance;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TSharedPtr<const FRedFactionNativeMissionImportLease> Import;
    int64 Generation = INDEX_NONE;
    uint64 Publication = 0;
    uint64 SpawnRevision = 0;
    TArray<FBody> Bodies;
    bool bCollecting = true;
    bool bProcessing = false;
    bool bCompletionCommitted = false;
    bool bCompletionFailed = false;
    bool bAborted = false;
    FString Diagnostic;
};

bool ARedFactionBrowserPlayerController::TickPendingImportedAIStartup()
{
    const auto Held = PendingImportedAIStartup;
    if (!Held) return false;
    if (Held->bProcessing) return true;
    TGuardValue<bool> Processing(Held->bProcessing, true);
    const auto LocalCurrent = [&]()
    {
        return PendingImportedAIStartup.Get() == Held.Get() && AuthoredSpawnRevision == Held->SpawnRevision &&
            HasAuthority() && GetNetMode() == NM_Standalone &&
            !IsActorBeingDestroyed() && Held->World.IsValid() && !Held->World->bIsTearingDown &&
            GetWorld() == Held->World.Get() && Held->Instance.IsValid() && GetGameInstance() == Held->Instance.Get() &&
            Held->World->GetGameInstance() == Held->Instance.Get() && Held->Level.IsValid() &&
            !Held->Level->IsActorBeingDestroyed() && Held->Level->GetWorld() == Held->World.Get() &&
            Held->Level->GetImportedLevelGeneration() == Held->Generation &&
            Held->Level->GetImportedRuntimeGeometryPublicationEpoch() == Held->Publication &&
            Held->Level->IsImportedRuntimeGeometryPublished();
    };
    const auto Report = [&](const FString& Error)
    {
        if (Held->Diagnostic == Error) return;
        Held->Diagnostic = Error;
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Authored AI startup pending generation=%lld: %s"),
            Held->Generation, *Error);
    };
    const auto Current = [&]()
    {
        if (!LocalCurrent() || (!Held->bCompletionCommitted && AIPipeline != ERedFactionAIPipeline::Original)) return false;
        TSharedPtr<const FRedFactionNativeMissionImportLease> Actual;
        FString Error;
        const bool bCurrent = Held->Level->CaptureNativeAIImportedBirthLease(Actual, Error);
        return bCurrent && Actual.Get() == Held->Import.Get() && LocalCurrent() &&
            (Held->bCompletionCommitted || AIPipeline == ERedFactionAIPipeline::Original);
    };
    if (!LocalCurrent())
    {
        if (PendingImportedAIStartup.Get() == Held.Get()) PendingImportedAIStartup.Reset();
        return PendingImportedAIStartup.IsValid();
    }
    if (Held->bCollecting || Held->bAborted) return true;
    if (Held->bCompletionFailed)
    {
        Report(TEXT("The native startup completion failed after its committed phase; it will not be replayed."));
        return true;
    }
    if (!Held->bCompletionCommitted && AIPipeline != ERedFactionAIPipeline::Original)
    {
        Report(TEXT("The retained Original constructor phase is suspended while another AI policy is selected."));
        return true;
    }
    if (!Current())
    {
        if (LocalCurrent()) Report(TEXT("The retained constructor source is unavailable; its startup phase is retained."));
        return true;
    }
    const auto BodyCurrent = [&](const FPendingImportedAIStartup::FBody& Entry)
    {
        const auto* Body = Entry.Character.Get();
        return IsValid(Body) && !Body->IsActorBeingDestroyed() && Body->GetWorld() == Held->World.Get() &&
            Body->GetOriginalAISourceEntityUid() == Entry.SourceUid &&
            Body->CaptureDecodedOriginalAIImportedBirthContext().Get() == Entry.Constructor.Get() &&
            Held->Level->ResolveRuntimeCharacterForImportedEntity(Entry.SourceUid) == Body;
    };
    if (!Held->bCompletionCommitted)
    {
        for (const auto& Entry : Held->Bodies)
        {
            if (!Current()) return true;
            if (!BodyCurrent(Entry))
            {
                Held->bAborted = true;
                Report(TEXT("A constructor body/lifetime was replaced; the old startup graph was not dispatched."));
                return true;
            }
            if (Entry.Character->GetAIPipeline() != ERedFactionAIPipeline::Original)
            {
                Report(TEXT("An authored constructor is waiting for its Original AI policy binding."));
                return true;
            }
            FString Error;
            if (!Entry.Character->BeginDecodedNativeEntityConstruction(Error))
            {
                if (!LocalCurrent()) return PendingImportedAIStartup.IsValid();
                if (!BodyCurrent(Entry))
                {
                    Held->bAborted = true;
                    Report(TEXT("A constructor body/lifetime was replaced during registry admission."));
                    return true;
                }
                //Source/policy availability can recover while this exact
                //body and startup owner remain current. Preserve its phase.
                Report(Error);
                return true; //retained constructor, never replay the spawn loop
            }
            if (!Current() || !BodyCurrent(Entry)) return true;
            const auto Outcome = Entry.Character->FinalizeDecodedOriginalAIImportedBirth(Error);
            if (!Current()) return true;
            if (BodyCurrent(Entry) && Entry.Character->GetAIPipeline() != ERedFactionAIPipeline::Original) return true;
            if (!BodyCurrent(Entry) || Outcome == ERedFactionOriginalAIImportedBirthOutcome::OwnerChanged)
            {
                Held->bAborted = true;
                Report(TEXT("A constructor callback replaced its body/lifetime; the old startup graph was not dispatched."));
                return true;
            }
            if (Outcome == ERedFactionOriginalAIImportedBirthOutcome::OwnerUnavailable)
            {
                //One attempt per Actor/frame. Retain known mode/secondary
                //prefixes and their original constructor phase across retries.
                Report(Error);
                return true;
            }
            if (Outcome != ERedFactionOriginalAIImportedBirthOutcome::Ready &&
                Outcome != ERedFactionOriginalAIImportedBirthOutcome::ConstructorTimeUnavailable)
            {
                Held->bAborted = true;
                Report(TEXT("The constructor returned an unrepresented completion outcome."));
                return true;
            }
            if (!Entry.Character->IsDecodedOriginalAIImportedBirthReady() || !Current()) return true;
            if (!Entry.Character->CompleteDecodedNativeEntityConstruction(Error))
            { Report(Error); return true; }
            if (!Current() || !BodyCurrent(Entry)) return true;
        }
        if (!Current()) return true;
        //A later body's provider may have invalidated an earlier ready body.
        //This final barrier is raw local ownership only: no provider callback
        //may occur between it and committing the startup call.
        for (const auto& Entry : Held->Bodies)
            if (!BodyCurrent(Entry) || !Entry.Character->IsDecodedOriginalAIImportedBirthLocallyReady(Entry.Constructor)) return true;
        if (!LocalCurrent() || AIPipeline != ERedFactionAIPipeline::Original) return true;
        Held->bCompletionCommitted = true; //Before callbacks: never dispatch twice.
        const bool bComplete = Held->Level->CompleteImportedEntityInitialization(Held->Generation);
        if (!LocalCurrent()) return true;
        //Retain the returned outcome even if source availability vanishes
        //before the next full query. Recovery cannot turn failure into success.
        Held->bCompletionFailed = !bComplete;
        if (!Current()) return true;
        if (!bComplete)
        {
            Report(TEXT("The native startup completion failed after its committed phase; it will not be replayed."));
            return true;
        }
    }
    for (const auto& Entry : Held->Bodies)
    {
        if (!Current()) return true;
        //Startup events may intentionally remove a body or replace its life.
        //An old token may release only its own host suppression channel.
        if (!Entry.Character.IsValid() || Entry.Character->GetWorld() != Held->World.Get()) continue;
        FString Error;
        Entry.Character->SetDecodedOriginalAIImportedStartupSuppressed(Entry.Constructor, false, Error);
        if (!Current()) return true;
    }
    if (!Current()) return true;
    if (PendingImportedAIStartup.Get() == Held.Get()) PendingImportedAIStartup.Reset();
    return PendingImportedAIStartup.IsValid();
}

void ARedFactionBrowserPlayerController::SpawnAuthoredCharactersForLevel(
    ARedFactionImportedLevelActor* LevelActor)
{
    UWorld* World = GetWorld();
    if (!World || !LevelActor || !HasAuthority() ||
        LevelActor->ImportedLevel.LevelInfo.bMultiplayerLevel ||
        GetNetMode() != NM_Standalone)
    {
        return;
    }
    if (++AuthoredSpawnRevision == 0) ++AuthoredSpawnRevision;
    const uint64 SpawnRevision = AuthoredSpawnRevision;
    PendingImportedAIStartup.Reset();
    const ERedFactionAIPipeline SpawnPipeline = AIPipeline;
    const int64 Generation = LevelActor->GetImportedLevelGeneration();
    const uint64 Publication = LevelActor->GetImportedRuntimeGeometryPublicationEpoch();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> SpawnLevel = LevelActor;
    const TWeakObjectPtr<UWorld> SpawnWorld = World;
    const TWeakObjectPtr<UGameInstance> SpawnInstance = World->GetGameInstance();
    const bool bNativeImportedPhase = AIPipeline == ERedFactionAIPipeline::Original;
    const auto SpawnPhaseCurrent = [&]()
    {
        return AuthoredSpawnRevision == SpawnRevision && AIPipeline == SpawnPipeline && SpawnLevel.IsValid() && SpawnLevel.Get() == LevelActor && !LevelActor->IsActorBeingDestroyed() &&
            SpawnWorld.IsValid() && !SpawnWorld->bIsTearingDown && GetWorld() == SpawnWorld.Get() &&
            LevelActor->GetWorld() == SpawnWorld.Get() && SpawnInstance.IsValid() &&
            SpawnWorld->GetGameInstance() == SpawnInstance.Get() && GetGameInstance() == SpawnInstance.Get() &&
            HasAuthority() && GetNetMode() == NM_Standalone &&
            LevelActor->GetImportedLevelGeneration() == Generation &&
            LevelActor->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            LevelActor->IsImportedRuntimeGeometryPublished();
    };
    TSharedPtr<const FRedFactionNativeMissionImportLease> SpawnImport;
    FString BirthPhaseError;
    if (bNativeImportedPhase && (!SpawnPhaseCurrent() ||
        !LevelActor->CaptureNativeAIImportedBirthLease(SpawnImport, BirthPhaseError) || !SpawnPhaseCurrent())) return;
    TSharedPtr<FPendingImportedAIStartup> Startup;
    uint64 EntityRosterConstructionToken = 0;
    FString EntityRosterCoverageError;
    ON_SCOPE_EXIT
    {
        //Host cancellation remains possible while the original source is
        //unavailable. An old token cannot abort a newer cohort; a completed
        //collection remains complete even if its later startup graph changes.
        if (EntityRosterConstructionToken && SpawnLevel.IsValid())
        {
            FString AbortError;
            SpawnLevel->AbortImportedNativeEntityRosterConstruction(EntityRosterConstructionToken, AbortError);
        }
        if (Startup && Startup->bCollecting)
        {
            Startup->bCollecting = false;
            Startup->bAborted = true;
            Startup->Diagnostic = TEXT("The authored construction batch was interrupted before collection completed.");
            if (PendingImportedAIStartup.Get() == Startup.Get() && AuthoredSpawnRevision == Startup->SpawnRevision)
                UE_LOG(LogRedFactionBrowser, Warning, TEXT("%s"), *Startup->Diagnostic);
        }
    };
    if (bNativeImportedPhase)
    {
        Startup = MakeShared<FPendingImportedAIStartup>();
        Startup->World = SpawnWorld; Startup->Instance = SpawnInstance; Startup->Level = SpawnLevel;
        Startup->Import = SpawnImport; Startup->Generation = Generation; Startup->Publication = Publication;
        Startup->SpawnRevision = SpawnRevision;
        PendingImportedAIStartup = Startup;
        ReleaseAllHeldWeaponFire();
        CancelActiveWeaponBurst();
        if (!SpawnPhaseCurrent() || PendingImportedAIStartup.Get() != Startup.Get()) return;
    }
    const FRedFactionLevelGeometry& ImportedLevel = LevelActor->ImportedLevel;
    if (!LevelActor->BeginImportedNativeEntityRosterConstruction(ImportedLevel.Entities.Num(),
            EntityRosterConstructionToken, EntityRosterCoverageError) || !SpawnPhaseCurrent())
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Native entity construction coverage unavailable: %s"), *EntityRosterCoverageError);
        return;
    }
    TSet<int64> SeenEntityUids;
    int32 SpawnedCount = 0;
    int32 BodyCount = 0;
    for (int32 SerializedEntityOrdinal = 0; SerializedEntityOrdinal < ImportedLevel.Entities.Num(); ++SerializedEntityOrdinal)
    {
        if (!SpawnPhaseCurrent()) return;
        const FRedFactionLevelEntity SourceEntity = ImportedLevel.Entities[SerializedEntityOrdinal];
        if (SourceEntity.EntityUid == 0 || SeenEntityUids.Contains(SourceEntity.EntityUid) ||
            SourceEntity.Position.ContainsNaN() || SourceEntity.Orientation.Rotation.ContainsNaN())
        {
            UE_LOG(LogRedFactionBrowser, Warning,
                TEXT("Skipped authored entity uid=%lld class=%s: invalid or duplicate source identity/transform."),
                static_cast<long long>(SourceEntity.EntityUid), *SourceEntity.ClassName);
            continue;
        }
        SeenEntityUids.Add(SourceEntity.EntityUid);
        // The level places its cameras, vehicles and creatures itself.
        if (ARedFactionCreatureActor::IsCreatureClass(SourceEntity.ClassName) || ARedFactionVehicleActor::IsVehicleClass(SourceEntity.ClassName) ||
            ARedFactionSecurityCameraActor::IsCameraClass(SourceEntity.ClassName)) continue;
        if (ARedFactionImportedLevelActor::IsAuthoredBody(SourceEntity))
        {
            BodyCount += LevelActor->PlaceAuthoredBody(SourceEntity) ? 1 : 0;
            continue;
        }
        TSharedPtr<const FRedFactionNativeConstructorRoomReceipt> ConstructorRoom;
        if (bNativeImportedPhase)
        {
            FString RoomError;
            const bool bRoomPrepared = LevelActor->CaptureNativeConstructorRoomReceipt(
                SerializedEntityOrdinal, SourceEntity, ConstructorRoom, RoomError);
            if (!SpawnPhaseCurrent()) return;
            if (!bRoomPrepared || !ConstructorRoom)
            {
                // No Actor/native constructor has begun. This host provider
                // failure remains an uncovered row, never a native NULL.
                UE_LOG(LogRedFactionBrowser, Warning,
                    TEXT("Authored constructor room unavailable uid=%lld class=%s: %s"),
                    static_cast<long long>(SourceEntity.EntityUid), *SourceEntity.ClassName, *RoomError);
                continue;
            }
            if (ConstructorRoom->bNativeRejected)
            {
                const bool bRecorded = LevelActor->RecordImportedNativeEntityRosterRejectedOrdinal(
                    EntityRosterConstructionToken, *ConstructorRoom, RoomError);
                if (!SpawnPhaseCurrent()) return;
                if (!bRecorded)
                    UE_LOG(LogRedFactionBrowser, Warning,
                        TEXT("Native constructor rejection coverage unavailable uid=%lld: %s"),
                        static_cast<long long>(SourceEntity.EntityUid), *RoomError);
                continue;
            }
        }
        const FTransform SourceTransform(SourceEntity.Orientation.Rotation, SourceEntity.Position);
        FTransform SpawnTransform = SourceTransform * LevelActor->GetActorTransform();
        ARedFactionBrowserCharacter* Character = World->SpawnActorDeferred<ARedFactionBrowserCharacter>(
            ARedFactionBrowserCharacter::StaticClass(), SpawnTransform, LevelActor, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Character)
        {
            continue;
        }
        const TWeakObjectPtr<ARedFactionBrowserCharacter> SpawnBody = Character;
        TSharedPtr<const ARedFactionBrowserCharacter::FOriginalAIImportedBirthContext> Constructor;
        int64 ExpectedSourceUid = 0;
        const auto BodyCurrent = [&]()
        {
            return SpawnPhaseCurrent() && SpawnBody.IsValid() && !Character->IsActorBeingDestroyed() &&
                Character->GetWorld() == SpawnWorld.Get() && Character->GetGameInstance() == SpawnInstance.Get() &&
                Character->GetOriginalAISourceEntityUid() == ExpectedSourceUid &&
                Character->CaptureDecodedOriginalAIImportedBirthContext().Get() == Constructor.Get();
        };
        // Deferred construction and resource callbacks can replace the scene
        // or establish a new constructor on this same Actor. Fence each phase
        // before continuing or rolling back the body owned by this operation.
        if (!BodyCurrent()) return;
        FString Error;
        if (ConstructorRoom)
        {
            const bool bRoomBound = Character->BindDecodedNativeConstructorRoomReceipt(ConstructorRoom, Error);
            if (!BodyCurrent()) return;
            if (!bRoomBound)
            {
                Character->Destroy();
                UE_LOG(LogRedFactionBrowser, Warning,
                    TEXT("Authored constructor room binding unavailable uid=%lld: %s"),
                    static_cast<long long>(SourceEntity.EntityUid), *Error);
                continue;
            }
        }
        const bool bPreparedAuthored = Character->PrepareAuthoredEntity(SourceEntity, SpawnPipeline, Error);
        if (bPreparedAuthored) ExpectedSourceUid = SourceEntity.EntityUid;
        if (!BodyCurrent()) return;
        if (!bPreparedAuthored)
        {
            Character->Destroy();
            UE_LOG(LogRedFactionBrowser, Warning,
                TEXT("Skipped authored entity uid=%lld class=%s: %s"),
                static_cast<long long>(SourceEntity.EntityUid), *SourceEntity.ClassName, *Error);
            continue;
        }
        Character->SetMultiplayerFallDamageEnabled(LevelActor->bFallDamage);
        Character->Tags.AddUnique(TEXT("RedFactionAuthoredEntity"));
        // Source placement is the body foot. UE Character uses a capsule-center
        // actor origin; retain the full authored orientation and level transform.
        SpawnTransform.AddToTranslation(FVector(0.0f, 0.0f, Character->GetSimpleCollisionHalfHeight()));
        UGameplayStatics::FinishSpawningActor(Character, SpawnTransform);
        if (!SpawnPhaseCurrent()) return;
        if (!IsValid(Character))
        {
            continue;
        }
        if (!BodyCurrent()) return;
        const bool bVisualReady = Character->RefreshRedFactionVisual();
        if (!BodyCurrent()) return;
        bool bLoadoutReady = false;
        bool bVitalsReady = false;
        if (bVisualReady)
        {
            bLoadoutReady = Character->ApplyWeaponLoadout(SourceEntity.PrimaryWeapon, SourceEntity.SecondaryWeapon,
                SourceEntity.ItemDrop, Error, SourceEntity.ClassName, SerializedEntityOrdinal);
            if (!BodyCurrent()) return;
        }
        if (bLoadoutReady)
        {
            bVitalsReady = Character->ApplyAuthoredEntityInitialVitals(SourceEntity, Error);
            if (!BodyCurrent()) return;
        }
        if (!bVisualReady || !bLoadoutReady || !bVitalsReady)
        {
            Character->Destroy();
            UE_LOG(LogRedFactionBrowser, Warning,
                TEXT("Rolled back authored entity uid=%lld class=%s because its own visual/loadout/vitals failed: %s"),
                static_cast<long long>(SourceEntity.EntityUid), *SourceEntity.ClassName, *Error);
            continue;
        }
        // Visual construction can resize the capsule from the selected class.
        // Reconcile its center only after that final collision shape exists.
        SpawnTransform = SourceTransform * LevelActor->GetActorTransform();
        SpawnTransform.AddToTranslation(FVector(0.0f, 0.0f, Character->GetSimpleCollisionHalfHeight()));
        Character->SetActorTransform(SpawnTransform, false, nullptr, ETeleportType::TeleportPhysics);
        if (!BodyCurrent()) return;
        Character->ConfigurePreviewEnemyExploration(ImportedLevel, INDEX_NONE, LevelActor);
        if (!BodyCurrent()) return;
        Character->ConfigureOriginalAIFromSourceEntity(SourceEntity);
        if (!BodyCurrent()) return;
        const bool bImportedNativeAIBirth = bNativeImportedPhase;
        if (bImportedNativeAIBirth)
        {
            const auto Preparation = Character->PrepareDecodedOriginalAIImportedBirth(LevelActor, Generation, Error);
            if (Preparation == ERedFactionOriginalAIImportedBirthOutcome::OwnerChanged)
            {
                // A callback replaced the constructor owner. Do not destroy
                // its new life or finalize this old level's startup graph.
                return;
            }
            if (Preparation != ERedFactionOriginalAIImportedBirthOutcome::Prepared)
            {
                if (!BodyCurrent()) return;
                Character->Destroy();
                UE_LOG(LogRedFactionBrowser, Warning, TEXT("Authored AI constructor preparation is unavailable: %s"), *Error);
                continue;
            }
        }
        if (bImportedNativeAIBirth)
        {
            Constructor = Character->CaptureDecodedOriginalAIImportedBirthContext();
            if (!Constructor || !BodyCurrent() ||
                !Character->SetDecodedOriginalAIImportedStartupSuppressed(Constructor, true, Error) ||
                !BodyCurrent() || PendingImportedAIStartup.Get() != Startup.Get()) return;
        }
        const bool bRegistered = LevelActor->RegisterRuntimeCharacterForImportedEntity(SourceEntity.EntityUid, Character, Generation);
        if (!BodyCurrent()) return;
        if (!bRegistered)
        {
            //The repeated acquire validates this exact pending/native lifetime
            //before rollback, even after a registration callback.
            if (bImportedNativeAIBirth && (!Character->SetDecodedOriginalAIImportedStartupSuppressed(Constructor, true, Error) ||
                !BodyCurrent())) return;
            Character->Destroy();
            continue;
        }
        //Retain this registered body BEFORE the optional registry/provider
        //boundary. An unavailable Begin must not abort the collected batch or
        //omit this registered body from the startup continuation's own array.
        if (bImportedNativeAIBirth) Startup->Bodies.Add({Character, Constructor, SourceEntity.EntityUid});
        const bool bEntityConstructionBegun = Character->BeginDecodedNativeEntityConstruction(Error);
        if (!BodyCurrent()) return;
        if (!bEntityConstructionBegun ||
            (!bImportedNativeAIBirth && !Character->CompleteDecodedNativeEntityConstruction(Error)))
        {
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Native authored entity publication pending: %s"), *Error);
        }
        Character->SetPreviewWorldPaused(bPauseWorldExceptPlayer);
        if (!BodyCurrent()) return;
        if (!Character->Controller)
        {
            Character->SpawnDefaultController();
        }
        if (!BodyCurrent()) return;
        LevelActor->EquipAuthoredCharacter(SourceEntity, *Character);
        if (!BodyCurrent()) return;
        SpawnedEnemyCharacters.Add(Character);
        ++SpawnedCount;
    }
    if (!SpawnPhaseCurrent()) return;
    if (bNativeImportedPhase)
    {
        TSharedPtr<const FRedFactionNativeMissionImportLease> CurrentImport;
        if (!LevelActor->CaptureNativeAIImportedBirthLease(CurrentImport, BirthPhaseError) ||
            CurrentImport.Get() != SpawnImport.Get() || !SpawnPhaseCurrent()) return;
    }
    if (!LevelActor->CompleteImportedNativeEntityRosterConstruction(EntityRosterConstructionToken,
            SpawnedCount, EntityRosterCoverageError))
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Native entity construction coverage incomplete (%d/%d): %s"),
            SpawnedCount, ImportedLevel.Entities.Num(), *EntityRosterCoverageError);
    if (!SpawnPhaseCurrent()) return;
    if (Startup)
    {
        Startup->bCollecting = false;
        TickPendingImportedAIStartup();
    }
    else LevelActor->CompleteImportedEntityInitialization(Generation);
    UE_LOG(LogRedFactionBrowser, Log,
        TEXT("Created %d and laid down %d of %d authored Red Faction entities for %s (generation=%lld); unsupported bodies were reported individually."),
        SpawnedCount, BodyCount, ImportedLevel.Entities.Num(), *ImportedLevel.LogicalFileName,
        static_cast<long long>(Generation));
}

void ARedFactionBrowserPlayerController::SpawnEnemyCharactersForLevel(ARedFactionImportedLevelActor* LevelActor)
{
    uint64 ExpectedClearRevision = AuthoredSpawnRevision + 1;
    if (ExpectedClearRevision == 0) ++ExpectedClearRevision;
    ClearSpawnedEnemyCharacters();
    if (AuthoredSpawnRevision != ExpectedClearRevision) return;

    UWorld* World = GetWorld();
    if (!World || !LevelActor)
    {
        return;
    }

    const FRedFactionLevelGeometry& ImportedLevel = LevelActor->ImportedLevel;
    if (!ImportedLevel.LevelInfo.bMultiplayerLevel)
    {
        SpawnAuthoredCharactersForLevel(LevelActor);
        return;
    }
    if (ImportedLevel.RespawnPoints.Num() <= 1)
    {
        return;
    }
    if (LevelActor->IsImportedCollisionCookPending())
    {
        PendingMultiplayerFillLevel = LevelActor;
        return;
    }

    // Add the default number of bots. The first preferred point
    // belongs to the local player, including when its body is not yet there.
    const int32 PreferredRespawnIndex = FindPreferredLevelRespawnIndex(LevelActor);
    TArray<FVector> Anchors;
    TArray<int32> AnchorRespawnIndices;
    TArray<FVector> Reserved;
    for (int32 RespawnIndex = 0; RespawnIndex < ImportedLevel.RespawnPoints.Num(); ++RespawnIndex)
    {
        const FRedFactionRespawnPoint& RespawnPoint = ImportedLevel.RespawnPoints[RespawnIndex];
        if (RespawnPoint.Position.ContainsNaN() || RespawnPoint.Orientation.Rotation.ContainsNaN())
        {
            UE_LOG(
                LogRedFactionBrowser,
                Warning,
                TEXT("Skipping enemy spawn for level %s respawn %d because the transform is invalid."),
                *ImportedLevel.LogicalFileName,
                RespawnIndex);
            continue;
        }
        Anchors.Add(RespawnPoint.Position);
        AnchorRespawnIndices.Add(RespawnIndex);
        if (RespawnIndex == PreferredRespawnIndex)
        {
            Reserved.Add(RespawnPoint.Position);
        }
    }
    const TArray<RedFactionMultiplayerSpawnSlots::FSlot> Slots = RedFactionMultiplayerSpawnSlots::Find(
        World, Anchors, RedFactionRetailPlayerLimits::DefaultBots, nullptr, Reserved);

    int32 SpawnedEnemyCount = 0;
    TSet<int32> UsedLoadoutEntityIndices;
    for (const RedFactionMultiplayerSpawnSlots::FSlot& Slot : Slots)
    {
        const int32 RespawnIndex = AnchorRespawnIndices[Slot.Anchor];
        const FRedFactionRespawnPoint& RespawnPoint = ImportedLevel.RespawnPoints[RespawnIndex];
        const FRotator SpawnRotation(0.0f, RespawnPoint.Orientation.Rotation.Yaw, 0.0f);
        FTransform SpawnTransform(SpawnRotation, Slot.Foot);
        ARedFactionBrowserCharacter* EnemyCharacter = World->SpawnActorDeferred<ARedFactionBrowserCharacter>(
            ARedFactionBrowserCharacter::StaticClass(),
            SpawnTransform,
            nullptr,
            nullptr,
            ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
        if (!EnemyCharacter)
        {
            UE_LOG(
                LogRedFactionBrowser,
                Warning,
                TEXT("Failed to spawn deferred enemy character for level %s respawn %d."),
                *ImportedLevel.LogicalFileName,
                RespawnIndex);
            continue;
        }

        EnemyCharacter->RequestedCharacterIndex = ARedFactionBrowserCharacter::PickUnusedMultiplayerCharacter(World);
        EnemyCharacter->bUseRandomMultiplayerCharacter = false;
        EnemyCharacter->ConfigureFreePlayBot();
        EnemyCharacter->SetMultiplayerRules(ImportedLevel.LevelInfo.bMultiplayerLevel);
        EnemyCharacter->SetMultiplayerFallDamageEnabled(LevelActor->bFallDamage);
        EnemyCharacter->ConfigureAsPreviewEnemy(URedFactionAIPipelineSubsystem::ResolveMatchBotAIPipeline(this));
        EnemyCharacter->Tags.AddUnique(TEXT("RedFactionEnemy"));

        const float VerticalOffset = EnemyCharacter->GetSimpleCollisionHalfHeight() + 8.0f;
        SpawnTransform.SetLocation(Slot.Foot + FVector(0.0f, 0.0f, VerticalOffset));
        UGameplayStatics::FinishSpawningActor(EnemyCharacter, SpawnTransform);
        if (!IsValid(EnemyCharacter))
        {
            continue;
        }

        FString EnemyWeaponError;
        bool bAppliedAuthoredLoadout = false;
        bool bRequiresOriginalSourceLoadout = false;
        int32 LoadoutEntityIndex = INDEX_NONE;
        if (TryFindBestWeaponLoadoutEntityIndex(ImportedLevel, RespawnPoint.Position, UsedLoadoutEntityIndices, LoadoutEntityIndex) &&
            ImportedLevel.Entities.IsValidIndex(LoadoutEntityIndex))
        {
            const FRedFactionLevelEntity& LoadoutEntity = ImportedLevel.Entities[LoadoutEntityIndex];
            bRequiresOriginalSourceLoadout = RequiresOriginalSourceWeaponLoadout(
                EnemyCharacter->GetAIPipeline(), true);
            bAppliedAuthoredLoadout = EnemyCharacter->ApplyWeaponLoadout(
                LoadoutEntity.PrimaryWeapon,
                LoadoutEntity.SecondaryWeapon,
                LoadoutEntity.ItemDrop,
                EnemyWeaponError,
                LoadoutEntity.ClassName,
                LoadoutEntityIndex);
            if (bAppliedAuthoredLoadout)
            {
                UsedLoadoutEntityIndices.Add(LoadoutEntityIndex);
                UE_LOG(
                    LogRedFactionBrowser,
                    Log,
                    TEXT("Applied authored enemy weapon loadout for level %s respawn %d from entity %d class=%s primary=%s secondary=%s item_drop=%s."),
                    *ImportedLevel.LogicalFileName,
                    RespawnIndex,
                    LoadoutEntityIndex,
                    *LoadoutEntity.ClassName,
                    *LoadoutEntity.PrimaryWeapon,
                    *LoadoutEntity.SecondaryWeapon,
                    *LoadoutEntity.ItemDrop);
            }
        }

        if (!bAppliedAuthoredLoadout)
        {
            if (bRequiresOriginalSourceLoadout)
            {
                UE_LOG(LogRedFactionBrowser, Warning,
                    TEXT("Skipped Original source enemy for level %s respawn %d: its authored loadout failed: %s"),
                    *ImportedLevel.LogicalFileName, RespawnIndex, *EnemyWeaponError);
                if (IsValid(EnemyCharacter)) EnemyCharacter->Destroy();
                continue;
            }
            if (!EnemyCharacter->EquipRandomKnownWeapon(EnemyWeaponError) && !EnemyWeaponError.IsEmpty())
            {
                UE_LOG(
                    LogRedFactionBrowser,
                    Verbose,
                    TEXT("Enemy weapon grant skipped for %s respawn %d: %s"),
                    *ImportedLevel.LogicalFileName,
                    RespawnIndex,
                    *EnemyWeaponError);
            }
        }

        EnemyCharacter->ConfigurePreviewEnemyExploration(ImportedLevel, RespawnIndex, LevelActor);
        if (ImportedLevel.Entities.IsValidIndex(LoadoutEntityIndex))
        {
            const FRedFactionLevelEntity& SourceEntity =
                ImportedLevel.Entities[LoadoutEntityIndex];
            EnemyCharacter->ConfigureOriginalAIFromSourceEntity(SourceEntity);
        }
        if (!EnemyCharacter->BeginDecodedNativeEntityConstruction(EnemyWeaponError) ||
            !EnemyCharacter->CompleteDecodedNativeEntityConstruction(EnemyWeaponError))
            UE_LOG(LogRedFactionBrowser, Verbose, TEXT("Native respawn enemy publication pending: %s"), *EnemyWeaponError);
        if (ImportedLevel.LevelInfo.bMultiplayerLevel)
        {
            EnemyCharacter->PresentMultiplayerEntityCreate(LevelActor);
        }
        if (!EnemyCharacter->Controller)
        {
            EnemyCharacter->SpawnDefaultController();
        }
        if (bPauseWorldExceptPlayer)
        {
            EnemyCharacter->SetPreviewWorldPaused(true);
        }

        SpawnedEnemyCharacters.Add(EnemyCharacter);
        ++SpawnedEnemyCount;
    }

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Spawned %d of %d Red Faction bots around %d authored respawns for level %s."),
        SpawnedEnemyCount,
        RedFactionRetailPlayerLimits::DefaultBots,
        Anchors.Num(),
        *ImportedLevel.LogicalFileName);
}

void ARedFactionBrowserPlayerController::ClearSpawnedEnemyCharacters()
{
    if (++AuthoredSpawnRevision == 0) ++AuthoredSpawnRevision;
    const uint64 ClearRevision = AuthoredSpawnRevision;
    PendingImportedAIStartup.Reset();
    PendingMultiplayerFillLevel.Reset();
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> TargetCharacters;
    GatherTargetRespawnCharacters(TargetCharacters);
    for (const TWeakObjectPtr<ARedFactionBrowserCharacter>& SpawnedEnemyCharacter : TargetCharacters)
    {
        if (AuthoredSpawnRevision != ClearRevision) return;
        if (SpawnedEnemyCharacter.IsValid())
        {
            SpawnedEnemyCharacter->Destroy();
        }
    }

    if (AuthoredSpawnRevision != ClearRevision) return;
    SpawnedEnemyCharacters.Reset();
    PendingPreviewEnemyRespawns.Reset();
}

void ARedFactionBrowserPlayerController::ClearRetainedPlayerCorpse()
{
    const TWeakObjectPtr<ARedFactionBrowserPlayerController> Self = this;
    if (bPlayerCorpseCleanupActive) return;
    // Capture entries before any world/destruction callback. A callback-added
    // body belongs to later work and must not be consumed by this cleanup.
    struct FCapturedCleanupBody
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Body;
        uint64 Serial = 0;
        AActor* Owner = nullptr;
    };
    const auto CaptureEntries = [](const auto& Collection)
    {
        TArray<FCapturedCleanupBody> Captured;
        for (const auto& Entry : Collection)
        {
            FCapturedCleanupBody Item; Item.Body = Entry;
            if (Entry.IsValid())
            { Item.Serial = Entry->GetCorpsePresentationOperationSerial(); Item.Owner = Entry->GetOwner(); }
            Captured.Add(Item);
        }
        return Captured;
    };
    const auto Pending = CaptureEntries(PendingPlayerDeathBodies);
    const auto Corpses = CaptureEntries(RetainedPlayerCorpses);
    if (!HasAuthority())
    {
        for (const auto& Entry : Pending)
            PendingPlayerDeathBodies.RemoveAllSwap([&](const auto& Item) { return Item == Entry.Body; });
        for (const auto& Entry : Corpses)
            RetainedPlayerCorpses.RemoveAllSwap([&](const auto& Item) { return Item == Entry.Body; });
        return;
    }
    if (++PlayerCorpseCleanupSequence == 0) ++PlayerCorpseCleanupSequence;
    const uint64 Sequence = PlayerCorpseCleanupSequence;
    const uint64 SpawnRevision = AuthoredSpawnRevision;
    bPlayerCorpseCleanupActive = true;
    bPlayerCorpseRetirementActive = false;
    ON_SCOPE_EXIT
    {
        if (Self.IsValid() && PlayerCorpseCleanupSequence == Sequence)
            bPlayerCorpseCleanupActive = false;
    };
    FPlayerCorpseControllerContext Context;
    if (!Context.Capture(this)) return;
    const auto PureCurrent = [&]()
    {
        return Self.IsValid() && Context.PureCurrent() &&
            PlayerCorpseCleanupSequence == Sequence && AuthoredSpawnRevision == SpawnRevision;
    };
    const auto ClearEntries = [&](const auto& Entries, auto& Collection)
    {
        for (const auto& Record : Entries)
        {
            const auto& Entry = Record.Body;
            if (!PureCurrent() || !Context.Current() || !PureCurrent()) return false;
            ARedFactionBrowserCharacter* Body = Entry.Get();
            if (!Entry.IsValid())
            { Collection.RemoveAllSwap([&](const auto& Item) { return Item == Entry; }); continue; }
            AActor* Owner = Record.Owner;
            const uint64 Serial = Record.Serial;
            const auto BodyCurrent = [&]()
            {
                return PureCurrent() && Entry.IsValid() && !Body->IsActorBeingDestroyed() &&
                    !Body->GetController() && Body != GetPawn() &&
                    Body->GetOwner() == Owner && (!Owner || Owner == this) &&
                    Body->GetCorpsePresentationOperationSerial() == Serial;
            };
            if (!BodyCurrent())
            {
                // An adopted actor is no longer this cleanup's record.
                Collection.RemoveAllSwap([&](const auto& Item) { return Item == Entry; });
                continue;
            }
            const bool SameWorld = Body->GetWorld() == Context.World.Get();
            if (!Context.Current() || !PureCurrent()) return false;
            if (!SameWorld || !BodyCurrent())
            {
                // Relinquish this captured claim, including a same-UObject
                // respawn observed during the query. Do not adopt its new RF
                // life on the next cleanup call.
                Collection.RemoveAllSwap([&](const auto& Item) { return Item == Entry; });
                return false;
            }
            Collection.RemoveAllSwap([&](const auto& Item) { return Item == Entry; });
            if (!Body->Destroy())
            {
                if (BodyCurrent()) Collection.AddUnique(Entry);
                return false;
            }
            if (!PureCurrent()) return false;
        }
        return true;
    };
    if (!ClearEntries(Pending, PendingPlayerDeathBodies)) return;
    ClearEntries(Corpses, RetainedPlayerCorpses);
}

FVector ARedFactionBrowserPlayerController::GetPreviewSpawnLocation(const float DistanceAhead) const
{
    if (PlayerCameraManager)
    {
        return PlayerCameraManager->GetCameraLocation() + (PlayerCameraManager->GetActorForwardVector() * DistanceAhead);
    }

    if (const APawn* ControlledPawn = GetPawn())
    {
        return ControlledPawn->GetActorLocation() + (ControlledPawn->GetActorForwardVector() * DistanceAhead);
    }

    return FVector::ZeroVector;
}

void ARedFactionBrowserPlayerController::FramePreviewActor(AActor* PreviewActor)
{
    if (!PreviewActor)
    {
        return;
    }

    const FBox PreviewBounds = PreviewActor->GetComponentsBoundingBox(true);
    if (!PreviewBounds.IsValid)
    {
        UE_LOG(LogRedFactionBrowser, Warning, TEXT("Preview actor %s has no valid bounds after import."), *GetNameSafe(PreviewActor));
        return;
    }

    EnsurePreviewLighting(PreviewActor, PreviewBounds);

    const FVector Center = PreviewBounds.GetCenter();
    const FVector Extent = PreviewBounds.GetExtent();
    const float Radius = FMath::Max(Extent.Size(), 100.0f);
    const FVector ViewDirection = FVector(-1.0f, -0.7f, 0.45f).GetSafeNormal();
    const float ViewDistance = FMath::Clamp(Radius * 2.75f, 180.0f, 12000.0f);
    const FVector ViewLocation = Center - (ViewDirection * ViewDistance);
    const FRotator ViewRotation = (Center - ViewLocation).Rotation();

    if (APawn* ControlledPawn = GetPawn())
    {
        ControlledPawn->SetActorLocation(ViewLocation);
        ControlledPawn->SetActorRotation(ViewRotation);
    }

    SetControlRotation(ViewRotation);

    UE_LOG(
        LogRedFactionBrowser,
        Log,
        TEXT("Framed preview actor %s at center %s extent %s from camera location %s."),
        *GetNameSafe(PreviewActor),
        *Center.ToCompactString(),
        *Extent.ToCompactString(),
        *ViewLocation.ToCompactString());
}

void ARedFactionBrowserPlayerController::EnsurePreviewLighting(AActor* PreviewActor, const FBox& PreviewBounds)
{
    if (Cast<ARedFactionImportedLevelActor>(PreviewActor))
    {
        if (ActivePreviewDirectionalLight.IsValid())
        {
            ActivePreviewDirectionalLight->Destroy();
            ActivePreviewDirectionalLight.Reset();
        }

        if (ActivePreviewSkyLight.IsValid())
        {
            ActivePreviewSkyLight->Destroy();
            ActivePreviewSkyLight.Reset();
        }

        if (ActivePreviewFog.IsValid())
        {
            ActivePreviewFog->Destroy();
            ActivePreviewFog.Reset();
        }

        return;
    }

    UWorld* World = GetWorld();
    if (!World || !PreviewBounds.IsValid)
    {
        return;
    }

    const FVector Center = PreviewBounds.GetCenter();
    const float Radius = FMath::Max(PreviewBounds.GetExtent().Size(), 500.0f);

    const FVector DirectionalLightLocation = Center + FVector(-Radius, Radius, Radius * 1.5f);
    const FRotator DirectionalLightRotation = (Center - DirectionalLightLocation).Rotation();

    const bool bCreateDirectionalLight = !ActivePreviewDirectionalLight.IsValid();
    if (bCreateDirectionalLight)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Name = MakeUniqueObjectName(World, ADirectionalLight::StaticClass(), TEXT("RedFactionPreviewDirectionalLight"));
        ActivePreviewDirectionalLight = World->SpawnActor<ADirectionalLight>(
            ADirectionalLight::StaticClass(),
            DirectionalLightLocation,
            DirectionalLightRotation,
            SpawnParameters);
    }

    if (ADirectionalLight* DirectionalLight = Cast<ADirectionalLight>(ActivePreviewDirectionalLight.Get()))
    {
        if (UDirectionalLightComponent* LightComponent = Cast<UDirectionalLightComponent>(DirectionalLight->GetLightComponent()))
        {
            LightComponent->SetMobility(EComponentMobility::Movable);
            LightComponent->SetIntensity(12.0f);
            LightComponent->SetCastShadows(true);
            LightComponent->SetLightColor(FLinearColor::White, true);
        }

        if (!bCreateDirectionalLight)
        {
            DirectionalLight->SetActorLocation(DirectionalLightLocation);
            DirectionalLight->SetActorRotation(DirectionalLightRotation);
        }
    }

    const bool bCreateSkyLight = !ActivePreviewSkyLight.IsValid();
    if (bCreateSkyLight)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Name = MakeUniqueObjectName(World, ASkyLight::StaticClass(), TEXT("RedFactionPreviewSkyLight"));
        ActivePreviewSkyLight = World->SpawnActor<ASkyLight>(ASkyLight::StaticClass(), Center, FRotator::ZeroRotator, SpawnParameters);
    }

    if (ASkyLight* SkyLight = Cast<ASkyLight>(ActivePreviewSkyLight.Get()))
    {
        if (USkyLightComponent* SkyLightComponent = SkyLight->GetLightComponent())
        {
            SkyLightComponent->SetMobility(EComponentMobility::Movable);
            SkyLightComponent->SetIntensity(1.5f);
            SkyLightComponent->SetLightColor(FLinearColor::White);
        }

        if (!bCreateSkyLight)
        {
            SkyLight->SetActorLocation(Center);
        }

        if (USkyLightComponent* SkyLightComponent = SkyLight->GetLightComponent())
        {
            SkyLightComponent->RecaptureSky();
        }
    }

    if (const ARedFactionImportedLevelActor* LevelActor = Cast<ARedFactionImportedLevelActor>(PreviewActor))
    {
        ApplyPreviewEnvironmentFromLevel(LevelActor, PreviewBounds);
    }
    else if (ActivePreviewFog.IsValid())
    {
        ActivePreviewFog->Destroy();
        ActivePreviewFog.Reset();
    }
}

void ARedFactionBrowserPlayerController::ApplyPreviewEnvironmentFromLevel(const ARedFactionImportedLevelActor* LevelActor, const FBox& PreviewBounds)
{
    if (!LevelActor)
    {
        return;
    }

    const FRedFactionLevelProperties& LevelProperties = LevelActor->ImportedLevel.LevelProperties;
    if (!LevelProperties.bIsValid)
    {
        if (ActivePreviewFog.IsValid())
        {
            ActivePreviewFog->Destroy();
            ActivePreviewFog.Reset();
        }

        return;
    }

    const FLinearColor AmbientLightColor = LevelProperties.AmbientColor.ReinterpretAsLinear();
    const FLinearColor FogLightColor = LevelProperties.FogColor.ReinterpretAsLinear();
    const float AmbientLuminance = AmbientLightColor.GetLuminance();
    const int32 ImportedLightCount = LevelActor->ImportedLevel.Lights.Num();
    const int32 ViewRelevantRuntimeLightCount = LevelActor->GetViewRelevantRuntimeLightCount();
    const bool bHasRuntimeLevelLights = ViewRelevantRuntimeLightCount > 0;
    const float DirectionalLightScale = bHasRuntimeLevelLights ? 0.28f : 1.0f;
    const float SkyLightScale = bHasRuntimeLevelLights ? 0.42f : 1.0f;

    if (ADirectionalLight* DirectionalLight = Cast<ADirectionalLight>(ActivePreviewDirectionalLight.Get()))
    {
        if (UDirectionalLightComponent* LightComponent = Cast<UDirectionalLightComponent>(DirectionalLight->GetLightComponent()))
        {
            LightComponent->SetIntensity(FMath::Clamp((2.25f + (AmbientLuminance * 2.5f)) * DirectionalLightScale, 0.45f, 5.5f));
            LightComponent->SetLightColor(FLinearColor(0.96f, 0.97f, 1.0f), true);
        }
    }

    if (ASkyLight* SkyLight = Cast<ASkyLight>(ActivePreviewSkyLight.Get()))
    {
        if (USkyLightComponent* SkyLightComponent = SkyLight->GetLightComponent())
        {
            SkyLightComponent->SetIntensity(FMath::Clamp((0.5f + (AmbientLuminance * 2.0f)) * SkyLightScale, 0.2f, 2.5f));
            SkyLightComponent->SetLightColor(AmbientLightColor);
            SkyLightComponent->RecaptureSky();
        }
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    const float FogStartDistance = FMath::Max(LevelProperties.FogNearPlane, 0.0f);
    const float FogEndDistance = FMath::Max(LevelProperties.FogFarPlane, FogStartDistance);
    const bool bEnableFog = FogEndDistance > FogStartDistance + KINDA_SMALL_NUMBER;

    if (!bEnableFog)
    {
        if (ActivePreviewFog.IsValid())
        {
            ActivePreviewFog->Destroy();
            ActivePreviewFog.Reset();
        }

        return;
    }

    const bool bCreateFog = !ActivePreviewFog.IsValid();
    if (bCreateFog)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Name = MakeUniqueObjectName(World, AExponentialHeightFog::StaticClass(), TEXT("RedFactionPreviewFog"));
        ActivePreviewFog = World->SpawnActor<AExponentialHeightFog>(
            AExponentialHeightFog::StaticClass(),
            PreviewBounds.GetCenter(),
            FRotator::ZeroRotator,
            SpawnParameters);
    }

    if (AExponentialHeightFog* FogActor = Cast<AExponentialHeightFog>(ActivePreviewFog.Get()))
    {
        if (UExponentialHeightFogComponent* FogComponent = FogActor->GetComponent())
        {
            FogComponent->SetMobility(EComponentMobility::Movable);
            FogComponent->SetFogInscatteringColor(FogLightColor);
            FogComponent->SetStartDistance(FogStartDistance);
            FogComponent->SetFogCutoffDistance(FogEndDistance);

            const float FogRange = FMath::Max(FogEndDistance - FogStartDistance, 1.0f);
            const float FogDensity = FMath::Clamp(800.0f / FogRange, 0.0015f, 0.03f);
            FogComponent->SetFogDensity(FogDensity);
            FogComponent->SetFogMaxOpacity(0.85f);
        }

        if (!bCreateFog)
        {
            FogActor->SetActorLocation(PreviewBounds.GetCenter());
        }
    }

    UE_LOG(
        LogRedFactionBrowser,
        Verbose,
        TEXT("Applied level preview environment for %s: ambient=%s fog=%s near=%.1f far=%.1f lights=%d view_relevant_runtime_lights=%d."),
        *LevelActor->ImportedLevel.LogicalFileName,
        *AmbientLightColor.ToString(),
        *FogLightColor.ToString(),
        FogStartDistance,
        FogEndDistance,
        ImportedLightCount,
        ViewRelevantRuntimeLightCount);
}

void ARedFactionBrowserPlayerController::ClearPreviewActor()
{
    // Any controller-owned Load_Level retry belongs to the current preview
    // session and must not survive a manual or successful replacement.
    ResetImportedLevelTransitionRetry();
    ClearSpawnedEnemyCharacters();

    if (ActivePreviewActor.IsValid())
    {
        ActivePreviewActor->Destroy();
        ActivePreviewActor.Reset();
    }

    if (ActivePreviewDirectionalLight.IsValid())
    {
        ActivePreviewDirectionalLight->Destroy();
        ActivePreviewDirectionalLight.Reset();
    }

    if (ActivePreviewSkyLight.IsValid())
    {
        ActivePreviewSkyLight->Destroy();
        ActivePreviewSkyLight.Reset();
    }

    if (ActivePreviewFog.IsValid())
    {
        ActivePreviewFog->Destroy();
        ActivePreviewFog.Reset();
    }
}
