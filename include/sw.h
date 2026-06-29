#ifndef SLIDING_WINDOW_H
#define SLIDING_WINDOW_H

#include <stdint.h>
#include <stddef.h>

struct sliding_window {
    uint16_t pos;
    #define SLIDING_WINDOW_SZ 32768
    uint8_t buffer[SLIDING_WINDOW_SZ];
    /* optimisation flag */
    bool is_overlap;
};

int sw_find_subset(struct sliding_window *sw, uint8_t *subset, size_t len);
int sw_find_entry(struct sliding_window *sw, uint8_t entry);
void sw_add_entry(struct sliding_window *sw, uint8_t entry);
void sw_add_subset(struct sliding_window *sw, uint8_t *subset, size_t len);
void sw_init(struct sliding_window *sw);

#endif //SLIDING_WINDOW_H