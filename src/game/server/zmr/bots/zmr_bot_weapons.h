#pragma once

//
// How survivor bots use each weapon.
// Built-in defaults can be overridden/extended in scripts/zmbot_weapons.txt:
//
// "ZMBotWeapons"
// {
//     "rifle"   // classname without 'weapon_zm_' / 'weapon_'
//     {
//         "type"          "longrange"     // closerange, longrange, melee, throwable
//         "optimal"       "768"           // distance we try to shoot from
//         "max"           "1024"          // won't shoot further than this
//         "stop_to_shoot" "1"             // must stand still to fire accurately
//         "crowd"         "0"             // 0-5, how good against groups
//         "priority"      "7"             // 0-10, higher is preferred (and looted first)
//     }
// }
//

#include "npcs/zmr_playerbot.h"

struct ZMBotWeaponProfile_t
{
    ZMBotWeaponTypeRange_t type;
    float flOptimalDist;
    float flMaxDist;
    bool bStopToShoot;
    int iCrowd;
    int iPriority;
};

namespace ZMBotWeapons
{
    // Loads built-in defaults and then the script file on top of them.
    void Load();

    // Classname can be with or without the 'weapon_zm_' prefix. Null if we know nothing about the weapon.
    const ZMBotWeaponProfile_t* Find( const char* classname );
}
