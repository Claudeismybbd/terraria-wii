// TerraView - faster big reads and writes on the SD card (see sdfast.c)
#ifndef TERRAVIEW_SDFAST_H
#define TERRAVIEW_SDFAST_H

#ifdef GEKKO
int  sd_mount(void);              // instead of fatInitDefault: the SD card and USB drive. 0 = neither
void sd_fast_begin(int writing);  // a big file comes now, from start to end
int  sd_fast_end(void);           // that's done. 0 if something could not be written
#else
static inline void sd_fast_begin(int writing) { (void)writing; }
static inline int  sd_fast_end(void) { return 1; }
#endif

#endif
