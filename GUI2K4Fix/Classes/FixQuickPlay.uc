class FixQuickPlay extends UT2K4QuickPlay;

function ReceivedPingInfo( int ServerIndex, ServerQueryClient.EPingCause PingCause, GameInfo.ServerResponseLine ServerInfo )
{
	if ( !class'FixServersList'.static.TakeDomain(Servers, ServerIndex, ServerInfo) )
		Super.ReceivedPingInfo(ServerIndex, PingCause, ServerInfo);
}

function PingingComplete()
{
	local int i;

	// The retail code builds the join URL from the row's IP
	for ( i = 0; i < Servers.Length; i++ )
		Servers[i].IP = class'FixServersList'.static.JoinHost(Servers[i]);
	Super.PingingComplete();
}
