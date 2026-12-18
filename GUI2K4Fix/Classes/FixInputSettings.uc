class FixInputSettings extends UT2K4Tab_IForceSettings;

var automated GUISectionBackground i_BG4;
var automated moComboBox co_VirtualJoystick, co_VirtualKeyboard;
var automated moCheckBox ch_Gyro, ch_PadInvertY;
var automated moSlider sl_PadLook;
var automated GUIButton b_VJReset, b_VJCustomize;
var() localized string VirtualJoystickText[3];
var() localized string VirtualKeyboardText[2];

var int iVJ, iVK;
var bool bGyro, bPadInvertY;
var float fPadLook;

const VIEWPORT = "ini:Engine.Engine.ViewportManager";

event InitComponent(GUIController MyController, GUIComponent MyOwner)
{
	local int i;

	Super.InitComponent(MyController, MyOwner);

	for (i = 0; i < ArrayCount(VirtualJoystickText); i++)
		co_VirtualJoystick.AddItem(VirtualJoystickText[i]);
	co_VirtualJoystick.ReadOnly(true);
	for (i = 0; i < ArrayCount(VirtualKeyboardText); i++)
		co_VirtualKeyboard.AddItem(VirtualKeyboardText[i]);
	co_VirtualKeyboard.ReadOnly(true);

	i_BG1.UnmanageComponent(ch_InvertMouse);
	i_BG1.UnmanageComponent(ch_MouseSmoothing);
	i_BG1.UnmanageComponent(ch_MouseLag);
	i_BG3.ManageComponent(ch_InvertMouse);
	i_BG3.ManageComponent(ch_MouseSmoothing);
	i_BG3.ManageComponent(ch_MouseLag);

	i_BG1.ManageComponent(ch_Gyro);
	i_BG1.ManageComponent(ch_PadInvertY);
	i_BG1.ManageComponent(sl_PadLook);

	i_BG4.ManageComponent(co_VirtualJoystick);
	i_BG4.ManageComponent(co_VirtualKeyboard);

	// Retail greys these out anywhere but 32 bit Windows, where the TouchSense mice worked. Here they drive pad rumble.
	i_BG2.ManageComponent(ch_WeaponEffects);
	i_BG2.ManageComponent(ch_PickupEffects);
	i_BG2.ManageComponent(ch_DamageEffects);
	i_BG2.ManageComponent(ch_GUIEffects);
	ch_WeaponEffects.EnableMe();
	ch_PickupEffects.EnableMe();
	ch_DamageEffects.EnableMe();
	ch_GUIEffects.EnableMe();
}

function InternalOnLoadINI(GUIComponent Sender, string s)
{
	local PlayerController PC;

	PC = PlayerOwner();
	switch (Sender)
	{
	case co_VirtualJoystick:
		iVJ = int(PC.ConsoleCommand("get" @ VIEWPORT @ "VirtualJoystick"));
		co_VirtualJoystick.SilentSetIndex(iVJ);
		break;
	case co_VirtualKeyboard:
		iVK = int(PC.ConsoleCommand("get" @ VIEWPORT @ "VirtualKeyboard"));
		co_VirtualKeyboard.SilentSetIndex(iVK);
		break;
	case ch_Gyro:
		bGyro = bool(PC.ConsoleCommand("get" @ VIEWPORT @ "PadGyro"));
		ch_Gyro.SetComponentValue(bGyro, true);
		break;
	case ch_PadInvertY:
		bPadInvertY = bool(PC.ConsoleCommand("get" @ VIEWPORT @ "PadInvertY"));
		ch_PadInvertY.SetComponentValue(bPadInvertY, true);
		break;
	case sl_PadLook:
		fPadLook = float(PC.ConsoleCommand("get" @ VIEWPORT @ "PadLookSensitivity"));
		sl_PadLook.SetComponentValue(fPadLook, true);
		break;
	default:
		Super.InternalOnLoadINI(Sender, s);
	}
}

function InternalOnChange(GUIComponent Sender)
{
	Super.InternalOnChange(Sender);
	switch (Sender)
	{
	case co_VirtualJoystick:
		iVJ = co_VirtualJoystick.GetIndex();
		break;
	case co_VirtualKeyboard:
		iVK = co_VirtualKeyboard.GetIndex();
		// Settings has edit boxes of its own, so the choice applies before the page closes.
		PlayerOwner().ConsoleCommand("set" @ VIEWPORT @ "VirtualKeyboard" @ iVK);
		break;
	case ch_Gyro:
		bGyro = ch_Gyro.IsChecked();
		break;
	case ch_PadInvertY:
		bPadInvertY = ch_PadInvertY.IsChecked();
		break;
	case sl_PadLook:
		fPadLook = sl_PadLook.GetValue();
		break;
	}
}

function SaveSettings()
{
	local PlayerController PC;

	Super.SaveSettings();

	PC = PlayerOwner();
	PC.ConsoleCommand("set" @ VIEWPORT @ "VirtualJoystick" @ iVJ);
	PC.ConsoleCommand("set" @ VIEWPORT @ "VirtualKeyboard" @ iVK);
	PC.ConsoleCommand("set" @ VIEWPORT @ "PadGyro" @ bGyro);
	PC.ConsoleCommand("set" @ VIEWPORT @ "PadInvertY" @ bPadInvertY);
	PC.ConsoleCommand("set" @ VIEWPORT @ "PadLookSensitivity" @ fPadLook);
}

function bool InternalOnClick(GUIComponent Sender)
{
	switch (Sender)
	{
	case b_VJReset:
		PlayerOwner().ConsoleCommand("TOUCHLAYOUT RESET");
		return true;
	case b_VJCustomize:
		PlayerOwner().ConsoleCommand("TOUCHLAYOUT");
		return true;
	}
	return Super.InternalOnClick(Sender);
}

function ResetClicked()
{
	local class ViewportClass;

	ViewportClass = class(DynamicLoadObject(GetNativeClassName("Engine.Engine.ViewportManager"), class'Class'));
	ViewportClass.static.ResetConfig("VirtualJoystick");
	ViewportClass.static.ResetConfig("VirtualKeyboard");
	ViewportClass.static.ResetConfig("PadGyro");
	ViewportClass.static.ResetConfig("PadInvertY");
	ViewportClass.static.ResetConfig("PadLookSensitivity");
	PlayerOwner().ConsoleCommand("TOUCHLAYOUT RESET");

	Super.ResetClicked();

	// ResetConfig only reaches the class defaults, the running client follows through set.
	SaveSettings();
}

defaultproperties
{
	Begin Object class=GUISectionBackground Name=FixOptionsBK
		WinWidth=0.381328
		WinHeight=0.600000
		WinLeft=0.021641
		WinTop=0.028176
		Caption="Options"
	End Object
	i_BG1=FixOptionsBK

	Begin Object class=GUISectionBackground Name=FixMouseBK
		WinWidth=0.527812
		WinHeight=0.600000
		WinLeft=0.451289
		WinTop=0.028176
		Caption="Mouse"
	End Object
	i_BG3=FixMouseBK

	Begin Object class=GUISectionBackground Name=FixTouchControlsBK
		WinWidth=0.381328
		WinHeight=0.316000
		WinLeft=0.021641
		WinTop=0.655000
		Caption="Touch Controls"
		BottomPadding=0.3
	End Object
	i_BG4=FixTouchControlsBK

	Begin Object class=GUISectionBackground Name=FixForceFeedbackBK
		WinWidth=0.527812
		WinHeight=0.316000
		WinLeft=0.451289
		WinTop=0.655000
		Caption="Force Feedback"
	End Object
	i_BG2=FixForceFeedbackBK

	Begin Object class=moComboBox Name=VirtualJoystickCombo
		Caption="Virtual Joystick"
		Hint="On-screen controls for touch screens. Auto shows them on a touch device until a mouse or a gamepad is used."
		IniOption="@Internal"
		CaptionWidth=0.55
		bHeightFromComponent=false
		OnLoadINI=InternalOnLoadINI
		OnChange=InternalOnChange
		TabOrder=19
	End Object
	co_VirtualJoystick=VirtualJoystickCombo

	Begin Object class=moComboBox Name=VirtualKeyboardCombo
		Caption="Virtual Keyboard"
		Hint="The keyboard on the screen of a phone or tablet. Disabled leaves typing to a connected keyboard."
		IniOption="@Internal"
		CaptionWidth=0.55
		bHeightFromComponent=false
		OnLoadINI=InternalOnLoadINI
		OnChange=InternalOnChange
		TabOrder=20
	End Object
	co_VirtualKeyboard=VirtualKeyboardCombo

	Begin Object class=moCheckBox Name=GyroCheck
		Caption="Gyro Aiming"
		Hint="Aim by turning a gamepad that has motion sensors, or the phone or tablet showing the virtual joystick."
		IniOption="@Internal"
		CaptionWidth=0.9
		bSquare=true
		ComponentJustification=TXTA_Left
		OnLoadINI=InternalOnLoadINI
		OnChange=InternalOnChange
		TabOrder=16
	End Object
	ch_Gyro=GyroCheck

	Begin Object class=moCheckBox Name=PadInvertYCheck
		Caption="Invert Look Stick"
		Hint="Pushing the gamepad's look stick up looks down."
		IniOption="@Internal"
		CaptionWidth=0.9
		bSquare=true
		ComponentJustification=TXTA_Left
		OnLoadINI=InternalOnLoadINI
		OnChange=InternalOnChange
		TabOrder=17
	End Object
	ch_PadInvertY=PadInvertYCheck

	Begin Object class=moSlider Name=PadLookSlider
		Caption="Look Speed"
		Hint="How fast the gamepad's look stick and dragging on a touch screen turn the view."
		MinValue=0.25
		MaxValue=3.0
		IniOption="@Internal"
		CaptionWidth=0.4
		ComponentWidth=-1
		LabelJustification=TXTA_Left
		bHeightFromComponent=false
		SliderCaptionStyleName=""
		OnLoadINI=InternalOnLoadINI
		OnChange=InternalOnChange
		TabOrder=18
	End Object
	sl_PadLook=PadLookSlider

	Begin Object class=GUIButton Name=VJResetButton
		Caption="Reset"
		Hint="Puts the on-screen controls back where they started."
		WinWidth=0.170000
		WinHeight=0.050000
		WinLeft=0.040000
		WinTop=0.875000
		OnClick=InternalOnClick
		TabOrder=21
	End Object
	b_VJReset=VJResetButton

	Begin Object class=GUIButton Name=VJCustomizeButton
		Caption="Customize"
		Hint="Move, resize, add and remove the on-screen buttons."
		WinWidth=0.170000
		WinHeight=0.050000
		WinLeft=0.215000
		WinTop=0.875000
		OnClick=InternalOnClick
		TabOrder=22
	End Object
	b_VJCustomize=VJCustomizeButton

	VirtualJoystickText(0)="Auto"
	VirtualJoystickText(1)="Enabled"
	VirtualJoystickText(2)="Disabled"
	VirtualKeyboardText(0)="Auto"
	VirtualKeyboardText(1)="Disabled"

	ControlBindMenu="GUI2K4Fix.FixControlBinder"
	SpeechBindMenu="GUI2K4Fix.FixSpeechBinder"
}
