#pragma once

#include "game/gm_world.h"

#include <memory>

#include "flash/entities/flash_panel.h"
#include "game/first_person_mode.h"
#include "game/mng_logo_display.h"
#include "game/mng_net_resource.h"
#include "online/online_services.h"
#include "render/mng_reflection.h"

#include "mng_collection.h"
#include "mng_rankings.h"
#include "mng_spot_picture.h"
#include "scene_living.h"
#include "trading_menu.h"

struct FlashMessage;
class FlashPlayer;

extern bool gbEnteringLivingHub;

class GMLiving : public GameModeWorldBase {
public:
    inline FlashPlayer *getFlashPlayer() const { return pFlashPlayer; }
    inline SceneLiving &getSceneLiving() { return sceneLiving; }
    inline bool isTradingMenuOpen() const { return tradingMenu.isOpen(); }
    inline void setSceneResumeAllowed( const bool bAllowed ) {
        bSceneResumeAllowed = bAllowed;
    }
    inline void setRadialMenuOpen( const bool bOpen ) {
        bRadialMenuOpen = bOpen;
    }

public:
    GMLiving();
    ~GMLiving();

    void initialize() override;
    void reset() override;
    void tick( float deltaTime, float totalTime ) override;
    void draw( float deltaTime, float totalTime ) override {
        // FUN_00769590
        // NOP
    }
    void pause() override;
    void destroy() override;

    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;
    bool executeAction( int32_t param_2,
                        void *param_3,
                        void *pData = nullptr ) override;
    void restartLoopCinematic();
    bool uploadPhoto( const char *pTitle,
                      const char *pResourceName,
                      const char *pFileName,
                      uint8_t *pBuffer,
                      const uint32_t size,
                      const bool bOwnsBuffer );
    bool isDrawnInFakeDOF() override {
        // FUN_0042cf80
        return sceneLiving.getContent()->isDrawnInDOFPass();
    }

#ifdef OTDU_USE_IMGUI
    void drawDebug( float deltaTime ) override;
#endif
#ifdef OTDU_DEVBUILD
    void requestHouseSwitch( int32_t spotIndex );
#endif

private:
    void resolveHouseSpot();
    void installHouseSpot();
    bool isHouseSpotReady();
    bool onFirstPersonMessage( const FlashMessage message );
    bool selectLivingMenu( const int32_t menuIndex, const char *pWhereFrom );
    void onClubAnswer();
    void tickClubReplies();
    void onClubMemberAddReply( struct MailMessage &mail );
#ifdef OTDU_DEVBUILD
    void switchHouse( int32_t spotIndex );
#endif

private:
    TradingMenu tradingMenu;
    MngReflection mngReflection;
    MngLogoDisplay mngLogoDisplay;
    MngCollection mngCollection;
    MngRankings mngRankings;
    MngSpotPicture mngSpotPicture;
    SceneLiving sceneLiving;
    FlashPanelNews newsWidget;
    FirstPersonMode firstPerson;
    FlashPlayer *pFlashPlayer;
    float resetTime;
    bool bSceneResumeAllowed;
    bool bHouseSpotInstalled;
    float houseSpotWaitStartTime; // OTDU_ADDITION; < 0 = not waiting
    bool bRadialMenuOpen;
    int32_t pendingHouseSpotIndex; // -1 = nothing queued
    std::shared_ptr<TeamRequestStatus> pClubMemberAddRequest;   // +0x11be08
    bool bClubMemberAddPending;                                 // +0x11be60
    std::shared_ptr<TeamRequestStatus> pClubTeamDetailsRequest; // +0x11be68
    bool bClubTeamDetailsPending;                               // +0x11bee8
    std::shared_ptr<NewsPostStatus> pClubNewsPost;              // +0x11beec
    int32_t clubMailIndex;                                      // +0x11bf04
    bool bClubPromptPending;                                    // +0x11bf08
    MngNetResource mngNetResource;                              // +0x11bf10
};
