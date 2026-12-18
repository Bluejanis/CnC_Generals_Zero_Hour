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

// AIPlayerMassStrike.cpp //////////////////////////////////////////////////////////////////////
// Superweapon aim at the densest enemy group.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


// Aim at the densest group of enemy units and buildings across all opponents.
Bool AIPlayer::findMassStrikeTarget(Coord3D *retPos, Real weaponRadius)
{
	struct Asset
	{
		Coord3D pos;
		Real value;
	};
	std::vector<Asset> assets;
	for (Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->isContained() || m_player->getRelationship(o->getTeam()) != ENEMIES ||
		    !(o->isKindOf(KINDOF_STRUCTURE) || o->isKindOf(KINDOF_INFANTRY) || o->isKindOf(KINDOF_VEHICLE) ||
		      o->isKindOf(KINDOF_AIRCRAFT)) ||
		    (o->isKindOf(KINDOF_AIRCRAFT) && o->isSignificantlyAboveTerrain()) ||
		    (isMaverickAI() && !maverickKnowsAbout(o, m_player->getPlayerIndex())) ||
		    TheGameLogic->isNoRushProtected(o, m_player))
			continue;
		Real value = o->getTemplate()->calcCostToBuild(o->getControllingPlayer());
		// Superweapons cannot destroy command centers or other superweapons.
		if (o->isKindOf(KINDOF_COMMANDCENTER) || o->isKindOf(KINDOF_FS_SUPERWEAPON))
			value /= 10;
		if (value > 0)
			assets.push_back({*o->getPosition(), value});
	}

	const Real radius = max(weaponRadius, 4 * PATHFIND_CELL_SIZE_F);
	auto damage = [&](const Coord3D &center) {
		Real total = 0;
		for (const Asset &asset : assets)
		{
			const Real distance = wingDist(asset.pos, center);
			if (distance < sqr(radius))
				total += asset.value * (1.0f - WWMath::Sqrtf(distance) / (2 * radius));
		}
		return total;
	};
	Real best = 0;
	Coord3D target = {};
	for (const Asset &asset : assets)
	{
		const Real value = damage(asset.pos);
		if (value > best)
		{
			best = value;
			target = asset.pos;
		}
	}
	if (best <= 0)
		return FALSE;

	Coord3D center = {};
	Real weight = 0;
	for (const Asset &asset : assets)
	{
		if (wingDist(asset.pos, target) < sqr(radius))
		{
			center.x += asset.pos.x * asset.value;
			center.y += asset.pos.y * asset.value;
			weight += asset.value;
		}
	}
	center.x /= weight;
	center.y /= weight;
	if (damage(center) > best)
		target = center;
	target.z = TheTerrainLogic->getGroundHeight(target.x, target.y);
	*retPos = target;
	return TRUE;
}
