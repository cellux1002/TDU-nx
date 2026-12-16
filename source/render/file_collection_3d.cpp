#include "shared.h"
#include "file_collection_3d.h"

#include "core/mutex.h"
#include "core/frame_hitch_tracker.h"
#include "switch/spawn_profiler.h"

static TestDriveMutex gCollectionMutex( "FileCollection3D" );

HiearchyNode *FileCollection3D::instantiate( uint64_t objectHashcode ) {
    // FUN_0050ad00
    ScopedMutexLock lock( &gCollectionMutex );
    ScopedHitchTrace traceInstantiate( "fc3d.instantiate", 2.0 );
    Render3DD *local_4 = nullptr;
    RenderFile::Section *peVar1 = findNode( objectHashcode, &local_4 );
    if ( peVar1 != nullptr ) {
        HiearchyNode *peVar2 = instantiate( local_4, peVar1 );
        return peVar2;
    }

    return nullptr;
}

HiearchyNode *
FileCollection3D::instantiate( Render3DD *p3DD,
                               RenderFile::Section *pHierSection ) {
    // FUN_0050ab40
    HiearchyNodeEntry *local_404c[kMaxNumChildren];
    HiearchyNode *local_2050[kMaxNumChildren];

#ifdef OTDU_DEVBUILD
    memset( local_404c, 0, sizeof( HiearchyNodeEntry * ) * kMaxNumChildren );
    memset( local_2050, 0, sizeof( HiearchyNode * ) * kMaxNumChildren );
#endif

    ScopedHitchTrace traceInstantiate( "fc3d.hierinstantiate", 2.0 );
    HiearchyNodeEntry *iVar9 = (HiearchyNodeEntry *)( pHierSection + 1 );
    local_404c[0] = iVar9;
    local_2050[0] = instantiate( p3DD, iVar9 );

    int32_t iVar6 = 0;
    RenderFile::Section *iVar8 =
        (RenderFile::Section *)( (uint8_t *)pHierSection + pHierSection->Size );

    if ( iVar9->NumChildren != 0 ) {
        int32_t iVar7 = 0;
        HiearchyNode *iVar5 = local_2050[0];
        do {
            HiearchyNodeEntry *pNode = (HiearchyNodeEntry *)( iVar8 + 1 );
            HiearchyNode *iVar1 = instantiate( p3DD, pNode );

            RenderFile::Section *iVar3Section = pNode->pParent;
            HiearchyNodeEntry *iVar3 =
                (HiearchyNodeEntry *)( iVar3Section + 1 );

            int32_t iVar4 = 0;
            if ( iVar3 != iVar9 ) {
                HiearchyNodeEntry **piVar2 = local_404c;
                do {
                    piVar2 = piVar2 + 1;
                    iVar4 = iVar4 + 1;
                } while ( iVar3 != *piVar2 );
            }

            iVar1->pPrevious = iVar5;
            iVar1->pParent = local_2050[iVar4];
            iVar5->pNext = iVar1;

            if ( pNode->NumChildren != 0 ) {
                local_404c[iVar7 + 1] = pNode;
                local_2050[iVar7 + 1] = iVar1;

                iVar7 = iVar7 + 1;
                iVar9 = local_404c[0];
            }
            iVar6 = iVar6 + 1;
            iVar8 = (RenderFile::Section *)( (uint8_t *)iVar8 + iVar8->Size );
            iVar5 = iVar1;
        } while ( iVar6 < local_404c[0]->NumChildren );
    }

    return local_2050[0];
}

HiearchyNode *FileCollection3D::instantiate( Render3DD *p3DD,
                                             HiearchyNodeEntry *pNode ) {
    // FUN_0050aae0
    ScopedMutexLock lock( &gCollectionMutex );
#if defined( OTDU_SWITCH )
    SPAWN_PROFILE_NODE();
    SpawnProfilerSnapshot &spawnSnap = SpawnProfilerCurrent().snap;
#endif
    HiearchyNode *peVar2;
#if defined( OTDU_SWITCH )
    {
        SPAWN_PROFILE_TIMER( spawnSnap.allocUs, spawnSnap.allocMaxUs,
                             spawnSnap.allocCalls );
        peVar2 = gHiearchyNodeAllocator.allocate( 1 );
    }
#else
    peVar2 = gHiearchyNodeAllocator.allocate( 1 );
#endif
    peVar2->collectionLink.attach( HiearchyNodes, peVar2 );

    RenderFile::Section *peVar1 = pNode->pInstance;
    ScopedHitchTrace traceFindHash( "fc3d.findinsthash", 2.0 );
    uint64_t uVar3 = p3DD->findInstanceHashcode( peVar1 );

    Instance *this_00;
#if defined( OTDU_SWITCH )
    {
        SPAWN_PROFILE_TIMER( spawnSnap.allocUs, spawnSnap.allocMaxUs,
                             spawnSnap.allocCalls );
        this_00 = gInstanceAllocator.allocate( 1 );
    }
#else
    this_00 = gInstanceAllocator.allocate( 1 );
#endif
    this_00->collectionLink.attach( Instances, this_00 );

    InstanceEntry *pInstanceEntry = (InstanceEntry *)( peVar1 + 1 );
#if defined( OTDU_SWITCH )
    {
        SPAWN_PROFILE_TIMER( spawnSnap.initUs, spawnSnap.initMaxUs,
                             spawnSnap.initCalls );
        this_00->initialize( pInstanceEntry, uVar3 );
    }
#else
    this_00->initialize( pInstanceEntry, uVar3 );
#endif
    peVar2->bindInstance( pNode, this_00 );

    return peVar2;
}

Instance *FileCollection3D::instantiate( InstanceEntry *param_1,
                                         uint64_t param_2 ) {
    // FUN_0050a7f0
    ScopedMutexLock lock( &gCollectionMutex );
    Instance *this_00 = gInstanceAllocator.allocate( 1 );
    this_00->collectionLink.attach( Instances, this_00 );
    this_00->initialize( param_1, param_2 );
    return this_00;
}

Instance *FileCollection3D::findAndInstantiate( uint64_t param_2 ) {
    // FUN_0050aa90
    ScopedMutexLock lock( &gCollectionMutex );
    Render3DD *p3DD = nullptr;

    RenderFile::Section *peVar2 = findInstance( param_2, &p3DD );
    if ( peVar2 != nullptr ) {
        Instance *this_00 = gInstanceAllocator.allocate( 1 );
        this_00->collectionLink.attach( Instances, this_00 );
        this_00->initialize( (InstanceEntry *)( peVar2 + 1 ), param_2 );
        return this_00;
    }

    return nullptr;
}

template <typename T>
static inline void UnlinkFromCollection( std::list<T *> &param_1, T *param_2 ) {
    if ( param_2->collectionLink.detach( param_1 ) ) {
        return;
    }

    OTDU_LOG_ERROR( "Entry %p was uninstantiated from a collection it does not "
                    "belong to!\n",
                    (void *)param_2 );
    param_1.remove( param_2 );
}

void FileCollection3D::uninstantiate( HiearchyNode *param_1 ) {
    // FUN_0050a870
    ScopedMutexLock lock( &gCollectionMutex );
    HiearchyNode *peVar3 = param_1->pNext;
    while ( peVar3 != nullptr ) {
        Instance *peVar1 = peVar3->pInstance;
        if ( peVar1 != nullptr ) {
            peVar1->markAsFree();
            UnlinkFromCollection( Instances, peVar1 );
            gInstanceAllocator.deallocate( peVar1, 1 );
        }
        HiearchyNode *peVar2 = peVar3->pNext;
        peVar3->clear();
        UnlinkFromCollection( HiearchyNodes, peVar3 );
        gHiearchyNodeAllocator.deallocate( peVar3, 1 );
        peVar3 = peVar2;
    }

    Instance *peVar1 = param_1->pInstance;
    if ( peVar1 != nullptr ) {
        peVar1->markAsFree();
        UnlinkFromCollection( Instances, peVar1 );
        gInstanceAllocator.deallocate( peVar1, 1 );
    }

    param_1->clear();
    UnlinkFromCollection( HiearchyNodes, param_1 );
    gHiearchyNodeAllocator.deallocate( param_1, 1 );
}

void FileCollection3D::uninstantiate( Instance *param_1 ) {
    // FUN_0050a820
    ScopedMutexLock lock( &gCollectionMutex );
    param_1->markAsFree();
    UnlinkFromCollection( Instances, param_1 );
    gInstanceAllocator.deallocate( param_1, 1 );
}

void FileCollection3D::register3DG( Render3DG *render3DG ) {
    // FUN_0050a9f0
    ScopedMutexLock lock( &gCollectionMutex );
    Render3DGs.push_front( render3DG );
}

void FileCollection3D::register3DD( Render3DD *render3DD ) {
    // FUN_0050a900
    ScopedMutexLock lock( &gCollectionMutex );
    Render3DDs.push_front( render3DD );

    for ( Render3DG *pRender3DG : Render3DGs ) {
        render3DD->bindGeometryReferences( pRender3DG );
    }
}

void FileCollection3D::unregister3DG( Render3DG *render3DG ) {
    // FUN_0050aa50
    ScopedMutexLock lock( &gCollectionMutex );
    Render3DGs.remove( render3DG );
}

void FileCollection3D::unregister3DD( Render3DD *render3DD ) {
    // FUN_0050a9a0
    ScopedMutexLock lock( &gCollectionMutex );
    Render3DDs.remove( render3DD );
}

RenderFile::Section *FileCollection3D::findNode( uint64_t objectHashcode,
                                                 Render3DD **ppRender3DD ) {
    // FUN_0050a600
    ScopedMutexLock lock( &gCollectionMutex );
    for ( Render3DD *p3DD : Render3DDs ) {
        RenderFile::Section *peVar6 = p3DD->findHiearchyNode( objectHashcode );
        if ( peVar6 != nullptr ) {
            *ppRender3DD = p3DD;
            return peVar6;
        }
    }
    return nullptr;
}

RenderFile::Section *FileCollection3D::findInstance( uint64_t objectHashcode,
                                                     Render3DD **ppRender3DD ) {
    // FUN_0050a590
    ScopedMutexLock lock( &gCollectionMutex );
    for ( Render3DD *p3DD : Render3DDs ) {
        RenderFile::Section *peVar6 = p3DD->findInstance( objectHashcode );
        if ( peVar6 != nullptr ) {
            *ppRender3DD = p3DD;
            return peVar6;
        }
    }
    return nullptr;
}
