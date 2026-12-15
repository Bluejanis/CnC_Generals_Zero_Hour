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
#include <map>
#include <vector>

#include "Common/AsciiString.h"
#include "Common/UnicodeString.h"

class GameInfo;

// GeneralsX @feature Bluejanis 15/12/2026
// Copies the custom map or saved match that a lobby selected from the host to the players that do not have it yet.
//
// The receiver asks for the pieces of the file that it is missing, and asks again for pieces that do not arrive in time.
// Because of that the same code works with the LAN messages, which can get lost, and with the online connections.
class LobbyTransfer
{
public:

	typedef int64_t PeerID;
	typedef std::function<void(PeerID peer, const UnsignedByte *data, Int length)> SendFunction;

	struct Limits
	{
		Int maxMessageLength;
		Int maxRequestedChunks;			///< How many pieces can be on their way at the same time
		UnsignedInt resendDelay;		///< Milliseconds until a missing piece is requested again
		UnsignedInt timeout;				///< Milliseconds without any new piece until the transfer fails
	};

	enum Event
	{
		EVENT_NONE,
		EVENT_STARTED,
		EVENT_RECEIVED,							///< The file exists at the target path now
		EVENT_FAILED,
	};

	LobbyTransfer(const Limits &limits, const SendFunction &send);

	// Returns false for official maps, all players have them.
	static Bool isTransferable(const AsciiString &mapPath);

	// For the host. Returns an empty text if all players of the lobby have the file.
	static UnicodeString getStartProblem(const GameInfo &lobby);

	// Returns an empty text if there is nothing to tell the player.
	static UnicodeString getEventText(Event event, const AsciiString &mapPath);

	// For the host. Tells who is copying the file or has finished, one message per call. Empty if nothing changed.
	UnicodeString getNextPeerText(const std::function<UnicodeString(PeerID)> &getName);

	// Exactly one of these is called in every update while the lobby is open. The checksum identifies the file.
	void offer(const AsciiString &filePath, UnsignedInt crc);												///< The host
	Event receive(const AsciiString &targetPath, UnsignedInt crc, PeerID host);			///< A player without the file
	void confirm(UnsignedInt crc, PeerID host);																			///< A player with the file
	void stop();

	// The online lobby does not know the checksum of a map, so the host tells it to the other players.
	void announce(const std::vector<PeerID> &peers);
	UnsignedInt getAnnouncedCRC(const AsciiString &mapPath, PeerID host) const;		///< Returns 0 if there is no announcement

	// The caller makes sure that the peer is a player of the lobby.
	void handleMessage(PeerID peer, const UnsignedByte *data, Int length);

	// For the host. Players with an older version neither ask for the file nor confirm it.
	Bool hasConfirmed(PeerID peer) const;
	Bool isMissingFile(PeerID peer) const;

	Bool isReceiving() const;
	Bool isActive() const;				///< TRUE while pieces are exchanged

private:

	enum Mode
	{
		MODE_NONE,
		MODE_OFFER,
		MODE_RECEIVE,
		MODE_CONFIRM,
	};

	struct Chunk
	{
		Bool isReceived = FALSE;
		Bool isRequested = FALSE;
		UnsignedInt requestTime = 0;
	};

	void start(Mode mode, const AsciiString &filePath, UnsignedInt crc, PeerID host);
	void clearData();
	Bool loadOfferedFile();
	void handleRequest(PeerID peer, const UnsignedByte *data, Int length);
	void handleData(const UnsignedByte *data, Int length);
	void sendChunk(PeerID peer, Int index);
	void sendNotice(PeerID peer, UnsignedByte type, UnsignedInt nameCRC = 0);
	void requestMissingChunks();
	Bool isComplete() const;
	Bool storeReceivedFile();

	Limits m_limits;
	SendFunction m_send;

	Mode m_mode;
	AsciiString m_filePath;
	UnsignedInt m_crc;
	PeerID m_host;

	// Host
	std::map<PeerID, Bool> m_hasFile;
	std::map<PeerID, Bool> m_reportedHasFile;		///< What getNextPeerText() told about the players who asked for the file
	UnsignedInt m_lastAnnounceTime;
	UnsignedInt m_lastServedTime;
	Bool m_wasServed;

	// Receiver
	Bool m_isRefused;						///< The host cannot send the file
	Bool m_isUnavailable;				///< The player was told that the file cannot be copied
	Bool m_hasTimedOut;					///< The host does not answer. It is still asked for the file.
	UnsignedInt m_lastProgressTime;
	UnsignedInt m_lastConfirmTime;
	Chunk m_firstChunk;
	std::vector<Chunk> m_chunks;
	Int m_receivedChunks;
	PeerID m_announcer;
	UnsignedInt m_announcedNameCRC;
	UnsignedInt m_announcedCRC;

	// Both
	std::vector<UnsignedByte> m_compressedData;
	UnsignedInt m_originalSize;
	UnsignedInt m_chunkLength;
};
