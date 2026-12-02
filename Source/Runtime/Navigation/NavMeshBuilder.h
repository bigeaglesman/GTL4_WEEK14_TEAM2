#pragma once

#include "Navigation/NavigationSystem.h"

#include <memory>
#include <vector>

struct rcConfig;
struct rcPolyMesh;
struct rcPolyMeshDetail;
struct FNavRecastGeometry;
class dtNavMesh;
class dtNavMeshQuery;

// Internal to the Navigation module.
// Step 2:   runs the Recast pipeline for one agent
//           (voxelize -> filter -> compact/erode -> regions -> contours -> poly mesh -> detail mesh).
// Step 3:   turns that result into a Detour NavMesh + query object.
// Step 9-2: tiled build (Unreal FRecastTileGenerator). The world is cut into square tiles of
//           NavTileSizeCells cells, and the Step 2 pipeline runs once per tile. Detour stitches the
//           tiles back together (dtNavMesh::addTile). One grid over the whole world overflowed
//           Recast's limits on large terrain (rcCompactCell::index is 24 bits = 16.7M cells,
//           region ids 15 bits, poly mesh vertices 16 bits).

// Detour polygon flags. Query filters (Step 5/6) include Walk; other bits are free for later
// (e.g. Swim, Door). Recast leaves flags at 0, which a default dtQueryFilter would never match.
namespace NavPolyFlags
{
	constexpr unsigned short Walk = 0x01;
}

// Search node pool size of each dtNavMeshQuery (A* open/closed list). Same value as the Recast demo.
// A path that needs more nodes comes back as a partial result (DT_OUT_OF_NODES).
constexpr int32 NavMaxQueryNodes = 2048;

// Step 9-2: tile side in cells (rcConfig::tileSize). Unreal sets it in world units
// (ARecastNavMesh::TileSizeUU, default 1000 cm). Here it is in cells so a tile always has the same
// grid size whatever CellSize is: 128 cells = 2432 cm with the default CellSize 19.
// Why not 1000 cm: dtPolyRef is 32-bit in this build (DT_POLYREF64 off), so tile bits + polygon
// bits must fit in 22. A 1 km map with 1000 cm tiles needs 14 tile bits, leaving 255 polygons per
// tile. 128 cells: ~1800 tiles (11 bits) and up to 2047 polygons per tile.
constexpr int32 NavTileSizeCells = 128;

// Extra cells around each tile (rcConfig::borderSize) so erosion and regions near a tile edge see
// the neighbor tile's geometry; Recast cuts them off again before the poly mesh. Same rule as
// Unreal and the Recast demo: walkableRadius + 3.
constexpr int32 NavTileBorderExtraCells = 3;

struct FRecastPolyMeshDeleter
{
	void operator()(rcPolyMesh* Mesh) const;
};

struct FRecastPolyMeshDetailDeleter
{
	void operator()(rcPolyMeshDetail* Mesh) const;
};

// Recast output of one tile. Poly mesh vertices are in cells relative to PolyMesh->bmin (the tile
// corner without border); detail vertices are absolute (cm, Recast space).
struct FNavRecastTile
{
	int32 TileX = 0; // Column along Recast x (engine X)
	int32 TileY = 0; // Row along Recast z (engine Y). Detour calls it tileY too.
	std::unique_ptr<rcPolyMesh, FRecastPolyMeshDeleter> PolyMesh;               // Polygons + adjacency (cell units)
	std::unique_ptr<rcPolyMeshDetail, FRecastPolyMeshDetailDeleter> DetailMesh; // Height detail triangles (cm)
};

struct FNavRecastBuildResult
{
	FNavAgentConfig Agent;
	float Origin[3] = {0.0f, 0.0f, 0.0f}; // Corner of tile (0, 0), Recast space (= geometry bounds min)
	float TileWorldSize = 0.0f;           // Tile side in cm (NavTileSizeCells * CellSize)
	int32 TilesX = 0;                     // Tile grid covering the geometry bounds
	int32 TilesY = 0;
	// Only tiles that have NavMesh. Empty tiles (no triangles, or nothing walkable) are not stored.
	// std::vector: TArray declares a copy constructor, which a unique_ptr member cannot have.
	std::vector<FNavRecastTile> Tiles;

	int32 GetNumPolygons() const; // Sum over all tiles
	void Reset();
};

namespace NavMeshBuilder
{
	// FNavAgentConfig (cm, degrees) -> rcConfig (cells) shared by every tile: agent values, tileSize,
	// borderSize, and width/height = tileSize + 2 * borderSize. bmin/bmax are the whole geometry
	// bounds; each tile replaces them with its own (BuildTile in the .cpp).
	void MakeConfig(const FNavAgentConfig& Agent, const FNavRecastGeometry& Geometry, rcConfig& OutConfig);

	// Number of tiles covering the geometry bounds of Config (from MakeConfig).
	void GetTileGrid(const rcConfig& Config, int32& OutTilesX, int32& OutTilesY);

	// Builds the poly mesh + detail mesh of every tile for one agent. Geometry is only read, so the
	// same FNavRecastGeometry is shared by every agent. Tiles with nothing walkable are skipped; the
	// build fails only when a Recast stage fails or no tile has NavMesh. On failure logs the failing
	// stage and returns false with OutResult empty.
	bool Build(const FNavRecastGeometry& Geometry, const FNavAgentConfig& Agent, FNavRecastBuildResult& OutResult);

	// Step 3 / 9-2: each Recast tile -> one Detour tile (dtCreateNavMeshData) -> dtNavMesh::addTile,
	// plus a dtNavMeshQuery bound to the NavMesh. Writes the Walk flag into each tile's poly mesh
	// first. Tile data is copied, so Recast can be freed afterwards. On success the caller owns both
	// objects (dtFreeNavMeshQuery, then dtFreeNavMesh). On failure logs the stage, frees everything
	// and leaves both null.
	bool CreateDetourNavMesh(FNavRecastBuildResult& Recast, dtNavMesh*& OutNavMesh, dtNavMeshQuery*& OutQuery);
}
