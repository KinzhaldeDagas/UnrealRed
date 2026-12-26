#pragma once

#include "CoreMinimal.h"

// Reads single entries of the game's .tbl files.
namespace RedFactionTableText
{
    // The lines of one entry of a table, comments gone.
    inline bool FindEntry(const FString& Table, const FString& Name, TArray<FString>& OutLines)
    {
        TArray<FString> Lines;
        Table.ParseIntoArrayLines(Lines, true);
        bool bInside = false;
        for (FString& Line : Lines)
        {
            int32 Comment = INDEX_NONE;
            if ((Comment = Line.Find(TEXT("//"))) != INDEX_NONE) Line.LeftInline(Comment);
            Line.TrimStartAndEndInline();
            if (Line.StartsWith(TEXT("$Name:"), ESearchCase::IgnoreCase))
            {
                if (bInside) break;
                FString Found = Line.Mid(6).TrimStartAndEnd();
                bInside = Found.TrimQuotes().Equals(Name, ESearchCase::IgnoreCase);
                continue;
            }
            if (bInside && !Line.IsEmpty()) OutLines.Add(MoveTemp(Line));
        }
        return bInside;
    }

    inline TArray<FString> Quoted(const FString& Line)
    {
        TArray<FString> Out;
        TArray<FString> Parts;
        Line.ParseIntoArray(Parts, TEXT("\""), false);
        for (int32 Index = 1; Index < Parts.Num(); Index += 2) Out.Add(Parts[Index]);
        return Out;
    }

    // What follows a key, or null.
    inline const FString* Find(const TArray<FString>& Lines, const TCHAR* Key, FString& OutValue)
    {
        for (const FString& Line : Lines)
        {
            if (!Line.StartsWith(Key, ESearchCase::IgnoreCase)) continue;
            OutValue = Line.Mid(FCString::Strlen(Key)).TrimStartAndEnd();
            return &OutValue;
        }
        return nullptr;
    }

    inline FString Text(const TArray<FString>& Lines, const TCHAR* Key)
    {
        FString Value;
        if (!Find(Lines, Key, Value)) return FString();
        const TArray<FString> Words = Quoted(Value);
        return Words.IsEmpty() ? FString() : Words[0];
    }

    inline float Number(const TArray<FString>& Lines, const TCHAR* Key, const float Default)
    {
        FString Value;
        return Find(Lines, Key, Value) && !Value.IsEmpty() ? FCString::Atof(*Value) : Default;
    }
}
