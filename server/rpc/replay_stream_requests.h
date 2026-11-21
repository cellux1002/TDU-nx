#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "online/net/ed_net_socket.h"

class Server;
class ActionService;
struct ClientSession;
struct RPCCall;

// coreresquests::*_replay_stream + r_getnext_resource
class ReplayStreamService {
public:
    // Appended stores kept per stream
    static constexpr uint32_t kMaxStreamBytes = 4u * 1024u * 1024u;
    static constexpr uint32_t kResourceRevision = 1u;
    static constexpr const char *kStreamStateSignature =
        "OpenTDU::ReplayStreamState(uint stream_id,uint num_members,uint "
        "num_appends,uint num_bytes)";

public:
    ReplayStreamService( Server &server, ActionService &actions );

    void registerRequests();
    void onClientClosed( const ClientSession &client );

private:
    struct Stream {
        uint32_t ID = 0u;
        std::string Name;
        uint32_t CreatorSessionID = 0u;
        edNetAddress Owner;
        std::set<uint32_t> MemberSessionIDs;
        std::vector<std::vector<uint8_t>> Appends;
        uint32_t NumBytes = 0u;
        uint32_t NumAppends = 0u;
        uint32_t NumDropped = 0u;
    };

private:
    Server &server;
    ActionService &actions;
    std::map<uint32_t, Stream> streams;

private:
    bool onCreate( RPCCall &call );
    bool onOpen( RPCCall &call );
    bool onAppend( RPCCall &call, const bool bReliable );
    bool onClose( RPCCall &call );
    bool onOpenViewer( RPCCall &call );
    bool onGetNextResource( RPCCall &call );
    void dropStream( std::map<uint32_t, Stream>::iterator it,
                     const char *pReason );
};
