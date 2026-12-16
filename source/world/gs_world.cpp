#include "shared.h"
#include "gs_world.h"
#include "core/frame_hitch_tracker.h"
#include "otdu_lights.h"

#include "config/gs_config.h"
#include "filesystem/gs_file.h"
#include "game/scenaric/gs_scenaric.h"
#include "physics/gs_physics.h"
#include "gs_world_streaming.h"
#include "streaming_manager.h"
#include "debug/debug_streaming.h"
#ifdef OTDU_USE_IMGUI
#include "debug/debug_object_picker.h"
#endif

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

GSWorld gWorld = {}; // DAT_00fa47a0
GSWorld *gpWorld = nullptr;

GSWorld::GSWorld()
    : GameSystem(),
      pStreamingManager( nullptr ),
      bEnabled( true ),
      bForceUpdate( false ),
      bDirtyStreaming( false ),
      bAreaStreamingEnabled( true ),
      bIsCameraDirty( false ) {
    // FUN_009de240
    OTDU_ASSERT( gpWorld == nullptr );
    gpWorld = this;
}

GSWorld::~GSWorld() {
    // FUN_009ea780
}

FileCollection3D &GSWorld::getCollection3D() {
    OTDU_ASSERT( pStreamingManager != nullptr );
    return pStreamingManager->getLevel().getGlobalCollection();
}

bool GSWorld::isWorldLoaded() const {
    return pStreamingManager != nullptr && pStreamingManager->isFirstInitDone();
}

static bool IsSectorPhysicsInstalled( const Sector &sector ) {
    // FUN_00705870
    // This is done asynchronously in the original pcode (NOP here).
    (void)sector;
    return true;
}

static inline bool IsSectorReady( const Sector &sector ) {
    return sector.state == 3 || ( sector.bank.isLoaded() && sector.state == 1 &&
                                  IsSectorPhysicsInstalled( sector ) );
}

bool GSWorld::isStreamedAround( const Eigen::Vector4f *pPosition,
                                const bool bCheckCurrentArea,
                                const bool bCheckNeighbourSectors ) const {
    // FUN_007cb770
    if ( pStreamingManager == nullptr ) {
        return false;
    }

    SectorManager &sectorManager = pStreamingManager->sectorManager;
    const Sector *pSector = sectorManager.getSectorAtPosition( *pPosition );
    const bool bSectorReady = pSector != nullptr && IsSectorReady( *pSector );

    bool bAreaReady = true;
    if ( bCheckCurrentArea ) {
        const Area *pArea = pStreamingManager->areaGrid.pCurrentArea;
        bAreaReady =
            pArea != nullptr && pArea->bank.isLoaded() && pArea->state == 1;
    }

    bool bNeighboursReady = true;
    if ( bCheckNeighbourSectors ) {
        for ( const Sector &sector : sectorManager.sectors ) {
            if ( &sector != pSector && !IsSectorReady( sector ) ) {
                bNeighboursReady = false;
                break;
            }
        }
    }

    return bSectorReady && bAreaReady && bNeighboursReady;
}

bool GSWorld::initialize( TestDriveGameInstance *param_1 ) {
    // FUN_007cc150
    pGameInstance = param_1;
    bPaused = false;

    pStreamingManager = new StreamingManager( 8, 8, 9, 11 );

    Eigen::Vector4f spawnPosition = gpScenaric->getDefaultStartPosition();
    setPlayerPosition( &spawnPosition );

    if ( gpWorldStreaming->isEnabled() ) {
        gpWorldStreaming->setPosition( Eigen::Vector4f(
            spawnPosition.x(), 0.0f, spawnPosition.z(), 0.0f ) );
    }

    Eigen::Vector4f streamPosition =
        previousTransformMatrix.row( 3 ).transpose();
    setStreamingPosition( &streamPosition );

    pStreamingManager->sectorManager.bStreamSector = true;
    gpWorldStreaming->updateStreaming();
    pStreamingManager->initialize( pStreamPosition );
    return true;
}

void GSWorld::tick( float totalTime, float deltaTime ) {
    // FUN_007cc060
    if ( bEnabled && !gpConfig->pPlayerConfig->bCarReset &&
         pStreamingManager != nullptr && pStreamPosition != nullptr ) {
        {
            ScopedHitchTrace traceStreaming( "world.tick" );
            pStreamingManager->tick( pStreamPosition, totalTime, deltaTime );
        }
        UpdateOTDULights();     // OTDU_ADDITION
        UpdateOTDUHeadlights(); // OTDU_ADDITION
        if ( bDirtyStreaming ) {
            gpFile->flushPendingAsync();
            bDirtyStreaming = false;
        }
        bForceUpdate = true;
    }
}

void GSWorld::terminate() {
    // FUN_007cc0f0
    ReleaseOTDULightGlows(); // OTDU_ADDITION
    if ( pStreamingManager != nullptr ) {
        pStreamingManager->shutdown();
        delete pStreamingManager;
        pStreamingManager = nullptr;
    }
}

void GSWorld::draw( float deltaTime ) {
    // FUN_007cbef0
#if 0
    TestDrive::BeginObjectPickerFrame(); // OTDU_ADDITION
#endif
    if ( bEnabled ) {
        if ( !gpConfig->pPlayerConfig->bCarReset &&
             pStreamingManager != nullptr && pStreamPosition != nullptr ) {
            if ( bForceUpdate ) {
                pStreamingManager->render();
                DrawOTDULightGlows(); // OTDU_ADDITION
            }
        }
        bForceUpdate = false;
    }
}

void GSWorld::pushGlobal2DM( Render2DM *pRender2DM ) {
    OTDU_ASSERT( pRender2DM );
    collection2D.register2DM( pRender2DM );
}

void GSWorld::pushGlobal2DB( Render2DB *pRender2DB ) {
    OTDU_ASSERT( pRender2DB );
    collection2D.register2DB( pRender2DB );
}

void GSWorld::removeGlobal2DB( Render2DB *pRender2DB ) {
    collection2D.unregister2DB( pRender2DB );
}

void GSWorld::removeGlobal2DM( Render2DM *pRender2DM ) {
    collection2D.unregister2DM( pRender2DM );
}

void GSWorld::bindWorldBitmapReferences( Render2DM *pRender2DM ) {
    // FUN_00505700
    collection2D.bindBitmapReferences( pRender2DM );

    if ( pStreamingManager != nullptr ) {
        Level &level = pStreamingManager->getLevel();
        level.getCommonBitmapCollection2D().bindBitmapReferences( pRender2DM );
        level.getGroundBitmapCollection2D().bindBitmapReferences( pRender2DM );
    }
}

void GSWorld::setEnabled( bool param_1 ) { bEnabled = param_1; }

bool GSWorld::computeGroundColor( Eigen::Vector4f *pOutColor,
                                  const Eigen::Vector4f *pWorldPos,
                                  const uint32_t flags ) {
    // FUN_007cb9d0
    return pStreamingManager->computeGroundColor( pOutColor, pWorldPos, flags );
}

bool GSWorld::computeGroundColorPacked( ColorRGBA *pOutColor,
                                        const Eigen::Vector4f *pWorldPos,
                                        const uint32_t flags ) {
    // FUN_007cbd10
    Eigen::Vector4f color;
    if ( !computeGroundColor( &color, pWorldPos, flags ) ) {
        return false;
    }

    auto toByte = []( float channel ) -> uint8_t {
        return static_cast<uint8_t>(
            static_cast<uint32_t>( channel * 255.0f ) );
    };

    pOutColor->R = toByte( color.x() );
    pOutColor->G = toByte( color.y() );
    pOutColor->B = toByte( color.z() );
    pOutColor->A = 0xff;
    return true;
}

void GSWorld::setPlayerPosition( const Eigen::Vector4f *pPosition ) {
    // FUN_007cba90
    previousTransformMatrix.row( 0 ) << -1.0f, 0.0f, 0.0f, 0.0f;
    previousTransformMatrix.row( 1 ) << 0.0f, 1.0f, 0.0f, 0.0f;
    previousTransformMatrix.row( 2 ) << 0.0f, 0.0f, -1.0f, 0.0f;
    previousTransformMatrix.row( 3 ) = pPosition->transpose();
}

void GSWorld::setStreamingPosition( Eigen::Vector4f *pPosition ) {
    // FUN_007cbdf0
    if ( !bAreaStreamingEnabled ) {
        return;
    }

    OTDU_ASSERT( pPosition );
    pStreamPosition = &staticStreamPosition;
    staticStreamPosition = *pPosition;

    gpPhysics->setWorldOrigin( pStreamPosition );
    if ( gpWorldStreaming->isStreamingActive() ) {
        gpWorldStreaming->setStreamCenterPosition( *pPosition );
        gpWorldStreaming->updateStreaming();
    }
}

void GSWorld::setStreamingPositionPtr( Eigen::Vector4f *pPosition ) {
    // FUN_007cbe70
    if ( !bAreaStreamingEnabled ) {
        return;
    }

    pStreamPosition = pPosition;
    if ( pPosition != nullptr ) {
        gpPhysics->setWorldOrigin( pPosition );
    }

    if ( gpWorldStreaming->isStreamingActive() ) {
        gpWorldStreaming->setStreamCenter( pPosition );
        if ( pPosition != nullptr ) {
            gpWorldStreaming->updateStreaming();
        }
    }
}

void GSWorld::pause() {
    // FUN_007cbfc0
    pStreamingManager->pause();
}

void GSWorld::reset() {
    // FUN_007cc000
    pStreamingManager->resume();
}

#ifdef OTDU_USE_IMGUI
#include "render/camera/gs_camera.h"

void GSWorld::drawDebug( float deltaTime ) {
#if 0
    TestDrive::DrawObjectPickerPanel();
#endif

    StreamingManager *pStreaming = getStreamingManager();
    if ( pStreaming == nullptr ) {
        ImGui::TextDisabled( "No active world streaming." );
    } else {
        ImGui::Text( "Camera Position (Sector): %.3f %.3f %.3f| Camera "
                     "Position "
                     "(World): %.3f %.3f %.3f | GSWorld Stream Position: "
                     "%.3f %.3f %.3f",
                     gpCamera->getActiveCamera()->getWorldPositionOffset().x(),
                     gpCamera->getActiveCamera()->getWorldPositionOffset().y(),
                     gpCamera->getActiveCamera()->getWorldPositionOffset().z(),
                     gpCamera->getActiveCamera()->getWorldPosition().x(),
                     gpCamera->getActiveCamera()->getWorldPosition().y(),
                     gpCamera->getActiveCamera()->getWorldPosition().z(),
                     gpWorld->getStreamPosition()->x(),
                     gpWorld->getStreamPosition()->y(),
                     gpWorld->getStreamPosition()->z() );

        // Streaming-grid state — reveals whether the stream position is
        // actually driving the sector grid (e.g. with the fly camera).
        SectorManager &sm = pStreaming->sectorManager;
        Sector *pCur = sm.pCurrentSector;
        ImGui::Text( "bStreamSector=%d  bField5=%d  pCurrentSector=%s",
                     sm.bStreamSector, sm.bField5,
                     pCur != nullptr ? "set" : "null" );
        if ( pCur != nullptr ) {
            ImGui::Text( "Current cell: area(%d,%d) sector(%d,%d)",
                         pCur->installedArea.posX, pCur->installedArea.posY,
                         pCur->installedSector.posX,
                         pCur->installedSector.posY );
        }
        GridPos2D dbgSector;
        GridPos2D dbgArea;
        const bool bOnGrid =
            sm.computeCell( *gpWorld->getStreamPosition(), dbgSector, dbgArea );
        ImGui::Text( "Stream pos -> cell: %s area(%d,%d) sector(%d,%d)",
                     bOnGrid ? "on-grid" : "OFF-GRID", dbgArea.posX,
                     dbgArea.posY, dbgSector.posX, dbgSector.posY );

        // Per-sector state (0=free 1=loaded 2=loading 3=off-grid). Any
        // sector stuck at 2 makes updateSectorStreaming bail every
        // frame (the mid-load guard), freezing the grid.
        char stateBuf[96];
        int stateOff =
            snprintf( stateBuf, sizeof( stateBuf ), "Sector states:" );
        for ( const Sector &s : sm.sectors ) {
            if ( stateOff >= (int)sizeof( stateBuf ) ) {
                break;
            }
            stateOff +=
                snprintf( stateBuf + stateOff, sizeof( stateBuf ) - stateOff,
                          " %d", s.state );
        }
        ImGui::TextUnformatted( stateBuf );

        ImGui::TextUnformatted( "Shift streaming centre:" );

        auto shiftButton = [&]( const char *pLabel,
                                eCardinalDirection direction ) {
            if ( ImGui::Button( pLabel, ImVec2( 40.0f, 0.0f ) ) ) {
                TestDrive::DebugShiftStreaming( pStreaming, direction );
            }
        };
        auto spacer = [&]() { ImGui::Dummy( ImVec2( 40.0f, 0.0f ) ); };

        // Compass layout (the original only exposes the diagonals +
        // E/W).
        shiftButton( "NW", CD_NorthWest );
        ImGui::SameLine();
        spacer();
        ImGui::SameLine();
        shiftButton( "NE", CD_NorthEast );

        shiftButton( "W", CD_West );
        ImGui::SameLine();
        spacer();
        ImGui::SameLine();
        shiftButton( "E", CD_East );

        shiftButton( "SW", CD_SouthWest );
        ImGui::SameLine();
        spacer();
        ImGui::SameLine();
        shiftButton( "SE", CD_SouthEast );

        // Drive the stream centre from the free camera so a remote sector can
        // be loaded with freecam.
        static bool sFollowCamera = false;
        ImGui::Checkbox( "Stream follows camera", &sFollowCamera );
        const bool bClicked = ImGui::Button( "Recenter @ camera" );
        if ( sFollowCamera || bClicked ) {
            const Eigen::Vector3f camPos =
                gpCamera->getActiveCamera()->getWorldPosition();
            pStreaming->requestDebugJump(
                Eigen::Vector4f( camPos.x(), camPos.y(), camPos.z(), 1.0f ) );
        }

        // Jump the stream centre to a named cell (areaX, areaY, sectorX,
        // sectorY) regardless of where the camera is.
        static int sCell[4] = { 0, 0, 0, 0 };
        ImGui::PushItemWidth( 200.0f );
        ImGui::InputInt4( "areaXY / sectorXY", sCell );
        ImGui::PopItemWidth();
        if ( ImGui::Button( "Jump to cell" ) ) {
            const GridPos2D areaCell{ sCell[0], sCell[1] };
            const GridPos2D sectorCell{ sCell[2], sCell[3] };
            Eigen::Vector4f pos = Eigen::Vector4f::Zero();
            pStreaming->computeCellWorldPosition( pos, sectorCell, areaCell );
            pStreaming->requestDebugJump( pos );
        }
    }
}
#endif
