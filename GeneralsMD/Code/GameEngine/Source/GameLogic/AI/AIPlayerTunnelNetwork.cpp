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

// AIPlayerTunnelNetwork.cpp ///////////////////////////////////////////////////////////////////
// GLA tunnels as one transport network for the defense of outlying tunnels.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;

// GeneralsX @feature Bluejanis 18/12/2026 Like a GLA player: idle units at home ride the network
// to an outlying tunnel under attack instead of walking, and only healthy fighters leave there.
void AIPlayer::reinforceThroughTunnels()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	const UnsignedInt second = LOGICFRAMES_PER_SECOND;
	TunnelTracker *network = m_player->getTunnelSystem();
	// The Sneak Attack has the network while it loads, flies and raids.
	if (now % (2 * second) != 0 || !network || m_sneakLoading || now < m_sneakOrders ||
	    (m_sneakExit != INVALID_ID && now < m_sneakWave + 30 * second))
		return;

	Object *home = nullptr, *besieged = nullptr;
	Int worst = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || !wingFinished(o) || !o->isKindOf(KINDOF_STRUCTURE) ||
		    !o->getContain() || !o->getContain()->isTunnelContain() || isSneakAttackTunnel(o))
			continue;
		const Coord3D &pos = *o->getPosition();
		if (isInOwnBase(&pos))
		{
			if (!home || wingDist(pos, m_baseCenter) < wingDist(*home->getPosition(), m_baseCenter))
				home = o;
			continue;
		}
		const Int threat = armedValueNear(pos, 450.0f, FALSE) - armedValueNear(pos, 450.0f, TRUE);
		if (threat > worst)
		{
			worst = threat;
			besieged = o;
		}
	}
	if (!besieged || !home || worst < 300)
		return;

	auto fighter = [](const Object *o) {
		return o->isKindOf(KINDOF_CAN_ATTACK) && !o->isKindOf(KINDOF_DOZER) && !o->isKindOf(KINDOF_HARVESTER) &&
		       !o->isKindOf(KINDOF_AIRCRAFT) && o->getAI();
	};
	// Units healing in the network stay inside.
	Object *riders[64];
	Int exits = 0;
	for (Object *o : *network->getContainedItemsList())
	{
		const BodyModuleInterface *body = o->getBodyModule();
		if (exits < 64 && fighter(o) && body && body->getHealth() >= 0.7f * body->getMaxHealth())
			riders[exits++] = o;
	}
	Int value = 0;
	for (Int i = 0; i < exits; ++i)
	{
		riders[i]->getAI()->aiExit(besieged, CMD_FROM_AI);
		value += riders[i]->getTemplate()->calcCostToBuild(m_player);
	}

	Int entering = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || o->isEffectivelyDead() || o->isContained() || !fighter(o))
			continue;
		const Object *destination = o->getAI()->getEnterTarget();
		if (destination && destination->getContain() && destination->getContain()->isTunnelContain())
			value += o->getTemplate()->calcCostToBuild(m_player);
	}
	for (Object *o = TheGameLogic->getFirstObject(); o && value < worst * 3 / 2; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != m_player || o->isEffectivelyDead() || o->isContained() || !fighter(o) ||
		    !o->getAI()->isIdle() || !isInOwnBase(o->getPosition()) || !network->isValidContainerFor(o, FALSE) ||
		    (TheGameLogic->followsAIRules(AI_RULES_BOUND_UNITS) && maverickIsBound(o)))
			continue;
		o->getAI()->aiEnter(home, CMD_FROM_AI);
		value += o->getTemplate()->calcCostToBuild(m_player);
		++entering;
	}
	if (!exits && !entering)
		return;
	if (TheGlobalData->m_aiTrace)
		printf("GX_TUNNEL_RELIEF %u %d %d %d %d %d\n", now, m_player->getPlayerIndex(), int(besieged->getID()), worst, exits, entering);
	m_strategy = "Tunnel relief";
}
