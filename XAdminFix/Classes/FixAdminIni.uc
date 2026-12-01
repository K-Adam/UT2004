// Retail caps adding and setting bots at 32, the game takes 255.
class FixAdminIni extends AdminIni;

const MaxBotPlayers = 255;

var localized string Msg_SetBotRange;

exec function Bots( string Cmd, string Extra )
{
	local array<string> Params;
	local DeathMatch Game;
	local int Count;

	Game = DeathMatch(Level.Game);
	Params = SplitParams(Extra);
	if ( !CanPerform("Mb") || Game == None || Game.GameStats != None || Params.Length > 1 || (Params.Length == 1 && !IsNumeric(Params[0])) )
	{
		Super.Bots(Cmd, Extra);
		return;
	}

	if ( Cmd ~= "Add" )
	{
		if ( Game.MinPlayers >= MaxBotPlayers )
		{
			ClientMessage(Msg_NoBotGameFull);
			return;
		}
		if ( Params.Length == 0 )
			Game.ForceAddBot();
		else
		{
			Count = Min(MaxBotPlayers, Game.MinPlayers + int(Params[0]));
			while ( Game.MinPlayers < Count )
				Game.ForceAddBot();
		}
	}
	else if ( Cmd ~= "Set" && Params.Length == 1 && int(Params[0]) <= MaxBotPlayers )
		Game.MinPlayers = int(Params[0]);
	else if ( Cmd ~= "Set" )
		ClientMessage(Msg_SetBotRange);
	else
		Super.Bots(Cmd, Extra);
}

defaultproperties
{
	Msg_SetBotRange="This command requires a numeric value between 0 and 255"
}
