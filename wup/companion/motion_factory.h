// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion.h"

// Load the device's factory calibration directly into memory. No files are
// read or written; call before networking and video initialize.
void dswc_motion_factory_load(dswc_motion_calibration *calibration);
