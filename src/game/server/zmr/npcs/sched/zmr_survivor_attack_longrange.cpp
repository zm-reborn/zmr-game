#include "cbase.h"

#include "zmr_survivor_attack_longrange.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

CSurvivorAttackLongRangeSchedule::CSurvivorAttackLongRangeSchedule()
{
    m_pAttackCloseRangeSched = new CSurvivorAttackCloseRangeSchedule;
    m_pThrowSched = new CSurvivorThrowSchedule;
}

CSurvivorAttackLongRangeSchedule::~CSurvivorAttackLongRangeSchedule()
{
    delete m_pAttackCloseRangeSched;
    delete m_pThrowSched;
}

void CSurvivorAttackLongRangeSchedule::OnStart()
{
    CZMPlayerBot* pOuter = GetOuter();

    if ( !pOuter->EquipWeaponOfType( BOTWEPRANGE_LONGRANGE ) )
    {
        End( "Couldn't equip any long range weapons!" );
        return;
    }
}

void CSurvivorAttackLongRangeSchedule::OnContinue()
{
    End( "Done." );
}

void CSurvivorAttackLongRangeSchedule::OnUpdate()
{
    CZMPlayerBot* pOuter = GetOuter();

    CBaseEntity* pEnemy = GetAttackTarget();
    if ( !pEnemy || !pEnemy->IsAlive() )
    {
        End( "No enemy left!" );
        return;
    }

    if ( !pOuter->WeaponHasAmmo( pOuter->GetActiveWeapon() ) )
    {
        End( "No ammo left!" );
        return;
    }

    // A group at a distance is a job for a grenade. (rate limited and difficulty checked inside)
    Vector vecThrowTarget;
    if ( pOuter->FindGrenadeTarget( vecThrowTarget ) )
    {
        m_pThrowSched->SetTarget( vecThrowTarget );
        Intercept( m_pThrowSched, "Grenade on a group of zombies!" );
        return;
    }

    // Something more dangerous showed up? (rate limited inside)
    if ( CBaseEntity* pBetter = pOuter->FindBetterEnemy( pEnemy ) )
    {
        SetAttackTarget( pBetter );
        pEnemy = pBetter;
    }

    // Too close, or getting swarmed.
    if ( pEnemy->GetAbsOrigin().DistTo( pOuter->GetPosition() ) < 128.0f || pOuter->GetNumVisibleEnemiesInRange( 200.0f ) >= 2 )
    {
        m_pAttackCloseRangeSched->SetAttackTarget( pEnemy );
        Intercept( m_pAttackCloseRangeSched, "Enemy too close!" );
        return;
    }

    Vector vecAimTarget = pOuter->GetAimPosition( pEnemy );

    pOuter->GetMotor()->FaceTowards( vecAimTarget );

    if ( !pOuter->MustStopToShoot() || pOuter->GetLocalVelocity().IsLengthLessThan( 1.0f ) )
    {
        pOuter->TryFireAt( pEnemy, vecAimTarget, false );
    }
}

NPCR::QueryResult_t CSurvivorAttackLongRangeSchedule::IsBusy() const
{
    return m_Path.IsValid() ? NPCR::RES_YES : NPCR::RES_NONE;
}

NPCR::QueryResult_t CSurvivorAttackLongRangeSchedule::ShouldChase( CBaseEntity* pEnemy ) const
{
    return IsDone() ? NPCR::RES_NONE : NPCR::RES_NO;
}
