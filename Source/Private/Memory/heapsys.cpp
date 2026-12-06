/******************************************************************************
 * heapsys.cpp: 汎用ヒープ（mimalloc） */

#include "Memory/heapsys.h"

#include <cstdio>

#include <mimalloc.h>
#include <mimalloc-stats.h>

// グローバルな operator new / delete を全て mimalloc に置き換える。
// 定義が重複しないよう、このファイル（1つの翻訳単位）だけで include する。
// （DLL で CRT の malloc を置き換える動的オーバーライドの時も、公式はこの include を推奨している）
#include <mimalloc-new-delete.h>

// mimalloc.dll を実行時に確実に読み込ませる（公式 README「Dynamic Override on Windows」の 2.）。
// mi_version を参照すると、リンカーが mimalloc.dll を exe のインポートに入れる
#pragma comment( linker, "/include:mi_version" )

namespace memsys {

    void *Malloc( std::size_t size ) { return mi_malloc( size ); }
    void *Calloc( std::size_t count, std::size_t size ) { return mi_calloc( count, size ); }
    void *Realloc( void *p, std::size_t newSize ) { return mi_realloc( p, newSize ); }
    void Free( void *p ) { mi_free( p ); }

    void *MallocAligned( std::size_t size, std::size_t align ) { return mi_malloc_aligned( size, align ); }
    void *ReallocAligned( void *p, std::size_t newSize, std::size_t align ) { return mi_realloc_aligned( p, newSize, align ); }
    void *CallocAligned( std::size_t count, std::size_t size, std::size_t align ) { return mi_calloc_aligned( count, size, align ); }

    std::size_t UsableSize( const void *p ) { return mi_usable_size( p ); }

    int HeapVersion() { return mi_version(); }

    void PrintHeapStats()
    {
        std::size_t elapsedMs = 0, userMs = 0, systemMs = 0;
        std::size_t currentRss = 0, peakRss = 0, currentCommit = 0, peakCommit = 0, pageFaults = 0;
        mi_process_info( &elapsedMs, &userMs, &systemMs,
                         &currentRss, &peakRss, &currentCommit, &peakCommit, &pageFaults );

        // mimalloc から確保中の量（memsys のアリーナの塊も含む）
        static mi_stats_t stats; // 大きいのでスタックに置かない
        mi_stats_init( &stats );
        const bool hasStats = mi_stats_get( &stats );

        const int v = mi_version();
        std::printf( "heapsys: mimalloc %d.%d.%d", v / 10000, ( v / 100 ) % 100, v % 100 );
        if( hasStats ){
            std::printf( " allocated %lld KiB (peak %lld KiB)",
                         static_cast<long long>( stats.allocated.current / 1024 ),
                         static_cast<long long>( stats.allocated.peak / 1024 ) );
        }
        std::printf( ", process commit %zu KiB (peak %zu KiB), malloc redirected: %s\n",
                     currentCommit / 1024, peakCommit / 1024, mi_is_redirected() ? "yes" : "no" );
    }

}
