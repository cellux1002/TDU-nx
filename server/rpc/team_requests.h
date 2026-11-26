#pragma once

class Server;
class ActionService;

namespace TeamRequests {
    static constexpr uint32_t kMaxFriendTeams = 10u;
} // namespace TeamRequests

// coreresquests::team_* / club_* (clubs)
void RegisterTeamRequests( Server &server, ActionService &actions );
// Stats::r_stats_* club rankings (default endpoint)
void RegisterClubStatsRequests( Server &server, ActionService &actions );
