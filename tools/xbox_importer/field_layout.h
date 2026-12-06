#pragma once

#include "big_endian.h"

#include <algorithm>
#include <string>

// Field layouts, one character per field: q = u64, d = u32, w = u16, b = u8.
// Whatever a layout does not cover is swapped as u32.
inline std::string Repeat( const std::string &pattern, const size_t count ) {
    std::string repeated;
    for ( size_t i = 0; i < count; i++ ) {
        repeated += pattern;
    }
    return repeated;
}

inline bool SwapFields( uint8_t *pData,
                        const size_t size,
                        const std::string &layout,
                        const bool bRepeat ) {
    size_t cursor = 0u;
    do {
        for ( const char field : layout ) {
            const size_t width = ( field == 'q' )   ? 8u
                                 : ( field == 'd' ) ? 4u
                                 : ( field == 'w' ) ? 2u
                                                    : 1u;
            if ( cursor + width > size ) {
                return bRepeat && cursor == size;
            }
            std::reverse( pData + cursor, pData + cursor + width );
            cursor += width;
        }
    } while ( bRepeat && cursor < size );

    if ( ( size - cursor ) % 4u != 0u ) {
        return false;
    }
    for ( ; cursor < size; cursor += 4u ) {
        SwapInPlace32( pData + cursor );
    }
    return true;
}
