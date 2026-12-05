#pragma once

#include "npcs/zmr_playerbot.h"

#include "bots/zmr_bot_pathcost.h"
#include "zmr_bot_main.h"
#include "zmr_survivor_attack.h"
#include "zmr_survivor_attack_closerange.h"
#include "zmr_survivor_throw.h"

#include "npcr_motor.h"
#include "npcr_path_cost.h"
#include "npcr_path_follow.h"

//
// Long range version of an attack.
// Requires the bot to be more precise.
//
class CSurvivorAttackLongRangeSchedule : public CBasePlayerBotSchedule, public CSurvivorAttackInt
{
public:
    CSurvivorAttackLongRangeSchedule();
    ~CSurvivorAttackLongRangeSchedule();

    virtual const char* GetName() const override { return "SurvivorAttackLongRange"; }

    virtual void OnStart() override;

    virtual void OnContinue() override;

    virtual void OnUpdate() override;

    virtual NPCR::QueryResult_t IsBusy() const override;

    virtual NPCR::QueryResult_t ShouldChase( CBaseEntity* pEnemy ) const override;

private:
    NPCR::CFollowNavPath m_Path;
    CZMBotSurvivorPathCost m_PathCost;

    CSurvivorAttackCloseRangeSchedule* m_pAttackCloseRangeSched;
    CSurvivorThrowSchedule* m_pThrowSched;
};
