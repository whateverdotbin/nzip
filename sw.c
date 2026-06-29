#define SW_DEBUG 0
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "sw.h"

void sw_init(struct sliding_window *sw)
{
    memset(sw->buffer, 0, sizeof(sw->buffer));
    sw->pos = 0;
    sw->is_overlap = false;
}

void sw_add_entry(struct sliding_window *sw, uint8_t entry)
{
    sw->buffer[sw->pos] = entry;
    sw->pos = (sw->pos + 1) & (SLIDING_WINDOW_SZ - 1);
    if(sw->pos == 0)
        sw->is_overlap = true;
}

void sw_add_subset(struct sliding_window *sw, uint8_t *subset, size_t len)
{
    for(int i = 0; i < len; i++){
        sw_add_entry(sw, subset[i]);
    }
}

int sw_find_entry(struct sliding_window *sw, uint8_t entry)
{
    int walker = 0;

    if(sw->is_overlap)
        walker = (sw->pos + 1) & (SLIDING_WINDOW_SZ - 1);

    while(walker != sw->pos){
        if(sw->buffer[walker] == entry)
            return 1;
        walker = ((walker + 1) & (SLIDING_WINDOW_SZ - 1));
    };
    return sw->buffer[walker] == entry;
}
/**
 *  Find the subset in a sliding window.
 * 
 *  [X] Function should return distance to the nearest subset.
 *  [X] Traverse should be done in reverse order
 */
int sw_find_subset(struct sliding_window *sw, uint8_t *subset, size_t len)
{
    int stop = 0;
    int walker;
    int acc = 1;

    uint8_t byte;
    int subset_inx;

    if(len == 0)
        return 0;

    if(sw->is_overlap)
        stop = (sw->pos + 1) & (SLIDING_WINDOW_SZ - 1);

    if(sw->pos == 0)
        walker = SLIDING_WINDOW_SZ - 1;
    else
        walker = sw->pos - 1;
    subset_inx = len - 1;

    #if SW_DEBUG != 0
    printf("Looking for subset: ");
    for(int i = 0; i < len; i++)
        putchar(subset[i]);
    putchar('\n');
    #endif

    while(walker != stop){
        byte = subset[subset_inx];
        if(sw->buffer[walker] == byte){
            if(subset_inx == 0){
                return acc;
            }
            subset_inx--;
        } else {
            subset_inx = len - 1;
        }

        if(walker == 0)
            walker == SLIDING_WINDOW_SZ - 1;
        else
            walker--;
        acc++;
    }

    if(sw->buffer[walker] == subset[subset_inx] && subset_inx == 0)
        return acc;
    return 0;
}



#if SW_DEBUG != 0
static void sw_info(struct sliding_window *sw)
{
    printf("Window size: %ld\n", sizeof(sw->buffer));
    printf("Was overlapped: %d\n", sw->is_overlap);
    printf("Current position: %d\n", sw->pos);
}

static void debug(void)
{
    struct sliding_window sw;

    uint8_t subset1[] = {'X', 'Y', 'Z'};
    uint8_t subset2[] = {'A', 'B', 'C', 'D', 'E', 'D'};


    sw_init(&sw);

    sw_add_entry(&sw, 'X');
    sw_add_entry(&sw, 'Y');
    sw_add_entry(&sw, 'X');
    sw_add_entry(&sw, 'Z');
    sw_add_entry(&sw, 'Q');
    sw_add_entry(&sw, 'A');
    sw_add_entry(&sw, 'B');
    sw_add_entry(&sw, 'C');
    sw_add_entry(&sw, 'D');
    sw_add_entry(&sw, 'E');
    sw_add_entry(&sw, 'D');
    sw_add_entry(&sw, 'X');
    sw_add_entry(&sw, 'Y');
    sw_add_entry(&sw, 'Y');
    sw_add_entry(&sw, 'Z');
    sw_add_entry(&sw, 'Y');
    sw_add_entry(&sw, 'X');
    sw_add_entry(&sw, 'Y');
    sw_add_entry(&sw, 'Z');
    sw_add_entry(&sw, 'X');
    sw_add_entry(&sw, 'Z');
    sw_add_entry(&sw, 'Q');

    sw_info(&sw);

    sw_find_subset(&sw, subset1, sizeof(subset1));
    sw_find_subset(&sw, subset2, sizeof(subset2));
}
#endif