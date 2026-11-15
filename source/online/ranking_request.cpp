#include "shared.h"
#include "ranking_request.h"

#include "core/ed_store.h"

RankingRequest::RankingRequest()
    : bDone( false ),
      bSuccess( false ),
      bInFlight( false ),
      pListener( nullptr ),
      pToken( std::make_shared<RankingRequest *>( this ) ) {}

RankingRequest::~RankingRequest() { *pToken = nullptr; }

void RankingRequest::reset() {
    bDone = false;
    bSuccess = false;
}

void RankingRequest::fail() {
    bDone = true;
    bSuccess = false;
    bInFlight = false;
}

void RankingRequest::start() {
    bDone = false;
    bSuccess = false;
    bInFlight = true;
}

edNetActionClient::Callback_t
RankingRequest::makeCallback( const uint16_t replyID ) {
    std::weak_ptr<RankingRequest *> pWeakToken = pToken;
    return [pWeakToken, replyID]( const edNetActionClient::Reply &reply ) {
        std::shared_ptr<RankingRequest *> pLockedToken = pWeakToken.lock();
        if ( pLockedToken != nullptr && *pLockedToken != nullptr ) {
            ( *pLockedToken )->complete( reply, replyID );
        }
    };
}

void RankingRequest::complete( const edNetActionClient::Reply &reply,
                               const uint16_t replyID ) {
    bInFlight = false;
    bDone = true;
    bSuccess = reply.Result == edNetActionClient::CR_Success &&
               reply.pReply != nullptr &&
               reply.pReply->getStreamCRC() == replyID &&
               parseReply( *reply.pReply );
    if ( pListener != nullptr ) {
        pListener->onRankingResult( *this );
    }
}

void RankingWriteStatus::reset() {
    RankingRequest::reset();
    reply = edNetRanking::WriteReply();
}

bool RankingWriteStatus::parseReply( edStore &stream ) {
    return reply.parse( stream );
}

void RankingSoloResult::reset() {
    RankingRequest::reset();
    reply = edNetRanking::SoloReply();
}

bool RankingSoloResult::parseReply( edStore &stream ) {
    return reply.parse( stream );
}

void RankingGlobalResult::reset() {
    RankingRequest::reset();
    reply = edNetRanking::GlobalReply();
}

bool RankingGlobalResult::parseReply( edStore &stream ) {
    return reply.parse( stream );
}
