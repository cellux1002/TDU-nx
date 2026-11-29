#pragma once

#include "game/game_mechanism.h"

// Demo leftover: warns the player when leaving the playable zone, then
// teleports the car back to the nearest road outside the locked zones
// This is unused in the original game (but could be used by future
// features/mods)
class GameMechOutOfZone : public GameMechComponent {
public:
    enum eOutOfZoneState : int32_t {
        OZS_OutOfZone = 0,
        OZS_InZone = 1,
        OZS_Teleporting = 2,
    };

public:
    explicit GameMechOutOfZone( GameMechanism *pOwnerMech );
    ~GameMechOutOfZone() override;

    bool stateProcess( const int32_t state,
                       const float deltaTime,
                       const eStateProcess process ) override;
    bool initialize() override;
    bool setupHUD() override {
        // FUN_00728600
        return true;
    }
    void reset() override {
        // FUN_007285f0
    }
    void draw() override {
        // FUN_00728570
    }
    bool terminate() override;
    void printDebug() override {
        // FUN_00728560
    }
    bool onMechStateProcess( const int32_t state,
                             const float deltaTime,
                             const eStateProcess process ) override;

    void drawMessage();

private:
    static void OnTeleportFadedOut( void *pData, void *pSource );

    bool processOutOfZone( const eStateProcess process );
    bool processInZone( const eStateProcess process );
    bool processTeleporting( const eStateProcess process );

private:
    float timeOutOfZone;
    Eigen::Vector4f carPosBeforeTeleportation;
    char outOfZoneString[1024];
    bool bEnableDistrictNames;
    bool bNeedUpdateDistrictNames;
};

extern GameMechOutOfZone *gpGameMechOutOfZone; // DAT_010e7d38
