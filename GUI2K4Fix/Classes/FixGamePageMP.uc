class FixGamePageMP extends UT2K4GamePageMP;

// A platform that can't start a server process says why, and the menus stay open instead of closing onto nothing.
function StartGame(string GameURL, bool bAlt)
{
	local string Refusal;

	if (bAlt)
	{
		if (mcServerRules != None)
			GameURL $= mcServerRules.Play();
		Refusal = PlayerOwner().ConsoleCommand("relaunch"@GameURL@"-server -log=server.log");
		if (Refusal != "")
		{
			Controller.ShowQuestionDialog(Refusal);
			return;
		}
	}
	else
		PlayerOwner().ClientTravel(GameURL $ "?Listen", TRAVEL_Absolute, False);

	Controller.CloseAll(false, True);
}

defaultproperties
{
	PanelClass(0)="GUI2K4Fix.FixGameType"
}
