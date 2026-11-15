#pragma once

#include "flash/entities/flash_list_parameters.h"
#include "game/scenaric/parameters/game_parameter.h"

class MngLobby;

// MngLobby session password
class GameParameterPassword : public GameParameterString {
public:
    GameParameterPassword();

    const GameParameterTypeDesc *getTypeDesc() override;
};

// Lobby session settings
class LobbyListParameters : public FlashListParameters {
public:
    static constexpr uint32_t kSettingsTag = 0x73657474;    // 'sett'
    static constexpr uint32_t kPreferencesTag = 0x70726566; // 'pref'

public:
    inline void setup( MngLobby *pNewOwner, const uint32_t newTag ) {
        pOwner = pNewOwner;
        tag = newTag;
    }

public:
    LobbyListParameters();

    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;
    int32_t getListLength() const override;
    void open() override;
    void close() override;
    GameParameter *getParameter( const int32_t index ) override;
    const char *applyClick( GameParameter *pParameter,
                            int32_t *pOutCheckBoxState ) override;
    bool isNextStepLine( const int32_t index ) override;
    bool isParameterEditable( GameParameter *pParameter ) override;

private:
    GameParameterList &getList() const;

private:
    MngLobby *pOwner; // +0xb8
    uint32_t tag;     // +0xbc
};
