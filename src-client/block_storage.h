#ifndef BLOCK_STORAGE_H
#define BLOCK_STORAGE_H

#include "block.h"
#include "corner_size.h"

/*
 * Compact storage for one padded corner.
 *
 * Only non-air blocks are stored, as 2-byte state ids. A bitmask says
 * which cells are occupied, and rank[] counts the blocks before each
 * 64-cell word so lookups stay O(1). NULL means "all air".
 */
#define BLOCK_STORE_WORDS ((CORNER_PADDED_VOLUME + 63) / 64)

typedef uint16_t BlockStateId;

typedef struct {
    uint64_t occupied[BLOCK_STORE_WORDS];
    uint16_t rank[BLOCK_STORE_WORDS];
    BlockStateId *ids;
    uint16_t count;
    uint16_t capacity;
} BlockStore;

_Static_assert(CORNER_PADDED_VOLUME <= UINT16_MAX,
    "BlockStore counters are 16 bits");

/* Allocates exactly as many ids as there are non-air blocks. */
bool blockStoreEncode(const Block blocks[CORNER_PADDED_VOLUME], BlockStore **out);
void blockStoreDecode(const BlockStore *store, Block blocks[CORNER_PADDED_VOLUME]);
bool blockStoreClone(const BlockStore *source, BlockStore **out);
void blockStoreDestroy(BlockStore *store);

Block blockStoreGet(const BlockStore *store, size_t index);

/* Allocates on the first block, and frees (sets NULL) on the last removal. */
bool blockStoreSet(BlockStore **store, size_t index, Block block);

#endif
