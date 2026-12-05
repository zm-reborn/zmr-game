#pragma once

#include "nav_area.h"
#include "npcr_path_cost.h"
#include "zmr_bot_dangermap.h"
#include "zmr_bot_mapknowledge.h"

//
// Path cost for survivor bots.
// Like ground only, but avoids big drops (fall damage, dead ends) and water.
//
class CZMBotSurvivorPathCost : public NPCR::CPathCostGroundOnly
{
public:
    typedef NPCR::CPathCostGroundOnly BaseClass;

    CZMBotSurvivorPathCost()
    {
        SetMaxHeightChange( 20.0f );
    }

    // Keep the AI graph overload visible.
    using BaseClass::operator();

    virtual float operator()( CNavArea* area, CNavArea* fromArea, const CNavLadder* ladder, const CFuncElevator* elevator, float length ) const override
    {
        float cost = BaseClass::operator()( area, fromArea, ladder, elevator, length );
        if ( cost < 0.0f || !fromArea )
            return cost;

        // Bots got stuck here before. (bad nav mesh)
        if ( g_ZMBotMapKnowledge.IsLinkBad( fromArea, area ) )
            return PATHCOST_INVALID;

        float costSoFar = fromArea->GetCostSoFar();
        float extra = cost - costSoFar; // Cost of this step alone.

        Vector fromClosest, toClosest;
        ComputePortalPoints( fromArea, area, fromClosest, toClosest );
        float drop = fromClosest.z - toClosest.z;

        // Too high, we'd get hurt or end up somewhere we can't get out of.
        if ( drop > 200.0f )
            return PATHCOST_INVALID;

        if ( drop > 64.0f )
            extra *= 3.0f;

        // Swimming is slow and often a dead end.
        if ( area->IsUnderwater() )
            extra *= 5.0f;

        // Places where we've seen zombies or lost friends. Up to about twice as expensive, so it never blocks a mission.
        float danger = g_ZMBotDangerMap.GetDanger( area );
        if ( danger > 0.0f )
            extra *= 1.0f + MIN( danger, CZMBotDangerMap::MAX_DANGER ) * 0.1f;

        // Don't walk through the flames.
        if ( g_ZMBotDangerMap.IsOnFire( area ) )
            extra *= 8.0f;

        return costSoFar + extra;
    }
};
