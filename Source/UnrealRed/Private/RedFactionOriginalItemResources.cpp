#include "RedFactionOriginalItemResources.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/SecureHash.h"
#include "RedFactionInstallSubsystem.h"
#include <atomic>
#include <type_traits>

namespace RedFactionOriginalItemPrivate
{
std::atomic<uint64> NextProviderIdentity{1};

uint64 AllocateProviderIdentity()
{
    uint64 Value = 0;
    while (Value == 0) Value = NextProviderIdentity.fetch_add(1, std::memory_order_relaxed);
    return Value;
}

void Advance(uint64& Value)
{
    if (++Value == 0) ++Value;
}

bool ValidBinding(const FRedFactionOriginalItemWeaponBinding& Binding)
{
    return Binding.SourceIdentity.IsValid() && !Binding.RegistryFingerprint.IsEmpty()
        && Binding.WeaponNames.size() <= 64;
}

URedFactionInstallSubsystem* InstallFor(UObject* Context)
{
    UWorld* World = IsValid(Context) ? Context->GetWorld() : nullptr;
    UGameInstance* Instance = IsValid(World) ? World->GetGameInstance() : nullptr;
    return IsValid(Instance) ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
}

bool SourceCurrent(UObject* Context, const FRedFactionVirtualFileSourceIdentity& Expected,
    const bool bSynchronize = true)
{
    const TWeakObjectPtr<UObject> HeldContext(Context);
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install(InstallFor(Context));
    if (!HeldContext.IsValid() || !Install.IsValid() || !Install->HasValidInstallRoot()) return false;
    FRedFactionVirtualFileSourceIdentity Current;
    Current.InstallRoot = Install->GetResolvedInstallRoot();
    Current.Generation = bSynchronize ? Install->SynchronizeVirtualFileSourceGeneration()
        : Install->GetVirtualFileSourceGeneration();
    Current.SubsystemIdentity = reinterpret_cast<UPTRINT>(Install.Get());
    if (!HeldContext.IsValid() || !Install.IsValid() || InstallFor(HeldContext.Get()) != Install.Get()
        || !Current.InstallRoot.Equals(Install->GetResolvedInstallRoot(), ESearchCase::CaseSensitive)) return false;
    return Expected.Matches(Current);
}

class FContextBackend final : public IRedFactionOriginalItemResourceBackend
{
public:
    explicit FContextBackend(UObject* Context) : HeldContext(Context) {}
    bool IsSourceCurrent(const FRedFactionOriginalItemWeaponBinding& Binding) override
    {
        return SourceCurrent(HeldContext.Get(), Binding.SourceIdentity);
    }
    bool ReadItemsBytes(const FRedFactionOriginalItemWeaponBinding& Binding,
        std::vector<uint8_t>& OutBytes, FString& OutError) override
    {
        OutBytes.clear();
        if (!IsSourceCurrent(Binding))
        {
            OutError = TEXT("The native item source changed before reading items.tbl.");
            return false;
        }
        const TWeakObjectPtr<URedFactionInstallSubsystem> Install(InstallFor(HeldContext.Get()));
        TArray<uint8> Bytes;
        if (!Install.IsValid() || !Install->ReadVirtualFileBytesCached(TEXT("items.tbl"), true, Bytes, OutError))
            return false;
        if (!IsSourceCurrent(Binding))
        {
            OutError = TEXT("The native item source changed while reading items.tbl.");
            return false;
        }
        if (Bytes.Num() > 0) OutBytes.assign(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
        OutError.Reset();
        return true;
    }

private:
    TWeakObjectPtr<UObject> HeldContext;
};

FRedFactionOriginalItemResourceCache SharedCache;
}

FRedFactionOriginalItemResourceCache::FRedFactionOriginalItemResourceCache()
    : ProviderIdentity(RedFactionOriginalItemPrivate::AllocateProviderIdentity())
{
}

bool DoesRedFactionOriginalItemSnapshotMatchBinding(
    const FRedFactionOriginalItemSnapshot& Snapshot,
    const FRedFactionOriginalItemWeaponBinding& Binding)
{
    const auto Held = Snapshot;
    return Held.IsValid() && Held->ProviderIdentity != 0 && Held->PublicationToken != 0
        && Held->Binding.SourceIdentity.Matches(Binding.SourceIdentity)
        && Held->Binding.RegistryFingerprint.Equals(Binding.RegistryFingerprint, ESearchCase::CaseSensitive)
        && Held->Binding.WeaponNames == Binding.WeaponNames;
}

bool FRedFactionOriginalItemResourceCache::CapturePrepared(
    const FRedFactionOriginalItemWeaponBinding& Binding,
    FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError) const
{
    const FRedFactionOriginalItemWeaponBinding RequestBinding = Binding;
    OutSnapshot.Reset();
    if (!DoesRedFactionOriginalItemSnapshotMatchBinding(Published, RequestBinding))
    {
        OutError = TEXT("No immutable native item snapshot matches the admitted weapon source.");
        return false;
    }
    OutSnapshot = Published;
    OutError.Reset();
    return true;
}

bool FRedFactionOriginalItemResourceCache::Prepare(
    const FRedFactionOriginalItemWeaponBinding& Binding,
    IRedFactionOriginalItemResourceBackend& Backend,
    FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError)
{
    using namespace RedFactionOriginalItemPrivate;
    const FRedFactionOriginalItemWeaponBinding RequestBinding = Binding;
    OutSnapshot.Reset();
    Advance(MutationEpoch);
    const uint64 RequestEpoch = MutationEpoch;
    const auto Current = [&]()
    {
        const bool bSourceCurrent = Backend.IsSourceCurrent(RequestBinding);
        return bSourceCurrent && MutationEpoch == RequestEpoch;
    };
    const auto Changed = [&]()
    {
        OutError = TEXT("The native item source or provider request changed during preparation.");
        return false;
    };
    if (!ValidBinding(RequestBinding))
    {
        OutError = TEXT("Native items require an admitted raw weapon-registry binding.");
        return false;
    }
    if (!Current()) return Changed();
    if (DoesRedFactionOriginalItemSnapshotMatchBinding(Published, RequestBinding))
    {
        OutSnapshot = Published;
        OutError.Reset();
        return true;
    }
    std::vector<uint8_t> Bytes;
    const bool bRead = Backend.ReadItemsBytes(RequestBinding, Bytes, OutError);
    if (!Current()) return Changed();
    if (!bRead)
    {
        if (OutError.IsEmpty()) OutError = TEXT("Native items.tbl bytes are unavailable.");
        return false;
    }
    const auto Parsed = RedFactionNativeItems::Parse(Bytes, RequestBinding.WeaponNames);
    if (Parsed.Status != RedFactionNativeItems::EStatus::Ready)
    {
        OutError = RedFactionNativeItemBytesToString(Parsed.Error);
        return false;
    }
    TSharedPtr<FRedFactionOriginalItemResourceSnapshot, ESPMode::ThreadSafe> Candidate =
        MakeShared<FRedFactionOriginalItemResourceSnapshot, ESPMode::ThreadSafe>();
    Candidate->Binding = RequestBinding;
    Candidate->RawItemsBytes = std::move(Bytes);
    Candidate->Rows = Parsed.Rows;
    uint8 Digest[FSHA1::DigestSize];
    FSHA1::HashBuffer(Candidate->RawItemsBytes.data(), Candidate->RawItemsBytes.size(), Digest);
    Candidate->ItemsDigest = BytesToHex(Digest, FSHA1::DigestSize);
    Candidate->ProviderIdentity = ProviderIdentity;
    if (!Current()) return Changed();
    Advance(PublicationSerial);
    Candidate->PublicationToken = PublicationSerial;
    Published = Candidate;
    OutSnapshot = Published;
    OutError.Reset();
    return true;
}

void FRedFactionOriginalItemResourceCache::Reset()
{
    RedFactionOriginalItemPrivate::Advance(MutationEpoch);
    Published.Reset();
}

bool IsRedFactionOriginalItemSnapshotCurrent(UObject* WorldContextObject,
    const FRedFactionOriginalItemSnapshot& Snapshot)
{
    const auto Held = Snapshot;
    return Held.IsValid() && Held->ProviderIdentity != 0 && Held->PublicationToken != 0
        && RedFactionOriginalItemPrivate::SourceCurrent(WorldContextObject, Held->Binding.SourceIdentity, false);
}

bool CaptureRedFactionOriginalItemResources(UObject* WorldContextObject,
    const FRedFactionOriginalItemWeaponBinding& Binding,
    FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError)
{
    RedFactionOriginalItemPrivate::FContextBackend Backend(WorldContextObject);
    return RedFactionOriginalItemPrivate::SharedCache.Prepare(Binding, Backend, OutSnapshot, OutError);
}

bool CaptureRedFactionOriginalItemResources(UObject* WorldContextObject,
    FRedFactionOriginalItemSnapshot& OutSnapshot, FString& OutError)
{
    OutSnapshot.Reset();
    FRedFactionOriginalItemWeaponBinding Binding;
    if (!CaptureRedFactionOriginalItemWeaponBinding(WorldContextObject, Binding, OutError)) return false;
    return CaptureRedFactionOriginalItemResources(WorldContextObject, Binding, OutSnapshot, OutError);
}

FString RedFactionNativeItemBytesToString(const std::string& Bytes)
{
    FString Out;
    Out.Reserve(static_cast<int32>(Bytes.size()));
    for (const unsigned char Byte : Bytes) Out.AppendChar(static_cast<TCHAR>(Byte));
    return Out;
}

bool RedFactionNativeItemStringToBytes(const FString& Text, std::string& OutBytes)
{
    std::string Candidate;
    Candidate.reserve(static_cast<size_t>(Text.Len()));
    for (int32 Index = 0; Index < Text.Len(); ++Index)
    {
        const uint32 Byte = static_cast<uint32>(static_cast<std::make_unsigned_t<TCHAR>>(Text[Index]));
        if (Byte > 255u) return false;
        Candidate.push_back(static_cast<char>(Byte));
    }
    OutBytes = std::move(Candidate);
    return true;
}
