#pragma once

#include "core/color.h"
#include "core/ed_store.h"
#include "physics/vehicle/physics_driving_control.h"

#include <atomic>
#include <mutex>

class CarState;
class P2PPlayer;
struct VehicleBaseResources;

// Car state flags (FUN_004180a0), sent with every retime / minimal update
enum eP2PCarStateFlags : uint8_t {
    CSF_Paused = 1 << 0,
    CSF_Displayed = 1 << 1,
    CSF_CorrectionActive = 1 << 2,
    CSF_Ghost = 1 << 3,
    CSF_PermanentGhost = 1 << 4,
    CSF_Automatic = 1 << 5
};

uint8_t BuildCarStateFlags( CarState &car );

// P2PPlayer+0x2100: decoded remote state (local player: built by the sender)
struct P2PCarStateBlock {
    Matrix4x4f_t Pose = Matrix4x4f_t::Identity();              // +0x00
    int32_t Gear = 1;                                          // +0x40
    Eigen::Vector4f AngularVelocity = Eigen::Vector4f::Zero(); // +0x50
    Eigen::Vector4f LinearVelocity = Eigen::Vector4f::Zero();  // +0x60
    float Accel = 0.0f;                                        // +0x70
    float Brake = 0.0f;                                        // +0x74
    float Handbrake = 0.0f;                                    // +0x78
    float Steer = 0.0f;                                        // +0x7c
    float Clutch = 0.0f;                                       // +0x80
    float Lean = 0.0f;                                         // +0x84
    float Wheeling = 0.0f;                                     // +0x88
    std::array<float, 3> WheelingHistory = {}; // +0x8c oldest .. +0x94 newest

    void buildFromPhysics( const PhysicsVehicle &vehicle );
    void write( edStore &out ) const;
    void read( edStore &in );
    inline void clearWheeling() {
        Wheeling = 0.0f;
        WheelingHistory.fill( 0.0f );
    }
};

// P2PPlayer+0x2244 / +0x2378: latest received message, consumed by the
// receiver on the physics thread
struct P2PMailbox {
    static constexpr uint32_t kCapacity = 0x100;

    uint32_t ArrivalMs = 0u;
    uint32_t Size = 0u;
    std::array<uint8_t, kCapacity> Buffer = {};

    void store( const edStore &message, const uint32_t nowMs );
    inline void bind( edStore &out ) {
        out.bindExternalBuffer( Buffer.data(), Size );
    }
};

// OTDU_ADDITION
struct P2PTransitTracker {
    static constexpr uint32_t kBucketLengthMs = 2000u;
    static constexpr float kAverageWeight = 0.05f;

    int32_t CurrentMinMs = 0;
    int32_t PreviousMinMs = 0;
    uint32_t BucketStartMs = 0u;
    float AverageLateMs = 0.0f;
    bool bValid = false;

    inline void reset() { bValid = false; }
    // How much later than usual this state arrived (negative when early)
    float addSample( const int32_t sampleMs, const uint32_t nowMs );
};

// Correction record +0x110: last 30 extrapolated targets
struct P2PPositionHistory {
    static constexpr int32_t kNumSamples = 30;

    std::array<Eigen::Vector4f, kNumSamples> Positions;  // +0x000
    std::array<float, kNumSamples> Times = {};           // +0x1e0
    int32_t Index = -1;                                  // +0x258
    int32_t Count = 0;                                   // +0x25c
    Eigen::Vector4f Output = Eigen::Vector4f::Zero();    // +0x260
    Eigen::Vector4f FitOutput = Eigen::Vector4f::Zero(); // +0x270
    uint32_t LastFitMs = 0u;                             // +0x288
    uint32_t LastSampleMs = 0u;                          // +0x28c
    std::array<double, 3> FitX = {};                     // +0x290
    std::array<double, 3> FitZ = {};                     // +0x2a8

    void push( const Eigen::Vector4f &position, const uint32_t nowMs );
    const Eigen::Vector4f &sample( const uint32_t nowMs );

private:
    const Eigen::Vector4f &evaluateFit( const uint32_t nowMs );
    void fit();
};

// CP2PGameService+0x30cb0 + i * 0x3d0
struct P2PCorrectionRecord {
    Eigen::Vector4f From = Eigen::Vector4f::Zero();                     // +0x00
    Eigen::Vector4f To = Eigen::Vector4f::Zero();                       // +0x10
    Eigen::Vector4f Delta = Eigen::Vector4f::Zero();                    // +0x20
    Eigen::Vector4f Offset = Eigen::Vector4f::Zero();                   // +0x30
    Eigen::Quaternionf RotationFrom = Eigen::Quaternionf::Identity();   // +0x40
    Eigen::Quaternionf RotationTo = Eigen::Quaternionf::Identity();     // +0x50
    float Time = -1.0f;                                                 // +0x60
    float Duration = 0.0f;                                              // +0x64
    Eigen::Vector4f Output = Eigen::Vector4f::Zero();                   // +0x70
    Eigen::Vector4f VelocityOutput = Eigen::Vector4f::Zero();           // +0x80
    Eigen::Quaternionf RotationOutput = Eigen::Quaternionf::Identity(); // +0x90
    std::array<float, 4> HermiteX = {};                                 // +0xa0
    std::array<float, 4> HermiteZ = {};                                 // +0xb0
    // OpenTDU: retail keeps these two in globals 0x14d5b20 / 0x14d5b30 shared
    // by every peer.
    Eigen::Vector4f VelocityFrom = Eigen::Vector4f::Zero();
    Eigen::Vector4f VelocityTo = Eigen::Vector4f::Zero();
    int32_t PatternIndex = 0;   // +0x100
    P2PPositionHistory History; // +0x110

    inline bool isBlending() const {
        // FUN_004181d0
        return Time != -1.0f;
    }

    bool startLinear( const Eigen::Vector4f &from,
                      const Eigen::Vector4f &to,
                      const float duration );
    bool startHermitePosition( const Eigen::Vector4f &from,
                               const Eigen::Vector4f &to,
                               const Eigen::Vector4f &fromVelocity,
                               const Eigen::Vector4f &toVelocity,
                               const float duration );
    bool startHermite( const Eigen::Vector4f &from,
                       const Eigen::Vector4f &to,
                       const Eigen::Vector4f &fromVelocity,
                       const Eigen::Vector4f &toVelocity,
                       const Eigen::Quaternionf &fromRotation,
                       const Eigen::Quaternionf &toRotation,
                       const float duration );
    const Eigen::Vector4f *advanceLinear( const Eigen::Vector4f &input,
                                          const float deltaTime );
    const Eigen::Vector4f *advanceHermite( const Eigen::Vector4f &input,
                                           const float deltaTime );
    void advanceSlerp();
    void advanceVelocity();
};

// CP2PGameService+0x349b0 + i * 0x2b0
struct P2PPoseRing {
    static constexpr int32_t kNumEntries = 10;

    struct Entry {
        bool bInvalid = true;                               // +0x00
        Eigen::Vector4f Position = Eigen::Vector4f::Zero(); // +0x10
        Eigen::Vector4f Velocity = Eigen::Vector4f::Zero(); // +0x20
        uint32_t TimeMs = 0u;                               // +0x30
    };

    std::array<Entry, kNumEntries> Entries;            // +0x10
    Eigen::Vector4f Output = Eigen::Vector4f::UnitW(); // +0x290
    bool bValid = false;                               // +0x2a0
    uint32_t QueryTimeMs = 0u;                         // +0x2a4

    void reset( const uint32_t nowMs );
    void push( const Eigen::Vector4f &position,
               const Eigen::Vector4f &velocity,
               const uint32_t timeMs );
    const Eigen::Vector4f &sample( const Eigen::Vector4f &current,
                                   const uint32_t timeMs );

private:
    int32_t pickSlot() const;
    bool clampToCurrent( const Eigen::Vector4f &current );
};

// P2PPlayer replication state (+0x2100..+0x237c)
struct P2PReplicationState {
    P2PCarStateBlock StateBlock;                   // +0x2100
    std::array<uint32_t, 2> LastRetimeSentMs = {}; // +0x21ac
    uint32_t LastRetimeReceivedMs = 0u;            // +0x21b4
    uint32_t LastMinimalSentMs = 0u;               // +0x21b8
    uint32_t LastHonkSentMs = 0u;                  // +0x21bc
    uint32_t LastReceivedStamp = 0u;               // +0x21c0
    std::mutex Mutex;                              // +0x21e8
    P2PMailbox RetimeMailbox;                      // +0x2244
    P2PMailbox MinimalMailbox;                     // +0x2378

    // OTDU_ADDITION
    uint32_t LastLightsSentMs = 0u;
    uint8_t LastLightSignalsSent = 0u;
    // Written on the main thread, read by the physics thread
    std::atomic<bool> bRelayed{ false };
    P2PTransitTracker Transit;
};

void ClearReplicatedLeanWheeling( PhysicsVehicle &vehicle,
                                  P2PCarStateBlock &state );

// GhostMode (CP2PCar+0x15c, 0x14 bytes)
struct GhostMode {
    static constexpr uint32_t kDefaultTransitionLengthMs = 3000;
    static constexpr uint8_t kHalfTransparency = 0x7f;

    bool bGhost = false;                                    // +0x00
    bool bChanging = false;                                 // +0x01
    bool bPhotoMode = false;                                // +0x02
    float Progress = 0.0f;                                  // +0x04
    uint8_t MaxTransparency = 0xff;                         // +0x08
    uint8_t CurTransparency = 0u;                           // +0x09
    uint32_t StartTime = 0u;                                // +0x0c
    uint32_t TransitionLength = kDefaultTransitionLengthMs; // +0x10

    void setGhost( const bool bValue );
    void startGhost();
    void stopGhost();
    void refresh();

    inline void fadeInFromHalfGhost() {
        bGhost = true;
        bChanging = false;
        CurTransparency = MaxTransparency;
        MaxTransparency = kHalfTransparency;
        stopGhost();
    }

    inline float getDisplayAlpha() const {
        if ( !bChanging && !bGhost ) {
            return 1.0f;
        }
        const uint8_t transparency = bPhotoMode ? 0u : CurTransparency;
        return 1.0f - float( transparency ) * ( 1.0f / 255.0f );
    }
};

// CP2PCar (P2PPlayer+0x1d90, vtable 0xf21968)
class CP2PCar {
public:
    enum eState : int32_t {
        S_Unused = -1,
        S_Loading = 0,
        S_Loaded = 1,
        S_WaitingForUnload = 2
    };

    // sDistantCarVisibility (+0x244, GameObjectDico)
    struct DistantCarVisibility {
        bool bValid = false; // +0x0
        float Value = 0.0f;  // +0x4
        int32_t ID = 0;      // +0x8
    };

    static constexpr int32_t kCarNameLength = 0x80;
    static constexpr int32_t kCarGroupLength = 4;
    static constexpr uint32_t kAvatarDescBufferSize = 0x80;
    static constexpr int32_t kNumDistantCars = 8;
    static constexpr uint32_t kHonkDurationMs = 170;
    static constexpr float kPhysicsActiveRadius = 8000.0f; // 0xf4177c

public:
    CP2PCar();
    CP2PCar( const CP2PCar & ) = delete;
    CP2PCar &operator=( const CP2PCar & ) = delete;

    inline void bindOwner( P2PPlayer *pPlayer ) { pOwner = pPlayer; }

    bool asyncInstallCar( const int32_t carID,
                          const int32_t tireID,
                          const int32_t paint,
                          const int32_t rim,
                          const int32_t interior,
                          const uint8_t paintType,
                          const ColorRGBA &mainColor,
                          const ColorRGBA &logoColor,
                          const ColorRGBA &secondColor,
                          const ColorRGBA &secondColor2,
                          const Matrix4x4f_t &transform,
                          const uint64_t hashcode );
    void refresh( const int32_t playerIndex );
    bool unloadCar();

    void registerReceiver( const int32_t playerIndex );
    void registerSender( const int32_t playerIndex );

    void setCarName( const char *pName );
    void setCarGroup( const char *pGroup );
    bool getDistantCarVisibility( const int32_t id, float &outValue ) const;
    void setDistantCarVisibility( const int32_t id, const float value );
    void readDistantCarVisibility( edStore &message );
    void writeDistantCarVisibility( edStore &message ) const;

    inline void startHonking( const uint32_t nowMs ) {
        // FUN_00859d30 (e_player_honking)
        honkEndTime = nowMs + kHonkDurationMs;
        bHonking = true;
    }
    inline void setCarIDs( const int32_t carID,
                           const int32_t paint,
                           const int32_t rim,
                           const int32_t interior ) {
        dbCarID = carID;
        paintIndex = paint;
        rimID = rim;
        interiorID = interior;
    }
    inline void attachCarState( CarState *pCarState ) {
        pCar = pCarState;
        pResource = nullptr;
    }
    inline void detachCarState() { pCar = nullptr; }
    inline void setTransform( const Matrix4x4f_t &transform ) {
        transformMatrix = transform;
    }
    inline void setPhysicsEnabled( const bool bValue ) {
        bPhysicsEnabled = bValue;
    }
    inline void setHasAvatar( const bool bValue ) { bHasAvatar = bValue; }
    inline void setTimeline( const uint64_t value ) {
        timelineMs = value;
        timelineRemainderMs = 0.0f;
    }
    // OpenTDU: retail truncates every step to whole ms, drifting ~10 ms/s
    // behind the pose ring's clock; the fraction is carried over instead
    inline void advanceTimeline( const float deltaTime ) {
        timelineRemainderMs += deltaTime * 1000.0f;
        const uint64_t wholeMs = uint64_t( timelineRemainderMs );
        timelineMs += wholeMs;
        timelineRemainderMs -= float( wholeMs );
    }

    inline CarState *getCarState() const { return pCar; }
    inline uint8_t &lastCarStateFlags() { return carStateFlags; }
    inline bool isHonking() const { return bHonking; }
    inline uint64_t &timeline() { return timelineMs; }
    inline GhostMode &getGhost() { return ghost; }
    inline bool isPhysicsEnabled() const { return bPhysicsEnabled; }
    inline const Matrix4x4f_t &getPoseSnapshot() const { return poseSnapshot; }
    inline eState getState() const { return state; }
    inline const Matrix4x4f_t &getTransform() const { return transformMatrix; }
    inline edStore &getAvatarDesc() { return avatarDesc; }
    inline bool isKnownCar() const { return bKnownCar; }
    inline const char *getCarName() const { return pCarName; }
    inline const char *getCarGroup() const { return pCarGroup; }
    inline int32_t getPackLevel() const { return packLevel; }
    inline int32_t getDBCarID() const { return dbCarID; }
    inline bool isBudgetDeferred() const { return bBudgetDeferred; }
    inline void clearBudgetDeferred() { bBudgetDeferred = false; }
    bool installDeferred();
    bool evictToBudget();
    void trackUninstalledPose( P2PReplicationState &replication );
    inline int32_t getPaintIndex() const { return paintIndex; }
    inline int32_t getRimID() const { return rimID; }
    inline int32_t getInteriorID() const { return interiorID; }
    inline uint8_t getDeluxePaintType() const { return deluxePaintType; }
    inline const ColorRGBA &getDeluxeColor( const int32_t index ) const {
        return deluxeColors[index];
    }
    inline uint64_t getPackHashcode() const { return packHashcode; }

private:
    friend class P2PPlayer;
    friend class CP2PGameService;

    P2PPlayer *pOwner; // retail: this - 0x1d90

    Matrix4x4f_t transformMatrix;          // +0x10
    int32_t windowsState;                  // +0x50
    eState state;                          // +0x54
    int32_t dbCarID;                       // +0x58
    int32_t dbTireID;                      // +0x5c
    int32_t paintIndex;                    // +0x60
    int32_t rimID;                         // +0x64
    int32_t interiorID;                    // +0x68
    uint8_t deluxePaintType;               // +0x6c
    std::array<ColorRGBA, 4> deluxeColors; // +0x70 main, second, logo, second2
    uint64_t packHashcode;                 // +0x80
    bool bHonking;                         // +0x88
    uint32_t honkEndTime;                  // +0x8c
    edStore avatarDesc;                    // +0x90 (edStaticStore128)
    uint8_t pAvatarDescBuffer[kAvatarDescBufferSize]; // +0xc0
    bool bHasAvatar;                                  // +0x140
    uint64_t timelineMs;                              // +0x148
    float timelineRemainderMs;
    bool bKnownCar;                      // +0x150
    CarState *pCar;                      // +0x154
    VehicleBaseResources *pResource;     // +0x158
    GhostMode ghost;                     // +0x15c
    uint8_t carStateFlags;               // +0x170
    char pCarName[kCarNameLength + 1];   // +0x171
    char pCarGroup[kCarGroupLength + 1]; // +0x1f1
    int32_t packLevel;                   // +0x1f8
    Matrix4x4f_t poseSnapshot;           // +0x200
    bool bPhysicsEnabled;                // +0x240
    std::array<DistantCarVisibility, kNumDistantCars>
        distantCarVisibility; // +0x244
    bool bBudgetDeferred;

public:
    void installLoadedCar( const int32_t playerIndex );

private:
    void refreshCarName( const bool bLocal );
};

// CP2PGameService+0x28324: one instance shared by every remote car (primary
// driving control, argument = remote player index)
class P2PCarReceiver : public PhysicsDrivingControl {
public:
    void forwardInput( PhysicsVehicle &vehicle,
                       float deltaTime,
                       int32_t argument ) override;
};

// CP2PGameService+0x28334: secondary driving control of the local car
// (argument = local player index)
class P2PCarSender : public PhysicsDrivingControl {
public:
    void forwardInput( PhysicsVehicle &vehicle,
                       float deltaTime,
                       int32_t argument ) override;
};
