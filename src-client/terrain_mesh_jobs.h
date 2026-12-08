#ifndef TERRAIN_MESH_JOBS_H
#define TERRAIN_MESH_JOBS_H

#include "corner.h"

#define TERRAIN_MESH_JOB_CAPACITY       128
#define TERRAIN_MESH_RESULT_CAPACITY     64
#define TERRAIN_MESH_MAX_WORKERS          2
#define TERRAIN_MESH_MAX_COLLISION_WORKERS 1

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
    /* Render workers. */
    SDL_Thread *threads[TERRAIN_MESH_MAX_WORKERS];
    int threadCount;

    /* Dedicated collision workers. */
    SDL_Thread *collisionThreads[TERRAIN_MESH_MAX_COLLISION_WORKERS];
    int collisionThreadCount;

    SDL_Mutex *mutex;

    SDL_Condition *jobCondition;
    SDL_Condition *collisionCondition;
    SDL_Condition *collisionSpaceCondition;
    SDL_Condition *resultSpaceCondition;

    /* Render jobs. */
    TerrainMeshJob jobs[TERRAIN_MESH_JOB_CAPACITY];
    size_t jobRead;
    size_t jobWrite;
    size_t jobCount;

    /* Lower-priority collision jobs. */
    TerrainMeshJob collisionJobs[TERRAIN_MESH_JOB_CAPACITY];
    size_t collisionRead;
    size_t collisionWrite;
    size_t collisionCount;

    /* Completed results. */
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
    const Block *blocks,
    bool highPriority
);

/* Non-blocking: returns false immediately when no result is ready. */
bool terrainMeshJobsPoll(
    TerrainMeshJobs *jobs,
    TerrainMeshResult *result
);

void terrainMeshResultDestroy(TerrainMeshResult *result);
void terrainMeshJobsShutdown(TerrainMeshJobs *jobs);

#endif