#include "shared.h"
#include "mng_net_resource.h"

#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/modal_message_box.h"
#include "online/gs_online.h"
#include "online/net/ed_net_resource_orb.h"
#include "online/online_services.h"
#include "online/p2p_game_service.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"

static constexpr const char *kPopupMovie = "GENERAL";
static constexpr const char *kPopupPath = "pop_download";
static constexpr const char *kGaugePath = "pop_download/barre";
static constexpr uint32_t kGaugeFrames = 0x27;
static constexpr uint32_t kGaugeFullFrame = 0x28;
static constexpr uint64_t kTransferErrorHashcode = 0x5e3b74ull;

static FlashPlayer *GetPopupPlayer() {
    // FUN_0099a950
    return ( gpFlash != nullptr ) ? gpFlash->getFlashPlayer( kPopupMovie )
                                  : nullptr;
}

MngNetResource::MngNetResource()
    : Manager(),
      pORB(),
      pOwnedBuffer( nullptr ),
      popupMinDurationMs( 0u ),
      popupCloseTimeMs( 0ull ),
      bPopupOpen( false ),
      bOwnsBuffer( false ),
      bShowPopup( true ),
      pDownloadTitle{},
      pResourceName{} {
    // FUN_006c4c90
}

MngNetResource::~MngNetResource() { freeOwnedBuffer(); }

edNetResourceORB *MngNetResource::getORB() {
    if ( pORB == nullptr && gpCP2PGameService != nullptr ) {
        pORB = std::make_unique<edNetResourceORB>(
            gpCP2PGameService->getActionClient() );
    }
    return pORB.get();
}

bool MngNetResource::isBusy() const {
    return pORB != nullptr && pORB->isBusy();
}

uint32_t MngNetResource::getTransferredSize() const {
    return ( pORB != nullptr ) ? pORB->getReceivedSize() : 0u;
}

void MngNetResource::freeOwnedBuffer() {
    if ( bOwnsBuffer && pOwnedBuffer != nullptr ) {
        delete[] pOwnedBuffer;
    }
    pOwnedBuffer = nullptr;
}

void MngNetResource::terminate() {
    // FUN_006c4d00
    if ( !isBusy() ) {
        return;
    }
    freeOwnedBuffer();
    pORB.reset();
    if ( bShowPopup ) {
        closePopup();
    }
}

void MngNetResource::closePopup() {
    FlashPlayer *pPlayer = GetPopupPlayer();
    if ( pPlayer != nullptr ) {
        pPlayer->showFrame( "close", kPopupPath, true );
    }
    bPopupOpen = false;
}

void MngNetResource::updateGauge( const uint32_t frame ) {
    FlashPlayer *pPlayer = GetPopupPlayer();
    if ( pPlayer != nullptr ) {
        pPlayer->goToFrameAndPlay( int32_t( frame ), kGaugePath, false );
    }
}

void MngNetResource::tick( float /*deltaTime*/, float /*totalTime*/ ) {
    // FUN_006c4d90
    if ( pORB == nullptr ) {
        return;
    }
    const uint64_t nowMs = CP2PGameService::GetTimeMs();
    pORB->tick( nowMs );
    if ( pORB->isBusy() ) {
        if ( bShowPopup && pORB->getTotalSize() != 0u ) {
            const uint32_t percent =
                uint32_t( uint64_t( pORB->getReceivedSize() ) * 100u /
                          pORB->getTotalSize() );
            updateGauge( percent * kGaugeFrames / 100u + 1u );
        }
        return;
    }
    if ( bPopupOpen && nowMs > popupCloseTimeMs && bShowPopup ) {
        closePopup();
    }
}

void MngNetResource::setResourceName( const char *pName ) {
    // FUN_006c4f90
    strncpy( pResourceName, pName, kMaxNameLength );
    FlashPlayer *pPlayer = GetPopupPlayer();
    if ( pPlayer != nullptr ) {
        pPlayer->setVariableValue( "/:Ressource", pResourceName );
    }
}

void MngNetResource::setDownloadTitle( const char *pTitle ) {
    // FUN_006c5020
    strncpy( pDownloadTitle, pTitle, kMaxNameLength );
    FlashPlayer *pPlayer = GetPopupPlayer();
    if ( pPlayer != nullptr ) {
        pPlayer->setVariableValue( "/:DownloadTitle", pDownloadTitle );
    }
}

bool MngNetResource::start( const char *pFileName,
                            const uint32_t userID,
                            const bool bUpload,
                            const bool bCancellable ) {
    // FUN_006c50b0 / FUN_006c51e0
    edNetResourceORB *pTransfer = getORB();
    if ( pTransfer == nullptr || pTransfer->isBusy() ) {
        return false;
    }
    const OnlineServices &services = gpOnline->getServices();
    pTransfer->setFacility( kFacility );
    pTransfer->setPeer(
        services.PUSStorage[userID % OnlineServices::kNumPUSStorages] );
    pTransfer->setUserID( userID );
    pTransfer->setFileName( pFileName );

    const uint64_t nowMs = CP2PGameService::GetTimeMs();
    auto onDone = [this]( const bool bSuccess ) { onTransferDone( bSuccess ); };
    if ( bUpload ) {
        pTransfer->startUpload( onDone, nowMs );
    } else {
        pTransfer->startDownload( onDone, nowMs );
    }

    if ( bShowPopup ) {
        popupCloseTimeMs = nowMs + popupMinDurationMs;
        FlashPlayer *pPlayer = GetPopupPlayer();
        if ( pPlayer != nullptr ) {
            pPlayer->showFrame( "open", kPopupPath, true );
        }
        bPopupOpen = true;
    }
    FlashPlayer *pPlayer = GetPopupPlayer();
    if ( pPlayer != nullptr ) {
        pPlayer->setVariableValue( "/:IsCancel", bCancellable ? 1 : 0 );
    }
    return true;
}

bool MngNetResource::startDownload( const char *pFileName,
                                    const uint32_t ownerID,
                                    uint8_t *pBuffer,
                                    const uint32_t size,
                                    const bool bCancellable ) {
    // FUN_006c5180
    edNetResourceORB *pTransfer = getORB();
    if ( pTransfer == nullptr ) {
        return false;
    }
    pOwnedBuffer = pBuffer;
    pTransfer->setDestination( pBuffer, size );
    return start( pFileName, ownerID, false, bCancellable );
}

bool MngNetResource::startUpload( const char *pFileName,
                                  const uint8_t *pBuffer,
                                  const uint32_t size,
                                  const bool bCancellable ) {
    // FUN_006c52b0
    edNetResourceORB *pTransfer = getORB();
    if ( pTransfer == nullptr ) {
        return false;
    }
    pOwnedBuffer = const_cast<uint8_t *>( pBuffer );
    pTransfer->setSource( pBuffer, size );
    const uint32_t driverID = gpPlayerData->getLoadedSave()->getDriver()->ID;
    return start( pFileName, driverID, true, bCancellable );
}

void MngNetResource::onTransferDone( const bool bSuccess ) {
    if ( !bSuccess ) {
        onTransferError();
    }
    onTransferComplete( bSuccess );
}

void MngNetResource::onTransferComplete( const bool bSuccess ) {
    // FUN_006c4eb0
    freeOwnedBuffer();
    if ( bShowPopup ) {
        updateGauge( kGaugeFullFrame );
    }
    onResourceComplete( bSuccess );
}

void MngNetResource::onTransferError() {
    // FUN_006c5330
    if ( !bShowPopup ) {
        return;
    }
    closePopup();
    TestDrive::DisplayModalPrompt( false, kTransferErrorHashcode, 0xb, nullptr,
                                   nullptr, nullptr, 0, nullptr, true, false,
                                   MPT_Warning, gpFlashMessageBox );
}
