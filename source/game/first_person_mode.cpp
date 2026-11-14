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
#include "game/gm_scene.h"
#include "game/scene_car_park.h"
#include "game/scene_interior.h"
#include "game/vehicle/car_state.h"
#include "game/scenaric/entity/entity_avatar.h"
#include "game/scenaric/entity/entity_cinematic.h"
#include "game/scenaric/gs_scenaric.h"
#include "input/ed_dev.h"
#include "input/input_device.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "render/camera/camera_first_person.h"
#include "render/camera/gs_camera.h"
#include "render/hierarchy_geometry.h"
#include "system/ed_sys.h"

// TODO: Should be an option in a new panel
// (e.g. Interior Navigation: [] TDU1 [x] TDU2)
static constexpr const char *kToggleChannel = "TAB";
static constexpr const char *kSelectChannel = "BUTTON_0";

// TODO: PLACEHOLDER
static constexpr float kHoverMaxDistance = 5.0f;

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
      pCollisionKey( nullptr ),
      pCollisionBody( nullptr ),
      extraCollisionBodies(),
      pointer(),
      hoverBodies(),
      hoverCarIndices(),
      hoveredCar( -1 ),
      clickedCar( -1 ),
      interactors(),
      triggeredMessage(),
      pPanelMovie( nullptr ),
      panelClipsVisibility(),
      hiddenAvatars(),
      spawnPosition( 0.0f, 0.0f, 0.0f, 1.0f ),
      hullMin( 0.0f, 0.0f, 0.0f, 1.0f ),
      hullMax( 0.0f, 0.0f, 0.0f, 1.0f ),
      hullNumTriangles( 0 ),
      pSpawnSource( "<none>" ),
      bActive( false ),
      bSavedFlashCursorVisible( false ) {}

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

void FirstPersonMode::removeCollision() {
    if ( pCollisionKey != nullptr && gpPhysics != nullptr ) {
        gpPhysics->removeStaticMesh( pCollisionKey );
    }
    pCollisionKey = nullptr;
    pCollisionBody = nullptr;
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
        for ( const float( &offset )[2] : kOffsets ) {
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
        float floorHeight = 0.0f;
        Eigen::Vector4f floorNormal = Eigen::Vector4f::Zero();
        if ( !gpPhysics->probeSurface( candidates[i], false, floorHeight,
                                       floorNormal ) ) {
            OTDU_LOG_DEBUG( "First person: candidate '%s' (%.1f %.1f %.1f) "
                            "-> no floor below\n",
                            candidateNames[i], candidates[i].x(),
                            candidates[i].y(), candidates[i].z() );
            continue;
        }

        const bool bUpFacing = floorNormal.y() > kMinFloorNormalY;
        const bool bInReach = floorHeight > candidates[i].y() - kMaxSpawnDrop;
        if ( !bUpFacing || !bInReach ) {
            OTDU_LOG_DEBUG( "First person: candidate '%s' (%.1f %.1f %.1f) -> "
                            "rejected (floor %.1f, normal %.2f %.2f %.2f)\n",
                            candidateNames[i], candidates[i].x(),
                            candidates[i].y(), candidates[i].z(), floorHeight,
                            floorNormal.x(), floorNormal.y(), floorNormal.z() );
            continue;
        }

        Eigen::Vector4f candidateSpawn = candidates[i];
        candidateSpawn.y() = floorHeight + kSpawnGroundClearance;

        gpPhysics->setCharacterPosition( pCharacter, candidateSpawn );

        for ( int32_t step = 0; step < kSpawnSettleSteps; step++ ) {
            gpPhysics->updateCharacter( pCharacter, Eigen::Vector3f::Zero(),
                                        kSpawnSettleStep );
        }

        const bool bSupported = gpPhysics->isCharacterOnGround( pCharacter );
        const Eigen::Vector4f settled =
            gpPhysics->getCharacterPosition( pCharacter );
        const bool bStayed =
            settled.y() > candidateSpawn.y() - kSpawnSettleMaxDrop;

        const float openSpace =
            ( bSupported && bStayed ) ? measureOpenSpace( settled ) : 0.0f;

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
                             EntityCinematic *pLoopCine ) {
    if ( bActive || pScene == nullptr || gpCamera == nullptr ) {
        return;
    }

    const bool bHasCollision = installCollision( pScene );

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

    if ( bHasCollision && gpPhysics != nullptr ) {
        pCharacter = gpPhysics->createCharacter( spawnPosition, kCapsuleRadius,
                                                 kCapsuleCylinderHeight );
        gpPhysics->setCharacterCollisionRestriction( pCharacter,
                                                     pCollisionBody );
        gpPhysics->setCharacterExtraCollisionBodies( pCharacter,
                                                     extraCollisionBodies );
    }

    interactors.bind( pScene );
    if ( !applyPlacedSpawn( viewDirection ) ) {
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
    if ( !bActive ) {
        return;
    }

    hideMoviePanel();

    bActive = false;
    hoveredCar = -1;
    clickedCar = -1;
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
                                      const char *pClipPath ) {
    hideMoviePanel();
    if ( !bActive || gpFlash == nullptr ) {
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

    // Sprites from the movie root down to the panel (e.g. /, /buy, /buy/data)
    std::vector<FlashSprite *> panelPath;
    panelPath.push_back( pPlayer->getBoundFlashResource()->getRoot() );
    const std::string clipPath = pClipPath;
    for ( size_t separator = clipPath.find( '/', 1 );;
          separator = clipPath.find( '/', separator + 1 ) ) {
        FlashClip clip;
        if ( !pPlayer->getClipPlayer( clipPath.substr( 0, separator ).c_str(),
                                      &clip ) ) {
            return;
        }
        panelPath.push_back( clip.pSprite );

        if ( separator == std::string::npos ) {
            break;
        }
    }

    {
        ScopedMutexLock lock = gpFlash->scopedLock();
        auto setVisible = [this]( FlashSprite *pSprite, const bool bVisible ) {
            const bool bWasVisible =
                ( pSprite->getDisplayList()->getFlagsRW() & 1u ) != 0u;
            panelClipsVisibility.push_back( { pSprite, bWasVisible } );
            pSprite->setProperty( eFlashProperty::FP_Visible, bVisible );
        };

        for ( size_t i = 0; i + 1 < panelPath.size(); i++ ) {
            for ( FlashDisplayListEntry *pEntry =
                      panelPath[i]->getDisplayList()->getFirstEntry();
                  pEntry != nullptr; pEntry = pEntry->pNext ) {
                if ( pEntry->pSprite == nullptr || !pEntry->isSprite() ) {
                    continue;
                }

                setVisible( pEntry->pSprite,
                            pEntry->pSprite == panelPath[i + 1] );
            }
        }
    }

    pPanelMovie = pMovie;
    pPanelMovie->IsMoviePaused &= ~2;
}

void FirstPersonMode::hideMoviePanel() {
    if ( pPanelMovie == nullptr ) {
        return;
    }

    {
        ScopedMutexLock lock = gpFlash->scopedLock();
        for ( auto it = panelClipsVisibility.rbegin();
              it != panelClipsVisibility.rend(); ++it ) {
            it->first->setProperty( eFlashProperty::FP_Visible, it->second );
        }
    }
    panelClipsVisibility.clear();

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

void FirstPersonMode::tick( SceneInterior *pScene,
                            EntityCinematic *pLoopCine ) {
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

    if ( bActive && !bInputCaptured &&
         ( hoveredCar != -1 || bInteractorHovered ) ) {
        Device *pMouse = gEdDev.getDevice( eDeviceType::DT_Mouse, 0 );
        if ( pMouse != nullptr &&
             IsChannelJustPressed( pMouse->getChannel( kSelectChannel ) ) ) {
            if ( hoveredCar != -1 ) {
                clickedCar = hoveredCar;
            } else {
                interactors.getHoveredMessage( triggeredMessage );
            }
        }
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

    if ( !bTogglePressed ) {
        return;
    }

    if ( bActive ) {
        leave();
        return;
    }

    if ( pScene == nullptr || pScene->getState() != SceneInterior::SIS_Live ) {
        return;
    }

    enter( pScene, pLoopCine );
}

void FirstPersonMode::dispatchTriggeredMessage( MngFlash &mngFlash,
                                                FlashPlayer *pPlayer ) {
    if ( triggeredMessage == 0u ) {
        return;
    }

    const FlashMessage message = triggeredMessage;
    triggeredMessage = FlashMessage();
    DispatchInteriorMessage( mngFlash, message, pPlayer );

    // Game mode transitions keep the walk camera until the game mode is
    // paused; anything else (menus, panels) needs the regular cursor back
    if ( gpActiveGameMode == nullptr ||
         !gpActiveGameMode->hasRequestedExit() ) {
        leave();
    }
}

#ifdef OTDU_USE_IMGUI
void FirstPersonMode::drawInteractorsEditor( MngFlash &mngFlash,
                                             FlashPlayer *pPlayer ) {
    Eigen::Vector3f eyePosition = Eigen::Vector3f::Zero();
    Eigen::Vector3f viewDirection = Eigen::Vector3f::Zero();
    Eigen::Vector3f feetPosition = Eigen::Vector3f::Zero();
    if ( bActive && pCamera != nullptr ) {
        eyePosition = pCamera->getWorldPosition();
        viewDirection = pCamera->getTarget() - eyePosition;
        if ( pCharacter != nullptr ) {
            feetPosition =
                gpPhysics->getCharacterPosition( pCharacter ).head<3>();
        } else {
            feetPosition = eyePosition;
            feetPosition.y() -= pCamera->getEyeHeight();
        }
    }

    FlashMessage testMessage;
    if ( interactors.drawEditor( eyePosition, viewDirection, feetPosition,
                                 testMessage ) ) {
        triggeredMessage = testMessage;
        dispatchTriggeredMessage( mngFlash, pPlayer );
    }
}
#endif
