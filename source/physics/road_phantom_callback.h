#pragma once

#include <cstdint>

struct RoadPhantomEvt {
    bool bAdding;
    int32_t RoadID;
    int32_t EntityIndex;
    int32_t CurveIndex;
    void *pObject;
};

class RoadPhantomCallback {
public:
    virtual ~RoadPhantomCallback() = default;

    virtual void onRoadPhantomAdd( const RoadPhantomEvt &evt ) = 0;
    virtual void onRoadPhantomRemove( const RoadPhantomEvt &evt ) = 0;
};
