#pragma once

#include <cstdint>

class Server;
class ActionService;

namespace CustomChallengeRequests {
    static constexpr uint8_t kFileFacility = 1u;
} // namespace CustomChallengeRequests

// Database::*custom_challenge* (drive-in)
void RegisterCustomChallengeRequests( Server &server, ActionService &actions );
