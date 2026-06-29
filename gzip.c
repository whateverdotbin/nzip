/** 
 *  IMPORTANT:
 *  There are 3 rules for data ordering.
 *
 *  1) Byte placement is ALWAYS little endian order. From left to right.
 *
 *           <x-------------------------------
 *           +---+---+---+---+---+---+---+---+
 *           | X | X | 1 | 1 | 1 | 0 | 0 | 1 |
 *           +---+---+---+---+---+---+---+---+
 *
 *  2) Huffman codes are packed into byte in Big endian order. Begining from msb to lsb.
 *     NOTE!!! This is applicable to huffamn code. Not the byte placement order.
 *
 *      For example: Hufman code 01110011 will be placed as:
 *
 *          +---+---+---+---+---+---+---+---+
 *          | 1 | 1 | 0 | 0 | 1 | 1 | 1 | 0 |
 *          +---+---+---+---+---+---+---+---+
 *
 *      IF YOU HAVE 2 BYTES :
 *          +---+---+---+---+---+---+---+---+       +---+---+---+---+---+---+---+---+
 *          | 0 | 1 | 1 | # | # | # | # | # |       | X | X | 0 | 1 | 1 | 1 | 0 | 0 |
 *          +---+---+---+---+---+---+---+---+       +---+---+---+---+---+---+---+---+
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <arpa/inet.h> /* For correct packing */

#include "crc32.h"
#include "sw.h"

#define IS_LE (*(uint8_t *)&(uint16_t){1})
#define IS_BE (!(IS_LE))

#define READ_LEN_MAX_SZ (2 << 15)   /* 65536 */
#define EOB 256
#define FIXED_PREIX_TABLE_SZ    287
#define DEFLATE_MAX_LEN         258

/* align on byte boundary */
#define ALIGN_8(x)  ((x | 0x07) + 1)
#define ALIGN_64(x)  ((x | 0x7F) + 1)


static int reverse_bits(int value, int bits)
{
    int reverse_part = 0;
    /* 
        Safety against puting really large numbers.
        Anyway I will not use values longer than 9 bits.
    */
    if(bits > 31)
        bits = 31;
    /*
        110 10010   :210
               ^     1(i) = 5(bits) - 1(i) = 4
        REVERSE
        110 01001   :201  
    */
    for(int i = 0; i < bits; i++)
        reverse_part |= ((value & 1 << i) >> i) << (bits - i - 1);
    reverse_part |= value & ~((1 << bits) - 1);
    return reverse_part;
}

/**
 *  Entry to the fixed prefix code table
 *  
 *  @code: Prefix code.
 *  @bits: How much bits corresponds to prefix code.
 */
typedef struct {
    short code;
    short bits;
} HuffmanCode;

/**
 *  Table with generated fixed huffman codes.
 * 
 *  Codes are very consecutive so I don't see a reason to polute
 *  source code with 288 HuffmanCode definitions
 */
static HuffmanCode fixed_table[288];
/*
 *  Generates fixed code table (ALREADY REVERSED!!!).
 *  This was done so it wil be easier to put them into the bit stream. 
 *  
 *  ORIGINAL codes:
 * 
 *  0 - 143     8   00110000  - 10111111
 *  144 - 255   9   110010000 - 111111111 
 *  256 - 279   7   0000000   - 0010111
 *  280 - 287   8   11000000  - 11000111
 */
static void fixed_table_init(void)
{
    int inx = 0;

    for(int i = 0, base = 48; i <= 143; i++){
        fixed_table[inx++] = (HuffmanCode){reverse_bits(base + i, 8), 8};
    }
    for(int i = 0, base = 400; i <= 111; i++){
        fixed_table[inx++] = (HuffmanCode){reverse_bits(base + i, 9), 9};
    }
    for(int i = 0, base = 0; i <= 23; i++){
        fixed_table[inx++] = (HuffmanCode){reverse_bits(base + i, 7), 7};
    }
    for(int i = 0, base = 192; i <= 7; i++){
        fixed_table[inx++] = (HuffmanCode){reverse_bits(base + i, 8), 8};
    }
}

typedef struct {
    int code;
    int bits;
    int start;
    int end;
} DlenCode;

static const DlenCode *get_len_code(int length)
{
    DlenCode code;

    static const DlenCode length_table[] = {
        {257, 0, 3, 3}, {258, 0, 4, 4}, 
        {259, 0, 5, 5}, {260, 0, 6, 6}, 
        {261, 0, 7, 7}, {262, 0, 8, 8}, 
        {263, 0, 9, 9}, {264, 0, 10, 10}, 
        {265, 1, 11, 12}, {266, 1, 13, 14},
        {267, 1, 15, 16}, {268, 1, 17, 18}, 
        {269, 2, 19, 22}, {270, 2, 23, 26}, 
        {271, 2, 27, 30}, {272, 2, 31, 34}, 
        {273, 3, 35, 42}, {274, 3, 43, 50}, 
        {275, 3, 51, 58}, {276, 3, 59, 66},
        {277, 4, 67, 82}, {278, 4, 83, 98}, 
        {279, 4, 99, 114}, {280, 4, 115, 130}, 
        {281, 5, 131, 162}, {282, 5, 163, 194}, 
        {283, 5, 195, 226}
    };


    if(length > 226 || length < 3)
        return NULL;

    for(int i = 0; i < sizeof(length_table) / sizeof(length_table[0]); i++){
        code = length_table[i];
        if(code.start <= length && code.end >= length)
            return &length_table[i];
    }

    /* We should never be here */
    return NULL;
}

static const DlenCode *get_dist_code(int distance)
{
    DlenCode code;

    static const DlenCode distance_table[] = {
        {0, 0, 1, 1}, {1, 0, 2, 2}, 
        {2, 0, 3, 3}, {3, 0, 4, 4}, 
        {4, 1, 5, 6}, {5, 1, 7, 8}, 
        {6, 2, 9, 12}, {7, 2, 13, 16}, 
        {8, 3, 17, 24}, {9, 3, 25, 32},
        {10, 4, 33, 48}, {11, 4, 49, 64}, 
        {12, 5, 65, 96}, {13, 5, 97, 128}, 
        {14, 6, 129, 192}, {15, 6, 193, 256}, 
        {16, 7, 257, 384}, {17, 7, 385, 512}, 
        {18, 8, 513, 768}, {19, 8, 769, 1024},
        {20, 9, 1025, 1536}, {21, 9, 1537, 2048}, 
        {22, 10, 2049, 3072}, {23, 10, 3073, 4096}, 
        {24, 11, 4097, 6144}, {25, 11, 6145, 8192}, 
        {26, 12, 8193, 12288}, {27, 12, 12289, 16384}, 
        {28, 13, 16385, 24576}, {29, 13, 24577, 32768}
    };


    if(distance > 32768 || distance < 1)
        return NULL;

    for(int i = 0; i < sizeof(distance_table) / sizeof(distance_table[0]); i++){
        code = distance_table[i];
        if(code.start <= distance && code.end >= distance)
            return &distance_table[i];
    }

    /* We should never be here */
    return NULL;
}


enum OsIdent {
    OS_FAT,
    OS_AMIGA,
    OS_VMS,
    OS_UNIX,
    OS_VM,
    OS_ATARI,
    OS_HPFS,
    OS_MAC,
    OS_Z,
    OS_CP,
    OS_TOPS,
    OS_NTS,
    OS_QDOS,
    OS_ACORN,
    OS_UNK  = 255
};

enum DeflateBtype {
    DFLT_UNC,       /* Uncompressed */
    DFLT_FIXED,     /* Fixed codes */
    DFLT_DYNAMIC,   /* Dynamic codes */
    DFLT_RESERVED,  /* Reserved */    
};
/**
 *  Context struct with frequenly used properties which are shared between functions
 * 
 *  @src_lo: Where we are inside __src;
 *  @src_left: How much data is available until we reach the end;
 *  @is_last: Is last DEFLATE chunk;
 *  @dst: Target's file descriptor;
 *  @__src_stdin: Source file descriptor. NULL is string mode is set;
 *  @__src: Source data to work with. If input stream is stdin you should copy data from __src_stdin to __src
 *  
 *  Function for filling source data.
 *
 *  Source data may be a strings passed via argv or a data from stdin:
 * 
 *  String passed: nzip <dst.file> "I LOVE HOT GIRLS FROM DUBLIN"
 *  Stdin passed:  nzip <dst.gile> < <mask_off.txt>
 *  @fill_src: ^^
 *  @read_len: How much to read from __src for one compressed operation;
 *  @btype: Deflate block type;
 * 
 *  @gzip_crc32: CRC32 for input data;
 *  @gzip_sz: Input data total size in bytes;
 */
struct gzip_ctx {
    size_t src_lo;
    bool is_last;
    FILE *dst;
    FILE *__src_stdin;
    uint8_t *__src;
    size_t (*fill_src)(struct gzip_ctx *ctx);
    int read_len;
    int src_left;
    enum DeflateBtype btype;
    
    uint32_t gzip_sz;
    uint32_t gzip_crc32;
};
/**
 *  Holds buffer with bits for compressed encoding schemes
 *  
 *  Basically it works as:
 *      1) Recieves source code
 *      2) Converts it to Huffman code
 *      3) Add to the buffer (window)
 *      4) Repeat until window is full
 * 
 *  @window:        Buffer
 *  @critical_zone: Last acceptable bit before flush
 *  @bit_lo:        Current bit position inside buffer
 *  @flush:         Flush function
 *  @dst:           Where to flush
 */
typedef struct HuffmanWindow{
#define HWIN_WINDOW_SZ        64
#define HWIN_CRITICAL_ZONE    ((HWIN_WINDOW_SZ - 2) * 8)
    uint8_t window[HWIN_WINDOW_SZ];
    int critical_zone;
    int bit_lo;
    void (*flush)(FILE *dst, struct HuffmanWindow *hwin, bool is_last);
    FILE *dst;
} HuffmanWindow;
//-----------------------------------------------------------------
//#                      TOOLS OPS                               #
//-----------------------------------------------------------------
static uint16_t convert_int16(uint16_t byte_short)
{
    if(IS_BE)
        return ntohs(byte_short);
    return byte_short;
}

static uint32_t convert_int32(uint32_t byte_int)
{
    if(IS_BE)
        return ntohl(byte_int);
    return byte_int;
}


static inline void __add_bit(uint8_t *base, bool bit, int pos)
{
    if(bit)
        base[pos / 8] |= 1 << pos % 8;
    else
        base[pos / 8] &= ~(1 << pos % 8);
}

static void __add_hcode(HuffmanWindow *hwin, HuffmanCode *hcode)
{
    /* Unfortunately this can't be optimized( */
    for(int i = 0; i < hcode->bits; i++){
        __add_bit(hwin->window, hcode->code & 1 << i, hwin->bit_lo++);
    }
}
/** 
 *  Same as add_bit but returns number of bits and adds additional critical zone check.
 */
static void hwin_add_bit(HuffmanWindow *hwin, bool bit)
{
    if(hwin->bit_lo >= hwin->critical_zone)
        hwin->flush(hwin->dst, hwin, 0);

    __add_bit(hwin->window, bit, hwin->bit_lo++);
};
/** 
 *  Same as __add_fte but adds additional critical zone check and flushes buffer.
 */
static void hwin_add_hcode(HuffmanWindow *hwin, HuffmanCode *hcode)
{
    if(hwin->bit_lo >= hwin->critical_zone){
        hwin->flush(hwin->dst, hwin, 0);
    }
    __add_hcode(hwin, hcode);
}

/**
 *  Generates and adds bit sequence for the <len, distance> pair.
 * 
 *  Sequence is stored as:
 *      <length> + <length offset> + <distance> + <distance offset>
 */
static int hwin_add_dlen(HuffmanWindow *hwin, int distance, int length)
{
    const DlenCode *dcode, *lcode;
    int dist_ofs, len_ofs;
    HuffmanCode *len_code, dist_code, len_ofs_code, dist_ofs_code;

    dcode = get_dist_code(distance);
    lcode = get_len_code(length);

    /* In 99.9999% You should not reach here */
    if(!dcode || !lcode){
        return -EINVAL;
    }
    
    dist_ofs = distance - dcode->start;
    len_ofs = length - lcode->start;

    len_code = &fixed_table[lcode->code];
    hwin_add_hcode(hwin, len_code);

    if(lcode->bits){
        len_ofs_code.bits = lcode->bits;
        len_ofs_code.code = len_ofs;
        hwin_add_hcode(hwin, &len_ofs_code);
    }

    dist_code.code = reverse_bits(dcode->code, 5);
    dist_code.bits = 5;
    hwin_add_hcode(hwin, &dist_code);

    if(dcode->bits){
        dist_ofs_code.bits = dcode->bits;
        dist_ofs_code.code = dist_ofs;
        hwin_add_hcode(hwin, &dist_ofs_code);
    }

    return true;
}

/**
 *  Flush bits buffer to destination file.
 * 
 *  @dst: Destination file
 *  @ftw: Window with bits to flush
 *  @is_last: Is last window during encryption? Used for flushing buffer with trailing zeroes because block is byte aligned
 */
static void flush_window(FILE *dst, HuffmanWindow *hwin, bool is_last)
{
    if(is_last && hwin->bit_lo % 8){
        hwin->window[hwin->bit_lo / 8] &= (1 << hwin->bit_lo % 8) - 1;
        hwin->bit_lo = ALIGN_8(hwin->bit_lo);
    }

    if(hwin->bit_lo < 8)
        return;


    int to_cpy, cur_byte;
    
    cur_byte = hwin->bit_lo / 8;
    to_cpy = HWIN_WINDOW_SZ - cur_byte;
    fwrite(hwin->window, cur_byte, 1, dst);
    memcpy(hwin->window, hwin->window + cur_byte, to_cpy);
    hwin->bit_lo %= 8;
}

static void hwin_init(HuffmanWindow *hwin, FILE *dst)
{
    memset(hwin->window, 0, HWIN_WINDOW_SZ);
    hwin->critical_zone = HWIN_CRITICAL_ZONE;
    hwin->bit_lo = 0;
    hwin->flush = flush_window;
    hwin->dst = dst;
}
//-----------------------------------------------------------------
//#                      SOURCE OPS                               #
//-----------------------------------------------------------------

static uint8_t src_get(struct gzip_ctx *ctx)
{
    return (uint8_t)ctx->__src[ctx->src_lo];
}

static uint8_t *src_get_ptr(struct gzip_ctx *ctx)
{
    return (uint8_t *)(ctx->__src + ctx->src_lo);
}

static bool src_lookahead_at(struct gzip_ctx *ctx, uint8_t *container, int pos)
{
    if(ctx->src_left - pos < 0)
        return false;
    *container = (uint8_t)ctx->__src[ctx->src_lo + pos];
    return true;
}

static bool src_lookahead(struct gzip_ctx *ctx, uint8_t *container)
{
    return src_lookahead_at(ctx, container, 1);
};

static bool src_advance(struct gzip_ctx *ctx)
{
    if(ctx->src_left <= 0)
        return false;
    ctx->src_left--;
    ctx->src_lo++;
    return true;
}

static bool src_advance_at(struct gzip_ctx *ctx, int num)
{
    if(num > ctx->src_left)
        return false;
    
    for(int i = 0; i < num; i++)
        src_advance(ctx);

    return true;
}

/* Pick the next character */
static bool src_pick(struct gzip_ctx *ctx, uint8_t *container)
{
    if(src_advance(ctx)){
        *container = src_get(ctx);
        return true;
    }
    return false;
}

/* Get the current character and advance is possible */
static bool src_get_adv(struct gzip_ctx *ctx, uint8_t *container)
{
    *container = src_get(ctx);
    return src_advance(ctx);
}


static size_t src_write_subset(struct gzip_ctx *ctx, size_t size)
{
    int to_write;

    if(ctx->btype != DFLT_UNC){
        fprintf(stderr, "%s: Only works for uncompressed mode. For fixed coding use functions from ftw family\n", __func__);
        return -EINVAL;
    }

    to_write = size;
    if(size > ctx->src_left)
        to_write = ctx->src_left;

    fwrite(ctx->__src, to_write, 1, ctx->dst);
    
    ctx->gzip_crc32 = update_crc(ctx->gzip_crc32, src_get_ptr(ctx), to_write);
    ctx->gzip_sz += to_write;
    ctx->src_lo += to_write;
    ctx->src_left -= to_write;

    return to_write;
}

/* Read another chunk from argv[1] */
static size_t src_fill_str(struct gzip_ctx *ctx)
{
    ctx->src_left = strnlen((uint8_t *)ctx->__src + ctx->src_lo, ctx->read_len);
    return ctx->src_left;
}

/* Read from stdin */
static size_t src_fill_stdin(struct gzip_ctx *ctx)
{
    ctx->src_left = fread(ctx->__src, 1, ctx->read_len, ctx->__src_stdin);
    ctx->src_lo = 0;
    return ctx->src_left;
}
//-----------------------------------------------------------
//#                        WHATEVER                         #
//-----------------------------------------------------------
/**
 *  first byte = IS_LAST bit + BTYPE + 5 bit padding
 *  +----+---+---+---+---+================================+
 *  |    |  LEN  | NLEN  |... LEN bytes of literal data...|
 *  +----+---+---+---+---+================================+
 */
static int deflate_uncompressed(struct gzip_ctx *ctx)
{
    uint16_t stream_len_flipped, stream_len_conv;
    
    while(!ctx->is_last){
        /* stream len equals always ctx->src_left */
        ctx->fill_src(ctx);
        if(ctx->src_left < ctx->read_len)
            ctx->is_last = true;
        
        stream_len_flipped = ~convert_int16(ctx->src_left);
        stream_len_conv = convert_int16(ctx->src_left);
        fwrite(&ctx->is_last, 1, 1, ctx->dst);
        fwrite(&stream_len_conv, 2, 1, ctx->dst);
        fwrite(&stream_len_flipped, 2, 1, ctx->dst);
        src_write_subset(ctx, ctx->src_left);
    }
    return 0;
};
/**
 *  Looks through lookahead chars and tries to find subset in a sliding window.
 * 
 *  On success returns true and stores distance and length into provided variables
 *  On failure returns 0.
 */
static bool find_cl_pair(struct gzip_ctx *ctx, struct sliding_window *sw, int *distance, int *length)
{
    static uint8_t subset[DEFLATE_MAX_LEN];
    memset(subset, 0, sizeof(subset));

    int subset_inx = 0;
    uint8_t cur_char;
    /* To track previous sw_find_subset and current */
    int tmp_distance1 = 0, tmp_distance2 = 0;

    cur_char = src_get(ctx);
    subset[subset_inx] = cur_char;
    
    while(subset_inx < DEFLATE_MAX_LEN && subset_inx < ctx->src_left){

        subset_inx++;
        if(!src_lookahead_at(ctx, &cur_char, subset_inx))
            break;

        subset[subset_inx] = cur_char;

        if(subset_inx < 2)
            continue;

        /**
         *  IF subset found --> grab next char and try again 
         *  Otherwise return the distance
         * */
        tmp_distance1 = tmp_distance2;
        tmp_distance2 = sw_find_subset(sw, subset, subset_inx + 1);
        if(!tmp_distance2)
            break;
    }
/**
 *  Under diferent conditions we might break the loop
 * 
 *  1) We reached the end of src_left and can't lookahead anymore
 *  2) We reached max possible len (258)
 *  3) We found the widest subset
 *  4) Or no subset at all. In that case we return 0
 * */
    if(subset_inx >= 3 && tmp_distance1 != 0){
        *distance = tmp_distance1;
        *length = subset_inx;
        return true;
    }
    return false;
}

static int deflate_fixed_backtracking(struct gzip_ctx *ctx)
{
    int stream_len;
    int distance, length;
    struct sliding_window sw;
    const DlenCode *dcode, *lcode;
    bool is_last = false;
    HuffmanWindow hw_buffer;
    uint8_t cur_char, *cur_char_ptr;

    sw_init(&sw);
    fixed_table_init();
    hwin_init(&hw_buffer, ctx->dst);

    printf("%s: Entering\n", __func__);
    while(!is_last){
        ctx->fill_src(ctx);
        if(ctx->src_left < ctx->read_len)
            is_last = true;

        hwin_add_bit(&hw_buffer, is_last);
        hwin_add_bit(&hw_buffer, 1);
        hwin_add_bit(&hw_buffer, 0);

        while(ctx->src_left){
            if(find_cl_pair(ctx, &sw, &distance, &length)){
                printf("add pair\n");
                if(hwin_add_dlen(&hw_buffer, distance, length) < 0){
                    fprintf(stderr, "%s: distance: %d\tlength: %d\tIs not valid. Avorting\n", 
                        __func__, distance, length);
                    exit(EXIT_FAILURE);
                }
                cur_char_ptr = src_get_ptr(ctx);
                sw_add_subset(&sw, cur_char_ptr, length);
                ctx->gzip_crc32 = update_crc(ctx->gzip_crc32, cur_char_ptr, length);
                ctx->gzip_sz += length;
                if(!src_advance_at(ctx, length)){
                    fprintf(stderr, "%s: [ABORTING] Was not able to advance %d chars.\nSource left: %d\n", 
                        __func__, length, ctx->src_left);
                    exit(EXIT_FAILURE);
                }
                printf("%s: [DEBUG]: adding subset with len %d: ", __func__, length);
                fwrite(cur_char_ptr, length, 1, stdout);
                putchar('\n');
            } else {
                if(!src_get_adv(ctx, &cur_char))
                    break;
                sw_add_entry(&sw, cur_char);
                hwin_add_hcode(&hw_buffer, &fixed_table[cur_char]);
                ctx->gzip_crc32 = update_crc(ctx->gzip_crc32, &cur_char, 1);
                ctx->gzip_sz += 1;
            }
        }
        hwin_add_hcode(&hw_buffer, &fixed_table[EOB]);
    }
    hw_buffer.flush(ctx->dst, &hw_buffer, 1);
    return 0;
};

static int deflate(struct gzip_ctx *ctx)
{
    switch(ctx->btype){
    case DFLT_UNC:
        return deflate_uncompressed(ctx);
     case DFLT_FIXED:
        return deflate_fixed_backtracking(ctx);
    default:
        printf("unsupported deflate block type\n");
        return -EINVAL;   
    }
}

static void pack_ftr(struct gzip_ctx *ctx)
{
    ctx->gzip_crc32 = convert_int32(ctx->gzip_crc32);
    ctx->gzip_sz = convert_int32(ctx->gzip_sz);
    fwrite(&ctx->gzip_crc32, 4, 1, ctx->dst);
    fwrite(&ctx->gzip_sz, 4, 1, ctx->dst);
}

/* TODO: add support for flags (Do I really need it?) */
static void pack_hdr(struct gzip_ctx *ctx)
{
    static uint8_t ID1 = 0x1F;
    static uint8_t ID2 = 0x8B;
    /** 
     *  Compression method is always deflate so I don't see a reason
     *  to not hardcode it;
     */
    static uint8_t CM = 0x08;
    /* TODO: maybe add later support for some flags */
    static uint8_t flgs = 0x00;
    /* TODO: Do I really care about preseving time stamps? */
    static uint32_t mtime = 0x00;
    /* TODO: Do I really care about extra flags for compressor method (deflate) ?*/
    static uint8_t xflgs = 0x00;
    static uint8_t os  = OS_UNIX;
    static uint8_t buf[10];

    buf[0] = ID1;
    buf[1] = ID2;
    buf[2] = CM;
    buf[3] = flgs;
    snprintf(buf + 4, sizeof(mtime), "%d", mtime);
    buf[8] = xflgs;
    buf[9] = os;

    fwrite(buf, sizeof(buf), 1, ctx->dst);
}

/* TODO: add cmd line parser */
int main(int argc, char *argv[])
{
    struct gzip_ctx ctx;

    if(argc <= 1){
        fprintf(stderr, "destination file should be provided\n");
        exit(EXIT_FAILURE);
    }

    ctx.dst = fopen(argv[1], "wb");
    if(!ctx.dst){
        fprintf(stderr, "%s fopen failed\n", argv[1]);
        exit(EXIT_FAILURE);
    }

    if(argc == 2){
        ctx.__src_stdin = stdin;
        ctx.read_len = 16384;
        ctx.fill_src = src_fill_stdin;
        ctx.__src = malloc(ctx.read_len);
        printf("STDIN mode\n");
    } else {
        ctx.__src_stdin = NULL;
        ctx.read_len = READ_LEN_MAX_SZ;
        ctx.fill_src = src_fill_str;
        ctx.__src = argv[2];
        printf("STRING mode\n");
    }


    ctx.is_last = false;
    ctx.src_lo = 0;
    ctx.gzip_sz = 0;
    ctx.btype = DFLT_FIXED;
    ctx.src_left = ctx.read_len;
    ctx.gzip_crc32 = 0;

    pack_hdr(&ctx);
    deflate(&ctx);
    pack_ftr(&ctx);

    fclose(ctx.dst);
}