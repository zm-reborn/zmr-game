#pragma once

class CZMPlayerBot;

//
// Movement helpers shared by the survivor bot schedules.
//
namespace ZMBotTactics
{
    // How far we want to stay from this enemy before backing off. (Units)
    // Slow and dangerous zombies (hulk, immolator) are kited from further away.
    float GetKeepAwayRange( CZMPlayerBot* pBot, CBaseEntity* pEnemy, bool bMelee );

    // Finds a spot roughly flDist units away that is further from the nearby zombies than we are,
    // isn't a dead end and keeps us close to the rest of the squad.
    // Returns false if nothing reasonable was found. (Caller should fall back to a straight line.)
    bool FindRetreatPos( CZMPlayerBot* pBot, CBaseEntity* pMainThreat, float flDist, Vector& vecOut );
}
