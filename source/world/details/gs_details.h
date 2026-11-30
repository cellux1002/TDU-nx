#pragma once

#include "game/gs_base.h"

#include "birds.h"
#include "papers.h"
#include "particles.h"
#include "road_patch.h"

// World details (Birds, Papers, RoadPatch, Particles) manager
class GSDetails : public GameSystem {
public:
    const char *getName() const override { return "Details"; }

public:
    GSDetails();
    ~GSDetails();

    TDUDetail *getDetailByHash( uint32_t detailHash );

    bool initialize( TestDriveGameInstance * ) override;
    void tick( float totalTime, float deltaTime ) override;
    void draw( float deltaTime ) override;
    void terminate() override;

private:
    static constexpr int32_t kMaxDetails = 10;

private:
    RoadPatch detailRoadPatch;
    Birds detailBirds;
    Papers detailPaper;
    Particles detailParticles;

    TDUDetail *pDetailsList[kMaxDetails];
    int32_t numDetails;
};

extern GSDetails *gpDetails;

static constexpr uint32_t kDetailHashBirds = 0x62697264;  // "bird"
static constexpr uint32_t kDetailHashPapers = 0x70617072; // "papr"

void SetDetailEnabled( const uint32_t detailHash, const bool bEnabled );
