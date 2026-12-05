# Survivor bots

Bots live entirely on the server (`server.dll` / `server.so`). They add no networked variables, so players connect with the regular client.

## Quick start (server)

```
zm_bot_quota 4          // bots fill the game up to 4 players (real players + bots)
zm_bot_difficulty 1     // 0 easy, 1 normal, 2 hard, 3 expert
```

When a single player joins, they become the Zombie Master and the bots play survivors. When no real player is left, the bots are kicked (`zm_bot_quota_keep_empty 1` changes that).

The map needs a `.nav` file. Official maps have one, navs for custom maps are in the `zmr-map-configs` repository (`custom/navs`). Without a nav mesh the bots only stand still and shoot.

## Cvars

| Cvar | Default | Description |
|---|---|---|
| `zm_bot_quota` | 0 | Target number of players (bots fill the rest). 0 = disabled |
| `zm_bot_quota_mode` | fill | `fill`: bots + players = quota; `fixed`: always as many bots as the quota |
| `zm_bot_quota_keep_empty` | 0 | Keep the bots on an empty server |
| `zm_bot_difficulty` | 1 | Accuracy, reaction time, headshots and the behaviours listed below |
| `zm_bot_objectives` | 1 | Bots complete map objectives |
| `zm_bot_loot` | 1 | Bots pick up weapons and ammo |
| `zm_bot_latejoin` | 1 | A bot added mid-round spawns as a survivor right away |
| `zm_bot_personality` | 1 | Every new bot gets a random personality (aggression, caution). 0 = all bots behave the same |
| `zm_bot_stats` | 0 | 1 = print `[ZMBot] stats:` at the end of the round (time, deaths, damage taken, shots), useful for comparing AI changes |
| `zm_bot_debug` | 0 | 1 = log decisions, 2 = draw goals, paths and status above the bot, 3 = also draw the danger map |

## Admin commands

- `zm_bot_add [count] [name]`: add bots.
- `zm_bot_kick [all|name]`: kick bots (`all` also sets the quota to 0).
- `zm_bot_goals`: print the goals found on the map.
- `zm_bot_goals_rebuild`: rebuild the goals.
- `zm_bot_hint_add <touch|use|break|carry|move|defend> [order] [wait_s] [item_name]`: add a hint for the entity you are aiming at, or for your position.
- `zm_bot_hint_save` / `zm_bot_hint_clear`: save the hints to `maps/<map>.zmbot` / remove them.
- Existing NPCR commands still work: `bot_teleport`, `bot_goto_selected`, `npcr_debug_schedules 1`.
- Diagnostics: `zm_bot_navinfo x y z [r]` (nav areas and connections), `zm_bot_pathtest sx sy sz gx gy gz` (reachability with and without ladders), `zm_bot_tracetest ...` (player hull collisions). The cvar `zm_bot_debug_exec "cmd,arg,arg@cmd2,..."` runs them after the map loads, which helps on a server without a console.

## How bots find objectives

1. **Entity I/O graph.** Starting at `func_win` (input `Win`), bots walk back through `OnTrigger`/`OnPressed`/`OnStartTouch`... connections, through `logic_relay`, `math_counter` and so on. Whatever a player can do becomes a goal: triggers (touch), buttons and doors (`+use`), breakables (break), and triggers with a `filter_activator_name` that points to a prop (carry the item there).
2. **`maps/<map>.zmobj`.** Entities the objectives HUD reacts to get priority.
3. **Order.** Depth in the graph means distance from winning. A bot picks an available goal (enabled, not locked, not done) closest to winning, and on a tie the one closest on the map.
4. **No goals.** Bots explore nav areas they haven't visited.
5. **Leader.** If there is a real survivor on the map, the bots escort them. If not, the best bot becomes the leader, runs the objective and waits for the others when the group spreads out too much.

## Hint file `maps/<map>.zmbot`

For maps with unusual logic. It can also go in `custom/<something>/maps/`.

```
"BotHints"
{
    "settings"
    {
        "disable_auto"  "0"     // 1 = use only the goals below
    }
    "goal"
    {
        "type"    "carry"
        "entity"  "battery_trigger_3"
        "carry"   "battery"
        "order"   "3"           // lower = closer to winning (picked first when available)
    }
    "goal"
    {
        "type"    "defend"
        "pos"     "512 -128 64"
        "wait"    "30"
        "order"   "1"
    }
}
```

## Robust against map problems

- Partial paths (the goal can't be reached) are rejected.
- Bad nav connections (a bot got stuck on them for good) are remembered until the map ends and avoided.
- Obstacles: crates get broken, movable props get pushed aside. Bots never shoot explosive barrels.
- A stuck bot tries a crouch jump, but only if there is no drop in front of it.
- With no human survivor, every bot takes a different objective goal, and every goal gets a different item.

## Combat

- A bot that takes damage from a zombie remembers the attacker and turns towards it, even if it came from behind.
- Threat score: time to contact, a bonus for "just hit me", finishing off wounded zombies. During an attack the bot switches to a clearly more dangerous target.
- Long or close range attack depending on how many zombies are close.
- Tactical retreat (`zmr_bot_tactics`): 12 directions scored by distance from zombies, dead ends, distance to the team and the danger map. Bots keep their distance from the Hulk (250u) and the Immolator (300u), and more so on low health.

## Teamwork

- **Spread fire:** the threat score drops by 150 for every other bot already aiming at that zombie (max 3), unless the zombie is closer than 120u.
- **Help a teammate:** a survivor with 2 or more zombies in melee range, or with low health and zombies nearby, is "in trouble". Zombies near them get +400 threat for bots within 900u.
- **Sectors:** when the team follows the leader and nobody is fighting, followers look in different directions. The first one watches the back, the rest split the circle around the leader.
- **Spacing:** followers stop 128 to 224u from the leader instead of all in the same spot.

## Danger map

Every nav area has a danger value (0 to 12) that halves about every 20 s and is reset when the round restarts. It grows when a survivor sees a zombie there (+1 per second), when a bot takes damage (up to +3) and when a bot dies (+10). Burning areas (`env_fire`) are tracked separately.

- Path cost goes up to about 2.2x in dangerous areas and 8x in burning ones. It never blocks an area completely, so objectives can't get stuck.
- Retreats avoid dangerous and burning areas.
- Bots without an assigned sector (the leader, a bot without a leader) look more often towards the neighbouring area with the most danger.
- `zm_bot_debug 3` draws the values above areas with danger 1 or more.

## Weapons and grenades

- How each weapon is used (type, optimal and maximum range, whether to stand still to shoot, effectiveness against groups, priority) is a table in `bots/zmr_bot_weapons.cpp`. It can be overridden with `scripts/zmbot_weapons.txt` (format described in `zmr_bot_weapons.h`), only the changed fields are needed.
- A bot picks the weapon for the range and the number of zombies around it (3 or more within 300u favour shotguns and automatics) and switches during a fight if another one is clearly better. When looting it prefers better weapons (`priority`).
- On difficulty 1 and up a bot throws a molotov or a pipebomb at a group of 3 or more zombies 300 to 700u away, if no teammate is near the target (12 s cooldown).

## Difficulty and personality

Besides accuracy and reaction time, `zm_bot_difficulty` (0 to 3) scales:

| Behaviour | easy | expert |
|---|---|---|
| Look for a more dangerous target | every 0.6 s | every 0.2 s |
| Turn to the attacker after a hit | 60% chance | always |
| Tactical retreat (instead of backing up in a straight line) | 50% of the time | always |
| Spread fire (penalty for a target others already shoot at) | 30% | 100% |
| Help a teammate (threat bonus) | 50% | 100% |
| Weapon switch in combat | every 3 s | every 1 s |
| Grenade target spread | disabled (normal ±57u, hard ±33u) | ±10u |

Every new bot rolls **aggression** and **caution** (0 to 1, `zm_bot_personality 1`):
- **Aggression:** optimal fighting distance x1.15 to x0.85 and grenade cooldown 16 s to 8 s.
- **Caution:** "low health" threshold 25% to 50% and retreat distance x0.8 to x1.25 (still no further than 80% of the weapon range).

With `zm_bot_debug 1` a bot prints its personality when it spawns.

## Testing

- `zm_bot_stats 1` prints a summary at the end of every round.
- The engine hibernates when there is no real client (bots don't count). For bot-only games enable SourceTV (`+tv_enable 1`) and `zm_bot_quota_keep_empty 1`.

## Files

- `src/game/server/zmr/bots/`: quota and commands (`zmr_bot_manager`), map knowledge (`zmr_bot_mapknowledge`), team and leader (`zmr_bot_squad`), danger map, tactics, weapon profiles, cvars.
- `src/game/server/zmr/npcs/sched/zmr_survivor_objective.*`: autonomy (objectives, loot, exploration, getting unstuck).
- `src/game/server/zmr/npcs/sched/zmr_survivor_throw.*`: grenade throwing.
- Changed: `zmr_playerbot.*` (target selection, difficulty-based aiming, friendly fire, carrying items, damage reaction), `zmr_survivor_combat/follow/attack_*`, `zmr_gamerules.cpp` (a bot is never picked as the ZM), `npcr_player.*` (jump button).
