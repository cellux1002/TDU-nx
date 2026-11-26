#pragma once

#include "game/living/flash_ranking_table.h"
#include "game/mng_base.h"
#include "game/scenaric/parameters/game_parameter.h"

#include "flash_list_club.h"
#include "online/net/ed_net_session_master.h"

class FlashPlayer;
class GMClub;
class MngClub;
class MngFlash;
struct SpotMap;

// Club game session
struct ClubGameEntry {
    static constexpr int32_t kMaxPlayers = 16;

    int32_t ResultIndex = 0;   // +0x308
    edNetSessionTDU Session;   // +0x8
    bool bIntraClub = false;   // +0x2e3
    uint32_t OwnerClubID = 0u; // +0x44c

    uint32_t NumPlayers = 0u;               // +0x64
    uint32_t MaxPlayers = 0u;               // +0x68
    uint64_t SpotHashcode = 0ull;           // +0x280
    int32_t GameType = 0;                   // +0x288
    uint32_t UserIDs[kMaxPlayers] = {};     // +0x30c
    char PlayerNames[kMaxPlayers][16] = {}; // +0x34c
    char Name[16] = {};                     // +0x450
    const char *pSpotName = nullptr;        // +0x460
};

class MngClubFilter : public RankingsFilter {
public:
    MngClub *pOwner = nullptr;

    FlashPlayer *getPlayer() const override;
};

// Club UI
class MngClub : public Manager {
public:
    inline FlashPlayer *getMovie() const { return pFlashPlayer; }
    inline RankingsFilter &getRankingsFilter() { return rankingsFilter; }
    inline GMClub *getOwner() const { return pOwner; }
    inline FlashListClubFriends &getFriendsList() { return friendsList; }
    inline FlashListClubMembers &getMembersList() { return membersList; }
    inline FlashListClubMemberGames &getMemberGamesList() {
        return memberGamesList;
    }
    inline FlashListClubInterGames &getInterGamesList() {
        return interGamesList;
    }
    inline SpotMap *getSpot() const { return pSpot; }
    inline void setOwner( GMClub *pNewOwner ) { pOwner = pNewOwner; }
    inline void setMngFlash( MngFlash *pNewMngFlash ) {
        pMngFlash = pNewMngFlash;
    }

public:
    MngClub();
    ~MngClub();

    const char *getName() const override { return "MngClub"; }
    void reset() override;
    void pause() override;
    void terminate() override;

    void onMemberGamesLoaded();
    void onInterGamesLoaded();
    void showGameDetails( const ClubGameEntry &game );
    void showFriendClubInfos();
    void updateSpotCircle();
    void loadSearchPrefs();
    void saveSearchPrefs();
    inline GameParameterList &getPrefParameters() { return prefParameters; }
    inline FlashRankingTable *getActiveTable() const { return pActiveTable; }
    inline void setActiveTable( FlashRankingTable *pTable ) {
        pActiveTable = pTable;
    }
    void onFiltersChanged();

private:
    MngClubFilter rankingsFilter;              // +0x20
    GMClub *pOwner;                            // +0x20e0
    FlashPlayer *pFlashPlayer;                 // +0x20e4
    FlashListClubFriends friendsList;          // +0x20e8
    FlashListClubMembers membersList;          // +0x218c
    FlashListClubMemberGames memberGamesList;  // +0x222c
    FlashListClubInterGames interGamesList;    // +0x22d0
    FlashRankingTableOnline membersTable;      // +0x2378 "cbmb"
    FlashRankingTableOnline teamsTable;        // +0x2fb8 "cbin"
    FlashRankingTable *pActiveTable;           // +0x3bf8
    MngFlash *pMngFlash;                       // +0x3bfc
    char challengeName[0x80];                  // +0x3c00
    ClubListPrefs prefsList;                   // +0x3c80
    GameParameterList prefParameters;          // +0x3d40
    GameParameterChoice prefCollisionsSetting; // +0x3d50 "colf"
    int32_t prefCollisions;                    // +0x3dd0 (0 any, 1 on, 2 off)
    bool bGameDetailsEnabled;                  // +0x3dd4
    SpotMap *pSpot;                            // +0x3dd8
    float circleScaleX;                        // +0x3de4
    float circleScaleY;                        // +0x3de8
    float circleSizeX;                         // +0x3df4
    float circleSizeY;                         // +0x3df8

private:
    void showCarCard( const edNetSessionTDU &session );
};
