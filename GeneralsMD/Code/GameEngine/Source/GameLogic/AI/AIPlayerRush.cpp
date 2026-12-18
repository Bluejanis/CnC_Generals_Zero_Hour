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

// AIPlayerRush.cpp ////////////////////////////////////////////////////////////////////////////
// Rush openings, transport kiting and counter production.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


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
Bool MaverickAI::rushKiteTransport(Object *unit, const Player *player, const AIInfluenceMap &influence)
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

void MaverickAI::rushUseHelix(Object *helix, Player *player, const Coord3D &home, const Coord3D *rally)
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

void MaverickAI::rushUseRaptor(Object *raptor, const Player *player)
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
