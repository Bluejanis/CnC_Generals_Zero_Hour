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

// AIPlayerUnitAbilities.cpp ///////////////////////////////////////////////////////////////////
// Units press their own ability buttons: rocket pods, sniping crews, laser missiles, vehicle hacks.
///////////////////////////////////////////////////////////////////////////////////////////////////

// GeneralsX @feature ClaudeCode 19/12/2026 A player fires these by hand; the AI never did. EA's skirmish
// scripts press a few of them for some teams, Comanche rocket pods and Black Lotus's vehicle hack never.
// Zero Hour Reforged gave the idea. The decision holds no state, so saved games keep their format.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;

namespace
{
enum AbilityKind
{
	ABILITY_NONE,
	ABILITY_AREA,		// a weapon only a button fires, at the ground: Comanche rocket pods, Dragon fire wall
	ABILITY_SHOT,		// a weapon only a button fires, at a vehicle: Jarmen Kell's crew shot, the ECM tank
	ABILITY_LASER,		// Missile Defender's laser-guided missiles
	ABILITY_HACK		// Black Lotus shuts a vehicle down
};

struct Ability
{
	AbilityKind kind = ABILITY_NONE;
	const CommandButton *button = nullptr;
	SpecialPowerModuleInterface *power = nullptr;
	Weapon *weapon = nullptr;
	Real reach = 0.0f;
};

struct Enemy
{
	Object *obj;
	Real worth;
	Bool vehicle;
	Bool structure;
};

Bool upgradeReady(const Object *unit, const CommandButton *button)
{
	const UpgradeTemplate *upgrade = button->getUpgradeTemplate();
	if (!(button->getOptions() & NEED_UPGRADE) || !upgrade)
		return TRUE;
	if (upgrade->getUpgradeType() == UPGRADE_TYPE_PLAYER)
		return unit->getControllingPlayer() && unit->getControllingPlayer()->hasUpgradeComplete(upgrade);
	return unit->hasUpgrade(upgrade);
}

// The first button of the unit that is ready to press now.
Ability readyAbility(Object *unit)
{
	Ability found;
	const CommandSet *set = TheControlBar->findCommandSet(unit->getCommandSetString());
	for (Int i = 0; set && i < MAX_COMMANDS_PER_SET; ++i)
	{
		const CommandButton *button = set->getCommandButton(i);
		if (!button || (button->getOptions() & SCRIPT_ONLY) || !upgradeReady(unit, button))
			continue;
		const UnsignedInt options = button->getOptions();
		if (button->getCommandType() == GUI_COMMAND_FIRE_WEAPON)
		{
			if (options & (USES_MINE_CLEARING_WEAPONSET | NEED_TARGET_NEUTRAL_OBJECT | NEED_TARGET_ALLY_OBJECT))
				continue;
			const WeaponSlotType slot = button->getWeaponSlot();
			Weapon *weapon = unit->getWeaponInWeaponSlot(slot);
			// A slot the unit may pick by itself already fires.
			if (!weapon || (unit->getWeaponInWeaponSlotCommandSourceMask(slot) & (1 << CMD_FROM_AI)) ||
			    weapon->getStatus() != READY_TO_FIRE || weapon->getRemainingAmmo() == 0)
				continue;
			const AbilityKind kind = (options & NEED_TARGET_POS) ? ABILITY_AREA :
			    (options & NEED_TARGET_ENEMY_OBJECT) ? ABILITY_SHOT : ABILITY_NONE;
			if (kind == ABILITY_NONE)
				continue;
			found.kind = kind;
			found.button = button;
			found.weapon = weapon;
			found.reach = weapon->getAttackRange(unit);
			return found;
		}
		if (button->getCommandType() != GUI_COMMAND_SPECIAL_POWER || !button->getSpecialPowerTemplate())
			continue;
		const SpecialPowerType type = button->getSpecialPowerTemplate()->getSpecialPowerType();
		const AbilityKind kind = type == SPECIAL_MISSILE_DEFENDER_LASER_GUIDED_MISSILES ? ABILITY_LASER :
		    type == SPECIAL_BLACKLOTUS_DISABLE_VEHICLE_HACK ? ABILITY_HACK : ABILITY_NONE;
		SpecialPowerModuleInterface *power = kind != ABILITY_NONE ? unit->findSpecialPowerModuleInterface(type) : nullptr;
		const SpecialAbilityUpdate *update = power ? unit->findSpecialAbilityUpdate(type) : nullptr;
		if (!power || !update || update->isActive() || !power->isReady())
			continue;
		found.kind = kind;
		found.button = button;
		found.power = power;
		// StartAbilityRange in the data: 200 for the laser, 150 for the hack.
		found.reach = kind == ABILITY_LASER ? 200.0f : 150.0f;
		return found;
	}
	return found;
}

Bool hurtsAllies(const Player *player, const Coord3D &at, Real radius)
{
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || o->isKindOf(KINDOF_STRUCTURE) || o->isAirborneTarget())
			continue;
		if (o->getControllingPlayer() != player && player->getRelationship(o->getTeam()) != ALLIES)
			continue;
		if (wingDist(*o->getPosition(), at) < sqr(radius))
			return TRUE;
	}
	return FALSE;
}
}

void AIPlayer::doUnitAbilities()
{
	if (!TheGameLogic->followsAIRules(AI_RULES_UNIT_ABILITIES) || !m_player || !m_player->isPlayableSide() || !m_baseCenterSet)
		return;
	const UnsignedInt now = TheGameLogic->getFrame();
	if ((now + 3 * m_player->getPlayerIndex()) % LOGICFRAMES_PER_SECOND != 0)
		return;

	// Rocket pods cost little once the Comanches are there.
	const UpgradeTemplate *pods = TheUpgradeCenter->findUpgrade("Upgrade_ComancheRocketPods");
	Int comanches = 0;
	Object *casters[48];
	Int numCasters = 0;
	std::vector<Enemy> enemies;
	const Int me = m_player->getPlayerIndex();
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || o->testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION))
			continue;
		if (o->getControllingPlayer() == m_player)
		{
			if (o->isKindOf(KINDOF_STRUCTURE) || !o->getAI())
				continue;
			if (strstr(o->getTemplate()->getName().str(), "Comanche"))
				++comanches;
			if (numCasters < 48 && !o->isDisabled() && !o->testStatus(OBJECT_STATUS_IS_USING_ABILITY))
				casters[numCasters++] = o;
		}
		else if (m_player->getRelationship(o->getTeam()) == ENEMIES && maverickKnowsAbout(o, me) &&
		         !o->testStatus(OBJECT_STATUS_STEALTHED) && !o->isAirborneTarget())
		{
			const Player *owner = o->getControllingPlayer();
			const Real worth = owner ? INT_TO_REAL(o->getTemplate()->calcCostToBuild(owner)) : 0.0f;
			const Bool vehicle = o->isKindOf(KINDOF_VEHICLE) && !o->isKindOf(KINDOF_DRONE) && !o->isKindOf(KINDOF_AIRCRAFT);
			if (worth > 0.0f)
				enemies.push_back({o, worth, vehicle, o->isKindOf(KINDOF_STRUCTURE)});
		}
	}
	if (pods && comanches >= 2 && !m_player->hasUpgradeComplete(pods) && !m_player->hasUpgradeInProduction(pods) &&
	    m_player->getMoney()->countMoney() >= 1500)
		buildUpgrade("Upgrade_ComancheRocketPods");
	if (enemies.empty())
		return;

	for (Int c = 0; c < numCasters; ++c)
	{
		Object *unit = casters[c];
		AIUpdateInterface *ai = unit->getAI();
		// A unit on its way somewhere without a fight is travelling or retreating: leave it be.
		if (ai->isMoving() && !ai->getCurrentVictim())
			continue;
		const Ability ability = readyAbility(unit);
		if (ability.kind == ABILITY_NONE)
			continue;
		const Coord3D &pos = *unit->getPosition();
		const Real reach = ability.reach + 20.0f;
		Object *best = nullptr;
		Real bestWorth = 0.0f;
		for (const Enemy &e : enemies)
		{
			if (wingDist(*e.obj->getPosition(), pos) > sqr(reach))
				continue;
			Real worth = 0.0f;
			switch (ability.kind)
			{
				case ABILITY_AREA:
					// What the volley's spread covers around this one.
					for (const Enemy &n : enemies)
						if (wingDist(*n.obj->getPosition(), *e.obj->getPosition()) < sqr(60.0f))
							worth += n.worth;
					break;
				case ABILITY_SHOT:
					worth = e.vehicle && ability.weapon->estimateWeaponDamage(unit, e.obj) > 0.0f ? e.worth : 0.0f;
					break;
				case ABILITY_LASER:
					worth = e.vehicle ? e.worth : (e.structure ? e.worth * 0.5f : 0.0f);
					break;
				case ABILITY_HACK:
					worth = e.vehicle && !e.obj->isDisabled() ? e.worth : 0.0f;
					break;
				default:
					break;
			}
			if (worth > bestWorth)
			{
				best = e.obj;
				bestWorth = worth;
			}
		}
		// A volley of rockets is worth a tank or a building, not a lone soldier.
		if (!best || bestWorth < (ability.kind == ABILITY_AREA ? 700.0f : 400.0f))
			continue;
		const Coord3D &at = *best->getPosition();
		if (ability.kind == ABILITY_AREA)
		{
			if (hurtsAllies(m_player, at, 70.0f))
				continue;
			unit->doCommandButtonAtPosition(ability.button, &at, CMD_FROM_AI);
		}
		else
			unit->doCommandButtonAtObject(ability.button, best, CMD_FROM_AI);
		if (TheGlobalData->m_aiTrace)
			printf("GX_ABILITY %u %d %d %s %d %s %.0f\n", now, me, int(unit->getID()), unit->getTemplate()->getName().str(),
			       int(best->getID()), best->getTemplate()->getName().str(), bestWorth);
	}
}
