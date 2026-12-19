#include "shared.h"
#include "mng_showcase_car_control.h"

#ifdef OTDU_SWITCH
#include "switch/menu_navigation.h"
#include "switch/showroom_input.h"
#endif

#include "config/gs_config.h"
#include "database/gs_database.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/vehicle_base.h"
#include "game/vehicle/vehicle_car.h"
#include "physics/vehicle/physics_vehicle.h"
#include "input/input_device.h"
#include "physics/gs_physics.h"
#include "render/camera/gs_camera.h"
#include "audio/vehicle/gs_vehicle_sound.h"

MngShowCaseCarControl gDbgMngShowCaseCarControl = {}; // DAT_016a8f80

static float gShowcaseDoorTimerA = -1.0f;     // DAT_00fab934
static float gShowcaseDoorTimerB = -1.0f;     // DAT_00fab938
static float gShowcaseDoorOpenDivisor = 5.2f; // DAT_00fab930

// Shared duration for door toggles and window rolls.
static constexpr float kAnimDuration = 2.0f; // DAT_00f416b0
                                             //
// Minimal hold time before a window stops part-way.
static constexpr float kWindowHoldThreshold = 0.2f; // DAT_00f41730
                                                    //
// Hashcodes used to classify the car body / windows from the DB.
static constexpr uint64_t kConvertibleBodyHashcodeA = 0x56760d;
static constexpr uint64_t kConvertibleBodyHashcodeB = 0x57fcad;

static constexpr float kCloseShowcaseDuration = 2.0f; // DAT_00f416b0

static inline void SetDoorSoundTracking( const CarState *pCarState,
                                         const bool bEnabled ) {
    if ( pCarState != nullptr && pCarState->getVehicleSound() != nullptr ) {
        pCarState->getVehicleSound()->bTrackDoors = bEnabled;
    }
}

static float EaseDoorPosition( float progress, bool bOpening ) {
    // FUN_0076fc80
    if ( !bOpening ) {
        // Closing.
        if ( progress >= 0.1f ) {
            return progress * ( 8.0f / 9.0f ) + ( 1.0f / 9.0f );
        }
        return progress * 2.0f;
    }
    // Opening.
    if ( progress >= 0.1f ) {
        return progress * ( 19.0f / 18.0f ) - ( 1.0f / 18.0f );
    }
    return progress * 0.5f;
}

static float UneaseDoorProgress( float position, bool bOpening ) {
    // FUN_0076fb00
    if ( bOpening ) {
        if ( position < 0.05f ) {
            return position * 2.0f;
        }
        return ( position - ( 1.0f / 18.0f ) ) * ( 18.0f / 19.0f );
    }
    if ( position < 0.2f ) {
        return position * 0.5f;
    }
    return ( position - ( 1.0f / 9.0f ) ) * ( 9.0f / 8.0f );
}

static float GetDoorAngle( const DoorState &door,
                           const bool bLeft,
                           const DBEntryCarPhysicsData *pDB ) {
    // FUN_0076fb70
    const float progress =
        Min( door.ElapsedTime, door.MoveDuration ) / door.MoveDuration;

    float aperture;
    if ( !door.bIsOpening ) {
        const float remaining = 1.0f - progress;
        aperture = ( remaining < 0.1f )
                       ? remaining * 2.0f
                       : remaining * ( 8.0f / 9.0f ) + ( 1.0f / 9.0f );
    } else {
        aperture = ( progress < 0.1f )
                       ? progress * 0.5f
                       : progress * ( 19.0f / 18.0f ) - ( 1.0f / 18.0f );
    }

    return bLeft ? -pDB->DoorMaxAngle * aperture : pDB->DoorMaxAngle * aperture;
}

static inline void
MoveWindow( WindowState &window, bool bOpening, float duration ) {
    // FUN_00770a20
    const float scaled =
        ( window.ElapsedTime * duration ) / window.MoveDuration;
    if ( window.bIsOpening == bOpening ) {
        window.ElapsedTime = scaled;
    } else {
        window.ElapsedTime = duration - scaled;
    }
    window.MoveDuration = duration;
    window.bIsOpening = bOpening;
    window.bPaused = false;
}

void ShowCasePhysControl::forwardInput( PhysicsVehicle &vehicle,
                                        float,
                                        int32_t ) {
    // FUN_00770030
    PlayerConfiguration *pCfg = gpConfig->pPlayerConfig;

    const float minAccel = bRev ? 1.0f : 0.0f;
    vehicle.setInput( Max( ReadActionAxis( pCfg->pCarAccel ), minAccel ), 0.0f,
                      0.0f );
    vehicle.setHandbrake( 1.0f );
    vehicle.setDrivingMode( PhysicsVehicle::DM_Parked );
    vehicle.setCurrentGear( 1 );
    pCfg->bCarReset = false;

    bHonking = IsActionDown( pCfg->pCarHorn ) || bHonk;
    vehicle.setBackView( IsActionDown( pCfg->pCarBackview ) || bBackView );
}

MngShowCaseCarControl::MngShowCaseCarControl()
    : Manager(),
      pVehicle( nullptr ),
      pCar( nullptr ),
      pPlayerVehicle( nullptr ),
      bEnabled( false ),
      bInVehicle( false ),
      bHasWindows( false ),
      bIsConvertible( false ),
      TimePressUp( 0.0f ),
      TimePressDown( 0.0f ),
      pSavedControl( nullptr ),
      pBankBuffer( nullptr ) {
    // FUN_0076ff40
    moveDoor( true, false, true, 0.0f );
    if ( !isBikeCategory() ) {
        RightDoor.bIsOpening = false;
        RightDoor.ElapsedTime = 1.0f;
        RightDoor.MoveDuration = 1.0f;
    }
    if ( bHasWindows ) {
        LeftWindow = WindowState();
        RightWindow = WindowState();
    }
}

MngShowCaseCarControl::~MngShowCaseCarControl() {}

bool MngShowCaseCarControl::isBikeCategory() const {
    if ( pVehicle == nullptr ) {
        return false;
    }
    const CarState *pState = pVehicle->getCarState();
    if ( pState == nullptr ) {
        return false;
    }
    DBEntryCarPhysicsData *pDB =
        gpDatabase->getCarDBEntry( pState->getCarID() );
    if ( pDB == nullptr ) {
        return false;
    }
    return gpDatabase->isBike( pDB );
}

void MngShowCaseCarControl::tick( float deltaTime, float ) {
    // FUN_00770a20
    if ( pVehicle == nullptr ) {
        return;
    }
    const CarState *pState = pVehicle->getCarState();
    if ( pState == nullptr || pCar == nullptr ) {
        return;
    }

    if ( bInVehicle ) {
        const_cast<CarState *>( pState )->getBody()->bHonking =
            physicsControl.bHonking;
    }

    DBEntryCarPhysicsData *pDB =
        gpDatabase->getCarDBEntry( pState->getCarID() );
    if ( pDB == nullptr ) {
        return;
    }
    const bool bCustomDoors = StringCmpI( pDB->Model.pAsString, "CC" ) == 0;

    if ( gShowcaseDoorTimerB > 0.0f ) {
        gShowcaseDoorTimerB -= deltaTime;
    }
    if ( gShowcaseDoorTimerA > 0.0f ) {
        gShowcaseDoorTimerA -= deltaTime;
    }
    const float autoDoor = gShowcaseDoorTimerA;

    // Advance and clamp the doors.
    LeftDoor.ElapsedTime =
        Min( LeftDoor.ElapsedTime + deltaTime, LeftDoor.MoveDuration );
    RightDoor.ElapsedTime =
        Min( RightDoor.ElapsedTime + deltaTime, RightDoor.MoveDuration );

    // Advance and clamp the windows (unless held part-way).
    if ( !LeftWindow.bPaused ) {
        LeftWindow.ElapsedTime += deltaTime;
    }
    if ( !RightWindow.bPaused ) {
        RightWindow.ElapsedTime += deltaTime;
    }
    LeftWindow.ElapsedTime =
        Min( LeftWindow.ElapsedTime, LeftWindow.MoveDuration );
    RightWindow.ElapsedTime =
        Min( RightWindow.ElapsedTime, RightWindow.MoveDuration );

    if ( bEnabled && gpConfig != nullptr &&
         gpConfig->pPlayerConfig != nullptr ) {
        PlayerConfiguration *pCfg = gpConfig->pPlayerConfig;
        DeviceAction *pUp = pCfg->pMenuUp;
        DeviceAction *pDown = pCfg->pMenuDown;
        DeviceAction *pLeft = pCfg->pMenuLeft;
        DeviceAction *pRight = pCfg->pMenuRight;

        auto flags = []( DeviceAction *action ) -> unsigned {
            return action ? action->Flags : 0u;
        };
        unsigned up = flags( pUp ), down = flags( pDown );
        unsigned left = flags( pLeft ), right = flags( pRight );
#ifdef OTDU_SWITCH
        if ( SwitchShowroom::view != SwitchShowroom::View::None ) {
            // Reserve the sticks for the camera. Consume the door edge once.
            auto dpad = []( SwitchMenu::Key k ) {
                unsigned bit = 1u << k;
                return ( SwitchShowroom::held & bit ? 1u : 0u ) |
                       ( SwitchShowroom::pressed & bit ? 8u : 0u );
            };
            up = dpad( SwitchMenu::Up );
            down = dpad( SwitchMenu::Down );
            left = dpad( SwitchMenu::Left );
            right = dpad( SwitchMenu::Right );
            SwitchShowroom::pressed = 0;
        }
#endif
        // Roll windows up / down on key press (edge).
        if ( up & 8u ) {
            TimePressUp = 0.0f;
            if ( bHasWindows ) {
                MoveWindow( LeftWindow, false, kAnimDuration );
                MoveWindow( RightWindow, false, kAnimDuration );
            }
        } else if ( down & 8u ) {
            TimePressDown = 0.0f;
            if ( bHasWindows ) {
                MoveWindow( LeftWindow, true, kAnimDuration );
                MoveWindow( RightWindow, true, kAnimDuration );
            }
        }

        // Hold-to-stop: a long enough press pauses the windows on release.
        if ( up & 1u ) {
            TimePressUp += deltaTime;
        } else if ( kWindowHoldThreshold < TimePressUp ) {
            LeftWindow.bPaused = true;
            RightWindow.bPaused = true;
            TimePressUp = 0.0f;
        }
        if ( down & 1u ) {
            TimePressDown += deltaTime;
        } else if ( kWindowHoldThreshold < TimePressDown ) {
            LeftWindow.bPaused = true;
            RightWindow.bPaused = true;
            TimePressDown = 0.0f;
        }

        // Toggle the left / right door on key press (edge).
        if ( left & 8u ) {
            moveDoor( true, !LeftDoor.bIsOpening, true, kAnimDuration );
        } else if ( right & 8u ) {
            moveDoor( false, !RightDoor.bIsOpening, true, kAnimDuration );
        }
    }

    const float leftDoorAngle = GetDoorAngle( LeftDoor, true, pDB );
    const float rightDoorAngle = GetDoorAngle( RightDoor, false, pDB );

    if ( bCustomDoors ) {
        const float maxAngle =
            ( 1.0f / gShowcaseDoorOpenDivisor ) * pDB->DoorMaxAngle;

        float leftTranslate;
        float leftRotate;
        if ( 0.0f - maxAngle <= autoDoor ) {
            leftRotate = 0.0f;
            leftTranslate = 0.0f - autoDoor;
        } else {
            leftTranslate = maxAngle;
            leftRotate = maxAngle + autoDoor;
        }
        pCar->setDoorTranslateAndRotate( 0, leftTranslate, leftRotate );

        float rightTranslate;
        float rightRotate;
        if ( autoDoor <= maxAngle ) {
            rightTranslate = autoDoor;
            rightRotate = 0.0f;
        } else {
            rightTranslate = maxAngle;
            rightRotate = autoDoor - maxAngle;
        }
        pCar->setDoorTranslateAndRotate( 1, rightTranslate, rightRotate );

        pCar->setLeftDoorOpen( leftDoorAngle, true );
        pCar->setRightDoorOpen( rightDoorAngle, true );
    } else {
        pCar->setLeftDoorOpen( leftDoorAngle, true );
        pCar->setRightDoorOpen( rightDoorAngle, true );
    }

    if ( bHasWindows && pCar != nullptr ) {
        pCar->setWindowOpenLeft( LeftWindow.getRoll() );
        pCar->setWindowOpenRight( RightWindow.getRoll() );
    }
}

void MngShowCaseCarControl::moveDoor( bool bLeft,
                                      bool bOpening,
                                      bool bApply,
                                      float duration ) {
    // FUN_0076fc80
    if ( isBikeCategory() ) {
        return;
    }

    DoorState &door = bLeft ? LeftDoor : RightDoor;
    const bool bWasOpening = door.bIsOpening;
    const float position =
        EaseDoorPosition( door.ElapsedTime / door.MoveDuration, bWasOpening );
    door.bIsOpening = bOpening;

    if ( duration == 0.0f ) {
        door.ElapsedTime = 1.0f;
        door.MoveDuration = 1.0f;
        return;
    }

    if ( bApply && ( door.ElapsedTime != door.MoveDuration ||
                     bWasOpening == bOpening ) ) {
        const float progress = UneaseDoorProgress( position, bOpening );
        if ( bWasOpening != bOpening ) {
            // Direction flipped: resume from the complementary point.
            door.ElapsedTime = duration - progress * duration;
            door.MoveDuration = duration;
            return;
        }
        door.ElapsedTime = progress * duration;
    } else {
        door.ElapsedTime = 0.0f;
    }
    door.MoveDuration = duration;
}

void MngShowCaseCarControl::setPlayerVehicleForceInterior( const bool bForce ) {
    // FUN_0076f930
    if ( pPlayerVehicle != nullptr ) {
        static_cast<VehicleController *>( pPlayerVehicle )
            ->setForceInterior( bForce );
    }
}

void MngShowCaseCarControl::setVehicle( VehicleBase *pVehicleBase ) {
    // FUN_0076fa20
    pCar = nullptr;
    pPlayerVehicle = nullptr;
    pVehicle = pVehicleBase;
    if ( pVehicleBase != nullptr ) {
        if ( pVehicleBase->getType() == VehicleBase::eType::VBT_Car ) {
            pCar = static_cast<VehicleCar *>( pVehicleBase );
        }
        if ( pVehicleBase->getType() == VehicleBase::eType::VBT_Car ||
             pVehicleBase->getType() == VehicleBase::eType::VBT_Bike ) {
            pPlayerVehicle = pVehicleBase;
        }
    }
    updateVehicleSpecs();
}

void MngShowCaseCarControl::updateVehicleSpecs() {
    // FUN_0076f990
    bIsConvertible = false;
    if ( pVehicle == nullptr ) {
        return;
    }
    const CarState *pState = pVehicle->getCarState();
    if ( pState == nullptr ) {
        return;
    }
    DBEntryCarPhysicsData *pDB =
        gpDatabase->getCarDBEntry( pState->getCarID() );
    if ( pDB == nullptr ) {
        return;
    }

    const GameDatabase &gameDB = gpDatabase->getGameDB();
    uint64_t bodyHash =
        gameDB.Databases[1].getHashcodeForPointer( pDB->CarBody.pAsRawPointer );
    if ( bodyHash == kConvertibleBodyHashcodeA ||
         bodyHash == kConvertibleBodyHashcodeB ) {
        bIsConvertible = true;
    }

    uint64_t windowsHash = gameDB.Databases[1].getHashcodeForPointer(
        pDB->WindowsType.pAsRawPointer );
    bHasWindows = ( windowsHash != kNoWindowsTypeHashcode );
}

void MngShowCaseCarControl::focusOn( VehicleBase *pVehicleBase ) {
    // FUN_00770ec0
    if ( pVehicle != nullptr && pVehicle != pVehicleBase ) {
        // Switching to a different vehicle: reset around the swap.
        updateVehicleSpecs();
        resetShowcase();
        setVehicle( pVehicleBase );
        resetShowcase();
    } else {
        // Same vehicle re-entered (keep door state) or first entry (reset).
        const bool bFirstEntry = ( pVehicle == nullptr );
        setVehicle( pVehicleBase );
        if ( bFirstEntry ) {
            resetShowcase();
        }
    }

    bEnabled = true;

    if ( gpCamera != nullptr ) {
        auto pBVar3 = gpCamera->findCameraWithMode( 6 );
        pBVar3->setfield_0x26c( 1 );
    }
}

void MngShowCaseCarControl::closeDoorsAndWindows() {
    // FUN_007706b0
    if ( pCar == nullptr ) {
        return;
    }

    moveDoor( true, false, true, 0.0f );
    if ( !isBikeCategory() ) {
        RightDoor.bIsOpening = false;
        RightDoor.ElapsedTime = 1.0f;
        RightDoor.MoveDuration = 1.0f;
    }

    if ( bHasWindows ) {
        LeftWindow = WindowState();
        RightWindow = WindowState();
    }

    if ( pCar->getCarState() == nullptr ) {
        return;
    }

    pCar->setLeftDoorOpen( 0.0f, true );
    pCar->setRightDoorOpen( 0.0f, true );
    if ( pCar->getType() == VehicleBase::eType::VBT_Car ) {
        pCar->setWindowOpenLeft( 0.0f );
        pCar->setWindowOpenRight( 0.0f );
    }
}

void MngShowCaseCarControl::restartWindows() {
    if ( !bHasWindows ) {
        return;
    }

    LeftWindow.bIsOpening = bIsConvertible;
    RightWindow.bIsOpening = bIsConvertible;
    LeftWindow.ElapsedTime = 1.0f;
    LeftWindow.MoveDuration = 1.0f;
    LeftWindow.bPaused = false;
    RightWindow.ElapsedTime = 1.0f;
    RightWindow.MoveDuration = 1.0f;
    RightWindow.bPaused = false;
}

void MngShowCaseCarControl::closeLeftDoor() {
    // FUN_00770990
    if ( pVehicle == nullptr || pCar == nullptr ) {
        return;
    }

    restartWindows();
    moveDoor( true, false, true, 0.0f );
    pCar->setLeftDoorOpen( 0.0f, true );

    SetDoorSoundTracking( pCar->getCarState(), true );
}

void MngShowCaseCarControl::openLeftDoor( VehicleBase *pVehicleBase ) {
    // FUN_0076fe90
    setVehicle( pVehicleBase );

    if ( pVehicle == nullptr ) {
        return;
    }

    SetDoorSoundTracking( pVehicle->getCarState(), false );

    restartWindows();
    moveDoor( true, true, true, 0.0f );
}

void MngShowCaseCarControl::resetShowcase() {
    // FUN_007707b0
    if ( pCar == nullptr ) {
        return;
    }

    moveDoor( true, false, true, 0.0f );
    if ( !isBikeCategory() ) {
        RightDoor.bIsOpening = false;
        RightDoor.ElapsedTime = 1.0f;
        RightDoor.MoveDuration = 1.0f;
    }

    if ( bHasWindows ) {
        LeftWindow.bIsOpening = bIsConvertible;
        RightWindow.bIsOpening = bIsConvertible;
        LeftWindow.ElapsedTime = 1.0f;
        LeftWindow.MoveDuration = 1.0f;
        LeftWindow.bPaused = false;
        RightWindow.ElapsedTime = 1.0f;
        RightWindow.MoveDuration = 1.0f;
        RightWindow.bPaused = false;
    }

    if ( pCar->getCarState() == nullptr ) {
        return;
    }

    DBEntryCarPhysicsData *pDB =
        gpDatabase->getCarDBEntry( pCar->getCarState()->getCarID() );
    const bool bCustomDoors =
        pDB != nullptr && StringCmpI( pDB->Model.pAsString, "CC" ) == 0;
    if ( !bCustomDoors ) {
        pCar->setLeftDoorOpen( 0.0f, true );
        pCar->setRightDoorOpen( 0.0f, true );
    } else {
        pCar->setDoorTranslateAndRotate( 0, 0.0f, 0.0f );
        pCar->setDoorTranslateAndRotate( 1, 0.0f, 0.0f );
        pCar->setLeftDoorOpen( 0.0f, true );
        pCar->setRightDoorOpen( 0.0f, true );
    }

    if ( pCar->getType() == VehicleBase::eType::VBT_Car ) {
        const float windowValue = bIsConvertible ? 1.0f : 0.0f;
        pCar->setWindowOpenLeft( windowValue );
        pCar->setWindowOpenRight( windowValue );
    }
}

void MngShowCaseCarControl::closeShowcase() {
    // FUN_00770110
    moveDoor( true, false, true, kCloseShowcaseDuration );
    if ( !isBikeCategory() ) {
        moveDoor( false, false, true, kCloseShowcaseDuration );
    }

    if ( bHasWindows ) {
        MoveWindow( LeftWindow, bIsConvertible, kCloseShowcaseDuration );
        MoveWindow( RightWindow, bIsConvertible, kCloseShowcaseDuration );
    }
}

void MngShowCaseCarControl::enterCar() {
    // FUN_0076fab0
    if ( bInVehicle ) {
        return;
    }
    bInVehicle = true;

    if ( pVehicle == nullptr ) {
        return;
    }

    PhysicsVehicle *pPhysicsVehicle =
        const_cast<CarState *>( pVehicle->getCarState() )->getPhysicsVehicle();

    PhysicsLock lock;
    pSavedControl = pPhysicsVehicle->getDrivingControl();
    pPhysicsVehicle->setDrivingControl( &physicsControl );
    pPhysicsVehicle->setDrivingMode( PhysicsVehicle::DM_Parked );
}

void MngShowCaseCarControl::leaveCar() {
    // FUN_0076fa60
    bInVehicle = false;

    if ( pVehicle == nullptr ) {
        return;
    }

    CarState *pCarState = const_cast<CarState *>( pVehicle->getCarState() );
    PhysicsVehicle *pPhysicsVehicle = pCarState->getPhysicsVehicle();

    PhysicsLock lock;
    physicsControl.bHonking = false;
    pCarState->getBody()->bHonking = false;
    pPhysicsVehicle->setBackView( false );
    pPhysicsVehicle->setDrivingControl( pSavedControl );
    pPhysicsVehicle->setDrivingMode( PhysicsVehicle::DM_Player );
    pPhysicsVehicle->setEngineState( eEngineState::ES_Off );
}
