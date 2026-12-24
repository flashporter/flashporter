/* THE RECORDS OF OPEN FILES, IN MEMORY OF THEIR OWN (platform/3ds/handles.c, and the check @file_records).

   The C library took each record from malloc and put the driver's part 12 bytes behind its start, so the 64-bit position in it
   (romfs: record + 28, the card: record + 20) lay at an address that 8 does not divide. The driver writes it with one instruction
   (strd). Over the end of a page the console looks both pages up; Azahar goes on in the real memory behind the first one. There the
   pages of the heap change places (joined.h): the upper half of the position stayed what it had been, the file was at its end before
   its first byte, and a picture came out empty; and the four bytes that were written cleared the start of a block that had nothing to
   do with it (Battle Panic, 64 MB, 2026-12-24).
   Here a record is no part of the heap, so a file can also be opened when malloc has nothing left. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { RECORDS = 48, RECORD_ROOM = 64 }; /* (romfs and the card need 24 bytes; more files, or a larger part: malloc) */

typedef struct FileRecord {
	union {
		uint64_t aligned;
		char head[16]; /* the C library's own words (__handle) */
	};
	union {
		uint64_t alignedPart;
		char part[RECORD_ROOM]; /* the driver's */
	};
} FileRecord;
static FileRecord fileRecords[RECORDS];
static bool fileRecordUsed[RECORDS];

/* a cleared record with `size` bytes for the driver (FileRecord.part); NULL: no room anywhere */
static FileRecord *FileRecord_take(size_t size, void *(*more)(size_t))
{
	FileRecord *r = NULL;
	for (int i = 0; i < RECORDS && r == NULL && size <= RECORD_ROOM; i++) {
		if (!fileRecordUsed[i]) {
			fileRecordUsed[i] = true;
			r = &fileRecords[i];
		}
	}
	const size_t bytes = offsetof(FileRecord, part) + size;
	if (r == NULL) {
		r = more(bytes);
	}
	if (r != NULL) {
		memset(r, 0, bytes);
	}
	return r;
}

static void FileRecord_give(FileRecord *r, void (*free_)(void *))
{
	if (r >= fileRecords && r < fileRecords + RECORDS) {
		fileRecordUsed[r - fileRecords] = false;
	} else {
		free_(r);
	}
}
