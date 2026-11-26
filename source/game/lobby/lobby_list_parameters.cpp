#include "shared.h"
#include "lobby_list_parameters.h"

#include "mng_lobby.h"

#include "flash/implementation/flash_player.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"

static constexpr int32_t kSessionCategory = 0x63;
static constexpr int32_t kRulesCategory = 0x65;
static constexpr uint32_t kDrivingGaugeID = 0x4c6f6672; // 'Lofr'
static constexpr uint32_t kPrivateID = 0x4c706365;      // 'Lpce'
static constexpr uint32_t kPasswordID = 0x4c707070;     // 'Lppp'
static constexpr uint32_t kLevelMinID = 0x4c6c6d69;     // 'Llmi'
static constexpr uint32_t kLevelMaxID = 0x4c6c6d61;     // 'Llma'
static constexpr int32_t kPasswordTypeIndex = 0x13;     // input_txt

static bool IsLocalPlayerGuest() {
    if ( gpScenaric->getClubChallengeKind() == 2 ) {
        return !gpOnline->getClubChallengeContext().bClubHost;
    }
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    return pLocal != nullptr && !pLocal->isMaster();
}

static bool HasLocalPlayer() {
    return gpCP2PGameService->getLocalPlayer() != nullptr;
}

static bool IsParameterListed( GameParameter *pParameter ) {
    // FUN_00751bd0 / FUN_00751620 / FUN_007516b0 (inlined)
    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    if ( pParameter->getID() == kDrivingGaugeID &&
         eventParameters.getNumLaps().getValue() == 0 &&
         eventParameters.getGameType() == EventParameters::EGT_Race ) {
        pParameter->setValue( 0, false );
        return false;
    }
    const int32_t category = pParameter->getCategory();
    return ( category == kSessionCategory || category == kRulesCategory ) &&
           ( !pParameter->isTrackingParent() || pParameter->isEnabled() );
}

GameParameterPassword::GameParameterPassword() : GameParameterString() {
    typeIndex = kPasswordTypeIndex;
    min = 0;
    max = 1;
    value = 0;
}

const GameParameterTypeDesc *GameParameterPassword::getTypeDesc() {
    // FUN_00785300
    return GameParameter::getTypeDescAt( typeIndex + value );
}

LobbyListParameters::LobbyListParameters()
    : FlashListParameters(), pOwner( nullptr ), tag( 0u ) {}

GameParameterList &LobbyListParameters::getList() const {
    return ( tag == kPreferencesTag ) ? pOwner->getPrefParameters()
                                      : pOwner->getSessionParameters();
}

bool LobbyListParameters::onMessage( FlashMessage *pMessage,
                                     FlashPlayer *pPlayer ) {
    // FUN_00752800
    const bool bResult = FlashListParameters::onMessage( pMessage, pPlayer );
    GameParameter *pParameter = getParameter( firstLine + selectedLineIndex );
    if ( pParameter == nullptr ) {
        return bResult;
    }

    const bool bGuest = IsLocalPlayerGuest();
    const bool bNoLocalPlayer = !HasLocalPlayer();
    const uint32_t id = pParameter->getID();
    const bool bRanked = gOnline.isRankedSession();
    const bool bNotValid =
        ( tag == kSettingsTag && bGuest ) ||
        ( !bNoLocalPlayer && pParameter->getCategory() == kSessionCategory ) ||
        ( id == kPrivateID && bRanked ) ||
        ( ( id == kLevelMinID || id == kLevelMaxID ) && !bRanked );
    pPlayer->setVariableValueNonLinked( "/:IsNotValid", bNotValid ? "1" : "0" );
    return bResult;
}

int32_t LobbyListParameters::getListLength() const {
    // FUN_00751bd0
    int32_t length = 0;
    for ( GameParameter *pParameter = getList().getHead();
          pParameter != nullptr; pParameter = pParameter->getNext() ) {
        if ( IsParameterListed( pParameter ) ) {
            length++;
        }
    }
    if ( tag != kSettingsTag || !IsLocalPlayerGuest() ) {
        length++;
    }
    return length;
}

void LobbyListParameters::open() {
    // FUN_00752960
    gbGameParameterOwnedCarsOnly = true;
    if ( tag == kPreferencesTag ) {
        pOwner->loadSearchPrefs();
    } else if ( tag == kSettingsTag && gpCP2PGameService->getGameID() == 0u ) {
        pOwner->resetSessionParams();
    }
    FlashList::open();
}

void LobbyListParameters::close() {
    // FUN_00751510
    gbGameParameterOwnedCarsOnly = false;
    bOpened = false;
}

GameParameter *LobbyListParameters::getParameter( const int32_t index ) {
    // FUN_00751ba0 (FUN_00751620 'pref' / FUN_007516b0 'sett')
    int32_t listedIndex = 0;
    for ( GameParameter *pParameter = getList().getHead();
          pParameter != nullptr; pParameter = pParameter->getNext() ) {
        if ( !IsParameterListed( pParameter ) ) {
            continue;
        }
        if ( listedIndex == index ) {
            return pParameter;
        }
        listedIndex++;
    }
    return nullptr;
}

const char *LobbyListParameters::applyClick( GameParameter *pParameter,
                                             int32_t *pOutCheckBoxState ) {
    // FUN_00751b80
    return pParameter->onClick( pOutCheckBoxState );
}

bool LobbyListParameters::isNextStepLine( const int32_t index ) {
    // FUN_00751520
    if ( IsLocalPlayerGuest() && tag == kSettingsTag ) {
        return false;
    }
    return index == getListLength() - 1;
}

bool LobbyListParameters::isParameterEditable( GameParameter *pParameter ) {
    // FUN_00751370
    if ( pParameter == nullptr ) {
        return false;
    }

    const uint32_t id = pParameter->getID();
    if ( tag == kSettingsTag && IsLocalPlayerGuest() ) {
        if ( id == kPasswordID ) {
            pParameter->increment( 0 );
        }
        return false;
    }

    if ( HasLocalPlayer() && pParameter->getCategory() == kSessionCategory ) {
        if ( id == kPasswordID ) {
            pParameter->increment( 0 );
        }
        return false;
    }

    if ( !pParameter->isTrackingParent() ) {
        if ( id == kPrivateID ) {
            return !gOnline.isRankedSession();
        }
        if ( id == kLevelMinID || id == kLevelMaxID ) {
            return gOnline.isRankedSession();
        }
        if ( id == kPasswordID ) {
            const bool bPrivate = pOwner->getPrivateSetting().getValue() != 0;
            if ( bPrivate ) {
                pParameter->decrement( 0 );
            } else {
                pParameter->increment( 0 );
            }
            return bPrivate;
        }
    }
    return true;
}
