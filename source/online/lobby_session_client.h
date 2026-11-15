#pragma once

#include "online/net/ed_net_session_master.h"

class MngLobby;

// Challenge session create / browse / join
class LobbySessionClient {
public:
    static constexpr int32_t kMaxListedGames = 10;
    static constexpr uint32_t kJoinTimeoutMs = 30000u;

    using Row = edNetSessionMaster::SearchReply::Row;

public:
    inline bool isBusy() const { return bBusy; }
    inline const std::vector<Row> &getRows() const { return rows; }

    bool create( const edNetSessionTDU &desc );
    bool enumerate( const char *pName, MngLobby *pList, const int32_t maxRows );
    bool join( const Row &row, const int32_t visibleIndex );
    bool leave();
    void poll();

public:
    bool bBusy = false;                                  // +0x04
    bool bJoinPending = false;                           // +0x05
    bool bCreatePending = false;                         // +0x06
    bool bEnumeratePending = false;                      // +0x07
    bool bJoined = false;                                // +0x08
    int32_t maxRows = 0;                                 // +0x0c
    char pName[edNetSessionTDU::kStringLength + 1] = {}; // +0x10
    MngLobby *pList = nullptr;   // +0x634 (games list listener)
    MngLobby *pLobby = nullptr;  // +0x638
    uint32_t joinStartTick = 0u; // +0x63c

private:
    std::vector<Row> rows;
};
