/*
 * libbinkdec - decode Bink video and audio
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

#include <assert.h>
#include <string.h>
#include "BitReader.h"

namespace BinkCommon
{

BitReader::BitReader( BinkCommon::FileStream& file, uint32_t size )
    : totalSize( size ),
      currentOffset( 0 ),
      bytePos( 0 ),
      bytesRead( 0 ),
      data( nullptr ),
      dataSize( 0 ),
      cache( 0 ),
      nCachedBits( 0 )
{
	data = new uint8_t[size];
	if( data != nullptr )
	{
		const int32_t got = file.ReadBytes( data, size );
		dataSize = ( got > 0 ) ? static_cast<uint32_t>( got ) : 0u;
	}
	Refill();
}

BitReader::~BitReader()
{
	delete[] data;
	data = nullptr;
}

void BitReader::Refill()
{
	// Append whole bytes from `data` above the cached bits. Valid for any
	// nCachedBits because the cached bits live in the low positions (next bit
	// at bit 0).
	uint32_t space = 64 - nCachedBits;
	uint32_t addBytes = space / 8;
	if( addBytes == 0 )
	{
		return;
	}
	if( addBytes > 8 )
	{
		addBytes = 8;
	}
	uint32_t avail = ( bytePos < dataSize ) ? ( dataSize - bytePos ) : 0;
	if( addBytes > avail )
	{
		addBytes = avail;
	}
	if( addBytes == 0 )
	{
		return;
	}

	const uint8_t *p = data + bytePos;
	for( uint32_t i = 0; i < addBytes; i++ )
	{
		cache |= static_cast<uint64_t>( p[i] ) << nCachedBits;
		nCachedBits += 8;
	}
	bytePos += addBytes;
	bytesRead += addBytes;
}

uint32_t BitReader::PeekBits( uint32_t n )
{
	if( n == 0 )
	{
		return 0;
	}

	while( nCachedBits < n && bytePos < dataSize )
	{
		const uint32_t before = nCachedBits;
		Refill();
		if( nCachedBits == before )
		{
			break;
		}
	}

	const uint32_t take = ( n < nCachedBits ) ? n : nCachedBits;
	const uint64_t mask = ( take >= 64 ) ? ~0ull : ( ( 1ull << take ) - 1ull );
	return static_cast<uint32_t>( cache & mask );
}

uint32_t BitReader::GetBits( uint32_t n )
{
	if( n == 0 )
	{
		return 0;
	}

	uint32_t ret = 0;
	uint32_t bitsTodo = n;

	while( bitsTodo > 0 )
	{
		if( nCachedBits < bitsTodo )
		{
			if( nCachedBits < 32 )
			{
				Refill();
			}
		}
		if( nCachedBits == 0 )
		{
			// Out of data: return what we have (zeros fill the rest).
			return ret;
		}

		uint32_t take = ( bitsTodo < nCachedBits ) ? bitsTodo : nCachedBits;
		uint64_t mask = ( take >= 64 ) ? ~0ull : ( ( 1ull << take ) - 1ull );
		ret |= static_cast<uint32_t>( ( cache & mask ) << ( n - bitsTodo ) );

		cache >>= take;
		nCachedBits -= take;
		currentOffset += take;
		bitsTodo -= take;
	}

	return ret;
}

} // close namespace BinkCommon
