/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////
// FILE: OptionPreferences.cpp
// Author: Matthew D. Campbell, April 2002
// Description: Saving/Loading of option preferences
///////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/AudioSettings.h"
#include "Common/GameAudio.h"
#include "Common/GameLOD.h"
#include "Common/GlobalData.h"
#include "Common/OptionPreferences.h"

#include "GameClient/ClientInstance.h"
#include "GameClient/Display.h"
#include "GameClient/LookAtXlat.h"
#include "GameClient/Mouse.h"

#include "GameLogic/ScriptEngine.h"

#include "GameNetwork/IPEnumeration.h"

OptionPreferences::OptionPreferences()
{
	loadFromIniFile();
}

OptionPreferences::~OptionPreferences()
{
}

Bool OptionPreferences::loadFromIniFile()
{
	if (rts::ClientInstance::getInstanceId() > 1u)
	{
		AsciiString fname;
		fname.format("Options_Instance%.2u.ini", rts::ClientInstance::getInstanceId());
		return load(fname);
	}

	return load("Options.ini");
}

WW3D::MultiSampleModeEnum OptionPreferences::getAntiAliasing() const
{
	OptionPreferences::const_iterator it = find("AntiAliasing");
	if (it == end())
		return WW3D::MULTISAMPLE_MODE_NONE;

	WW3D::MultiSampleModeEnum level = (WW3D::MultiSampleModeEnum)atoi(it->second.str());
	level = clamp(WW3D::MULTISAMPLE_MODE_NONE, level, WW3D::MULTISAMPLE_MODE_8X);
	level = highestBit(level);

	return level;
}

TextureFilterClass::TextureFilterMode OptionPreferences::getTextureFilterMode() const
{
	OptionPreferences::const_iterator it = find("TextureFilter");
	if (it == end())
		return TextureFilterClass::TEXTURE_FILTER_BILINEAR;

	return TextureFilterClass::getTextureFilterMode(it->second.str());
}

TextureFilterClass::AnisotropicFilterMode OptionPreferences::getTextureAnisotropyLevel() const
{
	OptionPreferences::const_iterator it = find("AnisotropyLevel");
	if (it == end())
		return TextureFilterClass::TEXTURE_FILTER_ANISOTROPIC_2X;

	TextureFilterClass::AnisotropicFilterMode level = (TextureFilterClass::AnisotropicFilterMode)atoi(it->second.str());
	level = clamp(TextureFilterClass::TEXTURE_FILTER_ANISOTROPIC_2X, level, TextureFilterClass::TEXTURE_FILTER_ANISOTROPIC_16X);
	level = highestBit(level);

	return level;
}

Int OptionPreferences::getCampaignDifficulty()
{
	OptionPreferences::const_iterator it = find("CampaignDifficulty");
	if (it == end())
		return TheScriptEngine->getGlobalDifficulty();

	Int factor = atoi(it->second.str());
	if (factor < DIFFICULTY_EASY)
		factor = DIFFICULTY_EASY;
	if (factor > DIFFICULTY_HARD)
		factor = DIFFICULTY_HARD;

	return factor;
}

void OptionPreferences::setCampaignDifficulty(Int diff)
{
	AsciiString prefString;
	prefString.format("%d", diff);
	(*this)["CampaignDifficulty"] = prefString;
}

UnsignedInt OptionPreferences::getLANIPAddress()
{
	AsciiString selectedIP = (*this)["IPAddress"];
	IPEnumeration IPs;
	EnumeratedIP *IPlist = IPs.getAddresses();
	while (IPlist)
	{
		if (selectedIP.compareNoCase(IPlist->getIPstring()) == 0)
		{
			return IPlist->getIP();
		}
		IPlist = IPlist->getNext();
	}
	return TheGlobalData->m_defaultIP;
}

void OptionPreferences::setLANIPAddress(AsciiString IP)
{
	(*this)["IPAddress"] = IP;
}

void OptionPreferences::setLANIPAddress(UnsignedInt IP)
{
	AsciiString tmp;
	tmp.format("%d.%d.%d.%d", PRINTF_IP_AS_4_INTS(IP));
	(*this)["IPAddress"] = tmp;
}

UnsignedInt OptionPreferences::getOnlineIPAddress()
{
	AsciiString selectedIP = (*this)["GameSpyIPAddress"];
	IPEnumeration IPs;
	EnumeratedIP *IPlist = IPs.getAddresses();
	while (IPlist)
	{
		if (selectedIP.compareNoCase(IPlist->getIPstring()) == 0)
		{
			return IPlist->getIP();
		}
		IPlist = IPlist->getNext();
	}
	return TheGlobalData->m_defaultIP;
}

void OptionPreferences::setOnlineIPAddress(AsciiString IP)
{
	(*this)["GameSpyIPAddress"] = IP;
}

void OptionPreferences::setOnlineIPAddress(UnsignedInt IP)
{
	AsciiString tmp;
	tmp.format("%d.%d.%d.%d", PRINTF_IP_AS_4_INTS(IP));
	(*this)["GameSpyIPAddress"] = tmp;
}

Bool OptionPreferences::getArchiveReplaysEnabled() const
{
	OptionPreferences::const_iterator it = find("ArchiveReplays");
	if (it == end())
		return FALSE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getAlternateMouseModeEnabled()
{
	OptionPreferences::const_iterator it = find("UseAlternateMouse");
	if (it == end())
		return TheGlobalData->m_useAlternateMouse;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getRightMouseScrollWithAlternateMouseEnabled() const
{
	OptionPreferences::const_iterator it = find("UseRightMouseScrollWithAlternateMouse");
	if (it == end())
		return TheGlobalData->m_useRightMouseScrollWithAlternateMouse;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

// GeneralsX @feature fbraz3 20/11/2026 Option to enable/disable Command+Left-Click-Drag map panning on macOS
Bool OptionPreferences::getCommandDragScrollEnabled() const
{
	OptionPreferences::const_iterator it = find("UseCommandDragScroll");
	if (it == end())
		return TheGlobalData->m_useCommandDragScroll;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

void OptionPreferences::setCommandDragScrollEnabled(Bool val)
{
	(*this)["UseCommandDragScroll"] = val ? "yes" : "no";
}

// GeneralsX @feature ClaudeCode 22/11/2026 Hor+ camera projection switch for displays wider than 16:9.
// The GENERALSX_ULTRAWIDE_HORPLUS environment variable overrides the Options.ini key UltrawideHorPlus.
Bool OptionPreferences::getUltrawideHorPlusEnabled() const
{
	const char *value = getenv("GENERALSX_ULTRAWIDE_HORPLUS");
	if (value == nullptr || value[0] == '\0')
	{
		OptionPreferences::const_iterator it = find("UltrawideHorPlus");
		if (it == end())
			return TheGlobalData->m_ultrawideHorPlus;

		value = it->second.str();
	}

	if (stricmp(value, "no") == 0 || stricmp(value, "0") == 0 || stricmp(value, "false") == 0 || stricmp(value, "off") == 0)
		return FALSE;

	return TRUE;
}

void OptionPreferences::setUltrawideHorPlusEnabled(Bool val)
{
	(*this)["UltrawideHorPlus"] = val ? "yes" : "no";
}

// GeneralsX @feature ClaudeCode 22/11/2026 Upper limit in degrees for the Hor+ horizontal field of view.
// The GENERALSX_ULTRAWIDE_MAX_HFOV environment variable overrides the Options.ini key UltrawideMaxHorizontalFOV.
Real OptionPreferences::getUltrawideMaxHorizontalFOV() const
{
	constexpr const Real minFOV = 50.0f;
	constexpr const Real maxFOV = 170.0f;

	Real fov = TheGlobalData->m_ultrawideMaxHorizontalFOV;

	const char *value = getenv("GENERALSX_ULTRAWIDE_MAX_HFOV");
	if (value != nullptr && value[0] != '\0')
	{
		fov = (Real)atof(value);
	}
	else
	{
		OptionPreferences::const_iterator it = find("UltrawideMaxHorizontalFOV");
		if (it != end())
			fov = (Real)atof(it->second.str());
	}

	if (!(fov >= minFOV))
		fov = minFOV;
	else if (fov > maxFOV)
		fov = maxFOV;

	return fov;
}

void OptionPreferences::setUltrawideMaxHorizontalFOV(Real val)
{
	if (!(val >= 50.0f))
		val = 50.0f;
	else if (val > 170.0f)
		val = 170.0f;
	AsciiString s;
	s.format("%.1f", val);
	(*this)["UltrawideMaxHorizontalFOV"] = s;
}

// GeneralsX @feature ClaudeCode 22/11/2026 Centred 16:9 layout for menus and the HUD on displays wider than 16:9.
// The GENERALSX_ULTRAWIDE_UI environment variable overrides the Options.ini key UltrawideUI.
Bool OptionPreferences::getUltrawideUIEnabled() const
{
	const char *value = getenv("GENERALSX_ULTRAWIDE_UI");
	if (value == nullptr || value[0] == '\0')
	{
		OptionPreferences::const_iterator it = find("UltrawideUI");
		if (it == end())
			return TheGlobalData->m_ultrawideUI;

		value = it->second.str();
	}

	if (stricmp(value, "no") == 0 || stricmp(value, "0") == 0 || stricmp(value, "false") == 0 || stricmp(value, "off") == 0)
		return FALSE;

	return TRUE;
}

void OptionPreferences::setUltrawideUIEnabled(Bool val)
{
	(*this)["UltrawideUI"] = val ? "yes" : "no";
}

// TheSuperHackers @feature Grid hotkeys assign a command bar key by slot position rather than
// by whatever letter the string file marked with an ampersand.
// Options.ini: GridHotkeys = Yes
// GeneralsX @tweak Bluejanis 16/11/2026
Bool OptionPreferences::getGridHotkeysEnabled() const
{
	OptionPreferences::const_iterator it = find("GridHotkeys");
	if (it == end())
		return TRUE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

// TheSuperHackers @feature Draw each command bar cameo's keyboard hotkey over the cameo.
// Options.ini: KeyboardOverlay = Yes
// GeneralsX @tweak Bluejanis 16/11/2026
Bool OptionPreferences::getKeyboardOverlayEnabled() const
{
	OptionPreferences::const_iterator it = find("KeyboardOverlay");
	if (it == end())
		return TRUE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

// TheSuperHackers @feature The key for each slot, in reading order. Defaults to two rows of
// nine, matching a command bar that is two rows deep. Mods with a different bar can set their
// own; slots past the end of the layout simply get no grid key. The layout should cover whole
// rows -- pad any slot that should stay keyless with a non letter, e.g. "QWERT....", since the
// row shape is derived from the layout's length.
// Options.ini: GridHotkeyLayout = QWERTYUIOASDFGHJKL
AsciiString OptionPreferences::getGridHotkeyLayout() const
{
	OptionPreferences::const_iterator it = find("GridHotkeyLayout");
	// GeneralsX @tweak Bluejanis 16/11/2026 Retail 7x2 command bar
	if (it == end() || it->second.isEmpty())
		return AsciiString("QWERTYUASDFGHJ");

	return it->second;
}

// TheSuperHackers @feature How many columns the command bar is wide. The engine numbers command
// slots down each column rather than across each row, so the layout string -- which is written in
// reading order -- has to be mapped through this to land the right key on the right button.
// 0 means do not remap, i.e. the layout string is already in slot order.
// Options.ini: GridHotkeyColumns = 9
Int OptionPreferences::getGridHotkeyColumns() const
{
	OptionPreferences::const_iterator it = find("GridHotkeyColumns");
	if (it == end())
		return 7;	// GeneralsX @tweak Bluejanis 16/11/2026

	Int columns = atoi(it->second.str());
	if (columns < 0)
		columns = 0;

	return columns;
}

// TheSuperHackers @feature Keys listed here opt out of the grid entirely. The slot that would
// have taken such a key falls back to its string file letter, and the key keeps whatever it
// normally does -- so a mod can leave S, G and friends on their usual bindings while everything
// else grids. Letters only, case insensitive, separators optional: "SG" and "S,G" both work.
// Options.ini: NonGridHotkeys = SG
AsciiString OptionPreferences::getNonGridHotkeys() const
{
	OptionPreferences::const_iterator it = find("NonGridHotkeys");
	if (it == end())
		return AsciiString::TheEmptyString;

	return it->second;
}

// TheSuperHackers @feature Is this key one the player asked to keep out of the grid?
Bool OptionPreferences::isNonGridHotkey(const AsciiString& key) const
{
	if (key.isEmpty())
		return FALSE;

	return isNonGridHotkeyInList(getNonGridHotkeys(), key);
}

// TheSuperHackers @feature Shared by the option lookup above and by GlobalData's cached copy,
// so both read the exclusion list exactly the same way.
Bool OptionPreferences::isNonGridHotkeyInList(const AsciiString& list, const AsciiString& key)
{
	if (list.isEmpty() || key.isEmpty())
		return FALSE;

	const char wanted = tolower(key.getCharAt(0));
	const char *c = list.str();
	for (; *c; ++c)
	{
		// a plain scan, so commas, spaces or nothing at all all work as separators
		if (tolower(*c) == wanted)
			return TRUE;
	}

	return FALSE;
}

UnsignedByte OptionPreferences::getColorChannel(const char *keyName, UnsignedByte defaultValue) const
{
	OptionPreferences::const_iterator it = find(AsciiString(keyName));
	if (it == end())
		return defaultValue;

	Int value = atoi(it->second.str());
	if (value < 0)
		value = 0;
	else if (value > 255)
		value = 255;

	return (UnsignedByte)value;
}

// TheSuperHackers @feature Colour of the command bar hotkey overlay letters.
// Options.ini: KeyboardOverlayRed / KeyboardOverlayGreen / KeyboardOverlayBlue,
// each 0-255, defaulting to white. A missing or out of range channel falls
// back to full brightness rather than silently drawing an invisible letter.
Color OptionPreferences::getKeyboardOverlayColor() const
{
	return GameMakeColor(
		getColorChannel("KeyboardOverlayRed", 255),
		getColorChannel("KeyboardOverlayGreen", 255),
		getColorChannel("KeyboardOverlayBlue", 255),
		255);
}

// TheSuperHackers @feature Translucent plate drawn behind the hotkey letter.
Bool OptionPreferences::getKeyboardOverlayBackdropEnabled() const
{
	OptionPreferences::const_iterator it = find("KeyboardOverlayBackdrop");
	if (it == end())
		return TRUE;	// on by default -- it is what makes the letter readable

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Color OptionPreferences::getKeyboardOverlayBackdropColor() const
{
	// black at 50% opacity, matching the darkened plate look
	return GameMakeColor(
		getColorChannel("KeyboardOverlayBackdropRed", 0),
		getColorChannel("KeyboardOverlayBackdropGreen", 0),
		getColorChannel("KeyboardOverlayBackdropBlue", 0),
		getColorChannel("KeyboardOverlayBackdropOpacity", 128));
}

Bool OptionPreferences::getRetaliationModeEnabled()
{
	OptionPreferences::const_iterator it = find("Retaliation");
	if (it == end())
		return TheGlobalData->m_clientRetaliationModeEnabled;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getDoubleClickAttackMoveEnabled()
{
	OptionPreferences::const_iterator it = find("UseDoubleClickAttackMove");
	if( it == end() )
		return TheGlobalData->m_doubleClickAttackMove;

	if( stricmp( it->second.str(), "yes" ) == 0 )
		return TRUE;

	return FALSE;
}

Int OptionPreferences::getJpegQuality() const
{
	OptionPreferences::const_iterator it = find("JpegQuality");
	if (it == end())
		return DEFAULT_JPEG_QUALITY;

	// TheSuperHackers @info bobtista 14/07/2026 Clamp the quality to 50-95: above 95 the file
	// size increases significantly with no visible benefit, below 50 the image degrades visibly.
	const Int quality = atoi(it->second.str());
	return clamp(50, quality, 95);
}

Real OptionPreferences::getScrollFactor()
{
	OptionPreferences::const_iterator it = find("ScrollFactor");
	if (it == end())
		return TheGlobalData->m_keyboardDefaultScrollFactor;

	Int factor = atoi(it->second.str());

	// TheSuperHackers @tweak xezon 11/07/2025
	// No longer caps the upper limit to 100, because the options setting can go beyond that.
	// No longer caps the lower limit to 0, because that would mean standstill.
	if (factor < 1)
		factor = 1;

	return factor/100.0f;
}

Bool OptionPreferences::getDrawScrollAnchor()
{
	OptionPreferences::const_iterator it = find("DrawScrollAnchor");
	// TheSuperHackers @info this default is based on the same variable within InGameUi.ini
	if (it == end())
		return FALSE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getMoveScrollAnchor()
{
	OptionPreferences::const_iterator it = find("MoveScrollAnchor");
	// TheSuperHackers @info this default is based on the same variable within InGameUi.ini
	if (it == end())
		return TRUE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInWindowedGame() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInWindowedGame");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInWindowedGame) != 0;

	if (stricmp(it->second.str(), "yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInWindowedMenu() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInWindowedMenu");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInWindowedMenu) != 0;

	if (stricmp(it->second.str(), "yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInFullscreenGame() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInFullscreenGame");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInFullscreenGame) != 0;

	if (stricmp(it->second.str(), "yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInFullscreenMenu() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInFullscreenMenu");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInFullscreenMenu) != 0;

	if (stricmp(it->second.str(), "yes") == 0)
		return TRUE;

	return FALSE;
}

CursorCaptureMode OptionPreferences::getCursorCaptureMode() const
{
	CursorCaptureMode mode = 0;
	mode |= getCursorCaptureEnabledInWindowedGame() ? CursorCaptureMode_EnabledInWindowedGame : 0;
	mode |= getCursorCaptureEnabledInWindowedMenu() ? CursorCaptureMode_EnabledInWindowedMenu : 0;
	mode |= getCursorCaptureEnabledInFullscreenGame() ? CursorCaptureMode_EnabledInFullscreenGame : 0;
	mode |= getCursorCaptureEnabledInFullscreenMenu() ? CursorCaptureMode_EnabledInFullscreenMenu : 0;
	return mode;
}

Bool OptionPreferences::getScreenEdgeScrollEnabledInWindowedApp() const
{
	OptionPreferences::const_iterator it = find("ScreenEdgeScrollEnabledInWindowedApp");
	if (it == end())
		return (ScreenEdgeScrollMode_Default & ScreenEdgeScrollMode_EnabledInWindowedApp) != 0;

	if (stricmp(it->second.str(), "yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getScreenEdgeScrollEnabledInFullscreenApp() const
{
	OptionPreferences::const_iterator it = find("ScreenEdgeScrollEnabledInFullscreenApp");
	if (it == end())
		return (ScreenEdgeScrollMode_Default & ScreenEdgeScrollMode_EnabledInFullscreenApp) != 0;

	if (stricmp(it->second.str(), "yes") == 0)
		return TRUE;

	return FALSE;
}

ScreenEdgeScrollMode OptionPreferences::getScreenEdgeScrollMode() const
{
	ScreenEdgeScrollMode mode = 0;
	mode |= getScreenEdgeScrollEnabledInWindowedApp() ? ScreenEdgeScrollMode_EnabledInWindowedApp : 0;
	mode |= getScreenEdgeScrollEnabledInFullscreenApp() ? ScreenEdgeScrollMode_EnabledInFullscreenApp : 0;
	return mode;
}

Bool OptionPreferences::usesSystemMapDir()
{
	OptionPreferences::const_iterator it = find("UseSystemMapDir");
	if (it == end())
		return TRUE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::saveCameraInReplays()
{
	OptionPreferences::const_iterator it = find("SaveCameraInReplays");
	if (it == end())
		return TRUE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::useCameraInReplays()
{
	OptionPreferences::const_iterator it = find("UseCameraInReplays");
	if (it == end())
		return TRUE;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getPlayerObserverEnabled() const
{
	OptionPreferences::const_iterator it = find("PlayerObserverEnabled");
	if (it == end())
		return TRUE;

	if (stricmp(it->second.str(), "yes") == 0)
		return TRUE;

	return FALSE;
}

Int OptionPreferences::getIdealStaticGameDetail()
{
	OptionPreferences::const_iterator it = find("IdealStaticGameLOD");
	if (it == end())
		return STATIC_GAME_LOD_UNKNOWN;

	return TheGameLODManager->getStaticGameLODIndex(it->second);
}

Int OptionPreferences::getStaticGameDetail()
{
	OptionPreferences::const_iterator it = find("StaticGameLOD");
	if (it == end())
		return TheGameLODManager->getStaticLODLevel();

	return TheGameLODManager->getStaticGameLODIndex(it->second);
}

Int OptionPreferences::getFirewallBehavior()
{
	OptionPreferences::const_iterator it = find("FirewallBehavior");
	if (it == end())
		return TheGlobalData->m_firewallBehavior;

	Int behavior = atoi(it->second.str());
	if (behavior < 0)
	{
		behavior = 0;
	}
	return behavior;
}

Short OptionPreferences::getFirewallPortAllocationDelta()
{
	OptionPreferences::const_iterator it = find("FirewallPortAllocationDelta");
	if (it == end()) {
		return TheGlobalData->m_firewallPortAllocationDelta;
	}

	Short delta = atoi(it->second.str());
	return delta;
}

UnsignedShort OptionPreferences::getFirewallPortOverride()
{
	OptionPreferences::const_iterator it = find("FirewallPortOverride");
	if (it == end()) {
		return TheGlobalData->m_firewallPortOverride;
	}

	Int portOverride = atoi(it->second.str());
	if (portOverride < 0 || portOverride > 65535)
		portOverride = 0;
	return portOverride;
}

Bool OptionPreferences::getFirewallNeedToRefresh()
{
	OptionPreferences::const_iterator it = find("FirewallNeedToRefresh");
	if (it == end()) {
		return FALSE;
	}

	Bool retval = FALSE;
	AsciiString str = it->second;
	if (str.compareNoCase("TRUE") == 0) {
		retval = TRUE;
	}
	return retval;
}

AsciiString OptionPreferences::getPreferred3DProvider()
{
	OptionPreferences::const_iterator it = find("3DAudioProvider");
	if (it == end())
		return TheAudio->getAudioSettings()->m_preferred3DProvider[MAX_HW_PROVIDERS];
	return it->second;
}

AsciiString OptionPreferences::getSpeakerType()
{
	OptionPreferences::const_iterator it = find("SpeakerType");
	if (it == end())
		return TheAudio->translateUnsignedIntToSpeakerType(TheAudio->getAudioSettings()->m_defaultSpeakerType2D);
	return it->second;
}

Real OptionPreferences::getSoundVolume()
{
	OptionPreferences::const_iterator it = find("SFXVolume");
	if (it == end())
	{
		Real relative = TheAudio->getAudioSettings()->m_relative2DVolume;
		if( relative < 0 )
		{
			Real scale = 1.0f + relative;
			return TheAudio->getAudioSettings()->m_defaultSoundVolume * 100.0f * scale;
		}
		return TheAudio->getAudioSettings()->m_defaultSoundVolume * 100.0f;
	}

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::get3DSoundVolume()
{
	OptionPreferences::const_iterator it = find("SFX3DVolume");
	if (it == end())
	{
		Real relative = TheAudio->getAudioSettings()->m_relative2DVolume;
		if( relative > 0 )
		{
			Real scale = 1.0f - relative;
			return TheAudio->getAudioSettings()->m_default3DSoundVolume * 100.0f * scale;
		}
		return TheAudio->getAudioSettings()->m_default3DSoundVolume * 100.0f;
	}

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::getSpeechVolume()
{
	OptionPreferences::const_iterator it = find("VoiceVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultSpeechVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Bool OptionPreferences::getCloudShadowsEnabled()
{
	OptionPreferences::const_iterator it = find("UseCloudMap");
	if (it == end())
		return TheGlobalData->m_useCloudMap;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getLightmapEnabled()
{
	OptionPreferences::const_iterator it = find("UseLightMap");
	if (it == end())
		return TheGlobalData->m_useLightMap;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getSmoothWaterEnabled()
{
	OptionPreferences::const_iterator it = find("ShowSoftWaterEdge");
	if (it == end())
		return TheGlobalData->m_showSoftWaterEdge;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getTreesEnabled()
{
	OptionPreferences::const_iterator it = find("ShowTrees");
	if (it == end())
		return TheGlobalData->m_useTrees;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getExtraAnimationsDisabled()
{
	OptionPreferences::const_iterator it = find("ExtraAnimations");
	if (it == end())
		return TheGlobalData->m_useDrawModuleLOD;

	if (stricmp(it->second.str(), "yes") == 0) {
		return FALSE;	//we are enabling extra animations, so disabled LOD
	}
	return TRUE;
}

Bool OptionPreferences::getUseHeatEffects()
{
	OptionPreferences::const_iterator it = find("HeatEffects");
	if (it == end())
		return TheGlobalData->m_useHeatEffects;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getDynamicLODEnabled()
{
	OptionPreferences::const_iterator it = find("DynamicLOD");
	if (it == end())
		return TheGlobalData->m_enableDynamicLOD;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getFPSLimitEnabled()
{
	OptionPreferences::const_iterator it = find("FPSLimit");
	if (it == end())
	{
		// GeneralsX @bugfix Copilot 11/05/2026 Keep the FPS limiter enabled by default when no explicit preference exists.
		return TRUE;
	}

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::get3DShadowsEnabled()
{
	OptionPreferences::const_iterator it = find("UseShadowVolumes");
	if (it == end())
		return TheGlobalData->m_useShadowVolumes;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::get2DShadowsEnabled()
{
	OptionPreferences::const_iterator it = find("UseShadowDecals");
	if (it == end())
		return TheGlobalData->m_useShadowDecals;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getBuildingOcclusionEnabled()
{
	OptionPreferences::const_iterator it = find("BuildingOcclusion");
	if (it == end())
		return TheGlobalData->m_enableBehindBuildingMarkers;

	if (stricmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Int OptionPreferences::getParticleCap()
{
	OptionPreferences::const_iterator it = find("MaxParticleCount");
	if (it == end())
		return TheGlobalData->m_maxParticleCount;

	Int factor = (Int) atoi(it->second.str());
	if (factor < 100)	//clamp to at least 100 particles.
		factor = 100;

	return factor;
}

Int OptionPreferences::getTextureReduction()
{
	OptionPreferences::const_iterator it = find("TextureReduction");
	if (it == end())
		return -1;	//unknown texture reduction

	Int factor = (Int) atoi(it->second.str());
	if (factor > 2)	//clamp it.
		factor=2;
	return factor;
}

Real OptionPreferences::getGammaValue()
{
	OptionPreferences::const_iterator it = find("Gamma");
	if (it == end())
		return 50.0f;

	Real gamma = (Real) atoi(it->second.str());
	return gamma;
}

void OptionPreferences::getResolution(Int *xres, Int *yres)
{
	*xres = TheGlobalData->m_xResolution;
	*yres = TheGlobalData->m_yResolution;

	OptionPreferences::const_iterator it = find("Resolution");
	if (it == end())
		return;

	Int selectedXRes,selectedYRes;
	if (sscanf(it->second.str(),"%d%d", &selectedXRes, &selectedYRes) != 2)
		return;

	*xres=selectedXRes;
	*yres=selectedYRes;
}

Real OptionPreferences::getMusicVolume()
{
	OptionPreferences::const_iterator it = find("MusicVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultMusicVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::getMoneyTransactionVolume() const
{
	OptionPreferences::const_iterator it = find("MoneyTransactionVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultMoneyTransactionVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
		volume = 0.0f;

	return volume;
}

Bool OptionPreferences::getPlayAudioInBackground() const
{
	OptionPreferences::const_iterator it = find("PlayAudioInBackground");
	if (it == end())
		return TheAudio->getAudioSettings()->m_playAudioInBackground;

	if (stricmp(it->second.str(), "yes") == 0)
	{
		return TRUE;
	}
	return FALSE;
}

Int OptionPreferences::getNetworkLatencyFontSize()
{
	OptionPreferences::const_iterator it = find("NetworkLatencyFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getRenderFpsFontSize()
{
	OptionPreferences::const_iterator it = find("RenderFpsFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getSystemTimeFontSize()
{
	OptionPreferences::const_iterator it = find("SystemTimeFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getGameTimeFontSize()
{
	OptionPreferences::const_iterator it = find("GameTimeFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getPlayerInfoListFontSize()
{
	OptionPreferences::const_iterator it = find("PlayerInfoListFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Real OptionPreferences::getResolutionFontAdjustment()
{
	OptionPreferences::const_iterator it = find("ResolutionFontAdjustment");
	if (it == end())
		return -1.0f;

	Real fontScale = (Real)atof(it->second.str()) / 100.0f;
	if (fontScale < 0.0f)
	{
		fontScale = -1.0f;
	}
	return fontScale;
}

Bool OptionPreferences::getShowMoneyPerMinute() const
{
	OptionPreferences::const_iterator it = find("ShowMoneyPerMinute");
	if (it == end())
		return TheGlobalData->m_showMoneyPerMinute;

	if (stricmp(it->second.str(), "yes") == 0)
	{
		return TRUE;
	}
	return FALSE;
}

// GeneralsX @bugfix fbraz3 15/10/2026 Guard against non-finite values for cross-platform determinism
Real OptionPreferences::getMaxCameraHeight() const
{
	OptionPreferences::const_iterator it = find("MaxCameraHeight");
	if (it == end())
	{
		return TheGlobalData ? TheGlobalData->m_maxCameraHeight : 300.0f;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 100.0f)
		val = 100.0f;
	else if (val > 1000.0f)
		val = 1000.0f;
	return val;
}

// GeneralsX @feature grege117 20/11/2026 Wheel zoom step count (Options.ini preference, clamped 1-20).
Int OptionPreferences::getWheelZoomStepCount() const
{
	OptionPreferences::const_iterator it = find("WheelZoomStepCount");
	if (it == end())
	{
		return TheGlobalData ? TheGlobalData->m_wheelZoomStepCount : 6;
	}

	Int val = atoi(it->second.str());
	if (val < 1)
		val = 1;
	else if (val > 20)
		val = 20;
	return val;
}

Real OptionPreferences::getMinCameraHeight() const
{
	OptionPreferences::const_iterator it = find("MinCameraHeight");
	if (it == end())
	{
		Real fallback = TheGlobalData ? TheGlobalData->m_minCameraHeight : 50.0f;
		if (!isFinite(fallback) || fallback < 50.0f)
			fallback = 50.0f;
		else if (fallback > 300.0f)
			fallback = 300.0f;
		return fallback;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 50.0f)
		val = 50.0f;
	else if (val > 300.0f)
		val = 300.0f;
	return val;
}

Real OptionPreferences::getCameraPitch() const
{
	OptionPreferences::const_iterator it = find("CameraPitch");
	if (it == end())
	{
		Real fallback = TheGlobalData ? TheGlobalData->m_cameraPitch : 37.5f;
		if (!isFinite(fallback) || fallback < 20.0f)
			fallback = 20.0f;
		else if (fallback > 60.0f)
			fallback = 60.0f;
		return fallback;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 20.0f)
		val = 20.0f;
	else if (val > 60.0f)
		val = 60.0f;
	return val;
}

Real OptionPreferences::getTerrainDrawDistanceScale() const
{
	OptionPreferences::const_iterator it = find("TerrainDrawDistanceScale");
	if (it == end())
	{
		return TheGlobalData ? TheGlobalData->m_terrainDrawDistanceScale : 1.0f;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 1.0f)
		val = 1.0f;
	else if (val > 2.0f)
		val = 2.0f;
	return val;
}

// GeneralsX @feature fbraz3 14/10/2026 Camera height preference setter
void OptionPreferences::setMaxCameraHeight(Real val)
{
	if (!isFinite(val) || val < 100.0f)
		val = 100.0f;
	else if (val > 1000.0f)
		val = 1000.0f;
	AsciiString s;
	s.format("%.1f", val);
	(*this)["MaxCameraHeight"] = s;
}

// GeneralsX @feature fbraz3 14/10/2026 Terrain draw distance scale preference setter
void OptionPreferences::setTerrainDrawDistanceScale(Real val)
{
	if (!isFinite(val) || val < 1.0f)
		val = 1.0f;
	else if (val > 2.0f)
		val = 2.0f;
	AsciiString s;
	s.format("%.2f", val);
	(*this)["TerrainDrawDistanceScale"] = s;
}

Real OptionPreferences::getGameWindowTransitionSpeedMultiplier() const
{
	OptionPreferences::const_iterator it = find("GameWindowTransitionSpeedMultiplier");
	if (it == end())
		return 1.0f;

	Real speed = (Real) atof(it->second.str());
	return clamp(1.0f, speed, 1000.0f);
}

// GeneralsX @feature felipebraz 17/09/2026 Skirmish simulation tick rate configuration (#281)
// GeneralsX @feature Codex 26/11/2026 Interpret saved skirmish speeds on the original scale, with 30 as normal.
Int OptionPreferences::getSkirmishTickRate() const
{
	OptionPreferences::const_iterator it = find("TickRate");
	if (it == end())
	{
		it = find("GameSpeed");
	}
	if (it == end())
	{
		it = find("SkirmishTickRate");
	}
	if (it == end())
	{
		return BaseFps;
	}

	Int rate = atoi(it->second.str());
	if (rate <= 0)
	{
		return BaseFps;
	}

	return clamp(5, rate, 120);
}

// GeneralsX @feature fbraz3 08/10/2026 Enhanced graphics & lighting options helpers
static Bool parsePrefBool(OptionPreferences::const_iterator it, OptionPreferences::const_iterator endIt, Bool defaultVal)
{
	if (it == endIt)
		return defaultVal;
	AsciiString str = it->second;
	if (str.compareNoCase("yes") == 0 || str.compareNoCase("true") == 0 || str.compareNoCase("1") == 0)
		return TRUE;
	if (str.compareNoCase("no") == 0 || str.compareNoCase("false") == 0 || str.compareNoCase("0") == 0)
		return FALSE;
	return defaultVal;
}

Bool OptionPreferences::getAdvancedShadows(Bool defaultVal) const
{
	return parsePrefBool(find("AdvancedShadows"), end(), defaultVal);
}

Bool OptionPreferences::getAdvancedLighting(Bool defaultVal) const
{
	return parsePrefBool(find("AdvancedLighting"), end(), defaultVal);
}

Bool OptionPreferences::getUseShadowVolumesForSkins(Bool defaultVal) const
{
	return parsePrefBool(find("UseShadowVolumesForSkins"), end(), defaultVal);
}

Bool OptionPreferences::getExtendedShadowFrustumCulling(Bool defaultVal) const
{
	return parsePrefBool(find("ExtendedShadowFrustumCulling"), end(), defaultVal);
}

Bool OptionPreferences::getNaturalSunElevation(Bool defaultVal) const
{
	return parsePrefBool(find("NaturalSunElevation"), end(), defaultVal);
}

Bool OptionPreferences::getShadowsForProjectiles(Bool defaultVal) const
{
	return parsePrefBool(find("ShadowsForProjectiles"), end(), defaultVal);
}

Bool OptionPreferences::getShadowsForProps(Bool defaultVal) const
{
	return parsePrefBool(find("ShadowsForProps"), end(), defaultVal);
}

Bool OptionPreferences::getBridgeShadows(Bool defaultVal) const
{
	return parsePrefBool(find("BridgeShadows"), end(), defaultVal);
}

Bool OptionPreferences::getWaterReflections(Bool defaultVal) const
{
	return parsePrefBool(find("WaterReflections"), end(), defaultVal);
}

Bool OptionPreferences::getExplosionDynamicLights(Bool defaultVal) const
{
	return parsePrefBool(find("ExplosionDynamicLights"), end(), defaultVal);
}

Bool OptionPreferences::getVehicleHeadlights(Bool defaultVal) const
{
	return parsePrefBool(find("VehicleHeadlights"), end(), defaultVal);
}

Bool OptionPreferences::getEnablePostProcessing(Bool defaultVal) const
{
	return parsePrefBool(find("EnablePostProcessing"), end(), defaultVal);
}

Bool OptionPreferences::getPostProcessBloom(Bool defaultVal) const
{
	return parsePrefBool(find("PostProcessBloom"), end(), defaultVal);
}

Bool OptionPreferences::getPostProcessHDR(Bool defaultVal) const
{
	return parsePrefBool(find("PostProcessHDR"), end(), defaultVal);
}

Bool OptionPreferences::getPostProcessFXAA(Bool defaultVal) const
{
	return parsePrefBool(find("PostProcessFXAA"), end(), defaultVal);
}

// GeneralsX @feature Mr. Meeseeks 16/10/2026 Option to toggle air unit ground indicator
Bool OptionPreferences::getAirUnitGroundIndicator(Bool defaultVal) const
{
	return parsePrefBool(find("AirUnitGroundIndicator"), end(), defaultVal);
}

void OptionPreferences::setAdvancedShadows(Bool val)
{
	(*this)["AdvancedShadows"] = val ? "yes" : "no";
}

void OptionPreferences::setAdvancedLighting(Bool val)
{
	(*this)["AdvancedLighting"] = val ? "yes" : "no";
}

void OptionPreferences::setUseShadowVolumesForSkins(Bool val)
{
	(*this)["UseShadowVolumesForSkins"] = val ? "yes" : "no";
}

void OptionPreferences::setExtendedShadowFrustumCulling(Bool val)
{
	(*this)["ExtendedShadowFrustumCulling"] = val ? "yes" : "no";
}

void OptionPreferences::setNaturalSunElevation(Bool val)
{
	(*this)["NaturalSunElevation"] = val ? "yes" : "no";
}

void OptionPreferences::setShadowsForProjectiles(Bool val)
{
	(*this)["ShadowsForProjectiles"] = val ? "yes" : "no";
}

void OptionPreferences::setShadowsForProps(Bool val)
{
	(*this)["ShadowsForProps"] = val ? "yes" : "no";
}

void OptionPreferences::setBridgeShadows(Bool val)
{
	(*this)["BridgeShadows"] = val ? "yes" : "no";
}

void OptionPreferences::setWaterReflections(Bool val)
{
	(*this)["WaterReflections"] = val ? "yes" : "no";
}

void OptionPreferences::setExplosionDynamicLights(Bool val)
{
	(*this)["ExplosionDynamicLights"] = val ? "yes" : "no";
}

void OptionPreferences::setVehicleHeadlights(Bool val)
{
	(*this)["VehicleHeadlights"] = val ? "yes" : "no";
}

void OptionPreferences::setEnablePostProcessing(Bool val)
{
	(*this)["EnablePostProcessing"] = val ? "yes" : "no";
}

void OptionPreferences::setPostProcessBloom(Bool val)
{
	(*this)["PostProcessBloom"] = val ? "yes" : "no";
}

void OptionPreferences::setPostProcessHDR(Bool val)
{
	(*this)["PostProcessHDR"] = val ? "yes" : "no";
}

void OptionPreferences::setPostProcessFXAA(Bool val)
{
	(*this)["PostProcessFXAA"] = val ? "yes" : "no";
}

void OptionPreferences::setAirUnitGroundIndicator(Bool val)
{
	(*this)["AirUnitGroundIndicator"] = val ? "yes" : "no";
}

// GeneralsX @feature Mr. Meeseeks 12/06/2026 Audio driver selection preference
AsciiString OptionPreferences::getAudioDriver() const
{
	OptionPreferences::const_iterator it = find("AudioDriver");
	if (it == end() || it->second.isEmpty())
		return AsciiString("auto");

	return it->second;
}

void OptionPreferences::setAudioDriver(const AsciiString &driver)
{
	(*this)["AudioDriver"] = driver.isEmpty() ? AsciiString("auto") : driver;
}

// GeneralsX @feature Mr. Meeseeks 08/12/2026 Graphics driver selection preference
AsciiString OptionPreferences::getGraphicsDriver() const
{
	OptionPreferences::const_iterator it = find("GraphicsDriver");
	if (it == end() || it->second.isEmpty())
		return AsciiString("auto");

	return it->second;
}

void OptionPreferences::setGraphicsDriver(const AsciiString &driver)
{
	(*this)["GraphicsDriver"] = driver.isEmpty() ? AsciiString("auto") : driver;
}


