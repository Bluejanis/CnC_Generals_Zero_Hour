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

#include <vector>

#include "Common/AsciiString.h"

// The files in the folder of a map, packed so that another machine or a save gets all of them together.
class MapFiles
{
public:

	enum Selection
	{
		ALL,
		OVERRIDES,		///< Only the files that change the rules and texts of the match
	};

	static std::vector<UnsignedByte> pack(const AsciiString &mapPath, Selection selection);

	// Replaces the files in the folder of the map. Changes nothing if the data is not valid.
	static Bool unpack(const std::vector<UnsignedByte> &data, const AsciiString &mapPath, Selection selection);

	static Bool containsMap(const std::vector<UnsignedByte> &data, const AsciiString &mapPath, UnsignedInt mapCRC);

	// Copies all files of the map to the folder "MapBackups" in the user data. Does nothing if there is no map.
	static Bool backUp(const AsciiString &mapPath);
};
