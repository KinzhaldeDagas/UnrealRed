#pragma once

#include "CoreMinimal.h"

// What the game shares with dk2player's --game-link: the head's live direction
// and, for every stereo picture, the direction it was drawn for. The player
// turns each picture to where the head is when the headset lights up, 75 times
// a second, whatever the game does in between. A picture without a stamp is a
// menu and is shown as a flat screen.
class FRedFactionVRLink
{
public:
    struct FPose
    {
        double Time = 0.0;                      // CACurrentMediaTime
        FQuat4f Head = FQuat4f::Identity;       // right, up, back
        FVector3f Turning = FVector3f::ZeroVector; // radians a second, in the head's axes
    };

    FRedFactionVRLink();
    ~FRedFactionVRLink();

    // Loads the headset's tracking from the player's folder and shares it.
    // bPretend turns the head by itself, for trying VR without the headset.
    bool Open(const FString& BridgeLibrary, const FString& File, bool bPretend, FString& OutError);
    void Close();
    bool IsOpen() const { return Shared != nullptr; }

    // The size of the window's picture without its title bar, in points.
    void SetContentSize(FVector2f Size);
    // Where the head will be AheadSeconds from now.
    FPose Sample(double AheadSeconds) const;
    // Names the next stereo picture; its stamp goes into the picture itself.
    uint16 AddPicture(const FQuat4f& Head, float TanHalfWidth, float TanHalfHeight);
    // Whether the player asked to make the present direction straight ahead.
    bool ConsumeRecenter();

    // The 32 cells of a stamp, white for one, first cell in the highest bit.
    static uint32 StampBits(uint16 Stamp);
    static FQuat4f Predict(const FPose& Pose, double Time);
    static double Now();

private:
    class FPublisher;
    struct FShared;
    struct FBridge;
    FShared* Shared = nullptr;
    TUniquePtr<FBridge> Bridge;
    TUniquePtr<FPublisher> Publisher;
    FString Path;
    uint16 LastStamp = 0;
    uint32 SeenRecenters = 0;
};
