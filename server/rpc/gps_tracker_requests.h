#pragma once

#include <map>

#include "online/net/ed_net_gps_tracker.h"

class Server;
class ActionService;
struct ClientSession;
struct RPCCall;

// UserMap (coreresquests::e_update_user) and GPSTracker (r_track_users,
// r_get_density_map_by_level_ex2_plus)
class GPSTrackerService {
public:
    // Clients refresh every USERMAP_REFRESH_DT (10 s); drop a player after
    // three missed updates
    static constexpr uint64_t kPresenceTimeoutMs = 30000ull;

public:
    GPSTrackerService( Server &server, ActionService &actions );

    void registerRequests();
    void tick();

private:
    struct Presence {
        edNetGPSTracker::UpdateUserEvent Infos;
        uint64_t LastSeenMs = 0ull;
    };

private:
    Server &server;
    ActionService &actions;
    std::map<uint32_t, Presence> presences;

private:
    bool onUpdateUser( RPCCall &call );
    bool onTrackUsers( RPCCall &call );
    bool onDensityMap( RPCCall &call );
};
