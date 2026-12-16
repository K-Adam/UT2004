/*=============================================================================
	SDLHapticsIOS.mm: The device's own vibration on iOS, where SDL only rumbles gamepads.
=============================================================================*/

#import <CoreHaptics/CoreHaptics.h>
#include <atomic>

static CHHapticEngine* Engine;
static id<CHHapticPatternPlayer> Player;
static std::atomic<bool> Running;

void IOSVibrate( float Strength, int Milliseconds )
{
	if( !Engine )
	{
		if( !CHHapticEngine.capabilitiesForHardware.supportsHaptics )
			return;
		Engine = [[CHHapticEngine alloc] initAndReturnError:nil];
		if( !Engine )
			return;
		Engine.playsHapticsOnly = YES;
		// The system stops the engine in the background and after an audio interruption.
		Engine.stoppedHandler = ^( CHHapticEngineStoppedReason ) { Running = false; };
		Engine.resetHandler = ^{ Running = false; };
	}
	[Player stopAtTime:CHHapticTimeImmediate error:nil];
	Player = nil;
	if( Strength <= 0.f || Milliseconds <= 0 )
		return;
	if( !Running )
		Running = [Engine startAndReturnError:nil];
	CHHapticEventParameter* Intensity = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:Strength];
	CHHapticEvent* Event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[ Intensity ] relativeTime:0 duration:Milliseconds / 1000.0];
	CHHapticPattern* Pattern = [[CHHapticPattern alloc] initWithEvents:@[ Event ] parameters:@[] error:nil];
	Player = Pattern ? [Engine createPlayerWithPattern:Pattern error:nil] : nil;
	[Player startAtTime:CHHapticTimeImmediate error:nil];
}
