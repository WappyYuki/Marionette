/******************************************************************************
 * heapsys.h: 汎用ヒープ（mimalloc）
 *
 * 大きさや寿命がばらばらで、memsys のアリーナ・プールに乗らない確保に使う。
 * 中身は mimalloc（ThirdParty/mimalloc の mimalloc.dll を動的リンク）で、mimalloc の名前は
 * このヘッダーには出さない。
 *
 * - Malloc / Calloc / Realloc / Free        : malloc 系の置き換え
 * - MallocAligned / ReallocAligned / CallocAligned : 境界を指定した確保（解放は Free でよい）
 * - memsys のアリーナ・プール（memsys.h）も、このヒープから塊を確保して使う
 * - HeapAllocator<T>                        : STL コンテナ用のアロケータ
 * - グローバルな operator new / delete（配列版・nothrow 版・aligned 版）は
 *   heapsys.cpp で mimalloc に置き換えてあるので、new / delete もこのヒープを使う
 *
 * mimalloc.dll は mimalloc-redirect.dll と組んで、CRT の malloc / free も mimalloc に
 * 置き換える（動的オーバーライド。docs/mimalloc.md 参照）。それでも C 形式の確保は
 * ここの関数を使うこと（静的ライブラリ方式に戻した時も同じコードで動くように）。 */
#ifndef __HEAPSYS_H__
#define __HEAPSYS_H__

#include <cstddef>
#include <limits>
#include <new>

namespace memsys {

    //-------- malloc 系。確保できない時は nullptr を返す（例外は投げない）
    void *Malloc( std::size_t size );
    void *Calloc( std::size_t count, std::size_t size );  // 0 で埋める。count * size のあふれは nullptr
    void *Realloc( void *p, std::size_t newSize );        // 失敗した時は p をそのまま残して nullptr
    void Free( void *p );                                 // nullptr は何もしない

    // align は2のべき乗。ここで確保したものも Free で解放する
    void *MallocAligned( std::size_t size, std::size_t align );
    void *ReallocAligned( void *p, std::size_t newSize, std::size_t align );
    void *CallocAligned( std::size_t count, std::size_t size, std::size_t align ); // 0 で埋める

    // p の領域が実際に使える大きさ（要求した大きさ以上）
    std::size_t UsableSize( const void *p );

    // mimalloc の版（例: 30601 → 3.6.1）
    int HeapVersion();

    // 汎用ヒープの情報（mimalloc の版・確保量。memsys のアリーナの塊も含む）を標準出力に出す
    void PrintHeapStats();

    //-------- STL コンテナ用のアロケータ（例: std::vector<int, memsys::HeapAllocator<int>>）
    // グローバルな new / delete も同じヒープを使うので、既定のアロケータのままでも
    // mimalloc から確保される。型として明示したい時に使う。
    template<class T>
    struct HeapAllocator {
        using value_type = T;

        HeapAllocator() noexcept = default;
        template<class U> HeapAllocator( const HeapAllocator<U> & ) noexcept {}

        T *allocate( std::size_t count )
        {
            if( count > ( std::numeric_limits<std::size_t>::max )() / sizeof( T ) ) throw std::bad_array_new_length();
            void *p = alignof( T ) > alignof( std::max_align_t )
                ? MallocAligned( count * sizeof( T ), alignof( T ) )
                : Malloc( count * sizeof( T ) );
            if( p == nullptr ) throw std::bad_alloc();
            return static_cast<T *>( p );
        }

        void deallocate( T *p, std::size_t ) noexcept { Free( p ); }

        template<class U> bool operator==( const HeapAllocator<U> & ) const noexcept { return true; }
    };

}

#endif
