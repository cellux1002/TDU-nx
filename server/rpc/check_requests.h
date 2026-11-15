#pragma once

#include <cstdint>

class Server;
class ActionService;
struct RPCCall;

enum class eCheckVerdict {
    CV_Passed,
    CV_Pending, // leave the write unanswered: the client resends it
    CV_Failed,
};

// Anti-cheat service
void RegisterCheckRequests( Server &server, ActionService &actions );
eCheckVerdict
RequestPhysCheck( Server &server, RPCCall &call, const int32_t expectedCarID );
