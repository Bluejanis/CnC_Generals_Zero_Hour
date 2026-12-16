/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 TheSuperHackers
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
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/InterruptedMatch.h"

#include "Common/GameState.h"
#include "Common/RandomValue.h"
#include "Common/UserPreferences.h"
#include "GameClient/DisconnectMenu.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GameText.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/LANAPICallbacks.h"
#include "GameNetwork/LANGameInfo.h"
#include "GameNetwork/NetworkInterface.h"

namespace
{
// If the others play on for this long without the lost player, they do not want to go back to the save.
constexpr UnsignedInt MAX_SECONDS_AFTER_SAVE = 2 * 60;
constexpr UnsignedInt HOST_REQUEST_INTERVAL = 2000; // ms

Bool s_isSaveQueued = FALSE;
Bool s_isPlayerDropped = FALSE;
AsciiString s_savePath;
UnsignedInt s_saveFrame = 0;

// The host of the lobby can have any slot in a continued match.
UnsignedInt s_hostIP = 0;
Bool s_isHost = FALSE;

Bool s_isWaitingForHost = FALSE;
UnsignedInt s_lastHostRequest = 0;

void save()
{
	if (TheNetwork == nullptr || !TheGameLogic->isInMultiplayerGame())
		return;

	// The seed identifies the match. The save with all players must survive when another player is lost later.
	AsciiString fileName;
	fileName.format("connection-lost_%08X_%d-players.sav", GetGameLogicRandomSeed(), TheNetwork->getNumPlayers());
	const SaveResult result = TheGameState->saveGame(fileName, L"Connection lost", SAVE_FILE_TYPE_NORMAL);
	if (result.saveCode != SC_OK)
		return;

	// All players who were lost since the first save come back to the lobby.
	if (!s_isPlayerDropped || s_savePath.isEmpty())
	{
		s_saveFrame = TheGameLogic->getFrame();
		s_savePath = TheGameState->getFilePathInSaveDirectory(fileName);
	}
	TheDisconnectMenu->showChat(TheGameText->FETCH_OR_SUBSTITUTE("GUI:ConnectionLostSaved",
		L"The match was saved. You can continue it later with \"Load Game\" in a lobby."));
}

// The direct connect screen does not set a name, and players without a name are refused.
void setPlayerName()
{
	UnicodeString name = LANPreferences().getUserName();
	name.truncateTo(g_lanPlayerNameLength);
	TheLAN->RequestSetName(name);
}

void joinHost()
{
	if (!s_isWaitingForHost)
	{
		s_isWaitingForHost = TRUE;
		s_lastHostRequest = timeGetTime() - HOST_REQUEST_INTERVAL;
		GadgetListBoxAddEntryText(listboxChatWindow, TheGameText->FETCH_OR_SUBSTITUTE("GUI:ConnectionLostWaitForHost",
			L"The connection was lost. You join automatically when the host opens the lobby for the saved match."), chatSystemColor, -1, -1);
	}

	LANGameInfo *lobby = TheLAN->LookupGameByHost(s_hostIP);
	if (lobby && !lobby->isGameInProgress())
	{
		const UnsignedInt hostIP = s_hostIP;
		InterruptedMatch::forget();
		setPlayerName();
		TheLAN->RequestGameJoin(lobby, hostIP);
		return;
	}

	const UnsignedInt now = timeGetTime();
	if (now - s_lastHostRequest >= HOST_REQUEST_INTERVAL)
	{
		s_lastHostRequest = now;
		TheLAN->RequestGameInfo(s_hostIP);
	}
}
}

void InterruptedMatch::onLANMatchStart(LANGameInfo &lobby)
{
	forget();
	s_isSaveQueued = FALSE;
	s_hostIP = lobby.getHostIP();
	s_isHost = lobby.amIHost();
}

void InterruptedMatch::onOnlineMatchStart()
{
	forget();
	s_isSaveQueued = FALSE;
	s_hostIP = 0;
	s_isHost = FALSE;
}

void InterruptedMatch::onConnectionLost()
{
	s_isSaveQueued = TRUE;
}

void InterruptedMatch::onConnectionRestored()
{
	if (!s_isPlayerDropped)
		forget();
}

void InterruptedMatch::onPlayerDropped()
{
	s_isPlayerDropped = TRUE;
}

void InterruptedMatch::update()
{
	if (s_isSaveQueued)
	{
		s_isSaveQueued = FALSE;
		save();
	}

	if (TheGameLogic->isInMultiplayerGame() && TheGameLogic->getFrame() > s_saveFrame + MAX_SECONDS_AFTER_SAVE * LOGICFRAMES_PER_SECOND)
		forget();
}

void InterruptedMatch::returnToLobby()
{
	if (s_savePath.isEmpty() || s_hostIP == 0 || TheLAN->GetMyGame() != nullptr)
		return;

	if (s_isHost)
	{
		setPlayerName();
		TheLAN->RequestGameCreate(UnicodeString::TheEmptyString, FALSE);
	}
	else
	{
		joinHost();
	}
}

AsciiString InterruptedMatch::takeSaveForNewLobby()
{
	const AsciiString savePath = s_isHost ? s_savePath : AsciiString::TheEmptyString;
	forget();
	return savePath;
}

Bool InterruptedMatch::isOnlineMatch()
{
	return s_hostIP == 0 && s_savePath.isNotEmpty();
}

void InterruptedMatch::forget()
{
	s_isPlayerDropped = FALSE;
	s_isWaitingForHost = FALSE;
	s_savePath.clear();
}
