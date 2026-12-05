#include "cbase.h"
#include "nav_area.h"
#include "nav_mesh.h"
#include "props.h"

#include "npcr_motor.h"

#include "bots/zmr_bot_cvars.h"
#include "bots/zmr_bot_mapknowledge.h"
#include "bots/zmr_bot_squad.h"

#include "zmr_survivor_objective.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

#define OBJ_USE_DISTANCE          72.0f
#define OBJ_CARRY_PICKUP_DISTANCE 80.0f
#define OBJ_SQUAD_MAX_SPREAD      1000.0f
#define OBJ_SQUAD_REGROUP_DIST    450.0f
#define OBJ_DANGER_RANGE          300.0f

CSurvivorObjectiveSchedule::CSurvivorObjectiveSchedule()
{
    m_Task = OBJTASK_NONE;
    m_pGoal = nullptr;
    m_pExploreArea = nullptr;
    m_vecPathGoal = vec3_origin;
    m_nPathFailures = 0;
    m_nActionAttempts = 0;
    m_nStuck = 0;
    m_bWaiting = false;
    m_bMovedThisUpdate = false;
    m_flBestDist = FLT_MAX;
    m_nObstacleClears = 0;
    m_nJumpAttempts = 0;
    m_nClearAttempts = 0;
    m_bObstacleBreak = false;
    m_vecClearDir = vec3_origin;
    m_nLootFailures = 0;
    m_vecProgressPos = vec3_origin;
}

CSurvivorObjectiveSchedule::~CSurvivorObjectiveSchedule()
{
}

void CSurvivorObjectiveSchedule::OnStart()
{
    m_PathCost.SetMaxHeightChange( 20.0f );
    m_Task = OBJTASK_NONE;
    m_pGoal = nullptr;
    m_ThinkTimer.Start( 1.0f );
    m_NextLootCheck.Start( 1.0f );
}

void CSurvivorObjectiveSchedule::OnContinue()
{
    m_Path.Invalidate();
}

void CSurvivorObjectiveSchedule::OnSpawn()
{
    m_Path.Invalidate();
    m_Task = OBJTASK_NONE;
    m_pGoal = nullptr;
    m_hLoot.Set( nullptr );
    m_pExploreArea = nullptr;
    m_nStuck = 0;
    m_ThinkTimer.Start( 1.0f );
}

const char* CSurvivorObjectiveSchedule::GetTaskName() const
{
    switch ( m_Task )
    {
    case OBJTASK_GOAL:
        return "goal";
    case OBJTASK_LOOT:
        return "loot";
    case OBJTASK_EXPLORE:
        return "explore";
    case OBJTASK_WAITSQUAD:
        return "wait squad";
    default:
        return "none";
    }
}

void CSurvivorObjectiveSchedule::SetTask( ZMBotObjectiveTask_t task, const char* reason )
{
    m_Task = task;
    m_Path.Invalidate();
    m_nPathFailures = 0;
    m_nActionAttempts = 0;
    m_nStuck = 0;
    m_bWaiting = false;
    m_ActionTimer.Invalidate();
    m_WaitTimer.Invalidate();
    m_RepathTimer.Invalidate();
    m_ProgressTimer.Invalidate();
    m_flBestDist = FLT_MAX;
    m_nObstacleClears = 0;
    m_nJumpAttempts = 0;
    m_hObstacle.Set( nullptr );

    float timeout = 60.0f;
    if ( task == OBJTASK_GOAL && m_pGoal && m_pGoal->type == BOTGOAL_CARRY ) timeout = 150.0f; // There and back.
    if ( task == OBJTASK_LOOT )
        timeout = 15.0f;
    else if ( task == OBJTASK_EXPLORE )
        timeout = 25.0f;
    else if ( task == OBJTASK_WAITSQUAD )
    {
        timeout = 6.0f;
        // Don't wait again right after, some stragglers might be stuck for good.
        m_NextSquadWait.Start( 25.0f );
    }
    m_TaskTimeout.Start( timeout );

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] %s: task '%s' (%s)\n", GetOuter()->GetPlayerName(), GetTaskName(), reason );
}

void CSurvivorObjectiveSchedule::EndTask( const char* reason )
{
    if ( ZMBots::IsDebugging() && m_Task != OBJTASK_NONE )
        Msg( "[ZMBot] %s: ended task '%s' (%s)\n", GetOuter()->GetPlayerName(), GetTaskName(), reason );

    m_Task = OBJTASK_NONE;
    m_pGoal = nullptr;
    m_hLoot.Set( nullptr );
    m_Path.Invalidate();
    m_bWaiting = false;

    // Decide on a new task soon.
    m_ThinkTimer.Start( 0.1f );
}

ZMBotGoal_t* CSurvivorObjectiveSchedule::GetGoal() const
{
    // Goals get recreated each round, make sure ours still exists.
    if ( !m_pGoal || g_ZMBotMapKnowledge.GetGoalIndex( m_pGoal ) == -1 )
        return nullptr;

    return m_pGoal;
}

void CSurvivorObjectiveSchedule::OnUpdate()
{
    CZMPlayerBot* pOuter = GetOuter();

    m_bMovedThisUpdate = false;

    // Tell the follow schedule to leave us alone while we're doing our own thing.
    pOuter->SetHasOwnTask( m_Task == OBJTASK_GOAL || m_Task == OBJTASK_LOOT );

    if ( !pOuter->IsHuman() || !pOuter->IsAlive() )
        return;

    if ( !TheNavMesh || !TheNavMesh->IsLoaded() )
        return;

    if ( !m_ThinkTimer.HasStarted() || m_ThinkTimer.IsElapsed() )
    {
        m_ThinkTimer.Start( 0.3f );
        Think();
    }

    if ( m_Task != OBJTASK_NONE )
    {
        if ( m_TaskTimeout.HasStarted() && m_TaskTimeout.IsElapsed() )
        {
            if ( m_Task == OBJTASK_GOAL )
            {
                FailGoal( "Timed out", 30.0f );
            }
            else
            {
                if ( m_Task == OBJTASK_LOOT && m_hLoot.Get() )
                {
                    CBaseEntity* pLoot = m_hLoot.Get();
                    if ( ZMBots::IsDebugging() )
                    {
                        Vector d = pLoot->GetAbsOrigin() - pOuter->GetAbsOrigin();
                        Msg( "[ZMBot] %s: loot %s #%i timed out. dist2d %.0f dz %.0f path:%i\n",
                            pOuter->GetPlayerName(), pLoot->GetClassname(), pLoot->entindex(),
                            d.Length2D(), d.z, m_Path.IsValid() ? 1 : 0 );
                    }
                    OnLootFailed( pLoot, 60.0f );
                }

                EndTask( "Timed out" );
            }
            return;
        }

        ExecuteTask();
    }

    if ( ZMBots::IsDebugging( 2 ) )
    {
        auto* pGoal = GetGoal();
        pOuter->SetDebugStatus( UTIL_VarArgs( "%s%s%s", GetTaskName(),
            pGoal ? " " : "",
            pGoal ? ZMBotGoalTypeToString( pGoal->type ) : "" ) );

        if ( m_Path.IsValid() )
            m_Path.Draw();
    }
}

void CSurvivorObjectiveSchedule::Think()
{
    CZMPlayerBot* pOuter = GetOuter();

    if ( ZMBots::IsDebugging( 3 ) && m_Task != OBJTASK_NONE )
    {
        const Vector& pos = pOuter->GetAbsOrigin();
        Msg( "[ZMBot] %s: pos (%.0f %.0f %.0f) vel %.0f task %s path:%i moved:%i danger:%i busy:%i ground:%i area:%i\n",
            pOuter->GetPlayerName(), pos.x, pos.y, pos.z, pOuter->GetAbsVelocity().Length2D(), GetTaskName(),
            m_Path.IsValid() ? 1 : 0, m_bMovedThisUpdate ? 1 : 0, IsInDanger() ? 1 : 0, IsOtherComponentBusy() ? 1 : 0,
            pOuter->GetGroundEntity() ? 1 : 0, pOuter->GetLastKnownArea() ? (int)pOuter->GetLastKnownArea()->GetID() : -1 );
    }

    bool bLeader = g_ZMBotSquad.IsLeader( pOuter );
    CBasePlayer* pLeader = g_ZMBotSquad.GetLeader();

    // Without a real player to escort, every bot works on objectives. (The leader also explores and keeps the group together.)
    bool bAutonomous = bLeader || ( pLeader && !g_ZMBotSquad.IsLeaderHuman() );

    // Our goal went away. (round restart, etc.)
    if ( m_Task == OBJTASK_GOAL && !GetGoal() )
    {
        EndTask( "Goal no longer exists" );
    }

    // Keep our claim on the goal so other bots pick something else.
    if ( m_Task == OBJTASK_GOAL && GetGoal() )
    {
        g_ZMBotMapKnowledge.ClaimGoal( GetGoal(), pOuter );
    }

    // A real player is leading now, let the follow schedule take over.
    if ( !bAutonomous && ( m_Task == OBJTASK_GOAL || m_Task == OBJTASK_EXPLORE || m_Task == OBJTASK_WAITSQUAD ) )
    {
        // Don't drop what we're carrying for no reason.
        if ( pOuter->GetCarriedObject() )
            pOuter->DropCarriedObject();

        EndTask( "No longer the leader" );
    }

    // Loot is fine for everybody, as long as we don't wander off too far.
    bool bBusyWithGoal = m_Task == OBJTASK_GOAL && ( m_bWaiting || pOuter->GetCarriedObject() );
    if ( m_Task != OBJTASK_LOOT && !bBusyWithGoal && m_NextLootCheck.IsElapsed() && m_LootCooldown.IsElapsed() )
    {
        m_NextLootCheck.Start( 2.0f );

        // The leader has a mission to run, only go out of the way for things we really need.
        bool bNeedsGun = !pOuter->HasAnyEffectiveRangeWeapons();
        float flMaxDist = bLeader ? ( bNeedsGun ? 900.0f : 350.0f ) : 500.0f;
        CBaseEntity* pLoot = g_ZMBotMapKnowledge.FindBestLoot( pOuter, flMaxDist );

        bool bTooFar = !bLeader && pLeader && pLoot && pLoot->GetAbsOrigin().DistTo( pLeader->GetAbsOrigin() ) > 700.0f;

        if ( pLoot && !bTooFar && !IsInDanger() )
        {
            if ( m_Task == OBJTASK_GOAL && pOuter->GetCarriedObject() )
                pOuter->DropCarriedObject();

            m_hLoot.Set( pLoot );
            m_pGoal = nullptr;
            SetTask( OBJTASK_LOOT, pLoot->GetClassname() );
            return;
        }
    }

    if ( m_Task == OBJTASK_LOOT )
    {
        CBaseEntity* pLoot = m_hLoot.Get();
        bool bGone = !pLoot || pLoot->IsEffectActive( EF_NODRAW ) || ( pLoot->IsBaseCombatWeapon() && static_cast<CBaseCombatWeapon*>( pLoot )->GetOwner() );
        if ( bGone )
        {
            m_nLootFailures = 0;
            EndTask( "Loot picked up or gone" );
        }
        return;
    }

    if ( !bAutonomous )
        return;

    // Only the leader waits for the others, everybody else is busy with their own objective.
    if ( bLeader && m_Task != OBJTASK_GOAL && m_Task != OBJTASK_WAITSQUAD && g_ZMBotSquad.GetMaxDistFromLeader() > OBJ_SQUAD_MAX_SPREAD && m_NextSquadWait.IsElapsed() && !pOuter->GetCarriedObject() )
    {
        m_pGoal = nullptr;
        SetTask( OBJTASK_WAITSQUAD, "Squad too spread out" );
        return;
    }

    if ( m_Task == OBJTASK_WAITSQUAD )
    {
        if ( g_ZMBotSquad.GetMaxDistFromLeader() < OBJ_SQUAD_REGROUP_DIST )
        {
            m_NextSquadWait.Start( 10.0f );
            EndTask( "Squad regrouped" );
        }
        return;
    }

    // Is there something better to do than what we're doing?
    ZMBotGoal_t* pBest = g_ZMBotMapKnowledge.FindBestGoal( pOuter );

    if ( m_Task == OBJTASK_GOAL )
    {
        ZMBotGoal_t* pCur = GetGoal();

        if ( pCur && ( pCur->bDone || !g_ZMBotMapKnowledge.IsGoalAvailable( pCur ) ) )
        {
            EndTask( "Goal done or unavailable" );
        }
        // Switch only to a goal that is closer to winning.
        else if ( pCur && pBest && pBest != pCur && pBest->depth < pCur->depth && !m_bWaiting && !pOuter->GetCarriedObject() )
        {
            m_pGoal = pBest;
            SetTask( OBJTASK_GOAL, "Found a more important goal" );
        }
        return;
    }

    if ( pBest )
    {
        m_pGoal = pBest;
        g_ZMBotMapKnowledge.ClaimGoal( pBest, pOuter );
        SetTask( OBJTASK_GOAL, pBest->szEntName[0] ? pBest->szEntName : ZMBotGoalTypeToString( pBest->type ) );
        return;
    }

    // Nothing to do, non-leaders go back to following.
    if ( !bLeader )
    {
        if ( m_Task == OBJTASK_EXPLORE )
            EndTask( "Back to following" );
        return;
    }

    if ( m_Task != OBJTASK_EXPLORE )
    {
        m_pExploreArea = g_ZMBotMapKnowledge.FindExploreArea( pOuter );
        if ( m_pExploreArea )
        {
            SetTask( OBJTASK_EXPLORE, "Nothing else to do" );
        }
    }
}

bool CSurvivorObjectiveSchedule::IsInDanger() const
{
    CZMPlayerBot* pOuter = GetOuter();

    if ( pOuter->GetNumVisibleEnemiesInRange( OBJ_DANGER_RANGE ) > 0 )
        return true;

    // Need to stand still to shoot and there's somebody to shoot at.
    if ( pOuter->MustStopToShoot() && pOuter->GetNumVisibleEnemiesInRange( pOuter->GetMaxAttackDistance() ) > 0 )
        return true;

    return false;
}

bool CSurvivorObjectiveSchedule::IsOtherComponentBusy()
{
    SetSelfCall( true );
    bool bBusy = GetOuter()->IsBusy() == NPCR::RES_YES;
    SetSelfCall( false );

    return bBusy;
}

bool CSurvivorObjectiveSchedule::ComputePathTo( const Vector& vecPos )
{
    CZMPlayerBot* pOuter = GetOuter();

    const Vector vecMyPos = pOuter->GetAbsOrigin();
    CNavArea* pStart = pOuter->GetLastKnownArea();
    if ( !pStart )
        pStart = TheNavMesh->GetNearestNavArea( vecMyPos, true, 256.0f, false, false );

    CNavArea* pGoal = TheNavMesh->GetNearestNavArea( vecPos, true, 256.0f, false, false );

    m_PathCost.SetStepHeight( pOuter->GetMotor()->GetStepHeight() );
    m_PathCost.SetStartPos( vecMyPos, pStart );
    m_PathCost.SetGoalPos( vecPos, pGoal );

    // NOTE: If the goal can't be reached, a partial path to the closest area is still built.
    // Walking that would just get us stuck at the end, treat it as unreachable.
    bool bComplete = m_Path.Compute( vecMyPos, vecPos, pStart, pGoal, m_PathCost );

    m_vecPathGoal = vecPos;
    m_RepathTimer.Start( 6.0f );

    if ( !bComplete )
    {
        if ( ZMBots::IsDebugging() )
            Msg( "[ZMBot] %s: no complete path to (%.0f %.0f %.0f)\n", pOuter->GetPlayerName(), vecPos.x, vecPos.y, vecPos.z );

        m_Path.Invalidate();
        return false;
    }

    return m_Path.IsValid();
}

bool CSurvivorObjectiveSchedule::MoveTo( const Vector& vecPos, float flTolerance )
{
    CZMPlayerBot* pOuter = GetOuter();

    bool bGoalMoved = m_vecPathGoal.DistToSqr( vecPos ) > ( 64.0f * 64.0f );
    bool bNeedsPath = !m_Path.IsValid() || m_RepathTimer.IsElapsed() || bGoalMoved;

    // New target, start measuring progress again.
    if ( bGoalMoved )
    {
        m_ProgressTimer.Invalidate();
        m_flBestDist = FLT_MAX;
    }

    if ( bNeedsPath && pOuter->GetAbsOrigin().DistToSqr( vecPos ) > ( flTolerance * flTolerance ) )
    {
        m_Path.SetGoalTolerance( flTolerance );

        if ( !ComputePathTo( vecPos ) )
        {
            ++m_nPathFailures;
            return m_nPathFailures < 3;
        }

        m_nPathFailures = 0;
    }

    if ( !m_Path.IsValid() )
        return true;

    // Busy getting something out of our way.
    if ( m_hObstacle.Get() )
    {
        if ( UpdateClearObstacle() )
            return true;
    }

    if ( IsInDanger() || IsOtherComponentBusy() )
    {
        // Not our fault we're not moving.
        m_ProgressTimer.Start( 4.0f );
        m_vecProgressPos = pOuter->GetAbsOrigin();
        return true;
    }

    // Are we actually moving? (Distance to target can grow when the path goes around something.)
    const Vector& vecMyPos = pOuter->GetAbsOrigin();
    if ( !m_ProgressTimer.HasStarted() || vecMyPos.DistToSqr( m_vecProgressPos ) > ( 80.0f * 80.0f ) )
    {
        m_vecProgressPos = vecMyPos;
        m_ProgressTimer.Start( 4.0f );
    }
    else if ( m_ProgressTimer.IsElapsed() )
    {
        // Something in the way we can break or move?
        if ( m_nObstacleClears < 4 && StartClearObstacle() )
        {
            ++m_nObstacleClears;
            m_ProgressTimer.Start( 4.0f );
            m_vecProgressPos = vecMyPos;
            return true;
        }

        // Maybe a railing / ledge. Crouch jump while still pushing forward.
        // ...but not if there's a big drop in front of us. (bots died from fall damage)
        bool bSafeToJump = true;
        {
            Vector vecDir = m_vecPathGoal - vecMyPos;
            const NPCR::NavLink_t* pGoalLink = m_Path.GetGoalLink();
            if ( pGoalLink )
                vecDir = pGoalLink->pos - vecMyPos;
            vecDir.z = 0.0f;
            vecDir.NormalizeInPlace();

            trace_t trDown;
            Vector vecAhead = vecMyPos + vecDir * 48.0f + Vector( 0, 0, 40.0f );
            UTIL_TraceHull( vecAhead, vecAhead - Vector( 0, 0, 140.0f ), Vector( -16, -16, 0 ), Vector( 16, 16, 16 ), MASK_PLAYERSOLID, pOuter, COLLISION_GROUP_PLAYER_MOVEMENT, &trDown );
            bSafeToJump = trDown.fraction < 1.0f || trDown.startsolid;
        }

        if ( m_nJumpAttempts < 3 && bSafeToJump )
        {
            ++m_nJumpAttempts;
            pOuter->PressJump( 0.1f );
            pOuter->PressDuck( 0.8f );

            if ( ZMBots::IsDebugging() )
                Msg( "[ZMBot] %s: stuck, trying to jump over (%i)\n", pOuter->GetPlayerName(), m_nJumpAttempts );

            m_ProgressTimer.Start( 2.0f );
            m_vecProgressPos = vecMyPos;
            m_Path.Update( pOuter );
            m_bMovedThisUpdate = true;
            return true;
        }

        if ( ZMBots::IsDebugging() )
            Msg( "[ZMBot] %s: not moving, giving up at (%.0f %.0f %.0f), target (%.0f %.0f %.0f) %.0f units away\n", pOuter->GetPlayerName(), vecMyPos.x, vecMyPos.y, vecMyPos.z, vecPos.x, vecPos.y, vecPos.z, vecMyPos.DistTo( vecPos ) );

        // Remember the connection we couldn't get through so paths avoid it from now on.
        const NPCR::NavLink_t* pLink = m_Path.GetGoalLink();
        CNavArea* pFrom = pOuter->GetLastKnownArea();
        if ( pLink && pFrom )
        {
            CNavArea* pTo = pLink->area;
            if ( pTo == pFrom )
            {
                const NPCR::NavLink_t* pNext = m_Path.NextLink( pLink );
                pTo = pNext ? pNext->area : nullptr;
            }

            g_ZMBotMapKnowledge.ReportBadLink( pFrom, pTo );
        }

        m_ProgressTimer.Invalidate();
        m_Path.Invalidate();
        return false;
    }

    m_Path.Update( pOuter );
    m_bMovedThisUpdate = true;

    // Look where we're going.
    const NPCR::NavLink_t* pLink = m_Path.GetGoalLink();
    if ( pLink && !pOuter->HasLookTarget() )
    {
        pOuter->SetLookTarget( pLink->pos + Vector( 0.0f, 0.0f, 60.0f ), 0.3f );
    }

    return true;
}

void CSurvivorObjectiveSchedule::ExecuteTask()
{
    CZMPlayerBot* pOuter = GetOuter();

    switch ( m_Task )
    {
    case OBJTASK_LOOT:
    {
        CBaseEntity* pLoot = m_hLoot.Get();
        if ( !pLoot )
        {
            EndTask( "Loot gone" );
            return;
        }

        // Close enough to +use it? Items on tables can't be walked over.
        Vector vecLoot = pLoot->WorldSpaceCenter();
        float flEyeDist = pOuter->EyePosition().DistTo( vecLoot );

        if ( flEyeDist < OBJ_USE_DISTANCE )
        {
            pOuter->SetLookTarget( vecLoot, 0.5f );

            if ( pOuter->GetMotor()->IsFacing( vecLoot, 15.0f ) && ( !m_ActionTimer.HasStarted() || m_ActionTimer.IsElapsed() ) )
            {
                pOuter->PressUse( 0.15f );
                m_ActionTimer.Start( 0.6f );

                if ( ++m_nActionAttempts > 4 )
                {
                    OnLootFailed( pLoot, 45.0f );
                    EndTask( "Couldn't pick up loot" );
                }
            }
            return;
        }

        // Walk to the closest spot. (or over it, if it's on the ground)
        Vector vecTarget;
        if ( !ZMBotUtil::GetReachablePos( pLoot, vecTarget ) )
            vecTarget = pLoot->GetAbsOrigin();

        if ( !MoveTo( vecTarget, 12.0f ) )
        {
            OnLootFailed( pLoot, 60.0f );
            EndTask( "Can't reach loot" );
            return;
        }

        // At the closest walkable spot but still too far to use it.
        if ( pOuter->GetAbsOrigin().AsVector2D().DistToSqr( vecTarget.AsVector2D() ) < ( 24.0f * 24.0f ) && flEyeDist > OBJ_USE_DISTANCE * 1.3f )
        {
            OnLootFailed( pLoot, 60.0f );
            EndTask( "Loot out of reach" );
        }
        break;
    }
    case OBJTASK_EXPLORE:
    {
        if ( !m_pExploreArea )
        {
            EndTask( "No explore area" );
            return;
        }

        Vector vecTarget = m_pExploreArea->GetCenter();

        if ( !MoveTo( vecTarget, 48.0f ) )
        {
            // Don't try that one again.
            g_ZMBotMapKnowledge.MarkVisited( vecTarget, 32.0f );
            EndTask( "Can't reach explore area" );
            return;
        }

        if ( pOuter->GetAbsOrigin().DistToSqr( vecTarget ) < ( 64.0f * 64.0f ) )
        {
            g_ZMBotMapKnowledge.MarkVisited( vecTarget, 200.0f );
            EndTask( "Explored" );
        }
        break;
    }
    case OBJTASK_WAITSQUAD:
    {
        // Look towards the stragglers.
        if ( !pOuter->HasLookTarget() )
        {
            pOuter->SetLookTarget( g_ZMBotSquad.GetCentroid() + Vector( 0.0f, 0.0f, 60.0f ), 1.0f );
        }
        break;
    }
    case OBJTASK_GOAL:
        ExecuteGoal();
        break;
    default:
        break;
    }
}

void CSurvivorObjectiveSchedule::FailGoal( const char* reason, float flCooldown )
{
    auto* pGoal = GetGoal();
    if ( pGoal )
        g_ZMBotMapKnowledge.OnGoalFailed( pGoal, flCooldown );

    if ( GetOuter()->GetCarriedObject() )
        GetOuter()->DropCarriedObject();

    EndTask( reason );
}

void CSurvivorObjectiveSchedule::ExecuteGoal()
{
    ZMBotGoal_t* pGoal = GetGoal();
    if ( !pGoal )
    {
        EndTask( "No goal" );
        return;
    }

    if ( pGoal->bHasEntity && !pGoal->hEnt.Get() )
    {
        g_ZMBotMapKnowledge.OnGoalCompleted( pGoal );
        EndTask( "Goal entity gone (completed)" );
        return;
    }

    switch ( pGoal->type )
    {
    case BOTGOAL_TOUCH:
        ExecuteGoalTouch( pGoal );
        break;
    case BOTGOAL_USE:
        ExecuteGoalUse( pGoal );
        break;
    case BOTGOAL_BREAK:
        ExecuteGoalBreak( pGoal );
        break;
    case BOTGOAL_CARRY:
        ExecuteGoalCarry( pGoal );
        break;
    case BOTGOAL_MOVE:
    case BOTGOAL_DEFEND:
        ExecuteGoalMove( pGoal );
        break;
    default:
        EndTask( "Unknown goal type" );
        break;
    }
}

void CSurvivorObjectiveSchedule::ExecuteGoalTouch( ZMBotGoal_t* pGoal )
{
    CZMPlayerBot* pOuter = GetOuter();
    CBaseEntity* pEnt = pGoal->hEnt.Get();

    bool bInside = false;
    if ( pEnt )
    {
        bInside = pEnt->CollisionProp()->IsPointInBounds( pOuter->WorldSpaceCenter() ) ||
                  pEnt->CollisionProp()->IsPointInBounds( pOuter->GetAbsOrigin() + Vector( 0, 0, 4 ) );
    }
    else
    {
        bInside = pOuter->GetAbsOrigin().DistToSqr( pGoal->vecPos ) < ( pGoal->flRadius * pGoal->flRadius );
    }

    if ( bInside )
    {
        // Stay inside for a moment in case it's a timed trigger.
        if ( !m_ActionTimer.HasStarted() )
        {
            m_ActionTimer.Start( MAX( 1.0f, pGoal->flWaitTime ) );
        }
        else if ( m_ActionTimer.IsElapsed() )
        {
            g_ZMBotMapKnowledge.OnGoalAttempted( pGoal, 25.0f );
            EndTask( "Touched trigger" );
        }
        return;
    }

    if ( !MoveTo( pGoal->vecPos, 16.0f ) )
    {
        FailGoal( "Can't reach trigger", 45.0f );
    }
}

void CSurvivorObjectiveSchedule::ExecuteGoalUse( ZMBotGoal_t* pGoal )
{
    CZMPlayerBot* pOuter = GetOuter();
    CBaseEntity* pEnt = pGoal->hEnt.Get();
    if ( !pEnt )
    {
        // Hint without entity, nothing to use.
        ExecuteGoalMove( pGoal );
        return;
    }

    Vector vecEye = pOuter->EyePosition();
    Vector vecNearest;
    pEnt->CollisionProp()->CalcNearestPoint( vecEye, &vecNearest );

    float flDist = vecEye.DistTo( vecNearest );

    if ( flDist < OBJ_USE_DISTANCE )
    {
        pOuter->SetLookTarget( vecNearest, 0.5f );

        if ( pOuter->GetMotor()->IsFacing( vecNearest, 12.0f ) && ( !m_ActionTimer.HasStarted() || m_ActionTimer.IsElapsed() ) )
        {
            pOuter->PressUse( 0.15f );
            m_ActionTimer.Start( 0.8f );
            ++m_nActionAttempts;

            if ( m_nActionAttempts >= 3 )
            {
                g_ZMBotMapKnowledge.OnGoalAttempted( pGoal, 30.0f );
                EndTask( "Used entity" );
            }
        }
        return;
    }

    Vector vecTarget;
    if ( !ZMBotUtil::GetReachablePos( pEnt, vecTarget ) )
        vecTarget = vecNearest;

    if ( !MoveTo( vecTarget, 24.0f ) )
    {
        FailGoal( "Can't reach usable", 45.0f );
        return;
    }

    // Reached the end of the path but still too far. The entity is probably out of reach.
    if ( !m_Path.IsValid() && pOuter->GetAbsOrigin().DistToSqr( vecTarget ) < ( 32.0f * 32.0f ) && flDist > OBJ_USE_DISTANCE * 1.5f )
    {
        FailGoal( "Usable out of reach", 60.0f );
    }
}

void CSurvivorObjectiveSchedule::ExecuteGoalBreak( ZMBotGoal_t* pGoal )
{
    CZMPlayerBot* pOuter = GetOuter();
    CBaseEntity* pEnt = pGoal->hEnt.Get();
    if ( !pEnt )
        return;

    Vector vecCenter = pEnt->WorldSpaceCenter();
    float flDist = pOuter->EyePosition().DistTo( vecCenter );

    bool bMelee = !pOuter->HasAnyEffectiveRangeWeapons();
    float flRange = bMelee ? 64.0f : MIN( 400.0f, pOuter->GetMaxAttackDistance() );

    if ( flDist < flRange && pOuter->GetSenses()->HasLOS( vecCenter ) )
    {
        if ( bMelee )
            pOuter->EquipWeaponOfType( BOTWEPRANGE_MELEE );
        else if ( !pOuter->HasEquippedWeaponOfType( BOTWEPRANGE_CLOSERANGE ) && !pOuter->HasEquippedWeaponOfType( BOTWEPRANGE_LONGRANGE ) )
            pOuter->EquipWeaponOfType( BOTWEPRANGE_CLOSERANGE ) || pOuter->EquipWeaponOfType( BOTWEPRANGE_LONGRANGE );

        pOuter->SetLookTarget( vecCenter, 0.5f );

        if ( pOuter->GetMotor()->IsFacing( vecCenter, bMelee ? 30.0f : 6.0f ) && pOuter->IsLineOfFireClear( vecCenter ) )
        {
            if ( pOuter->ShouldReload() )
                pOuter->PressReload( 0.1f );
            else
                pOuter->PressFire1( 0.1f );
        }
        return;
    }

    if ( !MoveTo( vecCenter, bMelee ? 40.0f : 200.0f ) )
    {
        FailGoal( "Can't reach breakable", 45.0f );
    }
}

void CSurvivorObjectiveSchedule::ExecuteGoalCarry( ZMBotGoal_t* pGoal )
{
    CZMPlayerBot* pOuter = GetOuter();
    CBaseEntity* pTrigger = pGoal->hEnt.Get();
    CBaseEntity* pCarry = pGoal->hCarryEnt.Get();

    if ( !pCarry )
    {
        FailGoal( "Nothing to carry", 20.0f );
        return;
    }

    CBaseEntity* pHeld = pOuter->GetCarriedObject();

    // Too dangerous to carry stuff around.
    if ( pHeld && pOuter->GetNumVisibleEnemiesInRange( 250.0f ) > 0 )
    {
        pOuter->DropCarriedObject();
        return;
    }

    if ( pHeld != pCarry )
    {
        if ( pHeld )
            pOuter->DropCarriedObject();

        // Go pick it up.
        Vector vecProp = pCarry->WorldSpaceCenter();
        float flDist = pOuter->EyePosition().DistTo( vecProp );

        if ( flDist < OBJ_CARRY_PICKUP_DISTANCE )
        {
            pOuter->SetLookTarget( vecProp, 0.5f );

            if ( !m_ActionTimer.HasStarted() || m_ActionTimer.IsElapsed() )
            {
                m_ActionTimer.Start( 0.5f );

                if ( !pOuter->TryPickupObject( pCarry ) )
                {
                    if ( ++m_nActionAttempts > 8 )
                    {
                        // The object is the problem, not the goal.
                        g_ZMBotMapKnowledge.IgnoreCarryObject( pCarry, 120.0f );
                        EndTask( "Couldn't pick up object, trying another" );
                    }
                }
            }
            return;
        }

        if ( !MoveTo( pCarry->GetAbsOrigin(), 40.0f ) )
        {
            {
                // Maybe another one of these is somewhere we can get to.
                g_ZMBotMapKnowledge.IgnoreCarryObject( pCarry, 90.0f );
                EndTask( "Can't reach object to carry, trying another" );
            }
        }
        return;
    }

    // We're carrying it. Bring it to the trigger.
    bool bInside = pTrigger &&
                   ( pTrigger->CollisionProp()->IsPointInBounds( pCarry->WorldSpaceCenter() ) ||
                       pTrigger->CollisionProp()->IsPointInBounds( pOuter->WorldSpaceCenter() ) );

    if ( bInside || pOuter->GetAbsOrigin().DistToSqr( pGoal->vecPos ) < ( 24.0f * 24.0f ) )
    {
        pOuter->DropCarriedObject();
        g_ZMBotMapKnowledge.OnGoalAttempted( pGoal, 3.0f ); // Next object soon.
        EndTask( "Delivered object" );
        return;
    }

    // Close enough to toss it in? Destinations are often up on something (truck bed, shelf).
    if ( pTrigger )
    {
        Vector vecTriggerCenter = pTrigger->WorldSpaceCenter();
        float flDist = pOuter->EyePosition().DistTo( vecTriggerCenter );

        if ( flDist < 250.0f && pOuter->GetSenses()->HasLOS( vecTriggerCenter ) )
        {
            pOuter->SetLookTarget( vecTriggerCenter, 0.5f );

            if ( pOuter->GetMotor()->IsFacing( vecTriggerCenter, 8.0f ) )
            {
                // Throw it.
                pOuter->PressFire1( 0.1f );
                g_ZMBotMapKnowledge.OnGoalAttempted( pGoal, 3.0f );
                EndTask( "Threw object at destination" );
            }
            return;
        }
    }

    if ( !MoveTo( pGoal->vecPos, 16.0f ) )
    {
        FailGoal( "Can't reach carry destination", 45.0f );
    }
}

void CSurvivorObjectiveSchedule::ExecuteGoalMove( ZMBotGoal_t* pGoal )
{
    CZMPlayerBot* pOuter = GetOuter();

    float flRadius = MAX( 24.0f, pGoal->flRadius );

    if ( pOuter->GetAbsOrigin().DistToSqr( pGoal->vecPos ) < ( flRadius * flRadius ) )
    {
        float flWait = pGoal->flWaitTime;
        if ( pGoal->type == BOTGOAL_DEFEND && flWait <= 0.0f )
            flWait = 20.0f;

        if ( !m_bWaiting )
        {
            m_bWaiting = true;
            m_WaitTimer.Start( flWait );
            // Defending can take longer than the default timeout.
            m_TaskTimeout.Start( flWait + 30.0f );
        }
        else if ( m_WaitTimer.IsElapsed() )
        {
            g_ZMBotMapKnowledge.OnGoalCompleted( pGoal );
            EndTask( "Reached position" );
        }
        return;
    }

    if ( m_bWaiting )
    {
        // We got pushed out, go back.
        m_bWaiting = false;
    }

    if ( !MoveTo( pGoal->vecPos, flRadius * 0.5f ) )
    {
        FailGoal( "Can't reach position", 45.0f );
    }
}

void CSurvivorObjectiveSchedule::OnStuck()
{
    if ( m_Task == OBJTASK_NONE || !m_bMovedThisUpdate )
        return;

    CZMPlayerBot* pOuter = GetOuter();

    ++m_nStuck;

    // Try to get over / through whatever is in our way.
    switch ( m_nStuck % 3 )
    {
    case 1:
        pOuter->PressJump( 0.1f );
        pOuter->PressDuck( 0.6f ); // Crouch jump.
        break;
    case 2:
        pOuter->PressUse( 0.1f ); // Maybe a door.
        break;
    default:
        pOuter->PressJump( 0.1f );
        break;
    }

    m_Path.Invalidate();

    if ( m_nStuck >= 6 )
    {
        if ( m_Task == OBJTASK_GOAL )
        {
            FailGoal( "Stuck", 45.0f );
        }
        else
        {
            if ( m_Task == OBJTASK_EXPLORE && m_pExploreArea )
                g_ZMBotMapKnowledge.MarkVisited( m_pExploreArea->GetCenter(), 64.0f );

            EndTask( "Stuck" );
        }
    }
}

void CSurvivorObjectiveSchedule::OnMoveFailed( NPCR::CBaseNavPath* pPath )
{
    if ( pPath != &m_Path )
        return;

    ++m_nPathFailures;
}

NPCR::QueryResult_t CSurvivorObjectiveSchedule::IsBusy() const
{
    if ( IsSelfCall() )
        return NPCR::RES_NONE;

    return m_bMovedThisUpdate ? NPCR::RES_YES : NPCR::RES_NONE;
}

NPCR::QueryResult_t CSurvivorObjectiveSchedule::ShouldChase( CBaseEntity* pEnemy ) const
{
    // Don't drop what we're carrying for a far away enemy.
    CZMPlayerBot* pOuter = GetOuter();
    if ( pOuter->GetCarriedObject() && pEnemy && pEnemy->GetAbsOrigin().DistTo( pOuter->GetAbsOrigin() ) > 250.0f )
        return NPCR::RES_NO;

    return NPCR::RES_NONE;
}

void CSurvivorObjectiveSchedule::OnLootFailed( CBaseEntity* pLoot, float flIgnoreTime )
{
    g_ZMBotMapKnowledge.IgnoreLoot( GetOuter(), pLoot, flIgnoreTime );

    // Keep failing? Stop wasting time on loot for a while.
    if ( ++m_nLootFailures >= 3 )
    {
        m_nLootFailures = 0;
        m_LootCooldown.Start( 30.0f );
    }
}

// Shooting these next to us is a bad idea. (bots blew themselves up)
static bool IsExplosiveProp( CBaseEntity* pEnt )
{
    auto* pProp = dynamic_cast<CBreakableProp*>( pEnt );
    return pProp && pProp->GetExplosiveDamage() > 0.0f;
}

static bool IsClearableObstacle( CBaseEntity* pEnt )
{
    if ( !pEnt || pEnt->IsWorld() || pEnt->IsPlayer() || pEnt->IsNPC() || pEnt->IsBaseZombie() )
        return false;

    if ( pEnt->IsBaseCombatWeapon() )
        return false;

    // Breakable?
    if ( pEnt->m_takedamage != DAMAGE_NO && pEnt->GetHealth() > 0 )
        return true;

    // Movable?
    IPhysicsObject* pPhys = pEnt->VPhysicsGetObject();
    return pPhys && pPhys->IsMoveable() && pEnt->GetMoveType() == MOVETYPE_VPHYSICS;
}

bool CSurvivorObjectiveSchedule::StartClearObstacle()
{
    CZMPlayerBot* pOuter = GetOuter();

    // Which way are we trying to go?
    Vector vecDir;
    const NPCR::NavLink_t* pLink = m_Path.GetGoalLink();
    if ( pLink )
        vecDir = pLink->pos - pOuter->GetAbsOrigin();
    else
        vecDir = m_vecPathGoal - pOuter->GetAbsOrigin();
    vecDir.z = 0.0f;
    if ( vecDir.NormalizeInPlace() < 1.0f )
    {
        Vector fwd;
        pOuter->EyeVectors( &fwd );
        vecDir = fwd;
        vecDir.z = 0.0f;
        vecDir.NormalizeInPlace();
    }

    CBaseEntity* pObstacle = nullptr;

    // Sweep our hull forward.
    trace_t tr;
    Vector vecStart = pOuter->GetAbsOrigin() + Vector( 0.0f, 0.0f, 4.0f );
    UTIL_TraceHull( vecStart, vecStart + vecDir * 64.0f, Vector( -16, -16, 0 ), Vector( 16, 16, 60 ), MASK_PLAYERSOLID, pOuter, COLLISION_GROUP_PLAYER_MOVEMENT, &tr );

    if ( tr.m_pEnt && IsClearableObstacle( tr.m_pEnt ) )
        pObstacle = tr.m_pEnt;

    // Nothing directly in front, look around our feet.
    if ( !pObstacle )
    {
        CBaseEntity* pList[64];
        Vector vecCenter = pOuter->GetAbsOrigin() + vecDir * 40.0f;
        int count = UTIL_EntitiesInSphere( pList, ARRAYSIZE( pList ), vecCenter, 72.0f, 0 );
        float flBest = FLT_MAX;
        for ( int i = 0; i < count; i++ )
        {
            if ( !IsClearableObstacle( pList[i] ) )
                continue;

            Vector to = pList[i]->WorldSpaceCenter() - pOuter->GetAbsOrigin();
            to.z = 0.0f;
            float dist = to.NormalizeInPlace();
            if ( to.Dot( vecDir ) < 0.3f )
                continue;

            if ( dist < flBest )
            {
                flBest = dist;
                pObstacle = pList[i];
            }
        }
    }

    if ( !pObstacle )
        return false;

    // Hands are full with an objective item. Can't move other stuff now.
    bool bBreakable = pObstacle->m_takedamage != DAMAGE_NO && pObstacle->GetHealth() > 0 && pObstacle->GetHealth() < 300 && !IsExplosiveProp( pObstacle );
    if ( pOuter->GetCarriedObject() && pOuter->GetCarriedObject() != pObstacle )
    {
        if ( !bBreakable )
            return false;

        pOuter->DropCarriedObject();
    }

    m_hObstacle.Set( pObstacle );
    m_vecClearDir = vecDir;
    m_bObstacleBreak = bBreakable;
    m_nClearAttempts = 0;
    m_ClearTimer.Start( 6.0f );
    m_ClearActionTimer.Invalidate();

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] %s: clearing obstacle %s '%s' (%s)\n", pOuter->GetPlayerName(), pObstacle->GetClassname(),
            STRING( pObstacle->GetEntityName() ), m_bObstacleBreak ? "break" : "move" );

    return true;
}

void CSurvivorObjectiveSchedule::StopClearObstacle()
{
    CZMPlayerBot* pOuter = GetOuter();
    CBaseEntity* pObstacle = m_hObstacle.Get();

    if ( pObstacle && pOuter->GetCarriedObject() == pObstacle )
        pOuter->DropCarriedObject();

    m_hObstacle.Set( nullptr );
    m_Path.Invalidate(); // Repath, the way may be different now.
}

bool CSurvivorObjectiveSchedule::UpdateClearObstacle()
{
    CZMPlayerBot* pOuter = GetOuter();
    CBaseEntity* pObstacle = m_hObstacle.Get();

    if ( !pObstacle || m_ClearTimer.IsElapsed() || pOuter->EyePosition().DistTo( pObstacle->WorldSpaceCenter() ) > 150.0f )
    {
        StopClearObstacle();
        return false;
    }

    Vector vecCenter = pObstacle->WorldSpaceCenter();

    if ( m_bObstacleBreak )
    {
        // Gun if we have one, otherwise whatever melee we have.
        if ( pOuter->HasAnyEffectiveRangeWeapons() )
        {
            if ( !pOuter->HasEquippedWeaponOfType( BOTWEPRANGE_CLOSERANGE ) && !pOuter->HasEquippedWeaponOfType( BOTWEPRANGE_LONGRANGE ) )
                pOuter->EquipWeaponOfType( BOTWEPRANGE_CLOSERANGE ) || pOuter->EquipWeaponOfType( BOTWEPRANGE_LONGRANGE );
        }
        else
        {
            pOuter->EquipWeaponOfType( BOTWEPRANGE_MELEE );
        }

        pOuter->SetLookTarget( vecCenter, 0.3f );

        if ( pOuter->GetMotor()->IsFacing( vecCenter, 15.0f ) )
        {
            if ( pOuter->ShouldReload() )
                pOuter->PressReload( 0.1f );
            else
                pOuter->PressFire1( 0.1f );
        }
        return true;
    }

    // Move it out of the way: pick it up and throw it to the side.
    if ( pOuter->GetCarriedObject() == pObstacle )
    {
        // Perpendicular to where we want to go.
        Vector vecSide( -m_vecClearDir.y, m_vecClearDir.x, 0.0f );
        if ( m_nClearAttempts % 2 )
            vecSide = -vecSide;

        Vector vecThrowAt = pOuter->EyePosition() + vecSide * 200.0f;
        pOuter->SetLookTarget( vecThrowAt, 0.3f );

        if ( pOuter->GetMotor()->IsFacing( vecThrowAt, 15.0f ) )
        {
            pOuter->PressFire1( 0.1f ); // Throw.
            m_hObstacle.Set( nullptr );
            m_Path.Invalidate();
        }
        return true;
    }

    pOuter->SetLookTarget( vecCenter, 0.3f );

    if ( !m_ClearActionTimer.HasStarted() || m_ClearActionTimer.IsElapsed() )
    {
        m_ClearActionTimer.Start( 0.4f );

        if ( !pOuter->TryPickupObject( pObstacle ) && ++m_nClearAttempts > 6 )
        {
            // Can't pick it up, try to break it instead if possible.
            if ( pObstacle->m_takedamage != DAMAGE_NO && !IsExplosiveProp( pObstacle ) )
            {
                m_bObstacleBreak = true;
            }
            else
            {
                StopClearObstacle();
                return false;
            }
        }
    }

    return true;
}
