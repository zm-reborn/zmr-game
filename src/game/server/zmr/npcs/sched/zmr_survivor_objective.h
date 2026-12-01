#pragma once

#include "npcs/zmr_playerbot.h"

#include "bots/zmr_bot_pathcost.h"
#include "zmr_bot_main.h"

#include "npcr_path_cost.h"
#include "npcr_path_follow.h"
#include "npcr_schedule.h"

struct ZMBotGoal_t;

enum ZMBotObjectiveTask_t
{
    OBJTASK_NONE = 0,
    OBJTASK_GOAL, // Do a map objective.
    OBJTASK_LOOT, // Pick up a weapon/ammo.
    OBJTASK_EXPLORE, // Nothing to do, look around the map.
    OBJTASK_WAITSQUAD, // Let the others catch up.
};

//
// Autonomous survivor behavior:
// The squad leader does map objectives / explores,
// everybody picks up useful loot.
//
class CSurvivorObjectiveSchedule : public CBasePlayerBotSchedule
{
public:
    CSurvivorObjectiveSchedule();
    ~CSurvivorObjectiveSchedule();

    virtual const char* GetName() const override { return "SurvivorObjective"; }

    virtual void OnStart() override;
    virtual void OnContinue() override;
    virtual void OnUpdate() override;
    virtual void OnSpawn() override;

    virtual void OnStuck() override;
    virtual void OnMoveFailed( NPCR::CBaseNavPath* pPath ) override;

    virtual NPCR::QueryResult_t IsBusy() const override;
    virtual NPCR::QueryResult_t ShouldChase( CBaseEntity* pEnemy ) const override;

private:
    void Think();
    void ExecuteTask();

    void SetTask( ZMBotObjectiveTask_t task, const char* reason );
    void EndTask( const char* reason );
    const char* GetTaskName() const;

    ZMBotGoal_t* GetGoal() const;

    // Returns false if we can't get there.
    bool MoveTo( const Vector& vecPos, float flTolerance );
    bool ComputePathTo( const Vector& vecPos );
    bool IsInDanger() const;
    bool IsOtherComponentBusy();

    void ExecuteGoal();
    void ExecuteGoalTouch( ZMBotGoal_t* pGoal );
    void ExecuteGoalUse( ZMBotGoal_t* pGoal );
    void ExecuteGoalBreak( ZMBotGoal_t* pGoal );
    void ExecuteGoalCarry( ZMBotGoal_t* pGoal );
    void ExecuteGoalMove( ZMBotGoal_t* pGoal );
    void FailGoal( const char* reason, float flCooldown );
    void OnLootFailed( CBaseEntity* pLoot, float flIgnoreTime );

    // Crates, barrels etc. blocking the way.
    bool StartClearObstacle();
    bool UpdateClearObstacle();
    void StopClearObstacle();

    NPCR::CFollowNavPath m_Path;
    CZMBotSurvivorPathCost m_PathCost;
    Vector m_vecPathGoal;
    int m_nPathFailures;

    ZMBotObjectiveTask_t m_Task;
    ZMBotGoal_t* m_pGoal;
    EHANDLE m_hLoot;
    CNavArea* m_pExploreArea;

    CountdownTimer m_ThinkTimer;
    CountdownTimer m_TaskTimeout;
    CountdownTimer m_RepathTimer;
    CountdownTimer m_ActionTimer;
    CountdownTimer m_WaitTimer;
    CountdownTimer m_NextLootCheck;
    CountdownTimer m_NextSquadWait;
    CountdownTimer m_ProgressTimer;
    float m_flBestDist;
    Vector m_vecProgressPos;
    int m_nLootFailures;
    CountdownTimer m_LootCooldown;

    EHANDLE m_hObstacle;
    CountdownTimer m_ClearTimer;
    CountdownTimer m_ClearActionTimer;
    bool m_bObstacleBreak;
    int m_nObstacleClears;
    int m_nJumpAttempts;
    int m_nClearAttempts;
    Vector m_vecClearDir;

    int m_nActionAttempts;
    int m_nStuck;
    bool m_bWaiting; // Waiting at a defend / move position.
    bool m_bMovedThisUpdate;
};
