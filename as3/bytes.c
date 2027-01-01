/* flash.utils.ByteArray (as3rt.h As3Bytes): the bytes, a position, the byte order (endian, big by
 * default as in Flash), objectEncoding. Reading past the end throws EOFError #2030 (Flash).
 *
 * writeObject / readObject: AMF3, as Flash (see the section below).
 * compress / uncompress: zlib (and deflate / inflate: raw deflate). Decompression is a full inflate
 * (RFC 1951); compression uses the fixed Huffman codes and LZ77 matches (smaller than the data when it
 * repeats, though larger than Flash's own output, which also builds codes of its own), else stored blocks.
 */
#include "as3rt.h"

const As3Class As3Bytes_class = {"ByteArray", NULL, NULL, .qualified = "flash.utils::ByteArray"};

const char *Embed_string(const char *embedName); /* flash/flash.h */

static void eof_error(void)
{
	as3_throw(as3_make_error("EOFError", "Error #2030: End of file was encountered.", 2030));
}

void As3Bytes_init(As3Bytes *b)
{
	if (b->data == NULL && b->pages == NULL) {
		b->data = as3_alloc_atomic(1); /* bytes hold no pointers: the collector does not read them */
		b->data[0] = 0;
	}
	if (b->endian == NULL) { /* the first time: As3Bytes_new, or the super() of a class that extends ByteArray */
		b->objectEncoding = 3; /* AMF3 once, when made; a later 0 is the program's AMF0 (F3DS-06, T_BytesChildObject) */
		b->endian = "bigEndian";
	}
}

As3Bytes *As3Bytes_new(void)
{
	As3Bytes *b = as3_alloc(sizeof *b);
	b->klass = &As3Bytes_class;
	As3Bytes_init(b);
	return b;
}

/* ADAPTATION: the largest ByteArray, 1 GB (more than any console has). A length above it is Flash's
   out-of-memory error, never a size that wraps around: length = 0xFFFFFFFF asked for 0 bytes and
   cleared 4 GB, 0x80000000 doubled the capacity to 0 forever (audit AUD-034, T_AuditArgs) */
#define BYTES_MAX 0x40000000u

static void too_big(void)
{
	as3_throw(as3_make_error("Error", "Error #1000: The system is out of memory.", 1000));
}

/* PAGES. The heap's free memory is in pieces: Level Up!'s song (10 MB made sample by sample, then a SWF around it, as
   large again) asked for 9.8 MB with 49 MB free, the largest piece of 1 MB (3DS, 2026-12-04). From PAGED_MIN on an
   array is in pages of PAGE_BYTES: one with the collector's header fits a
   small hole of malloc's. A page is made when something is written in it; one that is not there is all 0. Growing copies
   nothing. `data` is NULL then; `pages` has capacity / PAGE_BYTES places.
   A smaller array, and the file of an [Embed], is one block as before. */
#define PAGE_BYTES ((uint32_t)(64 * 1024 - 64))
#define PAGED_MIN (128u * 1024u)

/* where byte i is, and how many of `*n` from it on are in one piece; NULL: they are 0 (only to read) */
static const char *piece(const As3Bytes *b, uint32_t i, uint32_t *n)
{
	if (b->pages == NULL) {
		return b->data + i;
	}
	uint32_t page = i / PAGE_BYTES, off = i - page * PAGE_BYTES;
	if (*n > PAGE_BYTES - off) {
		*n = PAGE_BYTES - off;
	}
	return b->pages[page] != NULL ? b->pages[page] + off : NULL;
}

static void own_data(As3Bytes *b);

static char *piece_to_write(As3Bytes *b, uint32_t i, uint32_t *n)
{
	own_data(b);
	if (b->pages != NULL && b->pages[i / PAGE_BYTES] == NULL) {
		char *page = as3_alloc_atomic(PAGE_BYTES);
		b->pages[i / PAGE_BYTES] = page;
	}
	return (char *)(uintptr_t)piece(b, i, n);
}

void As3Bytes_copyOut(const As3Bytes *b, uint32_t at, void *to, uint32_t n)
{
	for (char *out = to; n > 0;) {
		uint32_t some = n;
		const char *p = piece(b, at, &some);
		if (p != NULL) {
			memcpy(out, p, some);
		} else {
			memset(out, 0, some);
		}
		out += some, at += some, n -= some;
	}
}

static void copy_in(As3Bytes *b, uint32_t at, const void *from, uint32_t n)
{
	for (const char *in = from; n > 0;) {
		uint32_t some = n;
		char *p = piece_to_write(b, at, &some);
		memcpy(p, in, some);
		in += some, at += some, n -= some;
	}
}

void As3Bytes_copyIn(As3Bytes *b, uint32_t at, const void *from, uint32_t n)
{
	copy_in(b, at, from, n);
}

/* n bytes of one array into another; or within one: as memmove */
static void copy_between(As3Bytes *to, uint32_t toAt, As3Bytes *from, uint32_t at, uint32_t n)
{
	if (to == from && to->pages == NULL) {
		own_data(to);
		memmove(to->data + toAt, to->data + at, n);
		return;
	}
	if (to == from) {
		char some[2048];
		bool back = toAt > at; /* the last bytes first */
		for (uint32_t done = 0; done < n;) {
			uint32_t k = n - done < sizeof some ? n - done : (uint32_t)sizeof some, off = back ? n - done - k : done;
			As3Bytes_copyOut(from, at + off, some, k);
			copy_in(to, toAt + off, some, k);
			done += k;
		}
		return;
	}
	while (n > 0) {
		uint32_t some = n;
		const char *p = piece(from, at, &some);
		if (p != NULL) {
			copy_in(to, toAt, p, some);
		} else {
			for (uint32_t k = 0; k < some;) {
				uint32_t z = some - k;
				char *q = piece_to_write(to, toAt + k, &z);
				memset(q, 0, z);
				k += z;
			}
		}
		toAt += some, at += some, n -= some;
	}
}

/* all the bytes in one block (a copy when it has pages): for a decompressor, a text */
static char *flat(As3Bytes *b)
{
	As3Bytes_init(b);
	if (b->pages == NULL) {
		return b->data;
	}
	char *all = as3_alloc_atomic((size_t)b->length + 1);
	As3Bytes_copyOut(b, 0, all, b->length);
	all[b->length] = 0;
	return all;
}

/* String(bytes): the same text as bytes.toString() (no UTF-8 byte order mark, up to the first NUL). One block is
   given out itself, not a copy; textGiven then makes every later write copy the bytes first (own_data), so the String
   never changes: it did before, `s = String(ba); ba.writeByte(..)` changed s (and ba.length = 0 emptied it) */
const char *As3Bytes_text(As3Bytes *b)
{
	As3Bytes_init(b);
	if (b->pages == NULL) {
		b->textGiven = true; /* not a copy: this memory is not given back by hand, and not written again */
		const char *s = b->data;
		if (b->length >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF) {
			s += 3;
		}
		return s;
	}
	return As3Bytes_toString(b);
}

/* before a write into the one block: a String has it (As3Bytes_text), so the array takes a copy of its own */
static void own_data(As3Bytes *b)
{
	if (b->textGiven && b->pages == NULL && b->data != NULL) {
		uint32_t cap = b->capacity > b->length ? b->capacity : b->length + 1;
		char *data = as3_alloc_atomic(cap);
		memcpy(data, b->data, (size_t)b->length + 1);
		b->data = data;
		b->capacity = cap;
		b->textGiven = false;
	}
}

/* the memory of the one block goes back */
static void data_gone(As3Bytes *b)
{
	char *old = b->data;
	b->data = NULL;
	if (!b->textGiven) {
		as3_gc_drop(old);
	}
	b->textGiven = false;
}

static void reserve_pages(As3Bytes *b, uint32_t n)
{
	uint32_t have = b->pages != NULL ? b->capacity / PAGE_BYTES : 0, want = n / PAGE_BYTES + 1; /* (n + 1 bytes) */
	uint32_t room = have * 2 > want ? have * 2 : want;
	char **pages = as3_alloc(room * sizeof *pages);
	if (b->pages != NULL) {
		memcpy(pages, b->pages, have * sizeof *pages);
		b->pages = pages;
		b->capacity = room * PAGE_BYTES;
		return;
	}
	As3Bytes old = *b; /* (on the stack: its block lives) */
	b->data = NULL;
	b->pages = pages;
	b->capacity = room * PAGE_BYTES;
	copy_in(b, 0, old.data, b->length);
	b->data = old.data;
	data_gone(b);
}

/* room for n bytes in all; the byte after the last stays 0 in one block (toString / Embed text). Doubled while small,
   then a quarter more. The block is made bigger where it lies if malloc can, else the old one is given back at once
   (as3_gc_grow: nobody else holds b->data) */
#define DOUBLE_MAX 65536u
static void reserve_flat(As3Bytes *b, uint32_t n)
{
	uint32_t cap = b->capacity ? b->capacity : 16;
	while (cap < n + 1 && cap < DOUBLE_MAX)
		cap *= 2;
	if (cap < n + 1) {
		cap = n + 1 > cap + cap / 4u ? n + 1 : cap + cap / 4u;
		cap = (cap + 4095u) & ~4095u;
	}
	if (b->textGiven) { /* a String has the old block: it stays */
		char *data = as3_alloc_atomic(cap);
		memcpy(data, b->data, b->length);
		b->data = data;
		b->textGiven = false;
	} else {
		b->data = as3_gc_grow(b->data, cap);
	}
	memset(b->data + b->length, 0, cap - b->length);
	b->capacity = cap;
}

static void reserve(As3Bytes *b, uint32_t n)
{
	As3Bytes_init(b);
	if (n >= BYTES_MAX) {
		too_big();
	}
	if (n + 1 <= b->capacity) {
		return;
	}
	if (b->pages != NULL || n + 1 > PAGED_MIN) {
		reserve_pages(b, n);
	} else {
		reserve_flat(b, n);
	}
}

void As3Bytes_set_length(As3Bytes *b, uint32_t length)
{
	if (length == 0 && b->pages != NULL) { /* `wave.length = 0`: a large array's memory goes back */
		As3Bytes_clear(b);
		return;
	}
	reserve(b, length);
	own_data(b);
	if (b->pages != NULL) {
		for (uint32_t i = b->length, some; i < length; i += some) { /* what an earlier, longer array left there */
			some = length - i;
			char *p = (char *)(uintptr_t)piece(b, i, &some);
			if (p != NULL) {
				memset(p, 0, some);
			}
		}
		for (uint32_t k = (length + PAGE_BYTES - 1) / PAGE_BYTES; k < b->capacity / PAGE_BYTES && k <= b->length / PAGE_BYTES; k++) {
			as3_gc_drop(b->pages[k]); /* the pages past the end */
			b->pages[k] = NULL;
		}
	} else {
		if (b->textGiven) {
			own_data(b);
		}
		if (length > b->length) {
			memset(b->data + b->length, 0, length - b->length);
		}
		b->data[length] = 0;
	}
	b->length = length;
	if (b->position > length) {
		b->position = length;
	}
}

As3Bytes *Embed_bytes(const char *embedName)
{
	As3Bytes *b = As3Bytes_new();
	As3Bytes_loadEmbedded(b, embedName);
	return b;
}

void As3Bytes_loadEmbedded(As3Bytes *b, const char *embedName)
{
	As3Bytes_init(b);
	As3Bytes_set_length(b, 0);
	b->position = 0;
	/* the file's bytes as they are (binary data may hold NULs) */
	char path[600];
	const char *name = embedName ? embedName : "";
	static struct { /* as3rt.h: the same again */
		const char *name;
		uint32_t bytes;
		void **cell;
	} seen[AS3_AGAIN];
	static unsigned next;
	unsigned k = 0;
	while (k < AS3_AGAIN && (seen[k].name == NULL || strcmp(seen[k].name, name) != 0))
		k++;
	As3Again *a = k < AS3_AGAIN ? as3_again(seen[k].cell) : NULL;
	if (a != NULL) {
		if (seen[k].bytes + 1 > b->capacity) {
			reserve_flat(b, seen[k].bytes);
		}
		own_data(b);
		memcpy(b->data, a->text, (size_t)seen[k].bytes + 1);
		b->length = seen[k].bytes;
		return;
	}
	as3_embed_path(path, sizeof path, name, "");
	FILE *f = fopen(path, "rb");
	if (f != NULL) {
		fseek(f, 0, SEEK_END);
		long n = ftell(f);
		fseek(f, 0, SEEK_SET);
		if (n > 0) {
			if (n >= (long)BYTES_MAX) {
				too_big();
			}
			if ((uint32_t)n + 1 > b->capacity) {
				reserve_flat(b, (uint32_t)n); /* one block, as large as the file is: often it is a text (As3Bytes_text) */
			}
			own_data(b);
			b->length = (uint32_t)fread(b->data, 1, (size_t)n, f);
			b->data[b->length] = 0;
		}
		fclose(f);
		if (b->length >= AS3_AGAIN_MIN && b->length <= AS3_AGAIN_MAX) {
			if (k < AS3_AGAIN) { /* the second time */
				seen[k].bytes = b->length;
				seen[k].cell = as3_again_hold(b->data, b->length, NULL);
			} else {
				k = next++ % AS3_AGAIN;
				seen[k].name = as3_strdup(name);
				seen[k].cell = NULL;
			}
		}
		return;
	}
	const char *text = as3_embed_string ? as3_embed_string(embedName) : NULL; /* the engine's own lookup (letter case, .txt...) */
	uint32_t n = text ? (uint32_t)strlen(text) : 0;
	As3Bytes_set_length(b, n);
	copy_in(b, 0, text ? text : "", n);
}

uint32_t As3Bytes_get_bytesAvailable(As3Bytes *b)
{
	return b->position < b->length ? b->length - b->position : 0;
}

int32_t As3Bytes_get(As3Bytes *b, int32_t index)
{
	AS3_SELF(b); /* Flash: TypeError #1009 */
	if (index < 0 || (uint32_t)index >= b->length) {
		return 0;
	}
	if (b->pages == NULL) {
		return (uint8_t)b->data[index];
	}
	const char *page = b->pages[(uint32_t)index / PAGE_BYTES];
	return page != NULL ? (uint8_t)page[(uint32_t)index % PAGE_BYTES] : 0;
}

void As3Bytes_set(As3Bytes *b, int32_t index, int32_t value)
{
	AS3_SELF(b); /* Flash: TypeError #1009 */
	if (index < 0) {
		return;
	}
	if ((uint32_t)index >= b->length) {
		As3Bytes_set_length(b, (uint32_t)index + 1);
	}
	if (b->pages == NULL) {
		own_data(b);
		b->data[index] = (char)(value & 255);
		return;
	}
	uint32_t one = 1;
	char *p = piece_to_write(b, (uint32_t)index, &one);
	*p = (char)(value & 255);
}

static bool little(const As3Bytes *b)
{
	return b->endian != NULL && b->endian[0] == 'l';
}

/* the next n bytes (a copy when they are in two pages) */
static const uint8_t *take(As3Bytes *b, uint32_t n)
{
	if (b->position > b->length || b->length - b->position < n) {
		eof_error();
		return NULL;
	}
	uint32_t at = b->position, some = n;
	b->position += n;
	const char *p = n > 0 ? piece(b, at, &some) : "";
	if (p == NULL || some < n) {
		char *copy = as3_alloc_atomic(n);
		As3Bytes_copyOut(b, at, copy, n);
		p = copy;
	}
	return (const uint8_t *)p;
}

/* room to write n bytes at the position: the array is as long then */
static void make_room(As3Bytes *b, uint32_t n)
{
	if (n > BYTES_MAX || b->position > BYTES_MAX - n) {
		too_big();
	}
	if (b->position + n > b->length) {
		As3Bytes_set_length(b, b->position + n);
	}
}

static void put(As3Bytes *b, const void *src, uint32_t n)
{
	make_room(b, n);
	copy_in(b, b->position, src, n);
	b->position += n;
}

static uint32_t read_uint(As3Bytes *b, int size)
{
	/* (a timeline is read with this, twelve numbers for each placement: a tenth of Alter's frame) */
	const uint8_t *p;
	if (b->pages == NULL && b->position <= b->length && b->length - b->position >= (uint32_t)size) {
		p = (const uint8_t *)b->data + b->position;
		b->position += (uint32_t)size;
	} else {
		p = take(b, (uint32_t)size);
	}
	const bool low = little(b);
	uint32_t v = 0;
	for (int i = 0; i < size; i++)
		v |= (uint32_t)p[low ? i : size - 1 - i] << (8 * i);
	return v;
}

static void write_uint(As3Bytes *b, uint32_t v, int size)
{
	uint8_t out[4];
	for (int i = 0; i < size; i++)
		out[little(b) ? i : size - 1 - i] = (uint8_t)(v >> (8 * i));
	put(b, out, (uint32_t)size);
}

bool As3Bytes_readBoolean(As3Bytes *b) { return *take(b, 1) != 0; }
int32_t As3Bytes_readByte(As3Bytes *b) { return (int8_t)*take(b, 1); }
uint32_t As3Bytes_readUnsignedByte(As3Bytes *b) { return *take(b, 1); }
int32_t As3Bytes_readShort(As3Bytes *b) { return (int16_t)read_uint(b, 2); }
uint32_t As3Bytes_readUnsignedShort(As3Bytes *b) { return read_uint(b, 2); }
int32_t As3Bytes_readInt(As3Bytes *b) { return (int32_t)read_uint(b, 4); }
uint32_t As3Bytes_readUnsignedInt(As3Bytes *b) { return read_uint(b, 4); }

Number As3Bytes_readFloat(As3Bytes *b)
{
	uint32_t v = read_uint(b, 4);
	float f;
	memcpy(&f, &v, 4);
	return f;
}

Number As3Bytes_readDouble(As3Bytes *b)
{
	uint32_t hi, lo;
	if (little(b)) {
		lo = read_uint(b, 4);
		hi = read_uint(b, 4);
	} else {
		hi = read_uint(b, 4);
		lo = read_uint(b, 4);
	}
	uint64_t v = (uint64_t)hi << 32 | lo;
	double d;
	memcpy(&d, &v, 8);
	return d;
}

const char *As3Bytes_readUTFBytes(As3Bytes *b, uint32_t count)
{
	const uint8_t *p = take(b, count);
	if (count >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
		p += 3, count -= 3; /* a UTF-8 byte order mark is not text, as in toString (code scan KS-46) */
	}
	uint32_t zeros = 0;
	for (uint32_t i = 0; i < count; i++) {
		zeros += p[i] == 0;
	}
	char *s = as3_alloc_atomic(count + zeros + 1), *q = s;
	for (uint32_t i = 0; i < count; i++) {
		if (p[i] == 0) { /* internal U+0000 is C0 80 */
			*q++ = (char)0xC0;
			*q++ = (char)0x80;
		} else {
			*q++ = (char)p[i];
		}
	}
	*q = 0;
	return s;
}

const char *As3Bytes_readUTF(As3Bytes *b)
{
	return As3Bytes_readUTFBytes(b, read_uint(b, 2));
}

const char *As3Bytes_readMultiByte(As3Bytes *b, uint32_t length, const char *charSet)
{
	(void)charSet; /* ADAPTATION: the bytes as UTF-8 whatever the character set */
	return As3Bytes_readUTFBytes(b, length);
}

void As3Bytes_readBytes(As3Bytes *b, As3Bytes *bytes, uint32_t offset, uint32_t length)
{
	if (length == 0) {
		length = As3Bytes_get_bytesAvailable(b);
	}
	/* offset + length past the largest ByteArray: an error, not a sum that wraps around and a copy to
	   data + 4 GB (audit AUD-033, T_AuditArgs) */
	if (length > BYTES_MAX || offset > BYTES_MAX - length) {
		too_big();
	}
	if (b->position > b->length || b->length - b->position < length) {
		eof_error();
		return;
	}
	uint32_t from = b->position;
	b->position += length;
	if (offset + length > bytes->length) {
		As3Bytes_set_length(bytes, offset + length);
	}
	copy_between(bytes, offset, b, from, length); /* (the target may be b itself: code scan KS-44) */
}

void As3Bytes_writeBoolean(As3Bytes *b, bool value) { uint8_t v = value ? 1 : 0; put(b, &v, 1); }
void As3Bytes_writeByte(As3Bytes *b, int32_t value) { uint8_t v = (uint8_t)value; put(b, &v, 1); }
void As3Bytes_writeShort(As3Bytes *b, int32_t value) { write_uint(b, (uint32_t)value, 2); }
void As3Bytes_writeInt(As3Bytes *b, int32_t value) { write_uint(b, (uint32_t)value, 4); }
void As3Bytes_writeUnsignedInt(As3Bytes *b, uint32_t value) { write_uint(b, value, 4); }

void As3Bytes_writeFloat(As3Bytes *b, Number value)
{
	float f = (float)value;
	uint32_t v;
	memcpy(&v, &f, 4);
	write_uint(b, v, 4);
}

void As3Bytes_writeDouble(As3Bytes *b, Number value)
{
	uint64_t v;
	memcpy(&v, &value, 8);
	if (little(b)) {
		write_uint(b, (uint32_t)v, 4);
		write_uint(b, (uint32_t)(v >> 32), 4);
	} else {
		write_uint(b, (uint32_t)(v >> 32), 4);
		write_uint(b, (uint32_t)v, 4);
	}
}

/* length in bytes of a C string as UTF-8 with U+0000 written as 0x00 instead of its C0 80 form */
static uint32_t utf_written_len(const char *s)
{
	uint32_t n = 0;
	for (size_t i = 0; s[i]; i++) {
		if ((unsigned char)s[i] == 0xC0 && (unsigned char)s[i + 1] == 0x80) {
			i++;
		}
		n++;
	}
	return n;
}

static void put_utf(As3Bytes *b, const char *value)
{
	const char *s = value ? value : "";
	size_t start = 0, n = strlen(s);
	for (size_t i = 0; i < n; i++) {
		if ((unsigned char)s[i] == 0xC0 && i + 1 < n && (unsigned char)s[i + 1] == 0x80) {
			if (i > start) {
				put(b, s + start, (uint32_t)(i - start));
			}
			uint8_t zero = 0;
			put(b, &zero, 1);
			i++;
			start = i + 1;
		}
	}
	if (n > start) {
		put(b, s + start, (uint32_t)(n - start));
	}
}

void As3Bytes_writeUTFBytes(As3Bytes *b, const char *value)
{
	put_utf(b, value);
}

void As3Bytes_writeUTF(As3Bytes *b, const char *value)
{
	uint32_t n = utf_written_len(value ? value : "");
	if (n > 65535) {
		as3_throw(as3_make_error("RangeError", "Error #2006: The supplied index is out of bounds.", 2006));
		return;
	}
	write_uint(b, n, 2);
	put_utf(b, value);
}

void As3Bytes_writeMultiByte(As3Bytes *b, const char *value, const char *charSet)
{
	(void)charSet;
	As3Bytes_writeUTFBytes(b, value);
}

void As3Bytes_writeBytes(As3Bytes *b, As3Bytes *bytes, uint32_t offset, uint32_t length)
{
	if (offset > bytes->length) {
		return;
	}
	if (length == 0 || length > bytes->length - offset) { /* (offset + length could wrap around) */
		length = bytes->length - offset;
	}
	make_room(b, length);
	copy_between(b, b->position, bytes, offset, length); /* (b and bytes may be the same) */
	b->position += length;
}

void As3Bytes_clear(As3Bytes *b)
{
	As3Bytes_init(b);
	b->length = 0;
	b->position = 0;
	if (b->pages != NULL) { /* the memory goes back, as Flash's clear() does */
		for (uint32_t k = 0; k < b->capacity / PAGE_BYTES; k++)
			as3_gc_drop(b->pages[k]);
		b->pages = NULL, b->capacity = 0;
		As3Bytes_init(b);
	} else if (b->capacity > DOUBLE_MAX) {
		data_gone(b);
		b->capacity = 0;
		As3Bytes_init(b);
	}
	own_data(b);
	b->data[0] = 0;
	b->refs = NULL;
}

const char *As3Bytes_toString(As3Bytes *b)
{
	const char *s = flat(b);
	/* a UTF-8 byte order mark is not part of the text (Flash) */
	if (b->length >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF) {
		s += 3;
	}
	char *out = as3_alloc_atomic(b->length + 1);
	size_t n = strlen(s); /* up to the first NUL, as Flash's toString */
	memcpy(out, s, n);
	out[n] = 0;
	return out;
}

/* ---- writeObject / readObject: AMF3 --------------------------------------------------------- */
/* Flash's AMF3 (objectEncoding 3, the default), so the bytes are the ones Flash writes and a
   readObject of Flash's bytes works: undefined 00, null 01, false 02, true 03, integer 04 (U29, an
   integral Number in [-2^28, 2^28)), double 05, string 06, XML 0B (its text), Array 09 (dense part;
   the associative part is written empty), Object 0A (traits inline; an anonymous object: dynamic, its
   properties; an object of a class: its public variables as sealed members, read back as an Object, as
   Flash does for a class without registerClassAlias), ByteArray 0C. Strings and objects use AMF3's
   reference tables (a shared or cyclic object is written once). A function, a class or an engine value
   is written as undefined (Flash leaves functions out). Before 2026-11-22 this was a format of this
   runtime only, and an object of a class was kept by reference (no copy).
   U+0000 (kept as C0 80 in a C string) is the byte 00 in AMF. */

enum {
	AMF_UNDEF = 0x00, AMF_NULL = 0x01, AMF_FALSE = 0x02, AMF_TRUE = 0x03, AMF_INT = 0x04, AMF_DOUBLE = 0x05,
	AMF_STRING = 0x06, AMF_XMLDOC = 0x07, AMF_DATE = 0x08, AMF_ARRAY = 0x09, AMF_OBJECT = 0x0A, AMF_XML = 0x0B,
	AMF_BYTES = 0x0C
};

typedef struct AmfWriter {
	As3Bytes *b;
	As3List *strings; /* the strings written (any_str), in order: their index is the reference */
	As3List *objects; /* the objects written (pointers as raw values) */
} AmfWriter;

static void amf_u8(As3Bytes *b, uint32_t v)
{
	uint8_t c = (uint8_t)v;
	put(b, &c, 1);
}

static void amf_u29(As3Bytes *b, uint32_t v)
{
	v &= 0x1FFFFFFFu;
	if (v < 0x80) {
		amf_u8(b, v);
	} else if (v < 0x4000) {
		amf_u8(b, (v >> 7) | 0x80);
		amf_u8(b, v & 0x7F);
	} else if (v < 0x200000) {
		amf_u8(b, (v >> 14) | 0x80);
		amf_u8(b, ((v >> 7) & 0x7F) | 0x80);
		amf_u8(b, v & 0x7F);
	} else {
		amf_u8(b, (v >> 22) | 0x80);
		amf_u8(b, ((v >> 15) & 0x7F) | 0x80);
		amf_u8(b, ((v >> 8) & 0x7F) | 0x80);
		amf_u8(b, v & 0xFF);
	}
}

static uint32_t amf_read_u29(As3Bytes *b)
{
	uint32_t v = 0;
	for (int i = 0; i < 3; i++) {
		uint8_t c = *take(b, 1);
		if (!(c & 0x80)) {
			return (v << 7) | c;
		}
		v = (v << 7) | (c & 0x7F);
	}
	return (v << 8) | *take(b, 1);
}

static void amf_double(As3Bytes *b, Number d)
{
	uint64_t bits;
	memcpy(&bits, &d, 8);
	uint8_t o[8];
	for (int i = 0; i < 8; i++)
		o[i] = (uint8_t)(bits >> (56 - 8 * i));
	put(b, o, 8);
}

static Number amf_read_double(As3Bytes *b)
{
	const uint8_t *p = take(b, 8);
	uint64_t bits = 0;
	for (int i = 0; i < 8; i++)
		bits = (bits << 8) | p[i];
	Number d;
	memcpy(&d, &bits, 8);
	return d;
}

static int32_t amf_index_of(const As3List *l, Any v)
{
	for (uint32_t i = 0; l != NULL && i < l->length; i++)
		if (LIST_AT(l, i).u.p == v.u.p && LIST_AT(l, i).tag == v.tag) {
			return (int32_t)i;
		}
	return -1;
}

/* a string without its marker (UTF-8-vr): a reference, or its length << 1 | 1 and its bytes */
static void amf_string(AmfWriter *w, const char *s)
{
	if (s[0] == 0) {
		amf_u8(w->b, 0x01); /* "" is never a reference */
		return;
	}
	for (uint32_t i = 0; i < w->strings->length; i++)
		if (strcmp(LIST_AT(w->strings, i).u.s, s) == 0) {
			amf_u29(w->b, i << 1);
			return;
		}
	List_push(w->strings, any_str(s));
	/* C0 80 (U+0000 here) is the byte 00 in AMF */
	size_t n = strlen(s), out = 0;
	for (size_t i = 0; i < n; i++, out++)
		if ((unsigned char)s[i] == 0xC0 && i + 1 < n && (unsigned char)s[i + 1] == 0x80) {
			i++; /* two bytes here, one in AMF */
		}
	amf_u29(w->b, ((uint32_t)out << 1) | 1);
	for (size_t i = 0; i < n; i++) {
		if ((unsigned char)s[i] == 0xC0 && i + 1 < n && (unsigned char)s[i + 1] == 0x80) {
			amf_u8(w->b, 0);
			i++;
		} else {
			amf_u8(w->b, (unsigned char)s[i]);
		}
	}
}

static void amf_value(AmfWriter *w, Any v, int depth);

/* an object already written: its reference; else it is added to the table. true: written as a reference */
static bool amf_object_ref(AmfWriter *w, Any v)
{
	int32_t at = amf_index_of(w->objects, v);
	if (at >= 0) {
		amf_u29(w->b, (uint32_t)at << 1);
		return true;
	}
	List_push(w->objects, v);
	return false;
}

const As3ClassInfo *as3_class_info(const As3Class *klass); /* as3rt.c */

static void amf_class_object(AmfWriter *w, Any v, const As3Class *klass, int depth)
{
	/* the public variables of the class and its parents: sealed members, in that order */
	const char *names[256];
	uint32_t count = 0;
	for (const As3Class *k = klass; k != NULL; k = k->super) {
		const As3ClassInfo *ci = as3_class_info(k);
		for (uint32_t i = 0; ci != NULL && i < ci->fieldCount && count < 256; i++) {
			const As3FieldInfo *f = &ci->fields[i];
			if (f->access == 0 && f->address == NULL) {
				names[count++] = f->name;
			}
		}
	}
	amf_u29(w->b, 0x03 | (count << 4)); /* inline object, inline traits, not externalizable, sealed */
	amf_string(w, "");                    /* no class alias: read back as an Object */
	for (uint32_t i = 0; i < count; i++)
		amf_string(w, names[i]);
	for (uint32_t i = 0; i < count; i++)
		amf_value(w, dyn_get(v, names[i]), depth + 1);
}

static void amf_value(AmfWriter *w, Any v, int depth)
{
	As3Bytes *b = w->b;
	switch (v.tag) {
	case ANY_T_UNDEF: amf_u8(b, AMF_UNDEF); return;
	case ANY_T_NULL: amf_u8(b, AMF_NULL); return;
	case ANY_T_BOOL: amf_u8(b, any_to_bool(v) ? AMF_TRUE : AMF_FALSE); return;
	case ANY_T_NUM: {
		Number d = v.u.n;
		if (d == as3_floor(d) && d >= -268435456.0 && d <= 268435455.0 && !(d == 0 && signbit(d))) {
			amf_u8(b, AMF_INT);
			amf_u29(b, (uint32_t)(int32_t)d);
		} else {
			amf_u8(b, AMF_DOUBLE);
			amf_double(b, d);
		}
		return;
	}
	case ANY_T_STR: amf_u8(b, AMF_STRING); amf_string(w, v.u.s); return;
	case ANY_T_POINT: case ANY_T_RECT: case ANY_T_MATRIX: case ANY_T_COLOR: {
		/* flash.geom's: their Numbers */
		amf_u8(b, AMF_OBJECT);
		if (amf_object_ref(w, v)) {
			return;
		}
		int count;
		const char *const *keys = as3_geom_names(v.tag, &count);
		const Number *n = v.u.p;
		amf_u29(b, 0x03 | ((uint32_t)count << 4));
		amf_string(w, "");
		for (int i = 0; i < count; i++)
			amf_string(w, keys[i]);
		for (int i = 0; i < count; i++)
			amf_value(w, any_num(n[i]), depth + 1);
		return;
	}
	case ANY_T_OBJ: break;
	default: amf_u8(b, AMF_UNDEF); return; /* a class, a function, an engine value */
	}
	if (depth > 256) {
		amf_u8(b, AMF_NULL);
		return;
	}
	const As3Class *k = ((As3Object *)v.u.p)->klass;
	if (k == &As3Xml_class) {
		amf_u8(b, AMF_XML);
		if (amf_object_ref(w, v)) {
			return;
		}
		const char *text = Xml_toXMLString(v.u.p);
		uint32_t n = (uint32_t)strlen(text);
		amf_u29(b, (n << 1) | 1);
		put(b, text, n);
		return;
	}
	if (k == &As3List_class) {
		amf_u8(b, AMF_ARRAY);
		if (amf_object_ref(w, v)) {
			return;
		}
		const As3List *l = v.u.p;
		amf_u29(b, (l->length << 1) | 1);
		amf_u8(b, 0x01); /* no associative part */
		for (uint32_t i = 0; i < l->length; i++)
			amf_value(w, LIST_AT(l, i), depth + 1);
		return;
	}
	if (k == &As3Dict_class) {
		amf_u8(b, AMF_OBJECT);
		if (amf_object_ref(w, v)) {
			return;
		}
		const As3Dict *d = v.u.p;
		as3_dict_purge_weak((As3Dict *)d);
		amf_u29(b, 0x0B); /* inline object, inline traits, dynamic, no sealed members */
		amf_string(w, "");
		for (uint32_t i = 0; i < d->length; i++)
			if (d->keys[i] != NULL && d->keys[i][0] != 0 && d->values[i].tag != ANY_T_CLASS) {
				amf_string(w, d->keys[i]);
				amf_value(w, d->values[i], depth + 1);
			}
		amf_u8(b, 0x01); /* the end of the dynamic members */
		return;
	}
	if (as3_is_bytes_class(k)) {
		amf_u8(b, AMF_BYTES);
		if (amf_object_ref(w, v)) {
			return;
		}
		As3Bytes *src = v.u.p;
		uint32_t n = src->length;
		amf_u29(b, (n << 1) | 1);
		if (n > 0) {
			As3Bytes_writeBytes(b, src, 0, n);
		}
		return;
	}
	amf_u8(b, AMF_OBJECT);
	if (amf_object_ref(w, v)) {
		return;
	}
	amf_class_object(w, v, k, depth);
}

typedef struct AmfReader {
	As3Bytes *b;
	As3List *strings, *objects, *traits; /* traits: a List [dynamic, name, name...] each */
	int depth; /* values being read inside each other (amf_read_value) */
} AmfReader;

/* ADAPTATION: AMF values nested deeper than this are refused (#2006). The reader called itself once a level:
   a damaged or hostile save of a few kilobytes overflowed the C stack (code scan KS-47; the 3DS stack is
   small). Saves nest a few levels. */
#define AMF_MAX_DEPTH 200

static const char *amf_read_string(AmfReader *r)
{
	uint32_t h = amf_read_u29(r->b);
	if (!(h & 1)) {
		uint32_t at = h >> 1;
		if (at >= r->strings->length) {
			as3_throw(as3_make_error("RangeError", "Error #2006: The supplied index is out of bounds.", 2006));
		}
		return LIST_AT(r->strings, at).u.s;
	}
	uint32_t n = h >> 1;
	const uint8_t *p = take(r->b, n);
	uint32_t zeros = 0;
	for (uint32_t i = 0; i < n; i++)
		zeros += p[i] == 0;
	char *s = as3_alloc_atomic(n + zeros + 1), *q = s;
	for (uint32_t i = 0; i < n; i++) {
		if (p[i] == 0) {
			*q++ = (char)0xC0;
			*q++ = (char)0x80;
		} else {
			*q++ = (char)p[i];
		}
	}
	*q = 0;
	if (n > 0) {
		List_push(r->strings, any_str(s));
	}
	return s;
}

static Any amf_read_value(AmfReader *r);

static Any amf_read_object(AmfReader *r)
{
	uint32_t h = amf_read_u29(r->b);
	if (!(h & 1)) {
		uint32_t at = h >> 1;
		return at < r->objects->length ? LIST_AT(r->objects, at) : ANY_UNDEF;
	}
	As3List *traits;
	if (!(h & 2)) {
		uint32_t at = h >> 2;
		if (at >= r->traits->length) {
			as3_throw(as3_make_error("RangeError", "Error #2006: The supplied index is out of bounds.", 2006));
		}
		traits = LIST_AT(r->traits, at).u.p;
	} else {
		if (h & 4) { /* externalizable: needs the class's readExternal */
			as3_throw(as3_make_error("Error", "Error #2006: readObject: an externalizable object is not supported.", 2006));
		}
		traits = List_new();
		List_push(traits, any_bool((h & 8) != 0));
		(void)amf_read_string(r); /* the class alias: the object is read as an Object */
		uint32_t sealed = h >> 4;
		for (uint32_t i = 0; i < sealed; i++)
			List_push(traits, any_str(amf_read_string(r)));
		List_push(r->traits, any_obj(traits));
	}
	As3Dict *d = Dict_new();
	List_push(r->objects, any_obj(d));
	for (uint32_t i = 1; i < traits->length; i++)
		Dict_set(d, LIST_AT(traits, i), amf_read_value(r));
	if (any_to_bool(LIST_AT(traits, 0))) {
		for (;;) {
			const char *key = amf_read_string(r);
			if (key[0] == 0) {
				break;
			}
			Dict_set(d, any_str(key), amf_read_value(r));
		}
	}
	return any_obj(d);
}

static Any amf_read_value_in(AmfReader *r);

static Any amf_read_value(AmfReader *r)
{
	if (r->depth >= AMF_MAX_DEPTH) {
		as3_throw(as3_make_error("Error", "Error #2006: readObject: AMF values nested too deeply.", 2006));
	}
	r->depth++;
	Any v = amf_read_value_in(r);
	r->depth--;
	return v;
}

static Any amf_read_value_in(AmfReader *r)
{
	As3Bytes *b = r->b;
	uint8_t marker = *take(b, 1);
	switch (marker) {
	case AMF_UNDEF: return ANY_UNDEF;
	case AMF_NULL: return ANY_NULL;
	case AMF_FALSE: return any_bool(false);
	case AMF_TRUE: return any_bool(true);
	case AMF_INT: {
		uint32_t v = amf_read_u29(b);
		return any_num((Number)((v & 0x10000000u) ? (int32_t)(v | 0xE0000000u) : (int32_t)v));
	}
	case AMF_DOUBLE: return any_num(amf_read_double(b));
	case AMF_STRING: return any_str(amf_read_string(r));
	case AMF_XML: case AMF_XMLDOC: {
		uint32_t h = amf_read_u29(b);
		if (!(h & 1)) {
			return (h >> 1) < r->objects->length ? LIST_AT(r->objects, h >> 1) : ANY_UNDEF;
		}
		uint32_t n = h >> 1;
		char *s = as3_alloc_atomic(n + 1);
		memcpy(s, take(b, n), n);
		s[n] = 0;
		Any x = any_obj(Xml_parse(s));
		List_push(r->objects, x);
		return x;
	}
	case AMF_DATE: {
		uint32_t h = amf_read_u29(b);
		if (!(h & 1)) {
			return (h >> 1) < r->objects->length ? LIST_AT(r->objects, h >> 1) : ANY_UNDEF;
		}
		Any t = any_num(amf_read_double(b));
		List_push(r->objects, t); /* ADAPTATION: the time in milliseconds (Date is a class of the program) */
		return t;
	}
	case AMF_ARRAY: {
		uint32_t h = amf_read_u29(b);
		if (!(h & 1)) {
			return (h >> 1) < r->objects->length ? LIST_AT(r->objects, h >> 1) : ANY_UNDEF;
		}
		As3List *l = List_new();
		List_push(r->objects, any_obj(l));
		for (;;) { /* the associative part: name / value pairs up to "" (kept as Array properties: dropped) */
			const char *key = amf_read_string(r);
			if (key[0] == 0) {
				break;
			}
			(void)amf_read_value(r);
		}
		for (uint32_t i = 0; i < (h >> 1); i++)
			List_push(l, amf_read_value(r));
		return any_obj(l);
	}
	case AMF_OBJECT: return amf_read_object(r);
	case AMF_BYTES: {
		uint32_t h = amf_read_u29(b);
		if (!(h & 1)) {
			return (h >> 1) < r->objects->length ? LIST_AT(r->objects, h >> 1) : ANY_UNDEF;
		}
		As3Bytes *out = As3Bytes_new();
		List_push(r->objects, any_obj(out));
		uint32_t n = h >> 1;
		const uint8_t *p = take(b, n);
		put(out, p, n);
		out->position = 0;
		return any_obj(out);
	}
	}
	as3_throw(as3_make_error("Error", "Error #2006: readObject: not AMF3 data.", 2006));
	return ANY_UNDEF;
}

/* objectEncoding = 0 (AMF0): ADAPTATION, not supported; an error that says so instead of AMF3 bytes
   under the AMF0 name (audit F3DS-06, 2026-11-25). Every new ByteArray starts at 3 (As3Bytes_init);
   no ported game sets 0 (Kingdom's Mochi code sets AMF3). */
static void amf0_refused(const As3Bytes *b)
{
	if (b->objectEncoding == 0) {
		as3_throw(as3_make_error("Error", "Error #2006: ByteArray.objectEncoding 0 (AMF0) is not supported here (ADAPTATION: AMF3 only).", 2006));
	}
}

void As3Bytes_writeObject(As3Bytes *b, Any object)
{
	amf0_refused(b);
	AmfWriter w = {b, List_new(), List_new()};
	amf_value(&w, object, 0);
}

Any As3Bytes_readObject(As3Bytes *b)
{
	amf0_refused(b);
	AmfReader r = {b, List_new(), List_new(), List_new()};
	return amf_read_value(&r);
}

/* ---- compression ----------------------------------------------------------------------------- */

/* inflate (RFC 1951). Table-driven: a code of up to FAST_BITS bits is one table look-up, longer ones are
   decoded canonically from there; bits come from a 32-bit buffer. The first version read one bit per
   step of the code tree and grew its output a byte at a time: fine for a ByteArray, too slow to unpack
   the deflated picture files of translated games (tools/port.py, 2026-11-23) on the 3DS's CPU.
   Output: a block of the collector that doubles (ByteArray), or a fixed buffer of a known size. */
#define FAST_BITS 10
typedef struct Huff {
	uint16_t fast[1 << FAST_BITS]; /* by the next FAST_BITS bits: symbol | length << 9, 0 = longer code */
	uint16_t counts[16];
	uint16_t symbols[320];
} Huff;

typedef struct Inflate {
	const uint8_t *in;
	uint32_t inLen, inPos;
	uint32_t bitBuf;
	int bitCount;
	uint8_t *out;
	uint32_t outLen, outCap;
	bool fixed; /* out is the caller's buffer of outCap bytes: more output is an error */
	bool error;
	size_t (*read)(void *arg, uint8_t *to, size_t n); /* as3_inflate_read: `in` is inflateChunk, filled again and again */
	void *arg;
	Huff *codes; /* three of them; NULL: the ones of the main thread (large: not on its small stack) */
} Inflate;
static AS3_PLAIN Huff inflateCodes[3];
enum { INFLATE_CHUNK = 16384, INFLATE_BACK = 8 }; /* (BACK: a stored block gives the bit buffer's bytes back) */
static AS3_PLAIN uint8_t inflateChunk[INFLATE_CHUNK + 2 * INFLATE_BACK];

/* the next piece behind what is left of this one. false: there is none */
static bool more_in(Inflate *s)
{
	if (s->read == NULL || s->inPos > s->inLen) {
		return false;
	}
	uint32_t from = s->inPos > INFLATE_BACK ? s->inPos - INFLATE_BACK : 0, kept = s->inLen - from;
	memmove(inflateChunk, inflateChunk + from, kept);
	size_t got = s->read(s->arg, inflateChunk + kept, INFLATE_CHUNK);
	s->inPos -= from;
	s->inLen = kept + (uint32_t)got;
	if (got == 0) {
		s->read = NULL;
	}
	return got != 0;
}

static inline void refill(Inflate *s)
{
	while (s->bitCount <= 24) {
		if (s->inPos < s->inLen || more_in(s)) {
			s->bitBuf |= (uint32_t)s->in[s->inPos] << s->bitCount;
		} else if (s->inPos >= s->inLen + 4) { /* read well past the end: the data is cut */
			s->error = true;
			return;
		}
		s->inPos++; /* past the end: zero bits (a code may peek past the last byte) */
		s->bitCount += 8;
	}
}

static int bits(Inflate *s, int n)
{
	if (n == 0) {
		return 0;
	}
	if (s->bitCount < n) {
		refill(s);
	}
	int v = (int)(s->bitBuf & ((1u << n) - 1));
	s->bitBuf >>= n;
	s->bitCount -= n;
	return v;
}

static bool out_room(Inflate *s, uint32_t n)
{
	if (s->outLen + n <= s->outCap) {
		return true;
	}
	if (s->fixed || n > BYTES_MAX - s->outLen) {
		/* past the largest ByteArray: an error (#2058). The doubling wrapped to 0 past 2 GB and looped
		   for ever (a compressed bomb: code scan KS-45) */
		s->error = true;
		return false;
	}
	uint32_t oldCap = s->outCap;
	uint8_t *old = s->out;
	uint32_t cap = oldCap ? oldCap : 1024;
	while (cap < s->outLen + n)
		cap *= 2;
	uint8_t *o = as3_alloc_atomic(cap); /* raw decompressed bytes hold no pointers */
	if (s->outLen) {
		memcpy(o, old, s->outLen);
	}
	s->out = o;
	s->outCap = cap;
	if (old != NULL && oldCap >= 16u * 1024u) {
		as3_gc_drop(old);
	}
	return true;
}

static uint32_t reverse_bits(uint32_t v, int n)
{
	uint32_t r = 0;
	for (int i = 0; i < n; i++, v >>= 1)
		r = (r << 1) | (v & 1);
	return r;
}

static void huff_build(Huff *h, const uint8_t *lengths, int n)
{
	uint16_t offs[16], next[16];
	memset(h->counts, 0, sizeof h->counts);
	memset(h->fast, 0, sizeof h->fast);
	for (int i = 0; i < n; i++)
		h->counts[lengths[i]]++;
	h->counts[0] = 0;
	offs[1] = 0;
	for (int i = 1; i < 15; i++)
		offs[i + 1] = offs[i] + h->counts[i];
	for (int i = 0; i < n; i++)
		if (lengths[i]) {
			h->symbols[offs[lengths[i]]++] = (uint16_t)i;
		}
	/* the canonical codes (RFC 1951 3.2.2), stored bit-reversed: the stream gives a code's first bit first */
	uint32_t code = 0;
	for (int len = 1; len < 16; len++) {
		next[len] = (uint16_t)code;
		code = (code + h->counts[len]) << 1;
	}
	for (int i = 0; i < n; i++) {
		int len = lengths[i];
		if (len == 0 || len > FAST_BITS) {
			continue;
		}
		uint32_t r = reverse_bits(next[len]++, len);
		for (uint32_t k = r; k < (1u << FAST_BITS); k += 1u << len)
			h->fast[k] = (uint16_t)(i | len << 9);
	}
}

static int huff_decode(Inflate *s, const Huff *h)
{
	if (s->bitCount < 16) {
		refill(s);
	}
	uint16_t e = h->fast[s->bitBuf & ((1u << FAST_BITS) - 1)];
	if (e != 0) {
		int len = e >> 9;
		s->bitBuf >>= len;
		s->bitCount -= len;
		return e & 511;
	}
	/* a longer code: canonically, a bit at a time */
	int code = 0, first = 0, index = 0;
	for (int len = 1; len < 16; len++) {
		code |= (int)(s->bitBuf & 1);
		s->bitBuf >>= 1;
		s->bitCount--;
		int count = h->counts[len];
		if (code - count < first) {
			return h->symbols[index + (code - first)];
		}
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	s->error = true;
	return -1;
}

static const uint16_t LEN_BASE[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t LEN_EXTRA[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t DIST_BASE[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
	4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t DIST_EXTRA[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

/* a code longer than FAST_BITS bits at the start of v: its symbol, its length in *len. -1: there is none */
static int huff_long(const Huff *h, uint32_t v, int *len)
{
	int code = 0, first = 0, index = 0;
	for (int n = 1; n < 16; n++, v >>= 1) {
		code |= (int)(v & 1);
		int count = h->counts[n];
		if (code - count < first) {
			*len = n;
			return h->symbols[index + (code - first)];
		}
		index += count;
		first = (first + count) << 1;
		code <<= 1;
	}
	return -1;
}

/* The codes of a block while a whole one surely fits in the input and the output that are there: no check for each byte, the
   bits in a register, copies four bytes at a time. It stops before a code that it does not take (the end of the block, bad
   data, the last bytes): inflate_block goes on from there. */
static void inflate_quick(Inflate *s, const Huff *lit, const Huff *dist)
{
	enum { IN_ROOM = 16, OUT_ROOM = 258 + 4 };
	if (s->inPos + IN_ROOM > s->inLen || s->outCap < OUT_ROOM || s->outLen > s->outCap - OUT_ROOM) {
		return;
	}
	const uint8_t *in = s->in + s->inPos, *inEnd = s->in + s->inLen - IN_ROOM;
	uint8_t *out = s->out + s->outLen, *outEnd = s->out + s->outCap - OUT_ROOM;
	uint32_t buf = s->bitBuf;
	int count = s->bitCount;
#define QUICK_BITS(n) \
	if (count < (n)) { \
		const uint32_t word = as3_load4(in); \
		buf |= word << count; \
		in += (31 - count) >> 3; \
		count |= 24; \
	}
	while (in <= inEnd && out <= outEnd) {
		QUICK_BITS(20)
		const uint8_t *in0 = in; /* before this code */
		uint32_t buf0 = buf;
		int count0 = count, n;
		int sym = lit->fast[buf & ((1u << FAST_BITS) - 1)];
		if (sym != 0) {
			n = sym >> 9;
			sym &= 511;
		} else {
			sym = huff_long(lit, buf, &n);
			if (sym < 0) {
				break;
			}
		}
		if (sym == 256 || sym > 285) {
			break;
		}
		buf >>= n;
		count -= n;
		if (sym < 256) {
			*out++ = (uint8_t)sym;
			continue;
		}
		sym -= 257;
		n = LEN_EXTRA[sym];
		uint32_t len = LEN_BASE[sym] + (buf & ((1u << n) - 1));
		buf >>= n;
		count -= n;
		QUICK_BITS(15)
		int ds = dist->fast[buf & ((1u << FAST_BITS) - 1)];
		if (ds != 0) {
			n = ds >> 9;
			ds &= 511;
		} else {
			ds = huff_long(dist, buf, &n);
		}
		uint32_t d = 0;
		if (ds >= 0 && ds < 30) {
			buf >>= n;
			count -= n;
			n = DIST_EXTRA[ds];
			QUICK_BITS(n)
			d = DIST_BASE[ds] + (buf & ((1u << n) - 1));
			buf >>= n;
			count -= n;
		}
		if (d == 0 || d > (uint32_t)(out - s->out)) { /* bad data: inflate_block says so */
			in = in0;
			buf = buf0;
			count = count0;
			break;
		}
		const uint8_t *from = out - d;
		uint8_t *end = out + len;
		if (len >= 32 && d >= len) { /* (rows alike: a picture in one colour. Word by word it was 9 cycles a byte, littleFoot, 2026-12-31) */
			memcpy(out, from, len);
			out = end;
		} else if (d >= 4) {
			do { /* (up to three bytes too many: OUT_ROOM) */
				as3_store4(out, as3_load4(from));
				out += 4;
				from += 4;
			} while (out < end);
			out = end;
		} else if (d == 1) {
			memset(out, from[0], len);
			out = end;
		} else {
			while (out < end) {
				*out++ = *from++;
			}
		}
	}
#undef QUICK_BITS
	s->inPos = (uint32_t)(in - s->in);
	s->outLen = (uint32_t)(out - s->out);
	s->bitBuf = count < 32 ? buf & ((1u << count) - 1) : buf; /* (above count: bits of the bytes still at inPos) */
	s->bitCount = count;
}

static void inflate_block(Inflate *s, const Huff *lit, const Huff *dist)
{
	for (;;) {
		inflate_quick(s, lit, dist);
		int sym = huff_decode(s, lit);
		if (s->error || sym == 256) {
			return;
		}
		if (sym < 256) {
			if (s->outLen == s->outCap && !out_room(s, 1)) {
				return;
			}
			s->out[s->outLen++] = (uint8_t)sym;
			continue;
		}
		sym -= 257;
		if (sym >= 29) {
			s->error = true;
			return;
		}
		int len = LEN_BASE[sym] + bits(s, LEN_EXTRA[sym]);
		int ds = huff_decode(s, dist);
		if (s->error || ds < 0 || ds >= 30) {
			s->error = true;
			return;
		}
		uint32_t d = DIST_BASE[ds] + (uint32_t)bits(s, DIST_EXTRA[ds]);
		if (d > s->outLen || !out_room(s, (uint32_t)len)) {
			s->error = true;
			return;
		}
		uint8_t *o = s->out + s->outLen;
		const uint8_t *from = o - d;
		for (int i = 0; i < len; i++) /* byte by byte: a copy may overlap what it makes (a run) */
			o[i] = from[i];
		s->outLen += (uint32_t)len;
	}
}

static bool inflate_raw(Inflate *s)
{
	Huff *codes = s->codes != NULL ? s->codes : inflateCodes, *lit = &codes[0], *dist = &codes[1], *clh = &codes[2];
	int last;
	do {
		last = bits(s, 1);
		int type = bits(s, 2);
		if (type == 0) {
			/* stored: to the next byte; the bytes already in the bit buffer go back */
			uint32_t unread = (uint32_t)(s->bitCount / 8);
			s->inPos -= unread;
			s->bitBuf = 0, s->bitCount = 0;
			while (s->inPos + 4 > s->inLen) {
				if (!more_in(s)) {
					return false;
				}
			}
			uint32_t len = s->in[s->inPos] | (uint32_t)s->in[s->inPos + 1] << 8;
			uint32_t nlen = s->in[s->inPos + 2] | (uint32_t)s->in[s->inPos + 3] << 8;
			if ((len ^ 0xFFFFu) != nlen) {
				s->error = true;
				return false;
			}
			s->inPos += 4;
			if ((s->read == NULL && s->inPos + len > s->inLen) || !out_room(s, len)) {
				return false;
			}
			while (len > 0) {
				uint32_t n = s->inLen - s->inPos < len ? s->inLen - s->inPos : len;
				if (n == 0 && !more_in(s)) {
					return false;
				}
				memcpy(s->out + s->outLen, s->in + s->inPos, n);
				s->outLen += n;
				s->inPos += n;
				len -= n;
			}
		} else if (type == 1 || type == 2) {
			uint8_t lengths[320] = {0};
			if (type == 1) {
				int i = 0;
				for (; i < 144; i++) lengths[i] = 8;
				for (; i < 256; i++) lengths[i] = 9;
				for (; i < 280; i++) lengths[i] = 7;
				for (; i < 288; i++) lengths[i] = 8;
				huff_build(lit, lengths, 288);
				for (i = 0; i < 30; i++) lengths[i] = 5;
				huff_build(dist, lengths, 30);
			} else {
				int hlit = bits(s, 5) + 257, hdist = bits(s, 5) + 1, hclen = bits(s, 4) + 4;
				static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
				uint8_t cl[19] = {0};
				for (int i = 0; i < hclen; i++)
					cl[order[i]] = (uint8_t)bits(s, 3);
				if (s->error) {
					return false;
				}
				huff_build(clh, cl, 19);
				int n = 0;
				while (n < hlit + hdist && !s->error) {
					int sym = huff_decode(s, clh);
					if (sym < 0) {
						return false;
					}
					if (sym < 16) {
						lengths[n++] = (uint8_t)sym;
					} else {
						int rep = 0;
						uint8_t val = 0;
						if (sym == 16) {
							if (n == 0) { return false; }
							val = lengths[n - 1];
							rep = 3 + bits(s, 2);
						} else if (sym == 17) {
							rep = 3 + bits(s, 3);
						} else {
							rep = 11 + bits(s, 7);
						}
						if (s->error) {
							return false;
						}
						while (rep-- && n < hlit + hdist)
							lengths[n++] = val;
					}
				}
				if (s->error || n != hlit + hdist) {
					return false;
				}
				huff_build(lit, lengths, hlit);
				huff_build(dist, lengths + hlit, hdist);
			}
			inflate_block(s, lit, dist);
		} else {
			return false;
		}
		if (s->error) {
			return false;
		}
	} while (!last);
	return true;
}

/* raw deflate data -> exactly outLen bytes at out (as3.h). false: bad data, or not that many bytes */
bool as3_inflate_into(const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen)
{
	return as3_inflate_apart(NULL, in, inLen, out, outLen);
}

bool as3_inflate_read(size_t (*read)(void *arg, uint8_t *to, size_t n), void *arg, uint8_t *out, size_t outLen)
{
	Inflate s = {0};
	s.in = inflateChunk;
	s.read = read;
	s.arg = arg;
	s.out = out;
	s.outCap = (uint32_t)outLen;
	s.fixed = true;
	return inflate_raw(&s) && s.outLen == outLen;
}

size_t as3_inflate_work(void)
{
	return 3 * sizeof(Huff);
}

bool as3_inflate_apart(void *work, const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen)
{
	Inflate s = {0};
	s.codes = work;
	s.in = in;
	s.inLen = (uint32_t)inLen;
	s.out = out;
	s.outCap = (uint32_t)outLen;
	s.fixed = true;
	return inflate_raw(&s) && s.outLen == outLen;
}

static void replace_data(As3Bytes *b, const uint8_t *data, uint32_t n)
{
	As3Bytes_set_length(b, 0);
	As3Bytes_set_length(b, n);
	copy_in(b, 0, data, n);
	b->position = 0;
}

static uint32_t adler32_of(const uint8_t *p, uint32_t n)
{
	uint32_t a = 1, c = 0;
	for (uint32_t i = 0; i < n; i++) {
		a = (a + p[i]) % 65521;
		c = (c + a) % 65521;
	}
	return c << 16 | a;
}

static void decompress(As3Bytes *b, bool zlib)
{
	As3Bytes_init(b);
	if (b->length == 0) { /* nothing gives nothing, no #2058 (avmplus ByteArray::UncompressViaZlibVariant) */
		return;
	}
	Inflate s = {0};
	bool copiedIn = b->pages != NULL;
	uint32_t inLen = b->length;
	s.in = (const uint8_t *)flat(b);
	s.inLen = inLen;
	bool ok = true;
	if (zlib) {
		if (s.inLen < 6) {
			ok = false;
		} else {
			uint8_t cmf = s.in[0], flg = s.in[1];
			if ((cmf & 0x0F) != 8 || (cmf >> 4) > 7 || (((uint32_t)cmf << 8) | flg) % 31 != 0 || (flg & 0x20) != 0) {
				ok = false;
			} else {
				s.inPos = 2;
			}
		}
	}
	if (ok && !inflate_raw(&s)) {
		ok = false;
	}
	if (ok && zlib) {
		uint32_t unread = (uint32_t)(s.bitCount / 8);
		uint32_t at = s.inPos >= unread ? s.inPos - unread : 0;
		if (at + 4 > s.inLen) {
			ok = false;
		} else {
			uint32_t want = (uint32_t)s.in[at] << 24 | (uint32_t)s.in[at + 1] << 16 | (uint32_t)s.in[at + 2] << 8 | s.in[at + 3];
			uint32_t got = adler32_of(s.out != NULL ? s.out : (const uint8_t *)"", s.outLen);
			if (want != got) {
				ok = false;
			}
		}
	}
	if (!ok) {
		if (copiedIn && inLen >= 16u * 1024u) {
			as3_gc_drop((void *)s.in);
		}
		if (s.out != NULL && s.outCap >= 16u * 1024u) {
			as3_gc_drop(s.out);
		}
		as3_throw(as3_make_error("IOError", "Error #2058: There was an error decompressing the data.", 2058));
		return;
	}
	replace_data(b, s.out ? s.out : (const uint8_t *)"", s.outLen);
	if (copiedIn && inLen >= 16u * 1024u) {
		as3_gc_drop((void *)s.in);
	}
	if (s.out != NULL && s.outCap >= 16u * 1024u) {
		as3_gc_drop(s.out);
	}
}

/* deflate with the fixed Huffman codes (RFC 1951 3.2.6) and LZ77 matches found through a hash of the
   next 3 bytes: compress() and deflate() made data smaller than it was, as Flash's do (they wrote stored
   blocks only, a little larger than the data). One block; NULL when it would not be smaller than stored
   blocks (data that does not repeat), or when there is no memory for the match tables */
typedef struct Deflate {
	uint8_t *out;
	uint32_t o, cap;
	uint32_t bits;
	int count;
} Deflate;

enum { DEFLATE_WINDOW = 32768, DEFLATE_HASH = 1 << 15, DEFLATE_CHAIN = 64, DEFLATE_MIN = 3, DEFLATE_MAX = 258 };

/* (LEN_BASE, LEN_EXTRA, DIST_BASE and DIST_EXTRA: the tables of inflate above) */

/* n bits of v, the first bit first (the extra bits of a length or distance) */
static void deflate_bits(Deflate *d, uint32_t v, int n)
{
	d->bits |= v << d->count;
	d->count += n;
	while (d->count >= 8) {
		if (d->o < d->cap) {
			d->out[d->o] = (uint8_t)d->bits;
		}
		d->o++;
		d->bits >>= 8;
		d->count -= 8;
	}
}

/* a Huffman code of n bits: its first bit is the code's highest */
static void deflate_code(Deflate *d, uint32_t code, int n)
{
	uint32_t r = 0;
	for (int i = 0; i < n; i++) {
		r = (r << 1) | ((code >> i) & 1);
	}
	deflate_bits(d, r, n);
}

static void deflate_symbol(Deflate *d, int s)
{
	if (s < 144) {
		deflate_code(d, 0x30 + (uint32_t)s, 8);
	} else if (s < 256) {
		deflate_code(d, 0x190 + (uint32_t)(s - 144), 9);
	} else if (s < 280) {
		deflate_code(d, (uint32_t)(s - 256), 7);
	} else {
		deflate_code(d, 0xC0 + (uint32_t)(s - 280), 8);
	}
}

static void deflate_match(Deflate *d, uint32_t len, uint32_t dist)
{
	int l = 28;
	while (LEN_BASE[l] > len) {
		l--;
	}
	deflate_symbol(d, 257 + l);
	deflate_bits(d, len - LEN_BASE[l], LEN_EXTRA[l]);
	int k = 29;
	while (DIST_BASE[k] > dist) {
		k--;
	}
	deflate_code(d, (uint32_t)k, 5);
	deflate_bits(d, dist - DIST_BASE[k], DIST_EXTRA[k]);
}

static uint32_t deflate_hash(const uint8_t *p)
{
	return ((uint32_t)p[0] << 10 ^ (uint32_t)p[1] << 5 ^ p[2]) & (DEFLATE_HASH - 1);
}

/* the deflate stream of in[0..n) into out (cap bytes), after `start` bytes already there; its end, or 0
   when it does not fit (also for the PC program's pictures: platform/host/png.inc) */
uint32_t as3_deflate_fixed(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t start, uint32_t cap)
{
	int32_t *head = malloc(DEFLATE_HASH * sizeof(int32_t));
	int32_t *prev = malloc(DEFLATE_WINDOW * sizeof(int32_t));
	if (head == NULL || prev == NULL) {
		free(head);
		free(prev);
		return 0;
	}
	for (uint32_t i = 0; i < DEFLATE_HASH; i++) {
		head[i] = -1;
	}
	Deflate d = {out, start, cap, 0, 0};
	deflate_bits(&d, 1, 1); /* the last block */
	deflate_bits(&d, 1, 2); /* fixed codes */
	uint32_t pos = 0;
	while (pos < n && d.o < d.cap) {
		uint32_t best = 0, bestDist = 0;
		if (n - pos >= DEFLATE_MIN) {
			uint32_t h = deflate_hash(in + pos);
			int32_t cand = head[h];
			uint32_t most = n - pos < DEFLATE_MAX ? n - pos : DEFLATE_MAX;
			for (int chain = 0; cand >= 0 && pos - (uint32_t)cand <= DEFLATE_WINDOW && chain < DEFLATE_CHAIN; chain++) {
				const uint8_t *a = in + cand, *b = in + pos;
				if (a[best] == b[best]) {
					uint32_t len = 0;
					while (len < most && a[len] == b[len]) {
						len++;
					}
					if (len > best) {
						best = len;
						bestDist = pos - (uint32_t)cand;
						if (len == most) {
							break;
						}
					}
				}
				cand = prev[cand % DEFLATE_WINDOW];
			}
		}
		uint32_t step = 1;
		if (best >= DEFLATE_MIN) {
			deflate_match(&d, best, bestDist);
			step = best;
		} else {
			deflate_symbol(&d, in[pos]);
		}
		/* every place passed goes into the hash, so later matches can start there */
		for (uint32_t i = 0; i < step; i++, pos++) {
			if (n - pos >= DEFLATE_MIN) {
				uint32_t h = deflate_hash(in + pos);
				prev[pos % DEFLATE_WINDOW] = head[h];
				head[h] = (int32_t)pos;
			}
		}
	}
	free(head);
	free(prev);
	deflate_symbol(&d, 256);
	deflate_bits(&d, 0, 7); /* the last bits, to a whole byte */
	return d.o <= d.cap ? d.o : 0;
}

static void compress_stored(As3Bytes *b, bool zlib)
{
	As3Bytes_init(b);
	uint32_t n = b->length;
	uint32_t storedLen = n + (n / 65535 + 1) * 5 + (zlib ? 6 : 0);
	uint8_t *out = as3_alloc_atomic(n + n / 65535 * 5 + 16);
	const char *in = flat(b);
	uint32_t o = 0;
	if (zlib) {
		out[o++] = 0x78;
		out[o++] = 0x01;
	}
	/* Huffman-coded when that is smaller (it leaves room for the 4 bytes of Adler-32) */
	uint32_t end = n > 0 ? as3_deflate_fixed((const uint8_t *)in, n, out, o, storedLen - (zlib ? 4 : 0)) : 0;
	if (end > 0 && end + (zlib ? 4 : 0) < storedLen) {
		o = end;
		if (zlib) {
			uint32_t adler = adler32_of((const uint8_t *)in, n);
			out[o++] = (uint8_t)(adler >> 24), out[o++] = (uint8_t)(adler >> 16), out[o++] = (uint8_t)(adler >> 8), out[o++] = (uint8_t)adler;
		}
		replace_data(b, out, o);
		b->position = b->length;
		return;
	}
	uint32_t pos = 0;
	do {
		uint32_t len = n - pos > 65535 ? 65535 : n - pos;
		out[o++] = pos + len >= n ? 1 : 0;
		out[o++] = (uint8_t)len, out[o++] = (uint8_t)(len >> 8);
		out[o++] = (uint8_t)~len, out[o++] = (uint8_t)(~len >> 8);
		memcpy(out + o, in + pos, len);
		o += len;
		pos += len;
	} while (pos < n);
	if (zlib) {
		uint32_t adler = adler32_of((const uint8_t *)in, n);
		out[o++] = (uint8_t)(adler >> 24), out[o++] = (uint8_t)(adler >> 16), out[o++] = (uint8_t)(adler >> 8), out[o++] = (uint8_t)adler;
	}
	replace_data(b, out, o);
	b->position = b->length;
}

static bool check_algorithm(const char *algorithm)
{
	if (algorithm == NULL || !strcmp(algorithm, "zlib")) {
		return true;
	}
	if (!strcmp(algorithm, "deflate")) {
		return false;
	}
	as3_throw(as3_make_error("ArgumentError", "Error #2008: Parameter algorithm is not a valid value.", 2008));
	return true;
}

void As3Bytes_compress(As3Bytes *b, const char *algorithm)
{
	compress_stored(b, check_algorithm(algorithm));
}

void As3Bytes_uncompress(As3Bytes *b, const char *algorithm)
{
	decompress(b, check_algorithm(algorithm));
}

void As3Bytes_deflate(As3Bytes *b) { compress_stored(b, false); }
void As3Bytes_inflate(As3Bytes *b) { decompress(b, false); }

/* ---- by name (dyn_callv on an untyped value) ------------------------------------------------- */

Any As3Bytes_dyncall(As3Bytes *b, const char *name, int argc, const Any *argv, bool *handled)
{
	*handled = true;
	Any a0 = argc > 0 ? argv[0] : ANY_UNDEF;
	if (!strcmp(name, "writeObject")) { As3Bytes_writeObject(b, a0); return ANY_UNDEF; }
	if (!strcmp(name, "readObject")) { return As3Bytes_readObject(b); }
	if (!strcmp(name, "clear")) { As3Bytes_clear(b); return ANY_UNDEF; }
	if (!strcmp(name, "toString")) { return any_str(As3Bytes_toString(b)); }
	if (!strcmp(name, "readUTFBytes")) { return any_str(As3Bytes_readUTFBytes(b, AS3_UINT(any_to_num(a0)))); }
	if (!strcmp(name, "readUTF")) { return any_str(As3Bytes_readUTF(b)); }
	if (!strcmp(name, "readMultiByte")) {
		uint32_t len = AS3_UINT(any_to_num(a0));
		const char *cs = argc > 1 ? any_to_str(argv[1]) : "utf-8";
		return any_str(As3Bytes_readMultiByte(b, len, cs));
	}
	if (!strcmp(name, "readBytes")) {
		Any raw = argc > 0 ? argv[0] : ANY_UNDEF;
		if (raw.tag == ANY_T_OBJ && raw.u.p != NULL && as3_is_bytes_class(((const As3Object *)raw.u.p)->klass)) {
			uint32_t offset = argc > 1 ? AS3_UINT(any_to_num(argv[1])) : 0;
			uint32_t length = argc > 2 ? AS3_UINT(any_to_num(argv[2])) : 0;
			As3Bytes_readBytes(b, raw.u.p, offset, length);
		}
		return ANY_UNDEF;
	}
	if (!strcmp(name, "readInt")) { return any_num(As3Bytes_readInt(b)); }
	if (!strcmp(name, "readUnsignedInt")) { return any_num(As3Bytes_readUnsignedInt(b)); }
	if (!strcmp(name, "readByte")) { return any_num(As3Bytes_readByte(b)); }
	if (!strcmp(name, "readUnsignedByte")) { return any_num(As3Bytes_readUnsignedByte(b)); }
	if (!strcmp(name, "readShort")) { return any_num(As3Bytes_readShort(b)); }
	if (!strcmp(name, "readUnsignedShort")) { return any_num(As3Bytes_readUnsignedShort(b)); }
	if (!strcmp(name, "readBoolean")) { return any_bool(As3Bytes_readBoolean(b)); }
	if (!strcmp(name, "readDouble")) { return any_num(As3Bytes_readDouble(b)); }
	if (!strcmp(name, "readFloat")) { return any_num(As3Bytes_readFloat(b)); }
	if (!strcmp(name, "writeUTFBytes")) { As3Bytes_writeUTFBytes(b, any_to_str(a0)); return ANY_UNDEF; }
	if (!strcmp(name, "writeUTF")) { As3Bytes_writeUTF(b, any_to_str(a0)); return ANY_UNDEF; }
	if (!strcmp(name, "writeMultiByte")) {
		As3Bytes_writeMultiByte(b, any_to_str(a0), argc > 1 ? any_to_str(argv[1]) : "utf-8");
		return ANY_UNDEF;
	}
	if (!strcmp(name, "writeBytes")) {
		Any raw = argc > 0 ? argv[0] : ANY_UNDEF;
		if (raw.tag == ANY_T_OBJ && raw.u.p != NULL && as3_is_bytes_class(((const As3Object *)raw.u.p)->klass)) {
			uint32_t offset = argc > 1 ? AS3_UINT(any_to_num(argv[1])) : 0;
			uint32_t length = argc > 2 ? AS3_UINT(any_to_num(argv[2])) : 0;
			As3Bytes_writeBytes(b, raw.u.p, offset, length);
		}
		return ANY_UNDEF;
	}
	if (!strcmp(name, "deflate")) { As3Bytes_deflate(b); return ANY_UNDEF; }
	if (!strcmp(name, "inflate")) { As3Bytes_inflate(b); return ANY_UNDEF; }
	if (!strcmp(name, "writeInt")) { As3Bytes_writeInt(b, AS3_INT(any_to_num(a0))); return ANY_UNDEF; }
	if (!strcmp(name, "writeUnsignedInt")) { As3Bytes_writeUnsignedInt(b, AS3_UINT(any_to_num(a0))); return ANY_UNDEF; }
	if (!strcmp(name, "writeByte")) { As3Bytes_writeByte(b, AS3_INT(any_to_num(a0))); return ANY_UNDEF; }
	if (!strcmp(name, "writeShort")) { As3Bytes_writeShort(b, AS3_INT(any_to_num(a0))); return ANY_UNDEF; }
	if (!strcmp(name, "writeBoolean")) { As3Bytes_writeBoolean(b, any_to_bool(a0)); return ANY_UNDEF; }
	if (!strcmp(name, "writeDouble")) { As3Bytes_writeDouble(b, any_to_num(a0)); return ANY_UNDEF; }
	if (!strcmp(name, "writeFloat")) { As3Bytes_writeFloat(b, any_to_num(a0)); return ANY_UNDEF; }
	if (!strcmp(name, "uncompress")) { As3Bytes_uncompress(b, argc > 0 ? any_to_str(a0) : NULL); return ANY_UNDEF; }
	if (!strcmp(name, "compress")) { As3Bytes_compress(b, argc > 0 ? any_to_str(a0) : NULL); return ANY_UNDEF; }
	*handled = false;
	return ANY_UNDEF;
}

/* DOMAIN MEMORY (as3rt.h). The array is named by its ApplicationDomain too, which keeps it alive. A program can ask for
   66 MB there (Samorost 1): the pages above give it only what it writes. Both processors are little-endian. */
static As3Bytes *domainMemory;

void NativeMemory_use(As3Bytes *memory)
{
	domainMemory = memory;
}

static void memory_outside(void)
{
	as3_throw(as3_make_error("RangeError", "Error #1506: The specified range is invalid.", 1506));
}

static inline void memory_load(int32_t addr, void *to, uint32_t n)
{
	const As3Bytes *b = domainMemory;
	if (b == NULL || (uint32_t)addr >= b->length || b->length - (uint32_t)addr < n) {
		memory_outside();
		return;
	}
	uint32_t some = n;
	const char *p = piece(b, (uint32_t)addr, &some);
	if (some == n && p != NULL) {
		memcpy(to, p, n);
	} else {
		As3Bytes_copyOut(b, (uint32_t)addr, to, n);
	}
}

static inline void memory_store(int32_t addr, const void *from, uint32_t n)
{
	As3Bytes *b = domainMemory;
	if (b == NULL || (uint32_t)addr >= b->length || b->length - (uint32_t)addr < n) {
		memory_outside();
		return;
	}
	uint32_t some = n;
	char *p = piece_to_write(b, (uint32_t)addr, &some);
	if (some == n) {
		memcpy(p, from, n);
	} else {
		copy_in(b, (uint32_t)addr, from, n);
	}
}

int32_t NativeMemory_li8(int32_t addr)
{
	uint8_t v = 0;
	memory_load(addr, &v, sizeof v);
	return v;
}

int32_t NativeMemory_li16(int32_t addr)
{
	uint16_t v = 0;
	memory_load(addr, &v, sizeof v);
	return v;
}

int32_t NativeMemory_li32(int32_t addr)
{
	int32_t v = 0;
	memory_load(addr, &v, sizeof v);
	return v;
}

Number NativeMemory_lf32(int32_t addr)
{
	float v = 0;
	memory_load(addr, &v, sizeof v);
	return (Number)v;
}

Number NativeMemory_lf64(int32_t addr)
{
	double v = 0;
	memory_load(addr, &v, sizeof v);
	return (Number)v;
}

void NativeMemory_si8(int32_t value, int32_t addr)
{
	uint8_t v = (uint8_t)value;
	memory_store(addr, &v, sizeof v);
}

void NativeMemory_si16(int32_t value, int32_t addr)
{
	uint16_t v = (uint16_t)value;
	memory_store(addr, &v, sizeof v);
}

void NativeMemory_si32(int32_t value, int32_t addr)
{
	memory_store(addr, &value, sizeof value);
}

void NativeMemory_sf32(Number value, int32_t addr)
{
	float v = (float)value;
	memory_store(addr, &v, sizeof v);
}

void NativeMemory_sf64(Number value, int32_t addr)
{
	double v = (double)value;
	memory_store(addr, &v, sizeof v);
}
