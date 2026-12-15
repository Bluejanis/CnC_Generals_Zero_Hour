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

#include <cstring>

#include "Common/file.h"
#include "Common/FileSystem.h"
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
	struct PackedFile
	{
		AsciiString path;
		const UnsignedByte *content;
		UnsignedInt size;
	};
	std::vector<PackedFile> files;

	size_t offset = 0;
	for (const AsciiString &path : getFilePaths(mapPath, selection))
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

		if (selection == ALL && file.size > 0 && !HasValidTransferFileContent(path, file.content, file.size))
			return FALSE;
		files.push_back(file);
	}
	if (offset != data.size())
		return FALSE;

	TheFileSystem->createDirectory(GetBasePathFromPath(mapPath));
	for (const PackedFile &file : files)
	{
		// A leftover file of another version of the map would change the rules on this machine only.
		if (file.size == 0)
			TheFileSystem->removeFile(file.path);
		else if (!writeFile(file.path, file.content, file.size))
			return FALSE;
	}
	return TRUE;
}
