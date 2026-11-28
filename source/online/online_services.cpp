#include "shared.h"
#include "online_services.h"

#include "core/ed_store.h"
#include "core/time.h"
#include "database/gs_database.h"
#include "online/net/ed_net_friends.h"
#include "online/net/ed_net_gps_tracker.h"
#include "online/net/ed_net_config.h"
#include "ed_net_gamespy_manager.h"
#include "flash/implementation/flash_player.h"
#include "flash/modal_message_box.h"
#include "system/gs_pc_options.h"
#include "gs_online.h"
#include "p2p_game_service.h"

#include <algorithm>
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/save_game_manager.h"

static constexpr uint64_t kORBLostMessageHashcode = 0x5d5114ull;
static constexpr int32_t kORBLostMessageDatabaseIndex = 0xb;

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

void GetRPCHandlersRequest::reset() {
    // FUN_00417890
    bDone = false;
    bSuccess = false;
    memset( CRCs, 0, sizeof( CRCs ) );
}

void SavegameRequest::reset() {
    // FUN_00871c20 / FUN_00871da0
    bSuccess = false;
    bDone = false;
    bInFlight = false;
    bReplied = false;
    bAccepted = false;
}

void SavegameRequest::onActionComplete( const edNetActionClient::Reply &reply,
                                        const uint16_t replyCRC ) {
    // FUN_00871bb0 / FUN_00871d30
    const bool bActionSucceeded = reply.Result == edNetActionClient::CR_Success;
    bReplied = false;
    bAccepted = false;
    bDone = true;
    bSuccess = bActionSucceeded;
    bInFlight = false;

    if ( bActionSucceeded ) {
        if ( reply.pReply != nullptr &&
             reply.pReply->getStreamCRC() == replyCRC ) {
            bAccepted = reply.pReply->readByte() > 0;
        } else {
            bSuccess = false;
        }
    }
    bReplied = true;
}

OnlineServices::OnlineServices()
    : Core(),
      Log(),
      GameMaster(),
      UserMap(),
      GPSTracker(),
      UserDatabase(),
      Team(),
      News(),
      Replay(),
      CarDealer(),
      PUSStorage(),
      PTSStorage(),
      Stats(),
      Ranking(),
      Check(),
      Savegame(),
      Username( "TDU-UNDEFINED" ),
      bGPSTrackerFromIni( false ),
      bLobbyFromIni( false ),
      bServerFromIni( false ),
      bReconnectPending( false ),
      bFastDiscovery( false ),
      lastDiscoveryTick( 0u ),
      discovery(),
      lastUserMapTick( 0u ),
      lastSuccessTick( 0u ),
      discoveryStartTick( 0u ),
      pResourceORB( nullptr ),
      netConfigBuffer{} {
    // FUN_00878850
}

void OnlineServices::sendDiscovery() {
    // FUN_00878f20
    lastDiscoveryTick = Max(
        GetTickCountMs(), uint32_t( gNetConfig.getInt( "ORB_REFRESH_DT" ) ) );
    if ( Core.IP == 0u ) {
        return;
    }

    uint32_t userID = 0u;
    uint32_t sessionID = 0u;
    IPlayerData *pLoadedSave = gpPlayerData->getLoadedSave();
    Driver *pDriver =
        ( pLoadedSave != nullptr ) ? pLoadedSave->getDriver() : nullptr;
    if ( pDriver != nullptr && pDriver->isValid() ) {
        userID = pDriver->ID;
        sessionID = pDriver->getLocale();
    }

    discovery.reset();
    for ( uint32_t i = 0; i < edNetRPC::kNumRequestHandlerSignatures; i++ ) {
        discovery.CRCs[i] =
            edNetRPC::MessageID( edNetRPC::kRequestHandlerSignatures[i] );
    }

    sendGetRPCHandlersEx( userID, sessionID );
}

bool OnlineServices::sendGetRPCHandlersEx( const uint32_t userID,
                                           const uint32_t sessionID ) {
    // FUN_00875fd0
    discoveryStartTick = GetTickCountMs();

    uint32_t intervalMs = 1500;
    uint32_t retries = 7;
    if ( bFastDiscovery ) {
        bFastDiscovery = false;
        intervalMs = 1000;
        retries = 3;
    }

    edStore request;
    request.updateCRC( edNetRPC::RGetRequestHandlersEx() );
    request.writeInteger( int32_t( userID ) );
    request.writeULongLong( uint64_t( sessionID ) );
    for ( uint32_t i = 0; i < edNetRPC::kMaxRequestHandlers; i++ ) {
        request.writeUShort( discovery.CRCs[i] );
    }

    gpCP2PGameService->getActionClient().callAction(
        Core, request,
        [this]( const edNetActionClient::Reply &reply ) {
            onDiscoveryComplete( reply );
        },
        GetTickCountMs(), intervalMs, retries );
    return true;
}

void OnlineServices::reportMissingHandler( const edNetAddress &handler,
                                           const char *pHandlerName,
                                           const char *pLogMessage ) {
    if ( handler.IP != 0u ) {
        return;
    }
    sendLogStat( "RPCHANDLER", pHandlerName, 404, 1 );
    OTDU_LOG_WARN( "%s", pLogMessage );
}

void OnlineServices::onDiscoveryComplete(
    const edNetActionClient::Reply &reply ) {
    // FUN_00879500
    discovery.bSuccess = reply.Result == edNetActionClient::CR_Success;
    discovery.bDone = true;

    OTDU_LOG_INFO( "**GetRPCHandlersEx() Took = %u Ms**  result = %s\n",
                   GetTickCountMs() - discoveryStartTick,
                   discovery.bSuccess ? "SUCCESS" : "FAILED" );

    if ( discovery.bSuccess ) {
        lastSuccessTick = GetTickCountMs();

        edStore *pReply = reply.pReply;
        if ( pReply != nullptr &&
             pReply->getStreamCRC() == edNetRPC::AGetRequestHandlersEx() ) {
            edNetProxy &proxy = gpCP2PGameService->getProxy();
            for ( uint32_t i = 0; i < edNetRPC::kMaxRequestHandlers; i++ ) {
                edNetAddress &result = discovery.Results[i];
                if ( pReply->getReadCursor() < pReply->getWrittenSize() ) {
                    pReply->readUShort();
                    result.IP = pReply->readUInteger();
                    result.Port = pReply->readUShort();
                    if ( result.IP != 0u ) {
                        proxy.registerRoute( result );
                    }
                } else {
                    result = {};
                }
            }
        } else {
            discovery.bSuccess = false;
        }

        if ( discovery.bSuccess ) {
            // FUN_008762a0
            const edNetAddress *pResults = discovery.Results;
            Log = pResults[0];
            if ( !bLobbyFromIni ) {
                GameMaster = pResults[1];
            }
            if ( !bGPSTrackerFromIni ) {
                GPSTracker = pResults[2];
            }
            if ( !bServerFromIni ) {
                UserDatabase = pResults[3];
            }
            UserMap = pResults[4];
            Team = pResults[5];
            News = pResults[6];
            Replay = pResults[7];
            CarDealer = pResults[8];
            Stats = pResults[9];
            for ( uint32_t k = 0; k < kNumPUSStorages; k++ ) {
                PUSStorage[k] = pResults[10 + k];
            }
            PTSStorage = pResults[20];
            Ranking = pResults[21];
            Check = pResults[22];
            Savegame = pResults[22];

            OTDU_LOG_INFO( "===> Starting application : GetRPCHandlersEx() "
                           "Complete\n" );
            reportMissingHandler( GameMaster, "GAMEMASTER",
                                  "===>  GAMEMASTER NOT AVAILABLE\n" );
            reportMissingHandler( UserMap, "USERMAP",
                                  "===>  USERMAP NOT AVAILABLE\n" );
            reportMissingHandler( GPSTracker, "GPSTRACKER",
                                  "===>  GPSTRACKER NOT AVAILABLE\n" );
            reportMissingHandler( UserDatabase, "USERDATABASE",
                                  "===>  USERDATABASE NOT AVAILABLE\n" );
            reportMissingHandler( Team, "TEAM", "===>  TEAM NOT AVAILABLE\n" );
            reportMissingHandler( News, "NEWS", "===>  NEWS NOT AVAILABLE\n" );
            reportMissingHandler( Replay, "REPLAY",
                                  "===>  REPLAY NOT AVAILABLE\n" );
            reportMissingHandler(
                CarDealer, "CARDEALER",
                "===>  CAR DEALER NOT AVAILABLE, USING LOCAL DEALER\n" );
            for ( const edNetAddress &storage : PUSStorage ) {
                reportMissingHandler( storage, "PUS_STORAGE",
                                      "===>  PUS_STORAGE NOT AVAILABLE\n" );
            }
            reportMissingHandler( PTSStorage, "PTS_STORAGE",
                                  "===>  PTS_STORAGE NOT AVAILABLE\n" );
            reportMissingHandler( Stats, "STATS_SERVER",
                                  "===>  STATS_SERVER NOT AVAILABLE\n" );
            reportMissingHandler( Ranking, "RANKING_SERVER",
                                  "===>  RANKING_SERVER NOT AVAILABLE\n" );
            reportMissingHandler( Check, "CHECK_SERVER",
                                  "===>  CHECK_SERVER NOT AVAILABLE\n" );
            reportMissingHandler( Savegame, "SAVEGAME_SERVER",
                                  "===>  SAVEGAME_SERVER NOT AVAILABLE\n" );
            return;
        }
    }

    if ( lastSuccessTick + uint32_t( gNetConfig.getInt( "ORB_LOST_RPC_DT" ) ) <
         GetTickCountMs() ) {
        lastSuccessTick = GetTickCountMs();
        onORBLost();
    }
}

void OnlineServices::requestNetConfig( const char *pFileName ) {
    // FUN_00876850
    static constexpr uint8_t kFacility = 2;
    static constexpr uint32_t kUserID = 0x494707d4;

    if ( pResourceORB == nullptr ) {
        pResourceORB = std::make_unique<edNetResourceORB>(
            gpCP2PGameService->getActionClient() );
    }

    memset( netConfigBuffer, 0, sizeof( netConfigBuffer ) );
    pResourceORB->setDestination( netConfigBuffer,
                                  sizeof( netConfigBuffer ) - 1 );
    pResourceORB->setFacility( kFacility );
    pResourceORB->setUserID( kUserID );
    pResourceORB->setPeer( PTSStorage );
    pResourceORB->setFileName( pFileName );
    pResourceORB->startDownload(
        [this]( const bool bSuccess ) { onNetConfigDownloaded( bSuccess ); },
        GetTickCountMs() );
}

void OnlineServices::onNetConfigDownloaded( const bool bSuccess ) {
    // FUN_00879320
    if ( !bSuccess || pResourceORB->getReceivedSize() == 0u ) {
        OTDU_LOG_WARN( "**NetConfig Download** FAILED\n" );
        return;
    }

    OTDU_LOG_INFO( "**NetConfig Downloaded**\n" );
    netConfigBuffer[sizeof( netConfigBuffer ) - 1] = '\0';
    gNetConfig.parse( reinterpret_cast<const char *>( netConfigBuffer ) );
    edNetActionClient::DefaultIntervalMs =
        uint32_t( gNetConfig.getInt( "EDNET_DEFAULT_TIMEOUT" ) );
    edNetActionClient::DefaultRetries =
        uint32_t( gNetConfig.getInt( "EDNET_DEFAULT_MAXRETRY" ) );

    const int32_t relayMode = gNetConfig.getInt( "P2P_RELAY_MODE" );
    if ( relayMode >= edNetProxy::RM_Off &&
         relayMode <= edNetProxy::RM_Fallback ) {
        gpCP2PGameService->getProxy().setRelayMode(
            edNetProxy::eRelayMode( relayMode ) );
        if ( relayMode != edNetProxy::RM_Off ) {
            OTDU_LOG_INFO( "P2P relay mode %d (server relay)\n", relayMode );
        }
    }
}

void OnlineServices::refresh() {
    // FUN_00879240
    if ( pResourceORB != nullptr ) {
        pResourceORB->tick( GetTickCountMs() );
    }

    if ( bReconnectPending && gpEdNetGamespyManager != nullptr &&
         gpEdNetGamespyManager->isConnectedToGamespy() &&
         gpEdNetGamespyManager->getGPState() ==
             edNetGamespyManager::GPS_LoggedIn ) {
        bReconnectPending = false;
        gpOnline->setOnlineEnabled( true );
        resetConnection();
        gpOnline->setServicesActive( true );
        gpOnline->setNatType( 1 );
        if ( !gpPlayerData->isOnline() ) {
            gpPlayerData->setOnline( true );
            gpPlayerData->notify( 0u );
        }
        gpPlayerData->prepareActiveProfile();
        lastDiscoveryTick = 0u;
        discovery.reset();
    }

    const uint32_t now = Max(
        GetTickCountMs(), uint32_t( gNetConfig.getInt( "ORB_REFRESH_DT" ) ) );
    if ( !gpPlayerData->isOnline() ) {
        lastSuccessTick = now;
        lastDiscoveryTick = now;
    } else if ( lastDiscoveryTick +
                    uint32_t( gNetConfig.getInt( "ORB_REFRESH_DT" ) ) <=
                now ) {
        sendDiscovery();
    }
}

void OnlineServices::onORBLost() {
    // FUN_00879380
    OTDU_LOG_WARN( "** OnORBLost() !! \n" );

    FlashPlayer *pMessageBoxPlayer = gpFlashMessageBox->getFlashPlayer();
    if ( pMessageBoxPlayer != nullptr &&
         pMessageBoxPlayer->spriteExists( "/avert" ) &&
         gpFlashMessageBox->getDisplayState() ==
             ModalMessageBox::MMBDS_Closed &&
         !gpPCOptions->isMainMenuOpened() ) {
        TestDrive::DisplayModalPrompt( false, kORBLostMessageHashcode,
                                       kORBLostMessageDatabaseIndex, nullptr,
                                       nullptr, nullptr, 0, nullptr, true,
                                       false, MPT_Warning, gpFlashMessageBox );
    }

    gpOnline->setOnlineEnabled( false );
    GameMaster.IP = 0u;
    UserDatabase.IP = 0u;
    UserDatabase.Port = 0u;
    GPSTracker.IP = 0u;

    clear();
    resetConnection();
    gpOnline->setServicesActive( true );
    gpOnline->setNatType( 1 );

    if ( gpPlayerData->isOnline() ) {
        gpPlayerData->setOnline( false );
        gpPlayerData->notify( 0u );
    }
    gpPlayerData->prepareActiveProfile();

    bReconnectPending = true;
}

static uint64_t GetCarGroupCategory( const uint64_t carGroupHashcode ) {
    // FUN_007426c0
    switch ( carGroupHashcode ) {
    case 0x467a0e8:
        return 0x400;
    case 0x476e328:
        return 0x800;
    case 0x4862568:
        return 0x1000;
    case 0x49567a8:
        return 0x2000;
    case 0x4a4a9e8:
        return 0x4000;
    case 0x4b3ec28:
        return 0x8000;
    case 0x4c32e68:
        return 0x10000;
    case 0x493e108:
        return 0x20000;
    case 0x4a32348:
        return 0x40000;
    default:
        return ~0ull;
    }
}

bool OnlineServices::sendUpdateUser( const uint32_t userID,
                                     const uint32_t teamID,
                                     const char *pGamertag,
                                     const uint8_t natType,
                                     const uint16_t clientType,
                                     const float x,
                                     const float z,
                                     const uint32_t level,
                                     const int32_t carID,
                                     const uint32_t gameID,
                                     const uint32_t locale ) {
    // FUN_00876780
    lastUserMapTick = uint32_t( GetTickCountMs() );

    uint64_t carCategory = ~0ull;
    const DBEntryCarPhysicsData *pCar = gpDatabase->getCarDBEntry( carID );
    if ( pCar != nullptr ) {
        carCategory = GetCarGroupCategory(
            gpDatabase->getGameDB().Databases[1].getHashcodeForPointer(
                pCar->CarGroup.pAsRawPointer ) );
    }

    // FUN_008759a0
    edNetGPSTracker::UpdateUserEvent event;
    event.UserID = userID;
    event.TeamID = teamID;
    strncpy( event.Gamertag, pGamertag,
             edNetGPSTracker::UpdateUserEvent::kGamertagLength );
    event.NatType = natType;
    OTDU_UNIMPLEMENTED; // TODO: ONLINE (xuid)
    event.XUID = 0ull;
    event.ClientType = clientType;
    event.X = x;
    event.Z = z;
    event.Level = level;
    event.CarType = uint32_t( carID );
    event.GameID = gameID;
    event.CarCategory = carCategory;
    event.Locale = locale;
    edStore message;
    event.write( message );
    return gpCP2PGameService->sendToUserMap( message );
}

void OnlineServices::resetConnection() {
    // FUN_00876970
    if ( gpOnline->isORBConfigured() ) {
        edNetAddress::Resolve( gpOnline->getORBAddress(),
                               gpOnline->getORBPort(), Core );
    }

    lastDiscoveryTick = 0u;
    lastSuccessTick = GetTickCountMs();
    discovery.reset();
    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (reset the 18 other per-request
                             // status records, +0x72f0..+0x8150, and the
                             // e_update_user timers +0x72d0/+0x72d4)
}

void OnlineServices::clear() {
    // FUN_008768d0
    Core.IP = 0u;
    Log.IP = 0u;
    GameMaster.IP = 0u;
    UserMap.IP = 0u;
    GPSTracker.IP = 0u;
    UserDatabase.IP = 0u;
    Team.IP = 0u;
    News.IP = 0u;
    Replay.IP = 0u;
    CarDealer.IP = 0u;
    for ( edNetAddress &storage : PUSStorage ) {
        storage.IP = 0u;
    }
    PTSStorage.IP = 0u;
    Stats.IP = 0u;
    Ranking.IP = 0u;
    Check.IP = 0u;
    Savegame.IP = 0u;
}

bool OnlineServices::sendUserStatistics( edStore &statistics ) {
    // FUN_00872850
    if ( Stats.IP == 0u ) {
        return false;
    }

    uint8_t buffer[0x578];
    edStore request;
    request.bindExternalBuffer( buffer, sizeof( buffer ) );
    request.updateCRC( edNetRPC::EUserStatisticsUpdateV2() );
    request.writeObject( statistics );

    gpCP2PGameService->getActionClient().callAction(
        Stats, request, nullptr, GetTickCountMs(),
        uint32_t( gNetConfig.getFloat( "CLUB_STATS_TIMEOUT" ) * 1000.0f ),
        uint32_t( gNetConfig.getInt( "CLUB_STATS_MAXTRETRY" ) ) );
    return true;
}

bool OnlineServices::sendSavegameCheck(
    SavegameRequest &request,
    const uint32_t userID,
    const PlayerSaveDescriptor &descriptor ) {
    // FUN_00871ac0
    return sendSavegameRequest(
        request, "SavegameCheck", edNetRPC::SavegameRCheck(),
        edNetRPC::SavegameACheck(), userID, descriptor );
}

bool OnlineServices::sendSavegameSave(
    SavegameRequest &request,
    const uint32_t userID,
    const PlayerSaveDescriptor &descriptor ) {
    // FUN_00871c40
    return sendSavegameRequest( request, "SavegameSave",
                                edNetRPC::SavegameRSave(),
                                edNetRPC::SavegameASave(), userID, descriptor );
}

template <typename Request_t>
bool OnlineServices::sendRankingRequest( RankingRequest &result,
                                         const char *pName,
                                         const Request_t &request,
                                         const uint16_t replyID ) {
    if ( Ranking.IP == 0u ) {
        OTDU_LOG_DEBUG( "CSysMessageMgr::%s() =>IsRankingServerAvailable = "
                        "False\n",
                        pName );
        result.fail();
        return false;
    }

    edStore message;
    request.write( message );
    result.start();
    gpCP2PGameService->getActionClient().callAction(
        Ranking, message, result.makeCallback( replyID ), GetTickCountMs() );
    return true;
}

bool OnlineServices::sendRankingWriteSolo(
    RankingWriteStatus &status,
    const edNetRanking::SoloWriteRequest &request ) {
    // FUN_008773b0
    return sendRankingRequest( status, "RankingWriteSolo", request,
                               edNetRPC::RankingAUpdateStatsSolo() );
}

bool OnlineServices::sendRankingWriteMulti(
    RankingWriteStatus &status,
    const edNetRanking::MultiWriteRequest &request ) {
    // FUN_00877220
    return sendRankingRequest( status, "RankingWriteMulti", request,
                               edNetRPC::RankingAUpdateStatsMulti() );
}

bool OnlineServices::sendRankingReadChallByRank(
    RankingSoloResult &result, const edNetRanking::SoloRankRequest &request ) {
    // FUN_00877a10
    return sendRankingRequest( result, "RankingReadChallByRank", request,
                               edNetRPC::RankingAReadSoloChall() );
}

bool OnlineServices::sendRankingReadChallAroundUser(
    RankingSoloResult &result,
    const edNetRanking::SoloAroundRequest &request ) {
    // FUN_00877910
    return sendRankingRequest( result, "RankingReadChallByAroundUser", request,
                               edNetRPC::RankingAReadSoloChall() );
}

bool OnlineServices::sendRankingReadGlobalByRank(
    RankingGlobalResult &result,
    const edNetRanking::GlobalRankRequest &request ) {
    // FUN_008776f0
    return sendRankingRequest( result, "RankingReadGlobalByRank", request,
                               edNetRPC::RankingAReadGlobal() );
}

bool OnlineServices::sendRankingReadGlobalAroundUser(
    RankingGlobalResult &result,
    const edNetRanking::GlobalAroundRequest &request ) {
    // FUN_008775e0
    return sendRankingRequest( result, "RankingReadGlobalAroundUser", request,
                               edNetRPC::RankingAReadGlobal() );
}

bool OnlineServices::sendRankingReadGlobalByUsers(
    RankingGlobalResult &result,
    const edNetRanking::GlobalUsersRequest &request ) {
    // FUN_008774f0
    return sendRankingRequest( result, "RankingReadGlobalByUsers", request,
                               edNetRPC::RankingAReadGlobal() );
}

bool OnlineServices::sendStatsRequest( RankingRequest &result,
                                       const char *pName,
                                       edStore &message,
                                       const uint16_t replyID,
                                       const uint16_t altReplyID ) {
    result.reset();
    if ( Stats.IP == 0u ) {
        OTDU_LOG_DEBUG( "CSysMessageMgr::%s() =>FAILED Stats server not "
                        "available\n",
                        pName );
        result.fail();
        return false;
    }

    result.start();
    gpCP2PGameService->getActionClient().callAction(
        Stats, message, result.makeCallback( replyID, altReplyID ),
        GetTickCountMs(),
        uint32_t( gNetConfig.getFloat( "CLUB_STATS_TIMEOUT" ) * 1000.0f ),
        uint32_t( gNetConfig.getInt( "CLUB_STATS_MAXTRETRY" ) ) );
    return true;
}

bool OnlineServices::sendStatsMemberList( ClubMemberListResult &result,
                                          const uint32_t teamID ) {
    // FUN_00872ad0
    edStore message;
    message.updateCRC( edNetRPC::RStatsMemberList() );
    message.writeInteger( int32_t( teamID ) );
    return sendStatsRequest( result, "StatsMemberList", message,
                             edNetRPC::AStatsMemberList(),
                             edNetRPC::AStatsMemberListPlain() );
}

bool OnlineServices::sendStatsTeamAround(
    ClubTeamListResult &result,
    const uint32_t teamID,
    const uint32_t count,
    const edNetTeam::StatsTeamFilter &filter ) {
    // FUN_00872ef0
    edNetTeam::StatsTeamRequest request;
    request.StartOrTeam = teamID;
    request.Count = count;
    request.Filter = filter;
    edStore message;
    message.updateCRC( edNetRPC::RStatsTeamAround() );
    request.write( message );
    return sendStatsRequest( result, "StatsTeamAround", message,
                             edNetRPC::AStatsTeamAround(),
                             edNetRPC::AStatsTeamList() );
}

bool OnlineServices::sendStatsTeamList(
    ClubTeamListResult &result,
    const uint32_t startRank,
    const uint32_t count,
    const edNetTeam::StatsTeamFilter &filter ) {
    // FUN_00873000
    edNetTeam::StatsTeamRequest request;
    request.StartOrTeam = startRank;
    request.Count = count;
    request.Filter = filter;
    edStore message;
    message.updateCRC( edNetRPC::RStatsTeamList() );
    request.write( message );
    return sendStatsRequest( result, "StatsTeamList", message,
                             edNetRPC::AStatsTeamList(),
                             edNetRPC::AStatsTeamAround() );
}

bool OnlineServices::sendStatsMemberSetScore(
    ClubScoreWriteStatus &status,
    const edNetTeam::StatsMemberScoreUpdate &update ) {
    // FUN_00872c10
    edStore message;
    message.updateCRC( edNetRPC::RStatsMemberSetScore() );
    update.write( message );
    return sendStatsRequest( status, "StatsMemberSetScore", message,
                             edNetRPC::AStatsTeamSetScore(), 0u );
}

bool OnlineServices::sendStatsTeamSetScore(
    ClubScoreWriteStatus &status,
    const edNetTeam::StatsTeamScoreUpdate &update ) {
    // FUN_00873180
    edStore message;
    message.updateCRC( edNetRPC::RStatsTeamSetScore() );
    update.write( message );
    return sendStatsRequest( status, "StatsTeamSetScore", message,
                             edNetRPC::AStatsTeamSetScore(), 0u );
}

void FriendIDsStatus::reset() {
    bDone = false;
    bSuccess = false;
}

uint32_t FriendIDsStatus::findUserID( const uint64_t xuid ) const {
    // FUN_00871880
    const uint32_t numEntries = std::min( Count, kMaxEntries );
    for ( uint32_t i = 0; i < numEntries; i++ ) {
        if ( Entries[i].XUID == xuid ) {
            return Entries[i].UserID;
        }
    }
    return 0u;
}

void CarDealerFilterStatus::reset() {
    bDone = false;
    bSuccess = false;
    bComplete = false;
    for ( int32_t i = 0; i < kNumCars; i++ ) {
        CarIDs[i] = -1;
        Values[i] = 0u;
        Extras[i] = 0;
    }
}

bool OnlineServices::callTeam( const edStore &request,
                               std::shared_ptr<TeamRequestStatus> pStatus,
                               const uint16_t replyID,
                               const eTeamReplyPayload payload ) {
    *pStatus = TeamRequestStatus();
    if ( Team.IP == 0u ) {
        pStatus->bDone = true;
        return false;
    }

    const uint32_t intervalMs =
        uint32_t( gNetConfig.getFloat( "CLUB_TIMEOUT" ) * 1000.0f );
    const uint32_t retries =
        uint32_t( std::max( gNetConfig.getInt( "CLUB_MAXTRETRY" ), 1 ) );
    gpCP2PGameService->getActionClient().callAction(
        Team, request,
        [pStatus, replyID, payload]( const edNetActionClient::Reply &reply ) {
            // FUN_873940 .. 0x8757f0
            pStatus->bDone = true;
            pStatus->bSuccess = false;
            pStatus->bTimedOut = reply.Result != edNetActionClient::CR_Success;
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr ||
                 reply.pReply->getStreamCRC() != replyID ) {
                return;
            }
            edStore &stream = *reply.pReply;
            pStatus->Result = stream.readInteger();
            switch ( payload ) {
            case TRP_None:
                pStatus->bSuccess = pStatus->Result == edNetTeam::kResultOK;
                break;
            case TRP_Team:
                pStatus->bSuccess = pStatus->Result == edNetTeam::kResultOK &&
                                    pStatus->Team.parse( stream );
                break;
            case TRP_Member:
                pStatus->bSuccess = pStatus->Result == edNetTeam::kResultOK &&
                                    pStatus->Member.parse( stream );
                break;
            case TRP_MemberList:
                // a_teammember_enum: the int is the member count
                pStatus->bSuccess = edNetTeam::ParseMemberList(
                    stream, pStatus->Result, pStatus->Members );
                break;
            case TRP_FriendTeams: {
                const int32_t count = stream.readInteger();
                pStatus->bSuccess = edNetTeam::ParseFriendTeams(
                    stream, count, pStatus->FriendTeams );
                break;
            }
            }
        },
        GetTickCountMs(), intervalMs, retries );
    return true;
}

// FUN_00877e70: date sent with every club news, 500 ms x 2 retries
static constexpr const char *kCreateNewsDate = "2006-11-20";
static constexpr uint32_t kCreateNewsIntervalMs = 500u;
static constexpr uint32_t kCreateNewsRetries = 2u;

static void WriteTeamRequest( edStore &request,
                              const uint16_t requestID,
                              const uint32_t userID ) {
    request.updateCRC( requestID );
    request.writeInteger( int32_t( userID ) );
}

bool OnlineServices::sendTeamExist( std::shared_ptr<TeamRequestStatus> pStatus,
                                    const uint32_t userID,
                                    const edNetTeam::TeamDetails &team ) {
    // TeamExist 0x875850
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamExist(), userID );
    team.write( request );
    return callTeam( request, pStatus, edNetRPC::ATeamExist(), TRP_None );
}

bool OnlineServices::sendTeamAdd( std::shared_ptr<TeamRequestStatus> pStatus,
                                  const uint32_t userID,
                                  const edNetTeam::TeamDetails &team ) {
    // AddTeam 0x8756b0
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamAdd(), userID );
    team.write( request );
    return callTeam( request, pStatus, edNetRPC::ATeamAdd(), TRP_Team );
}

bool OnlineServices::sendTeamDelete( std::shared_ptr<TeamRequestStatus> pStatus,
                                     const uint32_t userID,
                                     const uint32_t teamID ) {
    // DeleteTeam 0x875520
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamDelete(), userID );
    request.writeInteger( int32_t( teamID ) );
    return callTeam( request, pStatus, edNetRPC::ATeamDelete(), TRP_None );
}

bool OnlineServices::sendTeamUpdate( std::shared_ptr<TeamRequestStatus> pStatus,
                                     const uint32_t userID,
                                     const edNetTeam::TeamDetails &team ) {
    // UpdateTeam 0x875380
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamUpdate(), userID );
    team.write( request );
    return callTeam( request, pStatus, edNetRPC::ATeamUpdate(), TRP_None );
}

bool OnlineServices::sendTeamDetails(
    std::shared_ptr<TeamRequestStatus> pStatus,
    const uint32_t userID,
    const uint32_t teamID ) {
    // FUN_875250
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamDetails(), userID );
    request.writeInteger( int32_t( teamID ) );
    return callTeam( request, pStatus, edNetRPC::ATeamDetails(), TRP_Team );
}

bool OnlineServices::sendTeamMemberAdd(
    std::shared_ptr<TeamRequestStatus> pStatus,
    const uint32_t userID,
    const edNetTeam::TeamMemberDetails &member ) {
    // FUN_874cf0
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamMemberAdd(), userID );
    member.write( request );
    return callTeam( request, pStatus, edNetRPC::ATeamMemberAdd(), TRP_Member );
}

bool OnlineServices::sendTeamMemberDelete(
    std::shared_ptr<TeamRequestStatus> pStatus,
    const uint32_t userID,
    const uint32_t teamID,
    const uint32_t memberID ) {
    // FUN_874b50
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamMemberDelete(), userID );
    request.writeInteger( int32_t( teamID ) );
    request.writeInteger( int32_t( memberID ) );
    return callTeam( request, pStatus, edNetRPC::ATeamMemberDelete(),
                     TRP_None );
}

bool OnlineServices::sendTeamMemberUpdate(
    std::shared_ptr<TeamRequestStatus> pStatus,
    const uint32_t userID,
    const edNetTeam::TeamMemberDetails &member ) {
    // FUN_8749b0
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamMemberUpdate(), userID );
    member.write( request );
    return callTeam( request, pStatus, edNetRPC::ATeamMemberUpdate(),
                     TRP_None );
}

bool OnlineServices::sendTeamMemberDetails(
    std::shared_ptr<TeamRequestStatus> pStatus,
    const uint32_t userID,
    const uint32_t memberID ) {
    // FUN_874880
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamMemberDetails(), userID );
    request.writeInteger( int32_t( memberID ) );
    return callTeam( request, pStatus, edNetRPC::ATeamMemberDetails(),
                     TRP_Member );
}

bool OnlineServices::sendTeamMemberEnum(
    std::shared_ptr<TeamRequestStatus> pStatus,
    const uint32_t userID,
    const uint32_t teamID ) {
    // FUN_8745a0
    edStore request;
    WriteTeamRequest( request, edNetRPC::RTeamMemberEnum(), userID );
    request.writeInteger( int32_t( teamID ) );
    return callTeam( request, pStatus, edNetRPC::ATeamMemberEnum(),
                     TRP_MemberList );
}

bool OnlineServices::sendCreateNews( std::shared_ptr<NewsPostStatus> pStatus,
                                     const uint32_t targetUser,
                                     const uint32_t targetTeam,
                                     const edNetNews::Entry &entry ) {
    // FUN_00877e70
    *pStatus = NewsPostStatus();
    if ( News.IP == 0u ) {
        return false;
    }

    edStore request;
    request.updateCRC( edNetRPC::RCreateNews() );
    request.writeInteger( int32_t( entry.SenderID ) );
    request.writeInteger( int32_t( targetUser ) );
    request.writeInteger( int32_t( targetTeam ) );
    request.writeString( kCreateNewsDate );
    entry.Title.write( request, edNetNews::kMaxTitleLength );
    entry.Text.write( request, edNetNews::kMaxTextLength );
    request.writeByte( entry.Kind );
    request.writeByte( entry.SubKind );
    request.writeString( entry.Line0.c_str() );
    request.writeString( entry.Line1.c_str() );
    request.writeULongLong( entry.SpotHashcode );
    request.writeString( entry.ClubName.c_str() );
    request.writeString( entry.SenderName.c_str() );
    request.writeInteger( int32_t( entry.TeamID ) );
    request.writeInteger( int32_t( entry.TargetID ) );

    gpCP2PGameService->getActionClient().callAction(
        News, request,
        [pStatus]( const edNetActionClient::Reply &reply ) {
            // FUN_873390
            pStatus->bDone = true;
            pStatus->bSuccess = false;
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr ||
                 reply.pReply->getStreamCRC() != edNetRPC::ACreateNews() ) {
                return;
            }
            edStore &stream = *reply.pReply;
            if ( stream.readByte() != 0u ) {
                return;
            }
            pStatus->NewsID = stream.readUInteger();
            pStatus->bSuccess = true;
        },
        GetTickCountMs(), kCreateNewsIntervalMs, kCreateNewsRetries );
    return true;
}

bool OnlineServices::sendFriendsTeams(
    std::shared_ptr<TeamRequestStatus> pStatus,
    const uint32_t userID,
    const std::vector<uint32_t> &friendIDs ) {
    // FUN_873ae0
    edStore request;
    WriteTeamRequest( request, edNetRPC::RFriendsTeams(), userID );
    request.writeInteger( int32_t( friendIDs.size() ) );
    for ( const uint32_t friendID : friendIDs ) {
        request.writeInteger( int32_t( friendID ) );
    }
    return callTeam( request, pStatus, edNetRPC::AFriendsTeams(),
                     TRP_FriendTeams );
}

bool OnlineServices::sendGetNextResource(
    std::shared_ptr<ResourceRequestStatus> pStatus,
    const uint32_t currentResourceID,
    const char *pPrefix,
    const uint16_t resourceType ) {
    // FUN_875b90
    *pStatus = ResourceRequestStatus();
    if ( Core.IP == 0u ) {
        pStatus->bDone = true;
        return false;
    }

    edStore message;
    edNetReplayStream::WriteGetNextResource( message, currentResourceID,
                                             pPrefix, resourceType );
    gpCP2PGameService->getActionClient().callAction(
        Core, message,
        [pStatus]( const edNetActionClient::Reply &reply ) {
            pStatus->bDone = true;
            pStatus->bSuccess = false;
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr ||
                 reply.pReply->getStreamCRC() !=
                     edNetRPC::AGetNextResource() ) {
                return;
            }
            reply.pReply->readByte();
            pStatus->bSuccess = pStatus->Resource.parse( *reply.pReply );
        },
        GetTickCountMs(), 500, 2 );
    return true;
}

bool OnlineServices::sendOpenViewerStream(
    std::shared_ptr<ViewerStreamStatus> pStatus,
    const uint32_t userID,
    const char *pUserName,
    const uint32_t streamID ) {
    // FUN_008723a0
    *pStatus = ViewerStreamStatus();
    if ( Replay.IP == 0u ) {
        pStatus->bDone = true;
        return false;
    }

    edStore message;
    edNetReplayStream::WriteOpenViewer( message, userID, pUserName, streamID );
    gpCP2PGameService->getActionClient().callAction(
        Replay, message,
        [pStatus]( const edNetActionClient::Reply &reply ) {
            // FUN_872330
            pStatus->bDone = true;
            pStatus->bSuccess = false;
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr ||
                 reply.pReply->getStreamCRC() !=
                     edNetRPC::AOpenViewerStream() ||
                 reply.pReply->readByte() == edNetReplayStream::kErrorFailed ) {
                return;
            }
            uint8_t buffer[edNetSocket::kMaxDatagramSize] = {};
            edStore state;
            state.bindExternalBuffer( buffer, sizeof( buffer ) );
            state.clear();
            if ( reply.pReply->popObjectNoAlloc( state ) ) {
                pStatus->StreamState.assign( state.getBuffer(),
                                             state.getBuffer() +
                                                 state.getWrittenSize() );
            }
            pStatus->bSuccess = true;
        },
        GetTickCountMs() );
    return true;
}

bool OnlineServices::sendCarDealerFilterCars( const uint64_t spotHashcode,
                                              const int32_t *pCarIDs ) {
    // FUN_00877c70
    carDealerFilter.reset();
    if ( CarDealer.IP == 0u ) {
        return false;
    }

    edStore message;
    message.updateCRC( edNetRPC::RCarDealerFilterCars() );
    message.writeULongLong( spotHashcode );
    for ( int32_t i = 0; i < CarDealerFilterStatus::kNumCars; i++ ) {
        if ( pCarIDs[i] != -1 ) {
            message.writeInteger( pCarIDs[i] );
        }
    }
    gpCP2PGameService->getActionClient().callAction(
        CarDealer, message,
        [this]( const edNetActionClient::Reply &reply ) {
            onCarDealerFilterReply( reply );
        },
        GetTickCountMs(), 500, 2 );
    return true;
}

void OnlineServices::onCarDealerFilterReply(
    const edNetActionClient::Reply &reply ) {
    // FUN_873280
    carDealerFilter.bDone = true;
    carDealerFilter.bSuccess = false;
    if ( reply.Result == edNetActionClient::CR_Success &&
         reply.pReply != nullptr &&
         reply.pReply->getStreamCRC() == edNetRPC::ACarDealerFilterCars() ) {
        edStore &stream = *reply.pReply;
        for ( int32_t i = 0;
              i < CarDealerFilterStatus::kNumCars && stream.isWithinBounds();
              i++ ) {
            carDealerFilter.CarIDs[i] = stream.readInteger();
            carDealerFilter.Values[i] = stream.readUInteger();
            carDealerFilter.Extras[i] = stream.readInteger();
        }
        carDealerFilter.bSuccess = stream.getStatus() == 0;
    }
    carDealerFilter.bComplete = true;
}

void OnlineServices::sendCarDealerBuy( const int32_t carID,
                                       const uint64_t spotHashcode ) {
    // FUN_00877ba0: the reply is ignored
    if ( CarDealer.IP == 0u ) {
        return;
    }

    edStore message;
    message.updateCRC( edNetRPC::RCarDealerBuy() );
    message.writeInteger( carID );
    message.writeULongLong( spotHashcode );
    gpCP2PGameService->getActionClient().callAction(
        CarDealer, message, []( const edNetActionClient::Reply & ) {},
        GetTickCountMs(), 500, 2 );
}

bool OnlineServices::sendGetServerTime(
    std::shared_ptr<ServerTimeStatus> pStatus ) {
    // FUN_00875f30
    *pStatus = ServerTimeStatus();
    if ( Stats.IP == 0u ) {
        OTDU_LOG_WARN( "CSysMessageMgr::GetTime() =>IsStatsServerAvailable = "
                       "False\n" );
        pStatus->bDone = true;
        return false;
    }

    edStore message;
    message.updateCRC( edNetRPC::RGetServerTime() );
    gpCP2PGameService->getActionClient().callAction(
        Stats, message,
        [pStatus]( const edNetActionClient::Reply &reply ) {
            // FUN_00875e70
            pStatus->bDone = true;
            pStatus->bSuccess = reply.Result == edNetActionClient::CR_Success;
            if ( !pStatus->bSuccess ) {
                return;
            }

            edStore *pReply = reply.pReply;
            if ( pReply == nullptr ||
                 pReply->getStreamCRC() != edNetRPC::AGetServerTime() ) {
                pStatus->bSuccess = false;
                return;
            }

            pStatus->TimeSec = pReply->readUInteger();
            pStatus->Field10 = pReply->readByte();
            for ( uint8_t &value : pStatus->Field14 ) {
                value = pReply->readByte();
            }
            pStatus->Field18 = pReply->readUInteger();
            for ( uint8_t &value : pStatus->Field1C ) {
                value = pReply->readByte();
            }
            pStatus->TimeSecGMT = pReply->readUInteger();
        },
        GetTickCountMs() );
    return true;
}

bool OnlineServices::sendLogStat( const char *pSection,
                                  const char *pEvent,
                                  const uint16_t status,
                                  const uint32_t count ) {
    // FUN_008726c0
    if ( Log.IP == 0u ) {
        return false;
    }

    char pClientName[Driver::kNicknameLength + 1] = "tdu_noname";
    IPlayerData *pLoadedSave = gpPlayerData->getLoadedSave();
    Driver *pDriver =
        ( pLoadedSave != nullptr ) ? pLoadedSave->getDriver() : nullptr;
    if ( pDriver != nullptr ) {
        strncpy( pClientName, pDriver->Nickname, Driver::kNicknameLength );
        pClientName[Driver::kNicknameLength] = '\0';
    }

    edStore message;
    message.updateCRC( edNetRPC::RLogStat() );
    message.writeString( pClientName );
    message.writeString( "TDU" );
    message.writeString( pSection );
    message.writeString( pEvent );
    message.writeUShort( status );
    message.writeInteger( int32_t( count ) );
    gpCP2PGameService->getActionClient().callActionUnreliable( Log, message );
    return true;
}

bool OnlineServices::sendFriendsGetIDs( const std::vector<uint64_t> &xuids ) {
    // FUN_00873840
    friendIDs.reset();
    if ( Team.IP == 0u ) {
        return false;
    }

    edNetFriends::FriendIDsRequest request;
    request.XUIDs = xuids;
    edStore message;
    request.write( message );
    gpCP2PGameService->getActionClient().callAction(
        Team, message,
        [this]( const edNetActionClient::Reply &reply ) {
            onFriendIDsReply( reply );
        },
        GetTickCountMs() );
    return true;
}

void OnlineServices::onFriendIDsReply( const edNetActionClient::Reply &reply ) {
    // FUN_00873670
    friendIDs.bDone = true;
    friendIDs.bSuccess = false;
    if ( reply.Result == edNetActionClient::CR_Success &&
         reply.pReply != nullptr ) {
        edNetFriends::FriendIDsReply ids;
        const bool bParsed = ids.parse( *reply.pReply );
        friendIDs.Count = uint32_t( std::min<size_t>(
            ids.Entries.size(), FriendIDsStatus::kMaxEntries ) );
        for ( uint32_t i = 0; i < friendIDs.Count; i++ ) {
            friendIDs.Entries[i].UserID = ids.Entries[i].UserID;
            friendIDs.Entries[i].XUID = ids.Entries[i].XUID;
        }
        friendIDs.bSuccess = bParsed;
        OTDU_LOG_DEBUG( "a_friends_getids: %u friend(s)%s\n", friendIDs.Count,
                        bParsed ? "" : " (malformed)" );
    }
    gpEdNetGamespyManager->setFriendIDsSynced( true );
}

bool OnlineServices::sendSavegameRequest(
    SavegameRequest &request,
    const char *pName,
    const uint16_t requestCRC,
    const uint16_t replyCRC,
    const uint32_t userID,
    const PlayerSaveDescriptor &descriptor ) {
    if ( Savegame.IP == 0u ) {
        OTDU_LOG_DEBUG( "CSysMessageMgr::%s() =>IsSavegameServerAvailable = "
                        "False\n",
                        pName );
        request.bDone = true;
        request.bSuccess = false;
        return false;
    }

    edStore message;
    message.updateCRC( requestCRC );
    message.writeInteger( int32_t( userID ) );
    descriptor.serialize( message );

    request.bInFlight = true;
    gpCP2PGameService->getActionClient().callAction(
        Savegame, message,
        [&request, replyCRC]( const edNetActionClient::Reply &reply ) {
            request.onActionComplete( reply, replyCRC );
        },
        GetTickCountMs() );
    return true;
}
