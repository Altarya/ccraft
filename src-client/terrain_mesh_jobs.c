#include "terrain_mesh_jobs.h"

#include "voxel_geometry.h"

#include <string.h>

static void freeJob(TerrainMeshJob *job)
{
    if (!job)
        return;

    SDL_free(job->blocks);
    SDL_memset(job, 0, sizeof(*job));
}

void terrainMeshResultDestroy(TerrainMeshResult *result)
{
    if (!result)
        return;

    voxelMeshDestroy(&result->mesh);
    SDL_memset(result, 0, sizeof(*result));
}

static bool publishResult(
    TerrainMeshJobs *jobs,
    TerrainMeshResult *result
) {
    SDL_LockMutex(jobs->mutex);

    while (
        jobs->running &&
        jobs->resultCount >= TERRAIN_MESH_RESULT_CAPACITY
    ) {
        SDL_WaitCondition(
            jobs->resultSpaceCondition,
            jobs->mutex
        );
    }

    if (!jobs->running) {
        SDL_UnlockMutex(jobs->mutex);
        return false;
    }

    jobs->results[jobs->resultWrite] = *result;

    jobs->resultWrite =
        (jobs->resultWrite + 1) %
        TERRAIN_MESH_RESULT_CAPACITY;

    ++jobs->resultCount;

    SDL_memset(result, 0, sizeof(*result));

    SDL_UnlockMutex(jobs->mutex);

    return true;
}

static int SDLCALL terrainMeshWorker(void *userdata)
{
    TerrainMeshJobs *jobs = userdata;

    for (;;) {
        TerrainMeshJob job = {0};

        SDL_LockMutex(jobs->mutex);

        while (jobs->running && jobs->jobCount == 0) {
            SDL_WaitCondition(
                jobs->jobCondition,
                jobs->mutex
            );
        }

        if (!jobs->running) {
            SDL_UnlockMutex(jobs->mutex);
            break;
        }

        job = jobs->jobs[jobs->jobRead];

        SDL_memset(
            &jobs->jobs[jobs->jobRead],
            0,
            sizeof(TerrainMeshJob)
        );

        jobs->jobRead =
            (jobs->jobRead + 1) %
            TERRAIN_MESH_JOB_CAPACITY;

        --jobs->jobCount;

        SDL_UnlockMutex(jobs->mutex);

        TerrainMeshResult renderResult = {
            .coord = job.coord,
            .revision = job.revision,
            .worldEpoch = job.worldEpoch,
            .collisionOnly = false
        };

        if (job.blocks) {
            renderResult.success = voxelBuildMeshFromBlocks(
                job.blocks,
                &renderResult.mesh,
                false
            );
        }

        /*
         * Publish visual geometry immediately. Do not wait for
         * collision meshing before making this result available.
         */
        bool renderPublished = publishResult(
            jobs,
            &renderResult
        );

        terrainMeshResultDestroy(&renderResult);

        if (!renderPublished) {
            freeJob(&job);
            break;
        }

        /*
         * Collision generation uses the same immutable snapshot,
         * but it is a separate build and a separate result.
         */
        TerrainMeshResult collisionResult = {
            .coord = job.coord,
            .revision = job.revision,
            .worldEpoch = job.worldEpoch,
            .collisionOnly = true
        };

        if (job.blocks) {
            collisionResult.success =
                voxelBuildCollisionFromBlocks(
                    job.blocks,
                    &collisionResult.mesh
                );
        }

        freeJob(&job);

        if (!publishResult(jobs, &collisionResult)) {
            terrainMeshResultDestroy(&collisionResult);
            break;
        }
    }

    return 0;
}

bool terrainMeshJobsInit(
    TerrainMeshJobs *jobs,
    int workerCount
) {
    if (!jobs)
        return false;

    if (jobs->initialized)
        return true;

    SDL_memset(jobs, 0, sizeof(*jobs));

    if (workerCount < 1)
        workerCount = 1;

    if (workerCount > TERRAIN_MESH_MAX_WORKERS)
        workerCount = TERRAIN_MESH_MAX_WORKERS;

    jobs->mutex = SDL_CreateMutex();
    jobs->jobCondition = SDL_CreateCondition();
    jobs->resultSpaceCondition = SDL_CreateCondition();

    if (
        !jobs->mutex ||
        !jobs->jobCondition ||
        !jobs->resultSpaceCondition
    ) {
        goto fail;
    }

    jobs->running = true;

    for (int i = 0; i < workerCount; ++i) {
        jobs->threads[i] = SDL_CreateThread(
            terrainMeshWorker,
            "Terrain Mesh Worker",
            jobs
        );

        if (!jobs->threads[i])
            goto fail;

        ++jobs->threadCount;
    }

    jobs->initialized = true;

    SDL_Log(
        "Terrain mesh workers started: %d",
        jobs->threadCount
    );

    return true;

fail:
    jobs->running = false;

    if (jobs->jobCondition)
        SDL_BroadcastCondition(jobs->jobCondition);

    if (jobs->resultSpaceCondition)
        SDL_BroadcastCondition(jobs->resultSpaceCondition);

    for (int i = 0; i < jobs->threadCount; ++i) {
        SDL_WaitThread(jobs->threads[i], NULL);
        jobs->threads[i] = NULL;
    }

    if (jobs->jobCondition)
        SDL_DestroyCondition(jobs->jobCondition);

    if (jobs->resultSpaceCondition)
        SDL_DestroyCondition(jobs->resultSpaceCondition);

    if (jobs->mutex)
        SDL_DestroyMutex(jobs->mutex);

    SDL_memset(jobs, 0, sizeof(*jobs));

    SDL_Log(
        "Failed to initialize terrain mesh workers: %s",
        SDL_GetError()
    );

    return false;
}

bool terrainMeshJobsSubmit(
    TerrainMeshJobs *jobs,
    TerrainMeshCoord coord,
    uint64_t revision,
    uint64_t worldEpoch,
    const Block *blocks
) {
    if (!jobs || !jobs->initialized || !blocks)
        return false;

    /*
     * Snapshot the entire padded corner before taking the queue lock.
     * The worker never receives a pointer into the live world.
     */
    Block *snapshot = SDL_malloc(
        CORNER_PADDED_VOLUME * sizeof(Block)
    );

    if (!snapshot)
        return false;

    SDL_memcpy(
        snapshot,
        blocks,
        CORNER_PADDED_VOLUME * sizeof(Block)
    );

    SDL_LockMutex(jobs->mutex);

    if (
        !jobs->running ||
        jobs->jobCount >= TERRAIN_MESH_JOB_CAPACITY
    ) {
        SDL_UnlockMutex(jobs->mutex);
        SDL_free(snapshot);
        return false;
    }

    jobs->jobs[jobs->jobWrite] = (TerrainMeshJob) {
        .coord = coord,
        .revision = revision,
        .worldEpoch = worldEpoch,
        .blocks = snapshot
    };

    jobs->jobWrite =
        (jobs->jobWrite + 1) %
        TERRAIN_MESH_JOB_CAPACITY;

    ++jobs->jobCount;

    SDL_SignalCondition(jobs->jobCondition);

    SDL_UnlockMutex(jobs->mutex);

    return true;
}

bool terrainMeshJobsPoll(
    TerrainMeshJobs *jobs,
    TerrainMeshResult *result
) {
    if (!jobs || !jobs->initialized || !result)
        return false;

    SDL_memset(result, 0, sizeof(*result));

    SDL_LockMutex(jobs->mutex);

    if (jobs->resultCount == 0) {
        SDL_UnlockMutex(jobs->mutex);
        return false;
    }

    *result = jobs->results[jobs->resultRead];

    SDL_memset(
        &jobs->results[jobs->resultRead],
        0,
        sizeof(TerrainMeshResult)
    );

    jobs->resultRead =
        (jobs->resultRead + 1) %
        TERRAIN_MESH_RESULT_CAPACITY;

    --jobs->resultCount;

    SDL_SignalCondition(jobs->resultSpaceCondition);

    SDL_UnlockMutex(jobs->mutex);

    return true;
}

void terrainMeshJobsShutdown(TerrainMeshJobs *jobs)
{
    if (!jobs || !jobs->initialized)
        return;

    SDL_LockMutex(jobs->mutex);

    jobs->running = false;

    SDL_BroadcastCondition(jobs->jobCondition);
    SDL_BroadcastCondition(jobs->resultSpaceCondition);

    SDL_UnlockMutex(jobs->mutex);

    for (int i = 0; i < jobs->threadCount; ++i) {
        if (jobs->threads[i]) {
            SDL_WaitThread(jobs->threads[i], NULL);
            jobs->threads[i] = NULL;
        }
    }

    for (size_t i = 0; i < jobs->jobCount; ++i) {
        size_t index =
            (jobs->jobRead + i) %
            TERRAIN_MESH_JOB_CAPACITY;

        freeJob(&jobs->jobs[index]);
    }

    for (size_t i = 0; i < jobs->resultCount; ++i) {
        size_t index =
            (jobs->resultRead + i) %
            TERRAIN_MESH_RESULT_CAPACITY;

        terrainMeshResultDestroy(&jobs->results[index]);
    }

    SDL_DestroyCondition(jobs->jobCondition);
    SDL_DestroyCondition(jobs->resultSpaceCondition);
    SDL_DestroyMutex(jobs->mutex);

    SDL_memset(jobs, 0, sizeof(*jobs));
}