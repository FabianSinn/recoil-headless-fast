/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "YardmapStatusEffectsMap.h"

#include <algorithm>
#include <cassert>
#include <cstring>

YardmapStatusEffectsMap yardmapStatusEffectsMap;

CR_BIND(YardmapStatusEffectsMap, )

CR_REG_METADATA(YardmapStatusEffectsMap, (
	CR_MEMBER(stateMap),
	CR_IGNORED(tileStride),         // rebuilt from stateMap size on PostLoad
	CR_IGNORED(totalExitOnlyCount), // rebuilt from stateMap on PostLoad
	CR_IGNORED(tileExitOnlyCount),  // rebuilt from stateMap on PostLoad
	CR_POSTLOAD(PostLoad)
))

CR_BIND(YardmapStatusEffectsMap::Tile, )

CR_REG_METADATA(YardmapStatusEffectsMap::Tile, (
	CR_MEMBER(squares)
))

void YardmapStatusEffectsMap::ClearTile(int tileId) {
	assert(tileId >= 0 && tileId < static_cast<int>(stateMap.size()));
	memset(&stateMap[tileId], 0, sizeof(Tile));
	totalExitOnlyCount -= tileExitOnlyCount[tileId];
	tileExitOnlyCount[tileId] = 0;
}

void YardmapStatusEffectsMap::InitNewYardmapStatusEffectsMap() {
	const int tilesX = (mapDims.mapx + TILE_SIZE - 1) / TILE_SIZE;
	const int tilesZ = (mapDims.mapy + TILE_SIZE - 1) / TILE_SIZE;

	tileStride = tilesX;
	totalExitOnlyCount = 0;

	stateMap.clear();
	stateMap.resize(tilesX * tilesZ); // value-initialises: squares are zeroed
	tileExitOnlyCount.assign(tilesX * tilesZ, 0);
}

void YardmapStatusEffectsMap::PostLoad() {
	tileStride = (mapDims.mapx + TILE_SIZE - 1) / TILE_SIZE;
	tileExitOnlyCount.assign(stateMap.size(), 0);
	totalExitOnlyCount = 0;
	for (size_t t = 0; t < stateMap.size(); ++t) {
		uint8_t cnt = 0;
		for (int s = 0; s < TILE_AREA; ++s) {
			cnt += ((stateMap[t].squares[s] & EXIT_ONLY) != 0);
		}
		tileExitOnlyCount[t] = cnt;
		totalExitOnlyCount += cnt;
	}
}