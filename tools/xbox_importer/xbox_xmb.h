#pragma once

#include <cstdint>
#include <string>
#include <vector>

bool ConvertXboxXMB( const uint8_t *pXbox,
                     size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError );
