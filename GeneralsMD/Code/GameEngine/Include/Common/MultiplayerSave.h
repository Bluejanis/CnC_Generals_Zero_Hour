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
#include "Common/GameCommon.h"
#include "Common/GameState.h"
#include "Common/UnicodeString.h"
#include "GameLogic/GameMode.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/NetworkDefs.h"

class GameWindow;
class LANGameInfo;
class NGMPGame;

// GeneralsX @feature Bluejanis 15/12/2026
// Continues a saved multiplayer match with the players of a network lobby.
//
// The save file is the "map" of the lobby. Because of that the existing map checks of the lobby make sure that all players
// have the same file, and SaveTransfer copies it to the players that do not have it. When the match starts, each player gets
// the slot back that he had in the saved match. All other settings of the lobby are ignored, they come from the save.

// What a lobby needs to know about a save, without loading it.
struct MultiplayerSaveInfo
{
	struct Slot
	{
		Slot() : state(SLOT_CLOSED), isConnected(FALSE) {}

		Bool needsPlayer() const { return state == SLOT_PLAYER && isConnected; }

		SlotState state;
		UnicodeString name;
		Bool isConnected;				///< FALSE for human players that had already left the match
	};

	Int getPlayerCount() const;				///< Number of players in the match, human and AI
	Int getNeededHumanCount() const;	///< Number of human players that must be in the lobby

	Slot slots[MAX_SLOTS];
	AsciiString mapName;					///< Portable name of the original map
	UnicodeString description;
	SaveDate date;
};

class MultiplayerSave
{
public:

	// The slot of the lobby that takes over each slot of the saved match, or -1.
	struct SlotAssignment
	{
		Int lobbySlots[MAX_SLOTS];
	};

	static Bool isSaveFile(const AsciiString &mapPath);
	static Bool isPortableSavePath(const AsciiString &portableMapPath);

	// The online lobby only transfers this name. It contains the checksum of the file, so that equal names mean equal files.
	static UnicodeString getDisplayName(const MultiplayerSaveInfo &info, UnsignedInt crc);
	static Bool isDisplayName(const AsciiString &mapName);
	static UnsignedInt getCRCFromDisplayName(const AsciiString &mapName);	///< Returns 0 if there is none

	// Returns the path of the local file with this checksum, no matter how it is called. If there is none, returns the path
	// that the file gets when it is copied from the host. No other file exists at that path.
	static AsciiString findFile(const AsciiString &announcedFileName, UnsignedInt crc);

	// Fills a listbox with all saved matches, the newest first. The item data are the map names, like in the map lists.
	static void populateListbox(GameWindow *listbox, const AsciiString &selectedMap);

	// Returns false if the file cannot be read or is not a multiplayer save.
	static Bool readInfo(const AsciiString &filePath, MultiplayerSaveInfo &info);

	static UnicodeString getTransferStartedText();
	static UnicodeString getTransferFinishedText();
	static UnicodeString getTransferFailedText();

	// Returns an empty text if the lobby can start, otherwise the reason why it cannot.
	// Lobbies that did not select a save can always start.
	static UnicodeString getStartProblem(const GameInfo &lobby);

	// Moves the players to their slots in the saved match. Call this before the network connections are created.
	// All machines get the same result, because they have the same save and the same lobby.
	static Bool assignSlots(LANGameInfo &game);
#if defined(SAGE_USE_NGMP)
	static Bool assignSlots(NGMPGame &game);
#endif

	// Loads the save at the beginning of the next engine update.
	static void queueNetworkLoad(const AsciiString &filePath, GameMode gameMode);
	static Bool isLoadingNetworkGame();
	static void loadQueuedNetworkGame();

	// Copies the settings of the saved match to the game of the lobby, but keeps the connection data of the players.
	static void continueAsNetworkGame(const GameInfo &savedGame);

private:
	static UnicodeString getTransferProblem(const GameInfo &lobby);
	static Bool findSlots(const MultiplayerSaveInfo &info, const GameInfo &lobby, SlotAssignment &assignment);

	template <typename Slot, typename Game>
	static Bool assignSlotsOfGame(Game &game);
};
