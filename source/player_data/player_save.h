#pragma once

#include "achievements_data.h"
#include "driver.h"
#include "player_data_interface.h"
#include "saved_avatar.h"
#include "saved_car_reserve.h"
#include "saved_ebay_state.h"
#include "saved_extra_challenges.h"
#include "saved_garage.h"
#include "saved_item_table.h"
#include "saved_mailbox.h"
#include "saved_news.h"
#include "saved_ranking.h"
#include "saved_road_discovery.h"
#include "saved_string_table.h"

#include "online/net/ed_net_custom_challenge.h"

// Magic the 'playersave' stream starts with.
static constexpr int32_t kPlayerSaveMagic = 0x5d;

extern int32_t gSaveStreamRevision;

struct NetResourceData {
    uint16_t IDNum;
    char pName[32];
    char pURL[50];
    char pFilename[50];
};
OTDU_SIZE_MUST_MATCH( NetResourceData, 134 );
extern int32_t gSaveStreamTrailer;

class PlayerSave : public IPlayerData {
public:
    static constexpr int32_t kNumNetResources = 10;

public:
    Driver *getDriver() override { return &driver; }
    AchievementsData *getAchievements() override { return &achievements; }

    Garage *getGarage() override { return &garage; }
    EbayList *getEbayList() override { return &ebayList; }
    SavedCarReserve *getStock() override { return &carReserve; }
    SavedRanking *getRanking() override { return &ranking; }
    SavedMailbox *getMailbox() override { return &mailbox; }
    SavedNewsList *getNewsList() override { return &newsList; }
    SavedItemTable *getItemTable() override { return &itemTable; }
    SavedAvatar *getAvatar() override { return &avatar; }
    SavedRoadDiscovery *getRoadDiscovery() override { return &roadDiscovery; }
    SavedStringTable *getStringTable() override { return &stringTable; }
    SavedExtraChallenges *getExtraChallenges() override {
        return &extraChallenges;
    }
    edNetCustomChallenge::DriverInfos *getDriverInfos() override {
        // FUN_00415cf0
        return &driverInfos;
    }
    bool isReady() const override {
        return numPendingOperations == 0 && bInitialized;
    }
    inline void resetPendingOperations() { numPendingOperations = 0; }
    inline void setServerTime( const uint32_t time ) { serverTime = time; }
    inline bool hasValidGarage() const { return nextCarUniqueID != 0; }

public:
    PlayerSave();
    ~PlayerSave() override;

    void initialize() override;
    void terminate() override;
    void tick( const float deltaTime ) override;
    void unStart() override;
    void newGame( const bool bInstallCheats ) override;
    void newGameWithCheats();
    bool installCheatCars();
    uint32_t allocateCarUniqueID();

private:
    void grantStarterHouse( const uint64_t houseHashcode );

public:
    void upgradeCar( DBEntryCarPack *pCarPack, const int32_t level ) override;
    void clear() override;
    void buyCar( const uint32_t carConfigID,
                 const int32_t slot,
                 const int32_t paintIndex,
                 const int32_t rimID,
                 const int32_t interiorID ) override;
    void sellCar( const uint32_t carID ) override;
    void swapCars( const int32_t indexA,
                   const uint64_t houseHashcodeA,
                   const int32_t indexB,
                   const uint64_t houseHashcodeB ) override;
    void setCurrentCar( const uint16_t index );

    bool deserialize( const void *pSaveData, const uint32_t saveDataSize );
    void serialize( edStore &stream );

private:
    Driver driver;
    SavedCarReserve carReserve;
    Garage garage;
    EbayList ebayList;
    SavedRanking ranking;
    SavedMailbox mailbox;
    SavedNewsList newsList;
    uint32_t nextCarUniqueID;
    SavedItemTable itemTable;
    edNetCustomChallenge::DriverInfos driverInfos; // +0x4da58
    SavedAvatar avatar;
    SavedRoadDiscovery roadDiscovery;
    SavedStringTable stringTable;
    AchievementsData achievements;
    SavedExtraChallenges extraChallenges;
    SavedExtraChallengesNotifier extraChallengesNotifier;
    int32_t unknownInt57a20;
    int32_t numPendingOperations;
    bool bInitialized;
    bool bProfilePromptPending;
    uint32_t serverTime;
    int32_t saveIndex;
    int32_t unknownInt66be8;
    bool bUnknownBool66bec;
    bool bUnknownBool66bed;
    CarDesc ebayCar;
    int32_t ebayQueryCount;
    std::array<NetResourceData, kNumNetResources> radioResources;
    std::array<NetResourceData, kNumNetResources> advertisingResources;
    int32_t unknownInt676e8;
};
