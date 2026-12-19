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

// AIPlayerRaptorSorties.cpp ///////////////////////////////////////////////////////////////////
// Raptor and Stealth Fighter sorties of the Air Force wing.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;

// Between the nearest enemy start on Defcon 6 (2195) and on Twilight Flame (2828).
static constexpr Real kMixedWingEnemyRange = 2500.0f;


void AIPlayer::wingSorties()
{
	const Bool own = raptorWing();
	const Bool formation = own || TheGameLogic->usesWingFormation();
	const Bool coordinated = own || TheGameLogic->usesWingCoordination();
	const Bool tactics = own || TheGameLogic->usesWingTactics();
	const Bool support = own || TheGameLogic->usesWingSupport();
	const Bool routes = own || TheGameLogic->usesWingRoutes();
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
	followTunnelStrike();
	const Bool watching = m_wingScanTarget != INVALID_ID && now < m_wingScanUntil;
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
		// Away from Hostile Dawn the ground army shares the budget: three airfields hold twelve Raptors.
		// Where the enemy starts close, two airfields: the rest goes to the ground army and the powers.
		// Where it starts far, the wing grows past twelve to twenty and more once the money is there.
		const Bool mix = own && TheGameLogic->followsAIRules(AI_RULES_AIR_FORCE_MIX);
		const Bool mixed = mix && wingNearestEnemy() < kMixedWingEnemyRange;
		const Int wide = fighters >= 11 && !saving ? (cash >= 18000 ? 6 : (cash > 4000 ? 5 : 3)) : 3;
		const Int goal = own ? (mixed ? 2 : (mix ? max(fields, wide) : 3)) :
		    max((fighters + stealth + 3) / 4, saving ? 3 : (cash >= 18000 ? 6 : (cash > 6500 ? 5 : 4)));
		if (orphaned || (fields < goal && cash >= 1300 && (fields < 2 || fighters >= fields * 2 || cash >= 4500)))
			queueRushStructure(KINDOF_FS_AIRFIELD, goal);
		if (now % (5 * second) == 0 && !orphaned && !own)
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
			if (aa[i] != victim && wingRouteUnsafe(start, end, *aa[i]->getPosition(), routes))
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
		if (routes && field->isKindOf(KINDOF_AIRCRAFT) &&
		    field->isAirborneTarget() && wingDist(m_wingPocket, *field->getPosition()) > sqr(1150.0f))
		{
			ai->aiMoveToPosition(&m_wingPocket, CMD_FROM_AI);
			continue;
		}
		for (Int j = 0; j < guns; ++j)
		{
			const Coord3D &gun = *aa[j]->getPosition();
			if (formation && (aa[j] == field || isVolleyTarget(aa[j]->getID()) ||
			                  !wingRouteUnsafe(*jet->getPosition(), *field->getPosition(), gun, routes)))
				continue;
			if (!formation && wingDist(gun, *field->getPosition()) > sqr(510.0f) &&
			    wingDist(gun, *jet->getPosition()) > sqr(390.0f))
				continue;
			if (TheGlobalData->m_aiTrace)
				printf("GX_ABORT %u %d %d %d %d\n", now, m_player->getPlayerIndex(), int(jet->getID()), int(field->getID()), int(aa[j]->getID()));
			if (TheGameLogic->followsAIRules(AI_RULES_GUN_MEMORY))
				rememberGun(aa[j], now);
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
	// From 173 the own wing also guards the base entrance, and detours stay inside maps of any size.
	const Bool homeWing = own && TheGameLogic->followsAIRules(AI_RULES_HOME_WING);
	const Coord3D entrance = homeWing ? wingEntrance() : m_wingPocket;
	// From 174 the guns that turned a sortie back count while hidden. Seen ones are already in aa.
	Coord3D hidden[hiddenGunSlots];
	ObjectID hiddenID[hiddenGunSlots];
	Int hiddenGuns = 0;
	if (TheGameLogic->followsAIRules(AI_RULES_GUN_MEMORY))
		for (HiddenGun &memory : m_hiddenGuns)
		{
			if (memory.gun == INVALID_ID)
				continue;
			const Object *gun = TheGameLogic->findObjectByID(memory.gun);
			if (now >= memory.until || !gun || gun->isEffectivelyDead() || m_player->getRelationship(gun->getTeam()) != ENEMIES)
			{
				memory = HiddenGun();
				continue;
			}
			Bool seen = FALSE;
			for (Int i = 0; i < guns && !seen; ++i)
				seen = aa[i] == gun;
			if (seen)
				continue;
			hiddenID[hiddenGuns] = memory.gun;
			hidden[hiddenGuns++] = memory.pos;
		}
	// From 176 the wing only flies where it sees the whole way, and favours enemies at its allies' bases.
	const Bool seenRoute = formation && TheGameLogic->followsAIRules(AI_RULES_SEEN_ROUTE);
	const Int me = m_player->getPlayerIndex();
	Coord3D allyBases[MAX_PLAYER_COUNT];
	Int allies = 0;
	for (Int i = 0; seenRoute && i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player *p = ThePlayerList->getNthPlayer(i);
		if (p != m_player && p->isPlayableSide() && p->isPlayerActive() &&
		    m_player->getRelationship(p->getDefaultTeam()) == ALLIES && maverickStartPositionLoc(p->getMpStartIndex(), &allyBases[allies]))
			++allies;
	}
	Real edgeX = 3400.0f, edgeY = 3400.0f;
	if (homeWing)
	{
		Region3D extent;
		TheTerrainLogic->getExtent(&extent);
		edgeX = extent.hi.x - 100.0f;
		edgeY = extent.hi.y - 100.0f;
	}
	// Oil fields matter to every team; other maps have no fixed landmarks for them.
	Coord3D oilFields[16];
	Int derricks = 0;
	for (Object *o = TheGameLogic->getFirstObject(); own && o && derricks < 16; o = o->getNextObject())
		if (o->isKindOf(KINDOF_TECH_BUILDING) && o->getTemplate()->getName() == "TechOilDerrick")
			oilFields[derricks++] = *o->getPosition();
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
		const Bool urgent = wingDist(pos, m_wingPocket) < sqr(840.0f) || (homeWing && wingDist(pos, entrance) < sqr(600.0f));
		// Do not chase passing jets and cargo flights across the map.
		if (coordinated && aircraft && !urgent)
			continue;
		if (routes && aircraft && strstr(o->getTemplate()->getName().str(), "JetRaptor") &&
		    wingDist(pos, m_wingPocket) > sqr(450.0f))
			continue;
		if (support && aircraft && (!o->isKindOf(KINDOF_CAN_ATTACK) ||
		    (!urgent && !strstr(o->getTemplate()->getName().str(), "Helix") &&
		     !strstr(o->getTemplate()->getName().str(), "Comanche"))))
			continue;
		Bool oil = !own && (wingDist(pos, Coord3D{3020, 340, 0}) < sqr(680.0f) || wingDist(pos, Coord3D{300, 3160, 0}) < sqr(680.0f));
		for (Int i = 0; own && i < derricks && !oil; ++i)
			oil = wingDist(pos, oilFields[i]) < sqr(680.0f);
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
				if (wingRouteUnsafe(m_wingPocket, pos, gun, routes))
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
		for (Int i = 0; i < hiddenGuns; ++i)
			if (hiddenID[i] != o->getID() && wingRouteUnsafe(m_wingPocket, pos, hidden[i], routes))
				++danger;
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
		if (routes && danger && need <= 2 && !combo && !aircraft && !denyOil &&
		    m_routeTarget == INVALID_ID && assembled >= need && guns < 64)
		{
			// Test both flanks of the direct course, shortest safe detour first.
			const Real range = WWMath::Sqrtf(length);
			const Real dx = (pos.x - m_wingPocket.x) / range, dy = (pos.y - m_wingPocket.y) / range;
			for (Real lateral : {420.0f, -420.0f, 690.0f, -690.0f, 950.0f, -950.0f})
			{
				candidate = Coord3D{m_wingPocket.x + dx * range * 0.55f - dy * lateral,
				                    m_wingPocket.y + dy * range * 0.55f + dx * lateral, 0};
				if (candidate.x < 100 || candidate.y < 100 || candidate.x > edgeX || candidate.y > edgeY ||
				    !clearLeg(m_wingPocket, candidate, nullptr) || !clearLeg(candidate, pos, o) ||
				    (seenRoute && !urgent && (!wingLegSeen(me, m_wingPocket, candidate) || !wingLegSeen(me, candidate, pos))))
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
		Bool atAlly = FALSE;
		for (Int i = 0; i < allies && !atAlly; ++i)
			atAlly = wingDist(pos, allyBases[i]) < sqr(840.0f);
		Int supporting = 0;
		for (Int j = 0; j < engaged; ++j)
			if (groundTargets[j] == o->getID())
				++supporting;
		const Real score = (heavy ? 240 : tank ? 152 : 0) + (supporting ? (antiAir ? 85 : 45) : 0) + (suppress ? 50 : 0) + (urgent ? 140 : 0) + (atAlly ? 90 : 0) + (oil && !denyOil ? 50 : 0) +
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
		if (seenRoute && !urgent && !bypass && !wingLegSeen(me, m_wingPocket, pos))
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
				if ((routed || aa[j] != best) && wingRouteUnsafe(*jet->getPosition(), routed ? turn : *best->getPosition(), *aa[j]->getPosition(), routes))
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
		printf("GX_ORDER %u %d %d %s %d %d %.0f %.0f\n", now, m_player->getPlayerIndex(), int(best->getID()),
		       best->getTemplate()->getName().str(), required, supporting, best->getPosition()->x, best->getPosition()->y);
	}
	// Give both aircraft time to adopt the order before another target sweep.
	m_wingNext = now + (routes && required <= 2 ? second * 3 / 5 : coordinated ? (required == 4 ? 8 * second : 2 * second) :
	                    support && (required == 2 || ready >= 4) ? second / 2 : (isRushAI() ? second : 2 * second));
	m_strategy = "Raptor strike";
}
