#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionRoomVisibilitySubsystem.generated.h"
class ISceneViewExtension;
class FSceneViewFamily;
class ARedFactionImportedLevelActor;
struct FRedFactionRoomRendererState;
UCLASS()
class UNREALRED_API URedFactionRoomVisibilitySubsystem : public UWorldSubsystem
{
    GENERATED_BODY()
  public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    void RenderViewFamily(FSceneViewFamily &Family);
    bool Read352(const ARedFactionImportedLevelActor *Level, int32 Room, uint8 &Out) const;

    // Another camera, such as a security monitor's, is about to take a picture.
    void DrawAllLampsFor(float Seconds);

  private:
    double DrawAllLampsUntil = -1.0;
    TSharedPtr<ISceneViewExtension, ESPMode::ThreadSafe> Extension;
    TMap<TWeakObjectPtr<ARedFactionImportedLevelActor>, TSharedPtr<FRedFactionRoomRendererState>> States;
};
