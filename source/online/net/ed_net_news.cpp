#include "shared.h"
#include "ed_net_news.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"

#include <algorithm>

namespace edNetNews {
    static constexpr const char *kParamListSignature = "PARAM LIST";

    static std::string ReadString( edStore &in, const uint32_t maxLength ) {
        std::vector<char> buffer( maxLength + 1u, '\0' );
        in.readStringNoAlloc( buffer.data(), maxLength );
        buffer[maxLength] = '\0';
        return std::string( buffer.data() );
    }

    static void WriteString( edStore &out,
                             const std::string &value,
                             const uint32_t maxLength ) {
        out.writeString( value.substr( 0, maxLength ).c_str() );
    }

    void LocalizedText::write( edStore &out, const uint32_t maxLength ) const {
        out.writeULongLong( Hashcode );
        if ( Hashcode == 0ull ) {
            WriteString( out, Text, maxLength );
            return;
        }

        edStore params;
        params.updateCRC( edNetRPC::MessageID( kParamListSignature ) );
        for ( const auto &param : Params ) {
            WriteString( params, param.first, kMaxParamLength );
            WriteString( params, param.second, kMaxParamLength );
        }
        out.writeObject( params );
    }

    bool LocalizedText::parse( edStore &in, const uint32_t maxLength ) {
        // FUN_0087cd70
        Hashcode = in.readULongLong();
        Text.clear();
        Params.clear();
        if ( Hashcode == 0ull ) {
            Text = ReadString( in, maxLength );
            return in.getStatus() == 0;
        }

        uint8_t buffer[kMaxParamListSize] = {};
        edStore params;
        params.bindExternalBuffer( buffer, sizeof( buffer ) );
        params.clear();
        if ( !in.popObjectNoAlloc( params ) ) {
            return in.getStatus() == 0;
        }

        params.compareStreamCRC( params.getStreamCRC() );
        while ( params.isWithinBounds() ) {
            std::string name = ReadString( params, kMaxParamLength );
            std::string value = ReadString( params, kMaxParamLength );
            if ( params.getStatus() != 0 ) {
                break;
            }
            Params.emplace_back( std::move( name ), std::move( value ) );
        }
        return in.getStatus() == 0;
    }

    void Entry::write( edStore &out ) const {
        Title.write( out, kMaxTitleLength );
        Text.write( out, kMaxTextLength );
        out.writeUShort( Date );
        out.writeInteger( int32_t( SenderID ) );
        out.writeByte( Kind );
        out.writeByte( SubKind );
        WriteString( out, Line0, kMaxLineLength );
        WriteString( out, Line1, kMaxLineLength );
        out.writeULongLong( SpotHashcode );
        WriteString( out, ClubName, kMaxClubNameLength );
        WriteString( out, SenderName, kMaxSenderNameLength );
        out.writeInteger( int32_t( TeamID ) );
        out.writeInteger( int32_t( TargetID ) );
        out.writeInteger( int32_t( NewsID ) );
    }

    bool Entry::parse( edStore &in ) {
        // FUN_0087cd70
        Title.parse( in, kMaxTitleLength );
        Text.parse( in, kMaxTextLength );
        Date = in.readUShort();
        SenderID = in.readUInteger();
        Kind = in.readByte();
        SubKind = in.readByte();
        Line0 = ReadString( in, kMaxLineLength );
        Line1 = ReadString( in, kMaxLineLength );
        SpotHashcode = in.readULongLong();
        ClubName = ReadString( in, kMaxClubNameLength );
        SenderName = ReadString( in, kMaxSenderNameLength );
        TeamID = in.readUInteger();
        TargetID = in.readUInteger();
        NewsID = in.readUInteger();
        return in.getStatus() == 0;
    }

    void WriteNotifyText( edStore &out, const std::string &text ) {
        out.updateCRC( edNetRPC::ENotifyNews() );
        out.writeByte( NT_Text );
        WriteString( out, text, kMaxNotifyTextLength );
    }

    void WriteNotifyLocalized(
        edStore &out,
        const int32_t hashcode,
        const std::vector<std::pair<std::string, std::string>> &sysVars ) {
        out.updateCRC( edNetRPC::ENotifyNews() );
        out.writeByte( NT_Localized );
        out.writeInteger( hashcode );
        const size_t numSysVars = std::min<size_t>( sysVars.size(), 0xffu );
        out.writeByte( uint8_t( numSysVars ) );
        for ( size_t i = 0; i < numSysVars; i++ ) {
            WriteString( out, sysVars[i].first, kMaxNotifyNameLength );
            WriteString( out, sysVars[i].second, kMaxNotifyTextLength );
        }
    }

    void WriteBuffer( edStore &out, const std::vector<Entry> &entries ) {
        out.updateCRC( edNetRPC::NewsBuffer() );
        for ( const Entry &entry : entries ) {
            entry.write( out );
        }
    }

    bool ParseBuffer( edStore &in, std::vector<Entry> &entries ) {
        entries.clear();
        if ( in.compareStreamCRC( edNetRPC::NewsBuffer() ) != 0 ) {
            return false;
        }

        while ( in.isWithinBounds() ) {
            Entry entry;
            if ( !entry.parse( in ) ) {
                return false;
            }
            entries.push_back( std::move( entry ) );
        }
        return true;
    }
} // namespace edNetNews
