#include "cbase.h"

#include "zmr_survivor_follow.h"
#include "zmr_survivor_objective.h"

#include "bots/zmr_bot_squad.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

CSurvivorFollowSchedule::CSurvivorFollowSchedule()
{
}

CSurvivorFollowSchedule::~CSurvivorFollowSchedule()
{
}

NPCR::CSchedule<CZMPlayerBot>* CSurvivorFollowSchedule::CreateFriendSchedule()
{
    return new CSurvivorObjectiveSchedule;
}

void CSurvivorFollowSchedule::OnStart()
{
    m_NextFollowTarget.Start( 2.0f );
}

void CSurvivorFollowSchedule::OnContinue()
{
    m_Path.Invalidate();
}

void CSurvivorFollowSchedule::OnUpdate()
{
    CZMPlayerBot* pOuter = GetOuter();

    if ( !pOuter->IsHuman() )
    {
        return;
    }

    // Busy with our own objective / loot.
    if ( pOuter->HasOwnTask() )
    {
        m_Path.Invalidate();
        return;
    }

    // The squad leader doesn't follow anybody, they lead.
    if ( g_ZMBotSquad.IsLeader( pOuter ) )
    {
        if ( m_hFollowTarget.Get() )
        {
            m_hFollowTarget.Set( nullptr );
            pOuter->SetFollowTarget( nullptr );
            m_Path.Invalidate();
        }
        return;
    }

    auto* pFollow = m_hFollowTarget.Get();
    auto* pLeader = g_ZMBotSquad.GetLeader();

    // Leader changed.
    bool bLeaderChanged = pLeader && pFollow != pLeader && pLeader != pOuter && IsValidFollowTarget( pLeader, true );

    if ( ( pFollow && !IsValidFollowTarget( pFollow ) ) || m_NextFollowTarget.IsElapsed() || bLeaderChanged )
    {
        NextFollow();

        pFollow = m_hFollowTarget.Get();
    }

    bool bBusy = pOuter->IsBusy() == NPCR::RES_YES;

    if ( pFollow && !bBusy && ShouldMoveCloser( pFollow ) )
    {
        // We reached them before but they moved on. Catch up.
        if ( !m_Path.IsValid() && m_NextRepath.IsElapsed() )
        {
            m_NextRepath.Start( 1.0f );
            m_Path.SetGoalTolerance( 0.0f );
            m_Path.Compute( pOuter, pFollow, m_PathCost );
        }

        if ( m_Path.IsValid() )
        {
            m_Path.Update( pOuter, pFollow, m_PathCost );
        }
    }
}

void CSurvivorFollowSchedule::OnSpawn()
{
    m_Path.Invalidate();

    m_NextFollowTarget.Start( 0.5f );
}

void CSurvivorFollowSchedule::OnHeardSound( CSound* pSound )
{
}

//NPCR::QueryResult_t CSurvivorFollowSchedule::IsBusy() const
//{
//    return m_Path.IsValid() ? NPCR::RES_YES : NPCR::RES_NONE;
//}

NPCR::QueryResult_t CSurvivorFollowSchedule::ShouldChase( CBaseEntity* pEnemy ) const
{
    auto* pFollow = m_hFollowTarget.Get();
    return pFollow && m_Path.IsValid() && ShouldMoveCloser( pFollow ) ? NPCR::RES_NO : NPCR::RES_NONE;
}

//void CSurvivorFollowSchedule::OnMoveSuccess( NPCR::CBaseNavPath* pPath )
//{
//
//}

bool CSurvivorFollowSchedule::IsValidFollowTarget( CBasePlayer* pPlayer, bool bCheckLoop ) const
{
    if ( pPlayer->GetTeamNumber() != ZMTEAM_HUMAN || !pPlayer->IsAlive() )
    {
        return false;
    }

    auto* pOuter = GetOuter();

    // Make sure our following chain isn't circular.

    auto* pLoop = pPlayer;
    do
    {
        if ( pLoop->IsBot() )
        {
            auto* pBot = static_cast<CZMPlayerBot*>( pLoop );
            auto* pTheirTarget = pBot->GetFollowTarget();
            if ( pTheirTarget == pOuter ) // Don't follow a bot that is following us, lul.
            {
                return false;
            }

            if ( bCheckLoop )
                pLoop = pTheirTarget;
            else
                break;
        }
        else
        {
            break;
        }
    } while ( pLoop != nullptr );

    return true;
}

void CSurvivorFollowSchedule::NextFollow()
{
    //auto* pOuter = GetOuter();

    float flNextCheck = 1.0f;

    auto* pLastFollow = m_hFollowTarget.Get();
    bool bWasValid = pLastFollow ? IsValidFollowTarget( pLastFollow, true ) : false;

    auto* pFollow = FindSurvivorToFollow();

    if ( ( pLastFollow != pFollow || !m_Path.IsValid() ) && pFollow )
    {
        StartFollow( pFollow );

        //float dist = pOuter->GetAbsOrigin().DistTo( pFollow->GetAbsOrigin() );

        flNextCheck = 15.0f;
    }
    else if ( !bWasValid )
    {
        m_hFollowTarget.Set( nullptr );
    }

    m_NextFollowTarget.Start( flNextCheck );
}

void CSurvivorFollowSchedule::StartFollow( CBasePlayer* pFollow )
{
    auto* pOuter = GetOuter();

    m_hFollowTarget.Set( pFollow );
    pOuter->SetFollowTarget( pFollow );

    m_Path.SetGoalTolerance( 0.0f );
    m_Path.Compute( pOuter, pFollow, m_PathCost );
}

bool CSurvivorFollowSchedule::ShouldMoveCloser( CBasePlayer* pFollow ) const
{
    auto* pOuter = GetOuter();

    float flDistSqr = pOuter->GetAbsOrigin().DistToSqr( pFollow->GetAbsOrigin() );

    // Followers stand at different distances so they don't all pile up on the same spot.
    float flStandoff = 128.0f;
    int index, count;
    if ( g_ZMBotSquad.GetFollowerSlot( pOuter, index, count ) )
        flStandoff += 32.0f * MIN( index, 3 );

    return ( flDistSqr > ( flStandoff * flStandoff ) );
}

CBasePlayer* CSurvivorFollowSchedule::FindSurvivorToFollow( CBasePlayer* pIgnore, bool bAllowBot ) const
{
    auto* pOuter = GetOuter();

    // Always prefer the squad leader.
    auto* pLeader = g_ZMBotSquad.GetLeader();
    if ( pLeader && pLeader != pOuter && pLeader != pIgnore && IsValidFollowTarget( pLeader, true ) )
    {
        return pLeader;
    }

    Vector mypos = pOuter->GetAbsOrigin();

    CBasePlayer* pClosest = nullptr;
    float flClosestDist = FLT_MAX;

    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pPlayer = static_cast<CBasePlayer*>( UTIL_EntityByIndex( i ) );

        if ( !pPlayer ) continue;

        if ( pPlayer == pOuter ) continue;

        if ( !bAllowBot && pPlayer->IsBot() ) continue;

        if ( !IsValidFollowTarget( pPlayer, true ) ) continue;

        float dist = pPlayer->GetAbsOrigin().DistToSqr( mypos );
        if ( dist < flClosestDist )
        {
            flClosestDist = dist;
            pClosest = pPlayer;
        }
    }

    if ( !bAllowBot )
    {
        // Try bot one.
        return FindSurvivorToFollow( pIgnore, true );
    }

    return pClosest;
}
