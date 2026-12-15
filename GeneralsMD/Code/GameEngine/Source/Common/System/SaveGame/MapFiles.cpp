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

#include "Common/MapFiles.h"

#include <algorithm>
#include <cstring>

#include "Common/crc.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/GameState.h"
#include "Common/GlobalData.h"
#include "GameNetwork/FileTransfer.h"

namespace
{
AsciiString getWaterWavesPath(AsciiString mapPath)
{
	FileSystem::removeExtension(mapPath);
	mapPath.concat(".wak");
	return mapPath;
}

// The order is part of the format.
std::vector<AsciiString> getFilePaths(const AsciiString &mapPath, MapFiles::Selection selection)
{
	std::vector<AsciiString> paths;
	paths.push_back(GetINIFromMap(mapPath));
	paths.push_back(GetSoloINIFromMap(mapPath));
	paths.push_back(GetStrFileFromMap(mapPath));
	if (selection == MapFiles::ALL)
	{
		paths.push_back(GetAssetUsageFromMap(mapPath));
		paths.push_back(GetReadmeFromMap(mapPath));
		paths.push_back(GetPreviewFromMap(mapPath));
		paths.push_back(getWaterWavesPath(mapPath));
		paths.push_back(mapPath);
	}
	return paths;
}

std::vector<UnsignedByte> readFile(const AsciiString &path)
{
	std::vector<UnsignedByte> content;
	File *file = TheFileSystem->openFile(path.str(), File::READ | File::BINARY);
	if (file == nullptr)
		return content;

	content.resize(file->size());
	if (file->read(content.data(), static_cast<Int>(content.size())) != static_cast<Int>(content.size()))
		content.clear();
	file->close();
	return content;
}

Bool writeFile(const AsciiString &path, const UnsignedByte *data, Int size)
{
	File *file = TheFileSystem->openFile(path.str(), File::CREATE | File::WRITE | File::BINARY);
	if (file == nullptr)
		return FALSE;

	const Bool isWritten = file->write(data, size) == size;
	file->close();
	return isWritten;
}

struct PackedFile
{
	AsciiString path;
	const UnsignedByte *content;
	UnsignedInt size;
};

Bool parse(const std::vector<UnsignedByte> &data, const std::vector<AsciiString> &paths, std::vector<PackedFile> &files)
{
	size_t offset = 0;
	for (const AsciiString &path : paths)
	{
		PackedFile file;
		file.path = path;
		if (data.size() - offset < sizeof(file.size))
			return FALSE;
		memcpy(&file.size, data.data() + offset, sizeof(file.size));
		offset += sizeof(file.size);

		if (file.size > data.size() - offset)
			return FALSE;
		file.content = data.data() + offset;
		offset += file.size;
		files.push_back(file);
	}
	return offset == data.size();
}

Bool store(const std::vector<PackedFile> &files, const AsciiString &mapPath)
{
	TheFileSystem->createDirectory(GetBasePathFromPath(mapPath));
	for (const PackedFile &file : files)
	{
		if (file.size > 0)
		{
			if (!writeFile(file.path, file.content, file.size))
				return FALSE;
			continue;
		}

		// A leftover file of another version of the map would change the rules on this machine only.
		TheFileSystem->removeFile(file.path);
		if (TheFileSystem->doesFileExist(file.path.str()))
			return FALSE;
	}
	return TRUE;
}

Bool isNeededToPlay(const AsciiString &path, const AsciiString &mapPath)
{
	const std::vector<AsciiString> overrides = getFilePaths(mapPath, MapFiles::OVERRIDES);
	return path.compare(mapPath) == 0 || std::find(overrides.begin(), overrides.end(), path) != overrides.end();
}

UnsignedInt calculateCRC(const UnsignedByte *data, size_t size)
{
	CRC crc;
	crc.clear();
	crc.computeCRC(data, static_cast<Int>(size));
	return crc.get();
}
} // namespace

std::vector<UnsignedByte> MapFiles::pack(const AsciiString &mapPath, Selection selection)
{
	std::vector<UnsignedByte> data;
	for (const AsciiString &path : getFilePaths(mapPath, selection))
	{
		const std::vector<UnsignedByte> content = readFile(path);
		const UnsignedInt size = static_cast<UnsignedInt>(content.size());
		const UnsignedByte *sizeBytes = reinterpret_cast<const UnsignedByte *>(&size);
		data.insert(data.end(), sizeBytes, sizeBytes + sizeof(size));
		data.insert(data.end(), content.begin(), content.end());
	}
	return data;
}

Bool MapFiles::unpack(const std::vector<UnsignedByte> &data, const AsciiString &mapPath, Selection selection)
{
	std::vector<PackedFile> files;
	if (!parse(data, getFilePaths(mapPath, selection), files))
		return FALSE;

	for (PackedFile &file : files)
	{
		if (selection != ALL || file.size == 0 || HasValidTransferFileContent(file.path, file.content, file.size))
			continue;
		if (isNeededToPlay(file.path, mapPath))
			return FALSE;
		file.size = 0;
	}
	return store(files, mapPath);
}

Bool MapFiles::containsMap(const std::vector<UnsignedByte> &data, const AsciiString &mapPath, UnsignedInt mapCRC)
{
	std::vector<PackedFile> files;
	if (!parse(data, getFilePaths(mapPath, ALL), files))
		return FALSE;

	const PackedFile &map = files.back();
	return map.size > 0 && calculateCRC(map.content, map.size) == mapCRC;
}

Bool MapFiles::backUp(const AsciiString &mapPath)
{
	if (!TheFileSystem->doesFileExist(mapPath.str()))
		return TRUE;

	const std::vector<UnsignedByte> data = pack(mapPath, ALL);

	AsciiString directory = TheGlobalData->getPath_UserData();
	directory.concat("MapBackups");
	TheFileSystem->createDirectory(directory);

	// Each version of the map gets its own folder.
	const AsciiString fileName = TheGameState->getMapLeafName(mapPath);
	AsciiString mapName = fileName;
	FileSystem::removeExtension(mapName);
	AsciiString backupPath;
	backupPath.format("%s/%s_%08X/%s", directory.str(), mapName.str(), calculateCRC(data.data(), data.size()), fileName.str());

	std::vector<PackedFile> files;
	return parse(data, getFilePaths(backupPath, ALL), files) && files.back().size > 0 && store(files, backupPath);
}
