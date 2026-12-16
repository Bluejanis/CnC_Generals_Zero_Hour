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
#pragma once

#include "Common/AsciiString.h"

class LANGameInfo;

// GeneralsX @feature Bluejanis 15/12/2026
// Saves a multiplayer match when the connection to a player is lost, and brings the players of a LAN match back together:
// after the score screen, the host gets a lobby with this save and the other players join it.
class InterruptedMatch
{
public:

	static void onLANMatchStart(LANGameInfo &lobby);
	static void onOnlineMatchStart();

	// From the network of the match
	static void onConnectionLost();
	static void onConnectionRestored();
	static void onPlayerDropped();

	static void update();												///< At the beginning of each engine update
	static void returnToLobby();								///< In each update of the LAN menu while no lobby is open
	static AsciiString takeSaveForNewLobby();		///< Returns an empty path if the lobby does not continue a match
	static Bool isOnlineMatch();								///< True after an interrupted online match, until forget()
	static void forget();
};
