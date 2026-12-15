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

#include <HuffmanVLC.h>

namespace BinkCommon
{

// Fast path: peek 16 bits, look up (symbol, length) in the LUT.
// Code bits are read LSB-first, so the code value in the table is bit-reversed
// relative to how it appears in the bit stream; VLC_InitTable publishes the
// LUT entries at the bit-reversed index, meaning the LUT index must be the
// raw peeked 16-bit value.
uint8_t VLC_GetCodeBits( BitReader& bits, VLCtable& table )
{
	// peek 16 bits without consuming
	const uint32_t peek = bits.PeekBits( 16 );

	if( !table.lut.empty() )
	{
		const uint16_t entry = table.lut[peek & 0xffffu];
		const uint32_t len = entry & 0xffu;
		if( len != 0 )
		{
			bits.SkipBits( len );
			return static_cast<uint8_t>( entry >> 8 );
		}
	}

	// Fallback slow path (codes > 16 bits, or empty table).
	uint8_t codeBits = 0;

	for( uint32_t i = 0; i < table.lengthArrays.size(); i++ )
	{
		uint8_t theBit = bits.GetBit() << i;
		codeBits |= theBit;

		for( uint32_t j = 0; j < table.lengthArrays[i].size(); j++ )
		{
			if( codeBits == table.lengthArrays[i][j].code )
			{
				return table.lengthArrays[i][j].symbol;
			}
		}
	}

	return 0;
}

void VLC_InitTable( VLCtable& table, uint32_t maxLength, uint32_t size, const uint8_t* lengths, const uint8_t* bits )
{
	table.maxLength = maxLength;
	table.lengthArrays.assign( maxLength, std::vector<VLC>() );

	for( uint32_t i = 0; i < size; i++ )
	{
		VLC newCode;
		newCode.symbol = static_cast<uint8_t>( i );
		newCode.code   = bits[i];

		uint8_t codeLength = lengths[i];

		table.lengthArrays[codeLength - 1].push_back( newCode );
	}

	// Build the 16-bit LUT. For every code of length <= 16, fill all 16-bit
	// peek values whose low `len` bits equal `code`.
	const int kLutBits = 16;
	const uint32_t kLutSize = 1u << kLutBits;
	table.lut.assign( kLutSize, 0 );

	for( uint32_t i = 0; i < size; i++ )
	{
		const uint32_t len = lengths[i];
		if( len == 0 || len > kLutBits )
		{
			continue;
		}

		const uint32_t code = bits[i];
		const uint32_t shift = kLutBits - len;
		const uint32_t base = code;
		const uint32_t step = 1u << len;
		const uint16_t entry = static_cast<uint16_t>( ( static_cast<uint16_t>( i ) << 8 ) | len );

		for( uint32_t idx = base; idx < kLutSize; idx += step )
		{
			table.lut[idx] = entry;
		}
	}
}

uint32_t VLC_GetSize( VLCtable& table )
{
	return static_cast<uint32_t>( table.lengthArrays.size() );
}

} // close namespace BinkCommon
