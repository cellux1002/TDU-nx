#include "shared.h"
#include "camera_first_person.h"

#include "config/gs_config.h"
#include "core/maths_helper.h"
#include "gs_timer.h"
#include "system/ed_sys.h"
#include "input/ed_dev.h"
#include "input/input_device.h"
#include "physics/gs_physics.h"
#include "gs_camera.h"

#include "game/gm_base.h"
#include "game/gm_scene.h"
#include "system/gs_pc_options.h"

static constexpr float kLookSensitivity = 2.2f;

static constexpr float kWalkSpeed = 2.4f;
static constexpr float kRunSpeed = 5.2f;
static constexpr float kCrouchSpeed = 1.2f;

static constexpr float kEyeHeight = 1.65f;
static constexpr float kCrouchEyeHeight = 1.0f;
// Eye height change per second when crouching or standing up
static constexpr float kCrouchRate = 4.0f;

// Radians per second at full stick deflection
static constexpr float kPadLookSpeed = 2.5f;

static constexpr float kMaxPitch = 1.5533431f; // 89 degrees

static constexpr float kFieldOfView = 60.0f; // degrees
static constexpr float kNearPlane = 0.1f;

static constexpr float kFallResetDepth = 25.0f;

bool IsFirstPersonInputCaptured() {
    if ( gpActiveGameMode != nullptr ) {
        if ( gpActiveGameMode->isMessageBoxVisible() ||
             gpActiveGameMode->hasRequestedExit() ) {
            return true;
        }
    }

    if ( gpActiveGMScene != nullptr && gpActiveGMScene->isPaused() ) {
        return true;
    }

    if ( gpPCOptions != nullptr && gpPCOptions->isMainMenuOpened() ) {
        return true;
    }

    if ( gpTimer != nullptr && gpTimer->GameSpeed <= 0.0f ) {
        return true;
    }

    if ( gpCamera != nullptr && gpCamera->isPaused() ) {
        return true;
    }

    return false;
}

CameraFirstPerson::CameraFirstPerson()
    : CameraGame(),
      pCharacterController( nullptr ),
      yaw( 0.0f ),
      pitch( 0.0f ),
      eyeHeight( kEyeHeight ),
      walkSpeed( kWalkSpeed ),
      runSpeed( kRunSpeed ),
      lookSensitivity( kLookSensitivity ),
      spawnPosition( 0.0f, 0.0f, 0.0f, 1.0f ),
      bNoClip( false ) {
    cameraType = kCameraType;
    name = "FIRST_PERSON";
}

CameraFirstPerson::~CameraFirstPerson() {}

Eigen::Vector3f CameraFirstPerson::getForwardVector() const {
    const float cosPitch = cosf( pitch );
    return Eigen::Vector3f( sinf( yaw ) * cosPitch, sinf( pitch ),
                            -cosf( yaw ) * cosPitch );
}

void CameraFirstPerson::setViewDirection( const Eigen::Vector3f &direction ) {
    const Eigen::Vector3f flat( direction.x(), 0.0f, direction.z() );
    if ( flat.squaredNorm() > 1.0e-6f ) {
        // Inverse of getForwardVector(): x = sin(yaw), z = -cos(yaw).
        yaw = atan2f( flat.x(), -flat.z() );
    }

    const float length = direction.norm();
    pitch = ( length > 1.0e-6f ) ? Clamp( asinf( direction.y() / length ),
                                          -kMaxPitch, kMaxPitch )
                                 : 0.0f;
}

void CameraFirstPerson::initialize() {
    CameraGame::initialize();

    nearPlane = kNearPlane;
    interiorNearPlane = kNearPlane;
    interiorFarPlane = farPlane;

    setFOV( kFieldOfView * kDegToRad );
}

static PlayerConfiguration *GetPlayerInput() {
    return ( gpConfig != nullptr ) ? gpConfig->pPlayerConfig : nullptr;
}

void CameraFirstPerson::updateLook() {
    float yawDelta = 0.0f;
    float pitchDelta = 0.0f;

    Device *pMouse = gEdDev.getDevice( eDeviceType::DT_Mouse, 0 );
    if ( pMouse != nullptr ) {
        const float invert =
            ( gpConfig != nullptr && gpConfig->bInvertMouse ) ? -1.0f : 1.0f;
        // +X = moving right, +Y = moving up
        yawDelta += pMouse->getChannelValue( "LEFT" ) * lookSensitivity;
        pitchDelta +=
            pMouse->getChannelValue( "UP" ) * lookSensitivity * invert;
    }

    const PlayerConfiguration *pInput = GetPlayerInput();
    if ( pInput != nullptr && gpTimer != nullptr ) {
        const float step = kPadLookSpeed * gpTimer->SystemDeltaTime;
        yawDelta += ( ReadActionAxis( pInput->pWalkLookRight ) -
                      ReadActionAxis( pInput->pWalkLookLeft ) ) *
                    step;
        pitchDelta += ( ReadActionAxis( pInput->pWalkLookUp ) -
                        ReadActionAxis( pInput->pWalkLookDown ) ) *
                      step;
    }

    PhysicsLock lock;
    yaw = WrapAngle( yaw + yawDelta );
    pitch = Clamp( pitch + pitchDelta, -kMaxPitch, kMaxPitch );
}

bool CameraFirstPerson::tick( float deltaTime, bool param_1, bool param_2 ) {
    const bool bInputCaptured = IsFirstPersonInputCaptured();

    PlayerConfiguration *pInput = GetPlayerInput();

    float forwardInput = 0.0f;
    float strafeInput = 0.0f;
    bool bRunning = false;
    bool bCrouching = false;

    if ( !bInputCaptured && pInput != nullptr ) {
        forwardInput = ReadActionAxis( pInput->pWalkForward ) -
                       ReadActionAxis( pInput->pWalkBackward );
        strafeInput = ReadActionAxis( pInput->pWalkRight ) -
                      ReadActionAxis( pInput->pWalkLeft );
        bRunning = IsActionDown( pInput->pWalkRun );
        bCrouching = IsActionDown( pInput->pWalkCrouch );
    }

    const float targetEyeHeight = bCrouching ? kCrouchEyeHeight : kEyeHeight;
    const float crouchStep = kCrouchRate * deltaTime;
    // The no clip position is the eye, placed with the previous eye height
    const float previousEyeHeight = eyeHeight;
    eyeHeight = Clamp( targetEyeHeight, eyeHeight - crouchStep,
                       eyeHeight + crouchStep );

    const float speed = bCrouching ? kCrouchSpeed
                        : bRunning ? runSpeed
                                   : walkSpeed;

    const Eigen::Vector3f forwardFlat( sinf( yaw ), 0.0f, -cosf( yaw ) );
    const Eigen::Vector3f rightFlat( cosf( yaw ), 0.0f, sinf( yaw ) );
    const Eigen::Vector3f moveForward =
        bNoClip ? getForwardVector() : forwardFlat;

    // Analog sticks walk slower when not fully deflected
    Eigen::Vector3f moveDirection =
        moveForward * forwardInput + rightFlat * strafeInput;
    const float moveLength = moveDirection.norm();
    if ( moveLength > 1.0f ) {
        moveDirection /= moveLength;
    } else if ( moveLength <= 1.0e-4f ) {
        moveDirection.setZero();
    }

    const Eigen::Vector3f desiredVelocity = moveDirection * speed;
    Eigen::Vector4f eyePosition;
    if ( !bNoClip && pCharacterController != nullptr && gpPhysics != nullptr ) {
        if ( !bInputCaptured ) {
            gpPhysics->updateCharacter( pCharacterController, desiredVelocity,
                                        deltaTime );
        }

        // Cheap way to prevent OOB/falling under the map
        Eigen::Vector4f feet =
            gpPhysics->getCharacterPosition( pCharacterController );
        if ( !bInputCaptured &&
             feet.y() < spawnPosition.y() - kFallResetDepth ) {
            gpPhysics->setCharacterPosition( pCharacterController,
                                             spawnPosition );
            feet = spawnPosition;
        }

        eyePosition = feet;
    } else if ( !bInputCaptured ) {
        eyePosition = worldPosition;
        eyePosition.head<3>() += desiredVelocity * deltaTime;
        eyePosition.y() -= previousEyeHeight;
    } else {
        eyePosition = worldPosition;
        eyePosition.y() -= previousEyeHeight;
    }

    eyePosition.y() += eyeHeight;
    eyePosition.w() = 1.0f;

    Eigen::Vector4f target = eyePosition;
    target.head<3>() += getForwardVector();

    setPosition( eyePosition );
    setTarget( target );
    setAspectRatio( float( gWindowWidth ), float( gWindowHeight ) );

    return CameraGame::tick( deltaTime, param_1, param_2 );
}
