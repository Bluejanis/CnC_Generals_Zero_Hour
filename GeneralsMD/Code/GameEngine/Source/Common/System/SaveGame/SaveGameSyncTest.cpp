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
#include "Common/InterruptedMatch.h"
#include "Common/MultiplayerSave.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "Common/ThingTemplate.h"
#include "GameClient/DisconnectMenu.h"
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
	printf("SYNC frame=%u crc=%08X objects=%u\n", TheGameLogic->getFrame(), TheGameLogic->getCRC(CRC_RECALC),
		TheGameLogic->getObjectCount());
	fflush(stdout);
}

AsciiString getTestMapPath()
{
	const AsciiString &name = TheGlobalData->m_syncTestMap;
	return name.endsWithNoCase(".sav") ? TheGameState->getFilePathInSaveDirectory(name) : name;
}

// A player of a LAN lobby, without the menus.
class SyncTestLobby : public LANAPI
{
public:
	SyncTestLobby(UnsignedInt localIP, const UnicodeString &localName)
	{
		m_localIP = localIP;
		m_name = localName;
		m_inLobby = FALSE;
		m_isInLANMenu = FALSE;
	}

	virtual void OnPlayerLeave(UnicodeString player) override {}
	virtual void OnChat(UnicodeString player, UnsignedInt ip, UnicodeString message, ChatType format) override
	{
		printf("CHAT %ls\n", message.str());
	}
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
		if (!map->m_savedMatch)
		{
			LANGameSlot computer;
			computer.setState(SLOT_MED_AI);
			m_currentGame->setSlot(AI_SLOT, computer);
		}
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
	static constexpr Int AI_SLOT = 2;

	UnicodeString m_lastProblem;
	UnsignedInt m_lastRequest = 0;
};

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
Bool giveOrders()
{
	Player *player = ThePlayerList->getLocalPlayer();
	if (player == nullptr || !player->isPlayerActive())
		return FALSE;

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
	return !own.movable.empty();
}

// Returns false if saving failed.
Bool saveAtRequestedFrame()
{
	if (TheGlobalData->m_syncTestSaveFrame == 0 || TheGameLogic->getFrame() != TheGlobalData->m_syncTestSaveFrame)
		return TRUE;

	const SaveResult result = TheGameState->saveGame(TheGlobalData->m_syncTestSaveName, L"Sync test", SAVE_FILE_TYPE_NORMAL);
	printf("Saved: %s\n", result.saveCode == SC_OK ? "ok" : "FAILED");
	return result.saveCode == SC_OK;
}

int playNetworkGame()
{
	const UnsignedInt ORDER_INTERVAL = 4 * LOGICFRAMES_PER_SECOND;
	constexpr UnsignedInt STALL_TIMEOUT_MS = 90 * 1000;
	constexpr UnsignedInt FAREWELL_MS = 2 * 1000;

	UnsignedInt endFrame = 0;
	UnsignedInt orders = 0;
	UnsignedInt lastProgress = timeGetTime();
	const bool testPause = getenv("GX_TEST_PAUSE") != nullptr;
	Bool pauseSent = FALSE, resumeSent = FALSE;
	while (endFrame == 0 || TheGameLogic->getFrame() < endFrame)
	{
		TheMessageStream->propagateMessages();
		MultiplayerSave::continueQueuedMatch();
		InterruptedMatch::update();
		if (TheNetwork == nullptr)
		{
			printf("The network game was stopped\n");
			return 1;
		}

		if (testPause && endFrame && TheGameInfo->getLocalSlotNum() == 0)
		{
			if (!pauseSent && TheGameLogic->getFrame() >= 90)
			{
				pauseSent = TRUE;
				TheNetwork->toggleMatchPause();
			}
			if (pauseSent && !resumeSent && timeGetTime() - lastProgress > TheGlobalData->m_networkDisconnectTime + 3000)
			{
				printf("RESUME frame=%u\n", TheGameLogic->getFrame());
				TheNetwork->toggleMatchPause();
				resumeSent = TRUE;
			}
		}
		if (testPause && TheDisconnectMenu && TheDisconnectMenu->isScreenVisible())
		{
			printf("DISCONNECT frame=%u\n", TheGameLogic->getFrame());
			return 1;
		}
		TheNetwork->UPDATE();
		if (TheNetwork->isFrameDataReady())
		{
			const UnsignedInt frame = TheGameLogic->getFrame();
			TheGameLogic->UPDATE();
			TheGameClient->updateHeadless();

			if (TheNetwork == nullptr)
				continue;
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
				if (TheGameLogic->getFrame() % ORDER_INTERVAL == 0 && giveOrders())
					++orders;
				if (!saveAtRequestedFrame())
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

	if (testPause && TheGameInfo->getLocalSlotNum() == 0 && !resumeSent)
		return 1;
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
	printf("Finished at frame %u after %u orders\n", TheGameLogic->getFrame(), orders);
	return orders > 0 ? 0 : 1;
}
} // namespace

Bool SaveGameSyncTest::isRequested()
{
	return TheGlobalData->m_headless && TheGlobalData->m_syncTestMap.isNotEmpty();
}

int SaveGameSyncTest::run()
{
	constexpr UnsignedInt LOBBY_TIMEOUT_MS = 180 * 1000;
	const UnsignedInt hostIP = ResolveIP(TheGlobalData->m_syncTestHost);

	AsciiString address = TheGlobalData->m_syncTestPlayer;
	AsciiString name;
	address.nextToken(&name, "@");
	UnicodeString playerName;
	playerName.translate(name);
	const UnsignedInt localIP = ResolveIP(address.str() + 1);

	TheMapCache->updateCache();
	SyncTestLobby *lobby = NEW SyncTestLobby(localIP, playerName);
	TheLAN = lobby;
	lobby->init();
	if (localIP == hostIP)
		lobby->RequestGameCreate(UnicodeString::TheEmptyString, TRUE);

	const UnsignedInt startTime = timeGetTime();
	while (TheNetwork == nullptr && timeGetTime() - startTime < LOBBY_TIMEOUT_MS)
	{
		lobby->update();
		if (TheNetwork == nullptr)
		{
			if (localIP == hostIP)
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
