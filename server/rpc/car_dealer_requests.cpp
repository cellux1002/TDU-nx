#include "shared.h"
#include "car_dealer_requests.h"

#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"

namespace {
    bool OnFilterCars( RPCCall &call ) {
        const uint64_t spotHashcode = call.Request.readULongLong();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        call.Reply.updateCRC( edNetRPC::ACarDealerFilterCars() );
        uint32_t numCars = 0u;
        for ( ; numCars < 128u && call.Request.isWithinBounds(); numCars++ ) {
            const int32_t carID = call.Request.readInteger();
            if ( call.Request.getStatus() != 0 ) {
                break;
            }
            // The two other fields are never read by the client
            call.Reply.writeInteger( carID );
            call.Reply.writeInteger( 0 );
            call.Reply.writeInteger( 0 );
        }
        OTDU_LOG_DEBUG( "r_cardealer_filtercars: spot %llu, %u car(s) kept\n",
                        (unsigned long long)spotHashcode, numCars );
        return true;
    }

    bool OnBuy( RPCCall &call ) {
        const int32_t carID = call.Request.readInteger();
        const uint64_t spotHashcode = call.Request.readULongLong();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        OTDU_LOG_INFO( "r_cardealer_buy: account %u bought car %d at spot "
                       "%llu\n",
                       call.Session.AccountID, carID,
                       (unsigned long long)spotHashcode );
        call.Reply.updateCRC( edNetRPC::RCarDealerBuy() );
        return true;
    }
} // namespace

void RegisterCarDealerRequests( Server &, ActionService &actions ) {
    actions.registerRPC( edNetRPC::RCarDealerFilterCars(),
                         "Actors::r_cardealer_filtercars", OnFilterCars );
    actions.registerRPC( edNetRPC::RCarDealerBuy(), "Actors::r_cardealer_buy",
                         OnBuy );
}
