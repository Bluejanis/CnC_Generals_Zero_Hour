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

// AIPlayerAirWing.cpp /////////////////////////////////////////////////////////////////////////
// Air Force wing roles, supply, flanks and Raptor volleys.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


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

// GeneralsX @feature Codex 17/12/2026 Hostile Dawn team roles.
// Select by the actual starts, not player order. The pocket is the corner
// between two perpendicular flanks. Manual mixed teams keep normal tactics.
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

// GeneralsX @feature Bluejanis 18/12/2026 On other big team maps the Air Force flies the same Raptor wing
// from its own base, beside its usual ground army.
void AIPlayer::assignRaptorWing()
{
	m_wingRole = WingNone;
	if (m_player->getSide() != "AmericaAirForceGeneral")
		return;
	Int allies = 0, enemies = 0;
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *p = ThePlayerList->getNthPlayer(i);
		if (!p->isPlayableSide() || !p->isPlayerActive())
			continue;
		if (p == m_player || m_player->getRelationship(p->getDefaultTeam()) == ALLIES)
			++allies;
		else
			++enemies;
	}
	if (allies < 3 || enemies < 3)
		return;
	m_wingRole = WingRaptors;
	m_wingPocket = m_baseCenter;
	if (TheGlobalData->m_aiTrace)
	{
		const Coord3D entrance = wingEntrance();
		printf("GX_WING %u %d %.0f %.0f %.0f %.0f %.0f\n", TheGameLogic->getFrame(), m_player->getPlayerIndex(),
		       m_wingPocket.x, m_wingPocket.y, entrance.x, entrance.y, wingNearestEnemy());
	}
}

// GeneralsX @feature ClaudeCode 18/12/2026 Distance to the closest enemy start. Where it is short (Defcon)
// the Air Force cannot leave its ground to the allies and keeps a smaller wing.
Real AIPlayer::wingNearestEnemy() const
{
	Real best = 1.0e9f;
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *p = ThePlayerList->getNthPlayer(i);
		Coord3D start;
		if (!p->isPlayableSide() || !p->isPlayerActive() || m_player->getRelationship(p->getDefaultTeam()) != ENEMIES ||
		    !maverickStartPositionLoc(p->getMpStartIndex(), &start))
			continue;
		best = min(best, (Real)sqrt(wingDist(m_baseCenter, start)));
	}
	return best;
}

// GeneralsX @feature Bluejanis 18/12/2026 The side of the base that faces the enemy bases, where their
// attacks come in. Without a pocket between two allies the Raptor wing has to cover it itself.
Coord3D AIPlayer::wingEntrance() const
{
	Coord3D sum = {0, 0, 0};
	Int count = 0;
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *p = ThePlayerList->getNthPlayer(i);
		Coord3D start;
		if (!p->isPlayableSide() || !p->isPlayerActive() || m_player->getRelationship(p->getDefaultTeam()) != ENEMIES ||
		    !maverickStartPositionLoc(p->getMpStartIndex(), &start))
			continue;
		sum.x += start.x;
		sum.y += start.y;
		++count;
	}
	if (!count)
		return m_wingPocket;
	sum.x /= count;
	sum.y /= count;
	return maverickComputeOffsetToward(m_wingPocket, sum, 650.0f);
}

// GeneralsX @feature Bluejanis 18/12/2026 Raids on airfields turned back at the same hidden guns again
// and again: the fog hid them by the next launch. Remember them for a while.
void AIPlayer::rememberGun(const Object *gun, UnsignedInt now)
{
	HiddenGun *slot = &m_hiddenGuns[0];
	for (HiddenGun &memory : m_hiddenGuns)
	{
		if (memory.gun == gun->getID())
		{
			slot = &memory;
			break;
		}
		if (memory.until < slot->until)
			slot = &memory;
	}
	slot->gun = gun->getID();
	slot->pos = *gun->getPosition();
	slot->until = now + 90 * LOGICFRAMES_PER_SECOND;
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
Bool MaverickAI::wingOilBlocked(Player *player, Object *oil)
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
Bool MaverickAI::wingRouteUnsafe(const Coord3D &from, const Coord3D &to, const Coord3D &gun, Bool routes)
{
	const Real dx = to.x - from.x, dy = to.y - from.y;
	const Real range = max(1.0f, WWMath::Sqrtf(dx * dx + dy * dy));
	const Real along = ((gun.x - from.x) * dx + (gun.y - from.y) * dy) / range;
	const Real ratio = max(0.0f, min(range + (routes ? 85.0f : 150.0f), along)) / range;
	Coord3D nearest = from;
	nearest.x += ratio * dx;
	nearest.y += ratio * dy;
	return wingDist(nearest, gun) < sqr(routes ? 245.0f : 365.0f);
}

// GeneralsX @feature Bluejanis 18/12/2026 The player (or an ally) sees the whole leg right now, so no
// gun can hide in the fog along it.
Bool MaverickAI::wingLegSeen(Int playerIndex, const Coord3D &from, const Coord3D &to)
{
	const Real dx = to.x - from.x, dy = to.y - from.y;
	const Int steps = max(1, Int(WWMath::Sqrtf(dx * dx + dy * dy) / 150.0f));
	for (Int i = 0; i <= steps; ++i)
	{
		const Coord3D point = {from.x + dx * i / steps, from.y + dy * i / steps, 0};
		if (ThePartitionManager->getShroudStatusForPlayer(playerIndex, &point) != CELLSHROUD_CLEAR)
			return FALSE;
	}
	return TRUE;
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
			if (!struck && wingRouteUnsafe(m_wingPocket, *target->getPosition(), *aa[g]->getPosition(), raptorWing() || TheGameLogic->usesWingRoutes()))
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

// Scan a hidden tunnel entrance and send the flight back at it once it shows.
void AIPlayer::followTunnelStrike()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	const UnsignedInt second = LOGICFRAMES_PER_SECOND;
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
}

void AIPlayer::updateWing()
{
	const Bool hostileDawn = TheGameLogic->usesWingStrategy();
	if ((!hostileDawn && !TheGameLogic->followsAIRules(AI_RULES_MASS_STRIKES)) || !isMaverickAI() || !m_baseCenterSet)
		return;
	const auto now = TheGameLogic->getFrame();
	if (!now || now % (LOGICFRAMES_PER_SECOND / 5) != 0)
		return;
	if (!m_wingRole)
	{
		if (hostileDawn)
			assignWing();
		// Away from Hostile Dawn no flanks cover the base: it comes first.
		else if (now >= 600 * LOGICFRAMES_PER_SECOND)
			assignRaptorWing();
	}
	if (m_wingRole == WingPocket || m_wingRole == WingRaptors)
		wingSorties();
	if (m_wingRole == WingFlank && now % (2 * LOGICFRAMES_PER_SECOND) == 0)
		wingFlank();
}
