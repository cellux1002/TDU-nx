#include "shared.h"
#include "mng_club.h"

#include "flash/gs_flash.h"
#include "flash/mng_flash.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/spots.h"
#include "game/club/gm_club.h"
#include "game/lobby/lobby_list_games.h"
#include "game/lobby/mng_lobby.h"
#include "game/scenaric/parameters/game_parameter.h"
#include "database/gs_database.h"
#include "online/ed_net_gamespy_manager.h"
#include "world/mng_sector_name.h"

static constexpr int32_t kPrefRulesCategory = 0x65;

static constexpr uint64_t kDefaultCarNameHashcode = 0x35ed5fa;
static constexpr uint64_t kDefaultStringHashcode = 0x8a9087;
static constexpr uint64_t kAllVehicleTypesHashcode = 0x3782672;

FlashPlayer *MngClubFilter::getPlayer() const {
    // FUN_004167f0
    return pOwner->getMovie();
}

MngClub::MngClub()
    : Manager(),
      rankingsFilter(),
      pOwner( nullptr ),
      pFlashPlayer( nullptr ),
      friendsList(),
      membersList(),
      memberGamesList(),
      interGamesList(),
      pActiveTable( nullptr ),
      pMngFlash( nullptr ),
      challengeName{},
      prefsList(),
      prefParameters(),
      prefCollisionsSetting(),
      prefCollisions( 0 ),
      bGameDetailsEnabled( true ),
      pSpot( nullptr ),
      circleScaleX( 0.0f ),
      circleScaleY( 0.0f ),
      circleSizeX( 0.0f ),
      circleSizeY( 0.0f ) {
    // FUN_007a5690
    rankingsFilter.pOwner = this;
    prefsList.setOwner( this );
    prefParameters.add( &prefCollisionsSetting, MakeParameterID( "colf" ),
                        0x100, kPrefRulesCategory, 0x5ea1c5, 0, 0, 0xffff );
}

MngClub::~MngClub() {}

void MngClub::reset() {
    // FUN_007a53f0
    pFlashPlayer = gpFlash->getFlashPlayer( "CLUB" );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    friendsList.setOwner( this );
    membersList.setOwner( this );
    memberGamesList.setOwner( this );
    interGamesList.setOwner( this );
    friendsList.setPlayer( pFlashPlayer, "/ss_menus/club_arrays/friends" );
    membersList.setPlayer( pFlashPlayer,
                           "/ss_menus/club_arrays/arrays/members" );
    memberGamesList.setPlayer( pFlashPlayer, "/ss_menus/club_arrays/games" );
    interGamesList.setPlayer( pFlashPlayer, "/ss_menus/club_arrays/games" );
    prefsList.setPlayer( pFlashPlayer, "/ss_menus/prefs/array_para" );
    prefsList.setWidgetPlayer( pFlashPlayer );
    static constexpr const char *kMembersTablePath =
        "/ss_menus/club_arrays/array_club_inter";
    static constexpr const char *kTeamsTablePath =
        "/ss_menus/club_arrays/array_club_intra";
    membersTable.bind( nullptr, &rankingsFilter, pFlashPlayer,
                       kMembersTablePath, "cbmb", membersTable.getCategory() );
    membersTable.setMngClub( this );
    membersTable.setLabel( kMembersTablePath );
    teamsTable.bind( nullptr, &rankingsFilter, pFlashPlayer, kTeamsTablePath,
                     "cbin", teamsTable.getCategory() );
    teamsTable.setMngClub( this );
    teamsTable.setLabel( kTeamsTablePath );
    if ( pMngFlash != nullptr ) {
        pMngFlash->addWidget( "frnd", &friendsList );
        pMngFlash->addWidget( "play", &membersList );
        pMngFlash->addWidget( "mbga", &memberGamesList );
        pMngFlash->addWidget( "itcb", &interGamesList );
        pMngFlash->addWidget( membersTable.getID(), &membersTable );
        pMngFlash->addWidget( teamsTable.getID(), &teamsTable );
        pMngFlash->addWidget( "pref", &prefsList );
    }

    Spots &spots = gpScenaric->getSpotList();
    pSpot = spots.getWorldSpotChecked( gpScenaric->getCurrentSpotIndex() );
}

void MngClub::onFiltersChanged() {
    // FUN_007a5340
    const bool bLevel = pFlashPlayer->getVariableAsInt( "/:F_Level" ) == 1;
    const bool bCountry = pFlashPlayer->getVariableAsInt( "/:F_Country" ) == 1;
    const bool bFriends = pFlashPlayer->getVariableAsInt( "/:F_Friends" ) == 1;
    const bool bChanged = bLevel != rankingsFilter.bLevel ||
                          bCountry != rankingsFilter.bCountry ||
                          bFriends != rankingsFilter.bFriends;
    if ( pActiveTable != nullptr && bChanged ) {
        rankingsFilter.bCountry = bCountry;
        rankingsFilter.bLevel = bLevel;
        rankingsFilter.bFriends = bFriends;
        pActiveTable->onFilterChanged( bLevel, bCountry, bFriends );
    }
}

void MngClub::onMemberGamesLoaded() {
    // FUN_007a5b70
    pFlashPlayer->showFrame( "anim_loop", "/ss_menus/club_arrays/games", true );
    memberGamesList.jumpToLine( 0, 0 );
    memberGamesList.selectHeaderLine();
    memberGamesList.resetLines();
    pFlashPlayer->showFrame( "create_game", "/help", true );
}

void MngClub::onInterGamesLoaded() {
    // FUN_007a5b30
    pFlashPlayer->showFrame( "anim_loop", "/ss_menus/club_arrays/games", true );
    interGamesList.jumpToLine( 0, 0 );
    interGamesList.selectHeaderLine();
    interGamesList.resetLines();
}

void MngClub::loadSearchPrefs() {
    // FUN_007a5c30 (inlined)
    prefCollisionsSetting.setupOptions( 0, 2, prefCollisions,
                                        kPrefCollisionsOptions );
}

void MngClub::saveSearchPrefs() {
    // FUN_007a5130 ("sapr")
    prefCollisions = int32_t( prefCollisionsSetting.getValue() );
}

void MngClub::showGameDetails( const ClubGameEntry &game ) {
    // FUN_007a5ed0
    if ( !bGameDetailsEnabled ) {
        return;
    }
    pSpot = gpScenaric->getSpotList().getSpotMap( game.SpotHashcode );
    if ( pFlashPlayer == nullptr || pSpot == nullptr ) {
        return;
    }

    // FUN_00743660
    const char *pDistrict = "Ohau";
    if ( gpMngSectorName != nullptr ) {
        pDistrict = gpMngSectorName->getSectorName(
            Eigen::Vector4f( pSpot->X, pSpot->Y, pSpot->Z, 0.0f ) );
    }
    pFlashPlayer->setVariableValueNonLinked( "/:Adress", pDistrict );
    pFlashPlayer->setVariableValueNonLinked(
        "/:WhatSpot", ( game.GameType == 1 ) ? "speed_m" : "race_m" );

    char rawHashcode[9] = {};
    memcpy( rawHashcode, &pSpot->Hashcode, sizeof( pSpot->Hashcode ) );
    const char *pName =
        gpDatabase->getStringByHashcode( 7, pSpot->NameHashcode );
    strncpy( challengeName, ( pName != nullptr ) ? pName : rawHashcode,
             sizeof( challengeName ) );
    challengeName[sizeof( challengeName ) - 1] = '\0';
    pFlashPlayer->setVariableValue( "/:ChallengeName", challengeName );

    for ( uint32_t i = 0; i < uint32_t( ClubGameEntry::kMaxPlayers ); i++ ) {
        char path[64];
        snprintf( path, sizeof( path ),
                  "/ss_menus/datas/cb_members/members/:member%d", i + 1 );
        pFlashPlayer->setVariableValueNonLinked(
            path, ( i < game.NumPlayers ) ? game.PlayerNames[i] : "" );
    }

    circleScaleY = 0.0f;
    circleScaleX = 0.0f;
    MngSpotPicture &spotPicture = pOwner->getSpotPicture();
    spotPicture.setTarget( pFlashPlayer, "/ss_menus/datas/pict" );
    spotPicture.showSpot( pSpot );
    pOwner->setShowSpotCircle( true );
    showCarCard( game.Session );
}

void MngClub::showFriendClubInfos() {
    // FUN_007a6100
    if ( !bGameDetailsEnabled ) {
        return;
    }

    const int32_t index = friendsList.getAbsoluteSelectedIndex();
    const edNetTeam::FriendTeam *pFriend = pOwner->getFriendTeam( index );
    if ( pFriend == nullptr ) {
        return;
    }
    const edNetTeam::TeamDetails &team = pFriend->Team;
    pSpot = gpScenaric->getSpotList().getSpotMap( team.SpotHashcode );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    pFlashPlayer->setVariableValueNonLinked( "/:ClubName", team.Name.c_str() );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubDescription",
                                             team.Description.c_str() );
    const std::vector<edNetFriends::Friend> &buddies =
        gpEdNetGamespyManager->getBuddies();
    pFlashPlayer->setVariableValueNonLinked(
        "/:PlayerName", ( size_t( index ) < buddies.size() )
                            ? buddies[index].Nick.c_str()
                            : "" );
    pFlashPlayer->setVariableValue( "/:ClubLevel", team.Level );
    pFlashPlayer->setVariableValue( "/:ClubRep", team.Reputation );
    pFlashPlayer->setVariableValue( "/:ClubMembers", pFriend->NumMembers );
    pFlashPlayer->setVariableValue( "/:nb_members", pFriend->NumMembers );

    const char *pDistrict = "";
    if ( team.TeamID != 0u && pSpot != nullptr ) {
        // FUN_00743660
        pDistrict = "Ohau";
        if ( gpMngSectorName != nullptr ) {
            pDistrict = gpMngSectorName->getSectorName(
                Eigen::Vector4f( pSpot->X, pSpot->Y, pSpot->Z, 0.0f ) );
        }
    }
    pFlashPlayer->setVariableValueNonLinked( "/:Adress", pDistrict );

    const std::vector<edNetTeam::TeamMemberDetails> &members =
        pOwner->getFriendClubMembers();
    bool bHasVicePresident = false;
    for ( uint32_t i = 0; i < uint32_t( GMClub::kMaxMembers ); i++ ) {
        char path[64];
        snprintf( path, sizeof( path ),
                  "/ss_menus/datas/cb_members/members/:member%d", i + 1 );
        if ( i >= members.size() ) {
            pFlashPlayer->setVariableValueNonLinked( path, "" );
            continue;
        }
        const edNetTeam::TeamMemberDetails &member = members[i];
        pFlashPlayer->setVariableValueNonLinked( path,
                                                 member.Nickname.c_str() );
        if ( member.Field34 != 1 && ( ( member.Rights >> 1 ) & 1u ) ) {
            bHasVicePresident = true;
        }
    }
    pFlashPlayer->setVariableValue( "/:IsVicePres",
                                    int32_t( bHasVicePresident ) );

    circleScaleY = 0.0f;
    circleScaleX = 0.0f;
    MngSpotPicture &spotPicture = pOwner->getSpotPicture();
    spotPicture.setTarget( pFlashPlayer, "ss_menus/datas/pict" );
    spotPicture.showSpot( pSpot );
    pOwner->setShowSpotCircle( true );
}

void MngClub::showCarCard( const edNetSessionTDU &session ) {
    // FUN_007a5800
    FlashClip group1;
    FlashClip group2;
    if ( !pFlashPlayer->getClipPlayer( "ss_menus/datas/car_cart/group_1",
                                       &group1 ) ||
         !pFlashPlayer->getClipPlayer( "ss_menus/datas/car_cart/group_2",
                                       &group2 ) ) {
        return;
    }

    int32_t carState = 0;
    if ( IsCarAllowedInSession( GetLobbyCurrentCar(), session ) ) {
        carState = 1;
    } else if ( FindGarageCarForSession( session ) != -1 ) {
        carState = 2;
    }
    pFlashPlayer->setVariableValue( "/:IsCarOk", carState );

    if ( session.ModelMin == session.ModelMax ) {
        group1.setProperty( eFlashProperty::FP_Visible, false );
        group2.setProperty( eFlashProperty::FP_Visible, false );
        const CarConfig *pCar = gpDatabase->getCarConfig( session.ModelMin );
        if ( pCar == nullptr ) {
            pFlashPlayer->setVariableValue(
                "/:vehicle_restriction",
                gpDatabase->getStringByHashcode( 0, kDefaultCarNameHashcode ) );
            return;
        }
        pFlashPlayer->setVariableValueNonLinked( "/:vehicle_restriction",
                                                 pCar->FullName.c_str() );
        return;
    }

    if ( session.BrandMin == session.BrandMax ) {
        group1.setProperty( eFlashProperty::FP_Visible, false );
        group2.setProperty( eFlashProperty::FP_Visible, false );
        const char *pBrandName =
            gpDatabase->getStringByHashcode( 0, kDefaultStringHashcode );
        const DBEntryBrand *pBrand = FindBrandByHashcode( session.BrandMin );
        if ( pBrand != nullptr ) {
            pBrandName = pBrand->BrandNameID.pAsString;
        }
        pFlashPlayer->setVariableValueNonLinked( "/:vehicle_restriction",
                                                 pBrandName );
        return;
    }

    if ( session.CategoryMin == 0 && session.CategoryMax == 0x7fffffff ) {
        group1.setProperty( eFlashProperty::FP_Visible, false );
        group2.setProperty( eFlashProperty::FP_Visible, false );
        const uint64_t typeHashcode =
            ( session.TypeMin > 0 )
                ? kGameParameterVehicleTypeOptions[session.TypeMin]
                : kAllVehicleTypesHashcode;
        pFlashPlayer->setVariableValueNonLinked(
            "/:vehicle_restriction",
            gpDatabase->getStringByHashcode( 0, typeHashcode ) );
        return;
    }

    static constexpr const char *kCategoryLabels[9] = {
        "A", "B", "C", "D", "E", "F", "G", "mA", "mB" };
    pFlashPlayer->setVariableValueNonLinked( "/:vehicle_restriction", "" );
    group1.setProperty( eFlashProperty::FP_Visible, true );
    int32_t categoryMin = session.CategoryMin;
    int32_t categoryMax = session.CategoryMax;
    if ( session.TypeMin > 1 ) {
        categoryMin += 7;
        categoryMax += 7;
    }
    group1.goToLabelAndPlay( kCategoryLabels[categoryMin], false );
    if ( categoryMin == categoryMax ) {
        group2.setProperty( eFlashProperty::FP_Visible, false );
        return;
    }
    group2.setProperty( eFlashProperty::FP_Visible, true );
    group2.goToLabelAndPlay( kCategoryLabels[categoryMax], false );
}

void MngClub::updateSpotCircle() {
    // FUN_007a5c80
    if ( circleScaleY == 0.0f || circleScaleX == 0.0f ) {
        circleScaleX = 156.0f; // DAT_00f41fb0
        circleScaleY = 128.0f; // DAT_00f4176c
        circleSizeX = 32.0f;   // DAT_00f41ae8
        circleSizeY = 32.0f;
    }

    FlashClip circle;
    if ( pSpot == nullptr ||
         !pFlashPlayer->getClipPlayer( "/ss_menus/datas/spot_location/circle",
                                       &circle ) ) {
        return;
    }
    const float x = pSpot->X * circleScaleX * 1.4796402e-05f - // DAT_00f418ec
                    circleSizeX * 0.5f;
    const float y = pSpot->Z * circleScaleY * 1.8084491e-05f - // DAT_00f418e8
                    circleSizeY * 0.5f;
    circle.setProperty( eFlashProperty::FP_X, x );
    circle.setProperty( eFlashProperty::FP_Y, y );
}

void MngClub::pause() {
    // FUN_007a5da0
    CountryFlagWidget::UnregisterCallbacks();
    if ( pMngFlash == nullptr ) {
        return;
    }
    pMngFlash->removeWidget( &prefsList );
    pMngFlash->removeWidget( &teamsTable );
    pMngFlash->removeWidget( &membersTable );
    pMngFlash->removeWidget( &interGamesList );
    pMngFlash->removeWidget( &memberGamesList );
    pMngFlash->removeWidget( &membersList );
    pMngFlash->removeWidget( &friendsList );
}

void MngClub::terminate() {
    // FUN_007a5d80
    CountryFlagWidget::UnregisterCallbacks();
}
