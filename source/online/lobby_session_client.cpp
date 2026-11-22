#include "shared.h"
#include "online/net/ed_net_config.h"
#include "lobby_session_client.h"

#include "core/time.h"
#include "ed_net_gamespy_manager.h"
#include "game/lobby/mng_lobby.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/spots.h"
#include "gs_online.h"
#include "p2p_game_service.h"
#include "physics/vehicle/physics_vehicle.h"
#include "player_data/driver.h"
#include "player_data/local_player_data.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

static uint64_t GetCurrentSpotHashcode() {
    SpotMap *pSpot = gpScenaric->getSpotList().getWorldSpotChecked(
        gpScenaric->getCurrentSpotIndex() );
    return ( pSpot != nullptr ) ? pSpot->Hashcode : 0ull;
}

static void SetProtocol( char *pProtocol, char *pVersion ) {
    strncpy( pProtocol, kFreeRideProtocolName, edNetSessionTDU::kStringLength );
    strncpy( pVersion, gOnline.getFreeRideVersion(),
             edNetSessionTDU::kStringLength );
}

bool LobbySessionClient::create( const edNetSessionTDU &desc ) {
    // FUN_00880960
    edNetSessionTDU createDesc = desc;
    createDesc.SpotHashcode = GetCurrentSpotHashcode();
    createDesc.Theme = gpScenaric->getSelectedEventParameters().getGameType();
    createDesc.bRanked = gOnline.isRankedSession();
    SetProtocol( createDesc.Protocol, createDesc.Version );

    bool bCreated = false;
    switch ( gpScenaric->getClubChallengeKind() ) {
    case 0:
        createDesc.RaceMode = edNetSessionTDU::RM_Challenge;
        createDesc.ClubID = 0u;
        if ( createDesc.bPrivate ) {
            strncpy( createDesc.Password,
                     gpCP2PGameService->getSessionPassword(),
                     edNetSessionTDU::kPasswordLength );
        }
        bCreated =
            gpEdNetGamespyManager->createSessionMultiChallenge( createDesc );
        break;
    case 1:
    case 2:
        // Retail also clears client-only flag bytes +0x2d8..+0x2db (+0x2db = 1
        // for intra), which the server-based session description lacks
        createDesc.RaceMode = ( gpScenaric->getClubChallengeKind() == 1 )
                                  ? edNetSessionTDU::RM_IntraClub
                                  : edNetSessionTDU::RM_InterClub;
        createDesc.ClubID = gpPlayerData->getLoadedSave()->getDriver()->TeamID;
        // FUN_00866a10 (intra) / FUN_00866ae0 (inter)
        bCreated =
            gpEdNetGamespyManager->createSessionMultiChallenge( createDesc );
        break;
    default:
        break;
    }

    if ( bCreated ) {
        bBusy = true;
        bCreatePending = true;
        return true;
    }
    bBusy = false;
    bCreatePending = false;
    if ( pLobby != nullptr ) {
        pLobby->onHostGameResult( false );
    }
    return false;
}

bool LobbySessionClient::enumerate( const char *pNewName,
                                    MngLobby *pNewList,
                                    const int32_t newMaxRows ) {
    // FUN_00880b20
    maxRows = newMaxRows;
    edNetChallengeSearchFilter filter;
    filter.ClubID = gpPlayerData->getLoadedSave()->getDriver()->TeamID;
    filter.Theme = gpScenaric->getSelectedEventParameters().getGameType();
    filter.SpotHashcode = GetCurrentSpotHashcode();
    filter.bRanked = gOnline.isRankedSession();
    filter.bPrivate = false;
    const LocalPlayerData &prefs = gpPlayerData->getLocalPlayerData();
    filter.bHardcore = gbSimuModeEnabled;
    filter.bByTheme = prefs.bSearchByTheme;
    filter.bAnyCollisions = prefs.SearchCollisions == 0u;
    filter.Collisions = ( prefs.SearchCollisions == 2u ) ? 0 : 1;
    SetProtocol( filter.Protocol, filter.Version );
    pList = pNewList;

    bool bListed = false;
    switch ( gpScenaric->getClubChallengeKind() ) {
    case 0:
        filter.RaceMode = edNetSessionTDU::RM_Challenge;
        if ( prefs.bSearchPrivate ) {
            filter.bPrivate = true;
            strncpy( filter.Password, gpCP2PGameService->getSessionPassword(),
                     edNetSessionTDU::kPasswordLength );
        }
        bListed = gpEdNetGamespyManager->enumerateSessionsMultiChallenge(
            filter, uint32_t( maxRows ) );
        break;
    default:
        bListed = gpEdNetGamespyManager->enumerateSessionsMultiInterclub(
            filter.ClubID, uint32_t( maxRows ) );
        break;
    }

    if ( bListed ) {
        bEnumeratePending = true;
        bBusy = true;
        strncpy( pName, pNewName, edNetSessionTDU::kStringLength );
        return true;
    }
    bBusy = false;
    bEnumeratePending = false;
    if ( pList != nullptr ) {
        pList->onGamesListLoaded( 0 );
    }
    return false;
}

bool LobbySessionClient::join( const Row &row, const int32_t visibleIndex ) {
    // FUN_008803f0
    gpCP2PGameService->setHostAddress( row.Session.HostAddress );
    gpCP2PGameService->setGameID( row.Session.GameID );
    OTDU_LOG_DEBUG( "LobbySessionClient::Join(%d) game %u at %s\n",
                    visibleIndex, row.Session.GameID,
                    row.Session.HostAddress.toString().c_str() );

    const char *pPassword = row.Session.bPrivate
                                ? gpCP2PGameService->getSessionPassword()
                                : nullptr;
    if ( !gpEdNetGamespyManager->joinSessionMultiChallenge( row.Session.GameID,
                                                            pPassword ) ) {
        bBusy = false;
        bJoinPending = false;
        if ( pLobby != nullptr ) {
            pLobby->onJoinSessionResult( false, true );
        }
        return false;
    }
    gpEdNetGamespyManager->getSessionDesc() = row.Session;
    bBusy = true;
    bJoinPending = true;
    joinStartTick = GetTickCountMs();
    return true;
}

bool LobbySessionClient::leave() {
    // FUN_0087f4a0
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer != nullptr && pPlayer->isActive() &&
             pPlayer->isMaster() ) {
            pPlayer->setMaster( false );
        }
    }
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
    return true;
}

void LobbySessionClient::poll() {
    // FUN_008805b0
    edNetGamespyManager *pManager = gpEdNetGamespyManager;
    const int32_t progress = pManager->getSessionProgress();
    if ( bJoinPending ) {
        if ( progress == edNetGamespyManager::SPR_Joined ) {
            bBusy = false;
            bJoinPending = false;
            bJoined = true;
            const edNetSessionTDU &host = pManager->getJoinedSession();
            gpCP2PGameService->setHostAddress( host.HostAddress );
            gpCP2PGameService->setMaxPlayers( host.MaxPlayers );
            gpCP2PGameService->changeSessionMode( CP2PGameService::SM_JoinP2P );
            if ( pLobby != nullptr ) {
                pLobby->onJoinSessionResult( true, true );
            }
            if ( pList != nullptr ) {
                pList->getGamesList().onQuickMatchJoinResult( true );
            }
            pManager->resetSessionProgress();
            return;
        }
        if ( GetTickCountMs() <= joinStartTick + kJoinTimeoutMs &&
             progress != edNetGamespyManager::SPR_Failed ) {
            return;
        }
        bBusy = false;
        bJoinPending = false;
        if ( pLobby != nullptr ) {
            pLobby->onJoinSessionResult( false, true );
        }
        if ( pList != nullptr ) {
            pList->getGamesList().onQuickMatchJoinResult( false );
        }
        pManager->resetSessionProgress();
        return;
    }

    if ( bCreatePending ) {
        if ( progress == edNetGamespyManager::SPR_Created ) {
            bBusy = false;
            bCreatePending = false;
            gpCP2PGameService->setGameID( pManager->getHostedGameID() );
            if ( gpScenaric->getClubChallengeKind() != 2 ) {
                gpCP2PGameService->setMaxPlayers(
                    pManager->getSessionDesc().MaxPlayers );
                gpCP2PGameService->changeSessionMode(
                    CP2PGameService::SM_CreateP2P );
                gpCP2PGameService->setLobbying( true );
                gpCP2PGameService->getLocalPlayer()->setInLobby( true );
                if ( gpScenaric->getClubChallengeKind() == 1 ) {
                    gpCP2PGameService->setKeepAliveTolerance(
                        gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
                }
            }
            if ( pLobby != nullptr ) {
                pLobby->onHostGameResult( true );
            }
        } else if ( progress == edNetGamespyManager::SPR_Failed ) {
            bBusy = false;
            bCreatePending = false;
            if ( pLobby != nullptr ) {
                pLobby->onHostGameResult( false );
            }
        } else {
            return;
        }
        pManager->resetSessionProgress();
        return;
    }

    if ( !bEnumeratePending ) {
        return;
    }
    if ( progress == edNetGamespyManager::SPR_Enumerated ) {
        bBusy = false;
        bEnumeratePending = false;
        rows.clear();
        for ( const Row &row : pManager->getSessionResults() ) {
            if ( int32_t( rows.size() ) >= maxRows ) {
                break;
            }
            if ( row.Session.GameID != 0u &&
                 row.Session.NumPlayers < row.Session.MaxPlayers &&
                 row.Session.SpotHashcode != 0ull &&
                 gpScenaric->getSpotList().getSpotMap(
                     row.Session.SpotHashcode ) != nullptr ) {
                rows.push_back( row );
            }
        }
        if ( pList != nullptr ) {
            pList->onGamesListLoaded( int32_t( rows.size() ) );
        }
    } else if ( progress == edNetGamespyManager::SPR_Failed ) {
        bBusy = false;
        bEnumeratePending = false;
        rows.clear();
        if ( pList != nullptr ) {
            pList->onGamesListLoaded( 0 );
        }
    } else {
        return;
    }
    if ( !bJoinPending && !bCreatePending ) {
        pManager->resetSessionProgress();
    }
}
