#include "shared.h"
#include "replay_server_manager.h"

#include "core/ed_store.h"
#include "online/gs_online.h"
#include "online/net/ed_net_replay_stream.h"
#include "online/net/ed_net_rpc.h"
#include "online/p2p_game_service.h"

ReplayServerManager::ReplayServerManager()
    : state( RSS_Inactive ),
      error( RSE_None ),
      createStatus(),
      openStatus(),
      closeStatus(),
      appendStatus(),
      streamID( 0u ),
      createUserID( 0u ),
      bucket(),
      totalBytesSent( 0ull ),
      queue(),
      slots(),
      inFlightSlot( -1 ),
      pListener( nullptr ),
      pendingUnreliable(),
      mutex() {
    // FUN_00851fe0
    bucket.reset( CP2PGameService::GetTimeMs() );
}

void ReplayServerManager::reset() {
    // FUN_008522c0
    std::lock_guard<std::recursive_mutex> lock( mutex );
    createStatus = RequestStatus();
    openStatus = RequestStatus();
    closeStatus = RequestStatus();
    appendStatus = RequestStatus();
    state = RSS_Inactive;
    error = RSE_None;
    streamID = 0u;
    createUserID = 0u;
    bucket.reset( CP2PGameService::GetTimeMs() );
    inFlightSlot = -1;
    totalBytesSent = 0ull;
    for ( Slot &slot : slots ) {
        slot.bFree = true;
    }
    queue.clear();
    pendingUnreliable.clear();
}

bool ReplayServerManager::sendRequest( const edStore &request,
                                       RequestStatus &status,
                                       const bool bReadStreamID,
                                       const uint32_t intervalMs,
                                       const uint32_t retries ) {
    // FUN_00872600 / FUN_008724d0 / FUN_00872180 / FUN_00872290 and their
    // replies (errcode != 0 = success)
    status = RequestStatus();
    gpCP2PGameService->getActionClient().callAction(
        gpOnline->getServices().Replay, request,
        [this, &status,
         bReadStreamID]( const edNetActionClient::Reply &reply ) {
            std::lock_guard<std::recursive_mutex> lock( mutex );
            status.bDone = true;
            status.bSuccess = false;
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr ) {
                return;
            }
            const uint8_t errorCode = reply.pReply->readByte();
            if ( reply.pReply->getStatus() != 0 ||
                 errorCode == edNetReplayStream::kErrorFailed ) {
                return;
            }
            if ( bReadStreamID ) {
                status.StreamID = reply.pReply->readUInteger();
            }
            status.bSuccess = true;
        },
        uint64_t( CP2PGameService::GetTimeMs() ), intervalMs, retries );
    return true;
}

bool ReplayServerManager::createStream( const uint32_t userID,
                                        const char *pStreamName,
                                        edStore *pPlayerData ) {
    // FUN_00851cf0
    std::lock_guard<std::recursive_mutex> lock( mutex );
    if ( state != RSS_Inactive ) {
        OTDU_LOG_WARN( "**WARNING** CReplayServerManager::CreateStream() => "
                       "a stream is already active\n" );
        return false;
    }

    totalBytesSent = 0ull;
    state = RSS_CreatingStream;
    error = RSE_None;
    streamID = 0u;
    createUserID = userID;
    if ( gpOnline->getServices().Replay.IP == 0u ) {
        error = RSE_CreateUnavailable;
        return false;
    }

    edStore request;
    edNetReplayStream::WriteCreate( request, userID, gpOnline->getUsername(),
                                    pStreamName, pPlayerData );
    return sendRequest( request, createStatus, true,
                        edNetActionClient::DefaultIntervalMs,
                        edNetActionClient::DefaultRetries );
}

bool ReplayServerManager::openStream( const uint32_t userID,
                                      edStore &playerData,
                                      const uint32_t newStreamID ) {
    // FUN_00851c80
    std::lock_guard<std::recursive_mutex> lock( mutex );
    if ( state != RSS_Inactive ) {
        OTDU_LOG_WARN( "**WARNING** CReplayServerManager::OpenStream() => a "
                       "stream is already active\n" );
        return false;
    }

    totalBytesSent = 0ull;
    state = RSS_OpeningStream;
    error = RSE_None;
    streamID = newStreamID;
    createUserID = 0u;
    if ( gpOnline->getServices().Replay.IP == 0u ) {
        error = RSE_RequestFailed;
        return false;
    }

    edStore request;
    edNetReplayStream::WriteOpen( request, userID, gpOnline->getUsername(),
                                  newStreamID, playerData );
    return sendRequest( request, openStatus, true,
                        edNetActionClient::DefaultIntervalMs,
                        edNetActionClient::DefaultRetries );
}

bool ReplayServerManager::closeStream() {
    // FUN_00851c30
    std::lock_guard<std::recursive_mutex> lock( mutex );
    if ( error != RSE_None || state != RSS_Streaming || streamID == 0u ) {
        return false;
    }

    state = RSS_ClosingStream;
    error = RSE_None;
    if ( gpOnline->getServices().Replay.IP == 0u ) {
        error = RSE_CloseFailed;
        return false;
    }

    edStore request;
    edNetReplayStream::WriteClose( request, streamID );
    return sendRequest( request, closeStatus, false,
                        edNetActionClient::DefaultIntervalMs,
                        edNetActionClient::DefaultRetries );
}

void ReplayServerManager::refresh() {
    // FUN_00851de0
    std::lock_guard<std::recursive_mutex> lock( mutex );
    bucket.advance( CP2PGameService::GetTimeMs() );
    flushUnreliable();

    switch ( state ) {
    case RSS_CreatingStream:
        if ( error != RSE_None || !createStatus.bDone ) {
            return;
        }
        if ( createStatus.bSuccess ) {
            state = RSS_Streaming;
            streamID = createStatus.StreamID;
            OTDU_LOG_DEBUG( "CReplayServerManager::Refresh()=>State::"
                            "CreatingStream SUCCESS (stream %08X)\n",
                            streamID );
        } else {
            streamID = 0u;
            error = RSE_RequestFailed;
            OTDU_LOG_WARN( "**WARNING** CReplayServerManager::Refresh()=> "
                           "State::CreatingStream  =>_res_create FAILED\n" );
        }
        createStatus = RequestStatus();
        if ( pListener != nullptr ) {
            pListener->onReplayStreamCreated( error );
        }
        break;
    case RSS_OpeningStream:
        if ( error != RSE_None || !openStatus.bDone ) {
            return;
        }
        if ( openStatus.bSuccess ) {
            state = RSS_Streaming;
            streamID = openStatus.StreamID;
            OTDU_LOG_DEBUG( "CReplayServerManager::Refresh()=>State::"
                            "OpeningStream SUCCESS (stream %08X)\n",
                            streamID );
        } else {
            streamID = 0u;
            error = RSE_RequestFailed;
            OTDU_LOG_WARN( "**WARNING**  CReplayServerManager::Refresh()=> "
                           "State::OpeningStream  =>_res_open FAILED\n" );
        }
        openStatus = RequestStatus();
        if ( pListener != nullptr ) {
            pListener->onReplayStreamOpened( error );
        }
        break;
    case RSS_ReliableAppend:
        if ( error != RSE_None || !appendStatus.bDone ) {
            return;
        }
        if ( appendStatus.bSuccess ) {
            state = RSS_Streaming;
            if ( inFlightSlot >= 0 ) {
                slots[inFlightSlot].bFree = true;
                if ( !queue.empty() && queue.front() == inFlightSlot ) {
                    queue.pop_front();
                }
            }
        } else {
            streamID = 0u;
            error = RSE_RequestFailed;
            OTDU_LOG_WARN( "**WARNING**  CReplayServerManager::Refresh()=> "
                           "State::ReliableAppend  =>_res_append FAILED\n" );
        }
        inFlightSlot = -1;
        appendStatus = RequestStatus();
        break;
    case RSS_ClosingStream:
        if ( error != RSE_None || !closeStatus.bDone ) {
            return;
        }
        streamID = 0u;
        state = RSS_Inactive;
        if ( !closeStatus.bSuccess ) {
            error = RSE_CloseFailed;
            OTDU_LOG_WARN( "**WARNING**  CReplayServerManager::Refresh()=> "
                           "State::ClosingStream  =>_res_close FAILED\n" );
        } else {
            OTDU_LOG_DEBUG( "CReplayServerManager::Refresh()=>State::"
                            "ClosingStream SUCCESS (%llu KB sent)\n",
                            (unsigned long long)( totalBytesSent >> 10 ) );
        }
        closeStatus = RequestStatus();
        if ( pListener != nullptr ) {
            pListener->onReplayStreamClosed( error );
        }
        break;
    default:
        break;
    }

    if ( error == RSE_None && state == RSS_Streaming ) {
        pump();
    }
}

void ReplayServerManager::pump() {
    // FUN_00851d60
    if ( error != RSE_None || state != RSS_Streaming || streamID == 0u ||
         queue.empty() ) {
        return;
    }

    inFlightSlot = queue.front();
    if ( gpOnline->getServices().Replay.IP == 0u ) {
        return;
    }

    Slot &slot = slots[inFlightSlot];
    edStore message;
    message.bindExternalBuffer( slot.Data.data(),
                                uint32_t( slot.Data.size() ) );
    edStore request;
    edNetReplayStream::WriteReliableAppend( request, streamID, message );
    if ( !sendRequest( request, appendStatus, false, kAppendIntervalMs,
                       kAppendRetries ) ) {
        error = RSE_AppendFailed;
        return;
    }
    state = RSS_ReliableAppend;
    totalBytesSent += slot.Data.size();
}

bool ReplayServerManager::copyReliable( const edStore &message ) {
    // FUN_008521f0
    std::lock_guard<std::recursive_mutex> lock( mutex );
    if ( streamID == 0u ||
         ( state != RSS_Streaming && state != RSS_ReliableAppend ) ) {
        return false;
    }

    const uint32_t size = message.getWrittenSize();
    if ( size == 0u || size > kSlotCapacity ) {
        return false;
    }
    for ( int32_t i = 0; i < kNumSlots; i++ ) {
        Slot &slot = slots[i];
        if ( !slot.bFree ) {
            continue;
        }
        slot.bFree = false;
        slot.Data.assign( message.getBuffer(), message.getBuffer() + size );
        queue.push_back( i );
        pump();
        return true;
    }
    return false;
}

bool ReplayServerManager::copyUnreliable( const edStore &message ) {
    // FUN_00852170
    std::lock_guard<std::recursive_mutex> lock( mutex );
    if ( error != RSE_None || state != RSS_Streaming || streamID == 0u ||
         gpOnline->getServices().Replay.IP == 0u ) {
        return false;
    }

    const uint32_t size = message.getWrittenSize();
    if ( !bucket.tryConsume( size, CP2PGameService::GetTimeMs() ) ) {
        return false;
    }
    totalBytesSent += size;
    // OTDU: copies come from the physics step; the socket is pumped from the
    // main thread, so the append is sent from refresh().
    pendingUnreliable.emplace_back( message.getBuffer(),
                                    message.getBuffer() + size );
    return true;
}

void ReplayServerManager::flushUnreliable() {
    // FUN_00877b00
    if ( pendingUnreliable.empty() ) {
        return;
    }
    if ( streamID != 0u && gpOnline->getServices().Replay.IP != 0u ) {
        for ( std::vector<uint8_t> &data : pendingUnreliable ) {
            edStore message;
            message.bindExternalBuffer( data.data(), uint32_t( data.size() ) );
            edStore request;
            edNetReplayStream::WriteUnreliableAppend( request, streamID,
                                                      message );
            gpCP2PGameService->getActionClient().callActionUnreliable(
                gpOnline->getServices().Replay, request );
        }
    }
    pendingUnreliable.clear();
}
