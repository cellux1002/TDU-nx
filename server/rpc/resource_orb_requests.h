#pragma once

class Server;
class ActionService;

#include <string>
#include <vector>

class edNetConfig;

void RegisterResourceORBRequests( Server &server, ActionService &actions );

// The netconfig.xml the server serves (defaults + -netconfig + -relay)
edNetConfig LoadServerNetConfig( const Server &server );

// Stored uploads, keyed like r_open_file (facility, user id, file name)
bool ReadStoredFile( const Server &server,
                     const uint8_t facility,
                     const uint32_t userID,
                     const std::string &fileName,
                     std::vector<uint8_t> &outData );
bool DeleteStoredFile( const Server &server,
                       const uint8_t facility,
                       const uint32_t userID,
                       const std::string &fileName );
