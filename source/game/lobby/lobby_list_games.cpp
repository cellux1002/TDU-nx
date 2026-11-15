#include "shared.h"
#include "lobby_list_games.h"

#include "gm_lobby.h"
#include "mng_lobby.h"

#include "core/binary_helpers.h"
#include "core/format.h"
#include "database/gs_database.h"
#include "flash/implementation/flash_player.h"
#include "flash/gs_flash.h"
#include "flash/movie_player.h"
#include "game/map/mng_trac_road.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/ige_file.h"
#include "game/scenaric/spots.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"
#include "ai/gs_ai.h"
#include "database/db_car_physics_data.h"
#include "game/scenaric/parameters/game_parameter.h"
#include "game/vehicle/car_desc.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/saved_garage.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "world/mng_sector_name.h"

static constexpr uint64_t kCollisionsOffHashcode = 0x33020f2;
static constexpr uint64_t kCollisionsOnHashcode = 0x3b7ee92;
static constexpr uint64_t kStatusInProgressHashcode = 0x1ff89912;
static constexpr uint64_t kStatusWaitingHashcode = 0x3b863c2;
static constexpr uint64_t kNoRestrictionHashcode = 0x38ff432; // DAT_00f94198
static constexpr uint64_t kEmptyArrayHashcode = 0x3834a02;
static constexpr int32_t kUnknownLevel = 7;
static constexpr int32_t kMaxDisplayedLevel = 5;
static constexpr float kMetersToKilometers = 0.001f; // FLOAT_00f4167c

static const char *GetGameModeName( const int32_t theme ) {
    // FUN_009af930 (DAT_00f68bf8)
    static constexpr const char *kGameModeNames[4] = { "timeAttack", "speed",
                                                       "driving", "race" };
    if ( theme < 0 || theme >= 4 ) {
        return nullptr;
    }
    return kGameModeNames[theme];
}

static int32_t GetEntryFee( const int32_t playerLevel ) {
    // FUN_0073d0d0
    switch ( playerLevel ) {
    case 0:
        return 1000;
    case 1:
        return 2000;
    case 2:
        return 4000;
    case 3:
        return 7000;
    case 4:
    case 5:
        return 10000;
    default:
        return 0;
    }
}

bool IsCarAllowedInSession( const CarDesc &car, const edNetSessionTDU &desc ) {
    // FUN_0075cce0
    const uint32_t configID = car.getCarConfigID();
    if ( configID < uint32_t( desc.ModelMin ) ||
         uint32_t( desc.ModelMax ) < configID ) {
        return false;
    }
    DBEntryCarPhysicsData *pEntry =
        gpDatabase->getCarDBEntry( int32_t( configID ) );
    if ( pEntry == nullptr ) {
        return true;
    }

    const uint64_t brandHashcode = pEntry->Brand->Hashcode;
    if ( brandHashcode < desc.BrandMin || desc.BrandMax < brandHashcode ) {
        return false;
    }
    const int32_t vehicleType = gpDatabase->isBike( pEntry ) ? 2 : 1;
    if ( vehicleType < desc.TypeMin || desc.TypeMax < vehicleType ) {
        return false;
    }

    const uint64_t groupHashcode =
        gpDatabase->getGameDB().Databases[1].getHashcodeForPointer(
            pEntry->CarGroup.pAsRawPointer );
    int32_t category = -1;
    for ( int32_t i = 0; i < 7; i++ ) {
        if ( kGameParameterCarCategoryOptions[i] == groupHashcode ) {
            category = i;
            break;
        }
    }
    for ( int32_t i = 0; i < 2; i++ ) {
        if ( kGameParameterBikeCategoryOptions[i] == groupHashcode ) {
            category = i;
            break;
        }
    }
    if ( category != -1 &&
         ( category < desc.CategoryMin || desc.CategoryMax < category ) ) {
        return false;
    }
    return true;
}

const CarDesc &GetLobbyCurrentCar() {
    // FUN_008978d0
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    return pSave->getGarage()->pCars[pSave->getDriver()->CurrentCar];
}

int32_t FindGarageCarForSession( const edNetSessionTDU &desc ) {
    // FUN_0075d5d0
    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    for ( int32_t i = 0; i < pGarage->getNumCars(); i++ ) {
        const GarageSlot *pCar = pGarage->getCarAtIndex( i, 0ull, false );
        if ( pCar->state != CarDesc::eState::CDS_PutOnEbay &&
             IsCarAllowedInSession( *pCar, desc ) ) {
            return i;
        }
    }
    return -1;
}

static void SetAddressFromSpot( FlashPlayer *pPlayer, const SpotMap *pSpot ) {
    if ( gpMngSectorName == nullptr ) {
        pPlayer->setVariableValueNonLinked( "/:Adress", " " );
        return;
    }
    if ( pSpot == nullptr ) {
        return;
    }
    const char *pSectorName = gpMngSectorName->getSectorName(
        Eigen::Vector4f( pSpot->X, pSpot->Y, pSpot->Z, 0.0f ) );
    if ( pSectorName != nullptr ) {
        pPlayer->setVariableValueNonLinked( "/:Adress", pSectorName );
    }
}

LobbyListGames::LobbyListGames()
    : FlashList(),
      sortOrder{},
      pOwner( nullptr ),
      numGames( 0 ),
      rows{},
      bQuickMatch( false ) {
    // FUN_00757140
    levelIndex = 1;
    field16_0x67 = true;
    for ( int32_t i = 0; i < kMaxRows; i++ ) {
        sortOrder[i] = i;
    }
    field_0x6a = true;
}

const edNetSessionTDU *LobbyListGames::getRow( const int32_t index ) const {
    if ( index < 0 || index >= numGames ) {
        return nullptr;
    }
    return &rows[index];
}

int32_t LobbyListGames::getListLength() const {
    // FUN_00756f10
    return numGames;
}

void LobbyListGames::open() {
    // FUN_00757440
    FlashList::open();
    pOwner->setGamesListOpen( true );
    pOwner->setHeadLineSelected( false );
}

void LobbyListGames::close() {
    // FUN_00757be0
    pOwner->setGamesListOpen( false );
    updateInfoPanel( true );
}

bool LobbyListGames::compareRows( const int32_t rowA,
                                  const int32_t rowB ) const {
    // FUN_00756f20
    const edNetSessionTDU &a = rows[rowA];
    const edNetSessionTDU &b = rows[rowB];
    switch ( selectedColumnIndex ) {
    case 0:
        return uint32_t( a.Theme ) >= uint32_t( b.Theme );
    case 1:
        return strcmp( a.HostName, b.HostName ) >= 0;
    case 2:
        if ( a.NumPlayers != b.NumPlayers ) {
            return a.NumPlayers >= b.NumPlayers;
        }
        return a.MaxPlayers >= b.MaxPlayers;
    case 3:
        return uint32_t( a.Collisions ) >= uint32_t( b.Collisions );
    case 4:
        return a.GameState >= b.GameState;
    default:
        return false;
    }
}

void LobbyListGames::sortRows() {
    // FUN_00757070
    for ( int32_t i = 0; i < kMaxRows; i++ ) {
        sortOrder[i] = i;
    }
    for ( int32_t i = 0; i < numGames - 1; i++ ) {
        for ( int32_t j = i + 1; j < numGames; j++ ) {
            const bool bGreaterOrEqual =
                compareRows( sortOrder[i], sortOrder[j] );
            if ( bInverted ? !bGreaterOrEqual : bGreaterOrEqual ) {
                std::swap( sortOrder[i], sortOrder[j] );
            }
        }
    }
}

void LobbyListGames::sort( int32_t /*param_1*/ ) {
    // FUN_00757420
    sortRows();
    reset();
    selectedLineChanged();
}

void LobbyListGames::update( const int32_t param_2, const int32_t param_3 ) {
    // FUN_00757c00
    if ( getListLength() <= param_2 ) {
        setLineState( eLineState::FLLS_Empty, param_3 );
        updateInfoPanel( false );
        return;
    }

    char path[128];
    snprintf( path, sizeof( path ), "%s/line%d/:IsValid", movieName.c_str(),
              param_3 + 1 );
    pMovie->setVariableValue( path, 1 );
    snprintf( path, sizeof( path ), "%s/line%d", movieName.c_str(),
              param_3 + 1 );
    pMovie->showFrame( "normal", path, false );

    const int32_t rowIndex = sortOrder[param_2];
    const edNetSessionTDU &row = rows[rowIndex];
    setLineField( param_3, "name", row.HostName );
    setLineFieldNonLinked(
        param_3, "collision",
        gpDatabase->getStringByHashcode( 0, row.Collisions == 0
                                                ? kCollisionsOffHashcode
                                                : kCollisionsOnHashcode ) );

    char text[32];
    if ( row.EntryFee == 0 ) {
        FormatMoneyString( text, 0 );
    } else {
        const int32_t level =
            gpPlayerData->getLoadedSave()->getAchievements()->getPlayerLevel();
        FormatMoneyString( text, GetEntryFee( level ) );
    }
    setLineFieldNonLinked( param_3, "fee", text );

    snprintf( text, sizeof( text ), "%d/%d", row.NumPlayers, row.MaxPlayers );
    setLineFieldNonLinked( param_3, "players", text );
    setLineFieldNonLinked( param_3, "reserved",
                           row.ClubReservation == 1 ? "CLUB" : "FREE" );
    if ( row.GameState == 0 ) {
        setLineFieldNonLinked(
            param_3, "status",
            gpDatabase->getStringByHashcode( 0, kStatusInProgressHashcode ) );
    } else if ( row.GameState == 1 ) {
        setLineFieldNonLinked(
            param_3, "status",
            gpDatabase->getStringByHashcode( 0, kStatusWaitingHashcode ) );
    }

    const char *pGameModeName = GetGameModeName( row.Theme );
    if ( pGameModeName != nullptr ) {
        showLineSubClipFrame( param_3, "text/gm", pGameModeName );
    }

    OTDU_LOG_DEBUG( "line_view %d line_list %d SortLine %d GetListSize %d : %s "
                    "%u.%u.%u.%u:%u %d/%d clubReservation %d\n",
                    param_3, param_2, rowIndex, getListLength(), row.HostName,
                    ( row.HostAddress.IP >> 24 ) & 0xff,
                    ( row.HostAddress.IP >> 16 ) & 0xff,
                    ( row.HostAddress.IP >> 8 ) & 0xff,
                    row.HostAddress.IP & 0xff, row.HostAddress.Port,
                    row.NumPlayers, row.MaxPlayers, row.ClubReservation );
    updateInfoPanel( false );
}

void LobbyListGames::selectedLineChanged() {
    // FUN_00757fb0
    updateInfoPanel( false );
}

void LobbyListGames::updateInfoPanel( const bool bHeadLine ) {
    // FUN_00757470
    FlashPlayer *pPlayer = pOwner->getFlashPlayer();
    GMLobby *pLobby = pOwner->getOwner();
    if ( pPlayer == nullptr || pLobby == nullptr ) {
        return;
    }

    if ( bHeadLine ||
         pPlayer->getVariableAsInt( "/array_games:head_line" ) == 1 ) {
        EventParameters &selected = gpScenaric->getSelectedEventParameters();
        selected.setNameVariable( pPlayer, "/:SpotName" );
        pLobby->setInfoSpot( nullptr );
        SetAddressFromSpot( pPlayer, pLobby->getSpot() );
        if ( selected.getGameType() != EventParameters::EGT_Speed ) {
            char distanceText[32];
            FormatRouteDistance( pLobby->getRouteDistanceKm(), distanceText );
            pPlayer->setVariableValueNonLinked( "/:Distance", distanceText );
        }
        pPlayer->setVariableValueNonLinked( "/:Level_range", "" );
        pPlayer->setVariableValue( "/:Level_min", kUnknownLevel );
        pPlayer->setVariableValue( "/:Level_max", kUnknownLevel );
        pPlayer->setVariableValueNonLinked(
            "/:vehicle_restriction",
            gpDatabase->getStringByHashcode( 0, kNoRestrictionHashcode ) );
        pPlayer->setVariableValueNonLinked( "/:GroupRestriction01", "empty" );
        pPlayer->setVariableValueNonLinked( "/:GroupRestriction02", "empty" );
        pLobby->updateLevelAndCarLocks();
        return;
    }

    const edNetSessionTDU *pRow = getRow( selectedLineIndex + firstLine );
    if ( pRow == nullptr ) {
        return;
    }
    SpotMap *pSpot = gpScenaric->getSpotList().getSpotMap( pRow->SpotHashcode );
    if ( pSpot == nullptr ) {
        return;
    }

    std::unique_ptr<EventParameters> pRestriction =
        std::make_unique<EventParameters>();
    std::unique_ptr<EventParameters> pSpotParameters =
        std::make_unique<EventParameters>();
    char spotName[9] = {};
    memcpy( spotName, &pSpot->Hashcode, sizeof( pSpot->Hashcode ) );
    ScenaricBank *pCheckpointBank = gpScenaric->getCheckpointBank();
    gpScenaric->setCheckpointBank( nullptr );
    LoadIGEFile( &gIGEFileRequest, spotName, nullptr, false,
                 pSpotParameters.get(), false, nullptr, nullptr );
    gpScenaric->setCheckpointBank( pCheckpointBank );

    pSpotParameters->setNameVariable( pPlayer, "/:SpotName" );
    pLobby->setInfoSpot( pSpot );
    SetAddressFromSpot( pPlayer, pSpot );

    if ( pSpotParameters->getGameType() != EventParameters::EGT_Speed ) {
        MngTracRoadMap &tracRoad = pLobby->getTracRoadMap();
        tracRoad.solveLegs( true );
        const float distanceKm =
            ComputeEventRouteLength( pSpotParameters.get(), &tracRoad ) *
            kMetersToKilometers;
        char distanceText[32];
        FormatRouteDistance( distanceKm, distanceText );
        pPlayer->setVariableValueNonLinked( "/:Distance", distanceText );
    }

    const int32_t levelMin = std::min( pRow->LevelMin + 1, kMaxDisplayedLevel );
    const int32_t levelMax = std::min( pRow->LevelMax + 1, kMaxDisplayedLevel );
    char levelText[32];
    snprintf( levelText, sizeof( levelText ), "%d - %d", levelMin, levelMax );
    pPlayer->setVariableValueNonLinked( "/:Level_range", levelText );
    if ( pRow->LevelMin == 0 && uint32_t( pRow->LevelMax ) > 3u ) {
        pPlayer->setVariableValueNonLinked( "/:Level_range", "" );
        pPlayer->setVariableValue( "/:Level_min", kUnknownLevel );
        pPlayer->setVariableValue( "/:Level_max", kUnknownLevel );
    } else {
        pPlayer->setVariableValue( "/:Level_min", levelMin );
        pPlayer->setVariableValue( "/:Level_max", levelMax );
    }

    pRestriction->getVehicleType().setValue( pRow->TypeMin, false );
    GameParameterVehicleRestriction &restriction =
        pRestriction->getVehicleRestriction();
    if ( pRow->ModelMin == pRow->ModelMax ) {
        restriction.setValue( 2, false );
        restriction.getModel().setValue( pRow->ModelMin, false );
    } else if ( pRow->BrandMin == pRow->BrandMax ) {
        restriction.setValue( 1, false );
        const uint64_t brandHashcode = ReverseEndianness64( pRow->BrandMin );
        restriction.getBrand().deserialize( &brandHashcode );
    } else if ( pRow->CategoryMin == pRow->CategoryMax ) {
        restriction.setValue( 3, false );
        restriction.getCategory().setValue( pRow->CategoryMin, false );
    } else if ( pRow->CategoryMin == 0 && pRow->CategoryMax == 0x7fffffff ) {
        restriction.setValue( 0, false );
    } else {
        restriction.setValue( 4, false );
        restriction.getCategoryFrom().setValue( pRow->CategoryMax, false );
        restriction.getCategoryTo().setValue( pRow->CategoryMin, false );
    }

    char restrictionText[0x80];
    pRestriction->buildVehicleRestrictionText(
        restrictionText, sizeof( restrictionText ) - 1, false );
    pRestriction->setGroupRestrictionVars( pPlayer );
    pPlayer->setVariableValueNonLinked( "/:vehicle_restriction",
                                        restrictionText );
}

void LobbyListGames::onGamesListLoaded( const int32_t newNumGames ) {
    // FUN_007580a0
    const std::vector<LobbySessionClient::Row> &clientRows =
        gOnline.getLobbySessionClient().getRows();
    numGames = std::min( newNumGames, kMaxRows );
    numGames = std::min( numGames, int32_t( clientRows.size() ) );
    for ( int32_t i = 0; i < numGames; i++ ) {
        rows[i] = clientRows[i].Session;
    }
    for ( int32_t i = 0; i < kMaxRows; i++ ) {
        sortOrder[i] = i;
    }

    FlashPlayer *pPlayer = pOwner->getFlashPlayer();
    if ( !bQuickMatch ) {
        if ( pPlayer != nullptr ) {
            pPlayer->setVariableValue(
                "/:empty_array",
                gpDatabase->getStringByHashcode( 0, kEmptyArrayHashcode ) );
        }
        const int32_t numMovies = gpFlash->getNumMovies( 1 );
        for ( int32_t i = 0; i < numMovies; i++ ) {
            MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, i );
            if ( pMovie != nullptr ) {
                pMovie->Flags &= ~0x80u;
            }
        }

        if ( numGames < 1 ) {
            if ( pPlayer != nullptr ) {
                field_0x6a = true;
                pPlayer->setVariableValueNonLinked( "/:IsEmpty", "1" );
                pPlayer->setVariableValueNonLinked(
                    "/:vehicle_restriction", gpDatabase->getStringByHashcode(
                                                 0, kNoRestrictionHashcode ) );
                pOwner->getOwner()->updateLevelAndCarLocks();
                pPlayer->setVariableValueNonLinked( "/:GroupRestriction01",
                                                    "empty" );
                pPlayer->setVariableValueNonLinked( "/:GroupRestriction02",
                                                    "empty" );
                pPlayer->setVariableValueNonLinked( "/:Level_range", "" );
                pPlayer->setVariableValue( "/:Level_min", kUnknownLevel );
                pPlayer->setVariableValue( "/:Level_max", kUnknownLevel );
                pOwner->setHeadLineSelected( true );
            }
        } else if ( pPlayer != nullptr ) {
            pPlayer->setVariableValueNonLinked( "/:IsEmpty", "0" );
        }
        if ( pPlayer != nullptr ) {
            pPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
        }
        reset();
        return;
    }

    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    bool bJoined = false;
    const CarDesc &currentCar = GetLobbyCurrentCar();
    for ( int32_t i = 0; i < numGames && !bJoined; i++ ) {
        if ( i < LobbySessionClient::kMaxListedGames &&
             IsCarAllowedInSession( currentCar, rows[i] ) ) {
            bJoined = lobbyClient.join( clientRows[i], i );
        }
    }
    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    if ( pGarage->pCars[Garage::kNumSavedCarSlots].state !=
         CarDesc::eState::CDS_Rental ) {
        for ( int32_t i = 0; i < numGames && !bJoined; i++ ) {
            if ( i >= LobbySessionClient::kMaxListedGames ) {
                continue;
            }
            const int32_t carIndex = FindGarageCarForSession( rows[i] );
            if ( carIndex == -1 ) {
                continue;
            }
            pOwner->swapLocalCar(
                *pGarage->getCarAtIndex( carIndex, 0ull, false ), false );
            bJoined = lobbyClient.join( clientRows[i], i );
        }
    }
    if ( numGames > 0 && bJoined ) {
        return;
    }

    bQuickMatch = false;
    if ( pPlayer == nullptr ) {
        return;
    }
    pPlayer->setVariableValueNonLinked( "/:IsGameFound", "0" );
    pPlayer->setVariableValue( "/:m_AvertText", gpDatabase->getStringByHashcode(
                                                    0, kEmptyArrayHashcode ) );
    pPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
}

void LobbyListGames::startQuickMatch() {
    // FUN_00757360
    bQuickMatch = true;
    FlashPlayer *pPlayer = pOwner->getFlashPlayer();
    if ( pPlayer == nullptr ) {
        return;
    }
    pPlayer->setVariableValueNonLinked( "/:ConnectOK", "0" );
    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    lobbyClient.pLobby = nullptr;
    pOwner->storeSearchPrefs();
    lobbyClient.enumerate( gpCP2PGameService->getSessionChallengeName(), pOwner,
                           kMaxRows );
    numGames = 0;
}

void LobbyListGames::onQuickMatchJoinResult( const bool bSuccess ) {
    // FUN_00757fc0
    static constexpr uint64_t kNoGameFoundHashcode = 0x3b70432;

    if ( !bQuickMatch ) {
        return;
    }
    FlashPlayer *pPlayer = pOwner->getFlashPlayer();
    if ( bSuccess ) {
        gpAI->setTrafficCategories( false, 0u );
        if ( pPlayer != nullptr ) {
            pPlayer->setVariableValueNonLinked( "/:IsGameFound", "1" );
        }
    } else if ( pPlayer != nullptr ) {
        pPlayer->setVariableValueNonLinked( "/:IsGameFound", "0" );
        pPlayer->setVariableValueNonLinked(
            "/:m_AvertText",
            gpDatabase->getStringByHashcode( 0, kNoGameFoundHashcode ) );
    }
    if ( pPlayer != nullptr ) {
        pPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
    }
    bQuickMatch = false;
}
