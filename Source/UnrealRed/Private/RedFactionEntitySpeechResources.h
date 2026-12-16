#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"
#include "RedFactionVirtualFileSourceIdentity.h"
#include <vector>

namespace RedFactionNativeItems { struct FRow; }

struct FRedFactionGlobalSoundDefinition;

enum class ERedFactionEntitySpeechFileProbe : uint8 { Present, Missing, Unavailable };
enum class ERedFactionEntitySpeechRegistrationOrder : uint8 { GlobalsThenFoley, FoleyThenGlobals };

class IRedFactionEntitySpeechRegistrationBackend
{
public:
    virtual ~IRedFactionEntitySpeechRegistrationBackend() = default;
    virtual bool IsSourceCurrent() const = 0;
    virtual ERedFactionEntitySpeechFileProbe ProbeFile(const FString& FileName, FString& OutError) = 0;
};

struct FRedFactionEntitySpeechDefinition
{
    FString FileName;
    float MinimumDistance = 0.0f;
    float Volume = 1.0f;
    float Rolloff = 1.0f;
};

// Source order and duplicate rows belong to RF's 44-byte Foley registry.
struct FRedFactionEntitySpeechFoley
{
    FString Name;
    int32 DeclaredVariantCount = 1;
    int32 MaterialIndex = 0;
    TArray<int32> RawEvents;
    TArray<int32> LogicalEvents;
};

struct FRedFactionEntitySpeechPersona
{
    FString Name;
    bool bParsed = false;
    // Alert, Under Alert, Cower, Flee, Use Key, Healing Gone, Heal Ignore,
    // Timeout, Humming, Fight Single, Fight Mult, Panic: native +8..+34.
    int32 FoleyIndices[12] = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
};

struct FRedFactionEntitySpeechResourcePayload
{
    // Raw tuples preserve authored values. Registered Events use filename-only
    // identity and first-registration parameters through 567F80/5C0220.
    TArray<FRedFactionEntitySpeechDefinition> RawEvents;
    // These registered indices are host logical tokens, never raw RF sound IDs.
    TArray<FRedFactionEntitySpeechDefinition> Events;
    TArray<FRedFactionEntitySpeechFoley> Foley;
    FRedFactionEntitySpeechPersona Personas[16];
    int32 PersonaCount = 0;
    TArray<int32> GlobalSoundRawEvents;
    TArray<int32> GlobalSoundLogicalEvents;
    bool bRegistered = false;
    // Item inputs are a replaceable raw tail. Registered Events remain one
    // append-only filename pool; replacing a table does not unregister sound.
    FString ItemsDigest;
    TArray<int32> ItemSoundRawEvents;
    TArray<int32> ItemSoundLogicalEvents;
    int32 ItemSoundRawSegmentStart = INDEX_NONE;
    int32 ItemSoundRawSegmentCount = 0;
    bool bItemSoundsRegistered = false;

    int32 FindFoley(const FString& Name) const;
    int32 FindPersona(const FString& Name) const;
    const FRedFactionEntitySpeechDefinition* GetEvent(int32 LogicalEvent) const;
    // Invalid native persona/Foley indices complete with -1, independently
    // of provider availability. Callers own the RNG draw for counts >1.
    int32 GetPersonaFoley(int32 PersonaIndex, bool bPanic) const;
    int32 GetFoleyVariantCount(int32 FoleyIndex) const;
    int32 SelectFoleyEvent(int32 FoleyIndex, uint32 RandomValue) const;
};

struct FRedFactionEntitySpeechResourceSnapshot
{
    FRedFactionVirtualFileSourceIdentity SourceIdentity;
    TSharedPtr<const FRedFactionEntitySpeechResourcePayload, ESPMode::ThreadSafe> Payload;
    int32 PersonaIndex = INDEX_NONE;
    bool bPersonaResolved = false;
};

class FRedFactionEntitySpeechResources
{
public:
    static bool Parse(const FRedFactionTableDocument& FoleyDocument,
        const FRedFactionTableDocument& PersonaDocument,
        FRedFactionEntitySpeechResourcePayload& OutPayload, FString& OutError);
    static void AppendGlobalSounds(const TArray<FRedFactionGlobalSoundDefinition>& Definitions,
        FRedFactionEntitySpeechResourcePayload& Payload);
    // The caller supplies an independently established native loader order.
    static bool Register(FRedFactionEntitySpeechResourcePayload& Payload,
        IRedFactionEntitySpeechRegistrationBackend& Backend,
        ERedFactionEntitySpeechRegistrationOrder Order, FString& OutError);
    static bool AppendItemSounds(const FString& ItemsDigest,
        const std::vector<RedFactionNativeItems::FRow>& Rows,
        FRedFactionEntitySpeechResourcePayload& Payload, FString& OutError);
    // Extend a copied registered payload without re-probing or renumbering
    // its existing global/Foley/item pool. Only new filenames are probed.
    static bool RegisterItemSounds(FRedFactionEntitySpeechResourcePayload& Payload,
        IRedFactionEntitySpeechRegistrationBackend& Backend, FString& OutError);
};

//Source-only global sound registry lease; no entity model/persona requirement.
bool CaptureRedFactionNativeGlobalSoundEvent(UObject* WorldContextObject, int32 NativeGlobalIndex,
    FRedFactionEntitySpeechResourceSnapshot& OutSnapshot, int32& OutLogicalEvent, FString& OutError);
