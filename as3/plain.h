/* AS3_PLAIN: a large global table with no pointer to a block of the collector in it (numbers, texts, malloc's memory):
 *
 *     static AS3_PLAIN uint32_t count[4096];
 *
 * The collector reads all global variables at each minor collection and twice at a major one, since they are written without a
 * barrier. 0.7 MB of the 1.8 were such tables: 6 ms of EVERY minor collection in every game of 27 (Azahar, 2026-12-24). Most had an
 * AS3_SKIP_ROOT_ONCE (as3.h), but that runs with the function that uses the table: 122 KB for the depth of a relief were read
 * for ever in the games that have none. These lie in a section of their own that the collector never sees, from the start.
 *
 * Only for zero-filled tables. A pointer to a block kept in one does not keep the block alive: the block is freed under it. The PC
 * builds leave them out as well (MSVC, and gcc and clang on Linux), so that the tests see such a mistake. tools/port.py names large
 * tables that are still read.
 */
#ifndef FLASHPORTER_PLAIN_H
#define FLASHPORTER_PLAIN_H
#if defined(__3DS__)
/* (the rest of the line after the type is a comment for the assembler: GCC would call the section one with contents, and the .3dsx
   would hold its zeros) */
#define AS3_PLAIN __attribute__((section("as3plain,\"aw\",%nobits@")))
#elif defined(_MSC_VER) && !defined(__clang__)
#pragma section("as3plain", read, write)
#define AS3_PLAIN __declspec(allocate("as3plain"))
#elif defined(__ELF__) /* Linux: platform/host/gcroots.c leaves the section out. (The program's file holds its zeros) */
#define AS3_PLAIN __attribute__((section("as3plain")))
#else
#define AS3_PLAIN
#endif
#endif
