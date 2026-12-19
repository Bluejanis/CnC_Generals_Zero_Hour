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

// AIPlayerSneakAttack.cpp /////////////////////////////////////////////////////////////////////
// Sneak Attack tunnels: loading, firing and raids out of the exit.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


Bool MaverickAI::isSneakAttackTunnel(const Object *obj)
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
		if (!o->isKindOf(KINDOF_CAN_ATTACK) || !o->getAI()->isIdle() || d > sqr(600.0f) ||
		    (TheGameLogic->followsAIRules(AI_RULES_BOUND_UNITS) && maverickIsBound(o)))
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
			if (!o->getAI()->isIdle() || !isInOwnBase(o->getPosition()) || !tunnels->isValidContainerFor(o, FALSE) ||
			    (TheGameLogic->followsAIRules(AI_RULES_BOUND_UNITS) && maverickIsBound(o)))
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
