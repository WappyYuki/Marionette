/******************************************************************************
 * heapsys.cpp: 汎用ヒープ（mimalloc） */

#include "heapsys.h"

#include <cstdio>

#include <mimalloc.h>

// グローバルな operator new / delete を全て mimalloc に置き換える。
// 定義が重複しないよう、このファイル（1つの翻訳単位）だけで include する。
#include <mimalloc-new-delete.h>

namespace memsys {

    void *Malloc( std::size_t size ) { return mi_malloc( size ); }
    void *Calloc( std::size_t count, std::size_t size ) { return mi_calloc( count, size ); }
    void *Realloc( void *p, std::size_t newSize ) { return mi_realloc( p, newSize ); }
    void Free( void *p ) { mi_free( p ); }

    void *MallocAligned( std::size_t size, std::size_t align ) { return mi_malloc_aligned( size, align ); }
    void *ReallocAligned( void *p, std::size_t newSize, std::size_t align ) { return mi_realloc_aligned( p, newSize, align ); }

    std::size_t UsableSize( const void *p ) { return mi_usable_size( p ); }

    int HeapVersion() { return mi_version(); }

    void PrintHeapStats()
    {
        std::size_t elapsedMs = 0, userMs = 0, systemMs = 0;
        std::size_t currentRss = 0, peakRss = 0, currentCommit = 0, peakCommit = 0, pageFaults = 0;
        mi_process_info( &elapsedMs, &userMs, &systemMs,
                         &currentRss, &peakRss, &currentCommit, &peakCommit, &pageFaults );

        const int v = mi_version();
        std::printf( "heapsys: mimalloc %d.%d.%d (process commit %zu KiB, peak %zu KiB)\n",
                     v / 10000, ( v / 100 ) % 100, v % 100, currentCommit / 1024, peakCommit / 1024 );
    }

}
