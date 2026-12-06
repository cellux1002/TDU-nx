#pragma once

#include <cstdint>
#include <string>
#include <vector>

// V2.5 to V2.8
bool ConvertXboxVMF( const uint8_t *pXbox,
                     size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError );
