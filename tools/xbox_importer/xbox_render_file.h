#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Xbox 360 -> PC conversion of the Eden render files whose layout is shared by
// both platforms (only the endianness differs): .3DD scenes and .2DM
// materials.
bool ConvertXbox3DD( const uint8_t *pXbox,
                     size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError );
bool ConvertXbox2DM( const uint8_t *pXbox,
                     size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError );

// .3DG geometry: the Xbox stores half precision UVs/normals and strips joined
// with restart indices; PC wants float UVs, 10:10:10 normals and degenerate
// triangles. Section sizes change, so every relocated pointer is remapped.
bool ConvertXbox3DG( const uint8_t *pXbox,
                     size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError );
