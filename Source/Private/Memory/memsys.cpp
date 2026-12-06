/******************************************************************************
 * memsys.cpp: 起動時にまとめて確保するメモリ（下回りは heapsys = mimalloc） */

#include "Memory/memsys.h"
#include "Memory/heapsys.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
//#include <initializer_list>

#include <Windows.h> // GetSystemInfo（ページサイズ）

namespace memsys {

    namespace {
        std::size_t totalLimit = 0; // 3つのアリーナの上限の合計
        bool initialized = false;

        // 塊を揃える境界（キャッシュライン。Chunk の alignas と同じ）
        constexpr std::size_t kChunkAlign = 64;

        Arena frameArena;
        Arena poolArena;
        Arena persistentArena;

        std::size_t alignUp( std::size_t value, std::size_t align )
        {
            return ( value + align - 1 ) & ~( align - 1 );
        }

        bool isPowerOfTwo( std::size_t value )
        {
            return value != 0 && ( value & ( value - 1 ) ) == 0;
        }
    }

    //------------------------------------------------------------------------ Arena
    bool Arena::Init( const char *name, std::size_t reserveSize,
                      std::size_t initialCommit, std::size_t commitStep )
    {
        Release();
        name_ = name;
        reserved_ = reserveSize;
        commitStep_ = commitStep;
        if( initialCommit > reserveSize ) initialCommit = reserveSize;
        if( initialCommit > sizeof( Chunk ) && addChunk( nullptr, initialCommit - sizeof( Chunk ) ) == nullptr ) return false;
        current_ = head_;
        return true;
    }

    void Arena::Release()
    {
        freeChain( head_ );
        head_ = nullptr;
        current_ = nullptr;
        committed_ = 0;
        used_ = 0;
        peak_ = 0;
        chunkCount_ = 0;
    }

    char *Arena::fitIn( Chunk *chunk, std::size_t used, std::size_t size, std::size_t align )
    {
        // used がこの塊より前なら（ResetTo で前の塊に戻った後など）、塊の先頭から使う
        const std::size_t offset = used > chunk->start ? used - chunk->start : 0;
        if( offset > chunk->size ) return nullptr;
        const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>( chunk->Data() );
        const std::uintptr_t addr = alignUp( begin + offset, align );
        const std::uintptr_t limit = begin + chunk->size;
        if( addr > limit || size > limit - addr ) return nullptr;
        return reinterpret_cast<char *>( addr );
    }

    void *Arena::Allocate( std::size_t size, std::size_t align )
    {
        if( !isPowerOfTwo( align ) ){
            std::fprintf( stderr, "memsys: %s: alignment %zu is not a power of two\n", name_, align );
            return nullptr;
        }

        // 今の塊 → 次の（使い回す）塊 → 新しい塊 の順に試す
        Chunk *chunk = current_ != nullptr ? current_ : head_;
        char *p = chunk != nullptr ? fitIn( chunk, used_, size, align ) : nullptr;
        if( p == nullptr ){
            Chunk *next = chunk != nullptr ? chunk->next : nullptr;
            if( next != nullptr && ( p = fitIn( next, next->start, size, align ) ) != nullptr ){
                chunk = next;
            }else{
                // 次の塊にも収まらなければ、それ以降の塊は捨てて、収まる大きさの塊を足す
                const std::size_t extra = align > alignof( Chunk ) ? align : 0;
                if( size > static_cast<std::size_t>( -1 ) - extra ){
                    std::fprintf( stderr, "memsys: %s: out of memory (request %zu bytes)\n", name_, size );
                    return nullptr;
                }
                chunk = addChunk( chunk, size + extra );
                if( chunk == nullptr ) return nullptr;
                p = fitIn( chunk, chunk->start, size, align );
                if( p == nullptr ) return nullptr; // addChunk が size + extra を保証するので来ない
            }
        }

        current_ = chunk;
        used_ = chunk->start + static_cast<std::size_t>( p - chunk->Data() ) + size;
        if( used_ > peak_ ) peak_ = used_;
        return p;
    }

    void Arena::ResetTo( std::size_t mark )
    {
        if( mark > used_ ) return;

        // mark を含む塊（mark 以前から始まる最後の塊）を今の塊にする
        Chunk *target = head_;
        for( Chunk *c = head_; c != nullptr && c->start <= mark; c = c->next ) target = c;

    #ifdef _DEBUG
        // 捨てた領域を読むとすぐ分かるよう、目立つ値で埋める
        for( Chunk *c = target; c != nullptr && c->start < used_; c = c->next ){
            const std::size_t from = mark > c->start ? mark - c->start : 0;
            const std::size_t to = used_ - c->start < c->size ? used_ - c->start : c->size;
            if( from < to ) std::memset( c->Data() + from, 0xDD, to - from );
        }
    #endif
        current_ = target;
        used_ = mark;
    }

    Arena::Chunk *Arena::addChunk( Chunk *after, std::size_t minSize )
    {
        // after より後ろの塊（使い回し待ち）には収まらなかったので返す
        Chunk *rest = after != nullptr ? after->next : head_;
        for( Chunk *c = rest; c != nullptr; c = c->next ){
            committed_ -= sizeof( Chunk ) + c->size;
            --chunkCount_;
        }
        freeChain( rest );
        if( after != nullptr ) after->next = nullptr; else head_ = nullptr;

        // 塊の大きさ（管理情報込み）。通しの位置で上限を超えないようにし、上限の近くでは残り全部を1塊にする
        const std::size_t blockStart = after != nullptr ? after->start + after->size : 0;
        const std::size_t room = blockStart <= reserved_ ? ( reserved_ - blockStart ) & ~( kChunkAlign - 1 ) : 0;
        const std::size_t need = minSize + sizeof( Chunk );
        std::size_t total = alignUp( need > commitStep_ ? need : commitStep_, kChunkAlign );
        if( need < minSize || total < need || total > room ) total = room;
        if( need < minSize || total < need ){
            std::fprintf( stderr, "memsys: %s: out of memory (request %zu bytes, used %zu / %zu)\n",
                          name_, minSize, used_, reserved_ );
            return nullptr;
        }

        // 確保したての中身は 0 にする（VirtualAlloc でコミットした時と同じ）
        void *mem = CallocAligned( 1, total, kChunkAlign );
        if( mem == nullptr ){
            std::fprintf( stderr, "memsys: %s: mimalloc failed to allocate %zu bytes\n", name_, total );
            return nullptr;
        }
        // mimalloc が切り上げて渡した分も（上限まで）使う。切り上げ分は 0 とは限らないので埋める
        std::size_t usable = UsableSize( mem ) & ~( kChunkAlign - 1 );
        if( usable > room ) usable = room;
        if( usable > total ){
            std::memset( static_cast<char *>( mem ) + total, 0, usable - total );
            total = usable;
        }
        Chunk *chunk = static_cast<Chunk *>( mem );
        chunk->next = nullptr;
        chunk->size = total - sizeof( Chunk );
        chunk->start = blockStart + sizeof( Chunk );
        if( after != nullptr ) after->next = chunk; else head_ = chunk;
        committed_ += total;
        ++chunkCount_;
        return chunk;
    }

    void Arena::freeChain( Chunk *chunk )
    {
        while( chunk != nullptr ){
            Chunk *next = chunk->next;
            Free( chunk );
            chunk = next;
        }
    }

    //------------------------------------------------------------------------- Pool
    bool Pool::Init( Arena &arena, std::size_t slotSize, std::size_t slotAlign, std::size_t capacity )
    {
        if( !isPowerOfTwo( slotAlign ) ) return false;
        // 空き枠には次の空き枠へのポインタを書くので、その大きさと境界は確保する
        if( slotAlign < alignof( void * ) ) slotAlign = alignof( void * );
        if( slotSize < sizeof( void * ) ) slotSize = sizeof( void * );
        slotSize = alignUp( slotSize, slotAlign );
        if( capacity > 0 && slotSize > static_cast<std::size_t>( -1 ) / capacity ) return false;

        char *slots = static_cast<char *>( arena.Allocate( slotSize * capacity, slotAlign ) );
        bool *used = NewArray<bool>( arena, capacity );
        if( slots == nullptr || used == nullptr ) return false;

        slots_ = slots;
        used_ = used;
        slotSize_ = slotSize;
        capacity_ = capacity;
        count_ = 0;

        // 先頭の枠から順に使われるよう、後ろからつなぐ
        freeList_ = nullptr;
        for( std::size_t i = capacity; i > 0; --i ){
            void *slot = Slot( i - 1 );
            *static_cast<void **>( slot ) = freeList_;
            freeList_ = slot;
        }
        return true;
    }

    void *Pool::Allocate()
    {
        if( freeList_ == nullptr ) return nullptr;

        char *slot = static_cast<char *>( freeList_ );
        freeList_ = *reinterpret_cast<void **>( slot );
        used_[( slot - slots_ ) / slotSize_] = true;
        ++count_;
        return slot;
    }

    bool Pool::Free( void *p )
    {
        const std::size_t index = slotIndex( p );
        if( index == kInvalid ){
            std::fprintf( stderr, "memsys: pool: free of unknown or already freed pointer %p\n", p );
            return false;
        }
        used_[index] = false;
        --count_;
#ifdef _DEBUG
        // 解放後の枠を読むとすぐ分かるよう、目立つ値で埋める
        std::memset( p, 0xDD, slotSize_ );
#endif
        *static_cast<void **>( p ) = freeList_;
        freeList_ = p;
        return true;
    }

    std::size_t Pool::slotIndex( const void *p ) const
    {
        const char *c = static_cast<const char *>( p );
        if( slots_ == nullptr || c < slots_ || c >= slots_ + slotSize_ * capacity_ ) return kInvalid;
        const std::size_t offset = static_cast<std::size_t>( c - slots_ );
        if( offset % slotSize_ != 0 ) return kInvalid;
        const std::size_t index = offset / slotSize_;
        return used_[index] ? index : kInvalid;
    }

    //-------------------------------------------------------------------- 全体の管理
    bool Init( const Config &config )
    {
        if( initialized ) return true;

        SYSTEM_INFO info = {};
        GetSystemInfo( &info );
        const std::size_t pageSize = info.dwPageSize;

        const std::size_t frameSize = alignUp( config.frameSize, pageSize );
        const std::size_t poolSize = alignUp( config.poolSize, pageSize );
        const std::size_t commitStep = alignUp( config.commitStep > 0 ? config.commitStep : pageSize, pageSize );
        totalLimit = alignUp( config.reserveSize, info.dwAllocationGranularity );
        if( frameSize >= totalLimit || poolSize >= totalLimit - frameSize ){
            std::fprintf( stderr, "memsys: frameSize (%zu) + poolSize (%zu) must be smaller than reserveSize (%zu)\n",
                          frameSize, poolSize, totalLimit );
            return false;
        }

        const bool ok =
            frameArena.Init( "frame", frameSize, frameSize, commitStep ) &&
            poolArena.Init( "pool", poolSize, 0, commitStep ) &&
            persistentArena.Init( "persistent", totalLimit - frameSize - poolSize,
                                  alignUp( config.initialCommit, pageSize ), commitStep );
        if( !ok ){
            Shutdown();
            return false;
        }
        initialized = true;
        return true;
    }

    void Shutdown()
    {
        frameArena.Release();
        poolArena.Release();
        persistentArena.Release();
        totalLimit = 0;
        initialized = false;
    }

    Arena &Persistent() { return persistentArena; }
    Arena &Frame() { return frameArena; }
    Arena &PoolHeap() { return poolArena; }

    void BeginFrame()
    {
        frameArena.Reset();
    }

    void PrintStats()
    {
        std::size_t fromHeap = 0;
        for( const Arena *arena : { &frameArena, &poolArena, &persistentArena } ) fromHeap += arena->Committed();
        std::printf( "memsys: limit %zu MiB, allocated from mimalloc %zu KiB\n", totalLimit / MiB, fromHeap / KiB );
        for( const Arena *arena : { &frameArena, &poolArena, &persistentArena } ){
            std::printf( "memsys:   %-10s used %zu KiB (peak %zu KiB) / from mimalloc %zu KiB in %zu chunks / limit %zu KiB\n",
                         arena->Name(), arena->Used() / KiB, arena->Peak() / KiB,
                         arena->Committed() / KiB, arena->ChunkCount(), arena->Reserved() / KiB );
        }
        PrintHeapStats();
    }

}
