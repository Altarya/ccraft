#ifndef CORNER_SIZE_H
#define CORNER_SIZE_H

/*
 * A corner contains 32x32x32 blocks.
 *
 * Padding adds a one-block border on every side, allowing
 * the mesher to inspect neighbouring blocks when generating
 * geometry at corner boundaries.
 */
#define CORNER_SIZE 32
#define CORNER_PAD  1

#define CORNER_STRIDE (CORNER_SIZE + CORNER_PAD * 2)

#define CORNER_VOLUME \
    (CORNER_SIZE * CORNER_SIZE * CORNER_SIZE)

#define CORNER_PADDED_VOLUME \
    (CORNER_STRIDE * CORNER_STRIDE * CORNER_STRIDE)

/*
 * Index into the padded block array.
 *
 * Coordinates are in engine space: X right, Y up, Z forward.
 */
#define CORNER_INDEX(x, y, z) \
    ((x) + (y) * CORNER_STRIDE + (z) * CORNER_STRIDE * CORNER_STRIDE)

/*
 * Index into the actual 32x32x32 block area,
 * accounting for the padding border.
 */
#define CORNER_BLOCK_INDEX(x, y, z) \
    CORNER_INDEX( \
        (x) + CORNER_PAD, \
        (y) + CORNER_PAD, \
        (z) + CORNER_PAD \
    )

#endif
