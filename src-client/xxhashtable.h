/* A dead simple probably not very safe hash table implementation in C using the xxHash
alogrithm, a modified version of: HashTabletps://github.com/benhoyt/HashTable/blob/master/HashTable.c
modified with my usual naming conventions as well as to be single header */

#ifndef XXHASHashTableABLEHED
#define XXHASHashTableABLEHED

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <inttypes.h>
#include <string.h>

#include <xxhash.h>

// Hash table structure: create with createHashTable, free with destroyHashTable.
typedef struct HashTable HashTable;

// Hash table iterator: create with createHashTableIterator, iterate with nextHashTableEntry.
typedef struct {
    const char* key;  // current key
    void* value;      // current value

    // Don't use these fields directly.
    HashTable* _table;       // reference to hash table being iterated
    size_t _index;    // current index into HashTable._entries
} HashTableIterator;

// Hash table entry (slot may be filled or empty).
typedef struct {
    const char* key;  // key is NULL if this slot is empty
    void* value;
} HashTableEntry;

// Hash table structure: create with createHashTable, free with destroyHashTable.
struct HashTable {
    HashTableEntry* entries;  // hash slots
    size_t capacity;    // size of _entries array
    size_t length;      // number of items in hash table
};

#define INITIAL_CAPACITY 16  // must not be zero

// Create hash table and return pointer to it, or NULL if out of memory.
HashTable* createHashTable(void);

// Free memory allocated for hash table, including allocated keys.
void destroyHashTable(HashTable* table);
// Return 64-bit xxHash
static uint64_t hash_key(const char* key);

// Get item with given key (NUL-terminated) from hash table. Return
// value (which was set with setHashTableEntry), or NULL if key not found.
void* getHashTableEntry(HashTable* table, const char* key);

// Set item with given key (NUL-terminated) to value (which must not
// be NULL). If not already present in table, key is copied to newly
// allocated memory (keys are freed automatically when destroyHashTable is
// called). Return address of copied key, or NULL if out of memory.
const char* setHashTableEntry(HashTable* table, const char* key, void* value);

// Return number of items in hash table.
size_t getHashTableLength(HashTable* table);

// Return new hash table iterator (for use with nextHashTableEntry).
HashTableIterator createHashTableIterator(HashTable* table);

// Move iterator to next item in hash table, update iterator's key
// and value to current item, and return true. If there are no more
// items, return false. Don't call setHashTableEntry during iteration.
bool nextHashTableEntry(HashTableIterator* it);

#endif
