#include "RedFactionOriginalMovementRuntime.h"

namespace RedFactionOriginalMovementPrivate
{
    const TCHAR* const Names[FRedFactionOriginalMovementModes::Count] = {
        TEXT("none"), TEXT("run"), TEXT("climb"), TEXT("fall"),
        TEXT("swim"), TEXT("apc"), TEXT("apc fall"), TEXT("sub"),
        TEXT("sub fall"), TEXT("fighter"), TEXT("turret"), TEXT("robot fly"),
        TEXT("hover"), TEXT("freelookcam"), TEXT("deadcam"), TEXT("john's descent flying mode")
    };
    const TCHAR* const Fields[6] = {TEXT("$move x ref"), TEXT("$move y ref"),
        TEXT("$move z ref"), TEXT("$rot x ref"), TEXT("$rot y ref"), TEXT("$rot z ref")};
    const TCHAR* const MoveReferences[4] = {TEXT("none"), TEXT("eye"), TEXT("body"), TEXT("parent")};
    const TCHAR* const RotationReferences[4] = {TEXT("none"), TEXT("eye-obj"), TEXT("body-obj"), TEXT("body-world")};

    bool ReadQuotedValue(const FString& Source, FString& Out, FString& Error)
    {
        FString Value=Source;
        Value.TrimStartAndEndInline();
        if (Value.Len()<2 || Value[0]!=TEXT('"'))
        {
            Error=TEXT("movemodes.tbl requires a quoted movement-mode value.");
            return false;
        }
        int32 End=1;
        while (End<Value.Len() && Value[End]!=TEXT('"')) ++End;
        if (End!=Value.Len()-1)
        {
            Error=TEXT("movemodes.tbl has an unterminated or malformed quoted value.");
            return false;
        }
        Out=Value.Mid(1,End-1);
        return true;
    }

    int32 ReferenceIndex(const FString& Value, const TCHAR* const* ReferenceNames)
    {
        for (int32 Index=0;Index<4;++Index)
            if (Value.Equals(ReferenceNames[Index],ESearchCase::IgnoreCase)) return Index;
        return 0; // 4451D0's exact unknown-reference branch.
    }
}

bool FRedFactionOriginalMovementMode::operator==(const FRedFactionOriginalMovementMode& Other) const
{
    if (bDefined!=Other.bDefined || NativeIndex!=Other.NativeIndex) return false;
    for (int32 Axis=0;Axis<3;++Axis)
        if (MoveReferences[Axis]!=Other.MoveReferences[Axis] ||
            RotationReferences[Axis]!=Other.RotationReferences[Axis]) return false;
    return true;
}

int32 FRedFactionOriginalMovementModes::FindCanonicalIndex(const FString& Name)
{
    for (int32 Index=0;Index<Count;++Index)
        if (Name.Equals(RedFactionOriginalMovementPrivate::Names[Index],ESearchCase::IgnoreCase)) return Index;
    return INDEX_NONE;
}

int32 FRedFactionOriginalMovementModes::ResolveIndex(const int32 RequestedIndex) const
{
    return RequestedIndex>=0 && RequestedIndex<Count && Entries[RequestedIndex].bDefined ? RequestedIndex : 0;
}

int32 FRedFactionOriginalMovementModes::ResolveName(const FString& Name) const
{
    const int32 Requested=FindCanonicalIndex(Name);
    return Requested==INDEX_NONE ? INDEX_NONE : ResolveIndex(Requested);
}

bool FRedFactionOriginalMovementModes::operator==(const FRedFactionOriginalMovementModes& Other) const
{
    for (int32 Index=0;Index<Count;++Index)
        if (!(Entries[Index]==Other.Entries[Index])) return false;
    return true;
}

bool FRedFactionOriginalMovementRuntime::ParseModes(const FRedFactionTableDocument& Document,
    FRedFactionOriginalMovementModes& OutModes, FString& OutError)
{
    OutModes=FRedFactionOriginalMovementModes();
    OutError.Reset();
    if (Document.Sections.Num()!=1 ||
        !Document.Sections[0].Name.Equals(TEXT("movement modes"),ESearchCase::IgnoreCase))
    {
        OutError=TEXT("movemodes.tbl requires its single movement modes section.");
        return false;
    }
    FRedFactionOriginalMovementModes Candidate;
    const auto& Entries=Document.Sections[0].Entries;
    int32 Cursor=0;
    while (Cursor<Entries.Num())
    {
        FString Name;
        if (!Entries[Cursor].Name.Equals(TEXT("$name"),ESearchCase::IgnoreCase) ||
            !RedFactionOriginalMovementPrivate::ReadQuotedValue(Entries[Cursor].Value,Name,OutError))
        {
            if (OutError.IsEmpty()) OutError=TEXT("movemodes.tbl expected a movement-mode name.");
            return false;
        }
        ++Cursor;
        FRedFactionOriginalMovementMode Mode;
        Mode.NativeIndex=FRedFactionOriginalMovementModes::FindCanonicalIndex(Name);
        Mode.bDefined=true;
        for (int32 Field=0;Field<6;++Field,++Cursor)
        {
            if (!Entries.IsValidIndex(Cursor) ||
                !Entries[Cursor].Name.Equals(RedFactionOriginalMovementPrivate::Fields[Field],ESearchCase::IgnoreCase))
            {
                OutError=TEXT("movemodes.tbl is missing an ordered movement/rotation reference field.");
                return false;
            }
            FString Reference;
            if (!RedFactionOriginalMovementPrivate::ReadQuotedValue(Entries[Cursor].Value,Reference,OutError)) return false;
            const int32 Value=RedFactionOriginalMovementPrivate::ReferenceIndex(Reference,
                Field<3 ? RedFactionOriginalMovementPrivate::MoveReferences : RedFactionOriginalMovementPrivate::RotationReferences);
            if (Field<3) Mode.MoveReferences[Field]=Value;
            else Mode.RotationReferences[Field-3]=Value;
        }
        // Unknown names still consume all six required fields into a temporary
        // record. Duplicate known names replace that complete slot in order.
        if (Mode.NativeIndex!=INDEX_NONE) Candidate.Entries[Mode.NativeIndex]=Mode;
    }
    OutModes=Candidate;
    OutError.Reset();
    return true;
}

FRedFactionOriginalMovementSpeedOutputs FRedFactionOriginalMovementRuntime::ComputeSpeed(
    const FRedFactionOriginalMovementSpeedInputs& Inputs)
{
    const int32 EffectiveRequest=Inputs.CarriedHandle!=-1 ? 0 : Inputs.RequestedMode;
    FRedFactionOriginalMovementSpeedOutputs Out;
    Out.bWritesPhysicsScalar=Inputs.bFighter;
    if (Inputs.bFighter)
        Out.PhysicsScalar=EffectiveRequest==0 ? 3000.0f : static_cast<float>(
            static_cast<double>(Inputs.AccelerationRF)*Inputs.Mass/
            (static_cast<double>(Inputs.MaxVel)*1.0));
    if (EffectiveRequest==0)
    {
        Out.Mode=0;
        Out.SpeedRF=Inputs.MultiplayerMode!=0 ? 7.0f : static_cast<float>(
            static_cast<double>(Inputs.MaxVel)*Inputs.SlowFactor);
    }
    else if (EffectiveRequest==2)
    {
        Out.Mode=2;
        Out.SpeedRF=static_cast<float>(static_cast<double>(Inputs.MaxVel)*Inputs.FastFactor);
    }
    else
    {
        Out.Mode=1;
        Out.SpeedRF=Inputs.MultiplayerMode!=0 ? 9.0f : Inputs.MaxVel;
    }
    return Out;
}
