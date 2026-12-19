#include "shared.h"
#include "switch_dbg.h"
#include "gs_file.h"
#include "core/frame_hitch_tracker.h"

#include <filesystem>

#include <ctime>

#include <chrono>

#include "config/gs_config.h"
#include "core/frame_hitch_tracker.h"
#include "core/mutex.h"
#include "core/locale.h"
#include "file_direct_access.h"
#include "file_map.h"
#include "file_path_register.h"
#include "flash/implementation/flash_player.h"
#include "flash/modal_message_box.h"
#include "gs_dirty_disk.h"
#include "mod_installer.h"
#include "mod_manager.h"
#include "player_data/user_profile.h"
#include "system/gs_pc_options.h"
#include "tdu_instance.h"

#include "gs_boot_datas.h"

GSFile *gpFile = nullptr;

static TestDriveMutex gUnknownMutex( "FileRead" );

TestDriveMutex *gpFilemapMutex = nullptr; // TODO: Define the thread routine in
                                          // GSFile to avoid doing this crap

static constexpr const char *kCameraBinPath = "Euro/BNK/DataBase/Cameras.bin";
static constexpr uint32_t kMaxFilemapCount = 0x80;
static constexpr uint32_t kFirstPackFilemapIndex = 2;
static constexpr const char *kModsFolderPath = "opentdu_data/mods";

static constexpr const wchar_t *kSaveQueueNoName = L"NO NAME";
static constexpr uint32_t kSaveDeviceFreeSpace = 0xffffffffu; // FUN_00608570
static constexpr uint64_t kSaveQueueNoProfileHashcode = 0x33d6b4a;
static constexpr uint64_t kSaveQueueNotEnoughSpaceHashcode = 0x236d9b92;
static constexpr uint64_t kSaveQueueCorruptedFileHashcode = 0x55aff4;
static constexpr uint64_t kSaveQueueWriteFailedHashcode = 0x24063212;
static constexpr uint64_t kSaveQueueDeviceErrorHashcode = 0x36b320a;
static constexpr int32_t kSaveQueuePromptWriteFailed = 0;
static constexpr int32_t kSaveQueuePromptCorruptedFile = 1;
static constexpr int32_t kSaveQueuePromptNotEnoughSpace = 2;
static constexpr int32_t kSaveQueuePromptNoProfile = 4;
static constexpr int32_t kSaveQueuePromptDeviceError = 5;

static TestDriveThread::ThreadReturnType_t ThreadRoutine( void *in_param_1 ) {
    WorkerThreadContext *param_1 = (WorkerThreadContext *)in_param_1;

    FileDirectAccess local_c48 = {};

    do {
        param_1->pEvent->waitForEvent();
        AsyncFileOpen *pRequest = param_1->pAsyncData;

        // Copy the few FileMap fields we need under the lock, then release it
        // before the actual read: the read only touches this worker's local
        // FileDirectAccess, so multiple workers can read in parallel (holding
        // gpFilemapMutex across the read serialized every worker on one lock).
        bool bUseContext = false;
        std::string contextFilename;
        eContextSource contextSource = eContextSource::CS_None;
        {
            ScopedMutexLock filemapLock( gpFilemapMutex );
            if ( pRequest->pFilemap == nullptr ) {
                local_c48.bNeedName = true;
            } else {
                local_c48.bNeedName = pRequest->pFilemap->bNeedName;

                if ( pRequest->pFilemap->Context.bIsValid ) {
                    bUseContext = true;
                    contextFilename = pRequest->pFilemap->Context.Filename;
                    contextSource = pRequest->pFilemap->Context.Source;
                }
            }
        }

        if ( bUseContext ) {
            bool bVar3 = local_c48.openContext( 0ull, contextFilename.c_str(),
                                                contextSource );

            if ( !bVar3 ) {
                param_1->bJobDone = true;
                continue;
            }
        }

        bool bVar4 = false;
        {
            ScopedHitchTimer hitchTimer( gFrameHitchStats.AsyncReadUs,
                                         &gFrameHitchStats.AsyncReadMaxUs );
            AddHitchCount( gFrameHitchStats.NumAsyncReads );
            // gUnknownMutex is deliberately NOT taken here: the uncompressed
            // read path has no shared state (per-worker ifstream); the
            // compressed path already locks its own static inflate state
            // (DAT_00feaef8.Mutex in FileDirectAccess). Keeping it would
            // serialize every worker's read on one lock.
            if ( pRequest->bCompressed ) {
                bVar4 = local_c48.loadzCompressFileInMem(
                    pRequest->Filename.c_str(), pRequest->Size,
                    pRequest->Offset, &pRequest->pBuffer, nullptr );
            } else {
                bVar4 = local_c48.loadContentIntoMemory(
                    pRequest->Filename.c_str(), pRequest->Size,
                    pRequest->Offset, &pRequest->pBuffer, nullptr );
            }
        }

        if ( !bVar4 && pRequest->pFilemap != nullptr ) {
            gpDirtyDisk->onDataLoadFailure();
        }

        if ( bUseContext ) {
            local_c48.reset();
        }

        param_1->bJobDone = true;
    } while ( true );

    return (TestDriveThread::ThreadReturnType_t)0;
}

// Number of parallel async file-read workers. Previously this was a single
// worker, so a sector's batch of independent bank loads serialized on one
// thread (each read is several ms on SD). The Switch has 4 A57 cores shared
// with audio/render-submit/physics/instanciation, so keep the pool small.
#if defined( OTDU_SWITCH )
static constexpr int32_t kNumAsyncWorkers = 2;
#else
static constexpr int32_t kNumAsyncWorkers = 1;
#endif

GSFile::GSFile()
    : pFilemapMutex( new TestDriveMutex( "Filemap" ) ),
      initStep( 0 ),
      bFilemapActive( false ),
      bTaskInProgress( false ),
      bIsCurrentContextReady( false ),
      bDeletingInProgress( false ),
      bSaveDeviceError( false ) {
    gpFile = this;

    filemaps.resize( kMaxFilemapCount );
    for ( FileMap &filemap : filemaps ) {
        filemap.initializeCRCLUT();
    }

    gpFilemapMutex = pFilemapMutex;

    for ( int32_t i = 0; i < kNumAsyncWorkers; i++ ) {
        std::unique_ptr<WorkerThreadContext> pContext(
            new WorkerThreadContext() );
        pContext->pEvent = new TestDriveEvent();
        TestDriveThread *pThread = new TestDriveThread();
        pThread->initialize( (TestDriveThread::StartRoutine_t)ThreadRoutine,
                             pContext.get(), 0, 0 );
        workerContexts.push_back( std::move( pContext ) );
        workerThreads.push_back( pThread );
    }
}

GSFile::~GSFile() {
    // The worker threads park on their events for the lifetime of the process
    // (the original code leaked its single worker the same way); do not join
    // them here — the game has usually already exited its request loop. Leak
    // the contexts too so a still-blocked worker never touches freed memory.
    for ( std::unique_ptr<WorkerThreadContext> &pContext : workerContexts ) {
        pContext.release();
    }
    for ( FileMap &filemap : filemaps ) {
        filemap.releaseMap();
    }

    delete pFilemapMutex;
}

bool GSFile::initialize( TestDriveGameInstance * ) {
    bool bInitialized = retrieveSaveFolder();

    // OTDU_ADDITION
    const std::filesystem::path generatedAssetsFolder =
        GetGeneratedAssetsFolder();
    if ( !generatedAssetsFolder.empty() ) {
        std::error_code errorCode;
        std::filesystem::create_directories( generatedAssetsFolder, errorCode );
        gFilePathRegister.mountUnit(
            kOpenTDUFSUnit, ToNarrowHostPath( generatedAssetsFolder ) );
    }

    hardDriveVFS.initialize();
    gVirtualFileSystemRegister.registerVFS( &hardDriveVFS );

    gUserProfileRegister.deserialize();

    // std::string defaultRootPath = "<pc>";
    // std::string local_200;
    // VirtualFileSystem* peVar1 =
    // gVirtualFileSystemRegister.get(defaultRootPath, local_200, true); if
    // (peVar1 != nullptr) {
    //     gFilePathRegister.registerPath(local_200);
    //     gFilePathRegister.setDefaultPath(local_200);
    //     peVar1->setDefaultPath(local_200.c_str());
    // }

    return bInitialized;
}

void GSFile::tick( float totalTime, float deltaTime ) {
    if ( gpTestDriveInstance == nullptr ||
         !gpTestDriveInstance->hasRequestedExit() ) {
        if ( initStep == 1 ) {
            // gpFlashMessageBox->display(0x3b863c2, 3.0f, 0, nullptr, nullptr,
            // false);

            // puVar1 = (undefined4 *)&gGSDatabase.field_0x43fc;
            // do {
            //     puVar1[-1] = 0;
            //     *puVar1 = 0;
            //     puVar1 = puVar1 + 2;
            // } while ((int)puVar1 < 0x11f30bc);
            initStep = 2;
        } else if ( initStep == 2 ) {
            initStep = 0;
        }
    }

    syncAsyncWorkerThread();
    if ( gpTestDriveInstance != nullptr ) {
        gpTestDriveInstance->updateFileInstanciation();
    }
    tickSaveQueue();
}

void GSFile::terminate() { pFilemapMutex->terminate(); }

bool GSFile::loadFile( const char *pFilename,
                       void **pOutContent,
                       uint32_t *pOutContentSize ) {
    // FUN_009a5d20
    *pOutContent = (void *)0x0;
    if ( pOutContentSize != nullptr ) {
        *pOutContentSize = 0u;
    }

    FileMapEntry *pEntry = nullptr;
    FileMap *pFilemap = nullptr;
    uint32_t fileSize = 0;
    if ( !bFilemapActive ) {
        bool bVar2 = findFileOutsideFilemap( pFilename, &fileSize );
        if ( !bVar2 ) {
            return false;
        }
    } else {
        if ( !resolveFileInFilemaps( pFilename, &pEntry, &pFilemap,
                                     &fileSize ) ) {
            return false;
        }
    }

    // 0x801: reads are rounded up to 2KB sectors, plus a NUL terminator.
    void *pFileAlloc = TestDrive::Alloc( fileSize + 0x801 );
    OTDU_LOG_DEBUG( "Allocated %llu for file '%s'\n", fileSize + 0x801,
                    pFilename );
    *pOutContent = pFileAlloc;
    if ( pFileAlloc != nullptr ) {
        *(uint32_t *)*pOutContent = fileSize;

        bool bLoadedContentFromDisk =
            loadFileRaw( pFilename, pFilemap, pEntry, fileSize, pOutContent );
        if ( bLoadedContentFromDisk ) {
            uint8_t *pFileContentByte = (uint8_t *)*pOutContent;
            pFileContentByte[fileSize] = 0;
            if ( pOutContentSize != nullptr ) {
                *pOutContentSize = fileSize;
            }
            return true;
        }

        TestDrive::Free( pFileAlloc );
        *pOutContent = (void *)0x0;

        return false;
    }

    return false;
}

bool GSFile::loadBank( const char *pFilename,
                       void **pOutContent,
                       uint32_t *pOutContentSize,
                       uint32_t param_5 ) {
    // FUN_009a5a70
    if ( pOutContentSize != nullptr ) {
        *pOutContentSize = 0u;
    }

    FileMapEntry *pEntry = nullptr;
    FileMap *pFilemap = nullptr;
    uint32_t fileSize = 0;
    if ( !bFilemapActive ) {
        bool bVar2 = findFileOutsideFilemap( pFilename, &fileSize );
        if ( !bVar2 ) {
            return false;
        }
    } else {
        if ( !resolveFileInFilemaps( pFilename, &pEntry, &pFilemap,
                                     &fileSize ) ) {
            return false;
        }
    }

    if ( param_5 == 0 ) {
        OTDU_ASSERT( pOutContent && *pOutContent == nullptr );
        *pOutContent = TestDrive::Alloc( fileSize + 0x801 );
        OTDU_LOG_DEBUG( "Allocated %llu for file '%s'\n", fileSize + 0x801,
                        pFilename );
        if ( *pOutContent == nullptr ) {
            return false;
        }
    } else if ( param_5 <= fileSize + 0x801 ) {
        OTDU_LOG_ERROR( "Failed to load bank '%s': input buffer is too small "
                        "(%u bytes, needs more than %u)!\n",
                        pFilename, param_5, fileSize + 0x801 );
        return false;
    }
    OTDU_ASSERT( pOutContent && *pOutContent != nullptr );

    if ( pOutContentSize != nullptr ) {
        *pOutContentSize = fileSize;
    }

    return loadFileRaw( pFilename, pFilemap, pEntry, fileSize, pOutContent );
}

bool GSFile::loadBank( const char *pFilename,
                       void **pOutContent,
                       uint32_t *pOutContentSize,
                       void *pUserData,
                       AsyncFileOpen::CompletionCallback_t onComplete,
                       uint32_t bufferSize ) {
    // FUN_009a4d40
    if ( pOutContentSize != nullptr ) {
        *pOutContentSize = 0;
    }

    FileMapEntry *pEntry = nullptr;
    FileMap *pFilemap = nullptr;
    uint32_t fileSize = 0;
    // OTDU_ADDITION: keep the VFS lookup result (resolved host name + size) so
    // the async path does not repeat the (SD-metadata heavy) lookup below.
    std::string resolvedNameOutsideFilemap;
    bool bFoundOutsideFilemap = false;
    if ( !bFilemapActive ) {
        FileIterator it;
        if ( !it.findFirstMatch( pFilename ) ) {
            OTDU_LOG_ERROR( "Failed to open file '%s': file not found\n",
                            pFilename );
            return false;
        }
        fileSize = it.getSize();
        it.closeHandle();
        if ( fileSize == 0 ) {
            OTDU_LOG_ERROR( "Failed to open file '%s': file size is 0\n",
                            pFilename );
            return false;
        }
#ifdef OTDU_UNIX
        resolvedNameOutsideFilemap = it.ItInfos.Filename;
#else
        resolvedNameOutsideFilemap = it.SearchDirectory;
        resolvedNameOutsideFilemap += "/";
        resolvedNameOutsideFilemap += it.SearchPattern;
#endif
        bFoundOutsideFilemap = true;
    } else {
        if ( !resolveFileInFilemaps( pFilename, &pEntry, &pFilemap,
                                     &fileSize ) ) {
            return false;
        }
    }

    // Buffer: the caller supplies an external pool, otherwise allocate.
    if ( bufferSize == 0 ) {
        *pOutContent = TestDrive::Alloc( fileSize + 0x801 );
        if ( *pOutContent == nullptr ) {
            return false;
        }
    } else if ( bufferSize <= fileSize + 0x801 ) {
        OTDU_LOG_ERROR( "Failed to load bank '%s': input buffer is too small "
                        "(%u bytes, needs more than %u)!\n",
                        pFilename, bufferSize, fileSize + 0x801 );
        return false;
    }
    if ( pOutContentSize != nullptr ) {
        *pOutContentSize = fileSize;
    }

    // Resolve the real on-disk name / offset / compression (mirrors the prep in
    // loadFileRaw; the worker thread performs the actual read into pBuffer).
    std::string resolvedName;
    uint32_t offset = 0;
    bool bCompressed = false;
    if ( pFilemap == nullptr || pEntry == nullptr ) {
        if ( bFoundOutsideFilemap ) {
            resolvedName = resolvedNameOutsideFilemap;
        } else {
            FileIterator it;
            it.findFirstMatch( pFilename );
#ifdef OTDU_UNIX
            resolvedName = it.ItInfos.Filename;
#else
            resolvedName = it.SearchDirectory;
            resolvedName += "/";
            resolvedName += it.SearchPattern;
#endif
        }
    } else {
        bCompressed = pEntry->bCompressed;
        if ( !pFilemap->bUseBigFile ) {
            resolvedName = pFilemap->resolveName( pFilename, bCompressed );
        } else {
            offset = pEntry->Offset;
            resolvedName = pFilemap->FilenameBigFile;
        }
    }

    // Queue the async read.
    AsyncFileOpen *pRequest = new AsyncFileOpen();
    pRequest->Filename = resolvedName;
    pRequest->Size = ( fileSize + 0x7ffU ) & 0xfffff800;
    pRequest->Offset = offset;
    pRequest->bCompressed = bCompressed;
    pRequest->pFilemap = pFilemap;
    pRequest->pBuffer = *pOutContent;
    pRequest->pUserData = pUserData;
    pRequest->pCompletionCallback = std::move( onComplete );
    pRequest->bInUse = true;

    asyncData.insert( pRequest );
    bTaskInProgress = true;
    return true;
}

bool GSFile::RetrieveUserDataFolder( std::wstring &outFolder ) {
    // TODO: Move platform specific under system/
#if defined( OTDU_WIN32 )
    HANDLE tokenHandle = NULL;
    HANDLE ProcessHandle = GetCurrentProcess();
    OpenProcessToken( ProcessHandle, 0x200ec, &tokenHandle );

    PWSTR pSavegameFolderPath = nullptr;
    HRESULT operationResult =
        SHGetKnownFolderPath( FOLDERID_Documents, KF_FLAG_DEFAULT, tokenHandle,
                              &pSavegameFolderPath );
    if ( operationResult != S_OK ) {
        return false;
    }

    outFolder = pSavegameFolderPath;
    outFolder += L"\\Test Drive Unlimited\\";
#elif defined( OTDU_SWITCH )
    // Horizon has no $HOME; keep user data (saves, cache, generated assets)
    // next to the game data on the SD card.
    outFolder = L"sdmc:/switch/tdu-nx/Test Drive Unlimited/";
#elif defined( OTDU_UNIX )
    const char *pHomeDirectory = getenv( "HOME" );
    if ( pHomeDirectory == nullptr || *pHomeDirectory == '\0' ) {
        return false;
    }

    outFolder = Utf8ToWide( pHomeDirectory );
#ifdef OTDU_MACOS
    outFolder += L"/Library/Application Support";
#endif

    outFolder += L"/Test Drive Unlimited/";
#else
    static_assert( false, "Unimplemented" );
    return false;
#endif
    return true;
}

std::filesystem::path GSFile::GetGeneratedAssetsFolder() {
    std::wstring userDataFolder;
    if ( !RetrieveUserDataFolder( userDataFolder ) ) {
        return std::filesystem::path();
    }

    return std::filesystem::path( userDataFolder ) / "cache" / "generated";
}

std::string GSFile::ToNarrowHostPath( const std::filesystem::path &path ) {
#if defined( OTDU_WIN32 )
    const std::wstring &widePath = path.native();
    const int32_t length = WideCharToMultiByte( CP_ACP, 0, widePath.c_str(), -1,
                                                nullptr, 0, nullptr, nullptr );
    if ( length <= 0 ) {
        return std::string();
    }

    std::string narrowPath( static_cast<size_t>( length ), '\0' );
    WideCharToMultiByte( CP_ACP, 0, widePath.c_str(), -1, narrowPath.data(),
                         length, nullptr, nullptr );
    narrowPath.resize( static_cast<size_t>( length - 1 ) );
    return narrowPath;
#else
    return path.native();
#endif
}

std::wstring GSFile::ToWideHostPath( const std::filesystem::path &path ) {
#if defined( OTDU_WIN32 )
    return path.native();
#else
    return Utf8ToWide( path.c_str() );
#endif
}

bool GSFile::retrieveSaveFolder() {
    std::wstring userDataFolder;
    if ( !RetrieveUserDataFolder( userDataFolder ) ) {
        return false;
    }
    savegameFolder = userDataFolder;

    OTDU_LOG_DEBUG( "Active savegame folder: '%s'\n",
                    WideToUtf8( savegameFolder.c_str() ).c_str() );

    std::error_code errorCode;
    for ( const wchar_t *pSubFolder :
          { L"", L"savegame", L"publisher", L"marketplace" } ) {
        std::filesystem::create_directories( savegameFolder + pSubFolder,
                                             errorCode );
        if ( errorCode ) {
            OTDU_LOG_ERROR( "Failed to create save folder '%s%s': %s\n",
                            WideToUtf8( savegameFolder.c_str() ).c_str(),
                            WideToUtf8( pSubFolder ).c_str(),
                            errorCode.message().c_str() );
        }
    }

    return true;
}

bool GSFile::findFileOutsideFilemap( const char *pFilename,
                                     uint32_t *pOutFilesize ) {
    OTDU_ASSERT( pOutFilesize );

    FileIterator it;
    bool bVar2 = it.findFirstMatch( pFilename );
    if ( !bVar2 ) {
        OTDU_LOG_ERROR( "Failed to open file '%s': file not found\n",
                        pFilename );
        return false;
    }

    uint32_t fileSize = it.getSize();
    *pOutFilesize = fileSize;
    it.closeHandle();

    if ( fileSize == 0 ) {
        OTDU_LOG_ERROR( "Failed to open file '%s': file size is 0\n",
                        pFilename );
        return false;
    }

    return true;
}

bool GSFile::resolveFileInFilemaps( const char *pFilename,
                                    FileMapEntry **ppOutEntry,
                                    FileMap **ppOutFilemap,
                                    uint32_t *pOutFileSize ) {
    const bool bFound =
        findMapEntriesForFile( pFilename, ppOutEntry, ppOutFilemap );

    if ( bFound && ( *ppOutEntry )->Size != 0 ) {
        *pOutFileSize = ( *ppOutEntry )->Size;
        return true;
    }

    return findFileOutsideFilemap( pFilename, pOutFileSize );
}

bool GSFile::findMapEntriesForFile( const char *pEntryName,
                                    FileMapEntry **ppOutMapEntry,
                                    FileMap **ppOutMap ) {
    // FUN_009a4bd0
    ScopedMutexLock filemapLock( pFilemapMutex );
    *ppOutMapEntry = nullptr;
    *ppOutMap = nullptr;

    FileMap *pBestMap = nullptr;
    FileMapEntry *pBestEntry = nullptr;
    for ( int32_t filemapIndex = static_cast<int32_t>( filemaps.size() ) - 1;
          filemapIndex >= 0; filemapIndex-- ) {
        FileMap &filemap = filemaps[filemapIndex];
        if ( filemap.MapSize == 0 ) {
            continue;
        }

        FileMapEntry *pFoundEntry = nullptr;
        bool bFoundEntryInMap =
            filemap.findEntryInSet( pEntryName, &pFoundEntry );
        if ( bFoundEntryInMap ) {
            // Local packs occupy consecutive slots in mods.ini order.
            // The first local match in this reverse scan has precedence.
            if ( pBestMap != nullptr && filemap.LocalPackFirstSlot >= 0 &&
                 pBestMap->LocalPackFirstSlot > filemap.LocalPackFirstSlot ) {
                continue;
            }
            if ( pBestEntry != nullptr ) {
                if ( pBestEntry->Version < pFoundEntry->Version ) {
                    OTDU_LOG_DEBUG( "(found best revision=>%08X on map %d)",
                                    pFoundEntry->Version, filemapIndex );
                    pBestEntry = pFoundEntry;
                    pBestMap = &filemap;
                }
            } else {
                pBestEntry = pFoundEntry;
                pBestMap = &filemap;
                if ( pFoundEntry->Version != 0 ) {
                    OTDU_LOG_DEBUG( "(found revision=>%08X on map %d)",
                                    pFoundEntry->Version, filemapIndex );
                }
            }
        }
    }

    if ( pBestEntry == nullptr ) {
        *ppOutMap = nullptr;
        *ppOutMapEntry = nullptr;
        return false;
    }

    *ppOutMap = pBestMap;
    *ppOutMapEntry = pBestEntry;
    return true;
}

bool GSFile::loadFileRaw( const char *pFilename,
                          FileMap *pFilemap,
                          FileMapEntry *pEntry,
                          const uint32_t size,
                          void **ppOutContent ) {
    // FUN_009a5730
    FileDirectAccess local_c48;
    bTaskInProgress = true;

    std::string filename = "";
    uint32_t offset = 0;
    bool bCompressed = false;
    if ( pFilemap == nullptr || pEntry == nullptr ) {
        FileIterator it;
        it.findFirstMatch( pFilename );

#ifdef OTDU_UNIX
        filename = it.ItInfos.Filename;
#else
        filename = it.SearchDirectory;
        filename += "/";
        filename += it.SearchPattern;
#endif
        tmpFilename.clear();
        tmpFilename += pFilename;

        local_c48.bNeedName = true;
    } else {
        local_c48.bNeedName = pFilemap->bNeedName;
        bCompressed = pEntry->bCompressed;

        if ( !pFilemap->bUseBigFile ) {
            filename = pFilemap->resolveName( pFilename, bCompressed );
        } else {
            offset = pEntry->Offset;
            filename = pFilemap->FilenameBigFile;
        }
    }

    bool bVar1 = false;
    if ( pFilemap == nullptr || !pFilemap->Context.bIsValid ) {
        bVar1 = true;
    } else {
        bVar1 = local_c48.openContext( 0, pFilemap->Context.Filename.c_str(),
                                       pFilemap->Context.Source );
    }

    {
        ScopedHitchTimer hitchTimer( gFrameHitchStats.BlockingReadUs );
        AddHitchCount( gFrameHitchStats.NumBlockingReads );
        ScopedMutexLock unknownMutexLock( &gUnknownMutex );
        const auto readStart = std::chrono::steady_clock::now();
        if ( bVar1 ) {
            if ( bCompressed ) {
                bVar1 = local_c48.loadzCompressFileInMem(
                    filename.c_str(), size + 0x7ffU & 0xfffff800, offset,
                    ppOutContent, nullptr );
            } else {
                bVar1 = local_c48.loadContentIntoMemory(
                    filename.c_str(), size + 0x7ffU & 0xfffff800, offset,
                    ppOutContent, nullptr );
            }
        }
        const double readMs =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - readStart )
                .count();
        if ( readMs >= 30.0 ) {
            OTDU_LOG_INFO( "Blocking read %.1f ms: '%s' (size %u, "
                           "compressed %d)\n",
                           readMs, pFilename, size, (int)bCompressed );
        }
    }
    if ( !bVar1 ) {
        if ( pFilemap != nullptr ) {
            gpDirtyDisk->onDataLoadFailure();
        }
    }

    if ( pFilemap != nullptr && pFilemap->Context.bIsValid ) {
        local_c48.reset();
    }

    bTaskInProgress = false;
    return bVar1;
}

int32_t GSFile::appendMapFile( const char *pVFSName,
                               const char *pPackBigName,
                               const char *pPackMapName,
                               FileDirectAccess *pContext,
                               const int32_t maxFilemapCount,
                               const bool bReadFromVFS,
                               int32_t filemapIndex ) {
    // FUN_009a4530
    if ( filemapIndex < maxFilemapCount ) {
        while ( filemaps[filemapIndex].MapSize != 0 ) {
            filemapIndex++;
            if ( maxFilemapCount <= filemapIndex ) {
                return -1;
            }
        }
    }

    OTDU_ASSERT( filemapIndex >= 0 && filemapIndex < (int32_t)filemaps.size() );
    FileMap &filemap = filemaps[filemapIndex];

    FileDirectAccess file;
    file.bNeedName = bReadFromVFS;
    if ( pContext != nullptr ) {
        file.copyContextFrom( *pContext );
    }

    bool bMounted = false;
    if ( file.openFile( pPackMapName, true, false ) ) {
        const uint32_t mapFileSize = file.getFileSize();
        if ( mapFileSize != 0 ) {
            void *pMapMemory =
                TestDrive::AllocAligned( mapFileSize + 0x801, 0x10 );
            if ( pMapMemory != nullptr ) {
                if ( file.readFromFile( pMapMemory, mapFileSize ) ==
                     mapFileSize ) {
                    filemap.bNeedName = bReadFromVFS;

                    if ( filemap.initFromMem( pMapMemory, mapFileSize ) ) {
                        filemap.setHeaderToSkip( pVFSName );
                        bMounted = true;

                        if ( pPackBigName != nullptr ) {
                            filemap.setBigFileName( pPackBigName );
                        }
                    } else {
                        OTDU_LOG_ERROR( "Failed to mount '%s': not a valid "
                                        "MAP3/MAP4 file\n",
                                        pPackMapName );
                        TestDrive::FreeAligned( pMapMemory );
                    }
                } else {
                    OTDU_LOG_ERROR( "Failed to read '%s' (%u bytes)\n",
                                    pPackMapName, mapFileSize );
                    TestDrive::FreeAligned( pMapMemory );
                }
            }
        }
    }
    file.close();

    if ( !bFilemapActive ) {
        bFilemapActive = bMounted;
    }

    return bMounted ? filemapIndex : -1;
}

void GSFile::initCarPacks( bool bApplyContent ) {
    // FUN_009a6040
    ScopedMutexLock filemapLock( pFilemapMutex );

    for ( uint32_t i = kFirstPackFilemapIndex; i < kMaxFilemapCount; i++ ) {
        filemaps[i].releaseMap();
    }

    gpModManager->refresh();
    std::vector<ModPack> &packs = gpModManager->getPacks();

    gpModInstaller->reset();

    OTDU_LOG_INFO( "=>EnumerateContext() => %s, %zu items\n",
                   packs.empty() ? "FALSE" : "TRUE", packs.size() );

    uint32_t numMounted = 0u;
    for ( auto it = packs.rbegin(); it != packs.rend(); ++it ) {
        ModPack &pack = *it;
        OTDU_LOG_INFO( "  -Found Pack: Name:%s  Enabled:%d Conflicting:%d "
                       "Mandatory:%d\n",
                       WideToUtf8( pack.DisplayName.c_str() ).c_str(),
                       pack.bEnabled, pack.bConflicting, pack.bMandatory );

        if ( !pack.bEnabled || pack.bConflicting ) {
            OTDU_LOG_INFO( "  -Skipping '%s': %s\n",
                           WideToUtf8( pack.DisplayName.c_str() ).c_str(),
                           pack.Status.empty() ? "disabled"
                                               : pack.Status.c_str() );
            continue;
        }

        if ( !pack.bDescriptorOnly &&
             numMounted + pack.NumParts >
                 kMaxFilemapCount - kFirstPackFilemapIndex ) {
            pack.Status = "there are no filemap slots left";
            OTDU_LOG_WARN( "  -Skipping '%s': %s\n",
                           WideToUtf8( pack.DisplayName.c_str() ).c_str(),
                           pack.Status.c_str() );
            continue;
        }

        EnumerateContextItem item;
        item.bIsValid = true;
        item.StoredOnHDD = 0u;
        item.Source = eContextSource::CS_None;
        item.Filename = pack.Path;
        item.DisplayName = pack.DisplayName;

        if ( ModInstaller::HasContentDesc( item ) ) {
            const eContentDescResult descResult =
                gpModInstaller->loadContentDesc( item, bApplyContent );

            OTDU_LOG_INFO( "  -CXmlInstaller=> Content Desc is %s\n",
                           ( descResult != CDR_Invalid ) ? "VALID"
                                                         : "INVALID" );

            if ( descResult == CDR_Invalid ) {
                pack.Status = "its content descriptor is unusable";
                OTDU_LOG_ERROR( "  -Skipping pack '%s': %s\n",
                                WideToUtf8( pack.DisplayName.c_str() ).c_str(),
                                pack.Status.c_str() );
                continue;
            }

            if ( pack.bMandatory ) {
                gpModInstaller->markInjectionsMandatory( pack.DisplayName );
            } else if ( pack.Origin.bOfficial ) {
                gpModInstaller->markInjectionsOfficial( pack.DisplayName,
                                                        pack.Origin.Revision );
            }
        }

        if ( pack.bDescriptorOnly ) {
            pack.Status.clear();
            OTDU_LOG_DEBUG( "  -Loaded '%s' (content descriptor only)\n",
                            WideToUtf8( pack.DisplayName.c_str() ).c_str() );
            continue;
        }

        const std::filesystem::path packPath( pack.Path );
        std::vector<int32_t> partFilemapIndexes;
        for ( uint32_t part = 0; part < pack.NumParts; part++ ) {
            const std::string mapPath = ToNarrowHostPath(
                packPath / GetModPackPartFilename( part, ".map" ) );
            const std::string bigPath = ToNarrowHostPath(
                packPath / GetModPackPartFilename( part, ".big" ) );

            const int32_t filemapIndex = appendMapFile(
                gpConfig->getResRootPath(), bigPath.c_str(), mapPath.c_str(),
                nullptr, kMaxFilemapCount, false, kFirstPackFilemapIndex );
            if ( filemapIndex <= 0 ) {
                break;
            }

            FileMap &filemap = filemaps[filemapIndex];
            filemap.bNeedName = false;
            if ( !pack.bMandatory && !pack.Origin.bOfficial ) {
                filemap.LocalPackFirstSlot = partFilemapIndexes.empty()
                                                 ? filemapIndex
                                                 : partFilemapIndexes.front();
            }
            filemap.Context = item;
            filemap.Context.bIsValid = false;
            partFilemapIndexes.push_back( filemapIndex );
        }

        if ( partFilemapIndexes.size() != pack.NumParts ) {
            for ( const int32_t filemapIndex : partFilemapIndexes ) {
                filemaps[filemapIndex].releaseMap();
            }

            pack.Status = "its .map file(s) could not be mounted";
            OTDU_LOG_ERROR( "  -Failed to mount pack '%s'\n",
                            WideToUtf8( pack.DisplayName.c_str() ).c_str() );
            continue;
        }

        pack.bMounted = true;
        pack.FilemapIndex = partFilemapIndexes.front();
        pack.NumEntries = 0;
        for ( const int32_t filemapIndex : partFilemapIndexes ) {
            pack.NumEntries += filemaps[filemapIndex].MapSize / 0x18;
        }
        pack.Status.clear();
        numMounted += pack.NumParts;

        OTDU_LOG_DEBUG( "  -Mounted '%s' on map %d (%u part(s)): %u entries\n",
                        WideToUtf8( pack.DisplayName.c_str() ).c_str(),
                        pack.FilemapIndex, pack.NumParts, pack.NumEntries );
    }

    gpModManager->setPendingChanges( false );
}

bool GSFile::loadBootFile( const char *pFilename,
                           void **pOutContent,
                           uint32_t *pOutContentSize ) {
    bool bVar2 = false;
    if ( gpConfig->bSearchInBootFirst ) {
        // Boot Data bank lookup first?
        *pOutContent = gpBootDatas->findInCache( pFilename, pOutContentSize );
        bVar2 = ( *pOutContent != nullptr );

        if ( !bVar2 ) {
            bVar2 = loadBank( pFilename, pOutContent, pOutContentSize, 0 );
            if ( !bVar2 ) {
                return false;
            }
        }
    } else {
        bVar2 = loadBank( pFilename, pOutContent, pOutContentSize, 0 );
        if ( !bVar2 ) {
            *pOutContent =
                gpBootDatas->findInCache( pFilename, pOutContentSize );
            bVar2 = ( *pOutContent != nullptr );
            if ( !bVar2 ) {
                return false;
            }
        }
    }

    return true;
}

std::wstring GSFile::getSaveLocation( eContextSource source ) {
    // FUN_00607680
    std::wstring saveLocation = getSaveFolder();

    switch ( source ) {
    case eContextSource::CS_Publisher:
        saveLocation += L"publisher";
        break;
    case eContextSource::CS_Marketplace:
        saveLocation += L"marketplace";
        break;
    case eContextSource::CS_Savegame:
        saveLocation += L"savegame";
        break;
    case eContextSource::CS_None:
        break;
    default:
        return std::wstring();
    }

    return saveLocation;
}

bool GSFile::deleteProfileSaveFolder( const uint64_t profileHashcode,
                                      const eContextSource source ) {
    // FUN_006085a0
    std::wstring saveLocation = getSaveLocation( source );
    if ( saveLocation.empty() ) {
        return false;
    }

    const std::string profileName =
        gUserProfileRegister.getProfileName( profileHashcode );
    if ( profileName.empty() ) {
        return false;
    }

    std::filesystem::path folderPath( saveLocation );
    folderPath /= std::filesystem::path( profileName );

    std::error_code errorCode;
    std::filesystem::remove_all( folderPath, errorCode );

    return !errorCode;
}

bool GSFile::hasPendingAsyncRequests() {
    for ( const std::unique_ptr<WorkerThreadContext> &pContext :
          workerContexts ) {
        if ( pContext->bRunning ) {
            return true;
        }
    }
    for ( AsyncFileOpen *pRequest : asyncData ) {
        if ( pRequest->bInUse && !pRequest->bCanceled ) {
            return true;
        }
    }
    return false;
}

bool GSFile::isAsyncDeviceBusy() {
    for ( const std::unique_ptr<WorkerThreadContext> &pContext :
          workerContexts ) {
        if ( pContext->bRunning ) {
            return true;
        }
    }
    return false;
}

bool GSFile::cancelAsyncRequest( void *pUserData ) {
    // FUN_009a2a90
    for ( AsyncFileOpen *pRequest : asyncData ) {
        if ( !pRequest->bInUse || pRequest->pUserData != pUserData ) {
            continue;
        }

        pRequest->bCanceled = true;
        for ( const std::unique_ptr<WorkerThreadContext> &pContext :
              workerContexts ) {
            if ( pContext->bRunning && pContext->pAsyncData == pRequest ) {
                return false;
            }
        }

        asyncData.erase( pRequest );
        delete pRequest;
        return true;
    }
    return true;
}

void GSFile::flushPendingAsync() {
    ScopedHitchTrace traceFlush( "flushPendingAsync", 2.0 );
    ScopedHitchTimer hitchTimer( gFrameHitchStats.FileFlushUs );
    while ( hasPendingAsyncRequests() ) {
        syncAsyncWorkerThread();
        ThreadYield();
    }

    gpTestDriveInstance->flushPendingFileInstanciation( false );
}

bool GSFile::isUsingFilemap() const {
    ScopedMutexLock filemapLock( pFilemapMutex );

    for ( const FileMap &filemap : filemaps ) {
        if ( filemap.MapSize != 0 ) {
            return true;
        }
    }

    return false;
}

bool GSFile::fileExists( const char *pFilename ) {
    // FUN_009a4fe0
    SwDbg( "GSFile::fileExists [%s] bFilemapActive=%d\n", pFilename,
           (int)bFilemapActive );
    if ( bFilemapActive ) {
        FileMapEntry *local_628 = nullptr;
        FileMap *local_624 = nullptr;

        bool bVar3 = findMapEntriesForFile( pFilename, &local_628, &local_624 );
        if ( bVar3 ) {
            return true;
        }

        const char *pcVar4 = gpConfig->getResRootPath();
        int32_t iVar5 = strcmp( pcVar4, pFilename );
        if ( iVar5 == 0 ) {
            return false;
        }
    }

    FileIterator local_620;
    bool bVar2 = local_620.findFirstMatch( pFilename );
    SwDbg( "GSFile::fileExists [%s] -> findFirstMatch=%d\n", pFilename,
           (int)bVar2 );
    return bVar2;
}

bool GSFile::SaveFile( const char *pFilename,
                       const void *pContent,
                       uint32_t contentSize ) {
    // FUN_009a2af0
    if ( pFilename == nullptr || pContent == nullptr ) {
        return false;
    }

    std::error_code errorCode;
    const std::filesystem::path filePath( pFilename );
    if ( filePath.has_parent_path() ) {
        std::filesystem::create_directories( filePath.parent_path(),
                                             errorCode );
    }

    std::ofstream stream( filePath, std::ofstream::out | std::ofstream::binary |
                                        std::ofstream::trunc );
    if ( !stream.is_open() ) {
        OTDU_LOG_ERROR( "Failed to open '%s' for writing\n", pFilename );
        return false;
    }

    stream.write( (const char *)pContent, (std::streamsize)contentSize );
    const bool bSuccess = stream.good();
    stream.close();

    if ( !bSuccess ) {
        OTDU_LOG_ERROR( "Failed to write %u bytes to '%s'\n", contentSize,
                        pFilename );
    }

    return bSuccess;
}

bool GSFile::pushSaveRequest( const char *pContextName,
                              const char *pFilename,
                              const wchar_t *pDisplayName,
                              void *pContent,
                              uint32_t contentSize,
                              const bool bReleaseContent ) {
    // FUN_009a26d0
    auto releaseContent = [&]() {
        if ( bReleaseContent && pContent != nullptr ) {
            TestDrive::FreeAligned( pContent );
        }
    };
    auto rejectQuery = [&]() {
        saveQueue.pContextName[0] = '\0';
        wcscpy( saveQueue.pDisplayName, kSaveQueueNoName );
        releaseContent();
        return false;
    };

    ScopedMutexLock lock( saveQueue.pMutex );
    if ( strcmp( pContextName, saveQueue.pContextName ) != 0 &&
         saveQueue.pContextName[0] != '\0' ) {
        return rejectQuery();
    }

    strcpy( saveQueue.pContextName, pContextName );
    wcscpy( saveQueue.pDisplayName, pDisplayName );
    for ( const SaveQueue::FileToSave &file : saveQueue.pFilesToSave ) {
        if ( file.pContent == nullptr &&
             strcmp( file.pFilename, pFilename ) == 0 ) {
            return rejectQuery();
        }
    }

    saveQueue.LastError = SQE_None;
    saveQueue.pLastCorruptContext[0] = '\0';
    for ( SaveQueue::FileToSave &file : saveQueue.pFilesToSave ) {
        if ( file.pContent == nullptr ) {
            file.pContent = pContent;
            file.ContentSize = contentSize;
            strcpy( file.pFilename, pFilename );
            file.bReleaseContent = bReleaseContent;
            return true;
        }
    }

    releaseContent();
    return false;
}

bool GSFile::deleteFile( const char *pContextName,
                         const char *pFilename,
                         const wchar_t * /*pDisplayName*/ ) {
    // FUN_009a3490
    if ( strcmp( pContextName, "CURRENT" ) == 0 ) {
        if ( !bIsCurrentContextReady ) {
            return false;
        }
        return currentContextDirectAccess.deleteFileInContext( pFilename );
    }

    FileDirectAccess fileAccess;
    fileAccess.bNeedName = false;
    if ( !fileAccess.openContext(
             gUserProfileRegister.getActiveProfileHashcode(), pContextName,
             eContextSource::CS_Savegame ) ) {
        return false;
    }

    const bool bDeleted = fileAccess.deleteFileInContext( pFilename );
    fileAccess.reset();
    return bDeleted;
}

bool GSFile::writeFileInContext( const char *pContextName,
                                 const char *pFilename,
                                 const void *pContent,
                                 uint32_t contentSize ) {
    // FUN_009a3870
    if ( strcmp( pContextName, "CURRENT" ) == 0 ) {
        if ( !bIsCurrentContextReady ||
             !currentContextDirectAccess.openFile( pFilename, false, true ) ) {
            return false;
        }
        const bool bWritten = currentContextDirectAccess.writeToFile(
                                  pContent, contentSize ) == contentSize;
        currentContextDirectAccess.close();
        return bWritten;
    }

    FileDirectAccess fileAccess;
    fileAccess.bNeedName = false;
    if ( !fileAccess.openContext(
             gUserProfileRegister.getActiveProfileHashcode(), pContextName,
             eContextSource::CS_Savegame ) ) {
        return false;
    }

    bool bWritten = false;
    if ( fileAccess.openFile( pFilename, false, true ) ) {
        bWritten =
            fileAccess.writeToFile( pContent, contentSize ) == contentSize;
        fileAccess.close();
    }

    fileAccess.reset();
    return bWritten;
}

static void OnSaveQueuePromptAnswer( ePopupAnswer answer,
                                     void *pUserData,
                                     int32_t promptCode ) {
    // FUN_009a4510
    if ( pUserData == nullptr ) {
        return;
    }

    // FUN_009a4490
    SaveQueue *pQueue = static_cast<SaveQueue *>( pUserData );
    ScopedMutexLock lock( pQueue->pMutex );
    pQueue->bErrorDisplayed = false;
    if ( promptCode == kSaveQueuePromptCorruptedFile ) {
        if ( answer == ePopupAnswer::PA_Accept ) {
            pQueue->LastError = SQE_None;
        } else if ( answer == ePopupAnswer::PA_Cancel ) {
            pQueue->clear();
        }
        pQueue->pLastCorruptContext[0] = '\0';
    } else if ( promptCode == kSaveQueuePromptDeviceError ) {
        pQueue->LastError = SQE_None;
    }
}

void GSFile::displaySaveQueuePrompt( const bool bHasCancel,
                                     const uint64_t messageHashcode,
                                     const int32_t messageDatabaseIndex,
                                     const int32_t promptCode ) {
    TestDrive::DisplayModalPrompt(
        bHasCancel, messageHashcode, messageDatabaseIndex,
        &OnSaveQueuePromptAnswer, nullptr, &saveQueue, promptCode, nullptr,
        true, false, MPT_Warning, gpFlashMessageBox );
}

void GSFile::tickSaveQueue() {
    // FUN_009a5090
    ScopedMutexLock lock( saveQueue.pMutex );
    if ( bSaveDeviceError ) {
        FlashPlayer *pMessageBoxPlayer = gpFlashMessageBox->getFlashPlayer();
        if ( !saveQueue.bErrorDisplayed &&
             gpFlashMessageBox->getNumOpenMsgBox() == 0 &&
             !gpFlashMessageBox->getUnknownFlag() &&
             pMessageBoxPlayer != nullptr &&
             pMessageBoxPlayer->spriteExists( "/avert" ) &&
             gpFlashMessageBox->getDisplayState() ==
                 ModalMessageBox::MMBDS_Closed &&
             !gpPCOptions->isMainMenuOpened() ) {
            displaySaveQueuePrompt( false, kSaveQueueDeviceErrorHashcode, 0,
                                    kSaveQueuePromptDeviceError );
            saveQueue.bErrorDisplayed = true;
            bSaveDeviceError = false;
        }
        return;
    }

    if ( saveQueue.getNumPendingFiles() == 0 || saveQueue.bDelay ) {
        return;
    }

    if ( saveQueue.LastError == SQE_CorruptedFile ||
         saveQueue.LastError == SQE_Blocked ) {
        return;
    }

    uint32_t totalSize = 0;
    for ( const SaveQueue::FileToSave &file : saveQueue.pFilesToSave ) {
        if ( file.pContent != nullptr ) {
            totalSize += file.ContentSize;
        }
    }
    if ( totalSize == 0 ) {
        return;
    }

    if ( kSaveDeviceFreeSpace < totalSize ) {
        if ( saveQueue.bErrorDisplayed ) {
            return;
        }

        if ( gUserProfileRegister.getActiveProfileHashcode() == 0 ) {
            saveQueue.LastError = SQE_NoProfile;
            saveQueue.pLastCorruptContext[0] = '\0';
            displaySaveQueuePrompt( false, kSaveQueueNoProfileHashcode, 0,
                                    kSaveQueuePromptNoProfile );
        } else {
            saveQueue.LastError = SQE_NotEnoughSpace;
            saveQueue.pLastCorruptContext[0] = '\0';
            displaySaveQueuePrompt( false, kSaveQueueNotEnoughSpaceHashcode, 0,
                                    kSaveQueuePromptNotEnoughSpace );
        }
        saveQueue.bErrorDisplayed = true;
        saveQueue.clear();
    } else {
        const bool bContextOpened = openContextAsCurrent(
            saveQueue.pContextName, saveQueue.pDisplayName, true );
        for ( SaveQueue::FileToSave &file : saveQueue.pFilesToSave ) {
            if ( file.pContent == nullptr ) {
                continue;
            }

            const bool bWritten =
                bContextOpened &&
                writeFileInContext( "CURRENT", file.pFilename, file.pContent,
                                    file.ContentSize );
            if ( !bWritten && !saveQueue.bErrorDisplayed ) {
                saveQueue.LastError = SQE_WriteFailed;
                saveQueue.pLastCorruptContext[0] = '\0';
                saveQueue.bErrorDisplayed = true;
                if ( ensureContext( saveQueue.pContextName,
                                    saveQueue.pDisplayName ) == CST_Error ) {
                    strcpy( saveQueue.pLastCorruptContext,
                            saveQueue.pContextName );
                    saveQueue.LastError = SQE_CorruptedFile;
                    displaySaveQueuePrompt(
                        true, kSaveQueueCorruptedFileHashcode, 0xb,
                        kSaveQueuePromptCorruptedFile );
                } else {
                    displaySaveQueuePrompt( false,
                                            kSaveQueueWriteFailedHashcode, 0,
                                            kSaveQueuePromptWriteFailed );
                }
            }

            if ( saveQueue.LastError != SQE_CorruptedFile ) {
                if ( file.bReleaseContent ) {
                    TestDrive::FreeAligned( file.pContent );
                }
                file.pContent = nullptr;
                file.ContentSize = 0;
                file.pFilename[0] = '\0';
                file.bReleaseContent = false;
            }

            if ( !saveQueue.bErrorDisplayed ) {
                saveQueue.pLastCorruptContext[0] = '\0';
                saveQueue.LastError = SQE_Success;
            }
        }

        if ( bContextOpened ) {
            closeCurrentContext();
        }
        if ( saveQueue.LastError == SQE_CorruptedFile ) {
            return;
        }
    }

    saveQueue.pContextName[0] = '\0';
    wcscpy( saveQueue.pDisplayName, kSaveQueueNoName );
}

bool GSFile::openContextAsCurrent( const char *pContextName,
                                   const wchar_t * /*pDisplayName*/,
                                   const bool /*bCreateIfMissing*/ ) {
    // FUN_009a41b0
    if ( bIsCurrentContextReady || pContextName == nullptr ||
         strcmp( pContextName, "CURRENT" ) == 0 ) {
        return false;
    }

    currentContextDirectAccess.bNeedName = false;
    if ( !currentContextDirectAccess.openContext(
             gUserProfileRegister.getActiveProfileHashcode(), pContextName,
             eContextSource::CS_Savegame ) ) {
        return false;
    }

    bIsCurrentContextReady = true;
    return true;
}

void GSFile::closeCurrentContext() {
    if ( !bIsCurrentContextReady ) {
        return;
    }

    currentContextDirectAccess.reset();
    bIsCurrentContextReady = false;
}

eContextState GSFile::ensureContext( const char *pContextName,
                                     const wchar_t *pDisplayName ) {
    // FUN_009a4250
    const uint64_t profileHashcode =
        gUserProfileRegister.getActiveProfileHashcode();

    FileDirectAccess fileAccess;
    fileAccess.bNeedName = false;

    EnumerateContextItem items[16] = {};
    uint32_t numItems = 0u;
    fileAccess.enumerateContext(
        profileHashcode, eContextSource::CS_Savegame, pContextName, nullptr,
        (uint32_t)std::size( items ), items, &numItems );
    if ( numItems == 0u ) {
        return CST_Empty;
    }

    if ( !fileAccess.openContext( profileHashcode, pContextName,
                                  eContextSource::CS_Savegame ) ) {
        return CST_Error;
    }

    OTDU_LOG_DEBUG( "Save context '%s' ('%s') is ready\n", pContextName,
                    WideToUtf8( pDisplayName ).c_str() );

    fileAccess.reset();
    return CST_Ready;
}

bool GSFile::visitContextFiles(
    const char *pContextName,
    const char *pPattern,
    const std::function<
        bool( FileDirectAccess &, const std::string &, int32_t )> &visitor ) {
    const bool bUseCurrentContext = ( pContextName != nullptr ) &&
                                    ( strcmp( pContextName, "CURRENT" ) == 0 );
    if ( bUseCurrentContext && !bIsCurrentContextReady ) {
        return false;
    }

    FileDirectAccess localAccess;
    FileDirectAccess *pFileAccess = &currentContextDirectAccess;

    if ( !bUseCurrentContext ) {
        localAccess.bNeedName = false;
        if ( !localAccess.openContext(
                 gUserProfileRegister.getActiveProfileHashcode(), pContextName,
                 eContextSource::CS_Savegame ) ) {
            return false;
        }
        pFileAccess = &localAccess;
    }

    std::string filename;
    int32_t index = 0;
    bool bFound = pFileAccess->findFirstFile( pPattern, filename );
    while ( bFound ) {
        if ( !visitor( *pFileAccess, filename, index ) ) {
            break;
        }
        index++;
        bFound = pFileAccess->findNextFile( filename );
    }
    pFileAccess->findClose();

    if ( !bUseCurrentContext ) {
        localAccess.reset();
    }

    return true;
}

int32_t GSFile::countFilesInContext( const char *pContextName,
                                     const char *pPattern ) {
    // FUN_009a3740
    int32_t numFiles = 0;
    visitContextFiles(
        pContextName, pPattern,
        [&numFiles]( FileDirectAccess &, const std::string &, int32_t ) {
            numFiles++;
            return true;
        } );
    return numFiles;
}

bool GSFile::getFileNameInContext( const char *pContextName,
                                   const char *pPattern,
                                   const int32_t index,
                                   char *pOutFilename,
                                   const size_t outFilenameSize ) {
    // FUN_009a2f30
    if ( pOutFilename == nullptr || outFilenameSize == 0u ) {
        return false;
    }
    pOutFilename[0] = '\0';

    bool bFound = false;
    visitContextFiles( pContextName, pPattern,
                       [&]( FileDirectAccess &, const std::string &filename,
                            int32_t fileIndex ) {
                           if ( fileIndex != index ) {
                               return true;
                           }
                           snprintf( pOutFilename, outFilenameSize, "%s",
                                     filename.c_str() );
                           bFound = true;
                           return false;
                       } );
    return bFound;
}

bool GSFile::getFileInfoInContext( const char *pContextName,
                                   const char *pPattern,
                                   const int32_t index,
                                   char *pOutFilename,
                                   const size_t outFilenameSize,
                                   ContextFileDate *pOutDate ) {
    // FUN_009a2e90
    if ( pOutFilename == nullptr || outFilenameSize == 0u ) {
        return false;
    }
    pOutFilename[0] = '\0';
    *pOutDate = {};

    bool bFound = false;
    visitContextFiles(
        pContextName, pPattern,
        [&]( FileDirectAccess &fileAccess, const std::string &filename,
             int32_t fileIndex ) {
            if ( fileIndex != index ) {
                return true;
            }
            snprintf( pOutFilename, outFilenameSize, "%s", filename.c_str() );

            std::error_code error;
            const auto fileTime = std::filesystem::last_write_time(
                std::filesystem::path( fileAccess.FolderName ) / filename,
                error );
            if ( !error ) {
                const std::time_t writeTime =
                    std::chrono::system_clock::to_time_t(
                        std::chrono::time_point_cast<
                            std::chrono::system_clock::duration>(
                            fileTime -
                            std::filesystem::file_time_type::clock::now() +
                            std::chrono::system_clock::now() ) );
                const std::tm *pTime = std::localtime( &writeTime );
                if ( pTime != nullptr ) {
                    pOutDate->Year = uint16_t( pTime->tm_year + 1900 );
                    pOutDate->Month = uint8_t( pTime->tm_mon + 1 );
                    pOutDate->Day = uint8_t( pTime->tm_mday );
                }
            }
            bFound = true;
            return false;
        } );
    return bFound;
}

bool GSFile::deleteFileInContext( const char *pContextName,
                                  const char *pPattern,
                                  const int32_t index ) {
    // FUN_009a35a0
    bool bDeleted = false;
    visitContextFiles( pContextName, pPattern,
                       [&]( FileDirectAccess &fileAccess,
                            const std::string &filename, int32_t fileIndex ) {
                           if ( fileIndex != index ) {
                               return true;
                           }
                           fileAccess.findClose();
                           bDeleted = fileAccess.deleteFileInContext(
                               filename.c_str() );
                           return false;
                       } );
    return bDeleted;
}

bool GSFile::loadFileFromContext( const char *pContextName,
                                  const char *pFilename,
                                  void *pOutBuffer,
                                  const uint32_t bufferSize,
                                  uint32_t *pOutContentSize ) {
    // FUN_009a39c0
    if ( pOutContentSize != nullptr ) {
        *pOutContentSize = 0u;
    }

    const bool bUseCurrentContext = ( pContextName != nullptr ) &&
                                    ( strcmp( pContextName, "CURRENT" ) == 0 );
    if ( bUseCurrentContext ) {
        if ( !bIsCurrentContextReady ) {
            return false;
        }

        if ( !currentContextDirectAccess.openFile( pFilename, true, false ) ) {
            return false;
        }

        const uint32_t numBytesRead =
            currentContextDirectAccess.readFromFile( pOutBuffer, bufferSize );
        currentContextDirectAccess.close();

        if ( pOutContentSize != nullptr ) {
            *pOutContentSize = numBytesRead;
        }
        return numBytesRead != 0u;
    }

    FileDirectAccess fileAccess;
    fileAccess.bNeedName = false;

    if ( !fileAccess.openContext(
             gUserProfileRegister.getActiveProfileHashcode(), pContextName,
             eContextSource::CS_Savegame ) ) {
        return false;
    }

    bool bSuccess = false;
    if ( fileAccess.openFile( pFilename, true, false ) ) {
        const uint32_t numBytesRead =
            fileAccess.readFromFile( pOutBuffer, bufferSize );
        fileAccess.close();

        if ( pOutContentSize != nullptr ) {
            *pOutContentSize = numBytesRead;
        }
        bSuccess = numBytesRead != 0u;
    }

    fileAccess.reset();
    return bSuccess;
}

bool GSFile::loadFileFromContext( const char *pContextName,
                                  const char *pFilename,
                                  void **ppOutContent,
                                  uint32_t *pOutContentSize ) {
    // FUN_009a3b40
    *ppOutContent = nullptr;
    *pOutContentSize = 0u;

    const bool bUseCurrentContext = ( pContextName != nullptr ) &&
                                    ( strcmp( pContextName, "CURRENT" ) == 0 );
    if ( bUseCurrentContext && !bIsCurrentContextReady ) {
        return false;
    }

    FileDirectAccess localAccess;
    FileDirectAccess *pFileAccess = &currentContextDirectAccess;

    if ( !bUseCurrentContext ) {
        localAccess.bNeedName = false;
        if ( !localAccess.openContext(
                 gUserProfileRegister.getActiveProfileHashcode(), pContextName,
                 eContextSource::CS_Savegame ) ) {
            return false;
        }
        pFileAccess = &localAccess;
    }

    bool bSuccess = false;
    if ( pFileAccess->openFile( pFilename, true, false ) ) {
        const uint32_t fileSize = pFileAccess->getFileSize();

        *ppOutContent = TestDrive::Alloc( std::max( fileSize, 1u ) );
        *pOutContentSize = fileSize;

        if ( *ppOutContent != nullptr ) {
            bSuccess = pFileAccess->readFromFile( *ppOutContent, fileSize ) ==
                       fileSize;
        }

        pFileAccess->close();
    }

    if ( !bUseCurrentContext ) {
        localAccess.reset();
    }

    return bSuccess;
}

void GSFile::syncAsyncWorkerThread() {
    // Phase 1: reap completed jobs (each callback runs on the main thread, as
    // before). A worker is free once we collect its result.
    for ( std::unique_ptr<WorkerThreadContext> &pContext :
          workerContexts ) {
        if ( !pContext->bRunning || !pContext->bJobDone ) {
            continue;
        }
        AsyncFileOpen *pDone = pContext->pAsyncData;
        pContext->bRunning = false;
        pContext->bJobDone = false;

        if ( pDone != nullptr ) {
            pDone->bDispatched = false;

            // Acquire-release pairing with the worker's filemap unlock so the
            // loaded buffer is fully visible before the callback parses it (the
            // original ran on x86; this matters on weak memory models).
            pFilemapMutex->lock();
            pFilemapMutex->unlock();

            if ( !pDone->bCanceled && pDone->pCompletionCallback != nullptr ) {
                pDone->pCompletionCallback( 4, 1 );
            }
            pDone->bInUse = false;
            asyncData.erase( pDone );
            pContext->pAsyncData = nullptr;
            delete pDone;
        }
        bTaskInProgress = hasPendingAsyncRequests();
    }

    // Phase 2: hand queued requests to idle workers.
    for ( std::unique_ptr<WorkerThreadContext> &pContext :
          workerContexts ) {
        if ( pContext->bRunning ) {
            continue;
        }

        AsyncFileOpen *pNext = nullptr;
        for ( AsyncFileOpen *pRequest : asyncData ) {
            if ( pRequest->bInUse && !pRequest->bCanceled &&
                 !pRequest->bDispatched ) {
                pNext = pRequest;
                break;
            }
        }

        if ( pNext == nullptr ) {
            break;
        }

        pNext->bDispatched = true;
        pContext->bRunning = true;
        pContext->bJobDone = false;
        pContext->pAsyncData = pNext;
        pContext->pEvent->reset(); // wake the worker (semaphore post)
    }
}

AsyncFileOpen::AsyncFileOpen()
    : Handle(),
      Filename( "" ),
      pUserData( nullptr ),
      pBuffer( nullptr ),
      pCompletionCallback( nullptr ),
      Size( 0 ),
      Offset( 0 ),
      bInUse( false ),
      bCanceled( false ),
      bCompressed( false ),
      bHighPriority( false ),
      bDispatched( false ),
      pFilemap( nullptr ) {}

SaveQueue::SaveQueue()
    : pContextName(),
      pFilesToSave(),
      LastError( SQE_None ),
      pLastCorruptContext(),
      pMutex( new TestDriveMutex() ),
      bErrorDisplayed( false ),
      bDelay( false ) {
    wcscpy( pDisplayName, kSaveQueueNoName );
}

SaveQueue::~SaveQueue() {
    clear();
    delete pMutex;
}

void SaveQueue::clear() {
    // FUN_009a2670
    for ( FileToSave &file : pFilesToSave ) {
        if ( file.pContent == nullptr ) {
            continue;
        }
        if ( file.bReleaseContent ) {
            TestDrive::FreeAligned( file.pContent );
        }
        file.pContent = nullptr;
        file.ContentSize = 0;
        file.pFilename[0] = '\0';
        file.bReleaseContent = false;
    }
}

uint32_t SaveQueue::getNumPendingFiles() const {
    uint32_t numPending = 0;
    for ( const FileToSave &file : pFilesToSave ) {
        if ( file.pContent != nullptr ) {
            numPending++;
        }
    }
    return numPending;
}
