#pragma once

#include <memory>
#include <vector>

#include "online/net/ed_net_action.h"
#include "online/net/ed_net_ranking.h"
#include "online/net/ed_net_team.h"

class RankingRequest;

class RankingListener {
public:
    virtual ~RankingListener() {}
    virtual void onRankingResult( RankingRequest &request ) = 0;
};

class RankingRequest {
public:
    inline bool isDone() const { return bDone; }
    inline bool isSuccess() const { return bDone && bSuccess; }
    inline bool isFailed() const { return bDone && !bSuccess; }
    inline bool isInFlight() const { return bInFlight; }
    inline void setListener( RankingListener *pNewListener ) {
        pListener = pNewListener;
    }

public:
    RankingRequest();
    RankingRequest( const RankingRequest & ) = delete;
    RankingRequest &operator=( const RankingRequest & ) = delete;
    virtual ~RankingRequest();

    virtual void reset();

    void fail();
    void start();
    edNetActionClient::Callback_t
    makeCallback( const uint16_t replyID, const uint16_t altReplyID = 0u );

protected:
    virtual bool parseReply( edStore &reply ) = 0;
    inline uint16_t getReplyID() const { return replyID; }

private:
    void complete( const edNetActionClient::Reply &reply,
                   const uint16_t expectedID,
                   const uint16_t altExpectedID );

private:
    uint16_t replyID;
    bool bDone;
    bool bSuccess;
    bool bInFlight;
    RankingListener *pListener;
    std::shared_ptr<RankingRequest *> pToken;
};

// a_update_stats_solo / a_update_stats_multi
class RankingWriteStatus : public RankingRequest {
public:
    inline int32_t getValue() const { return reply.Value; }

    void reset() override;

protected:
    bool parseReply( edStore &stream ) override;

private:
    edNetRanking::WriteReply reply;
};

class RankingSoloResult : public RankingRequest {
public:
    inline const edNetRanking::SoloReply &getReply() const { return reply; }

    void reset() override;

protected:
    bool parseReply( edStore &stream ) override;

private:
    edNetRanking::SoloReply reply;
};

class ClubTeamListResult : public RankingRequest {
public:
    inline const edNetTeam::StatsTeamReply &getReply() const { return reply; }

    void reset() override;

protected:
    bool parseReply( edStore &stream ) override;

private:
    edNetTeam::StatsTeamReply reply;
};

class ClubMemberListResult : public RankingRequest {
public:
    inline const edNetTeam::StatsMemberReply &getReply() const { return reply; }

    void reset() override;

protected:
    bool parseReply( edStore &stream ) override;

private:
    edNetTeam::StatsMemberReply reply;
};

class ClubScoreWriteStatus : public RankingRequest {
public:
    void reset() override;

protected:
    bool parseReply( edStore &stream ) override;

private:
    uint32_t values[2];
};

class RankingGlobalResult : public RankingRequest {
public:
    inline const edNetRanking::GlobalReply &getReply() const { return reply; }

    void reset() override;

protected:
    bool parseReply( edStore &stream ) override;

private:
    edNetRanking::GlobalReply reply;
};
