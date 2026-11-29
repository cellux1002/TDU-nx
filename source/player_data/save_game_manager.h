#pragma once

#include "core/event.h"
#include "core/mutex.h"
#include "core/thread.h"

#include <atomic>

struct LocalPlayerData;
class edStore;

struct PlayerSaveDescriptor {
    static constexpr int32_t kMaxCars = 500;

    int32_t Trailer = 0;
    int32_t Revision = 0;
    uint32_t Money = 0u;
    int32_t NumHouses = 0;
    int32_t NumCars = 0;
    uint32_t CurrentCarConfigID = 0u;
    uint64_t CurrentCarPackHashcode = 0ull;
    uint16_t CarConfigIDs[kMaxCars] = {};

    bool isSameAs( const PlayerSaveDescriptor &other ) const;
    void serialize( edStore &stream ) const;
};

class SavegameManager {
public:
    SavegameManager();
    ~SavegameManager();

    void create();
    void destroy();
    void refreshService();

    bool doSaveBlocking( LocalPlayerData *pPlayerData = nullptr );
    bool writeCommonDTBlocking( LocalPlayerData *pPlayerData,
                                const uint64_t profileHashcode );
    void requestSave();

    bool isProfileChangeInProgress() const;
    void toggleProfileChange();

    void setUnknownBool2( bool param_1 );
    bool getUnknownBool2() const;

    bool isDword2Zero() const;
    bool isDwordDiffFromPendingSaveCount() const;
    void increaseNumSaveCount();

private:
    static TestDriveThread::ThreadReturnType_t
    SaveThreadRoutine( void *pParam );

    bool buildPlayerSaveBuffer();
    void writeQueuedSave( LocalPlayerData *pPlayerData );

private:
    TestDriveEvent event;
    TestDriveMutex mutex;
    TestDriveThread saveThread;

    std::atomic<uint32_t> pendingSaveCount;
    std::atomic<uint32_t> unknownDword;
    std::atomic<uint32_t> unknownDword2;
    std::atomic<bool> bProfileChange;
    std::atomic<bool> bUnknownBool2;
    std::atomic<bool> bUnknownBool4;

    uint8_t bUnknownBool1 : 1;
    uint8_t bUnknownBool3 : 1;
};

extern SavegameManager gSavegameManager;
extern PlayerSaveDescriptor gPlayerSaveDescriptor;
extern bool gbUseSaveThread;
extern int32_t gPreviousSaveStreamRevision;