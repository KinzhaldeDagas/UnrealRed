#include "RedFactionPadRumble.h"

#if PLATFORM_MAC
#include "HAL/PlatformTime.h"
THIRD_PARTY_INCLUDES_START
#import <CoreHaptics/CoreHaptics.h>
#import <GameController/GameController.h>
THIRD_PARTY_INCLUDES_END

namespace
{
    // One engine for the controller in use. Everything runs on the main queue,
    // where GameController reports its changes.
    CHHapticEngine* Engine = nil;
    GCController* EnginePad = nil;
    double RestUntil = 0.0;

    void ReleaseEngine()
    {
        [Engine stopWithCompletionHandler:nil];
        [Engine release];
        [EnginePad release];
        Engine = nil;
        EnginePad = nil;
    }

    bool PrepareEngine()
    {
        GCController* Pad = [GCController current];
        if (Pad && Pad == EnginePad && Engine) return true;
        ReleaseEngine();
        if (!Pad || !Pad.haptics) return false;
        CHHapticEngine* Created = [Pad.haptics createEngineWithLocality:GCHapticsLocalityDefault];
        NSError* Error = nil;
        if (!Created || ![Created startAndReturnError:&Error]) return false;
        Engine = [Created retain];
        EnginePad = [Pad retain];
        // The system stops the engine when the controller sleeps or the game
        // goes to the background; the next shake starts a new one.
        Engine.stoppedHandler = ^(CHHapticEngineStoppedReason)
        {
            dispatch_async(dispatch_get_main_queue(), ^{ ReleaseEngine(); });
        };
        return true;
    }

    void Shake(const float Strength, const float Seconds)
    {
        @autoreleasepool
        {
            if (!PrepareEngine()) return;
            NSError* Error = nil;
            CHHapticEventParameter* Intensity = [[[CHHapticEventParameter alloc]
                initWithParameterID:CHHapticEventParameterIDHapticIntensity value:Strength] autorelease];
            CHHapticEventParameter* Sharpness = [[[CHHapticEventParameter alloc]
                initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0.4f] autorelease];
            CHHapticEvent* Event = [[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
                parameters:@[Intensity, Sharpness] relativeTime:0 duration:Seconds] autorelease];
            CHHapticPattern* Pattern = [[[CHHapticPattern alloc] initWithEvents:@[Event] parameters:@[] error:&Error] autorelease];
            id<CHHapticPatternPlayer> Player = Pattern ? [Engine createPlayerWithPattern:Pattern error:&Error] : nil;
            if (![Player startAtTime:0 error:&Error]) ReleaseEngine();
        }
    }
}

void RedFactionPadRumble::Play(const float Strength, const float Seconds)
{
    const double Now = FPlatformTime::Seconds();
    // A machine gun would otherwise queue a shake for every bullet.
    if (Strength <= 0.0f || Seconds <= 0.0f || Now < RestUntil) return;
    RestUntil = Now + 0.05;
    const float Limited = FMath::Min(Strength, 1.0f), Length = FMath::Min(Seconds, 1.0f);
    dispatch_async(dispatch_get_main_queue(), ^{ Shake(Limited, Length); });
}

void RedFactionPadRumble::Stop()
{
    dispatch_async(dispatch_get_main_queue(), ^{ ReleaseEngine(); });
}
#else
void RedFactionPadRumble::Play(float, float) {}
void RedFactionPadRumble::Stop() {}
#endif
