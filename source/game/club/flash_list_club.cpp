#include "shared.h"
#include "flash_list_club.h"

#include "database/gs_database.h"
#include "game/lobby/mng_lobby.h"
#include "game/scenaric/parameters/game_parameter.h"
#include "flash/implementation/flash_player.h"
#include "online/ed_net_gamespy_manager.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"

#include "gm_club.h"
#include "mng_club.h"

// DAT_00f91cf0
static constexpr int32_t kNumFriendStatuses = 14;
static constexpr uint64_t kFriendStatusMessages[kNumFriendStatuses] = {
    0x0ull,      0x54c594ull, 0x564c34ull, 0x57d2d4ull, 0x595974ull,
    0x5ae014ull, 0x5c66b4ull, 0x5ded54ull, 0x5f73f4ull, 0x51df64ull,
    0x536604ull, 0x54eca4ull, 0x567344ull, 0x55d704ull };

FlashListClub::FlashListClub() : FlashList(), pOwner( nullptr ) {
    levelIndex = 1;
    field16_0x67 = true;
}

void FlashListClub::refreshLines() {
    reset();
    selectedLineChanged();
}

static const char *
GetMemberHierarchyFrame( const edNetTeam::TeamMemberDetails &member ) {
    if ( member.Field34 != 0 ) {
        return "president";
    }
    return ( ( member.Rights >> 1 ) & 1u ) ? "vice_pres" : "member";
}

static void ShowGameMembers( FlashPlayer *pPlayer,
                             const GMClub::GameEntry &game,
                             const bool bPlaceholders ) {
    for ( int32_t i = 0; i < GMClub::GameEntry::kMaxPlayers; i++ ) {
        char path[64];
        snprintf( path, sizeof( path ),
                  "/ss_menus/datas/cb_members/members/:member%d", i + 1 );
        if ( uint32_t( i ) < game.NumPlayers ) {
            pPlayer->setVariableValueNonLinked( path, game.PlayerNames[i] );
        } else if ( bPlaceholders ) {
            char placeholder[16];
            snprintf( placeholder, sizeof( placeholder ), "aat%d", i + 1 );
            pPlayer->setVariableValueNonLinked( path, placeholder );
        } else {
            pPlayer->setVariableValueNonLinked( path, "" );
        }
    }
}

void FlashListClub::setLineCountry( const int32_t lineIndex,
                                    const int32_t country ) {
    (void)lineIndex;
    (void)country;
    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (country flag widget, MngClub
                             // +0x32c per line)
}

int32_t FlashListClubFriends::getListLength() const {
    // FUN_007a7220
    return int32_t( gpEdNetGamespyManager->getBuddies().size() );
}

void FlashListClubFriends::open() {
    // FUN_007a7770
    FlashList::open();
    GMClub *pClub = pOwner->getOwner();
    pClub->refreshFriendList( -1, false );
    pClub->setActiveList( GMClub::AL_Friends );
    OTDU_UNIMPLEMENTED; // TODO: ONLINE (country flag widget FUN_00781260 /
                        // FUN_007816a0 on
                        // "/ss_menus/club_arrays/friends/line", min(numLines,
                        // 20) lines)
}

void FlashListClubFriends::close() {
    // FUN_007a75b0
    FlashPlayer *pPlayer = pOwner->getMovie();
    const GMClub *pClub = pOwner->getOwner();
    pPlayer->setVariableValueNonLinked( "/:PlayerName",
                                        gpOnline->getUsername() );

    const edNetTeam::TeamDetails &team = pClub->getLocalTeam();
    if ( team.TeamID == 0u ) {
        char buffer[32];
        pPlayer->getVariableAsString( "/:m_NoName", buffer );
        pPlayer->setVariableValueNonLinked( "/:ClubName", buffer );
        pPlayer->getVariableAsString( "/:m_NoDescription", buffer );
        pPlayer->setVariableValueNonLinked( "/:ClubDescription", buffer );
    } else {
        pPlayer->setVariableValueNonLinked( "/:ClubName", team.Name.c_str() );
        pPlayer->setVariableValueNonLinked( "/:ClubDescription",
                                            team.Description.c_str() );

        const edNetTeam::TeamMemberDetails &member = pClub->getLocalMember();
        const char *pStatus = "member";
        if ( member.Field34 == 1 ) {
            pStatus = "president";
        } else if ( ( member.Rights >> 1 ) & 1u ) {
            pStatus = "vice-pres";
        }
        pPlayer->setVariableValueNonLinked( "/:MemberStatus", pStatus );
        pPlayer->setVariableValue( "/:ClubLevel", team.Level );
        pPlayer->setVariableValue( "/:ClubRep", team.Reputation );
        pPlayer->setVariableValue( "/:ClubMembers", pClub->getNumMembers() );
    }

    OTDU_UNIMPLEMENTED; // TODO: ONLINE (country flag widget: remove the draw
                        // callbacks FUN_00781630 / FUN_00781610)
    bOpened = false;
}

void FlashListClubFriends::update( const int32_t absoluteIndex,
                                   const int32_t lineIndex ) {
    // FUN_007a7240
    GMClub *pClub = pOwner->getOwner();
    const edNetTeam::FriendTeam *pEntry = pClub->getFriendTeam( absoluteIndex );
    const std::vector<edNetFriends::Friend> &buddies =
        gpEdNetGamespyManager->getBuddies();
    if ( pEntry == nullptr || size_t( absoluteIndex ) >= buddies.size() ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        setLineCountry( lineIndex, 0 );
        return;
    }

    setLineFieldNonLinked( lineIndex, "col_1",
                           buddies[absoluteIndex].Nick.c_str() );

    const int32_t status = pClub->getFriendStatus( absoluteIndex );
    const edNetTeam::TeamDetails &team = pEntry->Team;
    if ( team.TeamID == 0u ) {
        setLineFieldNonLinked( lineIndex, "col_2", "" );
        setLineCountry( lineIndex, 0 );
        setLineSubClipVisible( lineIndex, "lvl", false );
        setLineSubClipVisible( lineIndex, "fame", false );
    } else {
        setLineFieldNonLinked( lineIndex, "col_2", team.Name.c_str() );
        setLineCountry( lineIndex, int32_t( team.Field60 ) );
        setLineSubClipVisible( lineIndex, "lvl", true );
        setLineSubClipVisible( lineIndex, "fame", true );
        playLineSubClip( lineIndex, "lvl", int32_t( team.Level ) );
        playLineSubClip( lineIndex, "fame", int32_t( team.Reputation ) );
    }

    switch ( status ) {
    case 0:
    case 13:
        showLineSubClipFrame( lineIndex, "msg", "none" );
        setLineState( eLineState::FLLS_Normal, lineIndex );
        return;
    case 6:
    case 7:
        showLineSubClipFrame( lineIndex, "msg", "received" );
        setLineState( eLineState::FLLS_Normal, lineIndex );
        return;
    case 1:
    case 2:
        showLineSubClipFrame( lineIndex, "msg", "empty" );
        break;
    case 3:
        showLineSubClipFrame( lineIndex, "msg", "your_club" );
        break;
    case 4:
    case 5:
        showLineSubClipFrame( lineIndex, "msg", "sent" );
        break;
    default:
        showLineSubClipFrame( lineIndex, "msg", "none" );
        break;
    }
    setLineState( eLineState::FLLS_Red, lineIndex );
}

void FlashListClubFriends::selectedLineChanged() {
    // FUN_007a76e0
    const int32_t absoluteIndex = firstLine + selectedLineIndex;
    GMClub *pClub = pOwner->getOwner();
    pClub->refreshFriendList( absoluteIndex, false );
    pClub->setActiveList( GMClub::AL_Friends );

    const int32_t status = pClub->getFriendStatus( absoluteIndex );
    if ( status > 0 && status < kNumFriendStatuses ) {
        pOwner->getMovie()->setVariableValue(
            "/:msg", gpDatabase->getStringByHashcode(
                         11, kFriendStatusMessages[status] ) );
    }
}

int32_t FlashListClubMembers::getListLength() const {
    // FUN_007a6400
    return pOwner->getOwner()->getNumMembers();
}

void FlashListClubMembers::open() {
    // FUN_007a6670
    GMClub *pClub = pOwner->getOwner();
    pClub->resetMemberList();
    FlashList::open();
    pOwner->getMovie()->setVariableValueNonLinked( "/:empty_array", "" );
    pClub->refreshMemberList();
    pClub->setActiveList( GMClub::AL_Members );
    OTDU_UNIMPLEMENTED; // TODO: ONLINE (country flag widget FUN_00781260 /
                        // FUN_007816a0 on
                        // "/ss_menus/club_arrays/arrays/members/line",
                        // min(numLines, 20) lines)
}

void FlashListClubMembers::update( const int32_t absoluteIndex,
                                   const int32_t lineIndex ) {
    // FUN_007a6410
    if ( absoluteIndex >= getListLength() ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        setLineCountry( lineIndex, 0 );
        return;
    }

    const GMClub *pClub = pOwner->getOwner();
    const edNetTeam::TeamMemberDetails &member =
        pClub->getMember( absoluteIndex );
    if ( member.UserID == pClub->getLocalUserID() || member.Field34 == 1 ) {
        setLineState( eLineState::FLLS_Red, lineIndex );
    } else {
        setLineState( eLineState::FLLS_Normal, lineIndex );
    }

    setLineFieldNonLinked( lineIndex, "name", member.Nickname.c_str() );
    showLineSubClipFrame( lineIndex, "hierarchy",
                          GetMemberHierarchyFrame( member ) );
    setLineFieldNonLinked( lineIndex, "vehicle", "" );
    playLineSubClip( lineIndex, "text/lvl", int32_t( member.Field40 ) );
    setLineCountry( lineIndex, int32_t( member.Field3C ) );
}

FlashListClubMemberGames::FlashListClubMemberGames() : FlashListClub() {
    // FUN_007a6cc0
    field17_0x68 = true;
}

int32_t FlashListClubMemberGames::getListLength() const {
    // FUN_007a6cb0
    return pOwner->getOwner()->getNumMembers();
}

void FlashListClubMemberGames::open() {
    // FUN_007a71d0
    FlashList::open();
    GMClub *pClub = pOwner->getOwner();
    pClub->refreshGameList();
    pClub->setActiveList( GMClub::AL_MemberGames );
}

void FlashListClubMemberGames::update( const int32_t absoluteIndex,
                                       const int32_t lineIndex ) {
    // FUN_007a6ef0
    if ( absoluteIndex >= getListLength() ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        return;
    }

    const GMClub *pClub = pOwner->getOwner();
    const edNetTeam::TeamMemberDetails &member =
        pClub->getMember( absoluteIndex );
    setLineFieldNonLinked( lineIndex, "col_3", member.Nickname.c_str() );
    showLineSubClipFrame( lineIndex, "hierarchy",
                          GetMemberHierarchyFrame( member ) );

    if ( member.UserID == pClub->getLocalUserID() ) {
        setLineState( eLineState::FLLS_Red, lineIndex );
        showLineSubClipFrame( lineIndex, "gm", "free" );
        setLineFieldNonLinked( lineIndex, "col_5", "" );
        setLineFieldNonLinked( lineIndex, "col_6", "" );
        return;
    }

    if ( gpCP2PGameService->findPlayerByUserID( member.UserID ) != nullptr ) {
        setLineState( eLineState::FLLS_Disabled, lineIndex );
        showLineSubClipFrame( lineIndex, "gm", "free" );
        setLineFieldNonLinked( lineIndex, "col_5", "" );
        setLineFieldNonLinked( lineIndex, "col_6", "" );
        return;
    }

    const GMClub::GameEntry *pGame =
        pClub->findGameByNickname( member.Nickname.c_str() );
    if ( pGame == nullptr ) {
        setLineState( eLineState::FLLS_Disabled, lineIndex );
        showLineSubClipFrame( lineIndex, "gm", "not_here" );
        setLineFieldNonLinked( lineIndex, "col_5", "" );
        setLineFieldNonLinked( lineIndex, "col_6", "" );
        return;
    }

    setLineState( eLineState::FLLS_Normal, lineIndex );
    showLineSubClipFrame( lineIndex, "gm",
                          ( pGame->GameType == 1 ) ? "speed_m" : "race_m" );
    setLineField( lineIndex, "col_5", pGame->pSpotName );
    char players[32];
    snprintf( players, sizeof( players ), "%d/%d", pGame->NumPlayers,
              pGame->MaxPlayers );
    setLineFieldNonLinked( lineIndex, "col_6", players );
}

void FlashListClubMemberGames::selectedLineChanged() {
    // FUN_007a6d60
    const int32_t absoluteIndex = firstLine + selectedLineIndex;
    const bool bHeaderSelected = field17_0x68 && field18_0x69;
    if ( absoluteIndex < 0 && !bHeaderSelected ) {
        return;
    }

    FlashPlayer *pPlayer = pOwner->getMovie();
    if ( bHeaderSelected ) {
        pPlayer->showFrame( "create_game", "/help", true );
        return;
    }

    const GMClub *pClub = pOwner->getOwner();
    const GMClub::GameEntry *pGame = pClub->findGameByNickname(
        pClub->getMember( absoluteIndex ).Nickname.c_str() );
    if ( pGame == nullptr || pGame->NumPlayers == 0u ) {
        pPlayer->showFrame( "member", "/help", true );
        return;
    }

    pPlayer->showFrame( "join_game", "/help", true );
    pPlayer->setVariableValueNonLinked(
        "/:WhatSpot", ( pGame->GameType == 1 ) ? "speed_m" : "race_m" );
    ShowGameMembers( pPlayer, *pGame, false );
}

FlashListClubInterGames::FlashListClubInterGames() : FlashListClub() {
    // FUN_007a67c0
    field17_0x68 = true;
}

int32_t FlashListClubInterGames::getListLength() const {
    // FUN_007a67a0
    return pOwner->getOwner()->getNumJoinableGames();
}

void FlashListClubInterGames::open() {
    // FUN_007a6ab0
    FlashList::open();
    setInputEnabled( true );
    GMClub *pClub = pOwner->getOwner();
    pClub->searchInterGame();
    pClub->setActiveList( GMClub::AL_InterClubGames );
}

void FlashListClubInterGames::update( const int32_t absoluteIndex,
                                      const int32_t lineIndex ) {
    // FUN_007a6860
    if ( absoluteIndex >= getListLength() ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        return;
    }

    const GMClub::GameEntry *pGame =
        pOwner->getOwner()->getJoinableGame( absoluteIndex );
    if ( pGame == nullptr || pGame->NumPlayers == 0u ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        showLineSubClipFrame( lineIndex, "hierarchy", "member" );
        setLineFieldNonLinked( lineIndex, "col_3", "" );
        showLineSubClipFrame( lineIndex, "gm", "not_here" );
        setLineFieldNonLinked( lineIndex, "col_5", "" );
        setLineFieldNonLinked( lineIndex, "col_6", "" );
        return;
    }

    setLineState( eLineState::FLLS_Normal, lineIndex );
    showLineSubClipFrame( lineIndex, "hierarchy", "member" );
    setLineFieldNonLinked( lineIndex, "col_3", pGame->Name );
    showLineSubClipFrame( lineIndex, "gm",
                          ( pGame->GameType != 0 ) ? "race_m" : "speed_m" );
    setLineField( lineIndex, "col_5", pGame->pSpotName );
    char players[32];
    snprintf( players, sizeof( players ), "%d/%d", pGame->NumPlayers, 8 );
    setLineFieldNonLinked( lineIndex, "col_6", players );
}

void FlashListClubInterGames::selectedLineChanged() {
    // FUN_007a6af0
    const int32_t absoluteIndex = firstLine + selectedLineIndex;
    const bool bHeaderSelected = field17_0x68 && field18_0x69;
    if ( absoluteIndex < 0 && !bHeaderSelected ) {
        return;
    }

    FlashPlayer *pPlayer = pOwner->getMovie();
    if ( bHeaderSelected ) {
        pPlayer->showFrame( "create_game", "/help", true );
        return;
    }

    const GMClub::GameEntry *pGame =
        pOwner->getOwner()->getJoinableGame( absoluteIndex );
    OTDU_UNIMPLEMENTED; // TODO: CLUBS (GSOnline +0xaec0 one player join flag)
    const bool bAllowSinglePlayerGame = false;
    // Retail dereferences pGame unchecked (null while no game is listed)
    if ( pGame == nullptr || pGame->NumPlayers == 0u ||
         ( !bAllowSinglePlayerGame && pGame->NumPlayers <= 1u ) ) {
        pPlayer->showFrame( "member", "/help", true );
        return;
    }

    pPlayer->showFrame( "join_game", "/help", true );
    pPlayer->setVariableValueNonLinked(
        "/:WhatSpot", ( pGame->GameType != 0 ) ? "race_m" : "speed_m" );
    ShowGameMembers( pPlayer, *pGame, true );
    pOwner->showGameDetails( *pGame );
}

static constexpr int32_t kPrefSessionCategory = 0x63;
static constexpr int32_t kPrefRulesCategory = 0x65;

static bool IsClubPrefListed( const GameParameter *pParameter ) {
    // FUN_007a5100 (inlined in FUN_007a5270 / FUN_007a52b0)
    const int32_t category = pParameter->getCategory();
    return ( category == kPrefSessionCategory ||
             category == kPrefRulesCategory ) &&
           ( !pParameter->isTrackingParent() || pParameter->isEnabled() );
}

ClubListPrefs::ClubListPrefs()
    : FlashListParameters(), pOwner( nullptr ), tag( kPreferencesTag ) {
    // FUN_007a5690 (inlined)
}

int32_t ClubListPrefs::getListLength() const {
    // FUN_007a5270
    int32_t length = 0;
    for ( GameParameter *pParameter = pOwner->getPrefParameters().getHead();
          pParameter != nullptr; pParameter = pParameter->getNext() ) {
        if ( IsClubPrefListed( pParameter ) ) {
            length++;
        }
    }
    return length + 1;
}

void ClubListPrefs::open() {
    // FUN_007a5c30
    gbGameParameterOwnedCarsOnly = true;
    pOwner->getMovie()->setVariableValue( "/:IsNotValid", 0 );
    pOwner->loadSearchPrefs();
    FlashList::open();
}

void ClubListPrefs::close() {
    // FUN_007a5260
    gbGameParameterOwnedCarsOnly = false;
    bOpened = false;
}

GameParameter *ClubListPrefs::getParameter( const int32_t index ) {
    // FUN_007a52f0 / FUN_007a52b0
    int32_t listedIndex = 0;
    for ( GameParameter *pParameter = pOwner->getPrefParameters().getHead();
          pParameter != nullptr; pParameter = pParameter->getNext() ) {
        if ( !IsClubPrefListed( pParameter ) ) {
            continue;
        }
        if ( listedIndex == index ) {
            return pParameter;
        }
        listedIndex++;
    }
    return nullptr;
}

const char *ClubListPrefs::applyClick( GameParameter *pParameter,
                                       int32_t *pOutCheckBoxState ) {
    // FUN_007a5240
    return pParameter->onClick( pOutCheckBoxState );
}

bool ClubListPrefs::isNextStepLine( const int32_t index ) {
    // FUN_007a50e0
    return index == getListLength() - 1;
}

bool ClubListPrefs::isParameterEditable( GameParameter *pParameter ) {
    // FUN_007a51a0
    if ( pParameter == nullptr ) {
        return false;
    }
    return gpCP2PGameService->getLocalPlayer() == nullptr ||
           pParameter->getCategory() != kPrefSessionCategory;
}
