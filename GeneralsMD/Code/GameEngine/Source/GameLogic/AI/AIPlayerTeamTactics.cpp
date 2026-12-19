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

// AIPlayerTeamTactics.cpp /////////////////////////////////////////////////////////////////////
// Per-unit orders of the tactics pass: defense, escorts, flanks, kiting and transports.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "MaverickAI.h"

using namespace MaverickAI;


// Orders for every unit of every team, from what doTactics saw this pass.
void AIPlayer::commandTeams(const TacticsScan &scan)
{
	const UnsignedInt now = scan.now;
	const Real homeRadiusSqr = scan.homeRadiusSqr;
	const Int me = scan.me;
	const Bool baseUnderAttack = scan.baseUnderAttack;
	const Team *const *assemblingTeams = scan.assemblingTeams;
	const Int numAssembling = scan.numAssembling;
	Object *flankHarvester = scan.flankHarvester;
	const Int totalGroundCombat = scan.totalGroundCombat;
	const Coord3D &exposedSupplyPos = scan.exposedSupplyPos;
	const Bool hasExposedSupply = scan.hasExposedSupply;
	Object *exposedArtillery = scan.exposedArtillery;
	Object *threatenedRaider = scan.threatenedRaider;
	const Bool defendingHome = scan.defendingHome;
	const Bool adaptive = scan.adaptive;
	const OffensivePlan &plan = scan.plan;
	const Bool assemble = scan.assemble;
	// GeneralsX @performance fbraz3 03/12/2026 Lazily cache combat allies & neighbor counts once per doTactics pass when needed
	std::vector<MaverickCombatAllyInfo> combatAllies;
	Bool combatAlliesBuilt = FALSE;
	Int rallied = 0;
	Int defendersSent = 0;
	Int supplyGuardsSent = 0;
	Int artilleryEscortsSent = 0;
	Int detectorEscortsSent = 0;
	Int flankersSent = 0;
	Int fogPressSent = 0;

	// From 178 a power plant counts more while it keeps known base defenses running. From 179: the known
	// enemy base defenses that shoot at the ground, and whether own artillery near each outranges it.
	const Bool artillerySiege = TheGameLogic->followsAIRules( AI_RULES_ARTILLERY_SIEGE );
	Bool poweredDefenses[MAX_PLAYER_COUNT] = {};
	Object *defenses[32];
	Real defenseRange[32];
	Bool covered[32] = {};
	Int defenseCount = 0;
	if( TheGameLogic->followsAIRules( AI_RULES_SIEGE_FOCUS ) )
	{
		for( Object *o = TheGameLogic->getFirstObject(); o; o = o->getNextObject() )
		{
			if( !o->isKindOf( KINDOF_FS_BASE_DEFENSE ) || o->isEffectivelyDead() || o->testStatus( OBJECT_STATUS_UNDER_CONSTRUCTION ) ||
				m_player->getRelationship( o->getTeam() ) != ENEMIES || !maverickKnowsAbout( o, me ) )
				continue;
			const Int owner = o->getControllingPlayer()->getPlayerIndex();
			if( o->isKindOf( KINDOF_POWERED ) && owner >= 0 && owner < MAX_PLAYER_COUNT )
				poweredDefenses[owner] = TRUE;
			const Real reach = maverickGroundReach( o );
			if( artillerySiege && defenseCount < 32 && reach > 0.0f && !maverickIsPureAASupport( o ) )
			{
				defenseRange[defenseCount] = reach;
				defenses[defenseCount++] = o;
			}
		}
		for( Object *o = TheGameLogic->getFirstObject(); o && defenseCount; o = o->getNextObject() )
		{
			if( o->getControllingPlayer() != m_player || o->isEffectivelyDead() || o->isContained() || !maverickIsLongRangeSiege( o ) )
				continue;
			const Real reach = maverickGroundReach( o );
			for( Int i = 0; i < defenseCount; ++i )
				covered[i] = covered[i] || (reach >= defenseRange[i] + 25.0f &&
					sqr( o->getPosition()->x - defenses[i]->getPosition()->x ) + sqr( o->getPosition()->y - defenses[i]->getPosition()->y ) < sqr( 900.0f ));
		}
	}
	const auto siegeValue = [&poweredDefenses]( const Object *structure ) {
		const Int owner = structure->getControllingPlayer() ? structure->getControllingPlayer()->getPlayerIndex() : -1;
		return maverickSiegeValue( structure, owner >= 0 && owner < MAX_PLAYER_COUNT && poweredDefenses[owner] );
	};

	for( Player::PlayerTeamList::const_iterator t = m_player->getPlayerTeams()->begin(); t != m_player->getPlayerTeams()->end(); ++t )
	{
		for( DLINK_ITERATOR<Team> iter = (*t)->iterate_TeamInstanceList(); !iter.done(); iter.advance() )
		{
			Team *team = iter.cur();
			if( team == nullptr )
				continue;
			const Bool isTeamAssembling = maverickInTeamArray( team, assemblingTeams, numAssembling );

			for( DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance() )
			{
				Object *unit = objIter.cur();
				if( unit == nullptr || unit->isEffectivelyDead() || unit->isContained() )
					continue;
				if (isRadarVan(unit->getTemplate()))
					continue;
				if (wingGuardAssigned(unit->getID())) continue;
				if (m_wingRole!=WingPocket && isRushAI() && unit->isKindOf(KINDOF_AIRCRAFT))
				{
					const AsciiString name = unit->getTemplate()->getName();
					if (strstr(name.str(), "VehicleHelix"))
						rushUseHelix(unit, m_player, m_baseCenter,
							m_maverickLastEnemyFrame ? &m_maverickLastEnemyPos : nullptr);
					else if (strstr(name.str(), "JetRaptor"))
						rushUseRaptor(unit, m_player);
				}
				if( unit->isKindOf( KINDOF_STRUCTURE ) || unit->isKindOf( KINDOF_DOZER ) || unit->isKindOf( KINDOF_HARVESTER ) || unit->isKindOf( KINDOF_AIRCRAFT ) )
					continue;
				if( unit->getID() == m_capturerID || unit->getID() == m_hijackerID || unit->getID() == m_scoutID[0] || unit->getID() == m_scoutID[1] )
					continue;
				AIUpdateInterface *ai = unit->getAI();
				if( ai == nullptr )
					continue;

				const Coord3D *pos = unit->getPosition();

				// GeneralsX @feature fbraz3 01/12/2026 Escort mobile healers (e.g., Ambulance) behind active combat blobs
				if( maverickIsMobileHealer( unit ) )
				{
					Object *bestFrontBlob = nullptr;
					Real bestFrontBlobSqr = 0.0f;
					Object *bestAnyBlob = nullptr;
					Real bestAnyBlobSqr = 0.0f;
					Object *bestFrontSolo = nullptr;
					Real bestFrontSoloSqr = 0.0f;
					Object *bestAnyCombat = nullptr;
					Real bestAnyCombatSqr = 0.0f;
					if( !combatAlliesBuilt )
					{
						maverickBuildCombatAllies( m_player, combatAllies );
						combatAlliesBuilt = TRUE;
					}
					const size_t numCombatAllies = combatAllies.size();
					for( size_t ci = 0; ci < numCombatAllies; ++ci )
					{
						const MaverickCombatAllyInfo &ca = combatAllies[ ci ];
						if( ca.obj == unit || !ca.canAttack )
							continue;
						Object *ally = ca.obj;
						const Real d = sqr( ca.x - pos->x ) + sqr( ca.y - pos->y );
						const Real dHome = sqr( ca.x - m_baseCenter.x ) + sqr( ca.y - m_baseCenter.y );
						const Bool inBlob = (ca.neighbors350 >= 1);
						if( dHome > homeRadiusSqr )
						{
							if( inBlob && (bestFrontBlob == nullptr || d < bestFrontBlobSqr) )
							{
								bestFrontBlob = ally;
								bestFrontBlobSqr = d;
							}
							if( bestFrontSolo == nullptr || d < bestFrontSoloSqr )
							{
								bestFrontSolo = ally;
								bestFrontSoloSqr = d;
							}
						}
						if( inBlob && (bestAnyBlob == nullptr || d < bestAnyBlobSqr) )
						{
							bestAnyBlob = ally;
							bestAnyBlobSqr = d;
						}
						if( bestAnyCombat == nullptr || d < bestAnyCombatSqr )
						{
							bestAnyCombat = ally;
							bestAnyCombatSqr = d;
						}
					}
					Object *escortTarget = bestFrontBlob ? bestFrontBlob : (bestAnyBlob ? bestAnyBlob : (bestFrontSolo ? bestFrontSolo : bestAnyCombat));
					if( escortTarget != nullptr )
					{
						const Coord3D *cPos = escortTarget->getPosition();
						const Real bx = m_baseCenter.x - cPos->x;
						const Real by = m_baseCenter.y - cPos->y;
						const Real blen = WWMath::Sqrtf( bx * bx + by * by );
						if( blen > 1.0f )
						{
							Coord3D escort;
							escort.x = cPos->x + WWMath::Div_Safe( bx, blen, 0.0f ) * 140.0f;
							escort.y = cPos->y + WWMath::Div_Safe( by, blen, 0.0f ) * 140.0f;
							escort.z = TheTerrainLogic->getGroundHeight( escort.x, escort.y );
							if( sqr( pos->x - escort.x ) + sqr( pos->y - escort.y ) > sqr( 180.0f ) )
								ai->aiMoveToPosition( &escort, CMD_FROM_AI );
						}
					}
					continue;
				}

				const Real distHomeSqr = sqr( pos->x - m_baseCenter.x ) + sqr( pos->y - m_baseCenter.y );
				const Bool isPureAASupport = maverickIsPureAASupport( unit );

				// Other mobile detectors can escort combat groups.
				if( isPureAASupport && distHomeSqr <= homeRadiusSqr && !unit->isKindOf( KINDOF_CAN_ATTACK ) &&
					ai->isIdle() && detectorEscortsSent < 1 )
				{
					Object *bestFrontBlob = nullptr;
					Real bestFrontBlobSqr = 0.0f;
					if( !combatAlliesBuilt )
					{
						maverickBuildCombatAllies( m_player, combatAllies );
						combatAlliesBuilt = TRUE;
					}
					const size_t numCombatAllies = combatAllies.size();
					for( size_t ci = 0; ci < numCombatAllies; ++ci )
					{
						const MaverickCombatAllyInfo &ca = combatAllies[ ci ];
						if( ca.obj == unit || !ca.canAttack )
							continue;
						Object *ally = ca.obj;
						const Real dHome = sqr( ca.x - m_baseCenter.x ) + sqr( ca.y - m_baseCenter.y );
						if( dHome <= homeRadiusSqr || ca.neighbors350 < 1 )
							continue;
						const Real d = sqr( ca.x - pos->x ) + sqr( ca.y - pos->y );
						if( bestFrontBlob == nullptr || d < bestFrontBlobSqr )
						{
							bestFrontBlob = ally;
							bestFrontBlobSqr = d;
						}
					}
					if( bestFrontBlob != nullptr )
					{
						Coord3D escort = maverickComputeOffsetToward( *bestFrontBlob->getPosition(), m_baseCenter, 160.0f );
						ai->aiMoveToPosition( &escort, CMD_FROM_AI );
						++detectorEscortsSent;
						continue;
					}
				}
				if( isPureAASupport && distHomeSqr > homeRadiusSqr )
				{
					Bool hasNearbyAlly = FALSE;
					Object *nearestCombat = nullptr;
					Real nearestCombatSqr = 0.0f;
					for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
					{
						if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
							continue;
						if( !ally->isKindOf( KINDOF_CAN_ATTACK ) || ally->isKindOf( KINDOF_STRUCTURE ) || ally->isKindOf( KINDOF_AIRCRAFT ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) )
							continue;
						const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
						if( d <= sqr( 450.0f ) )
						{
							hasNearbyAlly = TRUE;
							break;
						}
						if( nearestCombat == nullptr || d < nearestCombatSqr )
						{
							nearestCombat = ally;
							nearestCombatSqr = d;
						}
					}
					if( !hasNearbyAlly )
					{
						Coord3D regroup = (nearestCombat != nullptr) ? *nearestCombat->getPosition() : m_baseCenter;
						ai->aiMoveToPosition( &regroup, CMD_FROM_AI );
						continue;
					}
				}

				const BodyModuleInterface *body = unit->getBodyModule();
				const Real maxHp = (body != nullptr) ? body->getMaxHealth() : 0.0f;
				const Real hpRatio = (body != nullptr && maxHp > 0.0f) ? WWMath::Div_Safe( body->getHealth(), maxHp, 1.0f ) : 1.0f;

				// GeneralsX @feature fbraz3 01/12/2026 Combat transport loading (multi-slot, staging-friendly) and low-HP evacuation
				ContainModuleInterface *contain = unit->getContain();
				const Bool isCombatTransport = (contain != nullptr && contain->isPassengerAllowedToFire());
				if( isCombatTransport )
				{
					if( hpRatio < 0.20f && contain->getContainCount() > 0 )
					{
						ai->aiEvacuate( FALSE, CMD_FROM_AI );
						continue;
					}
					const Bool nearStaging = (distHomeSqr <= sqr( m_baseRadius * 2.0f ));
					if( (ai->isIdle() || nearStaging) && contain->getContainMax() > 0 && contain->getContainCount() < (UnsignedInt)contain->getContainMax() )
					{
						UnsignedInt slotsLeft = (UnsignedInt)contain->getContainMax() - contain->getContainCount();
						for( Object *ally = TheGameLogic->getFirstObject(); ally && slotsLeft > 0; ally = ally->getNextObject() )
						{
							if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
								continue;
							if( !ally->isKindOf( KINDOF_INFANTRY ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) )
								continue;
							if( ally->getID() == m_capturerID || ally->getID() == m_hijackerID || ally->getID() == m_scoutID[0] || ally->getID() == m_scoutID[1] )
								continue;
							AIUpdateInterface *infAI = ally->getAI();
							if( infAI == nullptr || infAI->isAttacking() )
								continue;
							if( !contain->isValidContainerFor( ally, true ) )
								continue;
							const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
							if( d <= sqr( 600.0f ) )
							{
								infAI->aiEnter( unit, CMD_FROM_AI );
								--slotsLeft;
							}
						}
					}
				}

				if( isTeamAssembling )
					continue;
				if( !baseUnderAttack && hpRatio < 0.70f && distHomeSqr <= homeRadiusSqr )
					continue;

				// GeneralsX @feature fbraz3 01/12/2026 Dynamic mobile defense around threatened supplies/dozers (prioritized over raids)
				if( threatenedRaider != nullptr && defendersSent < 4 && ai->isIdle() && hpRatio >= 0.55f &&
					!isPureAASupport && unit->isKindOf( KINDOF_CAN_ATTACK ) && distHomeSqr <= sqr( m_baseRadius * 2.5f ) )
				{
					const Real dRaiderSqr = sqr( pos->x - threatenedRaider->getPosition()->x ) + sqr( pos->y - threatenedRaider->getPosition()->y );
					if( dRaiderSqr <= sqr( 1200.0f ) && unit->isAbleToAttack() &&
						unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, threatenedRaider, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
					{
						ai->aiAttackObject( threatenedRaider, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						++defendersSent;
						continue;
					}
				}

				// GeneralsX @feature fbraz3 01/12/2026 Assign 1 mobile guard to unprotected Supply Center / expansion
				if( !defendingHome && hasExposedSupply && supplyGuardsSent < 1 && totalGroundCombat >= 4 && ai->isIdle() && hpRatio >= 0.70f &&
					!isPureAASupport && unit->isKindOf( KINDOF_CAN_ATTACK ) && distHomeSqr <= sqr( m_baseRadius * 2.5f ) )
				{
					ai->aiGuardPosition( &exposedSupplyPos, GUARDMODE_NORMAL, CMD_FROM_AI );
					++supplyGuardsSent;
					continue;
				}

				if (assemble && !isTeamAssembling && !isPureAASupport && hpRatio >= 0.70f && ai->isIdle() &&
					rallied < (totalGroundCombat * 2) / 3 && m_influence.enemyAt(plan.rally.x, plan.rally.y) == 0.0f &&
					TheAI->pathfinder()->clientSafeQuickDoesPathExist(ai->getLocomotorSet(), pos, &plan.rally))
				{
					if (sqr(pos->x - plan.rally.x) + sqr(pos->y - plan.rally.y) > sqr(110.0f))
						ai->aiMoveToPosition(&plan.rally, CMD_FROM_AI);
					++rallied;
					m_strategy = "Assembling attack";
					continue;
				}
				if (isRushAI() && isCombatTransport && rushKiteTransport(unit, m_player, m_influence))
					continue;

				const Real range = maverickAttackRange( unit );

				// GeneralsX @feature fbraz3 01/12/2026 Paired or loaded-transport flank harassment only (never solo trickle vehicles)
				if( !defendingHome && flankHarvester != nullptr && flankersSent < 2 && ai->isIdle() && hpRatio >= 0.75f &&
					!isPureAASupport && unit->isKindOf( KINDOF_VEHICLE ) && unit->isKindOf( KINDOF_CAN_ATTACK ) && range < 300.0f &&
					unit->isAbleToAttack() && unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, flankHarvester, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
				{
					const Bool isLoadedRaider = (isCombatTransport && contain->getContainCount() >= 2);
					Object *partner = nullptr;
					if( !isLoadedRaider )
					{
						Real bestPartnerSqr = sqr( 350.0f );
						for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
						{
							if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
								continue;
							if( maverickInTeamArray( ally->getTeam(), assemblingTeams, numAssembling ) )
								continue;
							if( !ally->isKindOf( KINDOF_VEHICLE ) || !ally->isKindOf( KINDOF_CAN_ATTACK ) || ally->isKindOf( KINDOF_AIRCRAFT ) ||
								ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) || maverickIsPureAASupport( ally ) )
								continue;
							if( ally->getID() == m_capturerID || ally->getID() == m_hijackerID || ally->getID() == m_scoutID[0] || ally->getID() == m_scoutID[1] )
								continue;
							AIUpdateInterface *pAI = ally->getAI();
							const BodyModuleInterface *pBody = ally->getBodyModule();
							const Real pMaxHp = (pBody != nullptr) ? pBody->getMaxHealth() : 0.0f;
							const Real pHp = (pBody != nullptr && pMaxHp > 0.0f) ? WWMath::Div_Safe( pBody->getHealth(), pMaxHp, 1.0f ) : 1.0f;
							if( pAI == nullptr || !pAI->isIdle() || pHp < 0.75f || maverickAttackRange( ally ) >= 300.0f )
								continue;
							const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
							if( d <= bestPartnerSqr && ally->isAbleToAttack() &&
								ally->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, flankHarvester, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
							{
								bestPartnerSqr = d;
								partner = ally;
							}
						}
					}
					if( isLoadedRaider || partner != nullptr )
					{
						ai->aiAttackObject( flankHarvester, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						++flankersSent;
						if( partner != nullptr )
						{
							partner->getAI()->aiAttackObject( flankHarvester, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							++flankersSent;
						}
						continue;
					}
				}

				if( distHomeSqr <= homeRadiusSqr )
					continue;

				const Real enemyThreat = m_influence.enemyAt( pos->x, pos->y );
				const Real friendPower = m_influence.friendAt( pos->x, pos->y );

				// Keep long-range siege/artillery and loaded combat transports kiting to safer influence cells
				const Bool shouldArtilleryKite = (range >= 300.0f && enemyThreat > 0.0f && !ai->isMoving());
				const Bool shouldTransportKite = (isCombatTransport && contain->getContainCount() > 0 && range >= 140.0f && enemyThreat > friendPower * 1.1f && !ai->isMoving());
				if( shouldArtilleryKite || shouldTransportKite )
				{
					Coord3D back;
					if( maverickFindBestSafeStep( m_influence, *pos, m_baseCenter, 150.0f, back ) )
					{
						ai->aiAttackMoveToPosition( &back, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						continue;
					}
				}

				// GeneralsX @feature Bluejanis 18/12/2026 From 179 artillery that outranges a base defense shells it,
				// and the short-range units wait outside its reach meanwhile instead of driving into it.
				if( artillerySiege && defenseCount && !defendingHome && unit->isKindOf( KINDOF_CAN_ATTACK ) &&
					unit->isAbleToAttack() && !isPureAASupport )
				{
					Int nearest = -1;
					Real nearestSqr = FLT_MAX;
					for( Int i = 0; i < defenseCount; ++i )
					{
						const Real dSqr = sqr( pos->x - defenses[i]->getPosition()->x ) + sqr( pos->y - defenses[i]->getPosition()->y );
						if( dSqr < sqr( defenseRange[i] + 450.0f ) && dSqr < nearestSqr )
						{
							nearest = i;
							nearestSqr = dSqr;
						}
					}
					if( nearest >= 0 )
					{
						Object *defense = defenses[nearest];
						const Real reach = defenseRange[nearest];
						const Object *victim = ai->getCurrentVictim();
						const BodyModuleInterface *defenseBody = defense->getBodyModule();
						const Bool finishing = victim == defense && defenseBody &&
							defenseBody->getHealth() < 0.35f * defenseBody->getMaxHealth();
						if( maverickGroundReach( unit ) >= reach + 25.0f )
						{
							if( !(victim && victim->isKindOf( KINDOF_FS_BASE_DEFENSE )) &&
								unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, defense, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
							{
								ai->aiAttackObject( defense, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
								continue;
							}
						}
						else if( covered[nearest] && nearestSqr < sqr( reach + 60.0f ) && !finishing )
						{
							Coord3D back = maverickComputeOffsetToward( *defense->getPosition(), m_baseCenter, reach + 130.0f );
							back.z = TheTerrainLogic->getGroundHeight( back.x, back.y );
							ai->aiMoveToPosition( &back, CMD_FROM_AI );
							continue;
						}
					}
				}

				// Keep long-range siege/artillery behind its heavy frontline screen
				if( maverickIsLongRangeSiege( unit ) )
				{
					Object *screenAlly = nullptr;
					Real bestScreenSqr = sqr( 650.0f );
					const Real unitDistHome = WWMath::Sqrtf( distHomeSqr );
					for( Object *ally = TheGameLogic->getFirstObject(); ally; ally = ally->getNextObject() )
					{
						if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
							continue;
						if( !maverickIsHeavyFrontliner( ally ) )
							continue;
						const Real d = sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y );
						if( d > bestScreenSqr )
							continue;
						const Real allyDistHome = WWMath::Sqrtf( sqr( ally->getPosition()->x - m_baseCenter.x ) + sqr( ally->getPosition()->y - m_baseCenter.y ) );
						if( unitDistHome > allyDistHome + 80.0f )
						{
							bestScreenSqr = d;
							screenAlly = ally;
						}
					}
					if( screenAlly != nullptr )
					{
						Coord3D standoff = maverickComputeOffsetToward( *screenAlly->getPosition(), m_baseCenter, 200.0f );
						if( sqr( pos->x - standoff.x ) + sqr( pos->y - standoff.y ) > sqr( 120.0f ) )
						{
							ai->aiAttackMoveToPosition( &standoff, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							continue;
						}
					}
				}

				// GeneralsX @feature Bluejanis 18/12/2026 From 178 a unit shooting at a Command Center or barracks switches
				// to the supply center, power plant, Propaganda or Strategy Center or factory next to it.
				if( TheGameLogic->followsAIRules( AI_RULES_SIEGE_FOCUS ) && unit->isKindOf( KINDOF_CAN_ATTACK ) &&
					unit->isAbleToAttack() && !isPureAASupport )
				{
					const Object *victim = ai->getCurrentVictim();
					const Bool onStructure = victim && victim->isKindOf( KINDOF_STRUCTURE ) && !victim->isKindOf( KINDOF_FS_BASE_DEFENSE );
					if( onStructure || (ai->isIdle() && enemyThreat == 0.0f) )
					{
						const Int current = onStructure ? siegeValue( victim ) : 0;
						Object *better = nullptr;
						Real bestValue = current + 25.0f;
						const Real reachSqr = sqr( range + 350.0f );
						for( Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject() )
						{
							if( enemy == victim || !enemy->isKindOf( KINDOF_STRUCTURE ) || enemy->isKindOf( KINDOF_FS_BASE_DEFENSE ) ||
								enemy->isEffectivelyDead() || m_player->getRelationship( enemy->getTeam() ) != ENEMIES ||
								!maverickKnowsAbout( enemy, me ) || TheGameLogic->isNoRushProtected( enemy, m_player ) )
								continue;
							const Real dSqr = sqr( enemy->getPosition()->x - pos->x ) + sqr( enemy->getPosition()->y - pos->y );
							if( dSqr > reachSqr )
								continue;
							const Real value = siegeValue( enemy ) - WWMath::Sqrtf( dSqr ) * 0.05f;
							if( value <= bestValue ||
								unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, enemy, CMD_FROM_AI ) < ATTACKRESULT_POSSIBLE_AFTER_MOVING )
								continue;
							bestValue = value;
							better = enemy;
						}
						if( better != nullptr )
						{
							ai->aiAttackObject( better, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							continue;
						}
					}
				}

				// Focus-fire high-value targets (Ambulances, loaded transports, Dozers/Harvesters, red-HP units, detectors)
				if( ai->isIdle() && unit->isKindOf( KINDOF_CAN_ATTACK ) && unit->isAbleToAttack() && enemyThreat > 0.0f )
				{
					Object *bestTarget = nullptr;
					Real bestScore = 150.0f;
					const Real scanRadiusSqr = sqr( range + 220.0f );
					for( Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject() )
					{
						if( enemy->isEffectivelyDead() || m_player->getRelationship( enemy->getTeam() ) != ENEMIES || !maverickKnowsAbout( enemy, me ) )
							continue;
						const Real dSqr = sqr( enemy->getPosition()->x - pos->x ) + sqr( enemy->getPosition()->y - pos->y );
						if( dSqr > scanRadiusSqr )
							continue;
						if( unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, enemy, CMD_FROM_AI ) < ATTACKRESULT_POSSIBLE_AFTER_MOVING )
							continue;
						const Real score = maverickScoreTarget( unit, enemy );
						if( score > bestScore )
						{
							bestScore = score;
							bestTarget = enemy;
						}
					}
					if( bestTarget != nullptr )
					{
						ai->aiAttackObject( bestTarget, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
						continue;
					}
				}

				// Position heavy frontline armor ahead of exposed long-range artillery
				if( !defendingHome && exposedArtillery != nullptr && artilleryEscortsSent < 2 &&
					maverickIsHeavyFrontliner( unit ) && ai->isIdle() && hpRatio >= 0.55f && enemyThreat == 0.0f )
				{
					const Coord3D *artPos = exposedArtillery->getPosition();
					if( sqr( pos->x - artPos->x ) + sqr( pos->y - artPos->y ) <= sqr( 700.0f ) )
					{
						Coord3D forwardRef;
						if( m_maverickLastEnemyFrame > 0 && (now - m_maverickLastEnemyFrame) <= (UnsignedInt)(90 * LOGICFRAMES_PER_SECOND) &&
							sqr( m_maverickLastEnemyPos.x - artPos->x ) + sqr( m_maverickLastEnemyPos.y - artPos->y ) > sqr( 200.0f ) )
						{
							forwardRef = m_maverickLastEnemyPos;
						}
						else
						{
							forwardRef.x = artPos->x + (artPos->x - m_baseCenter.x);
							forwardRef.y = artPos->y + (artPos->y - m_baseCenter.y);
							forwardRef.z = TheTerrainLogic->getGroundHeight( forwardRef.x, forwardRef.y );
						}
						Coord3D screenPos = maverickComputeOffsetToward( *artPos, forwardRef, 180.0f );
						if( sqr( pos->x - screenPos.x ) + sqr( pos->y - screenPos.y ) > sqr( 140.0f ) )
						{
							ai->aiAttackMoveToPosition( &screenPos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							++artilleryEscortsSent;
							continue;
						}
					}
				}

				// GeneralsX @feature fbraz3 01/12/2026 Regroup lone stragglers and push cohesive blobs together across Fog of War
				if( (!adaptive || (!TheGameLogic->isNoRushActive() && !plan.shared && !plan.launch)) && !isPureAASupport && enemyThreat == 0.0f && ai->isIdle() && unit->isKindOf( KINDOF_CAN_ATTACK ) )
				{
					if( !combatAlliesBuilt )
					{
						maverickBuildCombatAllies( m_player, combatAllies );
						combatAlliesBuilt = TRUE;
					}
					const size_t numCombatAllies = combatAllies.size();
					Int nearbyAllies = 0;
					for( size_t ci = 0; ci < numCombatAllies; ++ci )
					{
						if( combatAllies[ ci ].obj == unit )
						{
							nearbyAllies = combatAllies[ ci ].neighbors450;
							break;
						}
					}
					if( nearbyAllies == 0 )
					{
						Object *blobAnchor = nullptr;
						Real bestAnchorSqr = 0.0f;
						for( size_t ci = 0; ci < numCombatAllies; ++ci )
						{
							const MaverickCombatAllyInfo &ca = combatAllies[ ci ];
							if( ca.obj == unit || ca.neighbors450 < 1 )
								continue;
							Object *ally = ca.obj;
							const Real d = sqr( ca.x - pos->x ) + sqr( ca.y - pos->y );
							if( blobAnchor == nullptr || d < bestAnchorSqr )
							{
								blobAnchor = ally;
								bestAnchorSqr = d;
							}
						}
						Coord3D regroup = (blobAnchor != nullptr) ? *blobAnchor->getPosition() : m_baseCenter;
						ai->aiMoveToPosition( &regroup, CMD_FROM_AI );
						continue;
					}

					if( !defendingHome && (nearbyAllies >= 2 || friendPower >= 1200.0f) && unit->isAbleToAttack() )
					{
						Object *knownStruct = nullptr;
						Real bestStructSqr = sqr( 2500.0f );
						for( Object *enemy = TheGameLogic->getFirstObject(); enemy; enemy = enemy->getNextObject() )
						{
							if( enemy->isEffectivelyDead() || !enemy->isKindOf( KINDOF_STRUCTURE ) ||
								m_player->getRelationship( enemy->getTeam() ) != ENEMIES || !maverickKnowsAbout( enemy, me ) )
								continue;
							const Real dSqr = sqr( enemy->getPosition()->x - pos->x ) + sqr( enemy->getPosition()->y - pos->y );
							if( dSqr < bestStructSqr &&
								unit->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, enemy, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
							{
								bestStructSqr = dSqr;
								knownStruct = enemy;
							}
						}
						const Bool useFogPos = (knownStruct == nullptr && fogPressSent == 0 && m_maverickLastEnemyFrame > 0 &&
							(now - m_maverickLastEnemyFrame) <= (UnsignedInt)(60 * LOGICFRAMES_PER_SECOND));
						if( knownStruct != nullptr || useFogPos )
						{
							Coord3D pressPos = (knownStruct != nullptr) ? *knownStruct->getPosition() : m_maverickLastEnemyPos;
							Coord3D siegeStandoff = maverickComputeOffsetToward( pressPos, m_baseCenter, 240.0f );
							if( maverickIsLongRangeSiege( unit ) )
							{
								if( knownStruct != nullptr && sqr( pos->x - pressPos.x ) + sqr( pos->y - pressPos.y ) <= sqr( maverickAttackRange( unit ) ) )
									ai->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
								else
								{
									ai->aiAttackMoveToPosition( &siegeStandoff, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									if( knownStruct == nullptr )
										++fogPressSent;
								}
							}
							else if( knownStruct != nullptr )
								ai->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
							else
							{
								ai->aiAttackMoveToPosition( &pressPos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
								++fogPressSent;
							}
							Int squadJoined = 0;
							for( Object *ally = TheGameLogic->getFirstObject(); ally && squadJoined < 5; ally = ally->getNextObject() )
							{
								if( ally == unit || ally->isEffectivelyDead() || ally->isContained() || ally->getControllingPlayer() != m_player )
									continue;
								if( maverickInTeamArray( ally->getTeam(), assemblingTeams, numAssembling ) )
									continue;
								if( ally->isKindOf( KINDOF_STRUCTURE ) || ally->isKindOf( KINDOF_AIRCRAFT ) || ally->isKindOf( KINDOF_DOZER ) || ally->isKindOf( KINDOF_HARVESTER ) || maverickIsPureAASupport( ally ) )
									continue;
								if( ally->getID() == m_capturerID || ally->getID() == m_hijackerID || ally->getID() == m_scoutID[0] || ally->getID() == m_scoutID[1] )
									continue;
								AIUpdateInterface *aAI = ally->getAI();
								const BodyModuleInterface *aBody = ally->getBodyModule();
								const Real aMaxHp = (aBody != nullptr) ? aBody->getMaxHealth() : 0.0f;
								const Real aHp = (aBody != nullptr && aMaxHp > 0.0f) ? WWMath::Div_Safe( aBody->getHealth(), aMaxHp, 1.0f ) : 1.0f;
								if( aAI == nullptr || !aAI->isIdle() || aHp < 0.55f )
									continue;
								if( sqr( ally->getPosition()->x - pos->x ) + sqr( ally->getPosition()->y - pos->y ) > sqr( 450.0f ) )
									continue;
								if( maverickIsLongRangeSiege( ally ) )
								{
									if( knownStruct != nullptr && ally->isAbleToAttack() &&
										sqr( ally->getPosition()->x - pressPos.x ) + sqr( ally->getPosition()->y - pressPos.y ) <= sqr( maverickAttackRange( ally ) ) &&
										ally->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, knownStruct, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
									{
										aAI->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									}
									else
									{
										aAI->aiAttackMoveToPosition( &siegeStandoff, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									}
									++squadJoined;
								}
								else if( knownStruct != nullptr )
								{
									if( ally->isAbleToAttack() &&
										ally->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, knownStruct, CMD_FROM_AI ) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING )
									{
										aAI->aiAttackObject( knownStruct, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
										++squadJoined;
									}
								}
								else
								{
									aAI->aiAttackMoveToPosition( &pressPos, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
									++squadJoined;
								}
							}
							continue;
						}
					}
				}

				// Kite back to best safe adjacent influence cell only when badly outnumbered and damaged
				if( enemyThreat > friendPower * 2.0f && (ai->isIdle() || (TheGameLogic->usesTeamStrategy() && ai->isAttacking() && !defendingHome)) )
				{
					Coord3D back;
					if( hpRatio < (TheGameLogic->usesTeamStrategy() ? 0.78f : 0.55f) && maverickFindBestSafeStep( m_influence, *pos, m_baseCenter, 120.0f, back ) )
					{
						ai->aiMoveToPosition( &back, CMD_FROM_AI );
					}
				}
			}
		}
	}
}
