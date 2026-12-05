#pragma once

#include "npcr/npcr_senses.h"

#include "npcr/npcr_player.h"
#include "zmr_player.h"

enum ZMBotWeaponTypeRange_t
{
    BOTWEPRANGE_INVALID = 0,

    BOTWEPRANGE_CLOSERANGE,
    BOTWEPRANGE_LONGRANGE,
    BOTWEPRANGE_THROWABLE,
    BOTWEPRANGE_MELEE,

    BOTWEPRANGE_MAX
};

class CZMBaseThrowableWeapon;

class CZMPlayerBot : public NPCR::CPlayer<CZMPlayer>
{
public:
    DECLARE_CLASS( CZMPlayerBot, CZMPlayer );

    CZMPlayerBot();
    ~CZMPlayerBot();

    //
    virtual NPCR::CScheduleInterface* CreateScheduleInterface() override;
    virtual NPCR::CBaseSenses* CreateSenses() override;

    // HACK
    virtual void SetEyeAngles( const QAngle& ang ) override
    {
        SetAngles( ang );
        pl.v_angle = ang;
    }

    virtual bool ShouldUpdate() const override;
    //

    virtual void Spawn() override;
    virtual void Event_Killed( const CTakeDamageInfo& info ) override;
    virtual int OnTakeDamage_Alive( const CTakeDamageInfo& info ) override;

    //
    static CZMPlayer* CreateZMBot( const char* playername = "" );
    // Called from NPCR::CPlayer to create the player entity
    static CBasePlayer* BotPutInServer( edict_t* pEdict, const char* playername );
    //

    virtual bool OverrideUserCmd( CUserCmd& cmd ) override;

    //
    CZMBaseWeapon* GetActiveWeapon() const { return ToZMBaseWeapon( m_hActiveWeapon.Get() ); }

    static ZMBotWeaponTypeRange_t GetWeaponType( CZMBaseWeapon* pWeapon );
    static ZMBotWeaponTypeRange_t GetWeaponType( const char* classname );
    bool HasWeaponOfType( ZMBotWeaponTypeRange_t wepType ) const;
    bool HasEquippedWeaponOfType( ZMBotWeaponTypeRange_t wepType ) const;
    bool EquipWeaponOfType( ZMBotWeaponTypeRange_t wepType );
    ZMBotWeaponTypeRange_t GetCurrentWeaponType() const;
    bool WeaponHasAmmo( CZMBaseWeapon* pWeapon ) const;
    bool ShouldReload() const;
    bool HasAnyEffectiveRangeWeapons() const;

    // Picks the best gun for the situation (distance, crowd size). Higher = better, -FLT_MAX = unusable.
    float ScoreWeaponFor( CZMBaseWeapon* pWep, float flEnemyDist, int nCrowd ) const;
    CZMBaseWeapon* FindBestWeaponFor( CBaseEntity* pEnemy ) const;
    // Returns true if we have a usable gun equipped afterwards.
    bool EquipBestWeaponFor( CBaseEntity* pEnemy );
    // Switches guns mid-fight if another one is clearly better. Rate limited.
    void ReconsiderWeapon( CBaseEntity* pEnemy );
    bool CanReload() const;
    bool CanAttack() const;
    bool MustStopToShoot() const;
    float GetOptimalAttackDistance() const;
    float GetMaxAttackDistance() const;

protected:
    CZMBaseWeapon* FindWeaponOfType( ZMBotWeaponTypeRange_t wepType ) const;

public:
    //

    CBasePlayer* GetFollowTarget() const { return m_hFollowTarget.Get(); }
    void SetFollowTarget( CBasePlayer* pPlayer ) { m_hFollowTarget.Set( pPlayer ); }

    //
    // Combat helpers
    //

    // Picks the most dangerous visible enemy. Can be null.
    CBaseEntity* SelectBestEnemy() const;
    // How threatening this enemy is. Higher = shoot first.
    float GetThreatScore( CBaseEntity* pEnemy ) const;
    // Where we should aim at. Includes inaccuracy based on difficulty.
    Vector GetAimPosition( CBaseEntity* pEnemy );
    // How many degrees off we can be when pulling the trigger.
    float GetAimTolerance( bool bMelee ) const;
    // Make sure we don't shoot our friends.
    bool IsLineOfFireClear( const Vector& vecTarget ) const;
    // Fires if aim is good enough and line of fire is clear.
    bool TryFireAt( CBaseEntity* pEnemy, const Vector& vecAim, bool bMelee );
    int GetNumVisibleEnemiesInRange( float flRange ) const;
    // Returns a visible enemy that is clearly more dangerous than pCurrent, or null to keep the current target.
    // Rate limited by difficulty.
    CBaseEntity* FindBetterEnemy( CBaseEntity* pCurrent );
    // What we're currently aiming at. Null if we haven't aimed at anything lately.
    CBaseEntity* GetAimTarget() const { return ( gpGlobals->curtime - m_flLastAimTime ) < 1.0f ? m_hLastAimTarget.Get() : nullptr; }
    // Somebody who hit us recently. (Might be behind us, outside of our field of view.)
    CBaseEntity* GetRecentAttacker() const;

    //
    // Grenades
    //
    CZMBaseThrowableWeapon* FindThrowable() const;
    // Finds a spot to throw a grenade at: a group of zombies far enough away, no friends nearby. Needs a throwable.
    bool FindGrenadeTarget( Vector& vecOut );
    // Pitch/yaw needed to land the throw at vecTarget. False if out of reach.
    bool SolveThrowAngle( CZMBaseThrowableWeapon* pWep, const Vector& vecTarget, QAngle& angOut ) const;

    bool IsLowOnAmmo() const;
    bool HasWeaponUsingAmmo( int iAmmoIndex ) const;
    // Careful bots consider themselves hurt sooner. (25% - 50% health)
    bool IsLowHealth() const { return GetHealth() < ( GetMaxHealth() * Lerp( m_flCaution, 0.25f, 0.5f ) ); }

    //
    // Personality (0..1, 0.5 = neutral). Rolled when the bot is created, see zm_bot_personality.
    //
    // Aggressive bots fight from closer and throw grenades more often.
    float GetAggression() const { return m_flAggression; }
    // Careful bots back off earlier and keep more distance.
    float GetCaution() const { return m_flCaution; }

    //
    // Looking
    //

    // Overrides idle look around behavior.
    void SetLookTarget( const Vector& vecPos, float duration );
    bool HasLookTarget() const { return m_LookTargetTimer.HasStarted() && !m_LookTargetTimer.IsElapsed(); }
    const Vector& GetLookTarget() const { return m_vecLookTarget; }
    void ClearLookTarget() { m_LookTargetTimer.Invalidate(); }

    //
    // Carrying objects
    //
    CBaseEntity* GetCarriedObject() const;
    bool TryPickupObject( CBaseEntity* pEnt );
    void DropCarriedObject();
    // Set by the objective schedule while working on a goal / loot, so we don't follow the leader around.
    bool HasOwnTask() const { return m_bHasOwnTask; }
    void SetHasOwnTask( bool state ) { m_bHasOwnTask = state; }
    bool WantsHands() const { return m_WantHandsTimer.HasStarted() && !m_WantHandsTimer.IsElapsed(); }

    //
    // Debug
    //
    void SetDebugStatus( const char* status ) { Q_strncpy( m_szDebugStatus, status, sizeof( m_szDebugStatus ) ); }
    const char* GetDebugStatus() const { return m_szDebugStatus; }

    virtual void PostUpdate() override;

private:
    CHandle<CBasePlayer> m_hFollowTarget;

    Vector m_vecLookTarget;
    CountdownTimer m_LookTargetTimer;
    CountdownTimer m_WantHandsTimer;
    bool m_bHasOwnTask;

    float m_flAggression;
    float m_flCaution;
    bool m_bPersonalityRolled;

    EHANDLE m_hLastAttacker;
    float m_flLastAttackedTime;
    CountdownTimer m_NextTargetCheck;
    CountdownTimer m_NextWeaponCheck;
    CountdownTimer m_NextGrenadeCheck;
    CountdownTimer m_GrenadeCooldown;

    EHANDLE m_hLastAimTarget;
    Vector m_vecAimError;
    CountdownTimer m_AimErrorTimer;
    float m_flAimTargetAcquiredTime;
    float m_flLastAimTime;

    char m_szDebugStatus[64];
};
