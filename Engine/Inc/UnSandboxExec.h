/*=============================================================================
	UnSandboxExec.h: Console commands of a server's script and of the calls a server makes.
=============================================================================*/

// Whether a console command from Caller runs under the rules below: script of a server is on the stack, or the console
// builds it from text such script put there.
ENGINE_API UBOOL GSandboxedCommand( UObject* Caller );

// Runs the command as Target would, asks the player first, or refuses it as an unknown command. Returns what Exec returns.
ENGINE_API UBOOL GSandboxExec( const TCHAR* Cmd, FOutputDevice& Ar, FExec* Target, UClient* Client );

// Opens a web page, after asking the player when a server's script wants it.
ENGINE_API void GOpenWebPage( UViewport* Viewport, const TCHAR* URL );

// Asks the player once whether the current server's script may do what Text says, Key naming it. Returns 1 when allowed,
// 0 when refused, -1 while the answer is not in yet. Remember keeps a yes for the server's host.
ENGINE_API INT GSandboxConfirm( UClient* Client, const TCHAR* Text, const TCHAR* Key, UBOOL Remember );

// Whether the player refused to let a recording the server's script started grow past its limit.
UBOOL GSandboxDemoRefused( class UDemoRecDriver* Driver );

// The menus' font at about Height pixels, or Fallback where the menus' fonts are missing.
ENGINE_API UFont* GMenuFont( FLOAT Height, UFont* Fallback );

// Asks the player whether a command may run. Takes all input while it shows.
ENGINE_API UBOOL GSandboxPromptShowing();
ENGINE_API UBOOL GSandboxPromptInput( UViewport* Viewport, EInputKey Key, EInputAction State );
ENGINE_API UBOOL GSandboxPromptTap( UViewport* Viewport, FLOAT X, FLOAT Y );
ENGINE_API void GSandboxPromptDraw( UViewport* Viewport );
ENGINE_API void GSandboxPromptTick( UViewport* Viewport );
// The player left the server, its script may ask again.
ENGINE_API void GSandboxPromptReset();
