#pragma once

#include "utlmap.h"

class CNavArea;

//
// What the bots remember about the dangers on the map.
// Every nav area has a danger value that grows when zombies are seen there or a survivor
// gets hurt or killed, and fades away over time. Burning areas are tracked separately.
// Used by path costs (go around dangerous places), retreating and looking around.
//
class CZMBotDangerMap
{
public:
    CZMBotDangerMap();

    void Reset();

    // Call every frame. Does the real work about once a second.
    void Update();

    // Adds danger to the nav area closest to pos.
    void AddDanger( const Vector& pos, float amount );
    void AddDangerToArea( const CNavArea* pArea, float amount );

    // 0 = nothing special, MAX_DANGER = very bad.
    float GetDanger( const CNavArea* pArea ) const;

    bool IsOnFire( const CNavArea* pArea ) const;

    static const float MAX_DANGER;

private:
    void DecayAll();
    void ObserveZombies();
    void ObserveFires();
    void DebugDraw() const;

    CUtlMap<unsigned int, float> m_Danger;
    CUtlMap<unsigned int, float> m_FireUntil; // Area id -> time the fire is expected to be out.

    float m_flNextUpdate;
};

extern CZMBotDangerMap g_ZMBotDangerMap;
