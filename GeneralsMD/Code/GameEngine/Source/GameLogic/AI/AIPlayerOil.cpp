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

// AIPlayerOil.cpp /////////////////////////////////////////////////////////////////////////////
// GLA oil play: derrick captures and tunnels beside them.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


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
