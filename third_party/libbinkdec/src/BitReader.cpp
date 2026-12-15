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
      bytesRead( 0 ),
      file( &file ),
      cache( 0 ),
      nCachedBits( 0 ),
      bOverrun( false )
{
	Refill();
}

BitReader::~BitReader()
{
}

void BitReader::Refill()
{
	// Pull whole bytes into the cache above the cached bits. Valid for any
	// nCachedBits because the cached bits live in the low positions (next bit
	// at bit 0), so a new byte appended at bit nCachedBits preserves order.
	if( bOverrun || bytesRead >= totalSize )
	{
		return;
	}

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
	uint32_t avail = totalSize - bytesRead;
	if( addBytes > avail )
	{
		addBytes = avail;
	}
	if( addBytes == 0 )
	{
		return;
	}

	uint8_t tmp[8];
	int32_t got = file->ReadBytes( tmp, addBytes );
	if( got <= 0 )
	{
		bOverrun = true;
		return;
	}
	bytesRead += static_cast<uint32_t>( got );

	for( int32_t i = 0; i < got; i++ )
	{
		cache |= static_cast<uint64_t>( tmp[i] ) << nCachedBits;
		nCachedBits += 8;
	}
}

uint32_t BitReader::GetSize()
{
	return totalSize * 8;
}

uint32_t BitReader::GetPosition()
{
	// Number of bits consumed so far.
	return currentOffset;
}

uint32_t BitReader::GetBit()
{
	return GetBits( 1 );
}

uint32_t BitReader::PeekBits( uint32_t n )
{
	if( n == 0 )
	{
		return 0;
	}

	while( nCachedBits < n && !bOverrun && bytesRead < totalSize )
	{
		const uint32_t before = nCachedBits;
		Refill();
		if( nCachedBits == before )
		{
			break;
		}
	}

	if( nCachedBits == 0 )
	{
		return 0;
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
		if( nCachedBits == 0 )
		{
			if( bOverrun || bytesRead >= totalSize )
			{
				// Out of data: return zeros rather than overrun the buffer.
				return ret;
			}
			Refill();
			if( nCachedBits == 0 )
			{
				return ret;
			}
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

void BitReader::SkipBits( uint32_t n )
{
	GetBits( n );
}

} // close namespace BinkCommon
