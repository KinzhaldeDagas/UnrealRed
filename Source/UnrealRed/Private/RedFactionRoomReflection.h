#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionRoomReflection.generated.h"

class USceneCaptureComponent2D;

/** Keeps the picture of the room that metal reflects in the Unreal look up to date. */
UCLASS()
class URedFactionRoomReflectionSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    // Taken again after a few steps, or now and then for doors and switched lamps.
    static constexpr double StepCentimeters = 150.0;
    static constexpr double ShortestSeconds = 0.5;
    static constexpr double LongestSeconds = 3.0;

    // One direction at a time: all six at once held the picture up for 60 ms and more.
    static constexpr int32 FramesPerFace = 4;

    static bool IsDue(double SecondsSince, double DistanceCentimeters);
    // The way a side of a cube texture looks, and where up is in it.
    static FRotator GetFaceRotation(int32 Face);
    int32 NumCaptures() const { return Captures; }

    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    bool CreateCamera();

    TWeakObjectPtr<USceneCaptureComponent2D> Camera;
    int32 Face = INDEX_NONE;
    int32 Wait = 0;
    FVector LastPlace = FVector::ZeroVector;
    double LastSeconds = -1000.0;
    int32 Captures = 0;
};
