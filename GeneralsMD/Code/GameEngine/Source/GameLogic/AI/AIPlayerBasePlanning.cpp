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

// AIPlayerBasePlanning.cpp ////////////////////////////////////////////////////////////////////
// Where the AI builds: its base area, supply centers, radar vans and secondary income.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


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

void MaverickAI::keepRadarVanAtBase(Object *unit, void *context)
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
