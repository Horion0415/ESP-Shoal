// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal_pack.h"

// The caller supplies zero-initialized storage. Failed loads release partial results.
bool aquarium_assets_load(ShoalPack *pack);
void aquarium_assets_release(ShoalPack *pack);
