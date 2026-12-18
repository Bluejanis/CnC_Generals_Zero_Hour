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

// AIPlayer.cpp ///////////////////////////////////////////////////////////////////////////////////
// Computerized opponent
// Author: Michael S. Booth, January 2002
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "Common/GameMemory.h"
#include "Common/GameState.h"
#include "Common/GlobalData.h"
#include "Common/Recorder.h"
#include "Common/PerfTimer.h"
#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/TunnelTracker.h"
#include "Common/Team.h"
#include "Common/ThingFactory.h"
#include "Common/PlayerList.h"
#include "Common/ActionManager.h"
#include "Common/BuildAssistant.h"
#include "Common/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "Common/WellKnownKeys.h"
#include "Common/Xfer.h"
#include "GameClient/ControlBar.h"
#include "GameClient/TerrainVisual.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/GameInfo.h"
#include "GameLogic/Object.h"
#include "GameLogic/AIPlayer.h"
#include "GameLogic/Module/SpecialAbilityUpdate.h"
#include "GameLogic/TeamRecruitment.h"
#include "GameLogic/SidesList.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/AutoHealBehavior.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/PropagandaTowerBehavior.h"
#include "GameLogic/Module/SpecialPowerModule.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/RebuildHoleBehavior.h"
#include "GameLogic/Module/SupplyTruckAIUpdate.h"
#include "GameLogic/Module/SupplyWarehouseDockUpdate.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/PolygonTrigger.h"


#define SUPPLY_CENTER_CLOSE_DIST (20*PATHFIND_CELL_SIZE_F)
// GeneralsX @feature Codex 17/12/2026 Hostile Dawn team roles.
// Select by the actual starts, not player order. The pocket is the corner
// between two perpendicular flanks. Manual mixed teams keep normal tactics.
namespace {
Real wingDist(const Coord3D &a, const Coord3D &b)
{
	return sqr(a.x-b.x) + sqr(a.y-b.y);
}
Bool wingAA(const Object *unit)
{
	const auto name = unit->getTemplate()->getName();
	return strstr(name.str(), "QuadCannon") || strstr(name.str(), "TankGattling") || strstr(name.str(), "GattlingTank");
}
Bool wingFinished(const Object *obj)
{
	return obj && !obj->isEffectivelyDead() && !obj->testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION) &&
		!obj->testStatus(OBJECT_STATUS_SOLD);
}
}



#define USE_DOZER 1

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
AIPlayer::AIPlayer( Player *p ) :
m_player(p),
m_buildDelay(0),
m_teamDelay(0),
m_teamTimer(2),	// Important - don't start building teams until frame 1.
m_structureTimer(2), // Important - don't start building structures until frame 1.
m_readyToBuildTeam(false),
m_readyToBuildStructure(false),
m_structuresInQueue(0),
m_repairDozer(INVALID_ID),
m_skillsetSelector(INVALID_SKILLSET_SELECTION),
m_dozerQueuedForRepair(false),
m_supplySourceAttackCheckFrame(0),
m_attackedSupplyCenter(INVALID_ID),
m_teamSeconds(10),
m_curWarehouseID(INVALID_ID),
m_isMaverickAI(false),
m_isRushAI(false),
m_scoutTimer(1),
m_startIntelFrame(0),
m_maverickLastEnemyFrame(0),
m_maverickLastRushFrame(0),
m_expansionTimer(60 * LOGICFRAMES_PER_SECOND),
m_capturerID(INVALID_ID),
m_hijackerID(INVALID_ID),
m_tacticsTimer(LOGICFRAMES_PER_SECOND / 2),
m_retreatTimer(2 * LOGICFRAMES_PER_SECOND),
m_captureTimer(5 * LOGICFRAMES_PER_SECOND),
m_hijackTimer(5 * LOGICFRAMES_PER_SECOND)
{
	m_frameLastBuildingBuilt = TheGameLogic->getFrame();
	m_maverickLastEnemyPos.zero();
	p->setCanBuildUnits(false); // turn off ai production by default.

	Int i;
	for (i=0; i<MAX_STRUCTURES_TO_REPAIR; i++) {
		m_structuresToRepair[i] = INVALID_ID;
	}
	for (i=0; i<MAX_AI_SCOUTS; i++) {
		m_scoutID[i] = INVALID_ID;
		m_scoutTargetFor[i] = -1;
	}
	for (i=0; i<MAX_PLAYER_COUNT; i++) {
		m_scoutSeenFrame[i] = 0;
		m_startChecked[i] = FALSE;
		m_startOccupied[i] = FALSE;
		m_playerStartNdx[i] = -1;
	}
	m_repairDozerOrigin.zero();
	m_baseCenter.zero();
	m_baseCenterSet = false;
	m_difficulty = TheScriptEngine->getGlobalDifficulty();
	m_teamSeconds = TheAI->getAiData()->m_teamSeconds;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
AIPlayer::~AIPlayer()
{
	clearTeamsInQueue();
}

// ------------------------------------------------------------------------------------------------
/** Invoked when a structure I am building is finished building. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::onStructureProduced( Object *factory, Object *bldg )
{
	m_teamDelay = 0; // Cause the update queues & selection to happen immediately.
	m_buildDelay = 0; // Cause
	/* Find the info building this. */
	BuildListInfo *info;
	for( info = m_player->getBuildList(); info; info = info->getNext() )
	{
		if (info->getObjectID() != bldg->getID()) continue;
		Dict d;
		d.setAsciiString(TheKey_objectName, info->getBuildingName());
		d.setAsciiString(TheKey_objectScriptAttachment, info->getScript());
		// TheSuperHackers @bugfix bobtista 31/10/2025 Preserve scaffold health when AI building construction completes instead of resetting to initial health.
#if RETAIL_COMPATIBLE_CRC
		d.setInt(TheKey_objectInitialHealth, info->getHealth());
#endif
		d.setBool(TheKey_objectUnsellable, info->getUnsellable());

		info->setUnderConstruction(false);
		bldg->updateObjValuesFromMapProperties(&d);
		// clear the under construction status
		bldg->clearStatus( MAKE_OBJECT_STATUS_MASK2( OBJECT_STATUS_UNDER_CONSTRUCTION, OBJECT_STATUS_RECONSTRUCTING ) );

		// UnderConstruction just cleared, so update our upgrades
		bldg->updateUpgradeModules();

		TheScriptEngine->addObjectToCache(bldg);
		TheScriptEngine->runObjectScript(info->getScript(), bldg);
		if (TheGlobalData->m_debugAI) {
			AsciiString bldgName = bldg->getTemplate()->getName();
			bldgName.concat(" - Building completed.");
			TheScriptEngine->AppendDebugMessage(bldgName, false);
		}
		checkForSupplyCenter(info, bldg);
		return;
	}

	// Look in build list & see if this is spawned from a hole.
	for( info = m_player->getBuildList(); info; info = info->getNext() )
	{
		const ThingTemplate *bldgPlan = TheThingFactory->findTemplate( info->getTemplateName() );
		if (!bldgPlan) {
			continue;
		}
		if (!bldgPlan->isEquivalentTo(bldg->getTemplate())) {
			continue; // not the same kind of building we're looking for.
		}
		// check for hole.
		if (info->getObjectID() != INVALID_ID) {
			// used to have a building.
			Object *obj = TheGameLogic->findObjectByID( info->getObjectID() );
			if (obj!=nullptr) {
				if (obj->isKindOf(KINDOF_REBUILD_HOLE)) {
					RebuildHoleBehaviorInterface *rhbi = RebuildHoleBehavior::getRebuildHoleBehaviorInterfaceFromObject( obj );
					if( rhbi ) {
						ObjectID spawnedID = rhbi->getReconstructedBuildingID();
						if (bldg->getID() == spawnedID) {
							DEBUG_LOG(("AI got rebuilt %s", bldgPlan->getName().str()));
							info->setObjectID(bldg->getID());
							return;
						}
					}
				}
			}
		}
	}

	if (TheGameLogic->getFrame()>0) {
		DEBUG_LOG(("***AI PLAYER-Structure not found in production queue."));
	}
}

// ------------------------------------------------------------------------------------------------
/** See if the building is a supply center, and see how many supply trucks we want. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::checkForSupplyCenter( BuildListInfo *info, Object *bldg )
{
	class SupplyCenterDockUpdate;
	// if it is a supply center, I must have boxes
	static const NameKeyType key_centerUpdate = NAMEKEY("SupplyCenterDockUpdate");
	SupplyCenterDockUpdate *centerModule = (SupplyCenterDockUpdate*)bldg->findUpdateModule( key_centerUpdate );
	if( centerModule  )
	{
		info->setSupplyBuilding(true);
		Int desiredGatherers = 0;
		const AISideInfo *resInfo = TheAI->getAiData()->m_sideInfo;
		while (resInfo) {
			if (resInfo->m_side == m_player->getSide()) {
				GameDifficulty difficulty = m_difficulty;
				if (difficulty == DIFFICULTY_EASY) {
					desiredGatherers = resInfo->m_easy;
				}
				if (difficulty == DIFFICULTY_NORMAL) {
					desiredGatherers = resInfo->m_normal;
				}
				if (difficulty == DIFFICULTY_HARD) {
					desiredGatherers = resInfo->m_hard;
				}
			}
			resInfo = resInfo->m_next;
		}
		info->setSupplyBuilding(true);
		info->setCurrentGatherers(-1);
		info->setDesiredGatherers(desiredGatherers+1); // get a freebie with the supply depots.
	}
}

// ------------------------------------------------------------------------------------------------
/** Queue up a supply truck to be built. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::queueSupplyTruck()
{
	Bool truckInQueue = false;
	for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
	{
		TeamInQueue *team = iter.cur();
		WorkOrder *order;
		for( order = team->m_workOrders; order; order = order->m_next )
		{
			// GLA dozers (workers) are also resource gatherers, so make sure it isn't a worker. jba.
			if (order->m_isResourceGatherer) {
				truckInQueue = true;
			}
		}
	}

	if (truckInQueue) {
		return; // already building a supply truck.
	}
	Int totalHarvesters = 0;

	// See how many harvesters we have servicing this supply src.
	// Scan my units.
	Player::PlayerTeamList::const_iterator it;
	for (it = m_player->getPlayerTeams()->begin(); it != m_player->getPlayerTeams()->end(); ++it) {
		for (DLINK_ITERATOR<Team> iter = (*it)->iterate_TeamInstanceList(); !iter.done(); iter.advance()) {
			Team *team = iter.cur();
			if (!team) {
				continue;
			}
			for (DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance()) {
				Object *obj = objIter.cur();
				if (!obj)  continue;
				if (!obj->isKindOf(KINDOF_HARVESTER)) continue;
				if (!obj->getAI()) continue;

				SupplyTruckAIInterface* supplyTruckAI = obj->getAI()->getSupplyTruckAIInterface();
				if( supplyTruckAI )	{
					totalHarvesters++;
				}
			}
		}
	}

	/* Find the info building this. */
	for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
	{
		if (info->isSupplyBuilding() == false) continue;
		Int desiredGatherers = info->getDesiredGatherers();
		if (m_wingRole==WingPocket)
		{
			const Bool shared = wingDist(*info->getLocation(),m_wingPocket)>sqr(425.0f) &&
				(info->getLocation()->x-m_wingPocket.x)*(info->getLocation()->y-m_wingPocket.y)<0;
			desiredGatherers=shared?1:2;
			if (shared)
			{
				// Leave the shared source to a struggling ally. Never interrupt
				// a loaded helicopter on its way to drop off a shipment.
				for (Object *ally=TheGameLogic->getFirstObject();ally;ally=ally->getNextObject())
				{
					if (ally->getControllingPlayer()==m_player || !ally->isKindOf(KINDOF_FS_SUPPLY_CENTER) ||
						m_player->getRelationship(ally->getTeam())!=ALLIES || !wingFinished(ally) ||
						wingDist(*ally->getPosition(),*info->getLocation())>sqr(425.0f)) continue;
					if (ally->getControllingPlayer()->getMoney()->countMoney()<800 &&
						m_player->getMoney()->countMoney()>4500) desiredGatherers=0;
					break;
				}
				if (!desiredGatherers) continue;
			}
		}
		else if (m_wingRole==WingFlank && wingDist(*info->getLocation(),m_wingPocket)<sqr(970.0f))
			desiredGatherers=min(desiredGatherers,m_player->getSide().startsWith("GLA")?5:2);
		Int curGatherers = info->getCurrentGatherers();

		if (curGatherers>=desiredGatherers) {
			// Check & see if any have died.
			Object *supplyCenter = TheGameLogic->findObjectByID(info->getObjectID());
			// Check for supplies.
			if (supplyCenter) {
				if (supplyCenter->isKindOf(KINDOF_REBUILD_HOLE)) {
					continue; // don't consider rebuild holes.
				}
				// Make sure we have a supplies near it.
				Coord3D center = *supplyCenter->getPosition();
				Real radius = SUPPLY_CENTER_CLOSE_DIST + supplyCenter->getGeometryInfo().getBoundingCircleRadius();

				PartitionFilterAcceptByKindOf f1(MAKE_KINDOF_MASK(KINDOF_SUPPLY_SOURCE), KINDOFMASK_NONE);
				PartitionFilterPlayer f2(m_player, false);	// Only find other.
				PartitionFilterOnMap filterMapStatus;

				PartitionFilter *filters[] = { &f1, &f2, &filterMapStatus, nullptr };

				Object *supplySource = ThePartitionManager->getClosestObject(&center, radius, FROM_BOUNDINGSPHERE_2D, filters);
				if (!supplySource) {
					// No supplies.
					continue;
				}
				static const NameKeyType key_warehouseUpdate = NAMEKEY("SupplyWarehouseDockUpdate");
				SupplyWarehouseDockUpdate *warehouseModule = (SupplyWarehouseDockUpdate*)supplySource->findUpdateModule( key_warehouseUpdate );
				if( warehouseModule )	{
					Int availableCash = warehouseModule->getBoxesStored()*TheGlobalData->m_baseValuePerSupplyBox;
					if (availableCash<=0) continue;
					if( m_player->getRelationship(supplySource->getTeam()) == ENEMIES ) {
						continue;
					}
				}
				// Ok, it has supplies available near it.
				checkForSupplyCenter(info, supplyCenter);
				Int curGatherers = 0;
				// See how many harvesters we have servicing this supply src.
				// Scan my units.
				Player::PlayerTeamList::const_iterator it;
				for (it = m_player->getPlayerTeams()->begin(); it != m_player->getPlayerTeams()->end(); ++it) {
					for (DLINK_ITERATOR<Team> iter = (*it)->iterate_TeamInstanceList(); !iter.done(); iter.advance()) {
						Team *team = iter.cur();
						if (!team) {
							continue;
						}
						for (DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance()) {
							Object *obj = objIter.cur();
							if (!obj)  continue;
							if (!obj->isKindOf(KINDOF_HARVESTER)) continue;
							if (!obj->getAI()) continue;

							SupplyTruckAIInterface* supplyTruckAI = obj->getAI()->getSupplyTruckAIInterface();
							if( supplyTruckAI )	{
								ObjectID dock = supplyTruckAI->getPreferredDockID();
								if (dock == supplyCenter->getID()) {
									curGatherers++;
									if (!supplyTruckAI->isCurrentlyFerryingSupplies()) {
										// Note - although this is the ai, we are sending in CMD_FROM_PLAYER.
										// This causes the dock object to stick in the docking interface.
										// The supply truck ai issues dock commands, and they become confused.
										// Thus, player.  jba.  ;(
										obj->getAI()->aiDock(supplyCenter, CMD_FROM_PLAYER);
									}
								}
							}
						}
					}
				}
				//DEBUG_LOG(("Expected %d harvesters, found %d, need %d", info->getDesiredGatherers(),
				//	curGatherers, info->getDesiredGatherers()-curGatherers) );
				info->setCurrentGatherers(curGatherers);
			}
		} else {
			/* See if we have any "loose" harvesters (cause my supply center got nuked.) */
			Player::PlayerTeamList::const_iterator it;
			for (it = m_player->getPlayerTeams()->begin(); it != m_player->getPlayerTeams()->end(); ++it) {
				for (DLINK_ITERATOR<Team> iter = (*it)->iterate_TeamInstanceList(); !iter.done(); iter.advance()) {
					Team *team = iter.cur();
					if (!team) continue;
					for (DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance()) {
						Object *obj = objIter.cur();
						if (!obj)  continue;
						if (!obj->isKindOf(KINDOF_HARVESTER)) continue;
						if (!obj->getAI()) continue;

						SupplyTruckAIInterface* supplyTruckAI = obj->getAI()->getSupplyTruckAIInterface();
						if( supplyTruckAI )	{
							ObjectID dock = supplyTruckAI->getPreferredDockID();
							if (TheGameLogic->findObjectByID(dock)!=nullptr) continue;
							if (supplyTruckAI->isCurrentlyFerryingSupplies() || supplyTruckAI->isForcedIntoWantingState())
							{
								// This thinks he is a gatherer, but doesn't have a preferred dock id.
								Object *center = TheGameLogic->findObjectByID(info->getObjectID());
								if (center) {
									info->setCurrentGatherers(info->getCurrentGatherers()+1);
									// Note - although this is the ai, we are sending in CMD_FROM_PLAYER.
									// This causes the dock object to stick in the docking interface.
									// The supply truck ai issues dock commands, and they become confused.
									// Thus, player.  jba.  ;(
									obj->getAI()->aiDock(center, CMD_FROM_PLAYER);
									DEBUG_LOG(("Re-attaching supply truck to supply center."));
									return;
								}
							}
						}
					}
				}
			}
			if (totalHarvesters >= desiredGatherers*3) {
				continue; // we got lotsa gatherers.
			}
			Bool canBuildUnits = m_player->getCanBuildUnits();
			// If we need a supply truck thingy, turn on unit building for a moment.
			m_player->setCanBuildUnits(true);
			const ThingTemplate *tTemplate = TheThingFactory->firstTemplate();
			while (tTemplate) {
				Bool isSupplyTruck = tTemplate->isKindOf(KINDOF_HARVESTER);
				if (isSupplyTruck) {
					Object *factory = findFactory(tTemplate, false);
					if (factory) {
						// we can build one.
						WorkOrder *order = newInstance(WorkOrder);
						order->m_thing = tTemplate;
						order->m_factoryID = INVALID_ID;
						order->m_numRequired = 1;
						order->m_required = true;
						order->m_isResourceGatherer =true;
						// prepend to head of list
						order->m_next = nullptr;
						TeamInQueue *team = newInstance(TeamInQueue);
						// Put in front of queue.
						prependTo_TeamBuildQueue(team);
						team->m_priorityBuild = true;
						team->m_workOrders = order;
						team->m_frameStarted = TheGameLogic->getFrame();
						// Stick it on the default team
						team->m_team = m_player->getDefaultTeam();
						AsciiString teamName = "Supply truck - building one at the ";
						teamName.concat(factory->getTemplate()->getName());
						TheScriptEngine->AppendDebugMessage(teamName, false);
						m_teamDelay = 0;
						if (info->getCurrentGatherers()==-1) {
							// First one is automatic. jba.
							order->m_factoryID = factory->getID();
							info->setCurrentGatherers(0);
						}	else {
							startTraining( order, team->m_priorityBuild, team->m_team->getName());
						}
						break;
					}
				}
				tTemplate = tTemplate->friend_getNextTemplate();
			}
			m_player->setCanBuildUnits(canBuildUnits);
		}
	}
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
static void deleteQueue(TeamInQueue* o)
{
	if (o)
	{
		deleteInstance(o);
	}
}

// ------------------------------------------------------------------------------------------------
/** Clear the current work order */
// ------------------------------------------------------------------------------------------------
void AIPlayer::clearTeamsInQueue()
{
	removeAll_TeamBuildQueue(deleteQueue);
	removeAll_TeamReadyQueue(deleteQueue);
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Object *AIPlayer::buildStructureNow(const ThingTemplate *bldgPlan, BuildListInfo *info)
{

	// inst-construct the building
	Object *bldg = TheBuildAssistant->buildObjectNow( nullptr,
																						bldgPlan,
																						info->getLocation(),
																						info->getAngle(),
																						m_player );

	// store the object with the build order
	if (bldg)
	{
		Dict d;
		d.setAsciiString(TheKey_objectName, info->getBuildingName());
		d.setAsciiString(TheKey_objectScriptAttachment, info->getScript());
		// TheSuperHackers @bugfix bobtista 31/10/2025 Preserve scaffold health when AI building construction completes instead of resetting to initial health.
#if RETAIL_COMPATIBLE_CRC
		d.setInt(TheKey_objectInitialHealth, info->getHealth());
#endif
		d.setBool(TheKey_objectUnsellable, info->getUnsellable());

		bldg->updateObjValuesFromMapProperties(&d);

		info->setObjectID( bldg->getID() );
		info->setObjectTimestamp( TheGameLogic->getFrame()+1 );	// has to be non-zero, so just add 1.

		// clear the under construction status
		bldg->clearStatus( MAKE_OBJECT_STATUS_MASK2( OBJECT_STATUS_UNDER_CONSTRUCTION, OBJECT_STATUS_RECONSTRUCTING ) );

		// UnderConstruction just cleared, so update our upgrades
		bldg->updateUpgradeModules();

		if (TheGlobalData->m_debugAI) {
			AsciiString bldgName = bldgPlan->getName();
			bldgName.concat(" - Building completed.");
			TheScriptEngine->AppendDebugMessage(bldgName, false);
		}
		TheScriptEngine->addObjectToCache(bldg);
		TheScriptEngine->runObjectScript(info->getScript(), bldg);
		checkForSupplyCenter(info, bldg);
		ExitInterface *exitInterface = bldg->getObjectExitInterface();
		if( exitInterface )
		{
			Coord3D rallyPoint;
			Bool gotOffset = false;
			if (WWMath::Fabs(info->getRallyOffset()->x) > 1.0f || WWMath::Fabs(info->getRallyOffset()->y)>1.0f) {
				gotOffset;
			}
			if (!exitInterface->getNaturalRallyPoint(rallyPoint)) {
				rallyPoint = *info->getLocation();
			}
			if (gotOffset) {
				rallyPoint.x += info->getRallyOffset()->x;
				rallyPoint.y += info->getRallyOffset()->y;
				exitInterface->setRallyPoint(&rallyPoint);
			}
		}
	}
	return bldg;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Object *AIPlayer::buildStructureWithDozer(const ThingTemplate *bldgPlan, BuildListInfo *info)
{
	// Find a dozer.
	Object *dozer = findDozer(info->getLocation());
	if (dozer==nullptr) {
		return nullptr;
	}
	// Check available funds.
	Money *money = m_player->getMoney();
	if (money->countMoney()<bldgPlan->calcCostToBuild(m_player)) {
		return nullptr;
	}
	// construct the building
	Coord3D pos = *info->getLocation();
	pos.z += TheTerrainLogic->getGroundHeight(pos.x, pos.y);
	if( !dozer->getAIUpdateInterface() )
	{
		return nullptr;
	}
	Real angle = info->getAngle();
 	if( TheBuildAssistant->isLocationLegalToBuild( &pos, bldgPlan, angle,
																								 BuildAssistant::NO_ENEMY_OBJECT_OVERLAP,
																								 dozer, m_player ) != LBC_OK ) {
		// If there's enemy units or structures, don't build/rebuild.
		TheTerrainVisual->removeAllBibs();	// isLocationLegalToBuild adds bib feedback, turn it off.  jba.
		return nullptr;
	}

	// GeneralsX @bugfix Bluejanis 16/12/2026 The layout of the AI is larger than some bases, then it built down in the open.
	Bool stayOnBaseLevel = isSkirmishAI() && m_baseCenterSet && !TheGameLogic->isInSinglePlayerGame() &&
		!bldgPlan->isKindOf( KINDOF_FS_BASE_DEFENSE ) && !bldgPlan->isKindOf( KINDOF_FS_SUPPLY_CENTER ) &&
		sqr( pos.x - m_baseCenter.x ) + sqr( pos.y - m_baseCenter.y ) <= sqr( m_baseRadius );

	// validate the the position to build at is valid
	if( (stayOnBaseLevel && !isOnBaseLevel( &pos )) || TheBuildAssistant->isLocationLegalToBuild( &pos, bldgPlan, angle,
																								 BuildAssistant::CLEAR_PATH |
																								 BuildAssistant::TERRAIN_RESTRICTIONS |
																								 BuildAssistant::NO_OBJECT_OVERLAP,
																								 dozer, m_player ) != LBC_OK ) {
			// Warn.
			AsciiString bldgName = bldgPlan->getName();
			bldgName.concat(" - Dozer unable to place.  Attempting to adjust position.");
			TheScriptEngine->AppendDebugMessage(bldgName, false);
			// try to fix.
			Real posOffset;
			Bool valid = false;
			// Wiggle it a little :)
			Real limit = 10*PATHFIND_CELL_SIZE_F;
			if (isSkirmishAI()) {
				limit = 120*PATHFIND_CELL_SIZE_F;
			}
			Coord3D newPos = pos;
			const auto isLegal = [&]( const Coord3D &where ) -> Bool {
				return (!stayOnBaseLevel || isOnBaseLevel( &where )) &&
					TheBuildAssistant->isLocationLegalToBuild( &where, bldgPlan, angle,
						BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS | BuildAssistant::NO_OBJECT_OVERLAP,
						dozer, m_player ) == LBC_OK;
			};
			do {
				for (posOffset = 0; posOffset<limit; posOffset += 2*PATHFIND_CELL_SIZE_F) {
					if (isSkirmishAI()) {
						posOffset += 2*PATHFIND_CELL_SIZE_F;
					}
					Real offset = posOffset/2;
					Real xPos, yPos;
					yPos = pos.y-offset;
					for (xPos = pos.x-offset; xPos <= pos.x+offset; xPos+=PATHFIND_CELL_SIZE_F) {
						if (isSkirmishAI()) xPos += PATHFIND_CELL_SIZE_F;
						newPos.x = xPos;
						newPos.y = yPos;
						valid = isLegal( newPos );
						if (valid) break;
						newPos.y = yPos+posOffset;
						valid = isLegal( newPos );
						if (valid) break;
					}
					if (valid) break;
					xPos = pos.x-offset;
					for (yPos = pos.y-offset; yPos <= pos.y+offset; yPos+=PATHFIND_CELL_SIZE_F) {
						if (isSkirmishAI()) yPos += PATHFIND_CELL_SIZE_F;
						newPos.x = xPos;
						newPos.y = yPos;
						valid = isLegal( newPos );
						if (valid) break;
						newPos.x = xPos+posOffset;
						valid = isLegal( newPos );
						if (valid) break;
					}
					if (valid) break;
				}
				if (valid || !stayOnBaseLevel)
					break;
				stayOnBaseLevel = false;	// The base is full.
			} while (true);
			if (valid) pos = newPos;
			if (!valid) {
				valid = TheBuildAssistant->isLocationLegalToBuild( &pos, bldgPlan, angle,
																						 BuildAssistant::NO_ENEMY_OBJECT_OVERLAP,
																						 dozer, m_player ) == LBC_OK;
				if (!valid) {
					return nullptr;
				}
			}

	}

	TheTerrainVisual->removeAllBibs();	// isLocationLegalToBuild adds bib feedback, turn it off.  jba.
	if (bldgPlan->isKindOf(KINDOF_FS_BASE_DEFENSE) && !m_player->getSide().startsWith("GLA") &&
	    !wingDefenseSite(pos))
		return nullptr;
	const Bool expansion = isSkirmishAI() && !TheGameLogic->isInSinglePlayerGame() &&
		!isInOwnBase(&pos) && !TheGameLogic->isNoRushBase(m_player, pos);
	if (!TheAI->pathfinder()->clientSafeQuickDoesPathExist(dozer->getAI()->getLocomotorSet(),
		dozer->getPosition(), &pos)) {
		if (expansion)
		{
			info->setObjectTimestamp(TheGameLogic->getFrame() + 1);
			return nullptr;
		}
		AsciiString bldgName = bldgPlan->getName();
		bldgName.concat(" - Dozer unable to reach building.  Teleporting.");
		TheScriptEngine->AppendDebugMessage(bldgName, false);
		dozer->setPosition(&pos);
	}

	if (expansion)
	{
		const Bool remoteSupply = TheGameLogic->usesTeamStrategy() && isMaverickAI() &&
			bldgPlan->isKindOf(KINDOF_FS_SUPPLY_CENTER) && m_influence.isBuilt();
		auto escortSupply = [&](Int limit)
		{
			Int escorts = 0;
			for (Object *unit = TheGameLogic->getFirstObject(); unit && escorts < limit; unit = unit->getNextObject())
			{
				if (unit->getControllingPlayer() != m_player || unit->isEffectivelyDead() || unit->isContained() ||
					!unit->isKindOf(KINDOF_CAN_ATTACK) || unit->isKindOf(KINDOF_STRUCTURE) ||
					unit->isKindOf(KINDOF_AIRCRAFT) || unit->isKindOf(KINDOF_DOZER) || unit->isKindOf(KINDOF_HARVESTER) ||
					!unit->getAI() || !unit->getAI()->isIdle())
					continue;
				unit->getAI()->aiAttackMoveToPosition(&pos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
				++escorts;
			}
			if (escorts)
				m_strategy = "Securing supplies";
		};
		if (remoteSupply && m_influence.enemyAt(pos.x, pos.y) > m_influence.friendAt(pos.x, pos.y))
		{
			escortSupply(3);
			info->setObjectTimestamp(TheGameLogic->getFrame() + 1);
			return nullptr;
		}
		// Walk to the final placement before spending money or exposing a foundation.
		const Coord3D &from = *dozer->getPosition();
		if (sqr(from.x - pos.x) + sqr(from.y - pos.y) > sqr(110.0f))
		{
			AIUpdateInterface *ai = dozer->getAI();
			const Coord3D *goal = ai->getGoalPosition();
			if (!ai->isMoving() || !goal || sqr(goal->x - pos.x) + sqr(goal->y - pos.y) > sqr(30.0f))
			{
				// Send one guard with the builder when an uncontested supply has no cover.
				if (remoteSupply && m_influence.friendAt(pos.x, pos.y) <= 0.0f)
					escortSupply(1);
				ai->aiMoveToPosition(&pos, CMD_FROM_AI);
			}
			m_buildDelay = LOGICFRAMES_PER_SECOND / 2;
			return nullptr;
		}
		if (!isLocationSafe(&pos, bldgPlan))
			return nullptr;
	}

	Object *bldg = TheBuildAssistant->buildObjectNow( dozer,
																						bldgPlan,
																						&pos,
																						angle,
																						m_player );



#if defined(RTS_DEBUG)
	if (TheGlobalData->m_debugAI == AI_DEBUG_PATHS)
	{
		extern void addIcon(const Coord3D *pos, Real width, Int numFramesDuration, RGBColor color);
 		RGBColor color;
		color.blue = 0;
		color.red = 1;
		color.green = 0;
		Coord3D myPos;
		myPos = *dozer->getPosition();
		myPos.z = TheTerrainLogic->getGroundHeight( myPos.x, myPos.y ) + 0.5f;
		addIcon(&myPos, 2*PATHFIND_CELL_SIZE_F, 120, color);
		myPos = pos;
		myPos.z = TheTerrainLogic->getGroundHeight( myPos.x, myPos.y ) + 0.5f;
		addIcon(&myPos, 2*PATHFIND_CELL_SIZE_F, 120, color);
		Real dx, dy;
		dx = dozer->getPosition()->x - pos.x;
		dy = dozer->getPosition()->y - pos.y;

		Int count = WWMath::Sqrt(dx*dx+dy*dy)/(PATHFIND_CELL_SIZE_F/2);
		if (count<2) count = 2;
		Int i;
		color.green = 1;
		for (i=1; i<count; i++) {
			myPos.x = dozer->getPosition()->x + (pos.x-dozer->getPosition()->x)*i/count;
			myPos.y = dozer->getPosition()->y + (pos.y-dozer->getPosition()->y)*i/count;
			myPos.z = TheTerrainLogic->getGroundHeight( myPos.x, myPos.y ) + 0.5f;
			addIcon(&myPos, PATHFIND_CELL_SIZE_F/2, 120, color);

		}
	}
#endif

	// store the object with the build order
	if (bldg)
	{
		ExitInterface *exitInterface = bldg->getObjectExitInterface();
		if( exitInterface )
		{
			Coord3D rallyPoint;
			Bool gotOffset = false;
			if (WWMath::Fabs(info->getRallyOffset()->x) > 1.0f || WWMath::Fabs(info->getRallyOffset()->y)>1.0f) {
				gotOffset;
			}
			if (!exitInterface->getNaturalRallyPoint(rallyPoint)) {
				rallyPoint = *info->getLocation();
			}
			if (gotOffset) {
				rallyPoint.x += info->getRallyOffset()->x;
				rallyPoint.y += info->getRallyOffset()->y;
				exitInterface->setRallyPoint(&rallyPoint);
			}
		}
		info->setObjectID( bldg->getID() );
		info->setObjectTimestamp( TheGameLogic->getFrame()+1 );	// Has to be non-zero, so add 1.
		info->setUnderConstruction(true);

		if (TheGlobalData->m_debugAI) {
			AsciiString bldgName = bldgPlan->getName();
			bldgName.concat(" - Building started.");
			TheScriptEngine->AppendDebugMessage(bldgName, false);
		}
	}
	TheTerrainVisual->removeAllBibs();	// isLocationLegalToBuild adds bib feedback, turn it off.  jba.
	return bldg;
}

// ------------------------------------------------------------------------------------------------
/** Build our base. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::processBaseBuilding()
{
	//
	// Refresh base buildings. Scan through list, if a building is missing,
	// rebuild it, unless it's rebuild count is zero.
	//
	if (m_readyToBuildStructure)
	{

		for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
		{
			AsciiString name = info->getTemplateName();
			if (name.isEmpty()) continue;
			const ThingTemplate *bldgPlan = TheThingFactory->findTemplate( name );
			if (!bldgPlan) {
				DEBUG_LOG(("*** ERROR - Build list building '%s' doesn't exist.", name.str()));
				continue;
			}
			// check for hole.
			if (info->getObjectID() != INVALID_ID) {
				// used to have a building.
				Object *bldg = TheGameLogic->findObjectByID( info->getObjectID() );
				if (bldg==nullptr) {
					// got destroyed.
					ObjectID priorID;
					priorID = info->getObjectID();
					info->setObjectID(INVALID_ID);
					info->setObjectTimestamp(TheGameLogic->getFrame()+1);
					// Scan for a GLA hole.	KINDOF_REBUILD_HOLE
					Object *obj;
					for( obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() ) {
						if (!obj->isKindOf(KINDOF_REBUILD_HOLE)) continue;
						RebuildHoleBehaviorInterface *rhbi = RebuildHoleBehavior::getRebuildHoleBehaviorInterfaceFromObject( obj );
						if( rhbi ) {
							ObjectID spawnerID = rhbi->getSpawnerID();
							if (priorID == spawnerID) {
								DEBUG_LOG(("AI Found hole to rebuild %s", bldgPlan->getName().str()));
								info->setObjectID(obj->getID());
							}
						}
 					}
				}	else {
					if (bldg->getControllingPlayer() == m_player) {
						// Check for built or dozer missing.
						if( bldg->getStatusBits().test( OBJECT_STATUS_UNDER_CONSTRUCTION ) )
						{
							// make sure dozer is working on him.
							ObjectID builder = bldg->getBuilderID();
							Object* myDozer = TheGameLogic->findObjectByID(builder);
							if (myDozer==nullptr) {
								DEBUG_LOG(("AI's Dozer got killed.  Find another dozer."));
 								myDozer = findDozer(bldg->getPosition());
								if (myDozer==nullptr || myDozer->getAI()==nullptr) {
									continue;
								}
								myDozer->getAI()->aiResumeConstruction(bldg, CMD_FROM_AI);
							}	else {
								// make sure he is building.
								myDozer->getAI()->aiResumeConstruction(bldg, CMD_FROM_AI);
							}
						}
					} else {
						// oops, got captured.
						info->setObjectID(INVALID_ID);
						info->setObjectTimestamp(TheGameLogic->getFrame()+1);
					}
				}
			}
			if (info->getObjectID()==INVALID_ID && info->getObjectTimestamp()>0) {
				// this object was built at some time, and got destroyed at or near objectTimestamp.
				// Wait a few seconds before initiating a rebuild.
				if (info->getObjectTimestamp()+TheAI->getAiData()->m_rebuildDelaySeconds*LOGICFRAMES_PER_SECOND > TheGameLogic->getFrame()) {
					continue;
				}	else {
					DEBUG_LOG(("Enabling rebuild for %s", info->getTemplateName().str()));
					info->setObjectTimestamp(0); // ready to build.
				}
			}
			// check if this building has any "rebuilds" left
			if (info->isBuildable())
			{
				Object *bldg = TheGameLogic->findObjectByID( info->getObjectID() );

				if (bldg == nullptr)
				{


					if (deferBaseDefense(bldgPlan))
						continue;

#ifdef USE_DOZER
					// dozer-construct the building
					bldg = buildStructureWithDozer(bldgPlan, info);
					// store the object with the build order
					if (bldg)
					{
						info->setObjectID( bldg->getID() );
						info->decrementNumRebuilds();

						m_readyToBuildStructure = false;
						m_structureTimer = TheAI->getAiData()->m_structureSeconds*static_cast<float>(LOGICFRAMES_PER_SECOND);
						if (m_player->getMoney()->countMoney() < TheAI->getAiData()->m_resourcesPoor) {
							m_structureTimer = m_structureTimer/TheAI->getAiData()->m_structuresPoorMod;
						}	else if (m_player->getMoney()->countMoney() > TheAI->getAiData()->m_resourcesWealthy) {
							m_structureTimer = m_structureTimer/TheAI->getAiData()->m_structuresWealthyMod;
						}
						m_frameLastBuildingBuilt = TheGameLogic->getFrame();
						// only build one building per delay loop
						break;
					}

#else
					// force delay between rebuilds
					Int framesToBuild = bldgPlan->calcTimeToBuild(m_player);
					if (TheGameLogic->getFrame() - m_frameLastBuildingBuilt < framesToBuild)
					{
						m_buildDelay = framesToBuild - (TheGameLogic->getFrame() - m_frameLastBuildingBuilt);
						return;
					}	else {
						// building is missing, (re)build it
						// deduct money to build, if we have it
						Int cost = bldgPlan->calcCostToBuild( m_player );
						if (m_player->getMoney()->countMoney() >= cost)
						{
							// we have the money, deduct it
							m_player->getMoney()->withdraw( cost );

							// inst-construct the building
							bldg = buildStructureNow(bldgPlan, info);
							// store the object with the build order
							if (bldg)
							{
								info->setObjectID( bldg->getID() );
								info->decrementNumRebuilds();

								m_readyToBuildStructure = false;
								m_structureTimer = TheAI->getAiData()->m_structureSeconds*LOGICFRAMES_PER_SECOND;
								if (m_player->getMoney()->countMoney() < TheAI->getAiData()->m_resourcesPoor) {
									m_structureTimer = m_structureTimer/TheAI->getAiData()->m_structuresPoorMod;
								}	else if (m_player->getMoney()->countMoney() > TheAI->getAiData()->m_resourcesWealthy) {
									m_structureTimer = m_structureTimer/TheAI->getAiData()->m_structuresWealthyMod;
								}
								m_frameLastBuildingBuilt = TheGameLogic->getFrame();
								// only build one building per delay loop
								break;
							}
						}
					}
#endif
				}
			}
		}
	}
}

//-------------------------------------------------------------------------------------------------
/** A team is about to be destroyed */
//-------------------------------------------------------------------------------------------------
void AIPlayer::aiPreTeamDestroy( const Team *deletedTeam )
{
	{
		for (DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
		{
			TeamInQueue *team = iter.cur();
			if (team->m_team == deletedTeam) {
				// The members of the team all got killed before we could finish building the team.
				removeFrom_TeamBuildQueue(team);
				deleteInstance(team);
				iter = iterate_TeamBuildQueue();
			}
		}
	}
	{
		for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamReadyQueue(); !iter.done(); iter.advance())
		{
			TeamInQueue *team = iter.cur();
			if (team->m_team == deletedTeam) {
				// The members of the team all got killed before we could activate the team.
				removeFrom_TeamReadyQueue(team);
				deleteInstance(team);
				iter = iterate_TeamReadyQueue();
			}
		}
	}
}

//-------------------------------------------------------------------------------------------------
/** Guard supply center */
//-------------------------------------------------------------------------------------------------
void AIPlayer::guardSupplyCenter( Team *team, Int minSupplies )
{
	m_supplySourceAttackCheckFrame = 0; // force check.
	Object *warehouse = nullptr;
	if (isSupplySourceAttacked()) {
		warehouse = TheGameLogic->findObjectByID(m_attackedSupplyCenter);
	}
	if (warehouse==nullptr) {
		warehouse = findSupplyCenter(minSupplies);
	}
	if (warehouse) {

		AIGroupPtr theGroup = TheAI->createGroup();
		if (!theGroup) {
			return;
		}
#if RETAIL_COMPATIBLE_AIGROUP
		team->getTeamAsAIGroup(theGroup);
#else
		team->getTeamAsAIGroup(theGroup.Peek());
#endif
		Coord3D location = *warehouse->getPosition();
		// It's probably a defensive move - position towards the enemy.
		Region2D bounds;
		Int enemyNdx = TheScriptEngine->getSkirmishEnemyPlayer()->getPlayerIndex();
		getPlayerStructureBounds(&bounds, enemyNdx);
		Coord3D offset;
		offset.zero();
		offset.x = location.x - (bounds.lo.x+bounds.hi.x)*0.5f;
		offset.y = location.y - (bounds.lo.y+bounds.hi.y)*0.5f;
		offset.normalize();
		Real radius = warehouse->getGeometryInfo().getBoundingCircleRadius()*0.8f;

		location.x -= offset.x*radius;
		location.y -= offset.y*radius;
		theGroup->groupGuardPosition( &location, GUARDMODE_NORMAL, CMD_FROM_SCRIPT );

	}
}

//-------------------------------------------------------------------------------------------------
/** Is a supply source attacked? */
//-------------------------------------------------------------------------------------------------
Bool AIPlayer::isSupplySourceAttacked()
{
	// TheSuperHackers @bugfix WebbontheWeb 27/09/2026 No longer scans for supply source attacks for just the last 10 frames.
	// A prior EA comment indicated that the intent was to look for 10 seconds into the attack history.
	const Int RefreshRate = 10;
#if RETAIL_COMPATIBLE_CRC
	const Int ScanWindow = 10;
#else
	const Int ScanWindow = 10 * LOGICFRAMES_PER_SECOND;
#endif
	UnsignedInt curFrame = TheGameLogic->getFrame();
	if (curFrame==0) {
		m_supplySourceAttackCheckFrame = curFrame + RefreshRate;
		return false; // can't be attacked on first frame.
	}
	m_attackedSupplyCenter = INVALID_ID;
	if (curFrame < m_supplySourceAttackCheckFrame) {
		return false;
	}
	if (m_player->getAttackedFrame() + ScanWindow < curFrame) {
		return false; // haven't been attacked recently.
	}
	m_supplySourceAttackCheckFrame = curFrame + RefreshRate;

	// Scan my units.
	Player::PlayerTeamList::const_iterator it;
	for (it = m_player->getPlayerTeams()->begin(); it != m_player->getPlayerTeams()->end(); ++it) {
		for (DLINK_ITERATOR<Team> iter = (*it)->iterate_TeamInstanceList(); !iter.done(); iter.advance()) {
			Team *team = iter.cur();
			if (!team) {
				continue;
			}
			for (DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance()) {
				Object *obj = objIter.cur();
				if (!obj) {
					continue;
				}
				if (!obj->isKindOf(KINDOF_CASH_GENERATOR) && !obj->isKindOf(KINDOF_DOZER) &&
					!obj->isKindOf(KINDOF_HARVESTER)) {
					continue;
				}
				// check for attacked.
				BodyModuleInterface *body = obj->getBodyModule();
				if (body) {
					const DamageInfo *info = body->getLastDamageInfo();
					if (info) {
						if (info->out.m_noEffect) {
							continue;
						}
						const UnsignedInt *lastDamageTimestamp = body->getLastDamageTimestamp();
						if (lastDamageTimestamp && *lastDamageTimestamp + ScanWindow > curFrame) {
							// winner.
							m_attackedSupplyCenter = obj->getID();
							return true;
						}
					}
				}
			}
		}
	}
	return false;
}

//-------------------------------------------------------------------------------------------------
/** Is the nearest supply source safe? */
//-------------------------------------------------------------------------------------------------
Bool AIPlayer::isSupplySourceSafe( Int minSupplies )
{
	Object *warehouse = findSupplyCenter(minSupplies);
	if (warehouse==nullptr) return true; // it's safe cause it doesn't exist.
	return (isLocationSafe(warehouse->getPosition(), warehouse->getTemplate()));
}

//-------------------------------------------------------------------------------------------------
/** Is this location safe for building this thing? */
// GeneralsX @bugfix Codex 16/12/2026 Harmless effects such as spy satellite markers do not threaten construction.
static Bool maverickTemplateHasModule(const ThingTemplate *tmpl, const char *moduleName);

class PartitionFilterConstructionThreat : public PartitionFilter
{
public:
	Bool allow(Object *obj) override
	{
		return obj->isKindOf(KINDOF_CAN_ATTACK) || obj->isKindOf(KINDOF_STRUCTURE) ||
			obj->isKindOf(KINDOF_MINE) || obj->isKindOf(KINDOF_CLEANUP_HAZARD);
	}
};

//-------------------------------------------------------------------------------------------------
static Int openingStyle(const Player *player)
{
	const UnsignedInt seed = TheGameInfo ? TheGameInfo->getSeed() : 0;
	return ((seed ^ (seed >> 16)) + 7u * player->getPlayerIndex()) % 3u;
}

static Bool rushIsStalled(Player *player)
{
	const auto *logic = TheGameLogic;
	if (!logic->usesTeamStrategy() || logic->getNoRushMinutes() != 0 ||
		TheGameLogic->getFrame() < 90u * LOGICFRAMES_PER_SECOND)
		return FALSE;
	ScoreKeeper *score = player->getScoreKeeper();
	return score->getTotalUnitsLost() >= 4 + score->getTotalUnitsDestroyed() &&
		score->getTotalBuildingsDestroyed() == 0;
}

static UnsignedInt mobilizationFrames()
{
	const UnsignedInt duration = TheGameLogic->getNoRushEndFrame();
	return min(180u * LOGICFRAMES_PER_SECOND, duration * 3u / 10u);
}

static Bool preparingArmy()
{
	return TheGameLogic->usesTeamStrategy() && TheGameLogic->isNoRushActive() &&
		TheGameLogic->getFrame() + mobilizationFrames() >= TheGameLogic->getNoRushEndFrame();
}

// Restrict fixed emplacements to the central approach and the lane to the oil.
Bool AIPlayer::wingDefenseSite(const Coord3D &pos) const
{
	if (!TheGameLogic->usesWingCoordination() || (m_wingRole != WingFlank && !isWingPocket()))
		return TRUE;
	const Real dx = pos.x - m_baseCenter.x, dy = pos.y - m_baseCenter.y;
	const Real d2 = sqr(dx) + sqr(dy);
	if (d2 < sqr(355.0f) || d2 > sqr(710.0f))
		return FALSE;
	auto faces = [&](Real x, Real y) {
		x -= m_baseCenter.x;
		y -= m_baseCenter.y;
		const Real dot = dx*x + dy*y;
		return dot > 0 && sqr(dot) > 0.76f * d2 * (sqr(x) + sqr(y));
	};
	return faces(1750.0f, 1750.0f) || (m_wingRole == WingFlank && faces(m_wingOil.x, m_wingOil.y));
}

Bool AIPlayer::deferBaseDefense(const ThingTemplate *plan) const
{
	if (TheGameLogic->usesWingSupport() && m_wingRole == WingFlank && strstr(plan->getName().str(), "StingerSite"))
		return TRUE;
	if (!plan->isKindOf(KINDOF_FS_BASE_DEFENSE))
		return FALSE;
	if (TheGameLogic->isNoRushEconomyPhase())
		return TRUE;
	if (!isRushAI() || TheGameLogic->getNoRushMinutes() || maverickTemplateHasModule(plan, "TunnelContain"))
		return FALSE;
	if (!TheGameLogic->usesTeamStrategy())
		return TheGameLogic->getFrame() < 180u * LOGICFRAMES_PER_SECOND && m_player->getSide().startsWith("GLA");
	return TheGameLogic->getFrame() < 180u * LOGICFRAMES_PER_SECOND && !rushIsStalled(m_player);
}

Bool AIPlayer::isLocationSafe(const Coord3D *pos, const ThingTemplate *tthing )
{
	if (tthing == nullptr) return 0;
	if (TheGameLogic->isNoRushBase(m_player, *pos))
		return TRUE;

	// See if we have enemies.
	Real radius = TheAI->getAiData()->m_supplyCenterSafeRadius;
	radius += tthing->getTemplateGeometryInfo().getBoundingCircleRadius();

	// only consider enemies.
	PartitionFilterPlayerAffiliation	filterTeam(m_player, (ALLOW_ALLIES|ALLOW_NEUTRAL), false);

	// and only stuff that is not dead
	PartitionFilterAlive filterAlive;

	// and only stuff that isn't stealthed (and not detected)
	// (note that stealthed allies aren't hidden from us, but we're only looking for enemies here)
	PartitionFilterRejectByObjectStatus filterStealth( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_STEALTHED ),
																										 MAKE_OBJECT_STATUS_MASK2( OBJECT_STATUS_DETECTED, OBJECT_STATUS_DISGUISED ) );

	// (optional) only stuff that is significant
	PartitionFilterInsignificantBuildings filterInsignificant(true, false);

	PartitionFilterRejectByKindOf	filterHarvesters(MAKE_KINDOF_MASK(KINDOF_HARVESTER), KINDOFMASK_NONE);

	PartitionFilterRejectByKindOf	filterDozer(MAKE_KINDOF_MASK(KINDOF_DOZER), KINDOFMASK_NONE);

	PartitionFilter *filters[16];
	Int numFilters = 0;
	PartitionFilterConstructionThreat filterThreat;
	if (isSkirmishAI() && !TheGameLogic->isInSinglePlayerGame())
		filters[numFilters++] = &filterThreat;
	filters[numFilters++] = &filterTeam;
	filters[numFilters++] = &filterAlive;
	filters[numFilters++] = &filterStealth;

	filters[numFilters++] = &filterInsignificant;
	filters[numFilters++] = &filterHarvesters;
	filters[numFilters++] = &filterDozer;
	filters[numFilters] = nullptr;

	Object *enemy = ThePartitionManager->getClosestObject(  pos, radius, FROM_BOUNDINGSPHERE_2D, filters );
	if (enemy!=nullptr) {
		return false;
	}
	return true;

}


// ------------------------------------------------------------------------------------------------
/** Invoked when a unit I am training comes into existence */
// ------------------------------------------------------------------------------------------------
void AIPlayer::onUnitProduced( Object *factory, Object *unit )
{
	Bool found = false;
	// TheSuperHackers @fix Mauller 26/04/2025 Fixes uninitialized variable.
	// To keep retail compatibility it needs to be set true in VS6 builds.
#if defined(_MSC_VER) && _MSC_VER < 1300
	Bool supplyTruck = true;

#if RTS_GENERALS
	// A special initialization case for the call site in SpawnBehavior::createSpawn
	// to mimic the initialization behavior in the retail Generals binary.
	if (TheGameLogic->m_onUnitProducedZeroInit)
	{
		supplyTruck = false;
	}
#endif

#else
	Bool supplyTruck = false;
#endif

	// factory could be null at the start of the game.
	if (factory == nullptr) {
		return;
	}

	for (DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
	{
		TeamInQueue *team = iter.cur();
		// find work order entry and delete it
		WorkOrder *order;
		if (found) break;
		for( order = team->m_workOrders; order; order = order->m_next )
		{
			if (order->m_factoryID == factory->getID() && order->m_numCompleted < order->m_numRequired && unit->getTemplate()->isEquivalentTo(order->m_thing))
			{
				// found associated order, mark it complete.
				order->m_numCompleted++;
				// put new unit into the team under construction
				if (team->m_team)
					unit->setTeam( team->m_team );
				if (team->m_reinforcement) {
					team->m_reinforcementID = unit->getID();
				}
				AIUpdateInterface *ai = unit->getAIUpdateInterface();
				if (team->m_team->getPrototype()->getTemplateInfo()->m_hasHomeLocation) {
					if (ai) {
						std::vector<Coord3D> path;
						path.push_back( *ai->getGoalPosition() );
						path.push_back(team->m_team->getPrototype()->getTemplateInfo()->m_homeLocation);
						ai->aiFollowExitProductionPath(&path, nullptr, CMD_FROM_AI);
					}
				}

				order->m_factoryID = INVALID_ID; // no longer using this factory.
				if (ai) {
					// tell it to start gathering resources.
					// Here is the special bit for this exit style, force wanting on SupplyTruck types
					SupplyTruckAIInterface* supplyTruckAI = ai->getSupplyTruckAIInterface();
					if( supplyTruckAI )	{
						if (order->m_isResourceGatherer) {
							supplyTruck = true;
						} else {
							supplyTruck = false;
						}
						supplyTruckAI->setForceWantingState(supplyTruck);
						if (supplyTruck) {
							// assign to a supply depot.
							for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
							{
								if (info->isSupplyBuilding() && info->getDesiredGatherers()>0 &&
									info->getDesiredGatherers()>info->getCurrentGatherers()) {
										Object *obj = TheGameLogic->findObjectByID(info->getObjectID());
										if (obj) {
											info->setCurrentGatherers(info->getCurrentGatherers()+1);
											// Note - although this is the ai, we are sending in CMD_FROM_PLAYER.
											// This causes the dock object to stick in the docking interface.
											// The supply truck ai issues dock commands, and they become confused.
											// Thus, player.  jba.  ;(
											ai->aiDock(obj, CMD_FROM_PLAYER);
										}
									}
							}

						}
					}
				}
				found = true;
				break;
			}
		}
	}
	if (!supplyTruck && unit->isKindOf(KINDOF_DOZER)) {
		if (m_dozerQueuedForRepair) {
			m_repairDozer = unit->getID();
			m_dozerQueuedForRepair =false;
		} else {
			m_buildDelay = 0;
			m_structureTimer = 1;
		}
	}
	if (!found) {
		DEBUG_LOG(("***AI PLAYER-Unit not found in production queue."));
	}

	m_teamDelay = 0; // Cause the update queues & selection to happen immediately.
}

//----------------------------------------------------------------------------------------------------------
/**
 * Find a good spot to fire a superweapon.
 */
static Bool maverickKnowsAbout(const Object *obj, Int observerNdx);

// Aim at the densest group of enemy units and buildings across all opponents.
Bool AIPlayer::findMassStrikeTarget(Coord3D *retPos, Real weaponRadius)
{
	struct Asset
	{
		Coord3D pos;
		Real value;
	};
	std::vector<Asset> assets;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || m_player->getRelationship(o->getTeam()) != ENEMIES ||
		    !(o->isKindOf(KINDOF_STRUCTURE) || o->isKindOf(KINDOF_INFANTRY) || o->isKindOf(KINDOF_VEHICLE) ||
		      o->isKindOf(KINDOF_AIRCRAFT)) ||
		    (o->isKindOf(KINDOF_AIRCRAFT) && o->isSignificantlyAboveTerrain()) ||
		    (isMaverickAI() && !maverickKnowsAbout(o, m_player->getPlayerIndex())) ||
		    TheGameLogic->isNoRushProtected(o, m_player))
			continue;
		Real value = o->getTemplate()->calcCostToBuild(o->getControllingPlayer());
		// Superweapons cannot destroy command centers or other superweapons.
		if (o->isKindOf(KINDOF_COMMANDCENTER) || o->isKindOf(KINDOF_FS_SUPERWEAPON))
			value /= 10;
		if (value > 0)
			assets.push_back({*o->getPosition(), value});
	}

	const Real radius = max(weaponRadius, 4 * PATHFIND_CELL_SIZE_F);
	auto damage = [&](const Coord3D &center) {
		Real total = 0;
		for (const Asset &asset : assets)
		{
			const Real distance = wingDist(asset.pos, center);
			if (distance < sqr(radius))
				total += asset.value * (1.0f - WWMath::Sqrtf(distance) / (2 * radius));
		}
		return total;
	};
	Real best = 0;
	Coord3D target = {};
	for (const Asset &asset : assets)
	{
		const Real value = damage(asset.pos);
		if (value > best)
		{
			best = value;
			target = asset.pos;
		}
	}
	if (best <= 0)
		return FALSE;

	Coord3D center = {};
	Real weight = 0;
	for (const Asset &asset : assets)
	{
		if (wingDist(asset.pos, target) < sqr(radius))
		{
			center.x += asset.pos.x * asset.value;
			center.y += asset.pos.y * asset.value;
			weight += asset.value;
		}
	}
	center.x /= weight;
	center.y /= weight;
	if (damage(center) > best)
		target = center;
	target.z = TheTerrainLogic->getGroundHeight(target.x, target.y);
	*retPos = target;
	return TRUE;
}

Bool AIPlayer::computeSuperweaponTarget(const SpecialPowerTemplate *power, Coord3D *retPos, Int playerNdx, Real weaponRadius)
{
	if (TheGameLogic->followsAIRules(AI_RULES_MASS_STRIKES) && power &&
	    power->getSpecialPowerType() != SPECIAL_SNEAK_ATTACK)
	{
		const Bool found = findMassStrikeTarget(retPos, weaponRadius);
		if (TheGlobalData->m_aiTrace && found)
			printf("GX_STRIKE %u %d %s %.0f %.0f\n", TheGameLogic->getFrame(), m_player->getPlayerIndex(),
			       power->getName().str(), retPos->x, retPos->y);
		return found;
	}

	if (TheGameLogic->usesWingFormation() && isWingPocket() && power &&
	    power->getSpecialPowerType() == SPECIAL_PARTICLE_UPLINK_CANNON)
	{
		// A scripted request may name a player with only a bunker in sight.
		// Compare strategic sites across all known enemies, or hold the beam.
		Int best = 0;
		for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
		{
			if (!o->isKindOf(KINDOF_STRUCTURE) || !wingFinished(o) ||
			    m_player->getRelationship(o->getTeam()) != ENEMIES ||
			    !maverickKnowsAbout(o, m_player->getPlayerIndex()) || TheGameLogic->isNoRushProtected(o, m_player))
				continue;
			const Int value = o->isKindOf(KINDOF_FS_SUPERWEAPON) ? 100 :
			    o->isKindOf(KINDOF_FS_AIRFIELD) ? 80 : o->isKindOf(KINDOF_FS_WARFACTORY) ? 65 :
			    (o->isKindOf(KINDOF_FS_BLACK_MARKET) || o->isKindOf(KINDOF_FS_SUPPLY_DROPZONE) ||
			     strstr(o->getTemplate()->getName().str(), "InternetCenter")) ? 55 :
			    o->isKindOf(KINDOF_FS_SUPPLY_CENTER) ? 40 : 0;
			if (value > best)
			{
				best = value;
				*retPos = *o->getPosition();
			}
		}
		return best > 0;
	}

  Bool success = FALSE;

	Region2D bounds;
	Bool hasVisibleBounds = FALSE;
	if (isMaverickAI())
	{
		bounds.zero();
		Player *enemy = ThePlayerList ? ThePlayerList->getNthPlayer(playerNdx) : nullptr;
		if (enemy != nullptr)
		{
			const Int observerNdx = m_player->getPlayerIndex();
			for (Player::PlayerTeamList::const_iterator teamIt = enemy->getPlayerTeams()->begin(); teamIt != enemy->getPlayerTeams()->end(); ++teamIt)
			{
				for (DLINK_ITERATOR<Team> instanceIt = (*teamIt)->iterate_TeamInstanceList(); !instanceIt.done(); instanceIt.advance())
				{
					Team *team = instanceIt.cur();
					if (!team) continue;
					for (DLINK_ITERATOR<Object> memberIt = team->iterate_TeamMemberList(); !memberIt.done(); memberIt.advance())
					{
						Object *pObj = memberIt.cur();
						if (!pObj || pObj->isEffectivelyDead())
							continue;
						const ObjectShroudStatus shroud = pObj->getShroudedStatus(observerNdx);
						if (pObj->isKindOf(KINDOF_STRUCTURE) ? (shroud == OBJECTSHROUD_SHROUDED) : (shroud > OBJECTSHROUD_PARTIAL_CLEAR))
							continue;
						if (pObj->testStatus(OBJECT_STATUS_STEALTHED) && !pObj->testStatus(OBJECT_STATUS_DETECTED))
							continue;
						const Coord3D *p = pObj->getPosition();
						if (!hasVisibleBounds)
						{
							bounds.lo.x = bounds.hi.x = p->x;
							bounds.lo.y = bounds.hi.y = p->y;
							hasVisibleBounds = TRUE;
						}
						else
						{
							bounds.uniteWith(p->asCoord2D());
						}
					}
				}
			}
		}
		if (!hasVisibleBounds)
			return FALSE;
	}
	else
	{
		getPlayerStructureBounds(&bounds, playerNdx);
	}

	if( bounds.hi.x == 0 &&
		bounds.lo.x == 0 &&
		bounds.hi.y == 0 &&
		bounds.lo.y == 0
		)
	{
		Region3D bounds3D;
		// Degenerate bounds because he has no buildings.  Don't give up, scan the whole map for the leftovers.
		TheTerrainLogic->getExtent(&bounds3D);
		bounds.hi.x = bounds3D.hi.x;
		bounds.lo.x = bounds3D.lo.x;
		bounds.hi.y = bounds3D.hi.y;
		bounds.lo.y = bounds3D.lo.y;
	}

	if (weaponRadius<1.0f) {
		weaponRadius = 1.0f; // sanity to avoid divide by 0.
	}

	Int xCount, yCount;
	bounds.lo.x += weaponRadius;
	bounds.hi.x -= weaponRadius;
	if (bounds.hi.x<bounds.lo.x) {
		bounds.hi.x = bounds.lo.x = (bounds.hi.x+bounds.lo.x)/2.0f;
	}
	if (bounds.hi.y<bounds.lo.y) {
		bounds.hi.y = bounds.lo.y = (bounds.hi.y+bounds.lo.y)/2.0f;
	}

	xCount = REAL_TO_INT_CEIL(bounds.width()/weaponRadius)+1;
	yCount = REAL_TO_INT_CEIL(bounds.height()/weaponRadius)+1;

	if (xCount>10) xCount = 10;
	if (yCount>10) yCount = 10;

	Int cash = -1;
	Coord3D pos;
	Coord3D bestPos;
	Int x, y, xDelta, yDelta, xIndex, yIndex, xStart, yStart;

	Bool targetMilitaryUnits = TRUE;
	if( power->getSpecialPowerType() == SPECIAL_SNEAK_ATTACK )
	{
		//Military units will have a negative effect on where to drop the special power.
		//We want to target rich areas that are poorly defended or undefended.
		targetMilitaryUnits = FALSE;
	}

	//Randomize which way we iterate the grid. We don't always want to start in the bottom left corner incase
	//of a bad calculation, it'll would always end up there.
	switch( GameLogicRandomValue( 1, 4 ) )
	{
		case 1:
			//x min to max, y min to max
			xDelta = 1,	yDelta = 1;
			xStart = 0,	yStart = 0;
			break;
		case 2:
			//x max to min, y min to max
			xDelta = -1, yDelta = 1;
			xStart = xCount, yStart = 0;
			break;
		case 3:
			//x min to max, y max to min
			xDelta = 1, yDelta = -1;
			xStart = 0, yStart = yCount;
			break;
		case 4:
		default:
			//x max to min, y max to min
			xDelta = -1, yDelta = -1;
			xStart = xCount, yStart = yCount;
			break;
	}

	//Calculate the generally best position
	xIndex = xStart;
	for( x = 0; x < xCount; x++, xIndex += xDelta )
	{
		yIndex = yStart;
		for( y = 0; y < yCount; y++, yIndex += yDelta )
		{
			pos.x = bounds.lo.x + ( bounds.width() * xIndex ) / xCount;
			pos.y = bounds.lo.y + ( bounds.height() * yIndex ) / yCount;
			pos.z = 0;
			Int curCash = getPlayerSuperweaponValue( &pos, playerNdx, 2*weaponRadius, targetMilitaryUnits, isMaverickAI(), m_player->getPlayerIndex() );
			if ( curCash > cash && (!isMaverickAI() || !targetMilitaryUnits || curCash > 0) )
			{
				cash = curCash;
				bestPos = pos;
				success = true;
			}
		}
	}

	if (isMaverickAI() && targetMilitaryUnits)
	{
		Player *enemy = ThePlayerList ? ThePlayerList->getNthPlayer(playerNdx) : nullptr;
		if (enemy != nullptr)
		{
			const Int observerNdx = m_player->getPlayerIndex();
			std::vector<Int64> testedCells;
			for (Player::PlayerTeamList::const_iterator teamIt = enemy->getPlayerTeams()->begin(); teamIt != enemy->getPlayerTeams()->end(); ++teamIt)
			{
				for (DLINK_ITERATOR<Team> instanceIt = (*teamIt)->iterate_TeamInstanceList(); !instanceIt.done(); instanceIt.advance())
				{
					Team *team = instanceIt.cur();
					if (!team) continue;
					for (DLINK_ITERATOR<Object> memberIt = team->iterate_TeamMemberList(); !memberIt.done(); memberIt.advance())
					{
						Object *pObj = memberIt.cur();
						if (!pObj || pObj->isKindOf(KINDOF_STRUCTURE) || pObj->isEffectivelyDead())
							continue;
						if (pObj->isKindOf(KINDOF_AIRCRAFT) && pObj->isSignificantlyAboveTerrain())
							continue;
						if (pObj->getShroudedStatus(observerNdx) > OBJECTSHROUD_PARTIAL_CLEAR)
							continue;
						if (pObj->testStatus(OBJECT_STATUS_STEALTHED) && !pObj->testStatus(OBJECT_STATUS_DETECTED))
							continue;
						pos = *pObj->getPosition();
						if (weaponRadius <= 0.0f || !std::isfinite(weaponRadius) || !std::isfinite(pos.x) || !std::isfinite(pos.y))
							continue;
						const Real qx = WWMath::Div_Safe(pos.x, weaponRadius, 0.0f);
						const Real qy = WWMath::Div_Safe(pos.y, weaponRadius, 0.0f);
						if (!std::isfinite(qx) || !std::isfinite(qy))
							continue;
						const Int gx = REAL_TO_INT_FLOOR(qx);
						const Int gy = REAL_TO_INT_FLOOR(qy);
						const Int64 cellKey = ((Int64)gx << 32) | (UnsignedInt)gy;
						if (std::find(testedCells.begin(), testedCells.end(), cellKey) != testedCells.end())
							continue;
						testedCells.push_back(cellKey);
						Int curCash = getPlayerSuperweaponValue(&pos, playerNdx, 2*weaponRadius, targetMilitaryUnits, TRUE, observerNdx);
						if (curCash > cash && curCash > 0)
						{
							cash = curCash;
							bestPos = pos;
							success = true;
						}
						if (testedCells.size() >= 24)
							break;
					}
					if (testedCells.size() >= 24)
						break;
				}
				if (testedCells.size() >= 24)
					break;
			}
		}
	}

	if (!success)
		return false;

	//Fine tune that position by looking at a even smaller radius.
	Coord3D veryBestPos;
	xCount = 11;
	yCount = 11;
	cash = -1;
	Int count = 0;
	for( x = 0; x < xCount; x++ )
	{
		for( y = 0; y < yCount; y++ )
		{
			pos.x = bestPos.x + (x-5)*(weaponRadius/10);
			// GeneralsX @bugfix fbraz3 28/11/2026 Preserve retail superweapon grid offset for non-Maverick AIs (fixes 6p replay CRC regression from #463)
			pos.y = bestPos.y + ((isMaverickAI() ? y : x)-5)*(weaponRadius/10);
			pos.z = 0;
			Int curCash = getPlayerSuperweaponValue( &pos, playerNdx, weaponRadius, targetMilitaryUnits, isMaverickAI(), m_player->getPlayerIndex() );
			if ( curCash > cash)
			{
				cash = curCash;
				veryBestPos = pos;
				count = 1;
			}
			else if (curCash==cash)
			{
				veryBestPos.x += pos.x;
				veryBestPos.y += pos.y;
				count++;
			}
		}
	}
	if (count>1) {
		veryBestPos.x /= count;
		veryBestPos.y /= count;
	}
	veryBestPos.z = TheTerrainLogic->getGroundHeight(veryBestPos.x, veryBestPos.y);
	*retPos = veryBestPos;

  success = (isMaverickAI() && targetMilitaryUnits) ? ( cash > 0 ) : ( cash > -1 );


  return success;


}

//----------------------------------------------------------------------------------------------------------
/**
 * Get the target value for structures in an area.
 */
Int AIPlayer::getPlayerSuperweaponValue(Coord3D *center, Int playerNdx, Real radius, Bool includeMilitaryUnits, Bool maverickFogFilter, Int observerNdx )
{
	if (radius < 4*PATHFIND_CELL_SIZE_F)
	{
		radius = 4*PATHFIND_CELL_SIZE_F;
	}
	Player::PlayerTeamList::const_iterator it;
	Real cash = 0;
	Real radSqr = sqr(radius);

	Player* pPlayer = ThePlayerList->getNthPlayer(playerNdx);
	if (pPlayer == nullptr)
		return 0;
	for (it = pPlayer->getPlayerTeams()->begin(); it != pPlayer->getPlayerTeams()->end(); ++it)
	{
		for (DLINK_ITERATOR<Team> iter = (*it)->iterate_TeamInstanceList(); !iter.done(); iter.advance())
		{
			Team *team = iter.cur();
			if (!team) continue;
			for (DLINK_ITERATOR<Object> iter = team->iterate_TeamMemberList(); !iter.done(); iter.advance())
			{
				Object *pObj = iter.cur();
				if (!pObj)
					continue;
				if (maverickFogFilter && observerNdx >= 0)
				{
					const ObjectShroudStatus shroud = pObj->getShroudedStatus(observerNdx);
					if (pObj->isKindOf(KINDOF_STRUCTURE) ? (shroud == OBJECTSHROUD_SHROUDED) : (shroud > OBJECTSHROUD_PARTIAL_CLEAR))
						continue;
					if (pObj->testStatus(OBJECT_STATUS_STEALTHED) && !pObj->testStatus(OBJECT_STATUS_DETECTED))
						continue;
				}

				Bool applyNegValue = FALSE;
				if( !includeMilitaryUnits )
				{
					if( pObj->isKindOf( KINDOF_FS_BASE_DEFENSE ) || pObj->isKindOf( KINDOF_TECH_BASE_DEFENSE ) )
					{
						//Hostile structure
						applyNegValue = TRUE;
					}
					else if( pObj->isKindOf( KINDOF_VEHICLE ) || pObj->isKindOf( KINDOF_INFANTRY ) )
					{
						if( !pObj->isKindOf( KINDOF_DOZER ) && !pObj->isKindOf( KINDOF_HARVESTER ) )
						{
							//Hostile unit.
							applyNegValue = TRUE;
						}
					}
				}
				else if (pObj->isKindOf(KINDOF_AIRCRAFT))
				{
					if (pObj->isSignificantlyAboveTerrain())
					{
						continue; // Don't target flying aircraft.  OK if in the airstrip.
					}
				}
				Coord3D pos = *pObj->getPosition();
				Real dx = center->x - pos.x;
				Real dy = center->y - pos.y;
				if (dx*dx+dy*dy<radSqr)
				{
					Real dist = WWMath::Sqrt(dx*dx+dy*dy);
					Real factor = 1.0f - (dist/(2*radius)); // 1.0 in center, 0.5 on edges.
					Real value = pObj->getTemplate()->calcCostToBuild(pPlayer);
					if (pObj->isKindOf(KINDOF_COMMANDCENTER))
					{
						if( !includeMilitaryUnits )
							value = value * 5.0f; //Command centers are prime targets for sneak attacks.
						else
							value = value / 10; // Command centers cannot be killed by any superweapon, so we don't want to target them as highly. jba.
					}
					if (pObj->isKindOf( KINDOF_FS_SUPERWEAPON ) )
					{
						if( !includeMilitaryUnits )
							value = value * 5.0f; //Superweapons are prime targets for sneak attacks.
						else
							value = value / 10; // Superweapons cannot be killed by any superweapon, so we don't want to target them as highly. jba.
					}
					if( applyNegValue )
					{
						cash -= factor * value * 5.0f; //Extremely undesired
					}
					else
					{
						cash += factor * value;
					}
				}
			}
		}
	}
	return cash;
}
// ------------------------------------------------------------------------------------------------
/** Search the computer player's buildings for one that can build the given request
	* and start training the unit.
	* If busyOK is true, it will queue a unit even if one is building.  This lets
	* script invoked teams "push" to the front of the queue. */
// ------------------------------------------------------------------------------------------------
Bool AIPlayer::startTraining( WorkOrder *order, Bool busyOK, AsciiString teamName)
{
	Object *factory = findFactory(order->m_thing, busyOK);
	if( factory )
	{
		ProductionUpdateInterface *pu = factory->getProductionUpdateInterface();
		if (pu && pu->queueCreateUnit( order->m_thing, pu->requestUniqueUnitID() )) {
			order->m_factoryID = factory->getID();
			if (TheGlobalData->m_debugAI) {
				AsciiString teamStr = "Queuing ";
				teamStr.concat(order->m_thing->getName());
				teamStr.concat(" for ");
				teamStr.concat(teamName);
				TheScriptEngine->AppendDebugMessage(teamStr, false);
			}
			return true;
		}
	}

	return FALSE;

}

// ------------------------------------------------------------------------------------------------
/** Search the computer player's buildings for one that can build the given request.
	* If busyOK is true, it will return a busy factory if there are no idle ones.  This is
	* used for script invoked teams "push" to the front of the queue. */
// ------------------------------------------------------------------------------------------------
Object *AIPlayer::findFactory(const ThingTemplate *thing, Bool busyOK)
{
	Object *busyFactory = nullptr; // We prefer a factory that isn't busy.
	for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
	{
		Object *factory = TheGameLogic->findObjectByID( info->getObjectID() );
		if( factory )
		{
			if (factory->getControllingPlayer() != m_player) {
				info->setObjectID(INVALID_ID);
				continue;
			}
			// ignore buildings that are under construction.
			if (factory->testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION))
				continue;
			// also ignore buildings that are being sold.
			if (factory->testStatus(OBJECT_STATUS_SOLD))
				continue;
			ProductionUpdateInterface *pu = factory->getProductionUpdateInterface();
			// If it doesn't produce, continue.
			if (!pu) continue;
			// if we can't create the unit do nothing
			if( TheBuildAssistant->isPossibleToMakeUnit( factory, thing ) == FALSE )
				continue;
			// If the factory is not busy, return it.
			Bool busy = pu->getProductionCount()>0;
			if (!busy) return factory; // found a not busy factory.
			if (busyOK) busyFactory = factory;
		}

	}
	// We didn't find an idle factory, so return the busy one.
	if (busyOK) return busyFactory;
	return nullptr;
}

// ------------------------------------------------------------------------------------------------
/** Return true if team can be considered for building */
// ------------------------------------------------------------------------------------------------
Bool AIPlayer::isPossibleToBuildTeam( TeamPrototype *proto, Bool requireIdleFactory, Bool &notEnoughMoney)
{
	/* Make sure we have at least one idle factory, and factories for all unit types. */
	Bool anyIdle = false;
	Int cost=0;
	notEnoughMoney = false;
	for( int i=0; i<proto->getTemplateInfo()->m_numUnitsInfo; i++ )
	{
		const TCreateUnitsInfo *unitInfo = &proto->getTemplateInfo()->m_unitsInfo[0];
		const ThingTemplate *thing = TheThingFactory->findTemplate( unitInfo[i].unitThingName );
		if (thing) {
			Int thingCost = thing->calcCostToBuild(m_player);
			if (nullptr == findFactory(thing, true)) {
				// Couldn't find a factory.
				return false;
			}
			if (nullptr != findFactory(thing, false)) {
				// Found an idle factory.
				anyIdle = true;
			}
			cost += thingCost * ((unitInfo[i].maxUnits+unitInfo[i].minUnits)/2.0f);
		}
	}
	cost *= TheAI->getAiData()->m_teamResourcesToBuild;
	if (m_player->getMoney()->countMoney() < cost)	{
		notEnoughMoney = true;
		return false; // too expensive
	}
	if (anyIdle)
	{
		return true;
	}
	if (!requireIdleFactory)
	{
		// Doesn't require an idle factory, so we're ok.
		return true;
	}
	return false;
}

// ------------------------------------------------------------------------------------------------
/** Check if this team is buildable, doesn't exceed maximum limits, meets conditions,
	* and isn't under construction. */
// ------------------------------------------------------------------------------------------------
Bool AIPlayer::isAGoodIdeaToBuildTeam( TeamPrototype *proto )
{
	if (m_wingRole==WingPocket || (TheGameLogic->isNoRushEconomyPhase() && !preparingArmy() &&
		(TheGameLogic->usesTeamStrategy() || !isSkirmishAI())))
	{
		const TeamTemplateInfo *plan = proto->getTemplateInfo();
		for (Int i = 0; i < plan->m_numUnitsInfo; ++i)
		{
			const ThingTemplate *unit = TheThingFactory->findTemplate(plan->m_unitsInfo[i].unitThingName);
			if (!unit || !unit->isKindOf(KINDOF_CAN_ATTACK) || unit->isKindOf(KINDOF_DOZER) ||
				unit->isKindOf(KINDOF_HARVESTER))
				continue;

			const auto combat = MAKE_KINDOF_MASK(KINDOF_CAN_ATTACK);
			auto support = MAKE_KINDOF_MASK(KINDOF_STRUCTURE);
			support.set(KINDOF_DOZER);
			support.set(KINDOF_HARVESTER);
			if (m_wingRole==WingPocket || m_player->countObjects(combat, support) >= 4)
				return FALSE;
			break;
		}
	}
	// Check condition.
	if (!proto->evaluateProductionCondition()) {
		return false;
	}
	// check build limit
	if (proto->countTeamInstances() >= proto->getTemplateInfo()->m_maxInstances){
		if (TheGlobalData->m_debugAI) {
			AsciiString str;
			str.format("Team %s not chosen - %d already exist.", proto->getName().str(), proto->countTeamInstances());
			TheScriptEngine->AppendDebugMessage(str, false);
		}
		return false;	// Max already built.
	}

	for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
	{
		TeamInQueue *team = iter.cur();
		if (team->m_team->getPrototype() == proto) {
			return false; // currently building one of these.
		}
	}
	Bool needMoney;
	if (!isPossibleToBuildTeam( proto, true, needMoney)) {
		if (TheGlobalData->m_debugAI) {
			AsciiString str;
			if (needMoney) {
				str.format("Team %s not chosen - Not enough money.", proto->getName().str());
			} else {
				str.format("Team %s not chosen - Factory/tech missing or busy.", proto->getName().str());
			}
			TheScriptEngine->AppendDebugMessage(str, false);
		}
		return false;
	}
	return true;
}

// ------------------------------------------------------------------------------------------------
/** See if any existing teams need reinforcements, and have higher priority. */
// ------------------------------------------------------------------------------------------------
Bool AIPlayer::selectTeamToReinforce( Int minPriority )
{
	// Find a high production priority team that needs reinforcements.
	Player::PlayerTeamList::const_iterator t;
	Team *curTeam = nullptr;
	Int curPriority = minPriority; // Don't reinforce a team unless it is above min priority.
	const ThingTemplate *curThing = nullptr;
	for (t = m_player->getPlayerTeams()->begin(); t != m_player->getPlayerTeams()->end(); ++t)
	{
		TeamPrototype *proto = (*t);
		Bool busy = false;
		for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
		{
			TeamInQueue *team = iter.cur();
			if (team->m_team->getPrototype() == proto) {
				busy = true; // currently building one of these.
			}
		}
		if (busy) continue;
		if (proto->getTemplateInfo()->m_automaticallyReinforce && proto->getTemplateInfo()->m_productionPriority>curPriority) {
			// Check the team instances.
			for (DLINK_ITERATOR<Team> iter = proto->iterate_TeamInstanceList(); !iter.done(); iter.advance())
			{
				Team *team = iter.cur();
				if (team->hasAnyUnits() == false)
				{
					continue; // empty.
				}
				const TCreateUnitsInfo *unitInfo = &team->getPrototype()->getTemplateInfo()->m_unitsInfo[0];
				for( int i=0; i<team->getPrototype()->getTemplateInfo()->m_numUnitsInfo; i++ )
				{
					if (unitInfo[i].maxUnits < 1) continue;
					const ThingTemplate *thing = TheThingFactory->findTemplate( unitInfo[i].unitThingName );
					if (thing==nullptr) continue;
					Int count=0;
					team->countObjectsByThingTemplate(1, &thing, false, &count);
					if (count < unitInfo[i].maxUnits)
					{
						// See if there is a factory available.
						if (nullptr != findFactory(thing, false))
						{
							curTeam = team;
							curPriority = proto->getTemplateInfo()->m_productionPriority;
							curThing = thing;
						}
					}
				}
			}
		}
	}
	if (curTeam && curThing)
	{
		/* We have something to build. */
		TeamInQueue *teamQ = newInstance(TeamInQueue);
		// Put in front of queue.
		prependTo_TeamBuildQueue(teamQ);
		teamQ->m_priorityBuild = false;
		teamQ->m_reinforcement = true;

		WorkOrder *order = newInstance(WorkOrder);
		order->m_thing = curThing;
		order->m_factoryID = INVALID_ID;
		order->m_numRequired = 1;
		order->m_required = true;
		// prepend to head of list
		order->m_next = nullptr;
		teamQ->m_workOrders = order;
		teamQ->m_frameStarted = TheGameLogic->getFrame();
		teamQ->m_team = curTeam;

		AsciiString teamName = curTeam->getPrototype()->getName();
		teamName.concat(" - AutoReinforcing one ");
		teamName.concat(curThing->getName());
		TheScriptEngine->AppendDebugMessage(teamName, false);

		// start the creation of a new unit
		Coord3D origin;
		origin = curTeam->getPrototype()->getTemplateInfo()->m_homeLocation;
		if (curTeam->getFirstItemIn_TeamMemberList())
		{
			origin = *curTeam->getFirstItemIn_TeamMemberList()->getPosition();
		}
		Object *unit = curTeam->tryToRecruit(curThing, &origin, TheAI->getAiData()->m_maxRecruitDistance);
		if (unit)
		{
			order->m_numCompleted = 1;

			AsciiString teamStr = "Team '";
			teamStr.concat(curTeam->getPrototype()->getName());
			teamStr.concat("' recruits ");
			teamStr.concat(curThing->getName());
			teamStr.concat(" from team '");
			teamStr.concat(unit->getTeam()->getPrototype()->getName());
			teamStr.concat("'");
			TheScriptEngine->AppendDebugMessage(teamStr, false);

			unit->setTeam(curTeam);

			teamQ->m_reinforcementID = unit->getID();

			AIUpdateInterface *ai = unit->getAIUpdateInterface();
			if (ai)
			{
				ai->aiIdle(CMD_FROM_AI);
			}
		} else {
			startTraining( order, teamQ->m_priorityBuild, teamQ->m_team->getName());
		}
		m_teamDelay = 0;
		return true;
	}
	return false;
}

// GeneralsX @feature fbraz3 01/12/2026 Fog-of-War reactive team scoring helpers for Maverick AI (Ciclo 2)
static Bool maverickKnowsAbout( const Object *obj, Int observerNdx );
static Bool maverickIsMobileHealer( const Object *obj );

static Bool maverickTemplateHasModule( const ThingTemplate *tmpl, const char *moduleName )
{
	if( tmpl == nullptr || moduleName == nullptr )
		return FALSE;
	const ModuleInfo &modInfo = tmpl->getBehaviorModuleInfo();
	for( Int i = 0; i < modInfo.getCount(); ++i )
	{
		if( modInfo.getNthName( i ) == moduleName )
			return TRUE;
	}
	return FALSE;
}

static Bool maverickTemplateHasContain( const ThingTemplate *tmpl )
{
	if( tmpl == nullptr )
		return FALSE;
	const ModuleInfo &modInfo = tmpl->getBehaviorModuleInfo();
	for( Int i = 0; i < modInfo.getCount(); ++i )
	{
		if( strstr( modInfo.getNthName( i ).str(), "Contain" ) != nullptr )
			return TRUE;
	}
	return FALSE;
}

static Bool maverickTemplateCanAttackAir( const ThingTemplate *tmpl )
{
	if( tmpl == nullptr )
		return FALSE;
	const WeaponTemplateSetVector &sets = tmpl->getWeaponTemplateSets();
	for( size_t s = 0; s < sets.size(); ++s )
	{
		for( Int slot = 0; slot < WEAPONSLOT_COUNT; ++slot )
		{
			const WeaponTemplate *wt = sets[s].getNth( (WeaponSlotType)slot );
			if( wt && (wt->getAntiMask() & WEAPON_ANTI_AIRBORNE_VEHICLE) != 0 )
				return TRUE;
		}
	}
	return FALSE;
}

static Bool maverickTemplatePreferredAgainst( const ThingTemplate *tmpl, KindOfType kind )
{
	if( tmpl == nullptr )
		return FALSE;
	const WeaponTemplateSetVector &sets = tmpl->getWeaponTemplateSets();
	for( size_t s = 0; s < sets.size(); ++s )
	{
		for( Int slot = 0; slot < WEAPONSLOT_COUNT; ++slot )
		{
			if( sets[s].getNthPreferredAgainstMask( (WeaponSlotType)slot ).test( kind ) )
				return TRUE;
		}
	}
	return FALSE;
}

// GeneralsX @feature fbraz3 02/12/2026 Query max unmodified weapon range of a ThingTemplate for siege scoring/injection
static Real maverickTemplateMaxWeaponRange( const ThingTemplate *tmpl )
{
	if( tmpl == nullptr )
		return 0.0f;
	Real maxRange = 0.0f;
	const WeaponTemplateSetVector &sets = tmpl->getWeaponTemplateSets();
	for( size_t s = 0; s < sets.size(); ++s )
	{
		for( Int slot = 0; slot < WEAPONSLOT_COUNT; ++slot )
		{
			const WeaponTemplate *wt = sets[s].getNth( (WeaponSlotType)slot );
			if( wt )
			{
				const Real r = wt->getUnmodifiedAttackRange();
				if( r > maxRange )
					maxRange = r;
			}
		}
	}
	return maxRange;
}

// ------------------------------------------------------------------------------------------------
/** Determine the next team to build.  Return true if one was selected. */
// ------------------------------------------------------------------------------------------------
Bool AIPlayer::selectTeamToBuild()
{

	// find the highest priority of all teams
	Player::PlayerTeamList::const_iterator t;
	const Int invalidPri = -99999;
	Int hiPri = invalidPri;
	// collect all teams that are possible to build, and are at the highest priority
	Player::PlayerTeamList candidateList1;
	for (t = m_player->getPlayerTeams()->begin(); t != m_player->getPlayerTeams()->end(); ++t)
	{
		if (isAGoodIdeaToBuildTeam(*t))
		{
			candidateList1.push_back( (*t) );
			Int pri = (*t)->getTemplateInfo()->m_productionPriority;

			if (pri > hiPri)
			{
				hiPri = pri;
			}
		}
	}

	if (selectTeamToReinforce(hiPri)) {
		return true;
	}

	// check if no team prototypes are valid for production
	if (hiPri == invalidPri)
		return false;

	if (TheGlobalData->m_debugAI) {
		TheScriptEngine->AppendDebugMessage("**AI** Selecting team to build", false);
	}

	// collect all teams that are possible to build, and are at the highest priority
	Player::PlayerTeamList candidateList;
	Int count = 0;
	for (t = candidateList1.begin(); t != candidateList1.end(); ++t)
	{
		if ((*t)->getTemplateInfo()->m_productionPriority == hiPri)
		{
			candidateList.push_back( (*t) );
			count++;
		}
	}

	TeamPrototype *teamProto = nullptr;
	if (isMaverickAI() && count > 1) {
		// GeneralsX @feature fbraz3 01/12/2026 Score candidate teams against Fog-of-War enemy intel and army gaps
		Int enemyAir = 0, enemyStealth = 0, enemyArmor = 0, enemyInfantry = 0;
		Int myCombatGround = 0, myAntiAir = 0, myDetectors = 0, myMobileHealers = 0, myLongRangeSiege = 0;
		const Int me = m_player->getPlayerIndex();
		static const NameKeyType key_StealthDetectorUpdate = NAMEKEY("StealthDetectorUpdate");

		for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject()) {
			if (obj->isEffectivelyDead() || obj->isKindOf(KINDOF_PROJECTILE))
				continue;
			if (obj->getControllingPlayer() == m_player) {
				if (maverickIsMobileHealer(obj))
					++myMobileHealers;
				if (!obj->isKindOf(KINDOF_STRUCTURE) && obj->findUpdateModule(key_StealthDetectorUpdate) != nullptr)
					++myDetectors;
				if (!obj->isKindOf(KINDOF_STRUCTURE) && !obj->isKindOf(KINDOF_DOZER) && !obj->isKindOf(KINDOF_HARVESTER)) {
					if (obj->isKindOf(KINDOF_CAN_ATTACK) && !obj->isKindOf(KINDOF_AIRCRAFT))
						++myCombatGround;
					if (maverickTemplateCanAttackAir(obj->getTemplate()))
						++myAntiAir;
					if (!obj->isKindOf(KINDOF_AIRCRAFT) && maverickTemplateMaxWeaponRange(obj->getTemplate()) >= 300.0f)
						++myLongRangeSiege;
				}
			} else if (m_player->getRelationship(obj->getTeam()) == ENEMIES && maverickKnowsAbout(obj, me)) {
				if (obj->isKindOf(KINDOF_AIRCRAFT) || obj->isKindOf(KINDOF_FS_AIRFIELD))
					++enemyAir;
				if (obj->testStatus(OBJECT_STATUS_STEALTHED) || obj->isKindOf(KINDOF_STEALTH_GARRISON) ||
					strstr(obj->getTemplate()->getName().str(), "Palace") != nullptr ||
					strstr(obj->getTemplate()->getName().str(), "Propaganda") != nullptr)
					++enemyStealth;
				if (obj->isKindOf(KINDOF_VEHICLE) && obj->isKindOf(KINDOF_CAN_ATTACK) &&
					!obj->isKindOf(KINDOF_AIRCRAFT) && !obj->isKindOf(KINDOF_DOZER) && !obj->isKindOf(KINDOF_HARVESTER))
					++enemyArmor;
				if (obj->isKindOf(KINDOF_INFANTRY) && obj->isKindOf(KINDOF_CAN_ATTACK))
					++enemyInfantry;
			}
		}

		const UnsignedInt now = TheGameLogic->getFrame();
		const Bool earlyRushWindow = (now < (UnsignedInt)(240 * LOGICFRAMES_PER_SECOND));
		Int bestScore = -99999;
		std::vector<TeamPrototype *> candArr;
		std::vector<Int> candScores;
		Int numCands = 0;
		for (t = candidateList.begin(); t != candidateList.end(); ++t) {
			TeamPrototype *cand = (*t);
			const TeamTemplateInfo *tInfo = cand->getTemplateInfo();
			Int score = 0;
			Int totalUnits = 0;
			Bool hasGroundAttacker = FALSE;
			for (Int u = 0; u < tInfo->m_numUnitsInfo; ++u) {
				const Int units = tInfo->m_unitsInfo[u].maxUnits;
				if (units <= 0)
					continue;
				totalUnits += units;
				const ThingTemplate *ut = TheThingFactory->findTemplate(tInfo->m_unitsInfo[u].unitThingName);
				if (ut == nullptr)
					continue;
				const Bool isHealer = !ut->isKindOf(KINDOF_CAN_ATTACK) && maverickTemplateHasModule(ut, "AutoHealBehavior");
				const Bool isPureAA = maverickTemplateCanAttackAir(ut) && !maverickTemplatePreferredAgainst(ut, KINDOF_VEHICLE) && !maverickTemplatePreferredAgainst(ut, KINDOF_INFANTRY);
				if (ut->isKindOf(KINDOF_CAN_ATTACK) && !isHealer && !isPureAA)
					hasGroundAttacker = TRUE;
				if (maverickTemplateCanAttackAir(ut)) {
					if (enemyAir > 0)
						score += (myAntiAir < 2 ? 45 : 25) * units;
					else if (myAntiAir == 0 && now >= (UnsignedInt)(180 * LOGICFRAMES_PER_SECOND))
						score += 10;
				}
				if (maverickTemplateHasModule(ut, "StealthDetectorUpdate")) {
					if (enemyStealth > 0 && myDetectors < 2)
						score += 35;
					else if (!ut->isKindOf(KINDOF_CAN_ATTACK) && myDetectors >= 1)
						score -= 35;
				}
				if (!ut->isKindOf(KINDOF_AIRCRAFT) && maverickTemplateMaxWeaponRange(ut) >= 300.0f && myCombatGround >= 3 && myLongRangeSiege < 3)
					score += 35 * units;
				if (maverickTemplatePreferredAgainst(ut, KINDOF_VEHICLE) && enemyArmor >= 3)
					score += 20 * units;
				if (maverickTemplatePreferredAgainst(ut, KINDOF_INFANTRY) && enemyInfantry >= 4)
					score += 20 * units;
				if (isHealer)
					score += (myMobileHealers == 0 && myCombatGround >= 2 ? 30 : -20);
				if (maverickTemplateHasModule(ut, "PropagandaTowerBehavior"))
					score += 15;
				if (maverickTemplateHasContain(ut))
					score += 15;
				if (earlyRushWindow) {
					if (ut->isKindOf(KINDOF_VEHICLE) && ut->isKindOf(KINDOF_CAN_ATTACK) && !ut->isKindOf(KINDOF_AIRCRAFT) &&
						ut->calcCostToBuild(m_player) <= 1000)
						score += 20 * units;
					if (maverickTemplateHasContain(ut))
						score += 20;
					if (ut->isKindOf(KINDOF_AIRCRAFT) && ut->isKindOf(KINDOF_CAN_ATTACK))
						score += 15 * units;
				}
			}
			// GeneralsX @feature fbraz3 01/12/2026 Avoid picking lone support/AA-only teams as solo attack waves
			if (totalUnits <= 1 && !hasGroundAttacker)
				score -= 100;
			if (score > bestScore)
				bestScore = score;
			candArr.push_back(cand);
			candScores.push_back(score);
			++numCands;
		}
		Player::PlayerTeamList bestList;
		Int bestCount = 0;
		for (Int k = 0; k < numCands; ++k) {
			if (candScores[k] >= bestScore - 15) {
				bestList.push_back(candArr[k]);
				++bestCount;
			}
		}
		if (bestCount == 0 && numCands > 0) {
			bestList.push_back(candArr[0]);
			bestCount = 1;
		}
		Int which = GameLogicRandomValue(0, bestCount - 1);
		Int i = 0;
		for (t = bestList.begin(); t != bestList.end(); ++t, ++i) {
			if (i == which) {
				teamProto = (*t);
				break;
			}
		}
	} else {
		// pick a random team from the hi-priority set
		Int which = GameLogicRandomValue( 0, count-1 );

		Int i = 0;
		for (t = candidateList.begin(); t != candidateList.end(); ++t)
		{
			if (i == which)
			{
				teamProto = (*t);
				break;
			}

			i++;
		}
	}
	if (teamProto) {
		if (!teamProto->getTemplateInfo()->m_hasHomeLocation && !isSkirmishAI()) {
			AsciiString teamStr = "Error : team '";
			teamStr.concat(teamProto->getName());
			teamStr.concat("' has no Home Position (or Origin).");
			TheScriptEngine->AppendDebugMessage(teamStr, false);
		}
		// Build it at low priority, as we have selected it automagically.
		buildSpecificAITeam(teamProto, false);
		m_readyToBuildTeam = false;
		m_teamTimer = m_teamSeconds*LOGICFRAMES_PER_SECOND;
		if (m_player->getMoney()->countMoney() < TheAI->getAiData()->m_resourcesPoor) {
			m_teamTimer = m_teamTimer/TheAI->getAiData()->m_teamPoorMod;
		}	else if (m_player->getMoney()->countMoney() > TheAI->getAiData()->m_resourcesWealthy) {
			m_teamTimer = m_teamTimer/TheAI->getAiData()->m_teamWealthyMod;
		}
		return true;
	}
	return false;
}

// ------------------------------------------------------------------------------------------------
/** Build a specific team.  If priorityBuild, put at front of queue with priority set. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::buildSpecificAIBuilding(const AsciiString &thingName)
{
	//
	AsciiString teamStr = "Error : Solo ai doesn't support BuildSpecificBuilding. '";
	teamStr.concat(thingName);
	teamStr.concat("' not built.");
	TheScriptEngine->AppendDebugMessage(teamStr, false);
}

// ------------------------------------------------------------------------------------------------
/** Build an upgrade. */
// ------------------------------------------------------------------------------------------------
Bool AIPlayer::buildUpgrade(const AsciiString &upgrade)
{
	const UpgradeTemplate *curUpgrade = TheUpgradeCenter->findUpgrade(upgrade);
	if (curUpgrade==nullptr) {
		AsciiString msg = "Upgrade ";
		msg.concat(upgrade);
		msg.concat(" does not exist.  Ignoring request.");
		TheScriptEngine->AppendDebugMessage( msg, false);
		return FALSE;
	}
 	if (curUpgrade->getUpgradeType()==UPGRADE_TYPE_OBJECT) {
		AsciiString msg = "Player build upgrade: Upgrade ";
		msg.concat(upgrade);
		msg.concat(" is an object, not a player upgrade.  Ignoring request.");
		TheScriptEngine->AppendDebugMessage( msg, false);
		return FALSE;
	}
	// See if it is in progress.
	if (m_player->hasUpgradeInProduction(curUpgrade)) {
		AsciiString msg = TheNameKeyGenerator->keyToName(m_player->getPlayerNameKey());
		msg.concat(" already has upgrade ");
		msg.concat(upgrade);
		msg.concat(" queued.  Ignoring request.");
		TheScriptEngine->AppendDebugMessage( msg, false);
		return FALSE;
	}
	// See if it is in progress.
	if (m_player->hasUpgradeComplete(curUpgrade)) {
		AsciiString msg = TheNameKeyGenerator->keyToName(m_player->getPlayerNameKey());
		msg.concat(" already has upgrade ");
		msg.concat(upgrade);
		msg.concat(" completed.  Ignoring request.");
		TheScriptEngine->AppendDebugMessage( msg, false);
		return FALSE;
	}


	// No money.
	if( TheUpgradeCenter->canAffordUpgrade( m_player, curUpgrade ) == FALSE ) {
		AsciiString msg = TheNameKeyGenerator->keyToName(m_player->getPlayerNameKey());
		msg.concat(" lacks money to build upgrade ");
		msg.concat(upgrade);
		msg.concat(" at this time.  Ignoring request.");
		TheScriptEngine->AppendDebugMessage( msg, false);
		return FALSE;
	}
	// Find a production queue.
	for( const BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
	{
		Object *factory = TheGameLogic->findObjectByID( info->getObjectID() );
		if( factory )
		{
			if( factory->getStatusBits().test( OBJECT_STATUS_UNDER_CONSTRUCTION ) )
				continue;
			if( factory->getStatusBits().test( OBJECT_STATUS_SOLD ) )
				continue;
			Bool canUpgradeHere = false;
			const CommandSet *commandSet = TheControlBar->findCommandSet( factory->getCommandSetString() );
			if( commandSet == nullptr) continue;
			for( Int j = 0; j < MAX_COMMANDS_PER_SET; j++ )
			{
				//Get the command button.
				const CommandButton *commandButton = commandSet->getCommandButton(j);
				if (commandButton==nullptr) continue;
				if (commandButton->getName().isEmpty() )	continue;
				if (commandButton->getUpgradeTemplate() == nullptr )	continue;
 				if (commandButton->getUpgradeTemplate()->getUpgradeName() == curUpgrade->getUpgradeName()) {
					canUpgradeHere = true;
				}
			}
			if (!canUpgradeHere) continue;
			ProductionUpdateInterface *pu = factory->getProductionUpdateInterface();
			// If it doesn't produce, continue.
			if (!pu) continue;
			// Try to queue it.
			if (pu->queueUpgrade(curUpgrade)) {
				AsciiString msg = TheNameKeyGenerator->keyToName(m_player->getPlayerNameKey());
				msg.concat(" queues ");
				msg.concat(curUpgrade->getUpgradeName());
				msg.concat(" at ");
				msg.concat(factory->getTemplate()->getName());
				TheScriptEngine->AppendDebugMessage( msg, false);
				return TRUE;
			}
		}
	}

	AsciiString msg = TheNameKeyGenerator->keyToName(m_player->getPlayerNameKey());
	msg.concat(" lacks factory to build upgrade ");
	msg.concat(upgrade);
	msg.concat(" at this time.  Ignoring request.");
	TheScriptEngine->AppendDebugMessage( msg, false);
	return FALSE;
}

// ------------------------------------------------------------------------------------------------
/** Build a supply center near a supply source with minimumCash or more resources. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::buildBySupplies(Int minimumCash, const AsciiString& thingName, Bool ownBaseOnly)
{
	const ThingTemplate* tTemplate = TheThingFactory->findTemplate(thingName);
	if (!tTemplate)
	{
		DEBUG_CRASH(("Template %s should exist; check ini and script files.", thingName.str()));
		return;
	}

	// GeneralsX @tweak Codex 16/12/2026 Keep opening expansions within the base and avoid duplicate orders.
	const Bool isOpening = isSkirmishAI() && !TheGameLogic->isInSinglePlayerGame() && TheGameLogic->getFrame() < 60u*LOGICFRAMES_PER_SECOND;
	if (isOpening && tTemplate->isKindOf(KINDOF_FS_SUPPLY_CENTER)) {
		const Int supplyCenters = m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_SUPPLY_CENTER), KINDOFMASK_NONE);
		if (hasPlannedSupplyCenter() || supplyCenters > 1 ||
			(supplyCenters == 1 && !(TheGameLogic->usesWingRoutes() && isWingPocket()) && m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_BARRACKS), KINDOFMASK_NONE) == 0)) {
			return;
		}
		ownBaseOnly = ownBaseOnly || supplyCenters == 1;
	}
	Object *bestSupplyWarehouse = findSupplyCenter(minimumCash, ownBaseOnly);

	if (!tTemplate->isKindOf(KINDOF_CASH_GENERATOR)) {
		// Build by the current warehouse.
		Object *curWarehouse = TheGameLogic->findObjectByID(m_curWarehouseID);
		if (curWarehouse) {
			bestSupplyWarehouse = curWarehouse;
		}
	}


	if (bestSupplyWarehouse) {
		Coord3D location;
		location = *bestSupplyWarehouse->getPosition();
		// offset back towards the base.
		Coord2D offset;
		offset.x = location.x - m_baseCenter.x;
		offset.y = location.y - m_baseCenter.y;
		offset.normalize();
		Real radius = 3*PATHFIND_CELL_SIZE_F;
		if (!tTemplate->isKindOf(KINDOF_CASH_GENERATOR)) {
			// It's probably a defensive structure - build towards the enemy.
			Region2D bounds;
			Int enemyNdx = TheScriptEngine->getSkirmishEnemyPlayer()->getPlayerIndex();
			getPlayerStructureBounds(&bounds, enemyNdx);
			offset.x = location.x - (bounds.lo.x+bounds.hi.x)*0.5f;
			offset.y = location.y - (bounds.lo.y+bounds.hi.y)*0.5f;
			offset.normalize();
			radius = bestSupplyWarehouse->getGeometryInfo().getBoundingCircleRadius();
		}
		location.x -= offset.x*radius;
		location.y -= offset.y*radius;
		Real angle = tTemplate->getPlacementViewAngle();

 		// validate the the position to build at is valid
		Bool valid=false;
		Coord3D newPos = location;
		const auto isLegal = [&](const Coord3D &pos, Int flags) {
			return (!ownBaseOnly || (isInOwnBase(&pos) && isLocationSafe(&pos, tTemplate))) &&
				TheBuildAssistant->isLocationLegalToBuild(&pos, tTemplate, angle, flags, nullptr, m_player) == LBC_OK;
		};
		if (!isLegal(location, BuildAssistant::NO_OBJECT_OVERLAP)) {
			// Warn.
			const Coord3D *warehouseLocation = bestSupplyWarehouse->getPosition();
			AsciiString debugMessage;
			debugMessage.format(" %s - buildBySupplies unable to place near dock at (%.2f,%.2f).  Attempting to adjust position.",
													tTemplate->getName().str(),
													warehouseLocation->x,
													warehouseLocation->y
													);
			TheScriptEngine->AppendDebugMessage(debugMessage, false);
			if( TheGlobalData->m_debugSupplyCenterPlacement )
				DEBUG_LOG(("%s", debugMessage.str()));
			// try to fix.
			Real posOffset;
			// Wiggle it a little :)
			const Bool isSupplyCenter = !TheGameLogic->isInSinglePlayerGame() && tTemplate->isKindOf(KINDOF_CASH_GENERATOR);
			const Real maxPosOffset = (isSupplyCenter ? 3 : 2)*SUPPLY_CENTER_CLOSE_DIST;
			for (posOffset = 0; posOffset<maxPosOffset; posOffset += 2*PATHFIND_CELL_SIZE_F) {
				Real offset = posOffset/2;
				Real xPos, yPos;
				yPos = location.y-offset;
				for (xPos = location.x-offset; xPos <= location.x+offset; xPos+=PATHFIND_CELL_SIZE_F) {
					newPos.x = xPos;
					newPos.y = yPos;
					valid = isLegal(newPos, BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS |
						BuildAssistant::NO_OBJECT_OVERLAP);
					if (valid) break;
					if( TheGlobalData->m_debugSupplyCenterPlacement )
						DEBUG_LOG(("buildBySupplies -- Fail at (%.2f,%.2f)", newPos.x, newPos.y));
					newPos.y = yPos+posOffset;
					valid = isLegal(newPos, BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS |
						BuildAssistant::NO_OBJECT_OVERLAP);
					if (valid) break;
					if( TheGlobalData->m_debugSupplyCenterPlacement )
						DEBUG_LOG(("buildBySupplies -- Fail at (%.2f,%.2f)", newPos.x, newPos.y));
				}
				if (valid) break;
				xPos = location.x-offset;
				for (yPos = location.y-offset; yPos <= location.y+offset; yPos+=PATHFIND_CELL_SIZE_F) {
					newPos.x = xPos;
					newPos.y = yPos;
					valid = isLegal(newPos, BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS |
						BuildAssistant::NO_OBJECT_OVERLAP);
					if (valid) break;
					if( TheGlobalData->m_debugSupplyCenterPlacement )
						DEBUG_LOG(("buildBySupplies -- Fail at (%.2f,%.2f)", newPos.x, newPos.y));
					newPos.x = xPos+posOffset;
					valid = isLegal(newPos, BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS |
						BuildAssistant::NO_OBJECT_OVERLAP);
					if (valid) break;
					if( TheGlobalData->m_debugSupplyCenterPlacement )
						DEBUG_LOG(("buildBySupplies -- Fail at (%.2f,%.2f)", newPos.x, newPos.y));
				}
				if (valid) break;
			}
			// GeneralsX @bugfix Bluejanis 16/12/2026 In a full base, the AI planned the supply center on top of the
			// supplies. It could never be built there, and the AI did not build anything else while it waited.
			if (!valid && isSupplyCenter) {
				TheTerrainVisual->removeAllBibs();
				return;
			}
		}
		if (valid)
		{
			if( TheGlobalData->m_debugSupplyCenterPlacement )
				DEBUG_LOG(("buildAISupplyCenter -- SUCCESS at (%.2f,%.2f)", newPos.x, newPos.y));
			location = newPos;
		}
		TheTerrainVisual->removeAllBibs();	// isLocationLegalToBuild adds bib feedback, turn it off.  jba.
		location.z = 0; // All build list locations are ground relative.
		m_player->addToPriorityBuildList(thingName, &location, angle);
		m_curWarehouseID = bestSupplyWarehouse->getID();
	}
}

// ------------------------------------------------------------------------------------------------
/** Calculates the closest construction zone location based on a template. */
// ------------------------------------------------------------------------------------------------
Bool AIPlayer::calcClosestConstructionZoneLocation( const ThingTemplate *constructTemplate, Coord3D *location )
{
	if( !constructTemplate || !location )
	{
		return FALSE;
	}

  Bool success = FALSE;

	// offset back towards the base.
	Coord2D offset;
	offset.x = location->x - m_baseCenter.x;
	offset.y = location->y - m_baseCenter.y;
	offset.normalize();

	Real angle = constructTemplate->getPlacementViewAngle();

 	// validate the the position to build at is valid
	Bool valid=false;
	Coord3D newPos = *location;
	if( TheBuildAssistant->isLocationLegalToBuild( location, constructTemplate, angle, BuildAssistant::NO_OBJECT_OVERLAP, nullptr, m_player ) != LBC_OK )
	{
		// Warn.
		AsciiString bldgName = constructTemplate->getName();
		bldgName.concat(" - calcClosestConstructionZoneLocation unable to place.  Attempting to adjust position.");
		TheScriptEngine->AppendDebugMessage( bldgName, false );
		// try to fix.
		Real posOffset;
		// Wiggle it a little :)
		for( posOffset = 0; posOffset < 2 * SUPPLY_CENTER_CLOSE_DIST; posOffset += 2 * PATHFIND_CELL_SIZE_F )
		{
			Real offset = posOffset / 2;
			Real xPos, yPos;
			yPos = location->y - offset;
			for( xPos = location->x - offset; xPos <= location->x + offset; xPos += PATHFIND_CELL_SIZE_F )
			{
				newPos.x = xPos;
				newPos.y = yPos;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, constructTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
				if( valid )
					break;

				newPos.y = yPos + posOffset;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, constructTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
			}

			if( valid )
				break;

			xPos = location->x - offset;
			for( yPos = location->y - offset; yPos <= location->y + offset; yPos += PATHFIND_CELL_SIZE_F )
			{
				newPos.x = xPos;
				newPos.y = yPos;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, constructTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
				if( valid )
					break;

				newPos.x = xPos + posOffset;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, constructTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
			}

			if( valid )
				break;
		}
	}
	if( valid )
	{
		//We succeeded in calculating the best position.
		location->set( newPos );
    success = TRUE;
	}
	else
	{
		//We failed to calculate a position, so zero out the position.
		location->zero();
    success = FALSE;
	}

	TheTerrainVisual->removeAllBibs();	// isLocationLegalToBuild adds bib feedback, turn it off.  jba.

  return success;

}

// ------------------------------------------------------------------------------------------------
/** Build a specific building nearest specified team. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::buildSpecificBuildingNearestTeam( const AsciiString &thingName, const Team *team )
{
	if (team)
		buildSpecificBuildingNearPosition(thingName, team->getEstimateTeamPosition());
}

void AIPlayer::buildSpecificBuildingNearPosition(const AsciiString &thingName, const Coord3D *location)
{
	const ThingTemplate *tTemplate = TheThingFactory->findTemplate(thingName);
	if (!tTemplate || !location)
	{
		return;
	}

	// offset back towards the base.
	Coord2D offset;
	offset.x = location->x - m_baseCenter.x;
	offset.y = location->y - m_baseCenter.y;
	offset.normalize();

	Real angle = tTemplate->getPlacementViewAngle();

	// Accept the requested site if there is room, otherwise look nearby.
	Coord3D newPos = *location;
	Bool valid = TheBuildAssistant->isLocationLegalToBuild(location, tTemplate, angle,
		BuildAssistant::NO_OBJECT_OVERLAP, nullptr, m_player) == LBC_OK;
	if (!valid)
	{
		// Warn.
		AsciiString bldgName = tTemplate->getName();
		bldgName.concat(" - buildSpecificBuildingNearestTeam unable to place.  Attempting to adjust position.");
		TheScriptEngine->AppendDebugMessage( bldgName, false );
		// try to fix.
		Real posOffset;
		// Wiggle it a little :)
		for( posOffset = 0; posOffset < 2 * SUPPLY_CENTER_CLOSE_DIST; posOffset += 2 * PATHFIND_CELL_SIZE_F )
		{
			Real offset = posOffset / 2;
			Real xPos, yPos;
			yPos = location->y-offset;
			for( xPos = location->x - offset; xPos <= location->x + offset; xPos += PATHFIND_CELL_SIZE_F )
			{
				newPos.x = xPos;
				newPos.y = yPos;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, tTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
				if( valid )
					break;

				newPos.y = yPos + posOffset;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, tTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
			}

			if( valid )
				break;

			xPos = location->x - offset;
			for( yPos = location->y - offset; yPos <= location->y + offset; yPos += PATHFIND_CELL_SIZE_F )
			{
				newPos.x = xPos;
				newPos.y = yPos;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, tTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
				if( valid )
					break;

				newPos.x = xPos + posOffset;
				valid = TheBuildAssistant->isLocationLegalToBuild( &newPos, tTemplate, angle,
																						 BuildAssistant::CLEAR_PATH |
																						 BuildAssistant::TERRAIN_RESTRICTIONS |
																						 BuildAssistant::NO_OBJECT_OVERLAP,
																						 nullptr, m_player ) == LBC_OK;
			}

			if( valid )
				break;
		}
	}
	if( valid )
	{
		newPos.z = 0; // All build list locations are ground relative.
		m_player->addToPriorityBuildList( thingName, &newPos, angle );
	}

	TheTerrainVisual->removeAllBibs();	// isLocationLegalToBuild adds bib feedback, turn it off.  jba.

}

// ------------------------------------------------------------------------------------------------
/** Find a supply center we haven't built a supply depot near yet. */
// ------------------------------------------------------------------------------------------------
Object *AIPlayer::findSupplyCenter(Int minimumCash, Bool ownBaseOnly)
{
	Object *bestSupplyWarehouse = nullptr;
	Real bestDistSqr = 0;
	Object *obj;
	Coord3D enemyCenter;
	enemyCenter.zero();
	Region2D bounds;
	Player *enemy = getAiEnemy();
	if (enemy) {
		getPlayerStructureBounds(&bounds, enemy->getPlayerIndex());
		enemyCenter.set( (bounds.lo.x+bounds.hi.x)*0.5f, (bounds.lo.y+bounds.hi.y)*0.5f, 0);
	}

	do {
		for( obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
		{
			if (!obj->isKindOf(KINDOF_STRUCTURE)) continue;
			if (!obj->isKindOf(KINDOF_SUPPLY_SOURCE)) continue;
			static const NameKeyType key_warehouseUpdate = NAMEKEY("SupplyWarehouseDockUpdate");
			SupplyWarehouseDockUpdate *warehouseModule = (SupplyWarehouseDockUpdate*)obj->findUpdateModule( key_warehouseUpdate );
			if( warehouseModule )	{
				Int availableCash = warehouseModule->getBoxesStored()*TheGlobalData->m_baseValuePerSupplyBox;
				if (availableCash<minimumCash) continue;
				if( m_player->getRelationship(obj->getTeam()) == ENEMIES ) {
					continue;
				}

				// Make sure we don't have a supply center near it.
				Coord3D center = *obj->getPosition();
				Real radius = SUPPLY_CENTER_CLOSE_DIST + obj->getGeometryInfo().getBoundingCircleRadius();

				PartitionFilterAcceptByKindOf f1(MAKE_KINDOF_MASK(KINDOF_CASH_GENERATOR), KINDOFMASK_NONE);
				PartitionFilterPlayer f2(m_player, true);	// Only find your own units.
				PartitionFilterOnMap filterMapStatus;


				PartitionFilter *filters[] = { &f1, &f2, &filterMapStatus, nullptr };

				Object *supplyCenter = ThePartitionManager->getClosestObject(&center, radius, FROM_BOUNDINGSPHERE_2D, filters);
				if (supplyCenter) {
					// We already have a supply center.
					continue;
				}
				if (isSupplySourceOfAlly(obj) || isCloserToEnemy(obj->getPosition()) ||
					(ownBaseOnly && (!isInOwnBase(obj->getPosition()) || !isLocationSafe(obj->getPosition(), obj->getTemplate()))))
					continue;

				Real dx, dy;
				dx = obj->getPosition()->x - m_baseCenter.x;
				dy = obj->getPosition()->y - m_baseCenter.y;
				Real distSqr = dx*dx + dy*dy;
				if (isMaverickAI()) {
					// GeneralsX @feature fbraz3 02/12/2026 Allow Maverick to expand map-wide to any revealed, safe, unqueued supply source
					if (!m_influence.isBuilt())
						rebuildInfluence();
					if (ThePartitionManager && ThePartitionManager->getShroudStatusForPlayer(m_player->getPlayerIndex(), obj->getPosition()) == CELLSHROUD_SHROUDED)
						continue;
					if (m_influence.enemyAt(center.x, center.y) > m_influence.friendAt(center.x, center.y))
						continue;
					Bool alreadyQueued = FALSE;
					for (BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext()) {
						if (info->getObjectID() != INVALID_ID || !info->isBuildable())
							continue;
						const ThingTemplate *bt = TheThingFactory->findTemplate(info->getTemplateName());
						if (bt && bt->isKindOf(KINDOF_CASH_GENERATOR) &&
							sqr(info->getLocation()->x - center.x) + sqr(info->getLocation()->y - center.y) <= sqr(radius)) {
							alreadyQueued = TRUE;
							break;
						}
					}
					if (alreadyQueued)
						continue;
				} else if (enemy) {
					// make sure this isn't closer to our enemy than us.
					dx = obj->getPosition()->x - enemyCenter.x;
					dy = obj->getPosition()->y - enemyCenter.y;
					if (distSqr*0.4>(dx*dx+dy*dy)*0.6f) {
						// closer than 60/40 to enemy than to us, probably not a good candidate for expansion.
						continue;
					}
				}

				if (bestSupplyWarehouse==nullptr) {
					bestSupplyWarehouse = obj;
					bestDistSqr = distSqr;
				} else if (bestDistSqr>distSqr) {
					bestSupplyWarehouse = obj;
					bestDistSqr = distSqr;
				}
			}
		}
		if (bestSupplyWarehouse) break;
		minimumCash /= 2;
 	} while (minimumCash > 100);

	return bestSupplyWarehouse;
}

// ------------------------------------------------------------------------------------------------
/**  Build a base defense. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::buildAIBaseDefense(Bool flank)
{
	//
	AsciiString teamStr = "Error : Solo ai doesn't support buildAIBaseDefense. '";
	TheScriptEngine->AppendDebugMessage(teamStr, false);
}

// ------------------------------------------------------------------------------------------------
/** Build a base defense. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::buildAIBaseDefenseStructure(const AsciiString &thingName, Bool flank)
{
	//
	AsciiString teamStr = "Error : Solo ai doesn't support buildAIBaseDefenseStructure. '";
	TheScriptEngine->AppendDebugMessage(teamStr, false);
}

// ------------------------------------------------------------------------------------------------
/** Repair a bridge or other structure. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::repairStructure(ObjectID structure)
{
	Object *structureObj = TheGameLogic->findObjectByID(structure);
	if (structureObj==nullptr) return;
	if (structureObj->getBodyModule()==nullptr) return;
	// If the structure is not noticeably damaged, don't bother.
	BodyDamageType structureState = structureObj->getBodyModule()->getDamageState();
	if (structureState==BODY_PRISTINE) {
		return;
	}
	if (structureObj->isKindOf(KINDOF_BRIDGE)) {
		// Locate the correct post to repair.
	}
	Int i;
	for (i=0; i<m_structuresInQueue; i++) {
		if (m_structuresToRepair[i] == structureObj->getID()) {
			DEBUG_LOG(("info - Bridge already queued for repair."));
			return;
		}
	}
	if (m_structuresInQueue>=MAX_STRUCTURES_TO_REPAIR) {
		DEBUG_LOG(("Structure repair queue is full, ignoring repair request. JBA"));
		return;
	}
	m_structuresToRepair[m_structuresInQueue] = structureObj->getID();
	m_structuresInQueue++;
}

// ------------------------------------------------------------------------------------------------
/** select a skillset for the player. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::selectSkillset(Int skillset)
{
	DEBUG_ASSERTCRASH(m_skillsetSelector == INVALID_SKILLSET_SELECTION,
		("Selecting a skill set (%d) after one has already been chosen (%d) means some points have been incorrectly spent.", skillset + 1, m_skillsetSelector + 1));

	m_skillsetSelector = skillset;
}

// ------------------------------------------------------------------------------------------------
/** Do per frame work (if any) repairing bridges. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::updateBridgeRepair()
{
	if (m_structuresInQueue == 0) return;
	// Check once a second.
	m_bridgeTimer--;
	if (m_bridgeTimer>0) return;
	m_bridgeTimer = static_cast<float>(LOGICFRAMES_PER_SECOND);
	Object *bridgeObj=nullptr;
	while (bridgeObj==nullptr && m_structuresInQueue>0) {
		bridgeObj = TheGameLogic->findObjectByID(m_structuresToRepair[0]);
		if (bridgeObj==nullptr) {
			Int i;
			for (i=0; i<m_structuresInQueue-1; i++) {
				m_structuresToRepair[i] = m_structuresToRepair[i+1];
			}
			m_structuresInQueue--;
		}
	}
	if (m_structuresInQueue == 0) return;

	// Got a bridge to repair.
	Object *dozer = nullptr;
	Coord3D bridgePos = *bridgeObj->getPosition();
	BodyDamageType bridgeState = bridgeObj->getBodyModule()->getDamageState();
	if (m_repairDozer==INVALID_ID) {
		m_dozerIsRepairing = false;
		// Need a dozer.
		if (m_dozerQueuedForRepair) {
			return; // we're waiting for one.
		}
		dozer = findDozer(&bridgePos);
		if (dozer) {
			m_repairDozer = dozer->getID();
			m_repairDozerOrigin = *dozer->getPosition();
			dozer->getAI()->aiRepair(bridgeObj, CMD_FROM_AI);
			DEBUG_LOG(("Telling dozer to repair"));
			m_dozerIsRepairing = true;
			return;
		}
		queueDozer();
		m_dozerQueuedForRepair = true;
		return;
	}

	dozer = TheGameLogic->findObjectByID(m_repairDozer);
	if (dozer==nullptr) {
		m_repairDozer=INVALID_ID; // we got killed.
		m_bridgeTimer=0;
		return; // Just try to find a dozer next frame.
	}

	DozerAIInterface* dozerAI = dozer->getAI()->getDozerAIInterface();
	if (dozerAI==nullptr) {
		DEBUG_CRASH(("Unexpected - dozer doesn't have dozer interface."));
		return;
	}
	if (m_dozerIsRepairing) {
		if (!dozerAI->isAnyTaskPending())	{
			// should be done repairing.
			if (bridgeState==BODY_PRISTINE) {
				DEBUG_LOG(("Dozer finished repairing structure."));
				// we're done.
				Int i;
				for (i=0; i<m_structuresInQueue-1; i++) {
					m_structuresToRepair[i] = m_structuresToRepair[i+1];
				}
				m_structuresInQueue--;
				m_dozerIsRepairing = false;
				if (m_structuresInQueue==0) {
					// Go home.
					Coord3D pos = m_baseCenter;
					if (!m_baseCenterSet) {
						pos = m_repairDozerOrigin;
					}
					AIUpdateInterface *ai=dozer->getAI();
					TheAI->pathfinder()->adjustToPossibleDestination(dozer, ai->getLocomotorSet(), &pos);
					dozer->getAI()->aiMoveToPosition(&pos, CMD_FROM_AI);
					return;
				}
			}
		}	else {
			// dozer should be working on the bridge.
			return;
		}
	}
	dozer->getAI()->aiRepair(bridgeObj, CMD_FROM_AI);
	m_dozerIsRepairing = true;
	DEBUG_LOG(("Telling dozer to repair"));
}

// ------------------------------------------------------------------------------------------------
/** Build a specific team.  If priorityBuild, put at front of queue with priority set. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::buildSpecificAITeam( TeamPrototype *teamProto, Bool priorityBuild)
{
	//
	// Create "Team in queue" based on team population
	//
	if (teamProto)
	{
		if (!m_player->getCanBuildUnits()) {
			AsciiString teamStr = "Can't build team '";
			teamStr.concat(teamProto->getName());
			teamStr.concat("' because build units is disabled.");
			TheScriptEngine->AppendDebugMessage(teamStr, false);
			return;
		}
		if (priorityBuild && teamProto->getIsSingleton()) {
			Team *singletonTeam = TheTeamFactory->findTeam( teamProto->getName() );
			if (singletonTeam && singletonTeam->hasAnyObjects()) {
				AsciiString teamStr = "Unable to build singleton team '";
				teamStr.concat("' because team already exists.");
				TheScriptEngine->AppendDebugMessage(teamStr, false);
				return;
			}
		}
		// Check & make sure we have factories.
		Bool needMoney;
		if (!isPossibleToBuildTeam(teamProto, false, needMoney)) {
			if (needMoney) {
				// Queue it up anyway.
				AsciiString teamStr = "Note - queueing team '";
				teamStr.concat(teamProto->getName());
				teamStr.concat("' but there is enough money.");
				TheScriptEngine->AppendDebugMessage(teamStr, false);
			} else {
				// Tech tree doesn't work.
				AsciiString teamStr = "Unable to build team '";
				teamStr.concat(teamProto->getName());
				if (needMoney) {
					teamStr.concat("' - Not enough money.");
				} else {
					teamStr.concat("' because required factories/tech don't exist.");
				}
				TheScriptEngine->AppendDebugMessage(teamStr, false);
				return;
			}
		}
		const TCreateUnitsInfo *unitInfo = &teamProto->getTemplateInfo()->m_unitsInfo[0];
		WorkOrder *orders = nullptr;
		Int i;
		// Queue up optional units.
		for( i=0; i<teamProto->getTemplateInfo()->m_numUnitsInfo; i++ )
		{
			const ThingTemplate *thing = TheThingFactory->findTemplate( unitInfo[i].unitThingName );
			if (thing)
			{
				int count = unitInfo[i].maxUnits-unitInfo[i].minUnits;
				if (count>0) {
					WorkOrder *order = newInstance(WorkOrder);
					order->m_thing = thing;
					order->m_factoryID = INVALID_ID;
					order->m_numRequired = count;
					// prepend to head of list
					order->m_next = orders;
					orders = order;
				}
			}
		}
		// Queue up required units.
		for( i=0; i<teamProto->getTemplateInfo()->m_numUnitsInfo; i++ )
		{
			const ThingTemplate *thing = TheThingFactory->findTemplate( unitInfo[i].unitThingName );
			if (thing)
			{
				int count = unitInfo[i].minUnits;
				WorkOrder *order = newInstance(WorkOrder);
				order->m_thing = thing;
				order->m_factoryID = INVALID_ID;
				order->m_numRequired = count;
				order->m_required = true;
				// prepend to head of list
				order->m_next = orders;
				orders = order;
			}
		}
		if (orders)
		{
			/* We have something to build. */
			TeamInQueue *team = newInstance(TeamInQueue);
			if (priorityBuild) {
				// Put in front of queue.
				prependTo_TeamBuildQueue(team);
				team->m_priorityBuild = true;
			}	else {
				// Put in back of queue.
				reverse_TeamBuildQueue();
				prependTo_TeamBuildQueue(team);
				reverse_TeamBuildQueue();
				team->m_priorityBuild = false;
			}
			team->m_workOrders = orders;
			team->m_frameStarted = TheGameLogic->getFrame();
			// create inactive team to place members into as they are built
			// when team is complete, the team is activated
			team->m_team = TheTeamFactory->createInactiveTeam( teamProto->getName() );
			AsciiString teamName = teamProto->getName();
			teamName.concat(" - starting team build.");
			TheScriptEngine->AppendDebugMessage(teamName, false);
			m_teamDelay = 0;
			if (team->m_team->getPrototype()->getTemplateInfo()->m_executeActions) {
				const Script *script = TheScriptEngine->findScriptByName(team->m_team->getPrototype()->getTemplateInfo()->m_productionCondition);
				if (script && script->getAction()) {
					TheScriptEngine->friend_executeAction(script->getAction(), team->m_team);
				}
			}
		} else {
			if (TheGlobalData->m_debugAI) {
				AsciiString teamName = teamProto->getName();
				teamName.concat(" - contains 0 buildable units.");
				TheScriptEngine->AppendDebugMessage(teamName, false);
			}
		}

	}
}

// ------------------------------------------------------------------------------------------------
/** Recruit a specific team, within the specific radius of the home position. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::recruitSpecificAITeam(TeamPrototype *teamProto, Real recruitRadius)
{
	if (recruitRadius < 1) recruitRadius = 99999.0f;
	//
	// Create "Team in queue" based on team population
	//
	if (teamProto)
	{
		if (teamProto->getIsSingleton()) {
			Team *singletonTeam = TheTeamFactory->findTeam( teamProto->getName() );
			if (singletonTeam && singletonTeam->hasAnyObjects()) {
				AsciiString teamStr = "Unable to recruit singleton team '";
				teamStr.concat("' because team already exists.");
				TheScriptEngine->AppendDebugMessage(teamStr, false);
				return;
			}
		}
		if (!teamProto->getTemplateInfo()->m_hasHomeLocation && !isSkirmishAI())
		{
			AsciiString teamStr = "Error : team '";
			teamStr.concat(teamProto->getName());
			teamStr.concat("' has no Home Position (or Origin).");
			TheScriptEngine->AppendDebugMessage(teamStr, false);
		}
		// create inactive team to place members into as they are built
		// when team is complete, the team is activated
		Team *theTeam = TheTeamFactory->createInactiveTeam( teamProto->getName() );
		AsciiString teamName = teamProto->getName();
		teamName.concat(" - Recruiting.");
		TheScriptEngine->AppendDebugMessage(teamName, false);
		const TCreateUnitsInfo *unitInfo = &teamProto->getTemplateInfo()->m_unitsInfo[0];
//		WorkOrder *orders = nullptr;
		Int i;
		Int unitsRecruited = 0;
		// Recruit.
		for( i=0; i<teamProto->getTemplateInfo()->m_numUnitsInfo; i++ )
		{
			const ThingTemplate *thing = TheThingFactory->findTemplate( unitInfo[i].unitThingName );
			if (thing)
			{
				int count = unitInfo[i].maxUnits;
				while (count>0) {
					Object *unit = theTeam->tryToRecruit(thing, &teamProto->getTemplateInfo()->m_homeLocation, recruitRadius);
					if (unit)
					{
						unitsRecruited++;

						AsciiString teamStr = "Team '";
						teamStr.concat(theTeam->getPrototype()->getName());
						teamStr.concat("' recruits ");
						teamStr.concat(thing->getName());
						teamStr.concat(" from team '");
						teamStr.concat(unit->getTeam()->getPrototype()->getName());
						teamStr.concat("'");
						TheScriptEngine->AppendDebugMessage(teamStr, false);

						unit->setTeam(theTeam);

						AIUpdateInterface *ai = unit->getAIUpdateInterface();
						if (ai)
						{
#ifdef DEBUG_LOGGING
							Coord3D pos = *unit->getPosition();
							Coord3D to = teamProto->getTemplateInfo()->m_homeLocation;
							DEBUG_LOG(("Moving unit from %f,%f to %f,%f", pos.x, pos.y , to.x, to.y ));
#endif
							ai->aiMoveToPosition( &teamProto->getTemplateInfo()->m_homeLocation, CMD_FROM_AI);
						}
					} else {
						break;
					}
					count--;
				}
			}
		}
		if (unitsRecruited>0)
		{
			/* We have something to build. */
			TeamInQueue *team = newInstance(TeamInQueue);
			// Put in front of queue.
			prependTo_TeamReadyQueue(team);
			team->m_priorityBuild = false;
			team->m_workOrders = nullptr;
			team->m_frameStarted = TheGameLogic->getFrame();
			team->m_team = theTeam;
			AsciiString teamName = teamProto->getName();
			teamName.concat(" - Finished recruiting.");
			TheScriptEngine->AppendDebugMessage(teamName, false);
		}	else {
			//disband.
			if (!theTeam->getPrototype()->getIsSingleton()) {
				deleteInstance(theTeam);
				theTeam = nullptr;
			}
			AsciiString teamName = teamProto->getName();
			teamName.concat(" - Recruited 0 units, disbanding.");
			TheScriptEngine->AppendDebugMessage(teamName, false);
		}
	}
}

// ------------------------------------------------------------------------------------------------
/** Train our teams. */
// ------------------------------------------------------------------------------------------------
void AIPlayer::processTeamBuilding()
{
	// select a new team
	if (selectTeamToBuild()) {
		queueUnits();
	}
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void AIPlayer::queueUnits()
{

	queueSupplyTruck();

	// For each member of the current team to build, try to find a faction building to build it.
	//
	for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
	{
		TeamInQueue *team = iter.cur();
		for( WorkOrder *order = team->m_workOrders; order; order = order->m_next )
		{
			// check if there is a unit on the map that we can steal (recruit) instead of building
			// @todo: Should this try to alter the home location of the recruiting area to
			// the center of the team, or to the home area of this player?
			Coord3D home = team->m_team->getPrototype()->getTemplateInfo()->m_homeLocation;
			Bool hasHome = false;
			if (team->m_team->getPrototype()->getTemplateInfo()->m_hasHomeLocation) {
				hasHome = true;
			} else {
				hasHome = getBaseCenter(&home);
			}
			while (order->isWaitingToBuild()) {

				Object *unit = team->m_team->tryToRecruit(order->m_thing, &home, TheAI->getAiData()->m_maxRecruitDistance);
				if (TheGameLogic->usesWingCoordination() && unit && unit->getID() == m_capturerID)
					break;
				if (unit)
				{
					order->m_numCompleted++;

					AsciiString teamStr = "Team '";
					teamStr.concat(team->m_team->getPrototype()->getName());
					teamStr.concat("' recruits ");
					teamStr.concat(order->m_thing->getName());
					teamStr.concat(" from team '");
					teamStr.concat(unit->getTeam()->getPrototype()->getName());
					teamStr.concat("'");
					TheScriptEngine->AppendDebugMessage(teamStr, false);

					unit->setTeam(team->m_team);

					AIUpdateInterface *ai = unit->getAIUpdateInterface();
					if (hasHome) {
						ai->aiMoveToPosition( &home, CMD_FROM_AI);
					} else {
						ai->aiIdle(CMD_FROM_AI); // stop, you've been recruited.
					}
				}	else {
					break;
				}
			}
			if (order->isWaitingToBuild())
			{

				// start the creation of a new unit
				startTraining( order, team->m_priorityBuild, team->m_team->getName());
			}
			else
			{
				// we are under construction, verify our factory still exists
				order->validateFactory(m_player);
			}
		}
	}
}

//----------------------------------------------------------------------------------------------------------
/**
 * See if it's time to build another base building.
 */
void AIPlayer::doBaseBuilding()
{
	if (m_player->getCanBuildBase()) {
		// See if we are ready to start trying a structure.
		if (!m_readyToBuildStructure) {
			m_structureTimer--;
			if (m_structureTimer<=0) {
				m_readyToBuildStructure = true;
				m_buildDelay = 0;
			}
		}
		// This timer is to keep from banging on the logic each frame.  If something interesting
		// happens, like a building is added or a unit finished, the timers are shortcut.
		m_buildDelay--;
		if (m_buildDelay<1) {
			if (m_readyToBuildStructure) {
				processBaseBuilding();
			}
			if (m_buildDelay<1) {
				// processBaseBuilding may reset m_buildDelay.
				m_buildDelay = 2*LOGICFRAMES_PER_SECOND; // check again in 2 seconds.
			}
			// Note that this timer gets shortcut when a building is completed.
		}
	}
}

//----------------------------------------------------------------------------------------------------------
/**
 * See if any ready teams have finished moving to the rally point.
 */
void AIPlayer::checkReadyTeams()
{
	// See if any ready teams are gathered at their rally point
	{
		// needed to scope iter.  silly ms c++.
		for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamReadyQueue(); !iter.done(); iter.advance())
		{
			TeamInQueue *team = iter.cur();
			// If 60 seconds passed, start anyway.
			Bool timeExpired = team->m_frameStarted+60*LOGICFRAMES_PER_SECOND < TheGameLogic->getFrame();
			Bool allIdle=TRUE;
			Bool anyIdle = FALSE;
			if (team->m_reinforcement) {
				Object *obj = TheGameLogic->findObjectByID(team->m_reinforcementID);
				if (obj && obj->getAIUpdateInterface()) {
					allIdle = obj->getAIUpdateInterface()->isIdle();
					anyIdle = allIdle;
				}
			} else {
				allIdle = team->m_team->isIdle();
				for (DLINK_ITERATOR<Object> iter = team->m_team->iterate_TeamMemberList(); !iter.done(); iter.advance()) {
					Object *obj = iter.cur();
					if (obj->getAI() && obj->getAI()->isIdle()) {
						anyIdle = true;
					}
				}
			}
			if (anyIdle && team->m_team->getPrototype()->getTemplateInfo()->m_executeActions) {
				const Script *script = TheScriptEngine->findScriptByName(team->m_team->getPrototype()->getTemplateInfo()->m_productionCondition);
				if (script && script->getAction()) {
					// we have a start action.  So don't wait for allIdle as the team may be guarding.
					allIdle = true;
				}
			}
			if (timeExpired) allIdle = true;
			if (allIdle) {
				if (!team->m_sentToStartLocation) {
					team->m_sentToStartLocation = true;
					/*
					if (team->m_team->getPrototype()->getTemplateInfo()->m_hasHomeLocation &&
							!team->m_reinforcement) {
 						AIGroupPtr theGroup = TheAI->createGroup();
						if (theGroup) {
							team->m_team->getTeamAsAIGroup(theGroup.Peek());
							Coord3D destination = team->m_team->getPrototype()->getTemplateInfo()->m_homeLocation;
							theGroup->groupTightenToPosition( &destination, false, CMD_FROM_AI );
							team->m_frameStarted = TheGameLogic->getFrame();
							continue;
						}
					}
					*/
				}
				// Start the team up.
				removeFrom_TeamReadyQueue(team);
				if (team->m_reinforcement) {
					Object *obj = TheGameLogic->findObjectByID(team->m_reinforcementID);
					if (obj&&obj->getAIUpdateInterface()) {
						obj->getAIUpdateInterface()->joinTeam();
					}
				} else {
					// mark our completed team as "active" - this will invoke any OnCreate scripts, etc.
					team->m_team->setActive();
					if (isSkirmishAI()) {
						TheScriptEngine->clearTeamFlags();
					}
					if (TheGlobalData->m_debugAI) {
						AsciiString teamName = team->m_team->getPrototype()->getName();
						teamName.concat(" - team activated.");
						TheScriptEngine->AppendDebugMessage(teamName, false);
					}
				}
				deleteInstance(team);
				iter = iterate_TeamReadyQueue();
			}
		}
	}
}

//----------------------------------------------------------------------------------------------------------
/**
 * See if any queued teams have finished building, or have run out of time.
 */
void AIPlayer::checkQueuedTeams()
{
	// See if any teams are expired.
	{
		// needed to scope iter.  silly ms c++.
		for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
		{
			TeamInQueue *team = iter.cur();
			if (team && team->isBuildTimeExpired())	{
				if (team->isMinimumBuilt())
				{
					if (team->areBuildsComplete()) {
						// Move to ready queue
						removeFrom_TeamBuildQueue(team);
						prependTo_TeamReadyQueue(team);
					}	else {
						continue;
					}
				}	else {
					// Disband.
					removeFrom_TeamBuildQueue(team);
					team->disband();
					deleteInstance(team);
					if (isSkirmishAI()) {
						TheScriptEngine->clearTeamFlags();
					}
				}
				iter = iterate_TeamBuildQueue();
			}
		}
	}

	// See if any teams are ready.
	{
		// needed to scope iter.  silly ms c++.
		for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
		{
			TeamInQueue *team = iter.cur();
			if (team && team->isAllBuilt())
			{
				// Move to ready queue
				removeFrom_TeamBuildQueue(team);
				prependTo_TeamReadyQueue(team);
				iter = iterate_TeamBuildQueue();
				continue;
			}
			Bool anyIdle = false;
			for (DLINK_ITERATOR<Object> iter = team->m_team->iterate_TeamMemberList(); !iter.done(); iter.advance()) {
				Object *obj = iter.cur();
				if (obj && obj->getAI() && obj->getAI()->isIdle()) {
					anyIdle = true;
				}
			}
			if (anyIdle) {
				if (team->m_team->getPrototype()->getTemplateInfo()->m_executeActions) {
					const Script *script = TheScriptEngine->findScriptByName(team->m_team->getPrototype()->getTemplateInfo()->m_productionCondition);
					if (script) {
						TheScriptEngine->friend_executeAction(script->getAction(), team->m_team);
					}
				}
			}
		}
	}
}

//----------------------------------------------------------------------------------------------------------
/**
 * See if it is time to start another ai team building.
 */
void AIPlayer::doTeamBuilding()
{
	// See if any teams are expired.
	if (m_player->getCanBuildUnits()) {
		// See if we are ready to start trying a team.
		if (!m_readyToBuildTeam) {
			// GeneralsX @feature fbraz3 01/12/2026 Accelerate team cadence when Maverick floats surplus cash
			if (isMaverickAI() && m_player->getMoney()->countMoney() >= 3000 && m_teamTimer > 2 * LOGICFRAMES_PER_SECOND) {
				m_teamTimer = 2 * LOGICFRAMES_PER_SECOND;
			}
			m_teamTimer--;
			if (m_teamTimer<=0) {
				m_readyToBuildTeam = true;
				m_teamDelay = 0;
			}
		}

		// This timer is to keep from banging on the logic each frame.  If something interesting
		// happens, like a building is added or a unit finished, the timers are shortcut.
		m_teamDelay--;
		if (m_teamDelay<1) {
			queueUnits(); // update the queues.
			if (m_readyToBuildTeam) {
				processTeamBuilding();
			}
			m_teamDelay = 5*LOGICFRAMES_PER_SECOND; // check again in 5 seconds.
			// Note that this timer gets shortcut when a unit or building is completed.
		}
	}
}

//----------------------------------------------------------------------------------------------------------
/**
 * See if it is time to start another upgrade or skill building.
 */
void AIPlayer::doUpgradesAndSkills()
{
	if (TheGameLogic->getFrame() < 2) {
		// can't do updates on the first few frames
		return;
	}

	Bool checkScience = m_player->getSciencePurchasePoints()>0;
	if (!checkScience) {
		return;
	}
	const AISideInfo *sideInfo = TheAI->getAiData()->m_sideInfo;
	while (sideInfo) {
		if (sideInfo->m_side == m_player->getSide()) {
			break;
		}
		sideInfo = sideInfo->m_next;
	}
	if (sideInfo == nullptr) return;

	if (m_skillsetSelector == INVALID_SKILLSET_SELECTION) {
		Int limit = 0;
		// Pick randomly among the skillsets that have skills.
		// Designers sometimes only define skillset 1 & 2, or some such.  jba.
		if (sideInfo->m_skillSet2.m_numSkills>0) {
			limit = 1;
			if (sideInfo->m_skillSet3.m_numSkills>0) {
				limit = 2;
				if (sideInfo->m_skillSet4.m_numSkills>0) {
					limit = 3;
					if (sideInfo->m_skillSet5.m_numSkills>0) {
						limit = 4;
					}
				}
			}
		}
		if (isSkirmishAI()) {
			m_skillsetSelector = GameLogicRandomValue(0, limit);
		} else {
			m_skillsetSelector = 0; // Non-skirmish default to 0.  jba.
		}
	}

	// SKILLS
	if (m_player->getSciencePurchasePoints()>0) {
		const TSkillSet *skillset;
		switch(m_skillsetSelector) {
			default:
			case 0: skillset = &sideInfo->m_skillSet1; break;
			case 1: skillset = &sideInfo->m_skillSet2; break;
			case 2: skillset = &sideInfo->m_skillSet3; break;
			case 3: skillset = &sideInfo->m_skillSet4; break;
			case 4: skillset = &sideInfo->m_skillSet5; break;
		}
		Int i;
		for (i=0; i<skillset->m_numSkills; i++) {
			ScienceType science = skillset->m_skills[i];
			if (TheGameLogic->usesWingFormation() && isWingPocket())
			{
				AsciiString name = TheScienceStore->getInternalNameForScience(science);
				name.toLower();
				if (strstr(name.str(), "paradrop"))
					continue;
			}
			if (isMaverickAI()) {
				// GeneralsX @feature fbraz3 01/12/2026 Skip low-value Repair powers so Maverick buys combat/recon/eco powers
				if (strstr(TheScienceStore->getInternalNameForScience(science).str(), "Repair") != nullptr) {
					continue;
				}
				if (!m_player->hasScience(science)) {
					const Int cost = TheScienceStore->getSciencePurchaseCost(science);
					if (cost > m_player->getSciencePurchasePoints()) {
						break;
					}
				}
			}
			if (m_player->isCapableOfPurchasingScience(science)) {
				if (m_player->attemptToPurchaseScience(science)) {
						AsciiString msg = TheNameKeyGenerator->keyToName(m_player->getPlayerNameKey());
						msg.concat(" purchases from SkillSet");
						msg.concat('1'+m_skillsetSelector);
						msg.concat(' ');
						msg.concat(TheScienceStore->getInternalNameForScience(science));
						msg.concat(".");
						TheScriptEngine->AppendDebugMessage( msg, false);
				}
			}
		}
	}


}

static Bool isRadarVan(const ThingTemplate *unit)
{
	return unit->isKindOf(KINDOF_VEHICLE) && strstr(unit->getName().str(), "RadarVan") != nullptr;
}

// Include other Arms Dealers' queues so simultaneous team requests do not
// produce several detectors before the first one appears.
Bool AIPlayer::enoughWingAA(const ThingTemplate *unit) const
{
	if (!TheGameLogic->usesWingRoutes() || m_wingRole != WingFlank || !unit)
		return FALSE;
	const auto name = unit->getName();
	if (!strstr(name.str(), "TankGattling") && !strstr(name.str(), "QuadCannon"))
		return FALSE;
	Int count = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
		if (o->getControllingPlayer() == m_player && !o->isEffectivelyDead() &&
		    o->isKindOf(KINDOF_VEHICLE) && wingAA(o) && ++count >= 26)
			return TRUE;
	return FALSE;
}

Bool AIPlayer::preferGattling(const ThingTemplate *unit) const
{
	if (!unit || !TheGameLogic->usesWingFormation() || m_wingRole != WingFlank ||
	    !strstr(unit->getName().str(), "ListeningOutpost"))
		return FALSE;
	// The lane opponent can be GLA even when the other pocket is Air Force.
	for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
		if (obj->getControllingPlayer() && obj->getControllingPlayer()->getSide() == "AmericaAirForceGeneral" &&
		    m_player->getRelationship(obj->getTeam()) == ENEMIES && !obj->isEffectivelyDead() &&
		    maverickKnowsAbout(obj, m_player->getPlayerIndex()))
			return TRUE;
	return FALSE;
}

Bool AIPlayer::wingGuardAssigned(ObjectID id) const
{
	if (m_wingRole != WingFlank)
		return FALSE;
	for (ObjectID guard : m_wingGuard)
		if (guard == id)
			return TRUE;
	return FALSE;
}

Bool AIPlayer::hasRadarVanOrOrder(const ThingTemplate *unit) const
{
	if (!unit || !isRadarVan(unit) || !isMaverickAI() ||
	    (!TheGameLogic->usesWingCoordination() && !TheGameLogic->followsAIRules(AI_RULES_WING_TACTICS)))
		return FALSE;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || o->isEffectivelyDead())
			continue;
		if (isRadarVan(o->getTemplate()))
			return TRUE;
		auto production = o->getProductionUpdateInterface();
		if (production && production->countUnitTypeInQueue(unit))
			return TRUE;
	}
	return FALSE;
}

static void keepRadarVanAtBase(Object *unit, void *context)
{
	if (!unit || !isRadarVan(unit->getTemplate()) || unit->isEffectivelyDead() || unit->isContained())
		return;
	AIUpdateInterface *ai = unit->getAI();
	if (!ai)
		return;

	Coord3D *home = static_cast<Coord3D *>(context);
	const Coord3D *goal = ai->isMoving() ? ai->getGoalPosition() : nullptr;
	const auto away = [home](const Coord3D *point) {
		return sqr(point->x - home->x) + sqr(point->y - home->y) > sqr(350.0f);
	};
	if (goal ? away(goal) : away(unit->getPosition()))
		ai->aiMoveToPosition(home, CMD_FROM_AI);
}

//----------------------------------------------------------------------------------------------------------
/**
 * Perform computer-controlled player AI
 */
//DECLARE_PERF_TIMER(AIPlayer_update)
void AIPlayer::update()
{
	//USE_PERF_TIMER(AIPlayer_update)

	const Bool noRushMatch = TheGameLogic->getNoRushMinutes() != 0;
	const Bool stalled = isRushAI() && !noRushMatch && rushIsStalled(m_player);
	updateWing();
	if (isRushAI() && !noRushMatch && !stalled && m_wingRole!=WingPocket)
		doRushOpening();

	doBaseBuilding();		// See if it's time to build another building.

	checkReadyTeams(); // See if any teams are ready to start.

	checkQueuedTeams(); // See if any teams are complete.

	doTeamBuilding(); // See if it's time to start another team.

	doUpgradesAndSkills(); // See if it's time to build an upgrade or buy a skill.

	updateBridgeRepair(); // Handle any bridge repairs.

	if (isSkirmishAI() && !TheGameLogic->isInSinglePlayerGame() && m_baseCenterSet &&
		TheGameLogic->getFrame() % (LOGICFRAMES_PER_SECOND / 2) == 0 && m_player->getSide().startsWith("GLA"))
		m_player->iterateObjects(keepRadarVanAtBase, &m_baseCenter);

	if (isMaverickAI() || noRushMatch)
	{
		doScouting();
		if (!isRushAI() || noRushMatch || stalled || TheGameLogic->getFrame() >= 150u*LOGICFRAMES_PER_SECOND)
			doAdaptiveEconomy();
	}

	if (isMaverickAI())
	{
		doTactics();
		doRetreats();
		doCapture();
		if (playsOil())
		{
			captureOil();
			digOilTunnels();
		}
		doHijack();
	}

	if (TheGameLogic->followsAIRules(AI_RULES_MASS_STRIKES) && m_baseCenterSet &&
	    TheGameLogic->getFrame() % LOGICFRAMES_PER_SECOND == 0)
		prepareSneakAttack();
}

//----------------------------------------------------------------------------------------------------------
/**
 * Find any things that build stuff & add them to the build list.  Then build any initially built
 * buildings.
 */
void AIPlayer::newMap()
{
	BuildListInfo *info = m_player->getBuildList();
	// Add any factories placed to the build list.
	Object *obj;
	for( obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{

		Player *owner = obj->getControllingPlayer();
		if (owner==m_player) {
			// See if it's a factory.
			ProductionUpdateInterface *pu = obj->getProductionUpdateInterface();
			// If it doesn't produce, continue.
			if (!pu) continue;
			m_player->addToBuildList(obj);
		}

	}
	computeCenterAndRadiusOfBase(&m_baseCenter, &m_baseRadius);

	// Build any with the initially built flag.
	for( /* nothing */; info; info = info->getNext() )
	{
		AsciiString name = info->getTemplateName();
		if (name.isEmpty()) continue;
		const ThingTemplate *bldgPlan = TheThingFactory->findTemplate( name );
		if (!bldgPlan) {
			DEBUG_LOG(("*** ERROR - Build list building '%s' doesn't exist.", name.str()));
			continue;
		}
		if (info->isInitiallyBuilt()) {
			buildStructureNow(bldgPlan, info);
		} else {
			info->incrementNumRebuilds(); // the initial build in the normal build list consumes a rebuild, so add one.
		}
	}
}

// ------------------------------------------------------------------------------------------------
/** Find the center of the base and the radius of buildings.  */
// ------------------------------------------------------------------------------------------------
void AIPlayer::computeCenterAndRadiusOfBase(Coord3D *center, Real *radius)
{
	//
	BuildListInfo *info;
	Coord2D totalPos;
	totalPos.x = 0;
	totalPos.y = 0;
	Int numBldg=0;
	for( info = m_player->getBuildList(); info; info = info->getNext() )
	{
		AsciiString name = info->getTemplateName();
		if (name.isEmpty()) continue;
		const ThingTemplate *bldgPlan = TheThingFactory->findTemplate( name );
		if (!bldgPlan) {
			continue;
		}
		Coord3D pos = *info->getLocation();
		totalPos.x += pos.x;
		totalPos.y += pos.y;
		numBldg++;
	}
	if (numBldg>0) {
		totalPos.x /= numBldg;
		totalPos.y /= numBldg;
	}

	m_baseCenterSet = numBldg>0;
	center->x = totalPos.x;
	center->y = totalPos.y;

	Real maxRadSqr = 0;
	//
	for( info = m_player->getBuildList(); info; info = info->getNext() )
	{
		AsciiString name = info->getTemplateName();
		if (name.isEmpty()) continue;
		const ThingTemplate *bldgPlan = TheThingFactory->findTemplate( name );
		if (!bldgPlan) {
			continue;
		}
		Coord3D pos = *info->getLocation();
		Real dx = pos.x-center->x;
		Real dy = pos.y-center->y;
		if (dx<0) dx = -dx;
		if (dy<0) dy = -dy;
		Real bldgRadius = bldgPlan->getTemplateGeometryInfo().getBoundingCircleRadius()*0.4f;
		dx += bldgRadius;
		dy += bldgRadius;
		Real radSqr = dx*dx+dy*dy;
		if (radSqr>maxRadSqr) maxRadSqr=radSqr;
	}
	*radius = WWMath::Sqrt(maxRadSqr);
}

//----------------------------------------------------------------------------------------------------------
/**
 * Checks to see if we're building a dozer.
 */
Bool AIPlayer::dozerInQueue()
{
	{
		// needed to scope iter.  silly ms c++.
		for ( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance())
		{
			TeamInQueue *team = iter.cur();
			if (team && team->includesADozer() )
			{
				return true; // dozer is building already.
			}
		}
	}
	return false;
}

//----------------------------------------------------------------------------------------------------------
/**
 * Queues up a dozer.
 */
void AIPlayer::queueDozer()
{

	if (dozerInQueue()) return;
	// Find a factory that can build a dozer.

	Bool canBuildUnits = m_player->getCanBuildUnits();
	// If we need a dozer, turn on unit building for a moment.
	m_player->setCanBuildUnits(true);
	const ThingTemplate *tTemplate = TheThingFactory->firstTemplate();
	while (tTemplate) {
		if (tTemplate->isKindOf(KINDOF_DOZER)) {
			Object *factory = findFactory(tTemplate, true);
			if (factory) {
				// we can build one.
				WorkOrder *order = newInstance(WorkOrder);
				order->m_thing = tTemplate;
				order->m_factoryID = INVALID_ID;
				order->m_numRequired = 1;
				order->m_required = true;
				order->m_isResourceGatherer = FALSE;
				// prepend to head of list
				order->m_next = nullptr;
				TeamInQueue *team = newInstance(TeamInQueue);
				// Put in front of queue.
				prependTo_TeamBuildQueue(team);
				team->m_priorityBuild = true;
				team->m_workOrders = order;
				team->m_frameStarted = TheGameLogic->getFrame();
				// Stick it on the default team
				team->m_team = m_player->getDefaultTeam();
				AsciiString teamName = "DOZER - building one at the ";
				teamName.concat(factory->getTemplate()->getName());
				TheScriptEngine->AppendDebugMessage(teamName, false);
				m_teamDelay = 0;
				startTraining( order, team->m_priorityBuild, team->m_team->getName());
				break;
			}
		}
		tTemplate = tTemplate->friend_getNextTemplate();
	}
	// restore canbuildunits.
	m_player->setCanBuildUnits(canBuildUnits);
}


//-------------------------------------------------------------------------------------------------
/** Difficulty level for this player */
//-------------------------------------------------------------------------------------------------
enum GameDifficulty AIPlayer::getAIDifficulty() const
{
	return m_difficulty;
}


//----------------------------------------------------------------------------------------------------------
/**
 * Finds a dozer that isn't building or collecting resources.
 */
Object * AIPlayer::findDozer( const Coord3D *pos )
{
	// Add any factories placed to the build list.
	Object *obj;
	Object *dozer = nullptr;
	Bool needDozer = true;
	Object *closestDozer=nullptr;
	Real closestDistSqr = 0;
	Object *fallbackWorker = nullptr;
	Real fallbackWorkerDistSqr = 0.0f;

	for( obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{

		Player *owner = obj->getControllingPlayer();
		if (owner==m_player) {
			// See if it's a dozer.
			if (obj->isKindOf(KINDOF_DOZER)) {

				AIUpdateInterface *ai = obj->getAIUpdateInterface();
				if (ai==nullptr) {
					continue;
				}


				DozerAIInterface* dozerAI = ai->getDozerAIInterface();
				if (dozerAI) {
					// Since workers can be dozers, hmmm....
					SupplyTruckAIInterface* supplyTruckAI = ai->getSupplyTruckAIInterface();
					if( !dozerAI->isAnyTaskPending() && supplyTruckAI ) {
						// If it is gathering supplies, don't steal it unless Maverick has no idle builder.
						if (supplyTruckAI->isCurrentlyFerryingSupplies() || supplyTruckAI->isForcedIntoWantingState())
						{
							if (isMaverickAI() && obj->getID() != m_repairDozer && !dozerAI->isTaskPending(DOZER_TASK_BUILD)) {
								const Real dx = pos->x - obj->getPosition()->x;
								const Real dy = pos->y - obj->getPosition()->y;
								const Real dSqr = dx*dx + dy*dy;
								if (fallbackWorker == nullptr || dSqr < fallbackWorkerDistSqr) {
									fallbackWorker = obj;
									fallbackWorkerDistSqr = dSqr;
								}
							}
							continue;
						}
					}
					if (obj->getID() == m_repairDozer) {
						continue; // don't steal the repair dozer.
					}
					needDozer = false; // dozer exists, may be busy.
					if (dozerAI->isTaskPending(DOZER_TASK_BUILD)) {
						continue; // already building.
					}
					if (!dozerAI->isAnyTaskPending()) {
						dozer = obj; // prefer an idle dozer
					}
					if (dozer==nullptr) {
						dozer = obj; // but we'll take one doing stuff.
					}
					if (dozer && !dozerAI->isAnyTaskPending()) {
						// Got a good one, track closest.
						Real distSqr;
						Real dx, dy;
						dx = pos->x - dozer->getPosition()->x;
						dy = pos->y - dozer->getPosition()->y;
						distSqr = dx*dx+dy*dy;
						if (closestDozer == nullptr) {
							closestDozer = dozer;
							closestDistSqr = distSqr;
						} else if (distSqr < closestDistSqr) {
							closestDozer = dozer;
							closestDistSqr = distSqr;
						}
					}
				}
			}
		}

	}
	if (needDozer) {
		queueDozer();
	}
	if (closestDozer) return closestDozer;
	if (dozer) return dozer;
	if (isMaverickAI() && fallbackWorker) return fallbackWorker;
	return nullptr;
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void AIPlayer::crc( Xfer *xfer )
{

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version
	* 2: added m_teamSeconds delay.
	* 3: Added m_curWarehouseID.
	* 1: Reset back to 1 with major save file changes.
	* 5: Added the Hostile Dawn wing, Raptor volleys, Sneak Attack raid and oil capture.
*/
// ------------------------------------------------------------------------------------------------
void AIPlayer::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 5;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// team build queue count
	UnsignedShort teamBuildQueueCount = 0;
	for( DLINK_ITERATOR< TeamInQueue > teamInQueueIt = iterate_TeamBuildQueue();
			 teamInQueueIt.done() == FALSE;
			 teamInQueueIt.advance() )
		teamBuildQueueCount++;
	xfer->xferUnsignedShort( &teamBuildQueueCount );

	// team build queue data
	TeamInQueue *teamInQueue;
	if( xfer->getXferMode() == XFER_SAVE )
	{

		for( DLINK_ITERATOR< TeamInQueue > teamInQueueIt = iterate_TeamBuildQueue();
				 teamInQueueIt.done() == FALSE;
				 teamInQueueIt.advance() )
		{

			// get element data
			teamInQueue = teamInQueueIt.cur();

			// xfer it
			xfer->xferSnapshot( teamInQueue );

		}

	}
	else
	{

		// sanity, the list must be empty
		if( getFirstItemIn_TeamBuildQueue() != nullptr )
		{

			DEBUG_CRASH(( "AIPlayer::xfer - TeamBuildQueue head is not null, you should delete it or something before loading a new list" ));
			throw SC_INVALID_DATA;

		}

		// ready all data
		for( UnsignedShort i = 0; i < teamBuildQueueCount; ++i )
		{

			// allocate new team in queue instance
			teamInQueue = newInstance(TeamInQueue);

			// attach to end of list
			prependTo_TeamBuildQueue( teamInQueue );

			// xfer data
			xfer->xferSnapshot( teamInQueue );

		}

		// the list was loaded in reverse order, reverse the list so it's in the same order as before
		reverse_TeamBuildQueue();

	}

	// team ready queue count
	UnsignedShort teamReadyQueueCount = 0;
	for( DLINK_ITERATOR< TeamInQueue > teamReadyQueueIt = iterate_TeamReadyQueue();
			 teamReadyQueueIt.done() == FALSE;
			 teamReadyQueueIt.advance() )
		teamReadyQueueCount++;
	xfer->xferUnsignedShort( &teamReadyQueueCount );

	// team Ready queue data
	TeamInQueue *teamReadyQueue;
	if( xfer->getXferMode() == XFER_SAVE )
	{

		for( DLINK_ITERATOR< TeamInQueue > teamReadyQueueIt = iterate_TeamReadyQueue();
				 teamReadyQueueIt.done() == FALSE;
				 teamReadyQueueIt.advance() )
		{

			// get element
			teamReadyQueue = teamReadyQueueIt.cur();

			// xfer data
			xfer->xferSnapshot( teamReadyQueue );

		}

	}
	else
	{

		// sanity, the list must be empty
		if( getFirstItemIn_TeamReadyQueue() != nullptr )
		{

			DEBUG_CRASH(( "AIPlayer::xfer - TeamReadyQueue head is not null, you should delete it or something before loading a new list" ));
			throw SC_INVALID_DATA;

		}

		// read all data
		for( UnsignedShort i = 0; i < teamReadyQueueCount; ++i )
		{

			// allocate new team in queue instance
			teamInQueue = newInstance(TeamInQueue);

			// attach to end of list
			prependTo_TeamReadyQueue( teamInQueue );

			// xfer data
			xfer->xferSnapshot( teamInQueue );

		}

		// reverse the list since it was loaded in reverse order due to the prepend
		reverse_TeamReadyQueue();

	}

	// xfer player index ... this is really just for sanity
	PlayerIndex playerIndex = m_player->getPlayerIndex();
	xfer->xferUser( &playerIndex, sizeof( PlayerIndex ) );
	if( playerIndex != m_player->getPlayerIndex() )
	{

		DEBUG_CRASH(( "AIPlayer::xfer - player index mismatch" ));
		throw SC_INVALID_DATA;

	}

	// xfer the rest of the ai player data (it's pretty straight forward)
	xfer->xferBool( &m_readyToBuildTeam );
	xfer->xferBool( &m_readyToBuildStructure );
	xfer->xferInt( &m_teamTimer );
	xfer->xferInt( &m_structureTimer );

	xfer->xferInt( &m_buildDelay );
	xfer->xferInt( &m_teamDelay );

	xfer->xferInt(&m_teamSeconds);
 	xfer->xferObjectID(&m_curWarehouseID);

	xfer->xferInt( &m_frameLastBuildingBuilt );

	xfer->xferUser( &m_difficulty, sizeof( GameDifficulty ) );
	xfer->xferInt( &m_skillsetSelector );

	xfer->xferCoord3D( &m_baseCenter );
	xfer->xferBool( &m_baseCenterSet );
	xfer->xferReal( &m_baseRadius );

	xfer->xferUser( m_structuresToRepair, sizeof( ObjectID ) * MAX_STRUCTURES_TO_REPAIR );
	xfer->xferObjectID( &m_repairDozer );
	xfer->xferInt( &m_structuresInQueue );
	xfer->xferBool( &m_dozerQueuedForRepair );
	xfer->xferBool( &m_dozerIsRepairing );
	xfer->xferInt( &m_bridgeTimer );

	if( version >= 2 )
	{
		xfer->xferBool( &m_isMaverickAI );
		xfer->xferInt( &m_scoutTimer );
		xfer->xferUnsignedInt( &m_startIntelFrame );
		xfer->xferInt( &m_expansionTimer );
		xfer->xferObjectID( &m_capturerID );
		xfer->xferObjectID( &m_hijackerID );
		xfer->xferInt( &m_tacticsTimer );
		xfer->xferInt( &m_retreatTimer );
		xfer->xferInt( &m_captureTimer );
		xfer->xferInt( &m_hijackTimer );
		for( Int s = 0; s < MAX_AI_SCOUTS; ++s )
		{
			xfer->xferObjectID( &m_scoutID[s] );
			xfer->xferInt( &m_scoutTargetFor[s] );
		}
		for( Int p = 0; p < MAX_PLAYER_COUNT; ++p )
		{
			xfer->xferUnsignedInt( &m_scoutSeenFrame[p] );
			xfer->xferBool( &m_startChecked[p] );
			xfer->xferBool( &m_startOccupied[p] );
			xfer->xferInt( &m_playerStartNdx[p] );
		}
		m_influence.xfer( xfer );
	}
	if( version >= 3 )
	{
		xfer->xferCoord3D( &m_maverickLastEnemyPos );
		xfer->xferUnsignedInt( &m_maverickLastEnemyFrame );
		xfer->xferUnsignedInt( &m_maverickLastRushFrame );
	}
	if (version >= 4)
		xfer->xferBool(&m_isRushAI);
	if (version >= 5)
	{
		xfer->xferObjectID(&m_sneakExit);
		xfer->xferUnsignedInt(&m_sneakOrders);
		xfer->xferUnsignedInt(&m_sneakLoadStart);
		xfer->xferBool(&m_sneakWorkerDug);
		xfer->xferCoord3D(&m_sneakFront);
		xfer->xferUnsignedInt(&m_sneakWave);
		for (ObjectID &capturer : m_oilCapturers)
			xfer->xferObjectID(&capturer);
		xfer->xferUnsignedInt(&m_oilRecruited);
		xfer->xferUnsignedInt(&m_tunnelUseSeen);

		Int role = m_wingRole;
		xfer->xferInt(&role);
		m_wingRole = static_cast<WingRole>(role);
		xfer->xferObjectID(&m_wingBomber);
		xfer->xferObjectID(&m_wingScanTarget);
		xfer->xferCoord3D(&m_wingScanPos);
		xfer->xferUnsignedInt(&m_wingScanUntil);
		xfer->xferUnsignedInt(&m_wingReserveUntil);
		xfer->xferObjectID(&m_openRunway);
		xfer->xferUnsignedInt(&m_runwaySeen);
		xfer->xferUnsignedInt(&m_lastRaid);
		xfer->xferObjectID(&m_wingPartner);
		xfer->xferObjectID(&m_wingTarget);
		xfer->xferUnsignedInt(&m_wingLaunch);
		xfer->xferCoord3D(&m_wingPocket);
		xfer->xferCoord3D(&m_wingOil);
		xfer->xferUnsignedInt(&m_wingNext);
		xfer->xferObjectID(&m_wingTunnel);
		xfer->xferUnsignedInt(&m_wingImpact);
		xfer->xferInt(&m_volleySize);
		xfer->xferUnsignedInt(&m_volleyEnd);
		for (RaptorPair &pair : m_volley)
		{
			xfer->xferObjectID(&pair.jet[0]);
			xfer->xferObjectID(&pair.jet[1]);
			xfer->xferObjectID(&pair.target);
			xfer->xferUnsignedInt(&pair.launch);
		}
		xfer->xferObjectID(&m_routeTarget);
		xfer->xferObjectID(&m_routeJet[0]);
		xfer->xferObjectID(&m_routeJet[1]);
		xfer->xferCoord3D(&m_routeTurn);
		xfer->xferUnsignedInt(&m_routeDeadline);
		for (ObjectID &guard : m_wingGuard)
			xfer->xferObjectID(&guard);
		xfer->xferUnsignedInt(&m_nextBunkerOrder);
	}

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void AIPlayer::loadPostProcess()
{

}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
TeamInQueue::~TeamInQueue()
{
	WorkOrder *order, *next;

	for( order = m_workOrders; order; order = next )
	{
		next = order->m_next;
		deleteInstance(order);
	}
	// If we have a team, activate it.  If it is empty, Team.cpp will remove empty active teams.
	if (m_team) m_team->setActive();
	m_workOrders = nullptr;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Bool TeamInQueue::isAllBuilt()
{
	WorkOrder *order;

	Bool stillBuilding = false;
	for( order = m_workOrders; order; order = order->m_next )
	{
		if (order->m_numRequired>order->m_numCompleted)
		{
			stillBuilding = true;
		}
	}
	return !stillBuilding;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Bool TeamInQueue::isBuildTimeExpired()
{
	const Int idleFrames = m_team->getPrototype()->getTemplateInfo()->m_initialIdleFrames;
	const UnsignedInt elapsed = TheGameLogic->getFrame() - m_frameStarted;
	return teamRecruitmentExpired(elapsed, idleFrames);
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Bool TeamInQueue::isMinimumBuilt()
{
	WorkOrder *order;

	for( order = m_workOrders; order; order = order->m_next )
	{
		Int count = order->m_numCompleted;
		if (order->m_factoryID != INVALID_ID) {
			count++; // we have one building.
		}
		if (order->m_numRequired>count)
		{
			if (order->m_required) {
				return false; // required units not built.
			}
		}
	}
	return true;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Bool TeamInQueue::includesADozer()
{
	WorkOrder *order;

	for( order = m_workOrders; order; order = order->m_next )
	{
		// GLA dozers (workers) are also resource gatherers, so make sure it isn't a gatherer. jba.
		if (order->m_thing->isKindOf(KINDOF_DOZER) && !order->m_isResourceGatherer) {
			return true;
		}
	}
	return false;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Bool TeamInQueue::areBuildsComplete()
{
	WorkOrder *order;

	for( order = m_workOrders; order; order = order->m_next )
	{
		if (order->m_factoryID != INVALID_ID) {
			return false; // we have one building.
		}
	}
	return true;
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void TeamInQueue::disband()
{
	Team *newTeam = m_team->getPrototype()->getControllingPlayer()->getDefaultTeam();
	AsciiString teamName = m_team->getPrototype()->getName();
	teamName.concat(" - team disbanded, build time expired.");
	TheScriptEngine->AppendDebugMessage(teamName, false);
	if (m_team != newTeam) {
		m_team->transferUnitsTo(newTeam);
		if (!m_team->getPrototype()->getIsSingleton()) {
			deleteInstance(m_team);
		}
		m_team = nullptr;
	}
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void TeamInQueue::crc( Xfer *xfer )
{

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void TeamInQueue::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// xfer work order count
	UnsignedShort workOrderCount = 0;
	WorkOrder *workOrder;
	for( workOrder = m_workOrders; workOrder; workOrder = workOrder->m_next )
		workOrderCount++;
	xfer->xferUnsignedShort( &workOrderCount );

	// xfer work orders
	if( xfer->getXferMode() == XFER_SAVE )
	{

		// xfer each work order
		for( workOrder = m_workOrders; workOrder; workOrder = workOrder->m_next )
		{

			// xfer work order data
			xfer->xferSnapshot( workOrder );

		}

	}
	else
	{

		// sanity
		if( m_workOrders != nullptr )
		{

			DEBUG_CRASH(( "TeamInQueue::xfer - m_workOrders should be null but isn't.  Perhaps you should blow it away before loading" ));
			throw SC_INVALID_DATA;

		}

		// load all work orders
		for( UnsignedShort i = 0; i < workOrderCount; ++i )
		{

			// allocate new work order
			workOrder = newInstance(WorkOrder);

			// attach to list at the end
			workOrder->m_next = nullptr;
			if( m_workOrders == nullptr )
				m_workOrders = workOrder;
			else
			{
				WorkOrder *last = m_workOrders;

				while( last->m_next != nullptr )
					last = last->m_next;

				last->m_next = workOrder;

			}

			// load work order data
			xfer->xferSnapshot( workOrder );

		}

	}

	// xfer the rest of the team in queue data
	xfer->xferBool( &m_priorityBuild );
	TeamID teamID = m_team ? m_team->getID() : TEAM_ID_INVALID;
	xfer->xferUser( &teamID, sizeof( TeamID ) );
	if( xfer->getXferMode() == XFER_LOAD )
		m_team = TheTeamFactory->findTeamByID( teamID );
	xfer->xferInt( &m_frameStarted );
	xfer->xferBool( &m_sentToStartLocation );
	xfer->xferBool( &m_stopQueueing );
	xfer->xferBool( &m_reinforcement );
	xfer->xferObjectID( &m_reinforcementID );

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void TeamInQueue::loadPostProcess()
{

}

///////////////////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
WorkOrder::~WorkOrder()
{

}

// ------------------------------------------------------------------------------------------------
/** Verify factoryID still refers to an active object */
// ------------------------------------------------------------------------------------------------
void WorkOrder::validateFactory( Player *thisPlayer )
{

	if (m_factoryID == INVALID_ID)
		return;
	Object *factory = TheGameLogic->findObjectByID( m_factoryID );
	if ( factory == nullptr) {
		m_factoryID = INVALID_ID;
		return;
	}
	if (factory->getControllingPlayer()!=thisPlayer) {
		m_factoryID = INVALID_ID;
	}

}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void WorkOrder::crc( Xfer *xfer )
{

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void WorkOrder::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 2;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// thing template
	AsciiString thingTemplateName = m_thing ? m_thing->getName() : AsciiString::TheEmptyString;
	xfer->xferAsciiString( &thingTemplateName );
	if( xfer->getXferMode() == XFER_LOAD )
		m_thing = TheThingFactory->findTemplate( thingTemplateName );

	// factory id
	xfer->xferObjectID( &m_factoryID );

	// num completed
	xfer->xferInt( &m_numCompleted );

	// num required
	xfer->xferInt( &m_numRequired );

	// is required
	xfer->xferBool( &m_required );

	// is resource gatherer
	xfer->xferBool( &m_isResourceGatherer );

	if( version >= 2 )
		xfer->xferBool( &m_isScout );

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void WorkOrder::loadPostProcess()
{

}


//----------------------------------------------------------------------------------------------------------
/**
 * Get the bounds for a player's structure.
 */
void AIPlayer::getPlayerStructureBounds(Region2D *bounds, Int playerNdx, Bool conservative)
{
#if RTS_GENERALS && RETAIL_COMPATIBLE_CRC
	// TheSuperHackers @info In the Generals code, lo.y used to be uninitialized for both Region2D variables in this function.
#endif
	bounds->zero();

	Player* pPlayer = ThePlayerList->getNthPlayer(playerNdx);
	if (pPlayer == nullptr)
		return;

	Bool firstObject = true;
	Bool firstStructure = true;
	Region2D objBounds;
	objBounds.zero();

	const Player::PlayerTeamList& list = *pPlayer->getPlayerTeams();
	for (Player::PlayerTeamList::const_iterator it = list.begin(); it != list.end(); ++it)
	{
		for (DLINK_ITERATOR<Team> iter = (*it)->iterate_TeamInstanceList(); !iter.done(); iter.advance())
		{
			Team *team = iter.cur();
			if (!team)
				continue;
			for (DLINK_ITERATOR<Object> iter = team->iterate_TeamMemberList(); !iter.done(); iter.advance())
			{
				Object *pObj = iter.cur();
				if (!pObj)
					continue;
				if( pObj->isKindOf(KINDOF_STRUCTURE) )
				{
					if( conservative && pObj->isKindOf( KINDOF_CONSERVATIVE_BUILDING ) )
					{
						//Kris - Aug 14, 2003
						//Conservative buildings (captured tech buildings, sneak attack buildings are rejected).
						//This was added so base boundaries aren't potentially most of the map. Because sneak
						//attack uses an inverse cost calculation by avoiding defended areas, we need to keep
						//things close to the enemy base.
						continue;
					}

					Coord3D pos = *pObj->getPosition();
					if (firstObject) {
						objBounds.lo.x = objBounds.hi.x = pos.x;
						objBounds.lo.y = objBounds.hi.y = pos.y;
						firstObject = false;
					}
					else
					{
						objBounds.uniteWith(pos.asCoord2D());
					}
					if (firstStructure)
					{
						bounds->lo.x = bounds->hi.x = pos.x;
						bounds->lo.y = bounds->hi.y = pos.y;
						firstStructure = false;
					}
					else
					{
						bounds->uniteWith(pos.asCoord2D());
					}
				}
			}
		}
	}
	if (!firstStructure) {
		// Player had no structures, so use unit bounds.
		*bounds = objBounds;
	}
}

//----------------------------------------------------------------------------------------------------------
// GeneralsX @feature fbraz3 27/11/2026 Fair scouting and adaptive economy for Maverick Army AI (Phase 2)
static Bool maverickStartPositionLoc( Int startNdx, Coord3D *pos )
{
	if( startNdx < 0 || startNdx >= MAX_PLAYER_COUNT || TheTerrainLogic == nullptr )
		return FALSE;

	AsciiString name;
	name.format( "Player_%d_Start", startNdx + 1 );
	Waypoint *way = TheTerrainLogic->getWaypointByName( name );
	if( way == nullptr )
		return FALSE;

	*pos = *way->getLocation();
	return TRUE;
}

Bool AIPlayer::isOnBaseLevel( const Coord3D *pos ) const
{
	Coord3D start;
	if( !maverickStartPositionLoc( m_player->getMpStartIndex(), &start ) )
		start = m_baseCenter;
	const Real MAX_HEIGHT_DIFFERENCE = 25.0f;
	return WWMath::Fabs( TheTerrainLogic->getGroundHeight( pos->x, pos->y ) - TheTerrainLogic->getGroundHeight( start.x, start.y ) ) <= MAX_HEIGHT_DIFFERENCE;
}

// The map marks the base of each start position with two areas.
static Bool isInBaseArea( Int startNdx, const Coord3D *pos )
{
	AsciiString name;
	name.format( "%s%d", INNER_PERIMETER, startNdx + 1 );
	const PolygonTrigger *inner = TheTerrainLogic->getTriggerAreaByName( name );
	name.format( "%s%d", OUTER_PERIMETER, startNdx + 1 );
	const PolygonTrigger *outer = TheTerrainLogic->getTriggerAreaByName( name );
	if( inner == nullptr && outer == nullptr )
		return TRUE; // This map does not tell, so the caller can only compare distances.

	ICoord3D point;
	point.x = REAL_TO_INT( pos->x );
	point.y = REAL_TO_INT( pos->y );
	point.z = 0;
	return (inner && inner->pointInTrigger( point )) || (outer && outer->pointInTrigger( point ));
}

Bool AIPlayer::isInOwnBase( const Coord3D *pos ) const
{
	return isOnBaseLevel( pos ) && isInBaseArea( m_player->getMpStartIndex(), pos ) &&
		sqr( pos->x - m_baseCenter.x ) + sqr( pos->y - m_baseCenter.y ) <= sqr( m_baseRadius * 1.5f );
}

Bool AIPlayer::hasPlannedSupplyCenter() const
{
	for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
	{
		const ThingTemplate *tTemplate = TheThingFactory->findTemplate( info->getTemplateName() );
		if( tTemplate && tTemplate->isKindOf( KINDOF_FS_SUPPLY_CENTER ) && info->isPriorityBuild() && info->isBuildable() && info->getObjectID() == INVALID_ID )
			return TRUE;
	}
	return FALSE;
}

static void findWorkerOrWorkerFactory( Object *obj, void *userData )
{
	Bool *isFound = (Bool *)userData;
	if( *isFound || obj->isEffectivelyDead() )
		return;

	// The hole of a destroyed GLA building produces a worker to rebuild it.
	*isFound = obj->isKindOf( KINDOF_DOZER ) || obj->isKindOf( KINDOF_REBUILD_HOLE );
	const CommandSet *commandSet = TheControlBar->findCommandSet( obj->getCommandSetString() );
	for( Int i = 0; commandSet && i < MAX_COMMANDS_PER_SET && !*isFound; ++i )
	{
		const CommandButton *button = commandSet->getCommandButton( i );
		*isFound = button && button->getCommandType() == GUI_COMMAND_UNIT_BUILD &&
			button->getThingTemplate() && button->getThingTemplate()->isKindOf( KINDOF_DOZER );
	}
}

static Bool canRebuildBase( const Player *player )
{
	Bool isFound = FALSE;
	player->iterateObjects( findWorkerOrWorkerFactory, &isFound );
	return isFound;
}

// GeneralsX @bugfix Bluejanis 15/12/2026 The AI took the supplies of its own team.
Bool AIPlayer::isSupplySourceOfAlly( const Object *supplySource ) const
{
	if( TheGameLogic->isInSinglePlayerGame() || !m_baseCenterSet )
		return FALSE;

	const Coord3D *pos = supplySource->getPosition();
	const Real radius = SUPPLY_CENTER_CLOSE_DIST + supplySource->getGeometryInfo().getBoundingCircleRadius();
	PartitionFilterAcceptByKindOf filterCashGenerator( MAKE_KINDOF_MASK(KINDOF_CASH_GENERATOR), KINDOFMASK_NONE );
	PartitionFilterOnMap filterMapStatus;

	PartitionFilterPlayer filterOwn( m_player, true );
	PartitionFilter *ownFilters[] = { &filterCashGenerator, &filterOwn, &filterMapStatus, nullptr };
	if( ThePartitionManager->getClosestObject( pos, radius, FROM_BOUNDINGSPHERE_2D, ownFilters ) )
		return FALSE;

	PartitionFilterPlayerAffiliation filterAllies( m_player, ALLOW_ALLIES, true );
	PartitionFilter *allyFilters[] = { &filterCashGenerator, &filterAllies, &filterMapStatus, nullptr };
	if( ThePartitionManager->getClosestObject( pos, radius, FROM_BOUNDINGSPHERE_2D, allyFilters ) )
		return TRUE;

	const Real ownDistSqr = sqr( pos->x - m_baseCenter.x ) + sqr( pos->y - m_baseCenter.y );
	for( Int i = 0; i < ThePlayerList->getPlayerCount(); ++i )
	{
		Player *player = ThePlayerList->getNthPlayer( i );
		if( player == m_player || !player->isPlayerActive() || m_player->getRelationship( player->getDefaultTeam() ) != ALLIES )
			continue;

		if (TheGameLogic->usesTeamStrategy() && player->getPlayerType() == PLAYER_COMPUTER)
		{
			for (BuildListInfo *info = player->getBuildList(); info; info = info->getNext())
			{
				if (!info->isPriorityBuild() || !info->isBuildable() || info->getObjectID() != INVALID_ID)
					continue;
				const ThingTemplate *planned = TheThingFactory->findTemplate(info->getTemplateName());
				const Coord3D &site = *info->getLocation();
				if (planned && planned->isKindOf(KINDOF_FS_SUPPLY_CENTER) &&
					sqr(site.x - pos->x) + sqr(site.y - pos->y) < sqr(radius))
					return TRUE;
			}
		}

		Coord3D start;
		// The base areas of neighbors can overlap, then the closer base counts.
		if( maverickStartPositionLoc( player->getMpStartIndex(), &start ) &&
				sqr( pos->x - start.x ) + sqr( pos->y - start.y ) < ownDistSqr &&
				isInBaseArea( player->getMpStartIndex(), pos ) && canRebuildBase( player ) )
			return TRUE;
	}
	return FALSE;
}

static Bool maverickKnowsAbout( const Object *obj, Int observerNdx );

// GeneralsX @bugfix Bluejanis 16/12/2026 The AI wasted money on supply centers next to enemy bases, when no known weapon reached them.
Bool AIPlayer::isCloserToEnemy( const Coord3D *pos ) const
{
	if( TheGameLogic->isInSinglePlayerGame() || !m_baseCenterSet )
		return FALSE;

	Real teamDistSqr = sqr( pos->x - m_baseCenter.x ) + sqr( pos->y - m_baseCenter.y );
	Real enemyDistSqr = FLT_MAX;
	for( const Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		// Captured tech buildings and mines do not make a place safe.
		if( !obj->isKindOf( KINDOF_STRUCTURE ) || obj->isKindOf( KINDOF_TECH_BUILDING ) || obj->isKindOf( KINDOF_MINE ) || obj->isEffectivelyDead() )
			continue;

		const Relationship relation = m_player->getRelationship( obj->getTeam() );
		const Real distSqr = sqr( pos->x - obj->getPosition()->x ) + sqr( pos->y - obj->getPosition()->y );
		if( obj->getControllingPlayer() == m_player || relation == ALLIES )
			teamDistSqr = min( teamDistSqr, distSqr );
		else if( relation == ENEMIES && (!isMaverickAI() || maverickKnowsAbout( obj, m_player->getPlayerIndex() )) )
			enemyDistSqr = min( enemyDistSqr, distSqr );
	}

	// Everyone knows where the bases are, even when nobody has seen them yet.
	for( Int i = 0; i < ThePlayerList->getPlayerCount(); ++i )
	{
		Player *player = ThePlayerList->getNthPlayer( i );
		Coord3D start;
		if( player->isPlayerActive() && m_player->getRelationship( player->getDefaultTeam() ) == ENEMIES &&
				maverickStartPositionLoc( player->getMpStartIndex(), &start ) && canRebuildBase( player ) )
			enemyDistSqr = min( enemyDistSqr, sqr( pos->x - start.x ) + sqr( pos->y - start.y ) );
	}

	// The same 60/40 ratio as in findSupplyCenter: supplies in the middle stay available.
	return teamDistSqr * 0.4f > enemyDistSqr * 0.6f;
}

static Bool hasSuppliesNearby( const Object *supplyCenter )
{
	static const NameKeyType key_warehouseUpdate = NAMEKEY( "SupplyWarehouseDockUpdate" );
	const Coord3D *pos = supplyCenter->getPosition();
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( !obj->isKindOf( KINDOF_STRUCTURE ) || !obj->isKindOf( KINDOF_SUPPLY_SOURCE ) )
			continue;
		const SupplyWarehouseDockUpdate *warehouse = (const SupplyWarehouseDockUpdate *)obj->findUpdateModule( key_warehouseUpdate );
		const Real radius = SUPPLY_CENTER_CLOSE_DIST + obj->getGeometryInfo().getBoundingCircleRadius();
		if( warehouse && warehouse->getBoxesStored() > 0 &&
				sqr( pos->x - obj->getPosition()->x ) + sqr( pos->y - obj->getPosition()->y ) <= sqr( radius + supplyCenter->getGeometryInfo().getBoundingCircleRadius() ) )
			return TRUE;
	}
	return FALSE;
}

static void findCenterWithSupplies( Object *obj, void *userData )
{
	static const NameKeyType key_centerUpdate = NAMEKEY( "SupplyCenterDockUpdate" );
	Bool *isFound = (Bool *)userData;
	if( !*isFound && !obj->isEffectivelyDead() && obj->isKindOf( KINDOF_CASH_GENERATOR ) && obj->findUpdateModule( key_centerUpdate ) )
		*isFound = hasSuppliesNearby( obj );
}

// GeneralsX @bugfix Bluejanis 16/12/2026 A poor AI spent everything on units and never had enough for the next supply center.
Bool AIPlayer::isOutOfSupplies() const
{
	Bool isFound = FALSE;
	m_player->iterateObjects( findCenterWithSupplies, &isFound );
	return !isFound;
}

Bool AIPlayer::isSavingForSupplyCenter()
{
	if( !isMaverickAI() || TheGameLogic->isInSinglePlayerGame() )
		return FALSE;

	for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
	{
		if( info->getObjectID() != INVALID_ID || !info->isPriorityBuild() || !info->isBuildable() )
			continue;
		const ThingTemplate *tmpl = TheThingFactory->findTemplate( info->getTemplateName() );
		if( tmpl && tmpl->isKindOf( KINDOF_CASH_GENERATOR ) && isLocationSafe( info->getLocation(), tmpl ) && !isCloserToEnemy( info->getLocation() ) )
			return m_player->getMoney()->countMoney() < (UnsignedInt)tmpl->calcCostToBuild( m_player ) && isOutOfSupplies();
	}
	return FALSE;
}

void AIPlayer::queueNextSupplyCenter()
{
	AsciiString supplyCenterName;
	for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
	{
		if( !info->isSupplyBuilding() || info->getTemplateName().isEmpty() )
			continue;
		const ThingTemplate *tmpl = TheThingFactory->findTemplate( info->getTemplateName() );
		if( tmpl && tmpl->isKindOf( KINDOF_STRUCTURE ) && tmpl->isKindOf( KINDOF_CASH_GENERATOR ) )
		{
			supplyCenterName = info->getTemplateName();
			break;
		}
	}
	if( supplyCenterName.isEmpty() )
		return;

	if( findSupplyCenter( 1000 ) != nullptr )
	{
		buildBySupplies( 1000, supplyCenterName );
	}
}

Object *AIPlayer::findMaverickUnitFactory( const ThingTemplate *thing )
{
	if( thing == nullptr )
		return nullptr;

	Object *busyFactory = nullptr;
	for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
	{
		Object *factory = TheGameLogic->findObjectByID( info->getObjectID() );
		if( factory == nullptr )
			continue;
		if( factory->getControllingPlayer() != m_player )
		{
			info->setObjectID( INVALID_ID );
			continue;
		}
		if( factory->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) || factory->testStatus( OBJECT_STATUS_SOLD ) )
			continue;
		ProductionUpdateInterface *pu = factory->getProductionUpdateInterface();
		if( !pu || TheBuildAssistant->isPossibleToMakeUnit( factory, thing ) == FALSE )
			continue;
		if( pu->canQueueCreateUnit( thing ) != CANMAKE_OK )
			continue;

		// Avoid queuing behind an active order for the same factory and template so
		// completion matching by (factory, template) cannot steal a scripted team's unit.
		Bool hasConcurrentOrder = FALSE;
		for( DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue(); !iter.done(); iter.advance() )
		{
			TeamInQueue *team = iter.cur();
			if( team == nullptr )
				continue;
			for( WorkOrder *order = team->m_workOrders; order; order = order->m_next )
			{
				if( order->m_factoryID == factory->getID() &&
					order->m_numCompleted < order->m_numRequired &&
					order->m_thing && thing->isEquivalentTo( order->m_thing ) )
				{
					hasConcurrentOrder = TRUE;
					break;
				}
			}
			if( hasConcurrentOrder )
				break;
		}
		if( hasConcurrentOrder )
			continue;

		if( pu->getProductionCount() == 0 )
			return factory;
		if( busyFactory == nullptr )
			busyFactory = factory;
	}
	return busyFactory;
}

Bool AIPlayer::queueMaverickDefaultTeamUnit( const ThingTemplate *tmpl, Bool isScout )
{
	if (enoughWingAA(tmpl))
		return queueRushUnit(m_player->getSide().startsWith("GLA") ? "TankScorpion" : "TankBattleMaster");
	if (preferGattling(tmpl))
		return queueRushUnit("TankGattling");
	if (hasRadarVanOrOrder(tmpl))
		return queueRushUnit("VehicleQuadCannon");
	Object *factory = findMaverickUnitFactory( tmpl );
	if( factory == nullptr )
		return FALSE;

	ProductionUpdateInterface *pu = factory->getProductionUpdateInterface();
	if( pu == nullptr || !pu->queueCreateUnit( tmpl, pu->requestUniqueUnitID() ) )
		return FALSE;

	WorkOrder *order = newInstance(WorkOrder);
	order->m_thing = tmpl;
	order->m_factoryID = factory->getID();
	order->m_numRequired = 1;
	order->m_required = true;
	order->m_isResourceGatherer = FALSE;
	order->m_isScout = isScout;
	order->m_next = nullptr;

	TeamInQueue *team = newInstance(TeamInQueue);
	prependTo_TeamBuildQueue( team );
	team->m_priorityBuild = true;
	team->m_workOrders = order;
	team->m_frameStarted = TheGameLogic->getFrame();
	team->m_team = m_player->getDefaultTeam();
	m_teamDelay = 0;
	return TRUE;
}

const ThingTemplate *AIPlayer::cheapestScoutTemplate()
{
	const ThingTemplate *best = nullptr;
	Int bestCost = 0;

	for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
	{
		if( !t->isKindOf( KINDOF_INFANTRY ) && !t->isKindOf( KINDOF_VEHICLE ) )
			continue;
		if( t->isKindOf( KINDOF_DOZER ) || t->isKindOf( KINDOF_HARVESTER ) || isRadarVan(t) )
			continue;
		if( t->isKindOf( KINDOF_AIRCRAFT ) || t->isKindOf( KINDOF_IMMOBILE ) )
			continue;
		if( !m_player->canBuild( t ) )
			continue;

		const Int cost = t->calcCostToBuild( m_player );
		if( cost <= 0 || (best != nullptr && cost >= bestCost) )
			continue;
		if( findMaverickUnitFactory( t ) == nullptr )
			continue;
		best = t;
		bestCost = cost;
	}
	return best;
}

Bool AIPlayer::scoutInQueue()
{
	DLINK_ITERATOR<TeamInQueue> iter = iterate_TeamBuildQueue();
	while( !iter.done() )
	{
		TeamInQueue *team = iter.cur();
		iter.advance();
		if( team == nullptr )
			continue;
		Bool hasScoutOrder = FALSE;
		Bool stillQueued = FALSE;
		for( WorkOrder *order = team->m_workOrders; order; order = order->m_next )
		{
			if( !order->m_isScout )
				continue;
			hasScoutOrder = TRUE;
			Object *factory = TheGameLogic->findObjectByID( order->m_factoryID );
			ProductionUpdateInterface *pu = (factory && !factory->isEffectivelyDead() && factory->getControllingPlayer() == m_player)
				? factory->getProductionUpdateInterface() : nullptr;
			if( pu && order->m_thing && pu->countUnitTypeInQueue( order->m_thing ) > 0 )
			{
				stillQueued = TRUE;
				break;
			}
		}
		if( hasScoutOrder )
		{
			if( stillQueued )
				return true;
			removeFrom_TeamBuildQueue( team );
			deleteInstance( team );
		}
	}
	return false;
}

Object *AIPlayer::findScout()
{
	Team *team = m_player->getDefaultTeam();
	if( team == nullptr )
		return nullptr;

	for( DLINK_ITERATOR<Object> iter = team->iterate_TeamMemberList(); !iter.done(); iter.advance() )
	{
		Object *obj = iter.cur();
		if( obj == nullptr || obj->isEffectivelyDead() )
			continue;
		if( !obj->isKindOf( KINDOF_INFANTRY ) && !obj->isKindOf( KINDOF_VEHICLE ) )
			continue;
		if( obj->isKindOf( KINDOF_PROJECTILE ) || obj->isKindOf( KINDOF_IMMOBILE ) )
			continue;
		if( obj->isKindOf( KINDOF_DOZER ) || obj->isKindOf( KINDOF_HARVESTER ) || obj->isKindOf( KINDOF_AIRCRAFT ) )
			continue;
		if (TheGameLogic->usesWingCoordination() && obj->getID() == m_capturerID)
			continue;
		if( obj->getAI() == nullptr || isRadarVan(obj->getTemplate()) )
			continue;

		Bool alreadyScouting = FALSE;
		for( Int slot = 0; slot < MAX_AI_SCOUTS; ++slot )
			if( m_scoutID[ slot ] == obj->getID() )
				alreadyScouting = TRUE;
		if( alreadyScouting )
			continue;

		return obj;
	}
	return nullptr;
}

void AIPlayer::queueScout()
{
	if( scoutInQueue() )
		return;

	Bool canBuildUnits = m_player->getCanBuildUnits();
	m_player->setCanBuildUnits( true );
	const ThingTemplate *tTemplate = cheapestScoutTemplate();
	if( tTemplate != nullptr && m_player->getMoney()->countMoney() >= 2 * (UnsignedInt)tTemplate->calcCostToBuild( m_player ) )
	{
		queueMaverickDefaultTeamUnit( tTemplate );
	}

	m_player->setCanBuildUnits( canBuildUnits );
}

void AIPlayer::countStartIntel( Int *enemies, Int *occupied, Int *unchecked ) const
{
	*enemies = *occupied = *unchecked = 0;
	if( ThePlayerList == nullptr )
		return;

	const Int playerCount = ThePlayerList->getPlayerCount();
	for( Int i = 0; i < playerCount && i < MAX_PLAYER_COUNT; ++i )
	{
		Player *p = ThePlayerList->getNthPlayer( i );
		if( p == nullptr || p == m_player || !p->isPlayerActive() )
			continue;
		if( m_player->getRelationship( p->getDefaultTeam() ) == ENEMIES )
			++(*enemies);
	}

	for( Int startNdx = 0; startNdx < MAX_PLAYER_COUNT; ++startNdx )
	{
		Coord3D there;
		if( !maverickStartPositionLoc( startNdx, &there ) )
			continue;
		if( m_startOccupied[ startNdx ] )
			++(*occupied);
		else if( !m_startChecked[ startNdx ] )
			++(*unchecked);
	}
}

void AIPlayer::updateStartIntel()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	if( m_startIntelFrame != 0 && now < m_startIntelFrame + LOGICFRAMES_PER_SECOND )
		return;
	m_startIntelFrame = now;

	if( ThePlayerList == nullptr )
		return;

	const Int playerCount = ThePlayerList->getPlayerCount();

	for( Int i = 0; i < playerCount && i < MAX_PLAYER_COUNT; ++i )
	{
		Player *p = ThePlayerList->getNthPlayer( i );
		if( p == nullptr || m_playerStartNdx[ i ] >= 0 )
			continue;
		if( p != m_player && m_player->getRelationship( p->getDefaultTeam() ) != ALLIES )
			continue;

		const Int startNdx = p->getMpStartIndex();
		if( startNdx >= 0 && startNdx < MAX_PLAYER_COUNT )
		{
			m_playerStartNdx[ i ] = startNdx;
			m_startChecked[ startNdx ] = TRUE;
		}
	}

	for( Int slot = 0; slot < MAX_AI_SCOUTS; ++slot )
	{
		Object *scout = TheGameLogic->findObjectByID( m_scoutID[ slot ] );
		if( scout == nullptr || scout->isEffectivelyDead() || scout->getControllingPlayer() != m_player )
			continue;

		const Coord3D *at = scout->getPosition();
		Real see = scout->getVisionRange();
		if( see < 1.0f )
			see = 1.0f;

		for( Int startNdx = 0; startNdx < MAX_PLAYER_COUNT; ++startNdx )
		{
			Bool pinned = FALSE;
			for( Int i = 0; i < MAX_PLAYER_COUNT; ++i )
				if( m_playerStartNdx[ i ] == startNdx )
					pinned = TRUE;
			if( m_startChecked[ startNdx ] && (pinned || !m_startOccupied[ startNdx ]) )
				continue;

			Coord3D there;
			if( !maverickStartPositionLoc( startNdx, &there ) )
				continue;

			const Real dx = there.x - at->x;
			const Real dy = there.y - at->y;
			if( dx*dx + dy*dy > see*see )
				continue;

			m_startChecked[ startNdx ] = TRUE;
			m_scoutSeenFrame[ startNdx ] = now;

			for( Int i = 0; i < playerCount && i < MAX_PLAYER_COUNT; ++i )
			{
				Player *p = ThePlayerList->getNthPlayer( i );
				if( p == nullptr || p == m_player || p->getMpStartIndex() != startNdx )
					continue;
				if( m_player->getRelationship( p->getDefaultTeam() ) != ENEMIES )
					continue;

				m_startOccupied[ startNdx ] = TRUE;
				m_playerStartNdx[ i ] = startNdx;
			}
		}
	}

	Int enemies = 0, occupied = 0, unchecked = 0;
	countStartIntel( &enemies, &occupied, &unchecked );
	if( aiStartOccupiedOdds( enemies - occupied, unchecked ) < 1.0f )
		return;

	for( Int startNdx = 0; startNdx < MAX_PLAYER_COUNT; ++startNdx )
	{
		Coord3D there;
		if( m_startChecked[ startNdx ] || !maverickStartPositionLoc( startNdx, &there ) )
			continue;
		m_startChecked[ startNdx ] = TRUE;
		m_startOccupied[ startNdx ] = TRUE;
	}
}

Bool AIPlayer::nextScoutTarget( Int slot, const Coord3D *from, Coord3D *pos )
{
	if( slot < 0 || slot >= MAX_AI_SCOUTS || from == nullptr )
		return FALSE;

	const UnsignedInt now = TheGameLogic->getFrame();

	const UnsignedInt fresh = 25 * LOGICFRAMES_PER_SECOND;
	Int bestNdx = -1;
	Real bestScore = 0.0f;
	Bool bestSearching = FALSE;
	Coord3D bestPos;

	for( Int startNdx = 0; startNdx < MAX_PLAYER_COUNT; ++startNdx )
	{
		Coord3D there;
		if( !maverickStartPositionLoc( startNdx, &there ) )
			continue;

		const Bool searching = !m_startChecked[ startNdx ];
		if( !searching && !m_startOccupied[ startNdx ] )
			continue;

		Bool taken = FALSE;
		for( Int other = 0; other < MAX_AI_SCOUTS; ++other )
			if( other != slot && m_scoutID[ other ] != INVALID_ID && m_scoutTargetFor[ other ] == startNdx )
				taken = TRUE;
		if( taken )
			continue;

		const Real dx = there.x - from->x;
		const Real dy = there.y - from->y;
		const Real dist = WWMath::Sqrtf( dx*dx + dy*dy );

		const Real score = aiScoutScore( now, m_scoutSeenFrame[ startNdx ], dist, fresh );
		if( score <= 0.0f )
			continue;

		if( bestNdx < 0 || (searching && !bestSearching) ||
				(searching == bestSearching && score > bestScore) )
		{
			bestNdx = startNdx;
			bestScore = score;
			bestSearching = searching;
			bestPos = there;
		}
	}

	if( bestNdx < 0 )
		return FALSE;

	m_scoutTargetFor[ slot ] = bestNdx;
	*pos = bestPos;
	return TRUE;
}

void AIPlayer::doScouting()
{
	if( m_player == nullptr || !m_player->isPlayableSide() )
		return;

	updateStartIntel();

	if( --m_scoutTimer > 0 )
		return;
	m_scoutTimer = 2 * LOGICFRAMES_PER_SECOND;

	const UnsignedInt now = TheGameLogic->getFrame();
	const Int me = m_player->getPlayerIndex();

	// GeneralsX @feature fbraz3 01/12/2026 Remember last seen enemy position across Fog of War & trigger ready recon powers
	const Bool hasFoggedSighting = (m_maverickLastEnemyFrame > 0) &&
		(now - m_maverickLastEnemyFrame) <= (UnsignedInt)(90 * LOGICFRAMES_PER_SECOND) &&
		ThePartitionManager->getShroudStatusForPlayer( me, &m_maverickLastEnemyPos ) != CELLSHROUD_CLEAR;
	if( !hasFoggedSighting )
	{
		for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
		{
			if( obj->isEffectivelyDead() || obj->isKindOf( KINDOF_PROJECTILE ) )
				continue;
			if( m_player->getRelationship( obj->getTeam() ) == ENEMIES &&
				obj->getShroudedStatus( me ) <= OBJECTSHROUD_PARTIAL_CLEAR && maverickKnowsAbout( obj, me ) )
			{
				if( obj->isKindOf( KINDOF_STRUCTURE ) || obj->isKindOf( KINDOF_CAN_ATTACK ) )
				{
					m_maverickLastEnemyPos = *obj->getPosition();
					m_maverickLastEnemyFrame = now;
					if( obj->isKindOf( KINDOF_CAN_ATTACK ) )
						break;
				}
			}
		}
	}

	// Fire ready map-reveal powers (Spy Satellite, Spy Drone, Radar Van Scan) on fogged threats or unsearched starts
	static const SpecialPowerType kReconPowers[] = { SPECIAL_SPY_SATELLITE, SPECIAL_SPY_DRONE, SPECIAL_RADAR_VAN_SCAN };
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( obj->isEffectivelyDead() || obj->getControllingPlayer() != m_player )
			continue;
		for( Int p = 0; p < 3; ++p )
		{
			// Keep the satellite available for the Stealth Fighter's approach.
			if (kReconPowers[p] == SPECIAL_SPY_SATELLITE && reservesSatellite(now))
				continue;
			SpecialPowerModuleInterface *mod = obj->findSpecialPowerModuleInterface( kReconPowers[p] );
			if( mod == nullptr || !mod->isReady() )
				continue;

			Coord3D reconTarget;
			Bool hasReconTarget = FALSE;
			if( m_maverickLastEnemyFrame > 0 && (now - m_maverickLastEnemyFrame) <= (UnsignedInt)(90 * LOGICFRAMES_PER_SECOND) &&
				ThePartitionManager->getShroudStatusForPlayer( me, &m_maverickLastEnemyPos ) != CELLSHROUD_CLEAR )
			{
				reconTarget = m_maverickLastEnemyPos;
				hasReconTarget = TRUE;
			}
			else
			{
				UnsignedInt oldestSeen = now;
				for( Int startNdx = 0; startNdx < MAX_PLAYER_COUNT; ++startNdx )
				{
					Coord3D there;
					if( !maverickStartPositionLoc( startNdx, &there ) )
						continue;
					if( !m_startChecked[startNdx] || m_startOccupied[startNdx] )
					{
						if( ThePartitionManager->getShroudStatusForPlayer( me, &there ) != CELLSHROUD_CLEAR &&
							(!hasReconTarget || m_scoutSeenFrame[startNdx] < oldestSeen) )
						{
							oldestSeen = m_scoutSeenFrame[startNdx];
							reconTarget = there;
							hasReconTarget = TRUE;
						}
					}
				}
			}
			if( !hasReconTarget )
			{
				for( Object *sup = TheGameLogic->getFirstObject(); sup; sup = sup->getNextObject() )
				{
					if( sup->isEffectivelyDead() )
						continue;
					if( sup->isKindOf( KINDOF_SUPPLY_SOURCE ) &&
						ThePartitionManager->getShroudStatusForPlayer( me, sup->getPosition() ) != CELLSHROUD_CLEAR )
					{
						reconTarget = *sup->getPosition();
						hasReconTarget = TRUE;
						break;
					}
				}
			}
			if( hasReconTarget )
			{
				mod->doSpecialPowerAtLocation( &reconTarget, 0.0f, CMD_FROM_AI );
			}
		}
	}

	Bool ordered = FALSE;
	Bool needScout = FALSE;

	for( Int slot = 0; slot < MAX_AI_SCOUTS; ++slot )
	{
		Object *scout = TheGameLogic->findObjectByID( m_scoutID[ slot ] );
		if (TheGameLogic->usesWingCoordination() && scout && scout->getID() == m_capturerID)
			scout = nullptr;
		if( scout && (scout->isEffectivelyDead() || scout->getControllingPlayer() != m_player || isRadarVan(scout->getTemplate())) )
			scout = nullptr;

		if( scout == nullptr )
		{
			m_scoutID[ slot ] = INVALID_ID;
			scout = findScout();
			if( scout )
				m_scoutID[ slot ] = scout->getID();
		}

		if( scout == nullptr )
		{
			needScout = TRUE;
			continue;
		}

		AIUpdateInterface *ai = scout->getAI();
		if( ai == nullptr || !ai->isIdle() )
			continue;

		Coord3D goal;
		if( nextScoutTarget( slot, scout->getPosition(), &goal ) )
		{
			ai->aiMoveToPosition( &goal, CMD_FROM_AI );
			ordered = TRUE;
		}
		else
		{
			// Explore shrouded supply expansions or neutral tech buildings once start positions are checked
			Object *bestExplore = nullptr;
			Real bestDistSqr = 0.0f;
			const Coord3D *sPos = scout->getPosition();
			for( Object *sup = TheGameLogic->getFirstObject(); sup; sup = sup->getNextObject() )
			{
				if( sup->isEffectivelyDead() )
					continue;
				if( !sup->isKindOf( KINDOF_SUPPLY_SOURCE ) && !sup->isKindOf( KINDOF_TECH_BUILDING ) )
					continue;
				if( ThePartitionManager->getShroudStatusForPlayer( me, sup->getPosition() ) != CELLSHROUD_SHROUDED )
					continue;
				const Real d = sqr( sup->getPosition()->x - sPos->x ) + sqr( sup->getPosition()->y - sPos->y );
				if( bestExplore == nullptr || d < bestDistSqr )
				{
					bestExplore = sup;
					bestDistSqr = d;
				}
			}
			if( bestExplore != nullptr )
			{
				goal = *bestExplore->getPosition();
				ai->aiMoveToPosition( &goal, CMD_FROM_AI );
				ordered = TRUE;
			}
		}
	}

	if( needScout )
		queueScout();

	if( ordered )
		m_scoutTimer = 12 * LOGICFRAMES_PER_SECOND;
}

// GeneralsX @feature fbraz3 01/12/2026 Mod-safe healing and propaganda support helpers for Maverick AI
static Bool maverickHasPropagandaBehavior( const Object *obj )
{
	if( obj == nullptr )
		return FALSE;
	if( obj->isDisabled() )
	{
		DisabledMaskType allButHeld = MAKE_DISABLED_MASK( DISABLED_HELD );
		FLIP_DISABLEDMASK( allButHeld );
		if( TEST_DISABLEDMASK_ANY( obj->getDisabledFlags(), allButHeld ) )
			return FALSE;
	}
	static const NameKeyType key_PropagandaTowerBehavior = NAMEKEY( "PropagandaTowerBehavior" );
	return obj->findUpdateModule( key_PropagandaTowerBehavior ) != nullptr;
}

static Bool maverickIsMobileHealer( const Object *obj )
{
	if( obj == nullptr || obj->isKindOf( KINDOF_STRUCTURE ) || obj->isKindOf( KINDOF_CAN_ATTACK ) )
		return FALSE;
	static const NameKeyType key_AutoHealBehavior = NAMEKEY( "AutoHealBehavior" );
	const AutoHealBehavior *ahb = (const AutoHealBehavior *)obj->findUpdateModule( key_AutoHealBehavior );
	if( ahb == nullptr || !ahb->isHealActive() )
		return FALSE;
	const AutoHealBehaviorModuleData *d = ahb->getHealModuleData();
	return d != nullptr && d->m_radius > 0.0f;
}

static Bool maverickCanAutoHealUnit( const Object *healer, const Object *unit )
{
	if( healer == nullptr || unit == nullptr )
		return FALSE;
	static const NameKeyType key_AutoHealBehavior = NAMEKEY( "AutoHealBehavior" );
	const AutoHealBehavior *ahb = (const AutoHealBehavior *)healer->findUpdateModule( key_AutoHealBehavior );
	if( ahb == nullptr || !ahb->isHealActive() )
		return FALSE;
	const AutoHealBehaviorModuleData *d = ahb->getHealModuleData();
	if( d == nullptr || d->m_radius <= 0.0f )
		return FALSE;
	if( d->m_skipSelfForHealing && healer == unit )
		return FALSE;
	return unit->isAnyKindOf( d->m_kindOf ) && !unit->isAnyKindOf( d->m_forbiddenKindOf );
}

static Bool maverickTemplateHasPropagandaBehavior( const ThingTemplate *tmpl )
{
	return maverickTemplateHasModule( tmpl, "PropagandaTowerBehavior" );
}

static Bool maverickIsSafeHub( const Object *hub, const AIInfluenceMap &influence )
{
	if( hub == nullptr || hub->isEffectivelyDead() )
		return FALSE;
	if( hub->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) || hub->testStatus( OBJECT_STATUS_SOLD ) )
		return FALSE;
	const Coord3D *pos = hub->getPosition();
	return influence.enemyAt( pos->x, pos->y ) <= influence.friendAt( pos->x, pos->y );
}

// GeneralsX @feature Codex 16/12/2026 Reinvest in a faction's renewable income as the match progresses.
void AIPlayer::investInSecondaryIncome()
{
	const UnsignedInt minute = TheGameLogic->getFrame() / (60u * LOGICFRAMES_PER_SECOND);
	const Bool adaptive = TheGameLogic->usesTeamStrategy();
	const UnsignedInt firstIncomeMinute = (adaptive ? TheGameLogic->getNoRushMinutes() != 0 : TheGameLogic->isNoRushActive()) ? 2u :
		(adaptive && (openingStyle(m_player) == 1 || rushIsStalled(m_player)) ? 3u : 4u);
	if (minute < firstIncomeMinute || !m_baseCenterSet || TheGameLogic->isInSinglePlayerGame())
		return;

	// A production exit or an evacuation can leave a hacker idle.
	for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
	{
		if (obj->getTeam() == m_player->getDefaultTeam() && obj->isKindOf(KINDOF_MONEY_HACKER) &&
			!obj->isEffectivelyDead() && !obj->getContainedBy() && obj->getAI() && obj->getAI()->isIdle())
			obj->getAI()->aiHackInternet(CMD_FROM_AI);
	}

	const auto isIncomeStructure = [](const ThingTemplate *tmpl) {
		return tmpl->isKindOf(KINDOF_FS_BLACK_MARKET) || tmpl->isKindOf(KINDOF_FS_SUPPLY_DROPZONE);
	};
	const Int incomeStructures = m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_BLACK_MARKET), KINDOFMASK_NONE) +
		m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_SUPPLY_DROPZONE), KINDOFMASK_NONE);
	const UnsignedInt cash = m_player->getMoney()->countMoney();
	const Int elapsed = static_cast<Int>(minute - firstIncomeMinute);
	const Int surplus = cash >= 12000 ? 3 : (cash >= 6500 ? 1 : 0);
	const Int target = adaptive ? min(14, 1 + elapsed / 2 + surplus + (TheGameLogic->isNoRushActive() ? elapsed / 3 : 0))
		: min(5, 1 + elapsed / 2);
	// Once existing sources run dry, spend available funds on renewable income.
	const UnsignedInt reserve = isOutOfSupplies() ? 0 : 500;
	Object *builder = nullptr;

	for (const ThingTemplate *income = TheThingFactory->firstTemplate(); income; income = income->friend_getNextTemplate())
	{
		const Bool isHacker = income->isKindOf(KINDOF_MONEY_HACKER);
		if ((!isHacker && !isIncomeStructure(income)) || !m_player->canBuild(income))
			continue;

		if (cash < UnsignedInt(income->calcCostToBuild(m_player)) + reserve)
			continue;

		if (isHacker)
		{
			if (m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_MONEY_HACKER), KINDOFMASK_NONE) < 2*target &&
				queueMaverickDefaultTeamUnit(income))
				return;
			continue;
		}

		if (incomeStructures >= target)
			continue;
		for (BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext())
		{
			const ThingTemplate *planned = TheThingFactory->findTemplate(info->getTemplateName());
			if (planned && isIncomeStructure(planned) && info->isPriorityBuild() &&
				info->isBuildable() && info->getObjectID() == INVALID_ID &&
				isLocationSafe(info->getLocation(), planned) &&
				(!planned->isKindOf(KINDOF_CASH_GENERATOR) || !isCloserToEnemy(info->getLocation())))
				return;
		}

		if (!builder)
			builder = findDozer(&m_baseCenter);
		if (!builder)
			return;
		if (TheBuildAssistant->canMakeUnit(builder, income) == CANMAKE_OK && isLocationSafe(&m_baseCenter, income))
		{
			buildSpecificBuildingNearPosition(income->getName(), &m_baseCenter);
			return;
		}
	}
}

void AIPlayer::doAdaptiveEconomy()
{
	if( m_player == nullptr || !m_player->isPlayableSide() )
		return;

	const Bool adaptive = TheGameLogic->usesTeamStrategy();
	const UnsignedInt cashOnHand = m_player->getMoney()->countMoney();
	const Bool excess = cashOnHand >= 6500;
	if( --m_expansionTimer > 0 )
	{
		// Keep production moving between the more expensive expansion checks.
		if (m_wingRole!=WingPocket && adaptive && isMaverickAI() && excess && !TheGameLogic->isNoRushEconomyPhase() &&
			m_expansionTimer % (2 * LOGICFRAMES_PER_SECOND) == 0)
			trainCounters();
		return;
	}
	m_expansionTimer = (adaptive && (excess || preparingArmy()) ? 6 : 15) * LOGICFRAMES_PER_SECOND;
	if (adaptive)
		m_strategy = preparingArmy() ? "Mobilizing" : (TheGameLogic->isNoRushEconomyPhase() ? "Growing income" :
			(isRushAI() && rushIsStalled(m_player) ? "Rebuilding" : "Expanding"));

	if( !m_influence.isBuilt() )
		rebuildInfluence();

	if( !TheGameLogic->isInSinglePlayerGame() && !isSavingForSupplyCenter() && isOutOfSupplies() )
		queueNextSupplyCenter();
	if( isSavingForSupplyCenter() )
		return;

	investInSecondaryIncome();
	if (m_wingRole==WingPocket) return;
	if (adaptive && (isMaverickAI() || preparingArmy()))
	{
		trainCounters();
		if (excess && !TheGameLogic->isNoRushEconomyPhase())
		{
			if (m_player->getMoney()->countMoney() >= 10000)
				queueRushStructure(KINDOF_FS_WARFACTORY, cashOnHand >= 15000 ? 3 : 2);
			trainCounters();
		}
	}
	if (TheGameLogic->isNoRushEconomyPhase())
		return;

	// GeneralsX @feature fbraz3 01/12/2026 Actively build China Speaker/Propaganda Towers near production/choke hubs
	if( m_baseCenterSet && m_player->getMoney()->countMoney() >= 800 )
	{
		const ThingTemplate *speakerTmpl = nullptr;
		for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
		{
			if( !t->isKindOf( KINDOF_STRUCTURE ) || !m_player->canBuild( t ) )
				continue;
			if( maverickTemplateHasPropagandaBehavior( t ) )
			{
				speakerTmpl = t;
				break;
			}
		}

		if( speakerTmpl != nullptr )
		{
			Int speakerCount = 0;
			for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
			{
				if( info->getTemplateName() == speakerTmpl->getName() )
				{
					Object *existing = TheGameLogic->findObjectByID( info->getObjectID() );
					if( existing != nullptr || (info->getObjectID() == INVALID_ID && info->isBuildable()) )
						++speakerCount;
				}
			}

			const Int targetSpeakers = (m_player->getMoney()->countMoney() >= 1600) ? 2 : 1;
			if( speakerCount < targetSpeakers )
			{
				Coord3D anchor = m_baseCenter;
				for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
				{
					if( obj->isEffectivelyDead() || obj->getControllingPlayer() != m_player )
						continue;
					if( obj->isKindOf( KINDOF_FS_WARFACTORY ) && !obj->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) )
					{
						anchor = *obj->getPosition();
						break;
					}
				}

				const Real angle = speakerTmpl->getPlacementViewAngle();
				static const Real offsets[4][2] = { { 130.0f, 0.0f }, { -130.0f, 0.0f }, { 0.0f, 130.0f }, { 0.0f, -130.0f } };
				Coord3D buildPos = anchor;
				Bool foundLegal = FALSE;
				for( Int ring = 0; ring < 2 && !foundLegal; ++ring )
				{
					const Real scale = (ring == 0) ? 1.0f : 1.6f;
					for( Int dir = 0; dir < 4; ++dir )
					{
						Coord3D candidate = anchor;
						candidate.x += offsets[dir][0] * scale;
						candidate.y += offsets[dir][1] * scale;
						candidate.z = TheTerrainLogic->getGroundHeight( candidate.x, candidate.y );
						if( TheBuildAssistant->isLocationLegalToBuild( &candidate, speakerTmpl, angle,
								BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS | BuildAssistant::NO_OBJECT_OVERLAP,
								nullptr, m_player ) == LBC_OK )
						{
							buildPos = candidate;
							foundLegal = TRUE;
							break;
						}
					}
				}
				TheTerrainVisual->removeAllBibs();
				if( foundLegal )
				{
					buildPos.z = 0;
					m_player->addToPriorityBuildList( speakerTmpl->getName(), &buildPos, angle );
				}
			}
		}
	}

	// GeneralsX @feature fbraz3 01/12/2026 Rebuild destroyed Command Center anywhere safe, or build a 2nd CC when wealthy
	Bool savingForCC = FALSE;
	{
		const ThingTemplate *ccTmpl = nullptr;
		for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
		{
			if( t->isKindOf( KINDOF_STRUCTURE ) && t->isKindOf( KINDOF_COMMANDCENTER ) && m_player->canBuild( t ) )
			{
				ccTmpl = t;
				break;
			}
		}

		if( ccTmpl != nullptr )
		{
			Int ccCount = 0;
			Int myCombatGround = 0;
			Coord3D firstCCPos = m_baseCenter;
			Coord3D safeHubPos = m_baseCenter;
			Int safeHubPriority = 0;
			Bool hasOldBaseStructure = FALSE;

			for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
			{
				if( obj->isEffectivelyDead() || obj->getControllingPlayer() != m_player )
					continue;
				if( obj->isKindOf( KINDOF_COMMANDCENTER ) && !obj->testStatus( OBJECT_STATUS_SOLD ) )
				{
					if( ccCount == 0 )
						firstCCPos = *obj->getPosition();
					++ccCount;
				}
				if( obj->isKindOf( KINDOF_VEHICLE ) && obj->isKindOf( KINDOF_CAN_ATTACK ) &&
					!obj->isKindOf( KINDOF_AIRCRAFT ) && !obj->isKindOf( KINDOF_DOZER ) && !obj->isKindOf( KINDOF_HARVESTER ) )
				{
					++myCombatGround;
				}
				if( obj->isKindOf( KINDOF_STRUCTURE ) && !obj->testStatus( OBJECT_STATUS_SOLD ) )
				{
					if( sqr( obj->getPosition()->x - m_baseCenter.x ) + sqr( obj->getPosition()->y - m_baseCenter.y ) <= sqr( m_baseRadius ) )
						hasOldBaseStructure = TRUE;
					if( maverickIsSafeHub( obj, m_influence ) )
					{
						Int prio = 1;
						if( obj->isKindOf( KINDOF_CASH_GENERATOR ) )
							prio = 2;
						if( obj->isKindOf( KINDOF_FS_WARFACTORY ) )
							prio = 3;
						if( prio > safeHubPriority )
						{
							safeHubPriority = prio;
							safeHubPos = *obj->getPosition();
						}
					}
				}
			}

			for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
			{
				if( info->getTemplateName() == ccTmpl->getName() && info->getObjectID() == INVALID_ID && info->isBuildable() )
					++ccCount;
			}

			const UnsignedInt cash = m_player->getMoney()->countMoney();
			const Bool needRebuildCC = (ccCount == 0);
			const Bool wantSecondCC = (ccCount == 1 && cash >= 6000 && myCombatGround >= 6);
			if( needRebuildCC && cash < (UnsignedInt)ccTmpl->calcCostToBuild( m_player ) + 500 )
				savingForCC = TRUE;

			Object *dozer = (needRebuildCC || wantSecondCC) ? findDozer( &m_baseCenter ) : nullptr;
			if( (needRebuildCC || wantSecondCC) && dozer != nullptr && TheBuildAssistant->canMakeUnit( dozer, ccTmpl ) == CANMAKE_OK )
			{
				Coord3D anchor = m_baseCenter;
				if( needRebuildCC )
				{
					if( safeHubPriority > 0 )
						anchor = safeHubPos;
					else if( maverickIsSafeHub( dozer, m_influence ) )
						anchor = *dozer->getPosition();
				}
				else
				{
					for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
					{
						if( obj->isEffectivelyDead() || obj->getControllingPlayer() != m_player )
							continue;
						if( obj->isKindOf( KINDOF_CASH_GENERATOR ) && maverickIsSafeHub( obj, m_influence ) )
						{
							if( sqr( obj->getPosition()->x - firstCCPos.x ) + sqr( obj->getPosition()->y - firstCCPos.y ) >= sqr( 350.0f ) )
							{
								anchor = *obj->getPosition();
								break;
							}
						}
					}
				}

				static const Real kDirs[8][2] = {
					{  1.0f,  0.0f }, { -1.0f,  0.0f }, {  0.0f,  1.0f }, {  0.0f, -1.0f },
					{  0.70710678f,  0.70710678f }, { -0.70710678f,  0.70710678f },
					{  0.70710678f, -0.70710678f }, { -0.70710678f, -0.70710678f }
				};
				static const Real kRebuildRings[4] = { 0.0f, 180.0f, 320.0f, 480.0f };
				static const Real kSecondRings[3] = { 260.0f, 400.0f, 540.0f };
				const Real *rings = needRebuildCC ? kRebuildRings : kSecondRings;
				const Int numRings = needRebuildCC ? 4 : 3;
				const Real angle = ccTmpl->getPlacementViewAngle();
				Coord3D buildPos = anchor;
				Bool foundLegal = FALSE;

				for( Int r = 0; r < numRings && !foundLegal; ++r )
				{
					const Int dirCount = (rings[r] <= 1.0f) ? 1 : 8;
					for( Int d = 0; d < dirCount; ++d )
					{
						Coord3D cand = anchor;
						cand.x += kDirs[d][0] * rings[r];
						cand.y += kDirs[d][1] * rings[r];
						cand.z = TheTerrainLogic->getGroundHeight( cand.x, cand.y );
						if( wantSecondCC && (sqr( cand.x - firstCCPos.x ) + sqr( cand.y - firstCCPos.y ) < sqr( 350.0f )) )
							continue;
						if( m_influence.enemyAt( cand.x, cand.y ) > m_influence.friendAt( cand.x, cand.y ) )
							continue;
						if( !isLocationSafe( &cand, ccTmpl ) )
							continue;
						if( TheBuildAssistant->isLocationLegalToBuild( &cand, ccTmpl, angle,
								BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS | BuildAssistant::NO_OBJECT_OVERLAP,
								nullptr, m_player ) == LBC_OK )
						{
							buildPos = cand;
							foundLegal = TRUE;
							break;
						}
					}
				}
				TheTerrainVisual->removeAllBibs();
				if( foundLegal )
				{
					buildPos.z = 0;
					m_player->addToPriorityBuildList( ccTmpl->getName(), &buildPos, angle );
					if( needRebuildCC )
					{
						m_readyToBuildStructure = true;
						m_buildDelay = 0;
						if( !hasOldBaseStructure )
						{
							m_baseCenter = buildPos;
							m_baseCenterSet = TRUE;
						}
					}
				}
			}
		}
	}
	if( savingForCC )
		return;

	// GeneralsX @feature fbraz3 01/12/2026 Fortify unprotected Supply Centers / expansions with Tunnel Network or Base Defense
	const Bool defendEntry = TheGameLogic->usesWingSupport() && m_wingRole == WingFlank;
	Coord3D entry = m_baseCenter;
	if (defendEntry)
	{
		// The inner approach runs diagonally from the centre toward this flank.
		entry.x += (1750.0f - entry.x) * 0.36f;
		entry.y += (1750.0f - entry.y) * 0.36f;
	}
	if( m_baseCenterSet && !(TheGameLogic->usesWingSupport() && isWingPocket()) && m_player->getMoney()->countMoney() >= 1100 )
	{
		Object *unprotectedSupply = nullptr;
		for( Object *sup = TheGameLogic->getFirstObject(); sup; sup = sup->getNextObject() )
		{
			if( sup->isEffectivelyDead() || sup->getControllingPlayer() != m_player )
				continue;
			if( !sup->isKindOf( KINDOF_CASH_GENERATOR ) || sup->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) || sup->testStatus( OBJECT_STATUS_SOLD ) )
				continue;

			Bool hasDefense = FALSE;
			const Coord3D *sPos = defendEntry ? &entry : sup->getPosition();
			for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
			{
				if( obj->isEffectivelyDead() || obj->getControllingPlayer() != m_player || !obj->isKindOf( KINDOF_STRUCTURE ) || obj->testStatus( OBJECT_STATUS_SOLD ) )
					continue;
				if( !obj->isKindOf( KINDOF_FS_BASE_DEFENSE ) && !(obj->getContain() != nullptr && obj->getContain()->isTunnelContain()) )
					continue;
				if( sqr( obj->getPosition()->x - sPos->x ) + sqr( obj->getPosition()->y - sPos->y ) <= sqr( 380.0f ) )
				{
					hasDefense = TRUE;
					break;
				}
			}
			if( !hasDefense )
			{
				for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
				{
					if( info->getObjectID() != INVALID_ID || !info->isBuildable() )
						continue;
					const ThingTemplate *bt = TheThingFactory->findTemplate( info->getTemplateName() );
					if( bt == nullptr )
						continue;
					if( !bt->isKindOf( KINDOF_FS_BASE_DEFENSE ) && !maverickTemplateHasModule( bt, "TunnelContain" ) )
						continue;
					if( sqr( info->getLocation()->x - sPos->x ) + sqr( info->getLocation()->y - sPos->y ) <= sqr( 380.0f ) )
					{
						hasDefense = TRUE;
						break;
					}
				}
			}
			if( !hasDefense )
			{
				unprotectedSupply = sup;
				break;
			}
		}

		if( unprotectedSupply != nullptr )
		{
			const ThingTemplate *defTmpl = nullptr;
			// Use scouted aircraft or a disclosed Air Force general when choosing defenses.
			Bool expectsAircraft = TheGameLogic->isNoRushActive() && rushHasKnownOpponent("AmericaAirForceGeneral");
			Int knownArmor = 0;
			Int knownInfantry = 0;
			if (TheGameLogic->isNoRushActive())
			{
				for (const Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject())
				{
					if (enemy->isEffectivelyDead() || !enemy->isKindOf(KINDOF_CAN_ATTACK) ||
						m_player->getRelationship(enemy->getTeam()) != ENEMIES ||
						!maverickKnowsAbout(enemy, m_player->getPlayerIndex()))
						continue;
					if (enemy->isKindOf(KINDOF_AIRCRAFT))
						expectsAircraft = TRUE;
					else if (enemy->isKindOf(KINDOF_VEHICLE))
						++knownArmor;
					else if (enemy->isKindOf(KINDOF_INFANTRY))
						++knownInfantry;
				}
			}
			Int defPrio = 0;
			for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
			{
				if( !t->isKindOf( KINDOF_STRUCTURE ) || !m_player->canBuild( t ) )
					continue;
				if( t->isKindOf( KINDOF_FS_SUPERWEAPON ) || t->isKindOf( KINDOF_COMMANDCENTER ) )
					continue;
				if (deferBaseDefense(t))
					continue;
				Int prio = 0;
				if( maverickTemplateHasModule( t, "TunnelContain" ) )
					prio = 3;
				else if( t->isKindOf( KINDOF_FS_BASE_DEFENSE ) && t->isKindOf( KINDOF_CAN_ATTACK ) )
					prio = (maverickTemplateCanAttackAir( t ) || maverickTemplateHasContain( t )) ? 2 : 1;
				if (prio > 0)
				{
					if (expectsAircraft && maverickTemplateCanAttackAir(t))
						prio += 3;
					if (knownArmor > knownInfantry && maverickTemplatePreferredAgainst(t, KINDOF_VEHICLE))
						prio += 2;
					if (knownInfantry > knownArmor && maverickTemplatePreferredAgainst(t, KINDOF_INFANTRY))
						prio += 2;
				}
				if( prio > defPrio )
				{
					defPrio = prio;
					defTmpl = t;
				}
			}

			const Coord3D *anchor = defendEntry ? &entry : unprotectedSupply->getPosition();
			Object *dozer = findDozer(anchor);
			if( defTmpl != nullptr && dozer != nullptr && TheBuildAssistant->canMakeUnit( dozer, defTmpl ) == CANMAKE_OK )
			{
				static const Real kDirs[8][2] = {
					{  1.0f,  0.0f }, { -1.0f,  0.0f }, {  0.0f,  1.0f }, {  0.0f, -1.0f },
					{  0.70710678f,  0.70710678f }, { -0.70710678f,  0.70710678f },
					{  0.70710678f, -0.70710678f }, { -0.70710678f, -0.70710678f }
				};
				static const Real kRings[2] = { 150.0f, 230.0f };
				const Real angle = defTmpl->getPlacementViewAngle();
				Coord3D buildPos = *anchor;
				Bool foundLegal = FALSE;
				for( Int r = 0; r < 2 && !foundLegal; ++r )
				{
					for( Int d = 0; d < 8; ++d )
					{
						Coord3D cand = *anchor;
						cand.x += kDirs[d][0] * kRings[r];
						cand.y += kDirs[d][1] * kRings[r];
						if (!wingDefenseSite(cand))
							continue;
						cand.z = TheTerrainLogic->getGroundHeight( cand.x, cand.y );
						if( m_influence.enemyAt( cand.x, cand.y ) > m_influence.friendAt( cand.x, cand.y ) )
							continue;
						if( !isLocationSafe( &cand, defTmpl ) )
							continue;
						if( TheBuildAssistant->isLocationLegalToBuild( &cand, defTmpl, angle,
								BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS | BuildAssistant::NO_OBJECT_OVERLAP,
								nullptr, m_player ) == LBC_OK )
						{
							buildPos = cand;
							foundLegal = TRUE;
							break;
						}
					}
				}
				TheTerrainVisual->removeAllBibs();
				if( foundLegal )
				{
					buildPos.z = 0;
					m_player->addToPriorityBuildList( defTmpl->getName(), &buildPos, angle );
				}
			}
		}
	}

	// GeneralsX @feature fbraz3 02/12/2026 Build forward War Factory / Arms Dealer at safe distant expansions when wealthy
	if( m_baseCenterSet && m_player->getMoney()->countMoney() >= 3500 )
	{
		Object *forwardSupply = nullptr;
		for( Object *sup = TheGameLogic->getFirstObject(); sup; sup = sup->getNextObject() )
		{
			if( sup->isEffectivelyDead() || sup->getControllingPlayer() != m_player )
				continue;
			if( !sup->isKindOf( KINDOF_CASH_GENERATOR ) || sup->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) || sup->testStatus( OBJECT_STATUS_SOLD ) )
				continue;
			if( !maverickIsSafeHub( sup, m_influence ) )
				continue;
			const Coord3D *sPos = sup->getPosition();
			if( sqr( sPos->x - m_baseCenter.x ) + sqr( sPos->y - m_baseCenter.y ) <= sqr( m_baseRadius * 1.8f ) )
				continue;

			Bool hasWarFactory = FALSE;
			for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
			{
				if( obj->isEffectivelyDead() || obj->getControllingPlayer() != m_player || !obj->isKindOf( KINDOF_FS_WARFACTORY ) || obj->testStatus( OBJECT_STATUS_SOLD ) )
					continue;
				if( sqr( obj->getPosition()->x - sPos->x ) + sqr( obj->getPosition()->y - sPos->y ) <= sqr( 650.0f ) )
				{
					hasWarFactory = TRUE;
					break;
				}
			}
			if( !hasWarFactory )
			{
				for( BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext() )
				{
					if( info->getObjectID() != INVALID_ID || !info->isBuildable() )
						continue;
					const ThingTemplate *bt = TheThingFactory->findTemplate( info->getTemplateName() );
					if( bt && bt->isKindOf( KINDOF_FS_WARFACTORY ) &&
						sqr( info->getLocation()->x - sPos->x ) + sqr( info->getLocation()->y - sPos->y ) <= sqr( 650.0f ) )
					{
						hasWarFactory = TRUE;
						break;
					}
				}
			}
			if( !hasWarFactory )
			{
				forwardSupply = sup;
				break;
			}
		}

		if( forwardSupply != nullptr )
		{
			const ThingTemplate *wfTmpl = nullptr;
			for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
			{
				if( t->isKindOf( KINDOF_STRUCTURE ) && t->isKindOf( KINDOF_FS_WARFACTORY ) && m_player->canBuild( t ) )
				{
					wfTmpl = t;
					break;
				}
			}
			Object *dozer = findDozer( forwardSupply->getPosition() );
			if( wfTmpl != nullptr && dozer != nullptr && TheBuildAssistant->canMakeUnit( dozer, wfTmpl ) == CANMAKE_OK )
			{
				static const Real kDirs[8][2] = {
					{  1.0f,  0.0f }, { -1.0f,  0.0f }, {  0.0f,  1.0f }, {  0.0f, -1.0f },
					{  0.70710678f,  0.70710678f }, { -0.70710678f,  0.70710678f },
					{  0.70710678f, -0.70710678f }, { -0.70710678f, -0.70710678f }
				};
				static const Real kRings[2] = { 200.0f, 320.0f };
				const Real angle = wfTmpl->getPlacementViewAngle();
				const Coord3D *anchor = forwardSupply->getPosition();
				Coord3D buildPos = *anchor;
				Bool foundLegal = FALSE;
				for( Int r = 0; r < 2 && !foundLegal; ++r )
				{
					for( Int d = 0; d < 8; ++d )
					{
						Coord3D cand = *anchor;
						cand.x += kDirs[d][0] * kRings[r];
						cand.y += kDirs[d][1] * kRings[r];
						cand.z = TheTerrainLogic->getGroundHeight( cand.x, cand.y );
						if( m_influence.enemyAt( cand.x, cand.y ) > m_influence.friendAt( cand.x, cand.y ) )
							continue;
						if( !isLocationSafe( &cand, wfTmpl ) )
							continue;
						if( TheBuildAssistant->isLocationLegalToBuild( &cand, wfTmpl, angle,
								BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS | BuildAssistant::NO_OBJECT_OVERLAP,
								nullptr, m_player ) == LBC_OK )
						{
							buildPos = cand;
							foundLegal = TRUE;
							break;
						}
					}
				}
				TheTerrainVisual->removeAllBibs();
				if( foundLegal )
				{
					buildPos.z = 0;
					m_player->addToPriorityBuildList( wfTmpl->getName(), &buildPos, angle );
				}
			}
		}
	}

	// GeneralsX @feature fbraz3 01/12/2026 Inject missing support/siege units (healer / detector / siege / transport passengers) and pro faction upgrades
	if( m_player->getMoney()->countMoney() >= 900 && !scoutInQueue() )
	{
		Int myCombatGround = 0, myHealers = 0, myDetectors = 0, myLongRangeSiege = 0, enemyStealth = 0;
		Int myUnderfilledTransports = 0, myFreeInfantry = 0;
		const Int me = m_player->getPlayerIndex();
		static const NameKeyType key_StealthDetectorUpdate = NAMEKEY( "StealthDetectorUpdate" );
		for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
		{
			if( obj->isEffectivelyDead() )
				continue;
			if( obj->getControllingPlayer() == m_player )
			{
				if( maverickIsMobileHealer( obj ) )
					++myHealers;
				if( !obj->isKindOf( KINDOF_STRUCTURE ) && obj->findUpdateModule( key_StealthDetectorUpdate ) != nullptr )
					++myDetectors;
				if( obj->isKindOf( KINDOF_VEHICLE ) && obj->isKindOf( KINDOF_CAN_ATTACK ) && !obj->isKindOf( KINDOF_AIRCRAFT ) && !obj->isKindOf( KINDOF_DOZER ) && !obj->isKindOf( KINDOF_HARVESTER ) )
					++myCombatGround;
				if( !obj->isKindOf( KINDOF_STRUCTURE ) && !obj->isKindOf( KINDOF_AIRCRAFT ) && maverickTemplateMaxWeaponRange( obj->getTemplate() ) >= 300.0f )
					++myLongRangeSiege;
				const ContainModuleInterface *contain = obj->getContain();
				if( !obj->isKindOf( KINDOF_STRUCTURE ) && !obj->isKindOf( KINDOF_AIRCRAFT ) && contain != nullptr && contain->isPassengerAllowedToFire() &&
					contain->getContainMax() > 0 && contain->getContainCount() < (UnsignedInt)contain->getContainMax() )
					++myUnderfilledTransports;
				if( !obj->isContained() && obj->isKindOf( KINDOF_INFANTRY ) && obj->isKindOf( KINDOF_CAN_ATTACK ) && !obj->isKindOf( KINDOF_DOZER ) )
					++myFreeInfantry;
			}
			else if( m_player->getRelationship( obj->getTeam() ) == ENEMIES && maverickKnowsAbout( obj, me ) )
			{
				if( obj->testStatus( OBJECT_STATUS_STEALTHED ) || obj->isKindOf( KINDOF_STEALTH_GARRISON ) )
					++enemyStealth;
			}
		}

		const ThingTemplate *supportTmpl = nullptr;
		if( myUnderfilledTransports > 0 && myFreeInfantry < 2 )
		{
			const ThingTemplate *fallbackInf = nullptr;
			for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
			{
				if( !t->isKindOf( KINDOF_INFANTRY ) || !t->isKindOf( KINDOF_CAN_ATTACK ) || t->isKindOf( KINDOF_DOZER ) || !m_player->canBuild( t ) )
					continue;
				if( findMaverickUnitFactory( t ) == nullptr )
					continue;
				if( maverickTemplatePreferredAgainst( t, KINDOF_VEHICLE ) )
				{
					supportTmpl = t;
					break;
				}
				if( fallbackInf == nullptr )
					fallbackInf = t;
			}
			if( supportTmpl == nullptr )
				supportTmpl = fallbackInf;
		}
		if( supportTmpl == nullptr && m_player->getMoney()->countMoney() >= 1400 && myCombatGround >= 2 && myHealers == 0 )
		{
			for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
			{
				if( !t->isKindOf( KINDOF_VEHICLE ) || t->isKindOf( KINDOF_CAN_ATTACK ) || t->isKindOf( KINDOF_STRUCTURE ) || !m_player->canBuild( t ) )
					continue;
				if( maverickTemplateHasModule( t, "AutoHealBehavior" ) && findMaverickUnitFactory( t ) != nullptr )
				{
					supportTmpl = t;
					break;
				}
			}
		}
		if( supportTmpl == nullptr && m_player->getMoney()->countMoney() >= 1400 && enemyStealth > 0 && myDetectors == 0 )
		{
			for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
			{
				if( t->isKindOf( KINDOF_STRUCTURE ) || t->isKindOf( KINDOF_AIRCRAFT ) || !m_player->canBuild( t ) )
					continue;
				if( maverickTemplateHasModule( t, "StealthDetectorUpdate" ) && findMaverickUnitFactory( t ) != nullptr )
				{
					supportTmpl = t;
					break;
				}
			}
		}
		if( supportTmpl == nullptr && m_player->getMoney()->countMoney() >= 1400 && myCombatGround >= 4 && myLongRangeSiege < 2 )
		{
			for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
			{
				if( !t->isKindOf( KINDOF_VEHICLE ) || !t->isKindOf( KINDOF_CAN_ATTACK ) || t->isKindOf( KINDOF_AIRCRAFT ) || !m_player->canBuild( t ) )
					continue;
				if( maverickTemplateMaxWeaponRange( t ) >= 300.0f && findMaverickUnitFactory( t ) != nullptr )
				{
					supportTmpl = t;
					break;
				}
			}
		}
		if( supportTmpl != nullptr )
		{
			Bool canBuildUnits = m_player->getCanBuildUnits();
			m_player->setCanBuildUnits( true );
			queueMaverickDefaultTeamUnit( supportTmpl );
			m_player->setCanBuildUnits( canBuildUnits );
		}
	}

	if( TheUpgradeCenter != nullptr && m_player->getMoney()->countMoney() >= 1000 )
	{
		static const char *const kProUpgrades[] = {
			"Upgrade_AmericaSupplyLines",
			"Upgrade_GLAWorkerShoes",
			"Upgrade_ChinaSubliminalMessaging",
			"Upgrade_GLAFortifiedStructure",
			"Upgrade_AmericaTOWMissile",
			"Upgrade_AmericaCountermeasures",
			"Upgrade_AmericaStealthComanche",
			"Upgrade_AirForceLaserMissiles",
			"Upgrade_GLABuggyAmmo",
			"Upgrade_GLAAPBullets",
			"Upgrade_GLAScorpionRocket",
			"Upgrade_GLAAnthraxGamma",
			"Upgrade_GLADemolitions",
			"Upgrade_ChinaBlackNapalm",
			"Upgrade_AmericaAdvancedTraining",
			"Upgrade_ChinaChainGuns",
			"Upgrade_ChinaUraniumShells",
			"Upgrade_ChinaNuclearTanks",
		};
		const UnsignedInt cash = m_player->getMoney()->countMoney();
		for( size_t i = 0; i < sizeof(kProUpgrades) / sizeof(kProUpgrades[0]); ++i )
		{
			const AsciiString upgName( kProUpgrades[i] );
			const UpgradeTemplate *upg = TheUpgradeCenter->findUpgrade( upgName );
			if( upg == nullptr || upg->getUpgradeType() == UPGRADE_TYPE_OBJECT )
				continue;
			if( m_player->hasUpgradeComplete( upg ) || m_player->hasUpgradeInProduction( upg ) )
				continue;
			if( strcmp( kProUpgrades[i], "Upgrade_ChinaChainGuns" ) == 0 && cash < 2000 )
				continue;
			if( TheUpgradeCenter->canAffordUpgrade( m_player, upg ) && buildUpgrade( upgName ) )
			{
				break;
			}
		}
	}

	if( m_player->getMoney()->countMoney() >= 1500 )
		queueNextSupplyCenter();
}

//----------------------------------------------------------------------------------------------------------
// GeneralsX @feature fbraz3 27/11/2026 Phase 3 tactical micro, influence map, retreats, capture & hijack (from CnCGeneralsZH-Reforged)
static Bool maverickKnowsAbout( const Object *obj, Int observerNdx )
{
	if( obj == nullptr )
		return FALSE;
	if( observerNdx < 0 )
		return TRUE;
	const ObjectShroudStatus shroud = obj->getShroudedStatus( observerNdx );
	if( obj->isKindOf( KINDOF_STRUCTURE ) )
	{
		if( shroud == OBJECTSHROUD_SHROUDED )
			return FALSE;
	}
	else
	{
		if( shroud > OBJECTSHROUD_PARTIAL_CLEAR )
			return FALSE;
	}
	if( !obj->testStatus( OBJECT_STATUS_STEALTHED ) || obj->testStatus( OBJECT_STATUS_DETECTED ) )
		return TRUE;
	const Player *observer = ThePlayerList ? ThePlayerList->getNthPlayer( observerNdx ) : nullptr;
	return observer != nullptr && observer->getRelationship( obj->getTeam() ) == ALLIES;
}

// GeneralsX @feature Codex 16/12/2026 Select rush plans using the public lobby faction or observed enemy buildings.
Bool AIPlayer::rushHasKnownOpponent(const char *faction)
{
	Player *enemy = getAiEnemy();
	if (!enemy || !enemy->getSide().startsWith(faction))
		return FALSE;

	if (TheGameInfo)
	{
		for (Int i = 0; i < MAX_SLOTS; ++i)
		{
			const GameSlot *slot = TheGameInfo->getConstSlot(i);
			if (slot && slot->isOccupied() && slot->getStartPos() == enemy->getMpStartIndex() &&
				slot->hasSavedOriginalSetup() && slot->getOriginalPlayerTemplate() >= 0)
				return TRUE;
		}
	}

	for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
	{
		if (obj->getControllingPlayer() == enemy && !obj->isEffectivelyDead() &&
			obj->isKindOf(KINDOF_STRUCTURE) && maverickKnowsAbout(obj, m_player->getPlayerIndex()))
			return TRUE;
	}
	return FALSE;
}

Int AIPlayer::rushWarFactoryLimit()
{
	return m_player->getSide().startsWith("China") && rushHasKnownOpponent("China") &&
		m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_SUPPLY_CENTER), KINDOFMASK_NONE) >= 2 ? 2 : 1;
}

void AIPlayer::queueRushStructure(KindOfType kind, Int goal)
{
	const Int owned = m_player->countObjects(MAKE_KINDOF_MASK(kind), KINDOFMASK_NONE);
	if (owned >= goal)
		return;
	for (BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext())
	{
		const ThingTemplate *planned = TheThingFactory->findTemplate(info->getTemplateName());
		if (planned && planned->isKindOf(kind) && info->isPriorityBuild() &&
			info->isBuildable() && info->getObjectID() == INVALID_ID)
			return;
	}

	Object *builder = findDozer(&m_baseCenter);
	if (!builder)
		return;
	const CommandSet *set = TheControlBar->findCommandSet(builder->getCommandSetString());
	for (Int i = 0; set && i < MAX_COMMANDS_PER_SET; ++i)
	{
		const CommandButton *button = set->getCommandButton(i);
		const ThingTemplate *structure = button ? button->getThingTemplate() : nullptr;
		if (structure && structure->isKindOf(kind) && button->getCommandType() == GUI_COMMAND_DOZER_CONSTRUCT &&
			TheBuildAssistant->canMakeUnit(builder, structure) == CANMAKE_OK)
		{
			buildSpecificBuildingNearPosition(structure->getName(), &m_baseCenter);
			m_buildDelay = 0;
			return;
		}
	}
}

Bool AIPlayer::queueRushUnit(const char *unitSuffix)
{
	for (const ThingTemplate *unit = TheThingFactory->firstTemplate(); unit; unit = unit->friend_getNextTemplate())
	{
		const AsciiString name = unit->getName();
		const size_t length = strlen(unitSuffix);
		if (!(unit->isKindOf(KINDOF_INFANTRY) || unit->isKindOf(KINDOF_VEHICLE) || unit->isKindOf(KINDOF_AIRCRAFT)) ||
			name.getLength() < length || strcmp(name.str() + name.getLength() - length, unitSuffix) != 0 ||
			!m_player->canBuild(unit))
			continue;
		if (queueMaverickDefaultTeamUnit(unit, FALSE))
			return TRUE;
	}
	return FALSE;
}

// GeneralsX @feature Codex 16/12/2026 Convert the World Series opening observations into faction-specific priorities.
void AIPlayer::doRushOpening()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	const UnsignedInt second = LOGICFRAMES_PER_SECOND;
	if (!m_baseCenterSet || now == 0 || now >= 150u*second || now % second != 0)
		return;

	const AsciiString side = m_player->getSide();
	const Bool usa = side.startsWith("America");
	const Bool china = side.startsWith("China");
	const Bool gla = side.startsWith("GLA");
	if (!usa && !china && !gla)
		return;

	const Int builders = m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_DOZER), KINDOFMASK_NONE);
	const Int supplies = m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_SUPPLY_CENTER), KINDOFMASK_NONE);
	if (builders < (gla ? 4 : 2))
		queueDozer();

	if (builders >= (gla ? 4 : 2) && supplies > 0 && now >= (gla ? 24u : 15u)*second && now <= 65u*second)
	{
		for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
		{
			if (obj->getControllingPlayer() != m_player || !obj->isKindOf(KINDOF_COMMANDCENTER) ||
				obj->isEffectivelyDead() || obj->testStatus(OBJECT_STATUS_SOLD) || obj->testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION))
				continue;
			ProductionUpdateInterface *production = obj->getProductionUpdateInterface();
			if (!production || production->getProductionCount() > 0)
				break;
			for (BuildListInfo *info = m_player->getBuildList(); info; info = info->getNext())
			{
				if (info->getObjectID() == obj->getID())
					info->setNumRebuilds(0);
			}
			TheBuildAssistant->sellObject(obj);
			break;
		}
	}

	if (supplies == 0 || !m_player->getCanBuildBase())
		return;

	const Bool chinaMirror = china && rushHasKnownOpponent("China");
	const Bool opposingAirForce = rushHasKnownOpponent("AmericaAirForceGeneral");
	const Bool helixOpening = china && !chinaMirror && !opposingAirForce &&
		(rushHasKnownOpponent("America") || rushHasKnownOpponent("GLA"));
	const Bool airMirror = side == "AmericaAirForceGeneral" && opposingAirForce;
	if (helixOpening || airMirror)
		queueRushStructure(KINDOF_FS_AIRFIELD, 1);
	const Int airfields = m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_AIRFIELD), KINDOFMASK_NONE);
	if (!airMirror && (!helixOpening || airfields > 0 || now >= 80u*second))
		queueRushStructure(KINDOF_FS_WARFACTORY, rushWarFactoryLimit());

	if (usa)
	{
		if (airMirror)
			queueRushUnit("JetRaptor");
		else
		{
			queueRushUnit("VehicleHumvee");
			if (now >= 30u*second)
				queueRushUnit("InfantryMissileDefender");
		}
	}
	else if (gla)
	{
		if (now < 75u*second)
			queueRushUnit("VehicleTechnical");
		else if (!queueRushUnit("VehicleQuadCannon"))
			queueRushUnit("VehicleTechnical");
	}
	else if (helixOpening && airfields > 0)
	{
		if (m_player->countObjects(MAKE_KINDOF_MASK(KINDOF_AIRCRAFT), KINDOFMASK_NONE) == 0)
			queueRushUnit("VehicleHelix");
		queueRushUnit("InfantryTankHunter");
	}
	else if (TheGameLogic->usesWingFormation() && opposingAirForce)
		queueRushUnit("TankGattling");
	else if (!queueRushUnit("VehicleListeningOutpost"))
	{
		queueRushUnit("VehicleGattlingTank");
	}
}

static Real maverickCombatPower( const Object *obj )
{
	if( obj == nullptr || !obj->isKindOf( KINDOF_CAN_ATTACK ) )
		return 0.0f;
	if( obj->isKindOf( KINDOF_DOZER ) || obj->isKindOf( KINDOF_HARVESTER ) )
		return 0.0f;
	const Int cost = obj->getTemplate()->friend_getBuildCost();
	return (cost > 0) ? (Real)cost : 100.0f;
}

static Real maverickAttackRange( const Object *obj )
{
	if( obj == nullptr )
		return 0.0f;
	const Weapon *w = obj->getCurrentWeapon();
	if( w == nullptr )
		return 0.0f;
	return w->getAttackRange( obj );
}

void AIPlayer::rebuildInfluence()
{
	static const Real INFLUENCE_CELL_SIZE = 100.0f;
	if( !m_influence.isSized() )
	{
		Region3D extent;
		TheTerrainLogic->getExtent( &extent );
		m_influence.reset( extent.lo.x, extent.lo.y, extent.hi.x - extent.lo.x, extent.hi.y - extent.lo.y, INFLUENCE_CELL_SIZE );
		for( Int row = 0; row < m_influence.getRows(); ++row )
		{
			for( Int col = 0; col < m_influence.getCols(); ++col )
			{
				Real x, y;
				m_influence.cellCenter( col, row, &x, &y );
				m_influence.setCellHeight( col, row, TheTerrainLogic->getGroundHeight( x, y ) );
			}
		}
	}

	m_influence.clear();
	const Int me = m_player->getPlayerIndex();
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( obj->isEffectivelyDead() || obj->isKindOf( KINDOF_PROJECTILE ) )
			continue;
		const Bool mine = obj->getControllingPlayer() == m_player;
		const Relationship relation = m_player->getRelationship( obj->getTeam() );
		if( !mine && relation != ENEMIES && relation != ALLIES )
			continue;
		const Real power = maverickCombatPower( obj );
		if( power <= 0.0f )
			continue;
		const Real range = maverickAttackRange( obj );
		if( range <= 0.0f )
			continue;
		const Coord3D *pos = obj->getPosition();
		if( mine || relation == ALLIES )
			m_influence.stampFriend( pos->x, pos->y, pos->z, range, power );
		else if( maverickKnowsAbout( obj, me ) )
			m_influence.stampEnemy( pos->x, pos->y, pos->z, range, power );
	}
	m_influence.markBuilt( TheGameLogic->getFrame() );
}

// GeneralsX @feature fbraz3 01/12/2026 Influence-gradient kiting step and high-value target scoring for Maverick AI
static Bool maverickFindBestSafeStep( const AIInfluenceMap &inf, const Coord3D &pos, const Coord3D &baseCenter, Real stepDist, Coord3D &outPos )
{
	static const Real kDirs[8][2] = {
		{  1.0f,  0.0f }, { -1.0f,  0.0f }, {  0.0f,  1.0f }, {  0.0f, -1.0f },
		{  0.70710678f,  0.70710678f }, { -0.70710678f,  0.70710678f },
		{  0.70710678f, -0.70710678f }, { -0.70710678f, -0.70710678f }
	};
	const Real curEnemy = inf.enemyAt( pos.x, pos.y );
	const Real curNet = inf.friendAt( pos.x, pos.y ) - curEnemy;
	Bool found = FALSE;
	Real bestEnemy = curEnemy;
	Real bestNet = curNet;
	Real bestBaseDistSqr = 0.0f;

	for( Int i = 0; i < 8; ++i )
	{
		Coord3D cand;
		cand.x = pos.x + kDirs[i][0] * stepDist;
		cand.y = pos.y + kDirs[i][1] * stepDist;
		cand.z = TheTerrainLogic->getGroundHeight( cand.x, cand.y );
		const Real candEnemy = inf.enemyAt( cand.x, cand.y );
		const Real candNet = inf.friendAt( cand.x, cand.y ) - candEnemy;
		if( candEnemy >= curEnemy && candNet <= curNet + 10.0f )
			continue;

		const Real baseDistSqr = sqr( cand.x - baseCenter.x ) + sqr( cand.y - baseCenter.y );
		if( !found || candNet > bestNet + 1.0f || (WWMath::Fabs( candNet - bestNet ) <= 1.0f && (candEnemy < bestEnemy || baseDistSqr < bestBaseDistSqr)) )
		{
			found = TRUE;
			bestEnemy = candEnemy;
			bestNet = candNet;
			bestBaseDistSqr = baseDistSqr;
			outPos = cand;
		}
	}
	return found;
}

static Real maverickScoreTarget( const Object *attacker, const Object *enemy )
{
	if( attacker == nullptr || enemy == nullptr )
		return -10000.0f;

	Real score = 0.0f;
	if( maverickIsMobileHealer( enemy ) )
		score += 400.0f;

	const ContainModuleInterface *contain = enemy->getContain();
	if( contain != nullptr && contain->isPassengerAllowedToFire() && contain->getContainCount() > 0 )
		score += 320.0f;

	if( enemy->isKindOf( KINDOF_DOZER ) || enemy->isKindOf( KINDOF_HARVESTER ) )
		score += 260.0f;

	const BodyModuleInterface *body = enemy->getBodyModule();
	if( body != nullptr && body->getMaxHealth() > 0.0f )
	{
		const Real hpRatio = WWMath::Div_Safe( body->getHealth(), body->getMaxHealth(), 1.0f );
		if( hpRatio < 0.35f )
			score += 220.0f;
	}

	static const NameKeyType key_StealthDetectorUpdate = NAMEKEY( "StealthDetectorUpdate" );
	if( !enemy->isKindOf( KINDOF_STRUCTURE ) && enemy->findUpdateModule( key_StealthDetectorUpdate ) != nullptr )
		score += 180.0f;

	const Coord3D *aPos = attacker->getPosition();
	const Coord3D *ePos = enemy->getPosition();
	const Real dist = WWMath::Sqrtf( sqr( aPos->x - ePos->x ) + sqr( aPos->y - ePos->y ) );
	score -= dist * 0.1f;
	return score;
}

static Bool maverickIsPureAASupport( const Object *unit )
{
	if( unit == nullptr || !unit->isKindOf( KINDOF_CAN_ATTACK ) )
		return TRUE;
	const ThingTemplate *t = unit->getTemplate();
	return maverickTemplateCanAttackAir( t ) &&
		!maverickTemplatePreferredAgainst( t, KINDOF_VEHICLE ) &&
		!maverickTemplatePreferredAgainst( t, KINDOF_INFANTRY );
}

static Bool maverickInTeamArray( const Team *team, const Team *const *arr, Int count )
{
	for( Int i = 0; i < count; ++i )
	{
		if( arr[ i ] == team )
			return TRUE;
	}
	return FALSE;
}

// GeneralsX @feature fbraz3 02/12/2026 Combined-arms role helpers: heavy frontline screens protecting long-range siege/artillery
static Bool maverickIsLongRangeSiege( const Object *unit )
{
	if( unit == nullptr || unit->isKindOf( KINDOF_STRUCTURE ) || unit->isKindOf( KINDOF_AIRCRAFT ) )
		return FALSE;
	return maverickAttackRange( unit ) >= 300.0f;
}

static Bool maverickIsHeavyFrontliner( const Object *unit )
{
	if( unit == nullptr || !unit->isKindOf( KINDOF_VEHICLE ) || !unit->isKindOf( KINDOF_CAN_ATTACK ) ||
		unit->isKindOf( KINDOF_AIRCRAFT ) || unit->isKindOf( KINDOF_DOZER ) || unit->isKindOf( KINDOF_HARVESTER ) )
		return FALSE;
	if( maverickIsPureAASupport( unit ) || maverickAttackRange( unit ) >= 300.0f )
		return FALSE;
	const BodyModuleInterface *body = unit->getBodyModule();
	return body != nullptr && body->getMaxHealth() >= 300.0f;
}

static Coord3D maverickComputeOffsetToward( const Coord3D &from, const Coord3D &toward, Real dist )
{
	const Real dx = toward.x - from.x;
	const Real dy = toward.y - from.y;
	const Real len = WWMath::Sqrtf( dx * dx + dy * dy );
	if( len <= 1.0f )
		return from;
	const Real step = min<Real>( dist, len * 0.8f );
	Coord3D res;
	res.x = from.x + WWMath::Div_Safe( dx, len, 0.0f ) * step;
	res.y = from.y + WWMath::Div_Safe( dy, len, 0.0f ) * step;
	res.z = TheTerrainLogic->getGroundHeight( res.x, res.y );
	return res;
}

struct MaverickCombatAllyInfo
{
	Object *obj;
	Real x;
	Real y;
	Bool canAttack;
	Int neighbors350;
	Int neighbors450;
};

static void maverickBuildCombatAllies( const Player *player, std::vector<MaverickCombatAllyInfo> &out )
{
	out.clear();
	for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
	{
		if( ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != player )
			continue;
		if( ally->isKindOf( KINDOF_STRUCTURE ) || ally->isKindOf( KINDOF_AIRCRAFT ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) )
			continue;
		if( maverickIsPureAASupport( ally ) )
			continue;
		MaverickCombatAllyInfo info;
		info.obj = ally;
		info.x = ally->getPosition()->x;
		info.y = ally->getPosition()->y;
		info.canAttack = ally->isKindOf( KINDOF_CAN_ATTACK );
		info.neighbors350 = 0;
		info.neighbors450 = 0;
		out.push_back( info );
	}
	const size_t n = out.size();
	for( size_t i = 0; i < n; ++i )
	{
		for( size_t j = i + 1; j < n; ++j )
		{
			const Real dx = out[ i ].x - out[ j ].x;
			const Real dy = out[ i ].y - out[ j ].y;
			const Real dSqr = dx * dx + dy * dy;
			if( dSqr <= sqr( 450.0f ) )
			{
				++out[ i ].neighbors450;
				++out[ j ].neighbors450;
				if( dSqr <= sqr( 350.0f ) )
				{
					++out[ i ].neighbors350;
					++out[ j ].neighbors350;
				}
			}
		}
	}
}

static Real rushWeaponRange(const Object *obj, Int targetMask)
{
	Real range = 0.0f;
	for (Int slot = 0; slot < WEAPONSLOT_COUNT; ++slot)
	{
		const Weapon *weapon = obj->getWeaponInWeaponSlot(static_cast<WeaponSlotType>(slot));
		if (weapon && (weapon->getAntiMask() & targetMask))
			range = max<Real>(range, weapon->getAttackRange(obj));
	}
	return range;
}

static Real rushWeaponRangeWithPassengers(const Object *obj, Int targetMask = WEAPON_ANTI_GROUND)
{
	Real range = rushWeaponRange(obj, targetMask);
	const ContainModuleInterface *contain = obj->getContain();
	if (contain && contain->isPassengerAllowedToFire())
	{
		const ContainedItemsList *passengers = contain->getContainedItemsList();
		if (passengers)
		{
			for (Object *passenger : *passengers)
			{
				if (passenger && !passenger->isEffectivelyDead())
					range = max<Real>(range, rushWeaponRange(passenger, targetMask));
			}
		}
	}
	return range;
}

// GeneralsX @feature Codex 16/12/2026 Kite with the passengers' effective range and a clear retreat path.
static Bool rushKiteTransport(Object *unit, const Player *player, const AIInfluenceMap &influence)
{
	const ContainModuleInterface *contain = unit->getContain();
	if (!contain || !contain->isPassengerAllowedToFire() || contain->getContainCount() == 0)
		return FALSE;

	const Real range = rushWeaponRangeWithPassengers(unit);
	if (range <= 0.0f)
		return FALSE;
	const Coord3D &pos = *unit->getPosition();
	Object *target = nullptr;
	Real leastClearance = 0.0f;
	Real separation = 0.0f;
	Real targetRange = 0.0f;
	for (Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject())
	{
		if (enemy->isEffectivelyDead() || enemy->isContained() || enemy->isKindOf(KINDOF_PROJECTILE) ||
			enemy->isKindOf(KINDOF_AIRCRAFT) || player->getRelationship(enemy->getTeam()) != ENEMIES ||
			!maverickKnowsAbout(enemy, player->getPlayerIndex()))
			continue;
		const Coord3D &other = *enemy->getPosition();
		const Real distSqr = sqr(pos.x - other.x) + sqr(pos.y - other.y);
		if (distSqr > sqr(range + 120.0f))
			continue;
		const Real enemyRange = rushWeaponRangeWithPassengers(enemy);
		if (enemyRange <= 0.0f)
			continue;
		const Real distance = WWMath::Sqrtf(distSqr);
		const Real clearance = distance - enemyRange - enemy->getGeometryInfo().getBoundingCircleRadius();
		if (!target || clearance < leastClearance)
		{
			target = enemy;
			leastClearance = clearance;
			separation = distance;
			targetRange = enemyRange;
		}
	}
	if (!target || separation < 1.0f)
		return FALSE;

	// If the ranges overlap, the general retreat and target-selection logic can still disengage.
	const Real hull = unit->getGeometryInfo().getBoundingCircleRadius();
	const Real targetHull = target->getGeometryInfo().getBoundingCircleRadius();
	const Real safeDistance = targetRange + hull + 24.0f;
	const Real firingDistance = range + targetHull - 14.0f;
	if (safeDistance + 10.0f >= firingDistance)
		return FALSE;
	AIUpdateInterface *ai = unit->getAI();
	if (separation >= safeDistance && separation <= firingDistance)
	{
		if (TheAI->pathfinder()->isAttackViewBlockedByObstacle(unit, pos, target, *target->getPosition()))
			return FALSE;
		const ContainedItemsList *passengers = contain->getContainedItemsList();
		Bool canFireFromHere = FALSE;
		if (passengers)
		{
			for (Object *passenger : *passengers)
			{
				AIUpdateInterface *gunner = passenger && !passenger->isEffectivelyDead() ? passenger->getAI() : nullptr;
				const Weapon *weapon = gunner ? passenger->getCurrentWeapon() : nullptr;
				if (!weapon || !(weapon->getAntiMask() & WEAPON_ANTI_GROUND) ||
					!weapon->isWithinAttackRange(passenger, target))
					continue;
				canFireFromHere = TRUE;
				if (ai->isMoving() || ai->isAttacking())
					ai->aiIdle(CMD_FROM_AI);
				if (!gunner->isAttacking() || gunner->getGoalObject() != target)
					gunner->aiAttackObject(target, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
			}
		}
		return canFireFromHere;
	}
	// Leave normal pursuit and routing in control until the transport reaches firing range.
	if (separation > firingDistance)
		return FALSE;

	const Coord3D &other = *target->getPosition();
	const Coord3D *goal = ai->getGoalPosition();
	if (ai->isMoving() && !ai->isAttacking() && goal &&
		sqr(goal->x - other.x) + sqr(goal->y - other.y) > sqr(separation + 12.0f) &&
		sqr(goal->x - pos.x) + sqr(goal->y - pos.y) <= sqr(150.0f) &&
		influence.enemyAt(goal->x, goal->y) <= influence.enemyAt(pos.x, pos.y))
		return TRUE;

	const Real awayX = WWMath::Div_Safe(pos.x - other.x, separation, 0.0f);
	const Real awayY = WWMath::Div_Safe(pos.y - other.y, separation, 0.0f);
	const Real preferred = (safeDistance + firingDistance) * 0.5f;
	const Real step = max<Real>(32.0f, min<Real>(115.0f, preferred - separation));
	const Real currentThreat = influence.enemyAt(pos.x, pos.y);
	Region3D extent;
	TheTerrainLogic->getExtent(&extent);
	for (Int turn : {0, -1, 1})
	{
		const Real side = Real(turn) * 0.65f;
		Coord3D next;
		next.x = pos.x + step*(awayX - side*awayY);
		next.y = pos.y + step*(awayY + side*awayX);
		if (next.x <= extent.lo.x + hull || next.x >= extent.hi.x - hull ||
			next.y <= extent.lo.y + hull || next.y >= extent.hi.y - hull)
			continue;
		next.z = TheTerrainLogic->getGroundHeight(next.x, next.y);
		if (influence.enemyAt(next.x, next.y) > currentThreat ||
			!TheAI->pathfinder()->isLinePassable(unit, ai->getLocomotorSet().getValidSurfaces(),
				unit->getLayer(), pos, next, FALSE, FALSE))
			continue;
		ai->aiMoveToPosition(&next, CMD_FROM_AI);
		return TRUE;
	}
	return FALSE;
}

static void rushUseHelix(Object *helix, Player *player, const Coord3D &home, const Coord3D *rally)
{
	AIUpdateInterface *ai = helix->getAI();
	ContainModuleInterface *contain = helix->getContain();
	if (!ai || !contain)
		return;
	// HelixContain only answers passenger-fire queries for a specific rider.
	// While empty, use the installed upgrade to decide whether to load infantry.
	const UpgradeTemplate *bunker = TheUpgradeCenter->findUpgrade("Upgrade_ChinaHelixBattleBunker");
	const UpgradeTemplate *infantryBunker = TheUpgradeCenter->findUpgrade("Upgrade_Infa_ChinaHelixBattleBunker");
	Bool bunkerReady = (bunker && helix->hasUpgrade(bunker)) || (infantryBunker && helix->hasUpgrade(infantryBunker));
	const CommandSet *commands = TheControlBar->findCommandSet(helix->getCommandSetString());
	for (Int i = 0; !bunkerReady && commands && i < MAX_COMMANDS_PER_SET; ++i)
	{
		const CommandButton *button = commands->getCommandButton(i);
		const UpgradeTemplate *upgrade = button && button->getCommandType() == GUI_COMMAND_OBJECT_UPGRADE
			? button->getUpgradeTemplate() : nullptr;
		if (!upgrade || !strstr(upgrade->getUpgradeName().str(), "HelixBattleBunker"))
			continue;
		bunkerReady = helix->hasUpgrade(upgrade);
		ProductionUpdateInterface *production = helix->getProductionUpdateInterface();
		if (!bunkerReady && production && production->canQueueUpgrade(upgrade) == CANMAKE_OK)
			production->queueUpgrade(upgrade);
		break;
	}
	if (!bunkerReady)
		return;

	const Coord3D &pos = *helix->getPosition();
	if (contain->getContainCount() >= 3)
	{
		Object *target = nullptr;
		Real best = 0.0f;
		for (Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject())
		{
			if (enemy->isEffectivelyDead() || enemy->isContained() || player->getRelationship(enemy->getTeam()) != ENEMIES ||
				!maverickKnowsAbout(enemy, player->getPlayerIndex()))
				continue;
			const Coord3D &other = *enemy->getPosition();
			const Real distance = sqr(pos.x - other.x) + sqr(pos.y - other.y);
			const Real threat = rushWeaponRangeWithPassengers(enemy, WEAPON_ANTI_AIRBORNE_VEHICLE);
			if (threat > 0.0f && distance <= sqr(threat + 55.0f))
			{
				const Coord3D *goal = ai->getGoalPosition();
				if (!ai->isMoving() || ai->isAttacking() || !goal ||
					sqr(goal->x - home.x) + sqr(goal->y - home.y) > sqr(15.0f))
					ai->aiMoveToPosition(&home, CMD_FROM_AI);
				return;
			}
			if ((enemy->isKindOf(KINDOF_HARVESTER) || enemy->isKindOf(KINDOF_CASH_GENERATOR)) &&
				(!target || distance < best))
			{
				target = enemy;
				best = distance;
			}
		}
		if (target && ai->isIdle())
			ai->aiAttackObject(target, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
		else if (ai->isIdle() && rally && sqr(pos.x - rally->x) + sqr(pos.y - rally->y) > sqr(180.0f))
			ai->aiMoveToPosition(rally, CMD_FROM_AI);
		return;
	}
	UnsignedInt spare = contain->getContainMax() - contain->getContainCount();
	for (Object *ally = TheGameLogic->getFirstObject(); ally && spare > 0; ally = ally->getNextObject())
	{
		if (ally->getControllingPlayer() != player || ally->isEffectivelyDead() || ally->isContained() ||
			!ally->isKindOf(KINDOF_INFANTRY) || !strstr(ally->getTemplate()->getName().str(), "TankHunter") ||
			!contain->isValidContainerFor(ally, TRUE))
			continue;
		AIUpdateInterface *gunner = ally->getAI();
		if (!gunner || gunner->isAttacking() ||
			(ally->getTeam() != player->getDefaultTeam() && !gunner->isIdle()))
			continue;
		const Coord3D &candidate = *ally->getPosition();
		if (sqr(pos.x - candidate.x) + sqr(pos.y - candidate.y) <= sqr(650.0f))
		{
			if (gunner->getGoalObject() != helix)
				gunner->aiEnter(helix, CMD_FROM_AI);
			--spare;
		}
	}
}

void AIPlayer::assignWing()
{
	Player *team[3];
	Coord3D starts[3];
	Int count = 0, enemies = 0;
	m_wingRole = WingNone;
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *p = ThePlayerList->getNthPlayer(i);
		if (!p->isPlayableSide() || !p->isPlayerActive())
			continue;
		if (p != m_player && m_player->getRelationship(p->getDefaultTeam()) != ALLIES)
		{
			++enemies;
			continue;
		}
		if (count == 3 || !maverickStartPositionLoc(p->getMpStartIndex(), &starts[count]))
			return;
		team[count++] = p;
	}
	if (count != 3 || enemies != 3)
		return;
	for (Int i = 0; i < 3; ++i)
	{
		if (team[i]->getSide() != "AmericaAirForceGeneral")
			continue;
		const Coord3D &left = starts[(i + 1) % 3], &right = starts[(i + 2) % 3];
		if (wingDist(starts[i], left) > sqr(1320.0f) || wingDist(starts[i], right) > sqr(1320.0f) ||
		    wingDist(left, right) < sqr(1350.0f))
			continue;
		m_wingPocket = starts[i];
		m_wingRole = team[i] == m_player ? WingPocket : WingFlank;
		// The two clusters of four oil derricks are fixed map landmarks.
		m_wingOil = m_baseCenter.x > m_baseCenter.y ? Coord3D{3020, 340, 0} : Coord3D{300, 3160, 0};
		m_wingOil.z = TheTerrainLogic->getGroundHeight(m_wingOil.x, m_wingOil.y);
		return;
	}
}

void AIPlayer::wingSupply()
{
	if (hasPlannedSupplyCenter() || m_player->getMoney()->countMoney() < 2200)
		return;
	const ThingTemplate *supplyType = nullptr;
	Int centers = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || !o->isKindOf(KINDOF_FS_SUPPLY_CENTER) || o->isEffectivelyDead())
			continue;
		++centers;
		if (wingFinished(o))
			supplyType = o->getTemplate();
	}
	if (!supplyType || centers >= (isWingPocket() ? 3 : 2))
		return;
	if (m_wingRole == WingFlank)
	{
		// Secure the second local dock before the pocket requests a share.
		Object *second = findSupplyCenter(4500);
		if (second && wingDist(*second->getPosition(), m_baseCenter) < sqr(900.0f) &&
		    isLocationSafe(second->getPosition(), supplyType))
			buildBySupplies(4500, supplyType->getName(), FALSE);
		return;
	}
	// Share only the inner dock of a solvent flank with another income source.
	// Treat human teammate supplies as reserved unless they have spare capacity.
	for (Object *dock = TheGameLogic->getFirstObject(); dock; dock = dock->getNextObject())
	{
		if (!dock->isKindOf(KINDOF_SUPPLY_SOURCE) || !dock->isKindOf(KINDOF_STRUCTURE) || dock->isEffectivelyDead() ||
		    !maverickKnowsAbout(dock, m_player->getPlayerIndex()))
			continue;
		const Coord3D &pos = *dock->getPosition();
		const Real d = wingDist(pos, m_wingPocket);
		if (d < sqr(610.0f) || d > sqr(810.0f) || isCloserToEnemy(&pos))
			continue;
		static const NameKeyType warehouseKey = NAMEKEY("SupplyWarehouseDockUpdate");
		auto warehouse = (SupplyWarehouseDockUpdate *)dock->findUpdateModule(warehouseKey);
		if (!warehouse || warehouse->getBoxesStored() * TheGlobalData->m_baseValuePerSupplyBox < 4500)
			continue;
		Player *partner = nullptr;
		Int collectors = 0;
		Bool taken = FALSE;
		for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
		{
			if (obj->isEffectivelyDead() || wingDist(*obj->getPosition(), pos) > sqr(340.0f))
				continue;
			if (obj->getControllingPlayer() == m_player)
				taken |= obj->isKindOf(KINDOF_FS_SUPPLY_CENTER);
			else if (m_player->getRelationship(obj->getTeam()) == ALLIES)
			{
				if (obj->isKindOf(KINDOF_FS_SUPPLY_CENTER) && wingFinished(obj))
					partner = obj->getControllingPlayer();
				if (obj->isKindOf(KINDOF_HARVESTER))
					++collectors;
			}
		}
		if (taken || !partner || partner->getMoney()->countMoney() < 1200 ||
		    partner->countObjects(MAKE_KINDOF_MASK(KINDOF_FS_SUPPLY_CENTER), KINDOFMASK_NONE) < 2 ||
		    collectors > (partner->getSide().startsWith("GLA") ? 5 : 2))
			continue;
		Coord3D site = maverickComputeOffsetToward(pos, m_wingPocket, 175.0f);
		if (m_player->canBuild(supplyType) && isLocationSafe(&site, supplyType))
		{
			buildSpecificBuildingNearPosition(supplyType->getName(), &site);
			return;
		}
	}
}

void AIPlayer::wingFlank()
{
	const Bool line = TheGameLogic->usesWingFormation();
	const Bool support = TheGameLogic->usesWingSupport();
	const UnsignedInt now = TheGameLogic->getFrame();
	Object *threat = nullptr;
	Real closest = sqr(support ? 1080.0f : 680.0f);
	const Bool tactics = TheGameLogic->usesWingTactics();
	Object *intruder = nullptr, *strike = nullptr;
	Coord3D posts[2] = {m_wingOil, m_wingOil};
	Bool held[2] = {};
	Real closestIntruder = sqr(510.0f);
	Object *units[64];
	Int count = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (tactics && !o->isEffectivelyDead() && !o->isContained())
		{
			const auto relation = m_player->getRelationship(o->getTeam());
			const Real d = wingDist(*o->getPosition(), m_wingOil);
			if (relation == ALLIES || o->getControllingPlayer() == m_player)
			{
				if (d < sqr(480.0f) && o->getTemplate()->getName() == "TechOilDerrick")
				{
					const Int end = o->getPosition()->y > m_wingOil.y ? 1 : 0;
					held[end] = TRUE;
					posts[end] = maverickComputeOffsetToward(*o->getPosition(), m_wingOil, 65.0f);
				}
				if (o->isKindOf(KINDOF_AIRCRAFT) && o->getAI())
				{
					Object *target = o->getAI()->getCurrentVictim();
					if (target && !target->isEffectivelyDead() && wingAA(target) &&
					    m_player->getRelationship(target->getTeam()) == ENEMIES &&
					    wingDist(*target->getPosition(), m_wingOil) < sqr(680.0f) &&
					    maverickKnowsAbout(target, m_player->getPlayerIndex()) && !TheGameLogic->isNoRushProtected(target, m_player))
						strike = target;
				}
			}
			else if (relation == ENEMIES && d < closestIntruder && o->isKindOf(KINDOF_INFANTRY) &&
			         (o->hasSpecialPower(SPECIAL_INFANTRY_CAPTURE_BUILDING) || o->hasSpecialPower(SPECIAL_BLACKLOTUS_CAPTURE_BUILDING)) &&
			         maverickKnowsAbout(o, m_player->getPlayerIndex()) && !TheGameLogic->isNoRushProtected(o, m_player))
			{
				closestIntruder = d;
				intruder = o;
			}
		}
		if (o->isEffectivelyDead() || o->isContained() || !o->isKindOf(KINDOF_CAN_ATTACK) ||
		    o->isKindOf(KINDOF_STRUCTURE) || o->isKindOf(KINDOF_PROJECTILE))
			continue;
		if (o->getControllingPlayer() == m_player && o->getAI() && !o->isKindOf(KINDOF_AIRCRAFT) &&
		    !o->isKindOf(KINDOF_DOZER) && !o->isKindOf(KINDOF_HARVESTER) && !isRadarVan(o->getTemplate()) &&
		    (wingAA(o) || (!line && (!support || !m_player->getSide().startsWith("GLA")) && maverickTemplateCanAttackAir(o->getTemplate()))) && count < 64)
			units[count++] = o;
		else if (m_player->getRelationship(o->getTeam()) == ENEMIES &&
		         wingDist(*o->getPosition(), m_wingPocket) < closest &&
		         maverickKnowsAbout(o, m_player->getPlayerIndex()) && !TheGameLogic->isNoRushProtected(o, m_player))
		{
			threat = o;
			closest = wingDist(*o->getPosition(), m_wingPocket);
		}
	}
	const Bool early = TheGameLogic->isNoRushEconomyPhase() && !preparingArmy();
	if (now % (6 * LOGICFRAMES_PER_SECOND) == 0 && !threat)
		wingSupply();
	const Int goal = support && !early ? (threat ? 20 : 16) : threat ? 12 : (early ? (isRushAI() ? 4 : 3) : (isRushAI() ? 14 : 10));
	if (count < goal && m_player->getMoney()->countMoney() > (early ? 2250u : 900u))
	{
		const auto side = m_player->getSide();
		if (side.startsWith("GLA"))
			queueRushUnit("VehicleQuadCannon");
		if (side.startsWith("China"))
			queueRushUnit("TankGattling");
	}
	if (!count)
	{
		for (auto &id : m_wingGuard)
			id = INVALID_ID;
		return;
	}
	// Keep most mobile AA between the contested derricks and the enemy.
	// Each flank contributes just one vehicle to the pocket entrance.
	const Int need = line ? (TheGameLogic->usesWingRoutes() ? min(wingPosts, count) : min(12, count - count / 5)) :
	    min(count, (support || threat) ? 4 : (isRushAI() ? 3 : 2));
	const Coord3D screen = maverickComputeOffsetToward(m_wingPocket, m_baseCenter, 395.0f);
	for (Int i = 0; i < need; ++i)
	{
		// Leave a pair on pocket duty. The lane pair splits across the two
		// oil clusters, intercepts capturers and helps finish allied air strikes.
		const Int end = i / 2;
		Object *priority = threat;
		if (!priority && tactics && !(i % 2))
			priority = intruder && (held[0] || held[1]) ? intruder : strike;
		Coord3D goalPos;
		if (line)
		{
			const Bool entrance = i == 1;
			const Bool east = m_wingOil.x > m_wingOil.y;
			// The lower-coordinate pocket approaches the east oil from the left.
			// Its opponents come down from y=3000. Transpose for the other lane.
			const Bool north = TheGameLogic->usesWingRoutes() ? m_wingPocket.y < 1750.0f : m_wingPocket.y > 1750.0f;
			const Int rank = i > 1 ? i - 1 : 0;
			// Mirror the two approaches. Stagger adjacent vehicles to overlap
			// their firing arcs without concentrating the whole line on one point.
			const Real along = (rank % 6) * 118.0f + (rank >= 6 ? 59.0f : 0.0f);
			const Real depth = 760.0f + (rank % 2) * 72.0f + (rank >= 6 ? 195.0f : 0.0f);
			const Real x = north ? 2470.0f + along : 3500.0f - depth;
			const Real y = north ? depth : 1030.0f - along;
			goalPos = east ? Coord3D{x, y, 0} : Coord3D{y, x, 0};
			if (rank >= 11)
			{
				// Reinforce the oil line in waves, then push up the lane with surplus AA.
				const Real advance = 130.0f + 110.0f * ((rank - 11) / 6);
				if (north)
				{
					goalPos = east ? Coord3D{x, y + advance, 0} : Coord3D{y + advance, x, 0};
				}
				else
					goalPos = east ? Coord3D{x - advance, y, 0} : Coord3D{y, x - advance, 0};
			}
			if (entrance)
			{
				goalPos = maverickComputeOffsetToward(m_wingPocket, Coord3D{1750,1750,0}, 610.0f);
				goalPos.x += east ? 54.0f : -54.0f;
				goalPos.y += east ? -54.0f : 54.0f;
			}
			goalPos.z = TheTerrainLogic->getGroundHeight(goalPos.x, goalPos.y);
			priority = entrance ? threat : (rank < 2 && intruder ? intruder : strike);
			if (priority && wingDist(goalPos, *priority->getPosition()) > sqr(entrance ? 400.0f : 345.0f))
				priority = nullptr;
		}
		else
			goalPos = priority ? *priority->getPosition() : (support && i % 2 ? screen : posts[end]);
		Int best = i;
		for (Int j = i; j < count; ++j)
			if (units[j]->getID() == m_wingGuard[i] ||
			    (units[best]->getID() != m_wingGuard[i] &&
			     wingDist(*units[j]->getPosition(), goalPos) < wingDist(*units[best]->getPosition(), goalPos)))
				best = j;
		Object *unit = units[best];
		units[best] = units[i];
		units[i] = unit;
		const Bool fresh = m_wingGuard[i] != unit->getID();
		m_wingGuard[i] = unit->getID();
		auto ai = unit->getAI();
		if (priority && ai->getCurrentVictim() != priority &&
		    unit->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, priority, CMD_FROM_AI) >=
		        ATTACKRESULT_POSSIBLE_AFTER_MOVING)
		{
			if (TheGlobalData->m_aiTrace && !threat)
				printf("GX_COVER %u %d %d %d %s\n", now, m_player->getPlayerIndex(), int(unit->getID()), int(priority->getID()), priority == intruder ? "capture" : "strike");
			ai->aiAttackObject(priority, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
		}
		else if (line && !priority)
		{
			const Real gap = wingDist(*unit->getPosition(), goalPos);
			if (TheGameLogic->usesWingRoutes() && gap > sqr(425.0f) && (fresh || ai->isIdle() || now % (8 * LOGICFRAMES_PER_SECOND) == 0))
				ai->aiAttackMoveToPosition(&goalPos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
			else if (fresh || (gap > sqr(135.0f) && (!ai->isAttacking() || gap > sqr(365.0f))) || ai->isIdle())
				ai->aiGuardPosition(&goalPos, GUARDMODE_NORMAL, CMD_FROM_AI);
		}
		else if (!line && !priority && (!ai->isAttacking() || (support && i % 2 &&
		         wingDist(*unit->getPosition(), goalPos) > sqr(530.0f))) &&
		         (fresh || ai->isIdle() ||
		          (now % (6 * LOGICFRAMES_PER_SECOND) == 0 && wingDist(*unit->getPosition(), goalPos) > sqr(390.0f))))
			ai->aiGuardPosition(&goalPos, GUARDMODE_NORMAL, CMD_FROM_AI);
	}
	for (Int i = need; i < wingPosts; ++i)
		m_wingGuard[i] = INVALID_ID;
	m_strategy = threat ? "Covering Air Force" : "Holding oils";
}

// Deny a held derrick only when a visible superior ground force blocks recapture.
static Bool wingOilBlocked(Player *player, Object *oil)
{
	Int balance = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || o->isKindOf(KINDOF_AIRCRAFT) ||
		    !o->isKindOf(KINDOF_CAN_ATTACK) || wingDist(*o->getPosition(), *oil->getPosition()) > sqr(420.0f))
			continue;
		if (o->getControllingPlayer() == player || player->getRelationship(o->getTeam()) == ALLIES)
		{
			if (o->findSpecialPowerModuleInterface(SPECIAL_INFANTRY_CAPTURE_BUILDING))
				return FALSE;
			--balance;
		}
		else if (player->getRelationship(o->getTeam()) == ENEMIES && maverickKnowsAbout(o, player->getPlayerIndex()))
			++balance;
	}
	return balance >= 2;
}

// Use the same route test at assignment and on approach. Allow for the
// turning arc beyond the aim point before the aircraft can return home.
static Bool wingRouteUnsafe(const Coord3D &from, const Coord3D &to, const Coord3D &gun)
{
	const Real dx = to.x - from.x, dy = to.y - from.y;
	const Real range = max(1.0f, WWMath::Sqrtf(dx * dx + dy * dy));
	const Real along = ((gun.x - from.x) * dx + (gun.y - from.y) * dy) / range;
	const Real ratio = max(0.0f, min(range + (TheGameLogic->usesWingRoutes() ? 85.0f : 150.0f), along)) / range;
	Coord3D nearest = from;
	nearest.x += ratio * dx;
	nearest.y += ratio * dy;
	return wingDist(nearest, gun) < sqr(TheGameLogic->usesWingRoutes() ? 245.0f : 365.0f);
}

Bool AIPlayer::waitsForVolley(ObjectID jet) const
{
	for (Int i = 0; i < m_volleySize; ++i)
		if (m_volley[i].launch && (m_volley[i].jet[0] == jet || m_volley[i].jet[1] == jet))
			return TRUE;
	return FALSE;
}

Bool AIPlayer::isVolleyTarget(ObjectID target) const
{
	for (Int i = 0; i < m_volleySize; ++i)
		if (m_volley[i].target == target)
			return TRUE;
	return FALSE;
}

void AIPlayer::launchDueRaptorPairs()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	for (Int i = 0; i < m_volleySize; ++i)
	{
		RaptorPair &pair = m_volley[i];
		if (!pair.launch || now < pair.launch)
			continue;
		pair.launch = 0;
		Object *target = TheGameLogic->findObjectByID(pair.target);
		if (!target || target->isEffectivelyDead() || m_player->getRelationship(target->getTeam()) != ENEMIES)
			continue;
		for (ObjectID id : pair.jet)
		{
			Object *jet = TheGameLogic->findObjectByID(id);
			if (wingFinished(jet) && jet->getControllingPlayer() == m_player && jet->getAI())
				jet->getAI()->aiAttackObject(target, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
		}
	}
	if (m_volleySize && now >= m_volleyEnd)
		m_volleySize = 0;
}

// Pairs strike separate air defenses at the same moment, so no gun survives to cover another.
Bool AIPlayer::planRaptorVolley(Object **flight, Int ready, Object **aa, Int guns, const ObjectID *missions, Int missionCount)
{
	constexpr Real raptorSpeed = 175.0f;
	constexpr Int fullGunList = 64;
	if (m_volleySize || guns >= fullGunList)
		return FALSE;
	Object *jets[32];
	Int assembled = 0;
	for (Int i = 0; i < ready; ++i)
		if (flight[i]->isAirborneTarget() && wingDist(*flight[i]->getPosition(), m_wingPocket) <= sqr(155.0f))
			jets[assembled++] = flight[i];
	if (assembled < 4)
		return FALSE;

	Object *targets[fullGunList];
	Int count = 0;
	for (Int i = 0; i < guns; ++i)
	{
		Object *gun = aa[i];
		Bool inbound = FALSE;
		for (Int j = 0; j < missionCount; ++j)
			inbound |= missions[j] == gun->getID();
		if (inbound || !gun->isKindOf(KINDOF_VEHICLE) || gun->isContained() || TheGameLogic->isNoRushProtected(gun, m_player) ||
		    jets[0]->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, gun, CMD_FROM_AI) < ATTACKRESULT_POSSIBLE_AFTER_MOVING)
			continue;
		Int at = count++;
		const Real distance = wingDist(*gun->getPosition(), m_wingPocket);
		for (; at > 0 && wingDist(*targets[at - 1]->getPosition(), m_wingPocket) > distance; --at)
			targets[at] = targets[at - 1];
		targets[at] = gun;
	}
	if (count > maxRaptorPairs)
		count = maxRaptorPairs;

	auto removeTarget = [&](Int index) {
		for (Int i = index + 1; i < count; ++i)
			targets[i - 1] = targets[i];
		--count;
	};
	auto unsafe = [&](const Object *target) {
		for (Int g = 0; g < guns; ++g)
		{
			Bool struck = FALSE;
			for (Int k = 0; k < count; ++k)
				struck |= aa[g] == targets[k];
			if (!struck && wingRouteUnsafe(m_wingPocket, *target->getPosition(), *aa[g]->getPosition()))
				return TRUE;
		}
		return FALSE;
	};
	for (Bool changed = TRUE; changed && count >= 2;)
	{
		changed = FALSE;
		for (Int i = 0; i < count && !changed; ++i)
		{
			if (unsafe(targets[i]))
			{
				removeTarget(i);
				changed = TRUE;
			}
		}
		if (!changed && count > assembled / 2)
		{
			removeTarget(count - 1);
			changed = TRUE;
		}
	}
	if (count < 2)
		return FALSE;

	Real distance[maxRaptorPairs];
	Real longest = 0;
	for (Int t = 0; t < count; ++t)
	{
		RaptorPair &pair = m_volley[t];
		pair.target = targets[t]->getID();
		distance[t] = 0;
		for (Int k = 0; k < 2; ++k)
		{
			Int pick = t * 2 + k;
			for (Int j = pick + 1; j < assembled; ++j)
				if (wingDist(*jets[j]->getPosition(), *targets[t]->getPosition()) <
				    wingDist(*jets[pick]->getPosition(), *targets[t]->getPosition()))
					pick = j;
			Object *jet = jets[pick];
			jets[pick] = jets[t * 2 + k];
			jets[t * 2 + k] = jet;
			pair.jet[k] = jet->getID();
			distance[t] = max(distance[t], WWMath::Sqrtf(wingDist(*jet->getPosition(), *targets[t]->getPosition())));
		}
		longest = max(longest, distance[t]);
	}
	const UnsignedInt now = TheGameLogic->getFrame();
	for (Int t = 0; t < count; ++t)
		m_volley[t].launch = now + UnsignedInt((longest - distance[t]) / raptorSpeed * LOGICFRAMES_PER_SECOND);
	m_volleySize = count;
	m_volleyEnd = now + UnsignedInt((longest / raptorSpeed + 6.0f) * LOGICFRAMES_PER_SECOND);
	if (TheGlobalData->m_aiTrace)
		printf("GX_VOLLEY %u %d %d\n", now, m_player->getPlayerIndex(), count);
	launchDueRaptorPairs();
	m_wingNext = now + 2 * LOGICFRAMES_PER_SECOND;
	m_strategy = "Raptor volley";
	return TRUE;
}

void AIPlayer::wingSorties()
{
	const Bool formation = TheGameLogic->usesWingFormation();
	const Bool coordinated = TheGameLogic->usesWingCoordination();
	const Bool tactics = TheGameLogic->usesWingTactics();
	const Bool support = TheGameLogic->usesWingSupport();
	const UnsignedInt now = TheGameLogic->getFrame();
	const UnsignedInt second = LOGICFRAMES_PER_SECOND;
	const Bool pulse = now % second == 0;
	if (m_wingPartner != INVALID_ID && now >= m_wingLaunch)
	{
		Object *partner = TheGameLogic->findObjectByID(m_wingPartner);
		Object *target = TheGameLogic->findObjectByID(m_wingTarget);
		if (wingFinished(partner) && partner->getControllingPlayer() == m_player && partner->getAI() && target &&
		    !target->isEffectivelyDead() && m_player->getRelationship(target->getTeam()) == ENEMIES &&
		    maverickKnowsAbout(target, m_player->getPlayerIndex()) &&
		    !TheGameLogic->isNoRushProtected(target, m_player))
			partner->getAI()->aiAttackObject(target, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
		m_wingPartner = INVALID_ID;
	}
	const Bool volleys = TheGameLogic->followsAIRules(AI_RULES_MASS_STRIKES);
	if (volleys)
		launchDueRaptorPairs();
	// The scan lasts about 13 seconds. Start late enough to cover an
	// incoming flight, or immediately if a recently observed entrance hides.
	if (m_wingScanTarget != INVALID_ID && now < m_wingScanUntil)
	{
		Object *entrance = TheGameLogic->findObjectByID(m_wingScanTarget);
		Object *lead = TheGameLogic->findObjectByID(m_wingBomber);
		const Bool visible = entrance && maverickKnowsAbout(entrance, m_player->getPlayerIndex());
		if (!visible || !wingFinished(lead) || wingDist(*lead->getPosition(), m_wingScanPos) < sqr(1700.0f))
		{
			for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
			{
				if (obj->getControllingPlayer() != m_player || !wingFinished(obj))
					continue;
				auto scan = obj->findSpecialPowerModuleInterface(SPECIAL_SPY_SATELLITE);
				if (!scan || !scan->isReady())
					continue;
				scan->doSpecialPowerAtLocation(&m_wingScanPos, 0.0f, CMD_FROM_AI);
				m_wingScanUntil = now + 12 * second;
				m_strategy = "Scanning tunnel";
				break;
			}
		}
	}
	// The detector needs a moment to expand. Restore dropped orders only
	// while the building is actually detected and the aircraft is inbound.
	const Bool watching = m_wingScanTarget != INVALID_ID && now < m_wingScanUntil;
	if (watching && now >= m_wingImpact && m_wingTunnel == INVALID_ID)
	{
		Object *entrance = TheGameLogic->findObjectByID(m_wingScanTarget);
		if (entrance && !entrance->isEffectivelyDead() && m_player->getRelationship(entrance->getTeam()) == ENEMIES &&
			maverickKnowsAbout(entrance, m_player->getPlayerIndex()) && !TheGameLogic->isNoRushProtected(entrance, m_player))
		{
			const ObjectID flightIDs[] = {m_wingBomber, m_wingGuard[0], m_wingGuard[1]};
			for (ObjectID id : flightIDs)
			{
				Object *jet = TheGameLogic->findObjectByID(id);
				if (!wingFinished(jet) || !jet->isAirborneTarget() || jet->getControllingPlayer() != m_player ||
					!jet->getAI() || jet->getAI()->isAttacking() || !jet->getCurrentWeapon() ||
					jet->getCurrentWeapon()->getRemainingAmmo() == 0 || wingDist(*jet->getPosition(),m_wingScanPos)<sqr(380.0f) ||
					!wingFinished(TheGameLogic->findObjectByID(jet->getProducerID())) ||
					jet->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET,entrance,CMD_FROM_AI)<ATTACKRESULT_POSSIBLE_AFTER_MOVING)
					continue;
				jet->getAI()->aiAttackObject(entrance,NO_MAX_SHOTS_LIMIT,CMD_FROM_AI);
				if (id == m_wingBomber)
				{
					// After a scan reacquires the lead, stagger the escorts again.
					// They may already be well into their approach.
					m_wingTunnel = m_wingScanTarget;
					m_wingImpact = now + (wingDist(*jet->getPosition(), m_wingScanPos) > sqr(1800.0f) ? 2u : 1u) * second;
					break;
				}
			}
		}
	}
	// The aircraft all target the same entrance. The follow-up must hit
	// the structure itself, never the ground or individual passengers.
	if (m_wingTunnel != INVALID_ID && now >= m_wingImpact)
	{
		Object *entrance = TheGameLogic->findObjectByID(m_wingTunnel);
		Object *lead = TheGameLogic->findObjectByID(m_wingBomber);
		const Bool valid = entrance && !entrance->isEffectivelyDead() && wingFinished(lead) &&
			lead->getControllingPlayer() == m_player && m_player->getRelationship(entrance->getTeam()) == ENEMIES &&
			maverickKnowsAbout(entrance, m_player->getPlayerIndex()) && !TheGameLogic->isNoRushProtected(entrance, m_player);
		for (Int i = 0; i < 2; ++i)
		{
			Object *jet = TheGameLogic->findObjectByID(m_wingGuard[i]);
			if (!watching)
				m_wingGuard[i] = INVALID_ID;
			if (!valid || !wingFinished(jet) || !jet->getAI() || jet->getControllingPlayer() != m_player ||
				!jet->getCurrentWeapon() || jet->getCurrentWeapon()->getRemainingAmmo() == 0 ||
				jet->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, entrance, CMD_FROM_AI) < ATTACKRESULT_POSSIBLE_AFTER_MOVING)
				continue;
			jet->getAI()->aiAttackObject(entrance, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
			m_strategy = "Tunnel follow-up";
		}
		m_wingTunnel = INVALID_ID;
		m_wingNext = now + second;
	}
	if (!pulse)
		return;
	const auto stealthType = TheThingFactory->findTemplate("AirF_AmericaJetStealthFighter");
	const auto raptorType = TheThingFactory->findTemplate("AirF_AmericaJetRaptor");
	Int queued = 0, queuedStealth = 0;
	const Bool saving = TheGameLogic->isNoRushEconomyPhase() && !preparingArmy();
	Object *flight[32], *bomber = nullptr, *aa[64];
	Object *raiders[32];
	Int raidCount = 0;
	Int ready = 0, fighters = 0, stealth = 0, fields = 0, guns = 0, orphaned = 0;
	Bool gla = FALSE, stealthGla = FALSE;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || o->isKindOf(KINDOF_PROJECTILE))
			continue;
		if (o->getControllingPlayer() != m_player)
		{
			if (m_player->getRelationship(o->getTeam()) == ENEMIES && maverickKnowsAbout(o, m_player->getPlayerIndex()))
			{
				gla |= o->getControllingPlayer()->getSide().startsWith("GLA");
				stealthGla |= o->getControllingPlayer()->getSide() == "GLAStealthGeneral";
				// Units seen heading into a tunnel, or a Sneak Attack exit, show that the tunnels hold an army.
				const Object *entering = o->getAI() ? o->getAI()->getEnterTarget() : nullptr;
				if ((entering && entering->getContain() && entering->getContain()->isTunnelContain()) ||
				    strstr(o->getTemplate()->getName().str(), "SneakAttack"))
					m_tunnelUseSeen = now;
				if (guns < 64 && !o->isKindOf(KINDOF_AIRCRAFT) && o->isKindOf(KINDOF_CAN_ATTACK) &&
				    maverickTemplateCanAttackAir(o->getTemplate()))
					aa[guns++] = o;
			}
			continue;
		}
		if (o->isKindOf(KINDOF_FS_AIRFIELD) && wingFinished(o))
		{
			++fields;
			auto production = o->getProductionUpdateInterface();
			if (production && stealthType && raptorType)
			{
				queuedStealth += production->countUnitTypeInQueue(stealthType);
				queued += production->countUnitTypeInQueue(raptorType);
			}
		}
		if (!o->isKindOf(KINDOF_AIRCRAFT) || !o->getAI())
			continue;
		const auto name = o->getTemplate()->getName();
		const Bool stealthJet = strstr(name.str(), "JetStealthFighter") != nullptr;
		if (!stealthJet && !strstr(name.str(), "JetRaptor"))
			continue;
		if (stealthJet)
			++stealth;
		else
			++fighters;
		auto ai = o->getAI();
		const Weapon *weapon = o->getCurrentWeapon();
		const Bool armed = weapon && weapon->getRemainingAmmo() > 0;
		Object *home = TheGameLogic->findObjectByID(o->getProducerID());
		if (!wingFinished(home))
		{
			++orphaned;
			if (!pulse || !o->isAirborneTarget())
				continue;
			// Empty jets use the engine's automatic diversion and low-fuel rules.
			// For armed jets, an Enter command reserves a slot before changing base.
			if (!armed)
				continue;
			for (Object *field = TheGameLogic->getFirstObject(); field; field = field->getNextObject())
			{
				if (!field->isKindOf(KINDOF_FS_AIRFIELD) || !wingFinished(field) ||
				    (field->getControllingPlayer() != m_player &&
				     m_player->getRelationship(field->getTeam()) != ALLIES))
					continue;
				ai->aiEnter(field, CMD_FROM_AI);
				if (o->getProducerID() == field->getID())
					break;
			}
			if (!wingFinished(TheGameLogic->findObjectByID(o->getProducerID())))
			{
				Coord3D safe = m_wingPocket;
				safe.x += ((now / (3 * second)) % 2 ? 210.0f : -210.0f);
				ai->aiMoveToPosition(&safe, CMD_FROM_AI);
			}
			continue;
		}
		if (m_routeTarget != INVALID_ID && (o->getID() == m_routeJet[0] || o->getID() == m_routeJet[1]))
			continue;
		if ((watching || m_wingTunnel != INVALID_ID) &&
		    (o->getID() == m_wingBomber || o->getID() == m_wingGuard[0] || o->getID() == m_wingGuard[1]))
			continue;
		if (tactics && raidCount < 32 && !stealthJet && armed && o->isAirborneTarget() &&
		    ai->getCurrentVictim() && (formation || ai->getCurrentVictim()->isKindOf(KINDOF_FS_AIRFIELD)))
			raiders[raidCount++] = o;
		if (support && armed && weapon->getRemainingAmmo() < static_cast<UnsignedInt>(weapon->getClipSize()))
		{
			if (pulse && o->isAirborneTarget() && ai->isIdle() && wingFinished(home))
				ai->aiEnter(home, CMD_FROM_AI);
			continue;
		}
		// Wait for launch to complete. Moving grounded aircraft can otherwise
		// be reassigned before they report their first target.
		if (coordinated && !o->isAirborneTarget() && !ai->isIdle())
			continue;
		if (!armed || ai->isAttacking() || ai->getCurrentVictim() || o->getID() == m_wingPartner || waitsForVolley(o->getID()))
			continue;
		auto body = o->getBodyModule();
		if (body && body->getHealth() < body->getMaxHealth() * (formation ? 0.87f : (isRushAI() ? 0.37f : 0.58f)))
		{
			if (pulse && o->isAirborneTarget())
				ai->aiEnter(home, CMD_FROM_AI);
			continue;
		}
		if (stealthJet)
		{
			if (!bomber || o->isAirborneTarget())
				bomber = o;
		}
		else if (ready < 32)
			flight[ready++] = o;
	}
	// The scan is held for the Bunker Buster strike on hidden tunnels, so only while that strike can fly.
	const UpgradeTemplate *bunkerBusters = TheUpgradeCenter->findUpgrade("Upgrade_AmericaBunkerBusters");
	if (stealthGla && (!TheGameLogic->followsAIRules(AI_RULES_MASS_STRIKES) ||
	                   (bomber && bunkerBusters && m_player->hasUpgradeComplete(bunkerBusters))))
		m_wingReserveUntil = now + 75 * second;
	if (pulse)
	{
		const UnsignedInt cash = m_player->getMoney()->countMoney();
		const Int goal = max((fighters + stealth + 3) / 4, saving ? 3 : (cash >= 18000 ? 6 : (cash > 6500 ? 5 : 4)));
		if (orphaned || (fields < goal && cash >= 1300 && (fields < 2 || fighters >= fields * 2 || cash >= 4500)))
			queueRushStructure(KINDOF_FS_AIRFIELD, goal);
		if (now % (5 * second) == 0 && !orphaned)
			wingSupply();
		gla = gla || rushHasKnownOpponent("GLA") || rushHasKnownOpponent("GLAStealthGeneral") ||
		      rushHasKnownOpponent("GLAToxinGeneral") || rushHasKnownOpponent("GLADemolitionGeneral");
		// Stealth Fighters only pay off against an army hidden in tunnels, and the Raptor wing comes first.
		const Bool tunnelArmy = !TheGameLogic->followsAIRules(AI_RULES_MASS_STRIKES) ||
		    (fighters >= 10 && m_tunnelUseSeen && now < m_tunnelUseSeen + 180 * second);
		const auto bunker = TheUpgradeCenter->findUpgrade("Upgrade_AmericaBunkerBusters");
		if (gla && tunnelArmy && fighters >= 4 && bunker && !m_player->hasUpgradeComplete(bunker) &&
		    !m_player->hasUpgradeInProduction(bunker) && cash >= 2000)
			buildUpgrade("Upgrade_AmericaBunkerBusters");
		const Int limit = saving ? (isRushAI() ? 8 : 6) : fields * 4;
		if (!orphaned && fighters + stealth + queued + queuedStealth < min(fields * 4, limit) &&
		    cash > (saving ? 2450u : 1000u))
		{
			const Bool wantStealth = gla && tunnelArmy && fighters >= 4 && stealth + queuedStealth < (fighters >= 11 ? 2 : 1);
			if (TheGlobalData->m_aiTrace && wantStealth)
				printf("GX_STEALTH %u %d %d\n", now, m_player->getPlayerIndex(), fighters);
			if (!wantStealth || !queueRushUnit("JetStealthFighter"))
				queueRushUnit("JetRaptor");
		}
	}
	// Reserve a single flight for a dogleg. Do not let patrol orders overwrite
	// the move or send one member of a pair in before the other reaches the turn.
	auto clearLeg = [&](const Coord3D &start, const Coord3D &end, const Object *victim) {
		for (Int i = 0; i < guns; ++i)
			if (aa[i] != victim && wingRouteUnsafe(start, end, *aa[i]->getPosition()))
				return false;
		return guns < 64;
	};
	if (m_routeTarget != INVALID_ID)
	{
		Object *target = TheGameLogic->findObjectByID(m_routeTarget);
		Bool cancel = now >= m_routeDeadline || !target || target->isEffectivelyDead() || target->isContained() ||
		    m_player->getRelationship(target->getTeam()) != ENEMIES || !maverickKnowsAbout(target, m_player->getPlayerIndex()) ||
		    TheGameLogic->isNoRushProtected(target, m_player);
		Bool together = TRUE;
		for (auto id : m_routeJet)
		{
			if (id == INVALID_ID)
				continue;
			Object *jet = TheGameLogic->findObjectByID(id);
			if (!wingFinished(jet) || jet->getControllingPlayer() != m_player || !jet->getAI())
			{
				cancel = TRUE;
				break;
			}
			const Bool nearTurn = wingDist(*jet->getPosition(), m_routeTurn) < sqr(105.0f);
			together &= nearTurn;
			if (!cancel && !clearLeg(*jet->getPosition(), nearTurn ? *target->getPosition() : m_routeTurn, nearTurn ? target : nullptr))
				cancel = TRUE;
		}
		if (cancel || together)
		{
			for (auto &id : m_routeJet)
			{
				Object *jet = TheGameLogic->findObjectByID(id);
				if (wingFinished(jet) && jet->getControllingPlayer() == m_player && jet->getAI())
				{
					if (cancel)
						jet->getAI()->aiMoveToPosition(&m_wingPocket, CMD_FROM_AI);
					else
						jet->getAI()->aiAttackObject(target, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
				}
				id = INVALID_ID;
			}
			if (TheGlobalData->m_aiTrace)
				printf("GX_ROUTE %u %d %d %d\n", now, m_player->getPlayerIndex(), int(m_routeTarget), int(!cancel));
			m_routeTarget = INVALID_ID;
		}
	}
	// Visibility changes during the approach. Only use guns seen by this player,
	// and wait for the complete scan so object iteration order cannot hide them.
	for (Int i = 0; i < raidCount; ++i)
	{
		Object *jet = raiders[i];
		auto ai = jet->getAI();
		const Object *field = ai->getCurrentVictim();
		if (!field)
			continue;
		// An interceptor can acquire a retreating jet after launch. Never
		// follow it back across the map through the opposing oil screen.
		if (TheGameLogic->usesWingRoutes() && field->isKindOf(KINDOF_AIRCRAFT) &&
		    field->isAirborneTarget() && wingDist(m_wingPocket, *field->getPosition()) > sqr(1150.0f))
		{
			ai->aiMoveToPosition(&m_wingPocket, CMD_FROM_AI);
			continue;
		}
		for (Int j = 0; j < guns; ++j)
		{
			const Coord3D &gun = *aa[j]->getPosition();
			if (formation && (aa[j] == field || isVolleyTarget(aa[j]->getID()) ||
			                  !wingRouteUnsafe(*jet->getPosition(), *field->getPosition(), gun)))
				continue;
			if (!formation && wingDist(gun, *field->getPosition()) > sqr(510.0f) &&
			    wingDist(gun, *jet->getPosition()) > sqr(390.0f))
				continue;
			if (TheGlobalData->m_aiTrace)
				printf("GX_ABORT %u %d %d %d %d\n", now, m_player->getPlayerIndex(), int(jet->getID()), int(field->getID()), int(aa[j]->getID()));
			ai->aiEnter(TheGameLogic->findObjectByID(jet->getProducerID()), CMD_FROM_AI);
			if (field->isKindOf(KINDOF_FS_AIRFIELD))
			{
				m_openRunway = INVALID_ID;
				m_lastRaid = now;
			}
			break;
		}
	}
	if (!ready)
		return;
	// Assemble over the pocket, keeping flight distances close for paired volleys.
	if (pulse)
	{
		for (Int i = 0; i <= ready; ++i)
		{
			Object *jet = i == ready ? bomber : flight[i];
			if (!jet || (!jet->getAI()->isIdle() && wingDist(*jet->getPosition(), m_wingPocket) < sqr(formation ? 210.0f : 500.0f)))
				continue;
			Coord3D patrol = m_wingPocket;
			patrol.x += ((now / (3 * second)) % 2 ? 110.0f : -110.0f);
			patrol.y += formation ? Real((i % 2) * 28 - 14) : Real((i % 4) * 28 - 42);
			jet->getAI()->aiMoveToPosition(&patrol, CMD_FROM_AI);
		}
	}
	if (now < m_wingNext || m_wingTunnel != INVALID_ID || m_wingPartner != INVALID_ID)
		return;
	// Count friendly fire missions once per sweep, including missiles that
	// are still travelling after their launch aircraft has turned home.
	ObjectID groundTargets[64];
	Int engaged = 0;
	ObjectID missions[128];
	Int missionCount = 0;
	for (Object *ally = TheGameLogic->getFirstObject(); ally && missionCount < 128; ally = ally->getNextObject())
	{
		if (ally->getControllingPlayer() != m_player && m_player->getRelationship(ally->getTeam()) != ALLIES)
			continue;
		if (tactics && engaged < 64 && ally->isKindOf(KINDOF_VEHICLE) && !ally->isKindOf(KINDOF_AIRCRAFT) &&
		    !ally->isEffectivelyDead() && !ally->isContained() && ally->getAI() && ally->getAI()->getCurrentVictim())
			groundTargets[engaged++] = ally->getAI()->getCurrentVictim()->getID();
		auto projectile = ally->getProjectileUpdateInterface();
		if (projectile)
		{
			const ObjectID victim = projectile->projectileTargetID();
			if (victim == INVALID_ID)
				continue;
			Object *launcher = TheGameLogic->findObjectByID(projectile->projectileGetLauncherID());
			if (!launcher || !launcher->isKindOf(KINDOF_AIRCRAFT) ||
			    (launcher->getAI() && launcher->getAI()->getCurrentVictim() &&
			     launcher->getAI()->getCurrentVictim()->getID() == victim))
				continue;
			missions[missionCount++] = victim;
		}
		else if (ally->isKindOf(KINDOF_AIRCRAFT) && ally->getAI() && ally->getAI()->getCurrentVictim())
			missions[missionCount++] = ally->getAI()->getCurrentVictim()->getID();
	}

	if (volleys && support && planRaptorVolley(flight, ready, aa, guns, missions, missionCount))
		return;

	Coord3D turn = {};
	Bool routed = FALSE;
	Object *best = nullptr;
	Real bestScore = 0;
	Int required = 0;
	Int assembled = 0;
	if (support)
		for (Int i = 0; i < ready; ++i)
			if (wingDist(*flight[i]->getPosition(), m_wingPocket) <= sqr(155.0f))
				++assembled;
	Bool bust = FALSE;
	const auto upgrade = TheUpgradeCenter->findUpgrade("Upgrade_AmericaBunkerBusters");
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || o->isKindOf(KINDOF_PROJECTILE) ||
		    m_player->getRelationship(o->getTeam()) != ENEMIES || !maverickKnowsAbout(o, m_player->getPlayerIndex()) ||
		    TheGameLogic->isNoRushProtected(o, m_player))
			continue;
		const Coord3D &pos = *o->getPosition();
		if (o->isKindOf(KINDOF_DRONE))
			continue;
		const Bool aircraft = o->isAirborneTarget() && o->isKindOf(KINDOF_AIRCRAFT);
		const Bool light = o->isKindOf(KINDOF_HARVESTER) || o->isKindOf(KINDOF_DOZER);
		const Bool tunnel =
		    o->isKindOf(KINDOF_STRUCTURE) && maverickTemplateHasModule(o->getTemplate(), "TunnelContain");
		const Bool antiAir = wingAA(o);
		if (support && light)
			continue;
		const Bool denyOil = support && o->isKindOf(KINDOF_TECH_BUILDING) && o->getTemplate()->getName() == "TechOilDerrick";
		const Bool production = support && o->isKindOf(KINDOF_STRUCTURE) &&
		    (o->isKindOf(KINDOF_FS_WARFACTORY) || o->isKindOf(KINDOF_FS_BARRACKS) ||
		     o->isKindOf(KINDOF_FS_SUPPLY_CENTER) || o->isKindOf(KINDOF_FS_BLACK_MARKET) ||
		     o->isKindOf(KINDOF_FS_SUPPLY_DROPZONE) || o->isKindOf(KINDOF_COMMANDCENTER));
		if (!production && !denyOil && !aircraft && !light && !antiAir && !tunnel && !o->isKindOf(KINDOF_VEHICLE) &&
		    !o->isKindOf(KINDOF_FS_AIRFIELD))
			continue;
		const Bool combo = tunnel && bomber && upgrade && m_player->hasUpgradeComplete(upgrade);
		if (tunnel && (watching || !combo))
			continue;
		const Bool urgent = wingDist(pos, m_wingPocket) < sqr(840.0f);
		// Do not chase passing jets and cargo flights across the map.
		if (coordinated && aircraft && !urgent)
			continue;
		if (TheGameLogic->usesWingRoutes() && aircraft && strstr(o->getTemplate()->getName().str(), "JetRaptor") &&
		    wingDist(pos, m_wingPocket) > sqr(450.0f))
			continue;
		if (support && aircraft && (!o->isKindOf(KINDOF_CAN_ATTACK) ||
		    (!urgent && !strstr(o->getTemplate()->getName().str(), "Helix") &&
		     !strstr(o->getTemplate()->getName().str(), "Comanche"))))
			continue;
		const Bool oil =
		    wingDist(pos, Coord3D{3020, 340, 0}) < sqr(680.0f) || wingDist(pos, Coord3D{300, 3160, 0}) < sqr(680.0f);
		if (TheGameLogic->isNoRushActive() && !urgent && !oil && !aircraft)
			continue;
		const AsciiString unitName = o->getTemplate()->getName();
		const Bool heavy = formation && o->isKindOf(KINDOF_VEHICLE) &&
		    (strstr(unitName.str(), "Overlord") || strstr(unitName.str(), "Emperor"));
		const Bool tank = formation && !heavy && !antiAir && o->isKindOf(KINDOF_VEHICLE) &&
		    (strstr(unitName.str(), "BattleMaster") || strstr(unitName.str(), "Battlemaster") ||
		     strstr(unitName.str(), "Crusader") || strstr(unitName.str(), "Paladin") ||
		     strstr(unitName.str(), "Scorpion") || strstr(unitName.str(), "Marauder") ||
		     strstr(unitName.str(), "DragonTank") || strstr(unitName.str(), "TankDragon"));
		Int need = (light || aircraft || tank) ? 1 : ((production || o->isKindOf(KINDOF_FS_AIRFIELD)) ? 4 : 2);
		auto body = o->getBodyModule();
		if (!support && !combo && body && body->getHealth() < 0.45f * body->getMaxHealth())
			need = 1;
		if (!support && antiAir && o->getVeterancyLevel() >= LEVEL_ELITE && need > 1)
			++need;
		Int inbound = 0;
		for (Int i = 0; i < missionCount; ++i)
			if (missions[i] == o->getID())
				++inbound;
		if (inbound && (combo || support))
			continue;
		need -= inbound;
		if (need < 1 || need > ready)
			continue;
		const Bool raid = coordinated && (production || o->isKindOf(KINDOF_FS_AIRFIELD));
		Int danger = 0;
		const Real length = max(1.0f, wingDist(pos, m_wingPocket));
		for (Int i = 0; i < guns; ++i)
		{
			if (aa[i] == o)
				continue;
			const Coord3D &gun = *aa[i]->getPosition();
			if (formation)
			{
				if (wingRouteUnsafe(m_wingPocket, pos, gun))
					++danger;
				continue;
			}
			const Real t = max(0.0f, min(1.0f, ((gun.x - m_wingPocket.x) * (pos.x - m_wingPocket.x) +
			                                    (gun.y - m_wingPocket.y) * (pos.y - m_wingPocket.y)) /
			                                       length));
			Coord3D approach = m_wingPocket;
			approach.x += t * (pos.x - m_wingPocket.x);
			approach.y += t * (pos.y - m_wingPocket.y);
			if (wingDist(approach, gun) < sqr(raid ? 460.0f : (denyOil ? 410.0f : 255.0f)))
				++danger;
		}
		// A scout can reveal an exposed airfield before the fourth jet assembles.
		// Recheck the entire corridor on launch and do not repeat raids continuously.
		const Bool runway = tactics && o->isKindOf(KINDOF_FS_AIRFIELD);
		if (raid)
		{
			const Bool visible = o->getShroudedStatus(m_player->getPlayerIndex()) <= OBJECTSHROUD_PARTIAL_CLEAR;
			if (danger || guns == 64)
			{
				if (runway && m_openRunway == o->getID())
					m_openRunway = INVALID_ID;
				continue;
			}
			if (runway && visible)
			{
				m_openRunway = o->getID();
				m_runwaySeen = now;
			}
			if ((!visible && !(runway && m_openRunway == o->getID() && now - m_runwaySeen <= 12 * second)) ||
			    ready < (runway ? 6 : 8) || assembled < 4 || (tactics && m_lastRaid && now - m_lastRaid < 30 * second))
				continue;
		}
		if (production && (danger || ready < 6))
			continue;
		if (denyOil && (!oil || danger || assembled < 2 || guns == 64 || ready < 4 ||
		                o->getShroudedStatus(m_player->getPlayerIndex()) > OBJECTSHROUD_PARTIAL_CLEAR ||
		                !wingOilBlocked(m_player, o)))
			continue;
		Coord3D candidate = {};
		Bool bypass = FALSE;
		if (TheGameLogic->usesWingRoutes() && danger && need <= 2 && !combo && !aircraft && !denyOil &&
		    m_routeTarget == INVALID_ID && assembled >= need && guns < 64)
		{
			// Test both flanks of the direct course, shortest safe detour first.
			const Real range = WWMath::Sqrtf(length);
			const Real dx = (pos.x - m_wingPocket.x) / range, dy = (pos.y - m_wingPocket.y) / range;
			for (Real lateral : {420.0f, -420.0f, 690.0f, -690.0f, 950.0f, -950.0f})
			{
				candidate = Coord3D{m_wingPocket.x + dx * range * 0.55f - dy * lateral,
				                    m_wingPocket.y + dy * range * 0.55f + dx * lateral, 0};
				if (candidate.x < 100 || candidate.y < 100 || candidate.x > 3400 || candidate.y > 3400 ||
				    !clearLeg(m_wingPocket, candidate, nullptr) || !clearLeg(candidate, pos, o))
					continue;
				danger = 0;
				bypass = TRUE;
				break;
			}
		}
		if (o->getID() == m_routeTarget || (formation && (danger || guns == 64 || assembled < need)))
			continue;
		const Bool suppress = !formation && support && antiAir && ready >= 4;
		if (!urgent && danger > (suppress ? 4 : (isRushAI() ? 2 : 1)))
			continue;
		Int supporting = 0;
		for (Int j = 0; j < engaged; ++j)
			if (groundTargets[j] == o->getID())
				++supporting;
		const Real score = (heavy ? 240 : tank ? 152 : 0) + (supporting ? (antiAir ? 85 : 45) : 0) + (suppress ? 50 : 0) + (urgent ? 140 : 0) + (oil && !denyOil ? 50 : 0) +
		                   (runway     ? 70
		                    : raid     ? 29
		                    : combo      ? 105
		                    : aircraft ? 95
		                    : antiAir  ? 80
		                    : production ? 32
		                    : light    ? 55
		                               : 35) -
		                   danger * 24 - WWMath::Sqrt(length) * 0.009f;
		if (score <= bestScore || flight[0]->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, o, CMD_FROM_AI) <
		                              ATTACKRESULT_POSSIBLE_AFTER_MOVING)
			continue;
		best = o;
		bestScore = score;
		routed = bypass;
		turn = candidate;
		required = need;
		bust = combo;
	}
	if (!best)
		return;
	if (formation)
	{
		Int staged = 0;
		for (Int i = 0; i < ready; ++i)
		{
			Object *jet = flight[i];
			if (!jet->isAirborneTarget() || wingDist(*jet->getPosition(), m_wingPocket) > sqr(155.0f))
				continue;
			Bool safe = TRUE;
			for (Int j = 0; j < guns; ++j)
				if ((routed || aa[j] != best) && wingRouteUnsafe(*jet->getPosition(), routed ? turn : *best->getPosition(), *aa[j]->getPosition()))
					safe = FALSE;
			if (safe)
				flight[staged++] = jet;
		}
		if (staged < required)
			return;
		ready = staged;
	}
	if (bust)
	{
		if (bomber->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, best, CMD_FROM_AI) <
		    ATTACKRESULT_POSSIBLE_AFTER_MOVING)
			return;
		bomber->getAI()->aiAttackObject(best, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
		m_wingTunnel = best->getID();
		m_wingBomber = bomber->getID();
		if (best->getControllingPlayer()->getSide() == "GLAStealthGeneral" ||
			best->testStatus(OBJECT_STATUS_STEALTHED))
		{
			m_wingScanPos = *best->getPosition();
			m_wingScanTarget = best->getID();
			m_wingScanUntil = now + 18 * second;
		}
		// Bunker Busters eject the garrison roughly two seconds after
		// contact. Pair nearby jets so their salvos overlap that window.
		m_wingImpact = now + 2 * second;
		for (Int i = 0; i < 2; ++i)
		{
			Int pick = i;
			for (Int j = i + 1; j < ready; ++j)
			{
				if (wingDist(*flight[j]->getPosition(), *bomber->getPosition()) <
				    wingDist(*flight[pick]->getPosition(), *bomber->getPosition()))
					pick = j;
			}
			Object *escort = flight[pick];
			flight[pick] = flight[i];
			flight[i] = escort;
			m_wingGuard[i] = escort->getID();
		}
		// When the pair starts well ahead of or behind the leader, allow
		// one second of travel correction at normal speed (175 units/s).
		const Coord3D &exitPos = *best->getPosition();
		const Real gap = WWMath::Sqrtf(wingDist(*bomber->getPosition(),exitPos)) -
			0.5f * (WWMath::Sqrtf(wingDist(*flight[0]->getPosition(),exitPos)) +
			WWMath::Sqrtf(wingDist(*flight[1]->getPosition(),exitPos)));
		if (WWMath::Fabs(gap) > 175.0f)
			m_wingImpact = now + (gap > 0 ? 3 : 1) * second;
		m_strategy = "Bunker Busters";
		return;
	}
	// Prefer two jets already in formation. A distant wingman can arrive after
	// the first plane has taken the full volley from a Quad or Gatling.
	if (support && required == 2)
	{
		const Bool oilStrike = best->isKindOf(KINDOF_TECH_BUILDING);
		Real distance[32];
		Int first = -1, secondJet = -1;
		Real cost = 0;
		for (Int i = 0; i < ready; ++i)
		{
			distance[i] = -1;
			// The oil route was checked from the pocket with a 155-unit margin.
			if (oilStrike && wingDist(*flight[i]->getPosition(), m_wingPocket) > sqr(155.0f))
				continue;
			if (flight[i]->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, best, CMD_FROM_AI) <
			    ATTACKRESULT_POSSIBLE_AFTER_MOVING)
				continue;
			distance[i] = WWMath::Sqrtf(wingDist(*flight[i]->getPosition(), *best->getPosition()));
			for (Int j = 0; j < i; ++j)
			{
				if (distance[j] < 0)
					continue;
				const Real shorter = min(distance[i], distance[j]);
				const Real longer = max(distance[i], distance[j]);
				const Real penalty = flight[i]->isAirborneTarget() == flight[j]->isAirborneTarget() ? 0.0f : 450.0f;
				const Real separation = coordinated ? WWMath::Sqrtf(wingDist(*flight[i]->getPosition(), *flight[j]->getPosition())) : 0;
				if (formation && (separation > 108.0f || longer - shorter > 45.0f))
					continue;
				const Real value = longer + (coordinated ? 5.0f : 3.0f) * (longer - shorter) + penalty +
				                   separation + (coordinated && !flight[i]->isAirborneTarget() ? 600.0f : 0.0f);
				if (first < 0 || value < cost)
				{
					first = j;
					secondJet = i;
					cost = value;
				}
			}
		}
		if (first < 0)
		{
			if (formation && ready >= 2)
			{
				Coord3D rendezvous = m_wingPocket;
				rendezvous.x += (now / (3 * second)) % 2 ? 95.0f : -95.0f;
				for (Int i = 0; i < 2; ++i)
					flight[i]->getAI()->aiMoveToPosition(&rendezvous, CMD_FROM_AI);
			}
			return;
		}
		flight[0] = flight[first];
		flight[1] = flight[secondJet];
		ready = 2;
	}
	if (routed)
	{
		m_routeTurn = turn;
		m_routeTarget = best->getID();
		m_routeDeadline = now + 19 * second;
		for (Int i = 0; i < required; ++i)
		{
			m_routeJet[i] = flight[i]->getID();
			flight[i]->getAI()->aiMoveToPosition(&m_routeTurn, CMD_FROM_AI);
		}
		m_wingNext = now + second;
		return;
	}
	if (coordinated && required == 4)
	{
		Int staged = 0;
		for (Int i = 0; i < ready; ++i)
			if (wingDist(*flight[i]->getPosition(), m_wingPocket) <= sqr(155.0f))
				flight[staged++] = flight[i];
		if (staged < required)
			return;
		ready = staged;
	}
	for (Int i = 0; i < required; ++i)
	{
		Int pick = i;
		for (Int j = i + 1; j < ready; ++j)
			if (wingDist(*flight[j]->getPosition(), *best->getPosition()) <
			    wingDist(*flight[pick]->getPosition(), *best->getPosition()))
				pick = j;
		Object *jet = flight[pick];
		flight[pick] = flight[i];
		flight[i] = jet;
		if (i == 1 && required == 2 && jet->isAirborneTarget() && flight[0]->isAirborneTarget())
		{
			const Real delta = WWMath::Sqrtf(wingDist(*jet->getPosition(), *best->getPosition())) -
			                   WWMath::Sqrtf(wingDist(*flight[0]->getPosition(), *best->getPosition()));
			if (!formation && delta > 35.0f)
			{
				m_wingPartner = flight[0]->getID();
				m_wingTarget = best->getID();
				m_wingLaunch = now + UnsignedInt(second * min(1.6f, delta / 175.0f));
			}
		}
		if (i == 0 && required == 2)
			continue;
		jet->getAI()->aiAttackObject(best, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
	}
	if (required == 2 && m_wingPartner == INVALID_ID)
		flight[0]->getAI()->aiAttackObject(best, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
	if (tactics && required == 4)
		m_lastRaid = now;
	if (TheGlobalData->m_aiTrace)
	{
		Int supporting = 0;
		for (Int j = 0; j < engaged; ++j)
			if (groundTargets[j] == best->getID())
				++supporting;
		printf("GX_ORDER %u %d %d %s %d %d\n", now, m_player->getPlayerIndex(), int(best->getID()),
		       best->getTemplate()->getName().str(), required, supporting);
	}
	// Give both aircraft time to adopt the order before another target sweep.
	m_wingNext = now + (TheGameLogic->usesWingRoutes() && required <= 2 ? second * 3 / 5 : coordinated ? (required == 4 ? 8 * second : 2 * second) :
	                    support && (required == 2 || ready >= 4) ? second / 2 : (isRushAI() ? second : 2 * second));
	m_strategy = "Raptor strike";
}

static Bool isSneakAttackTunnel(const Object *obj)
{
	return strstr(obj->getTemplate()->getName().str(), "SneakAttack") != nullptr;
}

static Object *nearestEnemyStructure(const Player *player, const Coord3D &pos, Real range)
{
	Object *nearest = nullptr;
	Real nearestDistance = sqr(range);
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (!o->isKindOf(KINDOF_STRUCTURE) || o->isEffectivelyDead() || player->getRelationship(o->getTeam()) != ENEMIES ||
		    !maverickKnowsAbout(o, player->getPlayerIndex()))
			continue;
		const Real distance = wingDist(*o->getPosition(), pos);
		if (distance < nearestDistance)
		{
			nearest = o;
			nearestDistance = distance;
		}
	}
	return nearest;
}

Bool AIPlayer::digTunnelNear(Object *worker, const ThingTemplate *tunnel, const Coord3D &center)
{
	if (m_player->getMoney()->countMoney() < tunnel->calcCostToBuild(m_player))
		return FALSE;
	const Real angle = tunnel->getPlacementViewAngle();
	for (Real distance = 60.0f; distance <= 240.0f; distance += 30.0f)
	{
		for (Int step = 0; step < 8; ++step)
		{
			Coord3D pos = center;
			pos.x += distance * Cos(step * PI / 4);
			pos.y += distance * Sin(step * PI / 4);
			pos.z = TheTerrainLogic->getGroundHeight(pos.x, pos.y);
			if (TheBuildAssistant->isLocationLegalToBuild(&pos, tunnel, angle,
			        BuildAssistant::CLEAR_PATH | BuildAssistant::TERRAIN_RESTRICTIONS | BuildAssistant::NO_OBJECT_OVERLAP,
			        worker, m_player) != LBC_OK)
				continue;
			TheTerrainVisual->removeAllBibs();
			return TheBuildAssistant->buildObjectNow(worker, tunnel, &pos, angle, m_player) != nullptr;
		}
	}
	TheTerrainVisual->removeAllBibs();
	return FALSE;
}

void AIPlayer::fireSneakAttack(SpecialPowerModuleInterface *power)
{
	const Player *enemy = m_player->getCurrentEnemy();
	const SpecialPowerTemplate *sneakAttack = power->getSpecialPowerTemplate();
	const ThingTemplate *exitType = power->getReferenceThingTemplate();
	Coord3D location;
	if (!enemy || !exitType ||
	    !m_player->computeSuperweaponTarget(sneakAttack, &location, enemy->getPlayerIndex(), max(50.0f, sneakAttack->getRadiusCursorRadius())) ||
	    !m_player->calcClosestConstructionZoneLocation(exitType, &location) || location.lengthSqr() <= 0.0f)
		return;
	if (TheGlobalData->m_aiTrace)
		printf("GX_SNEAK_FIRE %u %d %d\n", TheGameLogic->getFrame(), m_player->getPlayerIndex(), m_player->getTunnelSystem()->getContainCount());
	power->doSpecialPowerAtLocation(&location, INVALID_ANGLE, COMMAND_FIRED_BY_SCRIPT);
	// Keep the load for the new exit instead of the old raid.
	m_sneakOrders = TheGameLogic->getFrame() + 15 * LOGICFRAMES_PER_SECOND;
}

// Build cost of the armed units and defenses near a point, own or known enemy ones.
Int AIPlayer::armedValueNear(const Coord3D &pos, Real range, Bool own) const
{
	Int value = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || !o->isKindOf(KINDOF_CAN_ATTACK) || o->isKindOf(KINDOF_AIRCRAFT) ||
		    wingDist(*o->getPosition(), pos) > sqr(range))
			continue;
		if (own ? o->getControllingPlayer() != m_player || o->isKindOf(KINDOF_STRUCTURE) :
		          m_player->getRelationship(o->getTeam()) != ENEMIES || !maverickKnowsAbout(o, m_player->getPlayerIndex()))
			continue;
		value += o->getTemplate()->calcCostToBuild(m_player);
	}
	return value;
}

// Keep sending units through while the far tunnel stands and the fight around it is not lost.
Bool AIPlayer::sneakFrontHolds(const Object *front) const
{
	const BodyModuleInterface *body = front->getBodyModule();
	if (body && body->getHealth() < 0.4f * body->getMaxHealth())
		return FALSE;
	if (!nearestEnemyStructure(m_player, *front->getPosition(), 1400.0f))
		return FALSE;
	Int own = armedValueNear(*front->getPosition(), 450.0f, TRUE);
	for (const Object *passenger : *m_player->getTunnelSystem()->getContainedItemsList())
		own += passenger->getTemplate()->calcCostToBuild(m_player);
	return armedValueNear(*front->getPosition(), 450.0f, FALSE) * 2 <= own * 3;
}

// Raiders take separate targets, aircraft and working supply units first, so one bomb cannot catch them all.
void AIPlayer::raidFromTunnel(const Object *front, const ThingTemplate *tunnelType)
{
	constexpr Int maxTargets = 24;
	const Coord3D &at = *front->getPosition();
	Object *targets[maxTargets];
	Int rank[maxTargets], assigned[maxTargets];
	Real distance[maxTargets];
	Int count = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || o->isKindOf(KINDOF_PROJECTILE) || o->isKindOf(KINDOF_DRONE) ||
		    m_player->getRelationship(o->getTeam()) != ENEMIES || !maverickKnowsAbout(o, m_player->getPlayerIndex()))
			continue;
		const Real d = wingDist(*o->getPosition(), at);
		if (d > sqr(1100.0f))
			continue;
		Int r = 0;
		if (o->isKindOf(KINDOF_AIRCRAFT))
			r = 3;
		else if (o->isKindOf(KINDOF_HARVESTER) && o->getAI() && !o->getAI()->isIdle())
			r = 2;
		else if (o->isKindOf(KINDOF_STRUCTURE))
			r = 1;
		if (!r)
			continue;
		Int i = count < maxTargets ? count++ : maxTargets;
		for (; i > 0 && (rank[i - 1] < r || (rank[i - 1] == r && distance[i - 1] > d)); --i)
		{
			if (i < maxTargets)
			{
				targets[i] = targets[i - 1];
				rank[i] = rank[i - 1];
				distance[i] = distance[i - 1];
			}
		}
		if (i < maxTargets)
		{
			targets[i] = o;
			rank[i] = r;
			distance[i] = d;
		}
	}
	for (Int i = 0; i < count; ++i)
		assigned[i] = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || !o->getAI() || o->isContained())
			continue;
		const Object *goal = o->getAI()->getGoalObject();
		for (Int i = 0; goal && i < count; ++i)
			if (targets[i] == goal)
				++assigned[i];
	}

	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || o->isEffectivelyDead() || o->isContained() || !o->getAI() ||
		    o->isKindOf(KINDOF_STRUCTURE) || o->isKindOf(KINDOF_AIRCRAFT))
			continue;
		const Real d = wingDist(*o->getPosition(), at);
		// The base builder claims idle workers, so the one that came through digs before it is sent home.
		if (o->isKindOf(KINDOF_DOZER))
		{
			if (!m_sneakWorkerDug && tunnelType && d < sqr(320.0f))
			{
				m_sneakWorkerDug = digTunnelNear(o, tunnelType, *o->getPosition());
				if (TheGlobalData->m_aiTrace)
					printf("GX_SNEAK_DIG %u %d %d\n", TheGameLogic->getFrame(), m_player->getPlayerIndex(), int(m_sneakWorkerDug));
			}
			continue;
		}
		if (!o->isKindOf(KINDOF_CAN_ATTACK) || !o->getAI()->isIdle() || d > sqr(600.0f))
			continue;
		Int best = -1;
		for (Int i = 0; i < count; ++i)
		{
			// Jets in flight outrun the raiders unless they pass close by.
			if (assigned[i] >= (rank[i] > 1 ? 2 : 3) ||
			    (targets[i]->isAirborneTarget() && wingDist(*targets[i]->getPosition(), *o->getPosition()) > sqr(300.0f)) ||
			    o->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, targets[i], CMD_FROM_AI) < ATTACKRESULT_POSSIBLE_AFTER_MOVING)
				continue;
			if (best < 0 || rank[i] > rank[best] || (rank[i] == rank[best] && assigned[i] < assigned[best]))
				best = i;
		}
		if (best < 0)
		{
			for (Int i = 0; i < count; ++i)
				if (rank[i] == 1 && (best < 0 || assigned[i] < assigned[best]))
					best = i;
			if (best < 0)
				continue;
		}
		++assigned[best];
		if (TheGlobalData->m_aiTrace)
			printf("GX_RAID %u %d %d %d %d %s\n", TheGameLogic->getFrame(), m_player->getPlayerIndex(), int(o->getID()),
			       int(targets[best]->getID()), rank[best], targets[best]->getTemplate()->getName().str());
		if (rank[best] > 1)
			o->getAI()->aiAttackObject(targets[best], NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
		else
			o->getAI()->aiAttackMoveToPosition(targets[best]->getPosition(), NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
	}
}

// Fill the tunnels before the Sneak Attack opens, empty them at the new exit at once and keep the raid supplied.
void AIPlayer::prepareSneakAttack()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	const UnsignedInt second = LOGICFRAMES_PER_SECOND;
	TunnelTracker *tunnels = m_player->getTunnelSystem();
	m_sneakLoading = FALSE;
	if (!tunnels)
		return;

	SpecialPowerModuleInterface *sneakAttack = nullptr;
	Object *entrance = nullptr, *exit = nullptr, *front = nullptr;
	const ThingTemplate *tunnelType = nullptr;
	Int workers = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || !wingFinished(o))
			continue;
		if (o->isKindOf(KINDOF_DOZER))
			++workers;
		SpecialPowerModuleInterface *power = o->findSpecialPowerModuleInterface(SPECIAL_SNEAK_ATTACK);
		if (power && power->isReady())
			sneakAttack = power;
		if (!o->isKindOf(KINDOF_STRUCTURE) || !o->getContain() || !o->getContain()->isTunnelContain())
			continue;
		const Bool sneak = isSneakAttackTunnel(o);
		if (sneak && o->getID() > m_sneakExit)
			exit = o;
		if (!sneak)
		{
			tunnelType = o->getTemplate();
			if (!entrance || wingDist(*o->getPosition(), m_baseCenter) < wingDist(*entrance->getPosition(), m_baseCenter))
				entrance = o;
		}
		// The raid goes on through the tunnel dug beside the exit once the exit falls.
		if (m_sneakExit != INVALID_ID && wingDist(*o->getPosition(), m_sneakFront) < sqr(400.0f) && (!front || sneak))
			front = o;
	}

	if (exit)
	{
		m_sneakExit = exit->getID();
		m_sneakFront = *exit->getPosition();
		m_sneakOrders = now + second;
		m_sneakWave = now;
		m_sneakWorkerDug = FALSE;
		m_sneakLoadStart = 0;
		if (TheGlobalData->m_aiTrace)
			printf("GX_SNEAK_EXIT %u %d %d\n", now, m_player->getPlayerIndex(), tunnels->getContainCount());
		exit->getContain()->orderAllPassengersToExit(CMD_FROM_AI, FALSE);
		m_strategy = "Sneak attack";
		return;
	}

	const Int capacity = tunnels->getContainMax();
	Int loaded = tunnels->getContainCount();
	auto load = [&](Bool withWorker) {
		Bool hasWorker = FALSE;
		for (const Object *passenger : *tunnels->getContainedItemsList())
			hasWorker |= passenger->isKindOf(KINDOF_DOZER);
		Object *units[64];
		Int count = 0;
		Object *worker = nullptr;
		for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() != m_player || o->isEffectivelyDead() || o->isContained() || !o->getAI())
				continue;
			const Object *destination = o->getAI()->getEnterTarget();
			if (destination && destination->getContain() && destination->getContain()->isTunnelContain())
			{
				++loaded;
				hasWorker |= o->isKindOf(KINDOF_DOZER);
				continue;
			}
			if (!o->getAI()->isIdle() || !isInOwnBase(o->getPosition()) || !tunnels->isValidContainerFor(o, FALSE))
				continue;
			if (o->isKindOf(KINDOF_DOZER))
			{
				if (!worker)
					worker = o;
			}
			else if (count < 64 && o->isKindOf(KINDOF_CAN_ATTACK) && !o->isKindOf(KINDOF_HARVESTER) &&
			         !o->isKindOf(KINDOF_AIRCRAFT) && !o->isKindOf(KINDOF_STRUCTURE))
			{
				Int at = count++;
				const Int cost = o->getTemplate()->calcCostToBuild(m_player);
				for (; at > 0 && units[at - 1]->getTemplate()->calcCostToBuild(m_player) < cost; --at)
					units[at] = units[at - 1];
				units[at] = o;
			}
		}
		if (withWorker && worker && !hasWorker && workers >= 3 && loaded < capacity && tunnelType &&
		    m_player->getMoney()->countMoney() >= tunnelType->calcCostToBuild(m_player))
		{
			worker->getAI()->aiEnter(entrance, CMD_FROM_AI);
			++loaded;
		}
		for (Int i = 0; i < count && loaded < capacity; ++i, ++loaded)
			units[i]->getAI()->aiEnter(entrance, CMD_FROM_AI);
	};

	if (front && now >= m_sneakOrders)
	{
		raidFromTunnel(front, tunnelType);
		// A ready Sneak Attack gets the next load instead.
		if (entrance && !sneakAttack && sneakFrontHolds(front))
		{
			if (loaded >= 4 || (loaded && now >= m_sneakWave + 20 * second))
			{
				if (TheGlobalData->m_aiTrace)
					printf("GX_SNEAK_WAVE %u %d %d\n", now, m_player->getPlayerIndex(), loaded);
				front->getContain()->orderAllPassengersToExit(CMD_FROM_AI, FALSE);
				m_sneakWave = now;
			}
			load(FALSE);
			m_strategy = "Sneak attack reinforcements";
			return;
		}
	}

	if (!sneakAttack || !entrance)
	{
		m_sneakLoadStart = 0;
		return;
	}
	if (!m_sneakLoadStart)
		m_sneakLoadStart = now;
	const UnsignedInt waited = now - m_sneakLoadStart;
	const Bool manned = loaded >= capacity || (waited > 60 * second && loaded * 2 >= capacity);
	if (manned)
		fireSneakAttack(sneakAttack);
	if (manned || waited > 120 * second)
		return;
	m_sneakLoading = TRUE;
	load(TRUE);
	m_strategy = "Loading sneak attack";
}

static Bool isOilDerrick(const Object *obj)
{
	return obj->isKindOf(KINDOF_TECH_BUILDING) && obj->getTemplate()->getName() == "TechOilDerrick";
}

Bool AIPlayer::playsOil() const
{
	return TheGameLogic->followsAIRules(AI_RULES_MASS_STRIKES) && isMaverickAI() && m_wingRole != WingFlank &&
	    m_player->getSide().startsWith("GLA");
}

// Closer to our start than to any enemy start.
Bool AIPlayer::isOnOwnSide(const Coord3D &pos) const
{
	const Real own = wingDist(pos, m_baseCenter);
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *p = ThePlayerList->getNthPlayer(i);
		Coord3D start;
		if (p != m_player && p->isPlayableSide() && p->isPlayerActive() &&
		    m_player->getRelationship(p->getDefaultTeam()) == ENEMIES &&
		    maverickStartPositionLoc(p->getMpStartIndex(), &start) && wingDist(pos, start) < own)
			return FALSE;
	}
	return TRUE;
}

// Take the derricks on our side early, one capturer each, like a GLA player sending Rebels out at the start.
void AIPlayer::captureOil()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	if (now % (2 * LOGICFRAMES_PER_SECOND) != 0)
		return;
	Object *targets[maxOilCapturers];
	Real distance[maxOilCapturers];
	Int count = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || !isOilDerrick(o) || o->getControllingPlayer() == m_player ||
		    m_player->getRelationship(o->getTeam()) == ALLIES)
			continue;
		const Coord3D &pos = *o->getPosition();
		const Real d = wingDist(pos, m_baseCenter);
		if (d > sqr(2200.0f) || !isOnOwnSide(pos) || armedValueNear(pos, 350.0f, FALSE) > 0)
			continue;
		Int i = count < maxOilCapturers ? count++ : maxOilCapturers;
		for (; i > 0 && distance[i - 1] > d; --i)
		{
			if (i < maxOilCapturers)
			{
				targets[i] = targets[i - 1];
				distance[i] = distance[i - 1];
			}
		}
		if (i < maxOilCapturers)
		{
			targets[i] = o;
			distance[i] = d;
		}
	}

	Object *capturers[maxOilCapturers];
	Int ready = 0;
	for (Int s = 0; s < maxOilCapturers; ++s)
	{
		Object *c = TheGameLogic->findObjectByID(m_oilCapturers[s]);
		if (!c || c->isEffectivelyDead() || c->getControllingPlayer() != m_player)
			m_oilCapturers[s] = INVALID_ID;
		else
			capturers[ready++] = c;
	}
	for (Object *o = TheGameLogic->getFirstObject(); o && ready < count; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || o->isEffectivelyDead() || o->isContained() || !o->getAI() ||
		    !o->getAI()->isIdle() || o->getID() == m_capturerID || isOilCapturer(o->getID()) ||
		    !o->findSpecialPowerModuleInterface(SPECIAL_INFANTRY_CAPTURE_BUILDING))
			continue;
		for (Int s = 0; s < maxOilCapturers; ++s)
		{
			if (m_oilCapturers[s] == INVALID_ID)
			{
				m_oilCapturers[s] = o->getID();
				capturers[ready++] = o;
				break;
			}
		}
	}
	if (ready < count && now >= m_oilRecruited + 15 * LOGICFRAMES_PER_SECOND)
	{
		const Bool canBuildUnits = m_player->getCanBuildUnits();
		m_player->setCanBuildUnits(true);
		const ThingTemplate *capturerType = cheapestCapturerTemplate();
		if (capturerType && m_player->getMoney()->countMoney() >= 2 * (UnsignedInt)capturerType->calcCostToBuild(m_player) &&
		    queueMaverickDefaultTeamUnit(capturerType))
			m_oilRecruited = now;
		m_player->setCanBuildUnits(canBuildUnits);
	}
	if (!count || !ready)
		return;

	static const AsciiString captureUpgradeName("Upgrade_InfantryCaptureBuilding");
	const UpgradeTemplate *captureUpgrade = TheUpgradeCenter->findUpgrade(captureUpgradeName);
	SpecialPowerModuleInterface *power = capturers[0]->findSpecialPowerModuleInterface(SPECIAL_INFANTRY_CAPTURE_BUILDING);
	if (power && captureUpgrade && power->getPercentReady() < 1.0f && !m_player->hasUpgradeComplete(captureUpgrade))
		buildUpgrade(captureUpgradeName);

	// Each derrick, nearest first, takes the nearest capturer still without a derrick.
	Bool busy[maxOilCapturers] = {};
	for (Int t = 0; t < count; ++t)
	{
		Int pick = -1;
		for (Int c = 0; c < ready; ++c)
		{
			if (!busy[c] && (pick < 0 || wingDist(*capturers[c]->getPosition(), *targets[t]->getPosition()) <
			                                 wingDist(*capturers[pick]->getPosition(), *targets[t]->getPosition())))
				pick = c;
		}
		if (pick < 0)
			return;
		busy[pick] = TRUE;
		Object *capturer = capturers[pick];
		AIUpdateInterface *ai = capturer->getAI();
		const SpecialAbilityUpdate *ability = capturer->findSpecialAbilityUpdate(SPECIAL_INFANTRY_CAPTURE_BUILDING);
		if (capturer->testStatus(OBJECT_STATUS_IS_USING_ABILITY) || (ability && ability->isActive()) ||
		    (ai->getGoalObject() == targets[t] && ai->isMoving()))
			continue;
		SpecialPowerModuleInterface *capture = capturer->findSpecialPowerModuleInterface(SPECIAL_INFANTRY_CAPTURE_BUILDING);
		if (capture && capture->getPercentReady() >= 1.0f && TheActionManager->canCaptureBuilding(capturer, targets[t], CMD_FROM_AI))
		{
			if (TheGlobalData->m_aiTrace)
				printf("GX_OIL_CAPTURE %u %d %d\n", now, m_player->getPlayerIndex(), int(targets[t]->getID()));
			capture->doSpecialPowerAtObject(targets[t], 0);
		}
		else if (wingDist(*capturer->getPosition(), *targets[t]->getPosition()) > sqr(150.0f))
			ai->aiMoveToObject(targets[t], CMD_FROM_AI);
	}
	m_strategy = "Taking oil";
}

Bool AIPlayer::isOilCapturer(ObjectID id) const
{
	for (ObjectID capturer : m_oilCapturers)
		if (capturer != INVALID_ID && capturer == id)
			return TRUE;
	return FALSE;
}

// A tunnel beside each held derrick cluster guards it and links it to the network.
void AIPlayer::digOilTunnels()
{
	if (TheGameLogic->getFrame() % (3 * LOGICFRAMES_PER_SECOND) != 0 || m_player->getMoney()->countMoney() < 1300)
		return;
	Coord3D tunnels[16];
	Int count = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == m_player && !o->isEffectivelyDead() && o->isKindOf(KINDOF_STRUCTURE) &&
		    o->getContain() && o->getContain()->isTunnelContain() && !isSneakAttackTunnel(o))
		{
			if (count == 16)
				return;
			tunnels[count++] = *o->getPosition();
		}
	}
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || o->isEffectivelyDead() || !isOilDerrick(o))
			continue;
		const Coord3D &pos = *o->getPosition();
		Bool covered = FALSE;
		for (Int i = 0; i < count && !covered; ++i)
			covered = wingDist(tunnels[i], pos) < sqr(350.0f);
		if (covered || armedValueNear(pos, 400.0f, FALSE) > 0)
			continue;
		Object *worker = findDozer(&pos);
		if (!worker)
			return;
		const CommandSet *set = TheControlBar->findCommandSet(worker->getCommandSetString());
		for (Int i = 0; set && i < MAX_COMMANDS_PER_SET; ++i)
		{
			const CommandButton *button = set->getCommandButton(i);
			const ThingTemplate *structure = button ? button->getThingTemplate() : nullptr;
			if (structure && button->getCommandType() == GUI_COMMAND_DOZER_CONSTRUCT &&
			    maverickTemplateHasModule(structure, "TunnelContain") &&
			    TheBuildAssistant->canMakeUnit(worker, structure) == CANMAKE_OK)
			{
				if (digTunnelNear(worker, structure, pos))
				{
					if (TheGlobalData->m_aiTrace)
						printf("GX_OIL_TUNNEL %u %d %d\n", TheGameLogic->getFrame(), m_player->getPlayerIndex(), int(o->getID()));
					m_strategy = "Tunnel at oil";
				}
				return;
			}
		}
		return;
	}
}

void AIPlayer::updateWing()
{
	if (!TheGameLogic->usesWingStrategy() || !isMaverickAI() || !m_baseCenterSet)
		return;
	const auto now = TheGameLogic->getFrame();
	if (!now || now % (LOGICFRAMES_PER_SECOND / 5) != 0)
		return;
	if (!m_wingRole)
		assignWing();
	if (m_wingRole == WingPocket)
		wingSorties();
	if (m_wingRole == WingFlank && now % (2 * LOGICFRAMES_PER_SECOND) == 0)
		wingFlank();
}

static void rushUseRaptor(Object *raptor, const Player *player)
{
	AIUpdateInterface *ai = raptor->getAI();
	const Weapon *weapon = raptor->getCurrentWeapon();
	if (!ai || !weapon || !ai->isIdle() || weapon->getRemainingAmmo() == 0)
		return;

	Object *target = nullptr;
	Real targetScore = 0.0f;
	const Coord3D &position = *raptor->getPosition();
	for (Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject())
	{
		if (enemy->isEffectivelyDead() || enemy->isContained() || !enemy->isKindOf(KINDOF_AIRCRAFT) ||
			player->getRelationship(enemy->getTeam()) != ENEMIES || !maverickKnowsAbout(enemy, player->getPlayerIndex()) ||
			raptor->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, enemy, CMD_FROM_AI) < ATTACKRESULT_POSSIBLE_AFTER_MOVING)
			continue;
		const Coord3D &other = *enemy->getPosition();
		const Real score = sqr(position.x - other.x) + sqr(position.y - other.y);
		if (!target || score < targetScore)
		{
			target = enemy;
			targetScore = score;
		}
	}
	if (target)
		ai->aiAttackObject(target, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
}

// Spend spare production on gaps in the field army, using only known contacts.
void AIPlayer::trainCounters()
{
	const UnsignedInt cash = m_player->getMoney()->countMoney();
	const Bool preparing = preparingArmy();
	const Bool rebuilding = isRushAI() && rushIsStalled(m_player);
	const Int style = openingStyle(m_player);
	const UnsignedInt reserve = preparing ? 600u : (rebuilding || style == 1 ? 1800u : 1000u);
	if (cash <= reserve || (TheGameLogic->isNoRushEconomyPhase() && !preparing))
		return;

	Int air = 0, armor = 0, infantry = 0, fortifications = 0;
	Int aa = 0, antiArmor = 0, antiInfantry = 0, siege = 0;
	for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
	{
		if (obj->isEffectivelyDead() || obj->isContained() || obj->isKindOf(KINDOF_PROJECTILE))
			continue;
		if (obj->getControllingPlayer() == m_player)
		{
			if (!obj->isKindOf(KINDOF_CAN_ATTACK) || obj->isKindOf(KINDOF_STRUCTURE))
				continue;
			const ThingTemplate *t = obj->getTemplate();
			aa += maverickTemplateCanAttackAir(t);
			antiArmor += maverickTemplatePreferredAgainst(t, KINDOF_VEHICLE);
			antiInfantry += maverickTemplatePreferredAgainst(t, KINDOF_INFANTRY);
			siege += maverickIsLongRangeSiege(obj);
		}
		else if (m_player->getRelationship(obj->getTeam()) == ENEMIES &&
			maverickKnowsAbout(obj, m_player->getPlayerIndex()))
		{
			if (obj->isKindOf(KINDOF_FS_AIRFIELD) || obj->isKindOf(KINDOF_AIRCRAFT))
				++air;
			else if (obj->isKindOf(KINDOF_FS_BASE_DEFENSE))
				++fortifications;
			else if (obj->isKindOf(KINDOF_CAN_ATTACK) && !obj->isKindOf(KINDOF_STRUCTURE))
			{
				armor += obj->isKindOf(KINDOF_VEHICLE);
				infantry += obj->isKindOf(KINDOF_INFANTRY);
			}
		}
	}

	const Int airGap = max(0, 2 * air - aa);
	const Int armorGap = max(0, armor - antiArmor);
	const Int infantryGap = max(0, (infantry + 1) / 2 - antiInfantry);
	const Int siegeGap = max(0, (fortifications + 1) / 2 - siege);
	if (!airGap && !armorGap && !infantryGap && !siegeGap && !preparing && cash < 5500)
		return;

	Int bestScore = 0;
	const ThingTemplate *best = nullptr;
	for (const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate())
	{
		if (!t->isKindOf(KINDOF_CAN_ATTACK) || t->isKindOf(KINDOF_STRUCTURE) || t->isKindOf(KINDOF_AIRCRAFT) ||
			t->isKindOf(KINDOF_DOZER) || t->isKindOf(KINDOF_HARVESTER) || t->isKindOf(KINDOF_PROJECTILE) ||
			(!t->isKindOf(KINDOF_VEHICLE) && !t->isKindOf(KINDOF_INFANTRY)) || !m_player->canBuild(t))
			continue;
		const Int cost = t->calcCostToBuild(m_player);
		if (cost <= 0 || cost + reserve > cash)
			continue;
		Int score = 0;
		if (maverickTemplateCanAttackAir(t)) score += 6 * airGap;
		if (maverickTemplatePreferredAgainst(t, KINDOF_VEHICLE)) score += 4 * armorGap;
		if (maverickTemplatePreferredAgainst(t, KINDOF_INFANTRY)) score += 4 * infantryGap;
		const AsciiString templateName = t->getName();
		const char *name = templateName.str();
		if (strstr(name, "Tomahawk") || strstr(name, "InfernoCannon") || strstr(name, "NukeCannon") ||
			strstr(name, "SCUDLauncher") || strstr(name, "RocketBuggy"))
			score += 5 * siegeGap;
		if (t->isKindOf(KINDOF_VEHICLE) && (preparing || cash >= 5500))
			score += (style == 2 ? 2 : 1);
		if (cash >= 6500 && t->isKindOf(KINDOF_INFANTRY) && (armorGap || airGap || maverickTemplatePreferredAgainst(t, KINDOF_VEHICLE)))
			++score;
		if (score <= 0)
			continue;
		Object *factory = findMaverickUnitFactory(t);
		if (!factory)
			continue;
		const Int queued = factory->getProductionUpdateInterface()->getProductionCount();
		if (queued > (cash >= 8500 ? 1 : 0))
			continue;
		score = score * 2 + (queued == 0 ? 1 : 0);
		if (score <= bestScore)
			continue;
		bestScore = score;
		best = t;
	}
	if (best && queueMaverickDefaultTeamUnit(best))
		m_strategy = "Training counters";
}

struct OffensivePlan
{
	Coord3D rally{};
	Object *target = nullptr;
	Bool shared = FALSE;
	Bool staging = FALSE;
	Bool launch = FALSE;
};

// Construct the same objective from allied scouting, without sharing state between AI updates.
static OffensivePlan planOffensive(Player *player, UnsignedInt now)
{
	OffensivePlan plan;
	Player *allies[MAX_PLAYER_COUNT];
	Int count = 0, commanders = 0;
	Coord3D center{};
	Bool allRush = TRUE;
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *ally = ThePlayerList->getNthPlayer(i);
		if (!ally || !ally->isPlayerActive() || !ally->isPlayableSide() ||
			(ally != player && player->getRelationship(ally->getDefaultTeam()) != ALLIES))
			continue;
		Coord3D start;
		if (!maverickStartPositionLoc(ally->getMpStartIndex(), &start))
			continue;
		allies[count++] = ally;
		center.x += start.x;
		center.y += start.y;
		const AIPlayer *controller = ally->getComputerController();
		if (controller && controller->isMaverickAI())
		{
			++commanders;
			allRush = allRush && controller->isRushAI() && !rushIsStalled(ally);
		}
	}
	if (!count)
		return plan;
	center.x /= count;
	center.y /= count;
	plan.shared = commanders >= 2;
	const UnsignedInt second = LOGICFRAMES_PER_SECOND;
	const UnsignedInt end = TheGameLogic->getNoRushEndFrame();
	const UnsignedInt first = end ? end : (allRush ? 42u : 90u) * second;
	const UnsignedInt interval = (allRush && !end && now < 180u * second ? 30u : 60u) * second;
	const UnsignedInt phase = now < first ? 0 : (now - first) % interval;
	plan.staging = now < first ? first - now <= 15u * second : phase >= interval - 15u * second;
	plan.launch = now >= first && phase < 10u * second;
	if (!plan.launch && !plan.staging)
		return plan;

	// Defended approaches cost more. Group scouts only share targets their side has actually seen.
	Object *guards[64];
	Int guardCount = 0;
	Object *targets[128];
	Int targetCount = 0;
	for (Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject())
	{
		if (obj->isEffectivelyDead() || obj->isContained() || player->getRelationship(obj->getTeam()) != ENEMIES ||
			(!obj->isKindOf(KINDOF_STRUCTURE) && !obj->isKindOf(KINDOF_HARVESTER) &&
			 !obj->isKindOf(KINDOF_DOZER) && !obj->isKindOf(KINDOF_MONEY_HACKER)))
			continue;
		Bool known = FALSE;
		for (Int i = 0; i < count && !known; ++i)
			known = maverickKnowsAbout(obj, allies[i]->getPlayerIndex());
		if (!known)
			continue;
		if (obj->isKindOf(KINDOF_FS_BASE_DEFENSE) && !maverickTemplateHasModule(obj->getTemplate(), "TunnelContain"))
		{
			if (guardCount < 64) guards[guardCount++] = obj;
		}
		else if (targetCount < 128)
			targets[targetCount++] = obj;
	}
	Real best = -FLT_MAX;
	for (Int i = 0; i < targetCount; ++i)
	{
		Object *target = targets[i];
		const Coord3D &p = *target->getPosition();
		const Bool income = target->isKindOf(KINDOF_CASH_GENERATOR) || target->isKindOf(KINDOF_FS_SUPPLY_CENTER) ||
			target->isKindOf(KINDOF_MONEY_HACKER) || target->isKindOf(KINDOF_FS_BLACK_MARKET) ||
			target->isKindOf(KINDOF_FS_SUPPLY_DROPZONE);
		const Bool factory = target->isKindOf(KINDOF_FS_WARFACTORY) || target->isKindOf(KINDOF_FS_AIRFIELD) ||
			maverickTemplateHasModule(target->getTemplate(), "TunnelContain");
		Real value = income ? 1500.0f : factory ? 1250.0f :
			(target->isKindOf(KINDOF_HARVESTER) || target->isKindOf(KINDOF_DOZER)) ? 1100.0f : 500.0f;
		value -= WWMath::Sqrtf(sqr(p.x - center.x) + sqr(p.y - center.y)) * 0.35f;
		for (Int j = 0; j < guardCount; ++j)
		{
			const Coord3D &g = *guards[j]->getPosition();
			if (sqr(p.x - g.x) + sqr(p.y - g.y) < sqr(350.0f))
				value -= 450.0f;
		}
		if (value > best)
		{
			best = value;
			plan.target = target;
		}
	}
	if (plan.target)
	{
		const Coord3D &target = *plan.target->getPosition();
		plan.rally = maverickComputeOffsetToward(center, target, 220.0f);
		plan.rally.z = TheTerrainLogic->getGroundHeight(plan.rally.x, plan.rally.y);
	}
	return plan;
}

void AIPlayer::doTactics()
{
	if( m_player == nullptr || !m_player->isPlayableSide() || !m_baseCenterSet )
		return;

	const UnsignedInt now = TheGameLogic->getFrame();
	if( !m_influence.isBuilt() || now - m_influence.getBuiltFrame() >= (UnsignedInt)LOGICFRAMES_PER_SECOND )
		rebuildInfluence();

	if( --m_tacticsTimer > 0 )
		return;
	m_tacticsTimer = LOGICFRAMES_PER_SECOND / 2;

	const Real homeRadiusSqr = sqr( m_baseRadius * 1.25f );
	const Int me = m_player->getPlayerIndex();
	const Bool baseUnderAttack = m_influence.enemyAt( m_baseCenter.x, m_baseCenter.y ) > m_influence.friendAt( m_baseCenter.x, m_baseCenter.y ) * 0.5f;

	// GeneralsX @performance fbraz3 03/12/2026 Lazily cache combat allies & neighbor counts once per doTactics pass when needed
	std::vector<MaverickCombatAllyInfo> combatAllies;
	Bool combatAlliesBuilt = FALSE;

	const Team *assemblingTeams[64];
	Int numAssembling = 0;
	for( DLINK_ITERATOR<TeamInQueue> qIt = iterate_TeamBuildQueue(); !qIt.done() && numAssembling < 64; qIt.advance() )
	{
		if( qIt.cur() && qIt.cur()->m_team != nullptr && qIt.cur()->m_team != m_player->getDefaultTeam() )
			assemblingTeams[ numAssembling++ ] = qIt.cur()->m_team;
	}
	for( DLINK_ITERATOR<TeamInQueue> qIt = iterate_TeamReadyQueue(); !qIt.done() && numAssembling < 64; qIt.advance() )
	{
		if( qIt.cur() && qIt.cur()->m_team != nullptr && qIt.cur()->m_team != m_player->getDefaultTeam() &&
			!maverickInTeamArray( qIt.cur()->m_team, assemblingTeams, numAssembling ) )
		{
			assemblingTeams[ numAssembling++ ] = qIt.cur()->m_team;
		}
	}

	// GeneralsX @feature fbraz3 01/12/2026 Identify threatened eco/base assets for dynamic mobile defense, exposed supplies for guards, and enemy harvesters for flank raids
	Coord3D threatenedAssetPos = m_baseCenter;
	Real highestAssetThreat = 0.0f;
	Object *flankHarvester = nullptr;
	Real bestHarvesterDistSqr = 0.0f;
	Int totalGroundCombat = 0;
	Coord3D exposedSupplies[8];
	Int numExposedSupplies = 0;
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( obj->isEffectivelyDead() )
			continue;
		const Coord3D *oPos = obj->getPosition();
		if( obj->getControllingPlayer() == m_player )
		{
			if( !obj->isContained() && !obj->isKindOf( KINDOF_STRUCTURE ) && !obj->isKindOf( KINDOF_AIRCRAFT ) &&
				!obj->isKindOf( KINDOF_DOZER ) && !obj->isKindOf( KINDOF_HARVESTER ) && !maverickIsPureAASupport( obj ) &&
				obj->isKindOf( KINDOF_CAN_ATTACK ) )
			{
				++totalGroundCombat;
			}
			if( obj->isKindOf( KINDOF_CASH_GENERATOR ) && !obj->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) && !obj->testStatus( OBJECT_STATUS_SOLD ) )
			{
				Bool hasStaticDef = FALSE;
				for( Object *def = TheGameLogic->getFirstObject(); def; def = def->getNextObject() )
				{
					if( def->isEffectivelyDead() || def->getControllingPlayer() != m_player || !def->isKindOf( KINDOF_STRUCTURE ) || def->testStatus( OBJECT_STATUS_SOLD ) )
						continue;
					if( !def->isKindOf( KINDOF_FS_BASE_DEFENSE ) && !(def->getContain() != nullptr && def->getContain()->isTunnelContain()) )
						continue;
					if( sqr( def->getPosition()->x - oPos->x ) + sqr( def->getPosition()->y - oPos->y ) <= sqr( 380.0f ) )
					{
						hasStaticDef = TRUE;
						break;
					}
				}
				if( !hasStaticDef && numExposedSupplies < 8 )
					exposedSupplies[ numExposedSupplies++ ] = *oPos;
			}
			if( obj->isKindOf( KINDOF_CASH_GENERATOR ) || obj->isKindOf( KINDOF_DOZER ) || obj->isKindOf( KINDOF_HARVESTER ) )
			{
				const Real eThreat = m_influence.enemyAt( oPos->x, oPos->y );
				const Real fPower = m_influence.friendAt( oPos->x, oPos->y );
				if( eThreat > fPower * 0.75f && eThreat > highestAssetThreat )
				{
					highestAssetThreat = eThreat;
					threatenedAssetPos = *oPos;
				}
			}
		}
		else if (TheGameLogic->usesTeamStrategy() && obj->isKindOf(KINDOF_STRUCTURE) &&
			(obj->isKindOf(KINDOF_COMMANDCENTER) || obj->isKindOf(KINDOF_FS_SUPPLY_CENTER) || obj->isKindOf(KINDOF_FS_WARFACTORY)) &&
			m_player->getRelationship(obj->getTeam()) == ALLIES)
		{
			const Real pressure = m_influence.enemyAt(oPos->x, oPos->y);
			if (pressure > highestAssetThreat * 2.0f && pressure > m_influence.friendAt(oPos->x, oPos->y))
			{
				highestAssetThreat = pressure * 0.5f;
				threatenedAssetPos = *oPos;
			}
		}
		else if( m_player->getRelationship( obj->getTeam() ) == ENEMIES && maverickKnowsAbout( obj, me ) )
		{
			if( (obj->isKindOf( KINDOF_HARVESTER ) || obj->isKindOf( KINDOF_DOZER )) && m_influence.enemyAt( oPos->x, oPos->y ) <= 300.0f )
			{
				const Real d = sqr( oPos->x - m_baseCenter.x ) + sqr( oPos->y - m_baseCenter.y );
				if( flankHarvester == nullptr || d < bestHarvesterDistSqr )
				{
					flankHarvester = obj;
					bestHarvesterDistSqr = d;
				}
			}
		}
	}

	Coord3D exposedSupplyPos = m_baseCenter;
	Bool hasExposedSupply = FALSE;
	for( Int s = 0; s < numExposedSupplies; ++s )
	{
		Bool hasMobileGuard = FALSE;
		for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
		{
			if( ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
				continue;
			if( ally->isKindOf( KINDOF_STRUCTURE ) || ally->isKindOf( KINDOF_AIRCRAFT ) ||
				ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) || maverickIsPureAASupport( ally ) )
				continue;
			if( !ally->isKindOf( KINDOF_CAN_ATTACK ) )
				continue;
			if( sqr( ally->getPosition()->x - exposedSupplies[ s ].x ) + sqr( ally->getPosition()->y - exposedSupplies[ s ].y ) <= sqr( 360.0f ) )
			{
				hasMobileGuard = TRUE;
				break;
			}
		}
		if( !hasMobileGuard )
		{
			exposedSupplyPos = exposedSupplies[ s ];
			hasExposedSupply = TRUE;
			break;
		}
	}

	// Find any frontline long-range siege/artillery unit lacking a heavy frontline screen
	Object *exposedArtillery = nullptr;
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( obj->isEffectivelyDead() || obj->isContained() || obj->getControllingPlayer() != m_player )
			continue;
		if( !maverickIsLongRangeSiege( obj ) )
			continue;
		const Coord3D *aPos = obj->getPosition();
		const Real artDistHomeSqr = sqr( aPos->x - m_baseCenter.x ) + sqr( aPos->y - m_baseCenter.y );
		if( artDistHomeSqr <= homeRadiusSqr )
			continue;
		Int frontScreens = 0;
		for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
		{
			if( ally == obj || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
				continue;
			if( !maverickIsHeavyFrontliner( ally ) )
				continue;
			const Coord3D *fPos = ally->getPosition();
			if( sqr( fPos->x - aPos->x ) + sqr( fPos->y - aPos->y ) > sqr( 350.0f ) )
				continue;
			const Real allyDistHome = WWMath::Sqrtf( sqr( fPos->x - m_baseCenter.x ) + sqr( fPos->y - m_baseCenter.y ) );
			const Real artDistHome = WWMath::Sqrtf( artDistHomeSqr );
			if( allyDistHome >= artDistHome - 80.0f )
			{
				++frontScreens;
				if( frontScreens >= 2 )
					break;
			}
		}
		if( frontScreens < 2 )
		{
			exposedArtillery = obj;
			break;
		}
	}

	Object *threatenedRaider = nullptr;
	if( highestAssetThreat > 0.0f )
	{
		Real bestRaiderDistSqr = sqr( 900.0f );
		for( Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject() )
		{
			if( enemy->isEffectivelyDead() || m_player->getRelationship( enemy->getTeam() ) != ENEMIES || !maverickKnowsAbout( enemy, me ) )
				continue;
			const Real d = sqr( enemy->getPosition()->x - threatenedAssetPos.x ) + sqr( enemy->getPosition()->y - threatenedAssetPos.y );
			if( d < bestRaiderDistSqr )
			{
				bestRaiderDistSqr = d;
				threatenedRaider = enemy;
			}
		}
	}

	const Bool defendingHome = (baseUnderAttack || threatenedRaider != nullptr);
	const Bool adaptive = TheGameLogic->usesTeamStrategy();
	const OffensivePlan plan = adaptive && !defendingHome ? planOffensive(m_player, now) : OffensivePlan{};
	const Bool assemble = plan.target && plan.staging && (plan.shared || TheGameLogic->isNoRushActive());
	Int rallied = 0;
	if (defendingHome)
		m_strategy = "Defending base";
	Int defendersSent = 0;
	Int supplyGuardsSent = 0;
	Int artilleryEscortsSent = 0;
	Int detectorEscortsSent = 0;
	Int flankersSent = 0;
	Int fogPressSent = 0;

	for( Player::PlayerTeamList::const_iterator t = m_player->getPlayerTeams()->begin(); t != m_player->getPlayerTeams()->end(); ++t )
	{
		for( DLINK_ITERATOR<Team> iter = (*t)->iterate_TeamInstanceList(); !iter.done(); iter.advance() )
		{
			Team *team = iter.cur();
			if( team == nullptr )
				continue;
			const Bool isTeamAssembling = maverickInTeamArray( team, assemblingTeams, numAssembling );

			for( DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance() )
			{
				Object *unit = objIter.cur();
				if( unit == nullptr || unit->isEffectivelyDead() || unit->isContained() )
					continue;
				if (isRadarVan(unit->getTemplate()))
					continue;
				if (wingGuardAssigned(unit->getID())) continue;
				if (m_wingRole!=WingPocket && isRushAI() && unit->isKindOf(KINDOF_AIRCRAFT))
				{
					const AsciiString name = unit->getTemplate()->getName();
					if (strstr(name.str(), "VehicleHelix"))
						rushUseHelix(unit, m_player, m_baseCenter,
							m_maverickLastEnemyFrame ? &m_maverickLastEnemyPos : nullptr);
					else if (strstr(name.str(), "JetRaptor"))
						rushUseRaptor(unit, m_player);
				}
				if( unit->isKindOf( KINDOF_STRUCTURE ) || unit->isKindOf( KINDOF_DOZER ) || unit->isKindOf( KINDOF_HARVESTER ) || unit->isKindOf( KINDOF_AIRCRAFT ) )
					continue;
				if( unit->getID() == m_capturerID || unit->getID() == m_hijackerID || unit->getID() == m_scoutID[0] || unit->getID() == m_scoutID[1] )
					continue;
				AIUpdateInterface *ai = unit->getAI();
				if( ai == nullptr )
					continue;

				const Coord3D *pos = unit->getPosition();

				// GeneralsX @feature fbraz3 01/12/2026 Escort mobile healers (e.g., Ambulance) behind active combat blobs
				if( maverickIsMobileHealer( unit ) )
				{
					Object *bestFrontBlob = nullptr;
					Real bestFrontBlobSqr = 0.0f;
					Object *bestAnyBlob = nullptr;
					Real bestAnyBlobSqr = 0.0f;
					Object *bestFrontSolo = nullptr;
					Real bestFrontSoloSqr = 0.0f;
					Object *bestAnyCombat = nullptr;
					Real bestAnyCombatSqr = 0.0f;
					if( !combatAlliesBuilt )
					{
						maverickBuildCombatAllies( m_player, combatAllies );
						combatAlliesBuilt = TRUE;
					}
					const size_t numCombatAllies = combatAllies.size();
					for( size_t ci = 0; ci < numCombatAllies; ++ci )
					{
						const MaverickCombatAllyInfo &ca = combatAllies[ ci ];
						if( ca.obj == unit || !ca.canAttack )
							continue;
						Object *ally = ca.obj;
						const Real d = sqr( ca.x - pos->x ) + sqr( ca.y - pos->y );
						const Real dHome = sqr( ca.x - m_baseCenter.x ) + sqr( ca.y - m_baseCenter.y );
						const Bool inBlob = (ca.neighbors350 >= 1);
						if( dHome > homeRadiusSqr )
						{
							if( inBlob && (bestFrontBlob == nullptr || d < bestFrontBlobSqr) )
							{
								bestFrontBlob = ally;
								bestFrontBlobSqr = d;
							}
							if( bestFrontSolo == nullptr || d < bestFrontSoloSqr )
							{
								bestFrontSolo = ally;
								bestFrontSoloSqr = d;
							}
						}
						if( inBlob && (bestAnyBlob == nullptr || d < bestAnyBlobSqr) )
						{
							bestAnyBlob = ally;
							bestAnyBlobSqr = d;
						}
						if( bestAnyCombat == nullptr || d < bestAnyCombatSqr )
						{
							bestAnyCombat = ally;
							bestAnyCombatSqr = d;
						}
					}
					Object *escortTarget = bestFrontBlob ? bestFrontBlob : (bestAnyBlob ? bestAnyBlob : (bestFrontSolo ? bestFrontSolo : bestAnyCombat));
					if( escortTarget != nullptr )
					{
						const Coord3D *cPos = escortTarget->getPosition();
						const Real bx = m_baseCenter.x - cPos->x;
						const Real by = m_baseCenter.y - cPos->y;
						const Real blen = WWMath::Sqrtf( bx * bx + by * by );
						if( blen > 1.0f )
						{
							Coord3D escort;
							escort.x = cPos->x + WWMath::Div_Safe( bx, blen, 0.0f ) * 140.0f;
							escort.y = cPos->y + WWMath::Div_Safe( by, blen, 0.0f ) * 140.0f;
							escort.z = TheTerrainLogic->getGroundHeight( escort.x, escort.y );
							if( sqr( pos->x - escort.x ) + sqr( pos->y - escort.y ) > sqr( 180.0f ) )
								ai->aiMoveToPosition( &escort, CMD_FROM_AI );
						}
					}
					continue;
				}

				const Real distHomeSqr = sqr( pos->x - m_baseCenter.x ) + sqr( pos->y - m_baseCenter.y );
				const Bool isPureAASupport = maverickIsPureAASupport( unit );

				// Other mobile detectors can escort combat groups.
				if( isPureAASupport && distHomeSqr <= homeRadiusSqr && !unit->isKindOf( KINDOF_CAN_ATTACK ) &&
					ai->isIdle() && detectorEscortsSent < 1 )
				{
					Object *bestFrontBlob = nullptr;
					Real bestFrontBlobSqr = 0.0f;
					if( !combatAlliesBuilt )
					{
						maverickBuildCombatAllies( m_player, combatAllies );
						combatAlliesBuilt = TRUE;
					}
					const size_t numCombatAllies = combatAllies.size();
					for( size_t ci = 0; ci < numCombatAllies; ++ci )
					{
						const MaverickCombatAllyInfo &ca = combatAllies[ ci ];
						if( ca.obj == unit || !ca.canAttack )
							continue;
						Object *ally = ca.obj;
						const Real dHome = sqr( ca.x - m_baseCenter.x ) + sqr( ca.y - m_baseCenter.y );
						if( dHome <= homeRadiusSqr || ca.neighbors350 < 1 )
							continue;
						const Real d = sqr( ca.x - pos->x ) + sqr( ca.y - pos->y );
						if( bestFrontBlob == nullptr || d < bestFrontBlobSqr )
						{
							bestFrontBlob = ally;
							bestFrontBlobSqr = d;
						}
					}
					if( bestFrontBlob != nullptr )
					{
						Coord3D escort = maverickComputeOffsetToward( *bestFrontBlob->getPosition(), m_baseCenter, 160.0f );
						ai->aiMoveToPosition( &escort, CMD_FROM_AI );
						++detectorEscortsSent;
						continue;
					}
				}
				if( isPureAASupport && distHomeSqr > homeRadiusSqr )
				{
					Bool hasNearbyAlly = FALSE;
					Object *nearestCombat = nullptr;
					Real nearestCombatSqr = 0.0f;
					for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
					{
						if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
							continue;
						if( !ally->isKindOf( KINDOF_CAN_ATTACK ) || ally->isKindOf( KINDOF_STRUCTURE ) || ally->isKindOf( KINDOF_AIRCRAFT ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) )
							continue;
						const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
						if( d <= sqr( 450.0f ) )
						{
							hasNearbyAlly = TRUE;
							break;
						}
						if( nearestCombat == nullptr || d < nearestCombatSqr )
						{
							nearestCombat = ally;
							nearestCombatSqr = d;
						}
					}
					if( !hasNearbyAlly )
					{
						Coord3D regroup = (nearestCombat != nullptr) ? *nearestCombat->getPosition() : m_baseCenter;
						ai->aiMoveToPosition( &regroup, CMD_FROM_AI );
						continue;
					}
				}

				const BodyModuleInterface *body = unit->getBodyModule();
				const Real maxHp = (body != nullptr) ? body->getMaxHealth() : 0.0f;
				const Real hpRatio = (body != nullptr && maxHp > 0.0f) ? WWMath::Div_Safe( body->getHealth(), maxHp, 1.0f ) : 1.0f;

				// GeneralsX @feature fbraz3 01/12/2026 Combat transport loading (multi-slot, staging-friendly) and low-HP evacuation
				ContainModuleInterface *contain = unit->getContain();
				const Bool isCombatTransport = (contain != nullptr && contain->isPassengerAllowedToFire());
				if( isCombatTransport )
				{
					if( hpRatio < 0.20f && contain->getContainCount() > 0 )
					{
						ai->aiEvacuate( FALSE, CMD_FROM_AI );
						continue;
					}
					const Bool nearStaging = (distHomeSqr <= sqr( m_baseRadius * 2.0f ));
					if( (ai->isIdle() || nearStaging) && contain->getContainMax() > 0 && contain->getContainCount() < (UnsignedInt)contain->getContainMax() )
					{
						UnsignedInt slotsLeft = (UnsignedInt)contain->getContainMax() - contain->getContainCount();
						for( Object *ally = TheGameLogic->getFirstObject(); ally && slotsLeft > 0; ally = ally->getNextObject() )
						{
							if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
								continue;
							if( !ally->isKindOf( KINDOF_INFANTRY ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) )
								continue;
							if( ally->getID() == m_capturerID || ally->getID() == m_hijackerID || ally->getID() == m_scoutID[0] || ally->getID() == m_scoutID[1] )
								continue;
							AIUpdateInterface *infAI = ally->getAI();
							if( infAI == nullptr || infAI->isAttacking() )
								continue;
							if( !contain->isValidContainerFor( ally, true ) )
								continue;
							const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
							if( d <= sqr( 600.0f ) )
							{
								infAI->aiEnter( unit, CMD_FROM_AI );
								--slotsLeft;
							}
						}
					}
				}

				if( isTeamAssembling )
					continue;
				if( !baseUnderAttack && hpRatio < 0.70f && distHomeSqr <= homeRadiusSqr )
					continue;

				// GeneralsX @feature fbraz3 01/12/2026 Dynamic mobile defense around threatened supplies/dozers (prioritized over raids)
				if( threatenedRaider != nullptr && defendersSent < 4 && ai->isIdle() && hpRatio >= 0.55f &&
					!isPureAASupport && unit->isKindOf( KINDOF_CAN_ATTACK ) && distHomeSqr <= sqr( m_baseRadius * 2.5f ) )
				{
					const Real dRaiderSqr = sqr( pos->x - threatenedRaider->getPosition()->x ) + sqr( pos->y - threatenedRaider->getPosition()->y );
					if( dRaiderSqr <= sqr( 1200.0f ) && unit->isAbleToAttack() &&
						unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, threatenedRaider, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
					{
						ai->aiAttackObject( threatenedRaider, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						++defendersSent;
						continue;
					}
				}

				// GeneralsX @feature fbraz3 01/12/2026 Assign 1 mobile guard to unprotected Supply Center / expansion
				if( !defendingHome && hasExposedSupply && supplyGuardsSent < 1 && totalGroundCombat >= 4 && ai->isIdle() && hpRatio >= 0.70f &&
					!isPureAASupport && unit->isKindOf( KINDOF_CAN_ATTACK ) && distHomeSqr <= sqr( m_baseRadius * 2.5f ) )
				{
					ai->aiGuardPosition( &exposedSupplyPos, GUARDMODE_NORMAL, CMD_FROM_AI );
					++supplyGuardsSent;
					continue;
				}

				if (assemble && !isTeamAssembling && !isPureAASupport && hpRatio >= 0.70f && ai->isIdle() &&
					rallied < (totalGroundCombat * 2) / 3 && m_influence.enemyAt(plan.rally.x, plan.rally.y) == 0.0f &&
					TheAI->pathfinder()->clientSafeQuickDoesPathExist(ai->getLocomotorSet(), pos, &plan.rally))
				{
					if (sqr(pos->x - plan.rally.x) + sqr(pos->y - plan.rally.y) > sqr(110.0f))
						ai->aiMoveToPosition(&plan.rally, CMD_FROM_AI);
					++rallied;
					m_strategy = "Assembling attack";
					continue;
				}
				if (isRushAI() && isCombatTransport && rushKiteTransport(unit, m_player, m_influence))
					continue;

				const Real range = maverickAttackRange( unit );

				// GeneralsX @feature fbraz3 01/12/2026 Paired or loaded-transport flank harassment only (never solo trickle vehicles)
				if( !defendingHome && flankHarvester != nullptr && flankersSent < 2 && ai->isIdle() && hpRatio >= 0.75f &&
					!isPureAASupport && unit->isKindOf( KINDOF_VEHICLE ) && unit->isKindOf( KINDOF_CAN_ATTACK ) && range < 300.0f &&
					unit->isAbleToAttack() && unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, flankHarvester, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
				{
					const Bool isLoadedRaider = (isCombatTransport && contain->getContainCount() >= 2);
					Object *partner = nullptr;
					if( !isLoadedRaider )
					{
						Real bestPartnerSqr = sqr( 350.0f );
						for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
						{
							if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
								continue;
							if( maverickInTeamArray( ally->getTeam(), assemblingTeams, numAssembling ) )
								continue;
							if( !ally->isKindOf( KINDOF_VEHICLE ) || !ally->isKindOf( KINDOF_CAN_ATTACK ) || ally->isKindOf( KINDOF_AIRCRAFT ) ||
								ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) || maverickIsPureAASupport( ally ) )
								continue;
							if( ally->getID() == m_capturerID || ally->getID() == m_hijackerID || ally->getID() == m_scoutID[0] || ally->getID() == m_scoutID[1] )
								continue;
							AIUpdateInterface *pAI = ally->getAI();
							const BodyModuleInterface *pBody = ally->getBodyModule();
							const Real pMaxHp = (pBody != nullptr) ? pBody->getMaxHealth() : 0.0f;
							const Real pHp = (pBody != nullptr && pMaxHp > 0.0f) ? WWMath::Div_Safe( pBody->getHealth(), pMaxHp, 1.0f ) : 1.0f;
							if( pAI == nullptr || !pAI->isIdle() || pHp < 0.75f || maverickAttackRange( ally ) >= 300.0f )
								continue;
							const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
							if( d <= bestPartnerSqr && ally->isAbleToAttack() &&
								ally->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, flankHarvester, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
							{
								bestPartnerSqr = d;
								partner = ally;
							}
						}
					}
					if( isLoadedRaider || partner != nullptr )
					{
						ai->aiAttackObject( flankHarvester, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						++flankersSent;
						if( partner != nullptr )
						{
							partner->getAI()->aiAttackObject( flankHarvester, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							++flankersSent;
						}
						continue;
					}
				}

				if( distHomeSqr <= homeRadiusSqr )
					continue;

				const Real enemyThreat = m_influence.enemyAt( pos->x, pos->y );
				const Real friendPower = m_influence.friendAt( pos->x, pos->y );

				// Keep long-range siege/artillery and loaded combat transports kiting to safer influence cells
				const Bool shouldArtilleryKite = (range >= 300.0f && enemyThreat > 0.0f && !ai->isMoving());
				const Bool shouldTransportKite = (isCombatTransport && contain->getContainCount() > 0 && range >= 140.0f && enemyThreat > friendPower * 1.1f && !ai->isMoving());
				if( shouldArtilleryKite || shouldTransportKite )
				{
					Coord3D back;
					if( maverickFindBestSafeStep( m_influence, *pos, m_baseCenter, 150.0f, back ) )
					{
						ai->aiAttackMoveToPosition( &back, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						continue;
					}
				}

				// Keep long-range siege/artillery behind its heavy frontline screen
				if( maverickIsLongRangeSiege( unit ) )
				{
					Object *screenAlly = nullptr;
					Real bestScreenSqr = sqr( 650.0f );
					const Real unitDistHome = WWMath::Sqrtf( distHomeSqr );
					for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
					{
						if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
							continue;
						if( !maverickIsHeavyFrontliner( ally ) )
							continue;
						const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
						if( d > bestScreenSqr )
							continue;
						const Real allyDistHome = WWMath::Sqrtf( sqr( ally->getPosition()->x - m_baseCenter.x ) + sqr( ally->getPosition()->y - m_baseCenter.y ) );
						if( unitDistHome > allyDistHome + 80.0f )
						{
							bestScreenSqr = d;
							screenAlly = ally;
						}
					}
					if( screenAlly != nullptr )
					{
						Coord3D standoff = maverickComputeOffsetToward( *screenAlly->getPosition(), m_baseCenter, 200.0f );
						if( sqr( pos->x - standoff.x ) + sqr( pos->y - standoff.y ) > sqr( 120.0f ) )
						{
							ai->aiAttackMoveToPosition( &standoff, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							continue;
						}
					}
				}

				// Focus-fire high-value targets (Ambulances, loaded transports, Dozers/Harvesters, red-HP units, detectors)
				if( ai->isIdle() && unit->isKindOf( KINDOF_CAN_ATTACK ) && unit->isAbleToAttack() && enemyThreat > 0.0f )
				{
					Object *bestTarget = nullptr;
					Real bestScore = 150.0f;
					const Real scanRadiusSqr = sqr( range + 220.0f );
					for( Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject() )
					{
						if( enemy->isEffectivelyDead() || m_player->getRelationship( enemy->getTeam() ) != ENEMIES || !maverickKnowsAbout( enemy, me ) )
							continue;
						const Real dSqr = sqr( enemy->getPosition()->x - pos->x ) + sqr( enemy->getPosition()->y - pos->y );
						if( dSqr > scanRadiusSqr )
							continue;
						if( unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, enemy, CMD_FROM_AI ) < ATTACKRESULT_POSSIBLE_AFTER_MOVING )
							continue;
						const Real score = maverickScoreTarget( unit, enemy );
						if( score > bestScore )
						{
							bestScore = score;
							bestTarget = enemy;
						}
					}
					if( bestTarget != nullptr )
					{
						ai->aiAttackObject( bestTarget, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						continue;
					}
				}

				// Position heavy frontline armor ahead of exposed long-range artillery
				if( !defendingHome && exposedArtillery != nullptr && artilleryEscortsSent < 2 &&
					maverickIsHeavyFrontliner( unit ) && ai->isIdle() && hpRatio >= 0.55f && enemyThreat == 0.0f )
				{
					const Coord3D *artPos = exposedArtillery->getPosition();
					if( sqr( pos->x - artPos->x ) + sqr( pos->y - artPos->y ) <= sqr( 700.0f ) )
					{
						Coord3D forwardRef;
						if( m_maverickLastEnemyFrame > 0 && (now - m_maverickLastEnemyFrame) <= (UnsignedInt)(90 * LOGICFRAMES_PER_SECOND) &&
							sqr( m_maverickLastEnemyPos.x - artPos->x ) + sqr( m_maverickLastEnemyPos.y - artPos->y ) > sqr( 200.0f ) )
						{
							forwardRef = m_maverickLastEnemyPos;
						}
						else
						{
							forwardRef.x = artPos->x + (artPos->x - m_baseCenter.x);
							forwardRef.y = artPos->y + (artPos->y - m_baseCenter.y);
							forwardRef.z = TheTerrainLogic->getGroundHeight( forwardRef.x, forwardRef.y );
						}
						Coord3D screenPos = maverickComputeOffsetToward( *artPos, forwardRef, 180.0f );
						if( sqr( pos->x - screenPos.x ) + sqr( pos->y - screenPos.y ) > sqr( 140.0f ) )
						{
							ai->aiAttackMoveToPosition( &screenPos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							++artilleryEscortsSent;
							continue;
						}
					}
				}

				// GeneralsX @feature fbraz3 01/12/2026 Regroup lone stragglers and push cohesive blobs together across Fog of War
				if( (!adaptive || (!TheGameLogic->isNoRushActive() && !plan.shared && !plan.launch)) && !isPureAASupport && enemyThreat == 0.0f && ai->isIdle() && unit->isKindOf( KINDOF_CAN_ATTACK ) )
				{
					if( !combatAlliesBuilt )
					{
						maverickBuildCombatAllies( m_player, combatAllies );
						combatAlliesBuilt = TRUE;
					}
					const size_t numCombatAllies = combatAllies.size();
					Int nearbyAllies = 0;
					for( size_t ci = 0; ci < numCombatAllies; ++ci )
					{
						if( combatAllies[ ci ].obj == unit )
						{
							nearbyAllies = combatAllies[ ci ].neighbors450;
							break;
						}
					}
					if( nearbyAllies == 0 )
					{
						Object *blobAnchor = nullptr;
						Real bestAnchorSqr = 0.0f;
						for( size_t ci = 0; ci < numCombatAllies; ++ci )
						{
							const MaverickCombatAllyInfo &ca = combatAllies[ ci ];
							if( ca.obj == unit || ca.neighbors450 < 1 )
								continue;
							Object *ally = ca.obj;
							const Real d = sqr( ca.x - pos->x ) + sqr( ca.y - pos->y );
							if( blobAnchor == nullptr || d < bestAnchorSqr )
							{
								blobAnchor = ally;
								bestAnchorSqr = d;
							}
						}
						Coord3D regroup = (blobAnchor != nullptr) ? *blobAnchor->getPosition() : m_baseCenter;
						ai->aiMoveToPosition( &regroup, CMD_FROM_AI );
						continue;
					}

					if( !defendingHome && (nearbyAllies >= 2 || friendPower >= 1200.0f) && unit->isAbleToAttack() )
					{
						Object *knownStruct = nullptr;
						Real bestStructSqr = sqr( 2500.0f );
						for( Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject() )
						{
							if( enemy->isEffectivelyDead() || !enemy->isKindOf( KINDOF_STRUCTURE ) ||
								m_player->getRelationship( enemy->getTeam() ) != ENEMIES || !maverickKnowsAbout( enemy, me ) )
								continue;
							const Real dSqr = sqr( enemy->getPosition()->x - pos->x ) + sqr( enemy->getPosition()->y - pos->y );
							if( dSqr < bestStructSqr &&
								unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, enemy, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
							{
								bestStructSqr = dSqr;
								knownStruct = enemy;
							}
						}
						const Bool useFogPos = (knownStruct == nullptr && fogPressSent == 0 && m_maverickLastEnemyFrame > 0 &&
							(now - m_maverickLastEnemyFrame) <= (UnsignedInt)(60 * LOGICFRAMES_PER_SECOND));
						if( knownStruct != nullptr || useFogPos )
						{
							Coord3D pressPos = (knownStruct != nullptr) ? *knownStruct->getPosition() : m_maverickLastEnemyPos;
							Coord3D siegeStandoff = maverickComputeOffsetToward( pressPos, m_baseCenter, 240.0f );
							if( maverickIsLongRangeSiege( unit ) )
							{
								if( knownStruct != nullptr && sqr( pos->x - pressPos.x ) + sqr( pos->y - pressPos.y ) <= sqr( maverickAttackRange( unit ) ) )
									ai->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
								else
								{
									ai->aiAttackMoveToPosition( &siegeStandoff, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									if( knownStruct == nullptr )
										++fogPressSent;
								}
							}
							else if( knownStruct != nullptr )
								ai->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							else
							{
								ai->aiAttackMoveToPosition( &pressPos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
								++fogPressSent;
							}
							Int squadJoined = 0;
							for( Object *ally = TheGameLogic->getFirstObject(); ally && squadJoined < 5; ally = ally->getNextObject() )
							{
								if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
									continue;
								if( maverickInTeamArray( ally->getTeam(), assemblingTeams, numAssembling ) )
									continue;
								if( ally->isKindOf( KINDOF_STRUCTURE ) || ally->isKindOf( KINDOF_AIRCRAFT ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) || maverickIsPureAASupport( ally ) )
									continue;
								if( ally->getID() == m_capturerID || ally->getID() == m_hijackerID || ally->getID() == m_scoutID[0] || ally->getID() == m_scoutID[1] )
									continue;
								AIUpdateInterface *aAI = ally->getAI();
								const BodyModuleInterface *aBody = ally->getBodyModule();
								const Real aMaxHp = (aBody != nullptr) ? aBody->getMaxHealth() : 0.0f;
								const Real aHp = (aBody != nullptr && aMaxHp > 0.0f) ? WWMath::Div_Safe( aBody->getHealth(), aMaxHp, 1.0f ) : 1.0f;
								if( aAI == nullptr || !aAI->isIdle() || aHp < 0.55f )
									continue;
								if( sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y ) > sqr( 450.0f ) )
									continue;
								if( maverickIsLongRangeSiege( ally ) )
								{
									if( knownStruct != nullptr && ally->isAbleToAttack() &&
										sqr( ally->getPosition()->x - pressPos.x ) + sqr( ally->getPosition()->y - pressPos.y ) <= sqr( maverickAttackRange( ally ) ) &&
										ally->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, knownStruct, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
									{
										aAI->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									}
									else
									{
										aAI->aiAttackMoveToPosition( &siegeStandoff, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									}
									++squadJoined;
								}
								else if( knownStruct != nullptr )
								{
									if( ally->isAbleToAttack() &&
										ally->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, knownStruct, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
									{
										aAI->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
										++squadJoined;
									}
								}
								else
								{
									aAI->aiAttackMoveToPosition( &pressPos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									++squadJoined;
								}
							}
							continue;
						}
					}
				}

				// Kite back to best safe adjacent influence cell only when badly outnumbered and damaged
				if( enemyThreat > friendPower * 2.0f && (ai->isIdle() || (TheGameLogic->usesTeamStrategy() && ai->isAttacking() && !defendingHome)) )
				{
					Coord3D back;
					if( hpRatio < (TheGameLogic->usesTeamStrategy() ? 0.78f : 0.55f) && maverickFindBestSafeStep( m_influence, *pos, m_baseCenter, 120.0f, back ) )
					{
						ai->aiMoveToPosition( &back, CMD_FROM_AI );
					}
				}
			}
		}
	}

	// GeneralsX @feature fbraz3 01/12/2026 Coordinated early rush & 70/30 balanced attack waves keeping home defense reserve
	const Bool rushOpening = isRushAI() && now < 180u*LOGICFRAMES_PER_SECOND &&
		(!adaptive || (!TheGameLogic->getNoRushMinutes() && !rushIsStalled(m_player)));
	const UnsignedInt waveStart = (rushOpening ? 42u : 90u)*LOGICFRAMES_PER_SECOND;
	const Bool joint = plan.shared;
	const UnsignedInt waveDelay = (joint ? 20u : rushOpening ? 20u :
		adaptive ? 54u + 6u * openingStyle(m_player) : 75u) * LOGICFRAMES_PER_SECOND;
	if( !TheGameLogic->isNoRushActive() && !defendingHome && now >= waveStart && (!joint || plan.launch) &&
		(m_maverickLastRushFrame == 0 || now - m_maverickLastRushFrame >= waveDelay) )
	{
		Coord3D rushTarget;
		Bool hasRushTarget = FALSE;
		Real bestEcoSqr = 0.0f;
		Object *ecoTarget = nullptr;
		Real bestStructSqr = 0.0f;
		Object *structTarget = nullptr;
		for( Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject() )
		{
			if( enemy->isEffectivelyDead() || m_player->getRelationship( enemy->getTeam() ) != ENEMIES || !maverickKnowsAbout( enemy, me ) )
				continue;
			const Real d = sqr( enemy->getPosition()->x - m_baseCenter.x ) + sqr( enemy->getPosition()->y - m_baseCenter.y );
			if( enemy->isKindOf( KINDOF_CASH_GENERATOR ) || enemy->isKindOf( KINDOF_DOZER ) || enemy->isKindOf( KINDOF_HARVESTER ) )
			{
				if( ecoTarget == nullptr || d < bestEcoSqr )
				{
					ecoTarget = enemy;
					bestEcoSqr = d;
				}
			}
			else if( enemy->isKindOf( KINDOF_STRUCTURE ) )
			{
				if( structTarget == nullptr || d < bestStructSqr )
				{
					structTarget = enemy;
					bestStructSqr = d;
				}
			}
		}
		if (plan.target)
		{
			rushTarget = *plan.target->getPosition();
			hasRushTarget = TRUE;
		}
		else if( ecoTarget != nullptr )
		{
			rushTarget = *ecoTarget->getPosition();
			hasRushTarget = TRUE;
		}
		else if( structTarget != nullptr )
		{
			rushTarget = *structTarget->getPosition();
			hasRushTarget = TRUE;
		}
		else if( m_maverickLastEnemyFrame > 0 && (now - m_maverickLastEnemyFrame) <= (UnsignedInt)(90 * LOGICFRAMES_PER_SECOND) )
		{
			rushTarget = m_maverickLastEnemyPos;
			hasRushTarget = TRUE;
		}
		else
		{
			for( Int s = 0; s < MAX_PLAYER_COUNT; ++s )
			{
				Coord3D there;
				if( m_startOccupied[ s ] && maverickStartPositionLoc( s, &there ) )
				{
					rushTarget = there;
					hasRushTarget = TRUE;
					break;
				}
			}
		}

		if( hasRushTarget )
		{
			Object *availUnits[64];
			Real availDistHomeSqr[64];
			Int numAvail = 0;
			for( Object *ally = TheGameLogic->getFirstObject(); ally && numAvail < 64; ally = ally->getNextObject() )
			{
				if( ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
					continue;
				if( maverickInTeamArray( ally->getTeam(), assemblingTeams, numAssembling ) )
					continue;
				if( ally->isKindOf( KINDOF_STRUCTURE ) || ally->isKindOf( KINDOF_AIRCRAFT ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) )
					continue;
				if( maverickIsPureAASupport( ally ) || !ally->isKindOf( KINDOF_CAN_ATTACK ) )
					continue;
				if( ally->getID() == m_capturerID || ally->getID() == m_hijackerID || ally->getID() == m_scoutID[0] || ally->getID() == m_scoutID[1] )
					continue;
				AIUpdateInterface *aAI = ally->getAI();
				if (!aAI)
					continue;
				if (wingGuardAssigned(ally->getID())) continue;
				const Coord3D *goal = aAI->isMoving() ? aAI->getGoalPosition() : nullptr;
				const Bool joining = plan.launch && plan.target && goal &&
					sqr(goal->x - plan.rally.x) + sqr(goal->y - plan.rally.y) < sqr(120.0f);
				if (!aAI->isIdle() && !joining)
					continue;
				const BodyModuleInterface *aBody = ally->getBodyModule();
				const Real aMaxHp = (aBody != nullptr) ? aBody->getMaxHealth() : 0.0f;
				const Real aHp = (aBody != nullptr && aMaxHp > 0.0f) ? WWMath::Div_Safe( aBody->getHealth(), aMaxHp, 1.0f ) : 1.0f;
				if( aHp < 0.70f )
					continue;
				Bool guardingExposedSupply = FALSE;
				for( Int s = 0; s < numExposedSupplies; ++s )
				{
					if( sqr( ally->getPosition()->x - exposedSupplies[ s ].x ) + sqr( ally->getPosition()->y - exposedSupplies[ s ].y ) <= sqr( 360.0f ) )
					{
						guardingExposedSupply = TRUE;
						break;
					}
				}
				if( guardingExposedSupply )
					continue;

				availUnits[ numAvail ] = ally;
				availDistHomeSqr[ numAvail ] = sqr( ally->getPosition()->x - m_baseCenter.x ) + sqr( ally->getPosition()->y - m_baseCenter.y );
				++numAvail;
			}

			const Bool earlyRush = (now < (UnsignedInt)(300 * LOGICFRAMES_PER_SECOND));
			const Int minWave = (joint || rushOpening) ? 2 : (earlyRush ? 3 : 5);
			const Int reserveCount = joint ? numAvail / 4 : earlyRush ? ((numAvail >= 4) ? 1 : 0) : max<Int>( 2, (numAvail * 3) / 10 );
			if( numAvail - reserveCount >= minWave )
			{
				for( Int i = 1; i < numAvail; ++i )
				{
					Object *keyObj = availUnits[ i ];
					Real keyDist = availDistHomeSqr[ i ];
					Int j = i - 1;
					while( j >= 0 && availDistHomeSqr[ j ] > keyDist )
					{
						availUnits[ j + 1 ] = availUnits[ j ];
						availDistHomeSqr[ j + 1 ] = availDistHomeSqr[ j ];
						--j;
					}
					availUnits[ j + 1 ] = keyObj;
					availDistHomeSqr[ j + 1 ] = keyDist;
				}
				Coord3D waveMoveTarget = rushTarget;
				const Real directDx = rushTarget.x - m_baseCenter.x;
				const Real directDy = rushTarget.y - m_baseCenter.y;
				const Real directDist = WWMath::Sqrtf( directDx * directDx + directDy * directDy );
				const Int launchCount = numAvail - reserveCount;
				Real sumWaveDistSqr = 0.0f;
				for( Int i = reserveCount; i < numAvail; ++i )
				{
					const Coord3D *uPos = availUnits[ i ]->getPosition();
					sumWaveDistSqr += sqr( uPos->x - rushTarget.x ) + sqr( uPos->y - rushTarget.y );
				}
				const Real avgWaveDistSqr = WWMath::Div_Safe( sumWaveDistSqr, (Real)launchCount, 0.0f );
				Coord3D mid;
				mid.x = (m_baseCenter.x + rushTarget.x) * 0.5f;
				mid.y = (m_baseCenter.y + rushTarget.y) * 0.5f;
				mid.z = TheTerrainLogic->getGroundHeight( mid.x, mid.y );

				if( directDist > 900.0f && avgWaveDistSqr > sqr( 900.0f ) && (earlyRush || (adaptive && rushIsStalled(m_player)) || m_influence.enemyAt( mid.x, mid.y ) > 0.0f) )
				{
					const Real perpX = -WWMath::Div_Safe( directDy, directDist, 0.0f );
					const Real perpY = WWMath::Div_Safe( directDx, directDist, 0.0f );
					const Real lat = min<Real>( 700.0f, directDist * 0.35f );
					Region3D extent;
					TheTerrainLogic->getExtent( &extent );
					const Real minX = extent.lo.x + 120.0f;
					const Real maxX = max<Real>( minX, extent.hi.x - 120.0f );
					const Real minY = extent.lo.y + 120.0f;
					const Real maxY = max<Real>( minY, extent.hi.y - 120.0f );

					Coord3D leftFlank;
					leftFlank.x = clamp( minX, mid.x + perpX * lat, maxX );
					leftFlank.y = clamp( minY, mid.y + perpY * lat, maxY );
					leftFlank.z = TheTerrainLogic->getGroundHeight( leftFlank.x, leftFlank.y );

					Coord3D rightFlank;
					rightFlank.x = clamp( minX, mid.x - perpX * lat, maxX );
					rightFlank.y = clamp( minY, mid.y - perpY * lat, maxY );
					rightFlank.z = TheTerrainLogic->getGroundHeight( rightFlank.x, rightFlank.y );

					const Real leftThreat = m_influence.enemyAt( leftFlank.x, leftFlank.y );
					const Real rightThreat = m_influence.enemyAt( rightFlank.x, rightFlank.y );
					if( WWMath::Fabs( leftThreat - rightThreat ) <= 1.0f )
						waveMoveTarget = (((now / ((adaptive ? 60u : 75u) * LOGICFRAMES_PER_SECOND)) % 2) == 0) ? leftFlank : rightFlank;
					else
						waveMoveTarget = (leftThreat < rightThreat) ? leftFlank : rightFlank;
				}

				Coord3D waveSiegePos = maverickComputeOffsetToward( waveMoveTarget, m_baseCenter, 260.0f );
				for( Int i = reserveCount; i < numAvail; ++i )
				{
					const Coord3D *dest = maverickIsLongRangeSiege( availUnits[ i ] ) ? &waveSiegePos : &waveMoveTarget;
					availUnits[ i ]->getAI()->aiAttackMoveToPosition( dest, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
				}
				m_strategy = joint ? "Joint attack" : (rushOpening ? "Raiding economy" : "Attacking");
				m_maverickLastRushFrame = now;
			}
		}
	}
}

void AIPlayer::doRetreats()
{
	if( m_player == nullptr || !m_player->isPlayableSide() || !m_baseCenterSet )
		return;

	if( --m_retreatTimer > 0 )
		return;
	m_retreatTimer = 2 * LOGICFRAMES_PER_SECOND;

	if( !m_influence.isBuilt() )
		rebuildInfluence();

	const Real homeRadiusSqr = sqr( m_baseRadius * 1.3f );
	const Bool baseUnderAttack = m_influence.enemyAt( m_baseCenter.x, m_baseCenter.y ) > m_influence.friendAt( m_baseCenter.x, m_baseCenter.y ) * 0.5f;

	// GeneralsX @feature fbraz3 01/12/2026 Garrison empty defensive bunkers/firebases near base
	for( Object *emptyGarrison = TheGameLogic->getFirstObject(); emptyGarrison; emptyGarrison = emptyGarrison->getNextObject() )
	{
		if( emptyGarrison->isEffectivelyDead() || emptyGarrison->getControllingPlayer() != m_player )
			continue;
		if( !emptyGarrison->isKindOf( KINDOF_STRUCTURE ) || emptyGarrison->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) || emptyGarrison->testStatus( OBJECT_STATUS_SOLD ) )
			continue;
		ContainModuleInterface *contain = emptyGarrison->getContain();
		const Bool rockets = TheGameLogic->usesWingFormation() && m_wingRole == WingFlank &&
		    strstr(emptyGarrison->getTemplate()->getName().str(), "ChinaBunker");
		if( contain == nullptr || contain->isTunnelContain() || contain->getContainMax() <= 0 ||
		    contain->getContainCount() >= (rockets ? min(3, Int(contain->getContainMax())) : 1) )
			continue;
		if (wingDist(*emptyGarrison->getPosition(), m_baseCenter) > (rockets ? sqr(880.0f) : homeRadiusSqr))
			continue;

		Object *bestInf = nullptr;
		Real bestInfSqr = sqr( rockets ? 820.0f : 450.0f );
		Int availableRockets = 0;
		for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
		{
			if( obj->isEffectivelyDead() || obj->isContained() || obj->getControllingPlayer() != m_player )
				continue;
			if( !obj->isKindOf( KINDOF_INFANTRY ) || obj->isKindOf( KINDOF_DOZER ) )
				continue;
			if( obj->getID() == m_capturerID || obj->getID() == m_hijackerID || obj->getID() == m_scoutID[0] || obj->getID() == m_scoutID[1] )
				continue;
			AIUpdateInterface *infAI = obj->getAI();
			if (rockets)
			{
				if (!strstr(obj->getTemplate()->getName().str(), "InfantryTankHunter"))
					continue;
				++availableRockets;
			}
			if( infAI == nullptr || !infAI->isIdle() || (infAI->getMoodMatrixValue() & MM_Mood_Sleep) != 0 || !contain->isValidContainerFor( obj, TRUE ) )
				continue;
			const Real d = sqr( obj->getPosition()->x - emptyGarrison->getPosition()->x ) + sqr( obj->getPosition()->y - emptyGarrison->getPosition()->y );
			if( d < bestInfSqr )
			{
				bestInf = obj;
				bestInfSqr = d;
			}
		}
		if (rockets && !bestInf && availableRockets < 3 && TheGameLogic->getFrame() >= m_nextBunkerOrder &&
		    m_player->getMoney()->countMoney() >= 1500 && !TheGameLogic->isNoRushEconomyPhase())
		{
			m_nextBunkerOrder = TheGameLogic->getFrame() + 20 * LOGICFRAMES_PER_SECOND;
			queueRushUnit("InfantryTankHunter");
		}
		if( bestInf != nullptr )
		{
			bestInf->getAI()->aiEnter( emptyGarrison, CMD_FROM_AI );
			break;
		}
	}

	// GeneralsX @feature fbraz3 01/12/2026 Mod-safe support-aware retreat routing (Tunnel, Speaker/AutoHeal, War Factory)
	for( Player::PlayerTeamList::const_iterator t = m_player->getPlayerTeams()->begin(); t != m_player->getPlayerTeams()->end(); ++t )
	{
		const TeamTemplateInfo *info = (*t)->getTemplateInfo();
		if( info && (info->m_isBaseDefense || info->m_isPerimeterDefense) )
			continue;

		for( DLINK_ITERATOR<Team> iter = (*t)->iterate_TeamInstanceList(); !iter.done(); iter.advance() )
		{
			Team *team = iter.cur();
			if( team == nullptr )
				continue;

			for( DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance() )
			{
				Object *unit = objIter.cur();
				if( unit == nullptr || unit->isEffectivelyDead() || unit->isContained() )
					continue;
				if( unit->isKindOf( KINDOF_STRUCTURE ) || unit->isKindOf( KINDOF_DOZER ) || unit->isKindOf( KINDOF_HARVESTER ) || unit->isKindOf( KINDOF_AIRCRAFT ) )
					continue;
				if( unit->getID() == m_capturerID || unit->getID() == m_hijackerID )
					continue;
				AIUpdateInterface *ai = unit->getAI();
				BodyModuleInterface *body = unit->getBodyModule();
				if( ai == nullptr || body == nullptr )
					continue;

				const Real maxHp = body->getMaxHealth();
				if( maxHp <= 0.0f )
					continue;
				const Real hpRatio = WWMath::Div_Safe( body->getHealth(), maxHp, 1.0f );
				const Coord3D *pos = unit->getPosition();

				// Heal-hold hysteresis: keep wounded units resting near a safe healing hub until 70% HP
				if( hpRatio < 0.70f && !baseUnderAttack && m_influence.enemyAt( pos->x, pos->y ) <= 0.0f )
				{
					Bool nearSafeHealer = FALSE;
					for( Object *hub = TheGameLogic->getFirstObject(); hub; hub = hub->getNextObject() )
					{
						if( hub == unit || !maverickIsSafeHub( hub, m_influence ) )
							continue;
						const Relationship rel = m_player->getRelationship( hub->getTeam() );
						if( hub->getControllingPlayer() != m_player && rel != ALLIES )
							continue;
						const Real distSqr = sqr( hub->getPosition()->x - pos->x ) + sqr( hub->getPosition()->y - pos->y );
						Bool inHealRange = FALSE;
						if( maverickCanAutoHealUnit( hub, unit ) )
						{
							static const NameKeyType key_AutoHealBehavior = NAMEKEY( "AutoHealBehavior" );
							const AutoHealBehavior *ahb = (const AutoHealBehavior *)hub->findUpdateModule( key_AutoHealBehavior );
							if( ahb && ahb->getHealModuleData() && distSqr <= sqr( ahb->getHealModuleData()->m_radius ) )
								inHealRange = TRUE;
						}
						if( !inHealRange && maverickHasPropagandaBehavior( hub ) )
						{
							static const NameKeyType key_PropagandaTowerBehavior = NAMEKEY( "PropagandaTowerBehavior" );
							const PropagandaTowerBehavior *ptb = (const PropagandaTowerBehavior *)hub->findUpdateModule( key_PropagandaTowerBehavior );
							if( ptb && ptb->getPropagandaModuleData() && distSqr <= sqr( ptb->getPropagandaModuleData()->m_scanRadius ) )
								inHealRange = TRUE;
						}
						if( !inHealRange && (hub->getControllingPlayer() == m_player) && unit->isKindOf( KINDOF_VEHICLE ) &&
							(hub->isKindOf( KINDOF_FS_WARFACTORY ) || hub->isKindOf( KINDOF_REPAIR_PAD )) &&
							distSqr <= sqr( 160.0f ) )
						{
							inHealRange = TRUE;
						}
						if( inHealRange )
						{
							nearSafeHealer = TRUE;
							break;
						}
					}
					if( nearSafeHealer )
					{
						if( ai->isMoving() )
							ai->aiIdle( CMD_FROM_AI );
						continue;
					}
				}

				if( sqr( pos->x - m_baseCenter.x ) + sqr( pos->y - m_baseCenter.y ) <= homeRadiusSqr )
					continue;

				const Bool isVeteran = unit->getVeterancyLevel() >= LEVEL_VETERAN;
				const Bool outnumbered = m_influence.enemyAt( pos->x, pos->y ) > m_influence.friendAt( pos->x, pos->y ) * 1.5f;

				const Bool preserve = TheGameLogic->usesTeamStrategy();
				const Bool valuable = isVeteran || (preserve && unit->getTemplate()->calcCostToBuild(m_player) >= 1200);
				if( (valuable && hpRatio < (preserve ? 0.55f : 0.35f)) || (outnumbered && hpRatio < (preserve ? 0.45f : 0.25f)) )
				{
					m_strategy = "Retreating for repairs";
					Object *bestTunnel = nullptr;
					Real bestTunnelSqr = 0.0f;
					Object *bestHeal = nullptr;
					Real bestHealSqr = 0.0f;
					Object *bestFactory = nullptr;
					Real bestFactorySqr = 0.0f;

					for( Object *hub = TheGameLogic->getFirstObject(); hub; hub = hub->getNextObject() )
					{
						if( hub == unit || !maverickIsSafeHub( hub, m_influence ) )
							continue;
						const Bool mine = (hub->getControllingPlayer() == m_player);
						const Relationship rel = m_player->getRelationship( hub->getTeam() );
						if( !mine && rel != ALLIES )
							continue;

						const Real d = sqr( hub->getPosition()->x - pos->x ) + sqr( hub->getPosition()->y - pos->y );
						if( mine && hub->isKindOf( KINDOF_STRUCTURE ) && hub->getContain() && hub->getContain()->isTunnelContain() &&
							hub->getContain()->isValidContainerFor( unit, TRUE ) )
						{
							if( bestTunnel == nullptr || d < bestTunnelSqr )
							{
								bestTunnel = hub;
								bestTunnelSqr = d;
							}
						}
						else if( maverickHasPropagandaBehavior( hub ) || maverickCanAutoHealUnit( hub, unit ) )
						{
							if( bestHeal == nullptr || d < bestHealSqr )
							{
								bestHeal = hub;
								bestHealSqr = d;
							}
						}
						else if( mine && unit->isKindOf( KINDOF_VEHICLE ) && (hub->isKindOf( KINDOF_FS_WARFACTORY ) || hub->isKindOf( KINDOF_REPAIR_PAD )) )
						{
							if( bestFactory == nullptr || d < bestFactorySqr )
							{
								bestFactory = hub;
								bestFactorySqr = d;
							}
						}
					}

					if( bestTunnel != nullptr )
						ai->aiEnter( bestTunnel, CMD_FROM_AI );
					else if( bestHeal != nullptr )
						ai->aiMoveToPosition( bestHeal->getPosition(), CMD_FROM_AI );
					else if( bestFactory != nullptr )
						ai->aiMoveToPosition( bestFactory->getPosition(), CMD_FROM_AI );
					else
						ai->aiMoveToPosition( &m_baseCenter, CMD_FROM_AI );
				}
			}
		}
	}
}

const ThingTemplate *AIPlayer::cheapestCapturerTemplate()
{
	if( TheControlBar == nullptr )
		return nullptr;

	const ThingTemplate *best = nullptr;
	Int bestCost = 0;
	for( const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate() )
	{
		if( !t->isKindOf( KINDOF_INFANTRY ) || t->isKindOf( KINDOF_DOZER ) || !m_player->canBuild( t ) )
			continue;
		const Int cost = t->calcCostToBuild( m_player );
		if( cost <= 0 || (best != nullptr && cost >= bestCost) )
			continue;
		const CommandSet *set = TheControlBar->findCommandSet( t->friend_getCommandSetString() );
		if( set == nullptr )
			continue;
		Bool canCapture = FALSE;
		for( Int i = 0; i < MAX_COMMANDS_PER_SET; ++i )
		{
			const CommandButton *button = set->getCommandButton( i );
			if( button == nullptr || button->getCommandType() != GUI_COMMAND_SPECIAL_POWER )
				continue;
			const SpecialPowerTemplate *power = button->getSpecialPowerTemplate();
			if( power && power->getSpecialPowerType() == SPECIAL_INFANTRY_CAPTURE_BUILDING )
			{
				canCapture = TRUE;
				break;
			}
		}
		if( canCapture && findMaverickUnitFactory( t ) != nullptr )
		{
			best = t;
			bestCost = cost;
		}
	}
	return best;
}

void AIPlayer::doCapture()
{
	if( m_player == nullptr || !m_player->isPlayableSide() || !m_baseCenterSet )
		return;

	if( --m_captureTimer > 0 )
		return;
	m_captureTimer = (m_wingRole==WingFlank ? 2 : 5) * LOGICFRAMES_PER_SECOND;

	Object *capturer = TheGameLogic->findObjectByID( m_capturerID );
	if( capturer && (capturer->isEffectivelyDead() || capturer->getControllingPlayer() != m_player ||
		(m_wingRole==WingFlank && capturer->isContained())) )
		capturer = nullptr;
	if( capturer == nullptr )
	{
		m_capturerID = INVALID_ID;
		Team *defTeam = m_player->getDefaultTeam();
		if( defTeam )
		{
			for( DLINK_ITERATOR<Object> iter = defTeam->iterate_TeamMemberList(); !iter.done(); iter.advance() )
			{
				Object *obj = iter.cur();
				if( obj && !obj->isEffectivelyDead() && obj->getAI() && !isOilCapturer( obj->getID() ) &&
					(m_wingRole!=WingFlank || !obj->isContained()) &&
					obj->findSpecialPowerModuleInterface( SPECIAL_INFANTRY_CAPTURE_BUILDING ) != nullptr )
				{
					capturer = obj;
					m_capturerID = obj->getID();
					break;
				}
			}
		}
	}

	const Bool secureOil = TheGameLogic->usesWingCoordination() && m_wingRole == WingFlank;
	if (secureOil && capturer)
	{
		for (auto &id : m_scoutID)
			if (id == capturer->getID())
				id = INVALID_ID;
	}
	// Find nearest visible neutral tech building
	const Int me = m_player->getPlayerIndex();
	Object *target = nullptr;
	Real bestDistSqr = 0.0f;
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( obj->isEffectivelyDead() || !obj->isKindOf( KINDOF_TECH_BUILDING ) || obj->isKindOf( KINDOF_IMMUNE_TO_CAPTURE ) )
			continue;
		if( m_player->getRelationship( obj->getTeam() ) == ALLIES || obj->getControllingPlayer() == m_player )
			continue;
		if( !maverickKnowsAbout( obj, me ) )
			continue;
		const Bool laneOil=m_wingRole==WingFlank && wingDist(*obj->getPosition(),m_wingOil)<sqr(480.0f);
		if (secureOil && obj->getTemplate()->getName() != "TechOilDerrick")
			continue;
		// The oil capturers take the derricks.
		if (playsOil() && obj->getTemplate()->getName() == "TechOilDerrick")
			continue;
		if (TheGameLogic->usesWingSupport() && m_wingRole == WingFlank && !laneOil)
			continue;
		const Real d = m_wingRole==WingFlank ?
			wingDist(*obj->getPosition(),capturer ? *capturer->getPosition() : m_baseCenter) + (laneOil ? 0 : sqr(5000.0f)) :
			sqr( obj->getPosition()->x - m_baseCenter.x ) + sqr( obj->getPosition()->y - m_baseCenter.y );
		if( target == nullptr || d < bestDistSqr )
		{
			target = obj;
			bestDistSqr = d;
		}
	}

	if( target == nullptr )
		return;

	if( capturer == nullptr )
	{
		if( !scoutInQueue() )
		{
			Bool canBuildUnits = m_player->getCanBuildUnits();
			m_player->setCanBuildUnits( true );
			const ThingTemplate *tmpl = cheapestCapturerTemplate();
			if( tmpl && m_player->getMoney()->countMoney() >= 2 * (UnsignedInt)tmpl->calcCostToBuild( m_player ) )
			{
				queueMaverickDefaultTeamUnit( tmpl );
			}
			m_player->setCanBuildUnits( canBuildUnits );
		}
		return;
	}

	AIUpdateInterface *ai = capturer->getAI();
	const Bool reclaim = TheGameLogic->usesWingSupport() && m_wingRole == WingFlank;
	if (!ai || capturer->testStatus(OBJECT_STATUS_IS_USING_ABILITY))
		return;
	// A second order resets the facing and unpack timers, even while the
	// ability has not set IS_USING_ABILITY yet. Let it finish approaching.
	if (secureOil)
	{
		auto capture = capturer->findSpecialAbilityUpdate(SPECIAL_INFANTRY_CAPTURE_BUILDING);
		if (capture && capture->isActive())
			return;
	}
	else if (!ai->isIdle() && (!reclaim || !ai->getCurrentVictim()) && (m_wingRole != WingFlank || ai->isMoving()))
		return;

	static const AsciiString captureUpgradeName( "Upgrade_InfantryCaptureBuilding" );
	const UpgradeTemplate *captureUpgrade = TheUpgradeCenter->findUpgrade( captureUpgradeName );
	SpecialPowerModuleInterface *mod = capturer->findSpecialPowerModuleInterface( SPECIAL_INFANTRY_CAPTURE_BUILDING );
	if( mod && captureUpgrade && mod->getPercentReady() < 1.0f && !m_player->hasUpgradeComplete( captureUpgrade ) )
	{
		buildUpgrade( captureUpgradeName );
		if (secureOil && !ai->isMoving() && wingDist(*capturer->getPosition(), *target->getPosition()) > sqr(180.0f))
			ai->aiMoveToPosition(target->getPosition(), CMD_FROM_AI);
		return;
	}

	if( mod && TheActionManager->canCaptureBuilding( capturer, target, CMD_FROM_AI ) )
	{
		// A completed approach can leave a stale goal while the infantry is idle.
		// Issue the capture at the derrick even if the path already ended there.
		mod->doSpecialPowerAtObject( target, 0 );
	}
	else
		ai->aiMoveToObject( target, CMD_FROM_AI );
}

void AIPlayer::doHijack()
{
	if( m_player == nullptr || !m_player->isPlayableSide() || !m_baseCenterSet )
		return;

	if( --m_hijackTimer > 0 )
		return;
	m_hijackTimer = 5 * LOGICFRAMES_PER_SECOND;

	Object *thief = TheGameLogic->findObjectByID( m_hijackerID );
	if( thief && (thief->isEffectivelyDead() || thief->getControllingPlayer() != m_player) )
		thief = nullptr;
	if( thief == nullptr )
	{
		m_hijackerID = INVALID_ID;
		Team *defTeam = m_player->getDefaultTeam();
		if( defTeam )
		{
			for( DLINK_ITERATOR<Object> iter = defTeam->iterate_TeamMemberList(); !iter.done(); iter.advance() )
			{
				Object *obj = iter.cur();
				if( obj && !obj->isEffectivelyDead() && obj->getAI() && obj->isKindOf( KINDOF_INFANTRY ) &&
					strstr( obj->getTemplate()->getName().str(), "Hijacker" ) != nullptr )
				{
					thief = obj;
					m_hijackerID = obj->getID();
					break;
				}
			}
		}
	}

	if( thief == nullptr )
		return;

	AIUpdateInterface *ai = thief->getAI();
	if( ai == nullptr || !ai->isIdle() )
		return;

	const Int me = m_player->getPlayerIndex();
	const Coord3D *from = thief->getPosition();
	const Real reachSqr = sqr( 900.0f );
	Object *target = nullptr;
	Real bestDistSqr = 0.0f;

	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( obj->isEffectivelyDead() || !obj->isKindOf( KINDOF_VEHICLE ) || obj->isKindOf( KINDOF_AIRCRAFT ) )
			continue;
		if( m_player->getRelationship( obj->getTeam() ) != ENEMIES )
			continue;
		if( !maverickKnowsAbout( obj, me ) )
			continue;
		const Real d = sqr( obj->getPosition()->x - from->x ) + sqr( obj->getPosition()->y - from->y );
		if( d > reachSqr )
			continue;
		if( TheActionManager->canHijackVehicle( thief, obj, CMD_FROM_AI ) && (target == nullptr || d < bestDistSqr) )
		{
			target = obj;
			bestDistSqr = d;
		}
	}

	if( target != nullptr )
		ai->aiEnter( target, CMD_FROM_AI );
}
