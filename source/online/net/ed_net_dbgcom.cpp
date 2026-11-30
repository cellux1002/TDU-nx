#include <asio.hpp>

#include "shared.h"
#include "ed_net_dbgcom.h"

#include <cstdarg>
#include <memory>
#include <mutex>

static constexpr uint16_t kDbgComPort = 23;
static constexpr size_t kDbgComBufferSize = 1024;

struct DbgComSocket {
    asio::io_context context;
    asio::ip::tcp::socket socket;

    DbgComSocket() : context(), socket( context ) {}
};

static std::mutex gDbgComMutex;
static std::unique_ptr<DbgComSocket> gpDbgComSocket;
static TestDrive::DbgComCallback_t gpDbgComCallback = nullptr;

edStoreBank gEdStoreBank; // DAT_010283d0

static std::unique_ptr<DbgComSocket> OpenDbgCom( const char *pAddress,
                                                 const uint16_t port ) {
    // FUN_00622720
    asio::error_code error;
    asio::ip::address_v4 address = asio::ip::make_address_v4( pAddress, error );
    std::unique_ptr<DbgComSocket> pSocket = std::make_unique<DbgComSocket>();
    if ( error ) {
        asio::ip::tcp::resolver resolver( pSocket->context );
        const auto results =
            resolver.resolve( asio::ip::tcp::v4(), pAddress, "", error );
        if ( error || results.empty() ) {
            return nullptr;
        }
        address = results.begin()->endpoint().address().to_v4();
    }

    pSocket->socket.connect( asio::ip::tcp::endpoint( address, port ), error );
    if ( error ) {
        return nullptr;
    }
    pSocket->socket.non_blocking( true, error );
    return pSocket;
}

static bool
SendDbgCom( DbgComSocket &dbgCom, const char *pBuffer, const size_t length ) {
    // FUN_006225b0 + FUN_00622690
    size_t index = 0;
    while ( index < length ) {
        asio::error_code error;
        const size_t sent = dbgCom.socket.write_some(
            asio::buffer( pBuffer + index, length - index ), error );
        if ( error == asio::error::would_block ) {
            if ( index == 0 ) {
                return true;
            }
            continue;
        }
        if ( error ) {
            return false;
        }
        index += sent;
    }
    return true;
}

namespace TestDrive {
    void SetDbgComCallback( DbgComCallback_t pCallback ) {
        // FUN_006225a0
        std::lock_guard<std::mutex> lock( gDbgComMutex );
        gpDbgComCallback = pCallback;
    }

    bool DebugOpenDbgComSocket( const char *pAddress ) {
        // FUN_00622ae0
        std::unique_ptr<DbgComSocket> pSocket =
            OpenDbgCom( pAddress, kDbgComPort );
        std::lock_guard<std::mutex> lock( gDbgComMutex );
        gpDbgComSocket = std::move( pSocket );
        return gpDbgComSocket != nullptr;
    }

    void DbgComLog( const char *pFormat, ... ) {
        // FUN_00622b20
        std::lock_guard<std::mutex> lock( gDbgComMutex );
        if ( gpDbgComCallback == nullptr && gpDbgComSocket == nullptr ) {
            return;
        }

        char buffer[kDbgComBufferSize];
        va_list args;
        va_start( args, pFormat );
        vsnprintf( buffer, sizeof( buffer ), pFormat, args );
        va_end( args );

        if ( gpDbgComCallback != nullptr ) {
            gpDbgComCallback( buffer );
            return;
        }
        if ( !SendDbgCom( *gpDbgComSocket, buffer, strlen( buffer ) + 1 ) ) {
            gpDbgComSocket.reset();
        }
    }
} // namespace TestDrive

bool edStoreBank::registerWellknownCRC( const uint16_t crc,
                                        const char *pName,
                                        const uint32_t userData ) {
    // FUN_00624750
    edStoreBankCRC *pEntry = nullptr;
    for ( edStoreBankCRC &entry : CRCs ) {
        if ( entry.CRC == crc ) {
            pEntry = &entry;
            break;
        }
    }
    if ( pEntry != nullptr ) {
        TestDrive::DbgComLog( "**WARNING** in "
                              "edStoreBank::RegisterWellknownCRC(0x%04X,%s) => "
                              "Already existing , updating",
                              uint32_t( crc ), pName );
    } else {
        TestDrive::DbgComLog( "edStoreBank::RegisterWellknownCRC(0x%04X,%s) "
                              "Done",
                              uint32_t( crc ), pName );
    }

    for ( edStoreBankCRC &entry : CRCs ) {
        if ( entry.CRC == 0u ) {
            pEntry = &entry;
            break;
        }
    }
    if ( pEntry == nullptr ) {
        return false;
    }
    pEntry->CRC = crc;
    pEntry->pName = pName;
    pEntry->UserData = userData;
    return true;
}

bool edStoreBank::unregisterWellknownCRC( const uint16_t crc ) {
    // FUN_006247f0
    for ( edStoreBankCRC &entry : CRCs ) {
        if ( entry.CRC != crc ) {
            continue;
        }
        TestDrive::DbgComLog( "edStoreBank::UnregisterWellknownCRC(0x%04X,%s) "
                              "Done",
                              uint32_t( entry.CRC ), entry.pName );
        entry.CRC = 0u;
        entry.pName = "";
        entry.UserData = 0u;
        return true;
    }
    return false;
}

const edStoreBankCRC *
edStoreBank::findWellknownCRC( const uint16_t crc ) const {
    // FUN_00624360
    for ( const edStoreBankCRC &entry : CRCs ) {
        if ( entry.CRC == crc ) {
            return &entry;
        }
    }
    return nullptr;
}

const char *edStoreBank::getWellknownCRCName( const uint16_t crc,
                                              const char *pDefault ) const {
    const edStoreBankCRC *pEntry = findWellknownCRC( crc );
    return ( pEntry != nullptr ) ? pEntry->pName : pDefault;
}
