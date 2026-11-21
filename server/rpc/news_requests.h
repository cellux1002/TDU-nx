#pragma once

class Server;
class ActionService;

namespace NewsRequests {
    // OpenTDU-only, registered with -debug_rpcs (opentdu_netprobe -news):
    // edNetNews::Entry, target user, target team, language code
    static constexpr const char *kDebugPostNews =
        "OpenTDU::r_debug_post_news(object entry,uint target_user,uint "
        "target_team,ushort language)";
    static constexpr const char *kDebugPostNewsReply =
        "OpenTDU::a_debug_post_news(uint news_id)";

    static constexpr uint32_t kMaxNewsPerReply = 32u;
    static constexpr uint32_t kMaxNotifyObjectSize = 0x800u;
} // namespace NewsRequests

struct ClientSession;

void SendLoginNewsBroadcasts( Server &server, ClientSession &session );
void PostStartupNews( Server &server );
void RegisterNewsRequests( Server &server, ActionService &actions );
