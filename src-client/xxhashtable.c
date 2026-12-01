#include "xxhashtable.h"
#include <SDL3/SDL_stdinc.h>

// Return 64-bit xxHash
size_t hashKey(const UUID4_T* key) {
    return XXH3_64bits(key->bytes, sizeof(key->bytes));
}

bool hashEqual(const UUID4_T* a, const UUID4_T* b) {
    return SDL_memcmp(a->bytes, b->bytes, sizeof(a->bytes)) == false;
}

hashEntry newHashEntry(void *_data, UUID4_STATE_T *_seed) {
    hashEntry entry;
    entry.value = _data;
    uuid4_gen(_seed, &entry.key);
    uuid4_to_s(entry.key, entry.keyString, sizeof(entry.keyString));
    return entry;
}

UUID4_STATE_T uuid4_seed_string(const char* seed) {
    return XXH3_64bits(seed, strlen(seed));
}