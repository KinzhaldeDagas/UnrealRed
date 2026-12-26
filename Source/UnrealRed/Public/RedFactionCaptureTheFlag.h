#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "GameFramework/Info.h"
#include "RedFactionImportTypes.h"
#include "RedFactionCaptureTheFlag.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogRedFactionCTF, Log, All);

class ARedFactionBrowserCharacter;
class ANavLinkProxy;
class ARedFactionImportedLevelActor;
class ARedFactionMultiplayerGameState;
class ARedFactionMultiplayerPlayerState;
class UPointLightComponent;
class UProceduralMeshComponent;
class USceneComponent;
enum class ERedFactionGraphicsPipeline : uint8;

// An item whose model is an endless VFX animation: flags and team banners.
UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionVfxItemActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionVfxItemActor();
    virtual void Tick(float DeltaSeconds) override;

    bool ShowModel(const FString& LogicalFileName, FString& OutError);
    void ApplyNonWorldLighting(const ARedFactionImportedLevelActor* OriginalLighting);
    UProceduralMeshComponent* GetMesh() const { return Mesh; }
    int32 GetFrame() const { return Frame; }

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);

private:
    bool ShowFrame(int32 NewFrame, FString& OutError);

    UPROPERTY() TObjectPtr<USceneComponent> Root;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Mesh;
    TArray<FRedFactionMeshSection> Sections;
    TWeakObjectPtr<const ARedFactionImportedLevelActor> Lighting;
    FString ModelFileName;
    int32 Frame = INDEX_NONE;
    int32 FrameCount = 0;
    float FramesPerSecond = 0.0f;
    float AgeSeconds = 0.0f;
    FDelegateHandle GraphicsPipelineHandle;
};

UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionFlagActor : public ARedFactionVfxItemActor
{
    GENERATED_BODY()

public:
    ARedFactionFlagActor();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    void Place(int32 InTeam, const FTransform& InHome);
    int32 GetTeam() const { return Team; }
    bool IsHome() const { return bHome; }
    ARedFactionBrowserCharacter* GetCarrier() const { return Carrier; }
    const FTransform& GetHome() const { return Home; }

    void PickUp(ARedFactionBrowserCharacter* NewCarrier);
    void Drop();
    void ReturnHome();
    // Follows the back of the carrier.
    void UpdatePose();

protected:
    virtual void BeginPlay() override;
    virtual void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline) override;

private:
    void PlaceGlow();
    void ShowGlow(bool bShow);
    // One on each side of the cloth.
    UPROPERTY() TObjectPtr<UPointLightComponent> Glow[2];
    UFUNCTION() void OnRep_Team();
    UPROPERTY(ReplicatedUsing=OnRep_Team) int32 Team = INDEX_NONE;
    UPROPERTY(Replicated) FTransform Home;
    UPROPERTY(Replicated) FTransform Dropped;
    UPROPERTY(Replicated) TObjectPtr<ARedFactionBrowserCharacter> Carrier;
    UPROPERTY(Replicated) bool bHome = true;
};

// The rules of a capture the flag round (RF.exe 0x4962C0-0x497980). It exists
// on the server; clients see the flags and the scores of the game state.
UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionCaptureTheFlagMatch : public AInfo
{
    GENERATED_BODY()

public:
    ARedFactionCaptureTheFlagMatch();
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    static constexpr double ReturnSeconds = 25.0;
    static constexpr double TouchPauseSeconds = 0.5;

    // Both teams need a flag and a base.
    static bool IsSupportedLevel(const ARedFactionImportedLevelActor* Level, FString& OutError);
    static bool HasFlags(const FRedFactionLevelGeometry& Level);
    static ARedFactionCaptureTheFlagMatch* Find(const UWorld* World);

    bool Begin(ARedFactionImportedLevelActor* InLevel, FString& OutError);
    void Update();

    ARedFactionFlagActor* GetFlag(const int32 Team) const { return Team == 0 || Team == 1 ? Flags[Team].Get() : nullptr; }
    const FVector& GetBase(const int32 Team) const { return Bases[Team == 1 ? 1 : 0]; }
    bool HasContributed(const ARedFactionMultiplayerPlayerState* Player) const;
    // Leads a bot's route onto the jump pads it uses.
    void RefineRoute(TArray<FVector>& Points) const;
    // Keeps bots away from a drop that leads nowhere.
    void CloseRoute(const FVector& Place);
    // Movement input of a bot in the air on its way to a place at Offset.
    static FVector GetAirSteering(const FVector& Offset, const FVector& Velocity, double Speed);

private:
    friend class FRedFactionCaptureTheFlagRulesTest;

    ARedFactionMultiplayerGameState* GetState() const;
    ARedFactionMultiplayerPlayerState* GetPlayer(const ARedFactionBrowserCharacter* Body) const;
    bool Touches(const ARedFactionBrowserCharacter& Body, const FVector& Place) const;
    void TouchFlag(ARedFactionBrowserCharacter& Body, ARedFactionMultiplayerPlayerState& Player, int32 FlagTeam);
    void TouchBase(ARedFactionBrowserCharacter& Body, ARedFactionMultiplayerPlayerState& Player);
    void ReturnFlag(int32 Team, bool bSound);
    void ReportFlagState(int32 Team);
    void PrepareBotRoutes();
    void DirectBots();
    void SendBot(ARedFactionBrowserCharacter& Bot, const FVector& Destination, bool bIgnoresCombat);

    UFUNCTION(NetMulticast, Unreliable)
    void PlaySound(int32 EventIndex, FVector_NetQuantize Location, bool bEverywhere);

    UPROPERTY() TObjectPtr<ARedFactionImportedLevelActor> Level;
    UPROPERTY() TArray<TObjectPtr<ARedFactionFlagActor>> Flags;
    FVector Bases[2];
    double ReturnTimes[2] = {-1.0, -1.0};
    double NextTouchTime = 0.0;
    double NextBotTime = 0.0;
    UPROPERTY() TObjectPtr<ANavLinkProxy> PadRoutes;
    TArray<FNavigationLink> PadLinks;
    // The same flights as places on the ground.
    TArray<TPair<FVector, FVector>> PadFlights;
    TArray<FVector> ClosedRoutes;
    UPROPERTY() TArray<TObjectPtr<AActor>> ClosedMarks;
    int32 NextPad = 0;
    bool bDropsReady = false;
    bool bRoutesReady = false;
    // Who earns an assist at the next capture.
    TSet<TWeakObjectPtr<ARedFactionMultiplayerPlayerState>> Contributors;
};
