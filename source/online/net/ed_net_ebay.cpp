#include "shared.h"
#include "ed_net_ebay.h"

#include "core/ed_store.h"

namespace edNetEbay {
    void Query::write( edStore &out ) const {
        // FUN_004166b0
        out.writeULongLong( BrandHash );
        out.writeInteger( ModelCarID );
        out.writeInteger( MaxPrice );
        out.writeInteger( MinLevel );
        out.writeByte( Sort );
        out.writeByte( bReverse ? 1 : 0 );
        out.writeByte( bWantBikes ? 1 : 0 );
        out.writeString( Group.c_str() );
    }

    bool Query::parse( edStore &in ) {
        BrandHash = in.readULongLong();
        ModelCarID = in.readInteger();
        MaxPrice = in.readInteger();
        MinLevel = in.readInteger();
        Sort = in.readByte();
        bReverse = in.readByte() != 0;
        bWantBikes = in.readByte() != 0;

        char group[8] = {};
        if ( in.isWithinBounds() ) {
            in.readStringNoAlloc( group, sizeof( group ) - 1 );
        }
        Group = group;
        return in.getStatus() == 0;
    }

    void CarInfo::writeIndices( edStore &out ) const {
        out.writeByte( PaintIndex );
        out.writeByte( RimID );
        out.writeByte( InteriorID );
    }

    void CarInfo::readIndices( edStore &in ) {
        PaintIndex = in.readByte();
        RimID = in.readByte();
        InteriorID = in.readByte();
    }

    void CarInfo::writeTail( edStore &out ) const {
        out.writeULongLong( PackHashcode );
        out.writeByte( PaintType );
        for ( const uint8_t ( &color )[3] : Colors ) {
            for ( const uint8_t channel : color ) {
                out.writeByte( channel );
            }
        }
        out.writeFloat( Odometer );
    }

    void CarInfo::readTail( edStore &in ) {
        PackHashcode = in.readULongLong();
        PaintType = in.readByte();
        for ( uint8_t ( &color )[3] : Colors ) {
            for ( uint8_t &channel : color ) {
                channel = in.readByte();
            }
        }
        Odometer = in.readFloat();
    }

    void SoldCar::write( edStore &out ) const {
        out.writeInteger( int32_t( ConfigID ) );
        Car.writeIndices( out );
        Car.writeTail( out );
    }

    void SoldCar::read( edStore &in ) {
        ConfigID = in.readUInteger();
        Car.readIndices( in );
        Car.readTail( in );
    }

    void Offer::write( edStore &out ) const {
        out.writeInteger( int32_t( BidID ) );
        out.writeInteger( int32_t( Price ) );
        out.writeInteger( int32_t( OwnerID ) );
        out.writeUShort( CarModel );
        out.writeString( OwnerName.substr( 0, kMaxNameLength - 1 ).c_str() );
        Car.writeIndices( out );
        Car.writeTail( out );
    }

    void Offer::read( edStore &in ) {
        BidID = in.readUInteger();
        Price = in.readUInteger();
        OwnerID = in.readUInteger();
        CarModel = in.readUShort();
        char name[kMaxNameLength] = {};
        in.readStringNoAlloc( name, sizeof( name ) - 1 );
        OwnerName = name;
        Car.readIndices( in );
        Car.readTail( in );
    }

    void HistoryEntry::write( edStore &out, const bool bSales ) const {
        out.writeInteger( int32_t( ID ) );
        out.writeInteger( int32_t( Price ) );
        out.writeString( Name.substr( 0, kMaxNameLength - 1 ).c_str() );
        out.writeUShort( CarModel );
        out.writeUShort( Date );
        Car.writeIndices( out );
        if ( bSales ) {
            out.writeInteger( int32_t( OpenBidID ) );
        }
        Car.writeTail( out );
    }

    void HistoryEntry::read( edStore &in, const bool bSales ) {
        ID = in.readUInteger();
        Price = in.readUInteger();
        char name[kMaxNameLength] = {};
        in.readStringNoAlloc( name, sizeof( name ) - 1 );
        Name = name;
        CarModel = in.readUShort();
        Date = in.readUShort();
        Car.readIndices( in );
        OpenBidID = bSales ? in.readUInteger() : ~0u;
        Car.readTail( in );
    }

    void WriteListHeader( edStore &out, const uint32_t first ) {
        out.writeByte( 1 );
        out.writeInteger( int32_t( first ) );
        out.writeInteger( 0 );
    }

    bool ReadListHeader( edStore &in, uint32_t &outFirst ) {
        const bool bOk = in.readByte() == 1;
        outFirst = in.readUInteger();
        if ( outFirst == ~0u ) {
            outFirst = 0u;
        }
        in.readUInteger();
        return bOk && in.getStatus() == 0;
    }
} // namespace edNetEbay
