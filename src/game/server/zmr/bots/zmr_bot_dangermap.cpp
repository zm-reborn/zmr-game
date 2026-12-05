#include "cbase.h"

#include "fire.h"
#include "nav_area.h"
#include "nav_mesh.h"

#include "npcs/zmr_zombiebase.h"
#include "zmr_player.h"

#include "zmr_bot_cvars.h"
#include "zmr_bot_dangermap.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

CZMBotDangerMap g_ZMBotDangerMap;

const float CZMBotDangerMap::MAX_DANGER = 12.0f;

// Danger halves about every 20 seconds.
static const float DANGER_HALFLIFE = 20.0f;
static const float UPDATE_INTERVAL = 1.0f;

// Collects the areas near a fire.
class CFireAreaCollector
{
public:
    CFireAreaCollector( CUtlVector<CNavArea*>& areas ) : m_Areas( areas ) {}

    bool operator()( CNavArea* pArea )
    {
        m_Areas.AddToTail( pArea );
        return true;
    }

private:
    CUtlVector<CNavArea*>& m_Areas;
};

CZMBotDangerMap::CZMBotDangerMap() : m_Danger( DefLessFunc( unsigned int ) ), m_FireUntil( DefLessFunc( unsigned int ) )
{
    m_flNextUpdate = 0.0f;
}

void CZMBotDangerMap::Reset()
{
    m_Danger.RemoveAll();
    m_FireUntil.RemoveAll();
    m_flNextUpdate = 0.0f;
}

void CZMBotDangerMap::AddDanger( const Vector& pos, float amount )
{
    if ( !TheNavMesh )
        return;

    CNavArea* pArea = TheNavMesh->GetNearestNavArea( pos, true, 150.0f, false );
    AddDangerToArea( pArea, amount );
}

void CZMBotDangerMap::AddDangerToArea( const CNavArea* pArea, float amount )
{
    if ( !pArea || amount <= 0.0f )
        return;

    unsigned short idx = m_Danger.Find( pArea->GetID() );
    if ( m_Danger.IsValidIndex( idx ) )
        m_Danger[idx] = MIN( m_Danger[idx] + amount, MAX_DANGER );
    else
        m_Danger.Insert( pArea->GetID(), MIN( amount, MAX_DANGER ) );
}

float CZMBotDangerMap::GetDanger( const CNavArea* pArea ) const
{
    if ( !pArea )
        return 0.0f;

    unsigned short idx = m_Danger.Find( pArea->GetID() );
    return m_Danger.IsValidIndex( idx ) ? m_Danger[idx] : 0.0f;
}

bool CZMBotDangerMap::IsOnFire( const CNavArea* pArea ) const
{
    if ( !pArea )
        return false;

    unsigned short idx = m_FireUntil.Find( pArea->GetID() );
    return m_FireUntil.IsValidIndex( idx ) && m_FireUntil[idx] > gpGlobals->curtime;
}

void CZMBotDangerMap::Update()
{
    if ( !TheNavMesh || gpGlobals->curtime < m_flNextUpdate )
        return;

    m_flNextUpdate = gpGlobals->curtime + UPDATE_INTERVAL;

    DecayAll();
    ObserveZombies();
    ObserveFires();

    if ( ZMBots::IsDebugging( 3 ) )
        DebugDraw();
}

void CZMBotDangerMap::DecayAll()
{
    const float flFactor = powf( 0.5f, UPDATE_INTERVAL / DANGER_HALFLIFE );

    CUtlVector<unsigned int> remove;

    FOR_EACH_MAP_FAST( m_Danger, i )
    {
        m_Danger[i] *= flFactor;
        if ( m_Danger[i] < 0.2f )
            remove.AddToTail( m_Danger.Key( i ) );
    }

    FOR_EACH_VEC( remove, i )
    {
        m_Danger.Remove( remove[i] );
    }

    remove.RemoveAll();

    FOR_EACH_MAP_FAST( m_FireUntil, i )
    {
        if ( m_FireUntil[i] <= gpGlobals->curtime )
            remove.AddToTail( m_FireUntil.Key( i ) );
    }

    FOR_EACH_VEC( remove, i )
    {
        m_FireUntil.Remove( remove[i] );
    }
}

void CZMBotDangerMap::ObserveZombies()
{
    // Survivors that could be looking at something.
    CUtlVector<CZMPlayer*> survivors;
    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        CZMPlayer* pPlayer = ToZMPlayer( UTIL_PlayerByIndex( i ) );
        if ( pPlayer && pPlayer->IsHuman() && pPlayer->IsAlive() )
            survivors.AddToTail( pPlayer );
    }

    if ( survivors.Count() == 0 )
        return;

    CBaseEntity* pEnt = nullptr;
    while ( ( pEnt = gEntList.FindEntityByClassname( pEnt, "npc_*" ) ) != nullptr )
    {
        if ( !pEnt->IsBaseZombie() || !pEnt->IsAlive() )
            continue;

        const Vector vecPos = pEnt->WorldSpaceCenter();

        // Only what somebody can actually see counts.
        bool bSeen = false;
        FOR_EACH_VEC( survivors, i )
        {
            if ( survivors[i]->GetAbsOrigin().DistToSqr( vecPos ) > ( 900.0f * 900.0f ) )
                continue;

            trace_t tr;
            UTIL_TraceLine( survivors[i]->EyePosition(), vecPos, MASK_SOLID_BRUSHONLY, survivors[i], COLLISION_GROUP_NONE, &tr );
            if ( tr.fraction >= 0.97f )
            {
                bSeen = true;
                break;
            }
        }

        if ( bSeen )
            AddDanger( pEnt->GetAbsOrigin(), 1.0f );
    }
}

void CZMBotDangerMap::ObserveFires()
{
    CBaseEntity* pEnt = nullptr;
    while ( ( pEnt = gEntList.FindEntityByClassname( pEnt, "env_fire" ) ) != nullptr )
    {
        Vector mins, maxs;
        if ( !FireSystem_GetFireDamageDimensions( pEnt, &mins, &maxs ) )
            continue;

        // A little extra room, sparks and heat reach further than the flames.
        float flRadius = MAX( maxs.x, 48.0f ) + 24.0f;

        CUtlVector<CNavArea*> areas;
        CFireAreaCollector collector( areas );
        TheNavMesh->ForAllAreasInRadius( collector, pEnt->GetAbsOrigin(), flRadius );

        // Burning now, assume a little longer. It's renewed every update while the fire lives.
        const float flUntil = gpGlobals->curtime + 3.0f;

        FOR_EACH_VEC( areas, i )
        {
            unsigned short idx = m_FireUntil.Find( areas[i]->GetID() );
            if ( m_FireUntil.IsValidIndex( idx ) )
                m_FireUntil[idx] = flUntil;
            else
                m_FireUntil.Insert( areas[i]->GetID(), flUntil );

            AddDangerToArea( areas[i], 1.0f );
        }
    }
}

void CZMBotDangerMap::DebugDraw() const
{
    FOR_EACH_MAP_FAST( m_Danger, i )
    {
        if ( m_Danger[i] < 1.0f )
            continue;

        CNavArea* pArea = TheNavMesh->GetNavAreaByID( m_Danger.Key( i ) );
        if ( !pArea )
            continue;

        NDebugOverlay::Text( pArea->GetCenter() + Vector( 0, 0, 24 ),
            UTIL_VarArgs( "%.0f%s", m_Danger[i], IsOnFire( pArea ) ? " FIRE" : "" ),
            false, UPDATE_INTERVAL + 0.1f );
    }
}
