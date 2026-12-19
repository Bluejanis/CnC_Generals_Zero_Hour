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

// AIPlayerTactics.cpp /////////////////////////////////////////////////////////////////////////
// Tactics pass of the adaptive AI: threat scan, team orders and attack waves.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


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
		if (TheGameLogic->followsAIRules(AI_RULES_SIEGE_FOCUS) && target->isKindOf(KINDOF_STRUCTURE) &&
			maverickSiegeValue(target) == 90)
			value = 1400.0f;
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


// GeneralsX @feature ClaudeCode 19/12/2026 An ally that does not plan with us (a human, or EA's AI) attacking
// a base with a group: the enemy building closest to its fighting units. Allied Maverick AIs share their
// plan instead. A skirmish in the field is not an attack to join.
static Object *allyPush(Player *player, UnsignedInt now)
{
	const Int me = player->getPlayerIndex();
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *ally = ThePlayerList->getNthPlayer(i);
		if (!ally || ally == player || !ally->isPlayerActive() || !ally->isPlayableSide() ||
		    player->getRelationship(ally->getDefaultTeam()) != ALLIES)
			continue;
		const AIPlayer *controller = ally->getComputerController();
		Coord3D home;
		if ((controller && controller->isMaverickAI()) || !maverickStartPositionLoc(ally->getMpStartIndex(), &home))
			continue;
		Coord3D sum{};
		Int fighting = 0;
		for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() != ally || o->isEffectivelyDead() || o->isContained() || !o->getAI() ||
			    o->isKindOf(KINDOF_STRUCTURE) || o->isKindOf(KINDOF_DOZER) || o->isKindOf(KINDOF_HARVESTER) ||
			    o->isKindOf(KINDOF_AIRCRAFT) || !o->isKindOf(KINDOF_CAN_ATTACK))
				continue;
			const Object *victim = o->getAI()->getCurrentVictim();
			// Fighting away from its own base: its defence is the base-threat code's job.
			if (!victim || player->getRelationship(victim->getTeam()) != ENEMIES ||
			    wingDist(*o->getPosition(), home) < sqr(900.0f))
				continue;
			sum.x += o->getPosition()->x;
			sum.y += o->getPosition()->y;
			++fighting;
		}
		if (fighting < 6)
			continue;
		sum.x /= fighting;
		sum.y /= fighting;
		Object *target = nullptr;
		Real best = sqr(600.0f);
		for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->isEffectivelyDead() || !o->isKindOf(KINDOF_STRUCTURE) || player->getRelationship(o->getTeam()) != ENEMIES ||
			    (!maverickKnowsAbout(o, me) && !maverickKnowsAbout(o, ally->getPlayerIndex())))
				continue;
			const Real d = wingDist(*o->getPosition(), sum);
			if (d < best)
			{
				best = d;
				target = o;
			}
		}
		if (target)
		{
			if (TheGlobalData->m_aiTrace && now / 150 != (now - LOGICFRAMES_PER_SECOND / 2) / 150)
				printf("GX_JOIN %u %d %d %d %.0f %.0f %d %s\n", now, me, ally->getPlayerIndex(), fighting, sum.x, sum.y,
				       int(target->getID()), target->getTemplate()->getName().str());
			return target;
		}
	}
	return nullptr;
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
	OffensivePlan plan = adaptive && !defendingHome ? planOffensive(m_player, now) : OffensivePlan{};
	Object *push = adaptive && !defendingHome && !plan.launch && TheGameLogic->followsAIRules(AI_RULES_ALLY_ATTACKS) ?
	    allyPush(m_player, now) : nullptr;
	if (push)
	{
		plan.target = push;
		plan.launch = TRUE;
		plan.shared = TRUE;
		plan.staging = FALSE;
		plan.rally = maverickComputeOffsetToward(m_baseCenter, *push->getPosition(), 220.0f);
		plan.rally.z = TheTerrainLogic->getGroundHeight(plan.rally.x, plan.rally.y);
	}
	const Bool assemble = plan.target && plan.staging && (plan.shared || TheGameLogic->isNoRushActive());
	if (defendingHome)
		m_strategy = "Defending base";
	// Every 5 seconds: the wave's objective, and what the units are shooting at.
	if (TheGlobalData->m_aiTrace && now / 150 != (now - LOGICFRAMES_PER_SECOND / 2) / 150)
	{
		if (plan.target)
			printf("GX_PLAN %u %d %d %d %.0f %.0f %s\n", now, me, int(plan.launch), int(plan.target->getID()),
			       plan.target->getPosition()->x, plan.target->getPosition()->y, plan.target->getTemplate()->getName().str());
		for (Object *unit = TheGameLogic->getFirstObject(); unit; unit = unit->getNextObject())
		{
			const Object *victim = unit->getControllingPlayer() == m_player && unit->getAI() && !unit->isKindOf(KINDOF_STRUCTURE) ?
			    unit->getAI()->getCurrentVictim() : nullptr;
			if (victim && victim->isKindOf(KINDOF_STRUCTURE))
				printf("GX_FIRE %u %d %d %d %s\n", now, me, int(unit->getID()), int(victim->getID()), victim->getTemplate()->getName().str());
		}
	}

	const TacticsScan scan = {
		.now = now,
		.homeRadiusSqr = homeRadiusSqr,
		.me = me,
		.baseUnderAttack = baseUnderAttack,
		.assemblingTeams = assemblingTeams,
		.numAssembling = numAssembling,
		.flankHarvester = flankHarvester,
		.totalGroundCombat = totalGroundCombat,
		.exposedSupplyPos = exposedSupplyPos,
		.hasExposedSupply = hasExposedSupply,
		.exposedArtillery = exposedArtillery,
		.threatenedRaider = threatenedRaider,
		.defendingHome = defendingHome,
		.adaptive = adaptive,
		.plan = plan,
		.assemble = assemble,
	};
	commandTeams(scan);

	// GeneralsX @feature fbraz3 01/12/2026 Coordinated early rush & 70/30 balanced attack waves keeping home defense reserve
	const Bool rushOpening = isRushAI() && now < 180u*LOGICFRAMES_PER_SECOND &&
		(!adaptive || (!TheGameLogic->getNoRushMinutes() && !rushIsStalled(m_player)));
	const UnsignedInt waveStart = (rushOpening ? 42u : 90u)*LOGICFRAMES_PER_SECOND;
	const Bool joint = plan.shared;
	const UnsignedInt waveDelay = (push ? 45u : joint ? 20u : rushOpening ? 20u :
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
			const Int minWave = push ? 4 : (joint || rushOpening) ? 2 : (earlyRush ? 3 : 5);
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

				if( !push && directDist > 900.0f && avgWaveDistSqr > sqr( 900.0f ) && (earlyRush || (adaptive && rushIsStalled(m_player)) || m_influence.enemyAt( mid.x, mid.y ) > 0.0f) )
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
				m_strategy = push ? "Joining ally" : joint ? "Joint attack" : (rushOpening ? "Raiding economy" : "Attacking");
				m_maverickLastRushFrame = now;
			}
		}
	}
}
