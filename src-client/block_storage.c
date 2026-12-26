#include "block_storage.h"

/*
 * A Block has 26 meaningful bits, so it cannot be squeezed into 16.
 * Instead a 16-bit id names a block state:
 *
 *   0..255  plain, unrotated full cube of that type (0 is air)
 *   256..   any other state, registered the first time it is seen
 */
#define PLAIN_STATES 256u
#define EXTRA_STATES (65536u - PLAIN_STATES)
#define HASH_SIZE    131072u

static Block extraStates[EXTRA_STATES];
static uint32_t extraCount = 0;
static BlockStateId stateHash[HASH_SIZE]; /* 0 = empty slot */
static SDL_SpinLock stateLock = 0;

static uint32_t stateKey(Block b)
{
    return (uint32_t)b.type
        | (uint32_t)b.shape << 8
        | (uint32_t)b.width << 11
        | (uint32_t)b.height << 15
        | (uint32_t)b.depth << 19
        | (uint32_t)b.rotation << 23;
}

static bool stateId(Block block, BlockStateId *out)
{
    if (
        block.type == BLOCK_AIR ||
        stateKey(block) == stateKey(voxelBlockCreate(block.type))
    ) {
        *out = block.type;
        return true;
    }

    const uint32_t key = stateKey(block);
    uint32_t slot = (key * 2654435761u) >> 15; /* 17 bits */
    bool found = false;

    SDL_LockSpinlock(&stateLock);

    for (;;) {
        const BlockStateId id = stateHash[slot];

        if (id == 0)
            break;

        if (stateKey(extraStates[id - PLAIN_STATES]) == key) {
            *out = id;
            found = true;
            break;
        }

        slot = (slot + 1) % HASH_SIZE;
    }

    if (!found && extraCount < EXTRA_STATES) {
        extraStates[extraCount] = block;
        *out = stateHash[slot] = (BlockStateId)(PLAIN_STATES + extraCount++);
        found = true;
    }

    SDL_UnlockSpinlock(&stateLock);

    return found;
}

/*
 * Lock-free: entries never change, and an id only reaches another
 * thread through a mutex-protected queue after its entry is written.
 */
static Block stateBlock(BlockStateId id)
{
    return id < PLAIN_STATES
        ? voxelBlockCreate((uint8_t)id)
        : extraStates[id - PLAIN_STATES];
}

void blockStoreDestroy(BlockStore *store)
{
    if (!store)
        return;

    SDL_free(store->ids);
    SDL_free(store);
}

bool blockStoreEncode(const Block blocks[CORNER_PADDED_VOLUME], BlockStore **out)
{
    *out = NULL;

    size_t count = 0;

    for (size_t i = 0; i < CORNER_PADDED_VOLUME; ++i)
        count += blocks[i].type != BLOCK_AIR;

    if (count == 0)
        return true;

    BlockStore *store = SDL_calloc(1, sizeof(*store));

    if (!store)
        return false;

    store->ids = SDL_malloc(count * sizeof(BlockStateId));

    if (!store->ids)
        goto fail;

    store->capacity = (uint16_t)count;

    for (size_t i = 0; i < CORNER_PADDED_VOLUME; ++i) {
        if (i % 64 == 0)
            store->rank[i / 64] = store->count;

        if (blocks[i].type == BLOCK_AIR)
            continue;

        if (!stateId(blocks[i], &store->ids[store->count]))
            goto fail;

        store->occupied[i / 64] |= UINT64_C(1) << (i % 64);
        ++store->count;
    }

    *out = store;
    return true;

fail:
    blockStoreDestroy(store);
    return false;
}

void blockStoreDecode(const BlockStore *store, Block blocks[CORNER_PADDED_VOLUME])
{
    SDL_memset(blocks, 0, CORNER_PADDED_VOLUME * sizeof(Block));

    if (!store)
        return;

    size_t next = 0;

    for (size_t word = 0; word < BLOCK_STORE_WORDS; ++word) {
        uint64_t bits = store->occupied[word];

        while (bits) {
            const int bit = __builtin_ctzll(bits);

            blocks[word * 64 + (size_t)bit] = stateBlock(store->ids[next++]);
            bits &= bits - 1;
        }
    }
}

bool blockStoreClone(const BlockStore *source, BlockStore **out)
{
    *out = NULL;

    if (!source)
        return true;

    BlockStore *copy = SDL_malloc(sizeof(*copy));

    if (!copy)
        return false;

    *copy = *source;
    copy->capacity = source->count;
    copy->ids = SDL_malloc(source->count * sizeof(BlockStateId));

    if (!copy->ids) {
        SDL_free(copy);
        return false;
    }

    SDL_memcpy(copy->ids, source->ids, source->count * sizeof(BlockStateId));

    *out = copy;
    return true;
}

/* Position of a cell's id within ids[]. */
static size_t storePosition(const BlockStore *store, size_t index)
{
    const uint64_t below = (UINT64_C(1) << (index % 64)) - 1;

    return store->rank[index / 64] +
        (size_t)__builtin_popcountll(store->occupied[index / 64] & below);
}

static bool storeOccupied(const BlockStore *store, size_t index)
{
    return (store->occupied[index / 64] >> (index % 64)) & 1;
}

Block blockStoreGet(const BlockStore *store, size_t index)
{
    if (!store || !storeOccupied(store, index))
        return voxelBlockCreate(BLOCK_AIR);

    return stateBlock(store->ids[storePosition(store, index)]);
}

/* Capacity changes in small steps so edits don't reallocate every time. */
static bool storeResize(BlockStore *store, size_t capacity)
{
    if (capacity > CORNER_PADDED_VOLUME)
        capacity = CORNER_PADDED_VOLUME;

    BlockStateId *ids =
        SDL_realloc(store->ids, capacity * sizeof(BlockStateId));

    if (!ids)
        return false;

    store->ids = ids;
    store->capacity = (uint16_t)capacity;
    return true;
}

bool blockStoreSet(BlockStore **storePointer, size_t index, Block block)
{
    if (!storePointer || index >= CORNER_PADDED_VOLUME)
        return false;

    BlockStore *store = *storePointer;
    const bool present = store && storeOccupied(store, index);
    const uint64_t mask = UINT64_C(1) << (index % 64);

    if (block.type == BLOCK_AIR) {
        if (!present)
            return true;

        const size_t position = storePosition(store, index);

        SDL_memmove(
            &store->ids[position],
            &store->ids[position + 1],
            (store->count - position - 1) * sizeof(BlockStateId)
        );

        store->occupied[index / 64] &= ~mask;
        --store->count;

        for (size_t w = index / 64 + 1; w < BLOCK_STORE_WORDS; ++w)
            --store->rank[w];

        if (store->count == 0) {
            blockStoreDestroy(store);
            *storePointer = NULL;
        }
        else if (store->capacity - store->count > 128) {
            /* A failed shrink is harmless. */
            (void)storeResize(store, store->count + 64u);
        }

        return true;
    }

    BlockStateId id;

    if (!stateId(block, &id))
        return false;

    if (present) {
        store->ids[storePosition(store, index)] = id;
        return true;
    }

    const bool created = !store;

    if (created) {
        store = SDL_calloc(1, sizeof(*store));

        if (!store)
            return false;
    }

    if (
        store->count == store->capacity &&
        !storeResize(store, store->capacity + 64u)
    ) {
        if (created)
            SDL_free(store);

        return false;
    }

    const size_t position = storePosition(store, index);

    SDL_memmove(
        &store->ids[position + 1],
        &store->ids[position],
        (store->count - position) * sizeof(BlockStateId)
    );

    store->ids[position] = id;
    store->occupied[index / 64] |= mask;
    ++store->count;

    for (size_t w = index / 64 + 1; w < BLOCK_STORE_WORDS; ++w)
        ++store->rank[w];

    *storePointer = store;
    return true;
}
