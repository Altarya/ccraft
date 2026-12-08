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

/*
 * Render workers enqueue collision work here after publishing
 * their render result.
 *
 * The snapshot ownership transfers to the collision queue.
 */
static bool enqueueCollisionJob(
    TerrainMeshJobs *jobs,
    TerrainMeshJob *job
) {
    SDL_LockMutex(jobs->mutex);

    while (
        jobs->running &&
        jobs->collisionCount >= TERRAIN_MESH_JOB_CAPACITY
    ) {
        SDL_WaitCondition(
            jobs->collisionSpaceCondition,
            jobs->mutex
        );
    }

    if (!jobs->running) {
        SDL_UnlockMutex(jobs->mutex);
        return false;
    }

    jobs->collisionJobs[jobs->collisionWrite] = *job;

    jobs->collisionWrite =
        (jobs->collisionWrite + 1) %
        TERRAIN_MESH_JOB_CAPACITY;

    ++jobs->collisionCount;

    /* Transfer ownership of the snapshot. */
    SDL_memset(job, 0, sizeof(*job));

    SDL_SignalCondition(jobs->collisionCondition);

    SDL_UnlockMutex(jobs->mutex);

    return true;
}

/*
 * Render worker:
 *
 * 1. Take a render job.
 * 2. Build render geometry.
 * 3. Publish the render result.
 * 4. Enqueue collision work.
 * 5. Immediately become available for another render job.
 */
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

        TerrainMeshResult result = {
            .coord = job.coord,
            .revision = job.revision,
            .worldEpoch = job.worldEpoch,
            .collisionOnly = false
        };

        if (job.blocks) {
            result.success = voxelBuildMeshFromBlocks(
                job.blocks,
                &result.mesh,
                false
            );
        }

        bool published = publishResult(jobs, &result);

        terrainMeshResultDestroy(&result);

        if (!published) {
            freeJob(&job);
            break;
        }

        /*
         * The collision worker receives the same immutable
         * snapshot. The render worker does not wait for it.
         */
        if (!enqueueCollisionJob(jobs, &job)) {
            freeJob(&job);
            break;
        }
    }

    return 0;
}

/*
 * Dedicated collision worker.
 *
 * It never occupies a render worker and cannot delay render
 * job scheduling.
 */
static int SDLCALL terrainCollisionWorker(void *userdata)
{
    TerrainMeshJobs *jobs = userdata;

    for (;;) {
        TerrainMeshJob job = {0};

        SDL_LockMutex(jobs->mutex);

        while (
            jobs->running &&
            jobs->collisionCount == 0
        ) {
            SDL_WaitCondition(
                jobs->collisionCondition,
                jobs->mutex
            );
        }

        if (!jobs->running) {
            SDL_UnlockMutex(jobs->mutex);
            break;
        }

        job = jobs->collisionJobs[jobs->collisionRead];

        SDL_memset(
            &jobs->collisionJobs[jobs->collisionRead],
            0,
            sizeof(TerrainMeshJob)
        );

        jobs->collisionRead =
            (jobs->collisionRead + 1) %
            TERRAIN_MESH_JOB_CAPACITY;

        --jobs->collisionCount;

        SDL_SignalCondition(
            jobs->collisionSpaceCondition
        );

        SDL_UnlockMutex(jobs->mutex);

        TerrainMeshResult result = {
            .coord = job.coord,
            .revision = job.revision,
            .worldEpoch = job.worldEpoch,
            .collisionOnly = true
        };

        if (job.blocks) {
            result.success = voxelBuildCollisionFromBlocks(
                job.blocks,
                &result.mesh
            );
        }

        freeJob(&job);

        if (!publishResult(jobs, &result)) {
            terrainMeshResultDestroy(&result);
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
    jobs->collisionCondition = SDL_CreateCondition();
    jobs->collisionSpaceCondition = SDL_CreateCondition();
    jobs->resultSpaceCondition = SDL_CreateCondition();

    if (
        !jobs->mutex ||
        !jobs->jobCondition ||
        !jobs->collisionCondition ||
        !jobs->collisionSpaceCondition ||
        !jobs->resultSpaceCondition
    ) {
        goto fail;
    }

    jobs->running = true;

    /*
     * Start the dedicated collision worker first.
     */
    jobs->collisionThread = SDL_CreateThread(
        terrainCollisionWorker,
        "Terrain Collision Worker",
        jobs
    );

    if (!jobs->collisionThread)
        goto fail;

    /*
     * Start render workers.
     */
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
        "Terrain workers started: %d render, 1 collision",
        jobs->threadCount
    );

    return true;

fail:
    jobs->running = false;

    if (jobs->jobCondition)
        SDL_BroadcastCondition(jobs->jobCondition);

    if (jobs->collisionCondition)
        SDL_BroadcastCondition(jobs->collisionCondition);

    if (jobs->collisionSpaceCondition)
        SDL_BroadcastCondition(jobs->collisionSpaceCondition);

    if (jobs->resultSpaceCondition)
        SDL_BroadcastCondition(jobs->resultSpaceCondition);

    for (int i = 0; i < jobs->threadCount; ++i) {
        if (jobs->threads[i]) {
            SDL_WaitThread(jobs->threads[i], NULL);
            jobs->threads[i] = NULL;
        }
    }

    if (jobs->collisionThread) {
        SDL_WaitThread(jobs->collisionThread, NULL);
        jobs->collisionThread = NULL;
    }

    if (jobs->jobCondition)
        SDL_DestroyCondition(jobs->jobCondition);

    if (jobs->collisionCondition)
        SDL_DestroyCondition(jobs->collisionCondition);

    if (jobs->collisionSpaceCondition)
        SDL_DestroyCondition(jobs->collisionSpaceCondition);

    if (jobs->resultSpaceCondition)
        SDL_DestroyCondition(jobs->resultSpaceCondition);

    if (jobs->mutex)
        SDL_DestroyMutex(jobs->mutex);

    SDL_memset(jobs, 0, sizeof(*jobs));

    SDL_Log(
        "Failed to initialize terrain workers: %s",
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
    SDL_BroadcastCondition(jobs->collisionCondition);
    SDL_BroadcastCondition(jobs->collisionSpaceCondition);
    SDL_BroadcastCondition(jobs->resultSpaceCondition);

    SDL_UnlockMutex(jobs->mutex);

    for (int i = 0; i < jobs->threadCount; ++i) {
        if (jobs->threads[i]) {
            SDL_WaitThread(jobs->threads[i], NULL);
            jobs->threads[i] = NULL;
        }
    }

    if (jobs->collisionThread) {
        SDL_WaitThread(jobs->collisionThread, NULL);
        jobs->collisionThread = NULL;
    }

    /* Free pending render jobs. */
    for (size_t i = 0; i < jobs->jobCount; ++i) {
        size_t index =
            (jobs->jobRead + i) %
            TERRAIN_MESH_JOB_CAPACITY;

        freeJob(&jobs->jobs[index]);
    }

    /* Free pending collision jobs. */
    for (size_t i = 0; i < jobs->collisionCount; ++i) {
        size_t index =
            (jobs->collisionRead + i) %
            TERRAIN_MESH_JOB_CAPACITY;

        freeJob(&jobs->collisionJobs[index]);
    }

    /* Free unconsumed results. */
    for (size_t i = 0; i < jobs->resultCount; ++i) {
        size_t index =
            (jobs->resultRead + i) %
            TERRAIN_MESH_RESULT_CAPACITY;

        terrainMeshResultDestroy(&jobs->results[index]);
    }

    SDL_DestroyCondition(jobs->jobCondition);
    SDL_DestroyCondition(jobs->collisionCondition);
    SDL_DestroyCondition(jobs->collisionSpaceCondition);
    SDL_DestroyCondition(jobs->resultSpaceCondition);

    SDL_DestroyMutex(jobs->mutex);

    SDL_memset(jobs, 0, sizeof(*jobs));
}