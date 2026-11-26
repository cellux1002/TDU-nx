#include "shared.h"
#include "flash_ranking_table.h"

#include <algorithm>

#include "core/time.h"
#include "database/gs_database.h"
#include "flash/mng_flash.h"
#include "flash/implementation/flash_player.h"
#include "game/game_mechanism_player.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/ige_file.h"
#include "game/scenaric/spots.h"
#include "render/draw_list.h"
#include "world/gs_mng_resources.h"
#include "game/mng_hud.h"
#include "flash/flash_callbacks_register.h"
#include "game/scenaric/entity/entity_extra_challenge.h"
#include "online/gs_online.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_item_table.h"
#include "player_data/saved_ranking.h"

#include "game/club/mng_club.h"
#include "mng_rankings.h"

static constexpr float kMetersPerSecondToMph = 2.2374146f;   // DAT_00f419f4
static constexpr float kMetersPerSecondToKmh = 3.6f;         // DAT_00f41768
static constexpr float kSecondsToCentiseconds = 100.0f;      // DAT_00f41708
static constexpr float kSpeedScoreToMetersPerSecond = 0.01f; // DAT_00f416d4
static constexpr int32_t kSoloChallengeGameModeID = 0xc0c0;
static constexpr uint32_t kSoloFriendsRowsPerPage = 3u;
static constexpr uint64_t kNoRankingMessageHashcode = 0x57f9e4ull;
static constexpr const char *kNoValue = "----";
static constexpr const char *kNoRank = "--";

static constexpr int32_t kNumLevelNames = 14;
static constexpr uint64_t kLevelNameHashcodes[kNumLevelNames] = {
    // DAT_00f946c0
    0x37add73, 0x38a1fb3, 0x3a8a433, 0x39961f3, 0x3b7e673,
    0x6339522, 0x3326ae2, 0x341ad22, 0x350ef62, 0x3b7ee92,
    0x3326ae2, 0x341ad22, 0x350ef62, 0x3b7ee92 };

static void FormatChallengeTime( const uint32_t centiseconds,
                                 char *pOutBuffer,
                                 const size_t bufferSize ) {
    // FUN_00779620
    const uint32_t cents = centiseconds % 100u;
    const uint32_t seconds = centiseconds / 100u;
    const uint32_t hours = seconds / 3600u;
    const uint32_t minutes = ( seconds % 3600u ) / 60u;
    const uint32_t remainingSeconds = seconds % 60u;
    snprintf( pOutBuffer, bufferSize, "%u:%s%u'%s%u\"%s%u", hours,
              ( minutes < 10u ) ? "0" : "", minutes,
              ( remainingSeconds < 10u ) ? "0" : "", remainingSeconds,
              ( cents < 10u ) ? "0" : "", cents );
}

static void FormatSpeed( const float metersPerSecond,
                         char *pOutBuffer,
                         const size_t bufferSize ) {
    const CommonDB &commonDB = gpDatabase->getCommonDB();
    if ( gpPlayerData->isUsingImperialUnits() ) {
        snprintf( pOutBuffer, bufferSize, "%.2f %s",
                  double( metersPerSecond * kMetersPerSecondToMph ),
                  commonDB.CommonStrings[0] );
    } else {
        snprintf( pOutBuffer, bufferSize, "%.2f %s",
                  double( metersPerSecond * kMetersPerSecondToKmh ),
                  commonDB.CommonStrings[1] );
    }
}

static const char *GetLevelName( const int32_t level ) {
    if ( level < 0 || level >= kNumLevelNames ) {
        return "";
    }

    const char *pName =
        gpDatabase->getStringByHashcode( 0, kLevelNameHashcodes[level] );
    return ( pName != nullptr ) ? pName : "";
}

static void
CopyNickname( const edNetRanking::Row &row,
              char ( &pOutNickname )[edNetRanking::kNicknameLength + 1] ) {
    memcpy( pOutNickname, row.Nickname, edNetRanking::kNicknameLength );
    pOutNickname[edNetRanking::kNicknameLength] = '\0';
}

static GSOnline::eChallengeLeaderboard
GetLeaderboardKind( const int32_t category ) {
    switch ( category ) {
    case 0:
        return GSOnline::CL_Time;
    case 1:
        return GSOnline::CL_Speed;
    case 3:
        return GSOnline::CL_Race;
    default:
        return GSOnline::CL_Count;
    }
}

static eEntityType GetMissionEntityType( const uint32_t tableID ) {
    switch ( tableID ) {
    case 0x72676972: // rgir
        return eEntityType::ET_SHOG;
    case 0x72686974: // rhit
        return eEntityType::ET_HIHI;
    case 0x72747261: // rtra
        return eEntityType::ET_TRAN;
    case 0x72636f6e: // rcon
        return eEntityType::ET_CVOY;
    default:
        return eEntityType::ET_None;
    }
}

static Driver *GetLocalDriver() {
    return gpPlayerData->getLoadedSave()->getDriver();
}

static Material *GetCountryFlagUVs(
    float &outU0, float &outU1, float &outV0, float &outV1, int32_t country ) {
    // FUN_00781300
    static constexpr float kCellWidth = 64.0f;
    static constexpr float kCellHeight = 32.0f;
    static constexpr int32_t kNoCountryCell = 0x5d;

    Material *pAtlas =
        gpMngResources->getFlagResources().getMaterial( "flags" );
    if ( pAtlas == nullptr ) {
        return nullptr;
    }
    const Texture *pTexture = pAtlas->getTexture( 0, 0 );
    if ( pTexture == nullptr ) {
        return nullptr;
    }
    const float width = float( pTexture->Width );
    const float height = float( pTexture->Height );
    const int32_t numColumns = int32_t( floorf( width / kCellWidth ) );
    const int32_t numRows = int32_t( floorf( height / kCellHeight ) );
    const int32_t cell = ( country == 0 ) ? kNoCountryCell : country - 1;
    if ( numColumns == 0 || numRows * numColumns <= cell ) {
        return nullptr;
    }
    const int32_t row =
        int32_t( floor( double( cell ) / double( numColumns ) ) );
    const int32_t column = cell - row * numColumns;
    outU0 = float( column ) * kCellWidth / width;
    outU1 = float( column + 1 ) * kCellWidth / width;
    outV0 = float( row ) * kCellHeight / height;
    outV1 = float( row + 1 ) * kCellHeight / height;
    return pAtlas;
}

void CountryFlagWidget::reset() {
    // FUN_00781260
    LinePrefix[0] = '\0';
    LineClip[0] = '\0';
    bLines = false;
    MaxLines = 0;
    VisibleLines = 0;
    DrawCount = 0;
    memset( Countries, 0, sizeof( Countries ) );
    pList = nullptr;
    FilterPath[0] = '\0';
    FilterClip[0] = '\0';
    bFilterFlag = false;
    FilterCountry = 0u;
}

void CountryFlagWidget::setupLines( FlashPlayer *pLinesPlayer,
                                    const char *pLinePrefix,
                                    FlashList *pLinesList ) {
    // Inlined in every table / list open
    pPlayer = pLinesPlayer;
    strncpy( LinePrefix, pLinePrefix, sizeof( LinePrefix ) - 1 );
    strcpy( LineClip, "country" );
    bLines = true;
    pList = pLinesList;
    MaxLines = std::min( pLinesList->getNumLines(), kMaxLines );
    VisibleLines = MaxLines;
}

void CountryFlagWidget::setupFilterFlag( const char *pPath,
                                         const uint32_t country ) {
    strncpy( FilterPath, pPath, sizeof( FilterPath ) - 1 );
    strcpy( FilterClip, "flag" );
    bFilterFlag = true;
    FilterCountry = country;
}

void CountryFlagWidget::registerCallbacks() {
    // FUN_007816a0
    UnregisterCallbacks();
    if ( !gpMngResources->getFlagResources().MngResources::isLoaded() ) {
        return;
    }
    if ( bLines ) {
        gFlashCallbacksRegister.add( LineClip, &DrawLinesCallback, this );
    }
    if ( !bFilterFlag ) {
        return;
    }
    if ( bLines && strcmp( LineClip, FilterClip ) == 0 ) {
        return;
    }
    gFlashCallbacksRegister.add( FilterClip, &DrawFilterFlagCallback, this );
}

void CountryFlagWidget::UnregisterCallbacks() {
    // FUN_00781680
    gFlashCallbacksRegister.removeAllSynonyms( &DrawLinesCallback );
    gFlashCallbacksRegister.removeAllSynonyms( &DrawFilterFlagCallback );
}

void CountryFlagWidget::setLineCountry( const int32_t lineIndex,
                                        const int32_t country ) {
    // Inlined in the list updates
    if ( lineIndex >= 0 && lineIndex < MaxLines ) {
        Countries[lineIndex] = country;
    }
}

void CountryFlagWidget::updateVisibleLines() {
    // Inlined in FUN_00765c60 / FUN_00882e00 / FUN_007b2f00
    DrawCount = 0;
    if ( pList == nullptr ) {
        return;
    }
    VisibleLines = std::min( pList->getListLength(), MaxLines );
}

void CountryFlagWidget::draw( const int32_t index,
                              DrawList *pDrawList,
                              FlashResource *pResource ) {
    // FUN_00781470
    static constexpr float kDefaultFlagSize = 0.02f;

    char clipPath[64];
    int32_t country = 0;
    if ( bLines && index < VisibleLines ) {
        snprintf( clipPath, sizeof( clipPath ), "%s%d/%s", LinePrefix,
                  index + 1, LineClip );
        country = Countries[index];
    } else if ( bFilterFlag && index >= VisibleLines ) {
        strncpy( clipPath, FilterPath, sizeof( clipPath ) - 1 );
        clipPath[sizeof( clipPath ) - 1] = '\0';
        country = int32_t( FilterCountry );
    } else {
        return;
    }

    FlashClip clip;
    if ( pPlayer == nullptr || !pPlayer->getClipPlayer( clipPath, &clip ) ) {
        return;
    }
    FlashRECT viewport;
    clip.getPropertyViewport( eFlashProperty::FP_Viewport, viewport );

    float u0 = 0.0f;
    float u1 = 0.0f;
    float v0 = 0.0f;
    float v1 = 0.0f;
    Material *pAtlas = GetCountryFlagUVs( u0, u1, v0, v1, country );
    if ( pAtlas == nullptr ) {
        return;
    }
    pDrawList->setActiveMaterial( pAtlas );
    pDrawList->setDiffuse( 0, 0xffffffffu );
    if ( viewport.Width == 0.0f || viewport.Height == 0.0f ) {
        viewport.Width = kDefaultFlagSize;
        viewport.Height = kDefaultFlagSize;
    }
    DrawGaugeQuad( u0, v0, u1, v1, viewport.X, viewport.Y,
                   viewport.X + viewport.Width, viewport.Y + viewport.Height,
                   pResource );
}

void CountryFlagWidget::DrawLinesCallback( FlashRECT *,
                                           float,
                                           DrawList *pDrawList,
                                           void *pUser,
                                           FlashResource *pResource,
                                           const char * ) {
    // FUN_00781630
    CountryFlagWidget *pWidget = static_cast<CountryFlagWidget *>( pUser );
    pWidget->DrawCount++;
    if ( pWidget->DrawCount < pWidget->VisibleLines ) {
        return;
    }
    for ( int32_t i = 0; i < pWidget->VisibleLines; i++ ) {
        pWidget->draw( i, pDrawList, pResource );
    }
}

void CountryFlagWidget::DrawFilterFlagCallback( FlashRECT *,
                                                float,
                                                DrawList *pDrawList,
                                                void *pUser,
                                                FlashResource *pResource,
                                                const char * ) {
    // LAB_00781610
    CountryFlagWidget *pWidget = static_cast<CountryFlagWidget *>( pUser );
    pWidget->draw( pWidget->VisibleLines + 1, pDrawList, pResource );
}

RankingsFilter::RankingsFilter()
    : bLevel( false ),
      bCountry( false ),
      bFriends( false ),
      flagWidget(),
      soloPages(),
      globalPages() {
    // FUN_007637d0
    flagWidget.reset();
}

void RankingsFilter::resetFilters() {
    // FUN_00764a00
    bFriends = false;
    bCountry = false;
    bLevel = false;

    FlashPlayer *pPlayer = getPlayer();
    if ( pPlayer != nullptr ) {
        pPlayer->setVariableValue( "/:F_Level", 0u );
        pPlayer->setVariableValue( "/:F_Country", 0u );
        pPlayer->setVariableValue( "/:F_Friends", 0u );
    }
}

RankingPagination::RankingPagination( FlashRankingTable *pOwnerTable )
    : pSoloPages(),
      pGlobalPages(),
      firstPageIndex( 0u ),
      numPages( 0u ),
      firstRank( 0u ),
      lastRank( 0u ),
      rowCount( 0 ),
      type( 0u ),
      spotHashcode( 0ull ),
      pageBeingRead( 0u ),
      bSolo( false ),
      filters(),
      pTable( pOwnerTable ) {
    // FUN_00779ae0 (inlined)
}

RankingRequest *RankingPagination::getPage( const uint32_t pageSlot ) const {
    if ( bSolo ) {
        return pSoloPages[pageSlot];
    }
    return pGlobalPages[pageSlot];
}

const std::vector<edNetRanking::Row> *
RankingPagination::getPageRows( const uint32_t pageSlot ) const {
    if ( bSolo ) {
        return ( pSoloPages[pageSlot] != nullptr )
                   ? &pSoloPages[pageSlot]->getReply().Rows
                   : nullptr;
    }
    return ( pGlobalPages[pageSlot] != nullptr )
               ? &pGlobalPages[pageSlot]->getReply().Rows
               : nullptr;
}

void RankingPagination::onRankingResult( RankingRequest & ) {
    // FUN_00879150
    uint32_t newFirstRank = 0u;
    uint32_t newLastRank = 0u;
    int32_t newRowCount = 0;
    for ( uint32_t i = firstPageIndex; i < firstPageIndex + numPages; i++ ) {
        const std::vector<edNetRanking::Row> *pRows =
            getPageRows( i % kNumPages );
        if ( pRows == nullptr || pRows->empty() ) {
            continue;
        }

        newRowCount += int32_t( pRows->size() );
        const uint32_t pageFirstRank = uint32_t( pRows->front().Rank );
        const uint32_t pageLastRank = uint32_t( pRows->back().Rank );
        if ( newFirstRank == 0u || pageFirstRank < newFirstRank ) {
            newFirstRank = pageFirstRank;
        }
        if ( newLastRank == 0u || newLastRank < pageLastRank ) {
            newLastRank = pageLastRank;
        }
    }

    firstRank = newFirstRank;
    lastRank = newLastRank;
    rowCount = newRowCount;
    OTDU_LOG_DEBUG( "RankingPagination::OnPageRead() ==> _first_rank=%u "
                    "_last_rank=%u _row_count=%u _nb_pages=%u "
                    "_first_page_index=%u _current_page_being_read=%u\n",
                    firstRank, lastRank, rowCount, numPages, firstPageIndex,
                    pageBeingRead );

    if ( pTable != nullptr ) {
        pTable->onPageRead();
        pTable->reset();
    }
}

void RankingPagination::reset() {
    // FUN_008717d0
    firstPageIndex = 0u;
    numPages = 0u;
    firstRank = 0u;
    lastRank = 0u;
    rowCount = 0;
    pageBeingRead = 0u;

    for ( uint32_t i = 0; i < kNumPages; i++ ) {
        RankingRequest *pPage = getPage( i );
        if ( pPage != nullptr ) {
            pPage->reset();
            pPage->setListener( this );
        }
    }

    filters = edNetRanking::Filters();
}

void RankingPagination::selectPage( const uint32_t rank ) {
    // FUN_008716e0
    const uint32_t windowLength =
        ( rowCount < 0 ) ? numPages * FlashRankingTable::kOnlinePageLength
                         : uint32_t( rowCount );
    if ( rank < firstRank ) {
        firstPageIndex = ( firstPageIndex + 2u ) % kNumPages;
        if ( numPages != kNumPages ) {
            numPages++;
        } else {
            lastRank =
                ( lastRank > uint32_t( FlashRankingTable::kOnlinePageLength ) )
                    ? lastRank - FlashRankingTable::kOnlinePageLength
                    : 0u;
        }
        pageBeingRead = firstPageIndex;
        return;
    }

    if ( rank <= firstRank - 1u + windowLength ) {
        firstPageIndex = 0u;
        firstRank = 0u;
        lastRank = 0u;
        rowCount = 0;
        pageBeingRead = 0u;
        numPages = 1u;
        return;
    }

    OTDU_LOG_DEBUG( "COUCOU\n" );
    if ( numPages == kNumPages ) {
        firstRank += FlashRankingTable::kOnlinePageLength;
        firstPageIndex = ( firstPageIndex + 1u ) % kNumPages;
        pageBeingRead = ( firstPageIndex + 2u ) % kNumPages;
        return;
    }

    pageBeingRead = ( firstPageIndex + numPages ) % kNumPages;
    numPages++;
}

void RankingPagination::setFilters( const bool bLevel,
                                    const bool bCountry,
                                    const int32_t country,
                                    const int32_t level ) {
    // FUN_008717a0
    filters.Level = level;
    filters.Country = country;
    filters.Mode = uint8_t( ( bLevel ? 2 : 0 ) + ( bCountry ? 1 : 0 ) );
}

const edNetRanking::Row *
RankingPagination::findRowByRank( const int32_t rank ) const {
    // FUN_00871500 (global) / FUN_00871630 (solo)
    for ( uint32_t i = 0; i < numPages; i++ ) {
        const std::vector<edNetRanking::Row> *pRows =
            getPageRows( ( firstPageIndex + i ) % kNumPages );
        if ( pRows == nullptr ) {
            continue;
        }

        for ( const edNetRanking::Row &row : *pRows ) {
            if ( row.Rank == rank ) {
                return &row;
            }
        }
    }
    return nullptr;
}

const edNetRanking::Row *
RankingPagination::findRowByUserID( const uint32_t userID ) const {
    // FUN_00871480 (global) / FUN_008715b0 (solo)
    for ( uint32_t i = 0; i < numPages; i++ ) {
        const std::vector<edNetRanking::Row> *pRows =
            getPageRows( ( firstPageIndex + i ) % kNumPages );
        if ( pRows == nullptr ) {
            continue;
        }

        for ( const edNetRanking::Row &row : *pRows ) {
            if ( row.UserID == userID ) {
                return &row;
            }
        }
    }
    return nullptr;
}

const edNetRanking::Row *
RankingPagination::getRow( const uint32_t pageSlot,
                           const uint32_t rowIndex ) const {
    // FUN_00871580 (global) / FUN_008716b0 (solo)
    if ( numPages <= pageSlot ) {
        return nullptr;
    }

    const std::vector<edNetRanking::Row> *pRows = getPageRows( pageSlot );
    if ( pRows == nullptr || pRows->size() <= rowIndex ) {
        return nullptr;
    }
    return &( *pRows )[rowIndex];
}

FlashRankingTable::FlashRankingTable()
    : FlashList(),
      pOwner( nullptr ),
      pFilter( nullptr ),
      pFilterPlayer( nullptr ),
      bResultsDisplayed( true ),
      category( 0 ),
      bOnline( false ),
      firstLineRank( 0 ),
      aroundRank( 0u ),
      bAroundPending( false ),
      onlineLength( 0 ),
      bRegistered( false ),
      pID(),
      subPageIndex( 0 ),
      numSubPages( 1 ),
      label(),
      pagination( this ) {
    // FUN_00779ae0
    levelIndex = 1;
    field16_0x67 = true;
}

void FlashRankingTable::bind( MngRankings *pRankings,
                              RankingsFilter *pRankingsFilter,
                              FlashPlayer *pPlayer,
                              const char *pPath,
                              const char *pTableID,
                              const int32_t tableCategory ) {
    // FUN_00762dc0 (inlined)
    pFilter = pRankingsFilter;
    pOwner = pRankings;
    pFilterPlayer = pRankingsFilter->getPlayer();
    setPlayer( pPlayer, pPath );
    bOnline = false;
    category = tableCategory;
    setID( pTableID );
}

void FlashRankingTable::bindResults( RankingsFilter *pRankingsFilter,
                                     FlashPlayer *pPlayer,
                                     const char *pPath ) {
    // FUN_00882f70 (inlined)
    pFilter = pRankingsFilter;
    pFilterPlayer = pRankingsFilter->getPlayer();
    setPlayer( pPlayer, pPath );
    setLabel( pPath );
}

void FlashRankingTable::setupChallenge( RankingsFilter *pRankingsFilter,
                                        const uint8_t type ) {
    // FUN_00779460
    pagination.type = type;
    pagination.spotHashcode = 0ull;
    pagination.bSolo = true;
    bOnline = true;
    for ( int32_t i = 0; i < RankingPagination::kNumPages; i++ ) {
        pagination.pSoloPages[i] = ( pRankingsFilter != nullptr )
                                       ? &pRankingsFilter->soloPages[i]
                                       : nullptr;
        pagination.pGlobalPages[i] = nullptr;
    }
}

void FlashRankingTable::setupGlobal( RankingsFilter *pRankingsFilter,
                                     const uint8_t type ) {
    // FUN_007794e0
    pagination.type = type;
    pagination.spotHashcode = 0ull;
    pagination.bSolo = false;
    bOnline = true;
    for ( int32_t i = 0; i < RankingPagination::kNumPages; i++ ) {
        pagination.pSoloPages[i] = nullptr;
        pagination.pGlobalPages[i] = ( pRankingsFilter != nullptr )
                                         ? &pRankingsFilter->globalPages[i]
                                         : nullptr;
    }
}

void FlashRankingTable::registerWidget( MngFlash *pMngFlash ) {
    // FUN_00762ad0
    if ( bRegistered ) {
        return;
    }

    pMngFlash->addWidget( pID, this );
    bRegistered = true;
}

void FlashRankingTable::unregisterWidget( MngFlash *pMngFlash ) {
    // FUN_00762aa0
    if ( !bRegistered ) {
        return;
    }

    pMngFlash->removeWidget( this );
    bRegistered = false;
}

int32_t FlashRankingTable::getListLength() const {
    // FUN_00779aa0
    if ( pOwner != nullptr && pOwner->isListLengthForced() ) {
        return kForcedListLength;
    }

    if ( !gpPlayerData->isOnline() ||
         !gpOnline->getServices().isRankingServerAvailable() ) {
        onlineLength = 0;
    }
    return onlineLength;
}

void FlashRankingTable::open() {
    // FUN_0077d210
    pagination.reset();
    FlashList::open();
    pFilter->resetFilters();

    if ( pOwner != nullptr ) {
        pOwner->setActiveTable( this );
        pOwner->registerActiveTableEloRanks();
    }

    firstLineRank = 0;
    aroundRank = 0u;
    bAroundPending = false;
    onlineLength = kOnlinePageLength;
}

void FlashRankingTable::close() {
    // FUN_0077e110
    CountryFlagWidget::UnregisterCallbacks();
    setResultsDisplayed( true );
    if ( pOwner != nullptr ) {
        pOwner->setRankingsLoading( false );
    }

    bOpened = false;
}

void FlashRankingTable::scroll( int32_t delta ) {
    // FUN_0077e0b0
    firstLine += delta;

    const int32_t lastFirstLine = getListLength() - numLines;
    if ( lastFirstLine <= firstLine ) {
        firstLine = lastFirstLine;
    }
    if ( firstLine < 0 ) {
        firstLine = 0;
    }

    requestPageIfNeeded();
    reset();
}

void FlashRankingTable::selectedLineChanged() {
    // FUN_0077e100
    requestPageIfNeeded();
}

void FlashRankingTable::setResultsDisplayed( const bool bDisplayed ) {
    // FUN_0077ad30
    if ( pFilterPlayer != nullptr ) {
        pFilterPlayer->setVariableValue( "/:RankingLoading",
                                         bDisplayed ? 0 : 1 );
    }
    bResultsDisplayed = bDisplayed;
}

void FlashRankingTable::buildFilters() {
    // FUN_00763840 + FUN_008717a0 (inlined)
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const int32_t level = pSave->getAchievements()->getPlayerLevel();
    const int32_t country = int32_t( pSave->getDriver()->getLocale() );
    pagination.setFilters( pFilter->bLevel, pFilter->bCountry, country, level );
}

bool FlashRankingTable::sendPageByRank( const uint32_t startRank ) {
    const uint32_t pageSlot = pagination.pageBeingRead;
    if ( pagination.bSolo ) {
        RankingSoloResult *pPage = pagination.pSoloPages[pageSlot];
        if ( pPage == nullptr ) {
            return false;
        }

        edNetRanking::SoloRankRequest request;
        request.Type = uint8_t( category );
        request.SpotHashcode = pagination.spotHashcode;
        request.StartRank = int32_t( startRank );
        request.NumRows = kOnlinePageLength;
        return gpOnline->getServices().sendRankingReadChallByRank( *pPage,
                                                                   request );
    }

    RankingGlobalResult *pPage = pagination.pGlobalPages[pageSlot];
    if ( pPage == nullptr ) {
        return false;
    }

    edNetRanking::GlobalRankRequest request;
    request.Type = pagination.type;
    request.StartRank = int32_t( startRank );
    request.NumRows = kOnlinePageLength;
    request.Filter = pagination.filters;
    return gpOnline->getServices().sendRankingReadGlobalByRank( *pPage,
                                                                request );
}

void FlashRankingTable::refresh() {
    // FUN_0077cf80
    bAroundPending = false;
    if ( !bOnline || pFilter->bFriends ) {
        return;
    }

    pagination.reset();
    jumpToLine( 0, 0 );
    if ( pFilter->bFriends ) {
        jumpToLine( 0, 0 );
        reset();
        return;
    }

    firstLineRank = 0;
    buildFilters();
    pagination.selectPage( 1u );
    if ( sendPageByRank( 1u ) ) {
        setResultsDisplayed( false );
    }
    reset();
}

void FlashRankingTable::requestAroundPlayer() {
    // FUN_0077ce10
    if ( !bOnline || pFilter->bFriends ) {
        return;
    }

    pagination.reset();
    if ( pFilter->bFriends ) {
        jumpToLine( 0, 0 );
        reset();
        return;
    }

    buildFilters();
    pagination.selectPage( 1u );

    const uint32_t userID = GetLocalDriver()->ID;
    const uint32_t pageSlot = pagination.pageBeingRead;
    bool bSent = false;
    if ( pagination.bSolo ) {
        RankingSoloResult *pPage = pagination.pSoloPages[pageSlot];
        if ( pPage != nullptr ) {
            edNetRanking::SoloAroundRequest request;
            request.Type = uint8_t( category );
            request.SpotHashcode = pagination.spotHashcode;
            request.UserID = userID;
            request.NumRows = kOnlinePageLength;
            request.NumLines = numLines;
            bSent = gpOnline->getServices().sendRankingReadChallAroundUser(
                *pPage, request );
        }
    } else {
        RankingGlobalResult *pPage = pagination.pGlobalPages[pageSlot];
        if ( pPage != nullptr ) {
            edNetRanking::GlobalAroundRequest request;
            request.Type = pagination.type;
            request.UserID = userID;
            request.NumRows = kOnlinePageLength;
            request.NumLines = numLines;
            request.Filter = pagination.filters;
            bSent = gpOnline->getServices().sendRankingReadGlobalAroundUser(
                *pPage, request );
        }
    }

    if ( bSent ) {
        setResultsDisplayed( false );
    }
    bAroundPending = true;
    aroundRank = 0u;
    reset();
}

void FlashRankingTable::onPageRead() {
    // FUN_0077cce0
    setResultsDisplayed( true );
    if ( firstLineRank == 0 ) {
        firstLineRank = int32_t( pagination.firstRank );
    }

    if ( bAroundPending && aroundRank == 0u ) {
        firstLineRank = 1;
        aroundRank = pagination.firstRank;

        int32_t playerLine = 0;
        int32_t selectedLine = 0;
        const edNetRanking::Row *pRow =
            pagination.findRowByUserID( GetLocalDriver()->ID );
        if ( pRow != nullptr ) {
            playerLine = pRow->Rank - 1;
            selectedLine = pRow->Rank - int32_t( aroundRank );
        }

        if ( aroundRank == 0u ) {
            refresh();
            return;
        }
        jumpToLine( playerLine, selectedLine );
    }

    onlineLength = pagination.rowCount;
    if ( pFilter->bFriends ) {
        return;
    }

    if ( uint32_t( pagination.rowCount ) ==
         pagination.numPages * kOnlinePageLength ) {
        onlineLength = kUnboundedListLength;
    } else {
        onlineLength = int32_t( pagination.lastRank );
    }
}

static int32_t GetNextPageStartRank( const int32_t rank,
                                     const int32_t lastRank ) {
    return ( rank < lastRank + FlashRankingTable::kOnlinePageLength )
               ? lastRank + 1
               : rank;
}

void FlashRankingTable::requestPageIfNeeded() {
    // FUN_0077d0f0
    if ( !bOnline || pFilter->bFriends ) {
        return;
    }

    int32_t rank = firstLineRank + firstLine + selectedLineIndex;
    if ( uint32_t( onlineLength ) <= uint32_t( rank ) ) {
        return;
    }

    const int32_t firstRank = int32_t( pagination.firstRank );
    const int32_t lastRank = int32_t( pagination.lastRank );
    if ( rank < firstRank ) {
        const int32_t previousPageRank = firstRank - kOnlinePageLength;
        if ( previousPageRank < rank ) {
            rank = ( previousPageRank > 0 ) ? previousPageRank : 1;
        } else if ( lastRank < rank ) {
            rank = GetNextPageStartRank( rank, lastRank );
        }
    } else if ( rank <= lastRank ) {
        return;
    } else {
        rank = GetNextPageStartRank( rank, lastRank );
    }

    pagination.selectPage( uint32_t( rank ) );
    if ( sendPageByRank( uint32_t( rank ) ) ) {
        setResultsDisplayed( false );
    }
}

void FlashRankingTable::refetchFiltered( const bool bFriends ) {
    // FUN_0077b210 / FUN_0077bf20 / FUN_0077c3f0 / FUN_0077c860
    pagination.reset();
    buildFilters();
    pagination.selectPage( 1u );
    firstLineRank = 0;
    bAroundPending = false;

    bool bSent = false;
    if ( bFriends ) {
        RankingGlobalResult *pPage =
            pagination.pGlobalPages[pagination.pageBeingRead];
        if ( pPage != nullptr ) {
            edNetRanking::GlobalUsersRequest request;
            request.Type = pagination.type;
            request.UserIDs.push_back( GetLocalDriver()->ID );
            const FriendIDsStatus &friends =
                gpOnline->getServices().getFriendIDs();
            const uint32_t numIDs = std::min<uint32_t>(
                friends.Count + 1u, FriendIDsStatus::kMaxEntries );
            for ( uint32_t i = 1; i < numIDs; i++ ) {
                request.UserIDs.push_back( friends.Entries[i - 1].UserID );
            }
            bSent = gpOnline->getServices().sendRankingReadGlobalByUsers(
                *pPage, request );
        }
    } else {
        bSent = sendPageByRank( 1u );
    }

    if ( bSent ) {
        setResultsDisplayed( false );
    }
    reset();
}

bool FlashRankingTable::beginOnlineLine( const int32_t absoluteIndex,
                                         const int32_t lineIndex ) {
    if ( getListLength() <= absoluteIndex ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        setLineCountry( lineIndex, 0 );
        return false;
    }

    char clipPath[128];
    char validityPath[128];
    snprintf( clipPath, sizeof( clipPath ), "%s/line%d", movieName.c_str(),
              lineIndex + 1 );
    snprintf( validityPath, sizeof( validityPath ), "%s/line%d/:IsValid",
              movieName.c_str(), lineIndex + 1 );
    pMovie->setVariableValue( validityPath, 1 );
    pMovie->showFrame( "normal", clipPath, false );
    return true;
}

const edNetRanking::Row *
FlashRankingTable::findLineRow( const int32_t absoluteIndex,
                                const uint32_t rowsPerPage ) const {
    if ( pFilter->bFriends ) {
        return pagination.getRow( uint32_t( absoluteIndex ) / rowsPerPage,
                                  uint32_t( absoluteIndex ) % rowsPerPage );
    }
    return pagination.findRowByRank( firstLineRank + absoluteIndex );
}

void FlashRankingTable::setLineCountry( const int32_t lineIndex,
                                        const int32_t country ) {
    pFilter->flagWidget.setLineCountry( lineIndex, country );
}

void FlashRankingTable::setupFlagWidget( const bool bFilterFlag ) {
    char path[0x40];
    CountryFlagWidget &widget = pFilter->flagWidget;
    widget.reset();
    snprintf( path, sizeof( path ), "%s/line", label );
    widget.setupLines( pFilterPlayer, path, this );
    if ( bFilterFlag ) {
        snprintf( path, sizeof( path ), "%s/filters/flag", label );
        widget.setupFilterFlag( path, GetLocalDriver()->getLocale() );
    }
    widget.registerCallbacks();
}

void FlashRankingTable::drawMissingRow( const int32_t lineIndex ) {
    // FUN_0077ad60
    const char *pMessage =
        gpDatabase->getStringByHashcode( 11, kNoRankingMessageHashcode );
    setLineFieldNonLinked( lineIndex, "col_3",
                           ( pMessage != nullptr ) ? pMessage : "" );
    setLineFieldNonLinked( lineIndex, "col_2", "" );
    setLineFieldNonLinked( lineIndex, "col_4", "" );
    setLineFieldNonLinked( lineIndex, "col_5", "" );
    setLineFieldNonLinked( lineIndex, "col_6", "" );
    setLineFieldNonLinked( lineIndex, "col_7", "" );
}

void FlashRankingTable::nextSubPage() {
    // FUN_00779400
    subPageIndex = ( subPageIndex < numSubPages - 1 ) ? subPageIndex + 1 : 0;
}

void FlashRankingTable::previousSubPage() {
    // FUN_007793e0
    subPageIndex = ( ( subPageIndex != 0 ) ? subPageIndex : numSubPages ) - 1;
}

FlashRankingTableLocal::FlashRankingTableLocal()
    : FlashRankingTable(), savedFirstLine( 0 ) {
    // FUN_00764640 (inlined)
    field17_0x68 = true;
}

int32_t FlashRankingTableLocal::getListLength() const {
    // FUN_007793b0
    const GSOnline::eChallengeLeaderboard kind = GetLeaderboardKind( category );
    if ( kind == GSOnline::CL_Count ) {
        return 0;
    }

    return gpOnline->getNumChallengeLeaderboards( kind );
}

void FlashRankingTableLocal::swapOnlineTables( const bool bShowOnlineTables ) {
    FlashRankingTable *pEloTable = nullptr;
    FlashRankingTable *pChallengeTable = nullptr;
    pOwner->getOnlineTables( category, &pEloTable, &pChallengeTable );

    MngFlash *pMngFlash = pOwner->getMngFlash();
    FlashRankingTable &missionsTable = pOwner->getMissionsTable( 0 );
    if ( bShowOnlineTables ) {
        missionsTable.unregisterWidget( pMngFlash );
        if ( pEloTable != nullptr ) {
            pEloTable->registerWidget( pMngFlash );
            pChallengeTable->registerWidget( pMngFlash );
        }
    } else {
        if ( pEloTable != nullptr ) {
            pEloTable->unregisterWidget( pMngFlash );
            pChallengeTable->unregisterWidget( pMngFlash );
        }
        missionsTable.registerWidget( pMngFlash );
    }
}

void FlashRankingTableLocal::open() {
    // FUN_0077dd90
    FlashRankingTable::open();

    if ( pOwner == nullptr ) {
        return;
    }

    swapOnlineTables( false );

    const SoloChallengeStats &stats = pOwner->getSoloChallengeStats( category );

    char doneString[32];
    snprintf( doneString, sizeof( doneString ), "%u/%u",
              uint32_t( stats.NumDone ), uint32_t( stats.NumTotal ) );
    pFilterPlayer->setVariableValueNonLinked(
        "/ss_menu/table/tables/local_ranks/line0/text:done", doneString );
    pFilterPlayer->setVariableValue(
        "/ss_menu/table/tables/local_ranks/line0/text:bronze",
        stats.NumBronze );
    pFilterPlayer->setVariableValue(
        "/ss_menu/table/tables/local_ranks/line0/text:silver",
        stats.NumSilver );
    pFilterPlayer->setVariableValue(
        "/ss_menu/table/tables/local_ranks/line0/text:gold", stats.NumGold );

    if ( savedFirstLine > 0 ) {
        jumpToLine( savedFirstLine, -1 );
    }
}

void FlashRankingTableLocal::close() {
    // FUN_007797d0
    savedFirstLine = firstLine;
    bOpened = false;

    if ( pOwner != nullptr && !pOwner->isBackTransitionPending() ) {
        swapOnlineTables( true );
    }
}

void FlashRankingTableLocal::update( int32_t absoluteIndex,
                                     const int32_t lineIndex ) {
    // FUN_0077a8a0
    if ( savedFirstLine > 0 ) {
        jumpToLine( savedFirstLine, -1 );
        absoluteIndex += savedFirstLine;
        if ( numLines - 1 == lineIndex ) {
            savedFirstLine = 0;
        }
    }

    if ( getListLength() <= absoluteIndex ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        return;
    }

    char clipPath[128];
    char validityPath[128];
    snprintf( clipPath, sizeof( clipPath ), "%s/line%d", movieName.c_str(),
              lineIndex + 1 );
    snprintf( validityPath, sizeof( validityPath ), "%s/line%d/:IsValid",
              movieName.c_str(), lineIndex + 1 );
    pMovie->setVariableValue( validityPath, 1 );
    pMovie->showFrame( "normal", clipPath, false );

    const GSOnline::eChallengeLeaderboard kind = GetLeaderboardKind( category );
    if ( kind == GSOnline::CL_Count ) {
        return;
    }

    const uint64_t spotHashcode =
        gpOnline->getChallengeLeaderboard( kind, absoluteIndex ).SpotHashcode;
    SavedRanking *pRanking = gpPlayerData->getLoadedSave()->getRanking();
    const float bestScore = pRanking->getChallengeBestScore( spotHashcode );

    char scoreString[128];
    if ( kind == GSOnline::CL_Speed ) {
        FormatSpeed( bestScore, scoreString, sizeof( scoreString ) );
    } else {
        const uint32_t centiseconds = uint32_t(
            int64_t( double( bestScore ) * double( kSecondsToCentiseconds ) ) );
        FormatChallengeTime( centiseconds, scoreString, sizeof( scoreString ) );
    }

    const char *pChallengeName =
        ( pOwner != nullptr )
            ? pOwner->getSoloChallengeName( category, absoluteIndex )
            : nullptr;

    Spots &spots = gpScenaric->getSpotList();
    const SpotMap *pSpot =
        spots.getWorldSpotChecked( spots.getSpotMapIndex( spotHashcode ) );
    if ( pSpot == nullptr || pSpot->Type != ST_Challenge ||
         GetSpotGameModeID( pSpot ) != kSoloChallengeGameModeID ) {
        setLineFieldNonLinked( lineIndex, "col_1", "" );
        setLineFieldNonLinked( lineIndex, "col_2", "" );
        return;
    }

    if ( pChallengeName != nullptr ) {
        setLineField( lineIndex, "col_1", pChallengeName );
    } else {
        setLineFieldNonLinked( lineIndex, "col_1", "-" );
    }

    const int32_t result = pRanking->getChallengeResult( spotHashcode );
    if ( result == -1 ) {
        strcpy( scoreString, kNoValue );
    }
    setLineFieldNonLinked( lineIndex, "col_2", scoreString );

    const char *pCupFrame = "no_cup";
    switch ( result ) {
    case 1:
        pCupFrame = "gold";
        break;
    case 2:
        pCupFrame = "silver";
        break;
    case 3:
        pCupFrame = "bronze";
        break;
    default:
        break;
    }
    showLineSubClipFrame( lineIndex, "cup", pCupFrame );
}

void FlashRankingTableLocal::scroll( int32_t delta ) {
    // FUN_0077ccd0
    FlashList::scroll( delta );
}

void FlashRankingTableLocal::selectedLineChanged() {
    // FUN_007797c0
}

FlashRankingTableMissions::FlashRankingTableMissions()
    : FlashRankingTable(),
      numMissions( 0 ),
      missionIndexes(),
      pSelectedMission( nullptr ) {}

int32_t FlashRankingTableMissions::getListLength() const {
    // FUN_007797a0
    if ( pOwner != nullptr && pOwner->isListLengthForced() ) {
        return kForcedListLength;
    }

    return numMissions;
}

Entity *
FlashRankingTableMissions::findGoldMission( const int32_t index ) const {
    EntityExtraChallenge *pMission = static_cast<EntityExtraChallenge *>(
        gpScenaric->findExtraChallenge( index ) );
    if ( pMission == nullptr ) {
        return nullptr;
    }

    const SavedItemTable *pItemTable =
        gpPlayerData->getLoadedSave()->getItemTable();
    return pItemTable->isExtraChallengeGold( pMission->getIndex() ) ? pMission
                                                                    : nullptr;
}

void FlashRankingTableMissions::open() {
    // FUN_0077d560
    FlashRankingTable::open();

    numMissions = 0;
    memset( missionIndexes, 0, sizeof( missionIndexes ) );

    const eEntityType missionType = GetMissionEntityType( getIDMagic() );
    const SavedItemTable *pItemTable =
        gpPlayerData->getLoadedSave()->getItemTable();
    const int32_t numExtraChallenges = gpScenaric->getNumExtraChallenges();

    for ( const bool bGoldPass : { true, false } ) {
        for ( int32_t i = 0; i < numExtraChallenges; i++ ) {
            EntityExtraChallenge *pMission =
                static_cast<EntityExtraChallenge *>(
                    gpScenaric->findExtraChallenge( i ) );
            if ( pMission == nullptr || pMission->getType() != missionType ||
                 numMissions >= kMaxMissions ) {
                continue;
            }

            if ( pItemTable->isExtraChallengeGold( pMission->getIndex() ) ==
                 bGoldPass ) {
                missionIndexes[numMissions++] = i;
            }
        }
    }

    pOwner->setMissionsOpen( true );
    selectedLineChanged();
}

void FlashRankingTableMissions::close() {
    // FUN_00779770
    pSelectedMission = nullptr;
    pOwner->setMissionsOpen( false );
    pOwner->invalidateLureMission();
    bOpened = false;
}

void FlashRankingTableMissions::update( const int32_t absoluteIndex,
                                        const int32_t lineIndex ) {
    // FUN_0077a6e0
    if ( getListLength() <= absoluteIndex ) {
        setLineState( eLineState::FLLS_Empty, lineIndex );
        return;
    }

    char clipPath[128];
    char validityPath[128];
    snprintf( clipPath, sizeof( clipPath ), "%s/line%d", movieName.c_str(),
              lineIndex + 1 );
    snprintf( validityPath, sizeof( validityPath ), "%s/line%d/:IsValid",
              movieName.c_str(), lineIndex + 1 );
    pMovie->setVariableValue( validityPath, 1 );
    pMovie->showFrame( "normal", clipPath, false );

    EntityExtraChallenge *pMission = static_cast<EntityExtraChallenge *>(
        findGoldMission( missionIndexes[absoluteIndex] ) );
    if ( pMission == nullptr ) {
        setLineFieldNonLinked( lineIndex, "col_1", "?" );
        setLineFieldNonLinked( lineIndex, "col_2", "" );
        return;
    }

    setLineFieldNonLinked( lineIndex, "col_1", pMission->getChallengeName() );

    const SavedItemTable *pItemTable =
        gpPlayerData->getLoadedSave()->getItemTable();
    const CarConfig *pCarConfig = gpDatabase->getCarConfig(
        int32_t( pItemTable->Values[pMission->getIndex()] ) );
    setLineField( lineIndex, "col_2",
                  ( pCarConfig != nullptr ) ? pCarConfig->FullName.c_str()
                                            : "----" );
}

void FlashRankingTableMissions::scroll( int32_t delta ) {
    // FUN_0077b1b0
    FlashList::scroll( delta );
    selectedLineChanged();
}

void FlashRankingTableMissions::selectedLineChanged() {
    // FUN_0077a680
    pSelectedMission =
        findGoldMission( missionIndexes[firstLine + selectedLineIndex] );
}

FlashRankingTableChallenge::FlashRankingTableChallenge(
    const GSOnline::eChallengeLeaderboard kind )
    : FlashRankingTable(), leaderboard( kind ), challengeName() {}

void FlashRankingTableChallenge::open() {
    // FUN_0077e7c0 (time) / FUN_0077e4b0 (race) / FUN_0077e1a0 (speed)
    uint64_t spotHashcode = pagination.spotHashcode;
    if ( pOwner != nullptr ) {
        const FlashRankingTable *pActiveTable = pOwner->getActiveTable();
        if ( pActiveTable != nullptr && pActiveTable != this ) {
            subPageIndex = pActiveTable->getSelectedAbsoluteLine();
        }
        spotHashcode =
            gpOnline->getChallengeLeaderboard( leaderboard, subPageIndex )
                .SpotHashcode;
    }

    FlashRankingTable::open();

    Spots &spots = gpScenaric->getSpotList();
    const SpotMap *pSpot =
        spots.getWorldSpotChecked( spots.getSpotMapIndex( spotHashcode ) );
    if ( pSpot == nullptr || pSpot->Type != ST_Challenge ||
         GetSpotGameModeID( pSpot ) != kSoloChallengeGameModeID ) {
        pFilterPlayer->setVariableValueNonLinked( "/:ChallengeName", "" );
    } else {
        std::unique_ptr<EventParameters> pParameters =
            std::make_unique<EventParameters>();
        char spotName[9] = {};
        memcpy( spotName, &spotHashcode, sizeof( spotHashcode ) );
        LoadIGEFile( &gIGEFileRequest, spotName, nullptr, true,
                     pParameters.get(), false, nullptr, nullptr );

        GameParameterDBString &databaseName = pParameters->getDatabaseName();
        const char *pName = ( databaseName.getValue() >= 0 )
                                ? databaseName.getDisplayText()
                                : pParameters->getName();
        strncpy( challengeName, pName, sizeof( challengeName ) - 1 );
        challengeName[sizeof( challengeName ) - 1] = '\0';
        pFilterPlayer->setVariableValue( "/:ChallengeName", challengeName );
    }

    pagination.spotHashcode = spotHashcode;
    pagination.reset();
    pagination.selectPage( 1u );
    firstLineRank = 0;
    bAroundPending = false;
    const bool bSent = sendPageByRank( 1u );
    if ( pOwner != nullptr ) {
        pOwner->setRankingsLoading( true );
    }
    if ( bSent ) {
        setResultsDisplayed( false );
    }
    reset();
    setupFlagWidget( false );
}

void FlashRankingTableChallenge::update( const int32_t absoluteIndex,
                                         const int32_t lineIndex ) {
    // FUN_0077bc40 (time) / FUN_0077b960 (race) / FUN_0077b630 (speed)
    if ( !beginOnlineLine( absoluteIndex, lineIndex ) ) {
        return;
    }

    const edNetRanking::Row *pRow =
        findLineRow( absoluteIndex, kSoloFriendsRowsPerPage );
    if ( pRow == nullptr ) {
        setLineCountry( lineIndex, 0 );
        drawMissingRow( lineIndex );
        return;
    }

    char nickname[edNetRanking::kNicknameLength + 1];
    CopyNickname( *pRow, nickname );
    if ( pRow->Rank == 0 ) {
        setLineCountry( lineIndex, 0 );
        setLineFieldNonLinked( lineIndex, "col_2", kNoRank );
        setLineFieldNonLinked( lineIndex, "col_3", nickname );
        setLineFieldNonLinked( lineIndex, "col_4", kNoValue );
        setLineFieldNonLinked( lineIndex, "col_5", kNoValue );
        setLineFieldNonLinked( lineIndex, "col_6", kNoValue );
        return;
    }

    setLineCountry( lineIndex, pRow->Country );

    char text[128];
    snprintf( text, sizeof( text ), " %u", uint32_t( pRow->Rank ) );
    setLineFieldNonLinked( lineIndex, "col_2", text );
    setLineFieldNonLinked( lineIndex, "col_3", nickname );

    if ( leaderboard == GSOnline::CL_Speed ) {
        FormatSpeed( float( uint32_t( pRow->Score ) ) *
                         kSpeedScoreToMetersPerSecond,
                     text, sizeof( text ) );
    } else {
        FormatChallengeTime( uint32_t( pRow->Score ), text, sizeof( text ) );
    }
    setLineFieldNonLinked( lineIndex, "col_4", text );
    setLineFieldNonLinked( lineIndex, "col_5", GetLevelName( pRow->Level ) );

    const CarConfig *pCarConfig = gpDatabase->getCarConfig( pRow->CarID );
    setLineField( lineIndex, "col_6",
                  ( pCarConfig != nullptr ) ? pCarConfig->FullName.c_str()
                                            : kNoValue );
}

void FlashRankingTableGlobal::open() {
    // FUN_0077d730
    pagination.reset();
    if ( pFilter != nullptr ) {
        pFilter->resetFilters();
    }
    onFilterChanged( false, false, false );

    if ( pOwner != nullptr ) {
        pOwner->setActiveTable( this );
        pOwner->registerActiveTableEloRanks();
        pOwner->setRankingsLoading( true );
    }

    FlashList::open();
    setupFlagWidget( true ); // Bugfix: resize table on first open (fixes flags
                             // missing in the og)
    firstLineRank = 0;
    aroundRank = 0u;
    bAroundPending = false;
    onlineLength = kOnlinePageLength;
}

void FlashRankingTableGlobal::update( const int32_t absoluteIndex,
                                      const int32_t lineIndex ) {
    // FUN_0077b390
    if ( !beginOnlineLine( absoluteIndex, lineIndex ) ) {
        return;
    }

    const edNetRanking::Row *pRow =
        findLineRow( absoluteIndex, kOnlinePageLength );
    if ( pRow == nullptr ) {
        setLineCountry( lineIndex, 0 );
        drawMissingRow( lineIndex );
        return;
    }

    char nickname[edNetRanking::kNicknameLength + 1];
    CopyNickname( *pRow, nickname );
    if ( !pFilter->bFriends && pRow->Rank == 0 ) {
        setLineCountry( lineIndex, 0 );
        setLineFieldNonLinked( lineIndex, "col_2", kNoRank );
        setLineFieldNonLinked( lineIndex, "col_3", nickname );
        setLineFieldNonLinked( lineIndex, "col_4", kNoValue );
        setLineFieldNonLinked( lineIndex, "col_5", kNoValue );
        return;
    }

    setLineCountry( lineIndex, pRow->Country );

    char text[128];
    if ( pFilter->bFriends ) {
        strcpy( text, kNoRank );
    } else {
        snprintf( text, sizeof( text ), " %u", uint32_t( pRow->Rank ) );
    }
    setLineFieldNonLinked( lineIndex, "col_2", text );
    setLineFieldNonLinked( lineIndex, "col_3", nickname );
    snprintf( text, sizeof( text ), "%u", uint32_t( pRow->Score ) );
    setLineFieldNonLinked( lineIndex, "col_4", text );
    setLineFieldNonLinked( lineIndex, "col_5", GetLevelName( pRow->Level ) );
}

void FlashRankingTableGlobal::onFilterChanged( const bool,
                                               const bool,
                                               const bool bFriends ) {
    // FUN_0077b210
    refetchFiltered( bFriends );
}

FlashRankingTableElo::FlashRankingTableElo(
    const GSOnline::eChallengeLeaderboard kind )
    : FlashRankingTable(), leaderboard( kind ) {}

void FlashRankingTableElo::open() {
    // FUN_0077dc10 (time) / FUN_0077da90 (race) / FUN_0077d910 (speed)
    FlashRankingTable::open();
    if ( pFilter != nullptr ) {
        pFilter->resetFilters();
    }
    onFilterChanged( false, false, false );
    pFilterPlayer->setVariableValueNonLinked( "/:ChallengeName", "" );

    if ( pOwner != nullptr ) {
        pOwner->setRankingsLoading( true );
    }
    CountryFlagWidget &widget = pFilter->flagWidget;
    widget.reset();
    widget.setupLines( pFilterPlayer, "/ss_menu/table/tables/m_elo/line",
                       this );
    widget.setupFilterFlag( "/ss_menu/table/tables/m_elo/filters/flag",
                            GetLocalDriver()->getLocale() );
    widget.registerCallbacks();
}

void FlashRankingTableElo::update( const int32_t absoluteIndex,
                                   const int32_t lineIndex ) {
    // FUN_0077c9b0 (time) / FUN_0077c540 (race) / FUN_0077c070 (speed)
    if ( !beginOnlineLine( absoluteIndex, lineIndex ) ) {
        return;
    }

    const edNetRanking::Row *pRow =
        findLineRow( absoluteIndex, kOnlinePageLength );
    if ( pRow == nullptr ) {
        setLineCountry( lineIndex, 0 );
        drawMissingRow( lineIndex );
        return;
    }

    char nickname[edNetRanking::kNicknameLength + 1];
    CopyNickname( *pRow, nickname );
    if ( !pFilter->bFriends && pRow->Rank == 0 ) {
        setLineCountry( lineIndex, 0 );
        setLineFieldNonLinked( lineIndex, "col_2", kNoRank );
        setLineFieldNonLinked( lineIndex, "col_3", nickname );
        setLineFieldNonLinked( lineIndex, "col_4", kNoValue );
        setLineFieldNonLinked( lineIndex, "col_5", "--/--" );
        setLineFieldNonLinked( lineIndex, "col_6", kNoValue );
        setLineFieldNonLinked( lineIndex, "col_7", kNoValue );
        return;
    }

    setLineCountry( lineIndex, pRow->Country );

    char text[128];
    if ( pFilter->bFriends ) {
        strcpy( text, kNoRank );
    } else {
        snprintf( text, sizeof( text ), " %u", uint32_t( pRow->Rank ) );
    }
    setLineFieldNonLinked( lineIndex, "col_2", text );
    setLineFieldNonLinked( lineIndex, "col_3", nickname );
    snprintf( text, sizeof( text ), "%u", uint32_t( pRow->Score ) );
    setLineFieldNonLinked( lineIndex, "col_4", text );

    const uint32_t numChallengesDone = uint32_t( pRow->CarID );
    snprintf(
        text, sizeof( text ), "%u/%u", numChallengesDone,
        uint32_t( gpOnline->getNumChallengeLeaderboards( leaderboard ) ) );
    setLineFieldNonLinked( lineIndex, "col_5", text );

    if ( leaderboard == GSOnline::CL_Speed ) {
        FormatSpeed(
            float( uint32_t( pRow->Score ) ) /
                ( float( numChallengesDone ) * kSecondsToCentiseconds ),
            text, sizeof( text ) );
    } else {
        FormatChallengeTime( uint32_t( pRow->Score ), text, sizeof( text ) );
    }
    setLineFieldNonLinked( lineIndex, "col_6", text );
    setLineFieldNonLinked( lineIndex, "col_7", GetLevelName( pRow->Level ) );
}

void FlashRankingTableElo::onFilterChanged( const bool,
                                            const bool,
                                            const bool bFriends ) {
    // FUN_0077c860 (time) / FUN_0077c3f0 (race) / FUN_0077bf20 (speed)
    refetchFiltered( bFriends );
}

static uint64_t GetClubPageTimeMs() {
    // TODO: Move/quantify this slop
    return static_cast<uint64_t>( MonotonicToMs( GetTimeMonotonic() ) );
}

void ClubTeamPage::clear() {
    // FUN_00779330
    State = PS_Free;
    FirstRank = 0u;
    LastRank = 0u;
    NumRows = 0u;
    LastUsedMs = 0ull;
    bAround = false;
}

bool ClubTeamPage::poll() {
    // FUN_00779980
    if ( State != PS_Pending ) {
        return false;
    }
    if ( Result.isSuccess() ) {
        const auto &rows = Result.getReply().Rows;
        NumRows = uint32_t( rows.size() );
        if ( NumRows > 0u ) {
            FirstRank = rows.front().Rank;
            LastRank = rows.back().Rank;
        } else {
            LastRank = FirstRank;
        }
        LastUsedMs = GetClubPageTimeMs();
        State = PS_Ready;
        return true;
    }
    if ( Result.isFailed() ) {
        clear();
    }
    return false;
}

void ClubTeamPageCache::reset() {
    // FUN_007796e0
    TotalCount = -1;
    for ( ClubTeamPage &page : Pages ) {
        page.clear();
    }
}

void ClubTeamPageCache::setListener( RankingListener *pListener ) {
    for ( ClubTeamPage &page : Pages ) {
        page.Result.setListener( pListener );
    }
}

void ClubTeamPageCache::requestRank(
    uint32_t rank, const edNetTeam::StatsTeamFilter &filter ) {
    // FUN_00779d70
    for ( const ClubTeamPage &page : Pages ) {
        if ( page.State == ClubTeamPage::PS_Pending && !page.bAround &&
             page.FirstRank <= rank && rank <= page.LastRank ) {
            return;
        }
    }

    uint32_t minFirstRank = 0u;
    for ( const ClubTeamPage &page : Pages ) {
        if ( page.State == ClubTeamPage::PS_Ready &&
             ( minFirstRank == 0u || page.FirstRank < minFirstRank ) ) {
            minFirstRank = page.FirstRank;
        }
    }
    if ( minFirstRank != 0u && rank < minFirstRank ) {
        const uint32_t start = ( minFirstRank < kRowsPerPage + 1u )
                                   ? 1u
                                   : minFirstRank - kRowsPerPage;
        if ( start <= rank ) {
            rank = start;
        }
    }

    ClubTeamPage *pSlot = nullptr;
    for ( ClubTeamPage &page : Pages ) {
        if ( page.State == ClubTeamPage::PS_Free ) {
            pSlot = &page;
            break;
        }
        if ( pSlot == nullptr || page.LastUsedMs < pSlot->LastUsedMs ) {
            pSlot = &page;
        }
    }
    pSlot->State = ClubTeamPage::PS_Pending;
    pSlot->FirstRank = rank;
    pSlot->LastRank = rank + kRowsPerPage - 1u;
    pSlot->LastUsedMs = GetClubPageTimeMs();
    pSlot->bAround = false;
    gpOnline->getServices().sendStatsTeamList( pSlot->Result, rank,
                                               kRowsPerPage, filter );
}

void ClubTeamPageCache::requestAroundTeam(
    const uint32_t teamID, const edNetTeam::StatsTeamFilter &filter ) {
    // FUN_00779d20
    ClubTeamPage &page = Pages[0];
    if ( page.State == ClubTeamPage::PS_Pending && page.bAround &&
         page.FirstRank == teamID ) {
        return;
    }
    page.State = ClubTeamPage::PS_Pending;
    page.FirstRank = teamID;
    page.LastUsedMs = GetClubPageTimeMs();
    page.bAround = true;
    gpOnline->getServices().sendStatsTeamAround( page.Result, teamID,
                                                 kRowsPerPage, filter );
}

bool ClubTeamPageCache::poll() {
    // FUN_0077a0d0
    bool bAnyCompleted = false;
    for ( ClubTeamPage &page : Pages ) {
        if ( page.poll() ) {
            bAnyCompleted = true;
        }
        if ( page.State == ClubTeamPage::PS_Ready &&
             page.NumRows < kRowsPerPage ) {
            if ( int32_t( page.LastRank ) > TotalCount ) {
                TotalCount = int32_t( page.LastRank );
            }
            if ( page.NumRows == 0u ) {
                TotalCount = int32_t( page.FirstRank ) - 1;
            }
        }
    }
    return bAnyCompleted;
}

bool ClubTeamPageCache::isPending() const {
    for ( const ClubTeamPage &page : Pages ) {
        if ( page.State == ClubTeamPage::PS_Pending ) {
            return true;
        }
    }
    return false;
}

bool ClubTeamPageCache::fetchRow( const uint32_t rank,
                                  edNetTeam::StatsTeamRow &outRow,
                                  const edNetTeam::StatsTeamFilter &filter ) {
    // FUN_00779fd0
    if ( ( TotalCount >= 0 && int32_t( rank ) > TotalCount ) || rank == 0u ) {
        return false;
    }
    for ( ClubTeamPage &page : Pages ) {
        if ( page.State == ClubTeamPage::PS_Free || rank < page.FirstRank ||
             page.LastRank < rank ) {
            continue;
        }
        if ( page.State == ClubTeamPage::PS_Pending ) {
            return false;
        }
        const auto &rows = page.Result.getReply().Rows;
        const uint32_t index = rank - page.FirstRank;
        if ( index >= rows.size() ) {
            return false;
        }
        page.LastUsedMs = GetClubPageTimeMs();
        outRow = rows[index];
        return true;
    }
    requestRank( rank, filter );
    return false;
}

uint32_t ClubTeamPageCache::getMaxLastRank() const {
    // FUN_00779280
    uint32_t maxLastRank = 0u;
    for ( const ClubTeamPage &page : Pages ) {
        if ( page.State == ClubTeamPage::PS_Ready &&
             page.LastRank > maxLastRank ) {
            maxLastRank = page.LastRank;
        }
    }
    return maxLastRank;
}

int32_t ClubTeamPageCache::findTeamRank( const uint32_t teamID ) const {
    // FUN_007792c0
    for ( const ClubTeamPage &page : Pages ) {
        if ( page.State != ClubTeamPage::PS_Ready ) {
            continue;
        }
        for ( const edNetTeam::StatsTeamRow &row :
              page.Result.getReply().Rows ) {
            if ( row.TeamID == teamID ) {
                return int32_t( row.Rank );
            }
        }
    }
    return -1;
}

FlashRankingTableOnline::FlashRankingTableOnline()
    : FlashRankingTable(),
      listener( this ),
      pages(),
      currentRow(),
      statsFilter(),
      pMngClub( nullptr ) {
    // FUN_00779ca0
    label[0] = '\0';
    statsFilter.LevelMax = 5u;
}

FlashRankingTableOnline::~FlashRankingTableOnline() {
    if ( gpOnline != nullptr && isClubMembersTable() ) {
        gpOnline->setClubMemberListListener( nullptr );
    }
    pages.setListener( nullptr );
}

bool FlashRankingTableOnline::isClubMembersTable() const {
    // FUN_0042cb50
    return pID[2] != 'i';
}

bool FlashRankingTableOnline::isInterClubTable() const {
    // FUN_0042cb60
    return pID[2] == 'i';
}

void FlashRankingTableOnline::setStatsListener( RankingListener *pListener ) {
    // Inlined in FUN_0077d310 / FUN_0077e160
    gpOnline->setClubMemberListListener( pListener );
    pages.setListener( pListener );
}

int32_t FlashRankingTableOnline::getListLength() const {
    // FUN_007796a0
    if ( pOwner != nullptr && pOwner->isListLengthForced() ) {
        return kForcedListLength;
    }
    return onlineLength;
}

void FlashRankingTableOnline::open() {
    // FUN_0077d310
    setStatsListener( &listener );
    firstLineRank = 1;
    FlashRankingTable::open();

    statsFilter = edNetTeam::StatsTeamFilter();
    statsFilter.LevelMax = 5u;
    if ( isClubMembersTable() ) {
        gpOnline->getServices().sendStatsMemberList(
            gpOnline->getClubMemberListResult(), GetLocalDriver()->TeamID );
    } else {
        pages.reset();
        pages.requestRank( 1u, statsFilter );
    }

    if ( pOwner != nullptr ) {
        pOwner->setRankingsLoading( true );
    }
    if ( pMngClub != nullptr ) {
        pMngClub->setActiveTable( this );
    }
    setupFlagWidget( true );
}

void FlashRankingTableOnline::close() {
    // FUN_0077e160
    setStatsListener( nullptr );
    FlashRankingTable::close();
    bResultsDisplayed = false;
    if ( pOwner != nullptr ) {
        pOwner->setRankingsLoading( false );
    }
}

void FlashRankingTableOnline::update( const int32_t absoluteIndex,
                                      const int32_t lineIndex ) {
    // FUN_0077a2f0
    if ( !beginOnlineLine( absoluteIndex, lineIndex ) ) {
        return;
    }

    char text[32];
    if ( isInterClubTable() ) {
        if ( firstLineRank == 0 ) {
            firstLineRank = 1;
        }
        const int32_t baseRank =
            bAroundPending ? int32_t( aroundRank ) : firstLineRank;
        if ( pages.fetchRow( uint32_t( baseRank + absoluteIndex ), currentRow,
                             statsFilter ) ) {
            setLineCountry( lineIndex, int32_t( currentRow.Country ) );
            snprintf( text, sizeof( text ), " %u", currentRow.Rank );
            setLineFieldNonLinked( lineIndex, "col_2", text );
            setLineFieldNonLinked( lineIndex, "col_3",
                                   currentRow.Name.c_str() );
            snprintf( text, sizeof( text ), "%u",
                      uint32_t( currentRow.Score ) );
            setLineFieldNonLinked( lineIndex, "col_4", text );
            setLineFieldNonLinked(
                lineIndex, "col_5",
                GetLevelName( int32_t( currentRow.Level ) ) );
            return;
        }
        setLineCountry( lineIndex, 0 );
        setLineFieldNonLinked( lineIndex, "col_2", kNoRank );
        setLineFieldNonLinked( lineIndex, "col_3", "" );
        setLineFieldNonLinked( lineIndex, "col_4", kNoValue );
        setLineFieldNonLinked( lineIndex, "col_5", kNoValue );
        return;
    }

    const auto &rows = gpOnline->getClubMemberListResult().getReply().Rows;
    if ( absoluteIndex < 0 || size_t( absoluteIndex ) >= rows.size() ) {
        setLineCountry( lineIndex, 0 );
        setLineFieldNonLinked( lineIndex, "col_1", kNoRank );
        setLineFieldNonLinked( lineIndex, "col_2", "" );
        setLineFieldNonLinked( lineIndex, "col_3", kNoValue );
        setLineFieldNonLinked( lineIndex, "col_4", kNoValue );
        return;
    }

    const edNetTeam::StatsMemberRow &row = rows[absoluteIndex];
    setLineCountry( lineIndex, 0 );
    snprintf( text, sizeof( text ), " %u", uint32_t( absoluteIndex + 1 ) );
    setLineFieldNonLinked( lineIndex, "col_1", text );
    setLineFieldNonLinked( lineIndex, "col_2", row.Name.c_str() );
    snprintf( text, sizeof( text ), "%u", uint32_t( row.Score ) );
    setLineFieldNonLinked( lineIndex, "col_3", text );
    setLineFieldNonLinked( lineIndex, "col_4",
                           GetLevelName( int32_t( row.Level ) ) );
}

void FlashRankingTableOnline::requestCurrentPage() {
    // FUN_0077b120
    if ( !isInterClubTable() ) {
        return;
    }
    const int32_t baseRank =
        bAroundPending ? int32_t( aroundRank ) : firstLineRank;
    const int32_t rank = baseRank + firstLine + selectedLineIndex;
    if ( !pages.fetchRow( uint32_t( rank ), currentRow, statsFilter ) ) {
        setResultsDisplayed( false );
    }
}

void FlashRankingTableOnline::scroll( int32_t delta ) {
    // FUN_0077d2b0
    firstLine += delta;
    const int32_t lastFirstLine = getListLength() - numLines;
    if ( lastFirstLine <= firstLine ) {
        firstLine = lastFirstLine;
    }
    if ( firstLine < 0 ) {
        firstLine = 0;
    }
    requestCurrentPage();
    reset();
}

void FlashRankingTableOnline::selectedLineChanged() {
    // FUN_0077d300
    requestCurrentPage();
}

void FlashRankingTableOnline::onFilterChanged( const bool bLevel,
                                               const bool bCountry,
                                               const bool ) {
    // FUN_0077b000
    if ( !isInterClubTable() ) {
        return;
    }
    firstLineRank = 1;
    bAroundPending = false;

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const uint32_t level =
        uint32_t( pSave->getAchievements()->getPlayerLevel() );
    statsFilter.LevelMax = level;
    statsFilter.LevelMin = level;
    statsFilter.Country = pSave->getDriver()->getLocale();
    statsFilter.Mode =
        uint8_t( ( bLevel ? edNetTeam::StatsTeamFilter::kByLevel : 0u ) |
                 ( bCountry ? edNetTeam::StatsTeamFilter::kByCountry : 0u ) );

    pages.reset();
    pages.requestRank( 1u, statsFilter );
    setResultsDisplayed( false );
    reset();
}

void FlashRankingTableOnline::refresh() {
    // FUN_0077a260
    if ( isInterClubTable() ) {
        bAroundPending = false;
        firstLineRank = 1;
        bResultsDisplayed = false;
        pages.reset();
        pages.requestRank( 1u, statsFilter );
    }
    jumpToLine( 0, 0 );
    reset();
}

void FlashRankingTableOnline::requestAroundPlayer() {
    // FUN_0077a1d0
    if ( !isInterClubTable() ) {
        jumpToLine( 0, 0 );
        reset();
        return;
    }
    bAroundPending = true;
    aroundRank = 0u;
    bResultsDisplayed = false;
    pages.reset();
    pages.requestAroundTeam( GetLocalDriver()->TeamID, statsFilter );
    reset();
}

void FlashRankingTableOnline::onPageRead() {
    // FUN_0077af20
    setResultsDisplayed( true );
    if ( !isInterClubTable() ) {
        firstLineRank = 1;
        onlineLength = int32_t(
            gpOnline->getClubMemberListResult().getReply().Rows.size() );
        return;
    }
    onlineLength = ( pages.TotalCount >= 0 )
                       ? pages.TotalCount
                       : int32_t( pages.getMaxLastRank() ) + 12;
    if ( !bAroundPending ) {
        return;
    }
    bAroundPending = false;

    const int32_t rank = pages.findTeamRank( GetLocalDriver()->TeamID );
    if ( rank < 0 ) {
        jumpToLine( 0, 0 );
        return;
    }
    int32_t selectedLine = ( rank > numLines / 2 ) ? numLines / 2 : rank - 1;
    if ( rank > onlineLength - selectedLine + 1 ) {
        selectedLine = numLines - onlineLength + rank - 1;
    }
    jumpToLine( rank - 1, selectedLine );
}

void FlashRankingTableOnline::ClubStatsListener::onRankingResult(
    RankingRequest & ) {
    // FUN_0077a180
    if ( pTable->isInterClubTable() ) {
        if ( pTable->pages.poll() ) {
            pTable->onPageRead();
        } else if ( !pTable->pages.isPending() ) {
            // OTDU: D4, retail leaves /:RankingLoading set when a page fails
            pTable->setResultsDisplayed( true );
        }
    } else {
        pTable->onPageRead();
    }
    pTable->reset();
}
