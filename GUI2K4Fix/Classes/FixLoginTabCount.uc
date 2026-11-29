// The server names the login menu and that menu names its tab, so the tab class cannot be replaced, and a class
// default delegate is rebound to each new tab. The open tab is hooked instead.
class FixLoginTabCount extends Interaction;

var UT2K4Tab_PlayerLoginControls Tab;

function Tick( float DeltaTime )
{
	local UT2K4PlayerLoginMenu Menu;

	Tab = None;
	Menu = UT2K4PlayerLoginMenu(GUIController(ViewportOwner.GUIController).FindMenuByClass(class'UT2K4PlayerLoginMenu'));
	if ( Menu != None && Menu.c_Main.ActiveTab != None )
		Tab = UT2K4Tab_PlayerLoginControls(Menu.c_Main.ActiveTab.MyPanel);
	if ( Tab != None )
		Tab.OnPreDraw = TeamCountPreDraw;
}

// The scoreboard lists at most 32 players of a team.
function bool TeamCountPreDraw( Canvas C )
{
	local GameReplicationInfo GRI;
	local bool bResult;

	if ( Tab == None )
		return false;
	bResult = Tab.InternalOnPreDraw(C);
	GRI = Tab.PlayerOwner().GameReplicationInfo;
	// The tab only rewrites the caption of a team it knows.
	if ( Tab.bTeamGame && GRI != None )
	{
		if ( GRI.Teams[0] != None )
			Tab.sb_Red.Caption = Tab.sb_Red.Caption@"("$Tab.li_Red.ItemCount$")";
		if ( GRI.Teams[1] != None )
			Tab.sb_Blue.Caption = Tab.sb_Blue.Caption@"("$Tab.li_Blue.ItemCount$")";
	}
	return bResult;
}

defaultproperties
{
	bActive=False
	bRequiresTick=True
}
