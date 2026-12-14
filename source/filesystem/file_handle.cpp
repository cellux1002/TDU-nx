#include "shared.h"
#include "switch_dbg.h"
#include "file_handle.h"

#include "file_path_register.h"
#include "virtual_file_system.h"

FileIterator::FileIterator()
    : pVFS( nullptr ),
      ItHandle( 0 ),
      ItInfos(),
      SearchPattern( "" ),
      SearchDirectory( "" ),
      Matches() {}

bool FileIterator::findFirstMatch( const char *pPattern ) {
    // FUN_00609800
    if ( pVFS != nullptr ) {
        pVFS->findFile( this, FileIterator::eOpenMode::FIOM_Close );
    }
    pVFS = nullptr;
    ItHandle = 0;
    ItInfos = FileFindInfos();
    SearchPattern.clear();
    SearchDirectory.clear();
    Matches.clear();

    SearchPattern = pPattern;
    SwDbg( "FI::findFirstMatch [%s]\n", pPattern );
    const bool bMountedUnit =
        gFilePathRegister.resolveMountedUnit( SearchPattern );
    SwDbg( "FI: after resolveMountedUnit mounted=%d pat=[%s]\n",
           (int)bMountedUnit, SearchPattern.c_str() );
    const std::filesystem::path hostPath( SearchPattern );
    bool bAbsoluteHost = hostPath.is_absolute();
#ifdef OTDU_SWITCH
    // Horizon device paths look like "sdmc:/..." — POSIX path::is_absolute()
    // only accepts a leading '/', so treat a "unit:/" prefix as absolute here.
    if ( !bAbsoluteHost && SearchPattern.find( ':' ) != std::string::npos ) {
        bAbsoluteHost = true;
    }
#endif
    SwDbg( "FI: abs=%d mounted=%d\n", (int)bAbsoluteHost, (int)bMountedUnit );
    if ( bMountedUnit && bAbsoluteHost ) {
        SearchDirectory = hostPath.parent_path().string();
        SearchPattern = hostPath.filename().string();
        pVFS = gVirtualFileSystemRegister.find( "<PC>" );
    } else {
        pVFS = gVirtualFileSystemRegister.get( SearchDirectory, SearchPattern,
                                               false );
    }
    SwDbg( "FI: pVFS=%d dir=[%s] pat=[%s]\n", pVFS != nullptr,
           SearchDirectory.c_str(), SearchPattern.c_str() );
    if ( pVFS != nullptr ) {
        bool bVar1 =
            pVFS->findFile( this, FileIterator::eOpenMode::FIOM_FindFirst );
        SwDbg( "FI: findFile(FIOM_FindFirst)=%d\n", (int)bVar1 );
        if ( bVar1 ) {
            return true;
        }

        if ( pVFS != nullptr ) {
            pVFS->findFile( this, FileIterator::eOpenMode::FIOM_Close );
            pVFS = nullptr;
        }
    }

    return false;
}

bool FileIterator::findNextMatch() {
    // FUN_00609730
    if ( pVFS == nullptr ) {
        return false;
    }
    ItInfos = FileFindInfos();
    return pVFS->findFile( this, FileIterator::eOpenMode::FIOM_FindNext );
}

bool FileIterator::closeHandle() {
    if ( pVFS == nullptr ) {
        return false;
    }

    bool bClosedSuccessfully =
        pVFS->findFile( this, FileIterator::eOpenMode::FIOM_Close );
    pVFS = nullptr;
    return bClosedSuccessfully;
}

int32_t FileIterator::getSize() const { return ItInfos.Size; }
