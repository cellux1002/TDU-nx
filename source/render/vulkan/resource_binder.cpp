#include "shared.h"
#include "resource_binder.h"

#if OTDU_VULKAN

#include "render/2db.h"
#include "render/shaders/shader_types.h"
#include "render/shaders/shader_binary_cache.h"
#include "render_device.h"

static constexpr uint32_t kVulkanBindingSlotVSClipPlanes = 3;
static constexpr uint32_t kVulkanBindingSlotPSTextures = 13;
static constexpr uint32_t kVulkanBindingSlotShaderSpec = 31;

static constexpr uint32_t kVulkanNumSetPerPool = 4096;

static constexpr uint32_t kVulkanClipInfosSize = 6 * 4 * sizeof( float );
static constexpr uint32_t kVulkanShaderSpecsUBOSize = 15 * sizeof( uint32_t );

static constexpr uint32_t kVulkanNumAllocsPerFrame = 4096;
static constexpr uint32_t kVulkanNumPerDrawAllocsPerFrame = 16384;
static constexpr uint32_t kNumFramesUnusedBeforeSetDestroyed =
    32; // Num of frames before a descriptor set is considered unused and can
        // be released

enum eDirtyStates : uint32_t {
    DS_VSClipPlanes = 1 << 3,
    DS_ShaderSpecs = 1 << 4,
    DS_PSTextures = 1 << 6,
    DS_ConstantBlocks = 1 << 8, // One bit per eShaderConstantBlock
};

inline static constexpr uint32_t
GetConstantBlockDirtyBit( const uint32_t block ) {
    return eDirtyStates::DS_ConstantBlocks << block;
}

static constexpr uint32_t GetPerDrawStorageDirtyBits() {
    uint32_t bits = 0;
    for ( uint32_t i = 0; i < SCB_Count; i++ ) {
        if ( kShaderConstantBlocks[i].bPerDrawStorage ) {
            bits |= GetConstantBlockDirtyBit( i );
        }
    }
    return bits;
}

// Dynamic offsets are ordered by binding number
static constexpr uint32_t GetUBOIndex( const uint32_t binding ) {
    uint32_t index = 0;
    for ( uint32_t i = 0; i < SCB_Count; i++ ) {
        if ( !kShaderConstantBlocks[i].bPerDrawStorage &&
             kShaderConstantBlocks[i].Binding < binding ) {
            index++;
        }
    }
    if ( kVulkanBindingSlotVSClipPlanes < binding ) {
        index++;
    }
    if ( kVulkanBindingSlotShaderSpec < binding ) {
        index++;
    }
    return index;
}

inline static VkShaderStageFlags
GetConstantBlockStages( const ShaderConstantBlockDesc &block ) {
    VkShaderStageFlags stages = 0;
    if ( block.bVertexStage ) {
        stages |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if ( block.bPixelStage ) {
        stages |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    return stages;
}

inline static void FillGlobalDescriptorLayout(
    std::vector<VkDescriptorSetLayoutBinding> &bindings ) {
    VkDescriptorSetLayoutBinding binding = {};
    binding.descriptorCount = 1;
    binding.pImmutableSamplers = nullptr;

    // Float constant blocks
    for ( const ShaderConstantBlockDesc &block : kShaderConstantBlocks ) {
        binding.binding = block.Binding;
        binding.descriptorType =
            block.bPerDrawStorage ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                  : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        binding.stageFlags = GetConstantBlockStages( block );
        bindings.push_back( binding );
    }

    // 3: Clip Planes (VS)
    binding.binding = kVulkanBindingSlotVSClipPlanes;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    bindings.push_back( binding );

    // 13 .. 20: texture resource views
    binding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for ( uint32_t j = kVulkanSRVStartBindingSlot;
          j < ( kVulkanSRVStartBindingSlot + kVulkanMaxNumSRV ); j++ ) {
        binding.binding = j;
        bindings.push_back( binding );
    }

    // 31: Shader Specs
    binding.binding = kVulkanBindingSlotShaderSpec;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    binding.stageFlags =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings.push_back( binding );
}

void ResourceBinder::initialize( VkDevice device,
                                 VmaAllocator allocator,
                                 VkDeviceSize uboAlignment ) {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    FillGlobalDescriptorLayout( bindings );

    VkDescriptorSetLayoutCreateInfo setInfos = {};
    setInfos.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfos.pNext = nullptr;
    setInfos.bindingCount = static_cast<uint32_t>( bindings.size() );
    setInfos.flags = 0;
    setInfos.pBindings = bindings.data();

    VkResult op = vkCreateDescriptorSetLayout( device, &setInfos, nullptr,
                                               &DescriptorLayout );
    OTDU_ASSERT( op == VK_SUCCESS );

    // Descriptor pools
    VkDescriptorPoolSize poolSize[3] = {};
    poolSize[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    poolSize[0].descriptorCount =
        kVulkanNumUBOPerSet * kVulkanNumSetPerPool * PendingFrameCount;
    poolSize[1].type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    poolSize[1].descriptorCount =
        kVulkanMaxNumSRV * kVulkanNumSetPerPool * PendingFrameCount;
    poolSize[2].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize[2].descriptorCount =
        GetNumPerDrawStorageBlocks() * kVulkanNumSetPerPool * PendingFrameCount;

    VkDescriptorPoolCreateInfo poolInfo;
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.pNext = nullptr;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolInfo.maxSets = kVulkanNumSetPerPool * PendingFrameCount;
    poolInfo.poolSizeCount = 3u;
    poolInfo.pPoolSizes = poolSize;

    op = vkCreateDescriptorPool( device, &poolInfo, nullptr,
                                 &DescriptorSetPool );
    OTDU_ASSERT( op == VK_SUCCESS );

    initializeAllocators( device, allocator, uboAlignment );

    memset( clipPlanes, 0, kVulkanClipInfosSize );
    memset( shaderSpecs, 0, sizeof( uint32_t ) * 6 );

    for ( uint32_t i = 0; i < 0x10; i++ ) {
        boundSRVs[i] = VK_NULL_HANDLE;
        pBoundSRVs[i] = nullptr;
        boundSRVIds[i] = 0ull;
    }

    for ( uint32_t i = 0; i < SCB_Count; i++ ) {
        constantBlocks[i].assign( kShaderConstantBlocks[i].NumVectors * 4,
                                  0.0f );
    }

    dirtyStates = 0xffffffff;
    uboOffsets.fill( 0 );
    drawVSIndex = 0;
}

void ResourceBinder::destroy( VkDevice device, VmaAllocator allocator ) {
    destroyAllocators( device, allocator );

    vkDestroyDescriptorPool( device, DescriptorSetPool, nullptr );
    vkDestroyDescriptorSetLayout( device, DescriptorLayout, nullptr );

    for ( uint32_t i = 0; i < PendingFrameCount; i++ ) {
        allocatedSets[i].clear();
        setLookup[i].clear();
        freeSetSlots[i].clear();
        recycledSets[i].clear();
    }
}

void ResourceBinder::initializeAllocators( VkDevice device,
                                           VmaAllocator allocator,
                                           VkDeviceSize uboAlignment ) {
    for ( uint32_t i = 0; i < PendingFrameCount; i++ ) {
        for ( uint32_t j = 0; j < SCB_Count; j++ ) {
            const bool bStorage = kShaderConstantBlocks[j].bPerDrawStorage;
            constantBlockAllocator[j][i].create(
                device, allocator,
                kShaderConstantBlocks[j].NumVectors * 4 * sizeof( float ),
                bStorage ? kVulkanNumPerDrawAllocsPerFrame
                         : kVulkanNumAllocsPerFrame,
                bStorage ? 4 * sizeof( float ) : uboAlignment,
                bStorage ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
                         : VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT );
        }
        clipPlanesAllocator[i].create( device, allocator, kVulkanClipInfosSize,
                                       kVulkanNumAllocsPerFrame, uboAlignment );
        shaderSpecsAllocator[i].create(
            device, allocator, kVulkanShaderSpecsUBOSize,
            kVulkanNumAllocsPerFrame, uboAlignment );
    }
}

void ResourceBinder::destroyAllocators( VkDevice device,
                                        VmaAllocator allocator ) {
    for ( uint32_t i = 0; i < PendingFrameCount; i++ ) {
        for ( uint32_t j = 0; j < SCB_Count; j++ ) {
            constantBlockAllocator[j][i].destroy( device, allocator );
        }
        clipPlanesAllocator[i].destroy( device, allocator );
        shaderSpecsAllocator[i].destroy( device, allocator );
    }
}

void ResourceBinder::onFrameBegin( VkDevice device, uint32_t frameIndex ) {
    DescriptorSet = VK_NULL_HANDLE;
    dirtyStates = 0xffffffff;

    for ( uint32_t j = 0; j < SCB_Count; j++ ) {
        constantBlockAllocator[j][frameIndex].onFrameBegin();
    }
    clipPlanesAllocator[frameIndex].onFrameBegin();
    shaderSpecsAllocator[frameIndex].onFrameBegin();

    std::vector<CachedDescriptorSet> &sets = allocatedSets[frameIndex];
    for ( uint32_t i = 0; i < sets.size(); i++ ) {
        CachedDescriptorSet &set = sets[i];
        set.NumFramesUnused++;

        if ( set.DescriptorSet != VK_NULL_HANDLE &&
             set.NumFramesUnused >= kNumFramesUnusedBeforeSetDestroyed ) {
            eraseFromLookup( frameIndex, set.SRVBindingHashcode, i );
            recycledSets[frameIndex].push_back( set.DescriptorSet );
            freeSetSlots[frameIndex].push_back( i );
            set.DescriptorSet = VK_NULL_HANDLE;
            set.SRVBindingHashcode = 0;
        }
    }

    memset( clipPlanes, 0, kVulkanClipInfosSize );
    memset( shaderSpecs, 0, sizeof( uint32_t ) * 6 );

    for ( uint32_t i = 0; i < 0x10; i++ ) {
        boundSRVs[i] = VK_NULL_HANDLE;
        pBoundSRVs[i] = nullptr;
        boundSRVIds[i] = 0ull;
    }

    uboOffsets.fill( 0 );
}

VkDescriptorSet ResourceBinder::getOrAllocateSet( VkDevice device,
                                                  uint64_t bindingMask,
                                                  uint32_t frameIndex ) {
    if ( ( dirtyStates & eDirtyStates::DS_PSTextures ) != 0 ||
         DescriptorSet == VK_NULL_HANDLE ) {
        // Compute descriptor set hashcode.
        // Note that we only hash SRVs; as the UBOs are guaranteed to be the
        // same (always emitted by dxvk).
        uint64_t hashcode =
            CityHash64( (const char *)boundSRVIds, sizeof( boundSRVIds ) );

        CachedDescriptorSet &descSet =
            findOrAllocateSet( device, hashcode, frameIndex );
        DescriptorSet = descSet.DescriptorSet;
    }

    for ( uint32_t i = 0; i < SCB_Count; i++ ) {
        if ( ( dirtyStates & GetConstantBlockDirtyBit( i ) ) != 0 ) {
            uploadConstantBlock( static_cast<eShaderConstantBlock>( i ),
                                 frameIndex );
        }
    }

    if ( ( dirtyStates & eDirtyStates::DS_VSClipPlanes ) != 0 ) {
        constexpr uint32_t uboIndex =
            GetUBOIndex( kVulkanBindingSlotVSClipPlanes );
        uboOffsets[uboIndex] = clipPlanesAllocator[frameIndex].allocate();
        memcpy( clipPlanesAllocator[frameIndex].pCPUMapping +
                    uboOffsets[uboIndex],
                clipPlanes, kVulkanClipInfosSize );

        vmaFlushAllocation( allocator,
                            clipPlanesAllocator[frameIndex].Allocations,
                            uboOffsets[uboIndex], kVulkanClipInfosSize );
    }

    if ( ( dirtyStates & eDirtyStates::DS_ShaderSpecs ) != 0 ) {
        constexpr uint32_t uboIndex =
            GetUBOIndex( kVulkanBindingSlotShaderSpec );
        uboOffsets[uboIndex] = shaderSpecsAllocator[frameIndex].allocate();
        memcpy( shaderSpecsAllocator[frameIndex].pCPUMapping +
                    uboOffsets[uboIndex],
                &shaderSpecs, sizeof( uint32_t ) * 6 );

        vmaFlushAllocation( allocator,
                            shaderSpecsAllocator[frameIndex].Allocations,
                            uboOffsets[uboIndex], sizeof( uint32_t ) * 6 );
    }

    dirtyStates = 0;

    return DescriptorSet;
}

void ResourceBinder::uploadConstantBlock( const eShaderConstantBlock block,
                                          const uint32_t frameIndex ) {
    LinearAllocator &blockAlloc = constantBlockAllocator[block][frameIndex];

    const uint32_t offset = blockAlloc.allocate();
    memcpy( blockAlloc.pCPUMapping + offset, constantBlocks[block].data(),
            blockAlloc.ElementSize );
    vmaFlushAllocation( allocator, blockAlloc.Allocations, offset,
                        blockAlloc.ElementSize );

    if ( kShaderConstantBlocks[block].bPerDrawStorage ) {
        drawVSIndex = offset / blockAlloc.ElementSize;
        return;
    }
    uboOffsets[GetUBOIndex( kShaderConstantBlocks[block].Binding )] = offset;
}

bool ResourceBinder::isDescriptorSetDirty() const {
    return ( dirtyStates & ~GetPerDrawStorageDirtyBits() ) != 0;
}

void ResourceBinder::setFloatConstants( eShaderType stage,
                                        float *pFloats,
                                        const uint32_t offset,
                                        const uint32_t numVectors ) {
    OTDU_ASSERT( stage == eShaderType::ST_Vertex ||
                 stage == eShaderType::ST_Pixel );

    OTDU_ASSERT_FATAL( offset + numVectors <= kNumShaderConstants );
    uint32_t stageIndex = ( stage == eShaderType::ST_Vertex ) ? 0 : 1;
    for ( uint32_t i = 0; i < numVectors; i++ ) {
        const ShaderConstantLocation &location =
            kShaderConstantLocations[stageIndex][offset + i];
        if ( location.Block == SCB_Count ) {
            continue;
        }

        float *pDst = &constantBlocks[location.Block][location.Slot * 4];
        const float *pSrc = &pFloats[i * 4];
        if ( memcmp( pDst, pSrc, 4 * sizeof( float ) ) == 0 ) {
            continue;
        }
        memcpy( pDst, pSrc, 4 * sizeof( float ) );
        dirtyStates |= GetConstantBlockDirtyBit( location.Block );
#if OTDU_DEVBUILD
        const uint32_t reg = offset + i;
        changedConstants[stageIndex][reg >> 6] |= 1ull << ( reg & 63 );
#endif
    }
}

void ResourceBinder::setClipPlane( int32_t param_1, float *param_2 ) {
    for ( int32_t i = 0; i < 4; i++ ) {
        clipPlanes[param_1][i] = param_2[i];
    }

    dirtyStates |= eDirtyStates::DS_VSClipPlanes;
}

uint32_t ResourceBinder::setClipPlaneMask( const uint32_t mask ) {
    uint32_t count = 0;
    for ( uint32_t i = 0; i < 6; i++ ) {
        if ( ( mask & ( 1u << i ) ) != 0 ) {
            count = i + 1;
        }
    }
    for ( uint32_t i = 0; i < count; i++ ) {
        if ( ( mask & ( 1u << i ) ) == 0 ) {
            memset( clipPlanes[i], 0, sizeof( clipPlanes[i] ) );
        }
    }

    dirtyStates |= eDirtyStates::DS_VSClipPlanes;
    return count;
}

void ResourceBinder::bindTexture( Texture *pTexture, const uint32_t index ) {
    VkImageView newView = VK_NULL_HANDLE;
    uint64_t newViewId = 0ull;
    GPUTexture *pVulkanTex = nullptr;

    // Set constant to bind the right sampler type (required by dxvk pipeline)
    uint32_t samplerType = 0u; // SamplerTypeTexture2D
    if ( pTexture != nullptr ) {
        pVulkanTex = pTexture->pTexture;
        OTDU_ASSERT( pVulkanTex->ImageView != VK_NULL_HANDLE );
        newView = pVulkanTex->ImageView;
        newViewId = pVulkanTex->ViewId;

        const bool bIs3D = ( ( pTexture->Flags >> 0xb ) & 1u ) != 0;
        const bool bIsCube = !bIs3D && ( ( pTexture->Flags >> 6 ) & 1u ) != 0;
        samplerType = bIs3D ? 1u : ( bIsCube ? 2u : 0u );
    }

    setShaderSpecBits( 0, index * 2u, 2u, samplerType );

    if ( boundSRVIds[index] == newViewId ) {
        return;
    }

    boundSRVs[index] = newView;
    boundSRVIds[index] = newViewId;
    pBoundSRVs[index] = pVulkanTex;
    dirtyStates |= eDirtyStates::DS_PSTextures;
}

void ResourceBinder::setShaderSpecBits( uint32_t dwordIndex,
                                        uint32_t bitIndex,
                                        uint32_t numBits,
                                        uint32_t value ) {
    OTDU_ASSERT( dwordIndex < 6 );

    // Yoinked from dxvk (d3d9_spec_constants.h)
    uint32_t mask = uint32_t( ( 1u << numBits ) - 1 ) << bitIndex;
    const uint32_t newSpecs =
        ( shaderSpecs[dwordIndex] & ~mask ) | ( ( value << bitIndex ) & mask );
    if ( newSpecs == shaderSpecs[dwordIndex] ) {
        return;
    }

    shaderSpecs[dwordIndex] = newSpecs;
    dirtyStates |= eDirtyStates::DS_ShaderSpecs;
}

void ResourceBinder::validateSRVBindings( GPUShader *pPixelShader ) {
    const ShaderMetadataSPIRVRuntime *pMetadata = pPixelShader->pMetadata;
    OTDU_ASSERT( pMetadata != nullptr );

    for ( const SPIRVBindingInfo &binding : pMetadata->Bindings ) {
        if ( binding.resourceIndex < kVulkanSRVStartBindingSlot ) {
            OTDU_ASSERT_FATAL( binding.descriptorType !=
                               VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE );
            continue;
        }

        if ( binding.descriptorType != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ) {
            continue;
        }

        uint32_t relativeIndex =
            binding.resourceIndex - kVulkanSRVStartBindingSlot;
        if ( pBoundSRVs[relativeIndex] == nullptr ) {
            OTDU_LOG_WARN(
                "Missing SRV at index %u (ResourceBinder index %u)!\n",
                binding.resourceIndex, relativeIndex );
        }
    }
}

ResourceBinder::CachedDescriptorSet &ResourceBinder::findOrAllocateSet(
    VkDevice device, const uint64_t hashcode, uint32_t frameIndex ) {
    auto range = setLookup[frameIndex].equal_range( hashcode );
    for ( auto it = range.first; it != range.second; it++ ) {
        CachedDescriptorSet &set = allocatedSets[frameIndex][it->second];
        if ( memcmp( set.BoundSRVIds, boundSRVIds, sizeof( boundSRVIds ) ) ==
             0 ) {
            set.NumFramesUnused = 0;
            return set;
        }
    }

    // No matching set; need to allocate a new one
    const uint32_t slotIndex = findFreeOrEmplace( frameIndex );
    setLookup[frameIndex].emplace( hashcode, slotIndex );

    CachedDescriptorSet &cachedSet = allocatedSets[frameIndex][slotIndex];
    cachedSet.SRVBindingHashcode = hashcode;
    cachedSet.NumFramesUnused = 0;
    memcpy( cachedSet.BoundSRVIds, boundSRVIds, sizeof( boundSRVIds ) );

    cachedSet.DescriptorSet = acquireDescriptorSet( device, frameIndex );

    // Write new descriptor set
    std::array<VkDescriptorBufferInfo, kVulkanNumUBOPerSet> uboDescs;
    std::array<uint32_t, kVulkanNumUBOPerSet> uboBindings;
    std::array<VkDescriptorBufferInfo, SCB_Count> storageDescs;
    std::array<uint32_t, SCB_Count> storageBindings;
    uint32_t numUBOs = 0;
    uint32_t numStorageBuffers = 0;
    for ( uint32_t i = 0; i < SCB_Count; i++ ) {
        if ( kShaderConstantBlocks[i].bPerDrawStorage ) {
            storageDescs[numStorageBuffers] =
                constantBlockAllocator[i][frameIndex].getCurrentBufferInfo();
            storageDescs[numStorageBuffers].range = VK_WHOLE_SIZE;
            storageBindings[numStorageBuffers++] =
                kShaderConstantBlocks[i].Binding;
            continue;
        }
        uboDescs[numUBOs] =
            constantBlockAllocator[i][frameIndex].getCurrentBufferInfo();
        uboBindings[numUBOs++] = kShaderConstantBlocks[i].Binding;
    }
    uboDescs[numUBOs] = clipPlanesAllocator[frameIndex].getCurrentBufferInfo();
    uboBindings[numUBOs++] = kVulkanBindingSlotVSClipPlanes;
    uboDescs[numUBOs] = shaderSpecsAllocator[frameIndex].getCurrentBufferInfo();
    uboBindings[numUBOs++] = kVulkanBindingSlotShaderSpec;

    std::array<VkWriteDescriptorSet,
               kVulkanMaxNumSRV + kVulkanNumUBOPerSet + SCB_Count>
        descWrites;
    for ( uint32_t i = 0; i < numUBOs; i++ ) {
        descWrites[i] = {};
        descWrites[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descWrites[i].dstSet = cachedSet.DescriptorSet;
        descWrites[i].dstBinding = uboBindings[i];
        descWrites[i].dstArrayElement = 0;
        descWrites[i].descriptorCount = 1;
        descWrites[i].descriptorType =
            VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        descWrites[i].pBufferInfo = &uboDescs[i];
    }

    uint32_t numUpdates = numUBOs;
    for ( uint32_t i = 0; i < numStorageBuffers; i++ ) {
        VkWriteDescriptorSet &descriptorWrite = descWrites[numUpdates++];
        descriptorWrite = {};
        descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrite.dstSet = cachedSet.DescriptorSet;
        descriptorWrite.dstBinding = storageBindings[i];
        descriptorWrite.dstArrayElement = 0;
        descriptorWrite.descriptorCount = 1;
        descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        descriptorWrite.pBufferInfo = &storageDescs[i];
    }
    std::array<VkDescriptorImageInfo, kVulkanMaxNumSRV> srvHeapInitImageInfos;
    for ( uint32_t i = 0; i < kVulkanMaxNumSRV; i++ ) {
        srvHeapInitImageInfos[i] = {};
        srvHeapInitImageInfos[i].imageView =
            ( boundSRVs[i] != VK_NULL_HANDLE ) ? boundSRVs[i] : FallbackSRV;
        srvHeapInitImageInfos[i].imageLayout =
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkWriteDescriptorSet &descriptorWrite = descWrites[numUpdates++];
        descriptorWrite = {};
        descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrite.pNext = nullptr;
        descriptorWrite.dstSet = cachedSet.DescriptorSet;
        descriptorWrite.dstBinding = kVulkanSRVStartBindingSlot + i;
        descriptorWrite.dstArrayElement = 0;
        descriptorWrite.descriptorCount = 1;
        descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        descriptorWrite.pImageInfo = &srvHeapInitImageInfos[i];
    }

    vkUpdateDescriptorSets( device, numUpdates, descWrites.data(), 0, nullptr );

    return cachedSet;
}

uint32_t ResourceBinder::findFreeOrEmplace( uint32_t frameIndex ) {
    if ( !freeSetSlots[frameIndex].empty() ) {
        const uint32_t slotIndex = freeSetSlots[frameIndex].back();
        freeSetSlots[frameIndex].pop_back();
        return slotIndex;
    }

    allocatedSets[frameIndex].emplace_back();
    return static_cast<uint32_t>( allocatedSets[frameIndex].size() - 1 );
}

void ResourceBinder::eraseFromLookup( uint32_t frameIndex,
                                      const uint64_t hashcode,
                                      const uint32_t slotIndex ) {
    auto range = setLookup[frameIndex].equal_range( hashcode );
    for ( auto it = range.first; it != range.second; it++ ) {
        if ( it->second == slotIndex ) {
            setLookup[frameIndex].erase( it );
            return;
        }
    }
}

VkDescriptorSet ResourceBinder::acquireDescriptorSet( VkDevice device,
                                                      uint32_t frameIndex ) {
    if ( !recycledSets[frameIndex].empty() ) {
        VkDescriptorSet recycled = recycledSets[frameIndex].back();
        recycledSets[frameIndex].pop_back();
        return recycled;
    }

    VkDescriptorSetAllocateInfo setInfo = {};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    setInfo.pNext = nullptr;
    setInfo.descriptorPool = DescriptorSetPool;
    setInfo.descriptorSetCount = 1u;
    setInfo.pSetLayouts = &DescriptorLayout;

    VkDescriptorSet set = VK_NULL_HANDLE;
    VkResult op = vkAllocateDescriptorSets( device, &setInfo, &set );
    OTDU_ASSERT_FATAL( op == VK_SUCCESS );

    return set;
}

bool LinearAllocator::create( VkDevice device,
                              VmaAllocator allocator,
                              uint32_t elementSize,
                              uint32_t maxNumElements,
                              VkDeviceSize uboAlignment,
                              VkBufferUsageFlags usage ) {
    Capacity = Align( elementSize, (uint32_t)uboAlignment ) * maxNumElements;
    ElementSize = elementSize;
    Usage = 0;
    Alignment = uboAlignment;

    VkBufferCreateInfo bufferInfo = {};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.pNext = nullptr;
    bufferInfo.size = Capacity;
    bufferInfo.usage = usage;
    bufferInfo.flags = 0;

    VmaAllocationCreateInfo allocInfo = {};
    allocInfo.usage = GetPerFrameBufferMemoryUsage();
    allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;

    VkResult opResult = vmaCreateBuffer( allocator, &bufferInfo, &allocInfo,
                                         &Buffers, &Allocations, nullptr );
    if ( opResult != VK_SUCCESS ) {
        OTDU_ASSERT( false );
        return false;
    }
    opResult = vmaMapMemory( allocator, Allocations, (void **)&pCPUMapping );
    return true;
}

void LinearAllocator::destroy( VkDevice device, VmaAllocator allocator ) {
    vmaUnmapMemory( allocator, Allocations );
    vmaDestroyBuffer( allocator, Buffers, Allocations );
}

uint32_t LinearAllocator::allocate() {
    OTDU_ASSERT_FATAL( Usage + ElementSize <= Capacity );

    uint32_t offset = Usage;
    Usage += ElementSize;

    // Align offset to match device minUniformBufferOffsetAlignment
    Usage = Align( Usage, (uint32_t)Alignment );

    return offset;
}

void LinearAllocator::onFrameBegin() { Usage = 0; }

VkDescriptorBufferInfo LinearAllocator::getCurrentBufferInfo() const {
    VkDescriptorBufferInfo bufferInfo = {};
    bufferInfo.buffer = Buffers;
    bufferInfo.offset = 0;
    bufferInfo.range = ElementSize;
    return bufferInfo;
}
#endif