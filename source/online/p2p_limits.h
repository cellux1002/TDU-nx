#pragma once

#include <cstdint>

static constexpr int32_t kP2PMaxPlayers = 32;
static constexpr int32_t kP2PRetailMaxPlayers = 16;

extern int32_t gMaxVisiblePlayers;

inline int32_t GetExtraVisiblePlayers() {
    return ( gMaxVisiblePlayers > 0 ) ? gMaxVisiblePlayers : 0;
}
