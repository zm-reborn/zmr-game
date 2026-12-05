#include "cbase.h"
#include "gameinterface.h"
#include "in_buttons.h"
#include "soundent.h"

#include "npcr/npcr_schedule.h"
#include "npcr/npcr_senses.h"

#include "movevars_shared.h"
#include "weapons/zmr_basethrowable.h"
#include "weapons/zmr_fistscarry.h"
#include "zmr_playerbot.h"
#include "zmr_zombiebase.h"

#include "bots/zmr_bot_cvars.h"
#include "bots/zmr_bot_dangermap.h"
#include "bots/zmr_bot_manager.h"
#include "bots/zmr_bot_squad.h"
#include "bots/zmr_bot_weapons.h"
#include "npcs/sched/zmr_bot_main.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

ConVar zm_sv_debug_bot_lookat( "zm_sv_debug_bot_lookat", "0" );

class CZMPlayerSenses : public NPCR::CBaseSenses
{
public:
    CZMPlayerSenses( CZMPlayerBot* pNPC ) : NPCR::CBaseSenses( pNPC )
    {
    }

    virtual void FindNewEntities( CUtlVector<CBaseEntity*>& vListEntities ) override
    {
        CBaseEntity* pEnt = nullptr;
        while ( ( pEnt = gEntList.FindEntityByClassname( pEnt, "npc_*" ) ) != nullptr )
        {
            if ( pEnt->IsBaseZombie() && pEnt->IsAlive() )
                vListEntities.AddToTail( pEnt );
        }
    }

    virtual int GetSoundMask() const override { return SOUND_COMBAT | SOUND_DANGER; }
};

extern ConVar bot_mimic;
extern ConVar bot_mimic_pitch_offset;
extern ConVar bot_mimic_yaw_offset;
extern ConVar bot_mimic_target;
extern ConVar bot_attack;

LINK_ENTITY_TO_CLASS( npcr_player_zm, CZMPlayerBot );
PRECACHE_REGISTER( npcr_player_zm );

CZMPlayerBot::CZMPlayerBot()
{
    m_hFollowTarget.Set( nullptr );
    m_vecLookTarget = vec3_origin;
    m_hLastAimTarget.Set( nullptr );
    m_vecAimError = vec3_origin;
    m_flAimTargetAcquiredTime = 0.0f;
    m_bHasOwnTask = false;
    m_hLastAttacker.Set( nullptr );
    m_flLastAttackedTime = -FLT_MAX;
    m_flLastAimTime = -FLT_MAX;
    m_szDebugStatus[0] = '\0';

    // Rolled on the first spawn. (See Spawn)
    m_flAggression = m_flCaution = 0.5f;
    m_bPersonalityRolled = false;
}

CZMPlayerBot::~CZMPlayerBot()
{
}

NPCR::CScheduleInterface* CZMPlayerBot::CreateScheduleInterface()
{
    return new NPCR::CScheduleInterface( this, new CPlayerBotMainSchedule );
}

NPCR::CBaseSenses* CZMPlayerBot::CreateSenses()
{
    return new CZMPlayerSenses( this );
}

bool CZMPlayerBot::ShouldUpdate() const
{
    if ( m_lifeState != LIFE_ALIVE )
        return false;

    return CBaseNPC::ShouldUpdate();
}

void CZMPlayerBot::Spawn()
{
    BaseClass::Spawn();

    NPCR::CEventDispatcher::OnSpawn();

    // Everybody plays a little differently. (Kept for the bot's whole life.)
    // Own random stream: the shared one gets reseeded by the engine, so bots added in the same frame would all be alike.
    if ( !m_bPersonalityRolled )
    {
        m_bPersonalityRolled = true;

        if ( zm_bot_personality.GetBool() )
        {
            CUniformRandomStream stream;
            stream.SetSeed( (int)( Plat_FloatTime() * 1000.0 ) );

            // Bots spawned in the same millisecond get the same seed, so each one also skips ahead by its index.
            for ( int i = 0; i < entindex() * 2; i++ )
                stream.RandomInt( 0, 1 );

            m_flAggression = stream.RandomFloat( 0.0f, 1.0f );
            m_flCaution = stream.RandomFloat( 0.0f, 1.0f );
        }
    }

    if ( ZMBots::IsDebugging() && IsHuman() )
        Msg( "[ZMBot] %s: personality aggression %.2f, caution %.2f\n", GetPlayerName(), m_flAggression, m_flCaution );
}

CZMPlayer* CZMPlayerBot::CreateZMBot( const char* playername )
{
    char name[128];
    Q_strncpy( name, ( playername && ( *playername ) ) ? playername : "L Ron Hubbard", sizeof( name ) );

    CZMPlayer* pPlayer = NPCR::CPlayer<CZMPlayer>::CreateBot<CZMPlayerBot>( name );

    return pPlayer;
}

CBasePlayer* CZMPlayerBot::BotPutInServer( edict_t* pEdict, const char* playername )
{
    CZMPlayer* pPlayer = CreatePlayer( "npcr_player_zm", pEdict );

    if ( pPlayer )
    {
        pPlayer->SetPlayerName( playername );
        pPlayer->SetPickPriority( 0 );

        pPlayer->ClearFlags();
        pPlayer->AddFlag( FL_CLIENT | FL_FAKECLIENT );
    }

    return pPlayer;
}

bool CZMPlayerBot::OverrideUserCmd( CUserCmd& cmd )
{
    if ( bot_attack.GetBool() )
        cmd.buttons |= IN_ATTACK;

    if ( bot_mimic.GetInt() <= 0 )
        return false;

    // A specific target?
    if ( bot_mimic_target.GetInt() > 0 && bot_mimic_target.GetInt() == entindex() )
    {
        return false;
    }

    CBasePlayer* pPlayer = UTIL_PlayerByIndex( bot_mimic.GetInt() );
    if ( !pPlayer )
        return false;

    const CUserCmd* pPlyCmd = pPlayer->GetLastUserCommand();
    if ( !pPlyCmd )
        return false;

    cmd = *pPlyCmd;
    cmd.viewangles[PITCH] += bot_mimic_pitch_offset.GetFloat();
    cmd.viewangles[YAW] += bot_mimic_yaw_offset.GetFloat();
    cmd.viewangles[ROLL] = 0.0f;

    // HACK
    SetEyeAngles( cmd.viewangles );

    return true;
}

ZMBotWeaponTypeRange_t CZMPlayerBot::GetWeaponType( CZMBaseWeapon* pWeapon )
{
    if ( !pWeapon )
        return BOTWEPRANGE_INVALID;

    return GetWeaponType( pWeapon->GetClassname() );
}

bool CZMPlayerBot::MustStopToShoot() const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();
    if ( !pWep )
        return false;

    const ZMBotWeaponProfile_t* pProfile = ZMBotWeapons::Find( pWep->GetClassname() );

    return pProfile && pProfile->type == BOTWEPRANGE_LONGRANGE && pProfile->bStopToShoot;
}

ZMBotWeaponTypeRange_t CZMPlayerBot::GetWeaponType( const char* classname )
{
    const ZMBotWeaponProfile_t* pProfile = ZMBotWeapons::Find( classname );

    return pProfile ? pProfile->type : BOTWEPRANGE_INVALID;
}

bool CZMPlayerBot::HasWeaponOfType( ZMBotWeaponTypeRange_t wepType ) const
{
    for ( int i = 0; i < MAX_WEAPONS; i++ )
    {
        CBaseCombatWeapon* pWep = m_hMyWeapons.Get( i );
        if ( pWep && GetWeaponType( ToZMBaseWeapon( pWep ) ) == wepType )
        {
            return true;
        }
    }

    return false;
}

bool CZMPlayerBot::HasEquippedWeaponOfType( ZMBotWeaponTypeRange_t wepType ) const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();

    return ( pWep && GetWeaponType( pWep ) == wepType );
}

bool CZMPlayerBot::EquipWeaponOfType( ZMBotWeaponTypeRange_t wepType )
{
    CZMBaseWeapon* pWep = FindWeaponOfType( wepType );
    if ( !pWep )
        return false;

    if ( pWep == m_hActiveWeapon.Get() )
        return true;

    Weapon_Switch( pWep );
    return pWep == m_hActiveWeapon.Get();
}

ZMBotWeaponTypeRange_t CZMPlayerBot::GetCurrentWeaponType() const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();
    if ( !pWep )
        return BOTWEPRANGE_INVALID;

    return GetWeaponType( pWep );
}

bool CZMPlayerBot::WeaponHasAmmo( CZMBaseWeapon* pWeapon ) const
{
    if ( !pWeapon )
        return false;

    if ( !pWeapon->UsesPrimaryAmmo() )
        return true;

    return pWeapon->Clip1() > 0 || GetAmmoCount( pWeapon->GetPrimaryAmmoType() ) > 0;
}

bool CZMPlayerBot::ShouldReload() const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();
    if ( !pWep )
        return false;

    return ( pWep->UsesClipsForAmmo1() && pWep->UsesPrimaryAmmo() && pWep->Clip1() == 0 );
}

bool CZMPlayerBot::HasAnyEffectiveRangeWeapons() const
{
    for ( int i = 0; i < MAX_WEAPONS; i++ )
    {
        CZMBaseWeapon* pWep = ToZMBaseWeapon( m_hMyWeapons.Get( i ) );
        if ( !pWep )
            continue;

        ZMBotWeaponTypeRange_t wepType = GetWeaponType( pWep );
        if ( wepType != BOTWEPRANGE_CLOSERANGE && wepType != BOTWEPRANGE_LONGRANGE )
            continue;

        if ( WeaponHasAmmo( pWep ) )
            return true;
    }

    return false;
}

float CZMPlayerBot::ScoreWeaponFor( CZMBaseWeapon* pWep, float flEnemyDist, int nCrowd ) const
{
    const ZMBotWeaponProfile_t* pProfile = ZMBotWeapons::Find( pWep->GetClassname() );
    if ( !pProfile )
        return -FLT_MAX;

    // Only guns with ammo. Melee and throwables have their own logic.
    if ( pProfile->type != BOTWEPRANGE_CLOSERANGE && pProfile->type != BOTWEPRANGE_LONGRANGE )
        return -FLT_MAX;

    if ( !WeaponHasAmmo( pWep ) )
        return -FLT_MAX;

    float score = pProfile->iPriority;

    // Groups: shotguns and automatics.
    if ( nCrowd >= 3 )
        score += pProfile->iCrowd;

    if ( flEnemyDist > pProfile->flMaxDist )
        score -= 100.0f;

    // Right tool for the distance.
    if ( pProfile->type == BOTWEPRANGE_LONGRANGE && flEnemyDist < 200.0f )
        score -= 2.0f;
    else if ( pProfile->type == BOTWEPRANGE_CLOSERANGE && flEnemyDist > 500.0f )
        score -= 3.0f;

    // Don't swap for tiny gains, deploying takes time.
    if ( pWep == GetActiveWeapon() )
        score += 2.0f;

    return score;
}

CZMBaseWeapon* CZMPlayerBot::FindBestWeaponFor( CBaseEntity* pEnemy ) const
{
    float flDist = pEnemy ? pEnemy->GetAbsOrigin().DistTo( GetAbsOrigin() ) : 0.0f;
    int nCrowd = GetNumVisibleEnemiesInRange( 300.0f );

    CZMBaseWeapon* pBest = nullptr;
    float flBestScore = -FLT_MAX;

    for ( int i = 0; i < MAX_WEAPONS; i++ )
    {
        CZMBaseWeapon* pWep = ToZMBaseWeapon( m_hMyWeapons.Get( i ) );
        if ( !pWep )
            continue;

        float score = ScoreWeaponFor( pWep, flDist, nCrowd );
        if ( score > flBestScore )
        {
            flBestScore = score;
            pBest = pWep;
        }
    }

    return pBest;
}

bool CZMPlayerBot::EquipBestWeaponFor( CBaseEntity* pEnemy )
{
    CZMBaseWeapon* pWep = FindBestWeaponFor( pEnemy );
    if ( !pWep )
        return false;

    if ( pWep == m_hActiveWeapon.Get() )
        return true;

    Weapon_Switch( pWep );
    return pWep == m_hActiveWeapon.Get();
}

void CZMPlayerBot::ReconsiderWeapon( CBaseEntity* pEnemy )
{
    // Out of ammo in the current gun, switch right away.
    bool bEmpty = GetActiveWeapon() && !WeaponHasAmmo( GetActiveWeapon() );

    if ( !bEmpty && m_NextWeaponCheck.HasStarted() && !m_NextWeaponCheck.IsElapsed() )
        return;

    // Better bots notice sooner that another gun would be better.
    m_NextWeaponCheck.Start( ZMBots::DifficultyLerp( 3.0f, 1.0f ) );

    // Hands are out for a reason.
    if ( GetCarriedObject() || WantsHands() )
        return;

    // Thrown weapons and melee are handled elsewhere.
    ZMBotWeaponTypeRange_t curType = GetCurrentWeaponType();
    if ( curType != BOTWEPRANGE_CLOSERANGE && curType != BOTWEPRANGE_LONGRANGE && !bEmpty )
        return;

    CZMBaseWeapon* pBest = FindBestWeaponFor( pEnemy );
    if ( pBest && pBest != GetActiveWeapon() )
        Weapon_Switch( pBest );
}

bool CZMPlayerBot::CanReload() const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();
    if ( !pWep ) return false;

    if ( pWep->Clip1() < pWep->GetMaxClip1() )
        return true;

    return false;
}

bool CZMPlayerBot::CanAttack() const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();
    if ( !pWep ) return false;

    if ( pWep->UsesPrimaryAmmo() && pWep->Clip1() <= 0 )
        return false;

    return pWep->m_flNextPrimaryAttack <= gpGlobals->curtime;
}

float CZMPlayerBot::GetOptimalAttackDistance() const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();
    if ( !pWep ) return FLT_MAX;

    // HACK: Melee
    if ( !pWep->UsesPrimaryAmmo() )
        return 32.0f;

    const ZMBotWeaponProfile_t* pProfile = ZMBotWeapons::Find( pWep->GetClassname() );

    // Aggressive bots like to fight from a bit closer.
    float flDist = pProfile ? pProfile->flOptimalDist : 400.0f;
    return flDist * Lerp( m_flAggression, 1.15f, 0.85f );
}

float CZMPlayerBot::GetMaxAttackDistance() const
{
    CZMBaseWeapon* pWep = GetActiveWeapon();
    if ( !pWep ) return FLT_MAX;

    // HACK: Melee
    if ( !pWep->UsesPrimaryAmmo() )
        return 50.0f;

    const ZMBotWeaponProfile_t* pProfile = ZMBotWeapons::Find( pWep->GetClassname() );

    return pProfile ? pProfile->flMaxDist : 768.0f;
}

CZMBaseWeapon* CZMPlayerBot::FindWeaponOfType( ZMBotWeaponTypeRange_t wepType ) const
{
    for ( int i = 0; i < MAX_WEAPONS; i++ )
    {
        CZMBaseWeapon* pWep = ToZMBaseWeapon( m_hMyWeapons.Get( i ) );
        if ( pWep && GetWeaponType( pWep ) == wepType )
        {
            return pWep;
        }
    }

    return nullptr;
}

CON_COMMAND( bot, "" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
    {
        return;
    }

    CZMPlayerBot::CreateZMBot();
}

CON_COMMAND( zm_bot, "" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
    {
        return;
    }

    const char* name = args.Arg( 1 );

    CZMPlayerBot::CreateZMBot( name );
}

//
// Combat helpers
//
float CZMPlayerBot::GetThreatScore( CBaseEntity* pEnemy ) const
{
    if ( !pEnemy )
        return -FLT_MAX;

    float dist = pEnemy->GetAbsOrigin().DistTo( GetAbsOrigin() );

    float score = MAX( 0.0f, 2000.0f - dist );

    CZMBaseZombie* pZombie = ToZMBaseZombie( pEnemy );
    if ( pZombie )
    {
        switch ( pZombie->GetZombieClass() )
        {
        case ZMCLASS_HULK:
            score *= 1.4f;
            break;
        case ZMCLASS_IMMOLATOR:
            // Don't let them get close.
            score *= ( dist < 400.0f ) ? 1.5f : 1.1f;
            break;
        case ZMCLASS_BANSHEE:
            score *= 1.2f;
            break;
        default:
            break;
        }
    }

    // About to hit us.
    if ( dist < 120.0f )
        score += 800.0f;

    // Time to contact: something running at us is worse than something standing around.
    Vector vecToMe = GetAbsOrigin() - pEnemy->GetAbsOrigin();
    vecToMe.z = 0.0f;
    if ( vecToMe.NormalizeInPlace() > 1.0f )
    {
        float flClosing = pEnemy->GetAbsVelocity().Dot( vecToMe );
        if ( flClosing > 10.0f )
        {
            float flTTC = dist / flClosing;
            score += RemapValClamped( flTTC, 0.0f, 3.0f, 600.0f, 0.0f );
        }
    }

    // It hit us just now. Deal with it.
    if ( pEnemy == m_hLastAttacker.Get() && ( gpGlobals->curtime - m_flLastAttackedTime ) < 2.0f )
        score += 1000.0f;

    // Finish off the weak ones.
    if ( pEnemy->GetMaxHealth() > 0 && pEnemy->GetHealth() < ( pEnemy->GetMaxHealth() * 0.3f ) )
        score += 100.0f;

    // Spread the fire: don't all shoot the same one, unless it's already in our face.
    if ( dist >= 120.0f )
        score -= MIN( g_ZMBotSquad.GetNumTargeting( pEnemy, this ), 3 ) * 150.0f * ZMBots::DifficultyLerp( 0.3f, 1.0f );

    // Help a squadmate who's being mauled. (Better bots pay more attention to their friends.)
    score += g_ZMBotSquad.GetHelpBonus( pEnemy, this ) * ZMBots::DifficultyLerp( 0.5f, 1.0f );

    return score;
}

CBaseEntity* CZMPlayerBot::SelectBestEnemy() const
{
    CBaseEntity* pBest = nullptr;
    float flBestScore = -FLT_MAX;

    GetSenses()->IterateKnown( [&]( const NPCR::KnownEntity* pKnown )
        {
            CBaseEntity* pEnt = pKnown->GetEntity();
            if ( !pEnt || !pEnt->IsAlive() || !pKnown->CanSee() )
                return false;

            float score = GetThreatScore( pEnt );

            // Stick to our current target a little.
            if ( pEnt == m_hLastAimTarget.Get() )
                score += 150.0f;

            if ( score > flBestScore )
            {
                flBestScore = score;
                pBest = pEnt;
            }

            return false;
        } );

    // Something is hitting us from outside our field of view.
    CBaseEntity* pAttacker = GetRecentAttacker();
    if ( pAttacker )
    {
        float score = GetThreatScore( pAttacker );
        if ( score > flBestScore )
        {
            flBestScore = score;
            pBest = pAttacker;
        }
    }

    // Fall back to the closest one we know of.
    if ( !pBest )
        pBest = GetSenses()->GetClosestEntity();

    return pBest;
}

int CZMPlayerBot::GetNumVisibleEnemiesInRange( float flRange ) const
{
    int num = 0;
    const float flRangeSqr = flRange * flRange;
    const Vector vecMyPos = GetAbsOrigin();

    GetSenses()->IterateKnown( [&]( const NPCR::KnownEntity* pKnown )
        {
            CBaseEntity* pEnt = pKnown->GetEntity();
            if ( pEnt && pEnt->IsAlive() && pKnown->CanSee() && pEnt->GetAbsOrigin().DistToSqr( vecMyPos ) < flRangeSqr )
                ++num;

            return false;
        } );

    return num;
}

CBaseEntity* CZMPlayerBot::GetRecentAttacker() const
{
    CBaseEntity* pAttacker = m_hLastAttacker.Get();
    if ( !pAttacker || !pAttacker->IsAlive() || ( gpGlobals->curtime - m_flLastAttackedTime ) > 2.0f )
        return nullptr;

    return pAttacker;
}

CBaseEntity* CZMPlayerBot::FindBetterEnemy( CBaseEntity* pCurrent )
{
    if ( m_NextTargetCheck.HasStarted() && !m_NextTargetCheck.IsElapsed() )
        return nullptr;

    // Better bots re-evaluate more often.
    m_NextTargetCheck.Start( ZMBots::DifficultyLerp( 0.6f, 0.2f ) );

    CBaseEntity* pBest = SelectBestEnemy();
    if ( !pBest || pBest == pCurrent || !pBest->IsAlive() )
        return nullptr;

    // Only things we can actually shoot at. (SelectBestEnemy can fall back to a remembered enemy.)
    if ( pBest != GetRecentAttacker() && !GetSenses()->CanSee( pBest ) )
        return nullptr;

    if ( !pCurrent || !pCurrent->IsAlive() )
        return pBest;

    // Don't flip-flop between similar targets.
    if ( GetThreatScore( pBest ) > GetThreatScore( pCurrent ) * 1.3f )
        return pBest;

    return nullptr;
}

Vector CZMPlayerBot::GetAimPosition( CBaseEntity* pEnemy )
{
    if ( !pEnemy )
        return vec3_origin;

    m_flLastAimTime = gpGlobals->curtime;

    if ( pEnemy != m_hLastAimTarget.Get() )
    {
        m_hLastAimTarget.Set( pEnemy );
        m_flAimTargetAcquiredTime = gpGlobals->curtime;
        m_AimErrorTimer.Invalidate();
    }

    Vector vecCenter = pEnemy->WorldSpaceCenter();
    Vector vecHead = pEnemy->EyePosition();

    // Better bots go for the head.
    float headFrac = ZMBots::DifficultyLerp( 0.1f, 0.85f );
    Vector vecAim = vecCenter + ( vecHead - vecCenter ) * headFrac;

    // Lead moving targets a bit.
    vecAim += pEnemy->GetAbsVelocity() * ZMBots::DifficultyLerp( 0.0f, 0.1f );

    // Inaccuracy that shrinks as we track the target.
    if ( !m_AimErrorTimer.HasStarted() || m_AimErrorTimer.IsElapsed() )
    {
        m_AimErrorTimer.Start( 0.4f );

        float flMaxError = ZMBots::DifficultyLerp( 22.0f, 3.0f );
        m_vecAimError = RandomVector( -flMaxError, flMaxError );
        m_vecAimError.z *= 0.5f;
    }

    float flTrackTime = ZMBots::DifficultyLerp( 1.5f, 0.4f );
    float flErrorScale = RemapValClamped( gpGlobals->curtime - m_flAimTargetAcquiredTime, 0.0f, flTrackTime, 1.0f, 0.3f );

    return vecAim + m_vecAimError * flErrorScale;
}

float CZMPlayerBot::GetAimTolerance( bool bMelee ) const
{
    if ( bMelee )
        return 60.0f;

    return ZMBots::DifficultyLerp( 10.0f, 4.0f );
}

bool CZMPlayerBot::IsLineOfFireClear( const Vector& vecTarget ) const
{
    // EyePosition isn't const.
    CZMPlayerBot* pThis = const_cast<CZMPlayerBot*>( this );

    trace_t tr;
    UTIL_TraceLine( pThis->EyePosition(), vecTarget, MASK_SHOT, pThis, COLLISION_GROUP_NONE, &tr );

    CBaseEntity* pHit = tr.m_pEnt;
    if ( pHit && pHit->IsPlayer() && pHit != this && pHit->GetTeamNumber() == GetTeamNumber() )
        return false;

    return true;
}

bool CZMPlayerBot::TryFireAt( CBaseEntity* pEnemy, const Vector& vecAim, bool bMelee )
{
    // Reaction time.
    float flReaction = ZMBots::DifficultyLerp( 0.6f, 0.12f );
    if ( pEnemy == m_hLastAimTarget.Get() && ( gpGlobals->curtime - m_flAimTargetAcquiredTime ) < flReaction )
        return false;

    if ( !GetMotor()->IsFacing( vecAim, GetAimTolerance( bMelee ) ) )
        return false;

    if ( !bMelee && !GetSenses()->CanSee( vecAim ) )
        return false;

    if ( !IsLineOfFireClear( vecAim ) )
        return false;

    PressFire1( 0.1f );
    ++g_ZMBotManager.Stats().nShots;
    return true;
}

bool CZMPlayerBot::IsLowOnAmmo() const
{
    for ( int i = 0; i < MAX_WEAPONS; i++ )
    {
        CZMBaseWeapon* pWep = ToZMBaseWeapon( m_hMyWeapons.Get( i ) );
        if ( !pWep || !pWep->UsesPrimaryAmmo() )
            continue;

        ZMBotWeaponTypeRange_t type = GetWeaponType( pWep );
        if ( type != BOTWEPRANGE_CLOSERANGE && type != BOTWEPRANGE_LONGRANGE )
            continue;

        int total = MAX( 0, pWep->Clip1() ) + GetAmmoCount( pWep->GetPrimaryAmmoType() );
        int clip = MAX( 1, pWep->GetMaxClip1() );

        if ( total > clip * 2 )
            return false;
    }

    return true;
}

//
// Grenades
//
CZMBaseThrowableWeapon* CZMPlayerBot::FindThrowable() const
{
    for ( int i = 0; i < MAX_WEAPONS; i++ )
    {
        auto* pThrowable = dynamic_cast<CZMBaseThrowableWeapon*>( m_hMyWeapons.Get( i ).Get() );
        if ( pThrowable && GetWeaponType( pThrowable ) == BOTWEPRANGE_THROWABLE && WeaponHasAmmo( pThrowable ) )
            return pThrowable;
    }

    return nullptr;
}

bool CZMPlayerBot::SolveThrowAngle( CZMBaseThrowableWeapon* pWep, const Vector& vecTarget, QAngle& angOut ) const
{
    if ( !pWep )
        return false;

    // EyePosition isn't const.
    const Vector vecEye = const_cast<CZMPlayerBot*>( this )->EyePosition();
    const Vector vecDelta = vecTarget - vecEye;
    const float flHDist = vecDelta.Length2D();

    const float flSpeed = pWep->GetThrowVelocity();
    const float flGravity = GetCurrentGravity();

    if ( flHDist < 1.0f || flSpeed < 50.0f )
        return false;

    // Throws go along the view direction with 0.1 added to the up component. (See CZMBaseThrowableWeapon::GetThrowDirection)
    // Walk up from a flat throw, the first pitch that lands at or above the target is the flattest arc that gets there.
    for ( float flDeg = -20.0f; flDeg <= 60.0f; flDeg += 0.5f )
    {
        float flRad = DEG2RAD( flDeg );

        float vx = flSpeed * cosf( flRad );
        float vz = flSpeed * ( sinf( flRad ) + 0.1f );
        if ( vx < 1.0f )
            continue;

        float t = flHDist / vx;
        float z = vz * t - 0.5f * flGravity * t * t;

        if ( z >= vecDelta.z )
        {
            angOut = QAngle( -flDeg, RAD2DEG( atan2f( vecDelta.y, vecDelta.x ) ), 0.0f );
            return true;
        }
    }

    return false;
}

bool CZMPlayerBot::FindGrenadeTarget( Vector& vecOut )
{
    // Not on easy, and not every tick.
    if ( ZMBots::GetDifficulty() < 1 )
        return false;

    if ( m_NextGrenadeCheck.HasStarted() && !m_NextGrenadeCheck.IsElapsed() )
        return false;

    m_NextGrenadeCheck.Start( 1.0f );

    if ( m_GrenadeCooldown.HasStarted() && !m_GrenadeCooldown.IsElapsed() )
        return false;

    CZMBaseThrowableWeapon* pThrowable = FindThrowable();
    if ( !pThrowable )
        return false;

    // Don't start cooking with zombies in our face, and no arming in water.
    if ( GetNumVisibleEnemiesInRange( 200.0f ) > 0 || GetWaterLevel() >= 2 )
        return false;

    const float flRadius = MAX( 160.0f, pThrowable->GetBaseThrowableConfig()->flProjectileRadius + 60.0f );
    const Vector vecMyPos = GetAbsOrigin();

    CUtlVector<CBaseEntity*> zombies;
    GetSenses()->IterateKnown( [&]( const NPCR::KnownEntity* pKnown )
        {
            CBaseEntity* pEnt = pKnown->GetEntity();
            if ( pEnt && pEnt->IsBaseZombie() && pEnt->IsAlive() && pKnown->CanSee() )
                zombies.AddToTail( pEnt );

            return false;
        } );

    if ( zombies.Count() < 3 )
        return false;

    CBaseEntity* pBest = nullptr;
    int nBestWeight = 0;

    FOR_EACH_VEC( zombies, i )
    {
        const Vector& vecPos = zombies[i]->GetAbsOrigin();
        float flDist = vecPos.DistTo( vecMyPos );

        // Far enough that we're safe, close enough to hit.
        if ( flDist < MAX( 300.0f, flRadius + 100.0f ) || flDist > 700.0f )
            continue;

        int nWeight = 0;
        FOR_EACH_VEC( zombies, k )
        {
            if ( zombies[k]->GetAbsOrigin().DistToSqr( vecPos ) > ( 150.0f * 150.0f ) )
                continue;

            CZMBaseZombie* pZombie = ToZMBaseZombie( zombies[k] );
            nWeight += ( pZombie && pZombie->GetZombieClass() == ZMCLASS_HULK ) ? 2 : 1;
        }

        if ( nWeight > nBestWeight )
        {
            nBestWeight = nWeight;
            pBest = zombies[i];
        }
    }

    if ( !pBest || nBestWeight < 3 )
        return false;

    const Vector vecTarget = pBest->GetAbsOrigin();

    // Our friends are not part of the plan.
    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        CZMPlayer* pPlayer = ToZMPlayer( UTIL_PlayerByIndex( i ) );
        if ( !pPlayer || pPlayer == this || !pPlayer->IsHuman() || !pPlayer->IsAlive() )
            continue;

        // Account for our throwing error too.
        if ( pPlayer->GetAbsOrigin().DistTo( vecTarget ) < flRadius + ZMBots::DifficultyLerp( 80.0f, 10.0f ) * 1.5f )
            return false;
    }

    // Must be able to see where it's going.
    trace_t tr;
    UTIL_TraceLine( EyePosition(), vecTarget + Vector( 0, 0, 24 ), MASK_SOLID_BRUSHONLY, this, COLLISION_GROUP_NONE, &tr );
    if ( tr.fraction < 0.97f )
        return false;

    QAngle angAim;
    if ( !SolveThrowAngle( pThrowable, vecTarget, angAim ) )
        return false;

    // Worse bots don't throw as well.
    float flError = ZMBots::DifficultyLerp( 80.0f, 10.0f );
    vecOut = vecTarget + Vector( random->RandomFloat( -flError, flError ), random->RandomFloat( -flError, flError ), 0.0f );

    // Aggressive bots reach for their grenades more often. (8 - 16 s)
    m_GrenadeCooldown.Start( Lerp( m_flAggression, 16.0f, 8.0f ) );
    return true;
}

//
// Looking
//
void CZMPlayerBot::SetLookTarget( const Vector& vecPos, float duration )
{
    m_vecLookTarget = vecPos;
    m_LookTargetTimer.Start( duration );
}

//
// Carrying
//
CBaseEntity* CZMPlayerBot::GetCarriedObject() const
{
    auto* pHands = dynamic_cast<CZMWeaponHands*>( GetActiveWeapon() );
    if ( !pHands )
        return nullptr;

    return pHands->GetHeldObject();
}

bool CZMPlayerBot::TryPickupObject( CBaseEntity* pEnt )
{
    if ( !pEnt )
        return false;

    // Keep our hands out for a bit, don't switch back to a gun.
    m_WantHandsTimer.Start( 2.0f );

    auto* pHands = dynamic_cast<CZMWeaponHands*>( GetActiveWeapon() );
    if ( !pHands )
    {
        auto* pWep = Weapon_OwnsThisType( "weapon_zm_fistscarry" );
        if ( !pWep )
        {
            if ( ZMBots::IsDebugging() )
                Msg( "[ZMBot] %s: no hands weapon to carry with! (active: %s)\n", GetPlayerName(), GetActiveWeapon() ? GetActiveWeapon()->GetClassname() : "none" );
            return false;
        }

        bool bSwitched = Weapon_Switch( pWep );
        if ( ZMBots::IsDebugging() )
            Msg( "[ZMBot] %s: switching to hands from %s: %s\n", GetPlayerName(), GetActiveWeapon() ? GetActiveWeapon()->GetClassname() : "none", bSwitched ? "ok" : "FAILED" );
        return false; // Try again next time once deployed.
    }

    if ( pHands->GetHeldObject() == pEnt )
        return true;

    if ( !pHands->CanPickupObject( pEnt ) )
    {
        if ( ZMBots::IsDebugging() )
        {
            IPhysicsObject* pObj = pEnt->VPhysicsGetObject();
            Msg( "[ZMBot] %s: can't pick up %s '%s' (movetype %i, nophyscannon %i, mass %.0f, flags %x, held %s)\n",
                GetPlayerName(), pEnt->GetClassname(), STRING( pEnt->GetEntityName() ), pEnt->GetMoveType(),
                pEnt->IsEFlagSet( EFL_NO_PHYSCANNON_INTERACTION ) ? 1 : 0, pObj ? pObj->GetMass() : -1.0f,
                pObj ? pObj->GetGameFlags() : 0, pHands->GetHeldObject() ? pHands->GetHeldObject()->GetClassname() : "nothing" );
        }
        return false;
    }

    bool bRes = pHands->TryPickupObject( pEnt );
    if ( !bRes && ZMBots::IsDebugging() )
        Msg( "[ZMBot] %s: TryPickupObject failed for %s (next secondary in %.1f)\n", GetPlayerName(), pEnt->GetClassname(), pHands->m_flNextSecondaryAttack - gpGlobals->curtime );

    return bRes;
}

void CZMPlayerBot::DropCarriedObject()
{
    auto* pHands = dynamic_cast<CZMWeaponHands*>( GetActiveWeapon() );
    if ( !pHands )
        return;

    CBaseEntity* pHeld = pHands->GetHeldObject();
    if ( pHeld )
        pHands->ForceDrop( pHeld );
}

void CZMPlayerBot::PostUpdate()
{
    NPCR::CPlayerCmdHandler::PostUpdate();

    if ( ZMBots::IsDebugging( 2 ) && IsAlive() )
    {
        NDebugOverlay::Text( EyePosition() + Vector( 0, 0, 16 ),
            UTIL_VarArgs( "%s%s", g_ZMBotSquad.IsLeader( this ) ? "[L] " : "", m_szDebugStatus ),
            false, GetUpdateInterval() + 0.05f );
    }
}

bool CZMPlayerBot::HasWeaponUsingAmmo( int iAmmoIndex ) const
{
    for ( int i = 0; i < MAX_WEAPONS; i++ )
    {
        CBaseCombatWeapon* pWep = m_hMyWeapons.Get( i );
        if ( pWep && pWep->UsesPrimaryAmmo() && pWep->GetPrimaryAmmoType() == iAmmoIndex )
            return true;
    }

    return false;
}

void CZMPlayerBot::Event_Killed( const CTakeDamageInfo& info )
{
    if ( ZMBots::IsDebugging() )
    {
        CBaseEntity* pAttacker = info.GetAttacker();
        CBaseEntity* pInflictor = info.GetInflictor();
        const Vector& pos = GetAbsOrigin();
        Msg( "[ZMBot] %s died at (%.0f %.0f %.0f): attacker %s '%s', inflictor %s, dmgtype %x, dmg %.0f, water %i\n",
            GetPlayerName(), pos.x, pos.y, pos.z,
            pAttacker ? pAttacker->GetClassname() : "none", pAttacker ? STRING( pAttacker->GetEntityName() ) : "",
            pInflictor ? pInflictor->GetClassname() : "none", info.GetDamageType(), info.GetDamage(), GetWaterLevel() );
    }

    ++g_ZMBotManager.Stats().nDeaths;

    // Everybody remembers where we died.
    g_ZMBotDangerMap.AddDanger( GetAbsOrigin(), 10.0f );

    BaseClass::Event_Killed( info );
}

int CZMPlayerBot::OnTakeDamage_Alive( const CTakeDamageInfo& info )
{
    int hpBefore = GetHealth();

    int res = BaseClass::OnTakeDamage_Alive( info );

    if ( res > 0 )
    {
        ZMBotStats_t& stats = g_ZMBotManager.Stats();
        ++stats.nHurtEvents;
        stats.flDamageTaken += MAX( 0, hpBefore - GetHealth() );

        // Getting hurt here: the place is dangerous.
        g_ZMBotDangerMap.AddDanger( GetAbsOrigin(), MIN( MAX( 0, hpBefore - GetHealth() ) * 0.1f, 3.0f ) );

        // Turn around to whoever is hitting us. Zombies in our back aren't seen or heard otherwise.
        CBaseEntity* pAttacker = info.GetAttacker();
        if ( pAttacker && pAttacker->IsBaseZombie() && pAttacker->IsAlive() )
        {
            m_hLastAttacker.Set( pAttacker );
            m_flLastAttackedTime = gpGlobals->curtime;

            // Easy bots sometimes don't notice where the hit came from.
            if ( random->RandomFloat( 0.0f, 1.0f ) < ZMBots::DifficultyLerp( 0.6f, 1.0f ) )
                SetLookTarget( pAttacker->WorldSpaceCenter(), 1.0f );
            m_NextTargetCheck.Invalidate();
        }

        NPCR::CEventDispatcher::OnDamaged( info );
    }

    return res;
}
