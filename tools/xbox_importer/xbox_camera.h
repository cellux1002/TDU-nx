#pragma once

#include <cstdint>
#include <string>
#include <vector>

// DataBase/Cameras.bin (GSCamera::loadCameraDB / CameraVehicle::load)
bool ConvertXboxCameraDB( const uint8_t *pXbox,
                          size_t size,
                          std::vector<uint8_t> &outPC,
                          std::string &outError );
