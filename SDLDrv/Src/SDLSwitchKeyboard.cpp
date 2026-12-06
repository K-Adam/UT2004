// Apart from SDLViewport.cpp, as libnx's names clash with the engine's.
#include <switch.h>

bool SwitchKeyboard( const char* Text, bool Masked, char* Out, size_t OutSize )
{
	SwkbdConfig Kbd;
	if( R_FAILED( swkbdCreate( &Kbd, 0 ) ) )
		return false;
	swkbdConfigMakePresetDefault( &Kbd );
	swkbdConfigSetInitialText( &Kbd, Text );
	swkbdConfigSetPasswordFlag( &Kbd, Masked );
	bool Ok = R_SUCCEEDED( swkbdShow( &Kbd, Out, OutSize ) );
	swkbdClose( &Kbd );
	return Ok;
}
