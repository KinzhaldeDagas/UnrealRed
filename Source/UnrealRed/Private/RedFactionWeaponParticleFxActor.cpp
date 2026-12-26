#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionCombatLight.h"
#include "Components/PointLightComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionNativeDeadline.h"
#include "RedFactionNativeEmitterClockSubsystem.h"
#include "RedFactionPushRegion.h"
#include "RedFactionRuntimeGeometry.h"
#include "RedFactionVirtualFileSourceIdentity.h"
#include "RedFactionWeaponProjectileActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RedFactionPBRMaterialLibrary.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionWeaponParticles, Log, All);

namespace
{
    constexpr float RetailUnitsToUnrealCentimeters = 100.0f;
    constexpr float RetailGravityCentimetersPerSecondSquared = 980.0f;
    constexpr int32 MaximumRuntimeParticles = 2048;
    constexpr int32 RetailMaximumExplosionCentralEmitters = 6;
    constexpr int32 RetailDoubleSidedTriangleFlag = 0x20;

    bool ResolveImpactRoom(ARedFactionImportedLevelActor* Level, const FVector& Position,
        const int32 SuppliedRoom, int32& OutRoom)
    {
        OutRoom = INDEX_NONE;
        if (!IsValid(Level)) return false;
        if (SuppliedRoom != INDEX_NONE)
        {
            // A supplied native owner is copied. The zero-motion resolve
            // checks query availability without reclassifying its position.
            if (!Level->ImportedLevel.Rooms.IsValidIndex(SuppliedRoom)) return false;
            return Level->ResolveImportedGeometryRoom(SuppliedRoom, Position, Position, OutRoom) &&
                OutRoom == SuppliedRoom;
        }
        return Level->FindImportedGeometryRoom(Position, OutRoom) && OutRoom != INDEX_NONE;
    }

    struct FRedFactionImpactVclipDefinition
    {
        FString Name;
        FString ExplosionName;
        FString FoleySoundName;
        FString VfxFileName;
        FString VbmFileName;
        FRedFactionWeaponParticleEmitterDefinition InlineEmitterDefinition;
        float VfxRadius = 0.0f;
        float DamagePerMeterRadius = 0.0f;
        int32 InlineParticleCount = 0;
        bool bCodeExplode = false;
        bool bLiquidSurface = false;
        bool bRadiusInMultiples = false;
        bool bVbmGlow = false;
        bool bNoDepthCheck = false;
    };

    struct FRedFactionImpactVclipDefinitionCache
    {
        FRedFactionVirtualFileSourceIdentity SourceIdentity;
        TMap<FString, FRedFactionImpactVclipDefinition> Definitions;
        bool bLoaded = false;
    };

    FRedFactionImpactVclipDefinitionCache GRedFactionImpactVclipDefinitionCache;

    struct FRedFactionExplosionEmitterBinding
    {
        FString EmitterName;
        bool bProcessPerFrame = false;
        float MinimumSizeBeforeUse = 0.0f;
        float PlayTimeFactor = TNumericLimits<float>::Max();
    };

    struct FRedFactionExplosionDefinition
    {
        FString Name;
        float PlayTimeSeconds = 0.0f;
        float CentralRandomPositionFactor = 0.0f;
        TArray<FRedFactionExplosionEmitterBinding> CentralEmitters;
        FString SparksEmitterName;
        int32 SparksCount = 0;
    };

    FString NormalizeTableToken(FString Value)
    {
        Value.TrimStartAndEndInline();
        return Value.ToLower();
    }

    FString ParseQuotedTableString(FString Value)
    {
        Value.TrimStartAndEndInline();
        if (Value.Len() >= 2 &&
            ((Value[0] == TEXT('"') && Value[Value.Len() - 1] == TEXT('"')) ||
             (Value[0] == TEXT('\'') && Value[Value.Len() - 1] == TEXT('\''))))
        {
            Value = Value.Mid(1, Value.Len() - 2);
        }
        Value.TrimStartAndEndInline();
        return Value;
    }

    bool ParseTableFloat(const FString& Value, float& OutValue)
    {
        FString Trimmed = Value;
        Trimmed.TrimStartAndEndInline();
        return LexTryParseString(OutValue, *Trimmed) && FMath::IsFinite(OutValue);
    }

    bool ParseTableInteger(const FString& Value, int32& OutValue)
    {
        FString Trimmed = Value;
        Trimmed.TrimStartAndEndInline();
        return LexTryParseString(OutValue, *Trimmed);
    }

    bool ParseTableBool(const FString& Value, bool& OutValue)
    {
        const FString Normalized = NormalizeTableToken(Value);
        if (Normalized == TEXT("yes") || Normalized == TEXT("true") || Normalized == TEXT("1"))
        {
            OutValue = true;
            return true;
        }
        if (Normalized == TEXT("no") || Normalized == TEXT("false") || Normalized == TEXT("0"))
        {
            OutValue = false;
            return true;
        }
        return false;
    }

    bool ParseTableVector(FString Value, FVector& OutValue)
    {
        Value.TrimStartAndEndInline();
        Value.RemoveFromStart(TEXT("<"));
        Value.RemoveFromEnd(TEXT(">"));
        TArray<FString> Components;
        Value.ParseIntoArray(Components, TEXT(","), true);
        if (Components.Num() != 3)
        {
            return false;
        }

        float X = 0.0f;
        float Y = 0.0f;
        float Z = 0.0f;
        if (!ParseTableFloat(Components[0], X) ||
            !ParseTableFloat(Components[1], Y) ||
            !ParseTableFloat(Components[2], Z))
        {
            return false;
        }
        OutValue = FVector(X, Y, Z);
        return true;
    }

    bool ParseTableColor(FString Value, FLinearColor& OutValue)
    {
        Value.TrimStartAndEndInline();
        Value.RemoveFromStart(TEXT("{"));
        Value.RemoveFromEnd(TEXT("}"));
        TArray<FString> Components;
        Value.ParseIntoArray(Components, TEXT(","), true);
        if (Components.Num() < 3 || Components.Num() > 4)
        {
            return false;
        }

        int32 Red = 255;
        int32 Green = 255;
        int32 Blue = 255;
        int32 Alpha = 255;
        if (!ParseTableInteger(Components[0], Red) ||
            !ParseTableInteger(Components[1], Green) ||
            !ParseTableInteger(Components[2], Blue) ||
            (Components.Num() == 4 && !ParseTableInteger(Components[3], Alpha)))
        {
            return false;
        }

        OutValue = FLinearColor(
            FMath::Clamp(Red, 0, 255) / 255.0f,
            FMath::Clamp(Green, 0, 255) / 255.0f,
            FMath::Clamp(Blue, 0, 255) / 255.0f,
            FMath::Clamp(Alpha, 0, 255) / 255.0f);
        return true;
    }

    bool TableFlagListContains(const FString& Value, const TCHAR* FlagName)
    {
        FString Normalized = Value.ToLower();
        Normalized.ReplaceInline(TEXT("\""), TEXT(""));
        Normalized.ReplaceInline(TEXT("("), TEXT(""));
        Normalized.ReplaceInline(TEXT(")"), TEXT(""));
        Normalized.ReplaceInline(TEXT(","), TEXT(" "));
        TArray<FString> Flags;
        Normalized.ParseIntoArrayWS(Flags);
        for (FString Flag : Flags)
        {
            Flag.TrimStartAndEndInline();
            if (Flag.Equals(FlagName, ESearchCase::IgnoreCase))
            {
                return true;
            }
        }
        return false;
    }

    bool ParseInlineParticleEmitterEntry(
        const FString& Key,
        const FString& Value,
        FRedFactionWeaponParticleEmitterDefinition& OutDefinition)
    {
        if (Key == TEXT("$pos"))
        {
            ParseTableVector(Value, OutDefinition.SourcePosition);
        }
        else if (Key == TEXT("$dir"))
        {
            ParseTableVector(Value, OutDefinition.SourceDirection);
        }
        else if (Key == TEXT("$dir_rand"))
        {
            ParseTableFloat(Value, OutDefinition.DirectionRandomness);
        }
        else if (Key == TEXT("$min_vel"))
        {
            ParseTableFloat(Value, OutDefinition.MinimumVelocity);
        }
        else if (Key == TEXT("$max_vel"))
        {
            ParseTableFloat(Value, OutDefinition.MaximumVelocity);
        }
        else if (Key == TEXT("$spawn_radius"))
        {
            ParseTableFloat(Value, OutDefinition.SpawnRadius);
        }
        else if (Key == TEXT("$emitter_flags"))
        {
            OutDefinition.bImmediate = TableFlagListContains(Value, TEXT("immediate"));
            OutDefinition.bContinuous = TableFlagListContains(Value, TEXT("continuous"));
            OutDefinition.bDirectionDependent = TableFlagListContains(Value, TEXT("dirdepend"));
            OutDefinition.bDontMoveWithParent = TableFlagListContains(
                Value,
                TEXT("dont_move_with_parent"));
            OutDefinition.bAccelerateWithParent = TableFlagListContains(
                Value,
                TEXT("accel_with_parent"));
        }
        else if (Key == TEXT("$initially_on"))
        {
            ParseTableBool(Value, OutDefinition.bInitiallyOn);
        }
        else if (Key == TEXT("$alternate_states"))
        {
            ParseTableBool(Value, OutDefinition.bAlternateStates);
        }
        else if (Key == TEXT("$min_life_secs"))
        {
            ParseTableFloat(Value, OutDefinition.MinimumLifeSeconds);
        }
        else if (Key == TEXT("$max_life_secs"))
        {
            ParseTableFloat(Value, OutDefinition.MaximumLifeSeconds);
        }
        else if (Key == TEXT("$min_pradius"))
        {
            ParseTableFloat(Value, OutDefinition.MinimumParticleRadius);
        }
        else if (Key == TEXT("$max_pradius"))
        {
            ParseTableFloat(Value, OutDefinition.MaximumParticleRadius);
        }
        else if (Key == TEXT("$growth_rate"))
        {
            ParseTableFloat(Value, OutDefinition.GrowthRate);
        }
        else if (Key == TEXT("$acceleration"))
        {
            ParseTableFloat(Value, OutDefinition.Acceleration);
        }
        else if (Key == TEXT("$gravity_scale"))
        {
            ParseTableFloat(Value, OutDefinition.GravityScale);
        }
        else if (Key == TEXT("$bitmap"))
        {
            OutDefinition.BitmapName = ParseQuotedTableString(Value);
        }
        else if (Key == TEXT("$particle color"))
        {
            ParseTableColor(Value, OutDefinition.StartColor);
            OutDefinition.DestinationColor = OutDefinition.StartColor;
        }
        else if (Key == TEXT("$particle color dest"))
        {
            ParseTableColor(Value, OutDefinition.DestinationColor);
        }
        else if (Key == TEXT("$particle flags"))
        {
            OutDefinition.bColorChange = TableFlagListContains(Value, TEXT("clr_change"));
            OutDefinition.bGravity = TableFlagListContains(Value, TEXT("gravity"));
            OutDefinition.bAccelerate = TableFlagListContains(Value, TEXT("accelerate"));
            // 55FBF0 searches a substring: collide_and_die/liquid also admit
            // the collide path even without a separate "collide" token.
            OutDefinition.bCollide = Value.Contains(TEXT("collide"), ESearchCase::IgnoreCase);
            OutDefinition.bCollideLiquid = TableFlagListContains(Value, TEXT("collide_liquid"));
            OutDefinition.bCollideAndDie = TableFlagListContains(Value, TEXT("collide_and_die"));
            OutDefinition.bExplodeOnCollision = TableFlagListContains(Value, TEXT("explode"));
            OutDefinition.bGlow = TableFlagListContains(Value, TEXT("glow"));
            OutDefinition.bLoopBitmap = TableFlagListContains(Value, TEXT("loop"));
            OutDefinition.bHoldLastBitmapFrame = TableFlagListContains(
                Value,
                TEXT("hold_last_frame"));
            OutDefinition.bNoDepthCheck = TableFlagListContains(Value, TEXT("no_z_check"));
            OutDefinition.bRandomOrientation = TableFlagListContains(Value, TEXT("random_orient"));
            OutDefinition.bVelocityStretch = TableFlagListContains(Value, TEXT("vel_stretch"));
            OutDefinition.bWind = TableFlagListContains(Value, TEXT("wind"));
        }
        else if (Key == TEXT("$age_pct_to_finish_vbm"))
        {
            ParseTableFloat(Value, OutDefinition.AgePercentToFinishVbm);
        }
        else if (Key == TEXT("$bounciness"))
        {
            int32 EncodedValue = 0;
            if (ParseTableInteger(Value, EncodedValue))
            {
                OutDefinition.Bounciness = static_cast<uint8>(EncodedValue & 0xF);
            }
        }
        else if (Key == TEXT("$swirliness"))
        {
            int32 EncodedValue = 0;
            if (ParseTableInteger(Value, EncodedValue))
            {
                OutDefinition.Swirliness = static_cast<uint8>(EncodedValue & 0xF);
            }
        }
        else if (Key == TEXT("$stickiness"))
        {
            int32 EncodedValue = 0;
            if (ParseTableInteger(Value, EncodedValue))
            {
                OutDefinition.Stickiness = static_cast<uint8>(EncodedValue & 0xF);
            }
        }
        else
        {
            return false;
        }
        return true;
    }

    int32 ResolveInlineVclipParticleCount(const int32 AuthoredCount, const float EffectScale)
    {
        if (AuthoredCount <= 0 || !FMath::IsFinite(EffectScale) || EffectScale <= 0.0f)
        {
            return 0;
        }
        // RF compares i against count*size before entering the inline loop.
        // Apply this backend's capacity limit before narrowing the product:
        // a huge positive request must not overflow into an empty effect.
        const double RequestedCount = static_cast<double>(AuthoredCount) * EffectScale;
        return RequestedCount >= MaximumRuntimeParticles
            ? MaximumRuntimeParticles
            : FMath::CeilToInt(RequestedCount);
    }

    bool IsVerifiedZeroParticleVclip(
        const FRedFactionImpactVclipDefinition& Definition, const float EffectScale)
    {
        if (!FMath::IsFinite(EffectScale) || Definition.bCodeExplode || !Definition.VfxFileName.IsEmpty())
        {
            return false;
        }
        const bool bSuppressedLiquidBitmap = Definition.bLiquidSurface && !Definition.VbmFileName.IsEmpty();
        // 0x5070E0 suppresses this representation for liquid_surface. This
        // named, authored case is distinct from an unsupported empty clip.
        if (bSuppressedLiquidBitmap && Definition.InlineParticleCount <= 0)
        {
            return true;
        }
        // 0x50741E skips the inline loop for nonpositive sizes. A live VBM
        // representation is independent and must still be initialized.
        return EffectScale <= 0.0f && Definition.InlineParticleCount > 0 &&
            !Definition.InlineEmitterDefinition.BitmapName.IsEmpty() &&
            (Definition.VbmFileName.IsEmpty() || bSuppressedLiquidBitmap);
    }

    bool ParseEmitterDefinitions(
        const FRedFactionTableDocument& Document,
        TMap<FString, FRedFactionWeaponParticleEmitterDefinition>& OutDefinitions,
        FString& OutError)
    {
        OutDefinitions.Reset();
        FRedFactionWeaponParticleEmitterDefinition Current;
        bool bHasCurrent = false;

        auto CommitCurrent = [&]()
        {
            if (!bHasCurrent || Current.Name.IsEmpty())
            {
                return;
            }
            // RF 0x4CE380 retains each authored range endpoint independently.
            OutDefinitions.Add(NormalizeTableToken(Current.Name), Current);
        };

        for (const FRedFactionTableSection& Section : Document.Sections)
        {
            for (const FRedFactionTableEntry& Entry : Section.Entries)
            {
                const FString Key = NormalizeTableToken(Entry.Name);
                if (Key == TEXT("$name"))
                {
                    CommitCurrent();
                    Current = FRedFactionWeaponParticleEmitterDefinition();
                    Current.Name = ParseQuotedTableString(Entry.Value);
                    bHasCurrent = !Current.Name.IsEmpty();
                    continue;
                }
                if (!bHasCurrent)
                {
                    continue;
                }

                if (Key == TEXT("$pos"))
                {
                    ParseTableVector(Entry.Value, Current.SourcePosition);
                }
                else if (Key == TEXT("$dir"))
                {
                    ParseTableVector(Entry.Value, Current.SourceDirection);
                }
                else if (Key == TEXT("$dir_rand"))
                {
                    ParseTableFloat(Entry.Value, Current.DirectionRandomness);
                }
                else if (Key == TEXT("$min_vel"))
                {
                    ParseTableFloat(Entry.Value, Current.MinimumVelocity);
                }
                else if (Key == TEXT("$max_vel"))
                {
                    ParseTableFloat(Entry.Value, Current.MaximumVelocity);
                }
                else if (Key == TEXT("$spawn_radius"))
                {
                    ParseTableFloat(Entry.Value, Current.SpawnRadius);
                }
                else if (Key == TEXT("$min_spawn_delay"))
                {
                    ParseTableFloat(Entry.Value, Current.MinimumSpawnDelay);
                }
                else if (Key == TEXT("$max_spawn_delay"))
                {
                    ParseTableFloat(Entry.Value, Current.MaximumSpawnDelay);
                }
                else if (Key == TEXT("$emitter_flags"))
                {
                    Current.bImmediate = TableFlagListContains(Entry.Value, TEXT("immediate"));
                    Current.bContinuous = TableFlagListContains(Entry.Value, TEXT("continuous"));
                    Current.bDirectionDependent = TableFlagListContains(Entry.Value, TEXT("dirdepend"));
                    Current.bDontMoveWithParent = TableFlagListContains(
                        Entry.Value,
                        TEXT("dont_move_with_parent"));
                    Current.bAccelerateWithParent = TableFlagListContains(
                        Entry.Value,
                        TEXT("accel_with_parent"));
                }
                else if (Key == TEXT("$initially_on"))
                {
                    ParseTableBool(Entry.Value, Current.bInitiallyOn);
                }
                else if (Key == TEXT("$alternate_states"))
                {
                    ParseTableBool(Entry.Value, Current.bAlternateStates);
                }
                else if (Key == TEXT("$on_time"))
                {
                    ParseTableFloat(Entry.Value, Current.OnTimeSeconds);
                }
                else if (Key == TEXT("$on_time_variance"))
                {
                    ParseTableFloat(Entry.Value, Current.OnTimeVarianceSeconds);
                }
                else if (Key == TEXT("$off_time"))
                {
                    ParseTableFloat(Entry.Value, Current.OffTimeSeconds);
                }
                else if (Key == TEXT("$off_time_variance"))
                {
                    ParseTableFloat(Entry.Value, Current.OffTimeVarianceSeconds);
                }
                else if (Key == TEXT("$min_life_secs"))
                {
                    ParseTableFloat(Entry.Value, Current.MinimumLifeSeconds);
                }
                else if (Key == TEXT("$max_life_secs"))
                {
                    ParseTableFloat(Entry.Value, Current.MaximumLifeSeconds);
                }
                else if (Key == TEXT("$min_pradius"))
                {
                    ParseTableFloat(Entry.Value, Current.MinimumParticleRadius);
                }
                else if (Key == TEXT("$max_pradius"))
                {
                    ParseTableFloat(Entry.Value, Current.MaximumParticleRadius);
                }
                else if (Key == TEXT("$growth_rate"))
                {
                    ParseTableFloat(Entry.Value, Current.GrowthRate);
                }
                else if (Key == TEXT("$acceleration"))
                {
                    ParseTableFloat(Entry.Value, Current.Acceleration);
                }
                else if (Key == TEXT("$gravity_scale"))
                {
                    ParseTableFloat(Entry.Value, Current.GravityScale);
                }
                else if (Key == TEXT("$bitmap"))
                {
                    Current.BitmapName = ParseQuotedTableString(Entry.Value);
                }
                else if (Key == TEXT("$particle color"))
                {
                    ParseTableColor(Entry.Value, Current.StartColor);
                    Current.DestinationColor = Current.StartColor;
                }
                else if (Key == TEXT("$particle color dest"))
                {
                    ParseTableColor(Entry.Value, Current.DestinationColor);
                }
                else if (Key == TEXT("$particle flags"))
                {
                    Current.bColorChange = TableFlagListContains(Entry.Value, TEXT("clr_change"));
                    Current.bGravity = TableFlagListContains(Entry.Value, TEXT("gravity"));
                    Current.bAccelerate = TableFlagListContains(Entry.Value, TEXT("accelerate"));
                    Current.bCollide = Entry.Value.Contains(TEXT("collide"), ESearchCase::IgnoreCase);
                    Current.bCollideLiquid = TableFlagListContains(Entry.Value, TEXT("collide_liquid"));
                    Current.bCollideAndDie = TableFlagListContains(
                        Entry.Value,
                        TEXT("collide_and_die"));
                    Current.bExplodeOnCollision = TableFlagListContains(Entry.Value, TEXT("explode"));
                    Current.bGlow = TableFlagListContains(Entry.Value, TEXT("glow"));
                    Current.bLoopBitmap = TableFlagListContains(Entry.Value, TEXT("loop"));
                    Current.bHoldLastBitmapFrame = TableFlagListContains(
                        Entry.Value,
                        TEXT("hold_last_frame"));
                    Current.bNoDepthCheck = TableFlagListContains(Entry.Value, TEXT("no_z_check"));
                    Current.bRandomOrientation = TableFlagListContains(Entry.Value, TEXT("random_orient"));
                    Current.bVelocityStretch = TableFlagListContains(Entry.Value, TEXT("vel_stretch"));
                    Current.bWind = TableFlagListContains(Entry.Value, TEXT("wind"));
                }
                else if (Key == TEXT("$age_pct_to_finish_vbm"))
                {
                    ParseTableFloat(Entry.Value, Current.AgePercentToFinishVbm);
                }
                else if (Key == TEXT("$bounciness"))
                {
                    int32 EncodedValue = 0;
                    if (ParseTableInteger(Entry.Value, EncodedValue))
                    {
                        Current.Bounciness = static_cast<uint8>(EncodedValue & 0xF);
                    }
                }
                else if (Key == TEXT("$swirliness"))
                {
                    int32 EncodedValue = 0;
                    if (ParseTableInteger(Entry.Value, EncodedValue))
                    {
                        Current.Swirliness = static_cast<uint8>(EncodedValue & 0xF);
                    }
                }
                else if (Key == TEXT("$stickiness"))
                {
                    int32 EncodedValue = 0;
                    if (ParseTableInteger(Entry.Value, EncodedValue))
                    {
                        Current.Stickiness = static_cast<uint8>(EncodedValue & 0xF);
                    }
                }
            }
        }
        CommitCurrent();

        if (OutDefinitions.Num() == 0)
        {
            OutError = TEXT("No particle emitter definitions were found in emitters.tbl.");
            return false;
        }
        OutError.Reset();
        return true;
    }

    bool IsValidRetailVclipBitmapMetadata(
        const int32 BitmapFrameCount,
        const FRedFactionWeaponParticleBitmapMetadata& BitmapMetadata)
    {
        // 0x5763A0 obtains a byte-sized frame count and a signed integer FPS.
        // Compare in double before any integer conversion: float(INT_MAX)
        // rounds up to 2^31 and cannot be used as the admission bound.
        return BitmapFrameCount >= 1 && BitmapFrameCount <= 255 && BitmapMetadata.bDecoded &&
            FMath::IsFinite(BitmapMetadata.FramesPerSecond) && BitmapMetadata.FramesPerSecond > 0.0f &&
            static_cast<double>(BitmapMetadata.FramesPerSecond) <=
                static_cast<double>(TNumericLimits<int32>::Max()) &&
            FMath::IsFinite(BitmapMetadata.AspectRatio) && BitmapMetadata.AspectRatio > 0.0f;
    }

    bool HasNativeVclipNoDepthEligibility(const APawn* NativeSourceEntity)
    {
        // RF 0x438AC0 requires the player flag and entity+0x1430. The latter
        // is installed only for local player entries by 0x4DE480. This pawn
        // adapter does not infer a source from the presentation instigator.
        return IsValid(NativeSourceEntity) && NativeSourceEntity->IsPlayerControlled() &&
            NativeSourceEntity->IsLocallyControlled();
    }

    void ResolveRetailParticleBillboardHalfExtents(
        const float Radius,
        const float BitmapAspectRatio,
        const bool bVelocityStretch,
        float& OutHalfWidth,
        float& OutHalfHeight)
    {
        OutHalfWidth = Radius;
        OutHalfHeight = Radius;
        // 0x5D9790 expands the long texture axis from this half extent.
        // Velocity-stretched particles use a separate native draw helper.
        if (!bVelocityStretch && FMath::IsFinite(BitmapAspectRatio) && BitmapAspectRatio > 0.0f)
        {
            if (BitmapAspectRatio > 1.0f)
            {
                OutHalfWidth *= BitmapAspectRatio;
            }
            else if (BitmapAspectRatio < 1.0f)
            {
                OutHalfHeight /= BitmapAspectRatio;
            }
        }
    }

    bool InitializeRetailVclipBitmapParticle(
        FRedFactionWeaponParticle& OutParticle,
        const FVector& WorldOrigin,
        const float EffectScale,
        const int32 SectionIndex,
        const int32 BitmapFrameCount,
        const FRedFactionWeaponParticleBitmapMetadata& BitmapMetadata,
        const FLinearColor& DestinationColor,
        FRandomStream& Stream)
    {
        if (SectionIndex < 0 || !IsValidRetailVclipBitmapMetadata(BitmapFrameCount, BitmapMetadata) ||
            WorldOrigin.ContainsNaN() || !FMath::IsFinite(EffectScale))
        {
            return false;
        }
        // 0x5763A0 returns integer authored FPS; 0x50712E divides frame count
        // by that rate. A missing/zero rate cannot supply a valid lifetime.
        const float FramesPerSecond = FMath::CeilToFloat(BitmapMetadata.FramesPerSecond);
        const float LifeSeconds = static_cast<float>(BitmapFrameCount) / FramesPerSecond;
        const float Radius = (EffectScale + EffectScale) * RetailUnitsToUnrealCentimeters;
        if (!FMath::IsFinite(LifeSeconds) || LifeSeconds <= 0.0f || !FMath::IsFinite(Radius))
        {
            return false;
        }

        // 0x5070F4..0x5071F0 is a direct prototype allocation, independent
        // of emitter direction, random ranges, graph scale, and parent motion.
        OutParticle = FRedFactionWeaponParticle();
        OutParticle.Position = WorldOrigin;
        OutParticle.Radius = Radius;
        OutParticle.LifeSeconds = LifeSeconds;
        OutParticle.SectionIndex = SectionIndex;
        OutParticle.BitmapFrameCount = BitmapFrameCount;
        OutParticle.BitmapAspectRatio = BitmapMetadata.AspectRatio;
        OutParticle.StartColor = FLinearColor::White;
        OutParticle.DestinationColor = DestinationColor;
        OutParticle.RotationRadians = Stream.FRandRange(0.0f, 2.0f * PI);
        return true;
    }

    bool ParseImpactVclipDefinitions(
        const FRedFactionTableDocument& Document,
        TMap<FString, FRedFactionImpactVclipDefinition>& OutDefinitions,
        FString& OutError)
    {
        OutDefinitions.Reset();
        FRedFactionImpactVclipDefinition Current;
        bool bHasCurrent = false;
        auto CommitCurrent = [&]()
        {
            if (bHasCurrent && !Current.Name.IsEmpty())
            {
                Current.InlineEmitterDefinition.Name = Current.Name;
                // Inline definitions use the same native endpoint parser.
                // RF 0x507610 returns the first case-insensitive match.
                // Retail tables contain both glassboom and Glassboom.
                const FString NameKey = NormalizeTableToken(Current.Name);
                if (!OutDefinitions.Contains(NameKey))
                {
                    OutDefinitions.Add(NameKey, Current);
                }
            }
        };

        for (const FRedFactionTableSection& Section : Document.Sections)
        {
            for (const FRedFactionTableEntry& Entry : Section.Entries)
            {
                const FString Key = NormalizeTableToken(Entry.Name);
                if (Key == TEXT("$name"))
                {
                    CommitCurrent();
                    Current = FRedFactionImpactVclipDefinition();
                    Current.Name = ParseQuotedTableString(Entry.Value);
                    bHasCurrent = !Current.Name.IsEmpty();
                }
                else if (bHasCurrent && Key == TEXT("$flags"))
                {
                    Current.bCodeExplode = TableFlagListContains(Entry.Value, TEXT("code_explode"));
                    Current.bLiquidSurface = TableFlagListContains(Entry.Value, TEXT("liquid_surface"));
                    Current.bNoDepthCheck = TableFlagListContains(Entry.Value, TEXT("no_z_check"));
                    Current.bRadiusInMultiples = TableFlagListContains(
                        Entry.Value,
                        TEXT("radius_in_multiples"));
                }
                else if (bHasCurrent && Key == TEXT("$explosion name"))
                {
                    Current.ExplosionName = ParseQuotedTableString(Entry.Value);
                }
                else if (bHasCurrent && Key == TEXT("$foley sound"))
                {
                    Current.FoleySoundName = ParseQuotedTableString(Entry.Value);
                }
                else if (bHasCurrent && Key == TEXT("$vfx filename"))
                {
                    Current.VfxFileName = ParseQuotedTableString(Entry.Value);
                }
                else if (bHasCurrent && Key == TEXT("$vbm filename"))
                {
                    Current.VbmFileName = ParseQuotedTableString(Entry.Value);
                }
                else if (bHasCurrent && Key == TEXT("$vbm glow"))
                {
                    ParseTableBool(Entry.Value, Current.bVbmGlow);
                }
                else if (bHasCurrent && Key == TEXT("$vfx radius"))
                {
                    ParseTableFloat(Entry.Value, Current.VfxRadius);
                }
                else if (bHasCurrent && Key == TEXT("$damage"))
                {
                    ParseTableFloat(Entry.Value, Current.DamagePerMeterRadius);
                }
                else if (bHasCurrent && Key == TEXT("$particle count"))
                {
                    ParseTableInteger(Entry.Value, Current.InlineParticleCount);
                }
                else if (bHasCurrent)
                {
                    ParseInlineParticleEmitterEntry(
                        Key,
                        Entry.Value,
                        Current.InlineEmitterDefinition);
                }
            }
        }
        CommitCurrent();

        if (OutDefinitions.Num() == 0)
        {
            OutError = TEXT("No impact vclip definitions were found in vclip.tbl.");
            return false;
        }
        OutError.Reset();
        return true;
    }

    bool EnsureImpactVclipDefinitionCache(
        UObject* WorldContextObject,
        FString& OutError)
    {
        UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
        UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
        URedFactionInstallSubsystem* InstallSubsystem = GameInstance
            ? GameInstance->GetSubsystem<URedFactionInstallSubsystem>()
            : nullptr;
        if (!InstallSubsystem || !InstallSubsystem->HasValidInstallRoot())
        {
            OutError = TEXT("No Red Faction install root is configured for impact vclips.");
            return false;
        }

        const FRedFactionVirtualFileSourceIdentity SourceIdentity {
            InstallSubsystem->GetResolvedInstallRoot(),
            InstallSubsystem->SynchronizeVirtualFileSourceGeneration(),
            reinterpret_cast<UPTRINT>(InstallSubsystem),
        };
        if (IsRedFactionVirtualFileCacheCurrent(
                GRedFactionImpactVclipDefinitionCache.bLoaded,
                GRedFactionImpactVclipDefinitionCache.SourceIdentity,
                SourceIdentity))
        {
            OutError.Reset();
            return true;
        }

        GRedFactionImpactVclipDefinitionCache = FRedFactionImpactVclipDefinitionCache();
        FRedFactionTableDocument VclipDocument;
        if (!URedFactionImportLibrary::LoadVirtualTable(
                WorldContextObject,
                TEXT("vclip.tbl"),
                VclipDocument,
                OutError))
        {
            return false;
        }

        TMap<FString, FRedFactionImpactVclipDefinition> Definitions;
        if (!ParseImpactVclipDefinitions(VclipDocument, Definitions, OutError))
        {
            return false;
        }

        const FRedFactionVirtualFileSourceIdentity PublishedSourceIdentity {
            InstallSubsystem->GetResolvedInstallRoot(),
            InstallSubsystem->SynchronizeVirtualFileSourceGeneration(),
            reinterpret_cast<UPTRINT>(InstallSubsystem),
        };
        if (!SourceIdentity.Matches(PublishedSourceIdentity))
        {
            OutError = TEXT("The Red Faction virtual-file source changed while impact vclips were loading.");
            return false;
        }

        FRedFactionImpactVclipDefinitionCache CandidateCache;
        CandidateCache.SourceIdentity = SourceIdentity;
        CandidateCache.Definitions = MoveTemp(Definitions);
        CandidateCache.bLoaded = true;
        GRedFactionImpactVclipDefinitionCache = MoveTemp(CandidateCache);
        OutError.Reset();
        return true;
    }

    bool ParseExplosionDefinitions(
        const FRedFactionTableDocument& Document,
        TMap<FString, FRedFactionExplosionDefinition>& OutDefinitions,
        FString& OutError)
    {
        OutDefinitions.Reset();
        FRedFactionExplosionDefinition Current;
        int32 CurrentCentralEmitterIndex = INDEX_NONE;
        bool bHasCurrent = false;
        auto CommitCurrent = [&]()
        {
            if (bHasCurrent && !Current.Name.IsEmpty())
            {
                OutDefinitions.Add(NormalizeTableToken(Current.Name), Current);
            }
        };

        for (const FRedFactionTableSection& Section : Document.Sections)
        {
            for (const FRedFactionTableEntry& Entry : Section.Entries)
            {
                const FString Key = NormalizeTableToken(Entry.Name);
                if (Key == TEXT("$name"))
                {
                    CommitCurrent();
                    Current = FRedFactionExplosionDefinition();
                    Current.Name = ParseQuotedTableString(Entry.Value);
                    CurrentCentralEmitterIndex = INDEX_NONE;
                    bHasCurrent = !Current.Name.IsEmpty();
                    continue;
                }
                if (!bHasCurrent)
                {
                    continue;
                }

                if (Key == TEXT("$explosion_play_time"))
                {
                    ParseTableFloat(Entry.Value, Current.PlayTimeSeconds);
                }
                else if (Key == TEXT("+central_emitter"))
                {
                    CurrentCentralEmitterIndex = INDEX_NONE;
                    if (Current.CentralEmitters.Num() < RetailMaximumExplosionCentralEmitters)
                    {
                        FRedFactionExplosionEmitterBinding& Binding =
                            Current.CentralEmitters.AddDefaulted_GetRef();
                        Binding.EmitterName = ParseQuotedTableString(Entry.Value);
                        CurrentCentralEmitterIndex = Current.CentralEmitters.Num() - 1;
                    }
                }
                else if (Key == TEXT("+process_per_frame") &&
                         Current.CentralEmitters.IsValidIndex(CurrentCentralEmitterIndex))
                {
                    ParseTableBool(
                        Entry.Value,
                        Current.CentralEmitters[CurrentCentralEmitterIndex].bProcessPerFrame);
                }
                else if (Key == TEXT("+min_size_before_use") &&
                         Current.CentralEmitters.IsValidIndex(CurrentCentralEmitterIndex))
                {
                    ParseTableFloat(
                        Entry.Value,
                        Current.CentralEmitters[CurrentCentralEmitterIndex].MinimumSizeBeforeUse);
                }
                else if (Key == TEXT("+play_time_factor") &&
                         Current.CentralEmitters.IsValidIndex(CurrentCentralEmitterIndex))
                {
                    ParseTableFloat(
                        Entry.Value,
                        Current.CentralEmitters[CurrentCentralEmitterIndex].PlayTimeFactor);
                }
                else if (Key == TEXT("+rand_pos_factor") &&
                         Current.CentralEmitters.IsValidIndex(CurrentCentralEmitterIndex))
                {
                    // RF.exe stores this at explosion-definition +144 rather
                    // than per central slot, so each row overwrites one shared value.
                    ParseTableFloat(Entry.Value, Current.CentralRandomPositionFactor);
                }
                else if (Key == TEXT("$sparks_emitter"))
                {
                    Current.SparksEmitterName = ParseQuotedTableString(Entry.Value);
                    CurrentCentralEmitterIndex = INDEX_NONE;
                }
                else if (Key == TEXT("+number") && !Current.SparksEmitterName.IsEmpty())
                {
                    ParseTableInteger(Entry.Value, Current.SparksCount);
                }
            }
        }
        CommitCurrent();

        if (OutDefinitions.Num() == 0)
        {
            OutError = TEXT("No explosion definitions were found in explosion.tbl.");
            return false;
        }
        OutError.Reset();
        return true;
    }

    bool ShouldSpawnEmitterOnProcess(
        const bool bContinuous,
        const int32 GameMilliseconds,
        const int32 SpawnDeadlineMilliseconds)
    {
        // emitter_process (0x004CDF40) bypasses its timer for the continuous
        // flag, yielding exactly one spawn for each owning process call.
        return bContinuous || FRedFactionNativeDeadline::Elapsed(GameMilliseconds, SpawnDeadlineMilliseconds);
    }

    float DecodeRetailParticleBounciness(const uint8 EncodedBounciness)
    {
        return static_cast<float>(EncodedBounciness & 0xF) / 16.0f;
    }

    float DecodeRetailParticleStickiness(const uint8 EncodedStickiness)
    {
        const float LinearStickiness = static_cast<float>(EncodedStickiness & 0xF) / 16.0f;
        return LinearStickiness * LinearStickiness;
    }

    float ClampRetailAlternateStateDuration(const float DurationSeconds)
    {
        // emitter_choose_alternate_state_duration (0x004CD960) applies this
        // floor after sampling the authored base time and variance.
        return FMath::Max(DurationSeconds, 0.1f);
    }

    float ResolveRetailParticleColorAlpha(const float AgeSeconds, const float LifeSeconds)
    {
        const float NormalizedAge = FMath::Clamp(
            AgeSeconds / FMath::Max(LifeSeconds, KINDA_SMALL_NUMBER),
            0.0f,
            1.0f);
        return NormalizedAge * NormalizedAge;
    }

    int32 ResolveRetailParticleBitmapFrameIndex(
        const float AgeSeconds,
        const float LifeSeconds,
        const int32 FrameCount,
        const bool bLoopBitmap,
        const bool bHoldLastBitmapFrame,
        const float AgePercentToFinishVbm)
    {
        if (FrameCount <= 1)
        {
            return 0;
        }

        int32 FrameIndex = 0;
        if (bLoopBitmap)
        {
            const float WholeAgeSeconds = FMath::FloorToFloat(AgeSeconds);
            FrameIndex = FMath::FloorToInt(
                (AgeSeconds - WholeAgeSeconds) * 15.0f / static_cast<float>(FrameCount) + 0.5f);
        }
        else
        {
            float PlaybackLifeSeconds = FMath::Max(LifeSeconds, KINDA_SMALL_NUMBER);
            if (bHoldLastBitmapFrame)
            {
                PlaybackLifeSeconds = FMath::Max(
                    LifeSeconds * AgePercentToFinishVbm,
                    KINDA_SMALL_NUMBER);
            }
            FrameIndex = FMath::FloorToInt(
                AgeSeconds / PlaybackLifeSeconds * static_cast<float>(FrameCount) + 0.5f);
        }
        return FMath::Clamp(FrameIndex, 0, FrameCount - 1);
    }

    bool AdvanceRetailAlternateState(
        const bool bAlternateStates,
        const float DeltaSeconds,
        const float DurationSeconds,
        float& InOutElapsedSeconds)
    {
        if (!bAlternateStates)
        {
            return false;
        }

        InOutElapsedSeconds += DeltaSeconds;
        if (InOutElapsedSeconds < DurationSeconds)
        {
            return false;
        }

        // RF resets rather than carrying overshoot and performs at most one
        // transition in each emitter_process call.
        InOutElapsedSeconds = 0.0f;
        return true;
    }

    bool IsRetailEmitterDelaySupported(const FRedFactionWeaponParticleEmitterState& State)
    {
        int32 Minimum = 0, Maximum = 0;
        return FRedFactionNativeDeadline::TrySecondsToMillisecondsTruncated(State.Definition.MinimumSpawnDelay, Minimum) &&
            FRedFactionNativeDeadline::TrySecondsToMillisecondsTruncated(State.Definition.MaximumSpawnDelay, Maximum);
    }

    bool ArmRetailEmitterDeadline(FRedFactionWeaponParticleEmitterState& State,
        const FRedFactionNativeEmitterClockSample& Clock, FRandomStream& Stream)
    {
        const float Delay = Stream.FRandRange(State.Definition.MinimumSpawnDelay, State.Definition.MaximumSpawnDelay);
        int32 Milliseconds = 0;
        if (!FRedFactionNativeDeadline::TrySecondsToMillisecondsTruncated(Delay, Milliseconds)) return false;
        State.SpawnDeadlineMilliseconds = FRedFactionNativeDeadline::Arm(Clock.GameMilliseconds, Milliseconds);
        State.SpawnClockDomain = Clock.Domain;
        return true;
    }

    bool IsRetailEmitterClockSupported(const FRedFactionWeaponParticleEmitterState& State,
        const FRedFactionNativeEmitterClockSample& Clock)
    {
        return Clock.Domain != 0 && FRedFactionNativeDeadline::IsValidNow(Clock.GameMilliseconds) &&
            (State.SpawnClockDomain == 0 || State.SpawnClockDomain == Clock.Domain) &&
            (State.SpawnDeadlineMilliseconds < 0 || State.SpawnClockDomain != 0);
    }

    void ChooseRetailEmitterAlternateDuration(FRedFactionWeaponParticleEmitterState& State,
        FRandomStream& Stream)
    {
        const float Base = State.bCanEmit ? State.Definition.OnTimeSeconds : State.Definition.OffTimeSeconds;
        const float Variance = State.bCanEmit
            ? State.Definition.OnTimeVarianceSeconds : State.Definition.OffTimeVarianceSeconds;
        State.AlternateStateDurationSeconds = ClampRetailAlternateStateDuration(
            Stream.FRandRange(Base - Variance, Base + Variance));
    }

    void InitializeRetailEmitterPhases(FRedFactionWeaponParticleEmitterState& State,
        const bool bEnabled, const FRedFactionNativeEmitterClockSample& Clock, FRandomStream& Stream,
        TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback)
    {
        // 4CDAA0 schedules before assigning the explicit enabled byte, then
        // samples the alternate duration. Allocation failure still rearms.
        if (State.Definition.bInitiallyOn)
        {
            if (State.Definition.bImmediate)
            {
                SpawnCallback(State);
            }
            ArmRetailEmitterDeadline(State, Clock, Stream);
        }
        State.bCanEmit = bEnabled;
        State.AlternateStateElapsedSeconds = 0.0f;
        if (State.Definition.bAlternateStates)
        {
            ChooseRetailEmitterAlternateDuration(State, Stream);
        }
        // Constructor -1 remains unarmed. Without initially_on, preserve the
        // actual old deadline; do not reinterpret a caller's relative age.
        if (State.SpawnClockDomain == 0) State.SpawnClockDomain = Clock.Domain;
    }

    bool ProcessRetailEmitterPhases(FRedFactionWeaponParticleEmitterState& State,
        const bool bGloballyEnabled, const float AgeSeconds, const float DeltaSeconds,
        const FRedFactionNativeEmitterClockSample& Clock, FRandomStream& Stream,
        TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback)
    {
        if (!bGloballyEnabled || !State.bProcessPerFrame || AgeSeconds >= State.ProcessUntilAgeSeconds)
        {
            return false;
        }
        if (AdvanceRetailAlternateState(State.Definition.bAlternateStates, DeltaSeconds,
                State.AlternateStateDurationSeconds, State.AlternateStateElapsedSeconds))
        {
            State.bCanEmit = !State.bCanEmit;
            ChooseRetailEmitterAlternateDuration(State, Stream);
        }
        if (State.bCanEmit && (State.Definition.bContinuous ||
            ShouldSpawnEmitterOnProcess(false, Clock.GameMilliseconds, State.SpawnDeadlineMilliseconds)))
        {
            SpawnCallback(State);
            ArmRetailEmitterDeadline(State, Clock, Stream);
        }
        return true;
    }

    bool TryInitializeRetailEmitterRoom(FRedFactionWeaponParticleEmitterState& State,
        const ARedFactionImportedLevelActor* Level, const int64 LevelGeneration,
        const int32 SuppliedRoomIndex, const FVector* PreviousWorldPosition, FString& Error)
    {
        const FVector& Position = State.RuntimeSourcePosition;
        const FVector NativeSourcePosition = FVector(Position.X, -Position.Z, Position.Y) *
            RetailUnitsToUnrealCentimeters;
        State.RoomIndex = INDEX_NONE;
        if (!IsValid(Level) || Level->GetImportedLevelGeneration() != LevelGeneration ||
            !Level->IsImportedRuntimeGeometryPublished())
        {
            Error = TEXT("The emitter room geometry is unavailable.");
            return false;
        }
        // The initializer classifies the stored source, not the attached
        // parent's transformed source. World snapshots bypass the level frame.
        const FVector SourcePosition = State.bRuntimeSourcePositionIsWorldSpace
            ? NativeSourcePosition : Level->GetActorTransform().TransformPosition(NativeSourcePosition);
        if (SuppliedRoomIndex != INDEX_NONE)
        {
            if (!Level->ImportedLevel.Rooms.IsValidIndex(SuppliedRoomIndex))
            {
                Error = TEXT("The supplied emitter room is unavailable.");
                return false;
            }
            if (!PreviousWorldPosition || FVector::DistSquared(*PreviousWorldPosition, SourcePosition) <= 0.0)
            {
                State.RoomIndex = SuppliedRoomIndex;
                Error.Reset();
                return true;
            }
            int32 Room = INDEX_NONE;
            if (Level->ResolveImportedGeometryRoom(
                    SuppliedRoomIndex, *PreviousWorldPosition, SourcePosition, Room))
            {
                State.RoomIndex = Room != INDEX_NONE ? Room : SuppliedRoomIndex;
                Error.Reset();
                return true;
            }
        }
        else
        {
            if (Level->FindImportedGeometryRoom(SourcePosition, State.RoomIndex))
            {
                // An available native NULL room is a completed result, not provider failure.
                Error.Reset();
                return true;
            }
        }
        Error = TEXT("The emitter room point/segment query is unavailable.");
        return false;
    }

    FVector ResolveRetailParticleCollisionVelocity(
        const FVector& IncomingVelocity,
        const FVector& InitialNormal,
        const FVector& ResultNormal,
        const float Bounciness,
        const float Stickiness,
        const float DeltaSeconds)
    {
        // 4CBC70 keeps the first correction/tangent even if the retrace
        // replaces the normal. 62CCB0 initializes RF's response vector to
        // (0,-9.8,0), independently of the particle's gravity flag/scale.
        const float IncomingNormalSpeed = -FVector::DotProduct(IncomingVelocity, InitialNormal);
        const FVector Correction = InitialNormal * IncomingNormalSpeed;
        const FVector Tangent = IncomingVelocity + Correction;
        const FVector ResponseGravity(0.0, 0.0, -RetailGravityCentimetersPerSecondSquared);
        const float GravityImpulse = FVector::DotProduct(ResultNormal, ResponseGravity) * DeltaSeconds;
        float ResponseBounciness = Bounciness;
        if (GravityImpulse != 0.0f)
        {
            const float Ratio = -(IncomingNormalSpeed * Bounciness) / GravityImpulse;
            if (Ratio > 0.0f && Ratio < 1.0f)
            {
                ResponseBounciness /= Ratio;
            }
        }
        return IncomingVelocity + Correction * (1.0f + ResponseBounciness) - Tangent * Stickiness;
    }

    bool IsExplosionEmitterProcessWindowOpen(
        const FRedFactionExplosionEmitterBinding& Binding,
        const float EffectSize,
        const float EffectAgeSeconds,
        const float GraphPlayTimeSeconds = TNumericLimits<float>::Max())
    {
        const bool bUsesGraphLifetime =
            Binding.PlayTimeFactor >= TNumericLimits<float>::Max() * 0.5f;
        const float BindingPlayTimeSeconds = bUsesGraphLifetime
            ? GraphPlayTimeSeconds
            : Binding.PlayTimeFactor * FMath::Max(EffectSize, 0.0f);
        return Binding.bProcessPerFrame &&
            EffectAgeSeconds < FMath::Min(BindingPlayTimeSeconds, GraphPlayTimeSeconds);
    }

    void ResolveImpactVclipFoleySoundSets(
        const TArray<FString>& ImpactVclipNames,
        const TMap<FString, FRedFactionImpactVclipDefinition>& Vclips,
        TArray<FString>& OutFoleySoundSetNames)
    {
        OutFoleySoundSetNames.Reset();
        for (const FString& ImpactVclipName : ImpactVclipNames)
        {
            const FRedFactionImpactVclipDefinition* Vclip =
                Vclips.Find(NormalizeTableToken(ImpactVclipName));
            if (Vclip && !Vclip->FoleySoundName.IsEmpty())
            {
                // weapon_vclip_play_all (0x00510670) invokes vclip_play
                // (0x00506E20) once for every authored slot. Preserve order
                // and duplicates because each invocation owns one sound.
                OutFoleySoundSetNames.Add(Vclip->FoleySoundName);
            }
        }
    }

    void ResolveRetailParticleConeBasis(
        const FVector& Axis,
        FVector& OutForward,
        FVector& OutRight,
        FVector& OutUp)
    {
        // RF 0x55C050 preserves the supplied forward magnitude except for
        // its near-vertical branch. RF (X,Y,Z) maps to Unreal (X,-Z,Y).
        if (FMath::Abs(Axis.X) < 0.0001 && FMath::Abs(Axis.Y) < 0.0001)
        {
            const double VerticalSign = Axis.Z < 0.0 ? -1.0 : 1.0;
            OutForward = FVector(0.0, 0.0, VerticalSign);
            OutRight = FVector::ForwardVector;
            OutUp = FVector(0.0, VerticalSign, 0.0);
            return;
        }

        OutForward = Axis;
        OutRight = FVector(-Axis.Y, Axis.X, 0.0);
        OutRight /= OutRight.Size();
        OutUp = FVector::CrossProduct(OutForward, OutRight);
    }

    FVector RandomUnitVectorInCone(
        FRandomStream& Stream,
        const FVector& Axis,
        const float MinimumDot)
    {
        FVector Forward;
        FVector Right;
        FVector Up;
        ResolveRetailParticleConeBasis(Axis, Forward, Right, Up);
        const float AxisComponent = Stream.FRandRange(MinimumDot, 1.0f);
        const float Azimuth = Stream.FRandRange(0.0f, 2.0f * PI);
        const float RadialComponent = FMath::Sqrt(1.0f - AxisComponent * AxisComponent);
        // Despite this helper's historical name, native 0x5597C0 does not
        // normalize the output of a basis built from a non-unit input axis.
        return Forward * AxisComponent +
            (Right * FMath::Cos(Azimuth) + Up * FMath::Sin(Azimuth)) * RadialComponent;
    }

    bool NormalizeRetailParticleEmissionDirection(
        const FVector& Direction,
        FVector& OutDirection)
    {
        const double Length = Direction.Size();
        if (!(Length > 0.0) || !FMath::IsFinite(Length))
        {
            // Inline 0x506E20 and emitter initialization 0x4CDAA0 use
            // unguarded 0x559200. Omit invalid particles instead of NaNs.
            return false;
        }
        OutDirection = Direction / Length;
        return true;
    }

    FVector ResolveExplosionGraphAxis(
        const FVector& SurfaceNormal,
        const bool bUseAuthoredInlineDirection)
    {
        // A null VClip direction supplies RF +Y to the explosion graph.
        // Graph 0x4C2790 uses 0x559300, whose zero fallback is RF +X.
        if (bUseAuthoredInlineDirection)
        {
            return FVector::UpVector;
        }
        FVector Axis;
        return NormalizeRetailParticleEmissionDirection(SurfaceNormal, Axis)
            ? Axis : FVector::ForwardVector;
    }

    void ConfigureInlineVclipEmission(
        FRedFactionWeaponParticleEmitterState& State,
        const FVector& SurfaceNormal,
        const bool bUseAuthoredInlineDirection,
        const bool bRadiusInMultiples)
    {
        State.EmissionMode = ERedFactionWeaponParticleEmissionMode::InlineVclip;
        State.bWorldAligned = true;
        State.bOverrideWorldSourceDirection = !bUseAuthoredInlineDirection;
        State.WorldSourceDirection = SurfaceNormal;
        State.bScaleSourcePosition = false;
        State.bScaleVelocity = false;
        State.bScaleLife = false;
        State.bScaleParticleRadius = bRadiusInMultiples;
        State.bCanEmit = false;
        State.bProcessPerFrame = false;
    }

    void ConfigureExplosionCentralEmission(
        FRedFactionWeaponParticleEmitterState& State,
        const FVector& GraphAxis,
        const float RandomPositionFactor,
        FRandomStream& Stream)
    {
        State.bWorldAligned = true;
        State.bOverrideWorldSourcePosition = true;
        State.bOverrideWorldSourceDirection = true;
        State.WorldSourceDirection = GraphAxis;
        State.bScaleSourcePosition = false;
        State.bScaleSpawnRadius = false;

        FVector Forward;
        FVector Right;
        FVector Up;
        ResolveRetailParticleConeBasis(GraphAxis, Forward, Right, Up);
        // 0x4C2790 replaces the authored source with graph origin plus two
        // planar samples, once per emitter, including zero/signed factors.
        const float Jitter = RandomPositionFactor * State.Scale;
        const float RightOffset = Stream.FRandRange(-Jitter, Jitter);
        const float UpOffset = Stream.FRandRange(-Jitter, Jitter);
        State.WorldSourceOffset = (Right * RightOffset + Up * UpOffset) *
            RetailUnitsToUnrealCentimeters;
    }

    void ConfigureExplosionSparkEmission(
        FRedFactionWeaponParticleEmitterState& State,
        const FVector& GraphAxis,
        FRandomStream& Stream)
    {
        State.EmissionMode = ERedFactionWeaponParticleEmissionMode::ExplosionSparks;
        State.bWorldAligned = true;
        State.bOverrideWorldSourcePosition = true;
        State.bOverrideWorldSourceDirection = true;
        State.WorldSourceOffset = FVector::ZeroVector;
        State.WorldSourceDirection = GraphAxis;
        State.bScaleLife = false;
        State.bCanEmit = false;
        State.bProcessPerFrame = false;
        // 0x4C2690 prepares one shared prototype before 0x4C2790's spark
        // loop. Radius, an overwritten initial speed, and life are sampled
        // once in that order; only radius scales here.
        State.PrototypeParticleRadius = Stream.FRandRange(
            State.Definition.MinimumParticleRadius,
            State.Definition.MaximumParticleRadius) *
            RetailUnitsToUnrealCentimeters * State.Scale;
        (void)Stream.FRandRange(
            State.Definition.MinimumVelocity,
            State.Definition.MaximumVelocity);
        State.PrototypeLifeSeconds = Stream.FRandRange(
            State.Definition.MinimumLifeSeconds,
            State.Definition.MaximumLifeSeconds);
    }

    void AdvanceRetailParticleVelocity(
        FRedFactionWeaponParticle& Particle,
        const float DeltaSeconds,
        FRandomStream& Stream)
    {
        // RF 0x4CB200 normalizes the current post-contact velocity, swirls
        // its direction, adjusts scalar speed, then applies gravity.
        const uint8 Swirliness = Particle.Swirliness & 0xF;
        if (Swirliness != 0 || Particle.bAccelerate)
        {
            float Speed = Particle.Velocity.Size();
            FVector Direction;
            if (Speed > 0.0f)
            {
                Direction = Particle.Velocity / Speed;
            }
            else
            {
                // RF 0x5593B0 returns 1 and writes RF +X for zero length.
                // RF +X maps to Unreal +X; velocity is stored in cm/s here.
                Direction = FVector::ForwardVector;
                Speed = RetailUnitsToUnrealCentimeters;
            }
            if (Swirliness != 0)
            {
                const float ConeScale = static_cast<float>(Swirliness) / 64.0f;
                Direction = RandomUnitVectorInCone(
                    Stream, Direction, 1.0f - ConeScale * ConeScale);
            }
            if (Particle.bAccelerate)
            {
                // Negative results reverse direction; RF does not clamp.
                Speed += Particle.Acceleration * DeltaSeconds;
            }
            Particle.Velocity = Direction * Speed;
        }
        if (Particle.bGravity)
        {
            Particle.Velocity.Z -=
                Particle.GravityScale * RetailGravityCentimetersPerSecondSquared * DeltaSeconds;
        }
    }

    void ApplyRetailParticleWind(
        const FRedFactionLevelPushRegion& Region,
        const FVector& LocalPoint,
        const FTransform& LevelTransform,
        const bool bContactThisFrame,
        const float DeltaSeconds,
        FRandomStream& Stream,
        FVector& Velocity)
    {
        const bool bContactOnly = (Region.RawFlags & 2) != 0;
        if (bContactOnly && !bContactThisFrame) return;

        FVector Direction = Region.Orientation.Forward;
        const uint8 Jitter = (Region.RawFlags >> 16) & 0xF;
        if (Jitter != 0)
        {
            // RF's jitter branch uses the region axis even for radial regions.
            const float ConeScale = static_cast<float>(Jitter) / 64.0f;
            Direction = RandomUnitVectorInCone(Stream, Region.Orientation.Forward,
                1.0f - ConeScale * ConeScale);
        }
        else if ((Region.RawFlags & 0x10) != 0)
        {
            const FVector Offset = LocalPoint - Region.Position;
            const double Length = Offset.Size();
            // Native normalization is undefined at the exact radial center.
            // Omit that invalid force rather than introducing NaNs or an axis.
            if (!(Length > 0.0)) return;
            Direction = Offset / Length;
        }
        Direction = LevelTransform.TransformVectorNoScale(Direction);
        const float Strength = Region.StrengthSourceUnits * RetailUnitsToUnrealCentimeters;
        if (bContactOnly)
        {
            const float AxialSpeed = FVector::DotProduct(Velocity, Direction);
            Velocity = Velocity - Direction * AxialSpeed +
                Direction * FMath::Min(Strength, AxialSpeed + Strength);
        }
        else
        {
            Velocity += Direction * Strength * DeltaSeconds;
        }
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponEmitterTableTest,
    "UnrealRed.Weapon.ParticleEmitterTable",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponEmitterTableTest::RunTest(const FString& Parameters)
{
    FRedFactionTableDocument Document;
    FRedFactionTableSection& Section = Document.Sections.AddDefaulted_GetRef();
    auto AddEntry = [&Section](const TCHAR* Name, const TCHAR* Value)
    {
        FRedFactionTableEntry& Entry = Section.Entries.AddDefaulted_GetRef();
        Entry.Name = Name;
        Entry.Value = Value;
    };
    AddEntry(TEXT("$Name"), TEXT("\"missile\""));
    AddEntry(TEXT("$pos"), TEXT("<0,0,-0.5>"));
    AddEntry(TEXT("$dir"), TEXT("<0,0,-1>"));
    AddEntry(TEXT("$dir_rand"), TEXT("-1"));
    AddEntry(TEXT("$min_vel"), TEXT("0"));
    AddEntry(TEXT("$max_vel"), TEXT("0.25"));
    AddEntry(TEXT("$spawn_radius"), TEXT("0"));
    AddEntry(TEXT("$min_spawn_delay"), TEXT("0"));
    AddEntry(TEXT("$max_spawn_delay"), TEXT("0"));
    AddEntry(TEXT("$emitter_flags"), TEXT("\"immediate, continuous, dirdepend, dont_move_with_parent, accel_with_parent\""));
    AddEntry(TEXT("$initially_on"), TEXT("yes"));
    AddEntry(TEXT("$alternate_states"), TEXT("yes"));
    AddEntry(TEXT("$on_time"), TEXT("1.0"));
    AddEntry(TEXT("$on_time_variance"), TEXT("0.25"));
    AddEntry(TEXT("$off_time"), TEXT("1.8"));
    AddEntry(TEXT("$off_time_variance"), TEXT("0.5"));
    AddEntry(TEXT("$min_life_secs"), TEXT("0.6"));
    AddEntry(TEXT("$max_life_secs"), TEXT("1.3"));
    AddEntry(TEXT("$min_pradius"), TEXT("0.25"));
    AddEntry(TEXT("$max_pradius"), TEXT("0.5"));
    AddEntry(TEXT("$growth_rate"), TEXT("0.5"));
    AddEntry(TEXT("$acceleration"), TEXT("0"));
    AddEntry(TEXT("$gravity_scale"), TEXT("-0.05"));
    AddEntry(TEXT("$bitmap"), TEXT("\"smoketest.tga\""));
    AddEntry(TEXT("$particle color"), TEXT("{255,255,255,64}"));
    AddEntry(TEXT("$particle color dest"), TEXT("{255,255,255,0}"));
    AddEntry(TEXT("$particle flags"), TEXT("\"gravity, accelerate, clr_change, collide, collide_and_die, explode, glow, loop, hold_last_frame, no_z_check, vel_stretch\""));
    AddEntry(TEXT("$age_pct_to_finish_vbm"), TEXT("0.333"));
    AddEntry(TEXT("$bounciness"), TEXT("8"));
    AddEntry(TEXT("$stickiness"), TEXT("8"));

    TMap<FString, FRedFactionWeaponParticleEmitterDefinition> Definitions;
    FString Error;
    if (!TestTrue(TEXT("The decoded emitter parser accepts the missile record"),
            ParseEmitterDefinitions(Document, Definitions, Error)))
    {
        AddError(Error);
        return false;
    }
    const FRedFactionWeaponParticleEmitterDefinition* Definition = Definitions.Find(TEXT("missile"));
    if (!TestNotNull(TEXT("The missile emitter is indexed case-insensitively"), Definition))
    {
        return false;
    }

    TestEqual(TEXT("The source-space tail offset is retained"), Definition->SourcePosition, FVector(0.0, 0.0, -0.5));
    TestTrue(TEXT("The immediate emitter flag is retained"), Definition->bImmediate);
    TestTrue(TEXT("The continuous emitter flag is retained"), Definition->bContinuous);
    TestTrue(TEXT("The direction-dependent emitter flag is retained"), Definition->bDirectionDependent);
    TestTrue(TEXT("The initially-on state is retained"), Definition->bInitiallyOn);
    TestTrue(TEXT("The alternate-state flag is retained"), Definition->bAlternateStates);
    TestEqual(TEXT("The alternate on-time is retained"), Definition->OnTimeSeconds, 1.0f);
    TestEqual(TEXT("The alternate off-time variance is retained"), Definition->OffTimeVarianceSeconds, 0.5f);
    TestTrue(TEXT("The detached-parent emitter flag is retained"), Definition->bDontMoveWithParent);
    TestTrue(TEXT("The inherited-parent velocity flag is retained"), Definition->bAccelerateWithParent);
    TestEqual(TEXT("The maximum particle life is retained"), Definition->MaximumLifeSeconds, 1.3f);
    TestEqual(TEXT("The smoke alpha is normalized"), Definition->StartColor.A, 64.0f / 255.0f);
    TestTrue(TEXT("The color-change particle flag is retained"), Definition->bColorChange);
    TestTrue(TEXT("The gravity particle flag is retained"), Definition->bGravity);
    TestTrue(TEXT("The acceleration particle flag is retained"), Definition->bAccelerate);
    TestTrue(TEXT("The collision particle flag is retained"), Definition->bCollide);
    TestTrue(TEXT("The collide-and-die particle flag is retained"), Definition->bCollideAndDie);
    TestTrue(TEXT("The collision explosion particle flag is retained"), Definition->bExplodeOnCollision);
    TestTrue(TEXT("The additive glow particle flag is retained"), Definition->bGlow);
    TestTrue(TEXT("The looping bitmap particle flag is retained"), Definition->bLoopBitmap);
    TestTrue(TEXT("The hold-last-frame particle flag is retained"), Definition->bHoldLastBitmapFrame);
    TestTrue(TEXT("The no-depth particle flag is retained"), Definition->bNoDepthCheck);
    TestTrue(TEXT("The velocity-stretch particle flag is retained"), Definition->bVelocityStretch);
    TestEqual(TEXT("The VBM completion fraction is retained"), Definition->AgePercentToFinishVbm, 0.333f);
    TestEqual(TEXT("The encoded bounciness nibble is retained"), Definition->Bounciness, uint8{8});
    TestEqual(TEXT("The encoded stickiness nibble is retained"), Definition->Stickiness, uint8{8});
    TestTrue(TEXT("A continuous emitter bypasses an unexpired spawn timer"),
        ShouldSpawnEmitterOnProcess(true, 0, 10000));
    TestFalse(TEXT("A non-continuous emitter waits for its spawn timer"),
        ShouldSpawnEmitterOnProcess(false, 90, 100));
    return TestTrue(TEXT("A non-continuous emitter fires when its timer expires"),
        ShouldSpawnEmitterOnProcess(false, 100, 100));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponParticleLifecycleTest,
    "UnrealRed.Weapon.ParticleLifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponParticleLifecycleTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("RF scales an inline vclip's particle count before the integer loop"),
        ResolveInlineVclipParticleCount(85, 0.25f), 22);
    TestEqual(TEXT("RF decodes bounciness as nibble divided by sixteen"),
        DecodeRetailParticleBounciness(8), 0.5f);
    TestEqual(TEXT("RF squares the decoded stickiness nibble"),
        DecodeRetailParticleStickiness(8), 0.25f);
    TestEqual(TEXT("RF clamps short alternate states to one tenth of a second"),
        ClampRetailAlternateStateDuration(-0.5f), 0.1f);
    TestEqual(TEXT("RF color change squares normalized particle age"),
        ResolveRetailParticleColorAlpha(0.5f, 1.0f), 0.25f);
    TestEqual(TEXT("A static particle bitmap always selects frame zero"),
        ResolveRetailParticleBitmapFrameIndex(0.8f, 1.0f, 1, false, false, 1.0f), 0);
    TestEqual(TEXT("Ordinary VBM playback rounds normalized age to the nearest frame"),
        ResolveRetailParticleBitmapFrameIndex(0.5f, 1.0f, 3, false, false, 1.0f), 2);
    TestEqual(TEXT("Ordinary VBM playback clamps at the last frame"),
        ResolveRetailParticleBitmapFrameIndex(1.0f, 1.0f, 3, false, false, 1.0f), 2);
    TestEqual(TEXT("Hold-last playback reaches the last frame at its authored life fraction"),
        ResolveRetailParticleBitmapFrameIndex(0.333f, 1.0f, 3, false, true, 0.333f), 2);
    TestEqual(TEXT("Loop playback uses RF's fractional-age fifteen-frame clock"),
        ResolveRetailParticleBitmapFrameIndex(1.95f, 4.0f, 26, true, false, 1.0f), 1);
    TestEqual(TEXT("Loop playback restarts from frame zero at an integral age"),
        ResolveRetailParticleBitmapFrameIndex(2.0f, 4.0f, 26, true, false, 1.0f), 0);

    float ElapsedSeconds = 0.75f;
    TestFalse(TEXT("An alternate state remains active before its sampled duration"),
        AdvanceRetailAlternateState(true, 0.125f, 1.0f, ElapsedSeconds));
    TestTrue(TEXT("An alternate state toggles when its sampled duration is reached"),
        AdvanceRetailAlternateState(true, 0.125f, 1.0f, ElapsedSeconds));
    TestEqual(TEXT("RF discards alternate-state frame overshoot"), ElapsedSeconds, 0.0f);

    const FVector CollisionVelocity = ResolveRetailParticleCollisionVelocity(
        FVector(4.0f, 2.0f, -8.0f),
        FVector::UpVector,
        FVector::UpVector,
        DecodeRetailParticleBounciness(8),
        DecodeRetailParticleStickiness(8),
        0.001f);
    TestEqual(TEXT("Stickiness damps only tangential collision velocity"),
        FVector(CollisionVelocity.X, CollisionVelocity.Y, 0.0f),
        FVector(3.0f, 1.5f, 0.0f));
    TestEqual(TEXT("Bounciness reverses and scales normal collision velocity"),
        static_cast<double>(CollisionVelocity.Z),
        4.0);

    FRandomStream ConeStream(0x5246);
    for (int32 SampleIndex = 0; SampleIndex < 64; ++SampleIndex)
    {
        const FVector Sample = RandomUnitVectorInCone(ConeStream, FVector::ForwardVector, 0.8f);
        TestTrue(TEXT("RF direction randomness produces a unit cone vector"), Sample.IsUnit(UE_KINDA_SMALL_NUMBER));
        TestTrue(TEXT("RF direction randomness respects its minimum-dot bound"),
            FVector::DotProduct(Sample, FVector::ForwardVector) >= 0.8f - UE_KINDA_SMALL_NUMBER);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponExplosionTableTest,
    "UnrealRed.Weapon.ExplosionEmitterGraph",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponExplosionTableTest::RunTest(const FString& Parameters)
{
    FRedFactionTableDocument VclipDocument;
    FRedFactionTableSection& VclipSection = VclipDocument.Sections.AddDefaulted_GetRef();
    VclipSection.Entries = {
        {TEXT("$Name"), TEXT("\"rocket_impact\"")},
        {TEXT("$Flags"), TEXT("(\"code_explode\")")},
        {TEXT("$Damage"), TEXT("20")},
        {TEXT("$Explosion Name"), TEXT("\"rocket hit\"")},
        {TEXT("$Foley Sound"), TEXT("\"Medium Explosion\"")},
        {TEXT("$Name"), TEXT("\"bloodsplat\"")},
        {TEXT("$particle count"), TEXT("85")},
        {TEXT("$pos"), TEXT("<0,0,0>")},
        {TEXT("$dir"), TEXT("<0,0,1>")},
        {TEXT("$dir_rand"), TEXT("0.5")},
        {TEXT("$min_vel"), TEXT("0.8")},
        {TEXT("$max_vel"), TEXT("1.3")},
        {TEXT("$min_life_secs"), TEXT("0.5")},
        {TEXT("$max_life_secs"), TEXT("1")},
        {TEXT("$min_pradius"), TEXT("0.01")},
        {TEXT("$max_pradius"), TEXT("0.03")},
        {TEXT("$gravity_scale"), TEXT("0.25")},
        {TEXT("$bitmap"), TEXT("\"bloodsplat-drop.tga\"")},
        {TEXT("$particle color"), TEXT("{127,127,127,255}")},
        {TEXT("$particle flags"), TEXT("\"gravity, explode\"")},
        {TEXT("$stickiness"), TEXT("30")},
    };

    FRedFactionTableDocument ExplosionDocument;
    FRedFactionTableSection& ExplosionSection = ExplosionDocument.Sections.AddDefaulted_GetRef();
    ExplosionSection.Entries = {
        {TEXT("$Name"), TEXT("\"rocket hit\"")},
        {TEXT("$Explosion_Play_Time"), TEXT("2.0")},
        {TEXT("+Central_Emitter"), TEXT("\"explosion main part 3\"")},
        {TEXT("+process_per_frame"), TEXT("yes")},
        {TEXT("+min_size_before_use"), TEXT("0")},
        {TEXT("+play_time_factor"), TEXT("0.05")},
        {TEXT("+Central_Emitter"), TEXT("\"explosion flare\"")},
        {TEXT("+process_per_frame"), TEXT("no")},
        {TEXT("+min_size_before_use"), TEXT("1")},
        {TEXT("$Sparks_Emitter"), TEXT("\"explosion random bits 2\"")},
        {TEXT("+number"), TEXT("20")},
    };

    TMap<FString, FRedFactionImpactVclipDefinition> Vclips;
    TMap<FString, FRedFactionExplosionDefinition> Explosions;
    FString Error;
    TestTrue(TEXT("The vclip table resolves code_explode metadata"),
        ParseImpactVclipDefinitions(VclipDocument, Vclips, Error));
    TestTrue(TEXT("The explosion table resolves the emitter graph"),
        ParseExplosionDefinitions(ExplosionDocument, Explosions, Error));

    const FRedFactionImpactVclipDefinition* Vclip = Vclips.Find(TEXT("rocket_impact"));
    const FRedFactionImpactVclipDefinition* Bloodsplat = Vclips.Find(TEXT("bloodsplat"));
    const FRedFactionExplosionDefinition* Explosion = Explosions.Find(TEXT("rocket hit"));
    if (!TestNotNull(TEXT("The impact vclip is indexed"), Vclip) ||
        !TestNotNull(TEXT("The inline bloodsplat vclip is indexed"), Bloodsplat) ||
        !TestNotNull(TEXT("The explosion graph is indexed"), Explosion))
    {
        return false;
    }

    TestTrue(TEXT("The vclip retains code_explode"), Vclip->bCodeExplode);
    TestEqual(TEXT("The vclip retains damage per meter of effect radius"), Vclip->DamagePerMeterRadius, 20.0f);
    TestEqual(TEXT("The vclip points to its explosion graph"), Vclip->ExplosionName, FString(TEXT("rocket hit")));
    TestEqual(TEXT("The vclip retains its Foley sound set"), Vclip->FoleySoundName, FString(TEXT("Medium Explosion")));
    TestEqual(TEXT("The inline vclip retains its authored count"), Bloodsplat->InlineParticleCount, 85);
    TestEqual(TEXT("The inline vclip retains its bitmap"),
        Bloodsplat->InlineEmitterDefinition.BitmapName, FString(TEXT("bloodsplat-drop.tga")));
    TestEqual(TEXT("The inline vclip retains its gravity"),
        Bloodsplat->InlineEmitterDefinition.GravityScale, 0.25f);
    TestTrue(TEXT("The inline vclip retains gravity and collision-explosion flags"),
        Bloodsplat->InlineEmitterDefinition.bGravity &&
        Bloodsplat->InlineEmitterDefinition.bExplodeOnCollision);
    TestEqual(TEXT("RF stores stickiness in a four-bit field"),
        Bloodsplat->InlineEmitterDefinition.Stickiness, uint8{14});
    TestEqual(TEXT("The graph retains both central emitters"), Explosion->CentralEmitters.Num(), 2);
    TestEqual(TEXT("The sparks count is retained"), Explosion->SparksCount, 20);
    TestTrue(TEXT("A 1.5-scale rocket processes the main emitter before 75 ms"),
        IsExplosionEmitterProcessWindowOpen(Explosion->CentralEmitters[0], 1.5f, 0.074f));
    TestFalse(TEXT("The same process window closes at 75 ms"),
        IsExplosionEmitterProcessWindowOpen(Explosion->CentralEmitters[0], 1.5f, 0.075f));
    return TestFalse(TEXT("A one-shot central emitter is not processed per frame"),
        IsExplosionEmitterProcessWindowOpen(Explosion->CentralEmitters[1], 1.5f, 0.0f));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponImpactFoleyRoutingTest,
    "UnrealRed.Weapon.ImpactFoleyRouting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponImpactFoleyRoutingTest::RunTest(const FString& Parameters)
{
    FRedFactionTableDocument Document;
    FRedFactionTableSection& Section = Document.Sections.AddDefaulted_GetRef();
    Section.Entries = {
        {TEXT("$Name"), TEXT("\"rocket_impact\"")},
        {TEXT("$Flags"), TEXT("(\"code_explode\")")},
        {TEXT("$Explosion Name"), TEXT("\"rocket hit\"")},
        {TEXT("$Foley Sound"), TEXT("\"Medium Explosion\"")},
        {TEXT("$Name"), TEXT("\"rail_rifle_hit\"")},
        {TEXT("$VFX Filename"), TEXT("\"railriflehit.VFX\"")},
        {TEXT("$VFX Radius"), TEXT("10.0")},
        {TEXT("$Foley Sound"), TEXT("\"Rail Rifle Hit\"")},
        {TEXT("$Name"), TEXT("\"bullet_splash\"")},
        {TEXT("$Flags"), TEXT("(\"liquid_surface\")")},
        {TEXT("$VFX Filename"), TEXT("\"WaterRipple01.VFX\"")},
        {TEXT("$VFX Radius"), TEXT("3.0")},
        {TEXT("$Foley Sound"), TEXT("\"Bullet Splash\"")},
        {TEXT("$Name"), TEXT("\"silent_impact\"")},
        {TEXT("$Flags"), TEXT("(\"code_explode\")")},
        {TEXT("$Explosion Name"), TEXT("\"generic\"")},
        {TEXT("$Foley Sound"), TEXT("\"\"")},
    };

    TMap<FString, FRedFactionImpactVclipDefinition> Vclips;
    FString Error;
    if (!TestTrue(TEXT("The synthetic impact-vclip Foley table decodes"),
            ParseImpactVclipDefinitions(Document, Vclips, Error)))
    {
        AddError(Error);
        return false;
    }

    const TArray<FString> RequestedVclips = {
        TEXT("rail_rifle_hit"),
        TEXT("silent_impact"),
        TEXT("ROCKET_IMPACT"),
        TEXT("missing_impact"),
        TEXT("rocket_impact"),
    };
    TArray<FString> FoleySoundSets;
    ResolveImpactVclipFoleySoundSets(RequestedVclips, Vclips, FoleySoundSets);

    const FRedFactionImpactVclipDefinition* RailRifle = Vclips.Find(TEXT("rail_rifle_hit"));
    const FRedFactionImpactVclipDefinition* BulletSplash = Vclips.Find(TEXT("bullet_splash"));
    if (!TestNotNull(TEXT("The direct-VFX impact is retained"), RailRifle) ||
        !TestNotNull(TEXT("The liquid-surface impact is retained"), BulletSplash))
    {
        return false;
    }
    TestEqual(TEXT("Direct impact VFX filename is retained"),
        RailRifle->VfxFileName, FString(TEXT("railriflehit.VFX")));
    TestEqual(TEXT("Direct impact VFX radius is retained"), RailRifle->VfxRadius, 10.0f);
    TestTrue(TEXT("The liquid_surface vclip flag is retained"), BulletSplash->bLiquidSurface);
    TestEqual(TEXT("The liquid ripple VFX filename is retained"),
        BulletSplash->VfxFileName, FString(TEXT("WaterRipple01.VFX")));

    if (!TestEqual(TEXT("Only authored, resolved Foley sets are dispatched"), FoleySoundSets.Num(), 3))
    {
        return false;
    }
    TestEqual(TEXT("Non-code VFX impacts still dispatch their Foley set"),
        FoleySoundSets[0], FString(TEXT("Rail Rifle Hit")));
    TestEqual(TEXT("Impact-vclip lookup is case-insensitive"),
        FoleySoundSets[1], FString(TEXT("Medium Explosion")));
    return TestEqual(TEXT("Repeated vclip slots preserve independent Foley dispatches"),
        FoleySoundSets[2], FString(TEXT("Medium Explosion")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponRetailParticleTablesTest,
    "UnrealRed.Weapon.RetailParticleTables",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponRetailParticleTablesTest::RunTest(const FString& Parameters)
{
    auto LoadRetailDocument = [this](
        const TCHAR* FileName,
        FRedFactionTableDocument& OutDocument) -> bool
    {
        const FString Path = FPaths::Combine(
            FPaths::ProjectDir(),
            TEXT("extractedvpp/tables.vpp"),
            FileName);
        FString Text;
        if (!FFileHelper::LoadFileToString(Text, *Path))
        {
            AddInfo(FString::Printf(
                TEXT("Extracted %s is unavailable; portable synthetic particle coverage remains active."),
                FileName));
            return false;
        }

        FString Error;
        if (!URedFactionImportLibrary::ParseTableText(FileName, Text, OutDocument, Error))
        {
            AddError(Error);
            return false;
        }
        return true;
    };

    FRedFactionTableDocument EmitterDocument;
    FRedFactionTableDocument VclipDocument;
    FRedFactionTableDocument ExplosionDocument;
    const bool bHasEmitterTable = LoadRetailDocument(TEXT("emitters.tbl"), EmitterDocument);
    const bool bHasVclipTable = LoadRetailDocument(TEXT("vclip.tbl"), VclipDocument);
    const bool bHasExplosionTable = LoadRetailDocument(TEXT("explosion.tbl"), ExplosionDocument);
    if (!bHasEmitterTable || !bHasVclipTable || !bHasExplosionTable)
    {
        return !HasAnyErrors();
    }

    TMap<FString, FRedFactionWeaponParticleEmitterDefinition> Emitters;
    TMap<FString, FRedFactionImpactVclipDefinition> Vclips;
    TMap<FString, FRedFactionExplosionDefinition> Explosions;
    FString Error;
    if (!TestTrue(TEXT("The stock emitter table decodes"),
            ParseEmitterDefinitions(EmitterDocument, Emitters, Error)) ||
        !TestTrue(TEXT("The stock impact-vclip table decodes"),
            ParseImpactVclipDefinitions(VclipDocument, Vclips, Error)) ||
        !TestTrue(TEXT("The stock explosion table decodes"),
            ParseExplosionDefinitions(ExplosionDocument, Explosions, Error)))
    {
        AddError(Error);
        return false;
    }

    const FRedFactionWeaponParticleEmitterDefinition* Missile = Emitters.Find(TEXT("missile"));
    const FRedFactionWeaponParticleEmitterDefinition* PlayerBreath = Emitters.Find(TEXT("player breath"));
    const FRedFactionWeaponParticleEmitterDefinition* SlimeDrool = Emitters.Find(TEXT("slime drool"));
    const FRedFactionWeaponParticleEmitterDefinition* Flame = Emitters.Find(TEXT("youfired"));
    const FRedFactionWeaponParticleEmitterDefinition* MultiplayerFlame = Emitters.Find(TEXT("youfired_multi"));
    const FRedFactionWeaponParticleEmitterDefinition* GeomodDrillerSmoke =
        Emitters.Find(TEXT("geomod smoke in driller"));
    const FRedFactionWeaponParticleEmitterDefinition* ExplosionMainPart2 =
        Emitters.Find(TEXT("explosion main part 2"));
    const FRedFactionWeaponParticleEmitterDefinition* GunHitCenter =
        Emitters.Find(TEXT("gun hit center"));
    const FRedFactionImpactVclipDefinition* RocketImpact = Vclips.Find(TEXT("rocket_impact"));
    const FRedFactionImpactVclipDefinition* RailRifleImpact = Vclips.Find(TEXT("rail_rifle_hit"));
    const FRedFactionImpactVclipDefinition* GunImpact = Vclips.Find(TEXT("fgate"));
    const FRedFactionImpactVclipDefinition* SmallGunImpact = Vclips.Find(TEXT("fgate_lilspark"));
    const FRedFactionImpactVclipDefinition* BigGunImpact = Vclips.Find(TEXT("fgate_bigspark"));
    const FRedFactionImpactVclipDefinition* BulletSplash = Vclips.Find(TEXT("bullet_splash"));
    const FRedFactionImpactVclipDefinition* SmallWaterSplash =
        Vclips.Find(TEXT("water_splash_small"));
    const FRedFactionImpactVclipDefinition* Bloodsplat = Vclips.Find(TEXT("bloodsplat"));
    const FRedFactionExplosionDefinition* RocketHit = Explosions.Find(TEXT("rocket hit"));
    const FRedFactionExplosionDefinition* GunHit = Explosions.Find(TEXT("fgate"));
    const FRedFactionExplosionDefinition* SmallGunHit = Explosions.Find(TEXT("fgate_lilspark"));
    const FRedFactionExplosionDefinition* BigGunHit = Explosions.Find(TEXT("fgate_bigspark"));
    if (!TestNotNull(TEXT("The stock missile trail is indexed"), Missile) ||
        !TestNotNull(TEXT("The stock alternating breath emitter is indexed"), PlayerBreath) ||
        !TestNotNull(TEXT("The stock alternating slime emitter is indexed"), SlimeDrool) ||
        !TestNotNull(TEXT("The stock flame collision emitter is indexed"), Flame) ||
        !TestNotNull(TEXT("The stock inherited-velocity flame emitter is indexed"), MultiplayerFlame) ||
        !TestNotNull(TEXT("The stock no-depth GeoMod smoke emitter is indexed"), GeomodDrillerSmoke) ||
        !TestNotNull(TEXT("The stock hold-last explosion emitter is indexed"), ExplosionMainPart2) ||
        !TestNotNull(TEXT("The stock animated gun-hit center emitter is indexed"), GunHitCenter) ||
        !TestNotNull(TEXT("The stock rocket_impact vclip is indexed"), RocketImpact) ||
        !TestNotNull(TEXT("The stock rail_rifle_hit vclip is indexed"), RailRifleImpact) ||
        !TestNotNull(TEXT("The stock FGate bullet-impact vclip is indexed"), GunImpact) ||
        !TestNotNull(TEXT("The stock small bullet-impact vclip is indexed"), SmallGunImpact) ||
        !TestNotNull(TEXT("The stock big bullet-impact vclip is indexed"), BigGunImpact) ||
        !TestNotNull(TEXT("The stock bullet-splash vclip is indexed"), BulletSplash) ||
        !TestNotNull(TEXT("The stock small water-splash vclip is indexed"), SmallWaterSplash) ||
        !TestNotNull(TEXT("The stock inline bloodsplat vclip is indexed"), Bloodsplat) ||
        !TestNotNull(TEXT("The stock rocket hit graph is indexed"), RocketHit) ||
        !TestNotNull(TEXT("The stock FGate bullet-impact graph is indexed"), GunHit) ||
        !TestNotNull(TEXT("The stock small bullet-impact graph is indexed"), SmallGunHit) ||
        !TestNotNull(TEXT("The stock big bullet-impact graph is indexed"), BigGunHit))
    {
        return false;
    }

    TestTrue(TEXT("The stock missile trail is immediate and continuous"),
        Missile->bImmediate && Missile->bContinuous && Missile->bInitiallyOn);
    TestEqual(TEXT("The stock missile trail uses smoketest.tga"),
        Missile->BitmapName, FString(TEXT("smoketest.tga")));
    TestEqual(TEXT("The stock missile trail fades from alpha 64"),
        Missile->StartColor.A, 64.0f / 255.0f);
    TestTrue(TEXT("The stock breath emitter alternates from its initially-on state"),
        PlayerBreath->bAlternateStates && PlayerBreath->bInitiallyOn);
    TestFalse(TEXT("The stock breath emitter does not apply its acceleration scalar without the flag"),
        PlayerBreath->bAccelerate);
    TestEqual(TEXT("The stock breath emitter remains on for one second"),
        PlayerBreath->OnTimeSeconds, 1.0f);
    TestEqual(TEXT("The stock breath emitter remains off for 1.8 seconds"),
        PlayerBreath->OffTimeSeconds, 1.8f);
    TestTrue(TEXT("The stock slime particle retains collision fragmentation"),
        SlimeDrool->bExplodeOnCollision);
    TestEqual(TEXT("The stock slime particle retains bounciness four"),
        SlimeDrool->Bounciness, uint8{4});
    TestEqual(TEXT("The stock slime particle retains stickiness seven"),
        SlimeDrool->Stickiness, uint8{7});
    TestTrue(TEXT("The stock flame emitter collides and remains detached from parent movement"),
        Flame->bCollide && Flame->bDontMoveWithParent);
    TestTrue(TEXT("The stock flame emitter applies authored acceleration"), Flame->bAccelerate);
    TestTrue(TEXT("The multiplayer flame emitter adds parent velocity"),
        MultiplayerFlame->bAccelerateWithParent);
    TestTrue(TEXT("The stock GeoMod driller smoke bypasses the z-buffer check"),
        GeomodDrillerSmoke->bNoDepthCheck);
    TestTrue(TEXT("The stock explosion emitter retains hold-last playback and glow"),
        ExplosionMainPart2->bHoldLastBitmapFrame && ExplosionMainPart2->bGlow);
    TestEqual(TEXT("The stock hold-last emitter reaches its bitmap at one third of life"),
        ExplosionMainPart2->AgePercentToFinishVbm, 0.333f);
    TestTrue(TEXT("The stock gun-hit center uses additive glow"), GunHitCenter->bGlow);
    TestEqual(TEXT("The stock gun-hit center retains its three-frame VBM source"),
        GunHitCenter->BitmapName, FString(TEXT("HEAP.vbm")));
    TestTrue(TEXT("The stock rocket impact dispatches code_explode"), RocketImpact->bCodeExplode);
    TestEqual(TEXT("The stock rocket impact selects rocket hit"),
        RocketImpact->ExplosionName, FString(TEXT("rocket hit")));
    TestEqual(TEXT("The stock Rocket impact routes Medium Explosion Foley"),
        RocketImpact->FoleySoundName, FString(TEXT("Medium Explosion")));
    TestFalse(TEXT("The stock Rail Rifle impact does not require code_explode"),
        RailRifleImpact->bCodeExplode);
    TestEqual(TEXT("The stock Rail Rifle impact retains its independent Foley set"),
        RailRifleImpact->FoleySoundName, FString(TEXT("Rail Rifle Hit")));
    TestEqual(TEXT("The stock Rail Rifle direct VFX filename is retained"),
        RailRifleImpact->VfxFileName, FString(TEXT("railriflehit.VFX")));
    TestTrue(TEXT("The stock bullet splash remains liquid-surface-only"),
        BulletSplash->bLiquidSurface);
    TestEqual(TEXT("The stock bullet splash selects the ripple mesh"),
        BulletSplash->VfxFileName, FString(TEXT("WaterRipple01.VFX")));
    TestTrue(TEXT("The stock small water splash remains liquid-surface-only"),
        SmallWaterSplash->bLiquidSurface);
    TestEqual(TEXT("The stock small water splash selects the ripple mesh"),
        SmallWaterSplash->VfxFileName, FString(TEXT("WaterRipple01.VFX")));
    TestEqual(TEXT("The stock small water splash retains its authored VFX radius"),
        SmallWaterSplash->VfxRadius, 3.0f);
    TestEqual(TEXT("The stock small water splash routes its authored Foley set"),
        SmallWaterSplash->FoleySoundName,
        FString(TEXT("Small Water Splash")));
    TestEqual(TEXT("The stock bloodsplat vclip retains 85 authored particles"),
        Bloodsplat->InlineParticleCount, 85);
    TestEqual(TEXT("The stock bloodsplat vclip retains its drop bitmap"),
        Bloodsplat->InlineEmitterDefinition.BitmapName,
        FString(TEXT("bloodsplat-drop.tga")));
    TestEqual(TEXT("The stock bloodsplat vclip retains its direction cone"),
        Bloodsplat->InlineEmitterDefinition.DirectionRandomness, 0.5f);
    TestTrue(TEXT("The stock bloodsplat vclip retains gravity and contact explosion"),
        Bloodsplat->InlineEmitterDefinition.bGravity &&
        Bloodsplat->InlineEmitterDefinition.bExplodeOnCollision);
    TestEqual(TEXT("A quarter-scale stock bloodsplat emits twenty-two drops"),
        ResolveInlineVclipParticleCount(Bloodsplat->InlineParticleCount, 0.25f), 22);
    TestTrue(TEXT("The stock handgun/assault bullet impact dispatches code_explode"),
        GunImpact->bCodeExplode);
    TestEqual(TEXT("The stock handgun/assault bullet impact selects FGate"),
        GunImpact->ExplosionName, FString(TEXT("FGatE")));
    TestTrue(TEXT("The stock SMG bullet impact dispatches code_explode"),
        SmallGunImpact->bCodeExplode);
    TestEqual(TEXT("The stock SMG bullet impact selects its small-spark graph"),
        SmallGunImpact->ExplosionName, FString(TEXT("FGatE_lilspark")));
    TestTrue(TEXT("The stock precision/heavy bullet impact dispatches code_explode"),
        BigGunImpact->bCodeExplode);
    TestEqual(TEXT("The stock precision/heavy bullet impact selects its big-spark graph"),
        BigGunImpact->ExplosionName, FString(TEXT("FGatE_bigspark")));
    TestEqual(TEXT("The stock bullet-impact graph emits ten sparks"), GunHit->SparksCount, 10);
    TestEqual(TEXT("The stock small bullet-impact graph emits five sparks"), SmallGunHit->SparksCount, 5);
    TestEqual(TEXT("The stock big bullet-impact graph emits fifteen sparks"), BigGunHit->SparksCount, 15);
    TestNotNull(TEXT("The stock bullet-impact center emitter resolves"),
        Emitters.Find(NormalizeTableToken(GunHit->CentralEmitters[0].EmitterName)));
    TestNotNull(TEXT("The stock bullet-impact sparks emitter resolves"),
        Emitters.Find(NormalizeTableToken(GunHit->SparksEmitterName)));
    TestEqual(TEXT("The stock rocket graph owns six central emitters"),
        RocketHit->CentralEmitters.Num(), RetailMaximumExplosionCentralEmitters);
    TestEqual(TEXT("The stock rocket graph lasts two seconds"),
        RocketHit->PlayTimeSeconds, 2.0f);
    TestEqual(TEXT("The stock rocket graph requests twenty sparks"),
        RocketHit->SparksCount, 20);

    for (const FRedFactionExplosionEmitterBinding& Binding : RocketHit->CentralEmitters)
    {
        TestNotNull(
            *FString::Printf(TEXT("Central emitter '%s' resolves"), *Binding.EmitterName),
            Emitters.Find(NormalizeTableToken(Binding.EmitterName)));
    }

    TestEqual(TEXT("The stock graph retains its exact sparks identifier"),
        RocketHit->SparksEmitterName, FString(TEXT("explosion random bits 2")));
    TestNull(TEXT("The retail sparks identifier is intentionally unresolved rather than aliased"),
        Emitters.Find(NormalizeTableToken(RocketHit->SparksEmitterName)));

    FRedFactionExplosionEmitterBinding DefaultWindowBinding;
    DefaultWindowBinding.bProcessPerFrame = true;
    TestTrue(TEXT("An omitted binding window inherits the graph lifetime"),
        IsExplosionEmitterProcessWindowOpen(DefaultWindowBinding, 1.5f, 1.999f, 2.0f));
    return TestFalse(TEXT("An inherited binding window closes with the graph"),
        IsExplosionEmitterProcessWindowOpen(DefaultWindowBinding, 1.5f, 2.0f, 2.0f));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponParticleMaterialOnlyPipelineTransitionTest,
    "UnrealRed.Graphics.WeaponParticleMaterialOnlyPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponParticleMaterialOnlyPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    TStrongObjectPtr<URedFactionPBRMaterialLibrary> Library(
        LoadObject<URedFactionPBRMaterialLibrary>(
            nullptr,
            TEXT("/Game/RedFaction/PBR/Data/DA_RFPBRMaterialLibrary.DA_RFPBRMaterialLibrary")));
    if (!TestNotNull(TEXT("The transient-VFX transition can load the shipped PBR library"), Library.Get()) ||
        !TestTrue(TEXT("The shipped PBR library has a transient-VFX fixture"), Library->Entries.Num() > 0))
    {
        return false;
    }

    const FString LogicalName = Library->Entries[0].LogicalName;
    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    UTexture2D* OriginalTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            TEXT("The transient-VFX transition primes isolated pipeline texture variants"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                LogicalName,
                OriginalTexture,
                PrimeError)))
    {
        AddError(PrimeError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    ARedFactionWeaponParticleFxActor* Actor =
        NewObject<ARedFactionWeaponParticleFxActor>(
            GetTransientPackage(),
            NAME_None,
            RF_Transient);
    if (!TestNotNull(TEXT("The transient-VFX transition fixture is available"), Actor))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    FRedFactionMeshSection SurfaceSection;
    SurfaceSection.TextureName = LogicalName;
    SurfaceSection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(64.0, 0.0, 0.0),
        FVector(0.0, 64.0, 0.0),
    };
    SurfaceSection.Indices = {0, 1, 2};
    SurfaceSection.Normals.Init(FVector::UpVector, 3);
    SurfaceSection.UV0 = {
        FVector2D(0.0, 0.0),
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0),
    };
    SurfaceSection.VertexColors.Init(FLinearColor::White, 3);

    FRedFactionMeshSection BillboardSection = SurfaceSection;
    BillboardSection.bFullBright = true;
    BillboardSection.bTransparent = true;
    BillboardSection.TriangleFlags = {RetailDoubleSidedTriangleFlag};
    BillboardSection.DoubleSidedTriangleCount = 1;
    Actor->RenderSections = {BillboardSection};
    Actor->DirectVfxVisualSections = {SurfaceSection};

    FString BuildError;
    if (!TestTrue(
            TEXT("The Original particle billboard fixture builds"),
            URedFactionImportLibrary::BuildProceduralMeshFromSections(
                Actor,
                Actor->ParticleMeshComponent,
                Actor->RenderSections,
                false,
                BuildError,
                ERedFactionGraphicsPipeline::Original)) ||
        !TestTrue(
            TEXT("The Original direct-VFX fixture builds"),
            URedFactionImportLibrary::BuildProceduralMeshFromSections(
                Actor,
                Actor->DirectVfxMeshComponent,
                Actor->DirectVfxVisualSections,
                false,
                BuildError,
                ERedFactionGraphicsPipeline::Original)))
    {
        AddError(BuildError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    UMaterialInterface* OriginalParticleMaterial =
        Actor->ParticleMeshComponent->GetMaterial(0);
    UMaterialInterface* OriginalDirectVfxMaterial =
        Actor->DirectVfxMeshComponent->GetMaterial(0);
    const TArray<FVector> LiveParticleVertices = {
        FVector(11.0, 3.0, 5.0),
        FVector(75.0, 3.0, 5.0),
        FVector(11.0, 67.0, 5.0),
    };
    const TArray<FVector> LiveDirectVfxVertices = {
        FVector(21.0, 8.0, 13.0),
        FVector(85.0, 8.0, 13.0),
        FVector(21.0, 72.0, 13.0),
    };
    const TArray<FVector2D> EmptyUVs;
    const TArray<FProcMeshTangent> EmptyTangents;
    Actor->ParticleMeshComponent->UpdateMeshSection_LinearColor(
        0,
        LiveParticleVertices,
        BillboardSection.Normals,
        BillboardSection.UV0,
        EmptyUVs,
        EmptyUVs,
        EmptyUVs,
        BillboardSection.VertexColors,
        EmptyTangents);
    Actor->DirectVfxMeshComponent->UpdateMeshSection_LinearColor(
        0,
        LiveDirectVfxVertices,
        SurfaceSection.Normals,
        SurfaceSection.UV0,
        EmptyUVs,
        EmptyUVs,
        EmptyUVs,
        SurfaceSection.VertexColors,
        EmptyTangents);

    const FRotator LiveDirectVfxRotation(8.0, 47.0, -3.0);
    const FVector LiveDirectVfxScale(1.75, 1.75, 1.75);
    Actor->DirectVfxMeshComponent->SetRelativeRotation(LiveDirectVfxRotation);
    Actor->DirectVfxMeshComponent->SetRelativeScale3D(LiveDirectVfxScale);
    Actor->EffectAgeSeconds = 0.75f;
    Actor->DirectVfxFileName = TEXT("fixture.vfx");
    Actor->DirectVfxFrameCount = 4;
    Actor->DirectVfxCurrentFrameIndex = 2;
    Actor->DirectVfxFramesPerSecond = 12.0f;
    Actor->DirectVfxDurationSeconds = 2.0f;
    Actor->bConfigured = true;
    FRedFactionWeaponParticle& Particle = Actor->Particles.AddDefaulted_GetRef();
    Particle.Position = FVector(200.0, -50.0, 25.0);
    Particle.Velocity = FVector(400.0, 30.0, -12.0);
    Particle.AgeSeconds = 0.18f;

    Actor->RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline::Unreal);

    const auto VerifyVertices = [this](
        const TCHAR* Label,
        UProceduralMeshComponent* Component,
        const TArray<FVector>& ExpectedVertices)
    {
        const FProcMeshSection* LiveSection = Component->GetProcMeshSection(0);
        if (!TestNotNull(Label, LiveSection))
        {
            return;
        }
        TestEqual(TEXT("The transient visual keeps its live vertex count"),
            LiveSection->ProcVertexBuffer.Num(), ExpectedVertices.Num());
        for (int32 VertexIndex = 0; VertexIndex < ExpectedVertices.Num(); ++VertexIndex)
        {
            TestTrue(
                TEXT("The transient transition preserves each live vertex"),
                LiveSection->ProcVertexBuffer[VertexIndex].Position.Equals(
                    ExpectedVertices[VertexIndex],
                    0.01));
        }
    };
    VerifyVertices(
        TEXT("The particle billboard keeps its live section"),
        Actor->ParticleMeshComponent,
        LiveParticleVertices);
    VerifyVertices(
        TEXT("The direct VFX keeps its live section"),
        Actor->DirectVfxMeshComponent,
        LiveDirectVfxVertices);

    UMaterialInstanceDynamic* UnrealParticleMaterial =
        Cast<UMaterialInstanceDynamic>(Actor->ParticleMeshComponent->GetMaterial(0));
    UMaterialInstanceDynamic* UnrealDirectVfxMaterial =
        Cast<UMaterialInstanceDynamic>(Actor->DirectVfxMeshComponent->GetMaterial(0));
    TestNotNull(TEXT("The particle billboard receives an Unreal material"), UnrealParticleMaterial);
    TestNotNull(TEXT("The direct VFX receives an Unreal material"), UnrealDirectVfxMaterial);
    if (UnrealParticleMaterial)
    {
        TestTrue(TEXT("The billboard replaces its Original material"),
            UnrealParticleMaterial != OriginalParticleMaterial);
        TestTrue(
            TEXT("Full-bright translucent billboards remain excluded from surface PBR"),
            FMath::IsNearlyZero(
                UnrealParticleMaterial->K2_GetScalarParameterValue(TEXT("PreviewPBREnabled"))));
    }
    if (UnrealDirectVfxMaterial)
    {
        TestTrue(TEXT("The direct VFX replaces its Original material"),
            UnrealDirectVfxMaterial != OriginalDirectVfxMaterial);
        TestTrue(
            TEXT("An eligible direct VFX surface receives the shipped PBR response"),
            FMath::IsNearlyEqual(
                UnrealDirectVfxMaterial->K2_GetScalarParameterValue(TEXT("PreviewPBREnabled")),
                1.0f));
    }
    TestTrue(TEXT("The direct VFX keeps its authored orientation"),
        Actor->DirectVfxMeshComponent->GetRelativeRotation().Equals(
            LiveDirectVfxRotation,
            0.01));
    TestTrue(TEXT("The direct VFX keeps its authored scale"),
        Actor->DirectVfxMeshComponent->GetRelativeScale3D().Equals(
            LiveDirectVfxScale,
            0.01));
    TestTrue(
        TEXT("The transition preserves the effect and direct-frame clocks"),
        FMath::IsNearlyEqual(Actor->EffectAgeSeconds, 0.75f) &&
            Actor->DirectVfxCurrentFrameIndex == 2 &&
            Actor->DirectVfxFrameCount == 4 &&
            FMath::IsNearlyEqual(Actor->DirectVfxFramesPerSecond, 12.0f) &&
            FMath::IsNearlyEqual(Actor->DirectVfxDurationSeconds, 2.0f));
    TestTrue(
        TEXT("The transition preserves live particle simulation state"),
        Actor->Particles.Num() == 1 &&
            Actor->Particles[0].Position.Equals(FVector(200.0, -50.0, 25.0), 0.01) &&
            Actor->Particles[0].Velocity.Equals(FVector(400.0, 30.0, -12.0), 0.01) &&
            FMath::IsNearlyEqual(Actor->Particles[0].AgeSeconds, 0.18f));

    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponParticleRuntimeMemoryReleaseTest,
    "UnrealRed.Memory.WeaponParticleFx.ImmediateRuntimeRelease",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponParticleRuntimeMemoryReleaseTest::RunTest(
    const FString& Parameters)
{
    ARedFactionWeaponParticleFxActor* Actor =
        NewObject<ARedFactionWeaponParticleFxActor>();
    if (!TestNotNull(TEXT("The particle teardown fixture exists"), Actor) ||
        !TestNotNull(
            TEXT("The particle teardown fixture owns its particle mesh"),
            Actor->ParticleMeshComponent.Get()) ||
        !TestNotNull(
            TEXT("The particle teardown fixture owns its direct-VFX mesh"),
            Actor->DirectVfxMeshComponent.Get()))
    {
        return false;
    }

    Actor->EmitterStates.Reserve(8);
    Actor->EmitterStates.AddDefaulted();
    Actor->Particles.Reserve(128);
    Actor->Particles.AddDefaulted();
    Actor->RenderSections.Reserve(8);
    FRedFactionMeshSection& RenderSection =
        Actor->RenderSections.AddDefaulted_GetRef();
    RenderSection.Positions.Reserve(128);
    RenderSection.Positions.Add(FVector::ZeroVector);
    Actor->DirectVfxVisualSections.Reserve(8);
    Actor->DirectVfxVisualSections.AddDefaulted();
    Actor->SectionIndexByTexture.Reserve(8);
    Actor->SectionIndexByTexture.Add(TEXT("smoke.tga"), 0);
    Actor->SectionFrameCountByTexture.Reserve(8);
    Actor->SectionFrameCountByTexture.Add(TEXT("smoke.tga"), 1);
    Actor->SectionBitmapMetadataByTexture.Reserve(8);
    Actor->SectionBitmapMetadataByTexture.Add(TEXT("smoke.tga"), FRedFactionWeaponParticleBitmapMetadata());
    Actor->DirectVfxFileName = FString::ChrN(256, TCHAR('v'));

    const TArray<FVector> Positions = {
        FVector::ZeroVector,
        FVector(100.0, 0.0, 0.0),
        FVector(0.0, 100.0, 0.0)};
    const TArray<int32> Triangles = {0, 1, 2};
    const TArray<FVector> Normals = {
        FVector::UpVector,
        FVector::UpVector,
        FVector::UpVector};
    const TArray<FVector2D> Uv0 = {
        FVector2D::ZeroVector,
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0)};
    const TArray<FLinearColor> Colors = {
        FLinearColor::White,
        FLinearColor::White,
        FLinearColor::White};
    const TArray<FProcMeshTangent> Tangents;
    Actor->ParticleMeshComponent->CreateMeshSection_LinearColor(
        0,
        Positions,
        Triangles,
        Normals,
        Uv0,
        Colors,
        Tangents,
        false);
    Actor->DirectVfxMeshComponent->CreateMeshSection_LinearColor(
        0,
        Positions,
        Triangles,
        Normals,
        Uv0,
        Colors,
        Tangents,
        false);

    TestTrue(
        TEXT("The fixture owns particle allocator capacity"),
        Actor->Particles.GetAllocatedSize() > 0);
    TestTrue(
        TEXT("The fixture owns render-section allocator capacity"),
        Actor->RenderSections.GetAllocatedSize() > 0);
    TestEqual(
        TEXT("The fixture owns one particle mesh section"),
        Actor->ParticleMeshComponent->GetNumSections(),
        1);

    const auto VerifyReleased = [this, Actor]()
    {
        TestEqual(
            TEXT("Emitter allocator capacity releases immediately"),
            Actor->EmitterStates.GetAllocatedSize(),
            SIZE_T{0});
        TestEqual(
            TEXT("Particle allocator capacity releases immediately"),
            Actor->Particles.GetAllocatedSize(),
            SIZE_T{0});
        TestEqual(
            TEXT("Render-section allocator capacity releases immediately"),
            Actor->RenderSections.GetAllocatedSize(),
            SIZE_T{0});
        TestEqual(
            TEXT("Direct-VFX retained-section capacity releases immediately"),
            Actor->DirectVfxVisualSections.GetAllocatedSize(),
            SIZE_T{0});
        TestEqual(
            TEXT("Texture lookup returns to the engine's empty-container allocation baseline"),
            Actor->SectionIndexByTexture.GetAllocatedSize(),
            TMap<FString, int32>().GetAllocatedSize());
        TestEqual(
            TEXT("Texture frame-count lookup returns to the empty-container allocation baseline"),
            Actor->SectionFrameCountByTexture.GetAllocatedSize(),
            TMap<FString, int32>().GetAllocatedSize());
        TestEqual(
            TEXT("Texture metadata returns to the empty-container allocation baseline"),
            Actor->SectionBitmapMetadataByTexture.GetAllocatedSize(),
            TMap<FString, FRedFactionWeaponParticleBitmapMetadata>().GetAllocatedSize());
        TestTrue(
            TEXT("Direct VFX identity releases immediately"),
            Actor->DirectVfxFileName.IsEmpty());
        TestEqual(
            TEXT("Particle mesh sections release immediately"),
            Actor->ParticleMeshComponent->GetNumSections(),
            0);
        TestEqual(
            TEXT("Direct VFX mesh sections release immediately"),
            Actor->DirectVfxMeshComponent->GetNumSections(),
            0);
    };

    Actor->ReleaseRuntimeMemory();
    VerifyReleased();
    Actor->ReleaseRuntimeMemory();
    VerifyReleased();
    return !HasAnyErrors();
}
#endif

ARedFactionWeaponParticleFxActor::ARedFactionWeaponParticleFxActor()
{
    PrimaryActorTick.bCanEverTick = true;
    bReplicates = false;

    ParticleMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("WeaponParticles"));
    SetRootComponent(ParticleMeshComponent);
    ParticleMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ParticleMeshComponent->SetGenerateOverlapEvents(false);
    ParticleMeshComponent->SetMobility(EComponentMobility::Movable);
    ParticleMeshComponent->SetCastShadow(false);

    DirectVfxMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("WeaponImpactVfx"));
    DirectVfxMeshComponent->SetupAttachment(ParticleMeshComponent);
    DirectVfxMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    DirectVfxMeshComponent->SetGenerateOverlapEvents(false);
    DirectVfxMeshComponent->SetMobility(EComponentMobility::Movable);
    DirectVfxMeshComponent->SetCastShadow(false);
    DirectVfxMeshComponent->SetVisibility(false);
}

void ARedFactionWeaponParticleFxActor::BeginPlay()
{
    Super::BeginPlay();

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionWeaponParticleFxActor::HandleGraphicsPipelineChanged);
        }
    }
}

void ARedFactionWeaponParticleFxActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }

    ReleaseRuntimeMemory();
    Super::EndPlay(EndPlayReason);
}

void ARedFactionWeaponParticleFxActor::Destroyed()
{
    ReleaseRuntimeMemory();
    Super::Destroyed();
}

void ARedFactionWeaponParticleFxActor::DestroyOwnedEffects(
    ARedFactionImportedLevelActor* InLevelActor)
{
    // The level can already be pending kill during EndPlay. Keep its weak
    // identity for matching instead of resolving the owner through Get().
    UWorld* World = InLevelActor ? InLevelActor->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<ARedFactionImportedLevelActor> OwnerIdentity(InLevelActor);
    TArray<TWeakObjectPtr<ARedFactionWeaponParticleFxActor>> OwnedEffects;
    for (TActorIterator<ARedFactionWeaponParticleFxActor> It(World); It; ++It)
    {
        if (It->LevelActor.HasSameIndexAndSerialNumber(OwnerIdentity))
        {
            OwnedEffects.Add(TWeakObjectPtr<ARedFactionWeaponParticleFxActor>(*It));
        }
    }
    for (const TWeakObjectPtr<ARedFactionWeaponParticleFxActor>& EffectIdentity : OwnedEffects)
    {
        if (ARedFactionWeaponParticleFxActor* Effect = EffectIdentity.Get(); IsValid(Effect))
        {
            Effect->ReleaseRuntimeMemory();
            Effect->Destroy();
        }
    }
}

void ARedFactionWeaponParticleFxActor::ReleaseRuntimeMemory()
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    SetActorTickEnabled(false);
    SourceActor.Reset();
    LevelActor.Reset();
    WindLevelGeneration = -1;

    EmitterStates.Empty();
    Particles.Empty();
    RenderSections.Empty();
    // Replacing the populated map with a fresh container drops all capacity;
    // UE's set-backed map still reports its fixed empty hash bookkeeping.
    SectionIndexByTexture = TMap<FString, int32>();
    SectionFrameCountByTexture = TMap<FString, int32>();
    SectionBitmapMetadataByTexture = TMap<FString, FRedFactionWeaponParticleBitmapMetadata>();
    DirectVfxFileName.Empty();
    DirectVfxVisualSections.Empty();

    if (ParticleMeshComponent)
    {
        ParticleMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ParticleMeshComponent->SetGenerateOverlapEvents(false);
        ParticleMeshComponent->SetCanEverAffectNavigation(false);
        ParticleMeshComponent->ClearAllMeshSections();
        ParticleMeshComponent->EmptyOverrideMaterials();
    }
    if (DirectVfxMeshComponent)
    {
        DirectVfxMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        DirectVfxMeshComponent->SetGenerateOverlapEvents(false);
        DirectVfxMeshComponent->SetCanEverAffectNavigation(false);
        DirectVfxMeshComponent->ClearAllMeshSections();
        DirectVfxMeshComponent->EmptyOverrideMaterials();
    }

    DirectVfxFrameCount = 0;
    DirectVfxCurrentFrameIndex = INDEX_NONE;
    DirectVfxFramesPerSecond = 0.0f;
    DirectVfxDurationSeconds = 0.0f;
    EffectAgeSeconds = 0.0f;
    bConfigured = false;
    bManualBurnPresentation = false;
    bBurnPresentationBound = false;
    ManualBurnPublicationEpoch = 0;
}

bool ARedFactionWeaponParticleFxActor::ResolveImpactFoleySoundSets(
    UObject* WorldContextObject,
    const TArray<FString>& ImpactVclipNames,
    TArray<FString>& OutFoleySoundSetNames,
    FString& OutError)
{
    OutFoleySoundSetNames.Reset();
    if (!WorldContextObject || ImpactVclipNames.Num() == 0)
    {
        OutError = TEXT("The Red Faction projectile did not provide an impact vclip.");
        return false;
    }

    if (!EnsureImpactVclipDefinitionCache(WorldContextObject, OutError))
    {
        return false;
    }

    ResolveImpactVclipFoleySoundSets(
        ImpactVclipNames,
        GRedFactionImpactVclipDefinitionCache.Definitions,
        OutFoleySoundSetNames);
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::ResolveImpactVclipDamagePerMeter(
    UObject* WorldContextObject,
    const FString& ImpactVclipName,
    float& OutDamagePerMeterRadius,
    FString& OutError)
{
    OutDamagePerMeterRadius = 0.0f;
    if (!WorldContextObject || ImpactVclipName.IsEmpty())
    {
        OutError = TEXT("No Red Faction impact vclip was provided for damage resolution.");
        return false;
    }
    if (!EnsureImpactVclipDefinitionCache(WorldContextObject, OutError))
    {
        return false;
    }

    const FRedFactionImpactVclipDefinition* Definition =
        GRedFactionImpactVclipDefinitionCache.Definitions.Find(
            NormalizeTableToken(ImpactVclipName));
    if (!Definition)
    {
        OutError = FString::Printf(
            TEXT("Impact vclip %s is not defined in vclip.tbl."),
            *ImpactVclipName);
        return false;
    }

    OutDamagePerMeterRadius =
        FMath::IsFinite(Definition->DamagePerMeterRadius)
            ? FMath::Max(Definition->DamagePerMeterRadius, 0.0f)
            : 0.0f;
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::ResolveImpactVclipParticleCount(
    UObject* WorldContextObject,
    const FString& ImpactVclipName,
    int32& OutParticleCount,
    FString& OutError)
{
    OutParticleCount = 0;
    if (!WorldContextObject || ImpactVclipName.IsEmpty())
    {
        OutError = TEXT("No Red Faction impact vclip was provided for particle-count resolution.");
        return false;
    }
    if (!EnsureImpactVclipDefinitionCache(WorldContextObject, OutError))
    {
        return false;
    }

    const FRedFactionImpactVclipDefinition* Definition =
        GRedFactionImpactVclipDefinitionCache.Definitions.Find(
            NormalizeTableToken(ImpactVclipName));
    if (!Definition)
    {
        // RF 0x507610 resolves an unknown name to -1, and 0x507830
        // returns zero for that ID. It therefore does not suppress debris.
        OutError.Reset();
        return true;
    }

    // RF 0x507830 returns the signed +0x34 field written by 0x506AF0.
    OutParticleCount = Definition->InlineParticleCount;
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::LoadEmitterDefinition(
    UObject* WorldContextObject,
    const FString& EmitterName,
    FRedFactionWeaponParticleEmitterDefinition& OutDefinition,
    FString& OutError)
{
    if (!IsValid(WorldContextObject) || EmitterName.IsEmpty())
    {
        OutError = TEXT("No Red Faction emitter was provided.");
        return false;
    }
    FRedFactionTableDocument Document;
    TMap<FString, FRedFactionWeaponParticleEmitterDefinition> Definitions;
    if (!URedFactionImportLibrary::LoadVirtualTable(
            WorldContextObject, TEXT("emitters.tbl"), Document, OutError) ||
        !ParseEmitterDefinitions(Document, Definitions, OutError))
    {
        return false;
    }
    const FRedFactionWeaponParticleEmitterDefinition* Definition =
        Definitions.Find(NormalizeTableToken(EmitterName));
    if (!Definition)
    {
        OutError = FString::Printf(TEXT("The Red Faction emitter '%s' is missing."), *EmitterName);
        return false;
    }
    OutDefinition = *Definition;
    OutError.Reset();
    return true;
}

void ARedFactionWeaponParticleFxActor::InitializeExternalEmitterControl(
    FRedFactionWeaponParticleEmitterState& State,
    ARedFactionImportedLevelActor* InLevelActor,
    const bool bEnabled,
    const int32 SuppliedRoomIndex,
    const FVector* PreviousWorldPosition,
    FRandomStream& Stream,
    TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback)
{
    TryInitializeExternalEmitterControl(State, InLevelActor, bEnabled, SuppliedRoomIndex,
        PreviousWorldPosition, Stream, SpawnCallback);
}

FRedFactionEmitterInitializationResult ARedFactionWeaponParticleFxActor::TryInitializeExternalEmitterControl(
    FRedFactionWeaponParticleEmitterState& State,
    ARedFactionImportedLevelActor* InLevelActor,
    const bool bEnabled,
    const int32 SuppliedRoomIndex,
    const FVector* PreviousWorldPosition,
    FRandomStream& Stream,
    TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback,
    const TFunction<bool()>& IsCurrent,
    const FRedFactionNativeEmitterClockSample* PreparedClock)
{
    FRedFactionEmitterInitializationResult Result;
    if (IsCurrent && !IsCurrent())
    {
        Result.Diagnostic = TEXT("The emitter initialization receiver/clock is unavailable.");
        return Result;
    }
    FRedFactionWeaponParticleEmitterState Candidate = State;
    // Native creation copies the definition before the first bone reframe.
    // Parentless central snapshots use the instance initializer instead.
    Candidate.RuntimeSourcePosition = Candidate.Definition.SourcePosition *
        (Candidate.bScaleSourcePosition ? Candidate.Scale : 1.0f);
    Candidate.RuntimeSourceDirection = FVector::ZeroVector;
    NormalizeRetailParticleEmissionDirection(Candidate.Definition.SourceDirection, Candidate.RuntimeSourceDirection);
    Candidate.bRuntimeSourcePositionIsWorldSpace = false;
    Candidate.bRuntimeSourceFrameInitialized = true;
    Candidate.RuntimeLevelGeneration = IsValid(InLevelActor)
        ? InLevelActor->GetImportedLevelGeneration() : -1;
    Candidate.RuntimeLevelPublicationEpoch = IsValid(InLevelActor)
        ? InLevelActor->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    if (!TryInitializeRetailEmitterRoom(Candidate, InLevelActor, Candidate.RuntimeLevelGeneration,
            SuppliedRoomIndex, PreviousWorldPosition, Result.Diagnostic)) return Result;
    if ((IsCurrent && !IsCurrent()) || !IsValid(InLevelActor) ||
        InLevelActor->GetImportedLevelGeneration() != Candidate.RuntimeLevelGeneration ||
        InLevelActor->GetImportedRuntimeGeometryPublicationEpoch() != Candidate.RuntimeLevelPublicationEpoch)
    {
        Result.Diagnostic = TEXT("The emitter initialization receiver changed during room preparation.");
        return Result;
    }
    FRedFactionNativeEmitterClockSample Clock;
    if (PreparedClock) Clock = *PreparedClock;
    else if (!TryCaptureRedFactionNativeEmitterClock(InLevelActor, Clock, Result.Diagnostic)) return Result;
    if (!IsRetailEmitterClockSupported(Candidate, Clock) ||
        (Candidate.Definition.bInitiallyOn && !IsRetailEmitterDelaySupported(Candidate)) ||
        !IsRedFactionNativeEmitterClockDomainCurrent(InLevelActor, Clock.Domain) || (IsCurrent && !IsCurrent()))
    {
        Result.Diagnostic = TEXT("The emitter initialization clock/domain or delay input is unavailable.");
        return Result;
    }
    // This native-shaped phase completes once even if an immediate emission
    // callback revokes availability. Keep its RNG/deadline/control prefix.
    InitializeRetailEmitterPhases(Candidate, bEnabled, Clock, Stream, SpawnCallback);
    State = MoveTemp(Candidate);
    Result.bPhaseCompleted = true;
    if ((IsCurrent && !IsCurrent()) || !IsRedFactionNativeEmitterClockDomainCurrent(InLevelActor, Clock.Domain))
    {
        Result.Diagnostic = TEXT("The completed emitter initialization is waiting for its original receiver.");
        return Result;
    }
    Result.Status = ERedFactionEmitterInitializationStatus::Ready;
    Result.Diagnostic.Reset();
    return Result;
}

FRedFactionEmitterInitializationResult ARedFactionWeaponParticleFxActor::ProcessExternalEmitterControl(
    FRedFactionWeaponParticleEmitterState& State,
    const bool bGloballyEnabled,
    const float AgeSeconds,
    FRandomStream& Stream,
    const int32 ParentRoomIndex,
    TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback,
    const UObject* ClockContext,
    const TFunction<bool()>& IsCurrent)
{
    FRedFactionEmitterInitializationResult Result;
    FRedFactionNativeEmitterClockSample Clock;
    if ((IsCurrent && !IsCurrent()) ||
        !TryCaptureRedFactionNativeEmitterClock(ClockContext, Clock, Result.Diagnostic)) return Result;
    const float PhaseDelta = Clock.EffectiveDeltaSeconds;
    if (!Clock.bEffectiveDeltaKnown || !IsRetailEmitterClockSupported(State, Clock) ||
        !FMath::IsFinite(PhaseDelta) || PhaseDelta < 0.0f ||
        !IsRedFactionNativeEmitterClockDomainCurrent(ClockContext, Clock.Domain) || (IsCurrent && !IsCurrent()))
    {
        Result.Diagnostic = TEXT("The emitter processing clock/domain is unavailable.");
        return Result;
    }
    auto Candidate = State;
    const bool bWindowOpen = bGloballyEnabled && Candidate.bProcessPerFrame && AgeSeconds < Candidate.ProcessUntilAgeSeconds;
    const bool bWillToggle = Candidate.Definition.bAlternateStates &&
        Candidate.AlternateStateElapsedSeconds + PhaseDelta >= Candidate.AlternateStateDurationSeconds;
    const bool bEnabledForSpawn = bWillToggle ? !Candidate.bCanEmit : Candidate.bCanEmit;
    if (bWindowOpen && bEnabledForSpawn &&
        ShouldSpawnEmitterOnProcess(Candidate.Definition.bContinuous, Clock.GameMilliseconds, Candidate.SpawnDeadlineMilliseconds) &&
        !IsRetailEmitterDelaySupported(Candidate))
    {
        Result.Diagnostic = TEXT("The emitter spawn-delay conversion is outside the represented native domain.");
        return Result;
    }
    if (ProcessRetailEmitterPhases(Candidate, bGloballyEnabled, AgeSeconds, PhaseDelta, Clock, Stream, SpawnCallback) &&
        Candidate.bFollowSourceActor && !Candidate.Definition.bDontMoveWithParent)
    {
        // 4CDF40 copies the owner's cached room after the spawn attempt,
        // including while disabled; it does not classify the source here.
        Candidate.RoomIndex = ParentRoomIndex;
    }
    if (Candidate.SpawnClockDomain == 0) Candidate.SpawnClockDomain = Clock.Domain;
    State = MoveTemp(Candidate);
    Result.bPhaseCompleted = true;
    if ((IsCurrent && !IsCurrent()) || !IsRedFactionNativeEmitterClockDomainCurrent(ClockContext, Clock.Domain))
    { Result.Diagnostic = TEXT("The completed emitter phase is waiting for its original clock/receiver."); return Result; }
    Result.Status = ERedFactionEmitterInitializationStatus::Ready;
    return Result;
}

void ARedFactionWeaponParticleFxActor::SetExternalEmitterFrame(
    FRedFactionWeaponParticleEmitterState& State,
    ARedFactionImportedLevelActor* InLevelActor,
    const FVector& ConvertedModelLocalCentimeters,
    const FVector& RawRFDirection)
{
    int32 NewRoom = INDEX_NONE;
    if (IsValid(InLevelActor) &&
        InLevelActor->GetImportedLevelGeneration() == State.RuntimeLevelGeneration &&
        InLevelActor->GetImportedRuntimeGeometryPublicationEpoch() == State.RuntimeLevelPublicationEpoch &&
        InLevelActor->IsImportedRuntimeGeometryPublished())
    {
        const FVector& Old = State.RuntimeSourcePosition;
        const FVector OldConverted = FVector(Old.X, -Old.Z, Old.Y) * RetailUnitsToUnrealCentimeters;
        const FTransform LevelTransform = InLevelActor->GetActorTransform();
        const FVector PreviousWorld = State.bRuntimeSourcePositionIsWorldSpace
            ? OldConverted : LevelTransform.TransformPosition(OldConverted);
        const FVector NewWorld = LevelTransform.TransformPosition(ConvertedModelLocalCentimeters);
        // Native 4CDEE0 queries the stored frame, without applying the parent
        // matrix. An available NONE result must replace the old room.
        if (!InLevelActor->ResolveImportedGeometryRoom(State.RoomIndex, PreviousWorld, NewWorld, NewRoom))
        {
            NewRoom = INDEX_NONE;
        }
    }
    State.RoomIndex = NewRoom;
    State.RuntimeSourcePosition = FVector(ConvertedModelLocalCentimeters.X,
        ConvertedModelLocalCentimeters.Z, -ConvertedModelLocalCentimeters.Y) / RetailUnitsToUnrealCentimeters;
    State.RuntimeSourceDirection = RawRFDirection;
    State.bRuntimeSourcePositionIsWorldSpace = false;
    State.bRuntimeSourceFrameInitialized = true;
}

bool ARedFactionWeaponParticleFxActor::ConfigureManualBurnPresentation(
    ARedFactionImportedLevelActor* InLevelActor,
    const FRedFactionWeaponParticleEmitterState* FourControls,
    FString& OutError)
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    const uint64 Configuration = EmitterConfigurationSerial;
    const UWorld* ConfigurationWorld = GetWorld();
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("A newer emitter configuration replaced this request."); return false; }

    if (bConfigured || !FourControls || !ParticleMeshComponent || !IsValid(InLevelActor) ||
        !InLevelActor->IsImportedRuntimeGeometryPublished())
    {
        OutError = TEXT("The manual burn presentation has no current imported level or particle mesh.");
        return false;
    }
    LevelActor = InLevelActor;
    WindLevelGeneration = InLevelActor->GetImportedLevelGeneration();
    ManualBurnPublicationEpoch = InLevelActor->GetImportedRuntimeGeometryPublicationEpoch();
    bBurnPresentationBound = true;
    SourceActor.Reset();
    EmitterStates.Reset();
    Particles.Reset();
    RenderSections.Reset();
    SectionIndexByTexture.Reset();
    SectionFrameCountByTexture.Reset();
    SectionBitmapMetadataByTexture.Reset();
    for (int32 Index = 0; Index < 4; ++Index)
    {
        FRedFactionWeaponParticleEmitterState Binding;
        Binding.Definition = FourControls[Index].Definition;
        Binding.bProcessPerFrame = false;
        Binding.bCanEmit = false;
        Binding.SectionIndex = EnsureRenderSection(
            Binding.Definition, Binding.BitmapFrameCount, &Binding.BitmapMetadata);
        if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
        { OutError = TEXT("The manual burn presentation was superseded."); return false; }
        if (Binding.SectionIndex == INDEX_NONE || !Binding.BitmapMetadata.bDecoded)
        {
            OutError = FString::Printf(TEXT("Unable to load burn emitter bitmap '%s'."),
                *Binding.Definition.BitmapName);
            ReleaseRuntimeMemory();
            return false;
        }
        EmitterStates.Add(MoveTemp(Binding));
    }
    EffectAgeSeconds = 0.0f;
    bTrailEffect = false;
    bManualBurnPresentation = true;
    bConfigured = true;
    // Optional visual allocations have their own adapter stream. Authority
    // scheduling/fade state uses the world owner's stream even without GPU FX.
    RandomStream.Initialize(GetUniqueID());
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::EmitManualBurnParticle(
    const int32 EmitterIndex,
    const FRedFactionWeaponParticleEmitterState& Control,
    const FTransform& ParentModelToWorld,
    const FVector& ParentVelocity)
{
    const ARedFactionImportedLevelActor* Level = LevelActor.Get();
    if (!bConfigured || !bManualBurnPresentation || !EmitterStates.IsValidIndex(EmitterIndex) ||
        !IsValid(Level) || Level->GetImportedLevelGeneration() != WindLevelGeneration ||
        Control.RuntimeLevelGeneration != WindLevelGeneration ||
        Level->GetImportedRuntimeGeometryPublicationEpoch() != ManualBurnPublicationEpoch ||
        Control.RuntimeLevelPublicationEpoch != ManualBurnPublicationEpoch ||
        !Level->IsImportedRuntimeGeometryPublished())
    {
        return false;
    }
    const FRedFactionWeaponParticleEmitterState& Binding = EmitterStates[EmitterIndex];
    FRedFactionWeaponParticleEmitterState VisualState = Control;
    VisualState.SectionIndex = Binding.SectionIndex;
    VisualState.BitmapFrameCount = Binding.BitmapFrameCount;
    VisualState.BitmapMetadata = Binding.BitmapMetadata;
    VisualState.bOverrideParentFrame = true;
    VisualState.ExternalParentFrame = ParentModelToWorld;
    VisualState.ExternalParentVelocity = ParentVelocity;
    const int32 PreviousCount = Particles.Num();
    SpawnParticle(VisualState);
    return Particles.Num() > PreviousCount;
}

void ARedFactionWeaponParticleFxActor::AdvanceManualBurnParticles(const float DeltaSeconds)
{
    if (!bConfigured || !bManualBurnPresentation)
    {
        return;
    }
    const ARedFactionImportedLevelActor* Level = LevelActor.Get();
    if (!IsValid(Level) || Level->GetImportedLevelGeneration() != WindLevelGeneration ||
        !Level->IsImportedRuntimeGeometryPublished() ||
        Level->GetImportedRuntimeGeometryPublicationEpoch() != ManualBurnPublicationEpoch)
    {
        ReleaseRuntimeMemory();
        Destroy();
        return;
    }
    if (Level->IsImportedWorldPaused())
    {
        return;
    }
    const float SafeDelta = FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
    EffectAgeSeconds += SafeDelta;
    UpdateParticles(SafeDelta);
    RebuildParticleMesh();
}

void ARedFactionWeaponParticleFxActor::DetachManualBurnPresentation()
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    if (!bManualBurnPresentation)
    {
        return;
    }
    bManualBurnPresentation = false;
    StopEmitting();
    EmitterStates.Reset();
    // Native 4CEDE0 removes the emitter but leaves its particles in the pool.
    // Normal Tick now owns only their remaining motion, rendering and expiry.
}

bool ARedFactionWeaponParticleFxActor::ConfigureTrail(
    AActor* InSourceActor,
    ARedFactionImportedLevelActor* InLevelActor,
    const FString& EmitterName,
    FString& OutError)
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    const uint64 Configuration = EmitterConfigurationSerial;
    const UWorld* ConfigurationWorld = GetWorld();
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("A newer emitter configuration replaced this request."); return false; }

    if (!IsValid(InSourceActor) || EmitterName.IsEmpty() || !ParticleMeshComponent)
    {
        OutError = TEXT("Invalid Red Faction projectile trail configuration.");
        return false;
    }

    FTransform ParentFrame;
    int32 ParentRoomIndex = INDEX_NONE;
    const ARedFactionWeaponProjectileActor* Projectile =
        Cast<ARedFactionWeaponProjectileActor>(InSourceActor);
    if (!Projectile || !Projectile->GetParticleEmitterParentFrame(ParentFrame, ParentRoomIndex))
    {
        OutError = TEXT("The projectile trail has no current native parent frame.");
        return false;
    }

    FRedFactionTableDocument EmitterDocument;
    if (!URedFactionImportLibrary::LoadVirtualTable(this, TEXT("emitters.tbl"), EmitterDocument, OutError))
    {
        return false;
    }
    TMap<FString, FRedFactionWeaponParticleEmitterDefinition> Definitions;
    if (!ParseEmitterDefinitions(EmitterDocument, Definitions, OutError))
    {
        return false;
    }
    const FRedFactionWeaponParticleEmitterDefinition* Definition =
        Definitions.Find(NormalizeTableToken(EmitterName));
    if (!Definition || Definition->BitmapName.IsEmpty())
    {
        OutError = FString::Printf(
            TEXT("The projectile trail emitter '%s' is missing or has no bitmap."),
            *EmitterName);
        return false;
    }

    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("The trail configuration was superseded while loading inputs."); return false; }
    SourceActor = InSourceActor;
    LevelActor = InLevelActor;
    WindLevelGeneration = IsValid(InLevelActor) ? InLevelActor->GetImportedLevelGeneration() : -1;
    EmitterStates.Reset();
    Particles.Reset();
    RenderSections.Reset();
    SectionIndexByTexture.Reset();
    SectionFrameCountByTexture.Reset();
    SectionBitmapMetadataByTexture.Reset();
    DirectVfxFileName.Reset();
    DirectVfxVisualSections.Reset();
    DirectVfxFrameCount = 0;
    DirectVfxCurrentFrameIndex = INDEX_NONE;
    DirectVfxFramesPerSecond = 0.0f;
    DirectVfxDurationSeconds = 0.0f;
    if (DirectVfxMeshComponent)
    {
        DirectVfxMeshComponent->ClearAllMeshSections();
        DirectVfxMeshComponent->SetVisibility(false);
        DirectVfxMeshComponent->SetRelativeScale3D(FVector::OneVector);
        DirectVfxMeshComponent->SetRelativeRotation(FRotator::ZeroRotator);
    }
    EffectAgeSeconds = 0.0f;
    bTrailEffect = true;
    RandomStream.Initialize(HashCombine(GetTypeHash(EmitterName), InSourceActor->GetUniqueID()));
    SetActorLocation(InSourceActor->GetActorLocation());
    AddTickPrerequisiteActor(InSourceActor);

    FRedFactionWeaponParticleEmitterState State;
    State.Definition = *Definition;
    State.SectionIndex = EnsureRenderSection(
        *Definition, State.BitmapFrameCount, &State.BitmapMetadata);
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("The trail configuration was superseded while preparing its bitmap."); return false; }
    State.bFollowSourceActor = true;
    State.bProcessPerFrame = true;
    // 50EBB0 passes the projectile's cached room and current world position
    // as the initializer's prior owner/point, with explicit enabled=true.
    const FVector PreviousSourcePosition = ParentFrame.GetLocation();
    const int32 StateIndex = EmitterStates.Add(MoveTemp(State));
    const auto Initialization = InitializeEmitterState(StateIndex, true, ParentRoomIndex, &PreviousSourcePosition);
    if (Initialization.Status != ERedFactionEmitterInitializationStatus::Ready &&
        !(Initialization.Status == ERedFactionEmitterInitializationStatus::Unavailable && Initialization.bPhaseCompleted))
    { OutError = Initialization.Diagnostic.IsEmpty() ? TEXT("The trail initialization is unavailable.") : Initialization.Diagnostic; return false; }
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("The trail initialization was superseded."); return false; }
    if (Initialization.Status == ERedFactionEmitterInitializationStatus::Unavailable)
        EmitterClockDiagnostic = Initialization.Diagnostic;

    bConfigured = true;
    RebuildParticleMesh();
    OutError.Reset();
    return true;
}

FRedFactionWeaponParticleEmitterDefinition ARedFactionWeaponParticleFxActor::MakeLevelEmitterDefinition(
    const FRedFactionLevelParticleEmitter& Emitter)
{
    FRedFactionWeaponParticleEmitterDefinition Out;
    const auto Spread = [](const FVector2f& Pair, float& Low, float& High)
    {
        Low = FMath::Max(Pair.X - Pair.Y, 0.0f);
        High = FMath::Max(Pair.X + Pair.Y, Low);
    };
    const auto Source = [](const FVector& V) { return FVector(V.X, V.Z, -V.Y); };
    const auto Shade = [](const FColor& C) { return FLinearColor(C.R / 255.0f, C.G / 255.0f, C.B / 255.0f, C.A / 255.0f); };
    const uint32 Kind = Emitter.EmitterFlags, Flags = Emitter.ParticleFlags;
    Out.Name = FString::Printf(TEXT("level_%lld"), static_cast<long long>(Emitter.Uid));
    Out.BitmapName = Emitter.TextureName;
    Out.SourcePosition = Source(Emitter.Position) / RetailUnitsToUnrealCentimeters;
    Out.SourceDirection = Source(Emitter.Direction);
    Out.DirectionRandomness = FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Emitter.RandomDirectionDegrees, 0.0f, 180.0f)));
    Out.SpawnRadius = Emitter.SpawnRadius;
    Spread(Emitter.Velocity, Out.MinimumVelocity, Out.MaximumVelocity);
    Spread(Emitter.SpawnDelay, Out.MinimumSpawnDelay, Out.MaximumSpawnDelay);
    Spread(Emitter.Life, Out.MinimumLifeSeconds, Out.MaximumLifeSeconds);
    Spread(Emitter.ParticleRadius, Out.MinimumParticleRadius, Out.MaximumParticleRadius);
    Out.GrowthRate = Emitter.Growth;
    Out.Acceleration = Emitter.Acceleration;
    Out.GravityScale = Emitter.GravityScale;
    Out.StartColor = Shade(Emitter.Color);
    Out.DestinationColor = Shade(Emitter.DestinationColor);
    Out.OnTimeSeconds = Emitter.OnTime.X;
    Out.OnTimeVarianceSeconds = Emitter.OnTime.Y;
    Out.OffTimeSeconds = Emitter.OffTime.X;
    Out.OffTimeVarianceSeconds = Emitter.OffTime.Y;
    Out.bAlternateStates = !Emitter.OnTime.IsZero() || !Emitter.OffTime.IsZero();
    Out.bImmediate = (Kind & 0x2) != 0;
    Out.bContinuous = (Kind & 0x4) != 0;
    Out.bDirectionDependent = (Kind & 0x8) != 0;
    Out.bInitiallyOn = Emitter.bInitiallyOn;
    Out.bGlow = (Flags & 0x2) != 0;
    Out.bColorChange = (Flags & 0x4) != 0;
    Out.bGravity = (Flags & 0x8) != 0;
    Out.bCollide = (Flags & (0x10 | 0x400 | 0x800)) != 0;
    Out.bAccelerate = (Flags & 0x40) != 0;
    Out.bExplodeOnCollision = (Flags & 0x80) != 0;
    Out.bLoopBitmap = (Flags & 0x100) != 0;
    Out.bRandomOrientation = (Flags & 0x200) != 0;
    Out.bCollideLiquid = (Flags & 0x400) != 0;
    Out.bCollideAndDie = (Flags & 0x800) != 0;
    Out.bNoDepthCheck = (Flags & 0x2000) != 0;
    Out.bVelocityStretch = (Flags & 0x4000) != 0;
    Out.Bounciness = (Flags >> 16) & 0xF;
    Out.Stickiness = (Flags >> 20) & 0xF;
    Out.Swirliness = (Flags >> 24) & 0xF;
    Out.bWind = (Flags >> 28) != 0;
    return Out;
}

bool ARedFactionWeaponParticleFxActor::ConfigureLevelEmitter(
    ARedFactionImportedLevelActor* InLevelActor,
    const FRedFactionLevelParticleEmitter& Emitter,
    const bool bEnabled,
    FString& OutError)
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    if (!IsValid(InLevelActor) || Emitter.TextureName.IsEmpty() || !ParticleMeshComponent)
    {
        OutError = TEXT("The level emitter has no level or no picture.");
        return false;
    }
    LevelActor = InLevelActor;
    WindLevelGeneration = InLevelActor->GetImportedLevelGeneration();
    EmitterStates.Reset();
    Particles.Reset();
    bLevelEmitter = true;
    EffectAgeSeconds = 0.0f;
    RandomStream.Initialize(HashCombine(GetTypeHash(Emitter.Uid), GetTypeHash(Emitter.TextureName)));

    FRedFactionWeaponParticleEmitterState State;
    State.Definition = MakeLevelEmitterDefinition(Emitter);
    State.SectionIndex = EnsureRenderSection(State.Definition, State.BitmapFrameCount, &State.BitmapMetadata);
    State.bCanEmit = false;
    EmitterStates.Add(MoveTemp(State));
    bConfigured = true;
    if (!SetLevelEmitterEnabled(bEnabled)) { OutError = EmitterClockDiagnostic; return false; }
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::SetLevelEmitterEnabled(const bool bEnabled)
{
    if (!bLevelEmitter || EmitterStates.Num() != 1) return false;
    if (!bEnabled)
    {
        // What is in the air stays there until its time is over.
        EmitterStates[0].bCanEmit = false;
        EmitterStates[0].bProcessPerFrame = false;
        return true;
    }
    if (EmitterStates[0].bProcessPerFrame && EmitterStates[0].bCanEmit) return true;
    EmitterStates[0].bProcessPerFrame = true;
    EmitterStates[0].Definition.bInitiallyOn = true; // Arms the first particle.
    const auto Result = InitializeEmitterState(0, true);
    EmitterClockDiagnostic = Result.Diagnostic;
    return Result.bPhaseCompleted;
}

bool ARedFactionWeaponParticleFxActor::ConfigureImpact(
    ARedFactionImportedLevelActor* InLevelActor,
    const TArray<FString>& ImpactVclipNames,
    const TArray<float>& ImpactVclipRadii,
    const FVector& SurfaceNormal,
    const FVector& ForwardDirection,
    FString& OutError,
    const bool bUseAuthoredInlineDirection,
    APawn* NativeSourceEntity,
    const int32 NativeSourceRoomIndex)
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    const uint64 Configuration = EmitterConfigurationSerial;
    const UWorld* ConfigurationWorld = GetWorld();
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("A newer emitter configuration replaced this request."); return false; }

    if (ImpactVclipNames.Num() == 0 || !ParticleMeshComponent)
    {
        OutError = TEXT("The Red Faction projectile did not provide an impact vclip.");
        return false;
    }

    int32 ImpactRoom = INDEX_NONE;
    if (!ResolveImpactRoom(InLevelActor, GetActorLocation(), NativeSourceRoomIndex, ImpactRoom))
    {
        OutError = TEXT("The Red Faction impact vclip has no available native room owner.");
        return false;
    }

    FRedFactionTableDocument EmitterDocument;
    FRedFactionTableDocument ExplosionDocument;
    if (!URedFactionImportLibrary::LoadVirtualTable(this, TEXT("emitters.tbl"), EmitterDocument, OutError) ||
        !URedFactionImportLibrary::LoadVirtualTable(this, TEXT("explosion.tbl"), ExplosionDocument, OutError) ||
        !EnsureImpactVclipDefinitionCache(this, OutError))
    {
        return false;
    }

    TMap<FString, FRedFactionWeaponParticleEmitterDefinition> Emitters;
    TMap<FString, FRedFactionExplosionDefinition> Explosions;
    if (!ParseEmitterDefinitions(EmitterDocument, Emitters, OutError) ||
        !ParseExplosionDefinitions(ExplosionDocument, Explosions, OutError))
    {
        return false;
    }

    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("The impact configuration was superseded while loading inputs."); return false; }
    SourceActor.Reset();
    LevelActor = InLevelActor;
    WindLevelGeneration = IsValid(InLevelActor) ? InLevelActor->GetImportedLevelGeneration() : -1;
    EmitterStates.Reset();
    Particles.Reset();
    RenderSections.Reset();
    SectionIndexByTexture.Reset();
    SectionFrameCountByTexture.Reset();
    SectionBitmapMetadataByTexture.Reset();
    DirectVfxFileName.Reset();
    DirectVfxVisualSections.Reset();
    DirectVfxFrameCount = 0;
    DirectVfxCurrentFrameIndex = INDEX_NONE;
    DirectVfxFramesPerSecond = 0.0f;
    DirectVfxDurationSeconds = 0.0f;
    if (DirectVfxMeshComponent)
    {
        DirectVfxMeshComponent->ClearAllMeshSections();
        DirectVfxMeshComponent->SetVisibility(false);
        DirectVfxMeshComponent->SetRelativeScale3D(FVector::OneVector);
        DirectVfxMeshComponent->SetRelativeRotation(FRotator::ZeroRotator);
    }
    EffectAgeSeconds = 0.0f;
    bTrailEffect = false;
    RandomStream.Initialize(HashCombine(GetTypeHash(GetActorLocation()), GetUniqueID()));

    EffectUp = SurfaceNormal.GetSafeNormal();
    if (EffectUp.IsNearlyZero())
    {
        EffectUp = FVector::UpVector;
    }
    EffectForward = FVector::VectorPlaneProject(ForwardDirection, EffectUp).GetSafeNormal();
    if (EffectForward.IsNearlyZero())
    {
        EffectForward = FVector::CrossProduct(FVector::RightVector, EffectUp).GetSafeNormal();
    }
    if (EffectForward.IsNearlyZero())
    {
        EffectForward = FVector::ForwardVector;
    }
    EffectRight = FVector::CrossProduct(EffectUp, EffectForward).GetSafeNormal();
    EffectForward = FVector::CrossProduct(EffectRight, EffectUp).GetSafeNormal();

    const bool bNativeSourceNoDepthEligible = HasNativeVclipNoDepthEligibility(NativeSourceEntity);
    bool bAllRequestedVclipsAreZeroParticle = true;
    for (int32 VclipIndex = 0; VclipIndex < ImpactVclipNames.Num(); ++VclipIndex)
    {
        const FRedFactionImpactVclipDefinition* Vclip =
            GRedFactionImpactVclipDefinitionCache.Definitions.Find(
                NormalizeTableToken(ImpactVclipNames[VclipIndex]));
        if (!Vclip)
        {
            bAllRequestedVclipsAreZeroParticle = false;
            continue;
        }
        const float RadiusCentimeters = ImpactVclipRadii.IsValidIndex(VclipIndex)
            ? ImpactVclipRadii[VclipIndex]
            : RetailUnitsToUnrealCentimeters;
        if (!FMath::IsFinite(RadiusCentimeters))
        {
            OutError = TEXT("The Red Faction impact vclip radius is not finite.");
            return false;
        }
        const float EffectScale = RadiusCentimeters / RetailUnitsToUnrealCentimeters;
        bAllRequestedVclipsAreZeroParticle &= IsVerifiedZeroParticleVclip(*Vclip, EffectScale);

        if (DirectVfxFileName.IsEmpty() &&
            DirectVfxMeshComponent &&
            !Vclip->VfxFileName.IsEmpty())
        {
            FString DirectVfxError;
            if (ApplyDirectVfxFrame(
                    Vclip->VfxFileName,
                    0,
                    DirectVfxError))
            {
                DirectVfxMeshComponent->SetRelativeScale3D(FVector(EffectScale));
                DirectVfxMeshComponent->SetRelativeRotation(
                    FRotationMatrix::MakeFromZ(EffectUp).Rotator());
                DirectVfxMeshComponent->SetVisibility(true);
            }
            else
            {
                UE_LOG(
                    LogRedFactionWeaponParticles,
                    Verbose,
                    TEXT("Direct impact VFX %s was not decoded: %s"),
                    *Vclip->VfxFileName,
                    *DirectVfxError);
            }
        }

        if (!Vclip->VbmFileName.IsEmpty() && !Vclip->bLiquidSurface)
        {
            FRedFactionWeaponParticleEmitterDefinition BitmapDefinition;
            BitmapDefinition.BitmapName = Vclip->VbmFileName;
            BitmapDefinition.bGlow = Vclip->bVbmGlow;
            BitmapDefinition.bNoDepthCheck = Vclip->bNoDepthCheck && bNativeSourceNoDepthEligible;
            int32 BitmapFrameCount = 0;
            FRedFactionWeaponParticleBitmapMetadata BitmapMetadata;
            const int32 BitmapSectionIndex = EnsureRenderSection(
                BitmapDefinition, BitmapFrameCount, &BitmapMetadata, true);
            FRedFactionWeaponParticle BitmapParticle;
            if (Particles.Num() < MaximumRuntimeParticles &&
                InitializeRetailVclipBitmapParticle(
                    BitmapParticle, GetActorLocation(), EffectScale, BitmapSectionIndex,
                    BitmapFrameCount, BitmapMetadata, Vclip->InlineEmitterDefinition.DestinationColor,
                    RandomStream))
            {
                BitmapParticle.RoomIndex = ImpactRoom;
                Particles.Add(MoveTemp(BitmapParticle));
            }
        }

        const FRedFactionExplosionDefinition* Explosion =
            Vclip->bCodeExplode && !Vclip->ExplosionName.IsEmpty()
                ? Explosions.Find(NormalizeTableToken(Vclip->ExplosionName))
                : nullptr;
        if (Explosion)
        {
            const FVector GraphAxis = ResolveExplosionGraphAxis(
                SurfaceNormal, bUseAuthoredInlineDirection);
            for (const FRedFactionExplosionEmitterBinding& Binding : Explosion->CentralEmitters)
            {
                if (Binding.MinimumSizeBeforeUse > EffectScale)
                {
                    continue;
                }
                const FRedFactionWeaponParticleEmitterDefinition* Definition =
                    Emitters.Find(NormalizeTableToken(Binding.EmitterName));
                if (!Definition || Definition->BitmapName.IsEmpty())
                {
                    continue;
                }

                FRedFactionWeaponParticleEmitterState State;
                State.Definition = *Definition;
                State.Scale = EffectScale;
                ConfigureExplosionCentralEmission(
                    State, GraphAxis, Explosion->CentralRandomPositionFactor, RandomStream);
                State.bProcessPerFrame = Binding.bProcessPerFrame;
                const bool bUsesGraphLifetime =
                    Binding.PlayTimeFactor >= TNumericLimits<float>::Max() * 0.5f;
                const float BindingPlayTimeSeconds = bUsesGraphLifetime
                    ? Explosion->PlayTimeSeconds
                    : Binding.PlayTimeFactor * EffectScale;
                State.ProcessUntilAgeSeconds = FMath::Min(
                    BindingPlayTimeSeconds,
                    Explosion->PlayTimeSeconds);
                State.SectionIndex = EnsureRenderSection(
                    *Definition, State.BitmapFrameCount, &State.BitmapMetadata);
                if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
                { OutError = TEXT("The impact graph was superseded while preparing a central bitmap."); return false; }
                const int32 StateIndex = EmitterStates.Add(MoveTemp(State));
                const auto Initialization = InitializeEmitterState(StateIndex, true, ImpactRoom);
                if (Initialization.Status != ERedFactionEmitterInitializationStatus::Ready)
                { OutError = Initialization.Diagnostic.IsEmpty() ? TEXT("A central emitter initialization is unavailable.") : Initialization.Diagnostic; return false; }
            }

            if (Explosion->SparksCount > 0)
            {
                const FRedFactionWeaponParticleEmitterDefinition* SparksDefinition =
                    Emitters.Find(NormalizeTableToken(Explosion->SparksEmitterName));
                if (SparksDefinition && !SparksDefinition->BitmapName.IsEmpty())
                {
                    FRedFactionWeaponParticleEmitterState SparksState;
                    SparksState.Definition = *SparksDefinition;
                    SparksState.Scale = EffectScale;
                    SparksState.RoomIndex = ImpactRoom;
                    SparksState.SectionIndex = EnsureRenderSection(
                        *SparksDefinition,
                        SparksState.BitmapFrameCount,
                        &SparksState.BitmapMetadata);
                    ConfigureExplosionSparkEmission(SparksState, GraphAxis, RandomStream);
                    for (int32 SparkIndex = 0; SparkIndex < Explosion->SparksCount; ++SparkIndex)
                    {
                        SpawnParticle(SparksState);
                    }
                }
            }
        }

        if (Vclip->InlineParticleCount > 0 &&
            !Vclip->InlineEmitterDefinition.BitmapName.IsEmpty())
        {
            const int32 ParticleCount = ResolveInlineVclipParticleCount(
                Vclip->InlineParticleCount,
                EffectScale);
            if (ParticleCount == 0)
            {
                continue;
            }
            FRedFactionWeaponParticleEmitterState InlineState;
            InlineState.Definition = Vclip->InlineEmitterDefinition;
            InlineState.Definition.bNoDepthCheck |= Vclip->bNoDepthCheck && bNativeSourceNoDepthEligible;
            InlineState.Scale = EffectScale;
            InlineState.RoomIndex = ImpactRoom;
            InlineState.SectionIndex = EnsureRenderSection(
                InlineState.Definition,
                InlineState.BitmapFrameCount,
                &InlineState.BitmapMetadata);
            ConfigureInlineVclipEmission(
                InlineState,
                SurfaceNormal,
                bUseAuthoredInlineDirection,
                Vclip->bRadiusInMultiples);
            for (int32 ParticleIndex = 0; ParticleIndex < ParticleCount; ++ParticleIndex)
            {
                SpawnParticle(InlineState);
            }
        }
    }

    if (EmitterStates.Num() == 0 && Particles.Num() == 0 && DirectVfxFileName.IsEmpty() &&
        !bAllRequestedVclipsAreZeroParticle)
    {
        OutError = TEXT("No supported representation was resolved for the projectile impact vclips.");
        return false;
    }

    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("A newer emitter request superseded this configuration."); return false; }
    bConfigured = true;
    RebuildParticleMesh();
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::SpawnImpact(
    UObject* WorldContextObject,
    AActor* Owner,
    APawn* Instigator,
    ARedFactionImportedLevelActor* InLevelActor,
    const FVector& ImpactLocation,
    const TArray<FString>& ImpactVclipNames,
    const TArray<float>& ImpactVclipRadii,
    const FVector& SurfaceNormal,
    const FVector& ForwardDirection,
    FString& OutError,
    const bool bUseAuthoredInlineDirection,
    APawn* NativeSourceEntity,
    const int32 NativeSourceRoomIndex)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || World->GetNetMode() == NM_DedicatedServer)
    {
        OutError = TEXT("Impact presentation is unavailable without a render-capable world.");
        return false;
    }
    if (ImpactVclipNames.Num() == 0)
    {
        OutError = TEXT("The Red Faction weapon did not provide an impact vclip.");
        return false;
    }

    int32 ImpactRoom = INDEX_NONE;
    if (!ResolveImpactRoom(InLevelActor, ImpactLocation, NativeSourceRoomIndex, ImpactRoom))
    {
        OutError = TEXT("The Red Faction impact vclip has no available native room owner.");
        return false;
    }

    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = Owner;
    SpawnParameters.Instigator = Instigator;
    SpawnParameters.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ARedFactionWeaponParticleFxActor* ImpactFx =
        World->SpawnActor<ARedFactionWeaponParticleFxActor>(
            StaticClass(),
            ImpactLocation,
            FRotator::ZeroRotator,
            SpawnParameters);
    if (!ImpactFx)
    {
        OutError = TEXT("Unable to spawn the Red Faction impact particle actor.");
        return false;
    }

    if (!ImpactFx->ConfigureImpact(
            InLevelActor,
            ImpactVclipNames,
            ImpactVclipRadii,
            SurfaceNormal,
            ForwardDirection,
            OutError,
            bUseAuthoredInlineDirection,
            NativeSourceEntity,
            ImpactRoom))
    {
        ImpactFx->Destroy();
        return false;
    }

    if (ImpactFx->EmitterStates.IsEmpty() && ImpactFx->Particles.IsEmpty() &&
        ImpactFx->DirectVfxFileName.IsEmpty())
    {
        // A verified zero-particle request is handled, but needs no actor or
        // retained render resources. ConfigureImpact rejects unsupported
        // empty results before reaching this creation-owner cleanup.
        ImpactFx->ReleaseRuntimeMemory();
        ImpactFx->Destroy();
    }
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::SpawnOneShotParticle(
    UObject* WorldContextObject,
    AActor* Owner,
    APawn* Instigator,
    ARedFactionImportedLevelActor* InLevelActor,
    const FVector& WorldLocation,
    const FString& BitmapName,
    const float RadiusCentimeters,
    const float LifeSeconds,
    const FLinearColor& Color,
    FString& OutError,
    const bool bGlow)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || World->GetNetMode() == NM_DedicatedServer)
    {
        OutError = TEXT("One-shot particle presentation is unavailable without a render-capable world.");
        return false;
    }

    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = Owner;
    SpawnParameters.Instigator = Instigator;
    SpawnParameters.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ARedFactionWeaponParticleFxActor* ParticleFx =
        World->SpawnActor<ARedFactionWeaponParticleFxActor>(
            StaticClass(),
            WorldLocation,
            FRotator::ZeroRotator,
            SpawnParameters);
    if (!ParticleFx)
    {
        OutError = TEXT("Unable to spawn the Red Faction one-shot particle actor.");
        return false;
    }

    if (!ParticleFx->ConfigureOneShotParticle(
            InLevelActor,
            BitmapName,
            RadiusCentimeters,
            LifeSeconds,
            Color,
            OutError,
            bGlow))
    {
        ParticleFx->Destroy();
        return false;
    }

    OutError.Reset();
    return true;
}

bool ARedFactionWeaponParticleFxActor::ConfigureOneShotParticle(
    ARedFactionImportedLevelActor* InLevelActor,
    const FString& BitmapName,
    const float RadiusCentimeters,
    const float LifeSeconds,
    const FLinearColor& Color,
    FString& OutError,
    const bool bGlow)
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    const uint64 Configuration = EmitterConfigurationSerial;
    const UWorld* ConfigurationWorld = GetWorld();
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("A newer emitter configuration replaced this request."); return false; }

    if (!ParticleMeshComponent || BitmapName.IsEmpty() ||
        RadiusCentimeters <= 0.0f || LifeSeconds <= 0.0f)
    {
        OutError = TEXT("The one-shot Red Faction particle has invalid bitmap, radius, or life input.");
        return false;
    }

    SourceActor.Reset();
    LevelActor = InLevelActor;
    WindLevelGeneration = IsValid(InLevelActor) ? InLevelActor->GetImportedLevelGeneration() : -1;
    EmitterStates.Reset();
    Particles.Reset();
    RenderSections.Reset();
    SectionIndexByTexture.Reset();
    SectionFrameCountByTexture.Reset();
    SectionBitmapMetadataByTexture.Reset();
    EffectAgeSeconds = 0.0f;
    bTrailEffect = false;
    RandomStream.Initialize(HashCombine(GetTypeHash(GetActorLocation()), GetUniqueID()));
    EffectForward = FVector::ForwardVector;
    EffectRight = FVector::RightVector;
    EffectUp = FVector::UpVector;

    FRedFactionWeaponParticleEmitterState State;
    State.Definition.Name = TEXT("one-shot particle");
    State.Definition.BitmapName = BitmapName;
    State.Definition.MinimumLifeSeconds = LifeSeconds;
    State.Definition.MaximumLifeSeconds = LifeSeconds;
    State.Definition.MinimumParticleRadius = RadiusCentimeters / RetailUnitsToUnrealCentimeters;
    State.Definition.MaximumParticleRadius = State.Definition.MinimumParticleRadius;
    State.Definition.StartColor = Color;
    State.Definition.DestinationColor = Color;
    State.Definition.bGlow = bGlow;
    State.SectionIndex = EnsureRenderSection(
        State.Definition, State.BitmapFrameCount, &State.BitmapMetadata);
    State.bCanEmit = false;
    State.bProcessPerFrame = false;
    // This is a direct particle allocation, not emitter initialization: no
    // initial scheduling, alternate-state draw, or dedicated spawn rearm.
    State.bRuntimeSourceFrameInitialized = true;
    State.bRuntimeSourcePositionIsWorldSpace = true;
    const FVector OneShotPosition = GetActorLocation();
    State.RuntimeSourcePosition = FVector(
        OneShotPosition.X, OneShotPosition.Z, -OneShotPosition.Y) / RetailUnitsToUnrealCentimeters;
    NormalizeRetailParticleEmissionDirection(
        FVector(EffectForward.X, EffectForward.Z, -EffectForward.Y), State.RuntimeSourceDirection);
    if (IsValid(InLevelActor))
    {
        InLevelActor->FindImportedGeometryRoom(GetActorLocation(), State.RoomIndex);
    }
    SpawnParticle(State);
    if (Particles.IsEmpty())
    {
        OutError = FString::Printf(
            TEXT("Unable to initialize one-shot Red Faction particle '%s'."),
            *BitmapName);
        return false;
    }

    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld))
    { OutError = TEXT("A newer emitter request superseded this configuration."); return false; }
    bConfigured = true;
    RebuildParticleMesh();
    OutError.Reset();
    return true;
}

void ARedFactionWeaponParticleFxActor::StopEmitting()
{
    if (++EmitterConfigurationSerial == 0) ++EmitterConfigurationSerial;
    SourceActor.Reset();
    for (FRedFactionWeaponParticleEmitterState& State : EmitterStates)
    {
        State.bCanEmit = false;
        State.bProcessPerFrame = false;
    }
}

void ARedFactionWeaponParticleFxActor::Tick(const float DeltaSeconds)
{
    if (bEmitterTickInProgress) return;
    TGuardValue<bool> TickGuard(bEmitterTickInProgress, true);
    Super::Tick(DeltaSeconds);
    uint64 Configuration = EmitterConfigurationSerial;
    const UWorld* ConfigurationWorld = GetWorld();
    if (!bConfigured)
    {
        return;
    }
    ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    if (WindLevelGeneration >= 0 &&
        (!IsValid(ImportedLevelActor) ||
         ImportedLevelActor->GetImportedLevelGeneration() != WindLevelGeneration ||
         (bBurnPresentationBound &&
          (!ImportedLevelActor->IsImportedRuntimeGeometryPublished() ||
           ImportedLevelActor->GetImportedRuntimeGeometryPublicationEpoch() != ManualBurnPublicationEpoch))))
    {
        //Retire this stale level presentation, not the process emitter pool.
        ReleaseRuntimeMemory();
        Destroy();
        return;
    }
    if (IsValid(ImportedLevelActor) && ImportedLevelActor->IsImportedWorldPaused())
    {
        return;
    }
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return;

    if (bManualBurnPresentation)
    {
        // The burn world owner has already processed controls and will advance
        // these particles once. Tick must not repeat either phase.
        return;
    }

    if (!EmitterStates.IsEmpty())
    {
        FRedFactionNativeEmitterClockSample Clock;
        FString Error;
        if (!TryCaptureRedFactionNativeEmitterClock(this, Clock, Error) || !Clock.bEffectiveDeltaKnown)
        {
            if (Error.IsEmpty()) Error = TEXT("The native emitter frame delta is unavailable.");
            if (IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld) && EmitterClockDiagnostic != Error)
            { EmitterClockDiagnostic = Error; UE_LOG(LogRedFactionWeaponParticles, Verbose, TEXT("%s"), *Error); }
            return;
        }
        if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return;
    }

    const float SafeDeltaSeconds = FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
    EffectAgeSeconds += SafeDeltaSeconds;
    if (bTrailEffect && !SourceActor.IsValid())
    {
        StopEmitting();
        Configuration = EmitterConfigurationSerial; //The stop is a pure, owned local write.
    }
    const int32 StateCount = EmitterStates.Num();
    for (int32 StateIndex = 0; StateIndex < StateCount; ++StateIndex)
    {
        const auto Phase = ProcessEmitterState(StateIndex);
        if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return;
        if (Phase.Status != ERedFactionEmitterInitializationStatus::Ready)
        {
            if (!Phase.Diagnostic.IsEmpty() && EmitterClockDiagnostic != Phase.Diagnostic)
            { EmitterClockDiagnostic = Phase.Diagnostic; UE_LOG(LogRedFactionWeaponParticles, Verbose, TEXT("%s"), *EmitterClockDiagnostic); }
            return;
        }
    }
    EmitterClockDiagnostic.Reset();
    UpdateParticles(SafeDeltaSeconds);
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return;
    UpdateDirectVfx();
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return;
    RebuildParticleMesh();
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return;

    if (!bLevelEmitter && !HasPendingEmission() && Particles.Num() == 0)
    {
        Destroy();
    }
}

bool ARedFactionWeaponParticleFxActor::ApplyDirectVfxFrame(
    FString LogicalFileName,
    const int32 FrameIndex,
    FString& OutError,
    const TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride)
{
    if (!DirectVfxMeshComponent || LogicalFileName.IsEmpty())
    {
        OutError = TEXT("The direct weapon VFX frame has invalid input.");
        return false;
    }

    TArray<FRedFactionMeshSection> ResolvedSections;
    int32 ResolvedFrameCount = 0;
    float ResolvedFramesPerSecond = 0.0f;
    float ResolvedDurationSeconds = 0.0f;
    if (!URedFactionImportLibrary::LoadVirtualVfxFrameSections(
            this,
            LogicalFileName,
            FrameIndex,
            ResolvedSections,
            ResolvedFrameCount,
            ResolvedFramesPerSecond,
            ResolvedDurationSeconds,
            OutError) ||
        !URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            DirectVfxMeshComponent,
            ResolvedSections,
            false,
            OutError,
            GraphicsPipelineOverride))
    {
        return false;
    }

    DirectVfxFileName = MoveTemp(LogicalFileName);
    DirectVfxVisualSections = MoveTemp(ResolvedSections);
    DirectVfxFrameCount = ResolvedFrameCount;
    DirectVfxCurrentFrameIndex = FMath::Clamp(
        FrameIndex,
        0,
        FMath::Max(DirectVfxFrameCount - 1, 0));
    DirectVfxFramesPerSecond = ResolvedFramesPerSecond;
    DirectVfxDurationSeconds = ResolvedDurationSeconds;
    OutError.Reset();
    return true;
}

void ARedFactionWeaponParticleFxActor::UpdateDirectVfx()
{
    if (DirectVfxFileName.IsEmpty() || !DirectVfxMeshComponent)
    {
        return;
    }
    if (DirectVfxDurationSeconds <= 0.0f || EffectAgeSeconds >= DirectVfxDurationSeconds)
    {
        DirectVfxMeshComponent->ClearAllMeshSections();
        DirectVfxMeshComponent->SetVisibility(false);
        DirectVfxFileName.Reset();
        DirectVfxVisualSections.Reset();
        return;
    }

    const int32 DesiredFrameIndex = FMath::Clamp(
        FMath::FloorToInt(EffectAgeSeconds * DirectVfxFramesPerSecond),
        0,
        FMath::Max(DirectVfxFrameCount - 1, 0));
    if (DesiredFrameIndex == DirectVfxCurrentFrameIndex)
    {
        return;
    }

    FString FrameError;
    if (!ApplyDirectVfxFrame(
            DirectVfxFileName,
            DesiredFrameIndex,
            FrameError))
    {
        UE_LOG(
            LogRedFactionWeaponParticles,
            Verbose,
            TEXT("Unable to advance direct impact VFX %s: %s"),
            *DirectVfxFileName,
            *FrameError);
        DirectVfxMeshComponent->ClearAllMeshSections();
        DirectVfxMeshComponent->SetVisibility(false);
        DirectVfxFileName.Reset();
        DirectVfxVisualSections.Reset();
        return;
    }
}

int32 ARedFactionWeaponParticleFxActor::EnsureRenderSection(
    const FRedFactionWeaponParticleEmitterDefinition& Definition,
    int32& OutBitmapFrameCount,
    FRedFactionWeaponParticleBitmapMetadata* OutBitmapMetadata,
    const bool bRequireDecodedMetadata)
{
    const uint64 Configuration = EmitterConfigurationSerial;
    const UWorld* ConfigurationWorld = GetWorld();
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return INDEX_NONE;
    FRedFactionWeaponParticleBitmapMetadata BitmapMetadata;
    const FString TextureKey = FString::Printf(
        TEXT("%s|%s|%s"),
        *NormalizeTableToken(Definition.BitmapName),
        Definition.bGlow ? TEXT("glow") : TEXT("alpha"),
        Definition.bNoDepthCheck ? TEXT("nodepth") : TEXT("depth"));
    if (const int32* ExistingIndex = SectionIndexByTexture.Find(TextureKey))
    {
        BitmapMetadata = SectionBitmapMetadataByTexture.FindRef(TextureKey);
        OutBitmapFrameCount = SectionFrameCountByTexture.FindRef(TextureKey);
        if (OutBitmapMetadata)
        {
            *OutBitmapMetadata = BitmapMetadata;
        }
        if (bRequireDecodedMetadata &&
            !IsValidRetailVclipBitmapMetadata(OutBitmapFrameCount, BitmapMetadata))
        {
            OutBitmapFrameCount = 0;
            return INDEX_NONE;
        }
        OutBitmapFrameCount = FMath::Max(OutBitmapFrameCount, 1);
        return *ExistingIndex;
    }

    OutBitmapFrameCount = 1;
    UTexture2D* PreviewTexture = nullptr;
    bool bHasAlpha = false;
    FString ResolvedLogicalName;
    float FramesPerSecond = 0.0f;
    FString TextureError;
    const bool bLoadedBitmap = URedFactionImportLibrary::LoadVirtualTexturePreviewFrame(
        this,
        Definition.BitmapName,
        0,
        PreviewTexture,
        bHasAlpha,
        ResolvedLogicalName,
        OutBitmapFrameCount,
        FramesPerSecond,
        TextureError);
    if (!IsEmitterConfigurationCurrent(Configuration, ConfigurationWorld)) return INDEX_NONE;
    if (bLoadedBitmap && PreviewTexture && OutBitmapFrameCount > 0 &&
        PreviewTexture->GetSizeX() > 0 && PreviewTexture->GetSizeY() > 0)
    {
        BitmapMetadata.FramesPerSecond = FramesPerSecond;
        BitmapMetadata.AspectRatio = static_cast<float>(PreviewTexture->GetSizeX()) /
            static_cast<float>(PreviewTexture->GetSizeY());
        BitmapMetadata.bDecoded = FMath::IsFinite(BitmapMetadata.AspectRatio) &&
            BitmapMetadata.AspectRatio > 0.0f;
    }
    if (OutBitmapMetadata)
    {
        *OutBitmapMetadata = BitmapMetadata;
    }
    if (!BitmapMetadata.bDecoded)
    {
        OutBitmapFrameCount = 1;
        UE_LOG(
            LogRedFactionWeaponParticles,
            Verbose,
            TEXT("Particle bitmap metadata '%s' could not be loaded: %s"),
            *Definition.BitmapName,
            *TextureError);
    }
    if (bRequireDecodedMetadata &&
        !IsValidRetailVclipBitmapMetadata(OutBitmapFrameCount, BitmapMetadata))
    {
        // VClip billboards derive lifetime from real animation metadata.
        // An earlier emitter's fallback section is never valid evidence.
        OutBitmapFrameCount = 0;
        return INDEX_NONE;
    }

    OutBitmapFrameCount = FMath::Max(OutBitmapFrameCount, 1);
    const int32 BaseSectionIndex = RenderSections.Num();
    for (int32 FrameIndex = 0; FrameIndex < OutBitmapFrameCount; ++FrameIndex)
    {
        const int32 SectionIndex = RenderSections.Num();
        FRedFactionMeshSection& Section = RenderSections.AddDefaulted_GetRef();
        Section.MaterialIndex = SectionIndex;
        Section.TextureName = Definition.BitmapName;
        Section.PreviewTextureFrameIndex = FrameIndex;
        Section.bFullBright = true;
        Section.bTransparent = true;
        Section.bAdditive = Definition.bGlow;
        Section.bDisableDepthTest = Definition.bNoDepthCheck;
    }
    SectionIndexByTexture.Add(TextureKey, BaseSectionIndex);
    SectionFrameCountByTexture.Add(TextureKey, OutBitmapFrameCount);
    SectionBitmapMetadataByTexture.Add(TextureKey, BitmapMetadata);
    return BaseSectionIndex;
}

bool ARedFactionWeaponParticleFxActor::IsEmitterConfigurationCurrent(
    const uint64 ExpectedSerial, const UWorld* ExpectedWorld) const
{
    const UWorld* World = GetWorld();
    return IsValid(this) && !IsActorBeingDestroyed() && World && !World->bIsTearingDown &&
        World == ExpectedWorld && EmitterConfigurationSerial == ExpectedSerial;
}

FRedFactionEmitterInitializationResult ARedFactionWeaponParticleFxActor::InitializeEmitterState(
    const int32 StateIndex, const bool bEnabled, const int32 SuppliedRoomIndex,
    const FVector* PreviousSourcePosition)
{
    FRedFactionEmitterInitializationResult Result;
    if (!EmitterStates.IsValidIndex(StateIndex))
    { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    const uint64 Serial = EmitterConfigurationSerial;
    auto Candidate = EmitterStates[StateIndex];
    const TWeakObjectPtr<ARedFactionImportedLevelActor> HeldLevel = LevelActor;
    const int64 Generation = WindLevelGeneration;
    const uint64 Publication = HeldLevel.IsValid() ? HeldLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const UWorld* World = GetWorld();
    const auto LocalCurrent = [&]()
    {
        return IsEmitterConfigurationCurrent(Serial, World) && EmitterStates.IsValidIndex(StateIndex) &&
            LevelActor == HeldLevel && WindLevelGeneration == Generation && HeldLevel.IsValid() &&
            HeldLevel->GetImportedLevelGeneration() == Generation &&
            HeldLevel->GetImportedRuntimeGeometryPublicationEpoch() == Publication;
    };
    if (!LocalCurrent()) { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    if (Candidate.bOverrideWorldSourcePosition)
    {
        const FVector WorldPosition = GetActorLocation() + Candidate.WorldSourceOffset;
        Candidate.RuntimeSourcePosition = FVector(WorldPosition.X, WorldPosition.Z, -WorldPosition.Y) / RetailUnitsToUnrealCentimeters;
    }
    else Candidate.RuntimeSourcePosition = Candidate.Definition.SourcePosition * (Candidate.bScaleSourcePosition ? Candidate.Scale : 1.0f);
    Candidate.bRuntimeSourcePositionIsWorldSpace = Candidate.bOverrideWorldSourcePosition;
    const FVector Direction = Candidate.bOverrideWorldSourceDirection
        ? FVector(Candidate.WorldSourceDirection.X, Candidate.WorldSourceDirection.Z, -Candidate.WorldSourceDirection.Y)
        : Candidate.Definition.SourceDirection;
    Candidate.RuntimeSourceDirection = FVector::ZeroVector;
    NormalizeRetailParticleEmissionDirection(Direction, Candidate.RuntimeSourceDirection);
    Candidate.bRuntimeSourceFrameInitialized = true;
    Candidate.RuntimeLevelGeneration = Generation;
    Candidate.RuntimeLevelPublicationEpoch = Publication;
    if (!TryInitializeRetailEmitterRoom(Candidate, HeldLevel.Get(), Generation, SuppliedRoomIndex,
            PreviousSourcePosition, Result.Diagnostic)) return Result;
    FRedFactionNativeEmitterClockSample Clock;
    if (!TryCaptureRedFactionNativeEmitterClock(this, Clock, Result.Diagnostic)) return Result;
    if (!LocalCurrent()) { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    if (!IsRetailEmitterClockSupported(Candidate, Clock) ||
        (Candidate.Definition.bInitiallyOn && !IsRetailEmitterDelaySupported(Candidate)) ||
        !IsRedFactionNativeEmitterClockDomainCurrent(this, Clock.Domain) || !LocalCurrent())
    { Result.Diagnostic = TEXT("The emitter constructor clock/domain or delay is unavailable."); return Result; }
    InitializeRetailEmitterPhases(Candidate, bEnabled, Clock, RandomStream,
        [this, &LocalCurrent](const auto& Control) { if (LocalCurrent()) SpawnParticle(Control); });
    //A completed phase is published only to the same array/configuration.
    //No borrowed member reference spans the geometry/clock/particle callbacks.
    if (EmitterConfigurationSerial != Serial || !EmitterStates.IsValidIndex(StateIndex))
    { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    EmitterStates[StateIndex] = MoveTemp(Candidate);
    Result.bPhaseCompleted = true;
    if (!LocalCurrent() || !IsRedFactionNativeEmitterClockDomainCurrent(this, Clock.Domain))
    { Result.Diagnostic = TEXT("The completed emitter constructor lost its original clock/receiver."); return Result; }
    Result.Status = ERedFactionEmitterInitializationStatus::Ready;
    return Result;
}

FRedFactionEmitterInitializationResult ARedFactionWeaponParticleFxActor::ProcessEmitterState(const int32 StateIndex)
{
    FRedFactionEmitterInitializationResult Result;
    if (!EmitterStates.IsValidIndex(StateIndex))
    { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    const uint64 Serial = EmitterConfigurationSerial;
    auto Candidate = EmitterStates[StateIndex];
    const TWeakObjectPtr<ARedFactionImportedLevelActor> HeldLevel = LevelActor;
    const TWeakObjectPtr<AActor> HeldSource = SourceActor;
    const int64 Generation = WindLevelGeneration;
    const uint64 Publication = HeldLevel.IsValid() ? HeldLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const UWorld* World = GetWorld();
    const auto LocalCurrent = [&]()
    {
        return IsEmitterConfigurationCurrent(Serial, World) && EmitterStates.IsValidIndex(StateIndex) &&
            LevelActor == HeldLevel && SourceActor == HeldSource && WindLevelGeneration == Generation &&
            HeldLevel.IsValid() && HeldLevel->GetImportedLevelGeneration() == Generation &&
            HeldLevel->GetImportedRuntimeGeometryPublicationEpoch() == Publication;
    };
    if (!LocalCurrent()) { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    FTransform ParentFrame;
    int32 ParentRoomIndex = INDEX_NONE;
    const auto* Projectile = Candidate.bFollowSourceActor ? Cast<ARedFactionWeaponProjectileActor>(HeldSource.Get()) : nullptr;
    if (Candidate.bFollowSourceActor && (!Projectile || !Projectile->GetParticleEmitterParentFrame(ParentFrame, ParentRoomIndex)))
    {
        if (!LocalCurrent()) { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
        Candidate.RoomIndex = INDEX_NONE; Candidate.bCanEmit = false; Candidate.bProcessPerFrame = false;
        EmitterStates[StateIndex] = MoveTemp(Candidate);
        Result.Status = ERedFactionEmitterInitializationStatus::Ready; Result.bPhaseCompleted = true;
        return Result;
    }
    const auto Phase = ProcessExternalEmitterControl(Candidate, true, EffectAgeSeconds, RandomStream,
        ParentRoomIndex, [this, &LocalCurrent](const auto& Control) { if (LocalCurrent()) SpawnParticle(Control); }, this, LocalCurrent);
    Result = Phase;
    if (EmitterConfigurationSerial != Serial || !EmitterStates.IsValidIndex(StateIndex))
    { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    if (!Phase.bPhaseCompleted) return Result;
    //Refresh the attached parent's room after scheduling, retaining native order.
    if (Projectile && !Candidate.Definition.bDontMoveWithParent && LocalCurrent())
        Candidate.RoomIndex = Projectile->GetParticleEmitterParentFrame(ParentFrame, ParentRoomIndex) ? ParentRoomIndex : INDEX_NONE;
    if (EmitterConfigurationSerial != Serial || !EmitterStates.IsValidIndex(StateIndex))
    { Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged; return Result; }
    EmitterStates[StateIndex] = MoveTemp(Candidate);
    if (!LocalCurrent()) Result.Status = ERedFactionEmitterInitializationStatus::OwnerChanged;
    return Result;
}

void ARedFactionWeaponParticleFxActor::SpawnParticle(
    const FRedFactionWeaponParticleEmitterState& State)
{
    if (Particles.Num() >= MaximumRuntimeParticles || State.SectionIndex == INDEX_NONE)
    {
        return;
    }

    FVector Origin;
    FVector Forward;
    FVector Right;
    FVector Up;
    ResolveEmitterFrame(State, Origin, Forward, Right, Up);

    const bool bUsesRuntimeSourceFrame =
        State.EmissionMode == ERedFactionWeaponParticleEmissionMode::Emitter &&
        State.bRuntimeSourceFrameInitialized;
    if (bUsesRuntimeSourceFrame)
    {
        const FVector& SourcePosition = State.RuntimeSourcePosition;
        double PositionScale = RetailUnitsToUnrealCentimeters;
        if (!State.bRuntimeSourcePositionIsWorldSpace &&
            (!State.bFollowSourceActor || State.Definition.bDontMoveWithParent))
        {
            const ARedFactionImportedLevelActor* Level = LevelActor.Get();
            if (!IsValid(Level) || Level->GetImportedLevelGeneration() != WindLevelGeneration)
            {
                return;
            }
            const FVector LevelScale = Level->GetActorTransform().GetScale3D();
            if (LevelScale.ContainsNaN() || LevelScale.X <= 0.0 ||
                LevelScale.X != LevelScale.Y || LevelScale.X != LevelScale.Z)
            {
                return;
            }
            PositionScale *= LevelScale.X;
        }
        if (State.bOverrideParentFrame && State.bFollowSourceActor && !State.Definition.bDontMoveWithParent)
        {
            // A character's live mesh frame maps converted model centimetres.
            // Position inherits model scale; direction uses rotation only.
            const FVector Converted(SourcePosition.X, -SourcePosition.Z, SourcePosition.Y);
            Origin = State.ExternalParentFrame.TransformPosition(Converted * PositionScale);
        }
        else
        {
            Origin += (Forward * SourcePosition.Z + Right * SourcePosition.X + Up * SourcePosition.Y) *
                PositionScale;
        }
    }
    else if (State.bOverrideWorldSourcePosition)
    {
        Origin += State.WorldSourceOffset;
    }
    else
    {
        const FVector& SourcePosition = State.Definition.SourcePosition;
        const float SourcePositionScale = State.bScaleSourcePosition ? State.Scale : 1.0f;
        Origin +=
            Forward * SourcePosition.Z * RetailUnitsToUnrealCentimeters * SourcePositionScale +
            Right * SourcePosition.X * RetailUnitsToUnrealCentimeters * SourcePositionScale +
            Up * SourcePosition.Y * RetailUnitsToUnrealCentimeters * SourcePositionScale;
    }

    const FVector& SourceDirection = bUsesRuntimeSourceFrame
        ? State.RuntimeSourceDirection : State.Definition.SourceDirection;
    const FVector ResolvedDirection = !bUsesRuntimeSourceFrame && State.bOverrideWorldSourceDirection
        ? State.WorldSourceDirection
        : Forward * SourceDirection.Z + Right * SourceDirection.X + Up * SourceDirection.Y;
    FVector BaseDirection = ResolvedDirection;
    // Dedicated runtime directions were normalized by 4CDAA0. 4CD460
    // normalizes again only after applying an attached parent's matrix.
    const bool bNormalizeResolvedDirection = !bUsesRuntimeSourceFrame ||
        (State.bFollowSourceActor && !State.Definition.bDontMoveWithParent);
    if (bNormalizeResolvedDirection
        ? !NormalizeRetailParticleEmissionDirection(ResolvedDirection, BaseDirection)
        : (BaseDirection.ContainsNaN() || BaseDirection.SizeSquared() <= 0.0))
    {
        return;
    }
    const bool bExplosionSparks =
        State.EmissionMode == ERedFactionWeaponParticleEmissionMode::ExplosionSparks;
    FVector Direction = BaseDirection;
    // Inline VClips and direct graph sparks always sample. Dedicated emitters
    // bypass the sampler for minimum-dot >= 1 (0x4CD520).
    if (State.EmissionMode != ERedFactionWeaponParticleEmissionMode::Emitter ||
        State.Definition.DirectionRandomness < 1.0f)
    {
        Direction = RandomUnitVectorInCone(
            RandomStream,
            BaseDirection,
            State.EmissionMode == ERedFactionWeaponParticleEmissionMode::ExplosionSparks
                ? State.Definition.DirectionRandomness
                : FMath::Clamp(State.Definition.DirectionRandomness, -1.0f, 1.0f));
    }
    if (Direction.ContainsNaN())
    {
        // Direct graph sparks pass a raw minimum-dot value to 0x559730.
        // Dedicated emitters and inline VClips clamp it (0x4CD520/0x5073FB).
        // Omit invalid samples instead of propagating native NaNs.
        return;
    }
    if (!bExplosionSparks)
    {
        // The full signed radius follows this same sampled direction; there
        // is no independent sphere sample or random radial distance in RF.
        const float SpawnRadiusScale = State.bScaleSpawnRadius ? State.Scale : 1.0f;
        Origin += Direction * State.Definition.SpawnRadius *
            RetailUnitsToUnrealCentimeters * SpawnRadiusScale;
    }

    FRedFactionWeaponParticle& Particle = Particles.AddDefaulted_GetRef();
    Particle.Position = Origin;
    Particle.RoomIndex = State.RoomIndex;
    const float VelocityScale = State.bScaleVelocity ? State.Scale : 1.0f;
    float Speed = RandomRange(
        State.Definition.MinimumVelocity,
        State.Definition.MaximumVelocity);
    if (!bExplosionSparks && State.Definition.bDirectionDependent)
    {
        // Raw x87 in 0x4CD520/0x506E20 multiplies the random speed by one
        // signed dot product. Decompiled dot-squared expressions are wrong.
        Speed *= FVector::DotProduct(Direction, BaseDirection);
    }
    Particle.Velocity = Direction * Speed * RetailUnitsToUnrealCentimeters * VelocityScale;
    if (State.Definition.bAccelerateWithParent)
    {
        if (State.bOverrideParentFrame)
        {
            Particle.Velocity += State.ExternalParentVelocity;
        }
        else if (const AActor* FollowedActor = SourceActor.Get())
        {
            Particle.Velocity += FollowedActor->GetVelocity();
        }
    }
    Particle.StartColor = State.Definition.StartColor;
    Particle.DestinationColor = State.Definition.DestinationColor;
    Particle.CurrentColor = Particle.StartColor;
    const float ParticleRadiusScale = State.bScaleParticleRadius ? State.Scale : 1.0f;
    Particle.Radius = FMath::Max(
        bExplosionSparks ? State.PrototypeParticleRadius :
            RandomRange(State.Definition.MinimumParticleRadius, State.Definition.MaximumParticleRadius) *
                RetailUnitsToUnrealCentimeters * ParticleRadiusScale,
        0.1f);
    const float LifeScale = State.bScaleLife ? State.Scale : 1.0f;
    Particle.LifeSeconds = FMath::Max(
        bExplosionSparks ? State.PrototypeLifeSeconds :
            RandomRange(State.Definition.MinimumLifeSeconds, State.Definition.MaximumLifeSeconds) * LifeScale,
        KINDA_SMALL_NUMBER);
    // explosion_create (0x004C2790) scales central-emitter velocity, radius,
    // and life; direct sparks scale velocity/radius but retain prototype life.
    // Neither path scales growth, acceleration, or gravity.
    Particle.GrowthRate = State.Definition.GrowthRate * RetailUnitsToUnrealCentimeters;
    Particle.Acceleration = State.Definition.Acceleration * RetailUnitsToUnrealCentimeters;
    Particle.GravityScale = State.Definition.GravityScale;
    Particle.RotationRadians = State.Definition.bRandomOrientation
        ? RandomStream.FRandRange(0.0f, 2.0f * PI)
        : 0.0f;
    Particle.SectionIndex = State.SectionIndex;
    Particle.BitmapFrameCount = State.BitmapFrameCount;
    Particle.BitmapAspectRatio = State.BitmapMetadata.AspectRatio;
    Particle.AgePercentToFinishVbm = State.Definition.AgePercentToFinishVbm;
    Particle.Bounciness = DecodeRetailParticleBounciness(State.Definition.Bounciness);
    Particle.Stickiness = DecodeRetailParticleStickiness(State.Definition.Stickiness);
    Particle.Swirliness = State.Definition.Swirliness;
    Particle.bColorChange = State.Definition.bColorChange;
    Particle.bGravity = State.Definition.bGravity;
    Particle.bAccelerate = State.Definition.bAccelerate;
    Particle.bCollide = State.Definition.bCollide && Particle.RoomIndex != INDEX_NONE;
    Particle.bLiquidEligible = State.Definition.bCollideLiquid;
    Particle.bCollideAndDie = State.Definition.bCollideAndDie;
    Particle.bExplodeOnCollision = State.Definition.bExplodeOnCollision;
    Particle.bLoopBitmap = State.Definition.bLoopBitmap;
    Particle.bHoldLastBitmapFrame = State.Definition.bHoldLastBitmapFrame;
    Particle.bVelocityStretch = State.Definition.bVelocityStretch;
    Particle.bWind = State.Definition.bWind;
}

void ARedFactionWeaponParticleFxActor::ResolveEmitterFrame(
    const FRedFactionWeaponParticleEmitterState& State,
    FVector& OutOrigin,
    FVector& OutForward,
    FVector& OutRight,
    FVector& OutUp) const
{
    if (State.EmissionMode == ERedFactionWeaponParticleEmissionMode::Emitter &&
        State.bRuntimeSourceFrameInitialized)
    {
        // Raw RF world sources belong to the imported level's frame. Explicit
        // world snapshots are already global and bypass that transform.
        OutOrigin = FVector::ZeroVector;
        OutForward = -FVector::RightVector;
        OutRight = FVector::ForwardVector;
        OutUp = FVector::UpVector;
        if (State.bFollowSourceActor && !State.Definition.bDontMoveWithParent)
        {
            if (State.bOverrideParentFrame)
            {
                OutOrigin = State.ExternalParentFrame.GetLocation();
                OutForward = State.ExternalParentFrame.TransformVectorNoScale(OutForward);
                OutRight = State.ExternalParentFrame.TransformVectorNoScale(OutRight);
                OutUp = State.ExternalParentFrame.TransformVectorNoScale(OutUp);
                return;
            }
            const ARedFactionWeaponProjectileActor* Projectile =
                Cast<ARedFactionWeaponProjectileActor>(SourceActor.Get());
            FTransform ParentFrame;
            int32 ParentRoomIndex = INDEX_NONE;
            if (Projectile && Projectile->GetParticleEmitterParentFrame(ParentFrame, ParentRoomIndex))
            {
                // The frame consumes C(RF)=(X,-Z,Y), so transform these
                // converted basis vectors once. Never orient by velocity.
                OutOrigin = ParentFrame.GetLocation();
                OutForward = ParentFrame.TransformVectorNoScale(OutForward);
                OutRight = ParentFrame.TransformVectorNoScale(OutRight);
                OutUp = ParentFrame.TransformVectorNoScale(OutUp);
            }
        }
        else if (!State.bRuntimeSourcePositionIsWorldSpace)
        {
            if (const ARedFactionImportedLevelActor* Level = LevelActor.Get(); IsValid(Level))
            {
                const FTransform LevelTransform = Level->GetActorTransform();
                OutOrigin = LevelTransform.GetLocation();
                OutForward = LevelTransform.TransformVectorNoScale(OutForward);
                OutRight = LevelTransform.TransformVectorNoScale(OutRight);
                OutUp = LevelTransform.TransformVectorNoScale(OutUp);
                // SpawnParticle scales only the source position. Direction
                // rotation must not inherit imported-level scale.
            }
        }
        return;
    }
    if (State.bWorldAligned)
    {
        // rf_vclip_spawn_runtime_effect (0x00506E20) copies an inline
        // vclip's authored RF-space position directly for either direction
        // mode. Authored direction uses these axes only when the optional
        // direction vector is null. Import conversion is (X,-Z,Y).
        // The effect location and authored offsets are global: neither the
        // dying body's rotation nor the surface frame rotates these axes.
        OutOrigin = GetActorLocation();
        OutForward = -FVector::RightVector;
        OutRight = FVector::ForwardVector;
        OutUp = FVector::UpVector;
        return;
    }
    OutOrigin = GetActorLocation();
    OutForward = EffectForward;
    OutRight = EffectRight;
    OutUp = EffectUp;
}

void ARedFactionWeaponParticleFxActor::SpawnCollisionFragments(
    FRedFactionWeaponParticle& Parent,
    const float IncomingNormalSpeed,
    const FVector& ResultNormal)
{
    // 4CC092..4CC1C7 tests the current (already grown) radius and incoming
    // normal speed. Shrink and the count draw precede the capacity check.
    if (Parent.Radius <= 0.1f * RetailUnitsToUnrealCentimeters)
    {
        Parent.bExplodeOnCollision = false;
        return;
    }
    if (IncomingNormalSpeed <= RetailUnitsToUnrealCentimeters)
    {
        return;
    }
    Parent.Radius *= 0.75f;
    const float FragmentCount = RandomRange(1.5f, 3.5f);
    for (int32 Index = 0; Particles.Num() < MaximumRuntimeParticles && Index < FragmentCount; ++Index)
    {
        FRedFactionWeaponParticle Child;
        Child.Velocity = RandomUnitVectorInCone(RandomStream, ResultNormal, 0.5f) *
            (Parent.Bounciness * IncomingNormalSpeed);
        Child.LifeSeconds = RandomRange(0.9f, 1.2f) * Parent.LifeSeconds;
        Child.Position = Parent.Position;
        Child.RoomIndex = Parent.RoomIndex;
        Child.AgeSeconds = Parent.AgeSeconds;
        Child.Radius = Parent.Radius * 0.75f;
        Child.GrowthRate = Parent.GrowthRate;
        Child.Acceleration = Parent.Acceleration;
        Child.GravityScale = Parent.GravityScale;
        Child.StartColor = Parent.StartColor;
        Child.DestinationColor = Parent.DestinationColor;
        Child.CurrentColor = Parent.CurrentColor;
        Child.SectionIndex = Parent.SectionIndex;
        Child.BitmapFrameCount = Parent.BitmapFrameCount;
        Child.BitmapAspectRatio = Parent.BitmapAspectRatio;
        Child.Bounciness = Parent.Bounciness;
        Child.Stickiness = Parent.Stickiness;
        Child.Swirliness = Parent.Swirliness;
        Child.bColorChange = Parent.bColorChange;
        Child.bGravity = Parent.bGravity;
        Child.bAccelerate = Parent.bAccelerate;
        Child.bCollide = Parent.bCollide;
        Child.bLiquidEligible = Parent.bLiquidEligible;
        Child.bCollideAndDie = Parent.bCollideAndDie;
        Child.bExplodeOnCollision = Parent.bExplodeOnCollision;
        Child.bLoopBitmap = Parent.bLoopBitmap;
        Child.bVelocityStretch = Parent.bVelocityStretch;
        Child.bWind = Parent.bWind;
        // 4CC290 does not write rotation, secondary flags (hold-last), or
        // VBM completion fraction. RF leaves reused pool-slot residue there.
        // This actor has no native free-slot pool: use initialized defaults
        // for those omitted fields, without extra orientation RNG draws.
        // Actor ownership/material caches remain shared with the parent;
        // this actor's 2048 cap is still an adapter for RF's separate pools.
        Particles.Add(MoveTemp(Child));
    }
}

void ARedFactionWeaponParticleFxActor::UpdateParticles(const float DeltaSeconds)
{
    struct FPendingLiquidSplash
    {
        FVector Position;
        float Radius;
        int32 RoomIndex;
    };
    TArray<FPendingLiquidSplash> PendingSplashes;
    ARedFactionImportedLevelActor* ImportedLevel = LevelActor.Get();
    const bool bGeometryOwnerCurrent = IsValid(ImportedLevel) &&
        ImportedLevel->GetImportedLevelGeneration() == WindLevelGeneration;
    for (int32 ParticleIndex = 0; ParticleIndex < Particles.Num();)
    {
        // 4CB200 saves this node's next pointer before processing. Children
        // append at the tail: an existing tail skips its newborns, while an
        // earlier parent can expose its children to later nodes this pass.
        const bool bHadNext = ParticleIndex + 1 < Particles.Num();
        // Appending children can reallocate Particles. Keep the current node
        // local until its response, forces and color are fully committed.
        FRedFactionWeaponParticle Particle = Particles[ParticleIndex];
        Particle.AgeSeconds += DeltaSeconds;
        Particle.Radius += Particle.GrowthRate * DeltaSeconds;
        if (Particle.AgeSeconds >= Particle.LifeSeconds || Particle.Radius <= 0.0f)
        {
            // Preserve the remaining list order and its saved-next identity.
            Particles.RemoveAt(ParticleIndex, EAllowShrinking::No);
            if (!bHadNext)
            {
                break;
            }
            continue;
        }

        const FVector PreviousPosition = Particle.Position;
        const FVector NewPosition = PreviousPosition + Particle.Velocity * DeltaSeconds;
        bool bHandledMotion = false;
        bool bResolvedContact = false;
        if (Particle.bCollide)
        {
            FRedFactionRuntimeGeometryHit Hit;
            const bool bAvailable = bGeometryOwnerCurrent &&
                ImportedLevel->ImportedLevel.Rooms.IsValidIndex(Particle.RoomIndex) &&
                ImportedLevel->TraceImportedParticleGeometry(
                    Particle.RoomIndex, PreviousPosition, NewPosition, Particle.bLiquidEligible, Hit);
            if (!bAvailable)
            {
                // An unavailable native room query is not a generic collision
                // miss. RF clears collision and freezes this movement call.
                Particle.bCollide = false;
                bHandledMotion = true;
            }
            else if (Hit.bHit)
            {
                bHandledMotion = true;
                if (Hit.bLiquid)
                {
                    // Consume eligibility before presentation or the tangent
                    // retrace. Failed splash allocation cannot rearm it.
                    Particle.bLiquidEligible = false;
                    Particle.Position = PreviousPosition + (NewPosition - PreviousPosition) * Hit.Fraction;
                    PendingSplashes.Add({Particle.Position, Particle.Radius, Particle.RoomIndex});
                }
                if (!Particle.bCollideAndDie || Particle.bExplodeOnCollision)
                {
                    bResolvedContact = true;
                    const FVector InitialNormal = Hit.Normal;
                    const float IncomingNormalSpeed = -FVector::DotProduct(Particle.Velocity, InitialNormal);
                    const FVector Tangent = Particle.Velocity + InitialNormal * IncomingNormalSpeed;
                    const FVector TangentEnd = Particle.Position + Tangent * DeltaSeconds;
                    FVector ResultNormal = InitialNormal;
                    FRedFactionRuntimeGeometryHit TangentHit;
                    const bool bTangentAvailable = ImportedLevel->TraceImportedParticleGeometry(
                        Particle.RoomIndex, Particle.Position, TangentEnd, Particle.bLiquidEligible, TangentHit);
                    if (!bTangentAvailable)
                    {
                        Particle.bCollide = false;
                    }
                    else if (TangentHit.bHit)
                    {
                        ResultNormal = TangentHit.Normal;
                    }
                    else
                    {
                        Particle.Position = TangentEnd;
                    }
                    Particle.Velocity = ResolveRetailParticleCollisionVelocity(
                        Particle.Velocity, InitialNormal, ResultNormal,
                        Particle.Bounciness, Particle.Stickiness, DeltaSeconds);
                    if (Particle.bExplodeOnCollision)
                    {
                        SpawnCollisionFragments(Particle, IncomingNormalSpeed, ResultNormal);
                    }
                }
                if (Particle.bCollideAndDie)
                {
                    // 4CBC70 marks expiry; the next age gate retires it.
                    // Children have already copied the pre-expiry age.
                    Particle.AgeSeconds = Particle.LifeSeconds;
                }
            }
        }
        if (!bHandledMotion)
        {
            Particle.Position = NewPosition;
        }

        AdvanceRetailParticleVelocity(Particle, DeltaSeconds, RandomStream);
        if (Particle.bWind)
        {
            if (const ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
                IsValid(ImportedLevelActor) &&
                ImportedLevelActor->IsRuntimePushRegionStateReady() &&
                ImportedLevelActor->GetImportedLevelGeneration() == WindLevelGeneration)
            {
                const FTransform LevelTransform = ImportedLevelActor->GetActorTransform();
                const FVector LocalPoint = LevelTransform.InverseTransformPosition(Particle.Position);
                if (const FRedFactionLevelPushRegion* Region = FindRedFactionPushRegionAtPoint(
                        ImportedLevelActor->ImportedLevel.PushRegions, LocalPoint))
                {
                    ApplyRetailParticleWind(*Region, LocalPoint, LevelTransform,
                        bResolvedContact, DeltaSeconds, RandomStream, Particle.Velocity);
                }
            }
        }
        if (Particle.bColorChange)
        {
            Particle.CurrentColor = FMath::Lerp(Particle.StartColor, Particle.DestinationColor,
                ResolveRetailParticleColorAlpha(Particle.AgeSeconds, Particle.LifeSeconds));
        }
        Particles[ParticleIndex] = MoveTemp(Particle);
        if (!bHadNext)
        {
            break;
        }
        ++ParticleIndex;
    }
    // Spawn after the list pass so nested VClips cannot invalidate this
    // actor's saved-next iteration or reenter its particle array.
    for (const FPendingLiquidSplash& Splash : PendingSplashes)
    {
        const FString Vclip = Splash.Radius >= 0.8f * RetailUnitsToUnrealCentimeters
            ? TEXT("water_splash_medium") : TEXT("water_splash_small");
        FString SplashError;
        // SpawnImpact accepts centimeters and converts to RF size internally:
        // the native argument is current radius / 100, with null direction,
        // no source entity, and the already transitioned current room.
        SpawnImpact(this, GetOwner(), GetInstigator(), ImportedLevel, Splash.Position,
            {Vclip}, {Splash.Radius}, FVector::ZeroVector, FVector::ZeroVector,
            SplashError, true, nullptr, Splash.RoomIndex);
    }
}

void ARedFactionWeaponParticleFxActor::RequestGlowLight()
{
    URedFactionCombatLightSubsystem* Lights = URedFactionCombatLightSubsystem::Find(this);
    if (!Lights || Particles.IsEmpty()) return;
    // Rockets bring their own light.
    if (const AActor* Source = bTrailEffect ? SourceActor.Get() : nullptr)
        if (const UPointLightComponent* Own = Source->FindComponentByClass<UPointLightComponent>(); Own && Own->IsVisible()) return;

    FLinearColor Color = FLinearColor::Black;
    FVector Center = FVector::ZeroVector;
    float Energy = 0.0f;
    for (const FRedFactionWeaponParticle& Particle : Particles)
    {
        if (!RenderSections.IsValidIndex(Particle.SectionIndex) || !RenderSections[Particle.SectionIndex].bAdditive) continue;
        FLinearColor Glow = Lights->GetGlow(RenderSections[Particle.SectionIndex].TextureName) * Particle.CurrentColor;
        const float Area = FMath::Square(FMath::Clamp(Particle.Radius, 0.0f, 600.0f) / 100.0f) * FMath::Clamp(Particle.CurrentColor.A, 0.0f, 1.0f);
        const float Strength = Area * FMath::Max3(Glow.R, Glow.G, Glow.B);
        if (!(Strength > 0.0f) || !FMath::IsFinite(Strength)) continue;
        Color += Glow * Area;
        Center += Particle.Position * Strength;
        Energy += Strength;
    }
    if (Energy < 0.004f) return;
    FRedFactionCombatLightRequest Light;
    Light.Location = Center / Energy;
    // Keep an explosion on the floor from lighting the floor from inside.
    if (!bTrailEffect && !bManualBurnPresentation) Light.Location += EffectUp * FMath::Min(40.0f, 60.0f * FMath::Sqrt(Energy));
    Light.Color = Color / FMath::Max3(Color.R, Color.G, Color.B);
    const float Size = FMath::Sqrt(Energy);
    Light.RadiusCentimeters = FMath::Clamp(900.0f * FMath::Sqrt(Size), 60.0f, 1200.0f);
    Light.Intensity = FMath::Min(9.0f * Size, 9.0f);
    Light.Fog = 0.15f;
    Lights->Request(Light);
}

void ARedFactionWeaponParticleFxActor::RebuildParticleMesh()
{
    if (!ParticleMeshComponent || RenderSections.Num() == 0)
    {
        return;
    }

    RequestGlowLight();

    for (FRedFactionMeshSection& Section : RenderSections)
    {
        Section.Positions.Reset();
        Section.Indices.Reset();
        Section.Normals.Reset();
        Section.UV0.Reset();
        Section.VertexColors.Reset();
        Section.TriangleFlags.Reset();
        Section.DoubleSidedTriangleCount = 0;
    }

    FVector CameraLocation = GetActorLocation() - EffectForward * 1000.0f;
    FVector CameraRight = EffectRight;
    FVector CameraUp = EffectUp;
    if (UWorld* World = GetWorld())
    {
        if (APlayerController* PlayerController = World->GetFirstPlayerController())
        {
            if (APlayerCameraManager* CameraManager = PlayerController->PlayerCameraManager)
            {
                CameraLocation = CameraManager->GetCameraLocation();
                const FQuat CameraRotation = CameraManager->GetCameraRotation().Quaternion();
                CameraRight = CameraRotation.GetRightVector();
                CameraUp = CameraRotation.GetUpVector();
            }
        }
    }

    const bool bPullToEye =
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) == ERedFactionGraphicsPipeline::Unreal;
    const FVector ActorOrigin = GetActorLocation();
    for (const FRedFactionWeaponParticle& Particle : Particles)
    {
        const int32 BitmapFrameIndex = ResolveRetailParticleBitmapFrameIndex(
            Particle.AgeSeconds,
            Particle.LifeSeconds,
            Particle.BitmapFrameCount,
            Particle.bLoopBitmap,
            Particle.bHoldLastBitmapFrame,
            Particle.AgePercentToFinishVbm);
        const int32 RenderSectionIndex = Particle.SectionIndex + BitmapFrameIndex;
        if (!RenderSections.IsValidIndex(RenderSectionIndex))
        {
            continue;
        }
        FRedFactionMeshSection& Section = RenderSections[RenderSectionIndex];

        FVector BillboardNormal = (CameraLocation - Particle.Position).GetSafeNormal();
        if (BillboardNormal.IsNearlyZero())
        {
            BillboardNormal = -EffectForward;
        }
        FVector RightAxis = CameraRight;
        FVector UpAxis = CameraUp;
        float HalfWidth;
        float HalfHeight;
        ResolveRetailParticleBillboardHalfExtents(
            Particle.Radius, Particle.BitmapAspectRatio, Particle.bVelocityStretch,
            HalfWidth, HalfHeight);
        if (Particle.bVelocityStretch && !Particle.Velocity.IsNearlyZero())
        {
            const FVector ProjectedVelocity = FVector::VectorPlaneProject(
                Particle.Velocity,
                BillboardNormal);
            if (!ProjectedVelocity.IsNearlyZero())
            {
                UpAxis = ProjectedVelocity.GetSafeNormal();
                RightAxis = FVector::CrossProduct(UpAxis, BillboardNormal).GetSafeNormal();
                const float Stretch = 1.0f + FMath::Clamp(Particle.Velocity.Size() / 800.0f, 0.0f, 3.0f);
                HalfHeight *= Stretch;
                HalfWidth /= FMath::Sqrt(Stretch);
            }
        }
        if (!FMath::IsNearlyZero(Particle.RotationRadians))
        {
            const float CosAngle = FMath::Cos(Particle.RotationRadians);
            const float SinAngle = FMath::Sin(Particle.RotationRadians);
            const FVector RotatedRight = RightAxis * CosAngle + UpAxis * SinAngle;
            const FVector RotatedUp = UpAxis * CosAngle - RightAxis * SinAngle;
            RightAxis = RotatedRight;
            UpAxis = RotatedUp;
        }

        FVector Center = Particle.Position;
        if (bPullToEye)
        {
            const double Scale = FRedFactionGlowQuads::PullToEye(Center, CameraLocation, FMath::Max(HalfWidth, HalfHeight));
            RightAxis *= Scale;
            UpAxis *= Scale;
        }
        const FVector LocalCenter = Center - ActorOrigin;
        const FVector RightExtent = RightAxis * HalfWidth;
        const FVector UpExtent = UpAxis * HalfHeight;
        const int32 BaseVertex = Section.Positions.Num();
        Section.Positions.Append({
            LocalCenter - RightExtent - UpExtent,
            LocalCenter + RightExtent - UpExtent,
            LocalCenter + RightExtent + UpExtent,
            LocalCenter - RightExtent + UpExtent,
        });
        Section.Indices.Append({
            BaseVertex + 0, BaseVertex + 2, BaseVertex + 1,
            BaseVertex + 0, BaseVertex + 3, BaseVertex + 2,
        });
        Section.Normals.Append({BillboardNormal, BillboardNormal, BillboardNormal, BillboardNormal});
        Section.UV0.Append({
            FVector2D(0.0, 1.0),
            FVector2D(1.0, 1.0),
            FVector2D(1.0, 0.0),
            FVector2D(0.0, 0.0),
        });

        Section.VertexColors.Append({Particle.CurrentColor, Particle.CurrentColor,
            Particle.CurrentColor, Particle.CurrentColor});
        Section.TriangleFlags.Append({RetailDoubleSidedTriangleFlag, RetailDoubleSidedTriangleFlag});
        Section.DoubleSidedTriangleCount += 2;
    }

    TArray<int32> SectionIndices;
    SectionIndices.Reserve(RenderSections.Num());
    for (int32 SectionIndex = 0; SectionIndex < RenderSections.Num(); ++SectionIndex)
    {
        SectionIndices.Add(SectionIndex);
    }
    FString MeshError;
    if (!URedFactionImportLibrary::UpdateProceduralMeshSections(
            this,
            ParticleMeshComponent,
            RenderSections,
            SectionIndices,
            false,
            MeshError))
    {
        UE_LOG(
            LogRedFactionWeaponParticles,
            Verbose,
            TEXT("Weapon particle mesh update failed: %s"),
            *MeshError);
    }
}

void ARedFactionWeaponParticleFxActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    const auto RefreshMaterials = [this, GraphicsPipeline](
        UProceduralMeshComponent* MeshComponent,
        const TArray<FRedFactionMeshSection>& Sections,
        const TCHAR* VisualName)
    {
        if (!MeshComponent ||
            MeshComponent->GetNumSections() <= 0 ||
            Sections.IsEmpty())
        {
            return;
        }

        FString RefreshError;
        if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
                this,
                MeshComponent,
                Sections,
                RefreshError,
                GraphicsPipeline))
        {
            UE_LOG(
                LogRedFactionWeaponParticles,
                Warning,
                TEXT("Unable to refresh active %s graphics-pipeline materials: %s"),
                VisualName,
                *RefreshError);
        }
    };

    RefreshMaterials(
        ParticleMeshComponent,
        RenderSections,
        TEXT("weapon particle"));
    RefreshMaterials(
        DirectVfxMeshComponent,
        DirectVfxVisualSections,
        TEXT("direct impact VFX"));
}

void ARedFactionWeaponParticleFxActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    // Retain the currently generated billboards and decoded VFX frame. An
    // Experience transition changes only their materials and shadow profile;
    // it must not advance emitters, particle motion, or the paused lifetime.
    RefreshGraphicsPipelineVisual(NewPipeline);
}

bool ARedFactionWeaponParticleFxActor::HasPendingEmission() const
{
    if (!DirectVfxFileName.IsEmpty() &&
        EffectAgeSeconds < DirectVfxDurationSeconds)
    {
        return true;
    }
    for (const FRedFactionWeaponParticleEmitterState& State : EmitterStates)
    {
        if ((State.bCanEmit || State.Definition.bAlternateStates) && State.bProcessPerFrame &&
            EffectAgeSeconds < State.ProcessUntilAgeSeconds &&
            (!State.bFollowSourceActor || SourceActor.IsValid()))
        {
            return true;
        }
    }
    return false;
}

float ARedFactionWeaponParticleFxActor::RandomRange(const float Minimum, const float Maximum)
{
    // RF 0x5677D0 always draws once, even for equal endpoints, and preserves
    // their authored order. FRandomStream remains this backend's RNG adapter.
    return RandomStream.FRandRange(Minimum, Maximum);
}
