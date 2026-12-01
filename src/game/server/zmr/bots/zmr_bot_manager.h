#pragma once

#include "igamesystem.h"

class CZMPlayer;
class CZMPlayerBot;

// Per-round numbers used to compare bot AI changes. (zm_bot_stats 1)
struct ZMBotStats_t
{
    int nDeaths = 0;
    int nShots = 0; // Trigger pulls.
    int nHurtEvents = 0;
    float flDamageTaken = 0.0f;
};

//
// Keeps the bot population at the wanted quota and
// provides helpers for the game rules.
//
class CZMBotManager : public CAutoGameSystemPerFrame
{
public:
    CZMBotManager();

    virtual void LevelInitPostEntity() override;
    virtual void LevelShutdownPreEntity() override;
    virtual void FrameUpdatePostEntityThink() override;

    // Can this player be chosen as the Zombie Master?
    static bool CanBeChosenAsZM( CZMPlayer* pPlayer );

    static int GetNumRealPlayers();
    static int GetNumBots();

    CZMPlayerBot* AddBot( const char* name = nullptr, int team = -1 );
    bool KickBot( CZMPlayerBot* pBot );
    int KickAllBots();

    const char* GetNextBotName();

    ZMBotStats_t& Stats() { return m_Stats; }

private:
    void ResetStats();
    void PrintStats() const;

    ZMBotStats_t m_Stats;
    float m_flStatsStart;
    bool m_bWasRoundEnd;

    void UpdateQuota();
    CZMPlayerBot* FindBotToKick() const;

    float m_flNextQuotaCheck;
    int m_iNameIndex;
};

extern CZMBotManager g_ZMBotManager;
