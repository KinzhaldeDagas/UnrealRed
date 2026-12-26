#include "RedFactionCampaign.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionCampaign, Log, All);

const FString URedFactionCampaignSubsystem::AutoSlot = TEXT("auto");
const FString URedFactionCampaignSubsystem::QuickSlot = TEXT("quicksav");
FString URedFactionCampaignSubsystem::Folder;

namespace
{
    constexpr uint32 SaveFileMark = 0x56535252; // "RRSV"
}

URedFactionCampaignSubsystem* URedFactionCampaignSubsystem::Get(const UObject* WorldContext)
{
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
    return Instance ? Instance->GetSubsystem<URedFactionCampaignSubsystem>() : nullptr;
}

FString URedFactionCampaignSubsystem::KeyOf(const FString& LevelFile)
{
    return FPaths::GetBaseFilename(LevelFile).ToLower();
}

void URedFactionCampaignSubsystem::Begin()
{
    Running = NewObject<URedFactionCampaignSaveGame>(this);
    LastSlot.Reset();
}

void URedFactionCampaignSubsystem::End()
{
    Running = nullptr;
    LastSlot.Reset();
}

FRedFactionLevelMemory* URedFactionCampaignSubsystem::FindLevel(const FString& LevelFile)
{
    return Running ? Running->Levels.Find(KeyOf(LevelFile)) : nullptr;
}

void URedFactionCampaignSubsystem::Remember(FRedFactionLevelMemory&& Memory)
{
    if (!Running) return;
    const FString Key = KeyOf(Memory.LevelFile);
    Running->Levels.Add(Key, MoveTemp(Memory));
}

FString URedFactionCampaignSubsystem::PathOf(const FString& Slot)
{
    const FString Root = Folder.IsEmpty() ? FPaths::ProjectSavedDir() / TEXT("SaveGames/Campaign") : Folder;
    return Root / FPaths::MakeValidFileName(Slot) + TEXT(".sav");
}

bool URedFactionCampaignSubsystem::Save(const FString& Slot, const FString& Name, const FString& Level,
    const FRedFactionPlayerMemory& Player, FString& OutError)
{
    if (!Running) { OutError = TEXT("No campaign is running."); return false; }
    Running->Version = URedFactionCampaignSaveGame::CurrentVersion;
    Running->Name = Name.TrimStartAndEnd();
    Running->SavedAt = FDateTime::Now();
    Running->Level = Level;
    Running->Difficulty = Difficulty;
    Running->Player = Player;
    if (const auto* Globals = GetGameInstance()->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>())
        Running->SharedGoals = Globals->SharedMissionGoals;

    TArray<uint8> Body;
    if (!UGameplayStatics::SaveGameToMemory(Running, Body)) { OutError = TEXT("The game could not be written."); return false; }
    TArray<uint8> File;
    FMemoryWriter Writer(File);
    uint32 Mark = SaveFileMark;
    int32 Version = Running->Version;
    Writer << Mark << Version << Running->Name << Running->SavedAt << Running->PlayedSeconds;
    uint32 Sum = FCrc::MemCrc32(Body.GetData(), Body.Num());
    Writer << Sum << Body;

    // Written beside the old file first: a full disk must not cost the last game.
    const FString Path = PathOf(Slot), Fresh = Path + TEXT(".new");
    if (!FFileHelper::SaveArrayToFile(File, *Fresh) || !IFileManager::Get().Move(*Path, *Fresh, true, true))
    {
        IFileManager::Get().Delete(*Fresh, false, true, true);
        OutError = FString::Printf(TEXT("Error saving game to %s"), *Path);
        return false;
    }
    LastSlot = Slot;
    UE_LOG(LogRedFactionCampaign, Log, TEXT("Saved '%s' in %s (%s, %d levels, %d KB)"),
        *Running->Name, *Slot, *Level, Running->Levels.Num(), File.Num() / 1024);
    return true;
}

bool URedFactionCampaignSubsystem::ReadLine(FArchive& File, FRedFactionSaveLine& OutLine)
{
    uint32 Mark = 0;
    int32 Version = 0;
    File << Mark;
    if (File.IsError() || Mark != SaveFileMark) return false;
    File << Version;
    if (Version != URedFactionCampaignSaveGame::CurrentVersion) return false;
    File << OutLine.Name << OutLine.SavedAt << OutLine.PlayedSeconds;
    return !File.IsError();
}

bool URedFactionCampaignSubsystem::Load(const FString& Slot, FString& OutError)
{
    TArray<uint8> File, Body;
    FRedFactionSaveLine Line;
    uint32 Sum = 0;
    if (!FFileHelper::LoadFileToArray(File, *PathOf(Slot), FILEREAD_Silent)) { OutError = TEXT("This game is no longer there."); return false; }
    FMemoryReader Reader(File);
    if (ReadLine(Reader, Line)) Reader << Sum << Body;
    auto* Loaded = !Reader.IsError() && !Body.IsEmpty() && Sum == FCrc::MemCrc32(Body.GetData(), Body.Num())
        ? Cast<URedFactionCampaignSaveGame>(UGameplayStatics::LoadGameFromMemory(Body)) : nullptr;
    if (!Loaded || Loaded->Level.IsEmpty()) { OutError = TEXT("This saved game cannot be read."); return false; }
    Running = Loaded;
    LastSlot = Slot;
    if (auto* Globals = GetGameInstance()->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>())
        Globals->SharedMissionGoals = Running->SharedGoals;
    return true;
}

bool URedFactionCampaignSubsystem::Delete(const FString& Slot)
{
    if (LastSlot == Slot) LastSlot.Reset();
    return IFileManager::Get().Delete(*PathOf(Slot), false, true, true);
}

TArray<FRedFactionSaveLine> URedFactionCampaignSubsystem::List() const
{
    TArray<FRedFactionSaveLine> Lines;
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(FPaths::GetPath(PathOf(TEXT("x"))) / TEXT("*.sav")), true, false);
    for (const FString& Name : Files)
    {
        FRedFactionSaveLine Line;
        Line.Slot = FPaths::GetBaseFilename(Name);
        const TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*PathOf(Line.Slot), FILEREAD_Silent));
        if (File && ReadLine(*File, Line)) Lines.Add(MoveTemp(Line));
    }
    Lines.Sort([](const auto& A, const auto& B) { return A.SavedAt > B.SavedAt; });
    return Lines;
}

FString URedFactionCampaignSubsystem::MakeFreeSlot() const
{
    for (int32 Number = 1;; ++Number)
    {
        const FString Slot = FString::Printf(TEXT("game%03d"), Number);
        if (!IFileManager::Get().FileExists(*PathOf(Slot))) return Slot;
    }
}

void URedFactionCampaignSubsystem::SetDifficulty(const int32 NewDifficulty)
{
    Difficulty = FMath::Clamp(NewDifficulty, 0, 3);
    FString Error;
    if (auto* Globals = GetGameInstance()->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>())
        Globals->ApplyNativeAIDifficultyConsoleChoice(Difficulty, Error);
}

namespace
{
    // Easy, medium, hard, insane.
    constexpr float DamageToPlayer[] = {0.1f, 0.25f, 0.4f, 0.55f};
    constexpr float DamageAmongOthers[] = {0.5f, 0.6f, 0.8f, 1.0f};
    constexpr float EnemyFireWait[] = {1.8f, 1.5f, 1.2f, 1.0f};
    constexpr float VitalPickup[] = {2.0f, 1.0f, 0.8f, 0.7f};
    constexpr float AmmoPickup[] = {1.5f, 0.9f, 0.8f, 0.6f};

    int32 RunningDifficulty(const UObject* World)
    {
        const auto* Campaign = URedFactionCampaignSubsystem::Get(World);
        return Campaign && Campaign->IsRunning() ? Campaign->GetDifficulty() : INDEX_NONE;
    }
}

float URedFactionCampaignSubsystem::ScaleDamage(const UObject* World, const float Damage, const bool bVictimIsPlayer, const bool bAttackerIsPlayer)
{
    // 0x4BB2BA: a hit on the player first; of the rest only the player's own
    // hits count in full.
    const int32 Level = RunningDifficulty(World);
    if (Level == INDEX_NONE) return Damage;
    return bVictimIsPlayer ? Damage * DamageToPlayer[Level] : bAttackerIsPlayer ? Damage : Damage * DamageAmongOthers[Level];
}

int32 URedFactionCampaignSubsystem::ScaleVitalPickup(const UObject* World, const int32 Count)
{
    const int32 Level = RunningDifficulty(World);
    return Level == INDEX_NONE || Count <= 0 ? Count : FMath::FloorToInt(Count * VitalPickup[Level] + 0.5f);
}

int32 URedFactionCampaignSubsystem::ScaleAmmoPickup(const UObject* World, const FString& WeaponName, const int32 Count)
{
    const int32 Level = RunningDifficulty(World);
    if (Level == INDEX_NONE || Count <= 0) return Count;
    // Fuel and charge are counted in hundreds.
    if (WeaponName.Equals(TEXT("Riot Stick"), ESearchCase::IgnoreCase) || WeaponName.Equals(TEXT("flamethrower"), ESearchCase::IgnoreCase))
        return FMath::FloorToInt(Count / 100.0f * AmmoPickup[Level] + 0.5f) * 100;
    return FMath::FloorToInt(Count * AmmoPickup[Level] + 0.5f);
}

float URedFactionCampaignSubsystem::ScaleEnemyFireWait(const UObject* World, const float Seconds)
{
    const int32 Level = RunningDifficulty(World);
    return Level == INDEX_NONE ? Seconds : Seconds * EnemyFireWait[Level];
}
