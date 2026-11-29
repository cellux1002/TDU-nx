#include "shared.h"
#include "lobby_network_service.h"

#include "p2p_game_service.h"
#include "gs_online.h"
#include "ed_net_gamespy_manager.h"

#include "game/gm_base.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/modal_message_box.h"
#include "game/lobby/gm_lobby.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "tdu_instance.h"

CLobbyNetworkService gLobbyNetworkService;

CLobbyNetworkService::CLobbyNetworkService()
    : pDatabaseListener( nullptr ),
      bInitialized( false ),
      joinState( JS_None ),
      pSessionListener( nullptr ),
      bWaitingPopupShown( false ),
      bServicesActive( false ),
      bP2PInit( false ) {}

void CLobbyNetworkService::initialize() {
    // FUN_00880030
    if ( bInitialized ) {
        return;
    }

    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (debug CRC -> message name
                             // registry, FUN_0087e0d0..FUN_0087db80; logs
                             // only)

    bInitialized = true;
    bServicesActive = true;
    if ( gpCP2PGameService->init() ) {
        bP2PInit = true;
        OTDU_LOG_INFO( "GET_CUR_P2P()->Init() succeded (UDP %u)\n",
                       gpCP2PGameService->getSocket().getLocalPort() );
    }
}

void CLobbyNetworkService::refresh() {
    // FUN_00880cf0
    if ( joinState == JS_Requested ) {
        OTDU_UNIMPLEMENTED; // TODO: ONLINE (game invite join: JoinState 1 is
                            // only set by the GameSpy buddy invite flow,
                            // needs friends / frre)
    }

    if ( bServicesActive ) {
        gpCP2PGameService->pollSocket();
    }

    if ( bP2PInit ) {
        gpCP2PGameService->refresh();
    }
    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    if ( lobbyClient.isBusy() ) {
        lobbyClient.poll();
    }
}

void CLobbyNetworkService::terminate() {
    // FUN_0087c620
    bServicesActive = false;
    gpCP2PGameService->term();
    bWaitingPopupShown = false;
    bP2PInit = false;
}

void CLobbyNetworkService::resetCreateJoinRequestState() {
    // FUN_0087fb80
    OTDU_LOG_DEBUG( "CLobbyNetworkService::ResetCreateJoinRequestState()\n" );
    joinState = JS_None;
    if ( bWaitingPopupShown ) {
        bWaitingPopupShown = false;
        FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
        if ( pGeneral != nullptr ) {
            pGeneral->showFrame( "w_out", "/waiting", false );
        }
    }
}

bool CLobbyNetworkService::startGame() {
    // FUN_0087f350
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer->isActive() ) {
            pPlayer->setInLobby( false );
        }
    }

    gpEdNetGamespyManager->updateSessionInfo(
        uint16_t( gpCP2PGameService->getSessionPlayerCount() ),
        edNetSessionTDU::GS_InProgress );
    gpCP2PGameService->changeSessionMode(
        CP2PGameService::SM_FromCurrentListKeepCarstate );
    gpCP2PGameService->setLobbying( false );

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    eventParameters.setRequestedName(
        gpCP2PGameService->getSessionChallengeName() );
    eventParameters.setSource( EventParameters::ES_IGEFile );
    eventParameters.setField124( kOnlineEventField124 );
    gpTestDriveInstance->setNextGameMode( GM_Mission );
    gpActiveGameMode->requestExit();
    return true;
}

void CLobbyNetworkService::setSpectatorOrPlayerOnJoin() {
    // FUN_00880130
    // NOTE: Retail only runs this with GM_Lobby active and does not check it.
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( gpActiveGameMode == nullptr || pLocal == nullptr ||
         gpActiveGameMode->getCurrentGameMode() != GM_Lobby ) {
        OTDU_LOG_DEBUG( "CLobbyNetworkService::SetSpectatorOrPlayerOnJoin() "
                        "==> Null pointers\n" );
        return;
    }

    GMLobby *pLobby = static_cast<GMLobby *>( gpActiveGameMode );
    if ( !gpCP2PGameService->isLobbying() ) {
        OTDU_LOG_DEBUG( "CLobbyNetworkService::SetSpectatorOrPlayerOnJoin() "
                        "==> Spectator mode\n" );
        pLobby->setLobbyState( GMLobby::LS_SpectatorView );
        gpCP2PGameService->setGhostingDisabled(
            gpEdNetGamespyManager->getSessionDesc().Collisions == 0 );
        pLocal->setInLobby( true );
        gpCP2PGameService->sendPlayerState();
        return;
    }

    OTDU_LOG_DEBUG( "CLobbyNetworkService::SetSpectatorOrPlayerOnJoin() ==> "
                    "Player view mode\n" );
    pLocal->setInLobby( true );
    pLobby->setLobbyState( GMLobby::LS_PlayersView );
}

void CLobbyNetworkService::declareEvent(
    const uint16_t eventID, const CP2PGameService::LobbyEventParams &params ) {
    // FUN_0087ff60
    gpCP2PGameService->declareEvent( eventID, params );
    if ( eventID == LE_HostQuit ) {
        gpEdNetGamespyManager->deleteSessionMultiChallenge();
    }
}

void CLobbyNetworkService::onNetworkEvent(
    const uint16_t eventID,
    const int32_t senderIndex,
    const CP2PGameService::LobbyEventParams &params ) {
    // FUN_00806820
    static constexpr uint64_t kKickedHashcode = 0x520674ull;
    static constexpr int32_t kKickedDatabaseIndex = 0xb;

    switch ( eventID ) {
    case LE_PlayerIsReady: {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( senderIndex );
        if ( pPlayer != nullptr ) {
            pPlayer->setReady( params.Values[0] != 0u );
        }
        gpCP2PGameService->getGameDataNotifiable().notify(
            MngLobby::kSessionDataChanged );
        OTDU_LOG_DEBUG( "OnNetworkEvent Notify PLAYER_IS_READY\n" );
        return;
    }
    case LE_CarHasChanged:
        gpCP2PGameService->installDeclaredCar( senderIndex, params );
        gpCP2PGameService->getGameDataNotifiable().notify(
            MngLobby::kSessionDataChanged );
        OTDU_LOG_DEBUG( "OnNetworkEvent Notify CAR_HAS_CHANGED\n" );
        return;
    case LE_Launch:
        if ( gpCP2PGameService->getSessionMode() == CP2PGameService::SM_None ) {
            return;
        }
        gpCP2PGameService->setRaceLaunched( true );
        gpCP2PGameService->setGhostingDisabled(
            gpEdNetGamespyManager->getSessionDesc().Collisions == 0 );
        gpCP2PGameService->setCorrectionMode(
            gNetworkTimings[gActiveNetworkTimings].CorrectionActive );
        gpScenaric->setFromGameInvite( true );
        // NOTE: StartGame always succeeds, so the "launch failed" prompt
        // (0x3987fb2) shown from GM_Mission is dead code.
        startGame();
        return;
    case LE_Kick: {
        const int32_t target = int32_t( params.Values[0] );
        P2PPlayer *pTarget = gpCP2PGameService->getPlayer( target );
        if ( pTarget == nullptr || !pTarget->isActive() ||
             gpCP2PGameService->getLocalPlayerIndex() != target ) {
            return;
        }
        TestDrive::DisplayModalPrompt(
            false, kKickedHashcode, kKickedDatabaseIndex, nullptr, nullptr,
            nullptr, 0, nullptr, true, false, MPT_Warning, gpFlashMessageBox );
        gOnline.getLobbySessionClient().leave();
        GMLobby *pLobby = GetActiveLobby();
        if ( gpTestDriveInstance->getActiveGameMode() == GM_Lobby &&
             pLobby != nullptr ) {
            pLobby->leaveLobbySession();
            if ( gpScenaric->getClubChallengeKind() != 0 ) {
                pLobby->quitLobby();
            }
        }
        if ( gpScenaric->getClubChallengeKind() == 0 ) {
            FlashPlayer *pChallenge = gpFlash->getFlashPlayer( "CHALLENG" );
            if ( pChallenge != nullptr ) {
                pChallenge->showFrame( "multi", "/", true );
            }
        }
        return;
    }
    default:
        return;
    }
}
