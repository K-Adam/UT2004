class FixFilesSettings extends Settings_Tabs;

var automated GUISectionBackground sb_Files;
var automated GUIButton b_Repair, b_Content, b_Import;
var() localized string RepairQuestion, ContentQuestion, ImportQuestion, WebContentCaption, WebContentHint, WebContentQuestion;
var string FilesCommand;

function InitComponent(GUIController MyController, GUIComponent MyOwner)
{
	Super.InitComponent(MyController, MyOwner);

	// The page brings the system files along on every load, so only Android has something to unpack again.
	if (PlayerOwner().ConsoleCommand("GAMEFILES") == "WEB")
	{
		RemoveComponent(b_Repair);
		b_Content.Caption = WebContentCaption;
		b_Content.SetHint(WebContentHint);
		ContentQuestion = WebContentQuestion;
	}
	else
		sb_Files.ManageComponent(b_Repair);
	sb_Files.ManageComponent(b_Content);
	sb_Files.ManageComponent(b_Import);
}

function bool FilesClicked(GUIComponent Sender)
{
	local GUIQuestionPage QPage;
	local string Question;

	switch (Sender)
	{
		case b_Repair:
			FilesCommand = "GAMEFILES REPAIR";
			Question = RepairQuestion;
			break;
		case b_Content:
			FilesCommand = "GAMEFILES CONTENT";
			Question = ContentQuestion;
			break;
		case b_Import:
			FilesCommand = "GAMEFILES IMPORT";
			Question = ImportQuestion;
			break;
	}
	QPage = Controller.ShowQuestionDialog(Question, QBTN_YesNo, QBTN_No);
	if (QPage != None)
		QPage.OnButtonClick = FilesConfirmed;
	return true;
}

function FilesConfirmed(byte bButton)
{
	if (bButton == QBTN_Yes)
	{
		PlayerOwner().ConsoleCommand(FilesCommand);
		PlayerOwner().ConsoleCommand("QUIT");
	}
}

defaultproperties
{
	Begin Object class=GUISectionBackground Name=sbFiles
		WinWidth=0.491849
		WinHeight=0.200000
		WinLeft=0.254076
		WinTop=0.012761
		Caption="Game Files"
		RenderWeight=0.01
	End Object
	sb_Files=sbFiles

	Begin Object class=GUIButton Name=RepairButton
		Caption="Repair Game Files"
		Hint="Unpacks the files that came with the app again the next time the game starts. Nothing is downloaded."
		OnClick=FilesClicked
		TabOrder=0
	End Object
	b_Repair=RepairButton

	Begin Object class=GUIButton Name=ContentButton
		Caption="Choose Content Again"
		Hint="Asks where the maps and other content come from the next time the game starts."
		OnClick=FilesClicked
		TabOrder=1
	End Object
	b_Content=ContentButton

	Begin Object class=GUIButton Name=ImportButton
		Caption="Import Content..."
		Hint="Adds the maps and other content folders of a .zip or .iso archive. Maps that need content the reduced download left out also need the full retail content."
		OnClick=FilesClicked
		TabOrder=2
	End Object
	b_Import=ImportButton

	RepairQuestion="The game closes now and unpacks its files the next time it starts. Continue?"
	ContentQuestion="The game closes now and asks for the content the next time it starts. Continue?"
	ImportQuestion="The game closes now so you can pick a .zip or .iso archive. Its content folders are added to the game. Continue?"
	WebContentCaption="Delete Stored Content"
	WebContentHint="Deletes the maps and other content this browser stores for the game."
	WebContentQuestion="The game closes now and deletes the content stored in this browser. Playing again needs a new download. Continue?"

	WinTop=0.15
	WinLeft=0
	WinWidth=1
	WinHeight=0.74
	bAcceptsInput=false
	PanelCaption="Files"
	Hint="Repair or reset the game's files..."
}
