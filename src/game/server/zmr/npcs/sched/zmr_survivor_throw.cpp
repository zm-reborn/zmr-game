#include "cbase.h"

#include "weapons/zmr_basethrowable.h"

#include "zmr_survivor_throw.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

CSurvivorThrowSchedule::CSurvivorThrowSchedule()
{
    m_vecTarget = vec3_origin;
    m_angAim = vec3_angle;
    m_bHasAim = false;
    m_bPressed = false;
}

CSurvivorThrowSchedule::~CSurvivorThrowSchedule()
{
}

void CSurvivorThrowSchedule::OnStart()
{
    m_bHasAim = false;
    m_bPressed = false;
    m_Timeout.Start( 8.0f );
    m_NextSwitch.Invalidate();

    if ( !GetOuter()->FindThrowable() )
        End( "No throwable!" );
}

void CSurvivorThrowSchedule::OnEnd()
{
    // Never leave the button held down.
    GetOuter()->UnPressFire1();
}

void CSurvivorThrowSchedule::OnContinue()
{
    End( "Done." );
}

void CSurvivorThrowSchedule::OnUpdate()
{
    CZMPlayerBot* pOuter = GetOuter();

    if ( m_Timeout.IsElapsed() )
    {
        End( "Took too long." );
        return;
    }

    auto* pThrowable = dynamic_cast<CZMBaseThrowableWeapon*>( pOuter->GetActiveWeapon() );

    // Get it out first.
    if ( !pThrowable )
    {
        CZMBaseThrowableWeapon* pOwned = pOuter->FindThrowable();
        if ( !pOwned )
        {
            // Used up. (The weapon removes itself after the throw.)
            End( m_bPressed ? "Thrown." : "Lost the throwable!" );
            return;
        }

        if ( !m_NextSwitch.HasStarted() || m_NextSwitch.IsElapsed() )
        {
            m_NextSwitch.Start( 0.5f );
            pOuter->Weapon_Switch( pOwned );
        }
        return;
    }

    ZMThrowState_t state = pThrowable->GetThrowState();

    if ( state == THROWSTATE_THROWN )
    {
        End( "Thrown." );
        return;
    }

    // Zombies in our face before we even started, forget it. (Afterwards we have to finish the throw.)
    if ( state == THROWSTATE_IDLE && !m_bPressed && pOuter->GetNumVisibleEnemiesInRange( 180.0f ) > 0 )
    {
        End( "Enemies too close to throw." );
        return;
    }

    m_bHasAim = pOuter->SolveThrowAngle( pThrowable, m_vecTarget, m_angAim );
    if ( !m_bHasAim )
    {
        if ( state == THROWSTATE_IDLE )
        {
            End( "Can't reach the target." );
            return;
        }

        // Already armed. Just throw it forward.
        m_angAim = pOuter->EyeAngles();
    }

    pOuter->GetMotor()->FaceTowards( m_angAim );

    if ( state == THROWSTATE_IDLE )
    {
        // Start the arming / draw back animation.
        pOuter->PressFire1( 10.0f );
        m_bPressed = true;
    }
    else if ( state == THROWSTATE_READYTOTHROW )
    {
        // Let go once we're pointing the right way.
        if ( pOuter->GetMotor()->IsFacing( m_angAim, 4.0f ) )
        {
            pOuter->UnPressFire1();
        }
    }
}
