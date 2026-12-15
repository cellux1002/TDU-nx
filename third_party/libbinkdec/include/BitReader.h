/*
 * libbinkdec - Bink video decoder
 * Copyright (C) 2011 Barry Duncan
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#ifndef _BinkBitReader_h_
#define _BinkBitReader_h_

#include <stdint.h>
#include "FileStream.h"

namespace BinkCommon
{

// Reads a whole packet into memory once (a single ReadBytes call), then
// serves bits from a 64-bit register cache. Keeps the original LSB-first bit
// ordering.
class BitReader
{
public:
	BitReader( BinkCommon::FileStream& file, uint32_t size );
	~BitReader();

	uint32_t GetBit() { return GetBits( 1 ); }
	uint32_t GetBits( uint32_t n );
	void SkipBits( uint32_t n ) { GetBits( n ); }

	// Return the next `n` bits (LSB first) without consuming them.
	uint32_t PeekBits( uint32_t n );

	uint32_t GetSize() { return totalSize * 8; }
	uint32_t GetPosition() { return currentOffset; }

private:
	uint32_t totalSize;
	uint32_t currentOffset; // bits consumed so far
	uint32_t bytePos;       // next byte to load from `data`
	uint32_t bytesRead;     // bytes loaded into the cache

	uint8_t *data;          // owned copy of the packet
	uint32_t dataSize;

	uint64_t cache;         // cached bits, LSB is next bit to be read
	uint32_t nCachedBits;   // number of valid bits in cache

	void Refill();
};

} // close namespace BinkCommon

#endif
