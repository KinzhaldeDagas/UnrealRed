#include "RedFactionMultiplayerState.h"

#include "Engine/World.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "RedFactionImportedLevelActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    constexpr uint8 SupportedRetailPowerupMask =
        static_cast<uint8>(ERedFactionMultiplayerPowerupFlags::DamageAmplifier) |
        static_cast<uint8>(ERedFactionMultiplayerPowerupFlags::Invulnerability) |
        static_cast<uint8>(ERedFactionMultiplayerPowerupFlags::NanoTech);
    constexpr int32 MaximumRetailNotificationRows = 8;
    constexpr int32 MaximumRetailNotificationTextLength = 512;
    constexpr double RetailNotificationHoldSeconds = 8.0;
    constexpr double RetailNotificationFadeSeconds = 0.75;

    bool IsSupportedRedFactionTeam(const int32 Team)
    {
        return Team >= INDEX_NONE && Team <= 1;
    }
}

FRedFactionMultiplayerHUDNotificationRow FRedFactionMultiplayerHUDNotificationRow::ResolveForViewer(
    const FString& ViewerIdentity) const
{
    FRedFactionMultiplayerHUDNotificationRow Row = *this;
    if (DeathKind == ERedFactionMultiplayerHUDDeathKind::None)
    {
        if (!ActorText.IsEmpty() && !ViewerIdentity.IsEmpty() && ViewerIdentity == ActorIdentity)
        {
            Row.PrefixText.Reset();
            Row.SuffixText = ActorText;
            Row.Style = ERedFactionMultiplayerHUDNotificationStyle::White;
        }
        return Row;
    }
    Row.PrefixText.Reset();
    Row.Style = ERedFactionMultiplayerHUDNotificationStyle::Default;
    const bool bLocalVictim = !ViewerIdentity.IsEmpty() && ViewerIdentity == VictimIdentity;
    const bool bLocalKiller = !ViewerIdentity.IsEmpty() && ViewerIdentity == KillerIdentity;
    // RF 0x429820 selects these strings and styles
    // per viewer. Mystery deaths deliberately have no local-viewer variant.
    switch (DeathKind)
    {
        case ERedFactionMultiplayerHUDDeathKind::Suicide:
            if (bLocalVictim)
            {
                Row.SuffixText = TEXT("You killed yourself!");
                Row.Style = ERedFactionMultiplayerHUDNotificationStyle::White;
            }
            else
            {
                Row.SuffixText = VictimName + (bVictimFemale
                    ? TEXT(" was killed by her own hand") : TEXT(" was killed by his own hand"));
            }
            break;
        case ERedFactionMultiplayerHUDDeathKind::Killed:
            if (bLocalVictim)
            {
                Row.SuffixText = bRiotStick
                    ? TEXT("You just got beat down by ") + KillerName + TEXT("!")
                    : TEXT("You were killed by ") + KillerName;
                Row.Style = ERedFactionMultiplayerHUDNotificationStyle::White;
            }
            else if (bLocalKiller)
            {
                Row.SuffixText = TEXT("You killed ") + VictimName;
                Row.Style = ERedFactionMultiplayerHUDNotificationStyle::White;
            }
            else
            {
                Row.SuffixText = VictimName + (bRiotStick ? TEXT(" got beat down by ") : TEXT(" was killed by ")) + KillerName;
                if (bRiotStick)
                {
                    Row.SuffixText += TEXT("!");
                    Row.Style = ERedFactionMultiplayerHUDNotificationStyle::White;
                }
            }
            break;
        case ERedFactionMultiplayerHUDDeathKind::Mysterious:
            Row.SuffixText = VictimName + TEXT(" was killed mysteriously");
            break;
        default:
            break;
    }
    return Row;
}

FString FRedFactionMultiplayerLevelIdentity::NormalizeLogicalLevelFileName(
    const FString& LogicalLevelFileName)
{
    FString Normalized = LogicalLevelFileName;
    Normalized.TrimStartAndEndInline();
    Normalized = FPaths::GetCleanFilename(Normalized);
    FPaths::NormalizeFilename(Normalized);
    if (!Normalized.IsEmpty() &&
        !Normalized.EndsWith(TEXT(".rfl"), ESearchCase::IgnoreCase))
    {
        Normalized += TEXT(".rfl");
    }
    return Normalized.ToLower();
}

bool FRedFactionMultiplayerLevelIdentity::IsValid() const
{
    return Generation > 0 &&
        ContentByteCount > 0 &&
        ContentHash != 0 &&
        NormalizeLogicalLevelFileName(LogicalLevelFileName).Len() > 4;
}

bool FRedFactionMultiplayerLevelIdentity::IsExactMatch(
    const FRedFactionMultiplayerLevelIdentity& Other) const
{
    return IsValid() &&
        Other.IsValid() &&
        NormalizeLogicalLevelFileName(LogicalLevelFileName) ==
            NormalizeLogicalLevelFileName(Other.LogicalLevelFileName) &&
        Generation == Other.Generation &&
        ContentByteCount == Other.ContentByteCount &&
        ContentHash == Other.ContentHash &&
        bMultiplayerLevel == Other.bMultiplayerLevel;
}

bool FRedFactionMultiplayerSessionSnapshot::IsValid() const
{
    return ::IsValid(ImportedLevelActor) &&
        SessionRevision > 0 &&
        LevelIdentity.IsValid();
}

bool FRedFactionMultiplayerSessionSnapshot::MatchesRequest(
    const ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedSessionRevision,
    const int64 RequestedLevelGeneration,
    const int64 RequestedContentByteCount,
    const int64 RequestedContentHash) const
{
    return IsValid() &&
        ImportedLevelActor == RequestedLevelActor &&
        SessionRevision == RequestedSessionRevision &&
        LevelIdentity.Generation == RequestedLevelGeneration &&
        LevelIdentity.ContentByteCount == RequestedContentByteCount &&
        LevelIdentity.ContentHash == RequestedContentHash;
}

bool FRedFactionPlayerLevelReadiness::IsReadyFor(
    const FRedFactionMultiplayerSessionSnapshot& SessionSnapshot) const
{
    return bReady &&
        SessionSnapshot.IsValid() &&
        SessionRevision == SessionSnapshot.SessionRevision &&
        LevelIdentity.IsExactMatch(SessionSnapshot.LevelIdentity);
}

bool FRedFactionMultiplayerHUDPresentation::IsActive() const
{
    return Mode != ERedFactionMultiplayerHUDMode::Disabled;
}

bool FRedFactionMultiplayerHUDPresentation::IsTeamMode() const
{
    return Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag ||
        Mode == ERedFactionMultiplayerHUDMode::TeamDeathmatch;
}

int32 FRedFactionMultiplayerHUDPresentation::ResolveRemainingSeconds(
    const double ServerWorldTimeSeconds) const
{
    if (!bMatchTimerActive || !FMath::IsFinite(MatchEndServerWorldTimeSeconds))
    {
        return 0;
    }
    return FMath::Max(
        FMath::TruncToInt(FMath::Min(
            MatchEndServerWorldTimeSeconds - FMath::Max(ServerWorldTimeSeconds, 0.0),
            static_cast<double>(MAX_int32))),
        0);
}

float FRedFactionMultiplayerHUDPresentation::ResolveNotificationAlpha(
    const double ServerWorldTimeSeconds) const
{
    if (NotificationRows.IsEmpty() ||
        NotificationHoldEndServerWorldTimeSeconds <= 0.0 ||
        !FMath::IsFinite(NotificationHoldEndServerWorldTimeSeconds))
    {
        return 0.0f;
    }

    const double CurrentTime = FMath::Max(ServerWorldTimeSeconds, 0.0);
    if (CurrentTime <= NotificationHoldEndServerWorldTimeSeconds)
    {
        return 1.0f;
    }
    return static_cast<float>(FMath::Clamp(
        1.0 - ((CurrentTime - NotificationHoldEndServerWorldTimeSeconds) /
            RetailNotificationFadeSeconds),
        0.0,
        1.0));
}

FString FRedFactionMultiplayerHUDPresentation::ResolveFlagStatus(
    const bool bRedFlag) const
{
    const ERedFactionCTFFlagState FlagState = bRedFlag ? RedFlagState : BlueFlagState;
    if (FlagState == ERedFactionCTFFlagState::AtBase)
    {
        return TEXT("at base");
    }
    if (FlagState == ERedFactionCTFFlagState::Missing)
    {
        return TEXT("missing");
    }

    FString CarrierName = bRedFlag ? RedFlagCarrierName : BlueFlagCarrierName;
    CarrierName.TrimStartAndEndInline();
    if (CarrierName.Len() > 15)
    {
        CarrierName = CarrierName.Left(7) + TEXT("...");
    }
    return CarrierName.IsEmpty() ? FString(TEXT("missing")) : CarrierName;
}

FString FRedFactionMultiplayerHUDPresentation::FormatTimeLeft(
    const int32 RemainingSeconds)
{
    const int32 ClampedSeconds = FMath::Max(RemainingSeconds, 0);
    const int32 Hours = ClampedSeconds / 3600;
    const int32 Minutes = (ClampedSeconds % 3600) / 60;
    const int32 Seconds = ClampedSeconds % 60;
    return FString::Printf(TEXT("Time Left: %02d:%02d:%02d"), Hours, Minutes, Seconds);
}

float FRedFactionMissionCountdownPresentation::ResolveRemainingSeconds(
    const double ServerWorldTimeSeconds) const
{
    if (!FMath::IsFinite(EndServerWorldTimeSeconds) ||
        EndServerWorldTimeSeconds <= 0.0)
    {
        return 0.0f;
    }
    return static_cast<float>(FMath::Clamp(
        EndServerWorldTimeSeconds - FMath::Max(ServerWorldTimeSeconds, 0.0),
        0.0,
        static_cast<double>(MAX_flt)));
}

ARedFactionMultiplayerPlayerState::ARedFactionMultiplayerPlayerState()
{
    SetShouldUpdateReplicatedPing(true);
}

void ARedFactionMultiplayerPlayerState::GetLifetimeReplicatedProps(
    TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME(ARedFactionMultiplayerPlayerState, SessionPlayerIdentity);
    DOREPLIFETIME(ARedFactionMultiplayerPlayerState, RedFactionTeam);
    DOREPLIFETIME(ARedFactionMultiplayerPlayerState, SelectedMultiplayerCharacter);
    DOREPLIFETIME(ARedFactionMultiplayerPlayerState, LifeSequence);
    DOREPLIFETIME(ARedFactionMultiplayerPlayerState, RetailPowerupFlags);
    DOREPLIFETIME(ARedFactionMultiplayerPlayerState, RetailCaptureCount);
    DOREPLIFETIME(ARedFactionMultiplayerPlayerState, LevelReadiness);
}

bool ARedFactionMultiplayerPlayerState::EnsureSessionPlayerIdentity()
{
    if (!HasAuthority())
    {
        return false;
    }
    if (!SessionPlayerIdentity.IsEmpty())
    {
        return true;
    }

    if (GetUniqueId().IsValid())
    {
        SessionPlayerIdentity = FString::Printf(
            TEXT("net:%s"),
            *GetUniqueId().ToString());
    }
    else
    {
        SessionPlayerIdentity = FString::Printf(
            TEXT("session:%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower));
    }
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerPlayerState::SetRedFactionTeam(const int32 NewTeam)
{
    if (!HasAuthority() || !IsSupportedRedFactionTeam(NewTeam))
    {
        return false;
    }
    if (RedFactionTeam != NewTeam)
    {
        RedFactionTeam = NewTeam;
        ForceNetUpdate();
    }
    return true;
}

bool ARedFactionMultiplayerPlayerState::SetSelectedMultiplayerCharacter(
    const int32 NewCharacterIndex)
{
    if (!HasAuthority())
    {
        return false;
    }
    if (SelectedMultiplayerCharacter != NewCharacterIndex)
    {
        SelectedMultiplayerCharacter = NewCharacterIndex;
        ForceNetUpdate();
    }
    return true;
}

bool ARedFactionMultiplayerPlayerState::SetRedFactionScore(const int32 NewScore)
{
    if (!HasAuthority())
    {
        return false;
    }
    SetScore(static_cast<float>(NewScore));
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerPlayerState::SetRetailCaptureCount(
    const int32 NewCaptureCount)
{
    if (!HasAuthority() || NewCaptureCount < MIN_int16 || NewCaptureCount > MAX_int16)
    {
        return false;
    }
    if (RetailCaptureCount != NewCaptureCount)
    {
        RetailCaptureCount = NewCaptureCount;
        ForceNetUpdate();
    }
    return true;
}

bool ARedFactionMultiplayerPlayerState::SetRetailPowerupFlags(
    const ERedFactionMultiplayerPowerupFlags NewFlags)
{
    if (!HasAuthority() ||
        (static_cast<uint8>(NewFlags) & ~SupportedRetailPowerupMask) != 0)
    {
        return false;
    }
    if (RetailPowerupFlags != NewFlags)
    {
        RetailPowerupFlags = NewFlags;
        ForceNetUpdate();
    }
    return true;
}

bool ARedFactionMultiplayerPlayerState::AdvanceLifeSequence()
{
    if (!HasAuthority() || LifeSequence >= MAX_int32)
    {
        return false;
    }
    ++LifeSequence;
    ForceNetUpdate();
    return true;
}

void ARedFactionMultiplayerPlayerState::ResetLevelReadiness(
    const FRedFactionMultiplayerSessionSnapshot& InSessionSnapshot)
{
    if (!HasAuthority())
    {
        return;
    }

    LevelReadiness = FRedFactionPlayerLevelReadiness();
    LevelReadiness.LevelIdentity = InSessionSnapshot.LevelIdentity;
    LevelReadiness.SessionRevision = InSessionSnapshot.SessionRevision;
    ForceNetUpdate();
}

bool ARedFactionMultiplayerPlayerState::AcknowledgeLevelReadiness(
    const FRedFactionMultiplayerSessionSnapshot& InSessionSnapshot,
    const double ServerWorldTimeSeconds)
{
    if (!HasAuthority() || !InSessionSnapshot.IsValid())
    {
        return false;
    }

    LevelReadiness.LevelIdentity = InSessionSnapshot.LevelIdentity;
    LevelReadiness.SessionRevision = InSessionSnapshot.SessionRevision;
    LevelReadiness.AcknowledgedServerWorldTimeSeconds =
        FMath::Max(ServerWorldTimeSeconds, 0.0);
    LevelReadiness.bReady = true;
    ForceNetUpdate();
    return true;
}

FString ARedFactionMultiplayerPlayerState::BuildWeaponsStayConsumerPrefix() const
{
    return SessionPlayerIdentity.IsEmpty()
        ? FString()
        : FString::Printf(TEXT("%s|"), *SessionPlayerIdentity);
}

FString ARedFactionMultiplayerPlayerState::BuildWeaponsStayConsumerKey() const
{
    const FString Prefix = BuildWeaponsStayConsumerPrefix();
    return Prefix.IsEmpty()
        ? FString()
        : FString::Printf(TEXT("%slife:%d"), *Prefix, LifeSequence);
}

void ARedFactionMultiplayerPlayerState::CopyProperties(APlayerState* PlayerState)
{
    Super::CopyProperties(PlayerState);

    if (ARedFactionMultiplayerPlayerState* NewPlayerState =
            Cast<ARedFactionMultiplayerPlayerState>(PlayerState))
    {
        NewPlayerState->SessionPlayerIdentity = SessionPlayerIdentity;
        NewPlayerState->RedFactionTeam = RedFactionTeam;
        NewPlayerState->SelectedMultiplayerCharacter = SelectedMultiplayerCharacter;
        NewPlayerState->LifeSequence = LifeSequence;
        NewPlayerState->RetailPowerupFlags = RetailPowerupFlags;
        NewPlayerState->RetailCaptureCount = RetailCaptureCount;
        NewPlayerState->LevelReadiness = FRedFactionPlayerLevelReadiness();
    }
}

void ARedFactionMultiplayerPlayerState::OverrideWith(APlayerState* PlayerState)
{
    Super::OverrideWith(PlayerState);

    if (const ARedFactionMultiplayerPlayerState* PreviousPlayerState =
            Cast<ARedFactionMultiplayerPlayerState>(PlayerState))
    {
        SessionPlayerIdentity = PreviousPlayerState->SessionPlayerIdentity;
        RedFactionTeam = PreviousPlayerState->RedFactionTeam;
        SelectedMultiplayerCharacter = PreviousPlayerState->SelectedMultiplayerCharacter;
        LifeSequence = PreviousPlayerState->LifeSequence;
        RetailPowerupFlags = PreviousPlayerState->RetailPowerupFlags;
        RetailCaptureCount = PreviousPlayerState->RetailCaptureCount;
        LevelReadiness = FRedFactionPlayerLevelReadiness();
    }
}

ARedFactionMultiplayerGameState::ARedFactionMultiplayerGameState()
{
    SetNetUpdateFrequency(10.0f);
    SetMinNetUpdateFrequency(2.0f);
}

void ARedFactionMultiplayerGameState::GetLifetimeReplicatedProps(
    TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ARedFactionMultiplayerGameState, SessionSnapshot);
    DOREPLIFETIME(ARedFactionMultiplayerGameState, BurnPresentationState);
    DOREPLIFETIME(ARedFactionMultiplayerGameState, bLocalMultiplayerSession);
    DOREPLIFETIME(ARedFactionMultiplayerGameState, LocalMultiplayerMatchState);
    DOREPLIFETIME(ARedFactionMultiplayerGameState, RetailHUDPresentation);
    DOREPLIFETIME(ARedFactionMultiplayerGameState, RetailMissionCountdown);
}

bool ARedFactionMultiplayerGameState::SetLocalMultiplayerSession(const bool bEnabled)
{
    if (!HasAuthority()) { return false; }
    bLocalMultiplayerSession = bEnabled;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::SetBurnPresentationState(
    const FRedFactionBurnPresentationState& NewState)
{
    if (!HasAuthority()) return false;
    // Revision belongs to this replicated owner. Incoming revisions do not
    // create updates when the ordered presentation records are unchanged.
    if (BurnPresentationState.Records == NewState.Records) return true;
    if (BurnPresentationState.Revision == TNumericLimits<int64>::Max()) return false;
    BurnPresentationState.Records = NewState.Records;
    ++BurnPresentationState.Revision;
    ForceNetUpdate();
    return true;
}

void ARedFactionMultiplayerGameState::OnRep_BurnPresentationState()
{
    if (URedFactionBurnWorldSubsystem* BurnSubsystem = URedFactionBurnWorldSubsystem::Find(this))
    {
        BurnSubsystem->ReceivePresentation(BurnPresentationState);
    }
}

bool ARedFactionMultiplayerGameState::SetLocalMultiplayerMatchState(
    const FRedFactionLocalMultiplayerMatchState& NewState)
{
    if (!HasAuthority() || !bLocalMultiplayerSession || NewState.RoundSequence <= 0 ||
        static_cast<uint8>(NewState.Phase) > static_cast<uint8>(ERedFactionLocalMultiplayerMatchPhase::Intermission) ||
        static_cast<uint8>(NewState.EndReason) > static_cast<uint8>(ERedFactionLocalMultiplayerMatchEndReason::TimeLimit) ||
        NewState.FragLimit <= 0 || NewState.TimeLimitMinutes <= 0 ||
        !FMath::IsFinite(NewState.IntermissionEndServerWorldTimeSeconds)) { return false; }
    LocalMultiplayerMatchState = NewState;
    LocalMultiplayerMatchState.SessionRevision = SessionSnapshot.SessionRevision;
    LocalMultiplayerMatchState.LevelGeneration = SessionSnapshot.LevelIdentity.Generation;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::IsLocalMultiplayerGameplayActive() const
{
    return !bLocalMultiplayerSession ||
        (LocalMultiplayerMatchState.Phase == ERedFactionLocalMultiplayerMatchPhase::Playing &&
         LocalMultiplayerMatchState.SessionRevision == SessionSnapshot.SessionRevision &&
         LocalMultiplayerMatchState.LevelGeneration == SessionSnapshot.LevelIdentity.Generation);
}

void ARedFactionMultiplayerGameState::AddPlayerState(APlayerState* PlayerState)
{
    Super::AddPlayerState(PlayerState);

    if (HasAuthority())
    {
        if (ARedFactionMultiplayerPlayerState* RedFactionPlayerState =
                Cast<ARedFactionMultiplayerPlayerState>(PlayerState))
        {
            RedFactionPlayerState->ResetLevelReadiness(SessionSnapshot);
        }
    }
}

bool ARedFactionMultiplayerGameState::PublishImportedLevel(
    ARedFactionImportedLevelActor* ImportedLevelActor,
    const FRedFactionImportedLevelDescriptor& ImportedLevelDescriptor,
    const bool bMultiplayerLevel)
{
    if (!HasAuthority() ||
        !IsValid(ImportedLevelActor) ||
        ImportedLevelActor->GetWorld() != GetWorld() ||
        ImportedLevelDescriptor.Generation <= 0 ||
        ImportedLevelDescriptor.ContentByteCount <= 0 ||
        ImportedLevelDescriptor.ContentHash == 0)
    {
        return false;
    }

    FRedFactionMultiplayerLevelIdentity PublishedIdentity;
    PublishedIdentity.LogicalLevelFileName =
        FRedFactionMultiplayerLevelIdentity::NormalizeLogicalLevelFileName(
            ImportedLevelDescriptor.LogicalLevelFileName);
    PublishedIdentity.Generation = ImportedLevelDescriptor.Generation;
    PublishedIdentity.ContentByteCount = ImportedLevelDescriptor.ContentByteCount;
    PublishedIdentity.ContentHash = ImportedLevelDescriptor.ContentHash;
    PublishedIdentity.bMultiplayerLevel = bMultiplayerLevel;
    if (!PublishedIdentity.IsValid())
    {
        return false;
    }

    if (SessionSnapshot.ImportedLevelActor == ImportedLevelActor &&
        SessionSnapshot.LevelIdentity.IsExactMatch(PublishedIdentity))
    {
        return true;
    }
    if (SessionSnapshot.SessionRevision >= MAX_int64)
    {
        return false;
    }

    SessionSnapshot.ImportedLevelActor = ImportedLevelActor;
    SessionSnapshot.LevelIdentity = MoveTemp(PublishedIdentity);
    ++SessionSnapshot.SessionRevision;
    RetailMissionCountdown = FRedFactionMissionCountdownPresentation();
    if (bMultiplayerLevel)
    {
        if (!RetailHUDPresentation.IsActive())
        {
            RetailHUDPresentation.Mode = ERedFactionMultiplayerHUDMode::Deathmatch;
        }
    }
    else
    {
        RetailHUDPresentation = FRedFactionMultiplayerHUDPresentation();
    }
    ResetAllPlayerReadiness();
    ForceNetUpdate();
    return true;
}

void ARedFactionMultiplayerGameState::ClearImportedLevel(
    ARedFactionImportedLevelActor* ImportedLevelActor)
{
    if (!HasAuthority() ||
        SessionSnapshot.ImportedLevelActor != ImportedLevelActor ||
        SessionSnapshot.SessionRevision >= MAX_int64)
    {
        return;
    }

    const int64 NextSessionRevision = SessionSnapshot.SessionRevision + 1;
    SessionSnapshot = FRedFactionMultiplayerSessionSnapshot();
    SessionSnapshot.SessionRevision = NextSessionRevision;
    RetailHUDPresentation = FRedFactionMultiplayerHUDPresentation();
    RetailMissionCountdown = FRedFactionMissionCountdownPresentation();
    ResetAllPlayerReadiness();
    ForceNetUpdate();
}

bool ARedFactionMultiplayerGameState::TryAcknowledgePlayerLevelReady(
    ARedFactionMultiplayerPlayerState* PlayerState,
    ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedSessionRevision,
    const int64 RequestedLevelGeneration,
    const int64 RequestedContentByteCount,
    const int64 RequestedContentHash)
{
    if (!HasAuthority() ||
        !IsValid(PlayerState) ||
        PlayerState->GetWorld() != GetWorld() ||
        !SessionSnapshot.MatchesRequest(
            RequestedLevelActor,
            RequestedSessionRevision,
            RequestedLevelGeneration,
            RequestedContentByteCount,
            RequestedContentHash) ||
        !RequestedLevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        RequestedLevelActor->GetImportedLevelGeneration() != RequestedLevelGeneration ||
        RequestedLevelActor->GetImportedLevelContentByteCount() != RequestedContentByteCount ||
        RequestedLevelActor->GetImportedLevelContentHash() != RequestedContentHash)
    {
        return false;
    }

    return PlayerState->AcknowledgeLevelReadiness(
        SessionSnapshot,
        GetServerWorldTimeSeconds());
}

bool ARedFactionMultiplayerGameState::CanPlayerMutateImportedLevel(
    const ARedFactionMultiplayerPlayerState* PlayerState,
    const ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration) const
{
    return IsLocalMultiplayerGameplayActive() &&
        IsPlayerReadyForImportedLevel(PlayerState,RequestedLevelActor,RequestedLevelGeneration);
}

bool ARedFactionMultiplayerGameState::IsPlayerReadyForImportedLevel(
    const ARedFactionMultiplayerPlayerState* PlayerState,
    const ARedFactionImportedLevelActor* RequestedLevelActor,
    const int64 RequestedLevelGeneration) const
{
    return IsValid(PlayerState) &&
        SessionSnapshot.IsValid() &&
        SessionSnapshot.ImportedLevelActor == RequestedLevelActor &&
        SessionSnapshot.LevelIdentity.Generation == RequestedLevelGeneration &&
        PlayerState->IsReadyForSession(SessionSnapshot);
}

bool ARedFactionMultiplayerGameState::SetRetailHUDMode(
    const ERedFactionMultiplayerHUDMode NewMode)
{
    if (!HasAuthority())
    {
        return false;
    }
    if (NewMode == ERedFactionMultiplayerHUDMode::Disabled)
    {
        RetailHUDPresentation = FRedFactionMultiplayerHUDPresentation();
    }
    else
    {
        RetailHUDPresentation.Mode = NewMode;
        if (NewMode != ERedFactionMultiplayerHUDMode::CaptureTheFlag)
        {
            RetailHUDPresentation.RedFlagState = ERedFactionCTFFlagState::AtBase;
            RetailHUDPresentation.BlueFlagState = ERedFactionCTFFlagState::AtBase;
            RetailHUDPresentation.RedFlagCarrierName.Reset();
            RetailHUDPresentation.BlueFlagCarrierName.Reset();
        }
    }
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::StartRetailMatchTimer(const float DurationSeconds)
{
    if (!HasAuthority() || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f)
    {
        return false;
    }
    RetailHUDPresentation.bMatchTimerActive = true;
    RetailHUDPresentation.MatchEndServerWorldTimeSeconds =
        GetServerWorldTimeSeconds() + static_cast<double>(DurationSeconds);
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::ClearRetailMatchTimer()
{
    if (!HasAuthority())
    {
        return false;
    }
    RetailHUDPresentation.bMatchTimerActive = false;
    RetailHUDPresentation.MatchEndServerWorldTimeSeconds = 0.0;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::StartRetailMissionCountdown(
    const float DurationSeconds)
{
    if (!HasAuthority() ||
        !FMath::IsFinite(DurationSeconds) ||
        DurationSeconds <= 0.0f)
    {
        return false;
    }

    const double EndServerWorldTimeSeconds =
        GetServerWorldTimeSeconds() + static_cast<double>(DurationSeconds);
    if (!FMath::IsFinite(EndServerWorldTimeSeconds))
    {
        return false;
    }
    RetailMissionCountdown.EndServerWorldTimeSeconds =
        EndServerWorldTimeSeconds;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::ClearRetailMissionCountdown()
{
    if (!HasAuthority())
    {
        return false;
    }
    RetailMissionCountdown = FRedFactionMissionCountdownPresentation();
    ForceNetUpdate();
    return true;
}

float ARedFactionMultiplayerGameState::GetRetailMissionCountdownRemainingSeconds() const
{
    return RetailMissionCountdown.ResolveRemainingSeconds(
        GetServerWorldTimeSeconds());
}

bool ARedFactionMultiplayerGameState::SetRetailTeamScores(
    const int32 RedScore,
    const int32 BlueScore)
{
    if (!HasAuthority())
    {
        return false;
    }
    RetailHUDPresentation.RedTeamScore = RedScore;
    RetailHUDPresentation.BlueTeamScore = BlueScore;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::SetRetailCTFFlagState(
    const bool bRedFlag,
    const ERedFactionCTFFlagState NewState,
    const FString& CarrierName)
{
    FString NormalizedCarrierName = CarrierName;
    NormalizedCarrierName.TrimStartAndEndInline();
    if (!HasAuthority() ||
        (NewState == ERedFactionCTFFlagState::Carried && NormalizedCarrierName.IsEmpty()))
    {
        return false;
    }
    if (bRedFlag)
    {
        RetailHUDPresentation.RedFlagState = NewState;
        RetailHUDPresentation.RedFlagCarrierName =
            NewState == ERedFactionCTFFlagState::Carried
                ? MoveTemp(NormalizedCarrierName)
                : FString();
    }
    else
    {
        RetailHUDPresentation.BlueFlagState = NewState;
        RetailHUDPresentation.BlueFlagCarrierName =
            NewState == ERedFactionCTFFlagState::Carried
                ? MoveTemp(NormalizedCarrierName)
                : FString();
    }
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::SetRetailServerLoadingNewLevel(
    const bool bLoading)
{
    if (!HasAuthority())
    {
        return false;
    }
    RetailHUDPresentation.bServerLoadingNewLevel = bLoading;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::SetRetailCompactScoreboardEnabled(
    const bool bEnabled)
{
    if (!HasAuthority())
    {
        return false;
    }
    RetailHUDPresentation.bCompactScoreboardEnabled = bEnabled;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::AddRetailHUDNotification(
    const FString& PrefixText,
    const FString& SuffixText,
    const ERedFactionMultiplayerHUDNotificationStyle Style)
{
    FString NormalizedPrefix = PrefixText.Left(MaximumRetailNotificationTextLength);
    FString NormalizedSuffix = SuffixText.Left(MaximumRetailNotificationTextLength);
    NormalizedPrefix.ReplaceInline(TEXT("%"), TEXT(" "));
    NormalizedSuffix.ReplaceInline(TEXT("%"), TEXT(" "));
    if (!HasAuthority() ||
        (NormalizedPrefix.IsEmpty() && NormalizedSuffix.IsEmpty()) ||
        static_cast<uint8>(Style) >
            static_cast<uint8>(ERedFactionMultiplayerHUDNotificationStyle::Default))
    {
        return false;
    }

    FRedFactionMultiplayerHUDNotificationRow Row;
    Row.PrefixText = MoveTemp(NormalizedPrefix);
    Row.SuffixText = MoveTemp(NormalizedSuffix);
    Row.Style = Style;
    return QueueRetailHUDNotification(MoveTemp(Row));
}

bool ARedFactionMultiplayerGameState::AddLocalMultiplayerDeathNotification(
    const ARedFactionMultiplayerPlayerState* VictimPlayer,
    const ARedFactionMultiplayerPlayerState* KillerPlayer,
    const bool bRiotStickKill, const bool bVictimFemale)
{
    const auto IsParticipant = [this](const ARedFactionMultiplayerPlayerState* Player)
    {
        return IsValid(Player) && Player->GetWorld() == GetWorld() &&
            PlayerArray.Contains(Player) && !Player->GetSessionPlayerIdentity().IsEmpty();
    };
    if (!HasAuthority() || !bLocalMultiplayerSession || !IsLocalMultiplayerGameplayActive() ||
        RetailHUDPresentation.Mode != ERedFactionMultiplayerHUDMode::Deathmatch ||
        !IsParticipant(VictimPlayer) || (KillerPlayer && !IsParticipant(KillerPlayer)))
    {
        return false;
    }
    FRedFactionMultiplayerHUDNotificationRow Row;
    Row.DeathKind = !KillerPlayer ? ERedFactionMultiplayerHUDDeathKind::Mysterious
        : KillerPlayer == VictimPlayer ? ERedFactionMultiplayerHUDDeathKind::Suicide
        : ERedFactionMultiplayerHUDDeathKind::Killed;
    Row.VictimIdentity = VictimPlayer->GetSessionPlayerIdentity();
    Row.KillerIdentity = KillerPlayer ? KillerPlayer->GetSessionPlayerIdentity() : FString();
    Row.VictimName = VictimPlayer->GetPlayerName().Left(MaximumRetailNotificationTextLength);
    Row.KillerName = KillerPlayer ? KillerPlayer->GetPlayerName().Left(MaximumRetailNotificationTextLength) : FString();
    // Match the existing RF HUD insertion's format-marker sanitization.
    Row.VictimName.ReplaceInline(TEXT("%"), TEXT(" "));
    Row.KillerName.ReplaceInline(TEXT("%"), TEXT(" "));
    Row.bRiotStick = bRiotStickKill;
    Row.bVictimFemale = bVictimFemale;
    Row.SessionRevision = SessionSnapshot.SessionRevision;
    Row.LevelGeneration = SessionSnapshot.LevelIdentity.Generation;
    return QueueRetailHUDNotification(MoveTemp(Row));
}

bool ARedFactionMultiplayerGameState::AddLocalMultiplayerFlagNotification(
    const ARedFactionMultiplayerPlayerState* Player, const FString& PlayerText,
    const FString& PrefixText, const FString& SuffixText,
    const ERedFactionMultiplayerHUDNotificationStyle Style)
{
    if (!IsValid(Player)) { return false; }
    FRedFactionMultiplayerHUDNotificationRow Row;
    Row.PrefixText = PrefixText.Left(MaximumRetailNotificationTextLength).Replace(TEXT("%"), TEXT(" "));
    Row.SuffixText = SuffixText.Left(MaximumRetailNotificationTextLength).Replace(TEXT("%"), TEXT(" "));
    Row.Style = Style;
    Row.ActorIdentity = Player->GetSessionPlayerIdentity();
    Row.ActorText = PlayerText;
    return QueueRetailHUDNotification(MoveTemp(Row));
}

bool ARedFactionMultiplayerGameState::QueueRetailHUDNotification(
    FRedFactionMultiplayerHUDNotificationRow Row)
{
    if (!HasAuthority()) { return false; }
    const double ServerWorldTimeSeconds = GetServerWorldTimeSeconds();
    if (RetailHUDPresentation.ResolveNotificationAlpha(ServerWorldTimeSeconds) <= 0.0f)
    {
        RetailHUDPresentation.NotificationRows.Reset();
    }

    RetailHUDPresentation.NotificationRows.Insert(MoveTemp(Row), 0);
    if (RetailHUDPresentation.NotificationRows.Num() > MaximumRetailNotificationRows)
    {
        RetailHUDPresentation.NotificationRows.SetNum(
            MaximumRetailNotificationRows,
            EAllowShrinking::No);
    }
    RetailHUDPresentation.NotificationHoldEndServerWorldTimeSeconds =
        ServerWorldTimeSeconds + RetailNotificationHoldSeconds;
    ForceNetUpdate();
    return true;
}

bool ARedFactionMultiplayerGameState::ClearRetailHUDNotifications()
{
    if (!HasAuthority())
    {
        return false;
    }
    if (!RetailHUDPresentation.NotificationRows.IsEmpty() ||
        RetailHUDPresentation.NotificationHoldEndServerWorldTimeSeconds != 0.0)
    {
        RetailHUDPresentation.NotificationRows.Reset();
        RetailHUDPresentation.NotificationHoldEndServerWorldTimeSeconds = 0.0;
        ForceNetUpdate();
    }
    return true;
}

void ARedFactionMultiplayerGameState::BuildRetailHUDSnapshot(
    const ARedFactionMultiplayerPlayerState* LocalPlayerState,
    FRedFactionMultiplayerHUDSnapshot& OutSnapshot) const
{
    OutSnapshot = FRedFactionMultiplayerHUDSnapshot();
    OutSnapshot.Presentation = RetailHUDPresentation;
    const FString ViewerIdentity = IsValid(LocalPlayerState) && LocalPlayerState->GetWorld() == GetWorld()
        ? LocalPlayerState->GetSessionPlayerIdentity() : FString();
    for (int32 Index = OutSnapshot.Presentation.NotificationRows.Num() - 1; Index >= 0; --Index)
    {
        FRedFactionMultiplayerHUDNotificationRow& Row = OutSnapshot.Presentation.NotificationRows[Index];
        if (Row.DeathKind != ERedFactionMultiplayerHUDDeathKind::None &&
            (Row.SessionRevision != SessionSnapshot.SessionRevision ||
             Row.LevelGeneration != SessionSnapshot.LevelIdentity.Generation))
        {
            OutSnapshot.Presentation.NotificationRows.RemoveAt(Index);
            continue;
        }
        Row = Row.ResolveForViewer(ViewerIdentity);
    }
    OutSnapshot.RemainingSeconds = RetailHUDPresentation.ResolveRemainingSeconds(
        GetServerWorldTimeSeconds());
    OutSnapshot.NotificationAlpha = OutSnapshot.Presentation.NotificationRows.IsEmpty() ? 0.0f
        : RetailHUDPresentation.ResolveNotificationAlpha(GetServerWorldTimeSeconds());
    OutSnapshot.LocalPowerupFlags = LocalPlayerState
        ? static_cast<int32>(LocalPlayerState->GetRetailPowerupFlags())
        : 0;

    for (const APlayerState* PlayerState : PlayerArray)
    {
        const ARedFactionMultiplayerPlayerState* RedFactionPlayerState =
            Cast<ARedFactionMultiplayerPlayerState>(PlayerState);
        if (!RedFactionPlayerState)
        {
            continue;
        }
        FRedFactionMultiplayerHUDPlayerRow& Row = OutSnapshot.Players.AddDefaulted_GetRef();
        Row.PlayerName = RedFactionPlayerState->GetPlayerName();
        if (Row.PlayerName.IsEmpty())
        {
            Row.PlayerName = TEXT("Player");
        }
        Row.Team = RedFactionPlayerState->GetRedFactionTeam();
        Row.Score = RedFactionPlayerState->GetRedFactionScore();
        Row.Captures = RedFactionPlayerState->GetRetailCaptureCount();
        Row.PingMilliseconds = FMath::Max(
            FMath::RoundToInt(RedFactionPlayerState->GetPingInMilliseconds()),
            0);
    }
    OutSnapshot.Players.Sort([](
        const FRedFactionMultiplayerHUDPlayerRow& Left,
        const FRedFactionMultiplayerHUDPlayerRow& Right)
    {
        return Left.Score != Right.Score
            ? Left.Score > Right.Score
            : Left.PlayerName.Compare(Right.PlayerName, ESearchCase::IgnoreCase) < 0;
    });
    if (OutSnapshot.Players.Num() > 32)
    {
        OutSnapshot.Players.SetNum(32, EAllowShrinking::No);
    }
}

int32 ARedFactionMultiplayerGameState::GetReadyPlayerCount() const
{
    int32 ReadyPlayerCount = 0;
    for (const APlayerState* PlayerState : PlayerArray)
    {
        if (const ARedFactionMultiplayerPlayerState* RedFactionPlayerState =
                Cast<ARedFactionMultiplayerPlayerState>(PlayerState))
        {
            ReadyPlayerCount += RedFactionPlayerState->IsReadyForSession(SessionSnapshot)
                ? 1
                : 0;
        }
    }
    return ReadyPlayerCount;
}

void ARedFactionMultiplayerGameState::OnRep_SessionSnapshot()
{
    // Player controllers retry their acknowledgement only after both this
    // snapshot and the matching imported actor report local reconstruction.
}

void ARedFactionMultiplayerGameState::ResetAllPlayerReadiness()
{
    for (APlayerState* PlayerState : PlayerArray)
    {
        if (ARedFactionMultiplayerPlayerState* RedFactionPlayerState =
                Cast<ARedFactionMultiplayerPlayerState>(PlayerState))
        {
            RedFactionPlayerState->ResetLevelReadiness(SessionSnapshot);
        }
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMultiplayerHUDContractTest,
    "UnrealRed.HUD.MultiplayerContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMultiplayerHUDContractTest::RunTest(const FString& Parameters)
{
    FRedFactionMultiplayerHUDPresentation Presentation;
    TestFalse(TEXT("A disabled multiplayer presentation stays out of the compositor"), Presentation.IsActive());
    Presentation.Mode = ERedFactionMultiplayerHUDMode::CaptureTheFlag;
    Presentation.bMatchTimerActive = true;
    Presentation.MatchEndServerWorldTimeSeconds = 3723.9;
    TestTrue(TEXT("CTF is both active and team-scored"), Presentation.IsActive() && Presentation.IsTeamMode());
    TestEqual(TEXT("RF truncates the synchronized match clock"), Presentation.ResolveRemainingSeconds(62.2), 3661);
    TestEqual(
        TEXT("RF time-left formatting retains hours, minutes, and seconds"),
        FRedFactionMultiplayerHUDPresentation::FormatTimeLeft(3661),
        FString(TEXT("Time Left: 01:01:01")));

    Presentation.RedFlagState = ERedFactionCTFFlagState::AtBase;
    Presentation.BlueFlagState = ERedFactionCTFFlagState::Missing;
    TestEqual(TEXT("At-base flag state uses the retail label"), Presentation.ResolveFlagStatus(true), FString(TEXT("at base")));
    TestEqual(TEXT("Missing flag state uses the retail label"), Presentation.ResolveFlagStatus(false), FString(TEXT("missing")));
    Presentation.RedFlagState = ERedFactionCTFFlagState::Carried;
    Presentation.RedFlagCarrierName = TEXT("APlayerNameLongerThanFifteen");
    TestEqual(TEXT("Long carrier labels use RF's seven-character ellipsis form"), Presentation.ResolveFlagStatus(true), FString(TEXT("APlayer...")));

    FRedFactionMultiplayerHUDNotificationRow Notification;
    Notification.SuffixText = TEXT("joined");
    Presentation.NotificationRows.Add(Notification);
    Presentation.NotificationHoldEndServerWorldTimeSeconds = 10.0;
    TestEqual(TEXT("Notifications remain opaque through RF's shared hold"), Presentation.ResolveNotificationAlpha(9.0), 1.0f);
    TestEqual(TEXT("Notifications are halfway through RF's 750 ms fade"), Presentation.ResolveNotificationAlpha(10.375), 0.5f);
    TestEqual(TEXT("Notifications disappear when the shared fade ends"), Presentation.ResolveNotificationAlpha(10.75), 0.0f);

    FRedFactionMissionCountdownPresentation MissionCountdown;
    MissionCountdown.EndServerWorldTimeSeconds = 100.0;
    TestEqual(
        TEXT("The mission countdown retains RF's fractional seconds"),
        MissionCountdown.ResolveRemainingSeconds(45.5),
        54.5f);
    TestEqual(
        TEXT("The mission countdown clamps at zero after its end time"),
        MissionCountdown.ResolveRemainingSeconds(101.0),
        0.0f);

    ARedFactionMultiplayerPlayerState* PlayerState =
        NewObject<ARedFactionMultiplayerPlayerState>(GetTransientPackage(), NAME_None, RF_Transient);
    TestNotNull(TEXT("A multiplayer HUD PlayerState fixture can be constructed"), PlayerState);
    if (!PlayerState)
    {
        return false;
    }
    TestTrue(TEXT("Authority owns the scoreboard value"), PlayerState->SetRedFactionScore(17));
    TestEqual(TEXT("The scoreboard exposes integer RF score"), PlayerState->GetRedFactionScore(), 17);
    TestTrue(TEXT("Authority owns the CTF capture statistic"), PlayerState->SetRetailCaptureCount(3));
    TestEqual(TEXT("The CTF scoreboard exposes Caps"), PlayerState->GetRetailCaptureCount(), 3);
    const ERedFactionMultiplayerPowerupFlags Powerups =
        ERedFactionMultiplayerPowerupFlags::DamageAmplifier |
        ERedFactionMultiplayerPowerupFlags::NanoTech;
    TestTrue(TEXT("Authority owns the retail power-up flags"), PlayerState->SetRetailPowerupFlags(Powerups));
    return TestEqual(TEXT("Power-up flags survive as one replicated mask"), PlayerState->GetRetailPowerupFlags(), Powerups);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMultiplayerSessionIdentityTest,
    "UnrealRed.Network.Multiplayer.SessionIdentity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMultiplayerSessionIdentityTest::RunTest(const FString& Parameters)
{
    FRedFactionMultiplayerLevelIdentity Identity;
    Identity.LogicalLevelFileName = TEXT("data/levels/DM01");
    Identity.Generation = 7;
    Identity.ContentByteCount = 4096;
    Identity.ContentHash = 0x12345678;
    Identity.bMultiplayerLevel = true;
    TestTrue(TEXT("A content-stamped level identity is valid"), Identity.IsValid());

    FRedFactionMultiplayerLevelIdentity Equivalent = Identity;
    Equivalent.LogicalLevelFileName = TEXT("dm01.RFL");
    TestTrue(TEXT("Logical path spelling does not split the same RFL identity"), Identity.IsExactMatch(Equivalent));
    Equivalent.ContentHash++;
    TestFalse(TEXT("Different RFL bytes cannot share a session identity"), Identity.IsExactMatch(Equivalent));

    FRedFactionMultiplayerSessionSnapshot Snapshot;
    Snapshot.ImportedLevelActor =
        GetMutableDefault<ARedFactionImportedLevelActor>();
    Snapshot.LevelIdentity = Identity;
    Snapshot.SessionRevision = 3;

    FRedFactionPlayerLevelReadiness Readiness;
    Readiness.LevelIdentity = Identity;
    Readiness.SessionRevision = 3;
    Readiness.bReady = true;
    TestTrue(TEXT("An exact acknowledged revision admits the player"), Readiness.IsReadyFor(Snapshot));
    Readiness.SessionRevision = 2;
    TestFalse(TEXT("An acknowledgement from an old session revision is stale"), Readiness.IsReadyFor(Snapshot));
    Readiness.SessionRevision = 3;
    Readiness.LevelIdentity.Generation = 6;
    return TestFalse(TEXT("An acknowledgement from an old level generation is stale"), Readiness.IsReadyFor(Snapshot));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRespawnPlayerStateMutationTest,
    "UnrealRed.Respawn.PlayerStateMutation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRespawnPlayerStateMutationTest::RunTest(
    const FString& Parameters)
{
    ARedFactionMultiplayerPlayerState* PlayerState =
        NewObject<ARedFactionMultiplayerPlayerState>(
            GetTransientPackage(),
            NAME_None,
            RF_Transient);
    if (!TestNotNull(
            TEXT("A transient multiplayer PlayerState fixture can be constructed"),
            PlayerState))
    {
        return false;
    }

    TestTrue(
        TEXT("Authority assigns the independently owned red team"),
        PlayerState->SetRedFactionTeam(0));
    TestTrue(
        TEXT("Authority commits the packet-14-equivalent selected character"),
        PlayerState->SetSelectedMultiplayerCharacter(3));
    TestEqual(
        TEXT("Selected-character mutation never changes team"),
        PlayerState->GetRedFactionTeam(),
        0);
    TestEqual(
        TEXT("The selected character is durable PlayerState data"),
        PlayerState->GetSelectedMultiplayerCharacter(),
        3);
    TestTrue(
        TEXT("Packet-14-equivalent storage preserves an oversized signed request"),
        PlayerState->SetSelectedMultiplayerCharacter(2048));
    TestEqual(
        TEXT("Fresh-body creation, not PlayerState storage, owns table canonicalization"),
        PlayerState->GetSelectedMultiplayerCharacter(),
        2048);
    TestTrue(
        TEXT("Packet-14-equivalent storage also preserves a negative signed request"),
        PlayerState->SetSelectedMultiplayerCharacter(INDEX_NONE));
    TestEqual(
        TEXT("The signed request remains available to the fresh-body fallback"),
        PlayerState->GetSelectedMultiplayerCharacter(),
        INDEX_NONE);
    return TestEqual(
        TEXT("Selected-character requests never mutate team"),
        PlayerState->GetRedFactionTeam(),
        0);
}
#endif
