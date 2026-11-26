#pragma once

#include <array>
#include <memory>
#include <vector>

#include "game/gm_world.h"

#include "core/popup_callback.h"
#include "game/living/mng_spot_picture.h"
#include "game/map/mng_map_viewer.h"
#include "game/map/mng_trac_road.h"
#include "game/mission/map_cursor.h"
#include "game/mng_logo_display.h"
#include "game/scenaric/mng_spots.h"
#include "online/mng_chat.h"
#include "online/net/ed_net_team.h"
#include "online/online_services.h"
#include "online/p2p_game_service.h"
#include "player_data/saved_news.h"
#include "render/mng_cam_gps.h"
#include "render/mng_reflection.h"

#include "mng_club.h"
#include "scene_club.h"

struct FlashMessage;
class FlashPlayer;
struct TeamRequestStatus;

class GMClub : public GameModeWorldBase,
               public PopupCallback,
               public IP2PSessionListener {
public:
    enum eClubState : int32_t {
        CS_Idle = 0,
        CS_WaitLocalMember = 1,
        CS_WaitLocalTeam = 2,
        CS_WaitJoinedTeam = 3,
        CS_WaitMemberList = 4,
        CS_WaitNameCheck = 5,
        CS_WaitTeamAdd = 6,
        CS_WaitCreatorDetails = 7,
        CS_WaitCreatorMembers = 8,
        CS_WaitQuit = 9,
        CS_WaitLeaveNews = 0xa,
        CS_WaitDeleteNews = 0xb,
        CS_WaitGameMembers = 0x18,
        CS_WaitIntraSearch = 0x19,
        CS_IntraResults = 0x1a,
        CS_TeleportToGame = 0x1c,
        CS_WaitSpotLaunch = 0x1d,
        CS_JoinGame = 0x1e,
        CS_WaitJoin = 0x1f,
        CS_WaitPlayers = 0x20,
        CS_WaitInterClubInfo = 0x21,
        CS_WaitInterSearch = 0x23,
        CS_InterResults = 0x24,
        CS_WaitGroupJoin = 0x25,
        CS_ByIDDelay = 0x26,
        CS_SearchingByID = 0x27,
        CS_WaitDelete = 0xc,
        CS_WaitFriendRequest = 0xf,
        CS_WaitExclude = 0x10,
        CS_WaitExcludeNews = 0x11,
        CS_WaitExcludeClubNews = 0x12,
        CS_WaitHandOver = 0x13,
        CS_WaitHandOverNews = 0x14,
        CS_WaitViceDemote = 0x15,
        CS_WaitVicePromote = 0x16,
        CS_WaitTeamUpdate = 0x17,
        CS_WaitBuddies = 0xd,
        CS_WaitFriendTeams = 0xe,
        CS_WaitFriendClubMembers = 0x1b,
    };

    enum eActiveList : int32_t {
        AL_None = 0,
        AL_Friends = 1,
        AL_MemberGames = 2,
        AL_Members = 3,
        AL_InterClubGames = 4,
    };

    struct MemberState {
        uint32_t Game = 0u;
        uint32_t Index = 0u;
        uint32_t Spot = 0u;
        bool bHost = false;
        bool bLock = false;
        uint16_t ClassMask = 0u;
    };

    using GameEntry = ClubGameEntry;

    static constexpr int32_t kFriendsPerPage = 12;
    static constexpr int32_t kNumFriendPages = 3;
    static constexpr int32_t kMaxMembers = 16;
    static constexpr int32_t kMaxGames = 15;
    static constexpr uint32_t kMaxGameResults = 64u;
    static constexpr uint64_t kNoGameHashcode = 0x3834a02;
    static constexpr uint32_t kInterResultsStaleMs = 15000u;
    static constexpr uint32_t kMaxInterGroups = 8u;
    static constexpr uint32_t kMaxGroupMembers = 4u;
    static constexpr uint32_t kNoInterGroup = 9u;
    static constexpr uint64_t kHostQuitHashcode = 0x3a7c1f2;
    static constexpr uint64_t kSessionFullHashcode = 0x344e55a;
    static constexpr uint64_t kNoAllowedCarHashcode = 0x34381e2;
    static constexpr uint64_t kGameClassHashcode = 0x335a31a;
    static constexpr uint32_t kByIDRetryDelayMs = 3000u;
    static constexpr int32_t kMaxByIDRetries = 7;

    enum ePopupID : int32_t {
        PID_Info = 0,
        PID_ExitToFreeride = 4,
        PID_Popup5 = 5,
        PID_ServerError = 6,
        PID_HostQuit = 7,
    };

public:
    inline FlashPlayer *getFlashPlayer() const { return pFlashPlayer; }
    inline MngTracRoadMap &getTracRoadMap() { return mngTracRoadMap; }
    inline const edNetTeam::TeamDetails &getLocalTeam() const {
        return localTeam;
    }
    inline const edNetTeam::TeamMemberDetails &getLocalMember() const {
        return localMember;
    }
    inline uint32_t getLocalUserID() const { return localUserID; }
    inline int32_t getNumMembers() const {
        return int32_t( pMemberList->Members.size() );
    }
    inline const edNetTeam::TeamMemberDetails &
    getMember( const int32_t index ) const {
        return pMemberList->Members[index];
    }
    inline void resetMemberList() { *pMemberList = TeamRequestStatus(); }
    inline const std::vector<edNetTeam::TeamMemberDetails> &
    getFriendClubMembers() const {
        return pFriendClubMembers->Members;
    }
    inline void setActiveList( const eActiveList list ) { activeList = list; }
    inline MngSpotPicture &getSpotPicture() { return mngSpotPicture; }
    inline void setShowSpotCircle( const bool bShow ) {
        bShowSpotCircle = bShow;
    }
    inline int32_t getFriendPageSlot( const int32_t absoluteIndex ) const {
        return ( friendPageSlot - friendPageIndex +
                 absoluteIndex / kFriendsPerPage + kNumFriendPages ) %
               kNumFriendPages;
    }
    inline const edNetTeam::FriendTeam *
    getFriendTeam( const int32_t absoluteIndex ) const {
        const std::vector<edNetTeam::FriendTeam> &teams =
            friendTeamPages[getFriendPageSlot( absoluteIndex )]->FriendTeams;
        const size_t index = size_t( absoluteIndex % kFriendsPerPage );
        return ( index < teams.size() ) ? &teams[index] : nullptr;
    }

public:
    GMClub();
    ~GMClub();

    void initialize() override;
    void reset() override;
    void tick( float deltaTime, float totalTime ) override;
    void draw( float deltaTime, float totalTime ) override;
    void pause() override;
    void destroy() override;
    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;

    void onClose( ePopupAnswer answer, void *pData, int32_t userData ) override;

    void onPlayerJoined( const int32_t playerIndex ) override;
    void onPlayerRemoving( const int32_t playerIndex ) override;
    void onPlayerRemoved( const int32_t /*playerIndex*/ ) override {
        // FUN_00614df0
    }
    bool onGameModeAction( const int32_t senderIndex,
                           edStore &message,
                           edStore &reply ) override;
    void onActionAnswer( const int32_t senderIndex,
                         const uint16_t requestCRC,
                         const bool bAcked,
                         edStore *pReply ) override;
    void onSessionLost( const uint32_t gameID, const int32_t reason ) override;
    void onPlayerState( const int32_t /*playerIndex*/ ) override {
        // FUN_007a8080
    }
    void onBecameGameMaster() override;

    void onCreateOrJoinClub( const uint8_t result,
                             const edNetSessionFreeRide &session );

    int32_t getFriendStatus( const int32_t absoluteIndex );
    void refreshFriendsListFromNews();
    void refreshImInClubFromNews( const bool bInClub );
    void refreshClubDeletedFromNews();
    void refreshNewPresidentFromNews( const uint32_t presidentID );
    bool requestLocalMember();
    void refreshFriendList( const int32_t absoluteIndex, const bool bForce );
    void refreshMemberList();
    void refreshGameList();
    void searchInterGame();
    const GameEntry *getJoinableGame( const int32_t index ) const;
    int32_t getNumJoinableGames() const;
    const GameEntry *findGameByNickname( const char *pNickname ) const;

private:
    void onSceneReady();
    void showWaitPopup();
    void hideWaitPopup( const bool bForce );
    void tickWaitPopup();
    void tickStateMachine();
    void updateSessionPlayersPanel();
    void tickPopups();
    void onLocalMemberReply();
    void onNoClub();
    void onFriendTeamsReply();
    void onMemberListReply();
    void deleteMembersTeamInvites();
    void onNameCheckReply();
    void onLocalTeamReply();
    void onCreatorMembersReply();
    void onTeamUpdateReply();
    void onEditValidated();
    void onQuitRequested();
    void onDeleteRequested();
    void onQuitReply();
    void onDeleteReply();
    void showNoClubDetails();
    void deleteTeamInvitesOnLeavingClub( const uint32_t teamID );
    void endClubSession();
    void actuallyStartClubSession();
    bool setupInitialCreateOrJoin();
    void actuallyRestartClubSession();
    void tickClubSessionTimers();
    void flushPendingRemoteCars();
    void cancelLobbySession();
    void sendMemberState( const int32_t targetIndex );
    bool searchIntraGames();
    void startQosLookup();
    void computeGames( const bool bInterClub );
    void onGameMembersReply();
    void onIntraSearchProgress();
    void onIntraResults();
    void onInterSearchProgress();
    void onInterResults();
    uint32_t findFreeInterGroup() const;
    uint32_t findFreeGroupSlot( const uint32_t group ) const;
    void updateGroupClassMask();
    void updateInterGroup( const uint32_t group, const bool bRefresh );
    void joinInterGroup();
    void leaveInterGroup( const bool bHostQuit );
    void computeGarageClassMask();
    void onMemberStateError( edStore &message );
    void setClubChallengeContext( const bool bHostSide, const bool bCreate );
    void requestRestartClubSession();
    int32_t countGroupMembers( const uint32_t group ) const;
    void onHostClubGameRequested( const bool bInterClub );
    void teleportToGame();
    void onJoinIntraGameRequested();
    void joinSelectedGame();
    void onJoinGameProgress();
    void onWaitGamePlayers();
    void sendFindJoinInterClub( const int32_t targetIndex );
    void showJoinErrorPopup( const uint64_t hashcode );
    void showCannotJoinPopup();
    void onJoinInterGameRequested();
    void onWaitGroupJoin();
    void sendInterClubInfo();
    bool onFindJoinInterClubRequest( const int32_t senderIndex,
                                     edStore &message,
                                     edStore &reply );
    bool onCreateInterClubRequest( const int32_t senderIndex,
                                   edStore &message,
                                   edStore &reply );
    void onByIDDelay();
    void onByIDSearchFailed();
    void onSearchByIDProgress();
    void onShowGameDetails();
    void onFriendClubRequested();
    void onFriendClubMembersReply();
    void onAskMatch();
    void onGameLineValidated();
    void onBackSound();
    void sendLocalAvatar( const int32_t targetIndex );
    bool onAvatarMessage( const int32_t senderIndex, edStore &message );
    void releaseCineAvatarNetwork( const int32_t playerIndex );
    bool onMemberStateMessage( const int32_t senderIndex, edStore &message );
    void onExcludedOrDeleted( const uint64_t popupHashcode );
    bool isFriendEntrySelectable( const int32_t absoluteIndex,
                                  const bool bCheckWaitPopup ) const;
    void sendClubAction( const edStore &message );
    void onExcludeRequested();
    void onHandOverRequested();
    void onVicePresidentRequested();
    void onInviteFriendRequested();
    void onJoinFriendClubRequested();
    void onAcceptInvite();
    void onAcceptJoinRequest();
    void joinFriendTeam( const uint32_t teamID, const uint32_t authorizerID );
    void onJoinedReply();
    void onJoinedTeamReply();
    void
    sendNewIncomingMemberNews( const edNetTeam::TeamMemberDetails &member );
    void onFriendRequestReply();
    void onExcludeReply();
    void onExcludeNewsPosted();
    void onHandOverReply();
    void onViceDemoteReply();
    void onVicePromoteReply();
    edNetNews::Entry makeClubNews( const char *pTextKey,
                                   const uint64_t textHashcode ) const;
    void showClubDetails();
    void updateCreationPrice();
    void onTeamAddReply();
    void onCreatorDetailsReply();
    void removeCreationCost();
    void startClubSession();
    void onNameEntered();
    void onDescriptionEntered();
    void onCreateValidated();

private:
    MngReflection mngReflection;                             // +0xffa60
    MngClub mngClub;                                         // +0x100140
    FlashPlayer *pFlashPlayer;                               // +0x103f40
    MngSpots mngSpots;                                       // +0x103f50
    MngMapViewer mngMapViewer;                               // +0x10b4a0
    MngLogoDisplay mngLogoDisplay;                           // +0x10b5d0
    MngCamGPS mngCamGPS;                                     // +0x10c0a0
    MngTracRoadMap mngTracRoadMap;                           // +0x10d0c0
    MngSpotPicture mngSpotPicture;                           // +0x116510
    MngChat mngChat;                                         // +0x116900
    SceneClub sceneClub;                                     // +0x116d40
    eClubState state;                                        // +0x117ab0
    uint32_t localUserID;                                    // +0x117ab4
    edNetTeam::TeamDetails localTeam;                        // +0x117ab8
    edNetTeam::TeamMemberDetails localMember;                // +0x117b28
    uint32_t pendingVicePresidentID;                         // +0x117b70
    uint32_t localMemberRetries;                             // +0x117bb4
    std::vector<uint32_t> friendUserIDs[kNumFriendPages];    // +0x117bb8
    int32_t friendPageSlot;                                  // +0x117c48
    int32_t friendPageIndex;                                 // +0x117c4c
    int32_t friendPageCount;                                 // +0x117c50
    int32_t pendingFriendIndex;                              // +0x117c54
    bool bFriendListRequested;                               // +0x117c58
    int32_t selectedMemberIndex;                             // +0x117c5c
    int32_t numGames;                                        // +0x117c60
    std::array<GameEntry, kMaxGames> games;                  // +0x117c68
    bool bClubRefreshPending;                                // +0x11be84
    bool bRestartClubSession;                                // +0x11be85
    bool bWaitPopupShown;                                    // +0x11be86
    uint32_t waitPopupShowTime;                              // +0x11be88
    bool bHideWaitPopupPending;                              // +0x11be8c
    bool bErrorPopupPending;                                 // +0x11be8d
    bool bErrorPopupShown;                                   // +0x11be8e
    bool bNoListRefresh;                                     // +0x11be8f
    int32_t listRefreshCountdown;                            // +0x11be90
    NewsEntry pendingNews;                                   // +0x11beb0
    uint64_t errorPopupHashcode;                             // +0x11bea8
    bool bInfoPopupPending;                                  // +0x11bec0
    uint64_t infoPopupHashcode;                              // +0x11bec8
    eActiveList activeList;                                  // +0x11d3e8
    MapCursor mapCursor;                                     // +0x11d3f0
    const char *pDefaultDescription;                         // +0x11d410
    const char *pDefaultName;                                // +0x11d414
    std::shared_ptr<TeamRequestStatus> pMemberRequest;       // 0x11ea988
    std::shared_ptr<TeamRequestStatus> pExistRequest;        // 0x11ea35c
    std::shared_ptr<TeamRequestStatus> pAddRequest;          // 0x11ea370
    std::shared_ptr<TeamRequestStatus> pTeamRequest;         // 0x11ea410
    std::shared_ptr<TeamRequestStatus> pUpdateRequest;       // 0x11ea400
    std::shared_ptr<TeamRequestStatus> pMemberDeleteRequest; // 0x11ea968
    std::shared_ptr<TeamRequestStatus> pDeleteRequest;       // 0x11ea3f0
    std::shared_ptr<TeamRequestStatus> pMemberAddRequest;    // 0x11ea910
    std::shared_ptr<TeamRequestStatus> pMemberUpdateRequest; // 0x11ea978
    std::shared_ptr<NewsPostStatus> pNewsPost;               // 0xfa98b0
    bool bSearchingSession;                                  // +0x11be80
    SpotMap *pSpotTarget;                                    // +0x11be98
    bool bShowSpotCircle;                                    // +0x11be94
    bool bInvitedGame;                                       // +0x11be9c
    const GameEntry *pSelectedGame;                          // +0x11bea0
    uint32_t pendingGameID;                                  // +0x11bea4
    bool bQuickJoin;                                         // +0x11bfd1
    int32_t numJoinAcks;                                     // +0x11bfd4
    uint32_t byIDRetryTime;                                  // +0x11bfd8
    int32_t byIDRetries;                                     // +0x11bfe0
    bool bInterGroup;
    uint16_t garageClassMask; // +0x11bfdc
    uint16_t groupClassMask;  // +0x11bfde // +0x11bfd0
    std::array<MemberState, CP2PGameService::kMaxPlayers>
        memberStates;                           // +0x11bed0
    edNetSessionFreeRide clubSession;           // +0x11bfe8
    uint32_t sessionDeadline;                   // +0x11ce30
    edNetCreateOrJoinExtraInfos clubExtraInfos; // +0x11ce34
    uint32_t gameMasterTime;                    // +0x11d3dc
    uint32_t retryTime;                         // +0x11d3e0
    int32_t retryCount;                         // +0x11d3e4
    std::array<std::shared_ptr<TeamRequestStatus>, kNumFriendPages>
        friendTeamPages;
    std::shared_ptr<TeamRequestStatus> pMemberList;
    std::shared_ptr<TeamRequestStatus> pFriendClubMembers; // 0x11ea9f0
};
