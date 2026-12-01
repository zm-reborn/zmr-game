#include "cbase.h"

#include "zmr_bot_cvars.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

ConVar zm_bot_quota( "zm_bot_quota", "0", FCVAR_NOTIFY, "Bots fill the server until this many survivors + ZM are in game. 0 = disabled." );
ConVar zm_bot_quota_mode( "zm_bot_quota_mode", "fill", FCVAR_NOTIFY, "fill = bots + real players = quota, fixed = always quota bots." );
ConVar zm_bot_quota_keep_empty( "zm_bot_quota_keep_empty", "0", FCVAR_NOTIFY, "Keep bots in an empty server (no real players)." );
ConVar zm_bot_difficulty( "zm_bot_difficulty", "1", FCVAR_NOTIFY, "0 = easy, 1 = normal, 2 = hard, 3 = expert", true, 0.0f, true, 3.0f );
ConVar zm_bot_debug( "zm_bot_debug", "0", 0, "1 = log decisions, 2 = + draw goals/paths, 3 = + draw everything" );
ConVar zm_bot_objectives( "zm_bot_objectives", "1", FCVAR_NOTIFY, "Do survivor bots try to complete map objectives?" );
ConVar zm_bot_loot( "zm_bot_loot", "1", FCVAR_NOTIFY, "Do survivor bots pick up weapons and ammo?" );
ConVar zm_bot_latejoin( "zm_bot_latejoin", "1", FCVAR_NOTIFY, "Quota bots added mid-round are spawned as survivors immediately." );

ConVar zm_bot_stats( "zm_bot_stats", "0", 0, "Print survivor bot statistics (deaths, damage taken, shots) at the end of each round." );

ConVar zm_bot_personality( "zm_bot_personality", "1", FCVAR_NOTIFY, "Give each new bot a random personality (aggression, caution). 0 = all bots behave the same." );

int ZMBots::GetDifficulty()
{
    return clamp( zm_bot_difficulty.GetInt(), 0, 3 );
}

float ZMBots::DifficultyLerp( float easy, float expert )
{
    return easy + ( expert - easy ) * ( GetDifficulty() / 3.0f );
}

bool ZMBots::IsDebugging( int level )
{
    return zm_bot_debug.GetInt() >= level;
}
