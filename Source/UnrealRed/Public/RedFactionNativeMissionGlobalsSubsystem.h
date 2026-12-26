#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Engine/EngineBaseTypes.h"
#include "RedFactionNativeMissionGlobalsSubsystem.generated.h"

class ARedFactionImportedLevelActor;

struct FRedFactionNativeMissionImportLease;

UCLASS()
class UNREALRED_API URedFactionNativeMissionGlobalsSubsystem final : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    bool BeginNormalLevelImport(ARedFactionImportedLevelActor* Level, uint64 PublicationEpoch,
        FRedFactionNativeMissionImportLease& OutLease, FString& OutError);
    bool PublishNormalLevelImport(ARedFactionImportedLevelActor* Level,
        const FRedFactionNativeMissionImportLease& Lease, int64 Generation, FString& OutError);
    void RetireLevel(const ARedFactionImportedLevelActor* Level);
    bool TryReadNativeAlarm(const ARedFactionImportedLevelActor* Level, bool& OutActive) const;
    bool SetNativeUndercover(const ARedFactionImportedLevelActor* Level, bool bUndercover);
    bool TryReadNativeUndercover(const ARedFactionImportedLevelActor* Level, bool& OutUndercover) const;
    bool TryReadNativeAIDifficulty(const ARedFactionImportedLevelActor* Level, int32& OutDifficulty) const;
    bool TryReadNativeAIAcquisitionCadence(const ARedFactionImportedLevelActor* Level, int32& OutMilliseconds) const;
    //6663D0 is an independent PE-zero byte; it is not undercover6FC4xx.
    bool TryReadNativeAIIgnorePlayerByte(const ARedFactionImportedLevelActor* Level, uint8& OutByte) const;
    bool ApplyNativeAIDifficultyConsoleChoice(int32 Choice, FString& OutError);
    // Shared6FC428 float seconds, distinct from the native millisecond ring.
    // Queries are source/World/lease bound and never synchronize or load.
    bool TryReadNativeAISeconds(const ARedFactionImportedLevelActor* Level, float& OutSeconds) const;
    bool TryReadNativeFacingPhysicalPhase(const UWorld* World, uint64& OutAttempt, bool& OutActive) const;
    bool TryReadNativeAISecondsTruncated(const ARedFactionImportedLevelActor* Level, int32& OutSeconds) const;
    bool IsNativeMissionImportLeaseCurrent(const ARedFactionImportedLevelActor* Level,
        const FRedFactionNativeMissionImportLease& Lease) const;
    bool TryReadImportedAIConstructorSecondsTruncated(const ARedFactionImportedLevelActor* Level,
        const FRedFactionNativeMissionImportLease& Lease, int32& OutSeconds, FString& OutError) const;
    bool EnableNativeAlarm(ARedFactionImportedLevelActor* Level, FString& OutError);
    bool DisableNativeAlarm(ARedFactionImportedLevelActor* Level, FString& OutError);
    bool TickNativeAlarm(ARedFactionImportedLevelActor* Level, FString& OutError);
    // Goals that Goal_Create marks as shared keep their count between the
    // levels of a mission. A level chosen by the player starts without them.
    TMap<FString, int32> SharedMissionGoals;
private:
    void HandleWorldPreActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
    FDelegateHandle WorldPreActorTickHandle;
    void HandleWorldPostActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
    FDelegateHandle WorldPostActorTickHandle;
    struct FState;
    TSharedPtr<FState> State;
};
