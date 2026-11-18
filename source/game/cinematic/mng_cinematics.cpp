#include "shared.h"
#include "mng_cinematics.h"

#include "game/scenaric/entity/entity_cinematic.h"
#include "game/gm_base.h"
#include "game/scenaric/gs_scenaric.h"
#include "config/gs_config.h"
#include "input/input_device.h"
#include "input/gs_device.h"
#include "flash/modal_message_box.h"
#include "physics/gs_physics.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/sector_manager.h"
#include "world/streaming_manager.h"

MngCinematics *gpMngCinematics = nullptr; // DAT_010e7fd0

static constexpr float kProbeLift = 1.0f; // FLOAT_00f4165c

static Eigen::Vector3f GetWorldShiftOrigin() {
    if ( gpWorldStreaming != nullptr && gpWorldStreaming->isEnabled() ) {
        return gpWorldStreaming->getPosition().head<3>();
    }
    return Eigen::Vector3f::Zero();
}

void ProjectActorOnGround( Entity *pActor,
                           bool bRebaseOnWorldShift,
                           bool bQueryPhysics ) {
    // FUN_007e4c50
    if ( pActor == nullptr ) {
        return;
    }

    Matrix4x4f_t matrix = pActor->getModelMatrix();
    if ( bRebaseOnWorldShift ) {
        matrix.row( 3 ).head<3>() += GetWorldShiftOrigin();
    }
    matrix( 3, 1 ) += kProbeLift;
    const Eigen::Vector4f probe = matrix.row( 3 ).transpose();

    float groundHeight = kNoSurfaceSentinel;
    if ( bQueryPhysics ) {
        Eigen::Vector4f normal;
        gpPhysics->probeSurface( probe, false, groundHeight, normal, true );
        const float heightmapHeight = SampleHeightmapSurface( probe, &normal );
        if ( heightmapHeight != kNoSurfaceSentinel &&
             groundHeight < heightmapHeight &&
             heightmapHeight < probe.y() + kProbeLift ) {
            groundHeight = heightmapHeight;
        }
    } else {
        groundHeight = SampleHeightmapSurface( probe, nullptr );
    }

    if ( groundHeight <= kNoSurfaceSentinel ) {
        return;
    }

    matrix.row( 3 ).head<3>() -= GetWorldShiftOrigin();
    matrix( 3, 1 ) = groundHeight;
    matrix( 3, 3 ) = 1.0f;
    pActor->setTransform( matrix, false );
}

MngCinematics::MngCinematics()
    : Manager(),
      StreamingCallback(),
      pActiveCinematic( nullptr ),
      bIsValid( false ),
      numCinematics( 0 ) {
    // FUN_006de670
    pCinematics.fill( nullptr );
    gpMngCinematics = this;
}

MngCinematics::~MngCinematics() {
    // FUN_006de620
    if ( gpMngCinematics == this ) {
        gpMngCinematics = nullptr;
    }
}

bool MngCinematics::initialize( TestDriveGameInstance * ) {
    // FUN_006de400
    bIsValid = true;
    return true;
}

void MngCinematics::tickCinematics( float deltaTime, float totalTime ) {
    // FUN_006de720
    PlayerConfiguration *pPlayerConfig =
        ( gpConfig != nullptr ) ? gpConfig->pPlayerConfig : nullptr;

    bool bVar6 = gpActiveGameMode->isMessageBoxVisible();

    EntityCinematic *pSVar2 = pActiveCinematic;
    if ( ( ( ( pSVar2 != nullptr ) &&
             ( ( pSVar2->getFlags() >> 2 & 1 ) != 0 ) ) &&
           ( pSVar2->isLooping() == false ) ) &&
         ( bVar6 == '\0' ) && pPlayerConfig != nullptr ) {
        const bool bSkipRequested =
            IsActionReleased( pPlayerConfig->pMenuPause ) ||
            IsActionPressed( pPlayerConfig->pMenuValidate ) ||
            ( gpDevice != nullptr &&
              IsChannelJustPressed(
                  gpDevice->getMouseState().pChannelButton0 ) );

        if ( bSkipRequested && gpFlashMessageBox != nullptr &&
             !gpFlashMessageBox->FUN_00403100() && pSVar2->isSkippable() ) {
            CinematicPlayer *pInterface = pSVar2->getGameModeInterface();
            if ( pInterface != nullptr ) {
                const float fadeStart =
                    pSVar2->getDuration() - pSVar2->getFadeTime() * 0.001f;
                if ( pSVar2->getTime() < fadeStart ) {
                    pInterface->executeAction( CE_StartEndFade, pSVar2 );
                }
            }

            pSVar2->markSkipped();
            if ( pSVar2->stopsWhenSkipped() ) {
                pSVar2->stop( false );
            }
        }

        ClearActionFlags( pPlayerConfig->pMenuPause );
        ClearActionFlags( pPlayerConfig->pMenuValidate );
    }

    for ( EntityCinematic *pCinematic : pCinematics ) {
        if ( pCinematic != nullptr ) {
            pCinematic->tick( nullptr, deltaTime, totalTime );
        }
    }
}

void MngCinematics::pause() {
    // FUN_006de6e0
    bIsValid = false;
    for ( EntityCinematic *pCinematic : pCinematics ) {
        if ( pCinematic != nullptr ) {
            pCinematic->setPaused( false );
            pCinematic->stop( true );
        }
    }
}

void MngCinematics::addPlayingCinematic( EntityCinematic *pCinematic ) {
    // FUN_006de530
    for ( EntityCinematic *&pSlot : pCinematics ) {
        if ( pSlot == nullptr ) {
            pSlot = pCinematic;
            if ( pCinematic->hasFocus() ) {
                pActiveCinematic = pCinematic;
                numCinematics++;
            }
            return;
        }
    }
}

EntityCinematic *MngCinematics::findFocusedPlayingCinematic() const {
    // FUN_007941f0 (inlined)
    for ( EntityCinematic *pCinematic : pCinematics ) {
        if ( pCinematic == nullptr ) {
            continue;
        }
        if ( ( pCinematic->getFlags() & 4u ) != 0 && pCinematic->hasFocus() ) {
            return pCinematic;
        }
    }

    return nullptr;
}

bool MngCinematics::isOtherForegroundCinematicActive(
    const EntityCinematic *pIgnored ) const {
    for ( const EntityCinematic *pCinematic : pCinematics ) {
        if ( pCinematic == nullptr || pCinematic == pIgnored ||
             !pCinematic->hasFocus() ) {
            continue;
        }
        if ( ( pCinematic->getFlags() & ( 4u | 1u ) ) != 0 ) {
            return true;
        }
    }
    return false;
}

void StopActiveForegroundCinematic() {
    // FUN_007698f0 / FUN_007676e0 (inlined)
    if ( gpMngCinematics == nullptr ||
         !gpMngCinematics->isCinematicPlaying( CT_Foreground, false, true ) ) {
        return;
    }

    EntityCinematic *pActiveCinematic = gpMngCinematics->getActiveCinematic();
    if ( pActiveCinematic != nullptr ) {
        pActiveCinematic->stop( true );
    }
}

bool MngCinematics::isCinematicPlaying( eCinematicType type,
                                        bool bRequireAudio,
                                        bool bIncludeRequested ) const {
    // FUN_006de410
    EntityCinematic *pFound = nullptr;
    for ( EntityCinematic *pCinematic : pCinematics ) {
        if ( pFound != nullptr ) {
            break;
        }
        if ( pCinematic == nullptr ) {
            continue;
        }

        const uint32_t flags = pCinematic->getFlags();
        const bool bRunning =
            ( flags & 4u ) != 0 || ( bIncludeRequested && ( flags & 1u ) != 0 );
        if ( !bRunning ) {
            continue;
        }

        switch ( type ) {
        case CT_All:
            pFound = pCinematic;
            break;
        case CT_Background:
            if ( !pCinematic->hasFocus() ) {
                pFound = pCinematic;
            }
            break;
        case CT_Foreground:
            if ( pCinematic->hasFocus() ) {
                pFound = pCinematic;
            }
            break;
        }
    }

    if ( pFound != nullptr && bRequireAudio ) {
        return pFound->hasMusicEmitter() ||
               pFound->getCinResCollection().getNumVoiceEmitters() > 0;
    }

    return pFound != nullptr;
}

void MngCinematics::removeCinematic( EntityCinematic *pCinematic ) {
    // FUN_006de4d0
    for ( EntityCinematic *&pSlot : pCinematics ) {
        if ( pSlot == pCinematic ) {
            if ( pCinematic->hasFocus() ) {
                pActiveCinematic = nullptr;
                numCinematics--;
            }
            pSlot = nullptr;
            CinematicPlayer *pGMInterface = pCinematic->getGameModeInterface();
            if ( pGMInterface != nullptr ) {
                pGMInterface->executeAction( CE_Removed, pCinematic );
            }
            return;
        }
    }
}

bool MngCinematics::onWorldStreamed( Eigen::Vector4f *pOffset,
                                     Eigen::Vector4f *,
                                     Eigen::Vector4f * ) {
    // FUN_006de580
    for ( EntityCinematic *pCinematic : pCinematics ) {
        if ( pCinematic == nullptr ) {
            continue;
        }

        CinResCollection &player = pCinematic->getCinResCollection();
        if ( player.hasBaseMatrix() ) {
            player.translateBaseMatrix( -pOffset->head<3>() );
        }
    }
    return true;
}
