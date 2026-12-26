#include "RedFactionMenuLevels.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

bool RedFactionMenuLevels::IsCampaignLevel(const FString& File, const FString& Archive)
{
    // levels1.vpp to levels3.vpp hold the campaign, levelsm.vpp the matches.
    const FString Pack = FPaths::GetBaseFilename(Archive).ToLower();
    if (Pack.Len() == 7 && Pack.StartsWith(TEXT("levels")) && FChar::IsDigit(Pack[6])) return true;
    const FString Name = FPaths::GetBaseFilename(File).ToLower();
    return Name == TEXT("glass_house") || Name.StartsWith(TEXT("train")) ||
        (Name.Len() >= 4 && Name[0] == 'l' && FChar::IsDigit(Name[1]) && Name.Contains(TEXT("s")) &&
            FChar::IsDigit(Name[Name.Find(TEXT("s")) + 1 < Name.Len() ? Name.Find(TEXT("s")) + 1 : 0]));
}

bool RedFactionMenuLevels::Suits(const FString& File, const ERedFactionMultiplayerHUDMode Mode)
{
    const FString Name = FPaths::GetBaseFilename(File).ToLower();
    if (Name.StartsWith(TEXT("ctf")) || Name.StartsWith(TEXT("pctf"))) return Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag;
    if (Name.StartsWith(TEXT("dm")) || Name.StartsWith(TEXT("pdm"))) return Mode != ERedFactionMultiplayerHUDMode::CaptureTheFlag;
    return true;
}

FString RedFactionMenuLevels::ReadName(const TConstArrayView<uint8> Header, const TMap<int32, FString>& Strings)
{
    // Six words, then the name with its length in front.
    constexpr int32 NameAt = 28;
    if (Header.Num() < NameAt + 2 || Header[0] != 0x55 || Header[1] != 0xDA || Header[2] != 0xBA || Header[3] != 0xD4) return FString();
    const int32 Length = Header[NameAt] | Header[NameAt + 1] << 8;
    if (Length <= 0 || Length > 64 || Header.Num() < NameAt + 2 + Length) return FString();
    FString Name;
    for (int32 Index = 0; Index < Length; ++Index)
    {
        const uint8 Letter = Header[NameAt + 2 + Index];
        if (Letter < 32) return FString();
        Name.AppendChar(Letter);
    }
    if (Name.StartsWith(TEXT("XSTR(")))
    {
        const FString* Text = Strings.Find(FCString::Atoi(*Name + 5));
        return Text ? *Text : FString();
    }
    return Name;
}

TArray<FRedFactionMenuLevel> RedFactionMenuLevels::Find(UObject* WorldContext, FString& OutError)
{
    TArray<FRedFactionMenuLevel> Levels;
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    const auto* Install = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    TArray<FRedFactionVirtualFileLocation> Files;
    if (!Install || !Install->EnumerateVirtualFiles(Files, OutError)) return Levels;

    TMap<int32, FString> Strings;
    TArray<FRedFactionStringEntry> Entries;
    FString StringsError;
    if (URedFactionImportLibrary::LoadVirtualStringsTable(WorldContext, TEXT("strings.tbl"), Entries, StringsError))
        for (const FRedFactionStringEntry& Entry : Entries) Strings.Add(Entry.Id, Entry.English);

    TSet<FString> Seen;
    for (const FRedFactionVirtualFileLocation& File : Files)
    {
        const FString Name = FPaths::GetCleanFilename(File.LogicalFileName).ToLower();
        if (!Name.EndsWith(TEXT(".rfl")) || Seen.Contains(Name) || IsCampaignLevel(Name, File.SourceArchivePath)) continue;
        Seen.Add(Name);
        FRedFactionMenuLevel& Level = Levels.AddDefaulted_GetRef();
        Level.File = Name;
        // Only the start of the file is needed, not the whole level.
        TArray<uint8> Header;
        Header.SetNumZeroed(static_cast<int32>(FMath::Clamp<int64>(File.Size, 0, 128)));
        const TUniquePtr<IFileHandle> Handle(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*File.SourceArchivePath));
        if (Handle && Handle->Seek(File.Offset) && Handle->Read(Header.GetData(), Header.Num())) Level.Name = ReadName(Header, Strings);
    }
    Levels.Sort([](const FRedFactionMenuLevel& Left, const FRedFactionMenuLevel& Right) { return Left.File < Right.File; });
    OutError.Reset();
    return Levels;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMenuLevelsTest, "UnrealRed.MainMenu.MatchLevels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMenuLevelsTest::RunTest(const FString&)
{
    using namespace RedFactionMenuLevels;
    TestTrue(TEXT("Campaign packs are left out"), IsCampaignLevel(TEXT("anything.rfl"), TEXT("/x/levels2.vpp")));
    TestTrue(TEXT("Loose campaign levels are left out"), IsCampaignLevel(TEXT("l5s1.rfl"), TEXT("/x/l5s1.rfl")));
    TestTrue(TEXT("Training is left out"), IsCampaignLevel(TEXT("train01.rfl"), TEXT("/x")));
    TestFalse(TEXT("Match levels stay"), IsCampaignLevel(TEXT("dm01.rfl"), TEXT("/x/levelsm.vpp")));
    TestFalse(TEXT("The user's own levels stay"), IsCampaignLevel(TEXT("lava_pit.rfl"), TEXT("/x/lava_pit.rfl")));
    using M = ERedFactionMultiplayerHUDMode;
    TestTrue(TEXT("dm levels suit both kill modes"), Suits(TEXT("dm01.rfl"), M::Deathmatch) && Suits(TEXT("dm01.rfl"), M::TeamDeathmatch));
    TestFalse(TEXT("dm levels have no flags"), Suits(TEXT("DM01.rfl"), M::CaptureTheFlag));
    TestTrue(TEXT("ctf levels are for flags only"), Suits(TEXT("ctf01.rfl"), M::CaptureTheFlag) && !Suits(TEXT("ctf01.rfl"), M::Deathmatch));
    TestTrue(TEXT("Other names are offered for all"), Suits(TEXT("lava_pit.rfl"), M::CaptureTheFlag) && Suits(TEXT("lava_pit.rfl"), M::Deathmatch));

    const auto Header = [](const char* Name)
    {
        TArray<uint8> Bytes = {0x55, 0xDA, 0xBA, 0xD4};
        Bytes.SetNumZeroed(28);
        Bytes.Add(static_cast<uint8>(FCStringAnsi::Strlen(Name)));
        Bytes.Add(0);
        Bytes.Append(reinterpret_cast<const uint8*>(Name), FCStringAnsi::Strlen(Name));
        return Bytes;
    };
    const TMap<int32, FString> Strings = {{749, TEXT("The Lobby")}};
    TestEqual(TEXT("A written name is read"), ReadName(Header("Blasted Canyon"), Strings), FString(TEXT("Blasted Canyon")));
    TestEqual(TEXT("A numbered name is looked up"), ReadName(Header("XSTR(749)"), Strings), FString(TEXT("The Lobby")));
    TestTrue(TEXT("An unknown number has no name"), ReadName(Header("XSTR(5)"), Strings).IsEmpty());
    TArray<uint8> Broken = Header("Blasted Canyon");
    Broken.SetNum(34);
    TestTrue(TEXT("A cut file has no name"), ReadName(Broken, Strings).IsEmpty());
    return !HasAnyErrors();
}
#endif
