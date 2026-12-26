#pragma once

#include "CoreMinimal.h"

/**
 * The nuke at the end of the campaign (RF.exe game state 0x18): four arrows
 * open a door, seven more behind it stop the clock. One wrong arrow starts the
 * row again.
 */
struct FRedFactionBomb
{
    enum class EStage : uint8 { First, Door, Second, Defused, Exploded };
    enum EArrow : uint8 { Up, Right, Left, Down };

    static constexpr int32 FirstLength = 4;
    static constexpr int32 SecondLength = 7;
    static constexpr float DoorClosedY = 193.0f;
    static constexpr float DoorOpenY = 293.0f;

    EStage Stage = EStage::First;
    TArray<uint8> First;
    TArray<uint8> Second;
    int32 Entered = 0;
    float SecondsLeft = 0.0f;
    float DoorY = DoorClosedY;

    static float SecondsFor(const int32 Difficulty)
    {
        constexpr float Seconds[] = {62.34f, 46.77f, 41.03f, 30.26f};
        return Seconds[FMath::Clamp(Difficulty, 0, 3)];
    }

    void Start(const int32 Difficulty, FRandomStream& Random)
    {
        *this = FRedFactionBomb();
        SecondsLeft = SecondsFor(Difficulty);
        for (int32 Index = 0; Index < FirstLength; ++Index) First.Add(static_cast<uint8>(Random.RandRange(0, 3)));
        for (int32 Index = 0; Index < SecondLength; ++Index) Second.Add(static_cast<uint8>(Random.RandRange(0, 3)));
    }

    bool TakesInput() const { return Stage == EStage::First || Stage == EStage::Second; }
    bool IsTicking() const { return TakesInput() || Stage == EStage::Door; }

    void Press(const EArrow Arrow, TArray<const TCHAR*>& OutSounds)
    {
        if (!TakesInput()) return;
        const TArray<uint8>& Code = Stage == EStage::First ? First : Second;
        if (Code[Entered] != Arrow)
        {
            Entered = 0;
            OutSounds.Add(TEXT("bomb_select_negative.wav"));
            return;
        }
        ++Entered;
        OutSounds.Add(TEXT("bomb_sym_highlight.wav"));
        if (Entered < Code.Num()) return;
        if (Stage == EStage::First)
        {
            Stage = EStage::Door;
            Entered = 0;
            OutSounds.Add(TEXT("bomb_door.wav"));
            OutSounds.Add(TEXT("bomb_select_positive.wav"));
        }
        else
        {
            Stage = EStage::Defused;
            OutSounds.Add(TEXT("bomb_beep_disarm.wav"));
        }
    }

    void Advance(const float DeltaSeconds, TArray<const TCHAR*>& OutSounds)
    {
        if (!IsTicking()) return;
        if (Stage == EStage::Door && (DoorY += 100.0f * DeltaSeconds) >= DoorOpenY)
        {
            DoorY = DoorOpenY;
            Stage = EStage::Second;
        }
        const float Before = SecondsLeft;
        SecondsLeft = FMath::Max(SecondsLeft - DeltaSeconds, 0.0f);
        const auto Passed = [&](const float Mark) { return Before > Mark && SecondsLeft <= Mark; };
        if (Passed(30.0f)) OutSounds.Add(TEXT("L20S3_PAA_02.wav"));
        if (Passed(10.0f)) OutSounds.Add(TEXT("L20S3_PAA_03.wav"));
        if (SecondsLeft <= 0.0f)
        {
            Stage = EStage::Exploded;
            OutSounds.Add(TEXT("atomic.wav"));
        }
    }
};
