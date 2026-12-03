// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#define DSWR_JSON 131072
// The pinned SDK's encoder-ring bound (ENC_END - ENC_RING).
#define DSWC_CAMERA_CAPTURE_MAX 50688u
// Home reply parsing and connected camera capture are mutually exclusive.
// Joining cancels the Home RPC before streaming starts. Reuse its existing
// storage rather than allocating another 99 KiB from the app's small heap.
static union {
    char home_reply[DSWR_JSON+1];
    uint8_t camera[2][DSWC_CAMERA_CAPTURE_MAX];
} dswc_session_scratch;
static int dswc_camera_owns_scratch;
_Static_assert(2u*DSWC_CAMERA_CAPTURE_MAX<=DSWR_JSON+1u,"camera fits existing Home reply storage");
