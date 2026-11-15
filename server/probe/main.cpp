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

#include <chrono>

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
static CmdLineArg CmdLineArgGPSTracker( "gps_tracker", []( const char *pArg ) {
    gbGPSTracker = true;
} );
static CmdLineArg CmdLineArgDuplication( "sim_dup", []( const char *pArg ) {
    gSimulatedDuplication = float( atof( pArg ) );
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
        strncpy( outHello.Version, "OpenTDU netprobe",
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
                                    payload, payloadLength ) ||
                 payloadLength == 0u ) {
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
                         joined.Session.MaxPlayers == 16,
                     "B joined A's session" ) ) {
            return false;
        }

        if ( !Run(
                 "e_request_nat_forward to both sides", a, inA, b, inB,
                 [&]() { return inA.bHasNatForward && inB.bHasNatForward; },
                 []() {} ) ) {
            return false;
        }
        OTDU_LOG_ALWAYS(
            "A punch -> user %u %s, B punch -> user %u %s\n",
            inA.NatForward.UserID, inA.NatForward.Address.toString().c_str(),
            inB.NatForward.UserID, inB.NatForward.Address.toString().c_str() );
        if ( !Check( inA.NatForward.GameID == gameID &&
                         inA.NatForward.UserID == b.ProfileID &&
                         inA.NatForward.Address == addressB &&
                         inB.NatForward.GameID == gameID &&
                         inB.NatForward.UserID == a.ProfileID &&
                         inB.NatForward.Address == addressA,
                     "NAT forwards carry the other side's address" ) ) {
            return false;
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
                     return inB.bHasJoin && inA.NumNatForwards > 0u &&
                            inB.NumNatForwards > 0u;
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
                         inB.NatForward.Address == addressA,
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
    if ( gbChallenge ) {
        const bool bSuccess = ChallengeProbe::Run( serverAddress );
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
