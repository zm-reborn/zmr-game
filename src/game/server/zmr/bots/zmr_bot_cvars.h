#pragma once

//
// Shared console variables for ZMR bots.
//

extern ConVar zm_bot_quota;
extern ConVar zm_bot_quota_mode;
extern ConVar zm_bot_quota_keep_empty;
extern ConVar zm_bot_difficulty;
extern ConVar zm_bot_debug;
extern ConVar zm_bot_objectives;
extern ConVar zm_bot_loot;
extern ConVar zm_bot_latejoin;
extern ConVar zm_bot_stats;
extern ConVar zm_bot_personality;

namespace ZMBots
{
    // 0 = easy, 1 = normal, 2 = hard, 3 = expert
    int GetDifficulty();

    // Returns a value interpolated by difficulty. (easy -> expert)
    float DifficultyLerp( float easy, float expert );

    bool IsDebugging( int level = 1 );
}
