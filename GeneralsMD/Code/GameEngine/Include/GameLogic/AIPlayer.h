/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// AIPlayer.h
// Computerized opponent
// Author: Michael S. Booth, January 2002

#pragma once

#include "Common/GameMemory.h"
#include "GameLogic/AIInfluenceMap.h"
#include "Common/Snapshot.h"

enum { INVALID_SKILLSET_SELECTION = -1 };

class BuildListInfo;
class SpecialPowerModuleInterface;
namespace MaverickAI { struct TacticsScan; }

/**
 * When a team is selected for training, a list of these
 * "work orders" are created, one for each member of the team.
 * This pairs team members with production buildings to keep
 * track of who is building what, and allows us to track if
 * a building was destroyed while in the process of training a unit.
 */
class WorkOrder : public MemoryPoolObject,
									public Snapshot
{

	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE( WorkOrder, "WorkOrder" )

public:

	WorkOrder():m_thing(nullptr), m_factoryID(INVALID_ID), m_isResourceGatherer(false), m_isScout(false), m_numCompleted(0), m_numRequired(1), m_next(nullptr) {};

	Bool isWaitingToBuild();		///< return true if nothing is yet building this unit
	void validateFactory( Player *thisPlayer );			///< verify factoryID still refers to an active object

public:

	const ThingTemplate *m_thing;			///< thing to build
	ObjectID m_factoryID;							///< ID of object that is building this, or zero if no-one is
	WorkOrder *m_next;
	Int			m_numCompleted;					  ///< Number built.
	Int			m_numRequired;					  ///< Number needed.
	Bool		m_required;								///< True if part of minimum requirement.
	Bool		m_isResourceGatherer;			///< True if resource gatherer.
	Bool		m_isScout;								///< True if unit is queued for scouting.

protected:

	// snapshot methods
	virtual void crc( Xfer *xfer ) override;
	virtual void xfer( Xfer *xfer ) override;
	virtual void loadPostProcess() override;

};

inline Bool WorkOrder::isWaitingToBuild()
{
	if (m_factoryID!=INVALID_ID)
		return false;
	if (m_numCompleted >= m_numRequired)
		return false;
	return true;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
class TeamInQueue : public MemoryPoolObject,
										public Snapshot
{

	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE( TeamInQueue, "TeamInQueue"  )

private:

	MAKE_DLINK(TeamInQueue, TeamBuildQueue)				///< the instances of our prototype
	MAKE_DLINK(TeamInQueue, TeamReadyQueue)				///< the instances of our prototype

protected:

	// snapshot methods
	virtual void crc( Xfer *xfer ) override;
	virtual void xfer( Xfer *xfer ) override;
	virtual void loadPostProcess() override;

public:

	TeamInQueue() :
		m_workOrders(nullptr),
		m_team(nullptr),
		m_nextTeamInQueue(nullptr),
		m_sentToStartLocation(false),
		m_reinforcement(false),
		m_stopQueueing(false),
		m_reinforcementID(INVALID_ID),
		m_frameStarted(0),
		m_priorityBuild(FALSE)
	{
	}

	Bool isAllBuilt();				///< Returns true if the team is finished building.
	Bool isBuildTimeExpired();///< Returns true if the team has run out of build time.
	Bool isMinimumBuilt();		///< Returns true if the team has started building at least the minimum number of units.
	Bool includesADozer();		///< Returns true if the team includes a dozer unit.
	Bool areBuildsComplete();	///< Returns true if all units in factories have finished building.
	void disband();						///< Disbands the team (moves units into the default team).
	void stopQueueing() {m_stopQueueing=true;} ///< Stops building new units, just finishes current.

public:

	WorkOrder *m_workOrders;				///< list of work orders
	Bool m_priorityBuild;						///< True if the team is specifically requested.
	Team *m_team;										///< the team that units built by the m_workOrders go into
	TeamInQueue *m_nextTeamInQueue; ///< next
	Int	m_frameStarted;							///< Frame we started building.
	Bool m_sentToStartLocation;			///< Has it been sent to it's start location?
	Bool m_stopQueueing;						///< True if we are to quit queueing units (usually because we ran out of build time.)
	Bool m_reinforcement;						///< True if it is a unit to reinforce an existing team.
	ObjectID m_reinforcementID;			///< True if it is a unit to reinforce an existing team.

};


/**
 * The computer-controlled opponent.
 */
class AIPlayer : public MemoryPoolObject,
								 public Snapshot
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE( AIPlayer, "AIPlayer"  )

public:

	AIPlayer( Player *p );							///< constructor

	virtual Bool computeSuperweaponTarget(const SpecialPowerTemplate *power, Coord3D *pos, Int playerNdx, Real weaponRadius); ///< Calculates best pos for weapon given radius.

public: // AIPlayer interface, may be overridden by AISkirmishPlayer.  jba.

	virtual void update();											///< simulates the behavior of a player

	virtual void newMap();											///< New map loaded call.

	/// Invoked when a unit I am training comes into existence
	virtual void onUnitProduced( Object *factory, Object *unit );

	/// Invoked when a structure I am building comes into existence
	virtual void onStructureProduced( Object *factory, Object *structure );

	virtual void buildSpecificAITeam(TeamPrototype *teamProto, Bool priorityBuild); ///< Builds this team immediately.

	virtual void buildAIBaseDefense(Bool flank); ///< Builds base defense on front or flank of base.

	virtual void buildAIBaseDefenseStructure(const AsciiString &thingName, Bool flank); ///< Builds base defense on front or flank of base.

	virtual void buildSpecificAIBuilding(const AsciiString &thingName); ///< Builds this building as soon as possible.


	virtual void recruitSpecificAITeam(TeamPrototype *teamProto, Real recruitRadius); ///< Builds this team immediately.

	virtual Bool isSkirmishAI() {return false;}
	virtual Player *getAiEnemy() {return nullptr;}	///< Solo AI attacks based on scripting.  Only skirmish auto-acquires an enemy at this point.  jba.
	virtual Bool checkBridges(Object *unit, Waypoint *way) {return false;}
	virtual void repairStructure(ObjectID structure);

	virtual void selectSkillset(Int skillset);

public:
	Bool getBaseCenter(Coord3D *pos) const {*pos = m_baseCenter; return m_baseCenterSet;}
	/// Difficulty level for this player.
	GameDifficulty getAIDifficulty() const;
	void setAIDifficulty(GameDifficulty difficulty) {m_difficulty = difficulty;}
	const char *getStrategy() const { return m_strategy; }
	Bool holdsSneakAttack() const { return m_sneakLoading; }
	Bool reservesSatellite(UnsignedInt frame) const { return (isWingPocket() || raptorWing()) && (frame < m_wingReserveUntil || frame < m_wingScanUntil); }
	Bool isWingPocket() const { return m_wingRole == WingPocket; }
	Bool raptorWing() const { return m_wingRole == WingRaptors; }
	Bool isRushAI() const { return m_isRushAI; }
	void setRushAI(Bool isRush) { m_isRushAI = isRush; }
	Bool isMaverickAI() const { return m_isMaverickAI; }
	void setMaverickAI(Bool isMaverick) { m_isMaverickAI = isMaverick; }
	void buildBySupplies(Int minimumCash, const AsciiString &thingName, Bool ownBaseOnly = FALSE ); ///< Builds a building by supplies.
	void buildSpecificBuildingNearestTeam( const AsciiString &thingName, const Team *team );
	Bool buildUpgrade(const AsciiString &upgrade ); ///< Builds an upgrade.
	/// A team is about to be destroyed.
	void aiPreTeamDestroy( const Team *team );
	/// Is the nearest supply source safe?
 	Bool isSupplySourceSafe( Int minSupplies );
	/// Is a supply source attacked?
	Bool isSupplySourceAttacked();
	/// Does an ally use this supply source, or is it in the base of an ally who can still build there?
	Bool isSupplySourceOfAlly( const Object *supplySource ) const;
	/// Is this place clearly closer to an enemy than to our team?
	Bool isCloserToEnemy( const Coord3D *pos ) const;
	Bool isOnBaseLevel( const Coord3D *pos ) const; ///< Bases can be on a plateau or in a valley.
	Bool isInOwnBase( const Coord3D *pos ) const;
	Bool hasPlannedSupplyCenter() const;
	/// Is there no supply center left with supplies to collect?
	Bool isOutOfSupplies() const;
	/// Without income, the next supply center comes before new units.
	Bool isSavingForSupplyCenter();

	Bool deferBaseDefense(const ThingTemplate *plan) const;
	Bool enoughWingAA(const ThingTemplate *unit) const;
	Bool preferGattling(const ThingTemplate *unit) const;
	Bool wingGuardAssigned(ObjectID id) const;
	Bool hasRadarVanOrOrder(const ThingTemplate *unit) const;
	Bool wingDefenseSite(const Coord3D &pos) const;
	Bool isLocationSafe( const Coord3D *pos, const ThingTemplate *tthing);

	/// Have the team guard a supply center.
	void guardSupplyCenter( Team *team, Int minSupplies );

	void setTeamDelaySeconds(Int delay) {m_teamSeconds = delay;}

	/// Calculates the closest construction zone location based on a template.
	Bool calcClosestConstructionZoneLocation( const ThingTemplate *constructTemplate, Coord3D *location );

protected:

	// snapshot methods
	virtual void crc( Xfer *xfer ) override;
	virtual void xfer( Xfer *xfer ) override;
	virtual void loadPostProcess() override;

	virtual void doBaseBuilding();
	virtual void checkReadyTeams();
	virtual void checkQueuedTeams();
	virtual void doTeamBuilding();
	virtual void doUpgradesAndSkills();
	virtual Object *findDozer(const Coord3D *pos);
	virtual void queueDozer();
	virtual Bool selectTeamToBuild();			///< determine the next team to build
	virtual Bool selectTeamToReinforce( Int minPriority );			///< determine the next team to reinforce
	virtual Bool startTraining( WorkOrder *order, Bool busyOK, AsciiString teamName);	///< find a production building that can handle the order, and start building
	virtual Bool isAGoodIdeaToBuildTeam( TeamPrototype *proto );		///< return true if team should be built
	virtual void processBaseBuilding();		///< do base-building behaviors
	virtual void processTeamBuilding();		///< do team-building behaviors
 	static Int getPlayerSuperweaponValue( Coord3D *center, Int playerNdx, Real radius, Bool includeMilitaryUnits = TRUE, Bool maverickFogFilter = FALSE, Int observerNdx = -1 );
// End of aiplayer interface.

protected:

	MAKE_DLINK_HEAD(TeamInQueue, TeamBuildQueue);		///< List of teams being build
	MAKE_DLINK_HEAD(TeamInQueue, TeamReadyQueue);		///< List of teams built, waiting to reach rally point.

protected:
	Bool isPossibleToBuildTeam( TeamPrototype *proto, Bool requireIdleFactory, Bool &needMoney );		///< return true if team can be considered for building
	Object *buildStructureNow(const ThingTemplate *bldgPlan, BuildListInfo *info );		///< Build a base buiding.
	Object *buildStructureWithDozer(const ThingTemplate *bldgPlan, BuildListInfo *info );		///< Build a base buiding.
	void clearTeamsInQueue();			///< Delete all teams in the build queue.
	void computeCenterAndRadiusOfBase(Coord3D *center, Real *radius);
	Object *findFactory(const ThingTemplate *thing, Bool busyOK); ///< Find a factory to build a unit.  If force is true, may return a busy factory.
	Object *findMaverickUnitFactory(const ThingTemplate *thing);
	const ThingTemplate *cheapestCapturerTemplate();
	Bool queueMaverickDefaultTeamUnit(const ThingTemplate *tmpl, Bool isScout = TRUE);
	void queueUnits();						///< Check the team build list, & queue up units at any idle factories.
	void checkForSupplyCenter( BuildListInfo *info, Object *bldg);
 	void queueSupplyTruck();
	void updateBridgeRepair();
	Bool dozerInQueue();
	Object *findSupplyCenter(Int minSupplies, Bool ownBaseOnly = FALSE);
	void queueNextSupplyCenter();
	static void getPlayerStructureBounds(Region2D *bounds, Int playerNdx, Bool conservative = FALSE );
	void doScouting();
	void updateStartIntel();
	void countStartIntel( Int *enemies, Int *occupied, Int *unchecked ) const;
	Bool nextScoutTarget( Int slot, const Coord3D *from, Coord3D *pos );
	Object *findScout();
	Bool scoutInQueue();
	void queueScout();
	const ThingTemplate *cheapestScoutTemplate();
	void doAdaptiveEconomy();
	void trainCounters();
	void doRushOpening();
	void updateWing();
	void prepareSneakAttack();
	void reinforceThroughTunnels();
	Bool digTunnelNear(Object *worker, const ThingTemplate *tunnel, const Coord3D &center);
	void fireSneakAttack(SpecialPowerModuleInterface *power);
	Int armedValueNear(const Coord3D &pos, Real range, Bool own) const;
	Bool sneakFrontHolds(const Object *front) const;
	void raidFromTunnel(const Object *front, const ThingTemplate *tunnelType);
	Bool playsOil() const;
	Bool isOnOwnSide(const Coord3D &pos) const;
	void captureOil();
	Bool isOilCapturer(ObjectID id) const;
	void digOilTunnels();
	static constexpr Int maxOilCapturers = 4;
	ObjectID m_oilCapturers[maxOilCapturers] = {};
	UnsignedInt m_oilRecruited = 0;
	Coord3D m_sneakFront{};
	UnsignedInt m_sneakWave = 0;
	UnsignedInt m_tunnelUseSeen = 0;
	Bool findMassStrikeTarget(Coord3D *retPos, Real weaponRadius);
	ObjectID m_sneakExit = INVALID_ID;
	UnsignedInt m_sneakOrders = 0;
	UnsignedInt m_sneakLoadStart = 0;
	Bool m_sneakLoading = FALSE;
	Bool m_sneakWorkerDug = FALSE;
	void assignWing();
	void assignRaptorWing();
	void wingSorties();
	void followTunnelStrike();
	Coord3D wingEntrance() const;
	Real wingNearestEnemy() const;
	void rememberGun(const Object *gun, UnsignedInt now);
	void wingFlank();
	void wingSupply();
	enum WingRole { WingPending, WingPocket, WingFlank, WingNone, WingRaptors };
	WingRole m_wingRole = WingPending;
	ObjectID m_wingBomber = INVALID_ID;
	ObjectID m_wingScanTarget = INVALID_ID;
	Coord3D m_wingScanPos{};
	UnsignedInt m_wingScanUntil = 0;
	UnsignedInt m_wingReserveUntil = 0;
	// Briefly remember an observed open runway and the focus of an allied attack.
	ObjectID m_openRunway = INVALID_ID;
	UnsignedInt m_runwaySeen = 0;
	UnsignedInt m_lastRaid = 0;
	ObjectID m_wingPartner = INVALID_ID;
	ObjectID m_wingTarget = INVALID_ID;
	UnsignedInt m_wingLaunch = 0;
	Coord3D m_wingPocket{};
	Coord3D m_wingOil{};
	UnsignedInt m_wingNext = 0;
	ObjectID m_wingTunnel = INVALID_ID;
	UnsignedInt m_wingImpact = 0;
	struct RaptorPair
	{
		ObjectID jet[2];
		ObjectID target;
		UnsignedInt launch;
	};
	static constexpr Int maxRaptorPairs = 16;
	RaptorPair m_volley[maxRaptorPairs] = {};
	Int m_volleySize = 0;
	UnsignedInt m_volleyEnd = 0;
	Bool planRaptorVolley(Object **flight, Int ready, Object **aa, Int guns, const ObjectID *missions, Int missionCount);
	void launchDueRaptorPairs();
	Bool waitsForVolley(ObjectID jet) const;
	Bool isVolleyTarget(ObjectID target) const;
	static constexpr Int wingPosts = 32;
	ObjectID m_routeTarget = INVALID_ID;
	ObjectID m_routeJet[2] = {};
	Coord3D m_routeTurn = {};
	UnsignedInt m_routeDeadline = 0;
	ObjectID m_wingGuard[wingPosts] = {};
	UnsignedInt m_nextBunkerOrder = 0;
	// Guns that turned a sortie back: they still count while the fog hides them again.
	struct HiddenGun
	{
		ObjectID gun = INVALID_ID;
		Coord3D pos = {};
		UnsignedInt until = 0;
	};
	enum { hiddenGunSlots = 6 };
	HiddenGun m_hiddenGuns[hiddenGunSlots] = {};
	Bool rushHasKnownOpponent(const char *faction);
	Int rushWarFactoryLimit();
	void queueRushStructure(KindOfType kind, Int goal);
	Bool queueRushUnit(const char *unitSuffix);
	void investInSecondaryIncome();
	void buildSpecificBuildingNearPosition(const AsciiString &thingName, const Coord3D *location);
	void rebuildInfluence();
	void doTactics();
	void commandTeams(const MaverickAI::TacticsScan &scan);
	void doRetreats();
	void doCapture();
	void doHijack();
	void doUnitAbilities();

protected:

	Player *m_player;									///< the Player we represent

	Bool		m_readyToBuildTeam;				///< True if the team select timer has expired.
	Bool		m_readyToBuildStructure;	///< True if the buildDelay timer has expired.
	Int			m_teamTimer;							///< Counts out the time between teams, as specified by ini.
	Int			m_structureTimer;					///< Counts out the time between structures, as specified by ini.
	Int			m_teamSeconds;						///< How many seconds to delay between teams.

	Int			m_buildDelay;							///< Delay for building in case we are resource or prereq. limited.
	Int			m_teamDelay;							///< Delay for teams in case we are resource or factory prereq. limited.

	Int			m_frameLastBuildingBuilt;	///< When we built the last building.

	GameDifficulty m_difficulty;
	Bool m_isMaverickAI;
	Bool m_isRushAI;
	const char *m_strategy = "Opening";

	enum { MAX_AI_SCOUTS = 2 };
	ObjectID	m_scoutID[MAX_AI_SCOUTS];
	Int				m_scoutTargetFor[MAX_AI_SCOUTS];
	Int				m_scoutTimer;
	UnsignedInt m_scoutSeenFrame[MAX_PLAYER_COUNT];
	UnsignedInt m_startIntelFrame;
	Coord3D			m_maverickLastEnemyPos;
	UnsignedInt m_maverickLastEnemyFrame;
	UnsignedInt m_maverickLastRushFrame;
	Bool			m_startChecked[MAX_PLAYER_COUNT];
	Bool			m_startOccupied[MAX_PLAYER_COUNT];
	Int				m_playerStartNdx[MAX_PLAYER_COUNT];
	Int				m_expansionTimer;
	AIInfluenceMap m_influence;
	ObjectID	m_capturerID;
	ObjectID	m_hijackerID;
	Int				m_tacticsTimer;
	Int				m_retreatTimer;
	Int				m_captureTimer;
	Int				m_hijackTimer;

	Int			m_skillsetSelector;

	Coord3D m_baseCenter; // Center of the initial build list of structures.
	Bool		m_baseCenterSet; // True if baseCenter is valid.
	Real m_baseRadius; // Radius of the initial build list of structures.

	// Bridge repair info.
	enum {MAX_STRUCTURES_TO_REPAIR = 2};
	ObjectID m_structuresToRepair[MAX_STRUCTURES_TO_REPAIR];
	ObjectID m_repairDozer;
	Coord3D  m_repairDozerOrigin;
	Int			 m_structuresInQueue;
	Bool		 m_dozerQueuedForRepair;
	Bool		 m_dozerIsRepairing;			///< the repair dozer is trying to repair the bridge.
	Int			 m_bridgeTimer;

	UnsignedInt	m_supplySourceAttackCheckFrame;
	ObjectID m_attackedSupplyCenter;

	ObjectID m_curWarehouseID;
};
