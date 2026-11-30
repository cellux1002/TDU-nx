#include "shared.h"
#include "gps_tracker_requests.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"

using namespace edNetGPSTracker;

GPSTrackerService::GPSTrackerService( Server &server, ActionService &actions )
    : server( server ), actions( actions ), presences() {}

void GPSTrackerService::registerRequests() {
    actions.registerRPC(
        edNetRPC::EUpdateUser(), "coreresquests::e_update_user",
        [this]( RPCCall &call ) { return onUpdateUser( call ); } );
    actions.registerRPC(
        edNetRPC::RTrackUsers(), "gpstracker::r_track_users",
        [this]( RPCCall &call ) { return onTrackUsers( call ); } );
    actions.registerRPC(
        edNetRPC::RGetDensityMapByLevelEx2Plus(),
        "gpstracker::r_get_density_map_by_level_ex2_plus",
        [this]( RPCCall &call ) { return onDensityMap( call ); } );
}

void GPSTrackerService::tick() {
    const uint64_t now = server.getTimeMs();
    for ( auto it = presences.begin(); it != presences.end(); ) {
        if ( now - it->second.LastSeenMs > kPresenceTimeoutMs ) {
            OTDU_LOG_INFO( "Presence of user %u (%s) expired\n", it->first,
                           it->second.Infos.Gamertag );
            it = presences.erase( it );
            continue;
        }
        ++it;
    }
}

bool GPSTrackerService::onUpdateUser( RPCCall &call ) {
    UpdateUserEvent event;
    if ( !event.parse( call.Request ) ) {
        return false;
    }
    // The account is authoritative once the identity login is done.
    if ( call.Session.AccountID != 0u ) {
        event.UserID = call.Session.AccountID;
    }
    if ( event.UserID == 0u || event.UserID == 0xffffffffu ) {
        return false;
    }

    if ( presences.find( event.UserID ) == presences.end() ) {
        OTDU_LOG_INFO( "Presence of user %u (%s) at (%.0f, %.0f), game %u\n",
                       event.UserID, event.Gamertag, event.X, event.Z,
                       event.GameID );
    }
    Presence &presence = presences[event.UserID];
    presence.Infos = event;
    presence.LastSeenMs = server.getTimeMs();
    return false;
}

bool GPSTrackerService::onTrackUsers( RPCCall &call ) {
    TrackUsersRequest request;
    if ( !request.parse( call.Request ) ) {
        return false;
    }
    const uint32_t requesterID = ( call.Session.AccountID != 0u )
                                     ? call.Session.AccountID
                                     : request.UserID;

    struct Candidate {
        const Presence *pPresence;
        float DistanceSq;
    };
    std::vector<Candidate> candidates;
    for ( const auto &entry : presences ) {
        if ( entry.first == requesterID ) {
            continue;
        }
        const UpdateUserEvent &infos = entry.second.Infos;
        const float dx = infos.X - request.X;
        const float dz = infos.Z - request.Z;
        candidates.push_back( { &entry.second, dx * dx + dz * dz } );
    }
    std::sort( candidates.begin(), candidates.end(),
               []( const Candidate &a, const Candidate &b ) {
                   return a.DistanceSq < b.DistanceSq;
               } );

    const size_t numUsers = std::min<size_t>(
        candidates.size(),
        std::min<uint32_t>( request.NumUsers, kMaxTrackUsers ) );
    TrackUsersReply reply;
    uint32_t numFriendsListed = 0u;
    for ( size_t i = 0; i < numUsers; i++ ) {
        const UpdateUserEvent &infos = candidates[i].pPresence->Infos;
        TrackUser user;
        strncpy( user.Name, infos.Gamertag, kTrackUserNameLength - 1 );
        // e_update_user carries no height: the client projects onto the
        // road network in XZ
        user.X = infos.X;
        user.Y = 0.0f;
        user.Z = infos.Z;
        user.GameID = infos.GameID;
        user.NatType = infos.NatType;
        user.CarID = ( infos.CarType == 0xffffffffu )
                         ? 0xffffu
                         : ( infos.CarType & 0xffffu );
        user.Level = infos.Level;
        user.UserID = int32_t( infos.UserID );
        user.XUID = infos.XUID;
        user.bFriend =
            std::find( request.FriendIDs.begin(), request.FriendIDs.end(),
                       infos.UserID ) != request.FriendIDs.end();
        user.bSameClub = request.TeamID != 0u && infos.TeamID == request.TeamID;
        numFriendsListed += user.bFriend ? 1u : 0u;
        reply.Users.push_back( user );
    }
    OTDU_LOG_DEBUG( "r_track_users from user %u: %zu friend id(s), %zu "
                    "user(s) listed, %u friend(s)\n",
                    request.UserID, request.FriendIDs.size(),
                    reply.Users.size(), numFriendsListed );

    edStore message;
    reply.write( message );
    actions.sendUnreliable( call.Session, call.Endpoint, message );
    return false;
}

bool GPSTrackerService::onDensityMap( RPCCall &call ) {
    DensityMapRequest request;
    if ( !request.parse( call.Request ) ) {
        return false;
    }

    constexpr int32_t kNumColumns = kDensityMapCellsX;
    constexpr int32_t kNumRows = kDensityMapCellsY;
    constexpr float kWorldWidth = 67584.0f;  // numAreas * numSectors * 0x300
    constexpr float kWorldHeight = 55296.0f; // numSubAreas * numSubSectors
    constexpr float kCellWidth = kWorldWidth / float( kNumColumns );
    constexpr float kCellHeight = kWorldHeight / float( kNumRows );

    uint32_t counts[kDensityMapSize] = {};
    uint32_t maxCount = 0u;
    for ( const auto &entry : presences ) {
        const UpdateUserEvent &infos = entry.second.Infos;
        if ( infos.CarCategory != ~0ull &&
             ( infos.CarCategory & request.FilterSubcat ) == 0u ) {
            continue;
        }
        const int32_t column = int32_t( std::floor( infos.X / kCellWidth ) );
        const int32_t row = int32_t( std::floor( infos.Z / kCellHeight ) );
        if ( column < 0 || column >= kNumColumns || row < 0 ||
             row >= kNumRows ) {
            continue;
        }
        uint32_t &count = counts[column * kNumRows + row];
        count++;
        maxCount = std::max( maxCount, count );
    }

    DensityMapReply reply;
    reply.NumPlayers = uint32_t( presences.size() );
    for ( uint32_t i = 0; i < kDensityMapSize && maxCount != 0u; i++ ) {
        reply.Map[i] =
            uint8_t( ( counts[i] * 255u + maxCount - 1u ) / maxCount );
    }

    edStore message;
    reply.write( message );
    actions.sendUnreliable( call.Session, call.Endpoint, message );
    return false;
}
