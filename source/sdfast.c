// TerraView - faster big reads and writes on the SD card
// The FAT library (libdvm) asks the card for one cluster at a time (32 KB on most cards), and the
// card answers every request with a delay, however small it is. While a world is loaded or saved,
// this layer between the two joins neighbouring requests into 128 KB ones. The rest of the time it
// passes everything straight on.
//
// The library also keeps pages of 32 KB. On a card where the clusters don't begin on a page border,
// it has to read every page back before it can write to it: the size of the pages is chosen so that
// they do line up.
#ifdef GEKKO
#include "sdfast.h"
#include <gccore.h>
#include <ogc/mutex.h>
#include <ogc/disc_io.h>
#include <ogc/usbstorage.h>
#include <sdcard/wiisd_io.h>
#include <fat.h>
#include <malloc.h>
#include <string.h>

// (in the library since 2023; without it everything still works, only slower)
extern unsigned dvmProbeMountDiscIface(const char *name, const DISC_INTERFACE *iface, unsigned pages, unsigned sectors) __attribute__((weak));

#define CAP 256                               // sectors in the buffer: 128 KB
#define DATA 8                                // a write smaller than this is not file contents (FAT, folders)
enum { NOTHING, AHEAD, HELD };                // what the buffer has: read ahead, or not yet written

static mutex_t lock = LWP_MUTEX_NULL;
static u8 *buf;                               // only there between begin and end
static int what, joining, failed;
static sec_t start, count, expect;            // the sectors in the buffer; where a file would go on
static sec_t card_end;                        // where the partition ends (0: don't read ahead)

static int put_held(void) {
	if (what != HELD) return 1;
	what = NOTHING;
	if (__io_wiisd.writeSectors(start, count, buf)) return 1;
	failed = 1;
	return 0;
}
static int touches(sec_t s, sec_t n) { return s < start + count && start < s + n; }

static bool fast_read(sec_t s, sec_t n, void *to) {
	if (!buf) return __io_wiisd.readSectors(s, n, to);
	bool ok = true;
	LWP_MutexLock(lock);
	if (what == HELD && touches(s, n)) ok = put_held();
	if (what == AHEAD && s >= start && s + n <= start + count) {
		memcpy(to, buf + (s - start) * 512, n * 512);
	} else if (buf && !joining && what != HELD && s == expect && n < CAP && s + CAP <= card_end &&
	           __io_wiisd.readSectors(s, CAP, buf)) {
		what = AHEAD; start = s; count = CAP;
		memcpy(to, buf, n * 512);
	} else {
		if (what == AHEAD && s == expect) what = NOTHING;      // (the read above may have failed half way)
		ok = __io_wiisd.readSectors(s, n, to) && ok;
	}
	if (n >= DATA) expect = s + n;            // (not after a look into the FAT)
	LWP_MutexUnlock(lock);
	return ok;
}

static bool fast_write(sec_t s, sec_t n, const void *from) {
	if (!buf) return __io_wiisd.writeSectors(s, n, from);
	bool ok = true;
	LWP_MutexLock(lock);
	if (what == AHEAD && touches(s, n)) what = NOTHING;
	if (joining && what == HELD && s == start + count && count + n <= CAP) {
		memcpy(buf + count * 512, from, n * 512);
		count += n;
		if (count == CAP) ok = put_held();
	} else {
		if (what == HELD && (touches(s, n) || n >= DATA)) ok = put_held();
		if (buf && joining && n >= DATA && n < CAP) {
			what = HELD; start = s; count = n;
			memcpy(buf, from, n * 512);
		} else ok = __io_wiisd.writeSectors(s, n, from) && ok;
	}
	LWP_MutexUnlock(lock);
	return ok;
}

void sd_fast_begin(int writing) {
	if (lock == LWP_MUTEX_NULL || buf) return;
	u8 *b = (u8 *)memalign(32, CAP * 512);    // (no room: it goes on as usual)
	LWP_MutexLock(lock);
	what = NOTHING; failed = 0; joining = writing; expect = ~(sec_t)0;
	buf = b;
	LWP_MutexUnlock(lock);
}

int sd_fast_end(void) {
	if (lock == LWP_MUTEX_NULL || !buf) return 1;
	LWP_MutexLock(lock);
	put_held();
	u8 *b = buf;
	buf = NULL;
	what = NOTHING;
	int ok = !failed;
	LWP_MutexUnlock(lock);
	free(b);
	return ok;
}

static u32 le(const u8 *p, int n) { u32 v = 0; while (n--) v = v << 8 | p[n]; return v; }

// The page size (in sectors) that lines up with the clusters of the card's first partition
static unsigned pages_for_card(void) {
	unsigned page = 64;
	u8 *b = (u8 *)memalign(32, 512);
	if (b && __io_wiisd.startup() && __io_wiisd.isInserted() && __io_wiisd.readSectors(0, 1, b) && b[510] == 0x55 && b[511] == 0xAA) {
		sec_t at = 0, len = 0;
		if (memcmp(b + 0x52, "FAT32", 5) && memcmp(b + 0x36, "FAT", 3)) {        // a partition table
			at = le(b + 0x1BE + 8, 4);
			len = le(b + 0x1BE + 12, 4);
			if (!at || !__io_wiisd.readSectors(at, 1, b)) at = 0;
		} else len = le(b + 0x20, 4);
		if (len && !memcmp(b + 0x52, "FAT32", 5) && le(b + 11, 2) == 512) {
			card_end = at + len;
			sec_t files = at + le(b + 14, 2) + b[16] * le(b + 36, 4);            // where the first cluster is
			while (page > 8 && (files & (page - 1))) page >>= 1;
			if (files & (page - 1)) page = 64;                                   // (lines up with nothing)
		}
	}
	free(b);
	return page;
}

static DISC_INTERFACE fast;

int sd_mount(void) {
	if (!dvmProbeMountDiscIface) return fatInitDefault();
	LWP_MutexInit(&lock, false);
	fast = __io_wiisd;
	fast.readSectors = fast_read;
	fast.writeSectors = fast_write;
	unsigned page = pages_for_card();
	int n = dvmProbeMountDiscIface("sd", &fast, 256 / page, page) != 0;
	n += dvmProbeMountDiscIface("usb", &__io_usbstorage, 4, 64) != 0;
	return n > 0 || fatInitDefault();
}
#endif
