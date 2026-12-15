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

#include "Common/SaveTransfer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "Common/crc.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/GameState.h"
#include "Common/MultiplayerSave.h"
#include "Compression.h"

namespace
{
constexpr UnsignedInt MAX_FILE_SIZE = 64 * 1024 * 1024;
constexpr Int MAX_ATTEMPTS = 3;
constexpr UnsignedInt ACTIVE_AFTER_REQUEST = 1000; // ms

enum MessageType CPP_11(: UnsignedByte)
{
	MESSAGE_REQUEST,
	MESSAGE_DATA,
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

SaveTransfer::SaveTransfer(const Limits &limits, const SendFunction &send)
	: m_limits(limits)
	, m_send(send)
	, m_mode(MODE_NONE)
	, m_crc(0)
	, m_host(-1)
	, m_lastServedTime(0)
	, m_wasServed(FALSE)
	, m_failedAttempts(0)
	, m_receivedChunks(0)
	, m_originalSize(0)
	, m_chunkLength(0)
{
}

void SaveTransfer::clearData()
{
	m_compressedData.clear();
	m_chunks.clear();
	m_firstChunk = Chunk();
	m_receivedChunks = 0;
	m_originalSize = 0;
	m_chunkLength = 0;
}

void SaveTransfer::start(Mode mode, const AsciiString &filePath, UnsignedInt crc)
{
	clearData();
	m_mode = mode;
	m_filePath = filePath;
	m_crc = crc;
	m_wasServed = FALSE;
	m_failedAttempts = 0;
}

void SaveTransfer::stop()
{
	if (m_mode != MODE_NONE)
		start(MODE_NONE, AsciiString::TheEmptyString, 0);
}

void SaveTransfer::offer(const AsciiString &filePath, UnsignedInt crc)
{
	if (m_mode != MODE_OFFER || m_crc != crc || m_filePath.compare(filePath) != 0)
		start(MODE_OFFER, filePath, crc);
}

SaveTransfer::Event SaveTransfer::receive(const AsciiString &targetPath, UnsignedInt crc, PeerID host)
{
	if (m_mode != MODE_RECEIVE || m_crc != crc || m_host != host || m_filePath.compare(targetPath) != 0)
	{
		start(MODE_RECEIVE, targetPath, crc);
		m_host = host;
		requestMissingChunks();
		return EVENT_STARTED;
	}

	if (m_failedAttempts >= MAX_ATTEMPTS)
		return EVENT_NONE;

	if (!isComplete())
	{
		requestMissingChunks();
		return EVENT_NONE;
	}

	if (storeReceivedFile())
	{
		stop();
		return EVENT_RECEIVED;
	}

	clearData();
	++m_failedAttempts;
	return m_failedAttempts >= MAX_ATTEMPTS ? EVENT_FAILED : EVENT_NONE;
}

Bool SaveTransfer::isActive() const
{
	if (m_mode == MODE_RECEIVE)
		return m_failedAttempts < MAX_ATTEMPTS;
	return m_mode == MODE_OFFER && m_wasServed && timeGetTime() - m_lastServedTime < ACTIVE_AFTER_REQUEST;
}

Int SaveTransfer::getProgressPercent() const
{
	return m_chunks.empty() ? 0 : static_cast<Int>(m_receivedChunks * 100 / m_chunks.size());
}

void SaveTransfer::handleMessage(PeerID peer, const UnsignedByte *data, Int length)
{
	if (length < 1)
		return;

	if (data[0] == MESSAGE_REQUEST && m_mode == MODE_OFFER)
		handleRequest(peer, data, length);
	else if (data[0] == MESSAGE_DATA && m_mode == MODE_RECEIVE && peer == m_host)
		handleData(data, length);
}

Bool SaveTransfer::loadOfferedFile()
{
	if (!m_compressedData.empty())
		return TRUE;

	std::vector<UnsignedByte> original;
	if (!readFile(m_filePath, original) || calculateCRC(original) != m_crc)
		return FALSE;

	const Int originalSize = static_cast<Int>(original.size());
	m_compressedData.resize(CompressionManager::getMaxCompressedSize(originalSize, COMPRESSION_ZLIB5));
	const Int compressedSize = CompressionManager::compressData(
		COMPRESSION_ZLIB5, original.data(), originalSize, m_compressedData.data(), static_cast<Int>(m_compressedData.size()));
	m_compressedData.resize(compressedSize);

	m_originalSize = originalSize;
	m_chunkLength = std::min<Int>(m_limits.maxMessageLength - sizeof(DataHeader), 0xFFFF);
	return compressedSize > 0;
}

void SaveTransfer::handleRequest(PeerID peer, const UnsignedByte *data, Int length)
{
	RequestHeader header;
	if (length < static_cast<Int>(sizeof(header)))
		return;
	memcpy(&header, data, sizeof(header));

	const Int expectedLength = sizeof(header) + header.chunkCount * sizeof(UnsignedShort);
	if (header.crc != m_crc || header.chunkCount > m_limits.maxRequestedChunks || length < expectedLength || !loadOfferedFile())
		return;

	m_wasServed = TRUE;
	m_lastServedTime = timeGetTime();

	for (Int i = 0; i < header.chunkCount; ++i)
	{
		UnsignedShort index;
		memcpy(&index, data + sizeof(header) + i * sizeof(index), sizeof(index));
		sendChunk(peer, index);
	}
}

void SaveTransfer::sendChunk(PeerID peer, Int index)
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

void SaveTransfer::requestMissingChunks()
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

void SaveTransfer::handleData(const UnsignedByte *data, Int length)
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
		if (chunkCount > 0xFFFF)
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
}

Bool SaveTransfer::isComplete() const
{
	return !m_chunks.empty() && m_receivedChunks == static_cast<Int>(m_chunks.size());
}

Bool SaveTransfer::storeReceivedFile() const
{
	std::vector<UnsignedByte> compressed = m_compressedData;
	const Int compressedSize = static_cast<Int>(compressed.size());

	// The other compression formats are not safe for data from other machines.
	if (CompressionManager::getCompressionType(compressed.data(), compressedSize) != COMPRESSION_ZLIB5 ||
		CompressionManager::getUncompressedSize(compressed.data(), compressedSize) != static_cast<Int>(m_originalSize))
		return FALSE;

	std::vector<UnsignedByte> original(m_originalSize);
	const Int originalSize = CompressionManager::decompressData(
		compressed.data(), compressedSize, original.data(), static_cast<Int>(original.size()));
	if (originalSize != static_cast<Int>(m_originalSize) || calculateCRC(original) != m_crc)
		return FALSE;

	CreateDirectory(TheGameState->getSaveDirectory().str(), nullptr);

	// The file only gets its real name when it is usable.
	AsciiString temporaryPath = m_filePath;
	temporaryPath.concat(".part");
	MultiplayerSaveInfo info;
	const Bool isUsable = writeFile(temporaryPath, original) && MultiplayerSave::readInfo(temporaryPath, info);
	remove(temporaryPath.str());
	return isUsable && writeFile(m_filePath, original);
}
