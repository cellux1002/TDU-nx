#include "shared.h"
#include "drive_in_challenge_list.h"

#include "core/format.h"
#include "core/time.h"
#include "database/gs_database.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "game/instant_challenge/gm_instant_challenge.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/ige_file.h"
#include "gm_drive_in.h"
#include "online/gs_online.h"
#include "online/net/ed_net_config.h"
#include "player_data/gs_playerdata.h"
#include "tdu_instance.h"

static DriveInChallengeRecord
    gDriveInChallenges[DriveInChallengeList::kMaxRecords]; // DAT_010d7160
static uint32_t gDriveInListRefreshTime = 0u;              // DAT_010d7158

void ResetDriveInListRefreshTime() { gDriveInListRefreshTime = 0u; }

static constexpr double kListRewardRatio = 0.9; // DAT_00f417c8
static constexpr float kScoreToSpeed = 0.001f;  // DAT_00f4167c
static constexpr float kMsToMph = 2.2374146f;   // DAT_00f419f4
static constexpr float kMsToKmh = 3.6f;         // DAT_00f41768
static constexpr uint64_t kSpeedUnitImperialHashcode = 0x5a7a73ull;
static constexpr uint64_t kSpeedUnitMetricHashcode = 0x5438e3ull;
static constexpr int32_t kMaxGameTypeIndex = 7;

static uint32_t GetTickCountMs() {
    // FUN_00606ed0
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

static bool CompareRecords( const int32_t indexA,
                            const int32_t indexB,
                            const int32_t column ) {
    // FUN_0079caf0
    const edNetCustomChallenge::ListRecord &a =
        gDriveInChallenges[indexA].Record;
    const edNetCustomChallenge::ListRecord &b =
        gDriveInChallenges[indexB].Record;
    switch ( column ) {
    case 0:
        return a.GameType >= b.GameType;
    case 1:
        return StringCmpI( a.Name.c_str(), b.Name.c_str() ) <= 0;
    case 2:
        return a.Fee >= b.Fee;
    case 3:
        return a.Reward >= b.Reward;
    case 4:
        return a.TimeLeft >= b.TimeLeft;
    default:
        return indexA >= indexB;
    }
}

static int32_t CountValidRecords() {
    // FUN_0079cc30
    int32_t numValid = 0;
    for ( const DriveInChallengeRecord &record : gDriveInChallenges ) {
        if ( record.bValid ) {
            numValid++;
        }
    }
    return numValid;
}

static const char *GetGameTypeFrame( const uint32_t gameType ) {
    // FUN_0079e1d0
    const int32_t index =
        int32_t( gameType ) > kMaxGameTypeIndex ? 0 : int32_t( gameType );
    const char *pName = GMInstantChallenge::GetGameModeName( index );
    return ( pName != nullptr ) ? pName
                                : GMInstantChallenge::GetGameModeName( 0 );
}

char *FormatDriveInScore( char *pOutText,
                          const size_t size,
                          const uint32_t gameType,
                          const uint32_t score ) {
    if ( gameType != edNetCustomChallenge::GT_Speed ) {
        return FormatCentiseconds( pOutText, score / 10u );
    }
    const bool bImperial = gpPlayerData->isUsingImperialUnits();
    const float speed =
        float( score ) * kScoreToSpeed * ( bImperial ? kMsToMph : kMsToKmh );
    snprintf( pOutText, size, "%.2f %s", double( speed ),
              gpDatabase->getStringByHashcode(
                  0, bImperial ? kSpeedUnitImperialHashcode
                               : kSpeedUnitMetricHashcode ) );
    return pOutText;
}

void DriveInChallengeList::InvalidateCache() { gDriveInListRefreshTime = 0u; }

DriveInChallengeList::DriveInChallengeList()
    : FlashList(),
      sortOrder{},
      pOwner( nullptr ),
      numRecords( 0 ),
      numPending( 0 ),
      numTotal( 0 ),
      numReceived( 0 ),
      sortColumn( 0 ),
      bLoading( false ) {
    // FUN_0079cda0
    field_0x66 = true;
}

const DriveInChallengeRecord &DriveInChallengeList::getSelectedRecord() const {
    return gDriveInChallenges[sortOrder[firstLine + selectedLineIndex]];
}

void DriveInChallengeList::clearRecords() {
    // FUN_0079cbd0
    numRecords = 0;
    for ( int32_t i = 0; i < kMaxRecords; i++ ) {
        sortOrder[i] = i;
        gDriveInChallenges[i].bValid = false;
    }
}

void DriveInChallengeList::resetSortOrder() {
    // FUN_0079cc10
    for ( int32_t i = 0; i < kMaxRecords; i++ ) {
        sortOrder[i] = i;
    }
}

void DriveInChallengeList::sortRows( const int32_t column ) {
    // FUN_0079ccd0
    resetSortOrder();
    for ( int32_t i = 0; i < numRecords - 1; i++ ) {
        for ( int32_t j = i + 1; j < numRecords; j++ ) {
            if ( CompareRecords( sortOrder[i], sortOrder[j], column ) ==
                 bool( bInverted ) ) {
                std::swap( sortOrder[i], sortOrder[j] );
            }
        }
    }
}

void DriveInChallengeList::finishLoading() {
    // FUN_0079ce70 (inlined)
    numRecords = numPending;
    if ( numRecords == 0 ) {
        clearRecords();
    }
    bLoading = false;
    reset();
    selectedLineChanged();
}

void DriveInChallengeList::requestCount() {
    // FUN_0079cd70
    bLoading = true;
    numPending = 0;
    gpOnline->sendCustomChallengeCount();
}

bool DriveInChallengeList::onMessage( FlashMessage *pMessage,
                                      FlashPlayer *pPlayer ) {
    // FUN_0079d270
    if ( *pMessage == kScrollDown && pOwner->getMovie() != nullptr ) {
        pOwner->getMovie()->showFrame( "open", "spotname", true );
    }
    return FlashList::onMessage( pMessage, pPlayer );
}

int32_t DriveInChallengeList::getListLength() const {
    // FUN_0079ccc0
    return numRecords;
}

void DriveInChallengeList::open() {
    // FUN_0079d300
    const uint32_t nowMs = GetTickCountMs();
    const bool bRefresh =
        gDriveInListRefreshTime == 0u ||
        gDriveInListRefreshTime +
                uint32_t( gNetConfig.getInt( "DRIVEIN_LIST_REFRESH_DT" ) ) <
            nowMs;

    pOwner->openPanel( GMDriveIn::TH_List );
    if ( bRefresh ) {
        clearRecords();
    } else {
        resetSortOrder();
        numPending = CountValidRecords();
        numRecords = numPending;
    }
    sortColumn = 0;
    bLoading = false;
    FlashList::open();

    FlashPlayer *pDriveInMovie = gpFlash->getFlashPlayer( "DRIVE_IN" );
    if ( pDriveInMovie != nullptr ) {
        pDriveInMovie->setVariableValueNonLinked( "/:SpotName", "" );
    }

    if ( bRefresh ) {
        gDriveInListRefreshTime = nowMs;
        requestCount();
    } else {
        finishLoading();
    }
}

void DriveInChallengeList::close() {
    // FUN_0079cca0
    pOwner->closePanel();
}

void DriveInChallengeList::sort( int32_t column ) {
    // FUN_0079ce40
    sortColumn = column;
    sortRows( column );
    reset();
    selectedLineChanged();
}

void DriveInChallengeList::update( const int32_t listIndex,
                                   const int32_t lineIndex ) {
    // FUN_0079d480
    if ( listIndex >= getListLength() ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        return;
    }

    char linePath[128];
    char validPath[128];
    snprintf( linePath, sizeof( linePath ), "%s/line%d", movieName.c_str(),
              lineIndex + 1 );
    snprintf( validPath, sizeof( validPath ), "%s/line%d/:IsValid",
              movieName.c_str(), lineIndex + 1 );
    pMovie->setVariableValue( validPath, 1 );
    pMovie->showFrame( "normal", linePath, false );

    const edNetCustomChallenge::ListRecord &record =
        gDriveInChallenges[sortOrder[listIndex]].Record;
    if ( record.bFileByID ) {
        pMovie->setVariableValue( validPath, 1 );
        pMovie->showFrame( "blue", linePath, false );
    }

    setLineFieldNonLinked( lineIndex, "name", record.Name.c_str() );

    char text[64];
    FormatMoneyString( text, int32_t( record.Fee ) );
    setLineFieldNonLinked( lineIndex, "fees", text );
    FormatMoneyString( text, int32_t( record.Reward ) );
    setLineFieldNonLinked( lineIndex, "reward", text );
    FormatTimeLeft( text, record.TimeLeft );
    setLineFieldNonLinked( lineIndex, "time_left", text );

    showLineSubClipFrame( lineIndex, "text/gm_ic",
                          GetGameTypeFrame( record.GameType ) );
}

void DriveInChallengeList::selectedLineChanged() {
    // FUN_0079d720
    if ( bLoading || gpTestDriveInstance->hasRequestedExit() ) {
        return;
    }
    if ( getListLength() <= 0 ) {
        pOwner->hideDetails();
        return;
    }
    const DriveInChallengeRecord &selected = getSelectedRecord();
    gpScenaric->getDriveInData().Fee = int32_t( selected.Record.Fee );
    pOwner->requestDetails( selected );
}

void DriveInChallengeList::onCountAnswer() {
    // FUN_0079d1b0
    bLoading = true;
    clearRecords();
    pOwner->resetIGECache();
    numPending = 0;
    numReceived = 0;
    numTotal =
        Min( int32_t( gpOnline->getCustomChallengeCount() ), kMaxRecords );
    numRecords = 0;
    if ( numTotal > 0 ) {
        gpOnline->sendCustomChallengeList(
            0u, edNetCustomChallenge::kListPageSize );
        return;
    }
    finishLoading();
}

void DriveInChallengeList::onListAnswer() {
    // FUN_0079cea0
    const edNetCustomChallenge::ListReply &reply =
        gpOnline->getCustomChallengeList();
    for ( const edNetCustomChallenge::ListRecord &record : reply.Records ) {
        numReceived++;
        if ( numPending >= kMaxRecords ) {
            continue;
        }

        DriveInChallengeRecord &entry = gDriveInChallenges[numPending];
        entry.Record = record;
        entry.Record.Reward =
            uint32_t( double( record.Reward ) * kListRewardRatio );
        entry.bValid = true;

        if ( !entry.Record.bFileByID ) {
            numPending++;
        } else if ( gpPlayerData->getOnlineOp( 7 ) &&
                    ( entry.Record.Hardcore == 0u ||
                      gpPlayerData->hasHardcoreMode() ) ) {
            numPending++;
        }
    }

    if ( !reply.Records.empty() && numReceived < numTotal ) {
        gpOnline->sendCustomChallengeList(
            uint32_t( numReceived ), edNetCustomChallenge::kListPageSize );
        return;
    }
    finishLoading();
}

static constexpr uint32_t kDefaultUploadDuration = 0x93a80; // 7 days
static constexpr int32_t kMaxUploadedFiles = 0xf9;
static constexpr uint64_t kNoUserIGEFileHashcode = 0x34fb6e2ull;
static constexpr const char *kNoValue = "--";

DriveInUploadList::DriveInUploadList()
    : FlashList(),
      entries(),
      sortOrder{},
      pOwner( nullptr ),
      numEntries( 0 ),
      sortColumn( 0 ),
      bDirty( false ) {
    // FUN_0079be80
    for ( int32_t i = 0; i < kMaxEntries; i++ ) {
        sortOrder[i] = i;
    }
}

int32_t DriveInUploadList::getListLength() const {
    // FUN_0079bbe0
    return numEntries;
}

const DriveInUploadEntry *DriveInUploadList::getSelectedEntry() const {
    if ( numEntries <= 0 ) {
        return nullptr;
    }
    return &entries[sortOrder[firstLine + selectedLineIndex]];
}

bool DriveInUploadList::isOwnChallenge(
    const DriveInUploadEntry &entry ) const {
    const DriveInData &data = gpScenaric->getDriveInData();
    return data.bOwnValid && strcmp( entry.pName, data.pName ) == 0;
}

bool DriveInUploadList::compareEntries( const int32_t indexA,
                                        const int32_t indexB,
                                        const int32_t column ) const {
    // FUN_0079bbf0
    const DriveInUploadEntry &a = entries[indexA];
    const DriveInUploadEntry &b = entries[indexB];
    switch ( column ) {
    case 0:
        return a.GameType >= b.GameType;
    case 1:
        return StringCmpI( a.pName, b.pName ) <= 0;
    case 2:
        return a.Fee >= b.Fee;
    case 3:
        return a.Reward >= b.Reward;
    case 4:
        if ( isOwnChallenge( a ) ) {
            return true;
        }
        if ( isOwnChallenge( b ) ) {
            return false;
        }
        return StringCmpI( a.pName, b.pName ) <= 0;
    default:
        return indexA >= indexB;
    }
}

void DriveInUploadList::sortRows( const int32_t column ) {
    // FUN_0079bda0
    for ( int32_t i = 0; i < kMaxEntries; i++ ) {
        sortOrder[i] = i;
    }
    for ( int32_t i = 0; i < numEntries - 1; i++ ) {
        for ( int32_t j = i + 1; j < numEntries; j++ ) {
            if ( compareEntries( sortOrder[i], sortOrder[j], column ) ==
                 bool( bInverted ) ) {
                std::swap( sortOrder[i], sortOrder[j] );
            }
        }
    }
}

void DriveInUploadList::open() {
    // FUN_0079bfa0
    pOwner->openPanel( GMDriveIn::TH_Upload );
    FlashList::open();
    reset();
    selectedLineChanged();
    pOwner->refreshOwnChallenge();
}

void DriveInUploadList::close() {
    // FUN_0079bbc0
    bDirty = false;
    pOwner->closePanel();
}

void DriveInUploadList::sort( int32_t column ) {
    // FUN_0079bf40
    sortColumn = column;
    sortRows( column );
    reset();
    selectedLineChanged();
}

void DriveInUploadList::scroll( int32_t direction ) {
    // FUN_0079bf80
    FlashList::scroll( direction );
    bDirty = true;
}

void DriveInUploadList::selectedLineChanged() {
    // FUN_0079bd90
    bDirty = true;
}

void DriveInUploadList::update( const int32_t listIndex,
                                const int32_t lineIndex ) {
    // FUN_0079c0b0
    if ( listIndex >= getListLength() ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        return;
    }

    DriveInUploadEntry &entry = entries[sortOrder[listIndex]];
    DriveInData &data = gpScenaric->getDriveInData();
    const bool bOwn =
        isOwnChallenge( entry ) && entry.GameType == data.OwnGameType;
    if ( bOwn ) {
        entry.Reward = data.OwnReward;
        entry.Fee = data.OwnFee;
    }

    char linePath[128];
    char validPath[128];
    snprintf( linePath, sizeof( linePath ), "%s/line%d", movieName.c_str(),
              lineIndex + 1 );
    snprintf( validPath, sizeof( validPath ), "%s/line%d/:IsValid",
              movieName.c_str(), lineIndex + 1 );
    pMovie->setVariableValue( validPath, 1 );
    pMovie->showFrame( "normal", linePath, false );
    if ( entry.bTested == 0u ) {
        pMovie->setVariableValue( validPath, 0 );
        pMovie->showFrame( "disabled", linePath, false );
    }
    if ( bOwn ) {
        setLineState( eLineState::FLLS_Red, lineIndex );
    }

    setLineFieldNonLinked( lineIndex, "name", entry.pName );

    char text[64];
    if ( bOwn ) {
        FormatMoneyString( text, int32_t( data.OwnFee ) );
    } else if ( entry.Fee == 0u ) {
        strcpy( text, kNoValue );
    } else {
        FormatMoneyString( text, int32_t( entry.Fee ) );
    }
    setLineFieldNonLinked( lineIndex, "fee", text );

    if ( bOwn ) {
        FormatMoneyString( text, int32_t( data.OwnReward ) );
    } else if ( entry.Reward == 0u ) {
        strcpy( text, kNoValue );
    } else {
        FormatMoneyString( text, int32_t( entry.Reward ) );
    }
    setLineFieldNonLinked( lineIndex, "reward", text );

    if ( bOwn ) {
        FormatTimeLeft( text, data.TimeLeft );
        setLineFieldNonLinked( lineIndex, "time_left", text );
    } else {
        setLineFieldNonLinked( lineIndex, "time_left", kNoValue );
    }

    showLineSubClipFrame( lineIndex, "text/gm_ic",
                          GetGameTypeFrame( entry.GameType ) );
}

void DriveInUploadList::refreshFiles() {
    // FUN_0079c470
    numEntries = 0;
    for ( int32_t i = 0; i < kMaxEntries; i++ ) {
        sortOrder[i] = i;
    }

    for ( int32_t i = 0; i < gIGEFileRequest.NumFiles; i++ ) {
        if ( numEntries >= kMaxUploadedFiles ) {
            break;
        }
        const IGEFileEntry &file = gIGEFileRequest.Files[i];
        if ( !file.bUserFile ) {
            continue;
        }

        EventParameters eventParameters;
        if ( !LoadUserIGEFile( nullptr, nullptr, file.pFileName,
                               &eventParameters, true ) ) {
            continue;
        }
        const int32_t gameType = eventParameters.getGameType();
        if ( ( gameType != EventParameters::EGT_TimeAttack &&
               gameType != EventParameters::EGT_Speed ) ||
             eventParameters.getSpotType() != EventParameters::EST_Solo ) {
            continue;
        }

        DriveInUploadEntry &entry = entries[numEntries];
        strncpy( entry.pName, file.pName, DriveInUploadEntry::kNameSize );
        entry.pName[DriveInUploadEntry::kNameSize - 1u] = '\0';
        strncpy( entry.pFileName, file.pFileName,
                 DriveInUploadEntry::kNameSize );
        entry.pFileName[DriveInUploadEntry::kNameSize - 1u] = '\0';
        entry.Duration = kDefaultUploadDuration;
        entry.Fee = uint32_t( eventParameters.getFee().getValue() );
        entry.Reward = uint32_t( eventParameters.getRewardMoney().getValue() );
        entry.bTested = uint32_t( eventParameters.getTest().getValue() );
        entry.GameType = uint32_t( gameType );
        entry.GoldScore =
            ( gameType == EventParameters::EGT_Speed )
                ? uint32_t( eventParameters.getGoldSpeed().getValue() )
                : uint32_t( eventParameters.getGoldTime().getValue() );
        numEntries++;
    }

    FlashPlayer *pDriveInMovie = gpFlash->getFlashPlayer( "DRIVE_IN" );
    if ( pDriveInMovie == nullptr ) {
        return;
    }
    if ( numEntries == 0 ) {
        pDriveInMovie->setVariableValue(
            "/:empty_array",
            gpDatabase->getStringByHashcode( 0, kNoUserIGEFileHashcode ) );
        pDriveInMovie->setVariableValueNonLinked( "/:IsEmpty", "1" );
        pDriveInMovie->setVariableValueNonLinked( "/:SpotName", "" );
    } else {
        pDriveInMovie->setVariableValueNonLinked( "/:IsEmpty", "0" );
    }
}

void DriveInUploadList::setUploadParams() {
    // FUN_0079c000
    FlashPlayer *pDriveInMovie = pOwner->getMovie();
    const DriveInUploadEntry *pEntry = getSelectedEntry();
    if ( pDriveInMovie == nullptr || pEntry == nullptr ) {
        return;
    }
    pDriveInMovie->setVariableValue(
        "/:duration", uint32_t( gNetConfig.getInt( "DRIVEIN_MAX_DURATION" ) ) );
    char text[64];
    FormatMoneyString( text, int32_t( pEntry->Fee ) );
    pDriveInMovie->setVariableValueNonLinked( "/:fee_cha", text );
    FormatMoneyString( text, int32_t( pEntry->Reward ) );
    pDriveInMovie->setVariableValueNonLinked( "/:reward_cha", text );
}

void DriveInUploadList::tickSelection() {
    // FUN_0079ca90
    bDirty = false;
    setUploadParams();
    pOwner->loadSpotPicture();
}
