#include "cbase.h"
#include "filesystem.h"
#include "utldict.h"

#include "zmr_bot_cvars.h"
#include "zmr_bot_weapons.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

#define ZMBOT_WEAPONS_FILE "scripts/zmbot_weapons.txt"

static CUtlDict<ZMBotWeaponProfile_t, int>& GetProfiles()
{
    static CUtlDict<ZMBotWeaponProfile_t, int> s_Profiles;
    return s_Profiles;
}

static bool s_bLoaded = false;

// 'weapon_zm_rifle' -> 'rifle', 'weapon_shotgun' -> 'shotgun'
static const char* SkipPrefix( const char* classname )
{
    if ( Q_strncmp( classname, "weapon_zm_", sizeof( "weapon_zm_" ) - 1 ) == 0 )
        return classname + sizeof( "weapon_zm_" ) - 1;
    if ( Q_strncmp( classname, "weapon_", sizeof( "weapon_" ) - 1 ) == 0 )
        return classname + sizeof( "weapon_" ) - 1;
    return classname;
}

static void AddProfile( const char* name, ZMBotWeaponTypeRange_t type, float optimal, float max, bool stop, int crowd, int priority )
{
    ZMBotWeaponProfile_t p;
    p.type = type;
    p.flOptimalDist = optimal;
    p.flMaxDist = max;
    p.bStopToShoot = stop;
    p.iCrowd = crowd;
    p.iPriority = priority;

    GetProfiles().Insert( name, p );
}

static ZMBotWeaponTypeRange_t ParseType( const char* str, ZMBotWeaponTypeRange_t def )
{
    if ( FStrEq( str, "closerange" ) ) return BOTWEPRANGE_CLOSERANGE;
    if ( FStrEq( str, "longrange" ) ) return BOTWEPRANGE_LONGRANGE;
    if ( FStrEq( str, "melee" ) ) return BOTWEPRANGE_MELEE;
    if ( FStrEq( str, "throwable" ) ) return BOTWEPRANGE_THROWABLE;
    return def;
}

static void LoadDefaults()
{
    // clang-format off
    //                       name                type                    optimal max   stop   crowd prio
    AddProfile( "mac10",            BOTWEPRANGE_CLOSERANGE, 200.0f, 512.0f, false, 4, 5 );
    AddProfile( "shotgun",          BOTWEPRANGE_CLOSERANGE, 100.0f, 256.0f, false, 5, 6 );
    AddProfile( "shotgun_sporting", BOTWEPRANGE_CLOSERANGE, 150.0f, 400.0f, false, 4, 5 );
    AddProfile( "ar9mm",            BOTWEPRANGE_CLOSERANGE, 400.0f, 768.0f, false, 3, 6 );

    AddProfile( "rifle",            BOTWEPRANGE_LONGRANGE,  768.0f, 1024.0f, true,  1, 7 );
    AddProfile( "revolver",         BOTWEPRANGE_LONGRANGE,  768.0f, 1024.0f, true,  1, 5 );
    AddProfile( "r700",             BOTWEPRANGE_LONGRANGE,  400.0f, 768.0f,  true,  0, 6 );
    AddProfile( "pistol",           BOTWEPRANGE_LONGRANGE,  400.0f, 768.0f,  false, 1, 2 );
    AddProfile( "glock",            BOTWEPRANGE_LONGRANGE,  400.0f, 768.0f,  false, 1, 2 );
    AddProfile( "snubnose",         BOTWEPRANGE_LONGRANGE,  400.0f, 768.0f,  false, 1, 3 );

    AddProfile( "improvised",       BOTWEPRANGE_MELEE, 32.0f, 50.0f, false, 1, 1 );
    AddProfile( "sledge",           BOTWEPRANGE_MELEE, 32.0f, 50.0f, false, 1, 1 );
    AddProfile( "fireaxe",          BOTWEPRANGE_MELEE, 32.0f, 50.0f, false, 1, 1 );
    AddProfile( "baseballbat",      BOTWEPRANGE_MELEE, 32.0f, 50.0f, false, 1, 1 );
    AddProfile( "crowbar",          BOTWEPRANGE_MELEE, 32.0f, 50.0f, false, 1, 1 );
    AddProfile( "fistscarry",       BOTWEPRANGE_MELEE, 32.0f, 50.0f, false, 0, 0 );
    AddProfile( "carry",            BOTWEPRANGE_MELEE, 32.0f, 50.0f, false, 0, 0 );

    AddProfile( "molotov",          BOTWEPRANGE_THROWABLE, 400.0f, 768.0f, false, 5, 4 );
    AddProfile( "pipebomb",         BOTWEPRANGE_THROWABLE, 400.0f, 768.0f, false, 5, 4 );
    // clang-format on
}

void ZMBotWeapons::Load()
{
    GetProfiles().Purge();
    LoadDefaults();
    s_bLoaded = true;

    KeyValues* kv = new KeyValues( "ZMBotWeapons" );
    if ( kv->LoadFromFile( filesystem, ZMBOT_WEAPONS_FILE, "GAME" ) )
    {
        for ( KeyValues* sub = kv->GetFirstTrueSubKey(); sub; sub = sub->GetNextTrueSubKey() )
        {
            const char* name = SkipPrefix( sub->GetName() );

            // Start from the built-in values so partial entries work.
            ZMBotWeaponProfile_t p;
            p.type = BOTWEPRANGE_CLOSERANGE;
            p.flOptimalDist = 400.0f;
            p.flMaxDist = 768.0f;
            p.bStopToShoot = false;
            p.iCrowd = 2;
            p.iPriority = 3;

            int idx = GetProfiles().Find( name );
            if ( GetProfiles().IsValidIndex( idx ) )
                p = GetProfiles()[idx];

            p.type = ParseType( sub->GetString( "type", "" ), p.type );
            p.flOptimalDist = sub->GetFloat( "optimal", p.flOptimalDist );
            p.flMaxDist = sub->GetFloat( "max", p.flMaxDist );
            p.bStopToShoot = sub->GetBool( "stop_to_shoot", p.bStopToShoot );
            p.iCrowd = clamp( sub->GetInt( "crowd", p.iCrowd ), 0, 5 );
            p.iPriority = clamp( sub->GetInt( "priority", p.iPriority ), 0, 10 );

            if ( GetProfiles().IsValidIndex( idx ) )
                GetProfiles()[idx] = p;
            else
                GetProfiles().Insert( name, p );

            if ( ZMBots::IsDebugging() )
                Msg( "[ZMBot] Weapon profile '%s' loaded from " ZMBOT_WEAPONS_FILE "\n", name );
        }
    }
    kv->deleteThis();
}

const ZMBotWeaponProfile_t* ZMBotWeapons::Find( const char* classname )
{
    if ( !classname || !( *classname ) )
        return nullptr;

    if ( !s_bLoaded )
        Load();

    const char* name = SkipPrefix( classname );

    auto& profiles = GetProfiles();
    int idx = profiles.Find( name );
    if ( profiles.IsValidIndex( idx ) )
        return &profiles[idx];

    // Weapon variants. ('shotgun_whatever' acts like a shotgun)
    if ( Q_strncmp( name, "shotgun", sizeof( "shotgun" ) - 1 ) == 0 )
    {
        idx = profiles.Find( "shotgun" );
        if ( profiles.IsValidIndex( idx ) )
            return &profiles[idx];
    }

    return nullptr;
}
