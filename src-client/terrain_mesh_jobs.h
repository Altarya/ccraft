#ifndef TERRAIN_MESH_JOBS_H
#define TERRAIN_MESH_JOBS_H

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdbool.h>

#include "corner.h"

#define TERRAIN_MESH_JOB_CAPACITY    128
#define TERRAIN_MESH_RESULT_CAPACITY  64
#define TERRAIN_MESH_MAX_WORKERS       4

typedef struct {
    int64_t x;
    int64_t y;
    int64_t z;
} TerrainMeshCoord;

typedef struct {
    TerrainMeshCoord coord;
    uint64_t revision;
    uint64_t worldEpoch;
    Block *blocks;
} TerrainMeshJob;

typedef struct {
    TerrainMeshCoord coord;
    uint64_t revision;
    uint64_t worldEpoch;
    VoxelMesh mesh;
    bool success;
    bool collisionOnly;
} TerrainMeshResult;

typedef struct {
    SDL_Thread *threads[TERRAIN_MESH_MAX_WORKERS];
    int threadCount;

    SDL_Mutex *mutex;
    SDL_Condition *jobCondition;
    SDL_Condition *resultSpaceCondition;

    TerrainMeshJob jobs[TERRAIN_MESH_JOB_CAPACITY];
    size_t jobRead;
    size_t jobWrite;
    size_t jobCount;

    TerrainMeshResult results[TERRAIN_MESH_RESULT_CAPACITY];
    size_t resultRead;
    size_t resultWrite;
    size_t resultCount;

    bool running;
    bool initialized;
} TerrainMeshJobs;

bool terrainMeshJobsInit(TerrainMeshJobs *jobs, int workerCount);

bool terrainMeshJobsSubmit(
    TerrainMeshJobs *jobs,
    TerrainMeshCoord coord,
    uint64_t revision,
    uint64_t worldEpoch,
    const Block *blocks
);

/* Non-blocking: returns false immediately when no result is ready. */
bool terrainMeshJobsPoll(
    TerrainMeshJobs *jobs,
    TerrainMeshResult *result
);

void terrainMeshResultDestroy(TerrainMeshResult *result);
void terrainMeshJobsShutdown(TerrainMeshJobs *jobs);

#endif