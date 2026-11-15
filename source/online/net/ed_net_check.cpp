#include "shared.h"
#include "ed_net_check.h"

#include "core/ed_store.h"
#include "ed_net_rpc.h"

namespace edNetCheck {
    void PhysRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::CheckRCheckPhys() );
        out.writeInteger( UserID );
        out.writeInteger( Mode );
        out.writeInteger( WithAddonKey );
    }

    bool PhysRequest::parse( edStore &in ) {
        UserID = in.readInteger();
        Mode = in.readInteger();
        WithAddonKey = in.readInteger();
        return in.getStatus() == 0;
    }

    bool PhysAnswer::parse( edStore &in ) {
        UserID = in.readInteger();
        CarID = in.readInteger();
        Mode = in.readInteger();
        WithAddonKey = in.readInteger();
        PackHashcode = in.readULongLong();
        const float valueBits = in.readFloat();
        memcpy( &Value, &valueBits, sizeof( Value ) );
        SampleCarID = in.readInteger();
        for ( float &peak : SamplePeaks ) {
            peak = in.readFloat();
        }
        if ( in.getStatus() != 0 ) {
            return false;
        }

        bHasAddonKey = in.isWithinBounds() &&
                       in.getReadCursor() < in.getWrittenSize() &&
                       in.readStringNoAlloc( AddonKey, kAddonKeyLength ) != 0u;
        AddonKey[kAddonKeyLength - 1] = '\0';
        return true;
    }
} // namespace edNetCheck
