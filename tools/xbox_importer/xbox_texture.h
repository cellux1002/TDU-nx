#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

enum class eTextureUploadPolicy {
    // Car banks: created on first bind (Texture::Type = bits per pixel)
    TUP_Lazy,
    // Front-end banks: created when the bank is parsed (Type & 3 != 0)
    TUP_Eager,
};

struct TextureConversionContext {
    eTextureUploadPolicy Policy = eTextureUploadPolicy::TUP_Lazy;

    // Texture hashcode -> Texture::Type of the same texture in the PC copy
    // of this bank, when there is one.
    std::map<uint64_t, uint8_t> PCTypes;
};

// Converts an Xbox 360 .2DB render file (big endian, Xenos tiled texels with
// a packed mip tail) to the PC layout (little endian, linear mip chain).
bool ConvertXbox2DB( const uint8_t *pXbox,
                     size_t size,
                     const TextureConversionContext &context,
                     std::vector<uint8_t> &outPC,
                     std::string &outError );

// Texture::Type of every texture in a little endian (PC) .2DB.
void CollectPCTextureTypes( const uint8_t *pPC,
                            size_t size,
                            std::map<uint64_t, uint8_t> &outTypes );
