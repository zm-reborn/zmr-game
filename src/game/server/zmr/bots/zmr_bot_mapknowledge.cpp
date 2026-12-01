#include "cbase.h"
#include "entityoutput.h"
#include "filesystem.h"
#include "filters.h"
#include "nav_area.h"
#include "nav_ladder.h"
#include "nav_mesh.h"
#include "triggers.h"

#include "ammodef.h"
#include "npcs/zmr_playerbot.h"
#include "weapons/zmr_base.h"
#include "zmr_ammo.h"
#include "zmr_gamerules.h"
#include "zmr_player.h"

#include "zmr_bot_cvars.h"
#include "zmr_bot_mapknowledge.h"
#include "zmr_bot_squad.h"
#include "zmr_bot_weapons.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

CZMBotMapKnowledge g_ZMBotMapKnowledge;

#define MAX_IOGRAPH_DEPTH 10

// spawnflags for triggers
#define SF_BOT_TRIGGER_ALLOW_CLIENTS 0x01
#define SF_BOT_TRIGGER_ALLOW_PHYSICS 0x08
// spawnflags for buttons
#define SF_BOT_BUTTON_TOUCH_ACTIVATES 256
#define SF_BOT_BUTTON_USE_ACTIVATES   1024

static const char* g_szGoalTypes[BOTGOAL_MAX] = {
    "touch",
    "use",
    "break",
    "carry",
    "move",
    "defend",
};

const char* ZMBotGoalTypeToString( ZMBotGoalType_t type )
{
    if ( type < 0 || type >= BOTGOAL_MAX )
        return "invalid";
    return g_szGoalTypes[type];
}

ZMBotGoalType_t ZMBotGoalTypeFromString( const char* psz )
{
    for ( int i = 0; i < BOTGOAL_MAX; i++ )
    {
        if ( Q_stricmp( psz, g_szGoalTypes[i] ) == 0 )
            return (ZMBotGoalType_t)i;
    }

    return BOTGOAL_MOVE;
}

//
// Utilities
//
static typedescription_t* FindDataFieldInMap( datamap_t* pMap, const char* name )
{
    for ( ; pMap; pMap = pMap->baseMap )
    {
        for ( int i = 0; i < pMap->dataNumFields; i++ )
        {
            typedescription_t* td = &pMap->dataDesc[i];

            if ( td->fieldName && Q_stricmp( td->fieldName, name ) == 0 )
                return td;
            if ( td->externalName && Q_stricmp( td->externalName, name ) == 0 && !( td->flags & ( FTYPEDESC_INPUT | FTYPEDESC_OUTPUT ) ) )
                return td;
        }
    }

    return nullptr;
}

typedescription_t* ZMBotUtil::FindDataField( CBaseEntity* pEnt, const char* name )
{
    if ( !pEnt )
        return nullptr;

    return FindDataFieldInMap( pEnt->GetDataDescMap(), name );
}

bool ZMBotUtil::GetBoolField( CBaseEntity* pEnt, const char* name, bool def )
{
    auto* td = FindDataField( pEnt, name );
    if ( !td || td->fieldType != FIELD_BOOLEAN )
        return def;

    return *(bool*)( (char*)pEnt + td->fieldOffset[TD_OFFSET_NORMAL] );
}

const char* ZMBotUtil::GetStringField( CBaseEntity* pEnt, const char* name )
{
    auto* td = FindDataField( pEnt, name );
    if ( !td || td->fieldType != FIELD_STRING )
        return "";

    string_t str = *(string_t*)( (char*)pEnt + td->fieldOffset[TD_OFFSET_NORMAL] );
    return STRING( str );
}

bool ZMBotUtil::IsTriggerDisabled( CBaseEntity* pEnt )
{
    auto* pTrigger = dynamic_cast<CBaseTrigger*>( pEnt );
    if ( pTrigger )
        return pTrigger->m_bDisabled;

    return GetBoolField( pEnt, "m_bDisabled", false );
}

bool ZMBotUtil::IsButtonLocked( CBaseEntity* pEnt )
{
    return GetBoolField( pEnt, "m_bLocked", false );
}

bool ZMBotUtil::GetReachablePos( CBaseEntity* pEnt, Vector& out, CNavArea** ppArea )
{
    if ( !pEnt || !TheNavMesh )
        return false;

    Vector vecCenter = pEnt->WorldSpaceCenter();

    // Brush triggers can be big. Try their center projected to the ground first.
    CNavArea* pArea = TheNavMesh->GetNavArea( vecCenter, 512.0f );
    if ( !pArea )
        pArea = TheNavMesh->GetNearestNavArea( vecCenter, true, 512.0f, false, false );

    if ( !pArea )
        return false;

    pArea->GetClosestPointOnArea( vecCenter, &out );

    if ( ppArea )
        *ppArea = pArea;

    return true;
}

// Is this edge something that moves the map forward?
static bool IsNegativeOutput( const char* output )
{
    static const char* s_Negative[] = {
        "OnEndTouch",
        "OnEndTouchAll",
        "OnNotTouching",
        "OnUnpressed",
        "OnUseLocked",
        "OnLose",
        "OnSubmit",
        "OnClose",
        "OnFullyClosed",
        "OnLockedUse",
        "OnUser4",
    };

    for ( int i = 0; i < ARRAYSIZE( s_Negative ); i++ )
    {
        if ( Q_stricmp( output, s_Negative[i] ) == 0 )
            return true;
    }

    return false;
}

static bool IsNegativeInput( const char* input )
{
    static const char* s_Negative[] = {
        "Lose",
        "Disable",
        "Lock",
        "Close",
        "Stop",
        "TurnOff",
        "Hide",
        "CancelPending",
        "Subtract",
    };

    for ( int i = 0; i < ARRAYSIZE( s_Negative ); i++ )
    {
        if ( Q_stricmp( input, s_Negative[i] ) == 0 )
            return true;
    }

    return false;
}

static void ResolveTargets( const char* target, CBaseEntity* pCaller, CUtlVector<CBaseEntity*>& out )
{
    if ( !target || !*target )
        return;

    if ( target[0] == '!' )
    {
        if ( Q_stricmp( target, "!self" ) == 0 && pCaller )
            out.AddToTail( pCaller );
        return;
    }

    CBaseEntity* pEnt = nullptr;
    while ( ( pEnt = gEntList.FindEntityByName( pEnt, target ) ) != nullptr )
    {
        out.AddToTail( pEnt );
    }

    if ( out.Count() == 0 )
    {
        while ( ( pEnt = gEntList.FindEntityByClassname( pEnt, target ) ) != nullptr )
        {
            out.AddToTail( pEnt );
        }
    }
}

struct ZMBotIOEdge_t
{
    CBaseEntity* pSrc;
    CBaseEntity* pTarget;
    const char* pszOutput;
    const char* pszInput;
};

static void CollectEdges( CUtlVector<ZMBotIOEdge_t>& edges )
{
    CUtlVector<CBaseEntity*> targets;

    for ( CBaseEntity* pEnt = gEntList.FirstEnt(); pEnt; pEnt = gEntList.NextEnt( pEnt ) )
    {
        for ( datamap_t* pMap = pEnt->GetDataDescMap(); pMap; pMap = pMap->baseMap )
        {
            for ( int i = 0; i < pMap->dataNumFields; i++ )
            {
                typedescription_t* td = &pMap->dataDesc[i];
                if ( !( td->flags & FTYPEDESC_OUTPUT ) || !td->externalName )
                    continue;

                if ( IsNegativeOutput( td->externalName ) )
                    continue;

                auto* pOutput = (CBaseEntityOutput*)( (char*)pEnt + td->fieldOffset[TD_OFFSET_NORMAL] );

                for ( CEventAction* pAction = pOutput->GetFirstAction(); pAction; pAction = pAction->m_pNext )
                {
                    const char* input = STRING( pAction->m_iTargetInput );
                    if ( IsNegativeInput( input ) )
                        continue;

                    targets.RemoveAll();
                    ResolveTargets( STRING( pAction->m_iTarget ), pEnt, targets );

                    FOR_EACH_VEC( targets, k )
                    {
                        if ( targets[k] == pEnt )
                            continue;

                        ZMBotIOEdge_t edge;
                        edge.pSrc = pEnt;
                        edge.pTarget = targets[k];
                        edge.pszOutput = td->externalName;
                        edge.pszInput = input;
                        edges.AddToTail( edge );
                    }
                }
            }
        }
    }
}

// Can a survivor do something with this entity?
static bool GetGoalTypeForEntity( CBaseEntity* pEnt, ZMBotGoalType_t& type )
{
    const char* cls = pEnt->GetClassname();

    if ( Q_strncmp( cls, "trigger_", 8 ) == 0 )
    {
        static const char* s_Ignore[] = {
            "trigger_hurt",
            "trigger_push",
            "trigger_gravity",
            "trigger_soundscape",
            "trigger_blockspotcreate",
            "trigger_blockphysexplosion",
            "trigger_zombiespawnvolume",
            "trigger_entitycount",
            "trigger_physics_trap",
            "trigger_vphysics_motion",
            "trigger_wind",
            "trigger_impact",
            "trigger_look",
            "trigger_proximity",
            "trigger_changelevel",
            "trigger_transition",
            "trigger_autosave",
        };

        for ( int i = 0; i < ARRAYSIZE( s_Ignore ); i++ )
        {
            if ( FStrEq( cls, s_Ignore[i] ) )
                return false;
        }

        // Must be a brush trigger.
        if ( !dynamic_cast<CBaseTrigger*>( pEnt ) )
            return false;

        int flags = pEnt->GetSpawnFlags();
        if ( !( flags & SF_BOT_TRIGGER_ALLOW_CLIENTS ) && ( flags & SF_BOT_TRIGGER_ALLOW_PHYSICS ) )
            type = BOTGOAL_CARRY;
        else
            type = BOTGOAL_TOUCH;

        return true;
    }

    if ( FStrEq( cls, "func_button" ) || FStrEq( cls, "func_rot_button" ) || FStrEq( cls, "momentary_rot_button" ) )
    {
        int flags = pEnt->GetSpawnFlags();
        type = ( ( flags & SF_BOT_BUTTON_TOUCH_ACTIVATES ) && !( flags & SF_BOT_BUTTON_USE_ACTIVATES ) ) ? BOTGOAL_TOUCH : BOTGOAL_USE;
        return true;
    }

    if ( FStrEq( cls, "func_door" ) || FStrEq( cls, "func_door_rotating" ) || FStrEq( cls, "prop_door_rotating" ) )
    {
        type = BOTGOAL_USE;
        return true;
    }

    if ( FStrEq( cls, "func_breakable" ) || FStrEq( cls, "func_breakable_surf" ) || FStrEq( cls, "func_physbox" ) || Q_strncmp( cls, "prop_physics", 12 ) == 0 )
    {
        if ( pEnt->m_takedamage == DAMAGE_NO )
            return false;

        type = BOTGOAL_BREAK;
        return true;
    }

    return false;
}

//
// CZMBotMapKnowledge
//
CZMBotMapKnowledge::CZMBotMapKnowledge()
{
    m_bHasHintFile = false;
    m_bDisableAutoGoals = false;
    m_bNeedsRebuild = false;
    m_flNextUpdate = 0.0f;
    m_flNextDebugDraw = 0.0f;
    m_flNextGoalPrint = 0.0f;
}

CZMBotMapKnowledge::~CZMBotMapKnowledge()
{
    ClearGoals();
}

void CZMBotMapKnowledge::OnLevelInit()
{
    ListenForGameEvent( "round_restart_post" );
    ListenForGameEvent( "round_end" );

    m_bNeedsRebuild = true;
    m_VisitedAreas.Purge();
    m_BadLinks.Purge(); // Nav mesh changed.
}

void CZMBotMapKnowledge::OnLevelShutdown()
{
    StopListeningForAllEvents();
    ClearGoals();
    m_VisitedAreas.Purge();
}

void CZMBotMapKnowledge::FireGameEvent( IGameEvent* pEvent )
{
    if ( FStrEq( pEvent->GetName(), "round_end" ) )
    {
        static const char* s_Reasons[] = { "humans dead", "HUMANS WIN", "humans lose", "zm submit", "game begin", "nothing", "vote restart" };
        int reason = pEvent->GetInt( "reason" );
        Msg( "[ZMBot] Round ended: %s (%i) after %.0f seconds\n", ( reason >= 0 && reason < 7 ) ? s_Reasons[reason] : "?", reason, gpGlobals->curtime - ZMRules()->GetRoundStartTime() );
        return;
    }

    if ( FStrEq( pEvent->GetName(), "round_restart_post" ) )
    {
        // Entities were respawned, our handles are invalid.
        m_bNeedsRebuild = true;
        m_VisitedAreas.Purge();
    }
}

void CZMBotMapKnowledge::ClearGoals()
{
    m_Goals.PurgeAndDeleteElements();
}

ConVar zm_bot_debug_navpos( "zm_bot_debug_navpos", "", 0, "Debug: 'x y z radius' nav areas to print when map knowledge is rebuilt." );
ConVar zm_bot_debug_exec( "zm_bot_debug_exec", "", 0, "Debug: commands to run when map knowledge is rebuilt. 'cmd,arg,arg@cmd2,arg'" );

void CZMBotMapKnowledge::Rebuild()
{
    m_bNeedsRebuild = false;

    if ( zm_bot_debug_navpos.GetString()[0] )
    {
        // "x,y,z,radius" (commas survive the command line)
        char buf[128];
        Q_strncpy( buf, zm_bot_debug_navpos.GetString(), sizeof( buf ) );
        for ( char* c = buf; *c; c++ )
            if ( *c == ',' ) *c = ' ';

        CCommand cmd;
        cmd.Tokenize( UTIL_VarArgs( "zm_bot_navinfo %s", buf ) );
        ConCommandBase* pCmd = g_pCVar->FindCommandBase( "zm_bot_navinfo" );
        if ( pCmd && pCmd->IsCommand() )
            static_cast<ConCommand*>( pCmd )->Dispatch( cmd );
    }

    // Generic: "command,arg1,arg2@command2,arg..." (commas/pipes survive the command line)
    if ( zm_bot_debug_exec.GetString()[0] )
    {
        char buf[512];
        Q_strncpy( buf, zm_bot_debug_exec.GetString(), sizeof( buf ) );

        char* pCur = buf;
        while ( pCur && *pCur )
        {
            char* pNext = Q_strstr( pCur, "@" );
            if ( pNext )
                *pNext++ = '\0';

            for ( char* c = pCur; *c; c++ )
                if ( *c == ',' ) *c = ' ';

            CCommand cmd;
            cmd.Tokenize( pCur );
            if ( cmd.ArgC() > 0 )
            {
                ConCommandBase* pBase = g_pCVar->FindCommandBase( cmd.Arg( 0 ) );
                if ( pBase && pBase->IsCommand() )
                    static_cast<ConCommand*>( pBase )->Dispatch( cmd );
            }

            pCur = pNext;
        }
    }

    ClearGoals();

    // Hints first, they may disable automatic goals.
    LoadHints();

    if ( !m_bDisableAutoGoals )
    {
        BuildFromIOGraph();
        ResolveCarryGoals();
    }

    UpdateGoalPositions();

    if ( ZMBots::IsDebugging() )
    {
        Msg( "[ZMBot] Map knowledge rebuilt: %i goals.\n", m_Goals.Count() );
        PrintGoals();
    }
}

void CZMBotMapKnowledge::Update()
{
    if ( m_bNeedsRebuild )
    {
        // Wait until the world has spawned.
        if ( gEntList.FirstEnt() )
            Rebuild();
    }

    if ( gpGlobals->curtime >= m_flNextUpdate )
    {
        m_flNextUpdate = gpGlobals->curtime + 1.0f;

        UpdateGoalPositions();

        // Areas around living survivors are explored.
        for ( int i = 1; i <= gpGlobals->maxClients; i++ )
        {
            auto* pPlayer = ToZMPlayer( UTIL_PlayerByIndex( i ) );
            if ( pPlayer && pPlayer->IsHuman() && pPlayer->IsAlive() )
            {
                MarkVisited( pPlayer->GetAbsOrigin(), 256.0f );
            }
        }
    }

    // Periodic summary for headless debugging.
    if ( ZMBots::IsDebugging() && gpGlobals->curtime >= m_flNextGoalPrint )
    {
        m_flNextGoalPrint = gpGlobals->curtime + 60.0f;
        PrintGoals();
    }

    if ( ZMBots::IsDebugging( 2 ) && gpGlobals->curtime >= m_flNextDebugDraw )
    {
        m_flNextDebugDraw = gpGlobals->curtime + 0.5f;
        DebugDraw();
    }
}

void CZMBotMapKnowledge::BuildFromIOGraph()
{
    CUtlVector<ZMBotIOEdge_t> edges;
    CollectEdges( edges );

    CUtlMap<CBaseEntity*, int> depths( DefLessFunc( CBaseEntity* ) );

    // Seed: the win entities.
    CBaseEntity* pEnt = nullptr;
    while ( ( pEnt = gEntList.FindEntityByClassname( pEnt, "func_win" ) ) != nullptr )
    {
        depths.Insert( pEnt, 0 );
    }

    // Seed: entities the objective file listens to. They're part of the mission even if
    // we can't trace them to the win condition.
    {
        KeyValuesAD kv( "Objectives" );
        if ( kv->LoadFromFile( filesystem, UTIL_VarArgs( "maps/%s.zmobj", STRING( gpGlobals->mapname ) ), "GAME" ) )
        {
            for ( KeyValues* pKey = kv->GetFirstTrueSubKey(); pKey; pKey = pKey->GetNextTrueSubKey() )
            {
                const char* name = pKey->GetName();
                if ( !name || name[0] == '@' )
                    continue;

                char entname[64];
                Q_strncpy( entname, name, sizeof( entname ) );
                char* comma = Q_strstr( entname, "," );
                if ( comma )
                    *comma = '\0';

                CUtlVector<CBaseEntity*> targets;
                ResolveTargets( entname, nullptr, targets );

                FOR_EACH_VEC( targets, i )
                {
                    if ( depths.Find( targets[i] ) == depths.InvalidIndex() )
                        depths.Insert( targets[i], 2 );

                    ZMBotGoalType_t type;
                    if ( GetGoalTypeForEntity( targets[i], type ) )
                    {
                        auto* pGoal = FindGoalForEntity( targets[i] );
                        if ( !pGoal )
                            pGoal = CreateGoalForEntity( targets[i], 2, BOTGOALSRC_ZMOBJ );
                        else
                            pGoal->source = BOTGOALSRC_ZMOBJ;
                    }
                }
            }
        }
    }

    if ( depths.Count() <= 0 )
    {
        if ( ZMBots::IsDebugging() )
            Msg( "[ZMBot] No func_win or objectives found, bots will explore.\n" );
        return;
    }

    // Walk backwards from the win condition.
    for ( int d = 0; d < MAX_IOGRAPH_DEPTH; d++ )
    {
        bool bAdded = false;

        FOR_EACH_VEC( edges, i )
        {
            const ZMBotIOEdge_t& edge = edges[i];

            unsigned short iTarget = depths.Find( edge.pTarget );
            if ( iTarget == depths.InvalidIndex() || depths[iTarget] != d )
                continue;

            // Only care about inputs that make humans win.
            if ( FClassnameIs( edge.pTarget, "func_win" ) && Q_stricmp( edge.pszInput, "Win" ) != 0 )
                continue;

            if ( depths.Find( edge.pSrc ) != depths.InvalidIndex() )
                continue;

            depths.Insert( edge.pSrc, d + 1 );
            bAdded = true;

            ZMBotGoalType_t type;
            if ( GetGoalTypeForEntity( edge.pSrc, type ) )
            {
                // Breakables only count if their breaking is what matters.
                if ( type == BOTGOAL_BREAK && Q_stristr( edge.pszOutput, "Break" ) == nullptr && Q_stristr( edge.pszOutput, "Health" ) == nullptr )
                    continue;

                if ( !FindGoalForEntity( edge.pSrc ) )
                    CreateGoalForEntity( edge.pSrc, d + 1, BOTGOALSRC_IOGRAPH );
            }
        }

        if ( !bAdded )
            break;
    }
}

ZMBotGoal_t* CZMBotMapKnowledge::FindGoalForEntity( CBaseEntity* pEnt ) const
{
    FOR_EACH_VEC( m_Goals, i )
    {
        if ( m_Goals[i]->hEnt.Get() == pEnt )
            return m_Goals[i];
    }

    return nullptr;
}

ZMBotGoal_t* CZMBotMapKnowledge::CreateGoalForEntity( CBaseEntity* pEnt, int depth, ZMBotGoalSource_t source )
{
    ZMBotGoalType_t type;
    if ( !GetGoalTypeForEntity( pEnt, type ) )
        return nullptr;

    auto* pGoal = new ZMBotGoal_t;
    pGoal->type = type;
    pGoal->source = source;
    pGoal->depth = depth;
    pGoal->hEnt.Set( pEnt );
    pGoal->bHasEntity = true;
    pGoal->vecPos = pEnt->WorldSpaceCenter();
    Q_strncpy( pGoal->szEntName, STRING( pEnt->GetEntityName() ), sizeof( pGoal->szEntName ) );

    m_Goals.AddToTail( pGoal );
    return pGoal;
}

void CZMBotMapKnowledge::ResolveCarryGoals()
{
    FOR_EACH_VEC_BACK( m_Goals, i )
    {
        ZMBotGoal_t* pGoal = m_Goals[i];
        if ( pGoal->type != BOTGOAL_TOUCH && pGoal->type != BOTGOAL_CARRY )
            continue;

        auto* pTrigger = dynamic_cast<CBaseTrigger*>( pGoal->hEnt.Get() );
        if ( !pTrigger )
            continue;

        // Does the trigger only accept a specific object?
        const char* carryName = pGoal->szCarryName;
        CBaseEntity* pFilter = pTrigger->m_hFilter.Get();

        if ( !*carryName && pFilter && FClassnameIs( pFilter, "filter_activator_name" ) )
        {
            bool bNegated = ZMBotUtil::GetBoolField( pFilter, "Negated", false );
            const char* filtername = ZMBotUtil::GetStringField( pFilter, "filtername" );

            // The objects may not exist yet (spawned by templates/makers later),
            // so trust the filter name. Objects are looked up every update.
            bool bIsPlayerFilter = filtername && ( filtername[0] == '!' );
            if ( !bNegated && filtername && *filtername && !bIsPlayerFilter )
            {
                // Wildcards can match other things too (spawners etc.), look for a physics object.
                CBaseEntity* pPhysObj = nullptr;
                CBaseEntity* pIt = nullptr;
                while ( ( pIt = gEntList.FindEntityByName( pIt, filtername ) ) != nullptr )
                {
                    if ( pIt->VPhysicsGetObject() && !pIt->IsPlayer() && !pIt->IsNPC() )
                    {
                        pPhysObj = pIt;
                        break;
                    }
                }

                // Only physics-accepting triggers or ones pointing to physics objects.
                if ( pGoal->type == BOTGOAL_CARRY || pPhysObj )
                {
                    Q_strncpy( pGoal->szCarryName, filtername, sizeof( pGoal->szCarryName ) );
                    pGoal->type = BOTGOAL_CARRY;
                }
            }
        }

        if ( pGoal->type == BOTGOAL_CARRY && !pGoal->szCarryName[0] )
        {
            // We don't know what to carry. Can't do it.
            if ( ZMBots::IsDebugging() )
                Msg( "[ZMBot] Dropping carry goal '%s', don't know what to carry. (Add a hint!)\n", pGoal->szEntName );

            delete pGoal;
            m_Goals.Remove( i );
        }
    }
}

void CZMBotMapKnowledge::UpdateGoalPositions()
{
    FOR_EACH_VEC( m_Goals, i )
    {
        ZMBotGoal_t* pGoal = m_Goals[i];

        CBaseEntity* pEnt = pGoal->hEnt.Get();

        if ( pGoal->bHasEntity && !pEnt )
        {
            // trigger_once / breakables remove themselves when done.
            pGoal->bDone = true;
            continue;
        }

        if ( pEnt )
        {
            Vector pos;
            if ( pGoal->type == BOTGOAL_TOUCH || pGoal->type == BOTGOAL_CARRY )
            {
                if ( ZMBotUtil::GetReachablePos( pEnt, pos ) )
                    pGoal->vecPos = pos;
                else
                    pGoal->vecPos = pEnt->WorldSpaceCenter();
            }
            else
            {
                pGoal->vecPos = pEnt->WorldSpaceCenter();
            }
        }

        if ( pGoal->type == BOTGOAL_CARRY )
        {
            // Find the closest carryable object that isn't already in the trigger.
            CBaseEntity* pCur = pGoal->hCarryEnt.Get();
            bool bCurInTrigger = pCur && pEnt && pEnt->CollisionProp()->IsPointInBounds( pCur->WorldSpaceCenter() );

            // Delivered objects are often teleported away and frozen.
            IPhysicsObject* pCurPhys = pCur ? pCur->VPhysicsGetObject() : nullptr;
            bool bCurDelivered = pCur && ( !pCurPhys || !pCurPhys->IsMoveable() || pCur->IsEFlagSet( EFL_NO_PHYSCANNON_INTERACTION ) );

            // Two goals going for the same object? The later one picks another.
            // (Don't swap while somebody is carrying it.)
            bool bCurHeld = pCurPhys && ( pCurPhys->GetGameFlags() & FVPHYSICS_PLAYER_HELD );
            bool bCurDuplicate = pCur && !bCurHeld && IsCarryObjectAssigned( pCur, pGoal );

            if ( !pCur || bCurInTrigger || bCurDelivered || bCurDuplicate )
            {
                CBaseEntity* pBest = nullptr;
                float flBestDist = FLT_MAX;
                CBaseEntity* pProp = nullptr;

                while ( ( pProp = gEntList.FindEntityByName( pProp, pGoal->szCarryName ) ) != nullptr )
                {
                    // Spawners etc. can match wildcards.
                    IPhysicsObject* pPhys = pProp->VPhysicsGetObject();
                    if ( !pPhys || pProp->IsPlayer() || pProp->IsNPC() )
                        continue;

                    // Already delivered. (maps usually freeze it in place / disable pickup)
                    if ( !pPhys->IsMoveable() || pProp->IsEFlagSet( EFL_NO_PHYSCANNON_INTERACTION ) )
                        continue;

                    // Somebody else is carrying it.
                    if ( pPhys->GetGameFlags() & ( FVPHYSICS_PLAYER_HELD | FVPHYSICS_NO_PLAYER_PICKUP ) )
                        continue;

                    // A bot already failed to pick this up. (template props, etc.)
                    if ( IsCarryObjectIgnored( pProp ) )
                        continue;

                    // Another goal already wants this one.
                    if ( IsCarryObjectAssigned( pProp, pGoal ) )
                        continue;

                    if ( pEnt && pEnt->CollisionProp()->IsPointInBounds( pProp->WorldSpaceCenter() ) )
                        continue;

                    float dist = pProp->GetAbsOrigin().DistToSqr( pGoal->vecPos );
                    if ( dist < flBestDist )
                    {
                        flBestDist = dist;
                        pBest = pProp;
                    }
                }

                pGoal->hCarryEnt.Set( pBest );
            }
        }
    }
}

int CZMBotMapKnowledge::GetGoalIndex( const ZMBotGoal_t* pGoal ) const
{
    FOR_EACH_VEC( m_Goals, i )
    {
        if ( m_Goals[i] == pGoal )
            return i;
    }

    return -1;
}

bool CZMBotMapKnowledge::IsGoalAvailable( const ZMBotGoal_t* pGoal ) const
{
    if ( !pGoal || pGoal->bDone )
        return false;

    CBaseEntity* pEnt = pGoal->hEnt.Get();

    if ( pGoal->bHasEntity && !pEnt )
        return false;

    switch ( pGoal->type )
    {
    case BOTGOAL_TOUCH:
        if ( pEnt && ZMBotUtil::IsTriggerDisabled( pEnt ) )
            return false;
        if ( pEnt && ZMBotUtil::IsButtonLocked( pEnt ) )
            return false;
        break;
    case BOTGOAL_CARRY:
        if ( pEnt && ZMBotUtil::IsTriggerDisabled( pEnt ) )
            return false;
        if ( !pGoal->hCarryEnt.Get() )
            return false;
        break;
    case BOTGOAL_USE:
        if ( pEnt && ZMBotUtil::IsButtonLocked( pEnt ) )
            return false;
        break;
    case BOTGOAL_BREAK:
        if ( pEnt && pEnt->m_takedamage == DAMAGE_NO )
            return false;
        break;
    default:
        break;
    }

    return true;
}

ZMBotGoal_t* CZMBotMapKnowledge::FindBestGoal( CZMPlayerBot* pBot )
{
    if ( !zm_bot_objectives.GetBool() )
        return nullptr;

    ZMBotGoal_t* pBest = nullptr;
    float flBestScore = FLT_MAX;

    const Vector& vecMyPos = pBot->GetAbsOrigin();

    FOR_EACH_VEC( m_Goals, i )
    {
        ZMBotGoal_t* pGoal = m_Goals[i];

        if ( pGoal->IsOnCooldown() || !IsGoalAvailable( pGoal ) )
            continue;

        // Another bot is already on it.
        if ( pGoal->iClaimBot > 0 && pGoal->iClaimBot != pBot->entindex() && pGoal->flClaimExpire > gpGlobals->curtime )
            continue;

        // Closer to winning = better. Distance breaks ties between goals of the same stage.
        float score = pGoal->depth * 2000.0f + vecMyPos.DistTo( pGoal->vecPos );

        if ( pGoal->source == BOTGOALSRC_ZMOBJ )
            score -= 500.0f;

        // We've failed this before, others are probably better.
        score += pGoal->nFailures * 1500.0f;

        if ( score < flBestScore )
        {
            flBestScore = score;
            pBest = pGoal;
        }
    }

    return pBest;
}

void CZMBotMapKnowledge::OnGoalAttempted( ZMBotGoal_t* pGoal, float flCooldown )
{
    if ( !pGoal )
        return;

    ++pGoal->nAttempts;
    pGoal->flCooldownEnd = gpGlobals->curtime + flCooldown;

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] Attempted goal '%s' (%s)\n", pGoal->szEntName, ZMBotGoalTypeToString( pGoal->type ) );
}

void CZMBotMapKnowledge::OnGoalFailed( ZMBotGoal_t* pGoal, float flCooldown )
{
    if ( !pGoal )
        return;

    ++pGoal->nFailures;
    pGoal->flCooldownEnd = gpGlobals->curtime + flCooldown;

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] Failed goal '%s' (%s), failures: %i\n", pGoal->szEntName, ZMBotGoalTypeToString( pGoal->type ), pGoal->nFailures );
}

void CZMBotMapKnowledge::OnGoalCompleted( ZMBotGoal_t* pGoal )
{
    if ( !pGoal )
        return;

    pGoal->bDone = true;

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] Completed goal '%s' (%s)\n", pGoal->szEntName, ZMBotGoalTypeToString( pGoal->type ) );
}

//
// Items
//
CBaseEntity* CZMBotMapKnowledge::FindBestLoot( CZMPlayerBot* pBot, float flMaxDist ) const
{
    if ( !zm_bot_loot.GetBool() )
        return nullptr;

    CZMRules* pRules = ZMRules();
    if ( !pRules )
        return nullptr;

    const Vector vecMyPos = pBot->GetAbsOrigin();

    CBaseEntity* pBest = nullptr;
    float flBestScore = FLT_MAX;

    CBaseEntity* pList[256];
    int count = UTIL_EntitiesInSphere( pList, ARRAYSIZE( pList ), vecMyPos, flMaxDist, 0 );

    for ( int i = 0; i < count; i++ )
    {
        CBaseEntity* pEnt = pList[i];

        if ( IsLootIgnored( pBot, pEnt ) )
            continue;

        float score = vecMyPos.DistTo( pEnt->GetAbsOrigin() );

        if ( pEnt->IsBaseCombatWeapon() )
        {
            auto* pWeapon = ToZMBaseWeapon( static_cast<CBaseCombatWeapon*>( pEnt ) );
            if ( !pWeapon || pWeapon->GetOwner() )
                continue;

            if ( !pRules->CanHavePlayerItem( pBot, pWeapon ) )
                continue;

            ZMBotWeaponTypeRange_t type = CZMPlayerBot::GetWeaponType( pWeapon );

            // Already have one of these.
            if ( pBot->Weapon_OwnsThisType( pWeapon->GetClassname() ) )
                continue;

            // Guns are worth more than anything else.
            if ( type == BOTWEPRANGE_CLOSERANGE || type == BOTWEPRANGE_LONGRANGE )
            {
                if ( !pBot->HasAnyEffectiveRangeWeapons() )
                    score -= 1000.0f;
                else
                    score -= 200.0f;

                // Better guns first. (rifle > pistol)
                const ZMBotWeaponProfile_t* pProfile = ZMBotWeapons::Find( pWeapon->GetClassname() );
                if ( pProfile )
                    score -= pProfile->iPriority * 30.0f;
            }
            else if ( type == BOTWEPRANGE_MELEE )
            {
                // Only if we don't have a real melee weapon yet.
                if ( pBot->HasWeaponOfType( BOTWEPRANGE_MELEE ) && pBot->Weapon_OwnsThisType( "weapon_zm_fistscarry" ) && !Q_stristr( pWeapon->GetClassname(), "fists" ) )
                {
                    // Fists count as melee, so check for something else.
                    bool bHasRealMelee = false;
                    for ( int k = 0; k < MAX_WEAPONS; k++ )
                    {
                        CBaseCombatWeapon* pMine = pBot->GetWeapon( k );
                        if ( pMine && CZMPlayerBot::GetWeaponType( pMine->GetClassname() ) == BOTWEPRANGE_MELEE && !Q_stristr( pMine->GetClassname(), "fists" ) && !Q_stristr( pMine->GetClassname(), "carry" ) )
                            bHasRealMelee = true;
                    }
                    if ( bHasRealMelee )
                        continue;
                }
            }
            else
            {
                // Throwables and unknown stuff: nice to have, not worth a detour.
                if ( pBot->GetAbsOrigin().DistTo( pEnt->GetAbsOrigin() ) > 300.0f || g_ZMBotSquad.IsLeader( pBot ) )
                    continue;
            }
        }
        else if ( Q_strncmp( pEnt->GetClassname(), "item_ammo", 9 ) == 0 || Q_strncmp( pEnt->GetClassname(), "item_box", 8 ) == 0 )
        {
            if ( pEnt->IsEffectActive( EF_NODRAW ) )
                continue;

            // Must be ammo for a gun we have, and we must have room for it.
            auto* pAmmo = dynamic_cast<CZMAmmo*>( pEnt );
            if ( !pAmmo || !pAmmo->GetAmmoName() )
                continue;

            int iAmmoIndex = GetAmmoDef()->Index( pAmmo->GetAmmoName() );
            if ( iAmmoIndex < 0 || !pBot->HasWeaponUsingAmmo( iAmmoIndex ) || !pRules->CanHaveAmmo( pBot, iAmmoIndex ) )
                continue;

            // Only care about ammo when we're running low.
            if ( !pBot->IsLowOnAmmo() )
                continue;

            score -= 300.0f;
        }
        else
        {
            continue;
        }

        // Must be on the ground somewhere we can walk to.
        if ( !TheNavMesh->GetNearestNavArea( pEnt->GetAbsOrigin(), true, 128.0f, false, false ) )
            continue;

        if ( score < flBestScore )
        {
            flBestScore = score;
            pBest = pEnt;
        }
    }

    return pBest;
}

void CZMBotMapKnowledge::IgnoreLoot( CZMPlayerBot* pBot, CBaseEntity* pEnt, float flDuration )
{
    if ( !pBot || !pEnt )
        return;

    // Clean up expired ones.
    FOR_EACH_VEC_BACK( m_IgnoredLoot, i )
    {
        if ( m_IgnoredLoot[i].flExpire < gpGlobals->curtime || !m_IgnoredLoot[i].hEnt.Get() )
            m_IgnoredLoot.Remove( i );
    }

    ZMBotIgnoredLoot_t ignored;
    ignored.hEnt.Set( pEnt );
    ignored.iBot = pBot->entindex();
    ignored.flExpire = gpGlobals->curtime + flDuration;
    m_IgnoredLoot.AddToTail( ignored );
}

void CZMBotMapKnowledge::IgnoreCarryObject( CBaseEntity* pEnt, float flDuration )
{
    if ( !pEnt )
        return;

    ZMBotIgnoredLoot_t ignored;
    ignored.hEnt.Set( pEnt );
    ignored.iBot = -1; // Everybody.
    ignored.flExpire = gpGlobals->curtime + flDuration;
    m_IgnoredLoot.AddToTail( ignored );

    // Make goals pick something else.
    FOR_EACH_VEC( m_Goals, i )
    {
        if ( m_Goals[i]->hCarryEnt.Get() == pEnt )
            m_Goals[i]->hCarryEnt.Set( nullptr );
    }

    UpdateGoalPositions();
}

bool CZMBotMapKnowledge::IsCarryObjectIgnored( CBaseEntity* pEnt ) const
{
    FOR_EACH_VEC( m_IgnoredLoot, i )
    {
        const ZMBotIgnoredLoot_t& ignored = m_IgnoredLoot[i];
        if ( ignored.iBot == -1 && ignored.hEnt.Get() == pEnt && ignored.flExpire > gpGlobals->curtime )
            return true;
    }

    return false;
}

bool CZMBotMapKnowledge::IsLootIgnored( CZMPlayerBot* pBot, CBaseEntity* pEnt ) const
{
    int iBot = pBot->entindex();

    FOR_EACH_VEC( m_IgnoredLoot, i )
    {
        const ZMBotIgnoredLoot_t& ignored = m_IgnoredLoot[i];
        if ( ignored.iBot == iBot && ignored.hEnt.Get() == pEnt && ignored.flExpire > gpGlobals->curtime )
            return true;
    }

    return false;
}

//
// Exploration
//
void CZMBotMapKnowledge::MarkVisited( const Vector& vecPos, float flRadius )
{
    if ( !TheNavMesh || !TheNavMesh->IsLoaded() )
        return;

    auto func = [this]( CNavArea* pArea )
    {
        int id = (int)pArea->GetID();
        int idx = m_VisitedAreas.Find( id );
        if ( idx == -1 )
        {
            // Keep sorted.
            int i = 0;
            while ( i < m_VisitedAreas.Count() && m_VisitedAreas[i] < id )
                ++i;
            m_VisitedAreas.InsertBefore( i, id );
        }
        return true;
    };

    TheNavMesh->ForAllAreasInRadius( func, vecPos, flRadius );
}

bool CZMBotMapKnowledge::IsVisited( const CNavArea* pArea ) const
{
    if ( !pArea )
        return true;

    // Binary search.
    int id = (int)pArea->GetID();
    int lo = 0, hi = m_VisitedAreas.Count() - 1;
    while ( lo <= hi )
    {
        int mid = ( lo + hi ) / 2;
        if ( m_VisitedAreas[mid] == id )
            return true;
        if ( m_VisitedAreas[mid] < id )
            lo = mid + 1;
        else
            hi = mid - 1;
    }

    return false;
}

CNavArea* CZMBotMapKnowledge::FindExploreArea( CZMPlayerBot* pBot )
{
    if ( !TheNavMesh || !TheNavMesh->IsLoaded() )
        return nullptr;

    const Vector vecMyPos = pBot->GetAbsOrigin();

    CNavArea* pBest = nullptr;
    float flBestScore = -FLT_MAX;

    auto func = [&]( CNavArea* pArea )
    {
        if ( IsVisited( pArea ) )
            return true;

        // Ignore tiny areas.
        if ( pArea->GetSizeX() < 24.0f || pArea->GetSizeY() < 24.0f )
            return true;

        float dist = vecMyPos.DistTo( pArea->GetCenter() );

        // Prefer areas that are not too close, not too far.
        float score = -fabsf( dist - 900.0f ) + random->RandomFloat( 0.0f, 400.0f );

        // Avoid big height differences, those are usually unreachable.
        if ( fabsf( pArea->GetCenter().z - vecMyPos.z ) > 256.0f )
            score -= 600.0f;

        if ( score > flBestScore )
        {
            flBestScore = score;
            pBest = pArea;
        }

        return true;
    };

    TheNavMesh->ForAllAreas( func );

    return pBest;
}

//
// Hints
//
bool CZMBotMapKnowledge::LoadHints()
{
    m_bHasHintFile = false;
    m_bDisableAutoGoals = false;

    KeyValuesAD kv( "BotHints" );
    if ( !kv->LoadFromFile( filesystem, UTIL_VarArgs( "maps/%s.zmbot", STRING( gpGlobals->mapname ) ), "GAME" ) )
        return false;

    m_bHasHintFile = true;

    KeyValues* pSettings = kv->FindKey( "settings" );
    if ( pSettings )
    {
        m_bDisableAutoGoals = pSettings->GetBool( "disable_auto" );
    }

    for ( KeyValues* pKey = kv->GetFirstTrueSubKey(); pKey; pKey = pKey->GetNextTrueSubKey() )
    {
        if ( Q_stricmp( pKey->GetName(), "goal" ) != 0 )
            continue;

        auto* pGoal = new ZMBotGoal_t;
        pGoal->source = BOTGOALSRC_HINT;
        pGoal->type = ZMBotGoalTypeFromString( pKey->GetString( "type", "move" ) );
        pGoal->depth = pKey->GetInt( "order", 0 );
        pGoal->flRadius = pKey->GetFloat( "radius", 48.0f );
        pGoal->flWaitTime = pKey->GetFloat( "wait", 0.0f );

        Q_strncpy( pGoal->szEntName, pKey->GetString( "entity" ), sizeof( pGoal->szEntName ) );
        Q_strncpy( pGoal->szCarryName, pKey->GetString( "carry" ), sizeof( pGoal->szCarryName ) );

        const char* pos = pKey->GetString( "pos", nullptr );
        if ( pos && *pos )
        {
            UTIL_StringToVector( pGoal->vecPos.Base(), pos );
        }

        if ( pGoal->szEntName[0] )
        {
            CBaseEntity* pEnt = gEntList.FindEntityByName( nullptr, pGoal->szEntName );
            if ( !pEnt )
            {
                Warning( "[ZMBot] Hint references missing entity '%s'\n", pGoal->szEntName );
                delete pGoal;
                continue;
            }

            pGoal->hEnt.Set( pEnt );
            pGoal->bHasEntity = true;

            if ( !pos || !*pos )
                pGoal->vecPos = pEnt->WorldSpaceCenter();
        }

        m_Goals.AddToTail( pGoal );
    }

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] Loaded bot hints for %s (%i goals, auto: %s)\n", STRING( gpGlobals->mapname ), m_Goals.Count(), m_bDisableAutoGoals ? "off" : "on" );

    return true;
}

bool CZMBotMapKnowledge::SaveHints()
{
    KeyValuesAD kv( "BotHints" );

    KeyValues* pSettings = kv->FindKey( "settings", true );
    pSettings->SetBool( "disable_auto", m_bDisableAutoGoals );

    FOR_EACH_VEC( m_Goals, i )
    {
        ZMBotGoal_t* pGoal = m_Goals[i];
        if ( pGoal->source != BOTGOALSRC_HINT )
            continue;

        KeyValues* pKey = new KeyValues( "goal" );
        pKey->SetString( "type", ZMBotGoalTypeToString( pGoal->type ) );
        pKey->SetInt( "order", pGoal->depth );

        if ( pGoal->szEntName[0] )
            pKey->SetString( "entity", pGoal->szEntName );
        if ( pGoal->szCarryName[0] )
            pKey->SetString( "carry", pGoal->szCarryName );

        if ( !pGoal->szEntName[0] || pGoal->type == BOTGOAL_MOVE || pGoal->type == BOTGOAL_DEFEND )
            pKey->SetString( "pos", UTIL_VarArgs( "%.1f %.1f %.1f", pGoal->vecPos.x, pGoal->vecPos.y, pGoal->vecPos.z ) );

        if ( pGoal->flRadius != 48.0f )
            pKey->SetFloat( "radius", pGoal->flRadius );
        if ( pGoal->flWaitTime > 0.0f )
            pKey->SetFloat( "wait", pGoal->flWaitTime );

        kv->AddSubKey( pKey );
    }

    const char* path = UTIL_VarArgs( "maps/%s.zmbot", STRING( gpGlobals->mapname ) );
    bool res = kv->SaveToFile( filesystem, path, "MOD" );

    Msg( "[ZMBot] %s hints to %s\n", res ? "Saved" : "FAILED to save", path );

    m_bHasHintFile = res;
    return res;
}

void CZMBotMapKnowledge::AddHint( ZMBotGoal_t* pGoal )
{
    pGoal->source = BOTGOALSRC_HINT;
    m_Goals.AddToTail( pGoal );
}

void CZMBotMapKnowledge::ClearHints()
{
    FOR_EACH_VEC_BACK( m_Goals, i )
    {
        if ( m_Goals[i]->source == BOTGOALSRC_HINT )
        {
            delete m_Goals[i];
            m_Goals.Remove( i );
        }
    }
}

//
// Debug
//
void CZMBotMapKnowledge::DebugDraw() const
{
    const float duration = 0.55f;

    FOR_EACH_VEC( m_Goals, i )
    {
        const ZMBotGoal_t* pGoal = m_Goals[i];

        bool bAvail = IsGoalAvailable( pGoal );
        int r = pGoal->bDone ? 80 : ( bAvail ? ( pGoal->IsOnCooldown() ? 255 : 0 ) : 255 );
        int g = pGoal->bDone ? 80 : ( bAvail ? 255 : 0 );
        int b = pGoal->bDone ? 80 : 0;

        Vector box( pGoal->flRadius * 0.5f, pGoal->flRadius * 0.5f, 8.0f );
        NDebugOverlay::Box( pGoal->vecPos, -box, box, r, g, b, 30, duration );
        NDebugOverlay::Text( pGoal->vecPos + Vector( 0, 0, 24 ),
            UTIL_VarArgs( "#%i %s [%s] d:%i%s%s", i, ZMBotGoalTypeToString( pGoal->type ), pGoal->szEntName, pGoal->depth,
                pGoal->source == BOTGOALSRC_HINT ? " HINT" : ( pGoal->source == BOTGOALSRC_ZMOBJ ? " OBJ" : "" ),
                pGoal->bDone ? " DONE" : "" ),
            false, duration );

        CBaseEntity* pCarry = pGoal->hCarryEnt.Get();
        if ( pCarry )
        {
            NDebugOverlay::Line( pCarry->WorldSpaceCenter(), pGoal->vecPos, 255, 128, 0, true, duration );
        }
    }
}

void CZMBotMapKnowledge::PrintGoals() const
{
    Msg( "Bot goals (%i), hint file: %s\n", m_Goals.Count(), m_bHasHintFile ? "yes" : "no" );

    FOR_EACH_VEC( m_Goals, i )
    {
        const ZMBotGoal_t* pGoal = m_Goals[i];
        Msg( "  #%i %-7s depth:%2i src:%s ent:'%s' carry:'%s' pos:(%.0f %.0f %.0f) %s%s%s\n",
            i,
            ZMBotGoalTypeToString( pGoal->type ),
            pGoal->depth,
            pGoal->source == BOTGOALSRC_HINT ? "hint" : ( pGoal->source == BOTGOALSRC_ZMOBJ ? "zmobj" : "io" ),
            pGoal->szEntName,
            pGoal->szCarryName,
            pGoal->vecPos.x, pGoal->vecPos.y, pGoal->vecPos.z,
            IsGoalAvailable( pGoal ) ? "available" : "unavailable",
            pGoal->IsOnCooldown() ? " cooldown" : "",
            pGoal->bDone ? " DONE" : "" );

        CBaseEntity* pCarry = pGoal->hCarryEnt.Get();
        if ( pCarry )
        {
            Msg( "      carry object '%s' #%i at (%.0f %.0f %.0f)\n", STRING( pCarry->GetEntityName() ), pCarry->entindex(),
                pCarry->GetAbsOrigin().x, pCarry->GetAbsOrigin().y, pCarry->GetAbsOrigin().z );
        }
    }
}

//
// Commands
//
CON_COMMAND( zm_bot_goals, "Print bot goals for this map." )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    g_ZMBotMapKnowledge.PrintGoals();
}

CON_COMMAND( zm_bot_goals_rebuild, "Rebuild bot goals for this map." )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    g_ZMBotMapKnowledge.Rebuild();
    g_ZMBotMapKnowledge.PrintGoals();
}

static CBaseEntity* GetAimedEntity( CBasePlayer* pPlayer, Vector& endpos )
{
    Vector fwd;
    pPlayer->EyeVectors( &fwd );

    trace_t tr;
    UTIL_TraceLine( pPlayer->EyePosition(), pPlayer->EyePosition() + fwd * 2048.0f, MASK_SOLID, pPlayer, COLLISION_GROUP_NONE, &tr );
    endpos = tr.endpos;

    if ( tr.m_pEnt && !tr.m_pEnt->IsWorld() )
        return tr.m_pEnt;

    return nullptr;
}

CON_COMMAND( zm_bot_hint_add, "Add a bot hint. Usage: zm_bot_hint_add <touch|use|break|carry|move|defend> [order] [wait] [carry entity name]. Uses aimed entity or your position." )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    CBasePlayer* pPlayer = UTIL_GetCommandClient();
    if ( !pPlayer )
    {
        Msg( "Must be used in-game.\n" );
        return;
    }

    if ( args.ArgC() < 2 )
    {
        Msg( "Usage: zm_bot_hint_add <touch|use|break|carry|move|defend> [order] [wait] [carry entity name]\n" );
        return;
    }

    auto* pGoal = new ZMBotGoal_t;
    pGoal->type = ZMBotGoalTypeFromString( args.Arg( 1 ) );
    pGoal->depth = args.ArgC() > 2 ? atoi( args.Arg( 2 ) ) : g_ZMBotMapKnowledge.GetGoalCount();
    pGoal->flWaitTime = args.ArgC() > 3 ? atof( args.Arg( 3 ) ) : 0.0f;
    if ( args.ArgC() > 4 )
        Q_strncpy( pGoal->szCarryName, args.Arg( 4 ), sizeof( pGoal->szCarryName ) );

    pGoal->vecPos = pPlayer->GetAbsOrigin();

    if ( pGoal->type != BOTGOAL_MOVE && pGoal->type != BOTGOAL_DEFEND )
    {
        Vector endpos;
        CBaseEntity* pEnt = GetAimedEntity( pPlayer, endpos );
        if ( pEnt )
        {
            if ( !pEnt->GetEntityName() || !*STRING( pEnt->GetEntityName() ) )
            {
                Msg( "Aimed entity (%s) has no name, can't be saved. Using position instead.\n", pEnt->GetClassname() );
                pGoal->vecPos = endpos;
            }
            else
            {
                pGoal->hEnt.Set( pEnt );
                pGoal->bHasEntity = true;
                pGoal->vecPos = pEnt->WorldSpaceCenter();
                Q_strncpy( pGoal->szEntName, STRING( pEnt->GetEntityName() ), sizeof( pGoal->szEntName ) );
            }
        }
        else
        {
            pGoal->vecPos = endpos;
        }
    }

    g_ZMBotMapKnowledge.AddHint( pGoal );

    Msg( "Added %s hint #%i (order %i) '%s'. Use zm_bot_hint_save to save.\n",
        ZMBotGoalTypeToString( pGoal->type ), g_ZMBotMapKnowledge.GetGoalCount() - 1, pGoal->depth, pGoal->szEntName );
}

CON_COMMAND( zm_bot_hint_save, "Save bot hints to maps/<map>.zmbot" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    g_ZMBotMapKnowledge.SaveHints();
}

CON_COMMAND( zm_bot_hint_clear, "Remove all bot hints (not saved until zm_bot_hint_save)." )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    g_ZMBotMapKnowledge.ClearHints();
}

CON_COMMAND( zm_bot_navinfo, "Debug: print nav areas around a point. Usage: zm_bot_navinfo x y z [radius]" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    if ( args.ArgC() < 4 || !TheNavMesh )
        return;

    Vector pos( atof( args.Arg( 1 ) ), atof( args.Arg( 2 ) ), atof( args.Arg( 3 ) ) );
    float radius = args.ArgC() > 4 ? atof( args.Arg( 4 ) ) : 200.0f;

    auto func = [&]( CNavArea* pArea )
    {
        const Vector& c = pArea->GetCenter();
        Msg( "[NAV] area %u center (%.0f %.0f %.0f) size %.0fx%.0f water:%i blocked:%i ladders up:%i down:%i\n",
            pArea->GetID(), c.x, c.y, c.z, pArea->GetSizeX(), pArea->GetSizeY(), pArea->IsUnderwater() ? 1 : 0,
            pArea->IsBlocked( TEAM_ANY ) ? 1 : 0,
            pArea->GetLadders( CNavLadder::LADDER_UP )->Count(), pArea->GetLadders( CNavLadder::LADDER_DOWN )->Count() );

        for ( int d = 0; d < NUM_DIRECTIONS; d++ )
        {
            for ( int i = 0; i < pArea->GetAdjacentCount( (NavDirType)d ); i++ )
            {
                CNavArea* pAdj = pArea->GetAdjacentArea( (NavDirType)d, i );
                if ( pAdj )
                    Msg( "        -> %u (%.0f %.0f %.0f)\n", pAdj->GetID(), pAdj->GetCenter().x, pAdj->GetCenter().y, pAdj->GetCenter().z );
            }
        }
        return true;
    };

    TheNavMesh->ForAllAreasInRadius( func, pos, radius );
}

//
// Debug: can survivors get from A to B?
//
#include "npcr_path.h"
#include "zmr_bot_pathcost.h"

class CZMBotDebugLadderPathCost : public NPCR::CPathCostGroundOnly
{
public:
    using NPCR::CPathCostGroundOnly::operator();

    virtual float operator()( CNavArea* area, CNavArea* fromArea, const CNavLadder* ladder, const CFuncElevator* elevator, float length ) const override
    {
        if ( !fromArea )
            return 0.0f;
        if ( area->IsBlocked( TEAM_ANY ) )
            return PATHCOST_INVALID;
        if ( ladder )
            return fromArea->GetCostSoFar() + ladder->m_length;

        Vector a, b;
        ComputePortalPoints( fromArea, area, a, b );
        if ( b.z - a.z > 64.0f ) // Crouch jump height.
            return PATHCOST_INVALID;

        return fromArea->GetCostSoFar() + length;
    }
};

static void ZMBot_TestPath( const Vector& vecStart, const Vector& vecGoal )
{
    CNavArea* pStart = TheNavMesh->GetNearestNavArea( vecStart, true, 256.0f, false, false );
    CNavArea* pGoal = TheNavMesh->GetNearestNavArea( vecGoal, true, 256.0f, false, false );

    NPCR::CBaseNavPath path;

    CZMBotSurvivorPathCost survivorCost;
    survivorCost.SetStartPos( vecStart, pStart );
    survivorCost.SetGoalPos( vecGoal, pGoal );
    bool bSurvivor = path.Compute( vecStart, vecGoal, pStart, pGoal, survivorCost );

    NPCR::CPathCostGroundOnly groundCost;
    groundCost.SetStartPos( vecStart, pStart );
    groundCost.SetGoalPos( vecGoal, pGoal );
    bool bGround = path.Compute( vecStart, vecGoal, pStart, pGoal, groundCost );

    CZMBotDebugLadderPathCost ladderCost;
    ladderCost.SetStartPos( vecStart, pStart );
    ladderCost.SetGoalPos( vecGoal, pGoal );
    bool bLadder = path.Compute( vecStart, vecGoal, pStart, pGoal, ladderCost );

    Msg( "[PATHTEST] (%.0f %.0f %.0f) -> (%.0f %.0f %.0f): survivor %i, ground %i, ladders+jumps %i\n",
        vecStart.x, vecStart.y, vecStart.z, vecGoal.x, vecGoal.y, vecGoal.z, bSurvivor, bGround, bLadder );
}

CON_COMMAND( zm_bot_pathtest, "Debug: zm_bot_pathtest sx sy sz gx gy gz" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() || args.ArgC() < 7 || !TheNavMesh )
        return;

    Vector s( atof( args.Arg( 1 ) ), atof( args.Arg( 2 ) ), atof( args.Arg( 3 ) ) );
    Vector g( atof( args.Arg( 4 ) ), atof( args.Arg( 5 ) ), atof( args.Arg( 6 ) ) );
    ZMBot_TestPath( s, g );
    ZMBot_TestPath( g, s );
}

CON_COMMAND( zm_bot_tracetest, "Debug: player hull trace. zm_bot_tracetest sx sy sz ex ey ez" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() || args.ArgC() < 7 )
        return;

    Vector s( atof( args.Arg( 1 ) ), atof( args.Arg( 2 ) ), atof( args.Arg( 3 ) ) );
    Vector e( atof( args.Arg( 4 ) ), atof( args.Arg( 5 ) ), atof( args.Arg( 6 ) ) );

    for ( int i = 0; i < 4; i++ )
    {
        float zoff = i * 18.0f; // Feet, step, waist, crouch-jump height.
        trace_t tr;
        UTIL_TraceHull( s + Vector( 0, 0, zoff ), e + Vector( 0, 0, zoff ), Vector( -16, -16, 0 ), Vector( 16, 16, 36 ), MASK_PLAYERSOLID, nullptr, COLLISION_GROUP_PLAYER_MOVEMENT, &tr );
        Msg( "[TRACE] zoff %.0f: frac %.2f end (%.0f %.0f %.0f) normal (%.2f %.2f %.2f) ent %s '%s' startsolid %i\n",
            zoff, tr.fraction, tr.endpos.x, tr.endpos.y, tr.endpos.z, tr.plane.normal.x, tr.plane.normal.y, tr.plane.normal.z,
            tr.m_pEnt ? tr.m_pEnt->GetClassname() : "none", tr.m_pEnt ? STRING( tr.m_pEnt->GetEntityName() ) : "", tr.startsolid ? 1 : 0 );
    }
}

void CZMBotMapKnowledge::ReportBadLink( const CNavArea* pFrom, const CNavArea* pTo )
{
    if ( !pFrom || !pTo || pFrom == pTo )
        return;

    FOR_EACH_VEC( m_BadLinks, i )
    {
        if ( m_BadLinks[i].from == pFrom->GetID() && m_BadLinks[i].to == pTo->GetID() )
        {
            ++m_BadLinks[i].nReports;
            return;
        }
    }

    ZMBotBadLink_t link;
    link.from = pFrom->GetID();
    link.to = pTo->GetID();
    link.nReports = 1;
    m_BadLinks.AddToTail( link );

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] Learned bad nav link %u -> %u (%i known)\n", link.from, link.to, m_BadLinks.Count() );
}

bool CZMBotMapKnowledge::IsLinkBad( const CNavArea* pFrom, const CNavArea* pTo ) const
{
    if ( !pFrom || !pTo )
        return false;

    unsigned int from = pFrom->GetID();
    unsigned int to = pTo->GetID();

    FOR_EACH_VEC( m_BadLinks, i )
    {
        if ( m_BadLinks[i].from == from && m_BadLinks[i].to == to )
            return true;
    }

    return false;
}

void CZMBotMapKnowledge::ClaimGoal( ZMBotGoal_t* pGoal, CZMPlayerBot* pBot )
{
    if ( !pGoal || !pBot )
        return;

    pGoal->iClaimBot = pBot->entindex();
    pGoal->flClaimExpire = gpGlobals->curtime + 3.0f;
}

bool CZMBotMapKnowledge::IsCarryObjectAssigned( CBaseEntity* pEnt, const ZMBotGoal_t* pExcept ) const
{
    // Only goals earlier in the list count, so exactly one of the duplicates keeps it.
    FOR_EACH_VEC( m_Goals, i )
    {
        if ( m_Goals[i] == pExcept )
            return false;

        // Done / disabled goals don't hold on to objects. (eg. two triggers with the same name, both get disabled)
        CBaseEntity* pTrigger = m_Goals[i]->hEnt.Get();
        bool bInactive = m_Goals[i]->bDone || ( m_Goals[i]->bHasEntity && !pTrigger ) || ( pTrigger && ZMBotUtil::IsTriggerDisabled( pTrigger ) );

        if ( m_Goals[i]->type == BOTGOAL_CARRY && m_Goals[i]->hCarryEnt.Get() == pEnt && !bInactive )
            return true;
    }

    return false;
}
