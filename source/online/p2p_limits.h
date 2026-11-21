#pragma once

#include <cstdint>

static constexpr int32_t kP2PMaxPlayers = 32;
static constexpr int32_t kP2PRetailMaxPlayers = 16;

// Boot value: sizes the vehicle bank / CarState / avatar pools. 0 = retail
// pools; n = n visible players (the local one included).
extern int32_t gMaxVisiblePlayers;
// -max_visible_players overrides the profile setting
extern bool gbMaxVisiblePlayersFromCmdLine;

inline int32_t GetExtraVisiblePlayers() {
    return ( gMaxVisiblePlayers > 0 ) ? gMaxVisiblePlayers : 0;
}
