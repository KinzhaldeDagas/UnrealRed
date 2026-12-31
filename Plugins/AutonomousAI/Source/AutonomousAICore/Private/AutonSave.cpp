#include "AutonWorld.h"
#include "AutonTags.h"
#include "Async/Async.h"
#include "Misc/Compression.h"
#include "Misc/Crc.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/NameAsStringIndexProxyArchive.h"

namespace
{
	constexpr uint32 SaveMagic = 0x4E545541; // "AUTN"
	constexpr int32 SaveVersion = 2; // 2: indexed names, compressed.
	// Magic, version, checksum of the compressed data, size before compression.
	constexpr int32 HeaderSize = 16;

	bool WriteData(const FAutonWorldData& Data, TArray<uint8>& Raw)
	{
		FMemoryWriter Memory(Raw, true);
		// Field and tag names repeat for every agent, so each is spelled out only once.
		FNameAsStringIndexProxyArchive Archive(Memory);
		// Tagged properties: later versions may add or remove fields.
		FAutonWorldData::StaticStruct()->SerializeItem(Archive, const_cast<FAutonWorldData*>(&Data), nullptr);
		return !Archive.IsError() && !Memory.IsError();
	}

	bool Pack(const FAutonWorldData& Data, TArray<uint8>& OutBytes)
	{
		TArray<uint8> Raw;
		OutBytes.Reset();
		if (!WriteData(Data, Raw)) { return false; }
		int32 Size = FCompression::CompressMemoryBound(NAME_Oodle, Raw.Num(), COMPRESS_BiasSpeed);
		OutBytes.SetNumUninitialized(HeaderSize + Size);
		if (!FCompression::CompressMemory(NAME_Oodle, OutBytes.GetData() + HeaderSize, Size, Raw.GetData(), Raw.Num(), COMPRESS_BiasSpeed)) { OutBytes.Reset(); return false; }
		OutBytes.SetNum(HeaderSize + Size);
		const uint32 Header[4] = { SaveMagic, static_cast<uint32>(SaveVersion), FCrc::MemCrc32(OutBytes.GetData() + HeaderSize, Size), static_cast<uint32>(Raw.Num()) };
		FMemory::Memcpy(OutBytes.GetData(), Header, HeaderSize);
		return true;
	}
}

bool FAutonWorld::Save(TArray<uint8>& OutBytes) const { return Pack(Data, OutBytes); }

TFuture<TArray<uint8>> FAutonWorld::SaveAsync() const
{
	return Async(EAsyncExecution::ThreadPool, [Snapshot = Data]
	{
		TArray<uint8> Bytes;
		Pack(Snapshot, Bytes);
		return Bytes;
	});
}

bool FAutonWorld::Load(TConstArrayView<uint8> Bytes, FString& OutError)
{
	if (Bytes.Num() < HeaderSize) { OutError = TEXT("The save is truncated."); return false; }
	uint32 Header[4];
	FMemory::Memcpy(Header, Bytes.GetData(), HeaderSize);
	if (Header[0] != SaveMagic) { OutError = TEXT("This is not an AutonomousAI save."); return false; }
	if (static_cast<int32>(Header[1]) != SaveVersion) { OutError = FString::Printf(TEXT("Save version %d is not supported."), static_cast<int32>(Header[1])); return false; }
	const TConstArrayView<uint8> Packed = Bytes.RightChop(HeaderSize);
	if (Header[3] > static_cast<uint32>(MAX_int32) || FCrc::MemCrc32(Packed.GetData(), Packed.Num()) != Header[2]) { OutError = TEXT("The save is damaged."); return false; }
	TArray<uint8> Raw;
	Raw.SetNumUninitialized(static_cast<int32>(Header[3]));
	if (!FCompression::UncompressMemory(NAME_Oodle, Raw.GetData(), Raw.Num(), Packed.GetData(), Packed.Num())) { OutError = TEXT("The save is damaged."); return false; }

	FAutonWorldData Loaded;
	FMemoryReader Memory(Raw, true);
	FNameAsStringIndexProxyArchive Archive(Memory);
	FAutonWorldData::StaticStruct()->SerializeItem(Archive, &Loaded, nullptr);
	if (Archive.IsError() || Memory.IsError() || Loaded.Agents.Num() != Loaded.Minds.Num() || !FMath::IsFinite(Loaded.Now)) { OutError = TEXT("The save could not be read."); return false; }
	for (int32 Index = 0; Index < Loaded.Agents.Num(); ++Index)
	{
		FAutonHot& Hot = Loaded.Agents[Index].Hot;
		FAutonMind& Mind = Loaded.Minds[Index];
		Hot.Body.Sanitize();
		if (Hot.Location.ContainsNaN() || Hot.Destination.ContainsNaN()) { OutError = TEXT("The save contains an invalid position."); return false; }
		// Actors are not part of the save. Travel continues in the abstract.
		Hot.bEmbodied = false;
		// The domain may have changed since; drop plans it no longer understands.
		for (const FGameplayTag Action : Mind.Plan)
		{
			if (Domain->FindAction(Action) != INDEX_NONE) { continue; }
			Mind.Plan.Reset();
			Mind.Step = 0;
			Mind.Phase = EAutonPhase::Idle;
			Mind.Goal = FGameplayTag();
			break;
		}
	}
	Data = MoveTemp(Loaded);
	RebuildIndex();
	return true;
}

uint32 FAutonWorld::Checksum() const
{
	TArray<uint8> Bytes;
	return WriteData(Data, Bytes) ? FCrc::MemCrc32(Bytes.GetData(), Bytes.Num()) : 0;
}
