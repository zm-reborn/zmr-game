#include "cbase.h"

#include "zmr_survivor_combat.h"
#include "zmr_survivor_follow.h"

#include "bots/zmr_bot_dangermap.h"
#include "bots/zmr_bot_squad.h"
#include "bots/zmr_bot_tactics.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

extern ConVar zm_sv_debug_bot_lookat;

CSurvivorCombatSchedule::CSurvivorCombatSchedule()
{
    m_pAttackCloseRangeSched = new CSurvivorAttackCloseRangeSchedule;
    m_pAttackLongRangeSched = new CSurvivorAttackLongRangeSchedule;
    m_pThrowSched = new CSurvivorThrowSchedule;

    m_vecLookAt = vec3_origin;
    m_pLastLookArea = nullptr;
    m_bMovingOutOfRange = false;
}

CSurvivorCombatSchedule::~CSurvivorCombatSchedule()
{
    delete m_pAttackCloseRangeSched;
    delete m_pAttackLongRangeSched;
    delete m_pThrowSched;
}

NPCR::CSchedule<CZMPlayerBot>* CSurvivorCombatSchedule::CreateFriendSchedule()
{
    return new CSurvivorFollowSchedule;
}

void CSurvivorCombatSchedule::OnStart()
{
    m_NextEnemyScan.Invalidate();
    m_NextRangeCheck.Invalidate();
    m_NextHeardLook.Invalidate();
    m_NextLookAround.Invalidate();
    m_hLastCombatTarget.Set( nullptr );
}

void CSurvivorCombatSchedule::OnContinue()
{
    m_Path.Invalidate();
    m_NextLookAround.Start( 4.0f );
}

void CSurvivorCombatSchedule::OnIntercept()
{
    m_Path.Invalidate();
}

void CSurvivorCombatSchedule::OnUpdate()
{
    CZMPlayerBot* pOuter = GetOuter();

    if ( !pOuter->IsHuman() )
    {
        return;
    }

    if ( !m_NextEnemyScan.HasStarted() || m_NextEnemyScan.IsElapsed() )
    {
        m_NextEnemyScan.Start( 0.2f );

        // A group of zombies at a distance? Blow them up. (rate limited and difficulty checked inside)
        Vector vecThrowTarget;
        if ( pOuter->FindGrenadeTarget( vecThrowTarget ) )
        {
            m_pThrowSched->SetTarget( vecThrowTarget );
            Intercept( m_pThrowSched, "Grenade on a group of zombies!" );
            return;
        }

        // Most dangerous visible enemy first.
        CBaseEntity* pClosestEnemy = pOuter->SelectBestEnemy();

        //CBaseEntity* pCurEnemy = m_hLastCombatTarget.Get();

        if ( pClosestEnemy && pOuter->ShouldChase( pClosestEnemy ) != NPCR::RES_NO )
        {
            m_hLastCombatTarget.Set( pClosestEnemy );

            if ( pOuter->HasAnyEffectiveRangeWeapons() )
            {
                // Long range only when the target is far and nothing else is close.
                if ( pClosestEnemy->GetAbsOrigin().DistTo( pOuter->GetPosition() ) > 400.0f && pOuter->GetNumVisibleEnemiesInRange( 250.0f ) == 0 )
                {
                    m_pAttackLongRangeSched->SetAttackTarget( pClosestEnemy );
                    Intercept( m_pAttackLongRangeSched, "Trying to attack long range!" );
                }

                if ( !IsIntercepted() )
                {
                    m_pAttackCloseRangeSched->SetAttackTarget( pClosestEnemy );
                    m_pAttackCloseRangeSched->SetMeleeing( false );
                    Intercept( m_pAttackCloseRangeSched, "Trying to attack close range!" );
                }
            }
            else if ( pClosestEnemy->GetAbsOrigin().DistTo( pOuter->GetPosition() ) < 160.0f )
            {
                m_pAttackCloseRangeSched->SetAttackTarget( pClosestEnemy );
                m_pAttackCloseRangeSched->SetMeleeing( true );
                Intercept( m_pAttackCloseRangeSched, "Trying to attack close range with melee!" );
            }

            if ( IsIntercepted() )
                return;
        }
    }

    SetSelfCall( true ); // Ignore our own IsBusy listener.
    bool bBusy = pOuter->IsBusy() == NPCR::RES_YES;
    SetSelfCall( false );

    if ( !bBusy && ( !m_NextRangeCheck.HasStarted() || m_NextRangeCheck.IsElapsed() ) )
    {
        m_NextRangeCheck.Start( 0.5f );

        CBaseEntity* pEnemy = m_hLastCombatTarget.Get();
        if ( pEnemy )
        {
            if ( ShouldMoveBack( pEnemy ) )
                MoveBackFromThreat( pEnemy );
        }
    }

    if ( m_Path.IsValid() && !bBusy )
    {
        m_Path.Update( pOuter );
    }
    else
    {
        m_Path.Invalidate();

        m_bMovingOutOfRange = false;

        if ( !m_NextLookAround.HasStarted() || m_NextLookAround.IsElapsed() )
        {
            m_NextLookAround.Start( random->RandomFloat( 4.0f, 10.0f ) );

            CNavArea* pMyArea = pOuter->GetLastKnownArea();

            // Squad on the move: everybody watches their own sector around the leader.
            float flSectorYaw;
            bool bSector = g_ZMBotSquad.GetSectorYaw( pOuter, flSectorYaw );
            if ( bSector )
            {
                Vector dir;
                AngleVectors( QAngle( 0.0f, flSectorYaw + random->RandomFloat( -40.0f, 40.0f ), 0.0f ), &dir );

                m_vecLookAt = pOuter->EyePosition() + dir * 1024.0f;
            }

            if ( !bSector && pMyArea )
            {
                // Look towards the neighbor where we remember the most trouble. (randomness keeps it from being predictable)
                CNavArea* pBestArea = nullptr;
                float flBestScore = -FLT_MAX;
                for ( int i = 0; i < NUM_DIRECTIONS; i++ )
                {
                    CNavArea* pArea = pMyArea->GetRandomAdjacentArea( (NavDirType)i );
                    if ( !pArea || pArea == m_pLastLookArea )
                        continue;

                    float flScore = g_ZMBotDangerMap.GetDanger( pArea ) * 3.0f + random->RandomFloat( 0.0f, 2.0f );
                    if ( flScore > flBestScore )
                    {
                        flBestScore = flScore;
                        pBestArea = pArea;
                    }
                }

                if ( pBestArea )
                {
                    m_pLastLookArea = pBestArea;
                    m_vecLookAt = pBestArea->GetRandomPoint() + Vector( 0.0f, 0.0f, 64.0f );
                }
            }
        }
    }

    // Nothing to shoot at, top off our weapon.
    if ( !m_NextReloadCheck.HasStarted() || m_NextReloadCheck.IsElapsed() )
    {
        m_NextReloadCheck.Start( 1.0f );

        CZMBaseWeapon* pWep = pOuter->GetActiveWeapon();
        if ( pWep && pWep->UsesClipsForAmmo1() && pWep->Clip1() < ( pWep->GetMaxClip1() * 0.6f ) &&
             pOuter->GetAmmoCount( pWep->GetPrimaryAmmoType() ) > 0 &&
             pOuter->GetNumVisibleEnemiesInRange( 600.0f ) == 0 )
        {
            pOuter->PressReload( 0.1f );
        }

        // Prefer having a gun out.
        if ( !pOuter->HasEquippedWeaponOfType( BOTWEPRANGE_CLOSERANGE ) && !pOuter->HasEquippedWeaponOfType( BOTWEPRANGE_LONGRANGE ) && !pOuter->GetCarriedObject() && !pOuter->WantsHands() )
        {
            if ( !pOuter->EquipWeaponOfType( BOTWEPRANGE_CLOSERANGE ) )
                pOuter->EquipWeaponOfType( BOTWEPRANGE_LONGRANGE );
        }
    }

    // Something else wants us to look somewhere. (objective, movement direction)
    if ( pOuter->HasLookTarget() )
    {
        m_vecLookAt = pOuter->GetLookTarget();
        m_NextLookAround.Start( 2.0f );
    }

    bool bIsFacing = pOuter->GetMotor()->IsFacing( m_vecLookAt );

    if ( zm_sv_debug_bot_lookat.GetBool() )
    {
        Vector box( 4.0f, 4.0f, 4.0f );
        NDebugOverlay::Box( m_vecLookAt, -box, box, ( !bIsFacing ) ? 255 : 0, bIsFacing ? 255 : 0, 0, 0, 0.1f );
    }

    if ( !bIsFacing )
    {
        pOuter->GetMotor()->FaceTowards( m_vecLookAt );
    }
}

void CSurvivorCombatSchedule::OnSpawn()
{
    m_Path.Invalidate();
}

void CSurvivorCombatSchedule::OnHeardSound( CSound* pSound )
{
    if ( !m_bMovingOutOfRange && ( !m_NextHeardLook.HasStarted() || m_NextHeardLook.IsElapsed() ) )
    {
        m_NextHeardLook.Start( 5.0f );
        m_NextLookAround.Start( 3.0f );

        auto* pOwner = pSound->m_hOwner.Get();

        if ( pOwner && pOwner->IsPlayer() )
        {
            // Face shooter's direction.
            Vector fwd;
            AngleVectors( pOwner->EyeAngles(), &fwd );

            m_vecLookAt = pOwner->EyePosition() + fwd * 1024.0f;
        }
        else
        {
            m_vecLookAt = pSound->GetSoundOrigin();
        }
    }
}

void CSurvivorCombatSchedule::OnForcedMove( CNavArea* pArea )
{
    m_Path.Invalidate();

    auto& vecMyPos = GetOuter()->GetAbsOrigin();
    auto vecTarget = pArea->GetRandomPoint();

    auto* pStart = GetOuter()->GetLastKnownArea();

    m_PathCost.SetStartPos( vecMyPos, pStart );
    m_PathCost.SetGoalPos( vecTarget, pArea );

    m_Path.Compute( vecMyPos, vecTarget, pStart, pArea, m_PathCost );
}

NPCR::QueryResult_t CSurvivorCombatSchedule::IsBusy() const
{
    return ( m_Path.IsValid() &&
               !IsSelfCall() ) // Ignore if we're the one asking.
             ? NPCR::RES_YES
             : NPCR::RES_NONE;
}

bool CSurvivorCombatSchedule::ShouldMoveBack( CBaseEntity* pEnemy ) const
{
    float flDistSqr = pEnemy->GetAbsOrigin().DistToSqr( GetOuter()->GetPosition() );

    // ZMRTODO: Take into account velocity.
    float flRange = ZMBotTactics::GetKeepAwayRange( GetOuter(), pEnemy, false );
    if ( flDistSqr > ( flRange * flRange ) )
        return false;

    return true;
}

void CSurvivorCombatSchedule::MoveBackFromThreat( CBaseEntity* pEnemy )
{
    CZMPlayerBot* pOuter = GetOuter();

    const Vector vecEnemyPos = pEnemy->GetAbsOrigin();
    const Vector vecMyPos = pOuter->GetPosition();

    Vector dir = ( vecMyPos - vecEnemyPos );
    dir.z = 0.0f;
    dir.NormalizeInPlace();

    // Best spot away from the zombies, not just straight back.
    float flRetreatDist = MAX( 128.0f, ZMBotTactics::GetKeepAwayRange( pOuter, pEnemy, false ) );
    Vector vecTarget = vecMyPos + dir * flRetreatDist;
    Vector vecOriginalTarget = vecTarget;

    bool bTactical = ZMBotTactics::FindRetreatPos( pOuter, pEnemy, flRetreatDist, vecTarget );

    CNavArea* pStart = pOuter->GetLastKnownArea();
    CNavArea* pGoal = TheNavMesh->GetNearestNavArea( vecTarget, true, 200.0f, false );

    if ( pGoal && !bTactical )
    {
        pGoal->GetClosestPointOnArea( vecTarget, &vecTarget );

        // We don't want to go forward!
        if ( ( vecTarget - vecMyPos ).Normalized().Dot( dir ) < 0.0f )
        {
            vecTarget = vecOriginalTarget;
        }
    }

    m_PathCost.SetStartPos( vecMyPos, pStart );
    m_PathCost.SetGoalPos( vecTarget, pGoal );

    m_Path.Compute( vecMyPos, vecTarget, pStart, pGoal, m_PathCost );

    m_bMovingOutOfRange = m_Path.IsValid();

    m_vecLookAt = pEnemy->WorldSpaceCenter();
}
