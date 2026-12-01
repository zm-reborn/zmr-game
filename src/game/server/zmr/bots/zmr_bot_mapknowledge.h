#pragma once

#include "GameEventListener.h"
#include "utlmap.h"

class CNavArea;
class CZMPlayerBot;

enum ZMBotGoalType_t
{
    BOTGOAL_TOUCH = 0, // Walk into a trigger.
    BOTGOAL_USE, // Press +use on a button/door.
    BOTGOAL_BREAK, // Destroy a breakable.
    BOTGOAL_CARRY, // Carry a physics object into a trigger.
    BOTGOAL_MOVE, // (Hint) Go to a position.
    BOTGOAL_DEFEND, // (Hint) Hold a position for a while.

    BOTGOAL_MAX
};

const char* ZMBotGoalTypeToString( ZMBotGoalType_t type );
ZMBotGoalType_t ZMBotGoalTypeFromString( const char* psz );

enum ZMBotGoalSource_t
{
    BOTGOALSRC_IOGRAPH = 0, // Found by analyzing the map's entity I/O.
    BOTGOALSRC_ZMOBJ, // Referenced by the map's .zmobj file.
    BOTGOALSRC_HINT, // Hand made hint file.
};

struct ZMBotGoal_t
{
    ZMBotGoal_t()
    {
        type = BOTGOAL_TOUCH;
        source = BOTGOALSRC_IOGRAPH;
        depth = 0;
        vecPos = vec3_origin;
        flRadius = 48.0f;
        flWaitTime = 0.0f;
        flCooldownEnd = 0.0f;
        nAttempts = 0;
        nFailures = 0;
        bDone = false;
        bHasEntity = false;
        szEntName[0] = '\0';
        szCarryName[0] = '\0';
    }

    ZMBotGoalType_t type;
    ZMBotGoalSource_t source;

    // Distance from the win condition in the I/O graph or hint order. Lower = closer to winning.
    int depth;

    EHANDLE hEnt; // Trigger / button / breakable.
    EHANDLE hCarryEnt; // Object to carry for BOTGOAL_CARRY.
    bool bHasEntity; // If true and hEnt is gone, the goal is considered complete.

    Vector vecPos; // Where to go. (Updated from entity)
    float flRadius;
    float flWaitTime; // Defend / wait time.

    float flCooldownEnd;
    int nAttempts;
    int nFailures;
    bool bDone;

    char szEntName[64];
    char szCarryName[64];

    // Which bot is working on this. (entindex, 0 = nobody)
    int iClaimBot = 0;
    float flClaimExpire = 0.0f;

    bool IsOnCooldown() const { return gpGlobals->curtime < flCooldownEnd; }
};

//
// Everything the bots know about the current map:
// objectives, items and which areas have been explored.
//
class CZMBotMapKnowledge : public CGameEventListener
{
public:
    CZMBotMapKnowledge();
    ~CZMBotMapKnowledge();

    void OnLevelInit();
    void OnLevelShutdown();
    void Update();

    virtual void FireGameEvent( IGameEvent* pEvent ) override;

    // (Re)builds goals from the map. Called on round restart.
    void Rebuild();

    //
    // Goals
    //
    int GetGoalCount() const { return m_Goals.Count(); }
    ZMBotGoal_t* GetGoal( int i ) { return m_Goals[i]; }
    int GetGoalIndex( const ZMBotGoal_t* pGoal ) const;

    // Is the goal possible to do right now?
    bool IsGoalAvailable( const ZMBotGoal_t* pGoal ) const;

    // Best goal for this bot to do next. Can be null.
    ZMBotGoal_t* FindBestGoal( CZMPlayerBot* pBot );

    void OnGoalAttempted( ZMBotGoal_t* pGoal, float flCooldown );
    void OnGoalFailed( ZMBotGoal_t* pGoal, float flCooldown );
    void OnGoalCompleted( ZMBotGoal_t* pGoal );
    void ClaimGoal( ZMBotGoal_t* pGoal, CZMPlayerBot* pBot );

    //
    // Items
    //
    // Finds a weapon/ammo the bot could use. Can be null.
    CBaseEntity* FindBestLoot( CZMPlayerBot* pBot, float flMaxDist ) const;
    // Bot couldn't pick it up, don't try again for a while.
    void IgnoreLoot( CZMPlayerBot* pBot, CBaseEntity* pEnt, float flDuration );
    bool IsLootIgnored( CZMPlayerBot* pBot, CBaseEntity* pEnt ) const;
    // Nobody could pick this object up, carry something else.
    void IgnoreCarryObject( CBaseEntity* pEnt, float flDuration );
    bool IsCarryObjectIgnored( CBaseEntity* pEnt ) const;
    bool IsCarryObjectAssigned( CBaseEntity* pEnt, const ZMBotGoal_t* pExcept ) const;

    //
    // Exploration
    //
    void MarkVisited( const Vector& vecPos, float flRadius );
    bool IsVisited( const CNavArea* pArea ) const;
    CNavArea* FindExploreArea( CZMPlayerBot* pBot );

    //
    // Hints
    //
    bool LoadHints();
    bool SaveHints();
    void AddHint( ZMBotGoal_t* pGoal ); // Takes ownership.
    void ClearHints();

    //
    // Learned bad nav links (the nav mesh says we can go, but we get stuck).
    //
    void ReportBadLink( const CNavArea* pFrom, const CNavArea* pTo );
    bool IsLinkBad( const CNavArea* pFrom, const CNavArea* pTo ) const;

    bool HasHintFile() const { return m_bHasHintFile; }

    void DebugDraw() const;
    void PrintGoals() const;

private:
    void ClearGoals();

    void BuildFromIOGraph();
    void BuildFromZMObj();
    void ResolveCarryGoals();

    ZMBotGoal_t* FindGoalForEntity( CBaseEntity* pEnt ) const;
    ZMBotGoal_t* CreateGoalForEntity( CBaseEntity* pEnt, int depth, ZMBotGoalSource_t source );

    void UpdateGoalPositions();

    CUtlVector<ZMBotGoal_t*> m_Goals;

    struct ZMBotIgnoredLoot_t
    {
        EHANDLE hEnt;
        int iBot;
        float flExpire;
    };
    CUtlVector<ZMBotIgnoredLoot_t> m_IgnoredLoot;

    struct ZMBotBadLink_t
    {
        unsigned int from;
        unsigned int to;
        int nReports;
    };
    CUtlVector<ZMBotBadLink_t> m_BadLinks;
    CUtlVector<int> m_VisitedAreas; // Sorted nav area IDs.

    bool m_bHasHintFile;
    bool m_bDisableAutoGoals;
    bool m_bNeedsRebuild;
    float m_flNextUpdate;
    float m_flNextDebugDraw;
    float m_flNextGoalPrint;
};

extern CZMBotMapKnowledge g_ZMBotMapKnowledge;

//
// Entity utilities.
//
namespace ZMBotUtil
{
    // Finds a data field by internal or external (keyvalue) name.
    typedescription_t* FindDataField( CBaseEntity* pEnt, const char* name );
    bool GetBoolField( CBaseEntity* pEnt, const char* name, bool def );
    const char* GetStringField( CBaseEntity* pEnt, const char* name );

    bool IsTriggerDisabled( CBaseEntity* pEnt );
    bool IsButtonLocked( CBaseEntity* pEnt );

    // Gets a walkable position close to the entity.
    bool GetReachablePos( CBaseEntity* pEnt, Vector& out, CNavArea** ppArea = nullptr );
}
