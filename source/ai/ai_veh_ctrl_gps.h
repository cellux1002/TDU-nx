#pragma once

#include "ai/ai_veh_controller.h"
#include "world/sector_manager.h"

// Controller type 8: GPS autopilot (AI-driven player car). Routes toward the
// GPS objective, or wanders between random roads when no objective is set
class AiVehCtrlGPS : public AiVehController, private AiFsm {
public:
    enum eState : int32_t {
        GS_Reset = 0,
        GS_Plan = 1,
        GS_Follow = 2,
    };

    enum eMode : int32_t {
        GM_None = 0,
        GM_Wander = 1,
        GM_Destination = 2,
    };

public:
    AiVehCtrlGPS();

    void attach( AiVehicle *pOwner ) override;
    void reset( const bool bFull ) override;
    void tick( const float deltaTime, const float totalTime ) override;
    void release() override;
    bool getFront( AiRoadIt &outFrom, AiRoadIt &outTo ) const override;
    bool getSecond( AiRoadIt &outFrom, AiRoadIt &outTo ) const override;
    int32_t getCount() const override;
    void getAt( const int32_t index,
                AiRoadIt &outFrom,
                AiRoadIt &outTo ) const override;
    void popFront() override;
    void forceNextRoad( const uint32_t roadID ) override;
    bool chooseNextRoad( const AiRoadIt &last,
                         AiRoadIt &outFrom,
                         AiRoadIt &outTo ) override;

private:
    static constexpr int32_t kNumWaypoints = 3;
    static constexpr int32_t kMaxGPSRouteElems = 50;

private:
    AiVehicle *pVehicle;
    eMode mode;
    std::vector<AiRoadIt> waypoints;
    int32_t numWaypoints;
    int32_t frontWaypoint; // Index before the oldest waypoint
    int32_t backWaypoint;  // Next write
    std::unique_ptr<AiPath> pPath;
    int32_t numWaypointsToRoute;
    int32_t lastWaypointRouted;
    int32_t maxRouteElems;
    GridPos2D destinationArea;

private:
    bool handle( const int32_t event, const int32_t state ) override;

    void clearWaypoints();
    void pushWaypoint( const AiRoadIt &it );
    void popWaypoint();
    void getWaypoint( const int32_t index, AiRoadIt &outIt ) const;
    int32_t wrapWaypointIndex( const int32_t index ) const;

    void refillWaypoints();
    void setWanderRoute( const AiRoadIt &start );
    void setDestinationRoute( const AiRoadIt &start,
                              const Eigen::Vector4f &destination );
    void updateRoute();
};
