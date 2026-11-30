// Server test client:
//   1. proxy handshake
//   2. service discovery
//   3. echo
//   4. N reliable calls of OpenTDU::r_debug_counter (de-duplication check)
//   5. NetBuffer download of OpenTDU::r_debug_netbuffer (content check)

#include "shared.h"

#include "rpc/debug_requests.h"

#include "core/arg_parser.h"
#include "core/ed_store.h"
#include "online/net/ed_net_action.h"
#include "online/net/ed_net_netbuffer.h"
#include "online/net/ed_net_proxy.h"
#include "online/net/ed_net_rpc.h"
#include "online/net/opentdu_rpc.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_resource_orb.h"
#include "online/net/ed_net_session_master.h"
#include "online/net/ed_net_gps_tracker.h"
#include "online/net/ed_net_ebay.h"
#include "online/net/ed_net_news.h"
#include "online/net/ed_net_replay_stream.h"
#include "online/net/ed_net_team.h"
#include "online/net/ed_net_custom_challenge.h"
#include "rpc/replay_stream_requests.h"
#include "rpc/news_requests.h"
#include "online/net/ed_net_friends.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <memory>

bool gBreakOnAssertFailure = false;
bool gDisableAssert = false;

static std::string gServerHost = "127.0.0.1";
static uint16_t gServerPort = edNetProxyProtocol::kDefaultPort;
static uint32_t gStepTimeoutMs = 60000;
static uint32_t gNumCalls = 50;
static uint32_t gNetBufferSize = 64 * 1024;
static bool gbDebugRPCs = false;
static std::string gIdentityNick;
static std::string gIdentityPassword = "secret";
static int32_t gExpectIdentityError = -1;
static bool gbFullLogin = false;
static int32_t gExpectNetConfigTimeout = 2500;
static float gSimulatedLoss = 0.0f;
static float gSimulatedDuplication = 0.0f;
static bool gbP2PLoopback = false;
static bool gbFreeRidePair = false;
static bool gbGPSTracker = false;
static bool gbChallenge = false;
static bool gbFriends = false;
static bool gbEbay = false;
static bool gbNews = false;
static bool gbClubs = false;
static bool gbDriveIn = false;
static bool gbReplayStream = false;
static std::string gReplayStreamHost;
static int64_t gNewsClubTarget = -1;
static std::string gNewsExpectBroadcast;
static int64_t gEbayBuyFrom = -1;
static int64_t gEbayListCar = -1;
static bool gbBotsFriendAccept = false;
// Packed avatar desc dumped by the client (-p2p_dump_avatar)
static std::vector<uint8_t> gBotsAvatarDesc;
static uint32_t gBotsFriendRequestTarget = 0u;
static int32_t gRelayPairMode = -1;
// The server runs with -relay 1 (its default): it sends no
// e_request_nat_forward. -server_direct for a server started with -relay 0.
static bool gbServerRelaysAll = true;
// -bots <n>: headless P2P peers joining a real client's freeride session.
static int32_t gNumBots = 0;
static float gBotsCenter[3] = { 3432.8f, 373.66f, 18929.5f };
static int32_t gBotsCarID = 1012;
static float gBotsRateHz = 20.0f;
static uint32_t gBotsDurationS = 120u;
static std::string gBotsReplayStream;
static int32_t gBotsRelayMode = 1;
// Multiplies the circle radii (12 + 4 * (i % 8) m).
static float gBotsSpread = 1.0f;
// -bots_park: standing still on a grid (8 per row, 5 m apart, rows 10 m apart,
// facing +Z) starting at -bots_pos instead of driving circles.
static bool gbBotsParked = false;
static int32_t gBotsColumns = 8;
// -bots_vary_cars: one base-game car per bot (DB ID_Car) instead of -bots_car.
static bool gbBotsVaryCars = false;
static constexpr int32_t kBotCarIDs[] = {
    101, 102, 103, 105, 106, 107, 108, 109, 110, 111, 112,
    113, 114, 115, 116, 117, 118, 200, 201, 202, 203, 205,
    206, 207, 208, 209, 210, 211, 212, 213, 214, 215 };
static std::vector<std::string> gCRCSignatures;

static CmdLineArg CmdLineArgServer( "server", []( const char *pArg ) {
    gServerHost = pArg;
} );
static CmdLineArg CmdLineArgPort( "port", []( const char *pArg ) {
    gServerPort = uint16_t( atoi( pArg ) );
} );
static CmdLineArg CmdLineArgTimeout( "timeout", []( const char *pArg ) {
    gStepTimeoutMs = uint32_t( atoi( pArg ) );
} );
static CmdLineArg CmdLineArgCalls( "calls", []( const char *pArg ) {
    gNumCalls = uint32_t( atoi( pArg ) );
} );
static CmdLineArg CmdLineArgNetBufferSize( "netbuffer_size",
                                           []( const char *pArg ) {
                                               gNetBufferSize =
                                                   uint32_t( atoi( pArg ) );
                                           } );
static CmdLineArg CmdLineArgDebugRPCs( "debug_rpcs", []( const char *pArg ) {
    gbDebugRPCs = true;
} );
static CmdLineArg CmdLineArgIdentityNick( "identity_nick",
                                          []( const char *pArg ) {
                                              gIdentityNick = pArg;
                                          } );
static CmdLineArg CmdLineArgIdentityPassword( "identity_password",
                                              []( const char *pArg ) {
                                                  gIdentityPassword = pArg;
                                              } );
static CmdLineArg CmdLineArgExpectError( "expect_error",
                                         []( const char *pArg ) {
                                             gExpectIdentityError =
                                                 atoi( pArg );
                                         } );
static CmdLineArg CmdLineArgFullLogin( "full_login", []( const char *pArg ) {
    gbFullLogin = true;
} );
static CmdLineArg CmdLineArgExpectTimeout( "expect_ednet_timeout",
                                           []( const char *pArg ) {
                                               gExpectNetConfigTimeout =
                                                   atoi( pArg );
                                           } );
static CmdLineArg CmdLineArgLoss( "sim_loss", []( const char *pArg ) {
    gSimulatedLoss = float( atof( pArg ) );
} );
static CmdLineArg CmdLineArgCRC( "crc", []( const char *pArg ) {
    gCRCSignatures.push_back( pArg );
} );
static CmdLineArg CmdLineArgP2PLoopback( "p2p_loopback",
                                         []( const char *pArg ) {
                                             gbP2PLoopback = true;
                                         } );
static CmdLineArg CmdLineArgFreeRidePair( "freeride_pair",
                                          []( const char *pArg ) {
                                              gbFreeRidePair = true;
                                          } );
// -club_game <teamID>: create an intra-club game (RaceMode 3) for that club on
// a challenge spot and hold it (GMClub members' games list test). The
// probe joins the club first (self-join authorized by the president).
static uint32_t gClubGameTeam = 0u;
// -club_game_inter: host an inter-club game (RaceMode 2) instead, as
// "InterClubHost" for its own club (created as "PROBE CLUB" when needed), so
// other clubs' INTER CLUB lists show it
static bool gbClubGameInter = false;
static CmdLineArg CmdLineArgClubGameInter( "club_game_inter",
                                           []( const char * ) {
                                               gbClubGameInter = true;
                                           } );
// -club_lobby_host <teamID>: like -club_game (intra), but the probe also acts
// as the P2P host of the game (answers r_p2plogin with session infos, keeps
// peers alive), so a club member can join it from the INTRA CLUB list
// -club_rating_selftest: edNetTeam::ComputeClubRatingDelta (FUN_00881160)
// against hand-computed values (offline, no server needed)
static bool gbClubRatingSelfTest = false;
static CmdLineArg CmdLineArgClubRatingSelfTest( "club_rating_selftest",
                                                []( const char * ) {
                                                    gbClubRatingSelfTest = true;
                                                } );
// -club_stats <teamID>: Stats::r_stats_member_list / team_list / team_around
// on that club (CL-M5 server reads)
static uint32_t gClubStatsTeam = 0u;
// -club_stats_write [-club_stats <other team>]: score writes on the probe's
// own club (clamp, rank change, member score, rejected foreign writes)
static bool gbClubStatsWrite = false;
static CmdLineArg CmdLineArgClubStatsWrite( "club_stats_write",
                                            []( const char * ) {
                                                gbClubStatsWrite = true;
                                            } );
static CmdLineArg CmdLineArgClubStats( "club_stats", []( const char *pArg ) {
    gClubStatsTeam = uint32_t( strtoul( pArg, nullptr, 10 ) );
} );
// -club_visit <N>: N probe visitors of one club ("VISIT CLUB") find the first
// hosted inter-club game (or -club_visit_game <id>) and join it like a
// visiting group (r_JoinFree, P2P login, e_inter_club_info); -club_visit_rival
// adds one visitor of a second club ("RIVAL CLUB") that the host must refuse
static int32_t gClubVisitors = 0;
static uint32_t gClubVisitGameID = 0u;
static bool gbClubVisitRival = false;
static CmdLineArg CmdLineArgClubVisit( "club_visit", []( const char *pArg ) {
    gClubVisitors = std::max( atoi( pArg ), 1 );
} );
static CmdLineArg
    CmdLineArgClubVisitGame( "club_visit_game", []( const char *pArg ) {
        gClubVisitGameID = uint32_t( strtoul( pArg, nullptr, 10 ) );
    } );
static CmdLineArg CmdLineArgClubVisitRival( "club_visit_rival",
                                            []( const char * ) {
                                                gbClubVisitRival = true;
                                            } );
static bool gbClubLobbyHost = false;
static CmdLineArg
    CmdLineArgClubLobbyHost( "club_lobby_host", []( const char *pArg ) {
        gbClubLobbyHost = true;
        gClubGameTeam = uint32_t( strtoul( pArg, nullptr, 10 ) );
    } );
// -club_game_spot <8 char spot id>: challenge spot of the hosted club game
// (default RSFE0029, a race spot with a database name)
static char gClubGameSpot[9] = "RSFE0029";
static CmdLineArg CmdLineArgClubGameSpot( "club_game_spot",
                                          []( const char *pArg ) {
                                              strncpy( gClubGameSpot, pArg, 8 );
                                          } );
// -club_game_coll <0|1>: collisions of the hosted club game (default 1)
static int32_t gClubGameCollisions = 1;
static CmdLineArg CmdLineArgClubGameColl( "club_game_coll",
                                          []( const char *pArg ) {
                                              gClubGameCollisions =
                                                  atoi( pArg ) != 0 ? 1 : 0;
                                          } );
static CmdLineArg CmdLineArgClubGame( "club_game", []( const char *pArg ) {
    gClubGameTeam = uint32_t( strtoul( pArg, nullptr, 10 ) );
} );
// -club_search <teamID>: run the GMClub intra/inter-club searches (any / on /
// off collisions) for that club and print the rows
static uint32_t gClubSearchTeam = 0u;
static CmdLineArg CmdLineArgClubSearch( "club_search", []( const char *pArg ) {
    gClubSearchTeam = uint32_t( strtoul( pArg, nullptr, 10 ) );
} );
static CmdLineArg CmdLineArgChallenge( "challenge", []( const char *pArg ) {
    gbChallenge = true;
} );
// -logstat: sends coreresquests::r_logstat (unreliable, no answer: check the
// server log) and checks Stats::r_getservertime
static bool gbLogStat = false;
static CmdLineArg CmdLineArgLogStat( "logstat",
                                     []( const char * ) { gbLogStat = true; } );
// -user_stats: sends Stats::e_user_statistics_update_v2 for the probe account
// and for another user id (refused); check the server user_statistics table
static bool gbUserStats = false;
static CmdLineArg CmdLineArgUserStats( "user_stats", []( const char * ) {
    gbUserStats = true;
} );
// -news: News::r_getlastnewsbuffer (the server needs -debug_rpcs)
static CmdLineArg CmdLineArgNews( "news",
                                  []( const char * ) { gbNews = true; } );

// -news_expect_broadcast <text>: -news also checks the server's
// -news_broadcast login popup
static CmdLineArg CmdLineArgNewsExpectBroadcast( "news_expect_broadcast",
                                                 []( const char *pArg ) {
                                                     gNewsExpectBroadcast =
                                                         pArg;
                                                 } );

// -news_club <user id>: posts club news for that user (invite, joined
// "ProbeClub", kicked; the server needs -debug_rpcs)
static CmdLineArg CmdLineArgNewsClub( "news_club", []( const char *pArg ) {
    gNewsClubTarget = atoll( pArg );
} );

// -bots_replay_stream <name>: bot 1 creates that replay stream once playing
// and sends CP2GameAction::e_openreplaystream_cmd to its peers
static CmdLineArg CmdLineArgBotsReplayStream( "bots_replay_stream",
                                              []( const char *pArg ) {
                                                  gBotsReplayStream = pArg;
                                              } );

// -clubs: coreresquests::team_* / club_* + News::r_createnews
static CmdLineArg CmdLineArgClubs( "clubs",
                                   []( const char * ) { gbClubs = true; } );

// -drivein: Database::*custom_challenge* + ednetresourceorb uploads
static CmdLineArg CmdLineArgDriveIn( "drivein",
                                     []( const char * ) { gbDriveIn = true; } );

// -replay_stream_host <name>: creates that stream and keeps it open for
// -bots_duration seconds (TDU TV viewer tests)
static CmdLineArg CmdLineArgReplayStreamHost( "replay_stream_host",
                                              []( const char *pArg ) {
                                                  gReplayStreamHost = pArg;
                                              } );

// -replay_stream: coreresquests::*_replay_stream + TDU TV resources
static CmdLineArg CmdLineArgReplayStream( "replay_stream", []( const char * ) {
    gbReplayStream = true;
} );

// -ebay: Database:: eBay listings (the server needs -car_table)
static CmdLineArg CmdLineArgEbay( "ebay",
                                  []( const char * ) { gbEbay = true; } );

// -ebay_list <car id>: lists that car (price 5000) as "EbaySeller"
static CmdLineArg CmdLineArgEbayList( "ebay_list", []( const char *pArg ) {
    gEbayListCar = atoll( pArg );
} );

// -ebay_buy_from <user id>: buys the first car that user lists (60 s)
static CmdLineArg CmdLineArgEbayBuyFrom( "ebay_buy_from",
                                         []( const char *pArg ) {
                                             gEbayBuyFrom = atoll( pArg );
                                         } );

static CmdLineArg CmdLineArgFriends( "friends", []( const char *pArg ) {
    gbFriends = true;
} );
static CmdLineArg CmdLineArgBotsAvatar( "bots_avatar", []( const char *pArg ) {
    FILE *pFile = fopen( pArg, "rb" );
    if ( pFile == nullptr ) {
        OTDU_LOG_ALWAYS( "Cannot open avatar desc %s\n", pArg );
        return;
    }
    uint8_t buffer[0x200];
    const size_t size = fread( buffer, 1, sizeof( buffer ), pFile );
    fclose( pFile );
    gBotsAvatarDesc.assign( buffer, buffer + size );
} );
// Bots answer every friend request with "accept"
static CmdLineArg CmdLineArgBotsFriendAccept( "bots_friend_accept",
                                              []( const char *pArg ) {
                                                  gbBotsFriendAccept = true;
                                              } );
// The last bot asks that profile id to be its friend, 15 s after joining
static CmdLineArg
    CmdLineArgBotsFriendRequest( "bots_friend_request", []( const char *pArg ) {
        gBotsFriendRequestTarget = uint32_t( strtoul( pArg, nullptr, 10 ) );
    } );
static CmdLineArg CmdLineArgGPSTracker( "gps_tracker", []( const char *pArg ) {
    gbGPSTracker = true;
} );
static CmdLineArg CmdLineArgServerRelay( "server_relay_all",
                                         []( const char *pArg ) {
                                             gbServerRelaysAll = true;
                                         } );
static CmdLineArg CmdLineArgServerDirect( "server_direct",
                                          []( const char *pArg ) {
                                              gbServerRelaysAll = false;
                                          } );
static CmdLineArg CmdLineArgBots( "bots", []( const char *pArg ) {
    gNumBots = atoi( pArg );
} );
static CmdLineArg CmdLineArgBotsPos( "bots_pos", []( const char *pArg ) {
    sscanf( pArg, "%f,%f,%f", &gBotsCenter[0], &gBotsCenter[1],
            &gBotsCenter[2] );
} );
static CmdLineArg CmdLineArgBotsCar( "bots_car", []( const char *pArg ) {
    gBotsCarID = atoi( pArg );
} );
static CmdLineArg CmdLineArgBotsRate( "bots_rate", []( const char *pArg ) {
    gBotsRateHz = float( atof( pArg ) );
} );
static CmdLineArg CmdLineArgBotsDuration( "bots_duration",
                                          []( const char *pArg ) {
                                              gBotsDurationS =
                                                  uint32_t( atoi( pArg ) );
                                          } );
static CmdLineArg CmdLineArgBotsColumns( "bots_columns",
                                         []( const char *pArg ) {
                                             gBotsColumns =
                                                 std::max( atoi( pArg ), 1 );
                                         } );
static CmdLineArg CmdLineArgBotsPark( "bots_park", []( const char *pArg ) {
    gbBotsParked = true;
} );
static CmdLineArg CmdLineArgBotsVaryCars( "bots_vary_cars",
                                          []( const char *pArg ) {
                                              gbBotsVaryCars = true;
                                          } );
static CmdLineArg CmdLineArgBotsSpread( "bots_spread", []( const char *pArg ) {
    gBotsSpread = float( atof( pArg ) );
} );
// -bots_club <teamID>: the bots create-or-join that club's GMClub session
// (Version "CLUB_<team> " + version, bbox {1000,1000,2000,2000}, FUN_007aa890)
// -bots_race <seconds>: bots declare ready in the lobby, follow the race state
// sync and report a finish (race over) that many seconds after the start
static int32_t gBotsFinishAfterS = 0;
// -bots_join_club_game: from the club house, the bots search the intra-club
// games of -bots_club and join the first one (the main client hosts it)
static bool gbBotsJoinClubGame = false;
static CmdLineArg CmdLineArgBotsJoinClubGame( "bots_join_club_game",
                                              []( const char * ) {
                                                  gbBotsJoinClubGame = true;
                                              } );
static CmdLineArg CmdLineArgBotsRace( "bots_race", []( const char *pArg ) {
    gBotsFinishAfterS = atoi( pArg );
} );
static uint32_t gBotsClubTeam = 0u;
static CmdLineArg CmdLineArgBotsClub( "bots_club", []( const char *pArg ) {
    gBotsClubTeam = uint32_t( strtoul( pArg, nullptr, 10 ) );
} );
static CmdLineArg CmdLineArgBotsRelay( "bots_relay", []( const char *pArg ) {
    gBotsRelayMode = atoi( pArg );
} );
static CmdLineArg CmdLineArgRelayPair( "relay_pair", []( const char *pArg ) {
    gRelayPairMode = atoi( pArg );
} );
static CmdLineArg CmdLineArgDuplication( "sim_dup", []( const char *pArg ) {
    gSimulatedDuplication = float( atof( pArg ) );
} );

// Same "vX.Y.<build>" layout as TestDrive::GetVersion(), so a server running
// with -min_client_build accepts the probe built from the same commit
static std::string gClientVersion =
    "OpenTDU netprobe v0.0." OTDU_BUILD_NUMBER " " OTDU_COMMIT_HASH;
static CmdLineArg CmdLineArgClientVersion( "client_version",
                                           []( const char *pArg ) {
                                               gClientVersion = pArg;
                                           } );

static uint64_t GetTimeMs() {
    static const auto kStart = std::chrono::steady_clock::now();
    return uint64_t( std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - kStart )
                         .count() );
}

class ProbeListener : public edNetProxyListener {
public:
    bool bConnected = false;
    bool bFailed = false;

    void buildHello( edNetProxyProtocol::Hello &outHello ) override {
        memset( &outHello, 0, sizeof( outHello ) );
        strncpy( outHello.Version, gClientVersion.c_str(),
                 sizeof( outHello.Version ) - 1 );
        strncpy( outHello.CDKey, "PROBE", sizeof( outHello.CDKey ) - 1 );
        strncpy( outHello.PlayerName, "netprobe",
                 sizeof( outHello.PlayerName ) - 1 );
    }

    void onProxyConnected( const edNetAddress &coreAddress ) override {
        bConnected = true;
    }

    void onProxyError( const int32_t errorCode,
                       const char *pMessage ) override {
        OTDU_LOG_ALWAYS( "Handshake error %d (%s)\n", errorCode,
                         pMessage != nullptr ? pMessage : "no message" );
        bFailed = true;
    }
};

class Probe {
public:
    edNetSocket Socket;
    ProbeListener Listener;
    edNetProxy Proxy;
    edNetActionClient Actions;
    edNetNetBufferClient NetBuffers;
    edNetNetBufferBank Bank;
    edNetResourceORB ResourceORB;
    uint32_t NumEchoReplies = 0u;
    uint32_t ProfileID = 0u;
    uint32_t IdentityTeamID = 0u;
    edNetAddress TeamAddress;
    std::string Nick;
    std::vector<std::vector<uint8_t>> Inbox;
    std::vector<edNetAddress> InboxSenders;
    uint32_t NumRawDatagrams = 0u;

    Probe()
        : Actions( Proxy ),
          NetBuffers( Proxy ),
          Bank( Proxy ),
          ResourceORB( Actions ),
          Nick( gIdentityNick ) {
        Actions.setRequestHandler(
            [this]( edNetActionClient::Request &request ) {
                const uint8_t *pData = request.Message.getBuffer();
                Inbox.emplace_back( pData,
                                    pData + request.Message.getWrittenSize() );
                InboxSenders.push_back( request.Sender );
                return true;
            } );
    }

    void pumpOnce() {
        uint8_t datagram[edNetSocket::kMaxDatagramSize];
        uint8_t payload[edNetSocket::kMaxDatagramSize];
        edNetAddress sender;
        int32_t size = 0;
        while ( ( size = Socket.receiveFrom( sender, datagram,
                                             sizeof( datagram ) ) ) > 0 ) {
            edNetAddress source;
            uint32_t payloadLength = 0u;
            if ( !Proxy.onDatagram( sender, datagram, uint32_t( size ), source,
                                    payload, payloadLength ) ) {
                NumRawDatagrams++;
                continue;
            }
            if ( payloadLength == 0u ) {
                continue;
            }

            edStore message;
            message.bindExternalBuffer( payload, payloadLength );
            if ( Actions.onMessage( source, message ) ||
                 NetBuffers.onMessage( source, message ) ||
                 Bank.onMessage( source, message ) ) {
                continue;
            }

            if ( message.getStreamCRC() == edNetRPC::AEcho() ) {
                NumEchoReplies++;
            } else {
                OTDU_LOG_ALWAYS( "Unexpected message %04X from %s\n",
                                 message.getStreamCRC(),
                                 source.toString().c_str() );
            }
        }

        const uint64_t now = GetTimeMs();
        Proxy.tick( now );
        Actions.tick( now );
        NetBuffers.tick( now );
        Bank.tick( now );
        ResourceORB.tick( now );
    }

    // Pumps until bDone becomes true, or fails after gStepTimeoutMs.
    template <typename Predicate_t>
    bool pumpUntil( const char *pStepName, Predicate_t bDone ) {
        const uint64_t start = GetTimeMs();
        while ( !bDone() ) {
            if ( Listener.bFailed || GetTimeMs() > start + gStepTimeoutMs ) {
                OTDU_LOG_ALWAYS( "[FAIL] %s\n", pStepName );
                return false;
            }
            pumpOnce();
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        OTDU_LOG_ALWAYS( "[OK] %s (%llu ms)\n", pStepName,
                         GetTimeMs() - start );
        return true;
    }

    bool runDiscovery() {
        edStore request;
        request.updateCRC( edNetRPC::RGetRequestHandlersEx() );
        request.writeInteger( 0 );
        request.writeULongLong( Proxy.getSessionID() );
        for ( uint32_t i = 0; i < edNetRPC::kMaxRequestHandlers; i++ ) {
            const uint16_t requestedID =
                ( i < edNetRPC::kNumRequestHandlerSignatures )
                    ? edNetRPC::MessageID(
                          edNetRPC::kRequestHandlerSignatures[i] )
                    : 0u;
            request.writeUShort( requestedID );
        }

        bool bDone = false;
        bool bSuccess = false;
        uint32_t numHandlers = 0u;
        // Retail retry policy for discovery after the first attempt
        // (1500 ms x 7).
        Actions.callAction(
            Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                bDone = true;
                if ( reply.Result != edNetActionClient::CR_Success ||
                     reply.pReply == nullptr ||
                     reply.pReply->getStreamCRC() !=
                         edNetRPC::AGetRequestHandlersEx() ) {
                    return;
                }

                while ( reply.pReply->getReadCursor() <
                        reply.pReply->getWrittenSize() ) {
                    const uint16_t handlerID = reply.pReply->readUShort();
                    edNetAddress handler;
                    handler.IP = reply.pReply->readUInteger();
                    handler.Port = reply.pReply->readUShort();
                    if ( handlerID == edNetRPC::RTeamAdd() ) {
                        TeamAddress = handler;
                    }
                    if ( handler.isValid() ) {
                        Proxy.registerRoute( handler );
                    }
                    numHandlers++;
                }
                bSuccess =
                    numHandlers == edNetRPC::kNumRequestHandlerSignatures;
            },
            GetTimeMs(), 1500, 7 );

        return pumpUntil( "Service discovery", [&]() { return bDone; } ) &&
               bSuccess;
    }

    bool runEcho() {
        // Echo is unreliable: resend every second until one answer arrives.
        uint64_t lastSendMs = 0ull;
        uint32_t numSent = 0u;
        return pumpUntil( "Echo", [&]() {
            if ( NumEchoReplies > 0u ) {
                return true;
            }
            const uint64_t now = GetTimeMs();
            if ( numSent == 0u || now > lastSendMs + 1000 ) {
                edStore echo;
                echo.updateCRC( edNetRPC::REcho() );
                Proxy.send( Proxy.getCoreAddress(), echo );
                lastSendMs = now;
                numSent++;
            }
            return false;
        } );
    }

    // OpenTDU::Identity::r_login (mode 0). Prints the error / profile id;
    // fails if -expect_error is set and does not match.
    bool runIdentity() {
        edStore request;
        request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kIdentityLogin ) );
        request.writeString( Nick.c_str() );
        request.writeString( "probe@opentdu" );
        request.writeString( gIdentityPassword.c_str() );
        request.writeString( "PROBE" );
        request.writeByte( 0 );

        bool bDone = false;
        int32_t error = -1;
        uint32_t profileID = 0u;
        Actions.callAction(
            Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                bDone = true;
                if ( reply.Result == edNetActionClient::CR_Success &&
                     reply.pReply != nullptr &&
                     reply.pReply->getStreamCRC() ==
                         edNetRPC::MessageID(
                             OpenTDURPC::kIdentityLoginReply ) ) {
                    error = reply.pReply->readByte();
                    profileID = reply.pReply->readUInteger();
                    ProfileID = profileID;
                }
            },
            GetTimeMs(), 1500, 7 );

        if ( !pumpUntil( "Identity login", [&]() { return bDone; } ) ) {
            return false;
        }
        OTDU_LOG_ALWAYS( "Identity '%s': error %d, profile %u\n", Nick.c_str(),
                         error, profileID );
        const int32_t expected =
            ( gExpectIdentityError >= 0 ) ? gExpectIdentityError : 0;
        return error == expected;
    }

    bool runSavegame( const uint32_t userID,
                      const uint16_t requestCRC,
                      const uint16_t replyCRC ) {
        edStore request;
        request.updateCRC( requestCRC );
        request.writeInteger( int32_t( userID ) );
        request.writeInteger( 7 );
        request.writeInteger( 42 );
        request.writeInteger( 123456 );
        request.writeInteger( 1 );
        request.writeInteger( 3 );
        request.writeInteger( 0x3e7 );
        request.writeULongLong( 0xffffffffffffffffull );
        for ( uint16_t carID : { 0x3e7, 0x5dc, 0x123 } ) {
            request.writeUShort( carID );
        }

        bool bDone = false;
        bool bAccepted = false;
        Actions.callAction(
            Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                bAccepted = reply.Result == edNetActionClient::CR_Success &&
                            reply.pReply != nullptr &&
                            reply.pReply->getStreamCRC() == replyCRC &&
                            reply.pReply->readByte() > 0;
                bDone = true;
            },
            GetTimeMs(), 500, 6 );
        if ( !pumpUntil( "Savegame request", [&]() { return bDone; } ) ) {
            return false;
        }

        OTDU_LOG_ALWAYS( "Savegame %04X: %s\n", requestCRC,
                         bAccepted ? "accepted" : "refused" );
        return bAccepted;
    }

    bool runNewGame( const uint32_t newGameUserID, const bool bExpectReply ) {
        edStore request;
        request.updateCRC( edNetRPC::RNewGame() );
        request.writeInteger( int32_t( newGameUserID ) );

        bool bDone = false;
        bool bAcked = false;
        Actions.callAction(
            Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                bAcked = reply.Result == edNetActionClient::CR_Success &&
                         reply.pReply != nullptr &&
                         reply.pReply->getStreamCRC() == edNetRPC::RNewGame();
                bDone = true;
            },
            GetTimeMs(), 500, bExpectReply ? 6 : 2 );
        if ( !pumpUntil( "r_newgame", [&]() { return bDone; } ) ) {
            return false;
        }

        OTDU_LOG_ALWAYS( "r_newgame(%u): %s (expected %s)\n", newGameUserID,
                         bAcked ? "acked" : "no reply",
                         bExpectReply ? "acked" : "no reply" );
        return bAcked == bExpectReply;
    }

    // GSOnline::sendLogin -> a_login + identity NetBuffer, then the
    // netconfig.xml download (OnlineServices::requestNetConfig).
    bool runFullLogin() {
        edStore request;
        request.updateCRC( edNetRPC::RLoginPC() );
        request.writeString( Nick.c_str() );
        request.writeString( "edenpwd" );
        request.writeInteger( 0 );
        request.writeULongLong( uint64_t( ProfileID ) );
        request.writeByte( 0 );
        request.writeString( "PROBE" );

        std::vector<uint8_t> identity;
        bool bDone = false;
        bool bLoggedIn = false;
        uint32_t serverTime = 0u;
        Actions.callAction(
            Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                if ( reply.Result != edNetActionClient::CR_Success ||
                     reply.pReply == nullptr ||
                     reply.pReply->getStreamCRC() != edNetRPC::ALogin() ||
                     reply.pReply->readByte() != 1 ) {
                    bDone = true;
                    return;
                }
                serverTime = reply.pReply->readUInteger();
                if ( reply.pReply->readByte() == 0 ) {
                    bDone = true;
                    return;
                }
                identity.resize( reply.BufferSize );
                NetBuffers.getNetBuffer(
                    Proxy.getCoreAddress(), reply.BufferID, identity.data(),
                    reply.BufferSize,
                    [&]( const bool bOk ) {
                        bLoggedIn = bOk;
                        bDone = true;
                    },
                    GetTimeMs() );
            },
            GetTimeMs(), 1500, 4 );
        if ( !pumpUntil( "r_login_pc + identity record",
                         [&]() { return bDone; } ) ||
             !bLoggedIn ) {
            return false;
        }

        edStore record;
        record.bindExternalBuffer( identity.data(),
                                   uint32_t( identity.size() ) );
        record.seek( 0 );
        const uint32_t userID = record.readUInteger();
        char nick[33] = {};
        record.readStringNoAlloc( nick, 32 );
        const uint32_t teamID = record.readUInteger();
        const uint64_t teamSpot = record.readULongLong();
        OTDU_LOG_ALWAYS( "Identity record: user %u, nick '%s', team %u, "
                         "spot %llu, server time %u\n",
                         userID, nick, teamID, (unsigned long long)teamSpot,
                         serverTime );
        if ( userID != ProfileID || Nick.size() != strlen( nick ) ) {
            return false;
        }
        IdentityTeamID = teamID;

        if ( !runNewGame( userID, true ) ||
             !runNewGame( userID + 1u, false ) ) {
            return false;
        }

        if ( !runSavegame( userID, edNetRPC::SavegameRCheck(),
                           edNetRPC::SavegameACheck() ) ||
             !runSavegame( userID, edNetRPC::SavegameRSave(),
                           edNetRPC::SavegameASave() ) ) {
            return false;
        }

        uint8_t xml[0x1000] = {};
        bool bFileDone = false;
        bool bFileOk = false;
        ResourceORB.setFacility( 2 );
        ResourceORB.setUserID( 0x494707d4 );
        ResourceORB.setFileName( "netconfig.xml" );
        ResourceORB.setPeer( Proxy.getCoreAddress() );
        ResourceORB.setDestination( xml, sizeof( xml ) - 1 );
        ResourceORB.startDownload(
            [&]( const bool bOk ) {
                bFileOk = bOk;
                bFileDone = true;
            },
            GetTimeMs() );
        if ( !pumpUntil( "netconfig.xml download",
                         [&]() { return bFileDone; } ) ||
             !bFileOk ) {
            return false;
        }

        edNetConfig config;
        const bool bParsed = config.parse( (const char *)xml );
        const int32_t timeout = config.getInt( "EDNET_DEFAULT_TIMEOUT" );
        OTDU_LOG_ALWAYS( "netconfig.xml: %u bytes, parsed %d, "
                         "EDNET_DEFAULT_TIMEOUT %d, GR_DELAY_CARDEALER %d, "
                         "CORRECTION_DT %.3f\n",
                         ResourceORB.getReceivedSize(), bParsed, timeout,
                         config.getInt( "GR_DELAY_CARDEALER" ),
                         config.getFloat( "CORRECTION_DT" ) );
        return bParsed && timeout == gExpectNetConfigTimeout;
    }

    bool runCounterCalls() {
        const uint16_t replyID =
            edNetRPC::MessageID( DebugRequests::kCounterReply );

        uint32_t expected = 1u;
        bool bFailed = false;
        for ( uint32_t i = 0; i < gNumCalls && !bFailed; i++ ) {
            edStore request;
            request.updateCRC(
                edNetRPC::MessageID( DebugRequests::kCounterRequest ) );

            bool bDone = false;
            Actions.callAction(
                Proxy.getCoreAddress(), request,
                [&]( const edNetActionClient::Reply &reply ) {
                    bDone = true;
                    if ( reply.Result != edNetActionClient::CR_Success ||
                         reply.pReply == nullptr ||
                         reply.pReply->getStreamCRC() != replyID ) {
                        OTDU_LOG_ALWAYS( "Call %u failed (result %d)\n", i,
                                         reply.Result );
                        bFailed = true;
                        return;
                    }

                    const uint32_t value = reply.pReply->readUInteger();
                    if ( value != expected ) {
                        OTDU_LOG_ALWAYS( "Call %u: counter %u, expected %u "
                                         "(RPC executed more than once)\n",
                                         i, value, expected );
                        bFailed = true;
                    }
                    expected++;
                },
                GetTimeMs(), 1000, 10 );

            const uint64_t start = GetTimeMs();
            while ( !bDone && GetTimeMs() < start + gStepTimeoutMs ) {
                pumpOnce();
                std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
            }
            bFailed |= !bDone;
        }

        OTDU_LOG_ALWAYS( "[%s] %u reliable calls, each executed once\n",
                         bFailed ? "FAIL" : "OK", gNumCalls );
        return !bFailed;
    }

    bool runNetBuffer() {
        const uint32_t seed = uint32_t( GetTimeMs() );
        edStore request;
        request.updateCRC(
            edNetRPC::MessageID( DebugRequests::kNetBufferRequest ) );
        request.writeInteger( int32_t( gNetBufferSize ) );
        request.writeInteger( int32_t( seed ) );

        std::vector<uint8_t> data;
        bool bDone = false;
        bool bSuccess = false;
        Actions.callAction(
            Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                if ( reply.Result != edNetActionClient::CR_Success ||
                     reply.BufferSize != gNetBufferSize ) {
                    OTDU_LOG_ALWAYS( "NetBuffer call failed (result %d, "
                                     "size %u)\n",
                                     reply.Result, reply.BufferSize );
                    bDone = true;
                    return;
                }

                data.resize( reply.BufferSize );
                NetBuffers.getNetBuffer(
                    Proxy.getCoreAddress(), reply.BufferID, data.data(),
                    reply.BufferSize,
                    [&]( const bool bDownloaded ) {
                        bDone = true;
                        bSuccess = bDownloaded;
                    },
                    GetTimeMs() );
            },
            GetTimeMs(), 1000, 10 );

        if ( !pumpUntil( "NetBuffer download", [&]() { return bDone; } ) ||
             !bSuccess ) {
            return false;
        }

        for ( uint32_t i = 0; i < gNetBufferSize; i++ ) {
            if ( data[i] != DebugRequests::GetNetBufferByte( seed, i ) ) {
                OTDU_LOG_ALWAYS( "[FAIL] NetBuffer content mismatch at "
                                 "byte %u\n",
                                 i );
                return false;
            }
        }
        OTDU_LOG_ALWAYS( "[OK] NetBuffer content (%u bytes)\n",
                         gNetBufferSize );
        return true;
    }
};

class P2PPeer {
public:
    static constexpr uint32_t kBufferSize = 4000;

    edNetSocket Socket;
    edNetProxy Proxy;
    edNetActionClient Actions;
    edNetNetBufferClient NetBuffers;
    edNetNetBufferBank Bank;
    uint32_t NumExecuted = 0u;
    uint32_t NumUnreliable = 0u;

    P2PPeer() : Actions( Proxy ), NetBuffers( Proxy ), Bank( Proxy ) {}

    bool open() {
        if ( !Socket.open( 0 ) ) {
            return false;
        }
        Socket.setSimulatedConditions( gSimulatedLoss, gSimulatedDuplication );
        Proxy.attachSocket( Socket );
        Actions.setRequestHandler(
            [this]( edNetActionClient::Request &request ) {
                const uint16_t id = request.Message.getStreamCRC();
                if ( id == edNetRPC::MessageID( "P2PProbe::e_unreliable()" ) ) {
                    NumUnreliable++;
                    return true;
                }
                if ( id == edNetRPC::MessageID( "P2PProbe::r_buffer()" ) ) {
                    std::vector<uint8_t> data( kBufferSize );
                    for ( uint32_t i = 0; i < kBufferSize; i++ ) {
                        data[i] = uint8_t( i * 7u + 3u );
                    }
                    request.BufferID = Bank.addBuffer( data.data(), kBufferSize,
                                                       30000, GetTimeMs() );
                    request.BufferSize = kBufferSize;
                    return true;
                }
                if ( id != edNetRPC::MessageID( "P2PProbe::r_counter()" ) ) {
                    return false;
                }
                NumExecuted++;
                request.Reply.updateCRC(
                    edNetRPC::MessageID( "P2PProbe::a_counter(uint)" ) );
                request.Reply.writeInteger( int32_t( NumExecuted ) );
                return true;
            } );
        return true;
    }

    edNetAddress getAddress() const {
        edNetAddress address;
        edNetAddress::Resolve( "127.0.0.1", Socket.getLocalPort(), address );
        return address;
    }

    void pumpOnce() {
        uint8_t datagram[edNetSocket::kMaxDatagramSize];
        edNetAddress sender;
        int32_t size = 0;
        while ( ( size = Socket.receiveFrom( sender, datagram,
                                             sizeof( datagram ) ) ) > 0 ) {
            edStore message;
            message.bindExternalBuffer( datagram, uint32_t( size ) );
            if ( !Actions.onMessage( sender, message ) &&
                 !NetBuffers.onMessage( sender, message ) &&
                 !Bank.onMessage( sender, message ) ) {
                OTDU_LOG_ALWAYS( "Unexpected P2P message %04X\n",
                                 message.getStreamCRC() );
            }
        }
        const uint64_t now = GetTimeMs();
        Actions.tick( now );
        NetBuffers.tick( now );
        Bank.tick( now );
    }
};

static bool RunP2PLoopback() {
    P2PPeer host;
    P2PPeer joiner;
    if ( !host.open() || !joiner.open() ) {
        return false;
    }
    const edNetAddress hostAddress = host.getAddress();
    auto pump = [&]() {
        host.pumpOnce();
        joiner.pumpOnce();
        std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
    };

    uint32_t expected = 1u;
    bool bFailed = false;
    for ( uint32_t i = 0; i < gNumCalls && !bFailed; i++ ) {
        edStore request;
        request.updateCRC( edNetRPC::MessageID( "P2PProbe::r_counter()" ) );
        bool bDone = false;
        joiner.Actions.callAction(
            hostAddress, request,
            [&]( const edNetActionClient::Reply &reply ) {
                bDone = true;
                if ( reply.Result != edNetActionClient::CR_Success ||
                     reply.pReply == nullptr ) {
                    bFailed = true;
                    return;
                }
                const uint32_t value = reply.pReply->readUInteger();
                bFailed |= value != expected;
                expected++;
            },
            GetTimeMs(), 250, 20 );
        const uint64_t start = GetTimeMs();
        while ( !bDone && GetTimeMs() < start + gStepTimeoutMs ) {
            pump();
        }
        bFailed |= !bDone;
    }
    // Let late duplicates arrive before counting executions.
    const uint64_t settle = GetTimeMs();
    while ( GetTimeMs() < settle + 1500 ) {
        pump();
    }
    bFailed |= host.NumExecuted != gNumCalls;
    OTDU_LOG_ALWAYS( "[%s] %u peer calls, %u executions\n",
                     bFailed ? "FAIL" : "OK", gNumCalls, host.NumExecuted );
    if ( bFailed ) {
        return false;
    }

    std::vector<uint8_t> data;
    bool bDone = false;
    bool bDownloaded = false;
    edStore request;
    request.updateCRC( edNetRPC::MessageID( "P2PProbe::r_buffer()" ) );
    joiner.Actions.callAction(
        hostAddress, request,
        [&]( const edNetActionClient::Reply &reply ) {
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.BufferID == 0u ) {
                bDone = true;
                return;
            }
            data.resize( reply.BufferSize );
            joiner.NetBuffers.getNetBuffer(
                hostAddress, reply.BufferID, data.data(), reply.BufferSize,
                [&]( const bool bSuccess ) {
                    bDone = true;
                    bDownloaded = bSuccess;
                },
                GetTimeMs() );
        },
        GetTimeMs(), 250, 20 );
    const uint64_t start = GetTimeMs();
    while ( !bDone && GetTimeMs() < start + gStepTimeoutMs ) {
        pump();
    }
    bool bContentOK = bDownloaded && data.size() == P2PPeer::kBufferSize;
    for ( uint32_t i = 0; bContentOK && i < data.size(); i++ ) {
        bContentOK = data[i] == uint8_t( i * 7u + 3u );
    }
    OTDU_LOG_ALWAYS( "[%s] peer-served NetBuffer (%zu bytes)\n",
                     bContentOK ? "OK" : "FAIL", data.size() );
    if ( !bContentOK ) {
        return false;
    }

    for ( uint32_t i = 0; i < 20; i++ ) {
        edStore message;
        message.updateCRC( edNetRPC::MessageID( "P2PProbe::e_unreliable()" ) );
        joiner.Actions.callActionUnreliable( hostAddress, message );
    }
    const uint64_t unreliableStart = GetTimeMs();
    while ( GetTimeMs() < unreliableStart + 500 ) {
        pump();
    }
    OTDU_LOG_ALWAYS( "[OK] %u/20 unreliable actions delivered\n",
                     host.NumUnreliable );
    return host.NumUnreliable > 0u;
}

// Two logged-in probes going through SessionMaster freeride matchmaking:
// create, join, NAT forward to both sides, owner updates and a GameMaster
// takeover after the owner vanishes.
namespace FreeRidePair {
    using namespace edNetSessionMaster;

    static constexpr uint32_t kResendMs = 300;

    struct Inbound {
        bool bHasCreateOrJoin = false;
        CreateOrJoinFreeRideReply CreateOrJoin;
        bool bHasNatForward = false;
        RequestNatForwardEvent NatForward;
        bool bHasSessionInfos = false;
        GetSessionInfosReply SessionInfos;
        std::vector<NotifyEvent> Notifies;
    };

    static void Drain( Probe &probe, Inbound &inbound ) {
        for ( std::vector<uint8_t> &data : probe.Inbox ) {
            edStore message;
            message.bindExternalBuffer( data.data(), uint32_t( data.size() ) );
            const uint16_t id = message.getStreamCRC();
            if ( id == edNetRPC::ACreateOrJoinFreeRide() ) {
                inbound.bHasCreateOrJoin =
                    inbound.CreateOrJoin.parse( message );
            } else if ( id == edNetRPC::ERequestNatForward() ) {
                inbound.bHasNatForward = inbound.NatForward.parse( message );
            } else if ( id == edNetRPC::AGetSessionInfos() ) {
                inbound.bHasSessionInfos =
                    inbound.SessionInfos.parse( message );
            } else if ( id == edNetRPC::ENotify() ) {
                NotifyEvent notify;
                if ( notify.parse( message ) ) {
                    inbound.Notifies.push_back( notify );
                }
            } else {
                OTDU_LOG_ALWAYS( "Unexpected action %04X\n", id );
            }
        }
        probe.Inbox.clear();
    }

    static edNetSessionFreeRide MakeDescriptor( Probe &probe,
                                                const uint32_t gameID,
                                                const float x,
                                                const uint8_t level ) {
        edNetSessionFreeRide desc;
        desc.ID = probe.ProfileID;
        desc.GameID = gameID;
        strncpy( desc.Protocol, "TestDriveV2.30",
                 edNetSessionFreeRide::kStringLength );
        strncpy( desc.Version, "PC Beta - 2.41A",
                 edNetSessionFreeRide::kStringLength );
        desc.NumPlayers = 1;
        desc.MaxPlayers = 16;
        desc.Level = level;
        desc.BBox[0] = x - 1500.0f;
        desc.BBox[1] = -1500.0f;
        desc.BBox[2] = x + 1500.0f;
        desc.BBox[3] = 1500.0f;

        edNetGamespyKeys keys;
        keys.GamespyInfos = probe.ProfileID;
        keys.PublicAddress = probe.Proxy.getPublicAddress();
        keys.PrivateAddress.Port = 8889;
        desc.setKeys( keys );
        return desc;
    }

    static void SendCreateOrJoin( Probe &probe, const float x ) {
        CreateOrJoinFreeRideRequest request;
        strncpy( request.Client.Nickname, probe.Nick.c_str(),
                 edNetSessionClientDesc::kNicknameLength );
        request.Session = MakeDescriptor( probe, 0u, x, 3 );
        request.Session.Extra = { 0x43, 0x21 };
        request.bHasExtraInfos = true;
        request.ExtraInfos.LocalUserID = probe.ProfileID;
        request.ExtraInfos.Level = 3;

        edStore message;
        request.write( message );
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            message );
    }

    static void SendUpdate( Probe &probe,
                            const uint32_t gameID,
                            const uint8_t level,
                            const std::vector<uint32_t> &members ) {
        UpdateFreeRideRequest request;
        request.Session = MakeDescriptor( probe, gameID, 0.0f, level );
        request.Session.NumPlayers = uint8_t( members.size() );

        edNetGameSessionExtraInfos infos;
        for ( const uint32_t userID : members ) {
            edNetGameSessionExtraInfos::Member &member =
                infos.Members.emplace_back();
            member.UserID = userID;
            member.Level = level;
        }
        edStore extra;
        infos.write( extra );
        request.Session.Extra.assign(
            extra.getBuffer(), extra.getBuffer() + extra.getWrittenSize() );

        edStore message;
        request.write( message );
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            message );
    }

    static void SendGetSessionInfos( Probe &probe, const uint32_t gameID ) {
        GetSessionInfosRequest request;
        request.GameID = gameID;
        edStore message;
        request.write( message );
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            message );
    }

    // Pumps both probes; calls resend() every kResendMs until bDone().
    template <typename Done_t, typename Resend_t>
    static bool Run( const char *pStepName,
                     Probe &a,
                     Inbound &inA,
                     Probe &b,
                     Inbound &inB,
                     Done_t bDone,
                     Resend_t resend ) {
        const uint64_t start = GetTimeMs();
        uint64_t lastSendMs = 0ull;
        bool bFirst = true;
        while ( true ) {
            a.pumpOnce();
            b.pumpOnce();
            Drain( a, inA );
            Drain( b, inB );
            if ( bDone() ) {
                break;
            }
            const uint64_t now = GetTimeMs();
            if ( now > start + gStepTimeoutMs ) {
                OTDU_LOG_ALWAYS( "[FAIL] %s\n", pStepName );
                return false;
            }
            if ( bFirst || now > lastSendMs + kResendMs ) {
                resend();
                lastSendMs = now;
                bFirst = false;
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        OTDU_LOG_ALWAYS( "[OK] %s (%llu ms)\n", pStepName,
                         GetTimeMs() - start );
        return true;
    }

    static bool Login( Probe &probe, const edNetAddress &serverAddress ) {
        if ( !probe.Socket.open( 0 ) ) {
            return false;
        }
        probe.Socket.setSimulatedConditions( gSimulatedLoss,
                                             gSimulatedDuplication );
        probe.Proxy.start( probe.Socket, serverAddress, &probe.Listener,
                           GetTimeMs() );
        return probe.pumpUntil( "Handshake",
                                [&]() { return probe.Listener.bConnected; } ) &&
               probe.runDiscovery() && probe.runIdentity() &&
               probe.runFullLogin();
    }

    static bool Check( const bool bCondition, const char *pWhat ) {
        OTDU_LOG_ALWAYS( "[%s] %s\n", bCondition ? "OK" : "FAIL", pWhat );
        return bCondition;
    }

    static bool HasNotify( const Inbound &inbound,
                           const uint8_t code,
                           const edNetAddress &address ) {
        for ( const NotifyEvent &notify : inbound.Notifies ) {
            if ( notify.Code == code && notify.Address == address ) {
                return true;
            }
        }
        return false;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe a;
        Probe b;
        a.Nick = "FRProbeA";
        b.Nick = "FRProbeB";
        if ( !Login( a, serverAddress ) || !Login( b, serverAddress ) ) {
            return false;
        }
        const edNetAddress addressA = a.Proxy.getPublicAddress();
        const edNetAddress addressB = b.Proxy.getPublicAddress();
        OTDU_LOG_ALWAYS( "A: user %u at %s, B: user %u at %s\n", a.ProfileID,
                         addressA.toString().c_str(), b.ProfileID,
                         addressB.toString().c_str() );

        Inbound inA;
        Inbound inB;
        if ( !Run(
                 "A r_createorjoin_freeride_ex", a, inA, b, inB,
                 [&]() { return inA.bHasCreateOrJoin; },
                 [&]() { SendCreateOrJoin( a, 0.0f ); } ) ) {
            return false;
        }
        const CreateOrJoinFreeRideReply created = inA.CreateOrJoin;
        const uint32_t gameID = created.Session.GameID;
        OTDU_LOG_ALWAYS( "A: err %u, game %u, max %u\n", created.ErrorCode,
                         gameID, created.Session.MaxPlayers );
        if ( !Check( created.ErrorCode == COJ_Created && created.bHasSession &&
                         gameID != 0u,
                     "A created a session" ) ) {
            return false;
        }

        if ( !Run(
                 "B r_createorjoin_freeride_ex", a, inA, b, inB,
                 [&]() { return inB.bHasCreateOrJoin; },
                 [&]() { SendCreateOrJoin( b, 1000.0f ); } ) ) {
            return false;
        }
        const CreateOrJoinFreeRideReply &joined = inB.CreateOrJoin;
        edNetGamespyKeys hostKeys;
        const bool bKeys = joined.Session.getKeys( hostKeys );
        OTDU_LOG_ALWAYS(
            "B: err %u, game %u, host %s, keys %d (public %s), max %u\n",
            joined.ErrorCode, joined.Session.GameID,
            joined.Session.HostAddress.toString().c_str(), bKeys,
            hostKeys.PublicAddress.toString().c_str(),
            joined.Session.MaxPlayers );
        if ( !Check( joined.ErrorCode == COJ_Joined && joined.bHasSession &&
                         joined.Session.GameID == gameID &&
                         joined.Session.HostAddress == addressA && bKeys &&
                         hostKeys.PublicAddress == addressA &&
                         joined.Session.MaxPlayers ==
                             ( gbServerRelaysAll ? 32 : 16 ),
                     "B joined A's session" ) ) {
            return false;
        }

        if ( gbServerRelaysAll ) {
            OTDU_LOG_ALWAYS( "[OK] no NAT punch expected (server relays)\n" );
        } else if ( !Run(
                        "e_request_nat_forward to both sides", a, inA, b, inB,
                        [&]() {
                            return inA.bHasNatForward && inB.bHasNatForward;
                        },
                        []() {} ) ) {
            return false;
        }
        if ( !gbServerRelaysAll ) {
            OTDU_LOG_ALWAYS( "A punch -> user %u %s, B punch -> user %u %s\n",
                             inA.NatForward.UserID,
                             inA.NatForward.Address.toString().c_str(),
                             inB.NatForward.UserID,
                             inB.NatForward.Address.toString().c_str() );
            if ( !Check( inA.NatForward.GameID == gameID &&
                             inA.NatForward.UserID == b.ProfileID &&
                             inA.NatForward.Address == addressB &&
                             inB.NatForward.GameID == gameID &&
                             inB.NatForward.UserID == a.ProfileID &&
                             inB.NatForward.Address == addressA,
                         "NAT forwards carry the other side's address" ) ) {
                return false;
            }
        }

        // A's update is checked through B's r_GetSessionInfos.
        const std::vector<uint32_t> members = { a.ProfileID, b.ProfileID };
        if ( !Run(
                 "A r_update_freeride (seen by r_GetSessionInfos)", a, inA, b,
                 inB,
                 [&]() {
                     return inB.bHasSessionInfos &&
                            inB.SessionInfos.bHasSession &&
                            inB.SessionInfos.Session.Level == 7;
                 },
                 [&]() {
                     SendUpdate( a, gameID, 7, members );
                     SendGetSessionInfos( b, gameID );
                 } ) ) {
            return false;
        }
        if ( !Check( inA.Notifies.empty() &&
                         inB.SessionInfos.GameID == gameID &&
                         inB.SessionInfos.Session.NumPlayers == 2 &&
                         inB.SessionInfos.Session.HostAddress == addressA,
                     "owner update stored, no e_notify to the owner" ) ) {
            return false;
        }

        // A vanishes; B (new GameMaster) keeps updating: refused while A is
        // fresh (0xFF), then accepted (0).
        if ( !Run(
                 "B takes over (e_notify 0)", a, inA, b, inB,
                 [&]() {
                     return HasNotify( inB, NC_GameMasterAccepted, addressA );
                 },
                 [&]() { SendUpdate( b, gameID, 8, { b.ProfileID } ); } ) ) {
            return false;
        }
        const bool bRefusedFirst = HasNotify( inB, NC_GameMasterIs, addressA );
        if ( !Check( bRefusedFirst, "B was refused (0xFF, A's address) while "
                                    "A was fresh" ) ) {
            return false;
        }

        inB.bHasSessionInfos = false;
        if ( !Run(
                 "r_GetSessionInfos after the takeover", a, inA, b, inB,
                 [&]() { return inB.bHasSessionInfos; },
                 [&]() { SendGetSessionInfos( b, gameID ); } ) ) {
            return false;
        }
        if ( !Check( inB.SessionInfos.bHasSession &&
                         inB.SessionInfos.Session.HostAddress == addressB &&
                         inB.SessionInfos.Session.Level == 8,
                     "session host is now B" ) ) {
            return false;
        }

        const uint32_t unknownGameID = gameID ^ 0x40000000u;
        inB.Notifies.clear();
        return Run(
                   "update of an unknown session (e_notify 0xFE)", a, inA, b,
                   inB,
                   [&]() {
                       return HasNotify( inB, NC_SessionNotFound,
                                         edNetAddress() );
                   },
                   [&]() { SendUpdate( b, unknownGameID, 8, {} ); } ) &&
               Check( inB.Notifies.front().GameID == unknownGameID,
                      "0xFE names the unknown game id" );
    }
} // namespace FreeRidePair

// Two clients publish their presence (e_update_user), then one reads it back
// through r_track_users, the density map and r_sessiondensity.
namespace GPSTrackerProbe {
    using namespace edNetGPSTracker;

    struct Inbound {
        bool bHasTrackUsers = false;
        TrackUsersReply TrackUsers;
        bool bHasDensityMap = false;
        DensityMapReply DensityMap;
        bool bHasSessionDensity = false;
        edNetSessionMaster::SessionDensityReply SessionDensity;
    };

    static void Drain( Probe &probe, Inbound &inbound ) {
        for ( std::vector<uint8_t> &data : probe.Inbox ) {
            edStore message;
            message.bindExternalBuffer( data.data(), uint32_t( data.size() ) );
            const uint16_t id = message.getStreamCRC();
            if ( id == edNetRPC::ATrackUsers() ) {
                inbound.bHasTrackUsers = inbound.TrackUsers.parse( message );
            } else if ( id == edNetRPC::AGetDensityMapByLevelEx2Plus() ) {
                inbound.bHasDensityMap = inbound.DensityMap.parse( message );
            } else if ( id == edNetRPC::ASessionDensity() ) {
                inbound.bHasSessionDensity =
                    inbound.SessionDensity.parse( message );
            } else {
                OTDU_LOG_ALWAYS( "Unexpected action %04X\n", id );
            }
        }
        probe.Inbox.clear();
    }

    static void SendUpdateUser( Probe &probe,
                                const float x,
                                const float z,
                                const uint32_t gameID ) {
        UpdateUserEvent event;
        event.UserID = probe.ProfileID;
        event.TeamID = 7u;
        strncpy( event.Gamertag, probe.Nick.c_str(),
                 UpdateUserEvent::kGamertagLength );
        event.NatType = 1u;
        event.X = x;
        event.Z = z;
        event.Level = 3u;
        event.CarType = 105u;
        event.GameID = gameID;
        edStore message;
        event.write( message );
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            message );
    }

    static void Send( Probe &probe, const edStore &message ) {
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            message );
    }

    template <typename Done_t, typename Resend_t>
    static bool Run( const char *pStepName,
                     Probe &a,
                     Inbound &inA,
                     Probe &b,
                     Done_t bDone,
                     Resend_t resend ) {
        Inbound inB;
        const uint64_t start = GetTimeMs();
        uint64_t lastSendMs = 0ull;
        bool bFirst = true;
        while ( true ) {
            a.pumpOnce();
            b.pumpOnce();
            Drain( a, inA );
            Drain( b, inB );
            if ( bDone() ) {
                break;
            }
            const uint64_t now = GetTimeMs();
            if ( now > start + gStepTimeoutMs ) {
                OTDU_LOG_ALWAYS( "[FAIL] %s\n", pStepName );
                return false;
            }
            if ( bFirst || now > lastSendMs + 300ull ) {
                resend();
                lastSendMs = now;
                bFirst = false;
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        OTDU_LOG_ALWAYS( "[OK] %s (%llu ms)\n", pStepName,
                         GetTimeMs() - start );
        return true;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe a;
        Probe b;
        a.Nick = "GPSProbeA";
        b.Nick = "GPSProbeB";
        if ( !FreeRidePair::Login( a, serverAddress ) ||
             !FreeRidePair::Login( b, serverAddress ) ) {
            return false;
        }

        // e_update_user has no reply: send a few copies, then poll until
        // both are listed (B is the only other user A can see)
        Inbound inA;
        auto requestTrackUsers = [&]() {
            SendUpdateUser( a, 100.0f, 200.0f, 0u );
            SendUpdateUser( b, 5000.0f, -300.0f, 4242u );
            TrackUsersRequest request;
            request.UserID = a.ProfileID;
            request.TeamID = 7u;
            request.X = 0.0f;
            request.Z = 0.0f;
            request.FriendIDs.push_back( b.ProfileID );
            edStore message;
            request.write( message );
            Send( a, message );
        };
        if ( !Run(
                 "A r_track_users", a, inA, b,
                 [&]() {
                     return inA.bHasTrackUsers && !inA.TrackUsers.Users.empty();
                 },
                 requestTrackUsers ) ) {
            return false;
        }
        const TrackUser &user = inA.TrackUsers.Users[0];
        OTDU_LOG_ALWAYS( "A sees %zu user(s): %s at (%.0f, %.0f) game %u car "
                         "%u lvl %u id %d friend %u club %u\n",
                         inA.TrackUsers.Users.size(), user.Name, user.X, user.Z,
                         user.GameID, user.CarID, user.Level, user.UserID,
                         user.bFriend, user.bSameClub );
        bool bSuccess = FreeRidePair::Check(
            inA.TrackUsers.Users.size() == 1 &&
                strcmp( user.Name, "GPSProbeB" ) == 0 && user.X == 5000.0f &&
                user.Z == -300.0f && user.GameID == 4242u &&
                user.CarID == 105u && user.Level == 3u &&
                user.UserID == int32_t( b.ProfileID ) && user.bFriend &&
                user.bSameClub,
            "track users lists B only, with its presence" );

        if ( !Run(
                 "A r_get_density_map_by_level_ex2_plus", a, inA, b,
                 [&]() { return inA.bHasDensityMap; },
                 [&]() {
                     DensityMapRequest request;
                     request.Level = 3u;
                     edStore message;
                     request.write( message );
                     Send( a, message );
                 } ) ) {
            return false;
        }
        bSuccess &= FreeRidePair::Check( inA.DensityMap.NumPlayers == 2u,
                                         "density map counts 2 players" );
        uint32_t numDensityCells = 0u;
        for ( const uint8_t value : inA.DensityMap.Map ) {
            numDensityCells += ( value != 0u ) ? 1u : 0u;
        }
        bSuccess &= FreeRidePair::Check(
            inA.DensityMap.Map[0] == 255u && numDensityCells == 1u,
            "density map: A in cell 0 at 255, B (z < 0) off the grid" );

        if ( !Run(
                 "A r_sessiondensity", a, inA, b,
                 [&]() { return inA.bHasSessionDensity; },
                 [&]() {
                     edStore message;
                     message.updateCRC( edNetRPC::RSessionDensity() );
                     Send( a, message );
                 } ) ) {
            return false;
        }
        return bSuccess;
    }
} // namespace GPSTrackerProbe

namespace ChallengeProbe {
    using namespace edNetSessionMaster;
    using FreeRidePair::Check;
    using FreeRidePair::Login;

    static constexpr uint32_t kResendMs = 300;
    static constexpr uint64_t kSpotX = 0x3030303045464d52ull; // "RMFE0000"
    static constexpr uint64_t kSpotY = 0x3130303045464d52ull; // "RMFE0001"

    struct Inbound {
        bool bHasCreate = false;
        CreateReply Create;
        bool bHasSearch = false;
        SearchReply Search;
        bool bHasJoin = false;
        JoinFreeReply Join;
        uint32_t NumNatForwards = 0u;
        RequestNatForwardEvent NatForward;
    };

    static void Drain( Probe &probe, Inbound &inbound ) {
        for ( std::vector<uint8_t> &data : probe.Inbox ) {
            edStore message;
            message.bindExternalBuffer( data.data(), uint32_t( data.size() ) );
            const uint16_t id = message.getStreamCRC();
            if ( id == edNetRPC::ACreate() ) {
                inbound.bHasCreate = inbound.Create.parse( message );
            } else if ( id == edNetRPC::ASearch() ) {
                inbound.bHasSearch = inbound.Search.parse( message );
            } else if ( id == edNetRPC::AJoinFree() ) {
                inbound.bHasJoin = inbound.Join.parse( message );
            } else if ( id == edNetRPC::ERequestNatForward() ) {
                if ( inbound.NatForward.parse( message ) ) {
                    inbound.NumNatForwards++;
                }
            } else {
                OTDU_LOG_ALWAYS( "Unexpected action %04X\n", id );
            }
        }
        probe.Inbox.clear();
    }

    static void Send( Probe &probe, const edStore &message ) {
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            message );
    }

    static edNetSessionTDU
    MakeSession( Probe &probe, const uint32_t gameID, const bool bPrivate ) {
        edNetSessionTDU session;
        session.GameID = gameID;
        strncpy( session.Protocol, "TestDriveV2.30",
                 edNetSessionTDU::kStringLength );
        strncpy( session.Version, "PC Beta - 2.41A",
                 edNetSessionTDU::kStringLength );
        strncpy( session.HostName, probe.Nick.c_str(),
                 edNetSessionTDU::kStringLength );
        session.NumPlayers = 1;
        session.MaxPlayers = 8;
        session.bRanked = true;
        session.bPrivate = bPrivate;
        if ( bPrivate ) {
            strncpy( session.Password, "letmein",
                     edNetSessionTDU::kPasswordLength );
        }
        session.SpotHashcode = kSpotX;
        session.Collisions = 1;
        return session;
    }

    static edNetChallengeSearchFilter MakeFilter( const uint64_t spot ) {
        edNetChallengeSearchFilter filter;
        filter.bRanked = true;
        filter.SpotHashcode = spot;
        strncpy( filter.Protocol, "TestDriveV2.30",
                 edNetSessionTDU::kStringLength );
        strncpy( filter.Version, "PC Beta - 2.41A",
                 edNetSessionTDU::kStringLength );
        return filter;
    }

    template <typename Done_t, typename Resend_t>
    static bool Run( const char *pStepName,
                     Probe &a,
                     Inbound &inA,
                     Probe &b,
                     Inbound &inB,
                     Done_t bDone,
                     Resend_t resend ) {
        const uint64_t start = GetTimeMs();
        uint64_t lastSendMs = 0ull;
        bool bFirst = true;
        while ( true ) {
            a.pumpOnce();
            b.pumpOnce();
            Drain( a, inA );
            Drain( b, inB );
            if ( bDone() ) {
                break;
            }
            const uint64_t now = GetTimeMs();
            if ( now > start + gStepTimeoutMs ) {
                OTDU_LOG_ALWAYS( "[FAIL] %s\n", pStepName );
                return false;
            }
            if ( bFirst || now > lastSendMs + kResendMs ) {
                resend();
                lastSendMs = now;
                bFirst = false;
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        OTDU_LOG_ALWAYS( "[OK] %s (%llu ms)\n", pStepName,
                         GetTimeMs() - start );
        return true;
    }

    static bool Search( const char *pStepName,
                        Probe &a,
                        Inbound &inA,
                        Probe &b,
                        Inbound &inB,
                        const edNetChallengeSearchFilter &filter ) {
        inB.bHasSearch = false;
        return Run(
            pStepName, a, inA, b, inB, [&]() { return inB.bHasSearch; },
            [&]() {
                SearchRequest request;
                request.Filter = filter;
                request.MaxResults = 16;
                edStore message;
                request.write( message );
                Send( b, message );
            } );
    }

    static bool RunClubSearches( Probe &a,
                                 Inbound &inA,
                                 Probe &b,
                                 Inbound &inB,
                                 const uint32_t baseGameID );

    static bool Run( const edNetAddress &serverAddress ) {
        Probe a;
        Probe b;
        a.Nick = "ChalProbeA";
        b.Nick = "ChalProbeB";
        if ( !Login( a, serverAddress ) || !Login( b, serverAddress ) ) {
            return false;
        }
        const edNetAddress addressA = a.Proxy.getPublicAddress();
        const uint32_t gameID = 0x1000000u | ( a.ProfileID & 0xffffffu );

        Inbound inA;
        Inbound inB;
        if ( !Run(
                 "A r_Create", a, inA, b, inB, [&]() { return inA.bHasCreate; },
                 [&]() {
                     CreateRequest request;
                     request.Session = MakeSession( a, gameID, false );
                     edStore message;
                     request.write( message );
                     Send( a, message );
                 } ) ||
             !Check( inA.Create.ErrorCode == CE_OK &&
                         inA.Create.GameID == gameID &&
                         inA.Create.bHasSession &&
                         inA.Create.Session.HostAddress == addressA,
                     "A created the session (host = observed address)" ) ) {
            return false;
        }

        if ( !Search( "B r_search_ex spot X", a, inA, b, inB,
                      MakeFilter( kSpotX ) ) ||
             !Check( inB.Search.Rows.size() == 1u &&
                         inB.Search.Rows[0].Session.GameID == gameID &&
                         inB.Search.Rows[0].Members.size() == 1u &&
                         inB.Search.Rows[0].Members[0] == a.Nick,
                     "spot X lists A's session with A as member" ) ) {
            return false;
        }
        if ( !Search( "B r_search_ex spot Y", a, inA, b, inB,
                      MakeFilter( kSpotY ) ) ||
             !Check( inB.Search.Rows.empty(), "spot Y lists nothing" ) ) {
            return false;
        }

        if ( !Run(
                 "B r_JoinFree", a, inA, b, inB,
                 [&]() {
                     return inB.bHasJoin && ( gbServerRelaysAll ||
                                              ( inA.NumNatForwards > 0u &&
                                                inB.NumNatForwards > 0u ) );
                 },
                 [&]() {
                     if ( inB.bHasJoin ) {
                         return;
                     }
                     JoinFreeRequest request;
                     strncpy( request.Client.Nickname, b.Nick.c_str(),
                              edNetSessionClientDesc::kNicknameLength );
                     request.Session.GameID = gameID;
                     edStore message;
                     request.write( message );
                     Send( b, message );
                 } ) ||
             !Check( inB.Join.ErrorCode == CE_OK && inB.Join.bHasSession &&
                         inB.Join.Session.HostAddress == addressA &&
                         ( gbServerRelaysAll ||
                           inB.NatForward.Address == addressA ),
                     "B joined, host address and NAT forwards received" ) ) {
            return false;
        }

        UpdateRequest update;
        update.GameID = gameID;
        update.NumPlayers = 2;
        edStore updateMessage;
        update.write( updateMessage );
        Send( a, updateMessage );
        const uint64_t waitStart = GetTimeMs();
        while ( GetTimeMs() < waitStart + 500 ) {
            a.pumpOnce();
            b.pumpOnce();
        }
        if ( !Search( "B r_search_ex after r_update", a, inA, b, inB,
                      MakeFilter( kSpotX ) ) ||
             !Check( inB.Search.Rows.size() == 1u &&
                         inB.Search.Rows[0].Session.NumPlayers == 2u &&
                         inB.Search.Rows[0].Members.size() == 2u,
                     "the row shows 2 players" ) ) {
            return false;
        }

        // Private session: listed only with the right password.
        const uint32_t privateID = gameID + 1u;
        inA.bHasCreate = false;
        if ( !Run(
                 "A r_Create (private)", a, inA, b, inB,
                 [&]() { return inA.bHasCreate; },
                 [&]() {
                     CreateRequest request;
                     request.Session = MakeSession( a, privateID, true );
                     edStore message;
                     request.write( message );
                     Send( a, message );
                 } ) ) {
            return false;
        }
        edNetChallengeSearchFilter privateFilter = MakeFilter( kSpotX );
        privateFilter.bPrivate = true;
        strncpy( privateFilter.Password, "wrong",
                 edNetSessionTDU::kPasswordLength );
        if ( !Search( "B r_search_ex private, wrong password", a, inA, b, inB,
                      privateFilter ) ||
             !Check( inB.Search.Rows.empty(),
                     "wrong password lists nothing" ) ) {
            return false;
        }
        strncpy( privateFilter.Password, "letmein",
                 edNetSessionTDU::kPasswordLength );
        if ( !Search( "B r_search_ex private, right password", a, inA, b, inB,
                      privateFilter ) ||
             !Check( inB.Search.Rows.size() == 1u &&
                         inB.Search.Rows[0].Session.GameID == privateID &&
                         inB.Search.Rows[0].Session.Password[0] == '\0',
                     "right password lists it (password not echoed)" ) ) {
            return false;
        }
        inB.bHasJoin = false;
        if ( !Run(
                 "B r_JoinFree private, wrong password", a, inA, b, inB,
                 [&]() { return inB.bHasJoin; },
                 [&]() {
                     JoinFreeRequest request;
                     request.Session.GameID = privateID;
                     strncpy( request.Session.Password, "wrong",
                              edNetSessionTDU::kPasswordLength );
                     edStore message;
                     request.write( message );
                     Send( b, message );
                 } ) ||
             !Check( inB.Join.ErrorCode == CE_BadPassword,
                     "joining with a wrong password is refused" ) ) {
            return false;
        }

        for ( const uint32_t id : { gameID, privateID } ) {
            DeleteRequest request;
            request.GameID = id;
            edStore message;
            request.write( message );
            Send( a, message );
        }
        const uint64_t deleteStart = GetTimeMs();
        while ( GetTimeMs() < deleteStart + 500 ) {
            a.pumpOnce();
            b.pumpOnce();
        }
        if ( !Search( "B r_search_ex after r_Delete", a, inA, b, inB,
                      MakeFilter( kSpotX ) ) ||
             !Check( inB.Search.Rows.empty(), "deleted sessions are gone" ) ) {
            return false;
        }
        if ( !Search( "B r_search_ex private after r_Delete", a, inA, b, inB,
                      privateFilter ) ||
             !Check( inB.Search.Rows.empty(), "private session gone too" ) ) {
            return false;
        }
        return RunClubSearches( a, inA, b, inB, gameID );
    }

    // GMClub games lists (FUN_00867aa0 intra / FUN_00867c50 inter filters)
    static bool RunClubSearches( Probe &a,
                                 Inbound &inA,
                                 Probe &b,
                                 Inbound &inB,
                                 const uint32_t baseGameID ) {
        static constexpr uint32_t kMyClub = 7u;
        static constexpr uint32_t kOtherClub = 9u;
        struct ClubGame {
            const char *pName;
            uint32_t GameID;
            uint8_t RaceMode;
            uint32_t ClubID;
            int32_t ClubReservation;
        };
        const ClubGame games[] = {
            {"intra, my club",              baseGameID + 0x100u,
             edNetSessionTDU::RM_IntraClub, kMyClub,    0},
            {"intra, other club",           baseGameID + 0x101u,
             edNetSessionTDU::RM_IntraClub, kOtherClub, 0},
            {"inter, other club",           baseGameID + 0x102u,
             edNetSessionTDU::RM_InterClub, kOtherClub, 0},
            {"inter, my club",              baseGameID + 0x103u,
             edNetSessionTDU::RM_InterClub, kMyClub,    0},
            {"inter, other club, reserved", baseGameID + 0x104u,
             edNetSessionTDU::RM_InterClub, kOtherClub, 1},
        };
        for ( const ClubGame &game : games ) {
            inA.bHasCreate = false;
            char stepName[96];
            snprintf( stepName, sizeof( stepName ), "A r_Create (%s)",
                      game.pName );
            if ( !Run(
                     stepName, a, inA, b, inB, [&]() { return inA.bHasCreate; },
                     [&]() {
                         CreateRequest request;
                         request.Session = MakeSession( a, game.GameID, false );
                         request.Session.RaceMode = game.RaceMode;
                         request.Session.ClubID = game.ClubID;
                         request.Session.ClubReservation = game.ClubReservation;
                         edStore message;
                         request.write( message );
                         Send( a, message );
                     } ) ||
                 !Check( inA.Create.ErrorCode == CE_OK,
                         "club game created" ) ) {
                return false;
            }
        }

        auto makeClubFilter = []( const uint8_t kind ) {
            edNetChallengeSearchFilter filter = MakeFilter( 0ull );
            filter.Kind = kind;
            filter.RaceMode =
                ( kind == edNetChallengeSearchFilter::SK_IntraClub )
                    ? edNetSessionTDU::RM_IntraClub
                    : edNetSessionTDU::RM_InterClub;
            filter.ClubID = kMyClub;
            return filter;
        };
        if ( !Search(
                 "B intra-club search (club 7)", a, inA, b, inB,
                 makeClubFilter( edNetChallengeSearchFilter::SK_IntraClub ) ) ||
             !Check( inB.Search.Rows.size() == 1u &&
                         inB.Search.Rows[0].Session.GameID == games[0].GameID,
                     "intra-club lists only my club's intra game" ) ) {
            return false;
        }
        if ( !Search(
                 "B inter-club search (club 7)", a, inA, b, inB,
                 makeClubFilter( edNetChallengeSearchFilter::SK_InterClub ) ) ||
             !Check( inB.Search.Rows.size() == 1u &&
                         inB.Search.Rows[0].Session.GameID == games[2].GameID,
                     "inter-club lists only other clubs' open inter games" ) ) {
            return false;
        }
        if ( !Search( "B challenge search spot X after club games", a, inA, b,
                      inB, MakeFilter( kSpotX ) ) ||
             !Check( inB.Search.Rows.empty(),
                     "challenge search ignores club games" ) ) {
            return false;
        }

        // FUN_00866d50 / FUN_00633470 ("Id = %u")
        edNetChallengeSearchFilter byID;
        byID.Kind = edNetChallengeSearchFilter::SK_ByID;
        byID.GameID = games[4].GameID;
        if ( !Search( "B search by game ID (reserved inter game)", a, inA, b,
                      inB, byID ) ||
             !Check( inB.Search.Rows.size() == 1u &&
                         inB.Search.Rows[0].Session.GameID == games[4].GameID,
                     "by ID lists exactly that game, whatever its kind" ) ) {
            return false;
        }
        byID.GameID = baseGameID + 0x1ffu;
        return Search( "B search by unknown game ID", a, inA, b, inB, byID ) &&
               Check( inB.Search.Rows.empty(), "unknown ID lists nothing" );
    }
} // namespace ChallengeProbe

// Headless P2P peers for load tests (-bots <n>). Each bot logs in, joins the
// freeride session of a real client through SessionMaster, P2P-logs in to its
// host (port layouts of P2PPlayer::serialize / CP2PGameService::onP2PLogin /
// P2PCarStateBlock::write) and then drives a circle: keepalives every 3 s and
// a retime car state to every peer at -bots_rate Hz. Bots advertise NAT 3 so
// they never become GameMaster; incoming P2P actions are acked and only
// e_incoming_player / e_leaving_player are interpreted.
namespace P2PBots {
    using namespace edNetSessionMaster;

    static constexpr char kProtocol[] = "TestDriveV2.30";
    static constexpr char kVersion[] = "PC Beta - 2.41A";
    static constexpr uint8_t kNatType = 3;
    static constexpr uint8_t kFlagDisplayed = 1 << 1;
    static constexpr uint32_t kKeepAliveMs = 3000u;
    static constexpr uint32_t kJoinRetryMs = 2000u;
    static constexpr uint32_t kUpdateUserMs = 5000u;
    static constexpr uint32_t kSessionInfosCapacity = 0x4000;

    struct Peer {
        int32_t Index = -1;
        edNetAddress Address;
        std::string Name;
        std::vector<uint8_t> Desc; // probe P2P host: joiner player desc
    };

    enum eState : int32_t {
        S_Joining = 0,
        S_P2PLogin,
        S_SessionInfos,
        S_Playing,
        S_Failed
    };

    struct Bot {
        Probe Client;
        int32_t ID = 0;
        eState State = S_Joining;
        uint32_t GameID = 0u;
        edNetAddress Host;
        int32_t LocalIndex = -1;
        std::vector<Peer> Peers;
        std::vector<uint8_t> SessionInfos;
        uint64_t LastJoinMs = 0ull;
        uint64_t LastKeepAliveMs = 0ull;
        uint64_t LastCarStateMs = 0ull;
        uint64_t LastUpdateUserMs = 0ull;
        float Radius = 10.0f;
        float AngularSpeed = 1.0f;
        float Phase = 0.0f;
        uint64_t SentCarStates = 0ull;
        uint64_t ReceivedActions = 0ull;
        int32_t CarID = 0;
        uint64_t PlayingSinceMs = 0ull;
        bool bFriendRequestSent = false;
        bool bClubAvatarSent = false;
        uint32_t InterGroup = 0u;
        uint32_t FollowGameID = 0u; // leader's inter-club game to join
        uint32_t ClubTeam = 0u;     // e_inter_club_info (0 = -bots_club)
        std::string ClubName = "BOT CLUB";
        uint64_t LastFollowMs = 0ull;
        bool bInterClubInfoPending = false;
        bool bReplayStreamRequested = false;
        uint8_t StateFlags = 0u; // P2PPlayer flags (F_Master for a host)
        uint64_t LastClubSearchMs = 0ull;
        bool bIntraJoin = false;
        uint32_t JoinedClubGameID = 0u;
        bool bReadySent = false;
        int32_t MirroredState = -1;
        uint64_t RaceStartMs = 0ull;
        bool bFinishSent = false;
    };

    static void
    SendFriendsCall( Bot &bot, edStore &request, const char *pWhat ) {
        const int32_t id = bot.ID;
        bot.Client.Actions.callAction(
            bot.Client.Proxy.getCoreAddress(), request,
            [id, pWhat]( const edNetActionClient::Reply &reply ) {
                const int32_t error =
                    ( reply.Result == edNetActionClient::CR_Success &&
                      reply.pReply != nullptr )
                        ? reply.pReply->readByte()
                        : -1;
                OTDU_LOG_ALWAYS( "[bot %d] %s -> %d\n", id, pWhat, error );
            },
            GetTimeMs(), 1500, 7 );
    }

    static void WriteExtendedInfo( Bot &bot, edStore &out ) {
        // ExtendedInfoGamespy::serialize (FUN_008528e0)
        const edNetAddress &address = bot.Client.Proxy.getPublicAddress();
        out.updateCRC( edNetRPC::ExtendedInfoGamespy() );
        out.writeULongLong( uint64_t( bot.Client.ProfileID ) );
        out.writeInteger( int32_t( address.IP ) );
        out.writeUShort( address.Port );
        out.writeInteger( 0 );
        out.writeUShort( 0 );
    }

    static bool ReadPeerAddress( edStore &desc,
                                 edNetAddress &outAddress,
                                 std::string &outName ) {
        // Head of P2PPlayer::unserialize (FUN_008589c0)
        if ( desc.compareStreamCRC( uint32_t( edNetRPC::PlayerDesc() ) ) !=
             0 ) {
            return false;
        }
        desc.readByte();
        desc.readByte();
        desc.readUInteger();
        char nickname[17] = {};
        desc.readStringNoAlloc( nickname, 16 );
        desc.readULong();
        desc.readUShort();
        desc.readByte();
        desc.readByte();
        desc.readUInteger();
        desc.readUInteger();
        uint8_t extBuffer[0x80];
        edStore ext;
        ext.bindExternalBuffer( extBuffer, sizeof( extBuffer ) );
        if ( !desc.popObjectNoAlloc( ext ) ||
             ext.compareStreamCRC(
                 uint32_t( edNetRPC::ExtendedInfoGamespy() ) ) != 0 ) {
            return false;
        }
        ext.readULongLong();
        outAddress.IP = ext.readUInteger();
        outAddress.Port = ext.readUShort();
        outName = nickname;
        return desc.getStatus() == 0 && outAddress.isValid();
    }

    static void GetPose( const Bot &bot,
                         const float timeS,
                         float outPosition[3],
                         float &outYaw,
                         float outVelocity[3] ) {
        if ( gbBotsParked ) {
            const int32_t kColumns = gBotsColumns;
            static constexpr float kColumnSpacing = 5.0f;
            static constexpr float kRowSpacing = 10.0f;
            const int32_t column = bot.ID % kColumns;
            const int32_t row = bot.ID / kColumns;
            outPosition[0] = gBotsCenter[0] + ( float( column ) -
                                                float( kColumns - 1 ) * 0.5f ) *
                                                  kColumnSpacing;
            outPosition[1] = gBotsCenter[1];
            outPosition[2] = gBotsCenter[2] + float( row ) * kRowSpacing;
            outYaw = 0.0f;
            outVelocity[0] = outVelocity[1] = outVelocity[2] = 0.0f;
            return;
        }
        const float angle = bot.Phase + bot.AngularSpeed * timeS;
        outPosition[0] = gBotsCenter[0] + bot.Radius * std::cos( angle );
        outPosition[1] = gBotsCenter[1];
        outPosition[2] = gBotsCenter[2] + bot.Radius * std::sin( angle );
        // Forward = matrix row 2 = (sin yaw, 0, cos yaw) (MakeRotationMatY)
        outYaw = -angle;
        const float speed = bot.Radius * bot.AngularSpeed;
        outVelocity[0] = -std::sin( angle ) * speed;
        outVelocity[1] = 0.0f;
        outVelocity[2] = std::cos( angle ) * speed;
    }

    static void WritePlayerDesc( Bot &bot, edStore &out, const float timeS ) {
        // P2PPlayer::serialize (FUN_00857960), car not in world branch
        const edNetAddress &address = bot.Client.Proxy.getPublicAddress();
        out.updateCRC( edNetRPC::PlayerDesc() );
        out.writeByte( uint8_t( std::max( bot.LocalIndex, 0 ) ) );
        out.writeByte( uint8_t( kNatType << 5 ) | bot.StateFlags );
        out.writeInteger( int32_t( bot.Client.ProfileID ) );
        out.writeString( bot.Client.Nick.c_str() );
        out.writeInteger( int32_t( address.IP ) );
        out.writeUShort( address.Port );
        out.writeByte( 1 );
        out.writeByte( kFlagDisplayed );
        out.writeInteger( 0 );                               // lobby score
        out.writeInteger( int32_t( bot.Client.ProfileID ) ); // +0x24c0

        uint8_t extBuffer[0x40];
        edStore ext;
        ext.bindExternalBuffer( extBuffer, sizeof( extBuffer ) );
        WriteExtendedInfo( bot, ext );
        out.writeObject( ext );

        out.writeUShort( uint16_t( bot.CarID ) );
        out.writeByte( 0 );
        out.writeByte( 0 );
        out.writeByte( 0 );
        out.writeByte( 0 );
        for ( int32_t i = 0; i < 4 * 3; i++ ) {
            out.writeByte( 0x80 );
        }
        out.writeULongLong( 0ull );
        if ( gBotsAvatarDesc.empty() ) {
            out.writeByte( 0 );
        } else {
            out.writeByte( 1 );
            edStore avatar;
            avatar.bindExternalBuffer( gBotsAvatarDesc.data(),
                                       uint32_t( gBotsAvatarDesc.size() ) );
            out.writeObject( avatar );
        }
        out.writeByte( 0 );

        float position[3];
        float velocity[3];
        float yaw = 0.0f;
        GetPose( bot, timeS, position, yaw, velocity );
        out.writeFloat( 0.0f );
        out.writeFloat( yaw );
        out.writeFloat( 0.0f );
        out.writeFloat( position[0] );
        out.writeFloat( position[1] );
        out.writeFloat( position[2] );

        out.writeInteger( 0 );
        out.writeByte( 1 );
        out.writeInteger( 0 );
        out.writeString( "" );
        out.writeString( "" );
        out.writeByte( 0xff );
        out.writeULongLong( 0ull );
    }

    static void WriteCarState( Bot &bot, edStore &out, const float timeS ) {
        // r_retime_physic_variable (p2p_car.cpp sender + FUN_0086b650)
        float position[3];
        float velocity[3];
        float yaw = 0.0f;
        GetPose( bot, timeS, position, yaw, velocity );
        out.updateCRC( edNetRPC::RRetimePhysicVariable() );
        out.writeByte( uint8_t( bot.LocalIndex ) );
        out.writeInteger( int32_t( GetTimeMs() ) );
        out.writeByte( kFlagDisplayed );
        out.writeFloat( position[0] );
        out.writeFloat( position[1] );
        out.writeFloat( position[2] );
        out.writeFloat( 0.0f );
        out.writeFloat( yaw );
        out.writeFloat( 0.0f );
        out.writeFloat( 0.0f );
        out.writeFloat( gbBotsParked ? 0.0f : -bot.AngularSpeed );
        out.writeFloat( 0.0f );
        out.writeFloat( velocity[0] );
        out.writeFloat( velocity[1] );
        out.writeFloat( velocity[2] );
        if ( gbBotsParked ) {
            // accel / brake / steer 0, handbrake 1 (code 1); gear 1
            out.writeByte( uint8_t( 1 << 4 ) );
            out.writeByte( uint8_t( 1 << 4 ) );
        } else {
            // accel 0.5 (code 2), brake / handbrake / steer 0
            out.writeByte( 2 );
            out.writeFloat( 0.5f );
            out.writeByte( uint8_t( 3 << 4 ) );
        }
        out.writeUShort( 0 );
    }

    static void
    SendMemberState( Bot &bot, const uint32_t group, const uint32_t slot ) {
        // GMClub::SendMemberState FUN_007aa280
        edStore state;
        state.updateCRC( edNetRPC::EMemberState() );
        state.writeInteger( int32_t( group ) );
        state.writeInteger( int32_t( slot ) );
        state.writeInteger( 0 );
        state.writeByte( 0 );
        state.writeByte( 0 );
        state.writeUShort( 0xffff );
        std::vector<edNetAddress> targets = { bot.Host };
        for ( const Peer &peer : bot.Peers ) {
            if ( std::find( targets.begin(), targets.end(), peer.Address ) ==
                 targets.end() ) {
                targets.push_back( peer.Address );
            }
        }
        for ( const edNetAddress &target : targets ) {
            bot.Client.Actions.callAction(
                target, state, []( const edNetActionClient::Reply & ) {},
                GetTimeMs() );
        }
    }

    static void AddPeer( Bot &bot,
                         const int32_t index,
                         const edNetAddress &address,
                         const std::string &name ) {
        if ( index == bot.LocalIndex ) {
            return;
        }
        for ( Peer &peer : bot.Peers ) {
            if ( peer.Index == index ) {
                peer.Address = address;
                peer.Name = name;
                return;
            }
        }
        bot.Peers.push_back( { index, address, name } );
    }

    // Reliable P2P action to every known player (host included)
    static void SendToOthers( Bot &bot, const edStore &message ) {
        bool bHostIsPeer = false;
        for ( const Peer &peer : bot.Peers ) {
            bHostIsPeer |= peer.Address == bot.Host;
            bot.Client.Actions.callAction(
                peer.Address, message,
                []( const edNetActionClient::Reply & ) {}, GetTimeMs() );
        }
        if ( !bHostIsPeer && bot.Host.isValid() ) {
            bot.Client.Actions.callAction(
                bot.Host, message, []( const edNetActionClient::Reply & ) {},
                GetTimeMs() );
        }
    }

    // CP2PGameService::declareEvent (FUN_0087fbe0)
    static void DeclareLobbyEvent( Bot &bot,
                                   const uint16_t eventID,
                                   const uint32_t value ) {
        uint8_t buffer[0x80];
        edStore message;
        message.bindExternalBuffer( buffer, sizeof( buffer ) );
        message.updateCRC( edNetRPC::RDeclareEvent() );
        message.writeUShort( uint16_t( bot.LocalIndex ) );
        message.writeUShort( eventID );
        message.writeInteger( int32_t( value ) );
        for ( int32_t i = 1; i < 5; i++ ) {
            message.writeInteger( 0 );
        }
        message.writeULongLong( 0ull );
        message.writeULongLong( 0ull );
        message.writeInteger( 0 );
        SendToOthers( bot, message );
    }

    // GameSessionOnline::setLocalParticipantState (FUN_00806f60)
    static void DeclarePlayerState( Bot &bot, const int32_t state ) {
        uint8_t buffer[0x80];
        edStore message;
        message.bindExternalBuffer( buffer, sizeof( buffer ) );
        message.updateCRC( edNetRPC::EDeclarePlayerState() );
        message.writeInteger( bot.LocalIndex );
        message.writeInteger( state );
        SendToOthers( bot, message );
    }

    // GameMechanism finished message (FUN_00423640, type 0xb)
    static void SendRaceFinished( Bot &bot, const float raceTimeS ) {
        uint8_t buffer[0x80];
        edStore message;
        message.bindExternalBuffer( buffer, sizeof( buffer ) );
        message.updateCRC( edNetRPC::EGMechanics() );
        message.writeByte( 0xb );
        message.writeInteger( bot.LocalIndex );
        message.writeFloat( raceTimeS );
        message.writeFloat( 0.0f );  // penalty ratio
        message.writeInteger( 1 );   // player level
        message.writeFloat( 16.0f ); // time-out duration (retail default)
        message.writeFloat( 10.0f ); // countdown delay (retail default)
        message.writeInteger( 2 );   // end reason: race over
        SendToOthers( bot, message );
    }

    static void TickRace( Bot &bot, const uint64_t nowMs ) {
        if ( !bot.bReadySent && bot.LocalIndex != -1 &&
             nowMs > bot.PlayingSinceMs + 3000ull ) {
            bot.bReadySent = true;
            DeclareLobbyEvent( bot, 1u /* LE_PlayerIsReady */, 1u );
            OTDU_LOG_ALWAYS( "[bot %d] ready in the lobby\n", bot.ID );
        }
        if ( bot.RaceStartMs != 0ull && !bot.bFinishSent &&
             nowMs >
                 bot.RaceStartMs + uint64_t( gBotsFinishAfterS ) * 1000ull ) {
            bot.bFinishSent = true;
            const float raceTimeS = float( nowMs - bot.RaceStartMs ) * 0.001f;
            SendRaceFinished( bot, raceTimeS );
            DeclarePlayerState( bot, 5 /* PS_Finished */ );
            OTDU_LOG_ALWAYS( "[bot %d] finished the race in %.1f s\n", bot.ID,
                             double( raceTimeS ) );
        }
    }

    static bool OnRequest( Bot &bot, edNetActionClient::Request &request ) {
        bot.ReceivedActions++;
        edStore &message = request.Message;
        const uint16_t id = message.getStreamCRC();
        if ( id == edNetRPC::ACreateOrJoinFreeRide() ||
             id == edNetRPC::AJoinFree() || id == edNetRPC::ASearch() ) {
            const uint8_t *pData = message.getBuffer();
            bot.Client.Inbox.emplace_back( pData,
                                           pData + message.getWrittenSize() );
        } else if ( id ==
                    edNetRPC::MessageID( OpenTDURPC::kFriendRequestEvent ) ) {
            const uint32_t fromID = message.readUInteger();
            OTDU_LOG_ALWAYS( "[bot %d] friend request from profile %u\n",
                             bot.ID, fromID );
            if ( gbBotsFriendAccept ) {
                edStore answer;
                answer.updateCRC(
                    edNetRPC::MessageID( OpenTDURPC::kFriendsAnswer ) );
                answer.writeInteger( int32_t( fromID ) );
                answer.writeByte( 1 );
                SendFriendsCall( bot, answer, "accept" );
            }
        } else if ( id ==
                    edNetRPC::MessageID( OpenTDURPC::kFriendsChangedEvent ) ) {
            OTDU_LOG_ALWAYS( "[bot %d] friends list changed\n", bot.ID );
        } else if ( id == edNetRPC::EOpenReplayStreamCmd() ||
                    id == edNetRPC::ECloseReplayStreamCmd() ) {
            const uint32_t streamID = message.readUInteger();
            OTDU_LOG_ALWAYS(
                "[bot %d] %s replay stream %08X from %s\n", bot.ID,
                ( id == edNetRPC::EOpenReplayStreamCmd() ) ? "open" : "close",
                streamID, request.Sender.toString().c_str() );
        } else if ( id == edNetRPC::RFindJoinInterClub() ) {
            // GMClub member side (FUN_007ac350): the bots acknowledge their
            // group leader's join request without searching the game
            const uint32_t group = message.readUInteger();
            const uint32_t gameID = message.readUInteger();
            OTDU_LOG_ALWAYS( "[bot %d] leader joins game %u (group %u), "
                             "following\n",
                             bot.ID, gameID, group );
            request.Reply.updateCRC( edNetRPC::AFindJoinInterClub() );
            request.Reply.writeByte( 1 );
            bot.FollowGameID = gameID;
            bot.LastFollowMs = 0ull;
        } else if ( id == edNetRPC::RDeclareEvent() ) {
            const uint16_t sender = message.readUShort();
            const uint16_t eventID = message.readUShort();
            const uint32_t value = message.readUInteger();
            OTDU_LOG_ALWAYS( "[bot %d] lobby event %u (value %u) from %u\n",
                             bot.ID, eventID, value, sender );
            if ( eventID == 1u && value == 0u && bot.bReadySent &&
                 bot.RaceStartMs == 0ull ) {
                bot.bReadySent = false; // host reset the ready flags
            }
        } else if ( id == edNetRPC::EDeclarePlayerState() ) {
            // GameSessionOnline state sync (FUN_00807020): mirror every state
            // the others declare so the master can send the start signal
            const int32_t sender = message.readInteger();
            const int32_t state = message.readInteger();
            if ( bot.LocalIndex != -1 && sender != bot.LocalIndex &&
                 state != bot.MirroredState && !bot.bFinishSent ) {
                bot.MirroredState = state;
                DeclarePlayerState( bot, state );
                OTDU_LOG_ALWAYS( "[bot %d] player %d is in state %d, "
                                 "following\n",
                                 bot.ID, sender, state );
                if ( state == 7 /* PS_Racing */ && bot.RaceStartMs == 0ull ) {
                    bot.RaceStartMs = GetTimeMs();
                }
            }
        } else if ( id == edNetRPC::EStartSignal() ) {
            OTDU_LOG_ALWAYS( "[bot %d] start signal from %u (state %d)\n",
                             bot.ID, unsigned( message.readByte() ),
                             bot.MirroredState );
        } else if ( id == edNetRPC::RP2PProbe() ) {
            // CP2PGameService r_p2pprobe (FUN_00859d30): answer to the sender
            if ( bot.LocalIndex == -1 ) {
                return true;
            }
            uint8_t buffer[0x20];
            edStore answer;
            answer.bindExternalBuffer( buffer, sizeof( buffer ) );
            answer.updateCRC( edNetRPC::AP2PProbe() );
            answer.writeByte( uint8_t( bot.LocalIndex ) );
            answer.writeByte( uint8_t( 1u + bot.Peers.size() ) );
            bot.Client.Actions.callActionUnreliable( request.Sender, answer );
        } else if ( id == edNetRPC::RRoundTripUpdate() ) {
            // CP2PGameService::onRoundTripRequest (FUN_00859d30)
            const float receiveTime = float( GetTimeMs() ) * 0.001f;
            message.readByte();
            const uint8_t requestID = message.readByte();
            if ( bot.LocalIndex == -1 ) {
                return true;
            }
            uint8_t buffer[0x20];
            edStore reply;
            reply.bindExternalBuffer( buffer, sizeof( buffer ) );
            reply.updateCRC( edNetRPC::ARoundTripUpdate() );
            reply.writeByte( uint8_t( bot.LocalIndex ) );
            reply.writeByte( requestID );
            reply.writeFloat( receiveTime );
            reply.writeFloat( float( GetTimeMs() ) * 0.001f );
            bot.Client.Actions.callActionUnreliable( request.Sender, reply );
        } else if ( id == edNetRPC::EMemberState() ) {
            // GMClub inter-club group (FUN_007ac2c0 / FUN_007ac350): follow a
            // member into its group, bot k in slot k + 2
            const uint32_t group = message.readUInteger();
            const uint32_t index = message.readUInteger();
            if ( gBotsClubTeam != 0u && group != 0u && index != 0u &&
                 group != bot.InterGroup ) {
                bot.InterGroup = group;
                const uint32_t slot =
                    std::min<uint32_t>( uint32_t( bot.ID ) + 2u, 4u );
                SendMemberState( bot, group, slot );
                OTDU_LOG_ALWAYS( "[bot %d] joined inter-club group %u (slot "
                                 "%u)\n",
                                 bot.ID, group, slot );
            }
        } else if ( id == edNetRPC::EMemberStateError() ) {
            if ( message.readInteger() == bot.LocalIndex ) {
                OTDU_LOG_ALWAYS( "[bot %d] refused by inter-club group %u\n",
                                 bot.ID, bot.InterGroup );
                bot.InterGroup = 0u;
            }
        } else if ( id == edNetRPC::EIncomingPlayer() ) {
            if ( message.readUInteger() != bot.GameID ) {
                return true;
            }
            const int32_t index = message.readInteger();
            uint8_t descBuffer[0x400];
            edStore desc;
            desc.bindExternalBuffer( descBuffer, sizeof( descBuffer ) );
            edNetAddress address;
            std::string name;
            if ( message.popObjectNoAlloc( desc ) &&
                 ReadPeerAddress( desc, address, name ) ) {
                AddPeer( bot, index, address, name );
            }
        } else if ( id == edNetRPC::ELeavingPlayer() ) {
            const int32_t index = message.readInteger();
            bot.Peers.erase( std::remove_if( bot.Peers.begin(), bot.Peers.end(),
                                             [index]( const Peer &peer ) {
                                                 return peer.Index == index;
                                             } ),
                             bot.Peers.end() );
        }
        return true;
    }

    static void SendCreateOrJoin( Bot &bot ) {
        CreateOrJoinFreeRideRequest request;
        strncpy( request.Client.Nickname, bot.Client.Nick.c_str(),
                 edNetSessionClientDesc::kNicknameLength );
        edNetSessionFreeRide &desc = request.Session;
        desc.ID = bot.Client.ProfileID;
        strncpy( desc.Protocol, kProtocol,
                 edNetSessionFreeRide::kStringLength );
        strncpy( desc.Version, kVersion, edNetSessionFreeRide::kStringLength );
        desc.NumPlayers = 1;
        desc.MaxPlayers = 32;
        desc.Level = 1;
        desc.BBox[0] = gBotsCenter[0] - 1500.0f;
        desc.BBox[1] = gBotsCenter[2] - 1500.0f;
        desc.BBox[2] = gBotsCenter[0] + 1500.0f;
        desc.BBox[3] = gBotsCenter[2] + 1500.0f;
        if ( gBotsClubTeam != 0u ) {
            snprintf( desc.Version, sizeof( desc.Version ), "CLUB_%u %s",
                      gBotsClubTeam, kVersion );
            desc.Version[edNetSessionFreeRide::kStringLength - 1] = '\0';
            desc.MaxPlayers = 16;
            desc.BBox[0] = 1000.0f;
            desc.BBox[1] = 1000.0f;
            desc.BBox[2] = 2000.0f;
            desc.BBox[3] = 2000.0f;
        }
        edNetGamespyKeys keys;
        keys.GamespyInfos = bot.Client.ProfileID;
        keys.PublicAddress = bot.Client.Proxy.getPublicAddress();
        desc.setKeys( keys );
        request.bHasExtraInfos = true;
        request.ExtraInfos.LocalUserID = bot.Client.ProfileID;
        request.ExtraInfos.Level = 1;

        edStore message;
        request.write( message );
        bot.Client.Actions.callActionUnreliable(
            bot.Client.Proxy.getCoreAddress(), message );
    }

    static void OnSessionInfos( Bot &bot, const uint32_t size ) {
        edStore infos;
        infos.bindExternalBuffer( bot.SessionInfos.data(), size );
        if ( infos.getStreamCRC() != edNetRPC::CurrentSessionInfos() ) {
            bot.State = S_Failed;
            return;
        }
        bot.LocalIndex = infos.readInteger();
        infos.readByte();
        infos.readUInteger();
        while ( infos.isWithinBounds() ) {
            const int32_t index = infos.readByte();
            uint8_t descBuffer[0x400];
            edStore desc;
            desc.bindExternalBuffer( descBuffer, sizeof( descBuffer ) );
            if ( !infos.popObjectNoAlloc( desc ) ) {
                break;
            }
            edNetAddress address;
            std::string name;
            if ( ReadPeerAddress( desc, address, name ) ) {
                AddPeer( bot, index, address, name );
            }
        }
        for ( Peer &peer : bot.Peers ) {
            if ( peer.Address.IP == bot.Host.IP &&
                 peer.Address.Port == bot.Host.Port ) {
                peer.Address = bot.Host;
            }
        }
        bot.State = S_Playing;
        OTDU_LOG_ALWAYS( "[bot %d] %s joined game %u as slot %d (%zu peers)\n",
                         bot.ID, bot.Client.Nick.c_str(), bot.GameID,
                         bot.LocalIndex, bot.Peers.size() );
    }

    static void SendP2PLogin( Bot &bot, const float timeS ) {
        uint8_t extBuffer[0x40];
        edStore ext;
        ext.bindExternalBuffer( extBuffer, sizeof( extBuffer ) );
        WriteExtendedInfo( bot, ext );

        edNetSessionClientDesc session;
        session.Address = bot.Client.Proxy.getPublicAddress();
        strncpy( session.Nickname, bot.Client.Nick.c_str(),
                 edNetSessionClientDesc::kNicknameLength );
        session.ExtendedInfoSize = ext.getWrittenSize();
        memcpy( session.ExtendedInfo, ext.getBuffer(),
                std::min<uint32_t>(
                    ext.getWrittenSize(),
                    edNetSessionClientDesc::kExtendedInfoCapacity ) );
        uint8_t sessionBuffer[0x80];
        edStore sessionStore;
        sessionStore.bindExternalBuffer( sessionBuffer,
                                         sizeof( sessionBuffer ) );
        session.write( sessionStore );

        uint8_t descBuffer[0x200];
        edStore desc;
        desc.bindExternalBuffer( descBuffer, sizeof( descBuffer ) );
        WritePlayerDesc( bot, desc, timeS );

        edStore login;
        login.updateCRC( edNetRPC::RP2PLogin() );
        login.writeObject( sessionStore );
        login.writeInteger( int32_t( bot.GameID ) );
        login.writeInteger( int32_t( bot.Client.ProfileID ) );
        login.writeObject( desc );
        login.writeByte( 0 );

        bot.State = S_P2PLogin;
        Bot *pBot = &bot;
        bot.Client.Actions.callAction(
            bot.Host, login,
            [pBot]( const edNetActionClient::Reply &reply ) {
                if ( reply.Result != edNetActionClient::CR_Success ||
                     reply.pReply == nullptr ||
                     reply.pReply->getStreamCRC() != edNetRPC::AP2PLogin() ) {
                    OTDU_LOG_ALWAYS( "[bot %d] P2P login failed (%d)\n",
                                     pBot->ID, int32_t( reply.Result ) );
                    pBot->State = S_Joining;
                    return;
                }
                const int32_t index = reply.pReply->readInteger();
                if ( index < 0 || reply.BufferID == 0u ||
                     reply.BufferSize > kSessionInfosCapacity ) {
                    OTDU_LOG_ALWAYS( "[bot %d] P2P login refused (%d)\n",
                                     pBot->ID, index );
                    pBot->State = S_Joining;
                    return;
                }
                pBot->State = S_SessionInfos;
                pBot->SessionInfos.assign( kSessionInfosCapacity, 0u );
                const uint32_t size = reply.BufferSize;
                pBot->Client.NetBuffers.getNetBuffer(
                    pBot->Host, reply.BufferID, pBot->SessionInfos.data(), size,
                    [pBot, size]( const bool bSuccess ) {
                        if ( !bSuccess ) {
                            pBot->State = S_Joining;
                            return;
                        }
                        OnSessionInfos( *pBot, size );
                    },
                    GetTimeMs() );
            },
            GetTimeMs(), 500, 10 );
    }

    static void Tick( Bot &bot, const uint64_t nowMs, const float timeS ) {
        bot.Client.pumpOnce();
        for ( std::vector<uint8_t> &data : bot.Client.Inbox ) {
            edStore message;
            message.bindExternalBuffer( data.data(), uint32_t( data.size() ) );
            if ( gbBotsJoinClubGame && bot.FollowGameID == 0u &&
                 bot.JoinedClubGameID == 0u &&
                 message.getStreamCRC() == edNetRPC::ASearch() ) {
                SearchReply search;
                if ( !search.parse( message ) ) {
                    continue;
                }
                for ( const SearchReply::Row &row : search.Rows ) {
                    const edNetSessionTDU &session = row.Session;
                    if ( session.ClubID != gBotsClubTeam ||
                         session.GameID == bot.GameID ) {
                        continue;
                    }
                    bot.FollowGameID = session.GameID;
                    bot.LastFollowMs = 0ull;
                    bot.bIntraJoin = true;
                    OTDU_LOG_ALWAYS( "[bot %d] found intra-club game %u hosted "
                                     "by '%s', joining\n",
                                     bot.ID, session.GameID, session.HostName );
                    break;
                }
                continue;
            }
            if ( bot.FollowGameID != 0u &&
                 message.getStreamCRC() == edNetRPC::AJoinFree() ) {
                // GMClub member: 0x27 found → 0x25 → 0x1e/0x1f join
                JoinFreeReply join;
                if ( !join.parse( message ) || !join.bHasSession ||
                     join.ErrorCode != CE_OK ) {
                    continue;
                }
                bot.GameID = bot.FollowGameID;
                bot.FollowGameID = 0u;
                bot.Host = join.Session.HostAddress;
                bot.Peers.clear();
                bot.LocalIndex = -1;
                bot.InterGroup = 0u;
                bot.bInterClubInfoPending = !bot.bIntraJoin;
                if ( bot.bIntraJoin ) {
                    bot.JoinedClubGameID = bot.GameID;
                    bot.bReadySent = false;
                    bot.MirroredState = -1;
                    bot.RaceStartMs = 0ull;
                    bot.bFinishSent = false;
                }
                OTDU_LOG_ALWAYS( "[bot %d] joined game %u on the server, P2P "
                                 "login to %s\n",
                                 bot.ID, bot.GameID,
                                 bot.Host.toString().c_str() );
                SendP2PLogin( bot, timeS );
                continue;
            }
            if ( bot.State != S_Joining ||
                 message.getStreamCRC() != edNetRPC::ACreateOrJoinFreeRide() ) {
                continue;
            }
            CreateOrJoinFreeRideReply reply;
            if ( !reply.parse( message ) || !reply.bHasSession ) {
                continue;
            }
            if ( reply.ErrorCode != COJ_Joined ) {
                // Created (no joinable session yet, e.g. the host is full of
                // pending joins): bots never host, retry the join.
                OTDU_LOG_ALWAYS( "[bot %d] no session to join (error %u), "
                                 "retrying; is a real client hosting?\n",
                                 bot.ID, reply.ErrorCode );
                if ( reply.ErrorCode == COJ_Created ) {
                    // Bots never host: drop the session the server made for
                    // us, else the next real client joins a dead session
                    edNetSessionMaster::DeleteRequest remove;
                    remove.GameID = reply.Session.GameID;
                    edStore message;
                    remove.write( message );
                    bot.Client.Actions.callActionUnreliable(
                        bot.Client.Proxy.getCoreAddress(), message );
                }
                continue;
            }
            bot.GameID = reply.Session.GameID;
            edNetGamespyKeys keys;
            bot.Host = ( reply.Session.getKeys( keys ) &&
                         keys.PublicAddress.isValid() )
                           ? keys.PublicAddress
                           : reply.Session.HostAddress;
            SendP2PLogin( bot, timeS );
        }
        bot.Client.Inbox.clear();
        bot.Client.InboxSenders.clear();

        if ( bot.FollowGameID != 0u && nowMs > bot.LastFollowMs + 300ull ) {
            bot.LastFollowMs = nowMs;
            JoinFreeRequest join;
            strncpy( join.Client.Nickname, bot.Client.Nick.c_str(),
                     edNetSessionClientDesc::kNicknameLength );
            join.Session.GameID = bot.FollowGameID;
            edStore message;
            join.write( message );
            bot.Client.Actions.callActionUnreliable(
                bot.Client.Proxy.getCoreAddress(), message );
            return;
        }
        if ( gbBotsJoinClubGame && bot.State == S_Playing &&
             bot.JoinedClubGameID == 0u &&
             nowMs > bot.LastClubSearchMs + 2000ull ) {
            bot.LastClubSearchMs = nowMs;
            SearchRequest request;
            request.Filter.Kind = edNetChallengeSearchFilter::SK_IntraClub;
            request.Filter.RaceMode = edNetSessionTDU::RM_IntraClub;
            request.Filter.ClubID = gBotsClubTeam;
            request.Filter.bAnyCollisions = true;
            strncpy( request.Filter.Protocol, "TestDriveV2.30",
                     edNetSessionTDU::kStringLength );
            strncpy( request.Filter.Version, "PC Beta - 2.41A",
                     edNetSessionTDU::kStringLength );
            request.MaxResults = 16u;
            edStore message;
            request.write( message );
            ChallengeProbe::Send( bot.Client, message );
        }
        if ( bot.State == S_Playing && bot.bInterClubInfoPending ) {
            // GMClub 0x20 (kind 2): e_inter_club_info to the game host
            bot.bInterClubInfoPending = false;
            edStore info;
            info.updateCRC( edNetRPC::EInterClubInfo() );
            info.writeInteger( int32_t( bot.Client.ProfileID ) );
            info.writeInteger( int32_t(
                ( bot.ClubTeam != 0u ) ? bot.ClubTeam : gBotsClubTeam ) );
            info.writeString( bot.ClubName.c_str() );
            const int32_t botID = bot.ID;
            bot.Client.Actions.callAction(
                bot.Host, info,
                [botID]( const edNetActionClient::Reply &reply ) {
                    const int32_t result =
                        ( reply.Result == edNetActionClient::CR_Success &&
                          reply.pReply != nullptr &&
                          reply.pReply->getStreamCRC() ==
                              edNetRPC::RInterClubInfo() )
                            ? reply.pReply->readByte()
                            : -1;
                    OTDU_LOG_ALWAYS( "[bot %d] r_inter_club_info -> %d\n",
                                     botID, result );
                },
                nowMs );
        }
        if ( bot.State == S_Joining && nowMs > bot.LastJoinMs + kJoinRetryMs ) {
            bot.LastJoinMs = nowMs;
            SendCreateOrJoin( bot );
            return;
        }
        if ( bot.State != S_Playing ) {
            return;
        }

        if ( bot.ID == 0 && !gBotsReplayStream.empty() &&
             !bot.bReplayStreamRequested && !bot.Peers.empty() &&
             nowMs > bot.PlayingSinceMs + 5000ull ) {
            // TestDrive::DebugRecordTrace + CP2PGameService listener
            // 0x8567e0 played by a bot
            bot.bReplayStreamRequested = true;
            edStore create;
            edNetReplayStream::WriteCreate(
                create, bot.Client.ProfileID, bot.Client.Nick.c_str(),
                gBotsReplayStream.c_str(), nullptr );
            Bot *pBot = &bot;
            bot.Client.Actions.callAction(
                bot.Client.Proxy.getCoreAddress(), create,
                [pBot]( const edNetActionClient::Reply &reply ) {
                    if ( reply.Result != edNetActionClient::CR_Success ||
                         reply.pReply == nullptr ||
                         reply.pReply->readByte() ==
                             edNetReplayStream::kErrorFailed ) {
                        OTDU_LOG_ALWAYS( "[bot %d] replay stream create "
                                         "FAILED\n",
                                         pBot->ID );
                        return;
                    }
                    const uint32_t streamID = reply.pReply->readUInteger();
                    OTDU_LOG_ALWAYS( "[bot %d] replay stream %08X created, "
                                     "sending e_openreplaystream_cmd to %zu "
                                     "peer(s)\n",
                                     pBot->ID, streamID, pBot->Peers.size() );
                    for ( const Peer &peer : pBot->Peers ) {
                        uint8_t buffer[0x10];
                        edStore command;
                        command.bindExternalBuffer( buffer, sizeof( buffer ) );
                        command.updateCRC( edNetRPC::EOpenReplayStreamCmd() );
                        command.writeInteger( int32_t( streamID ) );
                        pBot->Client.Actions.callAction(
                            peer.Address, command,
                            []( const edNetActionClient::Reply & ) {},
                            GetTimeMs() );
                    }
                },
                GetTimeMs() );
        }

        if ( gBotsFinishAfterS > 0 ) {
            TickRace( bot, nowMs );
        }

        if ( nowMs > bot.LastKeepAliveMs + kKeepAliveMs ) {
            bot.LastKeepAliveMs = nowMs;
            uint8_t buffer[0x20];
            edStore keepAlive;
            keepAlive.bindExternalBuffer( buffer, sizeof( buffer ) );
            keepAlive.updateCRC( edNetRPC::EKeepAlive() );
            keepAlive.writeInteger( int32_t( bot.GameID ) );
            keepAlive.writeByte( uint8_t( bot.LocalIndex ) );
            for ( const Peer &peer : bot.Peers ) {
                bot.Client.Actions.callActionUnreliable( peer.Address,
                                                         keepAlive );
            }
        }

        if ( bot.PlayingSinceMs == 0ull ) {
            bot.PlayingSinceMs = nowMs;
        }
        if ( gBotsClubTeam != 0u && !gBotsAvatarDesc.empty() &&
             !bot.bClubAvatarSent ) {
            // GMClub::OnIncomingPlayer FUN_007aa3e0: a member sends its
            // avatarconfig to the session (read by FUN_007ac350)
            bot.bClubAvatarSent = true;
            edStore avatar;
            avatar.updateCRC( edNetRPC::EAvatarConfig() );
            for ( const uint8_t byte : gBotsAvatarDesc ) {
                avatar.writeByte( byte );
            }
            const int32_t botID = bot.ID;
            bot.Client.Actions.callAction(
                bot.Host, avatar,
                [botID]( const edNetActionClient::Reply &reply ) {
                    OTDU_LOG_ALWAYS( "[bot %d] club avatar sent (%d)\n", botID,
                                     reply.Result );
                },
                nowMs );
        }
        if ( gBotsFriendRequestTarget != 0u && bot.ID == gNumBots - 1 &&
             !bot.bFriendRequestSent &&
             nowMs > bot.PlayingSinceMs + 15000ull ) {
            bot.bFriendRequestSent = true;
            edStore request;
            request.updateCRC(
                edNetRPC::MessageID( OpenTDURPC::kFriendsRequest ) );
            request.writeInteger( int32_t( gBotsFriendRequestTarget ) );
            SendFriendsCall( bot, request, "friend request" );
        }

        if ( nowMs > bot.LastUpdateUserMs + kUpdateUserMs ) {
            // e_update_user: position for the GPS tracker (map icons)
            bot.LastUpdateUserMs = nowMs;
            float position[3];
            float velocity[3];
            float yaw = 0.0f;
            GetPose( bot, timeS, position, yaw, velocity );
            edNetGPSTracker::UpdateUserEvent event;
            event.UserID = bot.Client.ProfileID;
            strncpy( event.Gamertag, bot.Client.Nick.c_str(),
                     edNetGPSTracker::UpdateUserEvent::kGamertagLength );
            // NAT 1 for the tracker only (NAT 3 marks the map icon as
            // unjoinable, see MngSpots::computeIconColor).
            event.NatType = 1u;
            event.X = position[0];
            event.Z = position[2];
            event.Level = 1u;
            event.CarType = uint32_t( bot.CarID );
            event.GameID = bot.GameID;
            edStore message;
            event.write( message );
            bot.Client.Actions.callActionUnreliable(
                bot.Client.Proxy.getCoreAddress(), message );
        }

        const uint64_t intervalMs = uint64_t( 1000.0f / gBotsRateHz );
        if ( nowMs >= bot.LastCarStateMs + intervalMs ) {
            bot.LastCarStateMs = nowMs;
            uint8_t buffer[0x100];
            edStore carState;
            carState.bindExternalBuffer( buffer, sizeof( buffer ) );
            WriteCarState( bot, carState, timeS );
            for ( const Peer &peer : bot.Peers ) {
                bot.Client.Actions.callActionUnreliable( peer.Address,
                                                         carState );
                bot.SentCarStates++;
            }
        }
    }

    static bool Run( const edNetAddress &serverAddress ) {
        std::vector<std::unique_ptr<Bot>> bots;
        for ( int32_t i = 0; i < gNumBots; i++ ) {
            std::unique_ptr<Bot> pBot = std::make_unique<Bot>();
            Bot &bot = *pBot;
            bot.ID = i;
            bot.Client.Nick = "Bot" + std::to_string( i + 1 );
            bot.Radius = ( 12.0f + 4.0f * float( i % 8 ) ) * gBotsSpread;
            bot.AngularSpeed = 12.0f / bot.Radius;
            bot.Phase = float( i ) * 2.39996f;
            bot.CarID = gbBotsVaryCars
                            ? kBotCarIDs[i % int32_t( std::size( kBotCarIDs ) )]
                            : gBotsCarID;
            if ( !FreeRidePair::Login( bot.Client, serverAddress ) ) {
                OTDU_LOG_ALWAYS( "[bot %d] login failed\n", i );
                return false;
            }
            bot.Client.Proxy.setRelayMode(
                edNetProxy::eRelayMode( gBotsRelayMode ) );
            Bot *pRaw = &bot;
            bot.Client.Actions.setRequestHandler(
                [pRaw]( edNetActionClient::Request &request ) {
                    return OnRequest( *pRaw, request );
                } );
            bots.push_back( std::move( pBot ) );
        }
        OTDU_LOG_ALWAYS( "%d bots logged in; joining around %.1f %.1f %.1f\n",
                         gNumBots, gBotsCenter[0], gBotsCenter[1],
                         gBotsCenter[2] );

        const uint64_t start = GetTimeMs();
        uint64_t lastReportMs = start;
        while ( GetTimeMs() < start + uint64_t( gBotsDurationS ) * 1000ull ) {
            const uint64_t nowMs = GetTimeMs();
            const float timeS = float( nowMs - start ) * 0.001f;
            for ( std::unique_ptr<Bot> &pBot : bots ) {
                Tick( *pBot, nowMs, timeS );
            }
            if ( nowMs > lastReportMs + 10000ull ) {
                lastReportMs = nowMs;
                int32_t numPlaying = 0;
                uint64_t sent = 0ull;
                uint64_t received = 0ull;
                for ( std::unique_ptr<Bot> &pBot : bots ) {
                    numPlaying += ( pBot->State == S_Playing ) ? 1 : 0;
                    sent += pBot->SentCarStates;
                    received += pBot->ReceivedActions;
                }
                OTDU_LOG_ALWAYS( "[bots] %d/%d playing, %llu car states sent, "
                                 "%llu actions received\n",
                                 numPlaying, gNumBots, (unsigned long long)sent,
                                 (unsigned long long)received );
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }

        int32_t numPlaying = 0;
        for ( std::unique_ptr<Bot> &pBot : bots ) {
            Bot &bot = *pBot;
            if ( bot.State != S_Playing ) {
                continue;
            }
            numPlaying++;
            uint8_t buffer[0x20];
            edStore leaving;
            leaving.bindExternalBuffer( buffer, sizeof( buffer ) );
            leaving.updateCRC( edNetRPC::ELeavingPlayer() );
            leaving.writeInteger( bot.LocalIndex );
            for ( const Peer &peer : bot.Peers ) {
                bot.Client.Actions.callActionUnreliable( peer.Address,
                                                         leaving );
            }
            bot.Client.pumpOnce();
        }
        OTDU_LOG_ALWAYS( "%d/%d bots were playing at the end\n", numPlaying,
                         gNumBots );
        return numPlaying == gNumBots;
    }
} // namespace P2PBots

// OpenTDU relay: two probes exchange peer actions through the server
// (-relay_pair <client relay mode>; the server must run with -relay 1 or 2).
namespace RelayPair {
    static constexpr uint32_t kNumUnreliable = 200u;
    static constexpr uint16_t kTestCRC = 0x7e1a;

    static bool Run( const edNetAddress &serverAddress, const int32_t mode ) {
        Probe a;
        Probe b;
        a.Nick = "RelayProbeA";
        b.Nick = "RelayProbeB";
        if ( !FreeRidePair::Login( a, serverAddress ) ||
             !FreeRidePair::Login( b, serverAddress ) ) {
            return false;
        }

        const edNetProxy::eRelayMode relayMode = edNetProxy::eRelayMode( mode );
        a.Proxy.setRelayMode( relayMode );
        b.Proxy.setRelayMode( relayMode );
        const edNetAddress addressA = a.Proxy.getPublicAddress();
        const edNetAddress addressB = b.Proxy.getPublicAddress();
        if ( relayMode == edNetProxy::RM_Fallback ) {
            // Only A gave up on the direct path; B must learn the route.
            a.Proxy.registerRoute( addressB );
        }
        OTDU_LOG_ALWAYS( "A %s -> B %s, client relay mode %d\n",
                         addressA.toString().c_str(),
                         addressB.toString().c_str(), mode );
        a.Inbox.clear();
        b.Inbox.clear();
        b.InboxSenders.clear();
        const uint32_t rawA = a.NumRawDatagrams;
        const uint32_t rawB = b.NumRawDatagrams;

        bool bReplied = false;
        bool bReplySuccess = false;
        edStore request;
        request.updateCRC( kTestCRC );
        request.writeInteger( 1234 );
        a.Actions.callAction(
            addressB, request,
            [&]( const edNetActionClient::Reply &reply ) {
                bReplied = true;
                bReplySuccess = reply.Result == edNetActionClient::CR_Success;
            },
            GetTimeMs(), 500, 10 );

        const uint64_t start = GetTimeMs();
        uint32_t numSent = 0u;
        while ( GetTimeMs() < start + gStepTimeoutMs ) {
            a.pumpOnce();
            b.pumpOnce();
            if ( numSent < kNumUnreliable ) {
                edStore message;
                message.updateCRC( kTestCRC );
                message.writeInteger( int32_t( numSent ) );
                a.Actions.callActionUnreliable( addressB, message );
                numSent++;
            } else if ( bReplied ) {
                break;
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        for ( int32_t i = 0; i < 200; i++ ) {
            a.pumpOnce();
            b.pumpOnce();
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }

        bool bSendersOK = !b.InboxSenders.empty();
        for ( const edNetAddress &sender : b.InboxSenders ) {
            bSendersOK &= sender == addressA;
        }
        const uint32_t received = uint32_t( b.Inbox.size() );
        bool bSuccess =
            FreeRidePair::Check( bReplied && bReplySuccess,
                                 "reliable action answered through the relay" );
        bSuccess &= FreeRidePair::Check(
            bSendersOK, "relayed frames carry the sender's public address" );
        OTDU_LOG_ALWAYS( "B received %u of %u messages\n", received,
                         kNumUnreliable + 1u );
        bSuccess &=
            FreeRidePair::Check( received >= ( kNumUnreliable + 1u ) * 9u / 10u,
                                 "unreliable stream delivered" );
        bSuccess &= FreeRidePair::Check( a.NumRawDatagrams == rawA &&
                                             b.NumRawDatagrams == rawB,
                                         "no direct peer datagrams" );
        return bSuccess;
    }
} // namespace RelayPair

// OpenTDU::Friends + coreresquests::r_friends_getids
namespace FriendsProbe {
    using namespace edNetFriends;

    struct CallResult {
        bool bReplied = false;
        std::vector<uint8_t> Reply;
    };

    static bool Call( Probe &probe,
                      edStore &request,
                      const char *pStepName,
                      edStore &outReply,
                      std::vector<uint8_t> &storage ) {
        CallResult result;
        probe.Actions.callAction(
            probe.Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                result.bReplied = true;
                if ( reply.Result == edNetActionClient::CR_Success &&
                     reply.pReply != nullptr ) {
                    const uint8_t *pData = reply.pReply->getBuffer();
                    result.Reply.assign(
                        pData, pData + reply.pReply->getWrittenSize() );
                }
            },
            GetTimeMs(), 1500, 7 );
        if ( !probe.pumpUntil( pStepName, [&]() { return result.bReplied; } ) ||
             result.Reply.empty() ) {
            return false;
        }
        storage = result.Reply;
        outReply.bindExternalBuffer( storage.data(),
                                     uint32_t( storage.size() ) );
        return true;
    }

    static int32_t Ask( Probe &probe, const uint32_t targetID ) {
        edStore request;
        request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kFriendsRequest ) );
        request.writeInteger( int32_t( targetID ) );
        edStore reply;
        std::vector<uint8_t> storage;
        if ( !Call( probe, request, "r_request", reply, storage ) ||
             reply.getStreamCRC() !=
                 edNetRPC::MessageID( OpenTDURPC::kFriendsRequestReply ) ) {
            return -1;
        }
        return reply.readByte();
    }

    static int32_t
    Answer( Probe &probe, const uint32_t fromID, const bool bAccept ) {
        edStore request;
        request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kFriendsAnswer ) );
        request.writeInteger( int32_t( fromID ) );
        request.writeByte( bAccept ? 1 : 0 );
        edStore reply;
        std::vector<uint8_t> storage;
        if ( !Call( probe, request, "r_answer", reply, storage ) ||
             reply.getStreamCRC() !=
                 edNetRPC::MessageID( OpenTDURPC::kFriendsAnswerReply ) ) {
            return -1;
        }
        return reply.readByte();
    }

    static bool List( Probe &probe, ListReply &outList ) {
        edStore request;
        request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kFriendsList ) );
        edStore reply;
        std::vector<uint8_t> storage;
        return Call( probe, request, "r_list", reply, storage ) &&
               outList.parse( reply );
    }

    // Counts the queued pushes with that id (and that sender, for e_request)
    static uint32_t CountInbox( Probe &probe,
                                const char *pSignature,
                                const int64_t fromID = -1 ) {
        const uint64_t until = GetTimeMs() + 300ull;
        while ( GetTimeMs() < until ) {
            probe.pumpOnce();
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        uint32_t count = 0u;
        for ( std::vector<uint8_t> &payload : probe.Inbox ) {
            edStore message;
            message.bindExternalBuffer( payload.data(),
                                        uint32_t( payload.size() ) );
            if ( message.getStreamCRC() != edNetRPC::MessageID( pSignature ) ) {
                continue;
            }
            if ( fromID >= 0 && message.readUInteger() != uint32_t( fromID ) ) {
                continue;
            }
            count++;
        }
        return count;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        using FreeRidePair::Check;
        Probe a;
        Probe b;
        Probe c;
        const uint32_t suffix = uint32_t( time( nullptr ) ) % 100000u;
        a.Nick = "FriendA" + std::to_string( suffix );
        b.Nick = "FriendB" + std::to_string( suffix );
        c.Nick = "FriendC" + std::to_string( suffix );
        if ( !FreeRidePair::Login( a, serverAddress ) ||
             !FreeRidePair::Login( b, serverAddress ) ||
             !FreeRidePair::Login( c, serverAddress ) ) {
            return false;
        }

        bool bSuccess = true;
        ListReply list;
        bSuccess &= Check( List( a, list ) && list.Friends.empty(),
                           "new account has no friends" );

        bSuccess &= Check( Ask( a, b.ProfileID ) == RE_Sent, "A asks B" );
        bSuccess &= Check(
            CountInbox( b, OpenTDURPC::kFriendRequestEvent, a.ProfileID ) == 1u,
            "B gets e_request from A" );
        bSuccess &=
            Check( Answer( b, a.ProfileID, false ) == RE_Sent, "B denies A" );
        bSuccess &= Check( Answer( b, a.ProfileID, true ) == RE_UnknownUser,
                           "answering a denied request fails" );

        b.Inbox.clear();
        bSuccess &= Check( Ask( a, b.ProfileID ) == RE_Sent, "A asks B again" );
        bSuccess &= Check( Ask( a, b.ProfileID ) == RE_Sent,
                           "A asks B a third time (still pending)" );
        bSuccess &= Check(
            CountInbox( b, OpenTDURPC::kFriendRequestEvent, a.ProfileID ) == 2u,
            "every ask is pushed again" );
        a.Inbox.clear();
        b.Inbox.clear();
        bSuccess &= Check( Answer( b, a.ProfileID, true ) == RE_Accepted,
                           "B accepts A" );
        bSuccess &=
            Check( CountInbox( a, OpenTDURPC::kFriendsChangedEvent ) == 1u &&
                       CountInbox( b, OpenTDURPC::kFriendsChangedEvent ) == 1u,
                   "both get e_changed" );
        bSuccess &= Check( List( a, list ) && list.Friends.size() == 1u &&
                               list.Friends[0].ProfileID == b.ProfileID &&
                               list.Friends[0].Nick == b.Nick,
                           "A lists B" );
        bSuccess &= Check( List( b, list ) && list.Friends.size() == 1u &&
                               list.Friends[0].ProfileID == a.ProfileID,
                           "B lists A" );

        bSuccess &= Check( Ask( b, a.ProfileID ) == RE_AlreadyFriends,
                           "already friends" );
        bSuccess &= Check( Ask( a, a.ProfileID ) == RE_Self, "self" );
        bSuccess &=
            Check( Ask( a, 0x7ffffff0u ) == RE_UnknownUser, "unknown user" );

        bSuccess &= Check( Ask( c, a.ProfileID ) == RE_Sent, "C asks A" );
        bSuccess &= Check( Ask( a, c.ProfileID ) == RE_Accepted,
                           "A asking C back accepts at once" );
        bSuccess &= Check( List( a, list ) && list.Friends.size() == 2u,
                           "A lists B and C" );
        bSuccess &=
            Check( List( c, list ) && list.Friends.size() == 1u, "C lists A" );

        FriendIDsRequest idsRequest;
        idsRequest.XUIDs = { b.ProfileID, 0x7ffffff0u, c.ProfileID };
        edStore request;
        idsRequest.write( request );
        edStore reply;
        std::vector<uint8_t> storage;
        FriendIDsReply ids;
        const bool bParsed =
            Call( a, request, "r_friends_getids", reply, storage ) &&
            ids.parse( reply );
        bSuccess &= Check( bParsed && ids.Entries.size() == 2u &&
                               ids.Entries[0].UserID == b.ProfileID &&
                               ids.Entries[0].XUID == b.ProfileID &&
                               ids.Entries[1].UserID == c.ProfileID,
                           "a_friends_getids maps B and C, drops the "
                           "non-friend" );

        FriendIDsRequest emptyRequest;
        edStore request2;
        emptyRequest.write( request2 );
        edStore reply2;
        std::vector<uint8_t> storage2;
        FriendIDsReply emptyIDs;
        bSuccess &= Check(
            Call( b, request2, "r_friends_getids (empty)", reply2, storage2 ) &&
                emptyIDs.parse( reply2 ) && emptyIDs.Entries.empty(),
            "empty r_friends_getids" );
        return bSuccess;
    }
} // namespace FriendsProbe

// Database:: eBay (sell, lists, buy, check, cancel, histories, expiry)
namespace EbayProbe {
    using namespace edNetEbay;
    using FreeRidePair::Check;

    // Cars of the retail car table (asset extractor)
    static constexpr uint32_t kCobra427 = 102u;              // AC, class G
    static constexpr uint32_t kCobra289 = 101u;              // AC, class G
    static constexpr uint32_t kDucati999 = 1500u;            // bike, class mA
    static constexpr uint64_t kACBrand = 55338337ull;        // Manufacturer_ID
    static constexpr uint64_t kCobra289Pack2 = 437954035ull; // level 3

    struct Result {
        bool bReplied = false;
        uint32_t BufferID = 0u;
        std::vector<uint8_t> Storage;
        edStore Reply;
    };

    static bool Call( Probe &probe,
                      edStore &request,
                      const uint16_t replyID,
                      Result &outResult ) {
        bool bReplied = false;
        probe.Actions.callAction(
            probe.Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                bReplied = true;
                if ( reply.Result == edNetActionClient::CR_Success &&
                     reply.pReply != nullptr ) {
                    const uint8_t *pData = reply.pReply->getBuffer();
                    outResult.Storage.assign(
                        pData, pData + reply.pReply->getWrittenSize() );
                    outResult.BufferID = reply.BufferID;
                }
            },
            GetTimeMs(), 1500, 7 );
        if ( !probe.pumpUntil( "eBay call", [&]() { return bReplied; } ) ||
             outResult.Storage.empty() ) {
            return false;
        }
        outResult.Reply.bindExternalBuffer(
            outResult.Storage.data(), uint32_t( outResult.Storage.size() ) );
        outResult.bReplied = true;
        return outResult.Reply.getStreamCRC() == replyID;
    }

    static SoldCar MakeCar( const uint32_t configID, const uint64_t pack ) {
        SoldCar car;
        car.ConfigID = configID;
        car.Car.PaintIndex = 2;
        car.Car.RimID = 1;
        car.Car.InteriorID = 0xff;
        car.Car.PackHashcode = pack;
        car.Car.PaintType = 3;
        car.Car.Colors[0][0] = 200;
        car.Car.Colors[3][2] = 17;
        car.Car.Odometer = 1234.5f;
        return car;
    }

    // Returns the listing id (0 = refused)
    static uint32_t Sell( Probe &probe,
                          const uint32_t driverID,
                          const SoldCar &car,
                          const uint32_t price,
                          const uint32_t life,
                          uint32_t *pOutBufferID = nullptr ) {
        edStore request;
        request.updateCRC( edNetRPC::REbaySell() );
        request.writeInteger( int32_t( driverID ) );
        request.writeInteger( int32_t( price ) );
        request.writeInteger( int32_t( life ) );
        request.writeUShort( 3 );
        car.write( request );
        Result result;
        if ( !Call( probe, request, edNetRPC::AEbaySell(), result ) ||
             result.Reply.readByte() != 1 ) {
            return 0u;
        }
        const uint16_t slot = result.Reply.readUShort();
        const uint32_t bidID = result.Reply.readUInteger();
        if ( pOutBufferID != nullptr ) {
            *pOutBufferID = result.BufferID;
        }
        return slot == 3 ? bidID : 0u;
    }

    static int32_t
    Count( Probe &probe, const Query &query, const int32_t historyKind = 0 ) {
        edStore request;
        uint16_t replyID = edNetRPC::AEbayQueryCount();
        if ( historyKind == 0 ) {
            request.updateCRC( edNetRPC::REbayQueryCount2Group() );
        } else {
            const bool bSales = historyKind == 2;
            request.updateCRC( bSales
                                   ? edNetRPC::REbayHistoSellQueryCountGroup()
                                   : edNetRPC::REbayHistoBuyQueryCountGroup() );
            replyID = bSales ? edNetRPC::AEbayHistoSellQueryCount()
                             : edNetRPC::AEbayHistoBuyQueryCount();
            request.writeInteger( int32_t( probe.ProfileID ) );
        }
        query.write( request );
        Result result;
        if ( !Call( probe, request, replyID, result ) ||
             result.Reply.readByte() != 1 ) {
            return -1;
        }
        return result.Reply.readInteger();
    }

    static bool Offers( Probe &probe,
                        const Query &query,
                        const uint32_t start,
                        const uint32_t last,
                        uint32_t &outFirst,
                        std::vector<Offer> &outOffers ) {
        edStore request;
        request.updateCRC( edNetRPC::REbayQuery2Group() );
        query.write( request );
        request.writeInteger( int32_t( start ) );
        request.writeInteger( int32_t( last ) );
        Result result;
        if ( !Call( probe, request, edNetRPC::AEbayQuery(), result ) ||
             !ReadListHeader( result.Reply, outFirst ) ) {
            return false;
        }
        outOffers.clear();
        while ( result.Reply.isWithinBounds() ) {
            Offer offer;
            offer.read( result.Reply );
            outOffers.push_back( offer );
        }
        return result.Reply.getStatus() == 0;
    }

    static bool History( Probe &probe,
                         const bool bSales,
                         const Query &query,
                         std::vector<HistoryEntry> &outEntries ) {
        edStore request;
        request.updateCRC( bSales ? edNetRPC::REbayHistoSellQueryGroup()
                                  : edNetRPC::REbayHistoBuyQueryGroup() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        query.write( request );
        request.writeInteger( 0 );
        request.writeInteger( int32_t( kMaxListEntries - 1u ) );
        Result result;
        uint32_t first = 0u;
        if ( !Call( probe, request,
                    bSales ? edNetRPC::AEbayHistoSellQuery()
                           : edNetRPC::AEbayHistoBuyQuery(),
                    result ) ||
             !ReadListHeader( result.Reply, first ) ) {
            return false;
        }
        outEntries.clear();
        while ( result.Reply.isWithinBounds() ) {
            HistoryEntry entry;
            entry.read( result.Reply, bSales );
            outEntries.push_back( entry );
        }
        return result.Reply.getStatus() == 0;
    }

    // Returns true when bought; outCar / outPrice from the reply
    static bool Buy( Probe &probe,
                     const uint32_t bidID,
                     SoldCar &outCar,
                     uint32_t &outPrice ) {
        edStore request;
        request.updateCRC( edNetRPC::REbayBuy() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( bidID ) );
        request.writeUShort( 7 );
        Result result;
        if ( !Call( probe, request, edNetRPC::AEbayBuy(), result ) ||
             result.Reply.readByte() != 1 ) {
            return false;
        }
        const uint16_t slot = result.Reply.readUShort();
        outPrice = result.Reply.readUInteger();
        outCar.read( result.Reply );
        return slot == 7 && result.Reply.getStatus() == 0;
    }

    static bool Remove( Probe &probe, const uint32_t bidID ) {
        edStore request;
        request.updateCRC( edNetRPC::REbayRemoveSell() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( bidID ) );
        Result result;
        return Call( probe, request, edNetRPC::AEbayRemoveSell(), result ) &&
               result.Reply.readByte() == 1 &&
               result.Reply.readUInteger() == bidID;
    }

    static std::vector<int32_t> CheckIDs( Probe &probe,
                                          const std::vector<uint32_t> &ids ) {
        edStore request;
        request.updateCRC( edNetRPC::REbayCheck() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        for ( const uint32_t id : ids ) {
            request.writeInteger( int32_t( id ) );
        }
        Result result;
        std::vector<int32_t> statuses;
        if ( !Call( probe, request, edNetRPC::AEbayCheck(), result ) ||
             result.Reply.readByte() != 1 ) {
            return statuses;
        }
        for ( const uint32_t id : ids ) {
            if ( result.Reply.readUInteger() != id ) {
                statuses.clear();
                return statuses;
            }
            statuses.push_back( result.Reply.readByte() );
        }
        return statuses;
    }

    static bool SameCar( const SoldCar &a, const SoldCar &b ) {
        return a.ConfigID == b.ConfigID &&
               a.Car.PaintIndex == b.Car.PaintIndex &&
               a.Car.RimID == b.Car.RimID &&
               a.Car.InteriorID == b.Car.InteriorID &&
               a.Car.PackHashcode == b.Car.PackHashcode &&
               a.Car.PaintType == b.Car.PaintType &&
               memcmp( a.Car.Colors, b.Car.Colors, sizeof( a.Car.Colors ) ) ==
                   0 &&
               a.Car.Odometer == b.Car.Odometer;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe seller;
        Probe buyer;
        Probe other;
        const uint32_t suffix = uint32_t( time( nullptr ) ) % 100000u;
        seller.Nick = "EbayS" + std::to_string( suffix );
        buyer.Nick = "EbayB" + std::to_string( suffix );
        other.Nick = "EbayC" + std::to_string( suffix );
        if ( !FreeRidePair::Login( seller, serverAddress ) ||
             !FreeRidePair::Login( buyer, serverAddress ) ||
             !FreeRidePair::Login( other, serverAddress ) ) {
            return false;
        }

        bool bSuccess = true;
        // The server may hold listings from earlier runs: counts are deltas
        Query cars;
        Query bikes;
        bikes.bWantBikes = true;
        const int32_t baseCars = Count( buyer, cars );
        const int32_t baseBikes = Count( buyer, bikes );
        Query acCars;
        acCars.BrandHash = kACBrand;
        const int32_t baseAC = Count( buyer, acCars );
        Query acClassG = acCars;
        acClassG.Group = "G";
        Query acClassA = acCars;
        acClassA.Group = "A";
        const int32_t baseACG = Count( buyer, acClassG );
        const int32_t baseACA = Count( buyer, acClassA );
        bSuccess &= Check( baseCars >= 0 && baseBikes >= 0 && baseAC >= 0 &&
                               baseACG >= 0 && baseACA >= 0,
                           "querycount2 answers" );

        uint32_t bufferID = 0u;
        const SoldCar cobra427 = MakeCar( kCobra427, 0ull );
        const uint32_t bid427 = Sell( seller, seller.ProfileID, cobra427,
                                      50000u, 21600u, &bufferID );
        bSuccess &= Check( bid427 != 0u && bufferID != 0u,
                           "sell a car (listing id + identity net buffer)" );
        const uint32_t bidBike =
            Sell( seller, seller.ProfileID, MakeCar( kDucati999, 0ull ), 20000u,
                  21600u );
        const uint32_t bid289 =
            Sell( seller, seller.ProfileID,
                  MakeCar( kCobra289, kCobra289Pack2 ), 90000u, 21600u );
        bSuccess &= Check( bidBike != 0u && bid289 != 0u && bid289 != bid427 &&
                               bidBike != bid427,
                           "sell a bike and an upgraded car" );
        bSuccess &=
            Check( Sell( buyer, seller.ProfileID, cobra427, 1u, 21600u ) == 0u,
                   "selling for another driver is refused" );

        bSuccess &= Check( Count( buyer, cars ) == baseCars + 2 &&
                               Count( buyer, bikes ) == baseBikes + 1,
                           "counts split cars and bikes" );
        bSuccess &=
            Check( Count( buyer, acCars ) == baseAC + 2, "brand filter" );

        bSuccess &= Check( Count( buyer, acClassG ) == baseACG + 2 &&
                               Count( buyer, acClassA ) == baseACA,
                           "class filter" );
        Query query = acCars;
        query.ModelCarID = int32_t( kCobra289 );
        const int32_t num289 = Count( buyer, query );
        query.MinLevel = 3;
        bSuccess &= Check( num289 >= 1 && Count( buyer, query ) >= 1 &&
                               Count( buyer, query ) <= num289,
                           "model + min level filters" );
        query.ModelCarID = int32_t( kCobra427 );
        bSuccess &=
            Check( Count( buyer, query ) == 0, "a stock car is below level 3" );
        query = acCars;
        query.MaxPrice = 49999;
        const int32_t below = Count( buyer, query );
        query.MaxPrice = 50000;
        bSuccess &=
            Check( Count( buyer, query ) == below + 1, "max price filter" );

        query = acCars;
        query.ModelCarID = int32_t( kCobra427 );
        query.Sort = S_Price;
        query.bReverse = true;
        std::vector<Offer> offers;
        uint32_t first = 0u;
        bSuccess &= Check( Offers( buyer, query, 0, 127, first, offers ) &&
                               !offers.empty() && first == 0u,
                           "query2 answers" );
        bool bSorted = true;
        const Offer *pOwn = nullptr;
        for ( size_t i = 0; i < offers.size(); i++ ) {
            bSorted &= i == 0 || offers[i - 1].Price >= offers[i].Price;
            if ( offers[i].BidID == bid427 ) {
                pOwn = &offers[i];
            }
        }
        bSuccess &= Check( bSorted, "reverse price sort" );
        bSuccess &=
            Check( pOwn != nullptr && pOwn->OwnerID == seller.ProfileID &&
                       pOwn->OwnerName == seller.Nick &&
                       pOwn->CarModel == kCobra427 && pOwn->Price == 50000u &&
                       pOwn->Car.Odometer == cobra427.Car.Odometer &&
                       pOwn->Car.Colors[3][2] == 17,
                   "offer fields (owner, model, price, car)" );
        if ( offers.size() >= 2u ) {
            std::vector<Offer> page;
            bSuccess &= Check( Offers( buyer, query, 1, 1, first, page ) &&
                                   first == 1u && page.size() == 1u &&
                                   page[0].BidID == offers[1].BidID,
                               "paging (start 1, count 1)" );
        }

        SoldCar bought;
        uint32_t paid = 0u;
        bSuccess &= Check( Buy( buyer, bid427, bought, paid ) &&
                               paid == 50000u && SameCar( bought, cobra427 ),
                           "buy: price and car in the reply" );
        bSuccess &= Check( !Buy( other, bid427, bought, paid ),
                           "a second buyer is refused" );
        bSuccess &= Check( !Buy( seller, bidBike, bought, paid ),
                           "buying one's own listing is refused" );
        bSuccess &= Check( Count( buyer, cars ) == baseCars + 1,
                           "a sold car leaves the offers" );

        const std::vector<int32_t> statuses =
            CheckIDs( seller, { bid427, bidBike, bid289, 0x7ffffff0u } );
        bSuccess &=
            Check( statuses.size() == 4u && statuses[0] == CS_Sold &&
                       statuses[1] == CS_Listed && statuses[2] == CS_Listed &&
                       statuses[3] == CS_Cancelled,
                   "r_ebay_check: sold, listed, listed, unknown" );
        bSuccess &=
            Check( !Remove( buyer, bid289 ), "only the seller can cancel" );
        bSuccess &= Check( Remove( seller, bid289 ), "cancel a listing" );
        const std::vector<int32_t> cancelled = CheckIDs( seller, { bid289 } );
        bSuccess &=
            Check( cancelled.size() == 1u && cancelled[0] == CS_Cancelled,
                   "r_ebay_check: cancelled" );
        bSuccess &= Check( !Remove( seller, bid289 ),
                           "a cancelled listing cannot be cancelled again" );

        std::vector<HistoryEntry> history;
        bSuccess &=
            Check( Count( buyer, cars, 1 ) == 1 &&
                       History( buyer, false, cars, history ) &&
                       history.size() == 1u && history[0].ID == bid427 &&
                       history[0].Name == seller.Nick &&
                       history[0].Price == 50000u && history[0].Date != 0u,
                   "purchases history" );
        bSuccess &= Check(
            Count( seller, cars, 2 ) == 1 &&
                History( seller, true, cars, history ) &&
                history.size() == 1u && history[0].ID == bid427 &&
                history[0].OpenBidID == ~0u && history[0].Name == buyer.Nick,
            "sales history: sold car (cancelled one left out)" );
        bSuccess &=
            Check( History( seller, true, bikes, history ) &&
                       history.size() == 1u && history[0].OpenBidID == bidBike,
                   "sales history: bike still for sale" );

        const uint32_t bidShort = Sell( seller, seller.ProfileID,
                                        MakeCar( kCobra427, 0ull ), 1u, 1u );
        std::this_thread::sleep_for( std::chrono::milliseconds( 2100 ) );
        const std::vector<int32_t> expired = CheckIDs( seller, { bidShort } );
        bSuccess &= Check( bidShort != 0u && expired.size() == 1u &&
                               expired[0] == CS_Expired,
                           "a listing expires (life 1 s)" );
        bSuccess &= Check( !Buy( buyer, bidShort, bought, paid ),
                           "an expired listing cannot be bought" );

        edStore driverData;
        driverData.updateCRC( edNetRPC::RDriverData() );
        driverData.writeInteger( int32_t( buyer.ProfileID ) );
        Result result;
        bSuccess &=
            Check( Call( buyer, driverData, edNetRPC::ADriverData(), result ) &&
                       result.Reply.readByte() == 1,
                   "r_driverdata" );

        edStore filter;
        filter.updateCRC( edNetRPC::RCarDealerFilterCars() );
        filter.writeULongLong( 0x1234ull );
        filter.writeInteger( int32_t( kCobra427 ) );
        filter.writeInteger( int32_t( kCobra289 ) );
        Result filterResult;
        bool bEcho = Call( buyer, filter, edNetRPC::ACarDealerFilterCars(),
                           filterResult );
        for ( const uint32_t carID : { kCobra427, kCobra289 } ) {
            bEcho = bEcho && filterResult.Reply.readUInteger() == carID;
            filterResult.Reply.readUInteger();
            filterResult.Reply.readInteger();
        }
        bSuccess &= Check( bEcho && !filterResult.Reply.isWithinBounds(),
                           "r_cardealer_filtercars echoes the stock" );
        edStore dealerBuy;
        dealerBuy.updateCRC( edNetRPC::RCarDealerBuy() );
        dealerBuy.writeInteger( int32_t( kCobra427 ) );
        dealerBuy.writeULongLong( 0x1234ull );
        Result buyResult;
        bSuccess &= Check(
            Call( buyer, dealerBuy, edNetRPC::RCarDealerBuy(), buyResult ),
            "r_cardealer_buy answers" );

        // Later runs start from this run's counts
        Remove( seller, bidBike );
        return bSuccess;
    }

    static bool RunBuyer( const edNetAddress &serverAddress,
                          const uint32_t sellerID ) {
        Probe buyer;
        buyer.Nick = "EbayBuyer";
        if ( !FreeRidePair::Login( buyer, serverAddress ) ) {
            return false;
        }

        const uint64_t deadline = GetTimeMs() + 60000ull;
        while ( GetTimeMs() < deadline ) {
            for ( const bool bBikes : { false, true } ) {
                Query query;
                query.bWantBikes = bBikes;
                std::vector<Offer> offers;
                uint32_t first = 0u;
                if ( !Offers( buyer, query, 0, kMaxListEntries - 1u, first,
                              offers ) ) {
                    continue;
                }
                for ( const Offer &offer : offers ) {
                    if ( offer.OwnerID != sellerID ) {
                        continue;
                    }
                    SoldCar car;
                    uint32_t paid = 0u;
                    const bool bBought = Buy( buyer, offer.BidID, car, paid );
                    OTDU_LOG_ALWAYS( "[ebay buyer] listing %u (car %u) from "
                                     "user %u: %s for %u\n",
                                     offer.BidID, offer.CarModel, sellerID,
                                     bBought ? "bought" : "refused", paid );
                    return bBought;
                }
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1000 ) );
        }
        OTDU_LOG_ALWAYS( "[ebay buyer] no listing from user %u\n", sellerID );
        return false;
    }

    static bool RunSeller( const edNetAddress &serverAddress,
                           const uint32_t carID ) {
        Probe seller;
        seller.Nick = "EbaySeller";
        if ( !FreeRidePair::Login( seller, serverAddress ) ) {
            return false;
        }
        const uint32_t bidID = Sell( seller, seller.ProfileID,
                                     MakeCar( carID, 0ull ), 5000u, 21600u );
        OTDU_LOG_ALWAYS( "[ebay seller] user %u listed car %u: listing %u\n",
                         seller.ProfileID, carID, bidID );
        return bidID != 0u;
    }
} // namespace EbayProbe

namespace LogStatProbe {
    static bool Run( const edNetAddress &serverAddress ) {
        Probe probe;
        probe.Nick = "LogStat" + std::to_string( time( nullptr ) % 100000u );
        if ( !FreeRidePair::Login( probe, serverAddress ) ) {
            return false;
        }

        edStore message;
        message.updateCRC( edNetRPC::RLogStat() );
        message.writeString( probe.Nick.c_str() );
        message.writeString( "TDU" );
        message.writeString( "CARSELECT" );
        message.writeString( "Probe Car" );
        message.writeUShort( 200 );
        message.writeInteger( 1 );
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            message );

        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds( 500 );
        while ( std::chrono::steady_clock::now() < deadline ) {
            probe.pumpOnce();
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        OTDU_LOG_ALWAYS( "r_logstat sent (check the server log)\n" );

        edStore timeRequest;
        timeRequest.updateCRC( edNetRPC::RGetServerTime() );
        bool bReplied = false;
        bool bValid = false;
        probe.Actions.callAction(
            probe.Proxy.getCoreAddress(), timeRequest,
            [&]( const edNetActionClient::Reply &reply ) {
                bReplied = true;
                edStore *pReply = reply.pReply;
                if ( reply.Result != edNetActionClient::CR_Success ||
                     pReply == nullptr ||
                     pReply->getStreamCRC() != edNetRPC::AGetServerTime() ) {
                    return;
                }
                const uint32_t timeSec = pReply->readUInteger();
                for ( int32_t i = 0; i < 4; i++ ) {
                    pReply->readByte();
                }
                pReply->readUInteger();
                for ( int32_t i = 0; i < 4; i++ ) {
                    pReply->readByte();
                }
                const uint32_t timeSecGMT = pReply->readUInteger();
                const uint32_t now = uint32_t( time( nullptr ) );
                bValid = pReply->getStatus() == 0 && timeSecGMT + 5u >= now &&
                         timeSecGMT <= now + 5u;
                OTDU_LOG_ALWAYS( "a_getservertime: timesec %u timesecgmt %u "
                                 "(now %u)\n",
                                 timeSec, timeSecGMT, now );
            },
            GetTimeMs(), 1500, 3 );
        if ( !probe.pumpUntil( "r_getservertime",
                               [&]() { return bReplied; } ) ) {
            return false;
        }
        return bValid;
    }
} // namespace LogStatProbe

namespace UserStatsProbe {
    static void Send( Probe &probe,
                      const uint32_t userID,
                      const uint32_t level,
                      const uint32_t carID,
                      bool &bOutReplied ) {
        uint8_t extraBuffer[0x40];
        edStore extraDatas;
        extraDatas.bindExternalBuffer( extraBuffer, sizeof( extraBuffer ) );
        extraDatas.updateCRC( edNetRPC::UserStatisticsExtraDatasV1() );
        extraDatas.writeInteger( 0x1234 );

        uint8_t statisticsBuffer[0x100];
        edStore statistics;
        statistics.bindExternalBuffer( statisticsBuffer,
                                       sizeof( statisticsBuffer ) );
        statistics.updateCRC( edNetRPC::UserStatisticsV1() );
        statistics.writeInteger( int32_t( userID ) );
        statistics.writeInteger( int32_t( level ) );
        statistics.writeInteger( int32_t( carID ) );
        statistics.writeObject( extraDatas );

        uint8_t requestBuffer[0x200];
        edStore request;
        request.bindExternalBuffer( requestBuffer, sizeof( requestBuffer ) );
        request.updateCRC( edNetRPC::EUserStatisticsUpdateV2() );
        request.writeObject( statistics );
        probe.Actions.callAction(
            probe.Proxy.getCoreAddress(), request,
            [&bOutReplied]( const edNetActionClient::Reply & ) {
                bOutReplied = true;
            },
            GetTimeMs(), 1500, 3 );
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe probe;
        probe.Nick = "UserStats" + std::to_string( time( nullptr ) % 100000u );
        if ( !FreeRidePair::Login( probe, serverAddress ) ) {
            return false;
        }
        const uint32_t userID = uint32_t( probe.ProfileID );
        bool bOwnReplied = false;
        bool bOtherReplied = false;
        Send( probe, userID, 7u, 1234u, bOwnReplied );
        Send( probe, userID + 1000u, 9u, 4321u, bOtherReplied );
        if ( !probe.pumpUntil( "e_user_statistics_update_v2", [&]() {
                 return bOwnReplied && bOtherReplied;
             } ) ) {
            return false;
        }
        OTDU_LOG_ALWAYS( "user_statistics sent for user %u (level 7, car "
                         "1234) and user %u (must be refused): check the "
                         "server user_statistics table\n",
                         userID, userID + 1000u );
        return true;
    }
} // namespace UserStatsProbe

namespace NewsProbe {
    using FreeRidePair::Check;

    static constexpr uint16_t kLanguageEN = 'E' << 8 | 'N';
    static constexpr uint16_t kLanguageFR = 'F' << 8 | 'R';

    struct PollResult {
        bool bReplied = false;
        uint8_t Status = 0xff;
        uint32_t NumNews = 0u;
        bool bHasBuffer = false;
        std::vector<edNetNews::Entry> Entries;
    };

    // Returns the news id (0 on failure)
    static uint32_t Post( Probe &probe,
                          const edNetNews::Entry &entry,
                          const uint32_t targetUser,
                          const uint16_t language ) {
        edStore entryStore;
        entryStore.updateCRC( 0 );
        entry.write( entryStore );

        edStore request;
        request.updateCRC(
            edNetRPC::MessageID( NewsRequests::kDebugPostNews ) );
        request.writeObject( entryStore );
        request.writeInteger( int32_t( targetUser ) );
        request.writeInteger( 0 );
        request.writeUShort( language );

        EbayProbe::Result result;
        if ( !EbayProbe::Call(
                 probe, request,
                 edNetRPC::MessageID( NewsRequests::kDebugPostNewsReply ),
                 result ) ) {
            return 0u;
        }
        return result.Reply.readUInteger();
    }

    static PollResult
    Poll( Probe &probe, const uint32_t lastNewsID, const uint16_t language ) {
        // GSOnline::RefreshNews FUN_00878030
        edStore request;
        request.updateCRC( edNetRPC::RGetLastNewsBuffer() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( 0 );
        request.writeInteger( int32_t( language ) );
        request.writeInteger( 1 );
        request.writeInteger( int32_t( lastNewsID ) );

        PollResult result;
        std::vector<uint8_t> data;
        bool bDone = false;
        probe.Actions.callAction(
            probe.Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                if ( reply.Result != edNetActionClient::CR_Success ||
                     reply.pReply == nullptr ||
                     reply.pReply->getStreamCRC() !=
                         edNetRPC::AGetLastNewsBuffer() ) {
                    bDone = true;
                    return;
                }
                result.bReplied = true;
                result.Status = reply.pReply->readByte();
                reply.pReply->readUInteger();
                result.NumNews = reply.pReply->readUInteger();
                if ( reply.BufferSize == 0u ) {
                    bDone = true;
                    return;
                }

                result.bHasBuffer = true;
                data.resize( reply.BufferSize );
                probe.NetBuffers.getNetBuffer(
                    probe.Proxy.getCoreAddress(), reply.BufferID, data.data(),
                    reply.BufferSize,
                    [&]( const bool bDownloaded ) {
                        if ( bDownloaded ) {
                            edStore buffer;
                            buffer.bindExternalBuffer(
                                data.data(), uint32_t( data.size() ) );
                            edNetNews::ParseBuffer( buffer, result.Entries );
                        }
                        bDone = true;
                    },
                    GetTimeMs() );
            },
            GetTimeMs(), 1000, 4 );
        probe.pumpUntil( "News poll", [&]() { return bDone; } );
        return result;
    }

    static const edNetNews::Entry *Find( const PollResult &result,
                                         const uint32_t newsID ) {
        for ( const edNetNews::Entry &entry : result.Entries ) {
            if ( entry.NewsID == newsID ) {
                return &entry;
            }
        }
        return nullptr;
    }

    struct Notify {
        uint8_t Type = 0xffu;
        std::string Text;
        int32_t Hashcode = 0;
        std::vector<std::pair<std::string, std::string>> SysVars;
    };

    // CP2PGameService::OnIncomingAction (CRC_E_NOTIFYNEWS) reader
    static std::vector<Notify> DrainNotifies( Probe &probe ) {
        std::vector<Notify> notifies;
        for ( std::vector<uint8_t> &data : probe.Inbox ) {
            edStore message;
            message.bindExternalBuffer( data.data(), uint32_t( data.size() ) );
            if ( message.getStreamCRC() != edNetRPC::ENotifyNews() ) {
                continue;
            }
            Notify notify;
            notify.Type = message.readByte();
            char value[edNetNews::kMaxNotifyTextLength + 1] = {};
            if ( notify.Type == edNetNews::NT_Text ) {
                message.readStringNoAlloc( value,
                                           edNetNews::kMaxNotifyTextLength );
                notify.Text = value;
            } else if ( notify.Type == edNetNews::NT_Localized ) {
                notify.Hashcode = message.readInteger();
                const uint8_t numSysVars = message.readByte();
                for ( uint8_t i = 0; i < numSysVars; i++ ) {
                    char name[edNetNews::kMaxNotifyNameLength + 1] = {};
                    memset( value, 0, sizeof( value ) );
                    message.readStringNoAlloc(
                        name, edNetNews::kMaxNotifyNameLength );
                    message.readStringNoAlloc(
                        value, edNetNews::kMaxNotifyTextLength );
                    notify.SysVars.emplace_back( name, value );
                }
            }
            if ( message.getStatus() == 0 ) {
                notifies.push_back( notify );
            }
        }
        probe.Inbox.clear();
        return notifies;
    }

    // Returns the delivered flag (-1 = no answer)
    static int32_t
    NotifyUser( Probe &probe, const uint32_t userID, edStore &notify ) {
        edStore request;
        request.updateCRC( edNetRPC::RNotifyUser() );
        request.writeInteger( int32_t( userID ) );
        request.writeObject( notify );

        EbayProbe::Result result;
        if ( !EbayProbe::Call( probe, request, edNetRPC::RNotifyUser(),
                               result ) ) {
            return -1;
        }
        return int32_t( result.Reply.readByte() );
    }

    static std::vector<Notify> WaitNotifies( Probe &probe ) {
        std::vector<Notify> notifies;
        probe.pumpUntil( "e_notifynews", [&]() {
            std::vector<Notify> drained = DrainNotifies( probe );
            notifies.insert( notifies.end(), drained.begin(), drained.end() );
            return !notifies.empty();
        } );
        return notifies;
    }

    static bool RunPushes( Probe &a, Probe &b ) {
        bool bSuccess = true;
        DrainNotifies( b );

        edStore text;
        edNetNews::WriteNotifyText( text, "Probe push" );
        bSuccess &= Check( NotifyUser( a, b.ProfileID, text ) == 1,
                           "r_notify_user: delivered to B" );
        std::vector<Notify> notifies = WaitNotifies( b );
        bSuccess &= Check( notifies.size() == 1u &&
                               notifies[0].Type == edNetNews::NT_Text &&
                               notifies[0].Text == "Probe push",
                           "B receives the text e_notifynews" );

        edStore localized;
        const std::vector<std::pair<std::string, std::string>> sysVars = {
            {"CAR_NAME", "Cobra"},
            {"NICK",     "NewsA"}
        };
        edNetNews::WriteNotifyLocalized( localized, 0x5eb0a4, sysVars );
        bSuccess &= Check( NotifyUser( a, b.ProfileID, localized ) == 1,
                           "r_notify_user: localized push delivered" );
        notifies = WaitNotifies( b );
        bSuccess &= Check( notifies.size() == 1u &&
                               notifies[0].Type == edNetNews::NT_Localized &&
                               notifies[0].Hashcode == 0x5eb0a4 &&
                               notifies[0].SysVars == sysVars,
                           "B receives the hashcode + sysvars" );

        bSuccess &= Check( NotifyUser( a, 0x7ffffff0u, text ) == 0,
                           "r_notify_user: unknown user not delivered" );
        return bSuccess;
    }

    static bool RunClub( const edNetAddress &serverAddress,
                         const uint32_t targetID ) {
        static constexpr uint32_t kTeamID = 77u;
        static constexpr const char *kClubName = "ProbeClub";
        Probe admin;
        admin.Nick = "NewsClubAdmin";
        if ( !FreeRidePair::Login( admin, serverAddress ) ) {
            return false;
        }

        edNetNews::Entry invite;
        invite.Kind = edNetNews::K_Club;
        invite.SubKind = 6u;
        invite.Title.Text = "Club invite";
        invite.Text.Text = "ProbeClub invites you";
        invite.SenderID = admin.ProfileID;
        invite.SenderName = admin.Nick;
        invite.ClubName = kClubName;
        invite.TeamID = kTeamID;
        invite.TargetID = targetID;

        edNetNews::Entry joined = invite;
        joined.SubKind = edNetNews::kLayoutPlain;
        joined.Title.Text.clear();
        joined.Title.Hashcode = 0x57abc4ull;
        joined.Text.Text = "Joined";

        edNetNews::Entry kicked = invite;
        kicked.SubKind = edNetNews::kLayoutPlain;
        kicked.Title.Text = "Kicked";
        kicked.Text.Text.clear();
        kicked.Text.Hashcode = 0x5a6ae4ull;

        bool bSuccess = true;
        for ( const edNetNews::Entry *pEntry : { &invite, &joined, &kicked } ) {
            const uint32_t newsID = Post( admin, *pEntry, targetID, 0u );
            OTDU_LOG_ALWAYS( "[news club] posted news %u for user %u\n", newsID,
                             targetID );
            bSuccess &= newsID != 0u;
        }
        return bSuccess;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe a;
        Probe b;
        const uint32_t suffix = uint32_t( time( nullptr ) ) % 100000u;
        a.Nick = "NewsA" + std::to_string( suffix );
        b.Nick = "NewsB" + std::to_string( suffix );
        if ( !FreeRidePair::Login( a, serverAddress ) ||
             !FreeRidePair::Login( b, serverAddress ) ) {
            return false;
        }

        bool bSuccess = true;
        if ( !gNewsExpectBroadcast.empty() ) {
            const std::vector<Notify> notifies = WaitNotifies( a );
            bSuccess &= Check( !notifies.empty() &&
                                   notifies[0].Type == edNetNews::NT_Text &&
                                   notifies[0].Text == gNewsExpectBroadcast,
                               "login broadcast received" );
        }

        edNetNews::Entry plain;
        plain.Title.Text = "Probe news";
        plain.Text.Text = "Hello from opentdu_netprobe";
        plain.SenderName = "Probe";
        plain.SpotHashcode = 0x1122334455667788ull;
        plain.ClubName = "Club";
        const uint32_t plainID = Post( a, plain, 0u, 0u );
        bSuccess &= Check( plainID != 0u, "post a news for everyone" );

        PollResult poll = Poll( a, plainID - 1u, kLanguageEN );
        const edNetNews::Entry *pPlain = Find( poll, plainID );
        bSuccess &=
            Check( poll.bReplied && poll.Status == 0u &&
                       poll.NumNews == poll.Entries.size() && pPlain != nullptr,
                   "poll returns it (count = downloaded entries)" );
        bSuccess &= Check(
            pPlain != nullptr && pPlain->Title.Text == plain.Title.Text &&
                pPlain->Text.Text == plain.Text.Text &&
                pPlain->SenderName == plain.SenderName &&
                pPlain->SpotHashcode == plain.SpotHashcode &&
                pPlain->ClubName == plain.ClubName && pPlain->Date != 0u,
            "entry fields round trip (date set by the server)" );

        edNetNews::Entry localized;
        localized.Title.Hashcode = 0x5eb0a4ull;
        localized.Title.Params = {
            { "1", "42" }
        };
        localized.Text.Hashcode = 0x3517e94ull;
        localized.Text.Params = {
            {"CAR_NAME", "Cobra"},
            {"1",        "7"    }
        };
        localized.Kind = edNetNews::K_Personal;
        localized.SubKind = 2u;
        const uint32_t localizedID = Post( a, localized, b.ProfileID, 0u );
        bSuccess &= Check( localizedID > plainID, "post a news for B only" );

        poll = Poll( a, plainID, kLanguageEN );
        bSuccess &=
            Check( poll.bReplied && Find( poll, localizedID ) == nullptr,
                   "A does not get B's news" );
        poll = Poll( b, plainID, kLanguageEN );
        const edNetNews::Entry *pLocalized = Find( poll, localizedID );
        bSuccess &=
            Check( pLocalized != nullptr &&
                       pLocalized->Title.Hashcode == localized.Title.Hashcode &&
                       pLocalized->Title.Params == localized.Title.Params &&
                       pLocalized->Text.Params == localized.Text.Params &&
                       pLocalized->Kind == edNetNews::K_Personal &&
                       pLocalized->SubKind == 2u &&
                       pLocalized->TargetID == b.ProfileID,
                   "B gets it, param lists round trip" );

        edNetNews::Entry french;
        french.Title.Text = "Nouvelle";
        const uint32_t frenchID = Post( a, french, 0u, kLanguageFR );
        bSuccess &= Check( frenchID > localizedID, "post a French news" );
        bSuccess &= Check(
            Find( Poll( a, localizedID, kLanguageEN ), frenchID ) == nullptr,
            "an English client does not get it" );
        bSuccess &= Check(
            Find( Poll( a, localizedID, kLanguageFR ), frenchID ) != nullptr,
            "a French client gets it" );

        poll = Poll( a, frenchID, kLanguageFR );
        bSuccess &= Check( poll.bReplied && poll.Status == 0u &&
                               poll.NumNews == 0u && !poll.bHasBuffer,
                           "nothing new: count 0, no net buffer" );
        bSuccess &= RunPushes( a, b );
        return bSuccess;
    }
} // namespace NewsProbe

namespace ClubsProbe {
    using namespace edNetTeam;
    using FreeRidePair::Check;

    struct TeamReply {
        bool bReplied = false;
        int32_t Result = -1;
        EbayProbe::Result Raw;
    };

    // TEAM service RPCs go to the TEAM endpoint from the discovery
    static TeamReply Call( Probe &probe, edStore &request, const uint16_t id ) {
        TeamReply reply;
        bool bDone = false;
        probe.Actions.callAction(
            probe.TeamAddress, request,
            [&]( const edNetActionClient::Reply &result ) {
                bDone = true;
                if ( result.Result == edNetActionClient::CR_Success &&
                     result.pReply != nullptr ) {
                    const uint8_t *pData = result.pReply->getBuffer();
                    reply.Raw.Storage.assign(
                        pData, pData + result.pReply->getWrittenSize() );
                }
            },
            GetTimeMs(), 1500, 7 );
        if ( !probe.pumpUntil( "TEAM call", [&]() { return bDone; } ) ||
             reply.Raw.Storage.empty() ) {
            return reply;
        }
        reply.Raw.Reply.bindExternalBuffer(
            reply.Raw.Storage.data(), uint32_t( reply.Raw.Storage.size() ) );
        if ( reply.Raw.Reply.getStreamCRC() == id ) {
            reply.bReplied = true;
            reply.Result = reply.Raw.Reply.readInteger();
        }
        return reply;
    }

    static int32_t TeamExist( Probe &probe, const std::string &name ) {
        TeamDetails team;
        team.Name = name;
        edStore request;
        request.updateCRC( edNetRPC::RTeamExist() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        team.write( request );
        return Call( probe, request, edNetRPC::ATeamExist() ).Result;
    }

    static uint32_t TeamAdd( Probe &probe, const std::string &name ) {
        TeamDetails team;
        team.Name = name;
        team.Description = "Probe club";
        team.SpotHashcode = 0x1234ull;
        edStore request;
        request.updateCRC( edNetRPC::RTeamAdd() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        team.write( request );
        TeamReply reply = Call( probe, request, edNetRPC::ATeamAdd() );
        TeamDetails created;
        if ( reply.Result != kResultOK || !created.parse( reply.Raw.Reply ) ) {
            return 0u;
        }
        return created.TeamID;
    }

    static bool
    TeamDetailsOf( Probe &probe, const uint32_t teamID, TeamDetails &outTeam ) {
        edStore request;
        request.updateCRC( edNetRPC::RTeamDetails() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( teamID ) );
        TeamReply reply = Call( probe, request, edNetRPC::ATeamDetails() );
        return reply.Result == kResultOK && outTeam.parse( reply.Raw.Reply );
    }

    static int32_t TeamUpdate( Probe &probe, const TeamDetails &team ) {
        edStore request;
        request.updateCRC( edNetRPC::RTeamUpdate() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        team.write( request );
        return Call( probe, request, edNetRPC::ATeamUpdate() ).Result;
    }

    static int32_t MemberAdd( Probe &probe,
                              const uint32_t authorizerID,
                              const uint32_t userID,
                              const uint32_t teamID ) {
        // GMLiving "answ" accept 0x769f30
        TeamMemberDetails member;
        member.UserID = userID;
        member.TeamID = teamID;
        member.Field30 = 1;
        member.Rights = kRightsPresident; // the server forces member rights
        edStore request;
        request.updateCRC( edNetRPC::RTeamMemberAdd() );
        request.writeInteger( int32_t( authorizerID ) );
        member.write( request );
        return Call( probe, request, edNetRPC::ATeamMemberAdd() ).Result;
    }

    static int32_t
    MemberUpdate( Probe &probe, const uint32_t userID, const uint32_t rights ) {
        TeamMemberDetails member;
        member.UserID = userID;
        member.Rights = rights;
        edStore request;
        request.updateCRC( edNetRPC::RTeamMemberUpdate() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        member.write( request );
        return Call( probe, request, edNetRPC::ATeamMemberUpdate() ).Result;
    }

    static int32_t
    MemberDelete( Probe &probe, const uint32_t teamID, const uint32_t userID ) {
        edStore request;
        request.updateCRC( edNetRPC::RTeamMemberDelete() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( teamID ) );
        request.writeInteger( int32_t( userID ) );
        return Call( probe, request, edNetRPC::ATeamMemberDelete() ).Result;
    }

    static bool MemberDetailsOf( Probe &probe,
                                 const uint32_t userID,
                                 TeamMemberDetails &outMember ) {
        edStore request;
        request.updateCRC( edNetRPC::RTeamMemberDetails() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( userID ) );
        TeamReply reply =
            Call( probe, request, edNetRPC::ATeamMemberDetails() );
        return reply.Result == kResultOK && outMember.parse( reply.Raw.Reply );
    }

    static bool MemberEnum( Probe &probe,
                            const uint32_t teamID,
                            std::vector<TeamMemberDetails> &outMembers ) {
        edStore request;
        request.updateCRC( edNetRPC::RTeamMemberEnum() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( teamID ) );
        TeamReply reply = Call( probe, request, edNetRPC::ATeamMemberEnum() );
        return reply.bReplied &&
               ParseMemberList( reply.Raw.Reply, reply.Result, outMembers );
    }

    static bool FriendsTeams( Probe &probe,
                              const std::vector<uint32_t> &friends,
                              std::vector<FriendTeam> &outTeams ) {
        edStore request;
        request.updateCRC( edNetRPC::RFriendsTeams() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( friends.size() ) );
        for ( const uint32_t id : friends ) {
            request.writeInteger( int32_t( id ) );
        }
        TeamReply reply = Call( probe, request, edNetRPC::AFriendsTeams() );
        if ( reply.Result != kResultOK ) {
            return false;
        }
        const int32_t count = reply.Raw.Reply.readInteger();
        return ParseFriendTeams( reply.Raw.Reply, count, outTeams );
    }

    static uint32_t CreateNews( Probe &probe,
                                const uint32_t targetUser,
                                const uint32_t targetTeam,
                                const uint8_t kind ) {
        // FUN_00877e70
        edNetNews::Entry entry;
        entry.Title.Hashcode = 0x5dc644ull;
        entry.Title.Params = {
            { "CLUB_NAME", "ProbeClub" }
        };
        entry.Text.Text = "Club news from the probe";
        edStore request;
        request.updateCRC( edNetRPC::RCreateNews() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( targetUser ) );
        request.writeInteger( int32_t( targetTeam ) );
        request.writeString( "2006-11-20" );
        entry.Title.write( request, edNetNews::kMaxTitleLength );
        entry.Text.write( request, edNetNews::kMaxTextLength );
        request.writeByte( kind );
        request.writeByte( 1 );
        request.writeString( "" );
        request.writeString( "" );
        request.writeULongLong( 0ull );
        request.writeString( "ProbeClub" );
        request.writeString( probe.Nick.c_str() );
        request.writeInteger( int32_t( targetTeam ) );
        request.writeInteger( int32_t( targetUser ) );
        EbayProbe::Result result;
        if ( !EbayProbe::Call( probe, request, edNetRPC::ACreateNews(),
                               result ) ||
             result.Reply.readByte() != 0u ) {
            return 0u;
        }
        return result.Reply.readUInteger();
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe a;
        Probe b;
        Probe c;
        const uint32_t suffix = uint32_t( time( nullptr ) ) % 100000u;
        a.Nick = "ClubA" + std::to_string( suffix );
        b.Nick = "ClubB" + std::to_string( suffix );
        c.Nick = "ClubC" + std::to_string( suffix );
        if ( !FreeRidePair::Login( a, serverAddress ) ||
             !FreeRidePair::Login( b, serverAddress ) ||
             !FreeRidePair::Login( c, serverAddress ) ) {
            return false;
        }

        bool bSuccess = true;
        const std::string name = "PC" + std::to_string( suffix );
        bSuccess &= Check( TeamExist( a, name ) == kResultOK,
                           "club_r_team_exist: free name" );
        const uint32_t teamID = TeamAdd( a, name );
        bSuccess &= Check( teamID != 0u, "team_r_team_add: created" );
        std::string lower = name;
        for ( char &ch : lower ) {
            ch = char( tolower( uint8_t( ch ) ) );
        }
        bSuccess &= Check( TeamExist( b, lower ) != kResultOK &&
                               TeamAdd( b, lower ) == 0u,
                           "same name (any case) taken and refused" );
        bSuccess &= Check( TeamAdd( a, name + "2" ) == 0u,
                           "a member cannot create a second club" );

        TeamDetails details;
        bSuccess &= Check(
            TeamDetailsOf( b, teamID, details ) && details.Name == name &&
                details.TeamID == teamID && details.SpotHashcode == 0x1234ull,
            "club_r_team_details" );

        bSuccess &= Check( MemberAdd( b, b.ProfileID, b.ProfileID, teamID ) !=
                               kResultOK,
                           "joining without an officer refused" );
        bSuccess &= Check( MemberAdd( b, a.ProfileID, b.ProfileID, teamID ) ==
                               kResultOK,
                           "invite accepted (invitee sends, president "
                           "authorizes)" );
        bSuccess &= Check( MemberAdd( a, a.ProfileID, c.ProfileID, teamID ) ==
                               kResultOK,
                           "president adds a member" );

        std::vector<TeamMemberDetails> members;
        const bool bEnumerated = MemberEnum( c, teamID, members );
        for ( const TeamMemberDetails &entry : members ) {
            OTDU_LOG_ALWAYS( "[clubs] member %u '%s' rights %X team %u\n",
                             entry.UserID, entry.Nickname.c_str(), entry.Rights,
                             entry.TeamID );
        }
        bSuccess &= Check( bEnumerated && members.size() == 3u &&
                               members[0].UserID == a.ProfileID &&
                               members[0].Rights == kRightsPresident &&
                               members[1].Rights == kRightsMember &&
                               members[1].Nickname == b.Nick,
                           "team_r_teammember_enum: 3 members, ranks" );

        TeamDetails update = details;
        update.Description = "Edited";
        update.Name = "Renamed";
        bSuccess &= Check( TeamUpdate( b, update ) != kResultOK,
                           "a member cannot edit the club" );
        bSuccess &=
            Check( TeamUpdate( a, update ) == kResultOK &&
                       TeamDetailsOf( a, teamID, details ) &&
                       details.Description == "Edited" && details.Name == name,
                   "president edits the description (name kept)" );

        bSuccess &= Check(
            MemberUpdate( a, b.ProfileID, kRightsVicePresident ) == kResultOK,
            "president names a vice-president" );
        bSuccess &= Check(
            MemberUpdate( b, c.ProfileID, kRightsVicePresident ) != kResultOK,
            "a vice-president cannot change ranks" );
        bSuccess &=
            Check( MemberUpdate( a, a.ProfileID, kRightsMember ) != kResultOK,
                   "the only president cannot step down" );
        TeamMemberDetails member;
        bSuccess &= Check( MemberDetailsOf( c, b.ProfileID, member ) &&
                               member.Rights == kRightsVicePresident &&
                               member.TeamID == teamID,
                           "team_r_teammember_details" );

        std::vector<FriendTeam> friendTeams;
        bSuccess &= Check(
            FriendsTeams( c, { a.ProfileID, 0x7ffffff0u }, friendTeams ) &&
                friendTeams.size() == 1u &&
                friendTeams[0].Team.TeamID == teamID &&
                friendTeams[0].UserID == a.ProfileID,
            "club_r_friends_teams" );

        bSuccess &= Check( CreateNews( a, 0u, teamID, edNetNews::K_Club ) != 0u,
                           "r_createnews to the own team" );
        bSuccess &=
            Check( CreateNews( a, b.ProfileID, 0u, edNetNews::K_Default ) == 0u,
                   "r_createnews of a non-club kind refused" );

        Probe again;
        again.Nick = a.Nick;
        bSuccess &= Check( FreeRidePair::Login( again, serverAddress ) &&
                               again.IdentityTeamID == teamID,
                           "the login identity record carries the team" );

        bSuccess &= Check( MemberDelete( b, teamID, a.ProfileID ) != kResultOK,
                           "a vice-president cannot exclude the president" );
        bSuccess &= Check( MemberDelete( b, teamID, c.ProfileID ) == kResultOK,
                           "a vice-president excludes a member" );
        bSuccess &=
            Check( MemberDelete( again, teamID, a.ProfileID ) != kResultOK,
                   "the president cannot leave a club with members" );
        bSuccess &= Check( MemberDelete( b, teamID, b.ProfileID ) == kResultOK,
                           "a member leaves" );

        edStore deleteRequest;
        deleteRequest.updateCRC( edNetRPC::RTeamDelete() );
        deleteRequest.writeInteger( int32_t( again.ProfileID ) );
        deleteRequest.writeInteger( int32_t( teamID ) );
        bSuccess &= Check(
            Call( again, deleteRequest, edNetRPC::ATeamDelete() ).Result ==
                    kResultOK &&
                !TeamDetailsOf( again, teamID, details ) &&
                TeamExist( b, name ) == kResultOK,
            "president deletes the club (name free again)" );
        return bSuccess;
    }
} // namespace ClubsProbe

namespace DriveInProbe {
    using namespace edNetCustomChallenge;
    using FreeRidePair::Check;

    static constexpr uint8_t kFacility = 1u;
    static constexpr uint32_t kPutChunkSize = 1000u;

    struct Result {
        bool bReplied = false;
        std::vector<uint8_t> Storage;
        edStore Reply;
    };

    // replyID 0: an event (empty answer)
    static bool Call( Probe &probe,
                      edStore &request,
                      const uint16_t replyID,
                      Result &outResult ) {
        bool bDone = false;
        bool bSuccess = false;
        probe.Actions.callAction(
            probe.Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &reply ) {
                bDone = true;
                bSuccess = reply.Result == edNetActionClient::CR_Success;
                if ( bSuccess && reply.pReply != nullptr ) {
                    const uint8_t *pData = reply.pReply->getBuffer();
                    outResult.Storage.assign(
                        pData, pData + reply.pReply->getWrittenSize() );
                }
            },
            GetTimeMs(), 1500, 7 );
        if ( !probe.pumpUntil( "drive-in call", [&]() { return bDone; } ) ||
             !bSuccess ) {
            return false;
        }
        outResult.bReplied = true;
        if ( replyID == 0u ) {
            return true;
        }
        if ( outResult.Storage.empty() ) {
            return false;
        }
        outResult.Reply.bindExternalBuffer(
            outResult.Storage.data(), uint32_t( outResult.Storage.size() ) );
        return outResult.Reply.getStreamCRC() == replyID;
    }

    static bool IsValid( Probe &probe, ValidReply &outReply ) {
        edStore request;
        request.updateCRC( edNetRPC::RCustomChallengeIsValid() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        Result result;
        return Call( probe, request, edNetRPC::ACustomChallengeIsValid(),
                     result ) &&
               outReply.parse( result.Reply );
    }

    static bool Set( Probe &probe, SetRequest set ) {
        set.UserID = probe.ProfileID;
        edStore request;
        request.updateCRC( edNetRPC::ECustomChallengeSet() );
        set.write( request );
        Result result;
        return Call( probe, request, 0u, result );
    }

    static bool SendUserEvent( Probe &probe,
                               const uint16_t id,
                               const uint32_t value,
                               const bool bWithValue ) {
        edStore request;
        request.updateCRC( id );
        request.writeInteger( int32_t( probe.ProfileID ) );
        if ( bWithValue ) {
            request.writeInteger( int32_t( value ) );
        }
        Result result;
        return Call( probe, request, 0u, result );
    }

    static int32_t Count( Probe &probe ) {
        edStore request;
        request.updateCRC( edNetRPC::RCustomChallengeCount() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        Result result;
        if ( !Call( probe, request, edNetRPC::ACustomChallengeCount(),
                    result ) ) {
            return -1;
        }
        return result.Reply.readInteger();
    }

    static bool GetDriverInfos( Probe &probe,
                                const uint32_t driverID,
                                DriverInfosReply &outReply ) {
        edStore request;
        request.updateCRC( edNetRPC::RGetDriverInfos() );
        request.writeInteger( int32_t( driverID ) );
        Result result;
        return Call( probe, request, edNetRPC::AGetDriverInfos(), result ) &&
               outReply.parse( result.Reply );
    }

    // Walks every page like GMDriveIn (start, 10)
    static bool FindListed( Probe &probe,
                            const uint32_t creatorID,
                            ListRecord &outRecord,
                            uint32_t &outTotal ) {
        bool bFound = false;
        for ( uint32_t startAt = 0u;; startAt += kListPageSize ) {
            edStore request;
            request.updateCRC( edNetRPC::RCustomChallengeList() );
            request.writeInteger( int32_t( probe.ProfileID ) );
            request.writeInteger( int32_t( startAt ) );
            request.writeInteger( int32_t( kListPageSize ) );
            Result result;
            ListReply reply;
            if ( !Call( probe, request, edNetRPC::ACustomChallengeList(),
                        result ) ||
                 !reply.parse( result.Reply ) ) {
                return false;
            }
            outTotal = reply.Total;
            for ( const ListRecord &record : reply.Records ) {
                if ( record.CreatorID == creatorID ) {
                    outRecord = record;
                    bFound = true;
                }
            }
            if ( reply.Records.size() < kListPageSize ||
                 startAt + kListPageSize >= reply.Total ) {
                break;
            }
        }
        return bFound;
    }

    static bool SetTime( Probe &probe,
                         const uint32_t challengeID,
                         const uint32_t score,
                         TimeReply &outReply ) {
        TimeRequest time;
        time.UserID = probe.ProfileID;
        time.ChallengeID = challengeID;
        time.Score = score;
        time.CarID = 102u;
        edStore request;
        request.updateCRC( edNetRPC::RCustomChallengeSetTime() );
        time.write( request );
        Result result;
        return Call( probe, request, edNetRPC::ACustomChallengeSetTime(),
                     result ) &&
               outReply.parse( result.Reply );
    }

    static bool RequestCheckpoints( Probe &probe,
                                    const uint32_t challengeID,
                                    std::vector<uint32_t> &outTimes ) {
        edStore request;
        request.updateCRC( edNetRPC::RCustomChallengeRequestCP() );
        request.writeInteger( int32_t( probe.ProfileID ) );
        request.writeInteger( int32_t( challengeID ) );
        Result result;
        if ( !Call( probe, request, edNetRPC::ACustomChallengeRequestCP(),
                    result ) ) {
            return false;
        }
        outTimes.clear();
        while ( result.Reply.isWithinBounds() ) {
            outTimes.push_back( result.Reply.readUInteger() );
        }
        return true;
    }

    // r_open_file (upload) + r_putfile chunks; true once the last chunk is
    // acknowledged
    static bool Upload( Probe &probe,
                        const char *pFileName,
                        const std::vector<uint8_t> &data ) {
        edStore open;
        open.updateCRC( edNetRPC::ROpenFile() );
        open.writeByte( kFacility );
        open.writeInteger( int32_t( probe.ProfileID ) );
        open.writeString( pFileName );
        open.writeByte( 1u );
        open.writeInteger( int32_t( data.size() ) );
        Result opened;
        if ( !Call( probe, open, edNetRPC::AOpenFile(), opened ) ||
             opened.Reply.readByte() != 0u ) {
            return false;
        }
        const uint32_t fileID = opened.Reply.readUInteger();
        for ( uint32_t offset = 0u; offset < data.size();
              offset += kPutChunkSize ) {
            const uint32_t size =
                Min( kPutChunkSize, uint32_t( data.size() ) - offset );
            edStore put;
            put.updateCRC( edNetRPC::RPutFile() );
            put.writeInteger( int32_t( fileID ) );
            put.writeInteger( int32_t( offset ) );
            put.writeBuffer( data.data() + offset, size );
            Result answer;
            if ( !Call( probe, put, edNetRPC::APutFile(), answer ) ||
                 answer.Reply.readByte() != 0u ||
                 answer.Reply.readUInteger() != fileID ||
                 answer.Reply.readUInteger() != offset ) {
                return false;
            }
        }
        return true;
    }

    static bool
    FileExists( Probe &probe, const uint32_t userID, const char *pFileName ) {
        edStore request;
        request.updateCRC( edNetRPC::RFileExists() );
        request.writeByte( kFacility );
        request.writeInteger( int32_t( userID ) );
        request.writeString( pFileName );
        Result result;
        return Call( probe, request, edNetRPC::AFileExists(), result ) &&
               result.Reply.readByte() == 0u;
    }

    static bool Download( Probe &probe,
                          const uint32_t ownerID,
                          std::vector<uint8_t> &outData ) {
        outData.assign( kMaxFileSize, 0u );
        bool bDone = false;
        bool bOk = false;
        probe.ResourceORB.setFacility( kFacility );
        probe.ResourceORB.setUserID( ownerID );
        probe.ResourceORB.setFileName( kFileName );
        probe.ResourceORB.setPeer( probe.Proxy.getCoreAddress() );
        probe.ResourceORB.setDestination( outData.data(),
                                          uint32_t( outData.size() ) );
        probe.ResourceORB.startDownload(
            [&]( const bool bSuccess ) {
                bOk = bSuccess;
                bDone = true;
            },
            GetTimeMs() );
        if ( !probe.pumpUntil( "CUSTCHA download", [&]() { return bDone; } ) ||
             !bOk ) {
            return false;
        }
        outData.resize( probe.ResourceORB.getReceivedSize() );
        return true;
    }

    // The client edNetResourceORB upload (MngNetResource path)
    static bool ClientUpload( Probe &probe, const std::vector<uint8_t> &data ) {
        bool bDone = false;
        bool bOk = false;
        probe.ResourceORB.setFacility( kFacility );
        probe.ResourceORB.setUserID( probe.ProfileID );
        probe.ResourceORB.setFileName( kFileName );
        probe.ResourceORB.setPeer( probe.Proxy.getCoreAddress() );
        probe.ResourceORB.setSource( data.data(), uint32_t( data.size() ) );
        probe.ResourceORB.startUpload(
            [&]( const bool bSuccess ) {
                bOk = bSuccess;
                bDone = true;
            },
            GetTimeMs() );
        return probe.pumpUntil( "CUSTCHA client upload", [&]() {
            return bDone;
        } ) && bOk;
    }

    static std::vector<uint8_t> MakeIGE( const uint32_t size ) {
        std::vector<uint8_t> data( size );
        for ( uint32_t i = 0; i < size; i++ ) {
            data[i] = uint8_t( i * 7u + 3u );
        }
        static constexpr uint8_t kHeader[] = { 'M', 'D', 'W', 'V' };
        memcpy( data.data(), kHeader, sizeof( kHeader ) );
        return data;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe creator;
        Probe racer;
        const uint32_t suffix = uint32_t( time( nullptr ) ) % 100000u;
        creator.Nick = "DriveC" + std::to_string( suffix );
        racer.Nick = "DriveR" + std::to_string( suffix );
        if ( !FreeRidePair::Login( creator, serverAddress ) ||
             !FreeRidePair::Login( racer, serverAddress ) ) {
            return false;
        }

        bool bSuccess = true;
        ValidReply valid;
        bSuccess &= Check( IsValid( creator, valid ) && !valid.bValid,
                           "new user: no own challenge" );
        const int32_t baseCount = Count( racer );
        bSuccess &= Check( baseCount >= 0, "count answers" );

        SetRequest set;
        set.Duration = kSecondsPerDay;
        set.Fee = 500u;
        set.Reward = 10000u;
        set.Name = "PROBE CC " + std::to_string( suffix );
        set.GameType = GT_TimeAttack;
        bSuccess &= Check( Set( creator, set ), "e_custom_challenge_set" );
        const std::vector<uint8_t> ige = MakeIGE( 2500u );
        bSuccess &= Check( Upload( creator, kFileName, ige ),
                           "CUSTCHA upload (r_open_file + 3 r_putfile)" );
        bSuccess &= Check( FileExists( racer, creator.ProfileID, kFileName ),
                           "r_fileexists sees the upload" );

        bSuccess &= Check( IsValid( creator, valid ) && valid.bValid &&
                               valid.Name == set.Name && valid.Fee == 500u &&
                               valid.Reward == 10000u &&
                               valid.GameType == GT_TimeAttack &&
                               valid.TimeLeft > kSecondsPerDay - 60u &&
                               valid.TimeLeft <= kSecondsPerDay,
                           "is_valid returns the own challenge" );

        SetRequest tooExpensive = set;
        tooExpensive.Fee = 5000u;
        tooExpensive.Name = "TOO EXPENSIVE";
        Set( creator, tooExpensive );
        SetRequest tooLong = set;
        tooLong.Duration = 10u * kSecondsPerDay;
        tooLong.Name = "TOO LONG";
        Set( creator, tooLong );
        bSuccess &= Check( IsValid( creator, valid ) && valid.Name == set.Name,
                           "fee / duration over DRIVEIN_MAX_* refused" );

        std::vector<uint8_t> badIGE = ige;
        badIGE[0] = 'X';
        bSuccess &= Check( !Upload( creator, kFileName, badIGE ),
                           "CUSTCHA without an IGE header refused" );
        bSuccess &=
            Check( !Upload( creator, kFileName, MakeIGE( kMaxFileSize + 1u ) ),
                   "CUSTCHA over 0x1fa0 bytes refused" );
        std::vector<uint8_t> downloaded;
        bSuccess &= Check( Download( racer, creator.ProfileID, downloaded ) &&
                               downloaded == ige,
                           "racer downloads the creator's CUSTCHA" );

        const std::vector<uint8_t> clientIGE = MakeIGE( 4000u );
        bSuccess &=
            Check( ClientUpload( creator, clientIGE ) &&
                       Download( racer, creator.ProfileID, downloaded ) &&
                       downloaded == clientIGE,
                   "client edNetResourceORB upload (4 x 1200 B "
                   "chunks) round trip" );
        std::vector<uint8_t> badClientIGE = clientIGE;
        badClientIGE[1] = 'X';
        bSuccess &= Check( !ClientUpload( creator, badClientIGE ),
                           "client upload of a bad IGE fails" );

        bSuccess &= Check( Count( racer ) == baseCount + 1, "count + 1" );
        ListRecord record;
        uint32_t total = 0u;
        bSuccess &= Check(
            FindListed( racer, creator.ProfileID, record, total ) &&
                total == uint32_t( baseCount + 1 ) && record.Name == set.Name &&
                record.Fee == 500u && record.Reward == 10000u &&
                record.ChallengeID != 0u && record.Popularity == 0u &&
                record.CreatorXUID == creator.ProfileID &&
                record.BestScore == 0u,
            "list (paged) shows the challenge" );
        const uint32_t challengeID = record.ChallengeID;

        DriverInfosReply infos;
        bSuccess &= Check( GetDriverInfos( racer, record.CreatorID, infos ) &&
                               infos.Status == 1u &&
                               infos.Infos.DriverID == creator.ProfileID &&
                               creator.Nick == infos.Infos.pName,
                           "r_getdriverinfos names the creator" );

        bSuccess &= Check(
            SendUserEvent( racer, edNetRPC::ECustomChallengeParticipate(),
                           challengeID, true ) &&
                FindListed( racer, creator.ProfileID, record, total ) &&
                record.Popularity == 1u,
            "participate -> popularity 1" );

        TimeReply time;
        bSuccess &= Check( SetTime( racer, challengeID, 60000u, time ) &&
                               time.Status == 1u && time.BestScore == 60000u &&
                               time.BestDriverID == racer.ProfileID,
                           "settime 60.000 s -> best" );
        bSuccess &= Check( SetTime( creator, challengeID, 70000u, time ) &&
                               time.Status == 0u && time.BestScore == 60000u &&
                               time.BestDriverID == racer.ProfileID,
                           "slower time keeps the best" );
        bSuccess &= Check( SetTime( creator, challengeID, 55000u, time ) &&
                               time.Status == 1u && time.BestScore == 55000u &&
                               time.BestDriverID == creator.ProfileID,
                           "faster time takes the best" );

        auto sendCheckpoints = [&]( const uint32_t score,
                                    TimeReply &outReply ) {
            CheckpointsRequest checkpoints;
            checkpoints.UserID = creator.ProfileID;
            checkpoints.ChallengeID = challengeID;
            checkpoints.Score = score;
            checkpoints.CarID = 102u;
            for ( uint32_t i = 0; i < kMaxCheckpoints; i++ ) {
                checkpoints.Checkpoints[i] =
                    ( i < 5u ) ? ( i + 1u ) * ( score / 5u ) : 0u;
            }
            edStore setcp;
            setcp.updateCRC( edNetRPC::RCustomChallengeSetCP() );
            checkpoints.write( setcp );
            Result setcpResult;
            return Call( creator, setcp, edNetRPC::ACustomChallengeSetCP(),
                         setcpResult ) &&
                   outReply.parse( setcpResult.Reply );
        };
        TimeReply setcpReply;
        std::vector<uint32_t> times;
        bSuccess &= Check(
            sendCheckpoints( 50000u, setcpReply ) && setcpReply.Status == 1u &&
                setcpReply.BestScore == 50000u &&
                setcpReply.BestDriverID == creator.ProfileID &&
                RequestCheckpoints( racer, challengeID, times ) &&
                times.size() == kMaxCheckpoints && times[0] == 10000u &&
                times[4] == 50000u && times[5] == 0u,
            "setcp scores the run, requestcp returns the best driver's "
            "splits" );
        bSuccess &= Check(
            sendCheckpoints( 52000u, setcpReply ) && setcpReply.Status == 0u &&
                setcpReply.BestScore == 50000u &&
                RequestCheckpoints( racer, challengeID, times ) &&
                times.size() == kMaxCheckpoints && times[4] == 50000u,
            "slower setcp keeps the best splits" );

        edStore check;
        check.updateCRC( edNetRPC::RCustomChallengeCheck() );
        check.writeInteger( int32_t( creator.ProfileID ) );
        Result checkResult;
        bSuccess &=
            Check( Call( creator, check, edNetRPC::ACustomChallengeCheck(),
                         checkResult ) &&
                       !checkResult.Reply.isWithinBounds(),
                   "check answers (no creator results yet)" );

        bSuccess &=
            Check( SendUserEvent( racer, edNetRPC::ECustomChallengeClear(), 0u,
                                  false ) &&
                       IsValid( creator, valid ) && valid.bValid,
                   "clear from another user leaves it alone" );
        bSuccess &=
            Check( SendUserEvent( creator, edNetRPC::ECustomChallengeClear(),
                                  0u, false ) &&
                       IsValid( creator, valid ) && !valid.bValid &&
                       !FileExists( racer, creator.ProfileID, kFileName ) &&
                       Count( racer ) == baseCount,
                   "creator clears: challenge + CUSTCHA gone" );

        auto takeChecks = [&]( Probe &probe,
                               std::vector<CheckRecord> &outRecords ) {
            outRecords.clear();
            edStore request;
            request.updateCRC( edNetRPC::RCustomChallengeCheck() );
            request.writeInteger( int32_t( probe.ProfileID ) );
            Result result;
            if ( !Call( probe, request, edNetRPC::ACustomChallengeCheck(),
                        result ) ) {
                return false;
            }
            while ( result.Reply.isWithinBounds() ) {
                CheckRecord record;
                if ( !record.parse( result.Reply ) ) {
                    return false;
                }
                outRecords.push_back( record );
            }
            return true;
        };
        edStore checkString;
        checkString.updateCRC( edNetRPC::CheckRCheckString() );
        checkString.writeInteger( int32_t( creator.ProfileID ) );
        checkString.writeString( "PROBE CC.briefing" );
        Result checkStringResult;
        bSuccess &=
            Check( Call( creator, checkString, edNetRPC::CheckACheckString(),
                         checkStringResult ) &&
                       checkStringResult.Reply.readByte() == 0u,
                   "r_check_string accepts the upload text" );

        SetRequest shortSet = set;
        shortSet.Duration = 1u;
        shortSet.Name = "PROBE CC SHORT " + std::to_string( suffix );
        ListRecord shortRecord;
        bSuccess &= Check(
            Set( creator, shortSet ) &&
                FindListed( racer, creator.ProfileID, shortRecord, total ),
            "1 s challenge posted" );
        const uint32_t shortID = shortRecord.ChallengeID;
        bSuccess &= Check(
            SendUserEvent( racer, edNetRPC::ECustomChallengeParticipate(),
                           shortID, true ) &&
                SetTime( racer, shortID, 40000u, time ) &&
                time.BestDriverID == racer.ProfileID,
            "racer plays the 1 s challenge" );
        std::this_thread::sleep_for( std::chrono::milliseconds( 2100 ) );

        std::vector<CheckRecord> records;
        bSuccess &= Check(
            takeChecks( creator, records ) && records.size() == 1u &&
                records[0].Kind == 1u && records[0].Field1 == shortID &&
                records[0].Field2 == 40000u &&
                records[0].Field4 == shortSet.Fee && records[0].Field5 == 2u &&
                records[0].Text == shortSet.Name,
            "expired: creator record = fees x plays" );
        bSuccess &= Check( takeChecks( racer, records ) &&
                               records.size() == 1u && records[0].Kind == 2u &&
                               records[0].Field4 == shortSet.Reward,
                           "expired: winner record = reward" );
        bSuccess &= Check( takeChecks( creator, records ) && records.empty() &&
                               takeChecks( racer, records ) && records.empty(),
                           "payout records are delivered once" );
        SendUserEvent( creator, edNetRPC::ECustomChallengeClear(), 0u, false );
        return bSuccess;
    }
} // namespace DriveInProbe

namespace ClubGameProbe {
    // P2PPlayer::F_Lobby / F_Master (p2p_game_service.h)
    static constexpr uint8_t kP2PFlagLobby = 1u << 1;
    static constexpr uint8_t kP2PFlagMaster = 1u << 3;
    using namespace edNetSessionMaster;

    static constexpr uint64_t kHoldMs = 600000ull;
    static constexpr uint64_t kUpdateMs = 5000ull;

    // CP2PGameService::onP2PLogin FUN_00859d30, host side
    static bool OnLobbyHostRequest( P2PBots::Bot &host,
                                    edNetActionClient::Request &request,
                                    const float timeS ) {
        if ( request.Message.getStreamCRC() == edNetRPC::EInterClubInfo() ) {
            // GMLobby::onGameModeAction FUN_007606b0 (host side)
            edStore &info = request.Message;
            const uint32_t playerID = info.readUInteger();
            const uint32_t teamID = info.readUInteger();
            char clubName[17] = {};
            info.readStringNoAlloc( clubName, 16 );
            OTDU_LOG_ALWAYS( "%s: e_inter_club_info from player %u, club %u "
                             "('%s') -> accepted\n",
                             host.Client.Nick.c_str(), playerID, teamID,
                             clubName );
            request.Reply.updateCRC( edNetRPC::RInterClubInfo() );
            request.Reply.writeByte( 1 );
            request.Reply.writeInteger( int32_t( host.Client.ProfileID ) );
            for ( int32_t i = 1; i < 4; i++ ) {
                request.Reply.writeInteger( 0 );
            }
            return true;
        }
        if ( request.Message.getStreamCRC() != edNetRPC::RP2PLogin() ) {
            return P2PBots::OnRequest( host, request );
        }
        edStore &message = request.Message;
        uint8_t sessionBuffer[0x80];
        edStore sessionStore;
        sessionStore.bindExternalBuffer( sessionBuffer,
                                         sizeof( sessionBuffer ) );
        edNetSessionClientDesc client;
        if ( !message.popObjectNoAlloc( sessionStore ) ||
             !client.parse( sessionStore ) ) {
            return true;
        }
        const uint32_t gameID = message.readUInteger();
        message.readUInteger();
        uint8_t joinerDescBuffer[0x400];
        edStore joinerDesc;
        joinerDesc.bindExternalBuffer( joinerDescBuffer,
                                       sizeof( joinerDescBuffer ) );
        message.popObjectNoAlloc( joinerDesc );
        request.Reply.updateCRC( edNetRPC::AP2PLogin() );
        if ( gameID != host.GameID ) {
            request.Reply.writeInteger( -1 );
            return true;
        }

        int32_t index = 1;
        for ( const P2PBots::Peer &peer : host.Peers ) {
            if ( peer.Address == request.Sender ) {
                index = peer.Index;
                break;
            }
            index = std::max( index, peer.Index + 1 );
        }
        P2PBots::AddPeer( host, index, request.Sender, client.Nickname );
        // A real host re-serializes the player with its slot (FUN_00857960):
        // the login desc still carries the joiner's pre-login slot byte
        static constexpr uint32_t kDescSlotOffset = 2u;
        if ( joinerDesc.getWrittenSize() > kDescSlotOffset ) {
            joinerDescBuffer[kDescSlotOffset] = uint8_t( index );
        }
        for ( P2PBots::Peer &peer : host.Peers ) {
            if ( peer.Index == index ) {
                peer.Desc.assign( joinerDescBuffer,
                                  joinerDescBuffer +
                                      joinerDesc.getWrittenSize() );
            }
        }
        request.Reply.writeInteger( index );

        uint8_t infosBuffer[0x1000];
        edStore infos;
        infos.bindExternalBuffer( infosBuffer, sizeof( infosBuffer ) );
        infos.updateCRC( edNetRPC::CurrentSessionInfos() );
        infos.writeInteger( index );
        infos.writeByte( 1 );
        infos.writeInteger( int32_t( GetTimeMs() ) );
        infos.writeByte( 0 );
        uint8_t descBuffer[0x400];
        edStore desc;
        desc.bindExternalBuffer( descBuffer, sizeof( descBuffer ) );
        P2PBots::WritePlayerDesc( host, desc, timeS );
        infos.writeObject( desc );
        // CP2PGameService::buildSessionInfos: the other active players, then
        // sendIncomingPlayer (FUN_008583f0) to them
        for ( P2PBots::Peer &peer : host.Peers ) {
            if ( peer.Index == index || peer.Desc.empty() ) {
                continue;
            }
            edStore peerDesc;
            peerDesc.bindExternalBuffer( peer.Desc.data(),
                                         uint32_t( peer.Desc.size() ) );
            peerDesc.setWrittenSize( uint32_t( peer.Desc.size() ) );
            infos.writeByte( uint8_t( peer.Index ) );
            infos.writeObject( peerDesc );

            uint8_t incomingBuffer[0x600];
            edStore incoming;
            incoming.bindExternalBuffer( incomingBuffer,
                                         sizeof( incomingBuffer ) );
            incoming.updateCRC( edNetRPC::EIncomingPlayer() );
            incoming.writeInteger( int32_t( host.GameID ) );
            incoming.writeInteger( index );
            edStore joiner;
            joiner.bindExternalBuffer( joinerDescBuffer,
                                       sizeof( joinerDescBuffer ) );
            joiner.setWrittenSize( joinerDesc.getWrittenSize() );
            incoming.writeObject( joiner );
            host.Client.Actions.callAction(
                peer.Address, incoming,
                []( const edNetActionClient::Reply & ) {}, GetTimeMs() );
        }
        request.BufferID = host.Client.Bank.addBuffer(
            infosBuffer, infos.getWrittenSize(), 30000, GetTimeMs() );
        request.BufferSize = infos.getWrittenSize();
        OTDU_LOG_ALWAYS( "%s: P2P login of '%s' from %s accepted as slot %d\n",
                         host.Client.Nick.c_str(), client.Nickname,
                         request.Sender.toString().c_str(), index );
        return true;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        P2PBots::Bot hostBot;
        Probe &host = hostBot.Client;
        if ( host.Nick.empty() ) {
            host.Nick = gbClubGameInter   ? "InterClubHost"
                        : gbClubLobbyHost ? "ClubLobbyHost"
                                          : "ClubGameHost";
        }
        if ( !FreeRidePair::Login( host, serverAddress ) ) {
            return false;
        }
        if ( gbClubGameInter ) {
            gClubGameTeam = host.IdentityTeamID;
            if ( gClubGameTeam == 0u ) {
                gClubGameTeam = ClubsProbe::TeamAdd( host, "PROBE CLUB" );
                if ( gClubGameTeam == 0u ) {
                    OTDU_LOG_ALWAYS( "[FAIL] could not create PROBE CLUB\n" );
                    return false;
                }
                OTDU_LOG_ALWAYS( "%s created club %u\n", host.Nick.c_str(),
                                 gClubGameTeam );
            }
        }
        edNetTeam::TeamDetails team;
        if ( !ClubsProbe::TeamDetailsOf( host, gClubGameTeam, team ) ) {
            OTDU_LOG_ALWAYS( "[FAIL] team %u details\n", gClubGameTeam );
            return false;
        }

        std::vector<edNetTeam::TeamMemberDetails> members;
        if ( !ClubsProbe::MemberEnum( host, gClubGameTeam, members ) ) {
            OTDU_LOG_ALWAYS( "[FAIL] team %u member enum\n", gClubGameTeam );
            return false;
        }
        uint32_t presidentID = 0u;
        bool bMember = false;
        for ( const edNetTeam::TeamMemberDetails &member : members ) {
            bMember |= member.UserID == host.ProfileID;
            if ( member.Rights == edNetTeam::kRightsPresident ) {
                presidentID = member.UserID;
            }
        }
        if ( !bMember && !gbClubGameInter ) {
            const int32_t result = ClubsProbe::MemberAdd(
                host, presidentID, host.ProfileID, gClubGameTeam );
            if ( result != edNetTeam::kResultOK ) {
                OTDU_LOG_ALWAYS( "[FAIL] %s could not join club %u (result "
                                 "%d; already in another club?)\n",
                                 host.Nick.c_str(), gClubGameTeam, result );
                return false;
            }
            OTDU_LOG_ALWAYS( "%s joined club %u (authorized by president "
                             "%u)\n",
                             host.Nick.c_str(), gClubGameTeam, presidentID );
        }

        const uint32_t gameID = 0x2000000u | ( host.ProfileID & 0xffffffu );
        ChallengeProbe::Inbound inbound;
        edNetSessionTDU session =
            ChallengeProbe::MakeSession( host, gameID, false );
        session.RaceMode = gbClubGameInter ? edNetSessionTDU::RM_InterClub
                                           : edNetSessionTDU::RM_IntraClub;
        session.ClubID = gClubGameTeam;
        memcpy( &session.SpotHashcode, gClubGameSpot,
                sizeof( session.SpotHashcode ) );
        session.bRanked = false;
        session.Collisions = gClubGameCollisions;
        session.TypeMax = 0x7fffffff;
        session.CategoryMax = 0x7fffffff;
        session.BrandMax = ~0ull;
        session.ModelMax = 0x7fffffff;
        session.LevelMax = 0x7fffffff;
        // Retail refuses single-player inter-club games (GSOnline +0xaec0 is
        // never set): the inter host brings a second member (r_JoinFree)
        const bool bWithMate = gbClubGameInter && gbClubLobbyHost;
        const uint8_t numAdvertisedPlayers = bWithMate ? 2u : 1u;
        uint64_t lastSendMs = 0ull;
        while ( !inbound.bHasCreate ) {
            host.pumpOnce();
            ChallengeProbe::Drain( host, inbound );
            if ( GetTimeMs() > lastSendMs + 300ull ) {
                lastSendMs = GetTimeMs();
                CreateRequest request;
                request.Session = session;
                edStore message;
                request.write( message );
                ChallengeProbe::Send( host, message );
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        OTDU_LOG_ALWAYS( "%s: %s-club game %u for club %u ('%s') on spot "
                         "%016llx (result %u, 1 = OK), holding %llu s\n",
                         host.Nick.c_str(), gbClubGameInter ? "inter" : "intra",
                         gameID, gClubGameTeam, team.Name.c_str(),
                         (unsigned long long)session.SpotHashcode,
                         inbound.Create.ErrorCode, kHoldMs / 1000ull );
        Probe mate;
        if ( bWithMate ) {
            mate.Nick = "InterClubMate";
            if ( !FreeRidePair::Login( mate, serverAddress ) ) {
                return false;
            }
            ChallengeProbe::Inbound mateInbound;
            uint64_t lastJoinMs = 0ull;
            while ( !mateInbound.bHasJoin ) {
                mate.pumpOnce();
                host.pumpOnce();
                host.Inbox.clear();
                ChallengeProbe::Drain( mate, mateInbound );
                if ( GetTimeMs() > lastJoinMs + 300ull ) {
                    lastJoinMs = GetTimeMs();
                    JoinFreeRequest request;
                    strncpy( request.Client.Nickname, mate.Nick.c_str(),
                             edNetSessionClientDesc::kNicknameLength );
                    request.Session.GameID = gameID;
                    edStore message;
                    request.write( message );
                    ChallengeProbe::Send( mate, message );
                }
                std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
            }
            OTDU_LOG_ALWAYS( "%s joined game %u on the server (result %u)\n",
                             mate.Nick.c_str(), gameID,
                             mateInbound.Join.ErrorCode );
        }

        const uint64_t start = GetTimeMs();
        if ( gbClubLobbyHost ) {
            hostBot.GameID = gameID;
            hostBot.LocalIndex = 0;
            hostBot.State = P2PBots::S_Playing;
            hostBot.StateFlags = kP2PFlagMaster | kP2PFlagLobby;
            hostBot.CarID = gBotsCarID;
            hostBot.Host = host.Proxy.getPublicAddress();
            host.Proxy.setRelayMode( edNetProxy::eRelayMode( gBotsRelayMode ) );
            P2PBots::Bot *pHost = &hostBot;
            host.Actions.setRequestHandler(
                [pHost, start]( edNetActionClient::Request &request ) {
                    return OnLobbyHostRequest( *pHost, request,
                                               float( GetTimeMs() - start ) *
                                                   0.001f );
                } );
        }
        uint64_t lastUpdateMs = start;
        while ( GetTimeMs() < start + kHoldMs ) {
            if ( bWithMate ) {
                mate.pumpOnce();
                mate.Inbox.clear();
            }
            if ( gbClubLobbyHost ) {
                const uint64_t nowMs = GetTimeMs();
                P2PBots::Tick( hostBot, nowMs,
                               float( nowMs - start ) * 0.001f );
            } else {
                host.pumpOnce();
                host.Inbox.clear();
            }
            if ( GetTimeMs() > lastUpdateMs + kUpdateMs ) {
                lastUpdateMs = GetTimeMs();
                UpdateRequest update;
                update.GameID = gameID;
                update.NumPlayers =
                    uint8_t( numAdvertisedPlayers + hostBot.Peers.size() );
                update.GameState = edNetSessionTDU::GS_Waiting;
                edStore message;
                update.write( message );
                ChallengeProbe::Send( host, message );
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
        }
        return inbound.Create.ErrorCode == CE_OK;
    }

    static bool RunSearch( const edNetAddress &serverAddress ) {
        Probe a;
        a.Nick = "ClubSearchA";
        if ( !FreeRidePair::Login( a, serverAddress ) ) {
            return false;
        }
        ChallengeProbe::Inbound inA;
        static constexpr const char *kKinds[3] = { "challenge", "intra",
                                                   "inter" };
        for ( uint8_t kind = edNetChallengeSearchFilter::SK_IntraClub;
              kind <= edNetChallengeSearchFilter::SK_InterClub; kind++ ) {
            for ( int32_t coll = 0; coll < 3; coll++ ) {
                edNetChallengeSearchFilter filter;
                filter.Kind = kind;
                filter.RaceMode =
                    ( kind == edNetChallengeSearchFilter::SK_IntraClub )
                        ? edNetSessionTDU::RM_IntraClub
                        : edNetSessionTDU::RM_InterClub;
                filter.ClubID = gClubSearchTeam;
                filter.bAnyCollisions = coll == 0;
                filter.Collisions = ( coll == 2 ) ? 0 : 1;
                strncpy( filter.Protocol, "TestDriveV2.30",
                         edNetSessionTDU::kStringLength );
                strncpy( filter.Version, "PC Beta - 2.41A",
                         edNetSessionTDU::kStringLength );
                inA.bHasSearch = false;
                const uint64_t start = GetTimeMs();
                uint64_t lastSendMs = 0ull;
                while ( !inA.bHasSearch && GetTimeMs() < start + 5000ull ) {
                    a.pumpOnce();
                    ChallengeProbe::Drain( a, inA );
                    if ( GetTimeMs() > lastSendMs + 300ull ) {
                        lastSendMs = GetTimeMs();
                        SearchRequest request;
                        request.Filter = filter;
                        request.MaxResults = 64u;
                        edStore message;
                        request.write( message );
                        ChallengeProbe::Send( a, message );
                    }
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds( 1 ) );
                }
                OTDU_LOG_ALWAYS( "%s club %u, collisions %s: %s, %zu row(s)\n",
                                 kKinds[kind], gClubSearchTeam,
                                 ( coll == 0 ) ? "any"
                                               : ( coll == 1 ? "on" : "off" ),
                                 inA.bHasSearch ? "reply" : "NO REPLY",
                                 inA.Search.Rows.size() );
                for ( const SearchReply::Row &row : inA.Search.Rows ) {
                    const edNetSessionTDU &session = row.Session;
                    OTDU_LOG_ALWAYS(
                        "  game %u host '%s' mode %u club %u res %d coll %d "
                        "%u/%u '%s' '%s' (%zu member(s))\n",
                        session.GameID, session.HostName, session.RaceMode,
                        session.ClubID, session.ClubReservation,
                        session.Collisions, session.NumPlayers,
                        session.MaxPlayers, session.Protocol, session.Version,
                        row.Members.size() );
                }
            }
        }
        return true;
    }

    // -club_visit: visiting club leader(s) joining a hosted inter-club game
    // (GMClub cbjm path: search, r_JoinFree, P2P login, e_inter_club_info)
    static uint32_t EnsureOwnClub( Probe &probe, const char *pName ) {
        if ( probe.IdentityTeamID != 0u ) {
            return probe.IdentityTeamID;
        }
        const uint32_t teamID = ClubsProbe::TeamAdd( probe, pName );
        if ( teamID != 0u ) {
            OTDU_LOG_ALWAYS( "%s created club %u ('%s')\n", probe.Nick.c_str(),
                             teamID, pName );
        }
        return teamID;
    }

    static bool FindInterClubGame( P2PBots::Bot &visitor,
                                   const uint32_t clubID,
                                   uint32_t &outGameID ) {
        uint64_t lastSendMs = 0ull;
        const uint64_t start = GetTimeMs();
        while ( GetTimeMs() < start + 5000ull ) {
            visitor.Client.pumpOnce();
            for ( std::vector<uint8_t> &data : visitor.Client.Inbox ) {
                edStore message;
                message.bindExternalBuffer( data.data(),
                                            uint32_t( data.size() ) );
                SearchReply reply;
                if ( message.getStreamCRC() != edNetRPC::ASearch() ||
                     !reply.parse( message ) ) {
                    continue;
                }
                visitor.Client.Inbox.clear();
                for ( const SearchReply::Row &row : reply.Rows ) {
                    OTDU_LOG_ALWAYS( "  inter-club game %u host '%s' club %u "
                                     "%u/%u\n",
                                     row.Session.GameID, row.Session.HostName,
                                     row.Session.ClubID, row.Session.NumPlayers,
                                     row.Session.MaxPlayers );
                }
                if ( reply.Rows.empty() ) {
                    return false;
                }
                outGameID = reply.Rows[0].Session.GameID;
                return true;
            }
            visitor.Client.Inbox.clear();
            if ( GetTimeMs() > lastSendMs + 500ull ) {
                lastSendMs = GetTimeMs();
                SearchRequest request;
                request.Filter.Kind = edNetChallengeSearchFilter::SK_InterClub;
                request.Filter.RaceMode = edNetSessionTDU::RM_InterClub;
                request.Filter.ClubID = clubID;
                strncpy( request.Filter.Protocol, "TestDriveV2.30",
                         edNetSessionTDU::kStringLength );
                strncpy( request.Filter.Version, "PC Beta - 2.41A",
                         edNetSessionTDU::kStringLength );
                request.MaxResults = 16u;
                edStore message;
                request.write( message );
                visitor.Client.Actions.callActionUnreliable(
                    visitor.Client.Proxy.getCoreAddress(), message );
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        return false;
    }

    static bool RunVisitors( const edNetAddress &serverAddress ) {
        static constexpr uint64_t kVisitMs = 600000ull;
        std::vector<std::unique_ptr<P2PBots::Bot>> visitors;
        const int32_t numVisitors =
            gClubVisitors + ( gbClubVisitRival ? 1 : 0 );
        uint32_t clubID = 0u;
        uint32_t presidentID = 0u;
        for ( int32_t i = 0; i < numVisitors; i++ ) {
            const bool bRival = i == gClubVisitors;
            std::unique_ptr<P2PBots::Bot> pVisitor =
                std::make_unique<P2PBots::Bot>();
            P2PBots::Bot &visitor = *pVisitor;
            visitor.ID = i;
            visitor.CarID = gBotsCarID;
            char nick[32];
            snprintf( nick, sizeof( nick ),
                      bRival ? "RivalVisitor" : "ClubVisitor%d", i );
            visitor.Client.Nick = nick;
            if ( !FreeRidePair::Login( visitor.Client, serverAddress ) ) {
                return false;
            }
            visitor.Client.Proxy.setRelayMode(
                edNetProxy::eRelayMode( gBotsRelayMode ) );
            P2PBots::Bot *pRaw = &visitor;
            visitor.Client.Actions.setRequestHandler(
                [pRaw]( edNetActionClient::Request &request ) {
                    return P2PBots::OnRequest( *pRaw, request );
                } );

            if ( bRival ) {
                visitor.ClubTeam =
                    EnsureOwnClub( visitor.Client, "RIVAL CLUB" );
                visitor.ClubName = "RIVAL CLUB";
            } else if ( i == 0 ) {
                clubID = EnsureOwnClub( visitor.Client, "VISIT CLUB" );
                presidentID = visitor.Client.ProfileID;
                visitor.ClubTeam = clubID;
                visitor.ClubName = "VISIT CLUB";
            } else {
                if ( visitor.Client.IdentityTeamID != clubID ) {
                    ClubsProbe::MemberAdd( visitor.Client, presidentID,
                                           visitor.Client.ProfileID, clubID );
                }
                visitor.ClubTeam = clubID;
                visitor.ClubName = "VISIT CLUB";
            }
            if ( visitor.ClubTeam == 0u ) {
                OTDU_LOG_ALWAYS( "[FAIL] %s has no club\n", nick );
                return false;
            }
            visitors.push_back( std::move( pVisitor ) );
        }

        uint32_t gameID = gClubVisitGameID;
        if ( gameID == 0u &&
             !FindInterClubGame( *visitors[0], clubID, gameID ) ) {
            OTDU_LOG_ALWAYS( "[FAIL] no inter-club game to visit (host one "
                             "from INTER CLUB first)\n" );
            return false;
        }
        OTDU_LOG_ALWAYS( "%d visitor(s) joining inter-club game %u\n",
                         numVisitors, gameID );
        for ( std::unique_ptr<P2PBots::Bot> &pVisitor : visitors ) {
            pVisitor->FollowGameID = gameID;
            pVisitor->State = P2PBots::S_P2PLogin;
        }

        const uint64_t start = GetTimeMs();
        while ( GetTimeMs() < start + kVisitMs ) {
            const uint64_t nowMs = GetTimeMs();
            for ( std::unique_ptr<P2PBots::Bot> &pVisitor : visitors ) {
                P2PBots::Tick( *pVisitor, nowMs,
                               float( nowMs - start ) * 0.001f );
            }
            std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
        }
        return true;
    }

    // -club_stats: Stats::r_stats_* club ranking reads
    static bool StatsCall( Probe &probe,
                           edStore &request,
                           const uint16_t replyID,
                           std::vector<uint8_t> &outStorage ) {
        bool bDone = false;
        outStorage.clear();
        probe.Actions.callAction(
            probe.Proxy.getCoreAddress(), request,
            [&]( const edNetActionClient::Reply &result ) {
                bDone = true;
                if ( result.Result == edNetActionClient::CR_Success &&
                     result.pReply != nullptr ) {
                    const uint8_t *pData = result.pReply->getBuffer();
                    outStorage.assign(
                        pData, pData + result.pReply->getWrittenSize() );
                }
            },
            GetTimeMs(), 1500, 7 );
        if ( !probe.pumpUntil( "Stats call", [&]() { return bDone; } ) ||
             outStorage.empty() ) {
            return false;
        }
        edStore reply;
        reply.bindExternalBuffer( outStorage.data(),
                                  uint32_t( outStorage.size() ) );
        return reply.getStreamCRC() == replyID;
    }

    static bool StatsTeams( Probe &probe,
                            const bool bAround,
                            const edNetTeam::StatsTeamRequest &request,
                            edNetTeam::StatsTeamReply &outReply ) {
        edStore message;
        message.updateCRC( bAround ? edNetRPC::RStatsTeamAround()
                                   : edNetRPC::RStatsTeamList() );
        request.write( message );
        std::vector<uint8_t> storage;
        if ( !StatsCall( probe, message,
                         bAround ? edNetRPC::AStatsTeamAround()
                                 : edNetRPC::AStatsTeamList(),
                         storage ) ) {
            return false;
        }
        edStore reply;
        reply.bindExternalBuffer( storage.data(), uint32_t( storage.size() ) );
        reply.getStreamCRC();
        return outReply.parse( reply );
    }

    static void PrintTeamRows( const edNetTeam::StatsTeamReply &reply ) {
        for ( const edNetTeam::StatsTeamRow &row : reply.Rows ) {
            OTDU_LOG_ALWAYS( "  #%u team %u '%s' level %u country %u score %d "
                             "(sort %u)\n",
                             row.Rank, row.TeamID, row.Name.c_str(), row.Level,
                             row.Country, row.Score, row.SortKey );
        }
    }

    static bool RunStats( const edNetAddress &serverAddress ) {
        Probe probe;
        if ( probe.Nick.empty() ) {
            probe.Nick = "ClubStatsProbe";
        }
        if ( !FreeRidePair::Login( probe, serverAddress ) ) {
            return false;
        }
        bool bSuccess = true;
        const uint32_t teamID = gClubStatsTeam;

        edStore members;
        members.updateCRC( edNetRPC::RStatsMemberList() );
        members.writeInteger( int32_t( teamID ) );
        std::vector<uint8_t> storage;
        edNetTeam::StatsMemberReply memberReply;
        if ( StatsCall( probe, members, edNetRPC::AStatsMemberList(),
                        storage ) ) {
            edStore reply;
            reply.bindExternalBuffer( storage.data(),
                                      uint32_t( storage.size() ) );
            reply.getStreamCRC();
            memberReply.parse( reply );
        }
        OTDU_LOG_ALWAYS( "member list of team %u: %zu row(s)\n", teamID,
                         memberReply.Rows.size() );
        bool bSorted = true;
        for ( size_t i = 0; i < memberReply.Rows.size(); i++ ) {
            const edNetTeam::StatsMemberRow &row = memberReply.Rows[i];
            OTDU_LOG_ALWAYS( "  user %u '%s' level %u score %d\n", row.UserID,
                             row.Name.c_str(), row.Level, row.Score );
            bSorted &= i == 0 || memberReply.Rows[i - 1].Score >= row.Score;
        }
        bSuccess &= ClubsProbe::Check(
            !memberReply.Rows.empty() &&
                memberReply.Rows.size() <= edNetTeam::kMaxStatsMemberRows &&
                bSorted,
            "member list: 1..16 rows, score descending" );

        edNetTeam::StatsTeamRequest request;
        request.StartOrTeam = 1u;
        request.Count = edNetTeam::kMaxStatsTeamRows;
        edNetTeam::StatsTeamReply list;
        bSuccess &= ClubsProbe::Check(
            StatsTeams( probe, false, request, list ) && !list.Rows.empty() &&
                list.Rows.size() <= edNetTeam::kMaxStatsTeamRows &&
                list.Rows[0].Rank == 1u,
            "team list from rank 1: 1..20 rows starting at #1" );
        OTDU_LOG_ALWAYS( "team list (first page):\n" );
        PrintTeamRows( list );

        request.StartOrTeam = teamID;
        request.Count = 1u;
        edNetTeam::StatsTeamReply around1;
        bSuccess &= ClubsProbe::Check(
            StatsTeams( probe, true, request, around1 ) &&
                around1.Rows.size() == 1u && around1.Rows[0].TeamID == teamID,
            "team around (count 1) returns exactly the team" );
        PrintTeamRows( around1 );

        request.Count = 5u;
        edNetTeam::StatsTeamReply around5;
        bool bContains = false;
        if ( StatsTeams( probe, true, request, around5 ) ) {
            for ( const edNetTeam::StatsTeamRow &row : around5.Rows ) {
                bContains |= row.TeamID == teamID;
            }
        }
        bSuccess &= ClubsProbe::Check(
            bContains && around5.Rows.size() <= 5u,
            "team around (count 5) contains the team, at most 5 rows" );
        PrintTeamRows( around5 );

        if ( !around1.Rows.empty() ) {
            request.StartOrTeam = 1u;
            request.Count = edNetTeam::kMaxStatsTeamRows;
            request.Filter.Mode = edNetTeam::StatsTeamFilter::kByLevel;
            request.Filter.LevelMin = around1.Rows[0].Level;
            request.Filter.LevelMax = around1.Rows[0].Level;
            edNetTeam::StatsTeamReply filtered;
            bool bLevelsOk = StatsTeams( probe, false, request, filtered ) &&
                             !filtered.Rows.empty();
            for ( const edNetTeam::StatsTeamRow &row : filtered.Rows ) {
                bLevelsOk &= row.Level == around1.Rows[0].Level;
            }
            bSuccess &= ClubsProbe::Check(
                bLevelsOk, "level filter keeps only that level" );
        }
        return bSuccess;
    }
    // -club_stats_write: own club, clamped writes, rank change, rejections
    static bool SetScoreCall( Probe &probe, edStore &request ) {
        std::vector<uint8_t> storage;
        return StatsCall( probe, request, edNetRPC::AStatsTeamSetScore(),
                          storage );
    }

    static bool WriteTeamScore( Probe &probe,
                                const uint32_t teamID,
                                const uint32_t rating ) {
        edNetTeam::StatsTeamScoreUpdate update;
        update.Name = "STATS CLUB";
        update.TeamID = teamID;
        update.Level = 3u;
        update.Rating = rating;
        edStore request;
        request.updateCRC( edNetRPC::RStatsTeamSetScore() );
        update.write( request );
        return SetScoreCall( probe, request );
    }

    static bool ReadOwnTeamRow( Probe &probe,
                                const uint32_t teamID,
                                edNetTeam::StatsTeamRow &outRow ) {
        edNetTeam::StatsTeamRequest request;
        request.StartOrTeam = teamID;
        request.Count = 1u;
        edNetTeam::StatsTeamReply reply;
        if ( !StatsTeams( probe, true, request, reply ) ||
             reply.Rows.size() != 1u ) {
            return false;
        }
        outRow = reply.Rows[0];
        return true;
    }

    static bool RunStatsWrite( const edNetAddress &serverAddress ) {
        Probe probe;
        if ( probe.Nick.empty() ) {
            probe.Nick = "ClubStatsWriter";
        }
        if ( !FreeRidePair::Login( probe, serverAddress ) ) {
            return false;
        }
        const uint32_t teamID = EnsureOwnClub( probe, "STATS CLUB" );
        if ( teamID == 0u ) {
            OTDU_LOG_ALWAYS( "could not create / find the probe club\n" );
            return false;
        }
        bool bSuccess = true;
        edNetTeam::StatsTeamRow before;
        bSuccess &= ClubsProbe::Check( ReadOwnTeamRow( probe, teamID, before ),
                                       "own club is ranked" );
        OTDU_LOG_ALWAYS( "before: rank %u score %d\n", before.Rank,
                         before.Score );

        bSuccess &= ClubsProbe::Check(
            WriteTeamScore( probe, teamID, uint32_t( before.Score + 5000 ) ),
            "team set_score answered" );
        edNetTeam::StatsTeamRow after;
        bSuccess &= ClubsProbe::Check( ReadOwnTeamRow( probe, teamID, after ) &&
                                           after.Score == before.Score + 2100,
                                       "team score +5000 clamped to +2100" );
        OTDU_LOG_ALWAYS( "after win: rank %u score %d\n", after.Rank,
                         after.Score );
        if ( before.Rank > 1u ) {
            bSuccess &=
                ClubsProbe::Check( after.Rank < before.Rank, "rank moved up" );
        }

        bSuccess &= ClubsProbe::Check(
            WriteTeamScore( probe, teamID, uint32_t( after.Score - 50 ) ),
            "team set_score (loss) answered" );
        edNetTeam::StatsTeamRow lost;
        bSuccess &= ClubsProbe::Check( ReadOwnTeamRow( probe, teamID, lost ) &&
                                           lost.Score == after.Score - 50,
                                       "loss stored unclamped (-50)" );

        edNetTeam::StatsMemberScoreUpdate member;
        member.TeamID = teamID;
        member.UserID = probe.ProfileID;
        member.Level = 7u;
        member.Rating = uint32_t( edNetTeam::kDefaultClubScore + 111 );
        edStore memberRequest;
        memberRequest.updateCRC( edNetRPC::RStatsMemberSetScore() );
        member.write( memberRequest );
        bSuccess &= ClubsProbe::Check( SetScoreCall( probe, memberRequest ),
                                       "member set_score answered" );
        edStore members;
        members.updateCRC( edNetRPC::RStatsMemberList() );
        members.writeInteger( int32_t( teamID ) );
        std::vector<uint8_t> storage;
        edNetTeam::StatsMemberReply memberReply;
        if ( StatsCall( probe, members, edNetRPC::AStatsMemberList(),
                        storage ) ) {
            edStore reply;
            reply.bindExternalBuffer( storage.data(),
                                      uint32_t( storage.size() ) );
            reply.getStreamCRC();
            memberReply.parse( reply );
        }
        bool bMemberStored = false;
        for ( const edNetTeam::StatsMemberRow &row : memberReply.Rows ) {
            bMemberStored |= row.UserID == probe.ProfileID && row.Level == 7u &&
                             row.Score == edNetTeam::kDefaultClubScore + 111;
        }
        bSuccess &=
            ClubsProbe::Check( bMemberStored, "member score + level stored" );

        if ( gClubStatsTeam != 0u && gClubStatsTeam != teamID ) {
            bSuccess &= ClubsProbe::Check(
                !WriteTeamScore( probe, gClubStatsTeam, 30000000u ),
                "score of another club rejected (unanswered)" );
        }
        member.UserID = probe.ProfileID + 1000u;
        edStore otherRequest;
        otherRequest.updateCRC( edNetRPC::RStatsMemberSetScore() );
        member.write( otherRequest );
        bSuccess &=
            ClubsProbe::Check( !SetScoreCall( probe, otherRequest ),
                               "score of another user rejected (unanswered)" );
        return bSuccess;
    }
} // namespace ClubGameProbe

namespace ReplayStreamProbe {
    using namespace edNetReplayStream;
    using FreeRidePair::Check;

    struct IDReply {
        bool bReplied = false;
        uint8_t Error = kErrorFailed;
        uint32_t StreamID = 0u;
    };

    static IDReply CallID( Probe &probe, edStore &request, const uint16_t id ) {
        IDReply reply;
        EbayProbe::Result result;
        if ( EbayProbe::Call( probe, request, id, result ) ) {
            reply.bReplied = true;
            reply.Error = result.Reply.readByte();
            reply.StreamID = result.Reply.readUInteger();
        }
        return reply;
    }

    static bool GetNext( Probe &probe, Resource &outResource ) {
        edStore request;
        WriteGetNextResource( request, 0u, kTDUTVPrefix, kTDUTVResourceType );
        EbayProbe::Result result;
        if ( !EbayProbe::Call( probe, request, edNetRPC::AGetNextResource(),
                               result ) ||
             result.Reply.readByte() == kErrorFailed ) {
            return false;
        }
        return outResource.parse( result.Reply );
    }

    static int32_t ReliableAppend( Probe &probe,
                                   const uint32_t streamID,
                                   const uint16_t messageID ) {
        edStore message;
        message.updateCRC( messageID );
        message.writeInteger( 1234 );
        edStore request;
        WriteReliableAppend( request, streamID, message );
        EbayProbe::Result result;
        if ( !EbayProbe::Call( probe, request,
                               edNetRPC::AReliableAppendReplayStream(),
                               result ) ) {
            return -1;
        }
        return int32_t( result.Reply.readByte() );
    }

    static void UnreliableAppend( Probe &probe, const uint32_t streamID ) {
        edStore message;
        message.updateCRC( edNetRPC::RMinimalUpdate() );
        message.writeInteger( 42 );
        edStore request;
        WriteUnreliableAppend( request, streamID, message );
        probe.Actions.callActionUnreliable( probe.Proxy.getCoreAddress(),
                                            request );
    }

    static bool RunHost( const edNetAddress &serverAddress,
                         const std::string &name ) {
        Probe host;
        host.Nick = "ReplayHost";
        if ( !FreeRidePair::Login( host, serverAddress ) ) {
            return false;
        }
        edStore create;
        WriteCreate( create, host.ProfileID, host.Nick.c_str(), name.c_str(),
                     nullptr );
        const IDReply created =
            CallID( host, create, edNetRPC::ACreateReplayStream() );
        if ( created.Error != kErrorOK ) {
            return false;
        }
        OTDU_LOG_ALWAYS( "[replay stream host] '%s' = stream %08X, held %u "
                         "s\n",
                         name.c_str(), created.StreamID, gBotsDurationS );
        const uint64_t endMs = GetTimeMs() + uint64_t( gBotsDurationS ) * 1000u;
        while ( GetTimeMs() < endMs ) {
            host.pumpOnce();
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        return true;
    }

    static bool Run( const edNetAddress &serverAddress ) {
        Probe a;
        Probe b;
        const uint32_t suffix = uint32_t( time( nullptr ) ) % 100000u;
        a.Nick = "ReplayA" + std::to_string( suffix );
        b.Nick = "ReplayB" + std::to_string( suffix );
        if ( !FreeRidePair::Login( a, serverAddress ) ||
             !FreeRidePair::Login( b, serverAddress ) ) {
            return false;
        }

        bool bSuccess = true;
        const std::string name = "PROBE " + std::to_string( suffix );
        edStore create;
        WriteCreate( create, a.ProfileID, a.Nick.c_str(), name.c_str(),
                     nullptr );
        const IDReply created =
            CallID( a, create, edNetRPC::ACreateReplayStream() );
        bSuccess &= Check( created.bReplied && created.Error == kErrorOK &&
                               created.StreamID != 0u,
                           "create a stream (errcode 1 + id)" );
        edStore createAgain;
        WriteCreate( createAgain, a.ProfileID, a.Nick.c_str(), name.c_str(),
                     nullptr );
        bSuccess &= Check(
            CallID( a, createAgain, edNetRPC::ACreateReplayStream() ).Error ==
                kErrorFailed,
            "the same stream twice is refused" );

        Resource resource;
        bSuccess &= Check( GetNext( b, resource ) &&
                               resource.Name == kTDUTVPrefix + name &&
                               resource.Type == kTDUTVResourceType &&
                               resource.getStreamID() == created.StreamID,
                           "TDUTV_ resource listed, its CRC id = stream id" );

        edStore playerData;
        playerData.updateCRC( edNetRPC::MessageID( "probe player desc" ) );
        playerData.writeInteger( int32_t( b.ProfileID ) );
        edStore open;
        WriteOpen( open, b.ProfileID, b.Nick.c_str(), created.StreamID,
                   playerData );
        const IDReply opened = CallID( b, open, edNetRPC::AOpenReplayStream() );
        bSuccess &= Check( opened.Error == kErrorOK &&
                               opened.StreamID == created.StreamID,
                           "B opens the stream" );

        bSuccess &=
            Check( ReliableAppend( a, created.StreamID,
                                   edNetRPC::EPlayerHonking() ) == kErrorOK &&
                       ReliableAppend( b, created.StreamID,
                                       edNetRPC::EPlayerLights() ) == kErrorOK,
                   "reliable appends from A and B" );
        bSuccess &=
            Check( ReliableAppend( a, created.StreamID + 1u,
                                   edNetRPC::EPlayerHonking() ) == kErrorFailed,
                   "append to an unknown stream refused" );
        UnreliableAppend( a, created.StreamID );
        UnreliableAppend( b, created.StreamID );

        edStore viewer;
        WriteOpenViewer( viewer, b.ProfileID, b.Nick.c_str(),
                         resource.getStreamID() );
        EbayProbe::Result viewed;
        bool bViewed = EbayProbe::Call(
                           b, viewer, edNetRPC::AOpenViewerStream(), viewed ) &&
                       viewed.Reply.readByte() == kErrorOK;
        uint8_t stateBuffer[0x100] = {};
        edStore state;
        state.bindExternalBuffer( stateBuffer, sizeof( stateBuffer ) );
        state.clear();
        uint32_t numMembers = 0u;
        uint32_t numAppends = 0u;
        if ( bViewed && viewed.Reply.popObjectNoAlloc( state ) &&
             state.compareStreamCRC( edNetRPC::MessageID(
                 ReplayStreamService::kStreamStateSignature ) ) == 0 ) {
            state.readUInteger();
            numMembers = state.readUInteger();
            numAppends = state.readUInteger();
        }
        bSuccess &= Check( bViewed && numMembers == 2u && numAppends >= 2u,
                           "viewer opens it (2 members, appends counted)" );
        OTDU_LOG_ALWAYS( "[replay stream] %u append(s) stored (2 reliable + "
                         "2 unreliable sent)\n",
                         numAppends );

        edStore viewUnknown;
        WriteOpenViewer( viewUnknown, b.ProfileID, b.Nick.c_str(), 0x1234u );
        EbayProbe::Result unknown;
        bSuccess &=
            Check( EbayProbe::Call( b, viewUnknown,
                                    edNetRPC::AOpenViewerStream(), unknown ) &&
                       unknown.Reply.readByte() == kErrorFailed,
                   "viewer of an unknown stream refused" );

        edStore close;
        WriteClose( close, created.StreamID );
        const IDReply closed =
            CallID( a, close, edNetRPC::ACloseReplayStream() );
        bSuccess &= Check( closed.Error == kErrorOK &&
                               closed.StreamID == created.StreamID,
                           "the creator closes the stream" );
        Resource after;
        bSuccess &= Check( !GetNext( b, after ) ||
                               after.getStreamID() != created.StreamID,
                           "closed stream no longer listed" );
        edStore reopen;
        WriteOpen( reopen, b.ProfileID, b.Nick.c_str(), created.StreamID,
                   playerData );
        bSuccess &=
            Check( CallID( b, reopen, edNetRPC::AOpenReplayStream() ).Error ==
                       kErrorFailed,
                   "a closed stream cannot be opened" );
        return bSuccess;
    }
} // namespace ReplayStreamProbe

int main( int argc, char *argv[] ) {
    GetArgParserRegister().parseCmdLineArgs( (const char **)argv, argc );
    if ( !gCRCSignatures.empty() ) {
        for ( const std::string &signature : gCRCSignatures ) {
            OTDU_LOG_ALWAYS( "%04X %s\n",
                             edNetRPC::MessageID( signature.c_str() ),
                             signature.c_str() );
        }
        return 0;
    }
    if ( gbP2PLoopback ) {
        const bool bSuccess = RunP2PLoopback();
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }

    edNetAddress serverAddress;
    if ( !edNetAddress::Resolve( gServerHost.c_str(), gServerPort,
                                 serverAddress ) ) {
        return 1;
    }

    if ( gbGPSTracker ) {
        const bool bSuccess = GPSTrackerProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gEbayListCar >= 0 ) {
        const bool bSuccess =
            EbayProbe::RunSeller( serverAddress, uint32_t( gEbayListCar ) );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gEbayBuyFrom >= 0 ) {
        const bool bSuccess =
            EbayProbe::RunBuyer( serverAddress, uint32_t( gEbayBuyFrom ) );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbEbay ) {
        const bool bSuccess = EbayProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbDriveIn ) {
        const bool bSuccess = DriveInProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbClubs ) {
        const bool bSuccess = ClubsProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( !gReplayStreamHost.empty() ) {
        const bool bSuccess =
            ReplayStreamProbe::RunHost( serverAddress, gReplayStreamHost );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbReplayStream ) {
        const bool bSuccess = ReplayStreamProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gNewsClubTarget >= 0 ) {
        const bool bSuccess =
            NewsProbe::RunClub( serverAddress, uint32_t( gNewsClubTarget ) );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbUserStats ) {
        const bool bSuccess = UserStatsProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbLogStat ) {
        const bool bSuccess = LogStatProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbNews ) {
        const bool bSuccess = NewsProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbFriends ) {
        const bool bSuccess = FriendsProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbClubRatingSelfTest ) {
        struct Case {
            bool bTheyWereBetter;
            uint64_t Mine;
            uint64_t Theirs;
            uint64_t Expected;
            const char *pWhat;
        };
        static constexpr Case kCases[] = {
            {false, 20000000ull, 20000000ull, 111ull,  "equal ratings, win" },
            {true,  20000000ull, 20000000ull, 111ull,  "equal ratings, loss"},
            {false, 20000000ull, 22000000ull, 1111ull,
             "beat a club rated 2,000,000 higher"                           },
            {true,  20000000ull, 22000000ull, 10ull,
             "lost to a club rated 2,000,000 higher (clamped to 10)"        },
            {true,  22000000ull, 20000000ull, 1111ull,
             "lost to a club rated 2,000,000 lower"                         },
            {false, 22000000ull, 20000000ull, 10ull,
             "beat a club rated 2,000,000 lower (clamped to 10)"            },
            {false, 20100000ull, 20000000ull, 61ull,
             "beat a club rated 100,000 lower"                              },
            {true,  20000000ull, 20100000ull, 61ull,
             "lost to a club rated 100,000 higher"                          },
            {false, 20000000ull, 30000000ull, 2100ull,
             "beat a club rated 10,000,000 higher (clamped to 2100)"        },
            {true,  30000000ull, 20000000ull, 2100ull,
             "lost to a club rated 10,000,000 lower (clamped to 2100)"      },
        };
        bool bSuccess = true;
        for ( const Case &test : kCases ) {
            const uint64_t delta = edNetTeam::ComputeClubRatingDelta(
                test.bTheyWereBetter, test.Mine, test.Theirs );
            const bool bOk = delta == test.Expected;
            bSuccess &= bOk;
            OTDU_LOG_ALWAYS( "[%s] %s: %llu (expected %llu)\n",
                             bOk ? "OK" : "FAIL", test.pWhat,
                             static_cast<unsigned long long>( delta ),
                             static_cast<unsigned long long>( test.Expected ) );
        }
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbClubStatsWrite ) {
        const bool bSuccess = ClubGameProbe::RunStatsWrite( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gClubStatsTeam != 0u ) {
        const bool bSuccess = ClubGameProbe::RunStats( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gClubVisitors > 0 ) {
        const bool bSuccess = ClubGameProbe::RunVisitors( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gClubSearchTeam != 0u ) {
        const bool bSuccess = ClubGameProbe::RunSearch( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gClubGameTeam != 0u || gbClubGameInter || gbClubLobbyHost ) {
        const bool bSuccess = ClubGameProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbChallenge ) {
        const bool bSuccess = ChallengeProbe::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gNumBots > 0 ) {
        const bool bSuccess = P2PBots::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gRelayPairMode >= 0 ) {
        const bool bSuccess = RelayPair::Run( serverAddress, gRelayPairMode );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }
    if ( gbFreeRidePair ) {
        const bool bSuccess = FreeRidePair::Run( serverAddress );
        OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
        return bSuccess ? 0 : 1;
    }

    Probe probe;
    if ( !probe.Socket.open( 0 ) ) {
        return 1;
    }
    probe.Socket.setSimulatedConditions( gSimulatedLoss,
                                         gSimulatedDuplication );

    OTDU_LOG_ALWAYS( "Connecting to %s (loss %.0f%%, duplication %.0f%%)\n",
                     serverAddress.toString().c_str(), gSimulatedLoss * 100.0f,
                     gSimulatedDuplication * 100.0f );
    probe.Proxy.start( probe.Socket, serverAddress, &probe.Listener,
                       GetTimeMs() );

    bool bSuccess =
        probe.pumpUntil( "Handshake",
                         [&]() { return probe.Listener.bConnected; } ) &&
        probe.runDiscovery() && probe.runEcho();
    if ( bSuccess && !gIdentityNick.empty() ) {
        bSuccess = probe.runIdentity();
    }
    if ( bSuccess && gbFullLogin ) {
        bSuccess = probe.runFullLogin();
    }
    if ( bSuccess && gbDebugRPCs ) {
        bSuccess = probe.runCounterCalls() && probe.runNetBuffer();
    }

    OTDU_LOG_ALWAYS( "%s\n", bSuccess ? "PASS" : "FAIL" );
    return bSuccess ? 0 : 1;
}
