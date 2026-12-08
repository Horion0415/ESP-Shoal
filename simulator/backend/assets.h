// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal.h"

// The caller supplies zero-initialized storage. Failed loads release partial results.
bool aquarium_assets_load(ShoalAssets *assets);
void aquarium_assets_release(ShoalAssets *assets);
