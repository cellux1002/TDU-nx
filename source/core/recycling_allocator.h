#pragma once

#include <cstddef>
#include <new>

// Stateless std allocator keeping freed single-element blocks in a
// per-type, per-thread free list (never returned to the system). Meant for
// std::list nodes rebuilt every frame (render buckets), standing in for the
// retail fixed-size pools. A block freed on another thread migrates to that
// thread's list: only use it for containers filled and cleared on one thread.
template <class T> class edRecyclingAllocator {
public:
    using value_type = T;

    edRecyclingAllocator() noexcept = default;

    template <class U>
    edRecyclingAllocator( const edRecyclingAllocator<U> & ) noexcept {}

    T *allocate( std::size_t n ) {
        if ( n == 1 ) {
            FreeBlock *&pHead = GetFreeList();
            if ( pHead != nullptr ) {
                FreeBlock *pBlock = pHead;
                pHead = pBlock->pNext;
                return reinterpret_cast<T *>( pBlock );
            }
        }

        if constexpr ( kOverAligned ) {
            return static_cast<T *>( ::operator new(
                n * sizeof( T ), std::align_val_t( alignof( T ) ) ) );
        } else {
            return static_cast<T *>( ::operator new( n * sizeof( T ) ) );
        }
    }

    void deallocate( T *p, std::size_t n ) noexcept {
        if ( n == 1 ) {
            FreeBlock *&pHead = GetFreeList();
            FreeBlock *pBlock = reinterpret_cast<FreeBlock *>( p );
            pBlock->pNext = pHead;
            pHead = pBlock;
            return;
        }

        if constexpr ( kOverAligned ) {
            ::operator delete( p, std::align_val_t( alignof( T ) ) );
        } else {
            ::operator delete( p );
        }
    }

    template <class U>
    bool operator==( const edRecyclingAllocator<U> & ) const noexcept {
        return true;
    }
    template <class U>
    bool operator!=( const edRecyclingAllocator<U> & ) const noexcept {
        return false;
    }

private:
    struct FreeBlock {
        FreeBlock *pNext;
    };
    static_assert( sizeof( T ) >= sizeof( FreeBlock ),
                   "Element too small to hold a free list link" );

    static constexpr bool kOverAligned =
        alignof( T ) > __STDCPP_DEFAULT_NEW_ALIGNMENT__;

    static FreeBlock *&GetFreeList() noexcept {
        static thread_local FreeBlock *pFreeList = nullptr;
        return pFreeList;
    }
};
