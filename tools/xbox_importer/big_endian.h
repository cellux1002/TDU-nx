#pragma once

#include <cstdint>

inline uint16_t ReadBE16( const uint8_t *pData ) {
    return uint16_t( ( uint16_t( pData[0] ) << 8 ) | pData[1] );
}

inline uint32_t ReadBE32( const uint8_t *pData ) {
    return ( uint32_t( pData[0] ) << 24 ) | ( uint32_t( pData[1] ) << 16 ) |
           ( uint32_t( pData[2] ) << 8 ) | uint32_t( pData[3] );
}

inline uint16_t ReadLE16( const uint8_t *pData ) {
    return uint16_t( pData[0] | ( uint16_t( pData[1] ) << 8 ) );
}

inline uint32_t ReadLE32( const uint8_t *pData ) {
    return uint32_t( pData[0] ) | ( uint32_t( pData[1] ) << 8 ) |
           ( uint32_t( pData[2] ) << 16 ) | ( uint32_t( pData[3] ) << 24 );
}

inline void WriteLE32( uint8_t *pData, const uint32_t value ) {
    pData[0] = uint8_t( value );
    pData[1] = uint8_t( value >> 8 );
    pData[2] = uint8_t( value >> 16 );
    pData[3] = uint8_t( value >> 24 );
}

inline void SwapInPlace16( uint8_t *pData ) {
    const uint8_t first = pData[0];
    pData[0] = pData[1];
    pData[1] = first;
}

inline void SwapInPlace32( uint8_t *pData ) {
    const uint8_t first = pData[0];
    const uint8_t second = pData[1];
    pData[0] = pData[3];
    pData[1] = pData[2];
    pData[2] = second;
    pData[3] = first;
}
