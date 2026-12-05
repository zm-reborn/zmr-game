#include "cbase.h"

#include "nav_area.h"
#include "nav_mesh.h"

#include "npcs/zmr_playerbot.h"
#include "npcs/zmr_zombiebase.h"

#include "zmr_bot_cvars.h"
#include "zmr_bot_dangermap.h"
#include "zmr_bot_squad.h"
#include "zmr_bot_tactics.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

namespace ZMBotTactics
{
    static const int NUM_RETREAT_DIRS = 12;
    static const float THREAT_SCAN_RANGE = 600.0f;

    float GetKeepAwayRange( CZMPlayerBot* pBot, CBaseEntity* pEnemy, bool bMelee )
    {
        if ( bMelee )
            return 32.0f;

        float flRange = pBot->IsLowHealth() ? 220.0f : 128.0f;

        CZMBaseZombie* pZombie = ToZMBaseZombie( pEnemy );
        if ( pZombie )
        {
            switch ( pZombie->GetZombieClass() )
            {
            case ZMCLASS_HULK:
                flRange = MAX( flRange, 250.0f );
                break;
            case ZMCLASS_IMMOLATOR:
                flRange = MAX( flRange, 300.0f );
                break;
            default:
                break;
            }
        }

        // Careful bots keep more distance, reckless ones less.
        flRange *= Lerp( pBot->GetCaution(), 0.8f, 1.25f );

        // Don't ask for more distance than our weapon can shoot from.
        float flWeaponLimit = MAX( 128.0f, pBot->GetMaxAttackDistance() * 0.8f );

        return MIN( flRange, flWeaponLimit );
    }

    bool FindRetreatPos( CZMPlayerBot* pBot, CBaseEntity* pMainThreat, float flDist, Vector& vecOut )
    {
        if ( !TheNavMesh )
            return false;

        // Worse bots panic and just back off in a straight line some of the time.
        if ( random->RandomFloat( 0.0f, 1.0f ) > ZMBots::DifficultyLerp( 0.5f, 1.0f ) )
            return false;

        const Vector vecMyPos = pBot->GetAbsOrigin();

        // Zombies close enough to matter.
        CUtlVector<Vector> threats;

        if ( pMainThreat )
            threats.AddToTail( pMainThreat->GetAbsOrigin() );

        CBaseEntity* pEnt = nullptr;
        while ( ( pEnt = gEntList.FindEntityByClassname( pEnt, "npc_*" ) ) != nullptr )
        {
            if ( pEnt == pMainThreat || !pEnt->IsBaseZombie() || !pEnt->IsAlive() )
                continue;

            if ( pEnt->GetAbsOrigin().DistToSqr( vecMyPos ) > ( THREAT_SCAN_RANGE * THREAT_SCAN_RANGE ) )
                continue;

            threats.AddToTail( pEnt->GetAbsOrigin() );
        }

        if ( threats.Count() == 0 )
            return false;

        const bool bHasSquad = g_ZMBotSquad.GetNumAlive() > 1;
        const float flCentroidDistNow = bHasSquad ? vecMyPos.DistTo( g_ZMBotSquad.GetCentroid() ) : 0.0f;

        bool bFound = false;
        float flBestScore = -FLT_MAX;

        for ( int i = 0; i < NUM_RETREAT_DIRS; i++ )
        {
            float flYaw = ( 360.0f / NUM_RETREAT_DIRS ) * i;
            Vector dir;
            AngleVectors( QAngle( 0.0f, flYaw, 0.0f ), &dir );

            Vector vecTarget = vecMyPos + dir * flDist;

            CNavArea* pArea = TheNavMesh->GetNearestNavArea( vecTarget, true, 100.0f, false );
            if ( !pArea )
                continue;

            pArea->GetClosestPointOnArea( vecTarget, &vecTarget );

            // Something solid in the way?
            trace_t tr;
            UTIL_TraceHull( vecMyPos + Vector( 0, 0, 18 ), vecTarget + Vector( 0, 0, 18 ),
                Vector( -12, -12, 0 ), Vector( 12, 12, 48 ),
                MASK_PLAYERSOLID_BRUSHONLY, pBot, COLLISION_GROUP_PLAYER_MOVEMENT, &tr );
            if ( tr.fraction < 0.95f )
                continue;

            // Further from the zombies than we are now, and not running into one.
            float flMinDist = FLT_MAX;
            float flScore = 0.0f;
            for ( int k = 0; k < threats.Count(); k++ )
            {
                Vector toThreat = threats[k] - vecMyPos;
                toThreat.z = 0.0f;
                float flThreatDist = toThreat.NormalizeInPlace();

                flMinDist = MIN( flMinDist, threats[k].DistTo( vecTarget ) );

                // Heading towards it.
                float flDot = toThreat.Dot( dir );
                if ( flDot > 0.3f )
                    flScore -= flDot * 300.0f * ( 1.0f - clamp( flThreatDist / THREAT_SCAN_RANGE, 0.0f, 1.0f ) + 0.3f );
            }

            flScore += MIN( flMinDist, 450.0f );

            // Dead ends get us cornered.
            int nConnections = 0;
            for ( int d = 0; d < NUM_DIRECTIONS; d++ )
                nConnections += pArea->GetAdjacentCount( (NavDirType)d );

            if ( nConnections <= 1 )
                flScore -= 150.0f;
            else if ( nConnections == 2 )
                flScore -= 40.0f;

            // Don't run into places we know are bad. (more zombies, fire)
            flScore -= g_ZMBotDangerMap.GetDanger( pArea ) * 8.0f;
            if ( g_ZMBotDangerMap.IsOnFire( pArea ) )
                flScore -= 400.0f;

            // Stay with the group, there's safety (and more guns) there.
            if ( bHasSquad )
            {
                float flCentroidDistNew = vecTarget.DistTo( g_ZMBotSquad.GetCentroid() );
                flScore += clamp( flCentroidDistNow - flCentroidDistNew, -200.0f, 200.0f ) * 0.4f;
            }

            if ( flScore > flBestScore )
            {
                flBestScore = flScore;
                vecOut = vecTarget;
                bFound = true;
            }
        }

        return bFound;
    }
}
