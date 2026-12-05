/*=============================================================================
	UnSandbox.h: Limits on script a server sent and on calls a server makes.
=============================================================================*/

// Above zero while script of a downloaded package, or a call the server made, is on the stack.
CORE_API extern INT GSandboxDepth;

struct FSandboxScope
{
	INT On;
	FSandboxScope( UBOOL InOn ) : On(InOn!=0) { GSandboxDepth += On; }
	~FSandboxScope() { GSandboxDepth -= On; }
};

// The host of the server the client joined last, empty before the first.
CORE_API extern FString GSandboxOrigin;

// Makes the server at Host the origin whose folder keeps the settings of the classes it sent. An empty host has none.
// Joined tells the player's own join from a redirect.
CORE_API void GSandboxEnter( const TCHAR* Host, UBOOL Joined );
// The current origin's copy of a config file.
CORE_API FString GSandboxIni( const TCHAR* Filename );
// Stops saving an origin's file that grew too large.
CORE_API void GSandboxIniWritten( const TCHAR* Path );

// What the player allowed the current origin's script, kept per host when the player joined it.
CORE_API UBOOL GSandboxRemembered( const TCHAR* Key );
CORE_API void GSandboxRemember( const TCHAR* Key );

// Stock data a server's script wrote: the game's settings, and strings and delegates that can become commands or calls.
// A setting is kept per ini section, the rest per object. Settings stay tainted until the player's own code writes them,
// the rest until the client leaves the server.
CORE_API extern INT GTaintCount;
CORE_API void GTaint( UObject* Object, UProperty* Property );
CORE_API void GTaintWriteSlow( UObject* Object, UProperty* Property );
CORE_API UBOOL GTainted( UObject* Object, UProperty* Property );
CORE_API void GTaintForget( UObject* Object );
// Marks a write by sandboxed code, a write by the player's own code clears a setting.
inline void GTaintWrite( UObject* Object, UProperty* Property )
{
	if( Object && Property && (GSandboxDepth || GTaintCount) )
		GTaintWriteSlow( Object, Property );
}

// A native the server's script called may write the variable it passed by reference.
CORE_API void GTaintRefSlow();
inline void GTaintRef()
{
	if( GSandboxDepth && GPropAddr )
		GTaintRefSlow();
}

CORE_API UPackage* GTopPackage( UObject* Object );

// Whether a package file lies in the download cache or among the packages script saved.
CORE_API UBOOL GDownloadedFile( const TCHAR* Filename );

// Script of a package that came from a server.
inline UBOOL GDownloaded( UObject* Object )
{
	UPackage* Package = Object ? GTopPackage( Object ) : NULL;
	return Package && Package->Downloaded;
}

// A token bucket: Max to spend at once, refilled at Rate per second.
struct CORE_API FBudget
{
	FLOAT Max, Rate, Left;
	DOUBLE Time;
	FBudget( FLOAT InMax, FLOAT InRate ) : Max(InMax), Rate(InRate), Left(InMax), Time(0) {}
	UBOOL Take( FLOAT Cost );
};
