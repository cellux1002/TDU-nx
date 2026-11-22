#include "shared.h"
#include "ebay_requests.h"

#include "database/database.h"
#include "database_requests.h"
#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_car_table.h"
#include "online/net/ed_net_ebay.h"
#include "online/net/ed_net_rpc.h"

#include <algorithm>
#include <ctime>
#include <unordered_map>

namespace {
    std::unordered_map<int32_t, edNetCarTable::Entry> gCars;

    EbayCarMeta GetCarMeta( const uint32_t configID,
                            const uint64_t packHashcode ) {
        EbayCarMeta meta;
        const auto it = gCars.find( int32_t( configID ) );
        if ( it == gCars.end() ) {
            return meta;
        }
        meta.BrandHash = it->second.BrandHash;
        meta.bBike = it->second.bBike;
        meta.Group = it->second.Group;
        meta.Name = it->second.Name;
        meta.Level = it->second.getUpgradeLevel( packHashcode );
        return meta;
    }

    uint16_t PackDate( const int64_t timestamp ) {
        // FUN_0089a730
        if ( timestamp <= 0 ) {
            return 0u;
        }
        const time_t value = time_t( timestamp );
        const tm *pTime = gmtime( &value );
        if ( pTime == nullptr ) {
            return 0u;
        }
        const uint32_t year = uint32_t( pTime->tm_year + 1900 );
        const uint32_t month = uint32_t( pTime->tm_mon + 1 );
        return uint16_t( 31u * ( month + 12u * ( year % 100u ) ) +
                         uint32_t( pTime->tm_mday ) );
    }

    uint32_t GetWindowSize( const uint32_t first, const uint32_t last ) {
        // FUN_0077f8d0
        if ( last < first ) {
            return 0u;
        }
        return std::min( last - first + 1u, edNetEbay::kMaxListEntries );
    }

    bool IsLocalDriver( const RPCCall &call, const uint32_t driverID ) {
        return call.Session.AccountID != 0u &&
               call.Session.AccountID == driverID;
    }

    void
    WriteCount( RPCCall &call, const uint16_t replyID, const uint32_t count ) {
        call.Reply.updateCRC( replyID );
        call.Reply.writeByte( 1 );
        call.Reply.writeInteger( int32_t( count ) );
    }

    bool AttachIdentity( Server &server, RPCCall &call ) {
        Account account;
        if ( !server.getDatabase().findAccountByID( call.Session.AccountID,
                                                    account ) ) {
            return false;
        }
        AttachIdentityRecord( server, call, account );
        return true;
    }

    bool OnQueryCount( Server &server, RPCCall &call ) {
        // FUN_884440
        EbayFilter filter;
        if ( !filter.Query.parse( call.Request ) ) {
            return false;
        }
        WriteCount( call, edNetRPC::AEbayQueryCount(),
                    server.getDatabase().countEbayListings( filter ) );
        return true;
    }

    bool OnQuery( Server &server, RPCCall &call ) {
        // FUN_00884350
        EbayFilter filter;
        if ( !filter.Query.parse( call.Request ) ) {
            return false;
        }
        const uint32_t start = call.Request.readUInteger();
        const uint32_t count =
            GetWindowSize( start, call.Request.readUInteger() );
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        call.Reply.updateCRC( edNetRPC::AEbayQuery() );
        edNetEbay::WriteListHeader( call.Reply, start );
        for ( const EbayListing &listing :
              server.getDatabase().queryEbayListings( filter, start, count ) ) {
            edNetEbay::Offer offer;
            offer.BidID = listing.BidID;
            offer.Price = listing.Price;
            offer.OwnerID = listing.Seller;
            offer.CarModel = uint16_t( listing.ConfigID );
            offer.OwnerName = listing.SellerNick;
            offer.Car = listing.Car;
            offer.write( call.Reply );
        }
        return true;
    }

    bool OnHistoryCount( Server &server, RPCCall &call, const bool bSales ) {
        // FUN_00884290 (purchases) / FUN_008840f0 (sales)
        EbayFilter filter;
        filter.List = bSales ? EbayFilter::L_Sales : EbayFilter::L_Purchases;
        filter.UserID = call.Request.readUInteger();
        if ( !filter.Query.parse( call.Request ) ||
             !IsLocalDriver( call, filter.UserID ) ) {
            return false;
        }
        WriteCount( call,
                    bSales ? edNetRPC::AEbayHistoSellQueryCount()
                           : edNetRPC::AEbayHistoBuyQueryCount(),
                    server.getDatabase().countEbayListings( filter ) );
        return true;
    }

    bool OnHistory( Server &server, RPCCall &call, const bool bSales ) {
        // FUN_008841b0 (purchases) / FUN_00884020 (sales)
        EbayFilter filter;
        filter.List = bSales ? EbayFilter::L_Sales : EbayFilter::L_Purchases;
        filter.UserID = call.Request.readUInteger();
        if ( !filter.Query.parse( call.Request ) ) {
            return false;
        }
        const uint32_t start = call.Request.readUInteger();
        const uint32_t count =
            GetWindowSize( start, call.Request.readUInteger() );
        if ( call.Request.getStatus() != 0 ||
             !IsLocalDriver( call, filter.UserID ) ) {
            return false;
        }

        call.Reply.updateCRC( bSales ? edNetRPC::AEbayHistoSellQuery()
                                     : edNetRPC::AEbayHistoBuyQuery() );
        edNetEbay::WriteListHeader( call.Reply, start );
        for ( const EbayListing &listing :
              server.getDatabase().queryEbayListings( filter, start, count ) ) {
            const bool bSold = listing.State == edNetEbay::CS_Sold;
            edNetEbay::HistoryEntry entry;
            entry.ID = listing.BidID;
            entry.Price = listing.Price;
            entry.Name = bSales ? listing.BuyerNick : listing.SellerNick;
            entry.CarModel = uint16_t( listing.ConfigID );
            entry.Date = PackDate( bSold ? listing.SoldAt : listing.CreatedAt );
            entry.OpenBidID = bSold ? ~0u : listing.BidID;
            entry.Car = listing.Car;
            entry.write( call.Reply, bSales );
        }
        return true;
    }

    bool OnSell( Server &server, RPCCall &call ) {
        // FUN_00884ec0
        const uint32_t driverID = call.Request.readUInteger();
        const uint32_t price = call.Request.readUInteger();
        const uint32_t life = call.Request.readUInteger();
        const uint16_t garageSlot = call.Request.readUShort();
        edNetEbay::SoldCar car;
        car.read( call.Request );
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        uint32_t bidID = 0u;
        if ( IsLocalDriver( call, driverID ) ) {
            const uint32_t configuredLife = server.getConfig().EbayListingLife;
            bidID = server.getDatabase().addEbayListing(
                driverID, car.ConfigID, car.Car, price,
                ( configuredLife != 0u ) ? configuredLife : life,
                GetCarMeta( car.ConfigID, car.Car.PackHashcode ) );
        }

        call.Reply.updateCRC( edNetRPC::AEbaySell() );
        call.Reply.writeByte( bidID != 0u ? 1 : 0 );
        if ( bidID == 0u ) {
            OTDU_LOG_WARN( "r_ebaysell refused for driver %u (session %08X)\n",
                           driverID, call.Session.SessionID );
            return true;
        }
        call.Reply.writeUShort( garageSlot );
        call.Reply.writeInteger( int32_t( bidID ) );
        AttachIdentity( server, call );
        OTDU_LOG_INFO( "eBay: driver %u listed car %u for %u (listing %u)\n",
                       driverID, car.ConfigID, price, bidID );
        return true;
    }

    bool OnRemoveSell( Server &server, RPCCall &call ) {
        const uint32_t driverID = call.Request.readUInteger();
        const uint32_t bidID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        const bool bCancelled =
            IsLocalDriver( call, driverID ) &&
            server.getDatabase().cancelEbayListing( driverID, bidID );
        call.Reply.updateCRC( edNetRPC::AEbayRemoveSell() );
        call.Reply.writeByte( bCancelled ? 1 : 0 );
        if ( bCancelled ) {
            call.Reply.writeInteger( int32_t( bidID ) );
            AttachIdentity( server, call );
            OTDU_LOG_INFO( "eBay: driver %u cancelled listing %u\n", driverID,
                           bidID );
        }
        return true;
    }

    bool OnBuy( Server &server, RPCCall &call ) {
        // FUN_00883ef0
        const uint32_t driverID = call.Request.readUInteger();
        const uint32_t bidID = call.Request.readUInteger();
        const uint16_t garageSlot = call.Request.readUShort();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        EbayListing listing;
        const bool bBought =
            IsLocalDriver( call, driverID ) &&
            server.getDatabase().buyEbayListing( driverID, bidID, listing );
        call.Reply.updateCRC( edNetRPC::AEbayBuy() );
        call.Reply.writeByte( bBought ? 1 : 0 );
        if ( !bBought ) {
            OTDU_LOG_INFO( "eBay: driver %u could not buy listing %u\n",
                           driverID, bidID );
            return true;
        }

        call.Reply.writeUShort( garageSlot );
        call.Reply.writeInteger( int32_t( listing.Price ) );
        edNetEbay::SoldCar car;
        car.ConfigID = listing.ConfigID;
        car.Car = listing.Car;
        car.write( call.Reply );
        AttachIdentity( server, call );
        OTDU_LOG_INFO( "eBay: driver %u bought listing %u from driver %u for "
                       "%u\n",
                       driverID, bidID, listing.Seller, listing.Price );
        return true;
    }

    bool OnCheck( Server &server, RPCCall &call ) {
        // FUN_00885180
        const uint32_t driverID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ||
             !IsLocalDriver( call, driverID ) ) {
            return false;
        }

        call.Reply.updateCRC( edNetRPC::AEbayCheck() );
        call.Reply.writeByte( 1 );
        for ( uint32_t i = 0;
              i < edNetEbay::kMaxCheckIDs && call.Request.isWithinBounds();
              i++ ) {
            const uint32_t bidID = call.Request.readUInteger();
            if ( call.Request.getStatus() != 0 ) {
                break;
            }
            call.Reply.writeInteger( int32_t( bidID ) );
            call.Reply.writeByte(
                server.getDatabase().getEbayListingStatus( driverID, bidID ) );
        }
        return true;
    }

    bool OnDriverData( RPCCall &call ) {
        // FUN_00884b90
        const uint32_t driverID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        call.Reply.updateCRC( edNetRPC::ADriverData() );
        call.Reply.writeByte( IsLocalDriver( call, driverID ) ? 1 : 0 );
        return true;
    }
} // namespace

void RegisterEbayRequests( Server &server, ActionService &actions ) {
    const std::string &path = server.getConfig().CarTablePath;
    std::vector<edNetCarTable::Entry> entries;
    if ( edNetCarTable::Read( path.c_str(), entries ) ) {
        for ( const edNetCarTable::Entry &entry : entries ) {
            gCars[entry.CarID] = entry;
        }
        OTDU_LOG_INFO( "eBay: %zu cars read from '%s'\n", gCars.size(),
                       path.c_str() );
    } else {
        OTDU_LOG_WARN( "eBay: no car table at '%s' (run the asset extractor); "
                       "brand, class, bike and level filters will not match\n",
                       path.c_str() );
    }

    actions.registerRPC(
        edNetRPC::REbayQueryCount2Group(), "Database::r_ebayquerycount2_group",
        [&server]( RPCCall &call ) { return OnQueryCount( server, call ); } );
    actions.registerRPC(
        edNetRPC::REbayQuery2Group(), "Database::r_ebayquery2_group",
        [&server]( RPCCall &call ) { return OnQuery( server, call ); } );
    actions.registerRPC( edNetRPC::REbayHistoBuyQueryCountGroup(),
                         "Database::r_ebayhistobuyquerycount_group",
                         [&server]( RPCCall &call ) {
                             return OnHistoryCount( server, call, false );
                         } );
    actions.registerRPC( edNetRPC::REbayHistoBuyQueryGroup(),
                         "Database::r_ebayhistobuyquery_group",
                         [&server]( RPCCall &call ) {
                             return OnHistory( server, call, false );
                         } );
    actions.registerRPC( edNetRPC::REbayHistoSellQueryCountGroup(),
                         "Database::r_ebayhistosellquerycount_group",
                         [&server]( RPCCall &call ) {
                             return OnHistoryCount( server, call, true );
                         } );
    actions.registerRPC( edNetRPC::REbayHistoSellQueryGroup(),
                         "Database::r_ebayhistosellquery_group",
                         [&server]( RPCCall &call ) {
                             return OnHistory( server, call, true );
                         } );
    actions.registerRPC(
        edNetRPC::REbaySell(), "Database::r_ebaysell",
        [&server]( RPCCall &call ) { return OnSell( server, call ); } );
    actions.registerRPC(
        edNetRPC::REbayRemoveSell(), "Database::r_ebayremovesell",
        [&server]( RPCCall &call ) { return OnRemoveSell( server, call ); } );
    actions.registerRPC(
        edNetRPC::REbayBuy(), "Database::r_ebaybuy",
        [&server]( RPCCall &call ) { return OnBuy( server, call ); } );
    actions.registerRPC(
        edNetRPC::REbayCheck(), "Database::r_ebay_check",
        [&server]( RPCCall &call ) { return OnCheck( server, call ); } );
    actions.registerRPC( edNetRPC::RDriverData(), "Database::r_driverdata",
                         OnDriverData );
}
