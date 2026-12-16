#include "RedFactionEntitySpeechResources.h"

#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionNativeItemTable.h"
#include <type_traits>

namespace RedFactionEntitySpeechResourcesPrivate
{
    bool ReadQuoted(const FString& Source, FString& OutValue, FString& OutTail, FString& Error)
    {
        FString Text = Source;
        Text.TrimStartAndEndInline();
        if (Text.Len() < 2 || Text[0] != TEXT('"'))
        {
            Error = TEXT("Entity speech tables require quoted strings.");
            return false;
        }
        const int32 End = Text.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
        if (End == INDEX_NONE)
        {
            Error = TEXT("Entity speech table string is unterminated.");
            return false;
        }
        OutValue = Text.Mid(1, End - 1);
        OutTail = Text.Mid(End + 1);
        OutTail.TrimStartAndEndInline();
        return true;
    }

    bool ReadString(const FString& Source, FString& OutValue, FString& Error)
    {
        FString Tail;
        if (!ReadQuoted(Source, OutValue, Tail, Error)) return false;
        if (Tail.IsEmpty()) return true;
        Error = TEXT("Entity speech table string has an unexpected trailing value.");
        return false;
    }

    bool ReadCount(const FString& Source, int32& OutCount)
    {
        FString Text = Source;
        Text.TrimStartAndEndInline();
        int32 Prefix = 0;
        if (Text.StartsWith(TEXT("-")) || Text.StartsWith(TEXT("+"))) Prefix = 1;
        const int32 Base = Text.Mid(Prefix, 2).Equals(TEXT("0x"), ESearchCase::IgnoreCase) ? 16 : 10;
        TCHAR* End = nullptr;
        const int64 Value = FCString::Strtoi64(*Text, &End, Base);
        if (End == *Text || !End || *End != TEXT('\0') || Value < MIN_int32 || Value > MAX_int32) return false;
        OutCount = static_cast<int32>(Value);
        return true;
    }

    bool ReadEvent(const FString& Source, FRedFactionEntitySpeechResourcePayload& Payload,
        int32& OutRawEvent, FString& Error)
    {
        FRedFactionEntitySpeechDefinition Definition;
        FString Tail;
        if (!ReadQuoted(Source, Definition.FileName, Tail, Error)) return false;
        if (Definition.FileName.IsEmpty())
        {
            OutRawEvent = INDEX_NONE;
            return true; // 446750 does not read numeric fields for empty names.
        }
        TArray<FString> Numbers;
        Tail.ParseIntoArrayWS(Numbers);
        if (Numbers.Num() != 2 || !LexTryParseString(Definition.MinimumDistance, *Numbers[0]) ||
            !LexTryParseString(Definition.Volume, *Numbers[1]) ||
            !FMath::IsFinite(Definition.MinimumDistance) || !FMath::IsFinite(Definition.Volume))
        {
            Error = TEXT("Nonempty entity speech Foley sounds require finite distance and volume.");
            return false;
        }
        OutRawEvent = Payload.RawEvents.Add(MoveTemp(Definition));
        return true;
    }

    int32 MaterialIndex(const FString& Name)
    {
        const TCHAR* const Names[] = {TEXT("default"),TEXT("rock"),TEXT("metal"),TEXT("flesh"),
            TEXT("water"),TEXT("laval"),TEXT("solid"),TEXT("sand"),TEXT("ice"),TEXT("glass")};
        for (int32 Index = 0; Index < 10; ++Index)
            if (Name.Equals(Names[Index], ESearchCase::IgnoreCase)) return Index;
        if (Name.Equals(TEXT("ladder"), ESearchCase::IgnoreCase)) return 1;
        if (Name.Equals(TEXT("chain fence"), ESearchCase::IgnoreCase)) return 2;
        return INDEX_NONE;
    }

    bool ParseFoley(const FRedFactionTableDocument& Document,
        FRedFactionEntitySpeechResourcePayload& Payload, FString& Error)
    {
        if (Document.Sections.IsEmpty() ||
            !Document.Sections[0].Name.Equals(TEXT("Entity Sounds"), ESearchCase::IgnoreCase))
        {
            Error = TEXT("Entity speech Foley definitions require #Entity Sounds.");
            return false;
        }
        TArray<FRedFactionTableEntry> Entries;
        for (const auto& Section : Document.Sections) Entries.Append(Section.Entries);
        int32 Cursor = 0;
        while (Cursor < Entries.Num())
        {
            // 446AF0/578BF0 seek exact-case $Name across section boundaries after
            // consuming only the declared variants; nullptr supplies no #End stop.
            while (Cursor < Entries.Num() &&
                !Entries[Cursor].Name.Equals(TEXT("$Name"), ESearchCase::CaseSensitive)) ++Cursor;
            if (Cursor == Entries.Num()) break;
            FRedFactionEntitySpeechFoley Row;
            if (!Entries[Cursor].Name.Equals(TEXT("$Name"), ESearchCase::IgnoreCase) ||
                !ReadString(Entries[Cursor++].Value, Row.Name, Error)) return false;
            if (Row.Name.Len() >= 32 || Payload.Foley.Num() >= 640)
            {
                Error = TEXT("Entity speech Foley definitions exceed the represented native registry storage.");
                return false;
            }
            if (Entries.IsValidIndex(Cursor) && Entries[Cursor].Name.Equals(TEXT("$Sounds"), ESearchCase::IgnoreCase))
            {
                if (!ReadCount(Entries[Cursor++].Value, Row.DeclaredVariantCount))
                {
                    Error = TEXT("Entity speech Foley count is not a native signed decimal/hex integer.");
                    return false;
                }
            }
            if (Row.DeclaredVariantCount <= 0 || Row.DeclaredVariantCount > 4096)
            {
                Error = TEXT("Entity speech Foley zero/negative or excessive counts have no supported host array domain.");
                return false;
            }
            if (Entries.IsValidIndex(Cursor) && Entries[Cursor].Name.Equals(TEXT("$Material"), ESearchCase::IgnoreCase))
            {
                FString Material;
                if (!ReadString(Entries[Cursor++].Value, Material, Error)) return false;
                Row.MaterialIndex = MaterialIndex(Material);
                if (Row.MaterialIndex == INDEX_NONE)
                {
                    Error = TEXT("Entity speech Foley material is not recognized by the native parser.");
                    return false;
                }
            }
            for (int32 Variant = 0; Variant < Row.DeclaredVariantCount; ++Variant)
            {
                int32 Event = INDEX_NONE;
                if (!Entries.IsValidIndex(Cursor) ||
                    !Entries[Cursor].Name.Equals(TEXT("$Sound"), ESearchCase::IgnoreCase))
                {
                    Error = TEXT("Entity speech Foley count does not match its ordered $Sound rows.");
                    return false;
                }
                if (!ReadEvent(Entries[Cursor++].Value, Payload, Event, Error)) return false;
                Row.RawEvents.Add(Event);
                Row.LogicalEvents.Add(INDEX_NONE);
            }
            Payload.Foley.Add(MoveTemp(Row));
        }
        return true;
    }

    bool ParsePersonas(const FRedFactionTableDocument& Document,
        FRedFactionEntitySpeechResourcePayload& Payload, FString& Error)
    {
        if (Document.Sections.Num() != 1 ||
            !Document.Sections[0].Name.Equals(TEXT("Personas"), ESearchCase::IgnoreCase))
        {
            Error = TEXT("Entity speech personas require #Personas.");
            return false;
        }
        const TCHAR* const Fields[12] = {TEXT("$Alert"),TEXT("$Under Alert"),TEXT("$Cower"),
            TEXT("$Flee"),TEXT("$Use Key"),TEXT("$Healing Gone"),TEXT("$Heal Ignore"),
            TEXT("$Timeout"),TEXT("$Humming"),TEXT("$Fight Single"),TEXT("$Fight Mult"),TEXT("$Panic")};
        const auto& Entries = Document.Sections[0].Entries;
        int32 Cursor = 0;
        while (Cursor < Entries.Num())
        {
            const int32 Index = Payload.PersonaCount++;
            if (Payload.PersonaCount >= 16) break; // Native increments before parsing slot15.
            auto& Row = Payload.Personas[Index];
            if (!Entries[Cursor].Name.Equals(TEXT("$Name"), ESearchCase::IgnoreCase) ||
                !ReadString(Entries[Cursor++].Value, Row.Name, Error)) return false;
            for (int32 Field = 0; Field < 12; ++Field)
            {
                const bool bOptional = Field == 5 || Field == 6;
                if (!Entries.IsValidIndex(Cursor) ||
                    !Entries[Cursor].Name.Equals(Fields[Field], ESearchCase::IgnoreCase))
                {
                    if (bOptional) continue;
                    Error = TEXT("Entity persona is missing an ordered required Foley field.");
                    return false;
                }
                FString FoleyName;
                if (!ReadString(Entries[Cursor++].Value, FoleyName, Error)) return false;
                Row.FoleyIndices[Field] = Payload.FindFoley(FoleyName);
            }
            Row.bParsed = true;
        }
        return true;
    }
    bool SoundFilenameEqual(const FString& A, const FString& B)
    {
        if (A.Len() != B.Len()) return false;
        for (int32 Index = 0; Index < A.Len(); ++Index)
        {
            uint32 Left = static_cast<uint32>(static_cast<std::make_unsigned_t<TCHAR>>(A[Index]));
            uint32 Right = static_cast<uint32>(static_cast<std::make_unsigned_t<TCHAR>>(B[Index]));
            if (Left >= 'A' && Left <= 'Z') Left += 'a' - 'A';
            if (Right >= 'A' && Right <= 'Z') Right += 'a' - 'A';
            if (Left != Right) return false;
        }
        return true;
    }

    bool RegisterOne(FRedFactionEntitySpeechResourcePayload& Payload,
        IRedFactionEntitySpeechRegistrationBackend& Backend,
        const int32 Raw, int32& OutToken, FString& OutError)
    {
        if (!Backend.IsSourceCurrent())
        {
            OutError = TEXT("Entity speech registration source is no longer current.");
            return false;
        }
        OutToken = INDEX_NONE;
        if (Raw == INDEX_NONE) return true;
        if (!Payload.RawEvents.IsValidIndex(Raw))
        {
            OutError = TEXT("Entity speech registration has an invalid raw tuple token.");
            return false;
        }
        const auto Definition = Payload.RawEvents[Raw];
        if (Definition.FileName.IsEmpty()) return true;
        for (int32 Index = 0; Index < Definition.FileName.Len(); ++Index)
        {
            const uint32 Byte = static_cast<uint32>(
                static_cast<std::make_unsigned_t<TCHAR>>(Definition.FileName[Index]));
            if (Byte == 0 || Byte > 255u)
            {
                OutError = TEXT("The sound filename is not an admitted original byte string.");
                return false;
            }
        }
        OutToken = Payload.Events.IndexOfByPredicate([&Definition](const auto& Existing)
        {
            return SoundFilenameEqual(Existing.FileName, Definition.FileName);
        });
        if (OutToken != INDEX_NONE) return true; // First registered parameters win.
        if (Payload.Events.Num() >= 2600) return true; // Known native registry-full -1.
        if (Definition.FileName.Len() >= 32)
        {
            OutError = TEXT("Entity speech filename exceeds the represented native registry string storage.");
            return false;
        }
        const auto Probe = Backend.ProbeFile(Definition.FileName, OutError);
        if (!Backend.IsSourceCurrent() || Probe == ERedFactionEntitySpeechFileProbe::Unavailable)
        {
            if (OutError.IsEmpty()) OutError = TEXT("Entity speech file registration provider is unavailable.");
            return false;
        }
        if (Probe == ERedFactionEntitySpeechFileProbe::Missing) return true;
        FRedFactionEntitySpeechDefinition Registered = Definition;
        if (Registered.MinimumDistance <= 0.0f) Registered.MinimumDistance = 1.0f;
        OutToken = Payload.Events.Add(MoveTemp(Registered));
        return true;
    }

    bool RegisterItemInputs(FRedFactionEntitySpeechResourcePayload& Payload,
        IRedFactionEntitySpeechRegistrationBackend& Backend, FString& OutError)
    {
        Payload.bItemSoundsRegistered = false;
        Payload.ItemSoundLogicalEvents.Init(INDEX_NONE, Payload.ItemSoundRawEvents.Num());
        for (int32 Index = 0; Index < Payload.ItemSoundRawEvents.Num(); ++Index)
        {
            if (!RegisterOne(Payload, Backend, Payload.ItemSoundRawEvents[Index],
                    Payload.ItemSoundLogicalEvents[Index], OutError)) return false;
        }
        if (!Backend.IsSourceCurrent())
        {
            OutError = TEXT("The item sound registration source changed before publication.");
            return false;
        }
        Payload.bItemSoundsRegistered = true;
        return true;
    }


}

int32 FRedFactionEntitySpeechResourcePayload::FindFoley(const FString& Name) const
{
    if (Name.IsEmpty()) return INDEX_NONE;
    return Foley.IndexOfByPredicate([&Name](const auto& Row)
    {
        return Row.Name.Equals(Name, ESearchCase::IgnoreCase);
    });
}

int32 FRedFactionEntitySpeechResourcePayload::FindPersona(const FString& Name) const
{
    if (Name.IsEmpty()) return INDEX_NONE;
    for (int32 Index = 0; Index < PersonaCount; ++Index)
        if (Personas[Index].Name.Equals(Name, ESearchCase::IgnoreCase)) return Index;
    return INDEX_NONE;
}

const FRedFactionEntitySpeechDefinition* FRedFactionEntitySpeechResourcePayload::GetEvent(const int32 LogicalEvent) const
{
    return bRegistered && Events.IsValidIndex(LogicalEvent) ? &Events[LogicalEvent] : nullptr;
}

int32 FRedFactionEntitySpeechResourcePayload::GetPersonaFoley(const int32 PersonaIndex, const bool bPanic) const
{
    return PersonaIndex >= 0 && PersonaIndex < PersonaCount
        ? Personas[PersonaIndex].FoleyIndices[bPanic ? 11 : 3] : INDEX_NONE;
}

int32 FRedFactionEntitySpeechResourcePayload::GetFoleyVariantCount(const int32 FoleyIndex) const
{
    return Foley.IsValidIndex(FoleyIndex) ? Foley[FoleyIndex].DeclaredVariantCount : 0;
}

int32 FRedFactionEntitySpeechResourcePayload::SelectFoleyEvent(const int32 FoleyIndex, const uint32 RandomValue) const
{
    if (!Foley.IsValidIndex(FoleyIndex)) return INDEX_NONE;
    const auto& Row = Foley[FoleyIndex];
    const int32 Index = Row.DeclaredVariantCount > 1 ? static_cast<int32>(RandomValue % Row.DeclaredVariantCount) : 0;
    return Row.LogicalEvents.IsValidIndex(Index) ? Row.LogicalEvents[Index] : INDEX_NONE;
}

bool FRedFactionEntitySpeechResources::Parse(const FRedFactionTableDocument& FoleyDocument,
    const FRedFactionTableDocument& PersonaDocument,
    FRedFactionEntitySpeechResourcePayload& OutPayload, FString& OutError)
{
    OutPayload = FRedFactionEntitySpeechResourcePayload();
    FRedFactionEntitySpeechResourcePayload Candidate;
    OutError.Reset();
    if (!RedFactionEntitySpeechResourcesPrivate::ParseFoley(FoleyDocument, Candidate, OutError) ||
        !RedFactionEntitySpeechResourcesPrivate::ParsePersonas(PersonaDocument, Candidate, OutError))
    {
        if (OutError.IsEmpty()) OutError = TEXT("Entity speech tables have an unsupported ordered record.");
        return false;
    }
    OutPayload = MoveTemp(Candidate);
    return true;
}

void FRedFactionEntitySpeechResources::AppendGlobalSounds(
    const TArray<FRedFactionGlobalSoundDefinition>& Definitions,
    FRedFactionEntitySpeechResourcePayload& Payload)
{
    Payload.bRegistered = false;
    Payload.bItemSoundsRegistered = false;
    Payload.GlobalSoundRawEvents.Reset();
    Payload.GlobalSoundLogicalEvents.Reset();
    for (const auto& Definition : Definitions)
    {
        if (Definition.FileName.IsEmpty()) Payload.GlobalSoundRawEvents.Add(INDEX_NONE);
        else
        {
            FRedFactionEntitySpeechDefinition Event;
            Event.FileName = Definition.FileName;
            Event.MinimumDistance = Definition.MinimumDistance;
            Event.Volume = Definition.Volume;
            Event.Rolloff = Definition.Rolloff;
            Payload.GlobalSoundRawEvents.Add(Payload.RawEvents.Add(MoveTemp(Event)));
        }
        Payload.GlobalSoundLogicalEvents.Add(INDEX_NONE);
    }
}

bool FRedFactionEntitySpeechResources::Register(FRedFactionEntitySpeechResourcePayload& Payload,
    IRedFactionEntitySpeechRegistrationBackend& Backend,
    const ERedFactionEntitySpeechRegistrationOrder Order, FString& OutError)
{
    Payload.bRegistered = false;
    Payload.bItemSoundsRegistered = false;
    Payload.Events.Reset();
    for (auto& Row : Payload.Foley) Row.LogicalEvents.Init(INDEX_NONE, Row.RawEvents.Num());
    Payload.GlobalSoundLogicalEvents.Init(INDEX_NONE, Payload.GlobalSoundRawEvents.Num());
    const auto RegisterGlobals = [&]()
    {
        for (int32 Index = 0; Index < Payload.GlobalSoundRawEvents.Num(); ++Index)
        {
            if (!RedFactionEntitySpeechResourcesPrivate::RegisterOne(Payload, Backend, Payload.GlobalSoundRawEvents[Index], Payload.GlobalSoundLogicalEvents[Index], OutError)) return false;
            // 446960 requires the registration result to equal this exact
            // sounds.tbl source ordinal. Missing/duplicate globals are a
            // native fatal-domain boundary, never a successful partial table.
            if (Payload.GlobalSoundLogicalEvents[Index] != Index)
            {
                OutError = FString::Printf(TEXT("sounds.tbl registration at source ordinal %d returned %d."),
                    Index, Payload.GlobalSoundLogicalEvents[Index]);
                return false;
            }
        }
        return true;
    };
    const auto RegisterFoley = [&]()
    {
        for (auto& Row : Payload.Foley)
            for (int32 Index = 0; Index < Row.RawEvents.Num(); ++Index)
                if (!RedFactionEntitySpeechResourcesPrivate::RegisterOne(Payload, Backend, Row.RawEvents[Index], Row.LogicalEvents[Index], OutError)) return false;
        return true;
    };
    const bool bComplete = Order == ERedFactionEntitySpeechRegistrationOrder::GlobalsThenFoley
        ? RegisterGlobals() && RegisterFoley() : RegisterFoley() && RegisterGlobals();
    const bool bItemsComplete = bComplete && (Payload.ItemSoundRawSegmentStart == INDEX_NONE ||
        RedFactionEntitySpeechResourcesPrivate::RegisterItemInputs(Payload, Backend, OutError));
    if (!bItemsComplete || !Backend.IsSourceCurrent())
    {
        if (OutError.IsEmpty()) OutError = TEXT("Entity speech source changed before registration publication.");
        return false;
    }
    Payload.bRegistered = true;
    OutError.Reset();
    return true;
}

bool FRedFactionEntitySpeechResources::AppendItemSounds(const FString& InItemsDigest,
    const std::vector<RedFactionNativeItems::FRow>& Rows,
    FRedFactionEntitySpeechResourcePayload& Payload, FString& OutError)
{
    const FString Digest = InItemsDigest;
    if (Rows.size() > static_cast<size_t>(MAX_int32))
    {
        OutError = TEXT("The item sound input cannot be represented by host array indices.");
        return false;
    }
    int32 PrefixCount = Payload.RawEvents.Num();
    if (Payload.ItemSoundRawSegmentStart != INDEX_NONE)
    {
        PrefixCount = Payload.ItemSoundRawSegmentStart;
        if (PrefixCount < 0 || PrefixCount > Payload.RawEvents.Num() ||
            Payload.ItemSoundRawSegmentCount != Payload.RawEvents.Num() - PrefixCount)
        {
            OutError = TEXT("The item sound raw segment is no longer the replaceable input tail.");
            return false;
        }
        // Replacing item inputs must never invalidate an earlier registry's
        // raw token. Later producer segments need their own represented owner.
        for (const int32 Raw : Payload.GlobalSoundRawEvents)
        {
            if (Raw >= PrefixCount)
            {
                OutError = TEXT("A global sound input aliases the item raw segment.");
                return false;
            }
        }
        for (const auto& Foley : Payload.Foley)
        {
            for (const int32 Raw : Foley.RawEvents)
            {
                if (Raw >= PrefixCount)
                {
                    OutError = TEXT("A Foley sound input aliases the item raw segment.");
                    return false;
                }
            }
        }
        if (Payload.ItemsDigest.Equals(Digest, ESearchCase::CaseSensitive))
        {
            if (Payload.ItemSoundRawEvents.Num() != static_cast<int32>(Rows.size()))
            {
                OutError = TEXT("One retained item digest has inconsistent sound row ordinals.");
                return false;
            }
            OutError.Reset();
            return true;
        }
    }
    TArray<FRedFactionEntitySpeechDefinition> ItemDefinitions;
    TArray<int32> RawEvents;
    RawEvents.Reserve(static_cast<int32>(Rows.size()));
    for (const auto& Row : Rows)
    {
        int32 Raw = INDEX_NONE;
        if (Row.PickupSound.bPresent && !Row.PickupSound.Filename.empty())
        {
            FRedFactionEntitySpeechDefinition Definition;
            Definition.FileName.Reserve(static_cast<int32>(Row.PickupSound.Filename.size()));
            for (const unsigned char Byte : Row.PickupSound.Filename)
                Definition.FileName.AppendChar(static_cast<TCHAR>(Byte));
            Definition.MinimumDistance = Row.PickupSound.MinimumDistance;
            Definition.Volume = Row.PickupSound.Volume;
            Definition.Rolloff = 1.0f;
            Raw = PrefixCount + ItemDefinitions.Add(MoveTemp(Definition));
        }
        RawEvents.Add(Raw);
    }
    Payload.RawEvents.SetNum(PrefixCount);
    Payload.RawEvents.Append(MoveTemp(ItemDefinitions));
    Payload.ItemsDigest = Digest;
    Payload.ItemSoundRawSegmentStart = PrefixCount;
    Payload.ItemSoundRawSegmentCount = Payload.RawEvents.Num() - PrefixCount;
    Payload.ItemSoundRawEvents = MoveTemp(RawEvents);
    Payload.ItemSoundLogicalEvents.Init(INDEX_NONE, static_cast<int32>(Rows.size()));
    Payload.bItemSoundsRegistered = false;
    // Keep the registered pool and its maps intact. Existing filename
    // registrations survive input replacement and must not be re-probed.
    OutError.Reset();
    return true;
}

bool FRedFactionEntitySpeechResources::RegisterItemSounds(FRedFactionEntitySpeechResourcePayload& Payload,
    IRedFactionEntitySpeechRegistrationBackend& Backend, FString& OutError)
{
    if (!Payload.bRegistered || Payload.ItemSoundRawSegmentStart == INDEX_NONE)
    {
        OutError = TEXT("Item sounds require their already registered source prefix and prepared row inputs.");
        return false;
    }
    if (!Backend.IsSourceCurrent())
    {
        OutError = TEXT("The item sound source is unavailable.");
        return false;
    }
    if (!Payload.bItemSoundsRegistered &&
        !RedFactionEntitySpeechResourcesPrivate::RegisterItemInputs(Payload, Backend, OutError)) return false;
    if (!Backend.IsSourceCurrent())
    {
        Payload.bItemSoundsRegistered = false;
        OutError = TEXT("The item sound source changed before registration publication.");
        return false;
    }
    OutError.Reset();
    return true;
}
