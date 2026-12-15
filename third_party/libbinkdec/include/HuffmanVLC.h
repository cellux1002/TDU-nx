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

#ifndef _BinkHuffmanVLC_h_
#define _BinkHuffmanVLC_h_

#include <stdint.h>
#include "BitReader.h"
#include <vector>

namespace BinkCommon
{

struct VLC
{
	uint8_t symbol;
	uint8_t code;
};

// Fast Huffman decode: 16-bit lookup (symbol + code length) with the
// original length-array as fallback for codes longer than 16 bits.
struct VLCTable
{
	// LUT indexed by the next 16 bits (LSB first = code bits in order).
	// Each entry stores the symbol in the high byte and the code length in
	// the low byte; 0 length = not found (fall back to slow path).
	std::vector<uint16_t> lut; // 65536 entries
	std::vector<std::vector<VLC> > lengthArrays;
	uint32_t maxLength = 0;
};

typedef VLCTable VLCtable;

uint8_t  VLC_GetCodeBits( BinkCommon::BitReader& bits, VLCtable& table );
void     VLC_InitTable( VLCtable& table, uint32_t maxLength, uint32_t size, const uint8_t* lengths, const uint8_t* bits );
uint32_t VLC_GetSize( VLCtable& table );

} // close namespace BinkCommon

#endif
