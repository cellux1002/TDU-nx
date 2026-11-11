#include "shared.h"
#include "ai_fsm.h"

#include "core/ed_store.h"

AiFsm::AiFsm()
    : currentState( 0 ),
      nextState( 0 ),
      bTransitionPending( false ),
      stateStack{ 0, 0, 0, 0 },
      stackSize( 0 ) {}

void AiFsm::restart( const int32_t state ) {
    // FUN_00407f90
    currentState = state;
    bTransitionPending = false;
    nextState = 0;
    stackSize = 0;
    process( FE_Enter );
}

void AiFsm::process( const int32_t event ) {
    // FUN_00407fb0
    handle( event, currentState );
    for ( int32_t i = kMaxChainedTransitions; bTransitionPending && i > 0;
          i-- ) {
        bTransitionPending = false;
        handle( FE_Exit, currentState );
        currentState = nextState;
        handle( FE_Enter, currentState );
    }
}

void AiFsm::netWriteState( edStore &store ) const {
    // FUN_0040a800
    static constexpr uint32_t kMessageCapacity = 0x400;
    static constexpr uint8_t kTransitionBit = 0x80;

    const uint32_t size = uint32_t( stackSize ) + 3u;
    const uint32_t available = kMessageCapacity - store.getReadCursor();
    if ( size > available ) {
        if ( available >= 1u ) {
            store.writeByte( 0 );
        }
        return;
    }
    store.writeByte( uint8_t( currentState + 1 ) );
    store.writeByte( uint8_t( nextState ) );
    store.writeByte( uint8_t( stackSize & 0x7f ) |
                     ( bTransitionPending ? kTransitionBit : 0 ) );
    for ( int32_t i = 0; i < stackSize; i++ ) {
        store.writeByte( uint8_t( stateStack[i] ) );
    }
}

void AiFsm::netReadState( edStore &store ) {
    // FUN_0040a870
    static constexpr uint8_t kTransitionBit = 0x80;

    const uint8_t state = store.readByte();
    if ( state == 0 ) {
        return;
    }
    currentState = int32_t( state ) - 1;
    nextState = store.readByte();
    const uint8_t packed = store.readByte();
    stackSize = packed & 0x7f;
    bTransitionPending = ( packed & kTransitionBit ) != 0;
    for ( int32_t i = 0; i < stackSize; i++ ) {
        const uint8_t value = store.readByte();
        if ( i < kMaxStackSize ) {
            stateStack[i] = value;
        }
    }
    stackSize = std::min( stackSize, kMaxStackSize );
}
