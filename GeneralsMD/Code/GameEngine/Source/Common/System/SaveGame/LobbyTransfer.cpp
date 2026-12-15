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

#include "Common/LobbyTransfer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "Common/crc.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/GameState.h"
#include "Common/MapFiles.h"
#include "Common/MultiplayerSave.h"
#include "GameClient/GameText.h"
#include "GameClient/MapUtil.h"
#include "Compression.h"

namespace
{
constexpr UnsignedInt MAX_FILE_SIZE = 64 * 1024 * 1024;
constexpr UnsignedInt MAX_CHUNKS = 0xFFFF;
constexpr UnsignedInt ACTIVE_AFTER_REQUEST = 1000; // ms
constexpr UnsignedInt NOTICE_INTERVAL = 2000; // ms. A single message can get lost

enum MessageType CPP_11(: UnsignedByte)
{
	MESSAGE_REQUEST,
	MESSAGE_DATA,
	MESSAGE_CONFIRM,
	MESSAGE_REFUSE,
	MESSAGE_ANNOUNCE,
};

#pragma pack(push, 1)
struct RequestHeader
{
	UnsignedByte type;
	UnsignedInt crc;
	UnsignedShort chunkCount;
	// The indices of the chunks follow as UnsignedShort.
};

struct DataHeader
{
	UnsignedByte type;
	UnsignedInt crc;
	UnsignedInt originalSize;
	UnsignedInt compressedSize;
	UnsignedShort chunkLength;
	UnsignedShort chunkIndex;
	// The bytes of the chunk follow.
};

struct Notice
{
	UnsignedByte type;
	UnsignedInt crc;
	UnsignedInt nameCRC;	///< Only for MESSAGE_ANNOUNCE
};
#pragma pack(pop)

UnsignedInt getChunkCount(UnsignedInt size, UnsignedInt chunkLength)
{
	return (size + chunkLength - 1) / chunkLength;
}

UnsignedInt calculateCRC(const std::vector<UnsignedByte> &data)
{
	CRC crc;
	crc.clear();
	crc.computeCRC(data.data(), static_cast<Int>(data.size()));
	return crc.get();
}

// The same map is in a different folder on each machine.
UnsignedInt calculateNameCRC(const AsciiString &mapPath)
{
	AsciiString name = TheGameState->getMapLeafName(mapPath);
	name.toLower();
	CRC crc;
	crc.clear();
	crc.computeCRC(name.str(), name.getLength());
	return crc.get();
}

Bool readFile(const AsciiString &path, std::vector<UnsignedByte> &data)
{
	File *file = TheFileSystem->openFile(path.str(), File::READ | File::BINARY);
	if (file == nullptr)
		return FALSE;

	const Int size = file->size();
	Bool isOk = size > 0 && static_cast<UnsignedInt>(size) <= MAX_FILE_SIZE;
	if (isOk)
	{
		data.resize(size);
		isOk = file->read(data.data(), size) == size;
	}
	file->close();
	return isOk;
}

Bool writeFile(const AsciiString &path, const std::vector<UnsignedByte> &data)
{
	// The file system remembers which files exist, so new files must be created with it.
	File *file = TheFileSystem->openFile(path.str(), File::CREATE | File::WRITE | File::BINARY);
	if (file == nullptr)
		return FALSE;

	const Int size = static_cast<Int>(data.size());
	const Bool isWritten = file->write(data.data(), size) == size;
	file->close();
	return isWritten;
}
} // namespace

LobbyTransfer::LobbyTransfer(const Limits &limits, const SendFunction &send)
	: m_limits(limits)
	, m_send(send)
	, m_announcer(-1)
	, m_announcedNameCRC(0)
	, m_announcedCRC(0)
{
	start(MODE_NONE, AsciiString::TheEmptyString, 0, -1);
}

Bool LobbyTransfer::isTransferable(const AsciiString &mapPath)
{
	if (MultiplayerSave::isSaveFile(mapPath) || WouldMapTransfer(mapPath))
		return TRUE;
	const MapMetaData *map = TheMapCache->findMap(mapPath);
	return map && !map->m_isOfficial;
}

UnicodeString LobbyTransfer::getStartProblem(const GameInfo &lobby)
{
	if (!isTransferable(lobby.getMap()))
		return UnicodeString::TheEmptyString;

	UnicodeString names;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const GameSlot *slot = lobby.getConstSlot(i);
		if (!slot->isHuman() || slot->hasMap() || i == lobby.getLocalSlotNum())
			continue;
		if (!names.isEmpty())
			names.concat(L", ");
		names.concat(slot->getName());
	}
	if (names.isEmpty())
		return UnicodeString::TheEmptyString;

	return TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:LobbyTransferNotFinished",
		L"The map or save is still being copied to: %ls", names.str());
}

UnicodeString LobbyTransfer::getEventText(Event event, const AsciiString &mapPath)
{
	const Bool isSave = MultiplayerSave::isSaveFile(mapPath);
	switch (event)
	{
	case EVENT_STARTED:
		return isSave
			? TheGameText->FETCH_OR_SUBSTITUTE("GUI:SaveTransferStarted", L"Copying the saved match from the host...")
			: TheGameText->FETCH_OR_SUBSTITUTE("GUI:MapTransferStarted", L"Copying the map from the host...");
	case EVENT_RECEIVED:
		return isSave
			? TheGameText->FETCH_OR_SUBSTITUTE("GUI:SaveTransferFinished", L"The saved match is ready.")
			: TheGameText->FETCH_OR_SUBSTITUTE("GUI:MapTransferFinished", L"The map is ready.");
	case EVENT_FAILED:
		return isSave
			? TheGameText->FETCH_OR_SUBSTITUTE("GUI:SaveTransferFailed", L"The saved match could not be copied from the host.")
			: TheGameText->FETCH_OR_SUBSTITUTE("GUI:MapTransferFailed", L"The map could not be copied from the host.");
	default:
		return UnicodeString::TheEmptyString;
	}
}

UnicodeString LobbyTransfer::getNextPeerText(const std::function<UnicodeString(PeerID)> &getName)
{
	const Bool isSave = MultiplayerSave::isSaveFile(m_filePath);
	for (const std::pair<const PeerID, Bool> &peer : m_hasFile)
	{
		const std::map<PeerID, Bool>::iterator reported = m_reportedHasFile.find(peer.first);
		const Bool hasFile = peer.second;
		// Nothing was copied to players who already had the file.
		if (reported == m_reportedHasFile.end() ? hasFile : reported->second == hasFile)
			continue;

		m_reportedHasFile[peer.first] = hasFile;
		const UnicodeString name = getName(peer.first);
		if (name.isEmpty())
			continue;
		if (hasFile)
		{
			return isSave
				? TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:SaveTransferPeerFinished", L"%ls has the saved match now.", name.str())
				: TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:MapTransferPeerFinished", L"%ls has the map now.", name.str());
		}
		return isSave
			? TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:SaveTransferPeerStarted", L"Copying the saved match to %ls...", name.str())
			: TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:MapTransferPeerStarted", L"Copying the map to %ls...", name.str());
	}
	return UnicodeString::TheEmptyString;
}

void LobbyTransfer::clearData()
{
	m_compressedData.clear();
	m_chunks.clear();
	m_firstChunk = Chunk();
	m_receivedChunks = 0;
	m_originalSize = 0;
	m_chunkLength = 0;
}

void LobbyTransfer::start(Mode mode, const AsciiString &filePath, UnsignedInt crc, PeerID host)
{
	const UnsignedInt now = timeGetTime();
	clearData();
	m_mode = mode;
	m_filePath = filePath;
	m_crc = crc;
	m_host = host;
	m_hasFile.clear();
	m_reportedHasFile.clear();
	m_lastAnnounceTime = now - NOTICE_INTERVAL;
	m_lastServedTime = now;
	m_wasServed = FALSE;
	m_isRefused = FALSE;
	m_isUnavailable = FALSE;
	m_hasTimedOut = FALSE;
	m_lastProgressTime = now;
	m_lastConfirmTime = now - NOTICE_INTERVAL;
}

void LobbyTransfer::stop()
{
	m_announcedCRC = 0;
	if (m_mode != MODE_NONE)
		start(MODE_NONE, AsciiString::TheEmptyString, 0, -1);
}

void LobbyTransfer::offer(const AsciiString &filePath, UnsignedInt crc)
{
	if (m_mode != MODE_OFFER || m_crc != crc || m_filePath.compare(filePath) != 0)
		start(MODE_OFFER, filePath, crc, -1);
}

LobbyTransfer::Event LobbyTransfer::receive(const AsciiString &targetPath, UnsignedInt crc, PeerID host)
{
	if (m_mode != MODE_RECEIVE || m_crc != crc || m_host != host || m_filePath.compare(targetPath) != 0)
	{
		start(MODE_RECEIVE, targetPath, crc, host);
		requestMissingChunks();
		return EVENT_STARTED;
	}

	if (m_isUnavailable)
		return EVENT_NONE;

	if (m_isRefused || (isComplete() && !storeReceivedFile()))
	{
		clearData();
		m_isUnavailable = TRUE;
		return EVENT_FAILED;
	}
	if (isComplete())
	{
		start(MODE_NONE, AsciiString::TheEmptyString, 0, -1);
		return EVENT_RECEIVED;
	}

	requestMissingChunks();

	const Bool hadTimedOut = m_hasTimedOut;
	m_hasTimedOut = timeGetTime() - m_lastProgressTime >= m_limits.timeout;
	if (m_hasTimedOut == hadTimedOut)
		return EVENT_NONE;
	return m_hasTimedOut ? EVENT_FAILED : EVENT_STARTED;
}

void LobbyTransfer::confirm(UnsignedInt crc, PeerID host)
{
	if (m_mode != MODE_CONFIRM || m_crc != crc || m_host != host)
		start(MODE_CONFIRM, AsciiString::TheEmptyString, crc, host);

	const UnsignedInt now = timeGetTime();
	if (now - m_lastConfirmTime < NOTICE_INTERVAL)
		return;
	m_lastConfirmTime = now;
	sendNotice(m_host, MESSAGE_CONFIRM);
}

void LobbyTransfer::announce(const std::vector<PeerID> &peers)
{
	const UnsignedInt now = timeGetTime();
	if (m_mode != MODE_OFFER || now - m_lastAnnounceTime < NOTICE_INTERVAL)
		return;
	m_lastAnnounceTime = now;
	for (PeerID peer : peers)
		sendNotice(peer, MESSAGE_ANNOUNCE, calculateNameCRC(m_filePath));
}

UnsignedInt LobbyTransfer::getAnnouncedCRC(const AsciiString &mapPath, PeerID host) const
{
	return m_announcer == host && m_announcedNameCRC == calculateNameCRC(mapPath) ? m_announcedCRC : 0;
}

Bool LobbyTransfer::hasConfirmed(PeerID peer) const
{
	const std::map<PeerID, Bool>::const_iterator it = m_hasFile.find(peer);
	return it != m_hasFile.end() && it->second;
}

Bool LobbyTransfer::isMissingFile(PeerID peer) const
{
	const std::map<PeerID, Bool>::const_iterator it = m_hasFile.find(peer);
	return it != m_hasFile.end() && !it->second;
}

Bool LobbyTransfer::isReceiving() const
{
	return m_mode == MODE_RECEIVE && !m_isUnavailable && !m_hasTimedOut;
}

Bool LobbyTransfer::isActive() const
{
	return isReceiving() || (m_mode == MODE_OFFER && m_wasServed && timeGetTime() - m_lastServedTime < ACTIVE_AFTER_REQUEST);
}

void LobbyTransfer::sendNotice(PeerID peer, UnsignedByte type, UnsignedInt nameCRC)
{
	Notice notice;
	notice.type = type;
	notice.crc = m_crc;
	notice.nameCRC = nameCRC;
	m_send(peer, reinterpret_cast<const UnsignedByte *>(&notice), sizeof(notice));
}

void LobbyTransfer::handleMessage(PeerID peer, const UnsignedByte *data, Int length)
{
	if (length < 1)
		return;

	if (data[0] == MESSAGE_REQUEST && m_mode == MODE_OFFER)
	{
		handleRequest(peer, data, length);
		return;
	}
	if (data[0] == MESSAGE_DATA && m_mode == MODE_RECEIVE && peer == m_host)
	{
		handleData(data, length);
		return;
	}

	Notice notice;
	if (length != sizeof(notice))
		return;
	memcpy(&notice, data, sizeof(notice));

	if (notice.type == MESSAGE_ANNOUNCE)
	{
		m_announcer = peer;
		m_announcedNameCRC = notice.nameCRC;
		m_announcedCRC = notice.crc;
	}
	else if (notice.type == MESSAGE_CONFIRM && m_mode == MODE_OFFER && notice.crc == m_crc)
	{
		m_hasFile[peer] = TRUE;
	}
	else if (notice.type == MESSAGE_REFUSE && m_mode == MODE_RECEIVE && peer == m_host && notice.crc == m_crc)
	{
		m_isRefused = TRUE;
	}
}

Bool LobbyTransfer::loadOfferedFile()
{
	if (!m_compressedData.empty())
		return TRUE;

	std::vector<UnsignedByte> original;
	if (!readFile(m_filePath, original) || calculateCRC(original) != m_crc)
		return FALSE;
	if (!MultiplayerSave::isSaveFile(m_filePath))
		original = MapFiles::pack(m_filePath, MapFiles::ALL);

	const Int originalSize = static_cast<Int>(original.size());
	m_compressedData.resize(CompressionManager::getMaxCompressedSize(originalSize, COMPRESSION_ZLIB5));
	const Int compressedSize = CompressionManager::compressData(
		COMPRESSION_ZLIB5, original.data(), originalSize, m_compressedData.data(), static_cast<Int>(m_compressedData.size()));
	m_compressedData.resize(compressedSize);

	m_originalSize = originalSize;
	m_chunkLength = std::min<Int>(m_limits.maxMessageLength - sizeof(DataHeader), 0xFFFF);
	if (compressedSize <= 0 || getChunkCount(compressedSize, m_chunkLength) > MAX_CHUNKS)
		m_compressedData.clear();
	return !m_compressedData.empty();
}

void LobbyTransfer::handleRequest(PeerID peer, const UnsignedByte *data, Int length)
{
	RequestHeader header;
	if (length < static_cast<Int>(sizeof(header)))
		return;
	memcpy(&header, data, sizeof(header));

	const Int expectedLength = sizeof(header) + header.chunkCount * sizeof(UnsignedShort);
	if (header.crc != m_crc || header.chunkCount > m_limits.maxRequestedChunks || length < expectedLength)
		return;

	m_hasFile[peer] = FALSE;
	if (!loadOfferedFile())
	{
		sendNotice(peer, MESSAGE_REFUSE);
		return;
	}

	m_wasServed = TRUE;
	m_lastServedTime = timeGetTime();

	for (Int i = 0; i < header.chunkCount; ++i)
	{
		UnsignedShort index;
		memcpy(&index, data + sizeof(header) + i * sizeof(index), sizeof(index));
		sendChunk(peer, index);
	}
}

void LobbyTransfer::sendChunk(PeerID peer, Int index)
{
	const size_t offset = static_cast<size_t>(index) * m_chunkLength;
	if (offset >= m_compressedData.size())
		return;
	const size_t length = std::min<size_t>(m_chunkLength, m_compressedData.size() - offset);

	DataHeader header;
	header.type = MESSAGE_DATA;
	header.crc = m_crc;
	header.originalSize = m_originalSize;
	header.compressedSize = static_cast<UnsignedInt>(m_compressedData.size());
	header.chunkLength = static_cast<UnsignedShort>(m_chunkLength);
	header.chunkIndex = static_cast<UnsignedShort>(index);

	std::vector<UnsignedByte> message(sizeof(header) + length);
	memcpy(message.data(), &header, sizeof(header));
	memcpy(message.data() + sizeof(header), m_compressedData.data() + offset, length);
	m_send(peer, message.data(), static_cast<Int>(message.size()));
}

void LobbyTransfer::requestMissingChunks()
{
	const UnsignedInt now = timeGetTime();
	std::vector<UnsignedShort> indices;
	Int chunksOnTheWay = 0;

	// Only the first chunk is known to exist until it arrives with the size of the file.
	Chunk *chunks = m_chunks.empty() ? &m_firstChunk : m_chunks.data();
	const Int count = m_chunks.empty() ? 1 : static_cast<Int>(m_chunks.size());

	for (Int i = 0; i < count && chunksOnTheWay < m_limits.maxRequestedChunks; ++i)
	{
		Chunk &chunk = chunks[i];
		if (chunk.isReceived)
			continue;

		++chunksOnTheWay;
		if (chunk.isRequested && now - chunk.requestTime < m_limits.resendDelay)
			continue;

		chunk.isRequested = TRUE;
		chunk.requestTime = now;
		indices.push_back(static_cast<UnsignedShort>(i));
	}

	if (indices.empty())
		return;

	RequestHeader header;
	header.type = MESSAGE_REQUEST;
	header.crc = m_crc;
	header.chunkCount = static_cast<UnsignedShort>(indices.size());

	const size_t indicesLength = indices.size() * sizeof(indices[0]);
	std::vector<UnsignedByte> message(sizeof(header) + indicesLength);
	memcpy(message.data(), &header, sizeof(header));
	memcpy(message.data() + sizeof(header), indices.data(), indicesLength);
	m_send(m_host, message.data(), static_cast<Int>(message.size()));
}

void LobbyTransfer::handleData(const UnsignedByte *data, Int length)
{
	DataHeader header;
	if (length <= static_cast<Int>(sizeof(header)))
		return;
	memcpy(&header, data, sizeof(header));

	if (header.crc != m_crc || header.chunkLength == 0 || header.compressedSize == 0 || header.compressedSize > MAX_FILE_SIZE ||
		header.originalSize == 0 || header.originalSize > MAX_FILE_SIZE)
		return;

	if (m_chunks.empty())
	{
		const UnsignedInt chunkCount = getChunkCount(header.compressedSize, header.chunkLength);
		if (chunkCount > MAX_CHUNKS)
			return;

		m_compressedData.resize(header.compressedSize);
		m_chunks.resize(chunkCount);
		m_originalSize = header.originalSize;
		m_chunkLength = header.chunkLength;
	}
	else if (header.compressedSize != m_compressedData.size() || header.originalSize != m_originalSize ||
		header.chunkLength != m_chunkLength)
	{
		return;
	}

	if (header.chunkIndex >= m_chunks.size() || m_chunks[header.chunkIndex].isReceived)
		return;

	const size_t offset = static_cast<size_t>(header.chunkIndex) * m_chunkLength;
	const size_t chunkLength = std::min<size_t>(m_chunkLength, m_compressedData.size() - offset);
	if (static_cast<size_t>(length) != sizeof(header) + chunkLength)
		return;

	memcpy(m_compressedData.data() + offset, data + sizeof(header), chunkLength);
	m_chunks[header.chunkIndex].isReceived = TRUE;
	++m_receivedChunks;
	m_lastProgressTime = timeGetTime();
}

Bool LobbyTransfer::isComplete() const
{
	return !m_chunks.empty() && m_receivedChunks == static_cast<Int>(m_chunks.size());
}

Bool LobbyTransfer::storeReceivedFile()
{
	std::vector<UnsignedByte> &compressed = m_compressedData;
	const Int compressedSize = static_cast<Int>(compressed.size());

	// The other compression formats are not safe for data from other machines.
	if (CompressionManager::getCompressionType(compressed.data(), compressedSize) != COMPRESSION_ZLIB5 ||
		CompressionManager::getUncompressedSize(compressed.data(), compressedSize) != static_cast<Int>(m_originalSize))
		return FALSE;

	std::vector<UnsignedByte> original(m_originalSize);
	const Int originalSize = CompressionManager::decompressData(
		compressed.data(), compressedSize, original.data(), static_cast<Int>(original.size()));
	if (originalSize != static_cast<Int>(m_originalSize))
		return FALSE;

	if (!MultiplayerSave::isSaveFile(m_filePath))
	{
		// The map cache does not notice that a map changed if the size of the file is the same.
		AsciiString cacheKey = FileSystem::normalizePathSeparators(m_filePath);
		cacheKey.toLower();
		TheMapCache->erase(cacheKey);

		std::vector<UnsignedByte> map;
		return MapFiles::unpack(original, m_filePath, MapFiles::ALL) && readFile(m_filePath, map) && calculateCRC(map) == m_crc;
	}

	TheFileSystem->createDirectory(TheGameState->getSaveDirectory());

	MultiplayerSaveInfo info;
	const Bool isUsable = calculateCRC(original) == m_crc && writeFile(m_filePath, original) &&
		TheGameState->getMultiplayerSaveInfoFromFile(m_filePath, info);
	if (!isUsable)
		TheFileSystem->removeFile(m_filePath);
	return isUsable;
}
