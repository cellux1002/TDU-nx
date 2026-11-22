#pragma once

#include "flash/entities/flash_list.h"
#include "online/net/ed_net_session_master.h"

class CarDesc;
class FlashPlayer;
class MngLobby;

bool IsCarAllowedInSession( const CarDesc &car, const edNetSessionTDU &desc );
const CarDesc &GetLobbyCurrentCar();
int32_t FindGarageCarForSession( const edNetSessionTDU &desc );
// FUN_007610b0 (FlashPlayer passed in eax, may be null)
void SwapLocalCar( FlashPlayer *pFlashPlayer,
                   const CarDesc &car,
                   const bool bOnline );

class LobbyListGames : public FlashList {
public:
    static constexpr int32_t kMaxRows = 30;

public:
    inline void setOwner( MngLobby *pNewOwner ) { pOwner = pNewOwner; }
    inline bool isQuickMatch() const { return bQuickMatch; }
    inline void setQuickMatch( const bool bEnabled ) { bQuickMatch = bEnabled; }
    inline int32_t getSelectedRow() const {
        return firstLine + selectedLineIndex;
    }
    inline void resetList() { reset(); }

public:
    LobbyListGames();

    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void sort( int32_t param_1 ) override;
    void update( const int32_t param_2, const int32_t param_3 ) override;
    void selectedLineChanged() override;

    void onGamesListLoaded( const int32_t numGames );
    void startQuickMatch();
    void onQuickMatchJoinResult( const bool bSuccess );
    void updateInfoPanel( const bool bHeadLine );

private:
    const edNetSessionTDU *getRow( const int32_t index ) const;
    bool compareRows( const int32_t rowA, const int32_t rowB ) const;
    void sortRows();

private:
    int32_t sortOrder[kMaxRows];    // +0x9c
    MngLobby *pOwner;               // +0x114
    int32_t numGames;               // +0x118
    edNetSessionTDU rows[kMaxRows]; // +0x120
    bool bQuickMatch;               // +0x5b20
};
