#pragma once

#include "game/gm_world.h"

struct SpotMap;
class GMLobbyBase : public GameModeWorldBase {
public:
    inline bool isSpectatorMode() const {
        // FUN_0042d810
        return bSpectatorMode;
    }
    inline void setSpectatorMode( const bool value ) {
        // FUN_0042c210
        bSpectatorMode = value;
    }
    inline SpotMap *getSpot() const { return pSpot; }

public:
    GMLobbyBase();
    ~GMLobbyBase() override;

    virtual void showPlayersView() {}
    virtual void showTrackPreview() {}

    void snapStreamingToPlayerSpawn();

protected:
    SpotMap *pSpot;      // +0xffa64
    bool bSpectatorMode; // +0xffa68
};
