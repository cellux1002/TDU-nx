#pragma once

#include "online/net/ed_net_socket.h"

struct ServerConfig {
    uint16_t ProxyPort = 8889;
    std::string BindAddress = "0.0.0.0";
    std::string PublicAddress = "127.0.0.1";
    bool bVerbose = false;
    std::string DatabasePath = "opentdu_server.db";
    // ednetresourceorb uploads (<dir>/<facility>/<user id>/<file name>)
    std::string FileStorePath = "opentdu_files";
    std::string NetConfigPath;
    std::string SpotTablePath = "opentdu_data/levels/Hawai/spot_table.bin";
    // Unknown nicks are registered on their first login (otherwise the client
    // goes through the retail "create account" flow).
    bool bAutoRegister = true;
    // Registers the OpenTDU::r_debug_* RPCs used by opentdu_netprobe.
    bool bDebugRPCs = false;
    // Simulated network conditions on outgoing datagrams (testing only).
    float SimulatedLoss = 0.0f;
    float SimulatedDuplication = 0.0f;
    // Leaderboard writes are held until the writer passed a Check::
    // r_check_phys against the reference table (rejected on a mismatch).
    bool bForcePhysCheck = false;
    std::string CheckReferencePath = "opentdu_data/check_reference.bin";
    // Car data for the eBay filters (asset extractor, edNetCarTable)
    std::string CarTablePath = "opentdu_data/car_table.txt";
    // -news_post "<title>|<text>" (repeatable): news for everyone, posted at
    // startup
    std::vector<std::string> NewsPosts;
    // -news_broadcast "<text>" (repeatable): News::e_notifynews popup sent to
    // every client when it logs in
    std::vector<std::string> NewsBroadcasts;
    // eBay listing life in seconds (0 = the duration the client sends)
    uint32_t EbayListingLife = 0u;
    // Members per club: the member list is one 0x578 nested object on the
    // client, ~20 records fit (-club_member_cap)
    uint32_t TeamMemberCap = 20u;
    // P2P relay (netconfig P2P_RELAY_MODE): 0 = off (retail direct P2P),
    // 1 = all peer traffic through the server, 2 = only unreachable pairs.
    // Default 2: pairs that can reach each other skip the relay hop (the probe
    // bots still relay, they pick their own mode).
    int32_t RelayMode = 2;
    // Forwarded bytes per second per client (excess frames are dropped).
    uint32_t RelayRateLimit = 128u * 1024u;
    // Clients whose build number ("OpenTDU vX.Y.<build> <hash>") is below this
    // are rejected at the proxy HELLO and sent to UpdateURL (0 = accept all).
    uint32_t MinClientBuild = 0u;
    std::string UpdateURL =
        "https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/"
        "releases";
};

class ProxyService;
struct ClientSession;
class Database;
class SessionMasterService;
class GPSTrackerService;
class ReplayStreamService;

class Server {
public:
    explicit Server( const ServerConfig &config );
    ~Server();

    bool initialize();
    bool tick();
    void terminate();

    inline const ServerConfig &getConfig() const { return config; }
    inline edNetSocket &getSocket() { return socket; }
    inline Database &getDatabase() { return *pDatabase; }
    inline const edNetAddress &getPublicAddress() const {
        return publicAddress;
    }
    // OTDU: the TEAM service gets its own (virtual) endpoint so its RPC ids
    // can be told from the colliding Database ones. Port 1 is never a client
    // port; the proxy carries the endpoint in every frame.
    static constexpr uint16_t kTeamServicePort = 1u;
    inline edNetAddress getTeamServiceAddress() const {
        edNetAddress address = publicAddress;
        address.Port = kTeamServicePort;
        return address;
    }

    // Milliseconds since the server started.
    uint64_t getTimeMs() const;

    inline ProxyService &getProxyService() { return *pProxyService; }
    // Called by ProxyService before a client session is dropped.
    void onClientSessionClosed( const ClientSession &session );

private:
    ServerConfig config;
    edNetSocket socket;
    edNetAddress publicAddress;
    std::unique_ptr<Database> pDatabase;
    std::unique_ptr<ProxyService> pProxyService;
    std::unique_ptr<SessionMasterService> pSessionMaster;
    std::unique_ptr<GPSTrackerService> pGPSTracker;
    std::unique_ptr<ReplayStreamService> pReplayStreams;
    std::chrono::steady_clock::time_point startTime;
};
