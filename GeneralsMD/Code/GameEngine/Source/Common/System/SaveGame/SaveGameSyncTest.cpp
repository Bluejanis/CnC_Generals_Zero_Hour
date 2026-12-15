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
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "GameClient/GameClient.h"
#include "GameLogic/GameLogic.h"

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
