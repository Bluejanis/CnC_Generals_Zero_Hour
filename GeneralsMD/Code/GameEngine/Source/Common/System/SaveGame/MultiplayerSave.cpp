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

#include "Common/MultiplayerSave.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#include "Common/GameEngine.h"
#include "Common/GameState.h"
#include "Common/GlobalData.h"
#include "Common/LocalFileSystem.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/MapUtil.h"
#include "GameClient/MessageBox.h"
#include "GameClient/Shell.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/LANAPICallbacks.h"
#include "GameNetwork/LANGameInfo.h"
#include "GameNetwork/NetworkInterface.h"
#if defined(SAGE_USE_NGMP)
#include "GameNetwork/GeneralsOnline/NGMPGame.h"
#endif

namespace
{
// This is not translated, because all players of a lobby must see the same name.
const char *const DISPLAY_NAME_PREFIX = "Save: ";
constexpr Int MAX_DISPLAYED_DESCRIPTION_LENGTH = 40;

AsciiString s_queuedFilePath;
GameMode s_networkGameMode = GAME_NONE;
Bool s_isLoading = FALSE;

// The name comes from another machine, so it must not be able to point to another directory.
AsciiString getSafeFileName(const AsciiString &announcedFileName, UnsignedInt crc)
{
	AsciiString name = TheGameState->getMapLeafName(announcedFileName);
	Bool isSafe = name.getLength() > 4 && name.getLength() < 100 && name.endsWithNoCase(".sav") && name.getCharAt(0) != '.';
	for (Int i = 0; i < name.getLength(); ++i)
	{
		const char c = name.getCharAt(i);
		isSafe = isSafe && (isalnum(static_cast<unsigned char>(c)) || strchr("-_. ()", c) != nullptr);
	}
	if (!isSafe)
		name.format("multiplayer_%08X.sav", crc);
	return name;
}

UnicodeString getPlayerNames(const MultiplayerSaveInfo &info)
{
	UnicodeString names;
	Int aiPlayers = 0;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const MultiplayerSaveInfo::Slot &slot = info.slots[i];
		if (slot.state == SLOT_PLAYER)
		{
			if (!names.isEmpty())
				names.concat(L", ");
			names.concat(slot.name);
		}
		else if (slot.state != SLOT_OPEN && slot.state != SLOT_CLOSED)
		{
			++aiPlayers;
		}
	}
	if (aiPlayers > 0)
	{
		UnicodeString text;
		text.format(L" + %d AI", aiPlayers);
		names.concat(text);
	}
	return names;
}

UnicodeString getListText(const MultiplayerSaveInfo &info)
{
	SYSTEMTIME time = {};
	time.wYear = info.date.year;
	time.wMonth = info.date.month;
	time.wDayOfWeek = info.date.dayOfWeek;
	time.wDay = info.date.day;
	time.wHour = info.date.hour;
	time.wMinute = info.date.minute;
	time.wSecond = info.date.second;

	UnicodeString text;
	text.format(L"%ls %ls  %ls  (%ls)", getUnicodeDateBuffer(time).str(), getUnicodeTimeBuffer(time).str(),
		info.description.str(), getPlayerNames(info).str());
	return text;
}

void abortNetworkGame()
{
	if (TheGameLogic->isInGame())
		TheGameLogic->clearGameData(FALSE);
	TheGameEngine->reset();

	delete TheNetwork;
	TheNetwork = nullptr;

	if (TheGlobalData->m_headless)
		return;

	TheShell->showShell(TRUE);
	MessageBoxOk(
		TheGameText->FETCH_OR_SUBSTITUTE("GUI:SaveGameLoadFailedTitle", L"CANNOT LOAD SAVE"),
		TheGameText->FETCH_OR_SUBSTITUTE("GUI:SaveGameLoadFailed", L"The saved game file could not be opened or is invalid."),
		nullptr);
}
} // namespace

Int MultiplayerSaveInfo::getPlayerCount() const
{
	Int count = 0;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (slots[i].state != SLOT_OPEN && slots[i].state != SLOT_CLOSED)
			++count;
	}
	return count;
}

Int MultiplayerSaveInfo::getNeededHumanCount() const
{
	Int count = 0;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (slots[i].needsPlayer())
			++count;
	}
	return count;
}

Bool MultiplayerSave::isSaveFile(const AsciiString &mapPath)
{
	return mapPath.endsWithNoCase(".sav") && TheGameState->isInSaveDirectory(mapPath);
}

Bool MultiplayerSave::isPortableSavePath(const AsciiString &portableMapPath)
{
	return portableMapPath.startsWithNoCase("Save") && portableMapPath.endsWithNoCase(".sav");
}

UnicodeString MultiplayerSave::getDisplayName(const MultiplayerSaveInfo &info, UnsignedInt crc)
{
	UnicodeString description = info.description;
	if (description.getLength() > MAX_DISPLAYED_DESCRIPTION_LENGTH)
		description.truncateTo(MAX_DISPLAYED_DESCRIPTION_LENGTH);

	UnicodeString name;
	name.format(L"%hs%ls (%d) [%08X]", DISPLAY_NAME_PREFIX, description.str(), info.getPlayerCount(), crc);
	return name;
}

Bool MultiplayerSave::isDisplayName(const AsciiString &mapName)
{
	return mapName.startsWith(DISPLAY_NAME_PREFIX);
}

UnsignedInt MultiplayerSave::getCRCFromDisplayName(const AsciiString &mapName)
{
	UnsignedInt crc = 0;
	const char *checksum = strrchr(mapName.str(), '[');
	if (!isDisplayName(mapName) || checksum == nullptr || sscanf(checksum, "[%8X]", &crc) != 1)
		return 0;
	return crc;
}

AsciiString MultiplayerSave::findFile(const AsciiString &announcedFileName, UnsignedInt crc)
{
	for (MapCache::const_iterator it = TheMapCache->begin(); it != TheMapCache->end(); ++it)
	{
		if (it->second.m_savedMatch && it->second.m_CRC == crc)
			return it->second.m_fileName;
	}

	const AsciiString fileName = getSafeFileName(announcedFileName, crc);
	AsciiString path = TheGameState->getFilePathInSaveDirectory(fileName);
	for (Int i = 1; TheLocalFileSystem->doesFileExist(path.str()); ++i)
	{
		AsciiString newName = fileName;
		newName.truncateBy(4);
		AsciiString suffix;
		suffix.format("_%d.sav", i);
		newName.concat(suffix);
		path = TheGameState->getFilePathInSaveDirectory(newName);
	}
	return path;
}

void MultiplayerSave::populateListbox(GameWindow *listbox, const AsciiString &selectedMap)
{
	typedef MapCache::const_iterator Entry;
	std::vector<Entry> saves;
	for (Entry it = TheMapCache->begin(); it != TheMapCache->end(); ++it)
	{
		if (it->second.m_savedMatch)
			saves.push_back(it);
	}
	std::sort(saves.begin(), saves.end(), [](const Entry &a, const Entry &b) {
		SaveDate dateA = a->second.m_savedMatch->date;
		SaveDate dateB = b->second.m_savedMatch->date;
		return dateA.isNewerThan(&dateB);
	});

	GadgetListBoxReset(listbox);
	if (GadgetListBoxGetListLength(listbox) <= static_cast<Int>(saves.size()))
		GadgetListBoxSetListLength(listbox, static_cast<Int>(saves.size()) + 1);

	const MapMetaData *selected = TheMapCache->findMap(selectedMap);
	const Int textColumn = GadgetListBoxGetNumColumns(listbox) - 1;
	Int selectedRow = saves.empty() ? -1 : 0;
	for (const Entry &save : saves)
	{
		const Int row = GadgetListBoxAddEntryText(
			listbox, getListText(*save->second.m_savedMatch), GameMakeColor(255, 255, 255, 255), -1, textColumn);
		GadgetListBoxSetItemData(listbox, (void *)save->first.str(), row);
		if (selected == &save->second)
			selectedRow = row;
	}
	GadgetListBoxSetSelected(listbox, selectedRow);
}

Bool MultiplayerSave::readInfo(const AsciiString &filePath, MultiplayerSaveInfo &info)
{
	return TheGameState->getMultiplayerSaveInfoFromFile(filePath, info);
}

Bool MultiplayerSave::findSlots(const MultiplayerSaveInfo &info, const GameInfo &lobby, SlotAssignment &assignment)
{
	Bool isTaken[MAX_SLOTS] = {};
	Int humans = 0;

	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		assignment.lobbySlots[i] = -1;
		if (lobby.getConstSlot(i)->isHuman())
			++humans;
	}

	if (humans != info.getNeededHumanCount())
		return FALSE;

	// Players with the same name as in the saved match get their own slot back. All others, for example players who changed
	// their name, fill the remaining slots in order.
	for (Int pass = 0; pass < 2; ++pass)
	{
		for (Int saved = 0; saved < MAX_SLOTS; ++saved)
		{
			if (!info.slots[saved].needsPlayer() || assignment.lobbySlots[saved] >= 0)
				continue;

			for (Int i = 0; i < MAX_SLOTS; ++i)
			{
				const GameSlot *slot = lobby.getConstSlot(i);
				if (!slot->isHuman() || isTaken[i])
					continue;
				if (pass == 0 && slot->getName().compare(info.slots[saved].name) != 0)
					continue;

				assignment.lobbySlots[saved] = i;
				isTaken[i] = TRUE;
				break;
			}
		}
	}
	return TRUE;
}

UnicodeString MultiplayerSave::getTransferStartedText()
{
	return TheGameText->FETCH_OR_SUBSTITUTE("GUI:MultiplayerSaveTransferStarted", L"Copying the saved match from the host...");
}

UnicodeString MultiplayerSave::getTransferFinishedText()
{
	return TheGameText->FETCH_OR_SUBSTITUTE("GUI:MultiplayerSaveTransferFinished", L"The saved match is ready.");
}

UnicodeString MultiplayerSave::getTransferFailedText()
{
	return TheGameText->FETCH_OR_SUBSTITUTE("GUI:MultiplayerSaveTransferFailed",
		L"The saved match could not be copied from the host.");
}

UnicodeString MultiplayerSave::getTransferProblem(const GameInfo &lobby)
{
	UnicodeString names;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const GameSlot *slot = lobby.getConstSlot(i);
		if (!slot->isHuman() || slot->hasMap() || i == lobby.getLocalSlotNum())
			continue;
		// Players can only accept when they have the save.
		if (slot->isAccepted())
			continue;
		if (!names.isEmpty())
			names.concat(L", ");
		names.concat(slot->getName());
	}
	if (names.isEmpty())
		return UnicodeString::TheEmptyString;

	return TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:MultiplayerSaveStillCopying",
		L"The save is still being copied to: %ls", names.str());
}

UnicodeString MultiplayerSave::getStartProblem(const GameInfo &lobby)
{
	if (!isSaveFile(lobby.getMap()))
		return UnicodeString::TheEmptyString;

	MultiplayerSaveInfo info;
	if (!readInfo(lobby.getMap(), info))
		return TheGameText->FETCH_OR_SUBSTITUTE("GUI:SaveGameLoadFailed", L"The saved game file could not be opened or is invalid.");

	SlotAssignment assignment;
	if (findSlots(info, lobby, assignment))
		return getTransferProblem(lobby);

	UnicodeString names;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (!info.slots[i].needsPlayer())
			continue;
		if (!names.isEmpty())
			names.concat(L", ");
		names.concat(info.slots[i].name);
	}
	return TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:MultiplayerSaveNeedsPlayers",
		L"The saved match needs %d human player(s), it was played by: %ls", info.getNeededHumanCount(), names.str());
}

template <typename Slot, typename Game>
Bool MultiplayerSave::assignSlotsOfGame(Game &game)
{
	MultiplayerSaveInfo info;
	SlotAssignment assignment;
	if (!readInfo(game.getMap(), info) || !findSlots(info, game, assignment))
		return FALSE;

	Slot lobbySlots[MAX_SLOTS];
	for (Int i = 0; i < MAX_SLOTS; ++i)
		lobbySlots[i] = *static_cast<Slot *>(game.getSlot(i));

	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		Slot &slot = *static_cast<Slot *>(game.getSlot(i));
		if (assignment.lobbySlots[i] >= 0)
		{
			slot = lobbySlots[assignment.lobbySlots[i]];
		}
		else
		{
			// AI players and players who had left the match have no connection. They are added while loading the save.
			slot = Slot();
			slot.setState(SLOT_CLOSED);
		}
	}
	return TRUE;
}

Bool MultiplayerSave::assignSlots(LANGameInfo &game)
{
	return assignSlotsOfGame<LANGameSlot>(game);
}

#if defined(SAGE_USE_NGMP)
Bool MultiplayerSave::assignSlots(NGMPGame &game)
{
	if (!assignSlotsOfGame<NGMPGameSlot>(game))
		return FALSE;

	// The online transport uses the slot number as address.
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		GameSlot *slot = game.getSlot(i);
		if (slot->isHuman())
			slot->setIP(i);
	}
	return TRUE;
}
#endif

void MultiplayerSave::queueNetworkLoad(const AsciiString &filePath, GameMode gameMode)
{
	s_queuedFilePath = filePath;
	s_networkGameMode = gameMode;
}

Bool MultiplayerSave::isLoadingNetworkGame()
{
	return s_isLoading;
}

void MultiplayerSave::loadQueuedNetworkGame()
{
	if (s_queuedFilePath.isEmpty())
		return;

	AvailableGameInfo gameInfo;
	gameInfo.filename = s_queuedFilePath;
	gameInfo.next = nullptr;
	gameInfo.prev = nullptr;
	s_queuedFilePath.clear();

	// The other players can have stopped the match in the meantime.
	if (TheNetwork == nullptr)
		return;

	Bool isLoaded = FALSE;
	s_isLoading = TRUE;
	try
	{
		TheGameState->getSaveGameInfoFromFile(gameInfo.filename, &gameInfo.saveGameInfo);

		// The engine reset during loading deletes the network of a multiplayer game, so this must not be one yet.
		TheGameLogic->prepareNewGame(GAME_SINGLE_PLAYER, DIFFICULTY_NORMAL, 0);
		isLoaded = TheGameState->loadGame(gameInfo) == SC_OK;
	}
	catch (...)
	{
		// The save format throws different types, all of them mean that the file is not usable.
	}
	s_isLoading = FALSE;

	if (isLoaded)
		TheGameLogic->startLoadedNetworkGame();
	else
		abortNetworkGame();
}

void MultiplayerSave::continueAsNetworkGame(const GameInfo &savedGame)
{
	GameInfo *lobbyGame = nullptr;
	if (s_networkGameMode == GAME_LAN && TheLAN)
		lobbyGame = TheLAN->GetMyGame();
#if defined(SAGE_USE_NGMP)
	if (s_networkGameMode == GAME_INTERNET)
		lobbyGame = TheNGMPGame;
#endif
	if (lobbyGame == nullptr)
		throw SC_INVALID_DATA;

	GameInfo &networkGame = *lobbyGame;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		GameSlot &slot = *networkGame.getSlot(i);
		const GameSlot connection = slot;

		// This keeps the data of derived classes, for example the online user of a slot.
		slot = *savedGame.getConstSlot(i);

		if (connection.isHuman())
		{
			slot.setName(connection.getName());
			slot.setIP(connection.getIP());
			slot.setPort(connection.getPort());
			slot.setNATBehavior(connection.getNATBehavior());
			slot.setAccept();
			slot.setMapAvailability(TRUE);
		}
		else if (slot.isHuman())
		{
			// Frame 0 means that the player is still in the match.
			slot.setLastFrameInGame(1);
		}
	}

	networkGame.setSuperweaponRestriction(savedGame.getSuperweaponRestriction());
	networkGame.setStartingCash(savedGame.getStartingCash());

	// The save was the map of the lobby. From now on the match needs its real map, for example for the next save.
	networkGame.setMap(savedGame.getMap());
	networkGame.setMapCRC(savedGame.getMapCRC());
	networkGame.setMapSize(savedGame.getMapSize());

	TheGameLogic->setGameMode(s_networkGameMode);
}
