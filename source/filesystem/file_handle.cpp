#include "shared.h"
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
    const bool bMountedUnit =
        gFilePathRegister.resolveMountedUnit( SearchPattern );
    const std::filesystem::path hostPath( SearchPattern );
    if ( bMountedUnit && hostPath.is_absolute() ) {
        SearchDirectory = hostPath.parent_path().string();
        SearchPattern = hostPath.filename().string();
        pVFS = gVirtualFileSystemRegister.find( "<PC>" );
    } else {
        pVFS = gVirtualFileSystemRegister.get( SearchDirectory, SearchPattern,
                                               false );
    }
    if ( pVFS != nullptr ) {
        bool bVar1 =
            pVFS->findFile( this, FileIterator::eOpenMode::FIOM_FindFirst );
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
