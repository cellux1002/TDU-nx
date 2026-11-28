#pragma once

#include "game/mng_base.h"

#include <memory>

class edNetResourceORB;

class MngNetResource : public Manager {
public:
    static constexpr uint8_t kFacility = 1u;
    static constexpr uint32_t kMaxNameLength = 0x7f;

public:
    inline void setShowPopup( const bool bShow ) { bShowPopup = bShow; }
    inline void setPopupMinDuration( const uint32_t durationMs ) {
        popupMinDurationMs = durationMs;
    }
    inline void setOwnsBuffer( const bool bOwns ) { bOwnsBuffer = bOwns; }
    inline const char *getResourceName() const { return pResourceName; }
    inline bool isPopupOpen() const { return bPopupOpen; }

public:
    MngNetResource();
    ~MngNetResource() override;

    const char *getName() const override { return "MngNetResource"; }
    void terminate() override;
    void tick( float deltaTime, float totalTime ) override;

    void setResourceName( const char *pName );
    void setDownloadTitle( const char *pTitle );
    bool startDownload( const char *pFileName,
                        const uint32_t ownerID,
                        uint8_t *pBuffer,
                        const uint32_t size,
                        const bool bCancellable );
    bool startUpload( const char *pFileName,
                      const uint8_t *pBuffer,
                      const uint32_t size,
                      const bool bCancellable );
    bool isBusy() const;
    uint32_t getTransferredSize() const;

protected:
    // Owner vtable slot 8, called for both results
    virtual void onResourceComplete( const bool /*bSuccess*/ ) {}

private:
    std::unique_ptr<edNetResourceORB> pORB;   // +0x28
    uint8_t *pOwnedBuffer;                    // +0x268 (ORB)
    uint32_t popupMinDurationMs;              // +0x1a70
    uint64_t popupCloseTimeMs;                // +0x1a74
    bool bPopupOpen;                          // +0x1a78
    bool bOwnsBuffer;                         // +0x1a79
    bool bShowPopup;                          // +0x1a7a
    char pDownloadTitle[kMaxNameLength + 1u]; // +0x1a7b
    char pResourceName[kMaxNameLength + 1u];  // +0x1afb

private:
    edNetResourceORB *getORB();
    bool start( const char *pFileName,
                const uint32_t userID,
                const bool bUpload,
                const bool bCancellable );
    void onTransferDone( const bool bSuccess );
    void onTransferComplete( const bool bSuccess );
    void onTransferError();
    void freeOwnedBuffer();
    void updateGauge( const uint32_t frame );
    void closePopup();
};
