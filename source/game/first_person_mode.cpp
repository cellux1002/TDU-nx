#include "shared.h"
#include "first_person_mode.h"

#include "flash/flash_mouse.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_resource.h"
#include "flash/implementation/flash_sprite.h"
#include "flash/movie_player.h"
#include "gs_timer.h"
#include "game/cinematic/cin_res_collection.h"
#include "game/cinematic/mng_cinematics.h"
#include "game/gm_scene.h"
#include "game/scene_car_park.h"
#include "game/scene_interior.h"
#include "game/vehicle/car_state.h"
#include "game/scenaric/entity/entity_avatar.h"
#include "game/scenaric/entity/entity_cinematic.h"
#include "game/scenaric/gs_scenaric.h"
#include "input/ed_dev.h"
#include "config/gs_config.h"
#include "input/input_device.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "render/camera/camera_first_person.h"
#include "render/camera/camera_path.h"
#include "render/camera/gs_camera.h"
#include "render/hierarchy_geometry.h"
#include "system/ed_sys.h"
#include "tdu_instance.h"

static constexpr const char *kToggleChannel = "TAB";
static constexpr const char *kSelectChannel = "BUTTON_0";

// TODO: PLACEHOLDER
static constexpr float kHoverMaxDistance = 5.0f;

// Fallback when the game mode never binds its interior camera
static constexpr float kAutoEnterSettleTime = 0.5f;
// Pauses the menu even if the game mode never gets idle
static constexpr float kMenuSettlingTimeout = 5.0f;
// The game mode may still request its interior camera right after the intro
static constexpr float kAutoEnterCameraGuardTime = 2.0f;

static constexpr float kCapsuleRadius = 0.4f;
static constexpr float kCapsuleCylinderHeight = 1.0f;

// TODO: FIXME: Currently using heuristics to find a suitable spawn location for
// the player. In the future we should add a new entity type to manually define
// the spawn point in interiors instead (once this is done we can scrap this).
static constexpr float kSpawnProbeHeight = 2.0f;
static constexpr float kSpawnFallbackHeight = 1.0f;
static constexpr float kSpawnGroundClearance = 0.05f;
static constexpr float kPlacedSpawnProbeHeight = 0.5f;
static constexpr float kMaxSpawnDrop = 6.0f;
static constexpr float kMinFloorNormalY = 0.7f;
static constexpr int32_t kSpawnSettleSteps = 12;
static constexpr float kSpawnSettleStep = 1.0f / 60.0f;
static constexpr float kSpawnSettleMaxDrop = 1.0f;
static constexpr int32_t kMobilitySteps = 10;
static constexpr float kMobilityTestSpeed = 2.4f;
static constexpr float kOpenSpaceGoodEnough = 1.2f;
static constexpr float kArrivalDistances[] = { 1.0f, 1.5f, 0.6f, 2.2f };

bool FirstPersonMode::bAlwaysWalk = false;

static MoviePlayer *FindHUDMoviePlayer( const FlashPlayer *pPlayer ) {
    const int32_t numMovies = gpFlash->getNumMovies( 1 );
    for ( int32_t i = 0; i < numMovies; i++ ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, i );
        if ( pMovie != nullptr &&
             pMovie->MovieBank.getFlashPlayer() == pPlayer ) {
            return pMovie;
        }
    }
    return nullptr;
}

static bool IsAvatarEntity( const Entity *pEntity ) {
    switch ( pEntity->getType() ) {
    case eEntityType::ET_AVAT:
    case eEntityType::ET_AVCO:
    case eEntityType::ET_AVHI:
    case eEntityType::ET_AVPL:
    case eEntityType::ET_AVSG:
    case eEntityType::ET_AVTR:
        return true;
    default:
        return false;
    }
}

FirstPersonMode::FirstPersonMode()
    : pCamera( nullptr ),
      pCharacter( nullptr ),
      pPreviousCamera( nullptr ),
      pLoopCinematic( nullptr ),
      pActiveScene( nullptr ),
      pCollisionKey( nullptr ),
      pCollisionBody( nullptr ),
      extraCollisionBodies(),
      pointer(),
      hoverBodies(),
      hoverCarIndices(),
      hoveredCar( -1 ),
      clickedCar( -1 ),
      pressedCar( -1 ),
      pressedInteractor( -1 ),
      interactors(),
      triggeredMessage(),
      messageHandler(),
      pPanelMovie( nullptr ),
      panelClipsVisibility(),
      hiddenAvatars(),
      spawnPosition( 0.0f, 0.0f, 0.0f, 1.0f ),
      lastPosition( 0.0f, 0.0f, 0.0f, 1.0f ),
      lastViewDirection( 0.0f, 0.0f, -1.0f ),
      bHasLastPosition( false ),
      pendingResume(),
      hullMin( 0.0f, 0.0f, 0.0f, 1.0f ),
      hullMax( 0.0f, 0.0f, 0.0f, 1.0f ),
      hullNumTriangles( 0 ),
      pSpawnSource( "<none>" ),
      bActive( false ),
      bSavedFlashCursorVisible( false ),
      bAutoEnterArmed( true ),
      bWorldCollision( false ),
      bMenuSettling( false ),
      pDeferredPanelMovie( nullptr ),
      autoEnterIdleTime( 0.0f ),
      menuSettlingTime( 0.0f ),
      autoEnteredTime( kAutoEnterCameraGuardTime ) {}

FirstPersonMode::~FirstPersonMode() {
    leave();

    if ( pCamera != nullptr ) {
        delete pCamera;
        pCamera = nullptr;
    }
}

bool FirstPersonMode::installCollision( SceneInterior *pScene ) {
    if ( gpPhysics == nullptr || pScene == nullptr ) {
        return false;
    }

    HiearchyNode *pRootNode = pScene->getRootNode();
    if ( pRootNode == nullptr ) {
        return false;
    }

    // Generate collision hull solely based on level geometry. This is okay-ish
    // since the game is old and the polycount is not that high. Ideally in the
    // future it should use hand authored colliders to reduce overhead.
    HierarchyTriangleSoup soup;
    if ( !GatherHierarchyTriangles( pRootNode, soup ) ) {
        return false;
    }

    const Eigen::Vector3f shiftOrigin = GSPhysics::GetShiftOrigin().head<3>();
    for ( Eigen::Vector3f &vertex : soup.Vertices ) {
        vertex += shiftOrigin;
    }
    interactors.appendBlockingVolumes( soup );

    hullMin = Eigen::Vector4f( soup.Vertices[0].x(), soup.Vertices[0].y(),
                               soup.Vertices[0].z(), 1.0f );
    hullMax = hullMin;
    for ( const Eigen::Vector3f &vertex : soup.Vertices ) {
        hullMin.head<3>() = hullMin.head<3>().cwiseMin( vertex );
        hullMax.head<3>() = hullMax.head<3>().cwiseMax( vertex );
    }
    hullNumTriangles = (uint32_t)( soup.Indices.size() / 3 );
    pCollisionKey = pScene;
    pCollisionBody = gpPhysics->addStaticMesh(
        pCollisionKey, soup.Vertices.data(), (uint32_t)soup.Vertices.size(),
        soup.Indices.data(), (uint32_t)soup.Indices.size(),
        TDUSurface::Generic );
    if ( pCollisionBody == nullptr ) {
        pCollisionKey = nullptr;
        return false;
    }
    return true;
}

float FirstPersonMode::measureOpenSpace( const Eigen::Vector4f &from ) {
    if ( pCharacter == nullptr || gpPhysics == nullptr ) {
        return 0.0f;
    }

    static const Eigen::Vector3f kDirections[4] = {
        Eigen::Vector3f( 1.0f, 0.0f, 0.0f ),
        Eigen::Vector3f( -1.0f, 0.0f, 0.0f ),
        Eigen::Vector3f( 0.0f, 0.0f, 1.0f ),
        Eigen::Vector3f( 0.0f, 0.0f, -1.0f ) };

    float totalDistance = 0.0f;
    for ( const Eigen::Vector3f &direction : kDirections ) {
        gpPhysics->setCharacterPosition( pCharacter, from );
        for ( int32_t step = 0; step < kMobilitySteps; step++ ) {
            gpPhysics->updateCharacter(
                pCharacter, direction * kMobilityTestSpeed, kSpawnSettleStep );
        }

        const Eigen::Vector4f moved =
            gpPhysics->getCharacterPosition( pCharacter );
        totalDistance += ( moved.head<3>() - from.head<3>() ).norm();
    }

    gpPhysics->setCharacterPosition( pCharacter, from );
    return totalDistance;
}

void FirstPersonMode::rebuildCollision() {
    if ( !bActive || pActiveScene == nullptr ) {
        return;
    }

    removeCollision();
    installCollision( pActiveScene );
    if ( pCharacter != nullptr ) {
        gpPhysics->setCharacterCollisionRestriction(
            pCharacter, bWorldCollision ? nullptr : pCollisionBody );
    }
}

void FirstPersonMode::removeCollision() {
    if ( pCollisionKey != nullptr && gpPhysics != nullptr ) {
        gpPhysics->removeStaticMesh( pCollisionKey );
    }
    pCollisionKey = nullptr;
    pCollisionBody = nullptr;
}

bool FirstPersonMode::validateSpawnCandidate( const Eigen::Vector4f &candidate,
                                              const char *pName,
                                              Eigen::Vector4f &outSpawn,
                                              float &outOpenSpace ) {
    outOpenSpace = 0.0f;

    float floorHeight = 0.0f;
    Eigen::Vector4f floorNormal = Eigen::Vector4f::Zero();
    if ( !gpPhysics->probeSurface( candidate, false, floorHeight,
                                   floorNormal ) ) {
        OTDU_LOG_DEBUG( "First person: candidate '%s' (%.1f %.1f %.1f) "
                        "-> no floor below\n",
                        pName, candidate.x(), candidate.y(), candidate.z() );
        return false;
    }

    const bool bUpFacing = floorNormal.y() > kMinFloorNormalY;
    const bool bInReach = floorHeight > candidate.y() - kMaxSpawnDrop;
    if ( !bUpFacing || !bInReach ) {
        OTDU_LOG_DEBUG( "First person: candidate '%s' (%.1f %.1f %.1f) -> "
                        "rejected (floor %.1f, normal %.2f %.2f %.2f)\n",
                        pName, candidate.x(), candidate.y(), candidate.z(),
                        floorHeight, floorNormal.x(), floorNormal.y(),
                        floorNormal.z() );
        return false;
    }

    Eigen::Vector4f candidateSpawn = candidate;
    candidateSpawn.y() = floorHeight + kSpawnGroundClearance;

    gpPhysics->setCharacterPosition( pCharacter, candidateSpawn );

    for ( int32_t step = 0; step < kSpawnSettleSteps; step++ ) {
        gpPhysics->updateCharacter( pCharacter, Eigen::Vector3f::Zero(),
                                    kSpawnSettleStep );
    }

    const bool bSupported = gpPhysics->isCharacterOnGround( pCharacter );
    const Eigen::Vector4f settled =
        gpPhysics->getCharacterPosition( pCharacter );
    const bool bStayed = settled.y() > candidateSpawn.y() - kSpawnSettleMaxDrop;
    if ( !bSupported || !bStayed ) {
        return false;
    }

    outSpawn = settled;
    outOpenSpace = measureOpenSpace( settled );
    return true;
}

bool FirstPersonMode::applyArrivalSpawn( Eigen::Vector3f &viewDirection ) {
    if ( pCharacter == nullptr || gpTestDriveInstance == nullptr ) {
        return false;
    }

    Eigen::Vector3f hotspot;
    if ( !interactors.getHotspotLeadingTo(
             gpTestDriveInstance->getPreviousGameMode(), hotspot ) ) {
        return false;
    }

    // Step away from the hotspot towards the room (the placed spawn point, or
    // the hull centre), facing away from the hotspot
    Eigen::Vector4f roomPosition = ( hullMin + hullMax ) * 0.5f;
    Eigen::Vector3f unusedDirection;
    interactors.getSpawnPoint( roomPosition, unusedDirection );

    Eigen::Vector3f towardsRoom( roomPosition.x() - hotspot.x(), 0.0f,
                                 roomPosition.z() - hotspot.z() );
    if ( towardsRoom.squaredNorm() < 1.0e-4f ) {
        towardsRoom =
            Eigen::Vector3f( viewDirection.x(), 0.0f, viewDirection.z() );
        if ( towardsRoom.squaredNorm() < 1.0e-6f ) {
            return false;
        }
    }
    towardsRoom.normalize();

    float bestOpenSpace = 0.0f;
    for ( const float distance : kArrivalDistances ) {
        const Eigen::Vector3f position = hotspot + towardsRoom * distance;
        Eigen::Vector4f settled;
        float openSpace = 0.0f;
        if ( !validateSpawnCandidate( Eigen::Vector4f( position.x(),
                                                       position.y(),
                                                       position.z(), 1.0f ),
                                      "arrival hotspot", settled, openSpace ) ||
             openSpace <= bestOpenSpace ) {
            continue;
        }

        bestOpenSpace = openSpace;
        spawnPosition = settled;
        if ( bestOpenSpace >= kOpenSpaceGoodEnough ) {
            break;
        }
    }

    if ( bestOpenSpace <= 0.0f ) {
        return false;
    }

    viewDirection = towardsRoom;
    pSpawnSource = "arrival hotspot";
    return true;
}

bool FirstPersonMode::applyPlacedSpawn( Eigen::Vector3f &viewDirection ) {
    Eigen::Vector4f placedPosition;
    Eigen::Vector3f placedViewDirection;
    if ( !interactors.getSpawnPoint( placedPosition, placedViewDirection ) ) {
        return false;
    }

    spawnPosition = placedPosition;
    if ( pCharacter != nullptr ) {
        Eigen::Vector4f probe = placedPosition;
        probe.y() += kPlacedSpawnProbeHeight;

        float floorHeight = 0.0f;
        Eigen::Vector4f floorNormal = Eigen::Vector4f::Zero();
        if ( gpPhysics->probeSurface( probe, false, floorHeight,
                                      floorNormal ) &&
             floorHeight > placedPosition.y() - kMaxSpawnDrop ) {
            spawnPosition.y() = floorHeight + kSpawnGroundClearance;
        }
    }

    viewDirection = placedViewDirection;
    pSpawnSource = "placed spawn point";
    return true;
}

// TODO: REMOVEME: Crappy approach to find a spawn point in the scene (solely
// heuristic based). Only used for interiors without a placed spawn point.
void FirstPersonMode::findHeuristicSpawn(
    const bool bHasCollision,
    const bool bHasCameraPosition,
    const Eigen::Vector4f &cameraPosition,
    const Eigen::Vector3f &viewDirection,
    const Eigen::Vector4f &interiorPosition ) {
    Eigen::Vector4f candidates[16];
    const char *candidateNames[16];
    int32_t numCandidates = 0;

    auto addCandidate = [&]( const char *pName,
                             const Eigen::Vector4f &position ) {
        if ( numCandidates < 16 ) {
            candidates[numCandidates] = position;
            candidateNames[numCandidates] = pName;
            numCandidates++;
        }
    };

    if ( bHasCameraPosition ) {
        Eigen::Vector3f flatForward( viewDirection.x(), 0.0f,
                                     viewDirection.z() );
        if ( flatForward.squaredNorm() > 1.0e-6f ) {
            flatForward.normalize();
            for ( const float distance : { 3.0f, 1.5f } ) {
                Eigen::Vector4f position = cameraPosition;
                position.head<3>() += flatForward * distance;
                addCandidate( "ahead of the camera", position );
            }
        }
        addCandidate( "render camera", cameraPosition );
    }

    if ( bHasCollision ) {
        Eigen::Vector4f hullCentre = ( hullMin + hullMax ) * 0.5f;
        hullCentre.w() = 1.0f;
        addCandidate( "hull centre", hullCentre );

        const float spreadX = ( hullMax.x() - hullMin.x() ) * 0.25f;
        const float spreadZ = ( hullMax.z() - hullMin.z() ) * 0.25f;
        static const float kOffsets[4][2] = {
            {1.0f,  0.0f },
            {-1.0f, 0.0f },
            {0.0f,  1.0f },
            {0.0f,  -1.0f}
        };
        for ( const float ( &offset )[2] : kOffsets ) {
            Eigen::Vector4f position = hullCentre;
            position.x() += offset[0] * spreadX;
            position.z() += offset[1] * spreadZ;
            addCandidate( "hull ring", position );
        }
    }

    Eigen::Vector4f originProbe = interiorPosition;
    originProbe.y() += kSpawnProbeHeight;
    addCandidate( "interior origin", originProbe );

    float bestOpenSpace = 0.0f;
    for ( int32_t i = 0; i < numCandidates && pCharacter != nullptr; i++ ) {
        Eigen::Vector4f settled;
        float openSpace = 0.0f;
        if ( !validateSpawnCandidate( candidates[i], candidateNames[i], settled,
                                      openSpace ) ) {
            continue;
        }

        if ( openSpace > bestOpenSpace ) {
            bestOpenSpace = openSpace;
            spawnPosition = settled;
            pSpawnSource = candidateNames[i];
            if ( bestOpenSpace >= kOpenSpaceGoodEnough ) {
                break;
            }
        }
    }
}

void FirstPersonMode::enter( SceneInterior *pScene,
                             EntityCinematic *pLoopCine,
                             const bool bResumeLastPosition ) {
    if ( bActive || pScene == nullptr || gpCamera == nullptr ) {
        return;
    }
    clearPendingResume();

    interactors.bind( pScene );
    const bool bHasCollision = installCollision( pScene );
    pActiveScene = pScene;

    CameraGame *pRenderCamera = gpCamera->getRenderCamera();
    CameraGame *pBoundCamera = gpCamera->getActiveCamera();

    const Eigen::Vector4f interiorPosition = pScene->getWorldPosition();

    Eigen::Vector3f viewDirection( 0.0f, 0.0f, -1.0f );
    Eigen::Vector4f cameraPosition = Eigen::Vector4f::Zero();
    bool bHasCameraPosition = false;
    if ( pRenderCamera != nullptr ) {
        const Eigen::Vector3f position = pRenderCamera->getWorldPosition();
        if ( position.squaredNorm() > 1.0f ) {
            cameraPosition = Eigen::Vector4f( position.x(), position.y(),
                                              position.z(), 1.0f );
            bHasCameraPosition = true;
        }
        viewDirection = pRenderCamera->getTarget() - position;
    }
    pLoopCinematic = pLoopCine;

    std::vector<EntityAvatar *> avatarsToHide;
    if ( pLoopCinematic != nullptr ) {
        const CinResCollection &actors = pLoopCinematic->getCinResCollection();
        for ( int32_t i = 0; i < actors.getActorCount(); i++ ) {
            if ( actors.getActorKind( i ) != CinematicActor::CAK_Entity ) {
                continue;
            }

            Entity *pEntity =
                static_cast<Entity *>( actors.getActorEntity( i ) );
            if ( pEntity != nullptr && IsAvatarEntity( pEntity ) ) {
                avatarsToHide.push_back(
                    static_cast<EntityAvatar *>( pEntity ) );
            }
        }
    }

    EntityAvatar *pPlayerAvatar =
        gpScenaric->getAvatarManager().getDriverAvatar();
    if ( pPlayerAvatar != nullptr &&
         std::find( avatarsToHide.begin(), avatarsToHide.end(),
                    pPlayerAvatar ) == avatarsToHide.end() ) {
        avatarsToHide.push_back( pPlayerAvatar );
    }

    if ( pLoopCinematic != nullptr && pLoopCinematic->isPlaying() ) {
        pLoopCinematic->stop( true );
    }
    hideAvatars( avatarsToHide );
    gpCamera->clearCinematicCameraOverride();

    if ( pCamera == nullptr ) {
        pCamera = new CameraFirstPerson();
    }

    spawnPosition = interiorPosition;
    spawnPosition.y() += kSpawnFallbackHeight;
    pSpawnSource = "interior origin (nothing validated)";

    if ( ( bHasCollision || bWorldCollision ) && gpPhysics != nullptr ) {
        pCharacter = gpPhysics->createCharacter( spawnPosition, kCapsuleRadius,
                                                 kCapsuleCylinderHeight );
        gpPhysics->setCharacterCollisionRestriction(
            pCharacter, bWorldCollision ? nullptr : pCollisionBody );
        gpPhysics->setCharacterExtraCollisionBodies( pCharacter,
                                                     extraCollisionBodies );
    }

    if ( bResumeLastPosition && bHasLastPosition ) {
        spawnPosition = lastPosition;
        viewDirection = lastViewDirection;
        pSpawnSource = "resumed";
    } else if ( !applyArrivalSpawn( viewDirection ) &&
                !applyPlacedSpawn( viewDirection ) ) {
        findHeuristicSpawn( bHasCollision, bHasCameraPosition, cameraPosition,
                            viewDirection, interiorPosition );
    }

    if ( pCharacter != nullptr ) {
        gpPhysics->setCharacterPosition( pCharacter, spawnPosition );
    }

    pCamera->setCharacter( pCharacter );
    pCamera->setSpawnPosition( spawnPosition );
    pCamera->setViewDirection( viewDirection );

    Eigen::Vector4f eyePosition = spawnPosition;
    eyePosition.y() += pCamera->getEyeHeight();
    pCamera->setPosition( eyePosition );

    pPreviousCamera = pBoundCamera;
    gpCamera->bindCamera( pCamera, 0, 0.0f );

    SetHUDMoviesPaused( true );
    gEdSys.setRelativeMouseMode( true );

    // Hide flash mouse
    if ( gpFlash != nullptr && gpFlash->getMouse() != nullptr ) {
        bSavedFlashCursorVisible = gpFlash->getMouse()->field12_0x30;
        gpFlash->getMouse()->field12_0x30 = true;
    }

    // Set first person pointer in charge
    pointer.initialize();

    bActive = true;
}

void FirstPersonMode::setExtraCollisionBodies(
    const std::vector<const JPH::Body *> &bodies ) {
    if ( bodies == extraCollisionBodies ) {
        return;
    }

    extraCollisionBodies = bodies;
    if ( pCharacter != nullptr && gpPhysics != nullptr ) {
        gpPhysics->setCharacterExtraCollisionBodies( pCharacter,
                                                     extraCollisionBodies );
    }
}

void FirstPersonMode::hideAvatars( std::vector<EntityAvatar *> &avatars ) {
    for ( EntityAvatar *pAvatar : avatars ) {
        hiddenAvatars.emplace_back( pAvatar, pAvatar->isVisible() );
        pAvatar->setVisible( false );
        pAvatar->setShadowsSuppressed( true );
    }

    if ( !hiddenAvatars.empty() ) {
        OTDU_LOG_INFO( "First person: hid %zu avatar(s)\n",
                       hiddenAvatars.size() );
    }
}

void FirstPersonMode::restoreHiddenAvatars() {
    for ( const std::pair<EntityAvatar *, bool> &avatar : hiddenAvatars ) {
        avatar.first->setVisible( avatar.second );
        avatar.first->setShadowsSuppressed( false );
    }
    hiddenAvatars.clear();
}

void FirstPersonMode::leave() {
    if ( pendingResume.pPlayer == nullptr ) {
        restoreReturnClips();
    }
    bMenuSettling = false;
    pDeferredPanelMovie = nullptr;
    deferredPanelClips.clear();

    if ( !bActive ) {
        return;
    }

    hideMoviePanel();

    if ( pCamera != nullptr ) {
        lastPosition = ( pCharacter != nullptr )
                           ? gpPhysics->getCharacterPosition( pCharacter )
                           : spawnPosition;
        lastViewDirection = pCamera->getTarget() - pCamera->getWorldPosition();
        bHasLastPosition = true;
    }
    clearPendingResume();

    bActive = false;
    hoveredCar = -1;
    clickedCar = -1;
    pressedCar = -1;
    pressedInteractor = -1;
    interactors.unbind();

    gEdSys.setRelativeMouseMode( false );
    SetHUDMoviesPaused( false );

    if ( gpFlash != nullptr && gpFlash->getMouse() != nullptr ) {
        gpFlash->getMouse()->field12_0x30 = bSavedFlashCursorVisible;
    }

    if ( gpCamera != nullptr && pPreviousCamera != nullptr ) {
        gpCamera->bindCamera( pPreviousCamera, 0, 0.0f );
    }
    pPreviousCamera = nullptr;

    if ( pCamera != nullptr ) {
        pCamera->setCharacter( nullptr );
    }

    if ( pCharacter != nullptr && gpPhysics != nullptr ) {
        gpPhysics->destroyCharacter( pCharacter );
    }
    pCharacter = nullptr;

    removeCollision();
    pActiveScene = nullptr;
    restoreHiddenAvatars();

    // Clearing the ended flag lets GameModeScene::launchCine pick the loop
    // cinematic back up on its next tick.
    if ( pLoopCinematic != nullptr ) {
        pLoopCinematic->clearEnded();
    }
    pLoopCinematic = nullptr;

    OTDU_LOG_INFO( "First person: left\n" );
}

void FirstPersonMode::updateHoveredCar( SceneCarPark &carPark ) {
    const int32_t previousHoveredCar = hoveredCar;
    hoveredCar = -1;
    if ( !bActive || pCamera == nullptr || gpPhysics == nullptr ||
         IsFirstPersonInputCaptured() ) {
        return;
    }

    hoverBodies.clear();
    hoverCarIndices.clear();
    for ( int32_t i = 0; i < carPark.getNumEntries(); i++ ) {
        if ( carPark.getEntry( i ).PlacementState !=
             SceneCarPark::CPPS_Placed ) {
            continue;
        }

        CarState *pCarState = carPark.getCarState( i );
        PhysicsVehicle *pPhysicsVehicle =
            ( pCarState != nullptr ) ? pCarState->getPhysicsVehicle() : nullptr;
        if ( pPhysicsVehicle == nullptr ||
             pPhysicsVehicle->getChassisBody() == nullptr ) {
            continue;
        }

        hoverBodies.push_back( pPhysicsVehicle->getChassisBody() );
        hoverCarIndices.push_back( i );
    }

    const Eigen::Vector3f eyePosition = pCamera->getWorldPosition();
    const Eigen::Vector3f viewDirection = pCamera->getTarget() - eyePosition;
    const int32_t hitIndex = gpPhysics->rayCastBodyBounds(
        eyePosition, viewDirection, kHoverMaxDistance, hoverBodies );
    if ( hitIndex != -1 ) {
        hoveredCar = hoverCarIndices[hitIndex];
    }

    if ( hoveredCar != previousHoveredCar ) {
        OTDU_LOG_DEBUG(
            "First person: hovered car %d (config %d)\n", hoveredCar,
            ( hoveredCar != -1 ) ? carPark.getEntry( hoveredCar ).ConfigID
                                 : -1 );
    }
}

void FirstPersonMode::showMoviePanel( const char *pMovieName,
                                      std::vector<PanelClip> clips ) {
    hideMoviePanel();
    if ( !bActive || gpFlash == nullptr ) {
        return;
    }

    if ( bMenuSettling ) {
        pDeferredPanelMovie = pMovieName;
        deferredPanelClips = std::move( clips );
        return;
    }

    uint32_t levelIndex = 0u;
    uint32_t movieIndex = 0u;
    if ( !gpFlash->getFlashMovieIndex( &levelIndex, &movieIndex,
                                       pMovieName ) ) {
        return;
    }

    MoviePlayer *pMovie = gpFlash->getMoviePlayer( levelIndex, movieIndex );
    FlashPlayer *pPlayer = gpFlash->getFlashPlayer( pMovieName );
    if ( pMovie == nullptr || pPlayer == nullptr ) {
        return;
    }

    // Sprites from the movie root down to each panel clip (e.g. /, /buy,
    // /buy/data): the parents only keep these visible
    std::vector<FlashSprite *> parents;
    std::vector<FlashSprite *> keptSprites;
    std::vector<FlashSprite *> isolatedParents;
    for ( const PanelClip &panelClip : clips ) {
        FlashSprite *pParent = pPlayer->getBoundFlashResource()->getRoot();
        const std::string clipPath = panelClip.pPath;
        for ( size_t separator = clipPath.find( '/', 1 );;
              separator = clipPath.find( '/', separator + 1 ) ) {
            FlashClip clip;
            if ( !pPlayer->getClipPlayer(
                     clipPath.substr( 0, separator ).c_str(), &clip ) ) {
                break;
            }

            if ( std::find( parents.begin(), parents.end(), pParent ) ==
                 parents.end() ) {
                parents.push_back( pParent );
            }
            keptSprites.push_back( clip.pSprite );

            if ( separator == std::string::npos ) {
                if ( panelClip.bIsolated ) {
                    isolatedParents.push_back( pParent );
                }
                break;
            }
            pParent = clip.pSprite;
        }
    }
    if ( keptSprites.empty() ) {
        return;
    }

    {
        ScopedMutexLock lock = gpFlash->scopedLock();
        auto setVisible = [this]( FlashSprite *pSprite, const bool bVisible ) {
            const bool bWasVisible =
                ( pSprite->getDisplayList()->getFlagsRW() & 1u ) != 0u;
            panelClipsVisibility.push_back( { pSprite, bWasVisible } );
            pSprite->setProperty( eFlashProperty::FP_Visible, bVisible );
        };

        for ( FlashSprite *pParent : parents ) {
            for ( FlashDisplayListEntry *pEntry =
                      pParent->getDisplayList()->getFirstEntry();
                  pEntry != nullptr; pEntry = pEntry->pNext ) {
                if ( pEntry->pSprite == nullptr || !pEntry->isSprite() ) {
                    continue;
                }

                // Unnamed sprites of an isolated clip parent are decoration
                // (e.g. the background of the isolated clip)
                const bool bKept =
                    std::find( keptSprites.begin(), keptSprites.end(),
                               pEntry->pSprite ) != keptSprites.end() ||
                    ( pEntry->pName[0] == '\0' &&
                      std::find( isolatedParents.begin(), isolatedParents.end(),
                                 pParent ) != isolatedParents.end() );
                setVisible( pEntry->pSprite, bKept );
            }
        }

        // Only sprites have a visibility flag
        for ( FlashSprite *pParent : isolatedParents ) {
            for ( FlashDisplayListEntry *pEntry =
                      pParent->getDisplayList()->getFirstEntry();
                  pEntry != nullptr; pEntry = pEntry->pNext ) {
                if ( pEntry->isSprite() ) {
                    continue;
                }

                panelHiddenEntries.push_back( { pParent, pEntry,
                                                pEntry->InstanceTransform,
                                                pEntry->Transform } );
                // Edit texts ignore the color transform
                for ( FlashTransform *pTransform :
                      { &pEntry->InstanceTransform, &pEntry->Transform } ) {
                    std::fill_n( pTransform->ScalarsFloat, 4, 0.0f );
                }
            }
        }
    }

    pPanelMovie = pMovie;
    pPanelMovie->IsMoviePaused &= ~2;
}

void FirstPersonMode::hideMoviePanel() {
    pDeferredPanelMovie = nullptr;
    deferredPanelClips.clear();
    if ( pPanelMovie == nullptr ) {
        return;
    }

    {
        ScopedMutexLock lock = gpFlash->scopedLock();
        for ( auto it = panelClipsVisibility.rbegin();
              it != panelClipsVisibility.rend(); ++it ) {
            it->first->setProperty( eFlashProperty::FP_Visible, it->second );
        }
        // The movie kept playing: skip entries removed since
        for ( const HiddenPanelEntry &hidden : panelHiddenEntries ) {
            for ( FlashDisplayListEntry *pEntry =
                      hidden.pParent->getDisplayList()->getFirstEntry();
                  pEntry != nullptr; pEntry = pEntry->pNext ) {
                if ( pEntry == hidden.pEntry ) {
                    pEntry->InstanceTransform = hidden.InstanceTransform;
                    pEntry->Transform = hidden.Transform;
                    break;
                }
            }
        }
    }
    panelClipsVisibility.clear();
    panelHiddenEntries.clear();

    if ( bActive ) {
        pPanelMovie->IsMoviePaused |= 2;
    }
    pPanelMovie = nullptr;
}

void ApplyCarSpecsGauges( FlashPlayer *pPlayer, const char *pPanelPath ) {
    static constexpr const char *kGauges[] = { "speed", "accel", "handling",
                                               "braking" };
    if ( pPlayer == nullptr ) {
        return;
    }

    const std::string basePath = std::string( pPanelPath ) + "/datas_base/";
    char value[512];
    for ( const char *pGauge : kGauges ) {
        const std::string variable = std::string( "/:cur_" ) + pGauge;
        if ( !pPlayer->getVariableAsString( variable.c_str(), value ) ) {
            continue;
        }

        const std::string gaugePath = basePath + "g_" + pGauge;
        FlashClip gauge;
        if ( pPlayer->getClipPlayer( ( gaugePath + "/gauge" ).c_str(),
                                     &gauge ) ) {
            gauge.setProperty( eFlashProperty::FP_ScaleX,
                               static_cast<float>( atof( value ) ) );
        }
        pPlayer->setVariableValueNonLinked( ( gaugePath + ":value" ).c_str(),
                                            value );
    }

    FlashClip group;
    if ( pPlayer->getVariableAsString( "/:cur_group", value ) &&
         pPlayer->getClipPlayer( ( basePath + "group" ).c_str(), &group ) ) {
        group.goToLabelAndPlay( value, false );
    }
}

void GatherParkedCarBodies( SceneCarPark &carPark,
                            std::vector<const JPH::Body *> &bodies ) {
    bodies.clear();
    for ( int32_t i = 0; i < carPark.getNumEntries(); i++ ) {
        if ( carPark.getEntry( i ).PlacementState !=
             SceneCarPark::CPPS_Placed ) {
            continue;
        }

        CarState *pCarState = carPark.getCarState( i );
        PhysicsVehicle *pPhysicsVehicle =
            ( pCarState != nullptr ) ? pCarState->getPhysicsVehicle() : nullptr;
        if ( pPhysicsVehicle != nullptr &&
             pPhysicsVehicle->getChassisBody() != nullptr ) {
            bodies.push_back( pPhysicsVehicle->getChassisBody() );
        }
    }
}

void FirstPersonMode::resumeOnClipLabels( FlashPlayer *pPlayer,
                                          const char *pClipPath,
                                          std::vector<const char *> labels,
                                          std::function<bool()> canResume,
                                          const char *pReturnLabel,
                                          const bool bHideUntilLeft ) {
    clearPendingResume();
    pendingResume.pPlayer = pPlayer;
    pendingResume.pClipPath = pClipPath;
    pendingResume.Labels = std::move( labels );
    pendingResume.CanResume = std::move( canResume );
    pendingResume.pReturnLabel = pReturnLabel;
    pendingResume.bHideUntilLeft = bHideUntilLeft;
    if ( bHideUntilLeft ) {
        hideReturnClips( pendingResume.pPlayer );
    }
}

void FirstPersonMode::cancelResume() { clearPendingResume(); }

void FirstPersonMode::clearPendingResume() {
    restoreReturnClips();
    pendingResume = PendingResume();
}

bool FirstPersonMode::isResumeClipReturning() const {
    if ( pendingResume.pReturnLabel == nullptr ||
         pendingResume.Labels.empty() ) {
        return false;
    }

    FlashClip clip;
    if ( !pendingResume.pPlayer->getClipPlayer( pendingResume.pClipPath,
                                                &clip ) ) {
        return false;
    }

    ScopedMutexLock lock = gpFlash->scopedLock();
    FlashResource *pPreviousResource = gpActiveFlashResource;
    gpActiveFlashResource = clip.pParent;

    const int32_t frame =
        clip.pSprite->getDisplayList()->getCurrentFrameIndex();
    const int32_t returnFrame =
        clip.pSprite->findLabel( pendingResume.pReturnLabel );
    const int32_t idleFrame =
        clip.pSprite->findLabel( pendingResume.Labels[0] );

    gpActiveFlashResource = pPreviousResource;
    return returnFrame > 0 && frame >= returnFrame && frame <= idleFrame;
}

void FirstPersonMode::hideReturnClips( FlashPlayer *pPlayer ) {
    FlashSprite *pRoot = pPlayer->getBoundFlashResource()->getRoot();

    ScopedMutexLock lock = gpFlash->scopedLock();
    for ( FlashDisplayListEntry *pEntry =
              pRoot->getDisplayList()->getFirstEntry();
          pEntry != nullptr; pEntry = pEntry->pNext ) {
        if ( pEntry->pSprite == nullptr || !pEntry->isSprite() ) {
            continue;
        }

        FlashSprite *pSprite = static_cast<FlashSprite *>( pEntry->pSprite );
        const bool bVisible =
            ( pSprite->getDisplayList()->getFlagsRW() & 1u ) != 0;
        if ( !bVisible ) {
            continue;
        }

        returnHiddenClips.push_back( { pSprite, bVisible } );
        pSprite->setProperty( eFlashProperty::FP_Visible, false );
    }
}

void FirstPersonMode::restoreReturnClips() {
    if ( returnHiddenClips.empty() ) {
        return;
    }

    {
        ScopedMutexLock lock = gpFlash->scopedLock();
        for ( auto it = returnHiddenClips.rbegin();
              it != returnHiddenClips.rend(); ++it ) {
            it->first->setProperty( eFlashProperty::FP_Visible, it->second );
        }
    }
    returnHiddenClips.clear();
}

bool FirstPersonMode::isResumeClipAtLabel() const {
    for ( const char *pLabel : pendingResume.Labels ) {
        if ( pendingResume.pPlayer->isClipAtLabel( pendingResume.pClipPath,
                                                   pLabel ) ) {
            return true;
        }
    }
    return false;
}

void FirstPersonMode::tickPendingResume( SceneInterior *pScene,
                                         EntityCinematic *pLoopCine ) {
    if ( bActive || pendingResume.pPlayer == nullptr ) {
        return;
    }

    if ( gpActiveGameMode != nullptr && gpActiveGameMode->hasRequestedExit() ) {
        clearPendingResume();
        return;
    }

    const bool bAtLabel = isResumeClipAtLabel();
    if ( !pendingResume.bLeftLabels ) {
        pendingResume.bLeftLabels = !bAtLabel;
        if ( pendingResume.bHideUntilLeft ) {
            if ( pendingResume.bLeftLabels ) {
                restoreReturnClips();
            } else {
                hideReturnClips( pendingResume.pPlayer );
            }
        }
        return;
    }

    if ( !returnHiddenClips.empty() || isResumeClipReturning() ) {
        hideReturnClips( pendingResume.pPlayer );
    }

    if ( bAtLabel && pScene != nullptr &&
         pScene->getState() == SceneInterior::SIS_Live &&
         ( !pendingResume.CanResume || pendingResume.CanResume() ) ) {
        OTDU_LOG_INFO( "First person: resuming walk mode\n" );
        enter( pScene, pLoopCine, true );
    }
}

void FirstPersonMode::tickAutoEnterHiding() {
    if ( pendingResume.pPlayer != nullptr ) {
        return;
    }

    const bool bExitRequested =
        gpActiveGameMode != nullptr && gpActiveGameMode->hasRequestedExit();
    const bool bWaiting = bAlwaysWalk && !bExitRequested && autoEnterPlayer &&
                          ( bActive ? bMenuSettling : bAutoEnterArmed );
    FlashPlayer *pPlayer = bWaiting ? autoEnterPlayer() : nullptr;
    const bool bPlayerReady =
        pPlayer != nullptr && pPlayer->getBoundFlashResource() != nullptr &&
        pPlayer->getBoundFlashResource()->getRoot() != nullptr;

    if ( bMenuSettling ) {
        menuSettlingTime += gpTimer->SystemDeltaTime;
        if ( !bPlayerReady || autoEnterCondition() ||
             menuSettlingTime >= kMenuSettlingTimeout ) {
            endMenuSettling();
            return;
        }

        MoviePlayer *pMovie = FindHUDMoviePlayer( pPlayer );
        if ( pMovie != nullptr ) {
            pMovie->IsMoviePaused &= ~2;
        }
    }

    if ( !bWaiting ) {
        restoreReturnClips();
        return;
    }

    if ( bPlayerReady ) {
        hideReturnClips( pPlayer );
    }
}

void FirstPersonMode::guardAutoEnterCamera() {
    if ( !bActive || autoEnteredTime >= kAutoEnterCameraGuardTime ) {
        return;
    }
    autoEnteredTime += gpTimer->SystemDeltaTime;

    CameraGame *pBoundCamera = gpCamera->getActiveCamera();
    if ( pActiveScene == nullptr || gpCamera->hasPendingCameraChange() ||
         pBoundCamera == pCamera ||
         pBoundCamera != pActiveScene->getInteriorCamera() ) {
        return;
    }

    OTDU_LOG_INFO( "First person: interior camera rebound after auto enter, "
                   "binding first person again\n" );
    pPreviousCamera = pBoundCamera;
    gpCamera->bindCamera( pCamera, 0, 0.0f );
}

void FirstPersonMode::endMenuSettling() {
    bMenuSettling = false;
    restoreReturnClips();
    if ( !bActive ) {
        return;
    }

    SetHUDMoviesPaused( true );
    if ( pDeferredPanelMovie != nullptr ) {
        showMoviePanel( pDeferredPanelMovie, deferredPanelClips );
    }
}

void FirstPersonMode::tick( SceneInterior *pScene,
                            EntityCinematic *pLoopCine ) {
    tickPendingResume( pScene, pLoopCine );

    const bool bSceneLive =
        pScene != nullptr && pScene->getState() == SceneInterior::SIS_Live;
    if ( !bSceneLive ) {
        rearmAutoEnter();
    }

    // The scene is live during the intro cinematic. The game mode only drops
    // its intro cinematic once it ended (it is not foreground yet while it
    // starts)
    const bool bIntroCinematicPending =
        gpActiveGMScene != nullptr &&
        ( gpActiveGMScene->getCinematicIntroI() != nullptr ||
          gpActiveGMScene->getIntroExteriorCinematic() != nullptr );
    const bool bCinematicPlaying =
        bSceneLive &&
        ( bIntroCinematicPending ||
          ( gpMngCinematics != nullptr &&
            gpMngCinematics->isOtherForegroundCinematicActive( pLoopCine ) ) );
    // The intro cinematic camera can be bound before the cinematic plays
    if ( !bSceneLive || bCinematicPlaying || !autoEnterCondition ||
         !autoEnterCondition() ) {
        autoEnterIdleTime = 0.0f;
    } else {
        autoEnterIdleTime += gpTimer->SystemDeltaTime;
    }

    // Camera changes are deferred to the camera tick: entering before the game
    // mode request is applied would get the first person camera overridden
    const CameraPath *pInteriorCamera =
        bSceneLive ? pScene->getInteriorCamera() : nullptr;
    const bool bInteriorCameraBound =
        pInteriorCamera != nullptr && gpCamera != nullptr &&
        gpCamera->getActiveCamera() == pInteriorCamera;
    // Interiors without a camera path (player house) start their loop
    // cinematic once the transition is over
    const bool bLoopCinematicPlaying =
        pLoopCine != nullptr && pLoopCine->isPlaying();
    const bool bIntroDone = bSceneLive && !bCinematicPlaying &&
                            gpCamera != nullptr &&
                            !gpCamera->hasPendingCameraChange() &&
                            ( bInteriorCameraBound || bLoopCinematicPlaying ||
                              autoEnterIdleTime >= kAutoEnterSettleTime );
    tickAutoEnterHiding();
    guardAutoEnterCamera();

    Device *pKeyboard = gEdDev.getDevice( eDeviceType::DT_Keyboard, 0 );
    const bool bTogglePressed =
        pKeyboard != nullptr &&
        IsChannelJustPressed( pKeyboard->getChannel( kToggleChannel ) );

    const bool bInputCaptured = IsFirstPersonInputCaptured();
    clickedCar = -1;
    triggeredMessage = FlashMessage();

    bool bInteractorHovered = false;
    if ( bActive && !bInputCaptured && hoveredCar == -1 ) {
        const Eigen::Vector3f eyePosition = pCamera->getWorldPosition();
        interactors.updateHovered( eyePosition,
                                   pCamera->getTarget() - eyePosition,
                                   kHoverMaxDistance );
        bInteractorHovered = interactors.getHovered() != -1;
    } else {
        interactors.clearHovered();
    }

    // The mouse button always selects, next to the interact action
    Device *pMouse = gEdDev.getDevice( eDeviceType::DT_Mouse, 0 );
    const InputChannel *pSelect =
        ( pMouse != nullptr ) ? pMouse->getChannel( kSelectChannel ) : nullptr;
    DeviceAction *pInteract = ( gpConfig != nullptr && gpConfig->pPlayerConfig )
                                  ? gpConfig->pPlayerConfig->pWalkInteract
                                  : nullptr;
    const bool bSelectPressed =
        ( pSelect != nullptr && IsChannelJustPressed( pSelect ) ) ||
        IsActionPressed( pInteract );
    const bool bSelectDown =
        ( pSelect != nullptr &&
          ( static_cast<uint8_t>( pSelect->Flags ) & 0x10u ) != 0u ) ||
        IsActionDown( pInteract );
    if ( !bActive || bInputCaptured || bMenuSettling ) {
        pressedCar = -1;
        pressedInteractor = -1;
    } else if ( bSelectPressed ) {
        pressedCar = hoveredCar;
        pressedInteractor =
            ( hoveredCar == -1 ) ? interactors.getHovered() : -1;
    } else if ( !bSelectDown ) {
        if ( pressedCar != -1 && pressedCar == hoveredCar ) {
            clickedCar = hoveredCar;
        } else if ( pressedInteractor != -1 &&
                    pressedInteractor == interactors.getHovered() ) {
            interactors.getHoveredMessage( triggeredMessage );
        }
        pressedCar = -1;
        pressedInteractor = -1;
    }

    if ( bActive ) {
        gEdSys.setRelativeMouseMode( !bInputCaptured );
        if ( !bInputCaptured ) {
            pCamera->updateLook();
            pointer.setHighlighted( hoveredCar != -1 || bInteractorHovered );
            pointer.draw( gpTimer->SystemDeltaTime );
            interactors.drawLabels( pCamera );
        }
    }

    if ( bInputCaptured ) {
        return;
    }

    // Menus opened from an interactor resume walk mode on their own
    const bool bAutoEnter = bAlwaysWalk && bAutoEnterArmed && !bActive &&
                            pendingResume.pPlayer == nullptr && bIntroDone &&
                            autoEnterCondition;
    if ( !bTogglePressed && !bAutoEnter ) {
        return;
    }

    if ( bActive ) {
        leave();
        return;
    }

    if ( !bSceneLive ) {
        return;
    }

    bAutoEnterArmed = false;
    enter( pScene, pLoopCine );
    autoEnteredTime = bAutoEnter ? 0.0f : kAutoEnterCameraGuardTime;

    if ( bAutoEnter && bActive && !autoEnterCondition() ) {
        OTDU_LOG_INFO( "First person: auto entered, menu settling\n" );
        bMenuSettling = true;
        menuSettlingTime = 0.0f;
        tickAutoEnterHiding();
    }
}

void FirstPersonMode::dispatchTriggeredMessage( MngFlash &mngFlash,
                                                FlashPlayer *pPlayer ) {
    if ( triggeredMessage == 0u ) {
        return;
    }

    const FlashMessage message = triggeredMessage;
    triggeredMessage = FlashMessage();
    if ( !messageHandler || !messageHandler( message ) ) {
        DispatchInteriorMessage( mngFlash, message, pPlayer );
    }
    const PendingResume resume = pendingResume;

    // Game mode transitions keep the walk camera until the game mode is
    // paused; anything else (menus, panels) needs the regular cursor back
    if ( gpActiveGameMode == nullptr ||
         !gpActiveGameMode->hasRequestedExit() ) {
        leave();
        pendingResume = resume;
    }
}

#ifdef OTDU_USE_IMGUI
void FirstPersonMode::drawInteractorsEditor( MngFlash &mngFlash,
                                             FlashPlayer *pPlayer ) {
    const bool bHasCamera = bActive && pCamera != nullptr;
    Eigen::Vector3f feetPosition = Eigen::Vector3f::Zero();
    if ( bHasCamera ) {
        if ( pCharacter != nullptr ) {
            feetPosition =
                gpPhysics->getCharacterPosition( pCharacter ).head<3>();
        } else {
            feetPosition = pCamera->getWorldPosition();
            feetPosition.y() -= pCamera->getEyeHeight();
        }
    }

    FlashMessage testMessage;
    bool bVolumesChanged = false;
    const bool bTestRequested =
        interactors.drawEditor( bHasCamera ? pCamera : nullptr, feetPosition,
                                testMessage, bVolumesChanged );
    if ( bVolumesChanged ) {
        rebuildCollision();
    }
    if ( bTestRequested ) {
        triggeredMessage = testMessage;
        dispatchTriggeredMessage( mngFlash, pPlayer );
    }
}
#endif
