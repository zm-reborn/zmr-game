#include "cbase.h"

#include "npcs/zmr_playerbot.h"
#include "zmr_player.h"

#include "zmr_bot_cvars.h"
#include "zmr_bot_squad.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

CZMBotSquad g_ZMBotSquad;

CZMBotSquad::CZMBotSquad()
{
    Reset();
}

void CZMBotSquad::Reset()
{
    m_hLeader.Set( nullptr );
    m_vecCentroid = vec3_origin;
    m_nAlive = 0;
    m_flMaxDistFromLeader = 0.0f;
    m_flNextUpdate = 0.0f;
    m_vTroubled.Purge();
}

int CZMBotSquad::GetNumTargeting( const CBaseEntity* pEnemy, const CBasePlayer* pExcept ) const
{
    int num = 0;

    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        CBasePlayer* pPlayer = UTIL_PlayerByIndex( i );
        if ( !pPlayer || pPlayer == pExcept || !pPlayer->IsBot() || !pPlayer->IsAlive() )
            continue;

        auto* pBot = dynamic_cast<CZMPlayerBot*>( pPlayer );
        if ( pBot && pBot->GetAimTarget() == pEnemy )
            ++num;
    }

    return num;
}

bool CZMBotSquad::GetFollowerSlot( const CBasePlayer* pBot, int& index, int& count ) const
{
    CBasePlayer* pLeader = m_hLeader.Get();
    if ( !pLeader || pLeader == pBot )
        return false;

    index = 0;
    count = 0;
    bool bFound = false;

    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pPlayer = ToZMPlayer( UTIL_PlayerByIndex( i ) );
        if ( !pPlayer || pPlayer == pLeader || !pPlayer->IsBot() || !pPlayer->IsHuman() || !pPlayer->IsAlive() )
            continue;

        if ( pPlayer == pBot )
        {
            index = count;
            bFound = true;
        }

        ++count;
    }

    return bFound;
}

bool CZMBotSquad::GetSectorYaw( const CBasePlayer* pBot, float& yawOut ) const
{
    int index, count;
    if ( !GetFollowerSlot( pBot, index, count ) )
        return false;

    CBasePlayer* pLeader = m_hLeader.Get();

    // Where the group is heading. Standing still: where the leader looks.
    float flBaseYaw;
    Vector vel = pLeader->GetAbsVelocity();
    vel.z = 0.0f;
    if ( vel.Length() > 50.0f )
        flBaseYaw = RAD2DEG( atan2f( vel.y, vel.x ) );
    else
        flBaseYaw = pLeader->EyeAngles().y;

    // Centered on the rear: 1 follower = behind, 2 = left/right, 3 = rear + both sides of the front...
    yawOut = AngleNormalize( flBaseYaw + 180.0f + ( index - ( count - 1 ) * 0.5f ) * ( 360.0f / count ) );
    return true;
}

float CZMBotSquad::GetHelpBonus( const CBaseEntity* pEnemy, const CBasePlayer* pBot ) const
{
    const Vector& vecEnemy = pEnemy->GetAbsOrigin();
    const Vector& vecBot = pBot->GetAbsOrigin();

    FOR_EACH_VEC( m_vTroubled, i )
    {
        const Troubled_t& t = m_vTroubled[i];

        if ( t.hPlayer.Get() == pBot )
            continue;

        // It's on top of our friend and we're near enough to do something about it.
        if ( vecEnemy.DistTo( t.vecPos ) < 150.0f && vecBot.DistTo( t.vecPos ) < 900.0f )
            return 400.0f;
    }

    return 0.0f;
}

void CZMBotSquad::UpdateTroubled()
{
    m_vTroubled.RemoveAll();

    CUtlVector<Vector> zombies;
    CBaseEntity* pEnt = nullptr;
    while ( ( pEnt = gEntList.FindEntityByClassname( pEnt, "npc_*" ) ) != nullptr )
    {
        if ( pEnt->IsBaseZombie() && pEnt->IsAlive() )
            zombies.AddToTail( pEnt->GetAbsOrigin() );
    }

    if ( zombies.Count() == 0 )
        return;

    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pPlayer = ToZMPlayer( UTIL_PlayerByIndex( i ) );
        if ( !pPlayer || !pPlayer->IsHuman() || !pPlayer->IsAlive() )
            continue;

        const Vector& vecPos = pPlayer->GetAbsOrigin();

        int nMelee = 0;
        int nNear = 0;
        FOR_EACH_VEC( zombies, k )
        {
            float flDist = zombies[k].DistTo( vecPos );
            if ( flDist < 120.0f )
                ++nMelee;
            if ( flDist < 250.0f )
                ++nNear;
        }

        bool bLowHealth = pPlayer->GetHealth() < ( pPlayer->GetMaxHealth() * 0.35f );

        if ( nMelee >= 2 || ( bLowHealth && nNear > 0 ) )
        {
            int idx = m_vTroubled.AddToTail();
            m_vTroubled[idx].hPlayer.Set( pPlayer );
            m_vTroubled[idx].vecPos = vecPos;
        }
    }
}

bool CZMBotSquad::IsLeaderHuman() const
{
    CBasePlayer* pLeader = m_hLeader.Get();
    return pLeader && !pLeader->IsBot();
}

float CZMBotSquad::ScoreLeader( CBasePlayer* pPlayer ) const
{
    float score = pPlayer->GetHealth();

    auto* pBot = dynamic_cast<CZMPlayerBot*>( pPlayer );
    if ( pBot && pBot->HasAnyEffectiveRangeWeapons() )
        score += 100.0f;

    return score;
}

void CZMBotSquad::Update()
{
    if ( gpGlobals->curtime < m_flNextUpdate )
        return;

    m_flNextUpdate = gpGlobals->curtime + 0.5f;

    CBasePlayer* pCurLeader = m_hLeader.Get();
    bool bCurValid = pCurLeader && pCurLeader->IsAlive() && pCurLeader->GetTeamNumber() == ZMTEAM_HUMAN;

    CBasePlayer* pBestHuman = nullptr;
    CBasePlayer* pBestBot = nullptr;
    float flBestBotScore = -FLT_MAX;

    Vector sum = vec3_origin;
    m_nAlive = 0;

    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pPlayer = ToZMPlayer( UTIL_PlayerByIndex( i ) );
        if ( !pPlayer || !pPlayer->IsHuman() || !pPlayer->IsAlive() )
            continue;

        sum += pPlayer->GetAbsOrigin();
        ++m_nAlive;

        if ( !pPlayer->IsBot() )
        {
            // Closest to the old leader keeps the group together, but any human will do.
            if ( !pBestHuman )
                pBestHuman = pPlayer;
        }
        else
        {
            float score = ScoreLeader( pPlayer );
            if ( score > flBestBotScore )
            {
                flBestBotScore = score;
                pBestBot = pPlayer;
            }
        }
    }

    m_vecCentroid = m_nAlive > 0 ? sum / m_nAlive : vec3_origin;

    CBasePlayer* pNewLeader = nullptr;

    if ( pBestHuman )
    {
        // Real players always lead. Keep the current one if they're still valid.
        pNewLeader = ( bCurValid && !pCurLeader->IsBot() ) ? pCurLeader : pBestHuman;
    }
    else
    {
        // Don't swap bot leaders around needlessly.
        pNewLeader = bCurValid ? pCurLeader : pBestBot;
    }

    if ( pNewLeader != pCurLeader )
    {
        m_hLeader.Set( pNewLeader );

        if ( ZMBots::IsDebugging() )
            Msg( "[ZMBot] New squad leader: %s\n", pNewLeader ? pNewLeader->GetPlayerName() : "<none>" );
    }

    // Who needs help?
    UpdateTroubled();

    // How spread out are we?
    m_flMaxDistFromLeader = 0.0f;
    if ( pNewLeader )
    {
        for ( int i = 1; i <= gpGlobals->maxClients; i++ )
        {
            auto* pPlayer = ToZMPlayer( UTIL_PlayerByIndex( i ) );
            if ( !pPlayer || pPlayer == pNewLeader || !pPlayer->IsBot() || !pPlayer->IsHuman() || !pPlayer->IsAlive() )
                continue;

            float dist = pPlayer->GetAbsOrigin().DistTo( pNewLeader->GetAbsOrigin() );
            if ( dist > m_flMaxDistFromLeader )
                m_flMaxDistFromLeader = dist;
        }
    }
}
