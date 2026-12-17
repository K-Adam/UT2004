/*=============================================================================
	ALAudioIOS.mm: The iOS audio session, which OpenAL leaves to the app.
=============================================================================*/

#import <AVFoundation/AVFoundation.h>

// The default session can't record, so voice chat would capture silence. It switches when the microphone first opens
// and stays, as a recording session ignores the ringer switch until then. The speaker stays the output, not the earpiece.
void IOSAllowRecording()
{
	static bool Done;
	if( Done )
		return;
	AVAudioSession* Session = [AVAudioSession sharedInstance];
	Done = [Session setCategory:AVAudioSessionCategoryPlayAndRecord
		withOptions:AVAudioSessionCategoryOptionDefaultToSpeaker | AVAudioSessionCategoryOptionAllowBluetoothA2DP
		error:nil];
	[Session setActive:YES error:nil];
}
