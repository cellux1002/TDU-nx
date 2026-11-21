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
#include "online/net/ed_net_friends.h"

#include <algorithm>
#include <chrono>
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
static bool gbBotsFriendAccept = false;
// Packed avatar desc dumped by the client (-p2p_dump_avatar)
static std::vector<uint8_t> gBotsAvatarDesc;
static uint32_t gBotsFriendRequestTarget = 0u;
static int32_t gRelayPairMode = -1;
// The server runs with -relay 1: it sends no e_request_nat_forward.
static bool gbServerRelaysAll = false;
// -bots <n>: headless P2P peers joining a real client's freeride session.
static int32_t gNumBots = 0;
static float gBotsCenter[3] = { 3432.8f, 373.66f, 18929.5f };
static int32_t gBotsCarID = 1012;
static float gBotsRateHz = 20.0f;
static uint32_t gBotsDurationS = 120u;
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
static CmdLineArg CmdLineArgChallenge( "challenge", []( const char *pArg ) {
    gbChallenge = true;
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
    edNetResourceORB ResourceORB;
    uint32_t NumEchoReplies = 0u;
    uint32_t ProfileID = 0u;
    std::string Nick;
    std::vector<std::vector<uint8_t>> Inbox;
    std::vector<edNetAddress> InboxSenders;
    uint32_t NumRawDatagrams = 0u;

    Probe()
        : Actions( Proxy ),
          NetBuffers( Proxy ),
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
                 NetBuffers.onMessage( source, message ) ) {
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
                    reply.pReply->readUShort();
                    edNetAddress handler;
                    handler.IP = reply.pReply->readUInteger();
                    handler.Port = reply.pReply->readUShort();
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
        return Search( "B r_search_ex private after r_Delete", a, inA, b, inB,
                       privateFilter ) &&
               Check( inB.Search.Rows.empty(), "private session gone too" );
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
    static constexpr char kVersion[] = "\"PC Beta - 2.41A\"";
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
        out.writeByte( 0 );
        out.writeByte( uint8_t( kNatType << 5 ) );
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

    static bool OnRequest( Bot &bot, edNetActionClient::Request &request ) {
        bot.ReceivedActions++;
        edStore &message = request.Message;
        const uint16_t id = message.getStreamCRC();
        if ( id == edNetRPC::ACreateOrJoinFreeRide() ) {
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

        if ( bot.State == S_Joining && nowMs > bot.LastJoinMs + kJoinRetryMs ) {
            bot.LastJoinMs = nowMs;
            SendCreateOrJoin( bot );
            return;
        }
        if ( bot.State != S_Playing ) {
            return;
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
    if ( gbFriends ) {
        const bool bSuccess = FriendsProbe::Run( serverAddress );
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
