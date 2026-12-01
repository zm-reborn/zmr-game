#include "cbase.h"

#include "ammodef.h"
#include <KeyValues.h>

#include "zmr_weapon_parse.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

FileWeaponInfo_t* CreateWeaponInfo()
{
    return new CZMWeaponInfo;
}

CZMWeaponInfo::CZMWeaponInfo()
{
    m_flDamage = 0.0f;
    m_bUseHands = false;
}

void CZMWeaponInfo::Parse( KeyValues* pKeyValuesData, const char* szWeaponName )
{
    BaseClass::Parse( pKeyValuesData, szWeaponName );

    m_flDamage = pKeyValuesData->GetFloat( "damage", 0.0f );
    m_bUseHands = pKeyValuesData->GetBool( "usenewhands", false );
}
