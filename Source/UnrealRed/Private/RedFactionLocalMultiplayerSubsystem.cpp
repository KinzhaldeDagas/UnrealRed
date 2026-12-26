#include "RedFactionLocalMultiplayerSubsystem.h"

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/NetDriver.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "String/LexFromString.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionLocalMultiplayer, Log, All);

namespace
{
    const TCHAR* EntryMap = TEXT("/Engine/Maps/Entry");

    bool ContainsCharacter(const FString& Text, TFunctionRef<bool(TCHAR)> Predicate)
    {
        for (int32 I = 0; I < Text.Len(); ++I)
        {
            if (Predicate(Text[I])) { return true; }
        }
        return false;
    }

    bool ParsePort(const FString& Text, int32& OutPort)
    {
        return !Text.IsEmpty() && Text.Len() <= 5 &&
            !ContainsCharacter(Text,[](const TCHAR C) { return C < '0' || C > '9'; }) &&
            LexTryParseString(OutPort, *Text) && OutPort > 0 && OutPort <= 65535;
    }
}

void URedFactionLocalMultiplayerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Collection.InitializeDependency<URedFactionInstallSubsystem>();
    if (GEngine)
    {
        NetworkFailureHandle = GEngine->OnNetworkFailure().AddUObject(
            this, &ThisClass::HandleNetworkFailure);
        TravelFailureHandle = GEngine->OnTravelFailure().AddUObject(
            this, &ThisClass::HandleTravelFailure);
    }
}

void URedFactionLocalMultiplayerSubsystem::Deinitialize()
{
    ++RequestSerial;
    FTSTicker::GetCoreTicker().RemoveTicker(ReturnToMenuHandle);
    ReturnToMenuHandle.Reset();
    if (GEngine)
    {
        GEngine->OnNetworkFailure().Remove(NetworkFailureHandle);
        GEngine->OnTravelFailure().Remove(TravelFailureHandle);
    }
    Phase = ESessionPhase::Inactive;
    Super::Deinitialize();
}

bool URedFactionLocalMultiplayerSubsystem::IsSupportedPlayerCount(const int32 Count)
{
    // RF create-game selector 0x45DA30 indexes the table at 0x661EF8.
    static constexpr int32 Counts[] = {2,3,4,6,8,10,12,16,24,32};
    for (const int32 Candidate : Counts)
    {
        if (Candidate == Count) { return true; }
    }
    return false;
}

bool URedFactionLocalMultiplayerSubsystem::IsSupportedMatchMode(const ERedFactionMultiplayerHUDMode Mode)
{
    return Mode == ERedFactionMultiplayerHUDMode::Disabled ||
        Mode == ERedFactionMultiplayerHUDMode::Deathmatch ||
        Mode == ERedFactionMultiplayerHUDMode::TeamDeathmatch ||
        Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag;
}

bool URedFactionLocalMultiplayerSubsystem::SetHostBotCount(int32 Count, FString& OutError)
{
    if (Count < 0 || !IsHosting() || IsBusy() || !IsHostInstallSourceCurrent())
    { OutError = TEXT("Only the ready host can set a non-negative bot count."); return false; }
    HostOptions.BotCount = Count;
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::SetHostCaptureLimit(const int32 Captures)
{
    if (!IsHosting()) return false;
    HostOptions.CaptureLimit = FMath::Clamp(Captures, 1, MaximumCaptureLimit);
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::SetHostMatchMode(
    const ERedFactionMultiplayerHUDMode Mode, FString& OutError)
{
    if (!IsHosting() || IsBusy() || !IsHostInstallSourceCurrent() || !IsSupportedMatchMode(Mode))
    {
        OutError = TEXT("Only the ready host can select a match mode.");
        return false;
    }
    HostOptions.MatchMode = Mode;
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::SetHostLevel(const FString& LogicalLevelFileName, FString& OutError)
{
    if (!IsHosting() || IsBusy() || !IsHostInstallSourceCurrent() || LogicalLevelFileName.IsEmpty())
    {
        OutError = TEXT("Only the ready host can change the level.");
        return false;
    }
    HostOptions.LogicalLevelFileName = LogicalLevelFileName.ToLower();
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::LeaveGameForLevel(const FString& LogicalLevelFileName, FString& OutError)
{
    if (!LeaveGame(OutError)) return false;
    PendingSoloLevel = LogicalLevelFileName;
    return true;
}

FString URedFactionLocalMultiplayerSubsystem::ConsumePendingSoloLevel()
{
    return MoveTemp(PendingSoloLevel);
}

TConstArrayView<int32> URedFactionLocalMultiplayerSubsystem::GetSupportedFragLimits()
{
    static constexpr int32 Values[] = {1,5,10,15,20,25,30,35,40,45,50,75,100};
    return Values;
}
TConstArrayView<int32> URedFactionLocalMultiplayerSubsystem::GetSupportedTimeLimitsMinutes()
{
    static constexpr int32 Values[] = {5,10,15,20,30,45,60};
    return Values;
}
bool URedFactionLocalMultiplayerSubsystem::IsSupportedMatchLimits(const int32 Frags, const int32 Minutes)
{
    bool bFrags = false, bMinutes = false;
    for (const int32 Value : GetSupportedFragLimits()) { bFrags |= Value == Frags; }
    for (const int32 Value : GetSupportedTimeLimitsMinutes()) { bMinutes |= Value == Minutes; }
    return bFrags && bMinutes;
}

bool URedFactionLocalMultiplayerSubsystem::NormalizePlayerName(
    const FString& Name, FString& OutName, FString& OutError)
{
    OutName = Name.TrimStartAndEnd();
    if (OutName.IsEmpty() || OutName.Len() > 32 ||
        ContainsCharacter(OutName,[](const TCHAR C)
        {
            return C < 32 || C == 127 || C == '?' || C == '#' || C == '=' ||
                C == ':' || C == '/' || C == '\\';
        }))
    {
        OutError = TEXT("Enter a player name of 1–32 characters without URL separators or control characters.");
        OutName.Reset();
        return false;
    }
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::NormalizeJoinAddress(
    const FString& Address, FString& OutAddress, FString& OutError)
{
    OutAddress.Reset();
    const FString Input = Address.TrimStartAndEnd();
    TArray<FString> HostAndPort;
    Input.ParseIntoArray(HostAndPort, TEXT(":"), false);
    int32 Port = 7755;
    if (HostAndPort.Num() < 1 || HostAndPort.Num() > 2 ||
        (HostAndPort.Num() == 2 && !ParsePort(HostAndPort[1],Port)))
    {
        OutError = TEXT("Enter a LAN IPv4 address with an optional port from 1 to 65535.");
        return false;
    }
    FString Host = HostAndPort[0];
    if (Host.Equals(TEXT("localhost"), ESearchCase::IgnoreCase))
    {
        Host = TEXT("127.0.0.1");
    }
    TArray<FString> OctetText;
    Host.ParseIntoArray(OctetText,TEXT("."),false);
    TArray<int32> Octets;
    for (const FString& Octet : OctetText)
    {
        int32 Value = 0;
        if (Octet.IsEmpty() || Octet.Len() > 3 ||
            ContainsCharacter(Octet,[](const TCHAR C) { return C < '0' || C > '9'; }) ||
            !LexTryParseString(Value,*Octet) || Value < 0 || Value > 255)
        {
            OutError = TEXT("Enter a valid LAN IPv4 address, such as 192.168.1.20:7755.");
            return false;
        }
        Octets.Add(Value);
    }
    if (Octets.Num() != 4 || Octets[0] == 0 || Octets[0] >= 224)
    {
        OutError = TEXT("Enter a unicast LAN IPv4 address, such as 192.168.1.20:7755.");
        return false;
    }
    OutAddress = FString::Printf(TEXT("%d.%d.%d.%d:%d"),
        Octets[0],Octets[1],Octets[2],Octets[3],Port);
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::CanStartRequest(FString& OutError) const
{
    UGameInstance* Instance = GetGameInstance();
    UWorld* World = Instance ? Instance->GetWorld() : nullptr;
    if (!GEngine || !World || !GEngine->GetWorldContextFromWorld(World) ||
        World->GetNetMode() != NM_Standalone || IsSessionActive() || bReturnToMenuRequested)
    {
        OutError = TEXT("Leave the current multiplayer session before hosting or joining another game.");
        return false;
    }
    const URedFactionInstallSubsystem* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!Install || !Install->HasValidInstallRoot())
    {
        OutError = TEXT("Select a valid Red Faction installation before starting multiplayer.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::HostGame(
    const FRedFactionLocalMultiplayerHostOptions& Options, FString& OutError)
{
    if (!CanStartRequest(OutError)) { LastError = OutError; return false; }
    FRedFactionLocalMultiplayerHostOptions Validated = Options;
    Validated.LogicalLevelFileName.TrimStartAndEndInline();
    if (!IsSupportedMatchMode(Validated.MatchMode) || Validated.Port <= 0 || Validated.Port > 65535 ||
        !IsSupportedPlayerCount(Validated.MaxPlayers) ||
        !IsSupportedMatchLimits(Validated.FragLimit,Validated.TimeLimitMinutes) ||
        Validated.BotCount < 0 || Validated.CaptureLimit < 1 || Validated.CaptureLimit > MaximumCaptureLimit ||
        static_cast<uint8>(Validated.BotSkill) > static_cast<uint8>(ERedFactionMultiplayerBotSkill::Hard))
    {
        OutError = TEXT("Select supported player/match limits, a port from 1 to 65535, and a non-negative bot count.");
        LastError = OutError;
        return false;
    }
    if (!NormalizePlayerName(Validated.PlayerName,Validated.PlayerName,OutError))
    {
        LastError = OutError;
        return false;
    }
    if (!Validated.LogicalLevelFileName.EndsWith(TEXT(".rfl"),ESearchCase::IgnoreCase) ||
        ContainsCharacter(Validated.LogicalLevelFileName,[](const TCHAR C)
        { return C < 32 || C == '?' || C == '#' || C == ':' || C == '/' || C == '\\'; }))
    {
        OutError = TEXT("Select a multiplayer RFL from the current installation.");
        LastError = OutError;
        return false;
    }
    URedFactionInstallSubsystem* Install = GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>();
    const uint64 SourceGeneration = Install->SynchronizeVirtualFileSourceGeneration();
    FRedFactionLevelGeometry Geometry;
    if (!URedFactionImportLibrary::LoadVirtualLevel(this,Validated.LogicalLevelFileName,Geometry,OutError))
    {
        LastError = OutError;
        return false;
    }
    if (!Geometry.LevelInfo.bMultiplayerLevel ||
        !Geometry.RespawnPoints.ContainsByPredicate([](const FRedFactionRespawnPoint& Point)
        { return !Point.Position.ContainsNaN() && !Point.Orientation.Rotation.ContainsNaN(); }))
    {
        OutError = TEXT("The selected RFL is not a multiplayer level with a valid authored respawn.");
        LastError = OutError;
        return false;
    }
    if (!Install->IsVirtualFileSourceGenerationCurrent(SourceGeneration))
    {
        OutError = TEXT("The selected installation changed during multiplayer preflight. Try again.");
        LastError = OutError;
        return false;
    }
    HostOptions = MoveTemp(Validated);
    HostOptions.LogicalLevelFileName.ToLowerInline();
    HostInstallSourceGeneration = SourceGeneration;
    bHosting = true;
    bReturnToMenuRequested = false;
    Phase = ESessionPhase::Hosting;
    LastError.Reset();
    StatusText = HostOptions.bOfflinePractice
        ? FString::Printf(TEXT("Starting offline match on %s…"), *HostOptions.LogicalLevelFileName)
        : FString::Printf(TEXT("Hosting %s on port %d…"), *HostOptions.LogicalLevelFileName,HostOptions.Port);
    ++RequestSerial;
    FURL URL(nullptr,EntryMap,TRAVEL_Absolute);
    URL.Port = HostOptions.Port;
    if (!HostOptions.bOfflinePractice) { URL.AddOption(TEXT("listen")); }
    URL.AddOption(TEXT("RFLocalMultiplayer=1"));
    URL.AddOption(*FString::Printf(TEXT("Name=%s"),*HostOptions.PlayerName));
    URL.AddOption(*FString::Printf(TEXT("RFPlayerName=%s"),*HostOptions.PlayerName));
    GEngine->SetClientTravel(GetGameInstance()->GetWorld(),*URL.ToString(),TRAVEL_Absolute);
    UE_LOG(LogRedFactionLocalMultiplayer,Log,TEXT("RF_LAN_HOST_REQUEST level=%s port=%d max_players=%d bots=%d skill=%d"),
        *HostOptions.LogicalLevelFileName,HostOptions.Port,HostOptions.MaxPlayers,
        HostOptions.BotCount,static_cast<int32>(HostOptions.BotSkill));
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::JoinGame(
    const FString& Address, const FString& PlayerName, FString& OutError)
{
    FString NormalizedAddress;
    FString NormalizedName;
    if (!CanStartRequest(OutError) ||
        !NormalizeJoinAddress(Address,NormalizedAddress,OutError) ||
        !NormalizePlayerName(PlayerName,NormalizedName,OutError))
    {
        LastError = OutError;
        return false;
    }
    HostOptions.PlayerName = MoveTemp(NormalizedName);
    bHosting = false;
    bReturnToMenuRequested = false;
    Phase = ESessionPhase::Joining;
    LastError.Reset();
    StatusText = FString::Printf(TEXT("Connecting to %s…"),*NormalizedAddress);
    ++RequestSerial;
    FURL URL(nullptr,*NormalizedAddress,TRAVEL_Absolute);
    URL.AddOption(*FString::Printf(TEXT("Name=%s"),*HostOptions.PlayerName));
    URL.AddOption(*FString::Printf(TEXT("RFPlayerName=%s"),*HostOptions.PlayerName));
    GEngine->SetClientTravel(GetGameInstance()->GetWorld(),*URL.ToString(),TRAVEL_Absolute);
    UE_LOG(LogRedFactionLocalMultiplayer,Log,TEXT("RF_LAN_JOIN_REQUEST address=%s"),*NormalizedAddress);
    OutError.Reset();
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::IsSessionActive() const
{
    return Phase != ESessionPhase::Inactive;
}

bool URedFactionLocalMultiplayerSubsystem::IsHosting() const
{
    return bHosting && IsSessionActive();
}

bool URedFactionLocalMultiplayerSubsystem::IsBusy() const
{
    return Phase == ESessionPhase::Hosting || Phase == ESessionPhase::Joining ||
        Phase == ESessionPhase::Leaving;
}

void URedFactionLocalMultiplayerSubsystem::MarkPlaying()
{
    if (Phase == ESessionPhase::Hosting || Phase == ESessionPhase::Joining)
    {
        Phase = ESessionPhase::Playing;
        StatusText = bHosting && HostOptions.bOfflinePractice
            ? FString::Printf(TEXT("Offline match on %s"), *HostOptions.LogicalLevelFileName)
            : bHosting
            ? FString::Printf(TEXT("Hosting %s on port %d"),*HostOptions.LogicalLevelFileName,HostOptions.Port)
            : TEXT("Connected to LAN game");
        UE_LOG(LogRedFactionLocalMultiplayer,Log,TEXT("RF_LAN_PLAYING hosting=%d"),bHosting ? 1 : 0);
    }
}

bool URedFactionLocalMultiplayerSubsystem::ConsumeReturnToMenuRequest()
{
    const UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
    if (!bReturnToMenuRequested || Phase != ESessionPhase::Inactive || !World ||
        World->GetNetMode() != NM_Standalone || World->URL.HasOption(TEXT("RFLocalMultiplayer=")))
    {
        return false;
    }
    bReturnToMenuRequested = false;
    return true;
}

bool URedFactionLocalMultiplayerSubsystem::IsHostInstallSourceCurrent() const
{
    const URedFactionInstallSubsystem* Install = GetGameInstance()
        ? GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    return IsHosting() && Install &&
        Install->IsVirtualFileSourceGenerationCurrent(HostInstallSourceGeneration);
}

bool URedFactionLocalMultiplayerSubsystem::LeaveGame(FString& OutError)
{
    UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
    if (!World || !GEngine || !GEngine->GetWorldContextFromWorld(World))
    {
        OutError = TEXT("No active game world is available to leave.");
        return false;
    }
    if (!IsSessionActive() && World->GetNetMode() == NM_Standalone)
    {
        OutError = TEXT("There is no multiplayer session to leave.");
        return false;
    }
    LastError.Reset();
    QueueReturnToMenu(FString());
    OutError.Reset();
    return true;
}

void URedFactionLocalMultiplayerSubsystem::QueueReturnToMenu(const FString& Error)
{
    ++RequestSerial;
    const uint64 Serial = RequestSerial;
    FTSTicker::GetCoreTicker().RemoveTicker(ReturnToMenuHandle);
    Phase = ESessionPhase::Leaving;
    bHosting = false;
    bReturnToMenuRequested = true;
    LastError = Error;
    StatusText = Error.IsEmpty() ? TEXT("Leaving multiplayer…") : Error;
    ReturnToMenuHandle = FTSTicker::GetCoreTicker().AddTicker(
        FTickerDelegate::CreateWeakLambda(this,[this,Serial](float)
        {
            if (RequestSerial != Serial) { return false; }
            ReturnToMenuHandle.Reset();
            UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
            if (World && GEngine && GEngine->GetWorldContextFromWorld(World))
            {
                // Absolute local travel cancels pending joins and tears down
                // the listen/client net driver with the departing world.
                GEngine->CancelPending(World);
                GEngine->SetClientTravel(World,EntryMap,TRAVEL_Absolute);
            }
            Phase = ESessionPhase::Inactive;
            HostInstallSourceGeneration = 0;
            StatusText = LastError.IsEmpty() ? TEXT("Multiplayer session closed") : LastError;
            UE_LOG(LogRedFactionLocalMultiplayer,Log,TEXT("RF_LAN_RETURN_MENU error=%s"),*LastError);
            return false;
        }));
}

void URedFactionLocalMultiplayerSubsystem::ReportFailure(const FString& Error)
{
    if (IsSessionActive() && Phase != ESessionPhase::Leaving)
    {
        QueueReturnToMenu(Error.IsEmpty() ? TEXT("The multiplayer session failed.") : Error);
    }
}

bool URedFactionLocalMultiplayerSubsystem::IsFailureForThisInstance(
    UWorld* World, const UNetDriver* Driver) const
{
    if (!IsSessionActive() || Phase == ESessionPhase::Leaving) { return false; }
    UGameInstance* Instance = GetGameInstance();
    if (!Instance || !GEngine) { return false; }
    if (World && World != Instance->GetWorld()) { return false; }
    if (!Driver) { return World && World == Instance->GetWorld(); }
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (Context.OwningGameInstance == Instance &&
            ((World && World->GetNetDriver() == Driver) ||
                (Context.PendingNetGame && Context.PendingNetGame->NetDriver == Driver)))
        {
            return true;
        }
    }
    return false;
}

void URedFactionLocalMultiplayerSubsystem::HandleNetworkFailure(
    UWorld* World, UNetDriver* Driver, const ENetworkFailure::Type FailureType, const FString& Error)
{
    if (IsFailureForThisInstance(World,Driver))
    {
        ReportFailure(Error.IsEmpty() ? FString(ENetworkFailure::ToString(FailureType)) : Error);
    }
}

void URedFactionLocalMultiplayerSubsystem::HandleTravelFailure(
    UWorld* World, const ETravelFailure::Type FailureType, const FString& Error)
{
    if (IsFailureForThisInstance(World,nullptr))
    {
        ReportFailure(Error.IsEmpty() ? FString(ETravelFailure::ToString(FailureType)) : Error);
    }
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerRequestValidationTest,
    "UnrealRed.Network.LocalMultiplayer.RequestValidation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionLocalMultiplayerRequestValidationTest::RunTest(const FString& Parameters)
{
    FString Result;
    FString Error;
    TestTrue(TEXT("A direct LAN address receives the chosen default port"),
        URedFactionLocalMultiplayerSubsystem::NormalizeJoinAddress(TEXT("192.168.1.20"),Result,Error));
    TestEqual(TEXT("The LAN default is explicit in the request"),Result,TEXT("192.168.1.20:7755"));
    TestTrue(TEXT("An explicit port survives normalization"),
        URedFactionLocalMultiplayerSubsystem::NormalizeJoinAddress(TEXT("127.0.0.1:17755"),Result,Error));
    TestEqual(TEXT("The explicit port is not replaced"),Result,TEXT("127.0.0.1:17755"));
    for (const TCHAR* Invalid : {TEXT(""),TEXT("127.0.0.1:0"),TEXT("127.0.0.1:65536"),
            TEXT("127.0.0.1?listen"),TEXT("127.0.0.1/Engine/Maps/Entry"),TEXT("255.255.255.255"),
            TEXT("1.2.3.999"),TEXT("1.2.3.4:"),TEXT("1.2.3.4:-1"),TEXT("1.2.3.4:5:6")})
    {
        TestFalse(TEXT("Invalid addresses and injected travel options are rejected before travel"),
            URedFactionLocalMultiplayerSubsystem::NormalizeJoinAddress(Invalid,Result,Error));
    }
    TestTrue(TEXT("A trimmed player name remains available"),
        URedFactionLocalMultiplayerSubsystem::NormalizePlayerName(TEXT(" Player One "),Result,Error));
    TestEqual(TEXT("Only surrounding whitespace is removed"),Result,TEXT("Player One"));
    TestFalse(TEXT("A player name cannot inject travel options"),
        URedFactionLocalMultiplayerSubsystem::NormalizePlayerName(TEXT("Player?listen"),Result,Error));
    for (const int32 Count : {2,3,4,6,8,10,12,16,24,32})
    {
        TestTrue(TEXT("Every decoded RF player count remains selectable"),
            URedFactionLocalMultiplayerSubsystem::IsSupportedPlayerCount(Count));
    }
    for (const int32 Count : {0,1,5,7,9,11,15,33})
    {
        TestFalse(TEXT("Counts absent from the native selector are rejected"),
            URedFactionLocalMultiplayerSubsystem::IsSupportedPlayerCount(Count));
    }
    FURL Host(nullptr,TEXT("/Engine/Maps/Entry?listen?RFLocalMultiplayer=1"),TRAVEL_Absolute);
    Host.Port = 17755;
    const FURL RoundTrip(nullptr,*Host.ToString(),TRAVEL_Absolute);
    TestTrue(TEXT("The serialized host URL remains a local map"),RoundTrip.Valid && RoundTrip.IsLocalInternal());
    TestEqual(TEXT("The host URL preserves the Entry map"),RoundTrip.Map,FString(EntryMap));
    TestEqual(TEXT("The host URL preserves the custom listen port"),RoundTrip.Port,17755);
    TestTrue(TEXT("The host URL preserves explicit LAN ownership and listen options"),
        RoundTrip.HasOption(TEXT("listen")) &&
        FString(RoundTrip.GetOption(TEXT("RFLocalMultiplayer="),TEXT(""))) == TEXT("1"));
    return !HasAnyErrors();
}
#endif
