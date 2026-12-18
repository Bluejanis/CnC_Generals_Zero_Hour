#include "GameNetwork/GeneralsOnline/NGMPGame.h"
#include "GameNetwork/GeneralsOnline/NGMP_interfaces.h"
#include "GameNetwork/GeneralsOnline/NGMP_Helpers.h"
#include "GameNetwork/GeneralsOnline/NetworkMesh.h"
#include "GameNetwork/GeneralsOnline/NextGenTransport.h"
#include "GameLogic/VictoryConditions.h"
#include "Common/FileSystem.h"
#include "Common/GameState.h"
#include "Common/InterruptedMatch.h"
#include "Common/MultiplayerSave.h"
#include "Common/PlayerList.h"
#include "Common/Player.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/FileTransfer.h"
#include "GameClient/MapUtil.h"
#include "GameClient/GameText.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "Common/RandomValue.h"
#include "Common/PlayerTemplate.h"
#include "Common/MultiplayerSettings.h"
#include "GameNetwork/NetworkInterface.h"
#include "Common/GlobalData.h"
#include "GameClient/View.h"
#include "GameClient/InGameUI.h"
#include <Lib/PathUtil.h>
#include <cstring>

void showNotificationBox( AsciiString nick, UnicodeString message);

NGMPGame* TheNGMPGame = nullptr;

NGMPGameSlot::NGMPGameSlot()
{
	m_profileID = 0;
	m_wins = 0;
	m_losses = 0;
	m_rankPoints = 0;
	m_favoriteSide = 0;
	m_pingInt = 0;
	m_pingStr.clear();
	m_userID = -1;
}

static LobbyTransfer createLobbyTransfer()
{
	LobbyTransfer::Limits limits;
	limits.maxMessageLength = 8 * 1024;
	limits.maxRequestedChunks = 8;
	limits.resendDelay = 5000; // The connection repeats lost packets itself, this is for a host that was not ready yet
	limits.timeout = 30000;
	return LobbyTransfer(limits, [](LobbyTransfer::PeerID peer, const UnsignedByte *data, Int length) {
		NetworkMesh *mesh = NGMP_OnlineServicesManager::GetNetworkMesh();
		if (mesh)
			mesh->SendLobbyTransferPacket(peer, data, length);
	});
}

static AsciiString getMapBaseName(const AsciiString &mapPath)
{
	AsciiString name = getFileName(mapPath.str());
	FileSystem::removeExtension(name);
	return name;
}

// The lobby server only knows the file name of a map. Returns an empty path if there is no valid one.
static AsciiString getCustomMapPath(const AsciiString &fileName)
{
	const AsciiString name = getMapBaseName(fileName);
	if (name.isEmpty())
		return AsciiString::TheEmptyString;

	AsciiString portablePath = "UserData\\Maps\\";
	portablePath.concat(name);
	portablePath.concat("\\");
	portablePath.concat(name);
	portablePath.concat(".map");
	return TheGameState->portableMapPathToRealMapPath(portablePath);
}

NGMPGame::NGMPGame()
	: m_lobbyTransfer(createLobbyTransfer())
{
	cleanUpSlotPointers();
	setLocalIP(0);
	m_ladderIP.clear();
	m_ladderPort = 0;

	enterGame();

	NGMP_OnlineServices_LobbyInterface* pLobbyInterface = NGMP_OnlineServicesManager::GetInterface<NGMP_OnlineServices_LobbyInterface>();
	if (pLobbyInterface != nullptr)
	{
		SyncWithLobby(pLobbyInterface->GetCurrentLobby());
		UpdateSlotsFromCurrentLobby();
	}
}

NGMPGame::~NGMPGame()
{
	if (TheTacticalView)
	{
		TheTacticalView->setDefaultView(DEG_TO_RADF(TheGlobalData->m_cameraPitch),
			DEG_TO_RADF(TheGlobalData->m_cameraYaw),
			1.0f);
	}
}

void NGMPGame::notePostedMap(const AsciiString &map)
{
	m_postedMap = map;
	m_postedMapExpiry = std::chrono::steady_clock::now() + std::chrono::seconds(10);
}

void NGMPGame::applyLobbyMap(LobbyEntry& lobby)
{
	if (TheMapCache)
	{
		TheMapCache->updateCache();
		// GeneralsX @feature Bluejanis 15/12/2026 Saves are found by their checksum.
		const UnsignedInt saveCRC = MultiplayerSave::getCRCFromDisplayName(lobby.map_name.c_str());
		const AsciiString savePath = saveCRC ? MultiplayerSave::findFile(lobby.map_path.c_str(), saveCRC) : AsciiString::TheEmptyString;
		const MapMetaData *pMap = TheMapCache->findMap(saveCRC ? savePath : AsciiString(lobby.map_path.c_str()));
		if (!pMap && !saveCRC && !lobby.map_name.empty())
		{
			pMap = TheMapCache->findMap(lobby.map_name.c_str());
		}

		// GeneralsX @feature Bluejanis 15/12/2026 A missing custom map gets the path that it is copied to.
		const Bool isOtherMap = pMap && !lobby.map_official && !saveCRC && (pMap->m_isOfficial ||
			getMapBaseName(pMap->m_fileName).compareNoCase(getMapBaseName(lobby.map_path.c_str())) != 0);
		const AsciiString customMapPath = lobby.map_official ? AsciiString::TheEmptyString : getCustomMapPath(lobby.map_path.c_str());

		if (pMap && !isOtherMap)
		{
			getGameSpySlot(0)->setMapAvailability(TRUE);
			setMapCRC(pMap->m_CRC);
			setMapSize(pMap->m_filesize);
			setMap(pMap->m_fileName.isNotEmpty() ? pMap->m_fileName : AsciiString(lobby.map_path.c_str()));
		}
		else if (saveCRC)
		{
			setMap(savePath);
			setMapCRC(saveCRC);
		}
		else
		{
			setMap(customMapPath.isNotEmpty() ? customMapPath : AsciiString(lobby.map_path.c_str()));
		}
	}
	else
	{
		setMap(lobby.map_path.c_str());
	}
}

void NGMPGame::SyncWithLobby(LobbyEntry& lobby)
{
	if (isGameInProgress())
		return;

	const AsciiString lobbyMap = lobby.map_path.c_str();
	if (m_postedMap.isNotEmpty() && (getMapBaseName(m_postedMap).compareNoCase(getMapBaseName(lobbyMap)) == 0 ||
		std::chrono::steady_clock::now() > m_postedMapExpiry))
	{
		m_postedMap.clear();
	}
	// Until the service confirms the host's new map, a snapshot that still shows the old one is not a change.
	if (m_postedMap.isEmpty() || !amIHost())
	{
		const AsciiString previousMap = getMap();
		applyLobbyMap(lobby);
		if (previousMap.compareNoCase(getMap()) != 0)
		{
			fprintf(stderr, "[NGMP] Lobby map changed from '%s' to '%s'\n", previousMap.str(), getMap().str());
			fflush(stderr);
		}
	}

	setSuperweaponRestriction(lobby.limit_superweapons);
	setOldFactionsOnly(lobby.vanilla_teams);
	setUseStats(lobby.track_stats);
	setSeed(lobby.rng_seed);
	setAllowObservers(lobby.allow_observers);
	setHasPassword(lobby.passworded);
	if (m_lobbyRulesLobbyID != lobby.lobbyID || m_hostUserID != lobby.owner)
	{
		resetLobbyRules();
		// The lobby service publishes the name at creation and has no rename operation.
		const auto marker = lobby.name.find("[NoRush:");
		for (Int minutes = NO_RUSH_STEP_MINUTES; minutes <= NO_RUSH_MAX_MINUTES; minutes += NO_RUSH_STEP_MINUTES)
		{
			const std::string tag = "[NoRush:" + std::to_string(minutes) + "]";
			if (marker != std::string::npos && lobby.name.compare(marker, tag.size(), tag) == 0)
			{
				m_advertisedNoRushMinutes = minutes;
				if (amIHost())
					setNoRushMinutes(minutes);
				break;
			}
		}
		m_lobbyRulesLobbyID = lobby.lobbyID;
	}
	m_hostUserID = lobby.owner;
	setExeCRC(lobby.exe_crc);
	setIniCRC(lobby.ini_crc);

	UnicodeString lobbyName = NGMP::UTF8ToUnicode(lobby.name);
	setGameName(lobbyName);

	Money startingCash;
	startingCash.deposit(lobby.starting_cash, FALSE);
	setStartingCash(startingCash);
}

void NGMPGame::UpdateSlotsFromCurrentLobby()
{
	if (m_inProgress)
	{
		return;
	}

	NGMP_OnlineServices_LobbyInterface* pLobbyInterface = NGMP_OnlineServicesManager::GetInterface<NGMP_OnlineServices_LobbyInterface>();
	if (pLobbyInterface == nullptr)
	{
		return;
	}

	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		LobbyMemberEntry pLobbyMember = pLobbyInterface->GetRoomMemberFromIndex(i);

		int playerTemplate = -1;
		if (pLobbyMember.side == -1)
		{
			playerTemplate = PLAYERTEMPLATE_RANDOM;
		}
		else
		{
			playerTemplate = pLobbyMember.side;
		}

		if (pLobbyMember.m_SlotState != SlotState::SLOT_OPEN && pLobbyMember.m_SlotState != SlotState::SLOT_CLOSED)
		{
			bool bIsAI = (pLobbyMember.m_SlotState == SlotState::SLOT_EASY_AI || pLobbyMember.m_SlotState == SlotState::SLOT_MED_AI || pLobbyMember.m_SlotState == SlotState::SLOT_BRUTAL_AI || pLobbyMember.m_SlotState == SlotState::SLOT_MAVERICK_AI || pLobbyMember.m_SlotState == SlotState::SLOT_RUSH_AI);

			if (pLobbyMember.m_SlotIndex >= MAX_SLOTS)
			{
				continue;
			}

			NGMPGameSlot* slot = (NGMPGameSlot*)getSlot(pLobbyMember.m_SlotIndex);
			if (slot == nullptr)
			{
				continue;
			}

			UnicodeString uName = NGMP::UTF8ToUnicode(pLobbyMember.display_name);
			// The service can return stale defaults for custom AIs. GameSlot retains
			// selections across AI changes. Peers receive the host's complete revision below.
			const Bool keepSettings = bIsAI && slot->isAI() && (amIHost() || m_lobbyRulesRevision);
			slot->setState((SlotState)pLobbyMember.m_SlotState, uName, pLobbyMember.m_SlotIndex);
			if (!keepSettings)
			{
				slot->setColor(pLobbyMember.color);
				slot->setTeamNumber(pLobbyMember.team);
				slot->setStartPos(pLobbyMember.startpos);
				slot->setPlayerTemplate(playerTemplate);
			}
			slot->setIP(pLobbyMember.m_SlotIndex);

			if (!bIsAI)
			{
				if (pLobbyMember.m_bIsReady)
				{
					slot->setAccept();
				}
				else
				{
					slot->unAccept();
				}

				slot->setMapAvailability(pLobbyMember.has_map);
				if (slot->m_userID != pLobbyMember.user_id)
					m_lobbyRulesAcknowledgements.erase(pLobbyMember.user_id);
				slot->m_userID = pLobbyMember.user_id;

			}
			else
			{
				slot->setAccept();
				slot->setMapAvailability(true);
				slot->m_userID = -1;
			}
		}
		else
		{
			NGMPGameSlot* slot = (NGMPGameSlot*)getSlot(i);
			if (slot)
			{
				m_lobbyRulesAcknowledgements.erase(slot->m_userID);
				slot->m_userID = -1;
				slot->setState((SlotState)pLobbyMember.m_SlotState);
			}
		}
	}
	restoreRematchSettings();
	updateMapAvailability();
}

// GeneralsX @feature Bluejanis 15/12/2026 The lobby server does not know who has a custom map or a save.
void NGMPGame::updateMapAvailability()
{
	if (!LobbyTransfer::isTransferable(getMap()))
		return;

	const Int localSlotNum = getLocalSlotNum();
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		NGMPGameSlot &slot = m_Slots[i];
		if (!slot.isHuman())
			continue;

		if (i == localSlotNum)
			slot.setMapAvailability(hasSelectedMap());
		else if (amIHost() && (MultiplayerSave::hasSelectedSave(*this) || m_lobbyTransfer.hasAnswered(slot.m_userID)))
			slot.setMapAvailability(m_lobbyTransfer.hasConfirmed(slot.m_userID));
	}
}

// Returns 0 if a host with an older version did not tell us the checksum.
UnsignedInt NGMPGame::getSelectedMapCRC() const
{
	if (amIHost() || MultiplayerSave::hasSelectedSave(*this))
		return getMapCRC();
	return m_lobbyTransfer.getAnnouncedCRC(getMap(), m_hostUserID);
}

Bool NGMPGame::hasSelectedMap() const
{
	const MapMetaData *map = TheMapCache->findMap(getMap());
	const UnsignedInt selectedCRC = getSelectedMapCRC();
	return map && (selectedCRC == 0 || map->m_CRC == selectedCRC);
}

Int NGMPGame::getLobbyNoRushMinutes() const
{
	if (MultiplayerSave::hasSelectedSave(*this))
	{
		const MapMetaData *map = TheMapCache->findMap(getMap());
		return map && map->m_savedMatch ? map->m_savedMatch->noRushMinutes : 0;
	}
	return getNoRushMinutes();
}

void NGMPGame::resetLobbyRules()
{
	m_lobbyRulesRevision = 0;
	m_advertisedNoRushMinutes = 0;
	m_lastLobbyRulesMinutes = 0;
	m_lastAISettings = {};
	m_nextLobbyRulesSend = {};
	m_lobbyRulesAcknowledgements.clear();
	setNoRushMinutes(0);
}

// State zero identifies non-AI slots. Add one to encode Random / None as zero.
NGMPGame::AISettings NGMPGame::getAISettings() const
{
	AISettings settings{};
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const auto &slot = m_Slots[i];
		if (!slot.isAI())
			continue;
		auto p = settings.data() + i * aiStride;
		p[0] = static_cast<uint8_t>(slot.getState());
		p[1] = slot.getTeamNumber() + 1;
		p[2] = slot.getColor() + 1;
		p[3] = slot.getPlayerTemplate() + 1;
		p[4] = slot.getStartPos() + 1;
	}
	return settings;
}

Bool NGMPGame::applyAISettings(const uint8_t *settings, Bool &changed)
{
	// Wait for the service roster to agree before applying any part of a revision.
	const auto current = getAISettings();
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const auto p = settings + i * aiStride;
		if (p[0] != current[i * aiStride] || p[1] > MAX_SLOTS / 2 || p[2] > TheMultiplayerSettings->getNumColors() ||
		    p[3] > ThePlayerTemplateStore->getPlayerTemplateCount() || p[4] > MAX_SLOTS)
			return FALSE;
	}
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const auto p = settings + i * aiStride;
		if (!p[0] || !std::memcmp(p, current.data() + i * aiStride, aiStride))
			continue;
		auto &slot = m_Slots[i];
		slot.setTeamNumber(p[1] - 1);
		slot.setColor(p[2] - 1);
		slot.setPlayerTemplate(p[3] - 1);
		slot.setStartPos(p[4] - 1);
		changed = TRUE;
	}
	return TRUE;
}

Bool NGMPGame::hasLobbyRulesAgreement() const
{
	if (!amIHost())
		return m_lobbyRulesRevision != 0;
	Bool hasPeer = FALSE;
	for (Int i = 0; i < MAX_SLOTS; ++i)
		hasPeer = hasPeer || (i != getLocalSlotNum() && m_Slots[i].isHuman());
	if (!hasPeer)
		return TRUE;
	if (!m_lobbyRulesRevision || getLobbyNoRushMinutes() != m_lastLobbyRulesMinutes || getAISettings() != m_lastAISettings)
		return FALSE;

	NetworkMesh *mesh = NGMP_OnlineServicesManager::GetNetworkMesh();
	if (!mesh)
		return FALSE;
	std::lock_guard<std::recursive_mutex> lock(mesh->GetConnectionsMutex());
	const auto &connections = mesh->GetAllConnections();

	const Int localSlot = getLocalSlotNum();
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (i == localSlot || !m_Slots[i].isHuman())
			continue;
		const auto ack = m_lobbyRulesAcknowledgements.find(m_Slots[i].m_userID);
		const auto peer = connections.find(m_Slots[i].m_userID);
		if (peer == connections.end() || !peer->second.IsValid() ||
			ack == m_lobbyRulesAcknowledgements.end() || ack->second.revision != m_lobbyRulesRevision ||
			ack->second.connection != peer->second.m_hSteamConnection)
			return FALSE;
	}
	return TRUE;
}

// GeneralsX @feature Codex 16/12/2026 Negotiate the rule over the host's authenticated peer connection.
Bool NGMPGame::updateLobbyMessages()
{
	NetworkMesh *mesh = NGMP_OnlineServicesManager::GetNetworkMesh();
	if (!mesh)
		return FALSE;

	const Bool isHost = amIHost();
	const Int minutes = getLobbyNoRushMinutes();
	const AISettings teams = getAISettings();
	if (isHost && (!m_lobbyRulesRevision || minutes != m_lastLobbyRulesMinutes || teams != m_lastAISettings))
	{
		m_lastAISettings = teams;
		m_lastLobbyRulesMinutes = minutes;
		++m_lobbyRulesRevision;
		m_lobbyRulesAcknowledgements.clear();
		m_nextLobbyRulesSend = {};
	}
	const auto now = std::chrono::steady_clock::now();
	const Bool sendRules = isHost && now >= m_nextLobbyRulesSend;
	if (sendRules)
		m_nextLobbyRulesSend = now + std::chrono::seconds(1);

	// Wire format: one minute byte, four little-endian revision bytes, eight little-endian lobby ID bytes, then AI selections, simulation profile and tick rate.
	constexpr Int teamOffset = 13;
	constexpr Int profileOffset = teamOffset + MAX_SLOTS * aiStride;
	uint8_t rules[profileOffset + 2] = { static_cast<uint8_t>(minutes) };
	rules[profileOffset] = AI_RULES_CURRENT;
	rules[profileOffset + 1] = LOGICFRAMES_PER_SECOND;
	std::memcpy(rules + teamOffset, teams.data(), teams.size());
	for (Int i = 0; i < 4; ++i)
		rules[1 + i] = static_cast<uint8_t>(m_lobbyRulesRevision >> (8 * i));
	for (Int i = 0; i < 8; ++i)
		rules[5 + i] = static_cast<uint8_t>(static_cast<uint64_t>(m_lobbyRulesLobbyID) >> (8 * i));
	Bool rulesChanged = FALSE;

	std::lock_guard<std::recursive_mutex> lock(mesh->GetConnectionsMutex());
	for (auto &connection : mesh->GetAllConnections())
	{
		Bool isPlayer = FALSE;
		for (Int i = 0; i < MAX_SLOTS; ++i)
			isPlayer = isPlayer || (m_Slots[i].isHuman() && m_Slots[i].m_userID == connection.first);

		const auto ack = m_lobbyRulesAcknowledgements.find(connection.first);
		if (isPlayer && sendRules && (ack == m_lobbyRulesAcknowledgements.end() ||
			ack->second.connection != connection.second.m_hSteamConnection))
			connection.second.SendPacket(ENetworkChannels::LobbyRules, rules, sizeof(rules));

		SteamNetworkingMessage_t *messages[255] = {};
		const int count = connection.second.Recv(messages, true);
		for (int i = 0; i < count; ++i)
		{
			const uint8_t *data = static_cast<const uint8_t *>(messages[i]->GetData());
			const Int length = static_cast<Int>(messages[i]->m_cbSize);
			if (isPlayer && length > 1 && data[0] == static_cast<uint8_t>(ENetworkChannels::LobbyTransfer))
				m_lobbyTransfer.handleMessage(connection.first, data + 1, length - 1);
			if (isPlayer && length == sizeof(rules) + 1 && data[0] == static_cast<uint8_t>(ENetworkChannels::LobbyRules))
			{
				const uint8_t *payload = data + 1;
				if (isHost)
				{
					if (m_lobbyRulesRevision && std::memcmp(rules, payload, sizeof(rules)) == 0)
						m_lobbyRulesAcknowledgements[connection.first] = {connection.second.m_hSteamConnection, m_lobbyRulesRevision};
				}
				else if (connection.first == m_hostUserID &&
					std::memcmp(rules + 5, payload + 5, 8) == 0 &&
					std::memcmp(rules + profileOffset, payload + profileOffset, 2) == 0 &&
					payload[0] <= NO_RUSH_MAX_MINUTES && payload[0] % NO_RUSH_STEP_MINUTES == 0)
				{
					uint32_t revision = 0;
					for (Int j = 0; j < 4; ++j)
						revision |= static_cast<uint32_t>(payload[1 + j]) << (8 * j);
					const Bool saved = MultiplayerSave::hasSelectedSave(*this);
					if (revision && revision >= m_lobbyRulesRevision &&
						(saved ? payload[0] == minutes : payload[0] == m_advertisedNoRushMinutes) &&
						applyAISettings(payload + teamOffset, rulesChanged))
					{
						// A save owns its timer. Returning to the map must restore the creation setting.
						rulesChanged = rulesChanged || getNoRushMinutes() != m_advertisedNoRushMinutes;
						setNoRushMinutes(m_advertisedNoRushMinutes);
						m_lobbyRulesRevision = revision;
						connection.second.SendPacket(ENetworkChannels::LobbyRules, payload, sizeof(rules));
					}
				}
			}
			messages[i]->Release();
		}
	}
	return rulesChanged;
}

Bool NGMPGame::updateLobbyTransfer(UnicodeString &message)
{
	const Int localSlotNum = getLocalSlotNum();

	// From the start of the match on, the network of the game reads the messages of the connections.
	if (localSlotNum < 0 || isGameInProgress())
	{
		m_lobbyTransfer.stop();
		return FALSE;
	}

	const Bool rulesChanged = updateLobbyMessages();
	if (!LobbyTransfer::isTransferable(getMap()))
	{
		m_lobbyTransfer.stop();
		return rulesChanged;
	}
	updateMapAvailability();

	const Bool isSavedMatch = MultiplayerSave::hasSelectedSave(*this);
	const UnsignedInt mapCRC = getSelectedMapCRC();
	const Bool hasMap = getSlot(localSlotNum)->hasMap();

	// A save runs code paths that are not made for data from strangers. With a password, the players know who the host is.
	const Bool isAllowed = !isSavedMatch || getHasPassword();
	if (!isAllowed && m_passwordHintShownForCRC != mapCRC && (amIHost() || !hasMap))
	{
		m_passwordHintShownForCRC = mapCRC;
		message = TheGameText->FETCH_OR_SUBSTITUTE("GUI:MultiplayerSaveNeedsPassword",
			L"This lobby has no password. The saved match is only copied to other players in a lobby with a password.");
	}

	if (amIHost())
	{
		m_lobbyTransfer.offer(getMap(), mapCRC);

		std::vector<LobbyTransfer::PeerID> players;
		for (Int i = 0; i < MAX_SLOTS; ++i)
		{
			if (i != localSlotNum && m_Slots[i].isHuman())
				players.push_back(m_Slots[i].m_userID);
		}
		if (!isSavedMatch)
			m_lobbyTransfer.announce(players);

		if (message.isEmpty())
		{
			message = m_lobbyTransfer.getNextPlayerStatusText([this](LobbyTransfer::PeerID peer) {
				for (const NGMPGameSlot &slot : m_Slots)
				{
					if (slot.isHuman() && slot.m_userID == peer)
						return slot.getName();
				}
				return UnicodeString::TheEmptyString;
			});
		}
		return rulesChanged || !message.isEmpty();
	}

	if (mapCRC == 0)
		return rulesChanged;

	if (hasMap)
	{
		m_lobbyTransfer.confirm(mapCRC, m_hostUserID);
		return rulesChanged;
	}
	if (!isAllowed)
		return rulesChanged;

	const LobbyTransfer::Event event = m_lobbyTransfer.receive(getMap(), mapCRC, m_hostUserID);
	if (event == LobbyTransfer::EVENT_NONE)
		return rulesChanged;

	message = LobbyTransfer::getEventText(event, getMap());
	if (event == LobbyTransfer::EVENT_RECEIVED)
	{
		TheMapCache->updateCache();
		if (const MapMetaData *map = TheMapCache->findMap(getMap()))
		{
			setMapCRC(map->m_CRC);
			setMapSize(map->m_filesize);
		}
		updateMapAvailability();
	}
	return TRUE;
}

void NGMPGame::cleanUpSlotPointers(void)
{
	for (Int i = 0; i < MAX_SLOTS; ++i)
		setSlotPointer(i, &m_Slots[i]);
}

NGMPGameSlot* NGMPGame::getGameSpySlot(Int index)
{
	GameSlot* slot = getSlot(index);
	DEBUG_ASSERTCRASH(slot && (slot == &(m_Slots[index])), ("Bad game slot pointer\n"));
	return (NGMPGameSlot*)slot;
}

void NGMPGame::init(void)
{
	GameInfo::init();
	UpdateSlotsFromCurrentLobby();
}

void NGMPGame::setPingString(AsciiString pingStr)
{
	m_pingStr = pingStr;
	m_pingInt = 0;
}

Bool NGMPGame::amIHost(void) const
{
	NGMP_OnlineServices_LobbyInterface* pLobbyInterface = NGMP_OnlineServicesManager::GetInterface<NGMP_OnlineServices_LobbyInterface>();
	return pLobbyInterface == nullptr ? false : pLobbyInterface->IsHost();
}

void NGMPGame::resetAccepted(void)
{
	GameInfo::resetAccepted();
}

Int NGMPGame::getLocalSlotNum(void) const
{
	if (!m_inGame)
		return -1;

	NGMP_OnlineServices_AuthInterface* pAuthInterface = NGMP_OnlineServicesManager::GetInterface<NGMP_OnlineServices_AuthInterface>();
	if (pAuthInterface == nullptr)
	{
		return -1;
	}

	int64_t localUserID = pAuthInterface->GetUserID();

	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const NGMPGameSlot* slot = (const NGMPGameSlot*)getConstSlot(i);
		if (slot == NULL) {
			continue;
		}
		if (slot->m_userID == localUserID)
		{
			return i;
		}
	}

	return -1;
}

void NGMPGame::startGame(Int gameID)
{
	// GeneralsX @bugfix fbraz3 30/08/2026 Sync slots from lobby before launching to
	//   ensure m_inGame is set and slot userIDs are populated for getLocalSlotNum()
	fprintf(stderr, "[NGMP] NGMPGame::startGame - synchronizing slots from lobby before launch (gameID=%d)\n", gameID);
	fflush(stderr);

	NGMP_OnlineServices_LobbyInterface* pLobbyInterface =
		NGMP_OnlineServicesManager::GetInterface<NGMP_OnlineServices_LobbyInterface>();
	if (pLobbyInterface != nullptr)
	{
		LobbyEntry& currentLobby = pLobbyInterface->GetCurrentLobby();
		SyncWithLobby(currentLobby);
		UpdateSlotsFromCurrentLobby();
	}

	// Ensure m_inGame is set (may be false on Guest if enterGame() was never called)
	if (!m_inGame)
	{
		fprintf(stderr, "[NGMP] NGMPGame::startGame - m_inGame was false, calling enterGame()\n");
		fflush(stderr);
		enterGame();
	}

	UnsignedInt localIP = 1337;
	setLocalIP(localIP);

	DEBUG_LOG(("NGMPGame::startGame - game id = %d\n", gameID));
	launchGame();
}

AsciiString NGMPGame::generateGameSpyGameResultsPacket(void)
{
	return AsciiString();
}

AsciiString NGMPGame::generateLadderGameResultsPacket(void)
{
	return AsciiString();
}

void NGMPGame::restoreRematchSettings()
{
	if (m_rematchLobby < 0 || m_lobbyRulesLobbyID < 0 || getMap().isEmpty())
		return;
	if (m_rematchLobby != m_lobbyRulesLobbyID || m_rematchOwner != m_hostUserID ||
	    !amIHost() || m_rematchMap.compareNoCase(getMap()) != 0 || MultiplayerSave::hasSelectedSave(*this))
	{
		m_rematchLobby = -1;
		return;
	}

	// Wait for all computer slots. Never restore over a human, a replacement
	// AI or a partially delivered roster. Broadcast as a fresh host revision.
	Bool changed = FALSE;
	if (!applyAISettings(m_rematchSettings.data(), changed))
		return;
	m_rematchLobby = -1;
	if (changed)
	{
		m_lobbyRulesAcknowledgements.clear();
		m_lastAISettings = {};
	}
}

void NGMPGame::launchGame(void)
{
	m_rematchLobby = -1;
	if (amIHost() && !MultiplayerSave::hasSelectedSave(*this))
	{
		m_rematchLobby = m_lobbyRulesLobbyID;
		m_rematchOwner = m_hostUserID;
		m_rematchMap = getMap();
		m_rematchSettings = getAISettings();
	}
	setGameInProgress(TRUE);

	if (TheNetwork != NULL) {
		delete TheNetwork;
		TheNetwork = NULL;
	}

	TheNetwork = NetworkInterface::createNetwork();
	TheNetwork->init();
	TheNetwork->setLocalAddress(getLocalIP(), 8888);
	NextGenTransport* pTransport = new NextGenTransport;
	pTransport->init(getLocalIP(), 8888);
	TheNetwork->attachTransport(pTransport);

	// GeneralsX @feature Bluejanis 15/12/2026 The connections are made for the slots of the saved match.
	const Bool isSavedMatch = MultiplayerSave::hasSelectedSave(*this);
	InterruptedMatch::onOnlineMatchStart();
	const Bool areSlotsAssigned = !isSavedMatch || MultiplayerSave::assignSlots(*this);
	TheNetwork->parseUserList(this);

	if (TheGameLogic->isInGame()) {
		TheGameLogic->clearGameData();
	}

	TheMapCache->updateCache();
	const MapMetaData *pMap = TheMapCache->findMap(getMap());
	if (!pMap && !getMap().isEmpty())
	{
		pMap = TheMapCache->findMap(getFileName(getMap().str()));
	}

	if (pMap == NULL || !areSlotsAssigned)
	{
		fprintf(stderr, "[NGMP] launchGame: Map '%s' not found locally\n", getMap().str());
		fflush(stderr);
		if (TheNetwork != NULL) {
			delete TheNetwork;
			TheNetwork = NULL;
		}
		GSMessageBoxOk(TheGameText->fetch("GUI:Error"), TheGameText->fetch("GUI:CouldNotTransferMap"));

		void PopBackToLobby(void);
		PopBackToLobby();
		return;
	}
	else
	{
		setMap(pMap->m_fileName.isNotEmpty() ? pMap->m_fileName : getMap());
		fprintf(stderr, "[NGMP] launchGame: Map verified successfully: '%s'\n", getMap().str());
		fflush(stderr);
	}

	if (TheTacticalView)
	{
		TheTacticalView->setDefaultView(DEG_TO_RADF(TheGlobalData->m_cameraPitch),
			DEG_TO_RADF(TheGlobalData->m_cameraYaw),
			1.0f);
	}

	if (isSavedMatch)
	{
		MultiplayerSave::queueSavedMatch(getMap(), GAME_INTERNET);
	}
	else
	{
		TheWritableGlobalData->m_pendingFile = getMap();

		GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_NEW_GAME);
		msg->appendIntegerArgument(GAME_INTERNET);

		// GeneralsX @bugfix Codex 16/12/2026 A solo online rematch can reroll without a peer seed exchange.
		Int humanSlots = 0;
		for (Int i = 0; i < MAX_SLOTS; ++i)
		{
			const GameSlot *slot = getConstSlot(i);
			if (slot && slot->isHuman())
				++humanSlots;
		}
		UnsignedInt seed = getSeed();
		if (humanSlots == 1 && amIHost())
		{
			const auto now = std::chrono::steady_clock::now().time_since_epoch();
			seed = static_cast<UnsignedInt>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
			setSeed(seed);
		}
		InitRandom(seed);
	}

	NGMP_OnlineServices_LobbyInterface* pLobbyInterface = NGMP_OnlineServicesManager::GetInterface<NGMP_OnlineServices_LobbyInterface>();
	if (pLobbyInterface != nullptr)
	{
		LobbyEntry& currentLobby = pLobbyInterface->GetCurrentLobby();
		std::string strMapName = currentLobby.map_name;
		const std::string strExt = ".map";
		size_t pos = strMapName.find(strExt);
		if (pos != std::string::npos) { strMapName.erase(pos, strExt.size()); }

		UnicodeString notifMsg;
		notifMsg.format(L"Map: %hs\nPress F5 or INSERT to open the communicator.", strMapName.c_str());
		showNotificationBox(AsciiString::TheEmptyString, notifMsg);
	}
}

void NGMPGame::reset(void)
{
	m_bHasCommittedOutcome = false;
	m_bCommittingOutcome = false;
	m_lobbyTransfer.stop();
	m_passwordHintShownForCRC = 0;
	m_lobbyRulesLobbyID = -1;
	m_hostUserID = -1;
	resetLobbyRules();
	GameInfo::reset();
}

void NGMPGame::StartCountdown()
{
	m_bCountdownStarted = true;
	m_countdownStartTime = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	m_countdownLastCheckTime = m_countdownStartTime;

	std::shared_ptr<WebSocket> pWS = NGMP_OnlineServicesManager::GetWebSocket();
	if (pWS != nullptr)
	{
		pWS->SendData_CountdownStarted();
	}
}

Bool NGMPGame::canKickOnObserversDisabled()
{
	if (getAllowObservers() || TheGameLogic->getGameMode() != GAME_INTERNET || TheGameLogic->getFrame() < 2)
		return FALSE;

	Player *localPlayer = ThePlayerList->getLocalPlayer();
	if (!localPlayer || localPlayer->isPlayerObserver() || !TheVictoryConditions->hasSinglePlayerBeenDefeated(localPlayer))
		return FALSE;

	if (!amIHost())
		return TRUE;

	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *otherPlayer = ThePlayerList->getNthPlayer(i);
		if (!otherPlayer || otherPlayer == localPlayer)
			continue;

		if (otherPlayer->getRelationship(localPlayer->getDefaultTeam()) == ALLIES && !TheVictoryConditions->hasSinglePlayerBeenDefeated(otherPlayer))
			return TRUE;
	}

	return FALSE;
}
