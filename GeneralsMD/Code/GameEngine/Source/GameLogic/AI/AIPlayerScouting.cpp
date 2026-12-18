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

// AIPlayerScouting.cpp ////////////////////////////////////////////////////////////////////////
// Scouts and start-position intel.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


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
