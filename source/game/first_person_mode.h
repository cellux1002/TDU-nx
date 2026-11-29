#pragma once

#include "first_person_pointer.h"
#include "flash/implementation/flash_transform.h"
#include "interior_interactors.h"
#include "physics/physics_types.h"

#include <functional>

class CameraFirstPerson;
class FlashPlayer;
class FlashSprite;
struct FlashDisplayListEntry;
class MngFlash;
struct MoviePlayer;
class CameraGame;
class Entity;
class EntityAvatar;
class EntityCinematic;
class PhysicsCharacter;
class SceneCarPark;
class SceneInterior;

void GatherParkedCarBodies( SceneCarPark &carPark,
                            std::vector<const JPH::Body *> &bodies );

// Applies the car specs gauges and class of the datas_base clip (only done by
// the movie when the clip is placed, i.e. on a regular car change)
void ApplyCarSpecsGauges( FlashPlayer *pPlayer, const char *pPanelPath );

// First Person Mode for interior game modes (GMLiving/GMGarage/GMGoodies/etc.).
class FirstPersonMode {
public:
    // Gameplay option: enters walk mode once the interior is live (TAB still
    // leaves it)
    static bool bAlwaysWalk;

public:
    // Returns true if the game mode handled the interactor message (the
    // message is then not sent to the movie)
    using MessageHandler = std::function<bool( const FlashMessage message )>;

public:
    inline void setMessageHandler( MessageHandler handler ) {
        messageHandler = std::move( handler );
    }
    // bAlwaysWalk: walk mode is entered once the intro cinematic is done. The
    // movie returned by getPlayer is hidden until condition reports its menu
    // idle.
    inline void setAutoEnterCondition( std::function<FlashPlayer *()> getPlayer,
                                       std::function<bool()> condition ) {
        autoEnterPlayer = std::move( getPlayer );
        autoEnterCondition = std::move( condition );
    }
    // Exterior scenes (car rental): the floor is world geometry, not the
    // interior bank
    inline void setWorldCollision( const bool bEnabled ) {
        bWorldCollision = bEnabled;
    }
    inline bool isActive() const { return bActive; }
    // Walk mode is entered again on the next tick (bAlwaysWalk)
    inline void rearmAutoEnter() { bAutoEnterArmed = true; }
    inline const Eigen::Vector4f &getHullMin() const { return hullMin; }
    inline const Eigen::Vector4f &getHullMax() const { return hullMax; }
    inline uint32_t getHullNumTriangles() const { return hullNumTriangles; }
    inline const char *getSpawnSource() const { return pSpawnSource; }
    inline CameraFirstPerson *getCamera() { return pCamera; }
    inline PhysicsCharacter *getCharacter() { return pCharacter; }
    inline int32_t getHoveredCar() const { return hoveredCar; }
    // Hovered car clicked this frame (-1 if none)
    inline int32_t getClickedCar() const { return clickedCar; }
    inline InteriorInteractors &getInteractors() { return interactors; }
#ifdef OTDU_DEVBUILD
    inline const Eigen::Vector4f &getSpawnPosition() const {
        return spawnPosition;
    }
#endif

public:
    FirstPersonMode();
    ~FirstPersonMode();

    void tick( SceneInterior *pScene, EntityCinematic *pLoopCinematic );
    void enter( SceneInterior *pScene,
                EntityCinematic *pLoopCinematic,
                const bool bResumeLastPosition = false );
    void leave();

    void resumeOnClipLabels( FlashPlayer *pPlayer,
                             const char *pClipPath,
                             std::vector<const char *> labels,
                             std::function<bool()> canResume = nullptr,
                             const char *pReturnLabel = nullptr,
                             const bool bHideUntilLeft = false );
    void cancelResume();

    void
    setExtraCollisionBodies( const std::vector<const JPH::Body *> &bodies );
    void updateHoveredCar( SceneCarPark &carPark );

    struct PanelClip {
        PanelClip( const char *pClipPath, const bool bIsolated = false )
            : pPath( pClipPath ), bIsolated( bIsolated ) {}

        const char *pPath;
        // Hides the shapes, texts and buttons of the parent clip too
        bool bIsolated;
    };
    // Draws only the given clips of a game mode movie (paused while in first
    // person)
    void showMoviePanel( const char *pMovieName, std::vector<PanelClip> clips );
    void hideMoviePanel();

    // Sends the message of the interactor clicked this frame (if any)
    void dispatchTriggeredMessage( MngFlash &mngFlash, FlashPlayer *pPlayer );
#ifdef OTDU_USE_IMGUI
    void drawInteractorsEditor( MngFlash &mngFlash, FlashPlayer *pPlayer );
#endif

private:
    bool installCollision( SceneInterior *pScene );
    void hideAvatars( std::vector<EntityAvatar *> &avatars );
    void restoreHiddenAvatars();
    void rebuildCollision();
    float measureOpenSpace( const Eigen::Vector4f &from );
    bool validateSpawnCandidate( const Eigen::Vector4f &candidate,
                                 const char *pName,
                                 Eigen::Vector4f &outSpawn,
                                 float &outOpenSpace );
    bool applyArrivalSpawn( Eigen::Vector3f &viewDirection );
    bool applyPlacedSpawn( Eigen::Vector3f &viewDirection );
    void findHeuristicSpawn( const bool bHasCollision,
                             const bool bHasCameraPosition,
                             const Eigen::Vector4f &cameraPosition,
                             const Eigen::Vector3f &viewDirection,
                             const Eigen::Vector4f &interiorPosition );
    void removeCollision();
    bool isResumeClipAtLabel() const;
    bool isResumeClipReturning() const;
    void hideReturnClips( FlashPlayer *pPlayer );
    void restoreReturnClips();
    void clearPendingResume();
    void tickPendingResume( SceneInterior *pScene,
                            EntityCinematic *pLoopCinematic );
    void tickAutoEnterHiding();
    void endMenuSettling();
    void guardAutoEnterCamera();

private:
    CameraFirstPerson *pCamera;
    PhysicsCharacter *pCharacter;
    CameraGame *pPreviousCamera;
    EntityCinematic *pLoopCinematic;
    SceneInterior *pActiveScene;
    const void *pCollisionKey;
    RigidBody_t pCollisionBody;
    std::vector<const JPH::Body *> extraCollisionBodies;

    FirstPersonPointer pointer;
    std::vector<const JPH::Body *> hoverBodies;
    std::vector<int32_t> hoverCarIndices;
    int32_t hoveredCar;
    int32_t clickedCar;
    int32_t pressedCar;
    int32_t pressedInteractor;

    InteriorInteractors interactors;
    FlashMessage triggeredMessage;
    MessageHandler messageHandler;
    std::function<bool()> autoEnterCondition;
    std::function<FlashPlayer *()> autoEnterPlayer;

    MoviePlayer *pPanelMovie;
    std::vector<std::pair<FlashSprite *, bool>> panelClipsVisibility;
    struct HiddenPanelEntry {
        FlashSprite *pParent;
        FlashDisplayListEntry *pEntry;
        FlashTransform InstanceTransform;
        FlashTransform Transform;
    };
    std::vector<HiddenPanelEntry> panelHiddenEntries;
    std::vector<std::pair<EntityAvatar *, bool>> hiddenAvatars;

    Eigen::Vector4f spawnPosition;
    Eigen::Vector4f lastPosition;
    Eigen::Vector3f lastViewDirection;
    bool bHasLastPosition;

    struct PendingResume {
        FlashPlayer *pPlayer = nullptr;
        const char *pClipPath = nullptr;
        std::vector<const char *> Labels;
        std::function<bool()> CanResume;
        const char *pReturnLabel = nullptr;
        bool bHideUntilLeft = false;
        bool bLeftLabels = false;
    } pendingResume;
    std::vector<std::pair<FlashSprite *, bool>> returnHiddenClips;
    Eigen::Vector4f hullMin;
    Eigen::Vector4f hullMax;
    uint32_t hullNumTriangles;
    const char *pSpawnSource;

    bool bActive;
    bool bSavedFlashCursorVisible;
    bool bAutoEnterArmed;
    bool bWorldCollision;
    // Walk mode was entered before the menu got idle: the menu keeps playing
    // hidden until then
    bool bMenuSettling;
    const char *pDeferredPanelMovie;
    std::vector<PanelClip> deferredPanelClips;
    // Time without a foreground cinematic (bAlwaysWalk)
    float autoEnterIdleTime;
    float menuSettlingTime;
    // Time since walk mode was auto entered (bAlwaysWalk)
    float autoEnteredTime;
};
