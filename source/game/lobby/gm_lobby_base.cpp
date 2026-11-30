#include "shared.h"
#include "gm_lobby_base.h"

#include "game/scenaric/gs_scenaric.h"
#include "world/gs_world.h"

GMLobbyBase::GMLobbyBase()
    : GameModeWorldBase(), pSpot( nullptr ), bSpectatorMode( false ) {
    // FUN_0042c130
}

GMLobbyBase::~GMLobbyBase() {
    // FUN_0042c220
}

void GMLobbyBase::snapStreamingToPlayerSpawn() {
    // FUN_0075f850
    const Matrix4x4f_t spawnTransform = mngActor.placePlayerVehicle( 1, false );
    Eigen::Vector4f spawnPosition = spawnTransform.row( 3 ).transpose();
    gpScenaric->getLocalPlayer().setLastPosition( spawnPosition );
    gpWorld->setPreviousTransform( spawnTransform );
    gpWorld->setStreamingPosition( &spawnPosition );
}
