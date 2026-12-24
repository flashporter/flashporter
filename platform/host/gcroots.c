/* The program's global variables for the memory collector (as3/as3gc.c) on the PC and in the web build. In a file of
 * its own: windows.h defines names (Rectangle...) that clash with the engine's. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

void as3_gc_add_root(const void *start, size_t bytes);

/* The address sanitizer's own defaults for every PC build made with it (port.py debug, run_tests.py). The collector
 * finds what a function holds by reading the stack; gcc's and clang's sanitizer on Linux put the locals whose address
 * is taken on a "fake stack" in its heap instead (detect_stack_use_after_return, on by default there): the collector
 * did not see them and freed blocks still in use (33 failures on Linux CI, 2026-12-11; none with MSVC). ASAN_OPTIONS
 * still wins over these. */
#if defined(__SANITIZE_ADDRESS__)
#define HOST_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HOST_ASAN 1
#endif
#endif
#ifdef HOST_ASAN
const char *__asan_default_options(void);
const char *__asan_default_options(void)
{
	return "detect_stack_use_after_return=0";
}
#endif

#ifdef _WIN32
#include <windows.h>

void host_gc_roots(void)
{
	/* every writable section of the .exe: .data (with the zero-filled part) and others */
	HMODULE m = GetModuleHandleA(NULL);
	IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)m;
	IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((char *)m + dos->e_lfanew);
	IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
	for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; i++)
		if (memcmp(s[i].Name, "as3plain", 8) != 0 /* as3/plain.h */ && (s[i].Characteristics & IMAGE_SCN_MEM_WRITE) && !(s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
			as3_gc_add_root((char *)m + s[i].VirtualAddress, s[i].Misc.VirtualSize);
		}
}
#elif defined(__EMSCRIPTEN__)
/* WebAssembly (platform/web): wasm-ld's bounds of the global variables, initialised and zeroed. The C stack is not
   between them (Emscripten puts it before or after them): it is read as the stack. */
extern char __global_base[], __data_end[];

void host_gc_roots(void)
{
	as3_gc_add_root(__global_base, (size_t)(__data_end - __global_base));
}
#else
extern char __data_start[], _end[];

void host_gc_roots(void)
{
	as3_gc_add_root(__data_start, (size_t)(_end - __data_start));
}
#endif
