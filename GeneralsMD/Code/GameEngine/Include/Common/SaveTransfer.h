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

#include <cstdint>
#include <functional>
#include <vector>

#include "Common/AsciiString.h"

// GeneralsX @feature Bluejanis 15/12/2026
// Copies the save that a lobby selected from the host to the players that do not have it yet.
//
// The receiver asks for the pieces of the compressed file that it is missing, and asks again for pieces that do not arrive
// in time. The host only answers. Because of that the same code works with the LAN messages, which can get lost, and with the
// online connections. Files are identified by their checksum, so a different file with the same name is never used.
class SaveTransfer
{
public:

	typedef int64_t PeerID;
	typedef std::function<void(PeerID peer, const UnsignedByte *data, Int length)> SendFunction;

	struct Limits
	{
		Int maxMessageLength;
		Int maxRequestedChunks;			///< How many pieces can be on their way at the same time
		UnsignedInt resendDelay;		///< Milliseconds until a missing piece is requested again
	};

	enum Event
	{
		EVENT_NONE,
		EVENT_STARTED,
		EVENT_RECEIVED,							///< The file exists at the target path now
		EVENT_FAILED,
	};

	SaveTransfer(const Limits &limits, const SendFunction &send);

	// The host calls this in every update while a save is selected.
	void offer(const AsciiString &filePath, UnsignedInt crc);

	// The other players call this in every update while they do not have the selected save.
	Event receive(const AsciiString &targetPath, UnsignedInt crc, PeerID host);

	void stop();

	// The caller makes sure that the peer is a player of the lobby.
	void handleMessage(PeerID peer, const UnsignedByte *data, Int length);

	Bool isActive() const;				///< TRUE while messages are exchanged
	Int getProgressPercent() const;

private:

	enum Mode
	{
		MODE_NONE,
		MODE_OFFER,
		MODE_RECEIVE,
	};

	struct Chunk
	{
		Chunk() : isReceived(FALSE), isRequested(FALSE), requestTime(0) {}

		Bool isReceived;
		Bool isRequested;
		UnsignedInt requestTime;
	};

	void start(Mode mode, const AsciiString &filePath, UnsignedInt crc);
	void clearData();

	Bool loadOfferedFile();
	void handleRequest(PeerID peer, const UnsignedByte *data, Int length);
	void sendChunk(PeerID peer, Int index);

	void requestMissingChunks();
	void handleData(const UnsignedByte *data, Int length);
	Bool isComplete() const;
	Bool storeReceivedFile() const;

	Limits m_limits;
	SendFunction m_send;

	Mode m_mode;
	AsciiString m_filePath;
	UnsignedInt m_crc;
	PeerID m_host;
	UnsignedInt m_lastServedTime;
	Bool m_wasServed;
	Int m_failedAttempts;

	std::vector<UnsignedByte> m_compressedData;
	std::vector<Chunk> m_chunks;			///< Empty until the first piece arrived, because the size is not known before
	Chunk m_firstChunk;
	Int m_receivedChunks;
	UnsignedInt m_originalSize;
	Int m_chunkLength;
};
