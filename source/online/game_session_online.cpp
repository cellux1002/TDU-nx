#include "shared.h"
#include "game_session_online.h"

#include "ed_net_gamespy_manager.h"

#include "core/ed_store.h"
#include "game/game_mechanism.h"
#include "game/vehicle/car_state.h"
#include "online/net/ed_net_rpc.h"

static constexpr int32_t kRaceMessageVote = 1;
static constexpr int32_t kRaceMessageSplit = 2;
static constexpr int32_t kRaceMessageMatrix = 7;
static constexpr int32_t kRaceMessageFinishedNoReason = 9;
static constexpr int32_t kRaceMessageBackToLobby = 10;
static constexpr int32_t kRaceMessageFinished = 11;
static constexpr int32_t kMaxNetworkedRaceMessage = 11;
static constexpr uint32_t kGameMessageBufferSize = 0x80;

static void WriteFinishedMessage( edStore &store,
                                  const RacePlayerFinishedMessage &message,
                                  const bool bWithEndReason ) {
    store.writeInteger( message.ID );
    store.writeFloat( message.Score );
    store.writeFloat( message.PenaltyRatio );
    store.writeInteger( message.PlayerLevel );
    store.writeFloat( message.TimeOutDuration );
    store.writeFloat( message.CountdownDelay );
    if ( bWithEndReason ) {
        store.writeInteger( message.EndReason );
    }
}

static bool WriteRaceMessage( edStore &store, const AiRaceMessage &message ) {
    // FUN_00423640
    store.writeByte( uint8_t( message.Type ) );
    switch ( message.Type ) {
    case kRaceMessageSplit: {
        const RaceSessionMessage &split =
            static_cast<const RaceSessionMessage &>( message );
        store.writeInteger( split.ID );
        store.writeInteger( split.Step );
        store.writeFloat( split.Time );
        store.writeInteger( split.Lap );
        return true;
    }
    case kRaceMessageVote:
    case kRaceMessageBackToLobby:
        store.writeInteger( message.ID );
        return true;
    case 3:
    case 4:
    case 6: {
        const RaceSessionMessage &values =
            static_cast<const RaceSessionMessage &>( message );
        store.writeInteger( values.ID );
        store.writeInteger( values.Step );
        store.writeFloat( values.Time );
        return true;
    }
    case 5: {
        const RaceSessionMessage &values =
            static_cast<const RaceSessionMessage &>( message );
        store.writeInteger( values.ID );
        store.writeInteger( values.Step );
        return true;
    }
    case 8: {
        // Retail keeps the float in the second slot; the port uses Time
        const RaceSessionMessage &values =
            static_cast<const RaceSessionMessage &>( message );
        store.writeInteger( values.ID );
        store.writeFloat( values.Time );
        return true;
    }
    case kRaceMessageMatrix: {
        const RaceMatrixMessage &values =
            static_cast<const RaceMatrixMessage &>( message );
        store.writeInteger( values.Value );
        WriteMatrix( store, values.Matrix );
        return true;
    }
    case kRaceMessageFinishedNoReason:
    case kRaceMessageFinished:
        WriteFinishedMessage(
            store, static_cast<const RacePlayerFinishedMessage &>( message ),
            message.Type == kRaceMessageFinished );
        return true;
    default:
        return false;
    }
}

static void ReadFinishedMessage( edStore &store,
                                 RacePlayerFinishedMessage &message,
                                 const bool bWithEndReason ) {
    message.ID = store.readInteger();
    message.Score = store.readFloat();
    message.PenaltyRatio = store.readFloat();
    message.PlayerLevel = int32_t( store.readUInteger() );
    message.TimeOutDuration = store.readFloat();
    message.CountdownDelay = store.readFloat();
    if ( bWithEndReason ) {
        message.EndReason = store.readInteger();
    }
}

GameSessionOnline::GameSessionOnline()
    : lostReason( 0 ),
      pP2P( gpCP2PGameService ),
      pMech( nullptr ),
      bStateDeclared( false ) {
    // FUN_00807230
    pP2P->setSessionListener( this );
}

GameSessionOnline::~GameSessionOnline() {
    if ( pP2P->getSessionListener() == this ) {
        pP2P->setSessionListener( nullptr );
    }
}

void GameSessionOnline::setListener( GameMechanism *pListener ) {
    // FUN_00806e30
    pMech = pListener;
}

bool GameSessionOnline::sendRaceMessageTo( const int32_t index,
                                           const AiRaceMessage &message ) {
    // FUN_00807370
    if ( message.Type <= 0 || message.Type > kMaxNetworkedRaceMessage ) {
        return false;
    }
    uint8_t buffer[kGameMessageBufferSize];
    edStore store;
    store.bindExternalBuffer( buffer, sizeof( buffer ) );
    store.updateCRC( edNetRPC::EGMechanics() );
    if ( !WriteRaceMessage( store, message ) ) {
        return false;
    }
    return pP2P->sendMessageToPlayer( index, store );
}

bool GameSessionOnline::sendRaceMessage( const AiRaceMessage &message ) {
    // FUN_008072d0
    if ( message.Type <= 0 || message.Type > kMaxNetworkedRaceMessage ) {
        return false;
    }
    uint8_t buffer[kGameMessageBufferSize];
    edStore store;
    store.bindExternalBuffer( buffer, sizeof( buffer ) );
    store.updateCRC( edNetRPC::EGMechanics() );
    if ( !WriteRaceMessage( store, message ) ) {
        return false;
    }
    return pP2P->sendMessageToOthers( store );
}

bool GameSessionOnline::sendStartSignal( const int32_t state ) {
    // FUN_00807020 (inlined)
    uint8_t buffer[kGameMessageBufferSize];
    edStore store;
    store.bindExternalBuffer( buffer, sizeof( buffer ) );
    store.updateCRC( edNetRPC::EStartSignal() );
    store.writeByte( uint8_t( getLocalParticipantIndex() ) );
    for ( int32_t i = 0; i < getCapacity(); i++ ) {
        GameParticipant *pParticipant = getParticipant( i );
        if ( pParticipant->isActive() && pParticipant->getState() == state ) {
            store.writeByte( uint8_t( i ) );
        }
    }
    return pP2P->sendMessageToOthers( store );
}

bool GameSessionOnline::trySetLocalParticipantState( const int32_t state ) {
    // FUN_00807020
    GameParticipant *pLocal = getLocalParticipant();
    if ( pLocal != nullptr && !bStateDeclared ) {
        if ( pLocal->getState() == state ) {
            return true;
        }
        pLocal->setState( state );
        uint8_t buffer[kGameMessageBufferSize];
        edStore store;
        store.bindExternalBuffer( buffer, sizeof( buffer ) );
        store.updateCRC( edNetRPC::EDeclarePlayerState() );
        store.writeInteger( getLocalParticipantIndex() );
        store.writeInteger( state );
        if ( pP2P->sendMessageToOthers( store ) ) {
            OTDU_LOG_DEBUG( "SynchronizeToState() Sent OK\n" );
        }
        bStateDeclared = true;
    }

    pLocal = getLocalParticipant();
    if ( pLocal == nullptr || !pLocal->isMaster() ||
         countParticipantsInState( state ) != getNumParticipants() ) {
        return false;
    }
    if ( !sendStartSignal( state ) ) {
        return false;
    }
    OTDU_LOG_DEBUG( "GMxSendStartSignalToOthersr() OK\n" );
    bStateDeclared = false;
    return true;
}

void GameSessionOnline::setLocalParticipantState( const int32_t state ) {
    // FUN_00806f60
    GameParticipant *pLocal = getLocalParticipant();
    if ( pLocal == nullptr ) {
        return;
    }
    pLocal->setState( state );
    uint8_t buffer[kGameMessageBufferSize];
    edStore store;
    store.bindExternalBuffer( buffer, sizeof( buffer ) );
    store.updateCRC( edNetRPC::EDeclarePlayerState() );
    store.writeInteger( getLocalParticipantIndex() );
    store.writeInteger( state );
    if ( pP2P->sendMessageToOthers( store ) ) {
        OTDU_LOG_DEBUG( "SendToState() Sent OK\n" );
    }
}

int32_t GameSessionOnline::getCapacity() const {
    // FUN_00806e20
    return pP2P->getMaxPlayers();
}

int32_t GameSessionOnline::getNumParticipants() const {
    // FUN_00806ef0
    int32_t count = 0;
    for ( int32_t i = 0; i < pP2P->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = pP2P->getPlayer( i );
        if ( pPlayer->isActive() && !pPlayer->isInLobby() ) {
            count++;
        }
    }
    return count;
}

int32_t GameSessionOnline::countParticipantsInState( const int32_t state ) {
    // FUN_00806e10
    return pP2P->countPlayersInState( state );
}

GameParticipant *GameSessionOnline::getParticipant( const int32_t index ) {
    // FUN_00806e00
    return pP2P->getPlayer( index );
}

GameParticipant *GameSessionOnline::findByCarID( const uint32_t carID ) {
    // FUN_00806e90
    for ( int32_t i = 0; i < getCapacity(); i++ ) {
        GameParticipant *pParticipant = getParticipant( i );
        if ( pParticipant != nullptr &&
             pParticipant->getCarState() != nullptr &&
             pParticipant->getCarState()->getID() == carID ) {
            return pParticipant;
        }
    }
    return nullptr;
}

GameParticipant *GameSessionOnline::getLocalParticipant() {
    // FUN_00806da0
    return pP2P->getLocalPlayer();
}

int32_t
GameSessionOnline::getParticipantIndex( GameParticipant *pParticipant ) {
    // FUN_00806db0
    for ( int32_t i = 0; i < getCapacity(); i++ ) {
        if ( getParticipant( i ) == pParticipant ) {
            return i;
        }
    }
    return -1;
}

int32_t GameSessionOnline::getLocalParticipantIndex() const {
    // FUN_00806d90
    return pP2P->getLocalPlayerIndex();
}

bool GameSessionOnline::changeSessionMode( const int32_t mode ) {
    // FUN_00806d80
    return pP2P->changeSessionMode( mode );
}

int32_t GameSessionOnline::getSessionMode() const {
    // FUN_00806d70
    return pP2P->getSessionMode();
}

int32_t GameSessionOnline::onEvent( const int32_t eventID ) {
    // FUN_00806d60
    return pP2P->onGameSessionEvent( eventID );
}

void GameSessionOnline::onRaceStarted() {
    // FUN_00423440
    pP2P->setCorrectionMode(
        gNetworkTimings[gActiveNetworkTimings].CorrectionActive );
}

void GameSessionOnline::onRaceStopped() {
    // FUN_00423460
    pP2P->setCorrectionMode( 0 );
}

void GameSessionOnline::onPlayerJoined( const int32_t playerIndex ) {
    // FUN_00806d50
    if ( pMech != nullptr ) {
        pMech->onIncomingPlayer( playerIndex );
    }
}

void GameSessionOnline::onPlayerRemoving( const int32_t playerIndex ) {
    // FUN_00806d30
    if ( pMech != nullptr ) {
        pMech->onLeavingPlayerBegin( playerIndex );
    }
}

void GameSessionOnline::onPlayerRemoved( const int32_t playerIndex ) {
    // FUN_00806d10
    if ( pMech != nullptr ) {
        pMech->onLeavingPlayerEnd( playerIndex );
    }
}

void GameSessionOnline::onStartSignal( const int32_t /*gameMasterIndex*/ ) {
    // FUN_00806ce0
    GameParticipant *pLocal = getLocalParticipant();
    if ( bStateDeclared && pLocal != nullptr && !pLocal->isMaster() ) {
        bStateDeclared = false;
    }
}

bool GameSessionOnline::onGameModeAction( const int32_t senderIndex,
                                          edStore &message,
                                          edStore & /*reply*/ ) {
    // FUN_00807270
    if ( pMech == nullptr ||
         message.getStreamCRC() != edNetRPC::EGMechanics() ) {
        return false;
    }
    // FUN_00423470
    const int32_t type = message.readByte();
    switch ( type ) {
    case kRaceMessageSplit: {
        RaceSessionMessage split;
        split.Type = type;
        split.ID = message.readInteger();
        split.Step = message.readInteger();
        split.Time = message.readFloat();
        split.Lap = message.readInteger();
        pMech->onRaceMessage( senderIndex, split );
        return true;
    }
    case kRaceMessageVote:
    case kRaceMessageBackToLobby: {
        AiRaceMessage idMessage;
        idMessage.Type = type;
        idMessage.ID = int32_t( message.readUInteger() );
        pMech->onRaceMessage( senderIndex, idMessage );
        return true;
    }
    case 3:
    case 4:
    case 6: {
        RaceSessionMessage values;
        values.Type = type;
        values.ID = message.readInteger();
        values.Step = message.readInteger();
        values.Time = message.readFloat();
        pMech->onRaceMessage( senderIndex, values );
        return true;
    }
    case 5: {
        RaceSessionMessage values;
        values.Type = type;
        values.ID = int32_t( message.readUInteger() );
        values.Step = int32_t( message.readUInteger() );
        pMech->onRaceMessage( senderIndex, values );
        return true;
    }
    case 8: {
        RaceSessionMessage values;
        values.Type = type;
        values.ID = message.readInteger();
        values.Time = message.readFloat();
        pMech->onRaceMessage( senderIndex, values );
        return true;
    }
    case kRaceMessageMatrix: {
        RaceMatrixMessage values;
        values.Type = type;
        values.Value = message.readInteger();
        ReadMatrix( message, values.Matrix );
        pMech->onRaceMessage( senderIndex, values );
        return true;
    }
    case kRaceMessageFinishedNoReason:
    case kRaceMessageFinished: {
        RacePlayerFinishedMessage finished;
        finished.Type = type;
        ReadFinishedMessage( message, finished, type == kRaceMessageFinished );
        pMech->onRaceMessage( senderIndex, finished );
        return true;
    }
    default:
        return true;
    }
}

void GameSessionOnline::onSessionLost( const uint32_t /*gameID*/,
                                       const int32_t /*reason*/ ) {
    // FUN_00806e40
    gpEdNetGamespyManager->deleteSessionMultiChallenge();
    if ( pMech != nullptr ) {
        pMech->onSessionLost();
    }
}

void GetSessionLostMessage( const int32_t reason,
                            uint64_t &outHashcode,
                            uint32_t &outDatabase ) {
    // FUN_008527f0
    outDatabase = 0;
    switch ( reason ) {
    case 1:
        outHashcode = 0x3a7c1f2ull;
        break;
    case 3:
        outHashcode = 0x520674ull;
        outDatabase = 0xb;
        break;
    case 5:
        outHashcode = 0x335a31aull;
        break;
    case 6:
        outHashcode = 0x344e55aull;
        break;
    default:
        outHashcode = 0x354279aull;
        break;
    }
}
