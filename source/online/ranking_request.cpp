#include "shared.h"
#include "ranking_request.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"

#include <algorithm>

RankingRequest::RankingRequest()
    : replyID( 0u ),
      bDone( false ),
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
RankingRequest::makeCallback( const uint16_t expectedID,
                              const uint16_t altExpectedID ) {
    std::weak_ptr<RankingRequest *> pWeakToken = pToken;
    return [pWeakToken, expectedID,
            altExpectedID]( const edNetActionClient::Reply &reply ) {
        std::shared_ptr<RankingRequest *> pLockedToken = pWeakToken.lock();
        if ( pLockedToken != nullptr && *pLockedToken != nullptr ) {
            ( *pLockedToken )->complete( reply, expectedID, altExpectedID );
        }
    };
}

void RankingRequest::complete( const edNetActionClient::Reply &reply,
                               const uint16_t expectedID,
                               const uint16_t altExpectedID ) {
    bInFlight = false;
    bDone = true;
    replyID = 0u;
    if ( reply.Result == edNetActionClient::CR_Success &&
         reply.pReply != nullptr ) {
        const uint16_t streamID = reply.pReply->getStreamCRC();
        if ( streamID == expectedID ||
             ( altExpectedID != 0u && streamID == altExpectedID ) ) {
            replyID = streamID;
        }
    }
    bSuccess = replyID != 0u && parseReply( *reply.pReply );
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

void ClubTeamListResult::reset() {
    RankingRequest::reset();
    reply = edNetTeam::StatsTeamReply();
}

bool ClubTeamListResult::parseReply( edStore &stream ) {
    if ( !reply.parse( stream ) ) {
        return false;
    }
    if ( getReplyID() == edNetRPC::AStatsTeamAround() ) {
        std::stable_sort( reply.Rows.begin(), reply.Rows.end(),
                          []( const edNetTeam::StatsTeamRow &a,
                              const edNetTeam::StatsTeamRow &b ) {
                              return a.SortKey < b.SortKey;
                          } );
    }
    return true;
}

void ClubMemberListResult::reset() {
    RankingRequest::reset();
    reply = edNetTeam::StatsMemberReply();
}

bool ClubMemberListResult::parseReply( edStore &stream ) {
    return reply.parse( stream, getReplyID() == edNetRPC::AStatsMemberList() );
}

void ClubScoreWriteStatus::reset() {
    RankingRequest::reset();
    values[0] = 0u;
    values[1] = 0u;
}

bool ClubScoreWriteStatus::parseReply( edStore &stream ) {
    values[0] = stream.readUInteger();
    values[1] = stream.readUInteger();
    return stream.getStatus() == 0;
}

void RankingGlobalResult::reset() {
    RankingRequest::reset();
    reply = edNetRanking::GlobalReply();
}

bool RankingGlobalResult::parseReply( edStore &stream ) {
    return reply.parse( stream );
}
