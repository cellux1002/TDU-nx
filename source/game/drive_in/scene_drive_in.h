#pragma once

#include "filesystem/bank.h"
#include "game/scene_interior.h"

// Drive-in interior (Interior/IDI_A.bnk, .\Sources\SceneDriveIn.cpp)
class SceneDriveIn : public SceneInterior {
public:
    inline bool isInteriorReady() const { return bInteriorReady; }

public:
    SceneDriveIn();
    ~SceneDriveIn() override;

    void loadBank();
    void terminate();
    void tickScene();

private:
    Bank interiorBank;   // +0xae0
    bool bInteriorReady; // +0xd70
};
