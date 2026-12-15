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

#include "Common/SaveGameSyncTest.h"

#include "Common/GameState.h"
#include "Common/GlobalData.h"
#include "Common/MessageStream.h"
#include "Common/MultiplayerSave.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "Common/ThingTemplate.h"
#include "GameClient/GameClient.h"
#include "GameClient/MapUtil.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/LANAPICallbacks.h"
#include "GameNetwork/NetworkInterface.h"
#include "GameNetwork/networkutil.h"

namespace
{
void printChecksum()
{
	const Player *localPlayer = ThePlayerList->getLocalPlayer();
	printf("SYNC frame=%u crc=%08X random=%08X objects=%u\n",
		TheGameLogic->getFrame(),
		TheGameLogic->getCRC(CRC_RECALC),
		GetGameLogicRandomSeedCRC(),
		TheGameLogic->getObjectCount());
	// The local player differs between machines, so it is not part of the compared line.
	if (localPlayer)
		printf("LOCAL player=%d\n", localPlayer->getPlayerIndex());
	fflush(stdout);
}

// Skips the LAN lobby: the match is created directly from the command line, in the same way on all machines.
class SyncTestLan : public LANAPI
{
public:
	SyncTestLan(UnsignedInt localIP, const UnicodeString &localName)
	{
		m_localIP = localIP;
		m_name = localName;
		m_inLobby = FALSE;
		m_isInLANMenu = FALSE;
	}

	void setGame(LANGameInfo *game) { m_currentGame = game; }

	virtual void OnPlayerLeave(UnicodeString player) override {}
	virtual void OnChat(UnicodeString player, UnsignedInt ip, UnicodeString message, ChatType format) override
	{
		printf("CHAT %ls\n", message.str());
	}
};

AsciiString getTestMapPath()
{
	const AsciiString &name = TheGlobalData->m_syncTestNetMap;
	return name.endsWithNoCase(".sav") ? TheGameState->getFilePathInSaveDirectory(name) : name;
}

// A player of a LAN lobby, without the menus.
class SyncTestLobby : public SyncTestLan
{
public:
	SyncTestLobby(UnsignedInt localIP, const UnicodeString &localName) : SyncTestLan(localIP, localName) {}

	virtual void OnGameList(LANGameInfo *gameList) override {}
	virtual void OnPlayerList(LANPlayer *playerList) override {}
	virtual void OnHostLeave() override { printf("The host left\n"); }

	virtual void OnGameCreate(ReturnType result) override
	{
		const MapMetaData *map = TheMapCache->findMap(getTestMapPath());
		if (result != RET_OK || map == nullptr)
		{
			printf("Cannot create the game\n");
			return;
		}
		m_currentGame->setMap(map->m_fileName);
		m_currentGame->setMapCRC(map->m_CRC);
		m_currentGame->setMapSize(map->m_filesize);
		m_currentGame->adjustSlotsForMap();
		RequestGameOptions(GenerateGameOptionsString(), TRUE);
		printf("Hosting \"%ls\"\n", map->m_displayName.str());
	}

	virtual void OnGameJoin(ReturnType result, LANGameInfo *game) override
	{
		printf("Join: %ls\n", result == RET_OK ? L"ok" : getErrorStringFromReturnType(result).str());
		if (result != RET_OK)
			return;
		m_currentGame->setMapCRC(m_currentGame->getMapCRC()); // force a recheck of if we have the map
		m_currentGame->setMapSize(m_currentGame->getMapSize());
		RequestHasMap();
	}

	void updateHost()
	{
		UnicodeString problem = MultiplayerSave::getStartProblem(*m_currentGame);
		Int humans = 0;
		for (Int i = 0; i < MAX_SLOTS; ++i)
		{
			const GameSlot *slot = m_currentGame->getConstSlot(i);
			if (!slot->isHuman())
				continue;
			++humans;
			if (i > 0 && !slot->isAccepted() && problem.isEmpty())
				problem = L"Not everyone has accepted";
		}
		if (humans < 2)
			problem = L"Waiting for players";

		if (problem.compare(m_lastProblem) != 0)
			printf("Start: %ls\n", problem.isEmpty() ? L"ok" : problem.str());
		m_lastProblem = problem;
		if (problem.isEmpty())
			RequestGameStart();
	}

	void updateGuest(UnsignedInt hostIP)
	{
		const UnsignedInt now = timeGetTime();
		if (now - m_lastRequest < 1000)
			return;
		m_lastRequest = now;

		if (m_currentGame == nullptr)
		{
			if (m_pendingAction == ACT_NONE)
				RequestGameJoinDirectConnect(hostIP);
			return;
		}
		const GameSlot *slot = m_currentGame->getConstSlot(m_currentGame->getLocalSlotNum());
		if (slot->hasMap() && !slot->isAccepted())
		{
			printf("Accepting \"%s\"\n", m_currentGame->getMap().str());
			RequestAccept();
		}
	}

private:
	UnicodeString m_lastProblem;
	UnsignedInt m_lastRequest = 0;
};

struct TestPlayer
{
	UnicodeString name;
	UnsignedInt ip;
	Bool isAI;
};

// Format: "Anna@10.0.0.1,ai,Ben@10.0.0.2"
std::vector<TestPlayer> parseTestPlayers(AsciiString text)
{
	std::vector<TestPlayer> players;
	AsciiString entry;
	while (text.nextToken(&entry, ",") && players.size() < MAX_SLOTS)
	{
		TestPlayer player;
		AsciiString name;
		player.isAI = entry.compareNoCase("ai") == 0;
		player.ip = 0;
		if (!player.isAI)
		{
			entry.nextToken(&name, "@");
			player.name.translate(name);
			player.ip = ResolveIP(entry.str() + 1);
		}
		players.push_back(player);
	}
	return players;
}

Bool fillNetworkGame(LANGameInfo &game, const std::vector<TestPlayer> &players)
{
	TheMapCache->updateCache();
	const AsciiString mapPath = getTestMapPath();
	const MapMetaData *map = TheMapCache->findMap(mapPath);
	if (map == nullptr)
	{
		printf("Cannot find map \"%s\"\n", mapPath.str());
		return FALSE;
	}
	printf("Map \"%ls\"\n", map->m_displayName.str());

	game.enterGame();
	game.setSeed(12345);
	game.setMap(map->m_fileName);
	game.setMapCRC(map->m_CRC);
	game.setMapSize(map->m_filesize);
	for (size_t i = 0; i < players.size(); ++i)
	{
		LANGameSlot slot;
		if (players[i].isAI)
		{
			slot.setState(SLOT_MED_AI);
		}
		else
		{
			slot.setState(SLOT_PLAYER, players[i].name);
			slot.setIP(players[i].ip);
			slot.setPort(NETWORK_BASE_PORT_NUMBER);
		}
		slot.setAccept();
		slot.setMapAvailability(TRUE);
		game.setSlot(i, slot);
	}

	// All players of a real lobby except the host only know the game from this text.
	const AsciiString options = GameInfoToAsciiString(&game);
	printf("Options %s\n", options.str());
	if (!ParseAsciiStringToGameInfo(&game, options))
	{
		printf("Cannot parse the game options\n");
		return FALSE;
	}

	const UnicodeString problem = MultiplayerSave::getStartProblem(game);
	if (!problem.isEmpty())
	{
		printf("Cannot start: %ls\n", problem.str());
		return FALSE;
	}
	return TRUE;
}

struct OwnObjects
{
	OwnObjects() : commandCenter(nullptr), dozer(nullptr) {}

	std::vector<ObjectID> movable;
	Object *commandCenter;
	Object *dozer;
};

void collectOwnObject(Object *object, void *userData)
{
	constexpr size_t MAX_MOVED_OBJECTS = 10;
	OwnObjects &own = *static_cast<OwnObjects *>(userData);
	if (object->isEffectivelyDead())
		return;

	if (object->isKindOf(KINDOF_COMMANDCENTER))
		own.commandCenter = object;
	if (object->isKindOf(KINDOF_DOZER))
		own.dozer = object;
	const Bool isMovable = object->isKindOf(KINDOF_VEHICLE) || object->isKindOf(KINDOF_INFANTRY);
	if (isMovable && own.movable.size() < MAX_MOVED_OBJECTS)
		own.movable.push_back(object->getID());
}

void selectObjects(const std::vector<ObjectID> &ids)
{
	GameMessage *message = TheMessageStream->appendMessage(GameMessage::MSG_CREATE_SELECTED_GROUP_NO_SOUND);
	message->appendBooleanArgument(TRUE);
	for (size_t i = 0; i < ids.size(); ++i)
		message->appendObjectIDArgument(ids[i]);
}

// Builds another dozer and sends all units to a random place.
void giveOrders()
{
	Player *player = ThePlayerList->getLocalPlayer();
	if (player == nullptr || !player->isPlayerActive())
		return;

	OwnObjects own;
	player->iterateObjects(collectOwnObject, &own);

	ProductionUpdateInterface *production = own.commandCenter ? own.commandCenter->getProductionUpdateInterface() : nullptr;
	if (production && own.dozer)
	{
		selectObjects(std::vector<ObjectID>(1, own.commandCenter->getID()));
		GameMessage *message = TheMessageStream->appendMessage(GameMessage::MSG_QUEUE_UNIT_CREATE);
		message->appendIntegerArgument(own.dozer->getTemplate()->getTemplateID());
		message->appendIntegerArgument(production->requestUniqueUnitID());
	}

	if (!own.movable.empty())
	{
		Region3D extent;
		TheTerrainLogic->getExtent(&extent);
		Coord3D target;
		target.x = GameClientRandomValueReal(extent.lo.x, extent.hi.x);
		target.y = GameClientRandomValueReal(extent.lo.y, extent.hi.y);
		target.z = TheTerrainLogic->getGroundHeight(target.x, target.y);

		selectObjects(own.movable);
		TheMessageStream->appendMessage(GameMessage::MSG_DO_MOVETO)->appendLocationArgument(target);
	}
	printf("ORDERS frame=%u units=%u money=%u\n", TheGameLogic->getFrame(), static_cast<UnsignedInt>(own.movable.size()),
		player->getMoney()->countMoney());
}

int playNetworkGame()
{
	const UnsignedInt ORDER_INTERVAL = 4 * LOGICFRAMES_PER_SECOND;
	constexpr UnsignedInt STALL_TIMEOUT_MS = 90 * 1000;
	constexpr UnsignedInt FAREWELL_MS = 2 * 1000;

	UnsignedInt endFrame = 0;
	UnsignedInt lastProgress = timeGetTime();
	while (endFrame == 0 || TheGameLogic->getFrame() < endFrame)
	{
		TheMessageStream->propagateMessages();
		MultiplayerSave::loadQueuedNetworkGame();
		if (TheNetwork == nullptr)
		{
			printf("The network game was stopped\n");
			return 1;
		}

		TheNetwork->UPDATE();
		if (TheNetwork->isFrameDataReady())
		{
			const UnsignedInt frame = TheGameLogic->getFrame();
			TheGameLogic->UPDATE();
			TheGameClient->updateHeadless();

			if (TheNetwork->sawCRCMismatch())
			{
				printf("MISMATCH frame=%u\n", TheGameLogic->getFrame());
				return 1;
			}
			if (TheGameLogic->isInMultiplayerGame() && TheGameLogic->getFrame() != frame)
			{
				lastProgress = timeGetTime();
				if (endFrame == 0)
				{
					endFrame = TheGameLogic->getFrame() + TheGlobalData->m_syncTestFrames;
					printf("Playing as slot %d\n", TheGameInfo->getLocalSlotNum());
				}
				if (TheGameLogic->getFrame() % LOGICFRAMES_PER_SECOND == 0)
					printChecksum();
				if (TheGameLogic->getFrame() % ORDER_INTERVAL == 0)
					giveOrders();
				if (!SaveGameSyncTest::onReplayFrameSimulated())
					return 1;
			}
		}
		else
		{
			Sleep(1);
		}

		if (timeGetTime() - lastProgress > STALL_TIMEOUT_MS)
		{
			printf("The game stopped at frame %u\n", TheGameLogic->getFrame());
			return 1;
		}
	}

	// Leave like in the quit menu, because the other players may continue. The network sends this without another logic frame.
	TheMessageStream->appendMessage(GameMessage::MSG_SELF_DESTRUCT)->appendBooleanArgument(TRUE);
	TheMessageStream->appendMessage(GameMessage::MSG_CLEAR_GAME_DATA);
	const UnsignedInt farewell = timeGetTime();
	while (timeGetTime() - farewell < FAREWELL_MS)
	{
		TheMessageStream->propagateMessages();
		TheNetwork->UPDATE();
		Sleep(10);
	}
	printf("Finished at frame %u\n", TheGameLogic->getFrame());
	return 0;
}
} // namespace

Bool SaveGameSyncTest::onReplayFrameSimulated()
{
	if (TheGlobalData->m_syncTestSaveFrame == 0 || TheGameLogic->getFrame() != TheGlobalData->m_syncTestSaveFrame)
		return TRUE;

	const SaveResult result = TheGameState->saveGame(TheGlobalData->m_syncTestSaveName, L"Sync test", SAVE_FILE_TYPE_NORMAL);
	printf("Saved frame %u to \"%s\": %s\n", TheGameLogic->getFrame(), TheGlobalData->m_syncTestSaveName.str(),
		result.saveCode == SC_OK ? "ok" : "FAILED");
	printChecksum();
	return result.saveCode == SC_OK;
}

Bool SaveGameSyncTest::isLoadRequested()
{
	return TheGlobalData->m_headless && TheGlobalData->m_syncTestLoadName.isNotEmpty();
}

int SaveGameSyncTest::runLoadedSave()
{
	AvailableGameInfo gameInfo;
	gameInfo.filename = TheGlobalData->m_syncTestLoadName;
	gameInfo.next = nullptr;
	gameInfo.prev = nullptr;

	if (!TheGameState->doesSaveGameExist(gameInfo.filename))
	{
		printf("Cannot find save \"%s\"\n", gameInfo.filename.str());
		return 1;
	}

	if (TheGameLogic->isInGame())
		TheGameLogic->clearGameData(FALSE);

	TheGameState->getSaveGameInfoFromFile(gameInfo.filename, &gameInfo.saveGameInfo);
	TheGameLogic->prepareNewGame(GAME_SINGLE_PLAYER, DIFFICULTY_NORMAL, 0);
	if (TheGameState->loadGame(gameInfo) != SC_OK)
	{
		printf("Cannot load save \"%s\"\n", gameInfo.filename.str());
		return 1;
	}

	// Replays often have only one human player. Any other player can be the local one here, because that must not matter.
	if (TheGlobalData->m_syncTestLocalSlot >= 0)
	{
		if (Player *player = ThePlayerList->getPlayerFromSlotIndex(TheGlobalData->m_syncTestLocalSlot))
			ThePlayerList->setLocalPlayer(player);
	}

	printf("Loaded save \"%s\"\n", gameInfo.filename.str());
	printChecksum();

	const UnsignedInt checksumInterval = LOGICFRAMES_PER_SECOND;
	const UnsignedInt endFrame = TheGameLogic->getFrame() + TheGlobalData->m_syncTestFrames;
	while (TheGameLogic->getFrame() < endFrame)
	{
		const UnsignedInt frame = TheGameLogic->getFrame();

		TheGameClient->updateHeadless();
		TheGameLogic->UPDATE();

		// Nothing handles client messages here, so do not let them pile up.
		TheMessageStream->reset();

		if (TheGameLogic->getFrame() == frame)
		{
			printf("The game stopped at frame %u\n", frame);
			return 1;
		}
		if (TheGameLogic->getFrame() % checksumInterval == 0)
			printChecksum();
	}
	return 0;
}

Bool SaveGameSyncTest::isNetworkGameRequested()
{
	return TheGlobalData->m_headless && TheGlobalData->m_syncTestNetMap.isNotEmpty();
}

static int runLobbyGame(const TestPlayer &player)
{
	constexpr UnsignedInt LOBBY_TIMEOUT_MS = 180 * 1000;
	const UnsignedInt hostIP = ResolveIP(TheGlobalData->m_syncTestLobbyHost);

	TheMapCache->updateCache();
	SyncTestLobby *lobby = NEW SyncTestLobby(player.ip, player.name);
	TheLAN = lobby;
	lobby->init();
	if (player.ip == hostIP)
		lobby->RequestGameCreate(UnicodeString::TheEmptyString, TRUE);

	const UnsignedInt startTime = timeGetTime();
	while (TheNetwork == nullptr && timeGetTime() - startTime < LOBBY_TIMEOUT_MS)
	{
		lobby->update();
		if (TheNetwork == nullptr)
		{
			if (player.ip == hostIP)
				lobby->updateHost();
			else
				lobby->updateGuest(hostIP);
		}
		Sleep(10);
		fflush(stdout);
	}

	int exitCode = 1;
	if (TheNetwork != nullptr)
		exitCode = playNetworkGame();
	else
		printf("The match did not start\n");
	fflush(stdout);

	delete TheNetwork;
	TheNetwork = nullptr;
	TheGameInfo = nullptr;
	delete TheLAN;
	TheLAN = nullptr;
	return exitCode;
}

int SaveGameSyncTest::runNetworkGame()
{
	const std::vector<TestPlayer> players = parseTestPlayers(TheGlobalData->m_syncTestNetPlayers);
	if (TheGlobalData->m_syncTestLobbyHost.isNotEmpty() && !players.empty())
		return runLobbyGame(players[0]);

	const Int localIndex = TheGlobalData->m_syncTestLocalSlot;
	if (localIndex < 0 || localIndex >= static_cast<Int>(players.size()) || players[localIndex].isAI)
	{
		printf("-syncTestSlot must be the position of a human player in -syncTestNet\n");
		return 1;
	}

	SyncTestLan *lan = NEW SyncTestLan(players[localIndex].ip, players[localIndex].name);
	TheLAN = lan;
	LANGameInfo *game = NEW LANGameInfo;
	lan->setGame(game);

	int exitCode = 1;
	if (fillNetworkGame(*game, players))
	{
		lan->OnGameStart();
		exitCode = playNetworkGame();
	}
	fflush(stdout);

	delete TheNetwork;
	TheNetwork = nullptr;
	TheGameInfo = nullptr;
	lan->setGame(nullptr);
	delete game;
	delete TheLAN;
	TheLAN = nullptr;
	return exitCode;
}
