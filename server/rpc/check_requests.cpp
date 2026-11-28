#include "shared.h"
#include "check_requests.h"

#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include <map>
#include <random>
#include <unordered_map>

#include "core/ed_store.h"
#include "online/net/ed_net_check.h"
#include "online/net/ed_net_rpc.h"

using namespace edNetCheck;

namespace {
    static constexpr uint64_t kAnswerTimeoutMs = 3000ull;
    static constexpr uint64_t kVerdictLifetimeMs = 10000ull;

    struct PendingCheck {
        uint32_t AccountID = 0u;
        int32_t Mode = 0;
        int32_t ExpectedCarID = -1;
        uint64_t SentMs = 0ull;
        uint64_t VerdictMs = 0ull;
        eCheckVerdict Verdict = eCheckVerdict::CV_Pending;
    };

    struct CheckState {
        ActionService *pActions = nullptr;
        std::vector<ReferenceEntry> Reference;
        // Arcade + Hardcore entries share a car x pack key.
        std::multimap<std::pair<int32_t, uint64_t>, size_t> ReferenceIndex;
        std::unordered_map<uint32_t, PendingCheck> Checks; // by session id
        std::mt19937 Random{ std::random_device()() };
    };

    CheckState gCheck;

    bool HasReference( const int32_t carID, const uint64_t packHashcode ) {
        return gCheck.ReferenceIndex.count( { carID, packHashcode } ) != 0u;
    }

    bool MatchesReference( const PhysAnswer &answer ) {
        auto range = gCheck.ReferenceIndex.equal_range(
            { answer.CarID, answer.PackHashcode } );
        for ( auto it = range.first; it != range.second; ++it ) {
            if ( gCheck.Reference[it->second].Values[answer.Mode] ==
                 answer.Value ) {
                return true;
            }
        }
        return false;
    }

    // Unreliable: resent on every retry of the held write.
    void SendPhysRequest( RPCCall &call, const PendingCheck &check ) {
        PhysRequest request;
        request.UserID = int32_t( check.AccountID );
        request.Mode = check.Mode;
        request.WithAddonKey = 0;
        edStore message;
        request.write( message );
        gCheck.pActions->sendUnreliable( call.Session, call.Endpoint, message );
    }

    void SetVerdict( Server &server,
                     PendingCheck &check,
                     const eCheckVerdict verdict ) {
        check.Verdict = verdict;
        check.VerdictMs = server.getTimeMs();
    }

    bool OnCheckPhysAnswer( Server &server, RPCCall &call ) {
        PhysAnswer answer;
        if ( !answer.parse( call.Request ) ) {
            OTDU_LOG_WARN( "Malformed a_check_phys_v4 from session %08X\n",
                           call.Session.SessionID );
            return true;
        }

        auto it = gCheck.Checks.find( call.Session.SessionID );
        if ( it == gCheck.Checks.end() ||
             it->second.Verdict != eCheckVerdict::CV_Pending ) {
            OTDU_LOG_DEBUG( "Unexpected a_check_phys_v4 from session %08X\n",
                            call.Session.SessionID );
            return true;
        }

        PendingCheck &check = it->second;
        const bool bKnownCar =
            HasReference( answer.CarID, answer.PackHashcode );
        const bool bValidAnswer =
            uint32_t( answer.UserID ) == check.AccountID &&
            answer.Mode == check.Mode && answer.Mode >= 0 &&
            answer.Mode < kNumModes;
        const bool bSameCar =
            check.ExpectedCarID < 0 || answer.CarID == check.ExpectedCarID;
        const bool bPassed =
            bValidAnswer && bSameCar && bKnownCar && MatchesReference( answer );
        SetVerdict( server, check,
                    bPassed ? eCheckVerdict::CV_Passed
                            : eCheckVerdict::CV_Failed );

        if ( bPassed ) {
            OTDU_LOG_INFO(
                "Check: user %u car %d pack %016llx mode %d passed\n",
                check.AccountID, answer.CarID,
                (unsigned long long)answer.PackHashcode, answer.Mode );
        } else {
            OTDU_LOG_WARN(
                "Check: user %u car %d (expected %d) pack %016llx mode %d "
                "value %08X FAILED (%s)\n",
                check.AccountID, answer.CarID, check.ExpectedCarID,
                (unsigned long long)answer.PackHashcode, answer.Mode,
                answer.Value,
                !bValidAnswer ? "invalid answer"
                : !bSameCar   ? "not the car of the write"
                : !bKnownCar  ? "car/pack not in the reference"
                              : "value mismatch" );
        }
        return true;
    }
} // namespace

void RegisterCheckRequests( Server &server, ActionService &actions ) {
    gCheck.pActions = &actions;

    const ServerConfig &config = server.getConfig();
    if ( config.bForcePhysCheck ) {
        if ( !ReadReference( config.CheckReferencePath.c_str(),
                             gCheck.Reference ) ) {
            OTDU_LOG_ERROR( "Failed to read the Check reference '%s': every "
                            "checked leaderboard write will be rejected\n",
                            config.CheckReferencePath.c_str() );
        }
        for ( size_t i = 0; i < gCheck.Reference.size(); i++ ) {
            const ReferenceEntry &entry = gCheck.Reference[i];
            gCheck.ReferenceIndex.insert( {
                { entry.CarID, entry.PackHashcode },
                i
            } );
        }
        OTDU_LOG_ALWAYS( "Physics check enabled (%zu reference entries)\n",
                         gCheck.Reference.size() );
    }

    // Client: CSysMessageMgr::CheckStringForProfanity FUN_00871940 (drive-in
    // upload, challenge name + briefing). OpenTDU has no word filter: every
    // string is accepted.
    actions.registerRPC( edNetRPC::CheckRCheckString(), "Check::r_check_string",
                         []( RPCCall &call ) {
                             call.Request.readUInteger();
                             if ( call.Request.getStatus() != 0 ) {
                                 return false;
                             }
                             call.Reply.updateCRC(
                                 edNetRPC::CheckACheckString() );
                             call.Reply.writeByte( 0u );
                             return true;
                         } );

    actions.registerRPC( edNetRPC::CheckACheckPhysV4(),
                         "Check::a_check_phys_v4", [&server]( RPCCall &call ) {
                             return OnCheckPhysAnswer( server, call );
                         } );
}

eCheckVerdict
RequestPhysCheck( Server &server, RPCCall &call, const int32_t expectedCarID ) {
    if ( !server.getConfig().bForcePhysCheck ) {
        return eCheckVerdict::CV_Passed;
    }
    if ( call.Session.AccountID == 0u ) {
        return eCheckVerdict::CV_Failed;
    }

    const uint64_t nowMs = server.getTimeMs();
    auto it = gCheck.Checks.find( call.Session.SessionID );
    if ( it != gCheck.Checks.end() ) {
        PendingCheck &check = it->second;
        if ( check.Verdict == eCheckVerdict::CV_Pending ) {
            if ( nowMs - check.SentMs <= kAnswerTimeoutMs ) {
                SendPhysRequest( call, check );
                return eCheckVerdict::CV_Pending;
            }
            OTDU_LOG_WARN( "Check: user %u did not answer r_check_phys\n",
                           check.AccountID );
            SetVerdict( server, check, eCheckVerdict::CV_Failed );
        }
        if ( nowMs - check.VerdictMs <= kVerdictLifetimeMs ) {
            return check.Verdict;
        }
    }

    PendingCheck &check = gCheck.Checks[call.Session.SessionID];
    check = PendingCheck();
    check.AccountID = call.Session.AccountID;
    check.Mode = std::uniform_int_distribution<int32_t>( 0, kNumModes - 1 )(
        gCheck.Random );
    check.ExpectedCarID = expectedCarID;
    check.SentMs = nowMs;

    SendPhysRequest( call, check );
    OTDU_LOG_INFO( "Check: r_check_phys mode %d sent to user %u\n", check.Mode,
                   check.AccountID );
    return eCheckVerdict::CV_Pending;
}
