#pragma once

#include "filesystem/bank.h"
#include "game/scene_interior.h"

// Club house interior (Interior/ICH_C.bnk)
class SceneClub : public SceneInterior {
public:
    SceneClub();
    ~SceneClub() override;

    void loadBank();
    void terminate();

private:
    Bank interiorBank; // +0xae0
};
