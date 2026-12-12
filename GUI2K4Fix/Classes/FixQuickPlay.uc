class FixQuickPlay extends UT2K4QuickPlay;

function PingingComplete()
{
	local int i;

	// The retail code builds the join URL from the row's IP
	for ( i = 0; i < Servers.Length; i++ )
		Servers[i].IP = class'FixServersList'.static.JoinHost(Servers[i]);
	Super.PingingComplete();
}
