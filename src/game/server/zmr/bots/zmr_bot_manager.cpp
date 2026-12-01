#include "cbase.h"

#include "npcs/zmr_playerbot.h"
#include "zmr_gamerules.h"
#include "zmr_player.h"

#include "zmr_bot_cvars.h"
#include "zmr_bot_dangermap.h"
#include "zmr_bot_manager.h"
#include "zmr_bot_mapknowledge.h"
#include "zmr_bot_squad.h"
#include "zmr_bot_weapons.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

CZMBotManager g_ZMBotManager;

static const char* g_szBotNames[] = {
    "Bot Alice",
    "Bot Boris",
    "Bot Celina",
    "Bot Dante",
    "Bot Ewa",
    "Bot Felix",
    "Bot Greta",
    "Bot Hugo",
    "Bot Iga",
    "Bot Jonas",
    "Bot Kira",
    "Bot Leon",
    "Bot Maja",
    "Bot Nikola",
    "Bot Olek",
    "Bot Pola",
};

CZMBotManager::CZMBotManager() : CAutoGameSystemPerFrame( "CZMBotManager" )
{
    m_flNextQuotaCheck = 0.0f;
    m_iNameIndex = 0;
    m_flStatsStart = 0.0f;
    m_bWasRoundEnd = false;
}

void CZMBotManager::ResetStats()
{
    m_Stats = ZMBotStats_t();
    m_flStatsStart = gpGlobals->curtime;
}

void CZMBotManager::PrintStats() const
{
    if ( !zm_bot_stats.GetBool() )
        return;

    Msg( "[ZMBot] stats: time %.0fs, difficulty %i, bots %i, deaths %i, damage taken %.0f (%i hits), shots %i\n",
        gpGlobals->curtime - m_flStatsStart, ZMBots::GetDifficulty(), GetNumBots(),
        m_Stats.nDeaths, m_Stats.flDamageTaken, m_Stats.nHurtEvents, m_Stats.nShots );
}

void CZMBotManager::LevelInitPostEntity()
{
    m_flNextQuotaCheck = gpGlobals->curtime + 5.0f; // Give real players time to connect.

    m_bWasRoundEnd = false;
    ResetStats();
    g_ZMBotDangerMap.Reset();

    ZMBotWeapons::Load();

    g_ZMBotMapKnowledge.OnLevelInit();
}

void CZMBotManager::LevelShutdownPreEntity()
{
    g_ZMBotMapKnowledge.OnLevelShutdown();
    g_ZMBotSquad.Reset();
    g_ZMBotDangerMap.Reset();
}

void CZMBotManager::FrameUpdatePostEntityThink()
{
    if ( gpGlobals->curtime >= m_flNextQuotaCheck )
    {
        m_flNextQuotaCheck = gpGlobals->curtime + 1.0f;
        UpdateQuota();
    }

    g_ZMBotMapKnowledge.Update();
    g_ZMBotSquad.Update();
    g_ZMBotDangerMap.Update();

    // Round boundaries for the stats.
    CZMRules* pRules = ZMRules();
    bool bRoundEnd = pRules && pRules->IsInRoundEnd();
    if ( bRoundEnd && !m_bWasRoundEnd )
        PrintStats();
    else if ( !bRoundEnd && m_bWasRoundEnd )
    {
        // New round. Old dangers mean nothing now.
        ResetStats();
        g_ZMBotDangerMap.Reset();
    }
    m_bWasRoundEnd = bRoundEnd;
}

bool CZMBotManager::CanBeChosenAsZM( CZMPlayer* pPlayer )
{
    if ( !pPlayer )
        return false;

    // Bots only know how to play as survivors.
    return !pPlayer->IsBot();
}

int CZMBotManager::GetNumRealPlayers()
{
    int num = 0;
    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pPlayer = UTIL_PlayerByIndex( i );
        if ( !pPlayer || pPlayer->IsBot() || pPlayer->IsHLTV() )
            continue;

        if ( !pPlayer->IsConnected() )
            continue;

        ++num;
    }

    return num;
}

int CZMBotManager::GetNumBots()
{
    int num = 0;
    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pPlayer = UTIL_PlayerByIndex( i );
        if ( pPlayer && pPlayer->IsBot() && dynamic_cast<CZMPlayerBot*>( pPlayer ) )
            ++num;
    }

    return num;
}

const char* CZMBotManager::GetNextBotName()
{
    // Find a name nobody is using.
    for ( int tries = 0; tries < ARRAYSIZE( g_szBotNames ); tries++ )
    {
        const char* name = g_szBotNames[m_iNameIndex];
        m_iNameIndex = ( m_iNameIndex + 1 ) % ARRAYSIZE( g_szBotNames );

        bool bTaken = false;
        for ( int i = 1; i <= gpGlobals->maxClients; i++ )
        {
            auto* pPlayer = UTIL_PlayerByIndex( i );
            if ( pPlayer && Q_stricmp( pPlayer->GetPlayerName(), name ) == 0 )
            {
                bTaken = true;
                break;
            }
        }

        if ( !bTaken )
            return name;
    }

    return g_szBotNames[0];
}

CZMPlayerBot* CZMBotManager::AddBot( const char* name, int team )
{
    if ( !name || !*name )
        name = GetNextBotName();

    auto* pPlayer = CZMPlayerBot::CreateZMBot( name );
    auto* pBot = dynamic_cast<CZMPlayerBot*>( pPlayer );
    if ( !pBot )
        return nullptr;

    CZMRules* pRules = ZMRules();

    if ( team == -1 )
    {
        team = ( zm_bot_latejoin.GetBool() && pRules && !pRules->IsInRoundEnd() ) ? ZMTEAM_HUMAN : ZMTEAM_SPECTATOR;
    }

    // Bots only know how to play as survivors.
    if ( team == ZMTEAM_ZM )
        team = ZMTEAM_HUMAN;

    if ( pBot->GetTeamNumber() != team )
    {
        pBot->ChangeTeam( team );
    }

    if ( ZMBots::IsDebugging() )
        Msg( "[ZMBot] Added bot '%s' to team %i\n", name, team );

    return pBot;
}

bool CZMBotManager::KickBot( CZMPlayerBot* pBot )
{
    if ( !pBot )
        return false;

    int userid = pBot->GetUserID();
    if ( userid == -1 )
        return false;

    engine->ServerCommand( UTIL_VarArgs( "kickid %i\n", userid ) );
    return true;
}

int CZMBotManager::KickAllBots()
{
    int num = 0;
    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pBot = dynamic_cast<CZMPlayerBot*>( UTIL_PlayerByIndex( i ) );
        if ( pBot && KickBot( pBot ) )
            ++num;
    }

    return num;
}

CZMPlayerBot* CZMBotManager::FindBotToKick() const
{
    // Prefer bots that aren't playing right now.
    CZMPlayerBot* pBest = nullptr;
    int bestScore = -1;

    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pBot = dynamic_cast<CZMPlayerBot*>( UTIL_PlayerByIndex( i ) );
        if ( !pBot )
            continue;

        int score = 0;
        if ( !pBot->IsAlive() || pBot->IsObserver() )
            score = 2;
        else if ( !pBot->IsZM() )
            score = 1;

        if ( score > bestScore )
        {
            bestScore = score;
            pBest = pBot;
        }
    }

    return pBest;
}

void CZMBotManager::UpdateQuota()
{
    int quota = zm_bot_quota.GetInt();
    int numReal = GetNumRealPlayers();
    int numBots = GetNumBots();

    // Nobody to play with, don't waste CPU.
    if ( numReal <= 0 && !zm_bot_quota_keep_empty.GetBool() )
    {
        if ( numBots > 0 && quota > 0 )
        {
            KickBot( FindBotToKick() );
        }
        return;
    }

    if ( quota <= 0 )
        return;

    int wanted = quota;
    if ( FStrEq( zm_bot_quota_mode.GetString(), "fill" ) )
    {
        wanted = MAX( 0, quota - numReal );
    }

    wanted = MIN( wanted, gpGlobals->maxClients - numReal - 1 ); // Always leave a slot open.

    // Add / remove one bot at a time to avoid spikes.
    if ( numBots < wanted )
    {
        AddBot();
    }
    else if ( numBots > wanted )
    {
        KickBot( FindBotToKick() );
    }
}

//
// Commands
//
CON_COMMAND( zm_bot_add, "Add survivor bot(s). Usage: zm_bot_add [count] [name]" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    int count = args.ArgC() > 1 ? atoi( args.Arg( 1 ) ) : 1;
    count = clamp( count, 1, 32 );

    const char* name = args.ArgC() > 2 ? args.Arg( 2 ) : nullptr;

    for ( int i = 0; i < count; i++ )
    {
        g_ZMBotManager.AddBot( ( count == 1 ) ? name : nullptr );
    }
}

CON_COMMAND( zm_bot_kick, "Kick bots. Usage: zm_bot_kick [all|name]" )
{
    if ( !UTIL_IsCommandIssuedByServerAdmin() )
        return;

    const char* target = args.ArgC() > 1 ? args.Arg( 1 ) : "all";

    if ( FStrEq( target, "all" ) )
    {
        // Don't let the quota immediately re-add them.
        zm_bot_quota.SetValue( 0 );

        int num = g_ZMBotManager.KickAllBots();
        Msg( "Kicked %i bots.\n", num );
        return;
    }

    for ( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        auto* pBot = dynamic_cast<CZMPlayerBot*>( UTIL_PlayerByIndex( i ) );
        if ( pBot && Q_stristr( pBot->GetPlayerName(), target ) )
        {
            g_ZMBotManager.KickBot( pBot );
        }
    }
}
