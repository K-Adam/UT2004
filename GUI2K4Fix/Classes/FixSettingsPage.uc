class FixSettingsPage extends UT2K4SettingsPage;

function InitComponent(GUIController MyController, GUIComponent MyOwner)
{
	Super.InitComponent(MyController, MyOwner);

	// Only the Android launcher and the web page answer, they are what set the game's files up.
	if (PlayerOwner().ConsoleCommand("GAMEFILES") != "")
		c_Tabs.AddTab("", "GUI2K4Fix.FixFilesSettings");
}

defaultproperties
{
	PanelClass(0)="GUI2K4Fix.FixDetailSettings"
	PanelClass(4)="GUI2K4Fix.FixInputSettings"
}
