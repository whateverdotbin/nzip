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

#define IS_LE (*(uint8_t *)&(uint16_t){1})
#define IS_BE (!(IS_LE))

#define READ_LEN_MAX_SZ (2 << 15)   /* 65536 */
#define EOB 256
#define FIXED_PREIX_TABLE_SZ    287

#define FT_WINDOW_SZ        64
#define FT_CRITICAL_ZONE    ((FT_WINDOW_SZ - 2) * 8)
/* align on byte boundary */
#define ALIGN_8(x)  ((x | 0x07) + 1)
#define ALIGN_64(x)  ((x | 0x7F) + 1)
/**
 *  CODE    BITS    RANGE_START     RANGE_END
 */
static int length_code_table[29][4] = {
    {257, 0, 3, 3}, {258, 0, 4, 4}, {259, 0, 5, 5}, {260, 0, 6, 6}, {261, 0, 7, 7},
    {262, 0, 8, 8}, {263, 0, 9, 9}, {264, 0, 10, 10}, {265, 1, 11, 12}, {266, 1, 13, 14},
    {267, 1, 15, 16}, {268, 1, 17, 18}, {269, 2, 19, 22}, {270, 2, 23, 26}, {271, 2, 27, 30},
    {272, 2, 31, 34}, {273, 3, 35, 42}, {274, 3, 43, 50}, {275, 3, 51, 58}, {276, 3, 59, 66},
    {277, 4, 67, 82}, {278, 4, 83, 98}, {279, 4, 99, 114}, {280, 4, 115, 130}, {281, 5, 131, 162},
    {282, 5, 163, 194}, {283, 5, 195, 226}
};
/**
 *  CODE    BITS    RANGE_START     RANGE_END
 */
static int dist_code_table[30][4] = {
    {0, 0, 1, 1}, {1, 0, 2, 2}, {2, 0, 3, 3}, {3, 0, 4, 4}, {4, 1, 5, 6},
    {5, 1, 7, 8}, {6, 2, 9, 12}, {7, 2, 13, 16}, {8, 3, 17, 24}, {9, 3, 25, 32},
    {10, 4, 33, 48}, {11, 4, 49, 64}, {12, 5, 65, 96}, {13, 5, 97, 128}, {14, 6, 129, 192},
    {15, 6, 193, 256}, {16, 7, 257, 384}, {17, 7, 385, 512}, {18, 8, 513, 768}, {19, 8, 769, 1024},
    {20, 9, 1025, 1536}, {21, 9, 1537, 2048}, {22, 10, 2049, 3072}, {23, 10, 3073, 4096}, {24, 11, 4097, 6144},
    {25, 11, 6145, 8192}, {26, 12, 8193, 12288}, {27, 12, 12289, 16384}, {28, 13, 16385, 24576}, {29, 13, 24577, 32768}
};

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
 *  Entry to the fixed prefix code table
 *  
 *  @code: Prefix code.
 *  @bits: How much bits corrend to prefix code.
 */
typedef struct {
    short code;
    short bits;
} fixed_table_ent_t;
/**
 *  Sliding Window for fixed code compression
 * 
 *  How It Works:
 *  1)  Read byte from source.
 *  2)  Add it to sliding window.
 *  3)  Use to backtracking.
 */
struct sliding_window {
    uint16_t pos;
    #define SLIDING_WINDOW_SZ 32768
    uint8_t buffer[SLIDING_WINDOW_SZ];
    /* optimisation flag */
    bool is_overlap;
};
/**
 *  Context struct with frequenly used properties which are shared between functions
 * 
 *  @src_lo: Where we are inside __src;
 *  @src_left: How much data is available until we reach the end;
 *  @is_last: Is last DEFLATE chunk;
 *  @dst: Target's file descriptor;
 *  @__src_stdin: Source file descriptor. NULL is string mode is set;
 *  @__src: Source data. If string mode is set = argv. Otherwise stores data read from __src_stdin;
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
 *  @crc: __src's CRC32;
 *  @src_sz: __src's total len;
 */
struct gzip_ctx {
    size_t src_lo;
    size_t src_sz;
    bool is_last;
    FILE *dst;
    FILE *__src_stdin;
    char *__src;
    size_t (*fill_src)(struct gzip_ctx *ctx);
    int read_len;
    size_t src_left;
    struct sliding_window sw;
    enum DeflateBtype btype;
    uint32_t crc32;
};

static void sw_init(struct sliding_window *sw)
{
    sw->pos = 0;
    sw->is_overlap = false;
}

static void sw_add_entry(struct sliding_window *sw, uint8_t entry)
{
    sw->buffer[sw->pos] = entry;
    sw->pos = (sw->pos + 1) & (SLIDING_WINDOW_SZ - 1);
    if(sw->pos == 0)
        sw->is_overlap = true;
}

static int sw_find_entry(struct sliding_window *sw, uint8_t entry)
{
    int walker = 0;

    if(sw->is_overlap)
        walker = (sw->pos + 1) & (SLIDING_WINDOW_SZ - 1);

    for(int i = sw->pos; i != walker; i = ((i + 1) & (SLIDING_WINDOW_SZ - 1))){
        if(sw->buffer[i] == entry){
            printf("find entry;\n");
            return 1;
        }
    }

    printf("entry not find\n");
    return 0;
}

static uint16_t convert_short(uint16_t byte_short)
{
    if(IS_BE)
        return ntohs(byte_short);
    return byte_short;
}

static uint32_t convert_int(uint32_t byte_int)
{
    if(IS_BE)
        return ntohl(byte_int);
    return byte_int;
}

static char *get_src(struct gzip_ctx *ctx)
{
    return ctx->__src + ctx->src_lo;
}

static size_t fill_src_str(struct gzip_ctx *ctx)
{
    ctx->src_left = strnlen((char *)ctx->__src + ctx->src_lo, ctx->read_len);
    return ctx->src_left;
}

static size_t fill_src_stdin(struct gzip_ctx *ctx)
{
    ctx->src_left = fread(ctx->__src, 1, ctx->read_len, ctx->__src_stdin);
    ctx->src_lo = 0;
    return ctx->src_left;
}
/**
 *  Holds buffer with bits for fixed table compression.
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
 *  @ctx:           gzip context
 */
struct ft_window {
    uint8_t window[FT_WINDOW_SZ];
    int critical_zone;
    int bit_lo;
    void (*flush)(FILE *dst, struct ft_window *ftw, bool is_last);
    struct gzip_ctx *ctx;
};
/**
 *  Flush bits buffer to destination file.
 * 
 *  @dst: Destination file
 *  @ftw: Window with bits to flush
 *  @is_last: Is last window during encryption? Used for flushing buffer with trailing zeroes because block is byte aligned
 */
static void flush_window(FILE *dst, struct ft_window *ftw, bool is_last)
{
    if(is_last && ftw->bit_lo % 8){
        ftw->window[ftw->bit_lo / 8] &= (1 << ftw->bit_lo % 8) - 1;
        ftw->bit_lo = ALIGN_8(ftw->bit_lo);
    }

    if(ftw->bit_lo < 8)
        return;


    int to_cpy, cur_byte;
    
    cur_byte = ftw->bit_lo / 8;
    to_cpy = FT_WINDOW_SZ - cur_byte;
    fwrite(ftw->window, cur_byte, 1, dst);
    memcpy(ftw->window, ftw->window + cur_byte, to_cpy);
    ftw->bit_lo %= 8;
}

static void init_ftw(struct ft_window *ftw, struct gzip_ctx *ctx)
{
    memset(ftw->window, 0, FT_WINDOW_SZ);
    ftw->critical_zone = FT_CRITICAL_ZONE;
    ftw->bit_lo = 0;
    ftw->flush = flush_window;
    ftw->ctx = ctx;
}

static fixed_table_ent_t *ft_entry_get(fixed_table_ent_t *table, int inx)
{
    if(inx < 0 || inx >= FIXED_PREIX_TABLE_SZ)
        return (void *)-EINVAL;
    return &table[inx];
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
/** 
 *  PRIVATE. use ftw_add_bit
 *  
 *  Add bit beginning from The LEAST significant.
 *  
 *  [ ][ ][ ][ ][ ][ ][ ][ ]
 *   ^ (bit 7)            ^ (bit 0)
 */
static inline void __add_bit(uint8_t *base, bool bit, int pos)
{
    if(bit)
        base[pos / 8] |= 1 << pos % 8;
    else
        base[pos / 8] &= ~(1 << pos % 8);
}
/** 
 *  PRIVATE. use ftw_add_fte
 *  
 *  Add fixed table entry to buffer 
 */
static void __add_fte(struct ft_window *ftw, fixed_table_ent_t *fte)
{
    /* Unfortunately this can't be optimized( */
    for(int i = 0; i < fte->bits; i++){
        __add_bit(ftw->window, fte->code & 1 << i, ftw->bit_lo++);
    }
}
/** 
 *  Same as add_bit but returns number of bits and adds additional critical zone check.
 */
static void ftw_add_bit(struct ft_window *ftw, bool bit)
{
    if(ftw->bit_lo >= ftw->critical_zone)
        ftw->flush(ftw->ctx->dst, ftw, 0);

    __add_bit(ftw->window, bit, ftw->bit_lo++);
};
/** 
 *  Same as __add_fte but adds additional critical zone check and flushes buffer.
 */
static void ftw_add_fte(struct ft_window *ftw, fixed_table_ent_t *fte)
{
    if(ftw->bit_lo >= ftw->critical_zone){
        ftw->flush(ftw->ctx->dst, ftw, 0);
    }
    __add_fte(ftw, fte);
}

/**
 *  first byte = IS_LAST bit + BTYPE + 5 bit padding
 *  +----+---+---+---+---+================================+
 *  |    |  LEN  | NLEN  |... LEN bytes of literal data...|
 *  +----+---+---+---+---+================================+
 */
static int deflate_uncompressed(struct gzip_ctx *ctx)
{
    uint16_t stream_len, stream_len_flipped, stream_len_conv;
    

    while(!ctx->is_last){
        stream_len = ctx->fill_src(ctx);
        stream_len_flipped = ~convert_short(stream_len);
        if(stream_len < ctx->read_len)
            ctx->is_last = true;
        
        stream_len_conv = convert_short(stream_len);
        fwrite(&ctx->is_last, 1, 1, ctx->dst);
        fwrite(&stream_len_conv, 2, 1, ctx->dst);
        fwrite(&stream_len_flipped, 2, 1, ctx->dst);
        fwrite(get_src(ctx), stream_len, 1, ctx->dst);
        ctx->crc32 = update_crc(ctx->crc32, get_src(ctx), stream_len);
        ctx->src_lo += stream_len;
        ctx->src_sz += stream_len;
    }
    return 0;
};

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
 *  Generates fixed code table (ALREADY REVERSED!!!).
 *  
 *  Values in range 144-255 are 9 bit long, but they all begining from 1.
 *  Keep that in mind during retrieval.
 * 
 *  ORIGINAL codes:
 * 
 *  0 - 143     8   00110000  - 10111111
 *  144 - 255   9   110010000 - 111111111 
 *  256 - 279   7   0000000   - 0010111
 *  280 - 287   8   11000000  - 11000111
 */
static void generate_fixed_table(fixed_table_ent_t *fixed_table)
{
    int inx = 0;

    for(int i = 0, base = 48; i <= 143; i++){
        fixed_table[inx++] = (fixed_table_ent_t){.bits = 8, .code = reverse_bits(base + i, 8)};
    }
    for(int i = 0, base = 400; i <= 111; i++){
        fixed_table[inx++] = (fixed_table_ent_t){.bits = 9, .code = reverse_bits(base + i, 9)};
    }
    for(int i = 0, base = 0; i <= 23; i++){
        fixed_table[inx++] = (fixed_table_ent_t){.bits = 7, .code = reverse_bits(base + i, 7)};
    }
    for(int i = 0, base = 192; i <= 7; i++){
        fixed_table[inx++] = (fixed_table_ent_t){.bits = 8, .code = reverse_bits(base + i, 8)};
    }
}

/** 
 *  TODO: add backtracking (Sliding Window)
 */
static int deflate_fixed(struct gzip_ctx *ctx)
{
    int stream_len;
    bool is_last = false;
    struct ft_window buffer;
    fixed_table_ent_t fixed_table[FIXED_PREIX_TABLE_SZ];
    fixed_table_ent_t *entry;

    init_ftw(&buffer, ctx);
    generate_fixed_table(fixed_table);

    while(!is_last){
        stream_len = ctx->fill_src(ctx);
        if(stream_len < ctx->read_len)
            is_last = true;

        ftw_add_bit(&buffer, is_last);
        ftw_add_bit(&buffer, 1);
        ftw_add_bit(&buffer, 0);

        for(int i = 0; i < stream_len; i++){
            entry = ft_entry_get(fixed_table, (unsigned char)get_src(ctx)[i]);
            if(entry == (void *)-EINVAL)
                return -EINVAL;
            ftw_add_fte(&buffer, entry);
        }
        ctx->crc32 = update_crc(ctx->crc32, get_src(ctx), stream_len);
        ctx->src_sz += stream_len;
        ftw_add_fte(&buffer, &fixed_table[EOB]);
    }
    buffer.flush(ctx->dst, &buffer, 1);
    return 0;
};

static int deflate_fixed_backtracking(struct gzip_ctx *ctx)
{
    int stream_len;
    bool is_last = false;
    struct ft_window buffer;
    fixed_table_ent_t fixed_table[FIXED_PREIX_TABLE_SZ];
    fixed_table_ent_t *entry;

    init_ftw(&buffer, ctx);
    generate_fixed_table(fixed_table);

    while(!is_last){
        stream_len = ctx->fill_src(ctx);
        if(stream_len < ctx->read_len)
            is_last = true;

        ftw_add_bit(&buffer, is_last);
        ftw_add_bit(&buffer, 1);
        ftw_add_bit(&buffer, 0);

        for(int i = 0; i < stream_len; i++){
            entry = ft_entry_get(fixed_table, (unsigned char)get_src(ctx)[i]);
            if(entry == (void *)-EINVAL)
                return -EINVAL;
            
            /* TODO: backtracking here */
            ftw_add_fte(&buffer, entry);
        }
        ctx->crc32 = update_crc(ctx->crc32, get_src(ctx), stream_len);
        ctx->src_sz += stream_len;
        ftw_add_fte(&buffer, &fixed_table[EOB]);
    }
    buffer.flush(ctx->dst, &buffer, 1);
    return 0;
};


static int deflate(struct gzip_ctx *ctx)
{
    switch(ctx->btype){
    case DFLT_UNC:
        return deflate_uncompressed(ctx);
    case DFLT_FIXED:
        return deflate_fixed(ctx);
    default:
        printf("unsupported deflate block type\n");
        return -EINVAL;   
    }
}

static void pack_ftr(struct gzip_ctx *ctx)
{
    ctx->crc32 = convert_int(ctx->crc32);
    ctx->src_sz = convert_int(ctx->src_sz);
    fwrite(&ctx->crc32, 4, 1, ctx->dst);
    fwrite(&ctx->src_sz, 4, 1, ctx->dst);
}

/* TODO: add cmd line parser */
int main(int argc, char *argv[])
{
    struct gzip_ctx ctx;
    struct sliding_window sw;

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
        ctx.fill_src = fill_src_stdin;
        ctx.__src = malloc(ctx.read_len);
        printf("STDIN mode\n");
    } else {
        ctx.__src_stdin = NULL;
        ctx.read_len = READ_LEN_MAX_SZ;
        ctx.fill_src = fill_src_str;
        ctx.__src = argv[2];
        printf("STRING mode\n");
    }


    ctx.is_last = false;
    ctx.src_lo = 0;
    ctx.src_sz = 0;
    ctx.btype = DFLT_FIXED;
    ctx.src_left = ctx.read_len;
    ctx.crc32 = 0;


    pack_hdr(&ctx);
    deflate(&ctx);
    pack_ftr(&ctx);

    fclose(ctx.dst);
}