#include "terrain_mesh_jobs.h"
#include "voxel_geometry.h"

static void freeJob(TerrainMeshJob *job)
{
    if (!job)
        return;

    SDL_free(job->blocks);
    SDL_free(job->fluids);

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

static bool pushJob(
    TerrainMeshJob *queue,
    size_t *read,
    size_t *write,
    size_t *count,
    TerrainMeshJob job,
    bool highPriority
) {
    if (*count >= TERRAIN_MESH_JOB_CAPACITY)
        return false;

    if (highPriority) {
        *read = (
            *read + TERRAIN_MESH_JOB_CAPACITY - 1
        ) % TERRAIN_MESH_JOB_CAPACITY;

        queue[*read] = job;
    }
    else {
        queue[*write] = job;

        *write = (
            *write + 1
        ) % TERRAIN_MESH_JOB_CAPACITY;
    }

    ++(*count);

    return true;
}

/*
 * Collision jobs never contain fluid data.
 */
static bool enqueueBackgroundCollision(
    TerrainMeshJobs *jobs,
    const TerrainMeshJob *source
) {
    if (!jobs || !source || !source->blocks)
        return false;

    const size_t snapshotSize =
        CORNER_PADDED_VOLUME * sizeof(Block);

    Block *snapshot = SDL_malloc(snapshotSize);

    if (!snapshot)
        return false;

    SDL_memcpy(snapshot, source->blocks, snapshotSize);

    TerrainMeshJob job = {
        .coord = source->coord,
        .revision = source->revision,
        .worldEpoch = source->worldEpoch,
        .blocks = snapshot,
        .fluids = NULL,
        .fluidOnly = false
    };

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
        freeJob(&job);
        return false;
    }

    pushJob(
        jobs->collisionJobs,
        &jobs->collisionRead,
        &jobs->collisionWrite,
        &jobs->collisionCount,
        job,
        false
    );

    SDL_SignalCondition(jobs->collisionCondition);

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

        TerrainMeshResult result = {
            .coord = job.coord,
            .revision = job.revision,
            .fluidRevision = job.fluidRevision,
            .worldEpoch = job.worldEpoch,
            .collisionOnly = false
        };

        result.fluidOnly = job.fluidOnly;

        if (job.blocks) {
            if (job.fluidOnly) {
                result.success =
                    voxelBuildFluidMeshFromBlocksAndFluids(
                        job.blocks,
                        job.fluids,
                        &result.mesh
                    );
            }
            else {
                result.success =
                    voxelBuildMeshFromBlocks(
                        job.blocks,
                        &result.mesh,
                        false
                    );

                if (result.success && !job.collisionQueued)
                    enqueueBackgroundCollision(jobs, &job);
            }
        }

        bool published = publishResult(jobs, &result);

        terrainMeshResultDestroy(&result);
        freeJob(&job);

        if (!published)
            break;
    }

    return 0;
}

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

    for (
        int i = 0;
        i < TERRAIN_MESH_MAX_COLLISION_WORKERS;
        ++i
    ) {
        jobs->collisionThreads[i] = SDL_CreateThread(
            terrainCollisionWorker,
            "Terrain Collision Worker",
            jobs
        );

        if (!jobs->collisionThreads[i])
            goto fail;

        ++jobs->collisionThreadCount;
    }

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
        "Terrain workers started: %d render, %d collision",
        jobs->threadCount,
        jobs->collisionThreadCount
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

    for (int i = 0; i < jobs->collisionThreadCount; ++i) {
        if (jobs->collisionThreads[i]) {
            SDL_WaitThread(
                jobs->collisionThreads[i],
                NULL
            );

            jobs->collisionThreads[i] = NULL;
        }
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
    uint64_t fluidRevision,
    uint64_t worldEpoch,
    const Block *blocks,
    const FluidCell *fluids,
    bool highPriority
) {
    (void)fluidRevision;
    (void)fluids;

    if (!jobs || !jobs->initialized)
        return false;

    const size_t blockBytes =
        CORNER_PADDED_VOLUME * sizeof(Block);

    Block *renderBlocks = blocks
        ? SDL_malloc(blockBytes)
        : SDL_calloc(CORNER_PADDED_VOLUME, sizeof(Block));

    Block *collisionBlocks = NULL;

    if (!renderBlocks)
        goto fail;

    if (blocks)
        SDL_memcpy(renderBlocks, blocks, blockBytes);

    if (highPriority) {
        collisionBlocks = SDL_malloc(blockBytes);

        if (!collisionBlocks)
            goto fail;

        if (blocks)
            SDL_memcpy(collisionBlocks, blocks, blockBytes);
        else
            SDL_memset(collisionBlocks, 0, blockBytes);
    }

    SDL_LockMutex(jobs->mutex);

    if (
        !jobs->running ||
        jobs->jobCount >= TERRAIN_MESH_JOB_CAPACITY ||
        (
            highPriority &&
            jobs->collisionCount >= TERRAIN_MESH_JOB_CAPACITY
        )
    ) {
        SDL_UnlockMutex(jobs->mutex);
        goto fail;
    }

    TerrainMeshJob renderJob = {
        .coord = coord,
        .revision = revision,
        .fluidRevision = 0,
        .worldEpoch = worldEpoch,
        .blocks = renderBlocks,
        .fluids = NULL,
        .fluidOnly = false,
        .collisionQueued = highPriority
    };

    if (!pushJob(
        jobs->jobs,
        &jobs->jobRead,
        &jobs->jobWrite,
        &jobs->jobCount,
        renderJob,
        highPriority
    )) {
        SDL_UnlockMutex(jobs->mutex);
        goto fail;
    }

    renderBlocks = NULL;

    if (highPriority) {
        TerrainMeshJob collisionJob = {
            .coord = coord,
            .revision = revision,
            .fluidRevision = 0,
            .worldEpoch = worldEpoch,
            .blocks = collisionBlocks,
            .fluids = NULL,
            .fluidOnly = false
        };

        if (!pushJob(
            jobs->collisionJobs,
            &jobs->collisionRead,
            &jobs->collisionWrite,
            &jobs->collisionCount,
            collisionJob,
            true
        )) {
            /*
             * This should be impossible because capacity was checked
             * while holding the same mutex. Keep this defensive path
             * so a failed collision submission cannot leak its snapshot.
             */
            SDL_UnlockMutex(jobs->mutex);
            goto fail;
        }

        collisionBlocks = NULL;

        SDL_SignalCondition(jobs->collisionCondition);
    }

    SDL_SignalCondition(jobs->jobCondition);

    SDL_UnlockMutex(jobs->mutex);

    return true;

fail:
    SDL_free(renderBlocks);
    SDL_free(collisionBlocks);

    return false;
}

bool terrainMeshJobsSubmitFluid(
    TerrainMeshJobs *jobs,
    TerrainMeshCoord coord,
    uint64_t revision,
    uint64_t fluidRevision,
    uint64_t worldEpoch,
    const Block *blocks,
    const FluidCell *fluids
) {
    if (!jobs || !jobs->initialized)
        return false;

    const size_t blockBytes =
        CORNER_PADDED_VOLUME * sizeof(Block);

    const size_t fluidBytes =
        CORNER_PADDED_VOLUME * sizeof(FluidCell);

    Block *blockCopy = blocks
        ? SDL_malloc(blockBytes)
        : SDL_calloc(CORNER_PADDED_VOLUME, sizeof(Block));

    FluidCell *fluidCopy = fluids
        ? SDL_malloc(fluidBytes)
        : SDL_calloc(CORNER_PADDED_VOLUME, sizeof(FluidCell));

    if (!blockCopy || !fluidCopy) {
        SDL_free(blockCopy);
        SDL_free(fluidCopy);
        return false;
    }

    if (blocks)
        SDL_memcpy(blockCopy, blocks, blockBytes);

    if (fluids)
        SDL_memcpy(fluidCopy, fluids, fluidBytes);

    SDL_LockMutex(jobs->mutex);

    if (
        !jobs->running ||
        jobs->jobCount >= TERRAIN_MESH_JOB_CAPACITY
    ) {
        SDL_UnlockMutex(jobs->mutex);

        SDL_free(blockCopy);
        SDL_free(fluidCopy);

        return false;
    }

    TerrainMeshJob job = {
        .coord = coord,
        .revision = revision,
        .fluidRevision = fluidRevision,
        .worldEpoch = worldEpoch,
        .blocks = blockCopy,
        .fluids = fluidCopy,
        .fluidOnly = true
    };

    if (!pushJob(
        jobs->jobs,
        &jobs->jobRead,
        &jobs->jobWrite,
        &jobs->jobCount,
        job,
        true
    )) {
        SDL_UnlockMutex(jobs->mutex);

        freeJob(&job);

        return false;
    }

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

    for (int i = 0; i < jobs->collisionThreadCount; ++i) {
        if (jobs->collisionThreads[i]) {
            SDL_WaitThread(
                jobs->collisionThreads[i],
                NULL
            );

            jobs->collisionThreads[i] = NULL;
        }
    }

    for (size_t i = 0; i < jobs->jobCount; ++i) {
        size_t index =
            (jobs->jobRead + i) %
            TERRAIN_MESH_JOB_CAPACITY;

        freeJob(&jobs->jobs[index]);
    }

    for (size_t i = 0; i < jobs->collisionCount; ++i) {
        size_t index =
            (jobs->collisionRead + i) %
            TERRAIN_MESH_JOB_CAPACITY;

        freeJob(&jobs->collisionJobs[index]);
    }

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