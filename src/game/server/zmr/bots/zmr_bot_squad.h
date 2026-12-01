#pragma once

class CBaseEntity;
class CBasePlayer;
class CZMPlayerBot;

//
// The survivor team as seen by the bots.
// Picks a leader that drives the mission. A real player survivor always
// takes priority, otherwise the best bot leads.
//
class CZMBotSquad
{
public:
    CZMBotSquad();

    void Reset();
    void Update();

    CBasePlayer* GetLeader() const { return m_hLeader.Get(); }
    bool IsLeaderHuman() const; // Is the leader a real player?
    bool IsLeader( const CBasePlayer* pPlayer ) const { return pPlayer && m_hLeader.Get() == pPlayer; }

    // Average position of living survivors.
    const Vector& GetCentroid() const { return m_vecCentroid; }

    int GetNumAlive() const { return m_nAlive; }

    // Distance of the furthest living survivor bot from the leader.
    float GetMaxDistFromLeader() const { return m_flMaxDistFromLeader; }

    //
    // Teamwork
    //

    // How many other bots are shooting at this enemy right now?
    int GetNumTargeting( const CBaseEntity* pEnemy, const CBasePlayer* pExcept ) const;

    // Our place among the bots that follow the leader. (0..count-1) False for the leader or if there's no leader.
    bool GetFollowerSlot( const CBasePlayer* pBot, int& index, int& count ) const;

    // Yaw (degrees) of the sector this bot should watch while the squad is on the move.
    // Followers split the circle around the leader, with the first one covering the rear.
    bool GetSectorYaw( const CBasePlayer* pBot, float& yawOut ) const;

    // Extra threat for enemies that are attacking a squadmate in trouble, if we're close enough to help.
    float GetHelpBonus( const CBaseEntity* pEnemy, const CBasePlayer* pBot ) const;

private:
    struct Troubled_t
    {
        CHandle<CBasePlayer> hPlayer;
        Vector vecPos;
    };

    void UpdateTroubled();

    float ScoreLeader( CBasePlayer* pPlayer ) const;

    CHandle<CBasePlayer> m_hLeader;
    Vector m_vecCentroid;
    int m_nAlive;
    float m_flMaxDistFromLeader;
    float m_flNextUpdate;

    CUtlVector<Troubled_t> m_vTroubled;
};

extern CZMBotSquad g_ZMBotSquad;
