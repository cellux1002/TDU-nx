#pragma once

#include <functional>

#include "online/net/ed_net_session_master.h"
#include "p2p_limits.h"

class edStore;

struct FRGroup {
    static constexpr int32_t kMaxMembers = kP2PMaxPlayers;

    float CreationTime = 0.0f; // +0x00
    float BBox[4] = {};        // +0x04 minX, minZ, maxX, maxZ
    std::array<int8_t, kMaxMembers> Members = {};
    int32_t NumMembers = 0; // +0x20
    int32_t Index = 0;      // +0x28

    void clear();
    bool contains( const float x, const float z, const float radius ) const;
    void addMember( const int32_t slot,
                    const Eigen::Vector4f &position,
                    const float radius );
    bool removeMember( const int32_t slot );
    bool isOverlapping( const FRGroup &other ) const;
    int32_t getLowestMemberSlot() const;
};

class CP2PFreeRideMgr {
public:
    static constexpr int32_t kNumGroups = kP2PMaxPlayers;
    static constexpr uint32_t kGetInfosTimeoutMs = 10000;
    static constexpr uint32_t kGroupMasterTimeoutMs = 10000;
    static constexpr uint32_t kElectConfirmIntervalMs = 500;
    static constexpr uint32_t kStrengthIntervalMs = 1000;
    static constexpr int32_t kStrengthStep = 10;
    static constexpr int32_t kMaxElectUserIDs = kP2PMaxPlayers;

    enum eFreeRideState : int32_t {
        FRS_Scanning = 0,
        FRS_TimeCount = 1,
        FRS_TimeElect = 2,
        FRS_GroupMasterQuerying = 3,
        FRS_GroupMasterCreating = 4,
        FRS_GroupMasterCreatingXBL = 5,
        FRS_WaitingGroupMaster = 6,
        FRS_GroupMasterReserveSlots = 7,
        FRS_InitialQuery = 8,
        FRS_InitialQueryCreatingXBL = 9,
        FRS_InitialQueryJoiningXBL = 10,
        FRS_InitialQueryGetSessionsInfos = 11,
        FRS_InitialQueryGetSessionsInfosJoiningXBL = 12,

        FRS_Count
    };

public:
    inline bool isActive() const { return bEnabled; }
    inline eFreeRideState getFreeRideState() const { return freeRideState; }
    const FRGroup *getGroup( const int32_t index ) const;

public:
    CP2PFreeRideMgr();

    void activate();
    void preActivateJoinGameID( const uint32_t gameID );
    void deactivate();
    void disable();
    void reset();
    void setFreeRideState( const eFreeRideState state );
    void refresh();

    bool onIncomingAction( const edNetAddress &sender, edStore &message );
    bool onSessionMasterAction( const edNetAddress &sender, edStore &message );
    void onJoinedSession();
    void onPlayerRemoved( const int32_t index );
    void buildExtraInfos();
    inline const edNetCreateOrJoinExtraInfos &getExtraInfos() const {
        return extraInfos;
    }

    // FUN_00868ba0 (GMClub): the reply goes to onReply (LAB_00868ab0)
    using CreateOrJoinCallback_t =
        std::function<void( uint8_t, const edNetSessionFreeRide & )>;
    bool createOrJoinClub( edNetSessionFreeRide &desc,
                           const edNetCreateOrJoinExtraInfos &clubExtraInfos,
                           CreateOrJoinCallback_t onReply );
    void deleteGMSession( const uint32_t gameID );

    bool sendAskLockStateWith( const int32_t index );
    bool sendAnswerLockStateWith( const int32_t index, const bool bAnswer );
    bool sendLockStateWith( const int32_t index );
    int32_t sendAskIsolate();
    bool sendAnswerIsolate( const int32_t index, const bool bAnswer );
    bool sendIsolateOrder( const bool *pbAccepted );
    void enterIsolatedSession();
    void leaveIsolatedSession();

private:
    std::array<FRGroup, kNumGroups> groups; // +0x10
    bool bEnabled;                          // +0x2d0
    int32_t scanSlot;                       // +0x2d4
    uint32_t timeCountDeadline;             // +0x2dc
    uint32_t electDeadline;                 // +0x2e0
    uint32_t queryDeadline;                 // +0x2e4
    uint32_t lastElectConfirmTick;          // +0x2e8
    uint32_t scanStartTick;                 // +0x2ec
    uint32_t getInfosDeadline;              // +0x2f0
    int32_t numGroups;                      // +0x2f4
    eFreeRideState freeRideState;           // +0x2f8
    edNetSessionFreeRide currentSession;    // +0x300
    edNetSessionMasterBlackList blackList;  // +0x1150
    uint32_t currentGameID;                 // +0x1ce8
    edNetCreateOrJoinExtraInfos extraInfos; // +0x1cec
    // Reply callback of the pending r_createorjoin_freeride_ex (client
    // +0x17e4), empty = the free ride one (FUN_00860b70)
    CreateOrJoinCallback_t createOrJoinCallback;

private:
    void rebuildGroups();
    int32_t findGroup( const Eigen::Vector4f &position ) const;
    int32_t createGroup( const int32_t slot, const Eigen::Vector4f &position );
    void mergeGroups( FRGroup &destination, FRGroup &source );
    void updateStrengths( const int32_t index );
    void refreshElect();
    void sendElectConfirm();
    void onElectConfirm( const int32_t index, const int32_t groupIndex );
    int32_t setupElectResultCreateFromThisSession();
    int32_t onSetupElectResultCreateFromThisSession( const int32_t senderIndex,
                                                     const uint32_t gameID,
                                                     const uint32_t *pUserIDs,
                                                     const int32_t numUserIDs );
    bool onLockStateWith( const edNetAddress &sender,
                          const int32_t senderIndex,
                          edStore &message );
    bool onAskLockStateWith( const int32_t senderIndex, edStore &message );
    bool onAnswerLockStateWith( const int32_t senderIndex, edStore &message );
    bool onAskIsolate( const int32_t senderIndex, edStore &message );
    bool onAnswerIsolate( const int32_t senderIndex, edStore &message );
    bool onIsolateOrder( const int32_t senderIndex, edStore &message );
    bool readSessionGameID( const edNetAddress &sender,
                            const int32_t senderIndex,
                            const char *pRequestName,
                            edStore &message );
    void pushGroupUserID( const uint32_t userID );
    bool onElectConfirmMessage( const int32_t senderIndex, edStore &message );
    bool onCreateFromThisSessionMessage( const edNetAddress &sender,
                                         const int32_t senderIndex,
                                         edStore &message );
    void fillSessionDesc( edNetSessionFreeRide &outDesc,
                          const uint32_t sessionGameID,
                          const uint8_t numPlayers );
    void buildSessionDesc( edNetSessionFreeRide &outDesc,
                           const uint32_t sessionGameID,
                           const uint8_t numPlayers );
    bool setupInitialCreateOrJoinFreeRide( edNetSessionFreeRide &desc );
    bool setupFreshCreateOrJoinFreeRide();
    bool setupInitialGetSessionsInfos( const uint32_t gameID );
    bool createOrJoinFreeRide( edNetSessionFreeRide &desc );
    void onCreateOrJoinFreeRide( const uint8_t errorCode,
                                 const edNetSessionFreeRide &session );
    void onGetSessionInfos( const uint32_t gameID,
                            const edNetSessionFreeRide *pSession );

public:
    bool setHostFromKeys( const edNetSessionFreeRide &session );
};
