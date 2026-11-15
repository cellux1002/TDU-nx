#pragma once

#include "ai/ai_game_session.h"
#include "online/p2p_game_service.h"

// GameSessionOnline (0x18 bytes, vtables 0x00f2a1e0 / 0x00f2a1b0)
class GameSessionOnline : public GameSession, public IP2PSessionListener {
public:
    enum eLostReason : int32_t {
        LR_NoGameMaster = 3,
    };

public:
    inline void setLostReason( const int32_t reason ) { lostReason = reason; }
    inline int32_t getLostReason() const { return lostReason; }

public:
    GameSessionOnline();
    ~GameSessionOnline() override;

    void setListener( GameMechanism *pListener ) override;
    bool sendRaceMessageTo( const int32_t index,
                            const AiRaceMessage &message ) override;
    bool sendRaceMessage( const AiRaceMessage &message ) override;
    bool trySetLocalParticipantState( const int32_t state ) override;
    void setLocalParticipantState( const int32_t state ) override;
    int32_t getCapacity() const override;
    int32_t getNumParticipants() const override;
    int32_t countParticipantsInState( const int32_t state ) override;
    GameParticipant *getParticipant( const int32_t index ) override;
    GameParticipant *findByCarID( const uint32_t carID ) override;
    GameParticipant *getLocalParticipant() override;
    int32_t getParticipantIndex( GameParticipant *pParticipant ) override;
    int32_t getLocalParticipantIndex() const override;
    bool changeSessionMode( const int32_t mode ) override;
    int32_t getSessionMode() const override;
    int32_t onEvent( const int32_t eventID ) override;
    bool isOnline() const override { return true; }
    void onRaceStarted() override;
    void onRaceStopped() override;

    void onPlayerJoined( const int32_t playerIndex ) override;
    void onPlayerRemoving( const int32_t playerIndex ) override;
    void onPlayerRemoved( const int32_t playerIndex ) override;
    void onStartSignal( const int32_t gameMasterIndex ) override;
    bool onGameModeAction( const int32_t senderIndex,
                           edStore &message,
                           edStore &reply ) override;
    void onSessionLost( const uint32_t gameID, const int32_t reason ) override;
    void onPlayerState( const int32_t playerIndex ) override {}
    void onBecameGameMaster() override {}

private:
    int32_t lostReason;    // +0x08
    CP2PGameService *pP2P; // +0x0c
    GameMechanism *pMech;  // +0x10
    bool bStateDeclared;   // +0x14

private:
    bool sendStartSignal( const int32_t state );
};

// FUN_008527f0: the session loss message for a lost reason
void GetSessionLostMessage( const int32_t reason,
                            uint64_t &outHashcode,
                            uint32_t &outDatabase );
