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

// GeneralsX @feature Bluejanis 14/12/2026
// Headless test of multiplayer saves. In a multiplayer match all machines load the same save file and must then simulate
// exactly the same match. Write a save while simulating a replay, load it in several processes or on several machines,
// and compare the printed "SYNC" lines.
class SaveGameSyncTest
{
public:

	// Called after each simulated replay frame. Writes the save when its frame is reached.
	// Returns false if saving failed.
	static Bool onReplayFrameSimulated();

	static Bool isLoadRequested();

	// Loads the requested save, runs it without any player input and prints checksums.
	// Returns the exit code of the process.
	static int runLoadedSave();

	static Bool isNetworkGameRequested();

	// Plays a LAN match against other processes or machines and prints checksums. All players give orders.
	// The map of the match can also be a multiplayer save. With -syncTestLobby the match starts from a LAN lobby, where the
	// host offers the map or save and the other players accept as soon as they have it.
	// Returns the exit code of the process.
	static int runNetworkGame();
};
