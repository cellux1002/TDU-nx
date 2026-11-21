#pragma once

// OpenTDU-specific RPCs
namespace OpenTDURPC {
    // Replaces the GameSpy GP login done by edNetGamespyManager
    static constexpr const char *kIdentityLogin =
        "OpenTDU::Identity::r_login(string nick,string email,string "
        "password,string cdkey,byte mode)";
    //   error: edNetGamespyManager::eError (0 = success)
    //   profile_id: account id, sent back to the server in r_login_pc
    static constexpr const char *kIdentityLoginReply =
        "OpenTDU::Identity::a_login(byte error,uint profile_id)";

    // Replace the GameSpy GP buddy list. Profile ids are account ids.
    //   error: edNetFriends::eRequestError
    static constexpr const char *kFriendsRequest =
        "OpenTDU::Friends::r_request(uint target_profile_id)";
    static constexpr const char *kFriendsRequestReply =
        "OpenTDU::Friends::a_request(byte error)";
    static constexpr const char *kFriendsAnswer =
        "OpenTDU::Friends::r_answer(uint from_profile_id,byte accept)";
    static constexpr const char *kFriendsAnswerReply =
        "OpenTDU::Friends::a_answer(byte error)";
    static constexpr const char *kFriendsList = "OpenTDU::Friends::r_list()";
    static constexpr const char *kFriendsListReply =
        "OpenTDU::Friends::a_list(uint count,{uint profile_id,string nick})";
    // Server pushes (unreliable, from the core endpoint)
    static constexpr const char *kFriendRequestEvent =
        "OpenTDU::Friends::e_request(uint from_profile_id)";
    // The list changed: the client sends r_list again
    static constexpr const char *kFriendsChangedEvent =
        "OpenTDU::Friends::e_changed()";
} // namespace OpenTDURPC
