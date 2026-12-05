#pragma once

#include "npcs/zmr_playerbot.h"

#include "zmr_bot_main.h"

#include "npcr_motor.h"
#include "npcr_schedule.h"

//
// Throws a molotov / pipebomb at a group of zombies.
// Holds the attack button until the throw is ready, aims the arc and releases.
//
class CSurvivorThrowSchedule : public CBasePlayerBotSchedule
{
public:
    CSurvivorThrowSchedule();
    ~CSurvivorThrowSchedule();

    void SetTarget( const Vector& vecPos ) { m_vecTarget = vecPos; }

    virtual const char* GetName() const override { return "SurvivorThrow"; }

    virtual void OnStart() override;
    virtual void OnEnd() override;
    virtual void OnContinue() override;
    virtual void OnUpdate() override;

    virtual NPCR::QueryResult_t IsBusy() const override { return NPCR::RES_YES; }
    virtual NPCR::QueryResult_t ShouldChase( CBaseEntity* pEnemy ) const override { return IsDone() ? NPCR::RES_NONE : NPCR::RES_NO; }

private:
    Vector m_vecTarget;
    QAngle m_angAim;
    bool m_bHasAim;
    bool m_bPressed;

    CountdownTimer m_Timeout;
    CountdownTimer m_NextSwitch;
};
