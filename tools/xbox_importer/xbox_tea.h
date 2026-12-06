#pragma once

#include "big_endian.h"

#include "core/crypto/tea.h"

// kTEAKeysBank (source/filesystem/bank.cpp, FUN_006dde40)
static constexpr uint32_t kTEAKeysBank[4] = { 0x4FE23C4A, 0x80BAC211,
                                              0x6917BD3A, 0xF0528EBD };

// Bank::DecryptTEA: every block is XORed with the decryption of the block that
// follows it; the last one is the seed and stays as it is.
inline void XorWithNextBlock( uint8_t *pData, const uint32_t block ) {
    const uint32_t nextBlock[2] = {
        ReadLE32( pData + ( block + 1u ) * 8u ),
        ReadLE32( pData + ( block + 1u ) * 8u + 4u ) };
    uint32_t pad[2] = {};
    TestDriveTEADecrypt( pad, nextBlock, kTEAKeysBank );

    WriteLE32( pData + block * 8u, ReadLE32( pData + block * 8u ) ^ pad[0] );
    WriteLE32( pData + block * 8u + 4u,
               ReadLE32( pData + block * 8u + 4u ) ^ pad[1] );
}

inline void DecryptBankTEA( uint8_t *pData, const uint32_t size ) {
    const uint32_t numBlocks = size >> 3;
    for ( uint32_t i = 0; i + 1u < numBlocks; i++ ) {
        XorWithNextBlock( pData, i );
    }
}

inline void EncryptBankTEA( uint8_t *pData, const uint32_t size ) {
    const uint32_t numBlocks = size >> 3;
    for ( uint32_t i = numBlocks; i > 1u; i-- ) {
        XorWithNextBlock( pData, i - 2u );
    }
}
