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

// Headless test of multiplayer matches and their saves. Each process plays one player of a LAN lobby: the host offers the
// map or save, the others accept as soon as they have it, and all players give orders during the match. The game compares the
// checksums of the players, and the printed "SYNC" lines must be equal as well.
class SaveGameSyncTest
{
public:
	static Bool isRequested();
	static int run();		///< Returns the exit code of the process
};
