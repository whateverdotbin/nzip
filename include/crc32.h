#ifndef CRC32_H
#define CRC32_H

#include <stdint.h>

/* Return the CRC of the bytes buf[0..len-1]. */
unsigned long crc(unsigned char *buf, int len);
uint32_t update_crc(uint32_t crc, unsigned char *buf,
                         int len);

#endif //CRC32_H