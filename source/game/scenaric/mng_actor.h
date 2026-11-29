#pragma once

#include "game/mng_base.h"
#include "world/gs_world_streaming.h"

class RenderScene;
class Entity;
class EntityMechanism;
class GameMechanism;
class SceneryBinary;

class MngActor : public Manager, public StreamingCallback {
public:
    const char *getName() const override {
        return "MngActor"; /* FUN_0042b8e0 */
    }

    inline int32_t getActorCount() const { return numActors; }
    inline Entity *getActor( int32_t index ) const { return pActors[index]; }
    Entity *findActorByName( const char *pName ) const;
    inline void setIsManager( bool bEnabled ) { bIsManager = bEnabled; }
    inline void setParentScenery( SceneryBinary *pScenery ) {
        pParent = pScenery;
    }
    inline bool isRenderingInCockpitPass() const {
        return bRenderInCockpitRenderPass;
    }
    inline void setRenderingInCockpitPass( const bool bEnabled ) {
        bRenderInCockpitRenderPass = bEnabled;
    }
    inline void setGameMech( GameMechanism *pMech ) { pGameMech = pMech; }
    inline GameMechanism *getGameMech() const { return pGameMech; }

public:
    MngActor();
    ~MngActor();

    void tick( float deltaTime, float totalTime ) override;
    void draw() override;
    void terminate() override;

    virtual RenderScene *getRenderPass();

    bool onWorldStreamed( Eigen::Vector4f *param_1,
                          Eigen::Vector4f *param_2,
                          Eigen::Vector4f *param_3 ) override;

    Entity *instanciateActor( Entity *pEntity );
    static Entity *InstanciateEntity( MngActor *pMngActor, Entity *pTemplate );
    void preparePlayerSpawnStreaming( const int32_t spawnMode );
    Matrix4x4f_t placePlayerVehicle( int32_t spawnMode, bool bApply );
    static void applyPlayerVehicleFrame( const Matrix4x4f_t &frame,
                                         bool bApply );
    static bool IsInSpotDetectionVolume( const Matrix4x4f_t *pFrame );

    void registerActor( Entity *pActor );
    void removeActorFromList( Entity *pActor );

    // NOTE: the original takes the owning MngActor explicitly and tolerates a
    // null manager (entities not owned by an MngActor).
    static void Uninstanciate( MngActor *pMngActor, Entity *pActor );

protected:
    static constexpr int32_t kMaxNumEntity = 1024;

protected:
    Entity *findSpawnCarPark( const int32_t spawnMode ) const;

protected:
    int32_t numActors;
    std::array<Entity *, kMaxNumEntity> pActors;
    SceneryBinary *pParent;
    GameMechanism *pGameMech;

    uint8_t bIsManager : 1;
    uint8_t bRenderInCockpitRenderPass : 1;
};

class MngActorWorld : public MngActor {
public:
    MngActorWorld() = default;
    ~MngActorWorld() = default;

    RenderScene *getRenderPass() override;
};