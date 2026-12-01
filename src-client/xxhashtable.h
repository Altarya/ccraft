#ifndef XXHASHashTableABLEHED
#define XXHASHashTableABLEHED

#include <stc/types.h>
#include <stdint.h>
#include <stdbool.h>
#include <inttypes.h>

#include <xxhash.h>

#include <uuid4.h>

typedef struct {
    UUID4_T key;  // key is NULL if this slot is empty
    char keyString[UUID4_STR_BUFFER_SIZE];  // key is NULL if this slot is empty
    void* value;
} hashEntry;

typedef XXH64_hash_t xxhash;

size_t hashKey(const UUID4_T* key);
bool hashEqual(const UUID4_T* a, const UUID4_T* b);
hashEntry newHashEntry(void *_data, UUID4_STATE_T *_seed);
UUID4_STATE_T uuid4_seed_string(const char* seed);

#define T hmap_xxhash, UUID4_T, hashEntry
#define i_hash hashKey
#define i_eq hashEqual
#include <stc/hashmap.h>

#endif
