#include "EnginePCH.h"
#include "Navigation/NavMeshBuilder.h"
#include "Navigation/NavGeometry.h"

#include "Recast.h"
#include "DetourAlloc.h"
#include "DetourCommon.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "DetourNavMeshQuery.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <string_view>
#include <vector>

void FRecastPolyMeshDeleter::operator()(rcPolyMesh* Mesh) const
{
	rcFreePolyMesh(Mesh);
}

void FRecastPolyMeshDetailDeleter::operator()(rcPolyMeshDetail* Mesh) const
{
	rcFreePolyMeshDetail(Mesh);
}

int32 FNavRecastBuildResult::GetNumPolygons() const
{
	int32 Sum = 0;
	for (const FNavRecastTile& Tile : Tiles)
	{
		Sum += Tile.PolyMesh ? Tile.PolyMesh->npolys : 0;
	}
	return Sum;
}

void FNavRecastBuildResult::Reset()
{
	Origin[0] = Origin[1] = Origin[2] = 0.0f;
	TileWorldSize = 0.0f;
	TilesX = TilesY = 0;
	Tiles.clear();
}

namespace
{
	// Tunables that are not per agent (not in FNavAgentConfig, to keep the shared header unchanged).
	// Values follow Unreal's ARecastNavMesh defaults where it has one, otherwise the Recast demo.
	constexpr float MaxSimplificationError = 1.3f; // Contour deviation from the region border (cells). UE default
	constexpr float MaxEdgeLength = 1200.0f;       // Longest contour edge before it is split (cm)
	constexpr float MinRegionSize = 0.0f;          // Islands smaller than this are removed (cm, side length). UE default 0
	constexpr float MergeRegionSize = 400.0f;      // Regions smaller than this merge into a neighbor (cm, side length). UE default
	constexpr float DetailSampleDistCells = 6.0f;  // Detail mesh height sample spacing (cells)
	constexpr float DetailSampleMaxErrorCells = 1.0f; // Allowed height error of the detail mesh (cells of ch)
	constexpr int32 MaxVertsPerPoly = 6;           // Detour limit (DT_VERTS_PER_POLYGON)
	static_assert(MaxVertsPerPoly <= DT_VERTS_PER_POLYGON, "Detour cannot store polygons with more vertices");

	// Step 9-2: refuse a tile grid this large before building anything. dtPolyRef is 32-bit here
	// (salt >= 10 bits, so tile bits + polygon bits <= 22); 65536 tiles would leave 6 polygon bits.
	// With CellSize 19 this is 256 x 256 tiles = 6.2 km per side. The exact bit check is in
	// CreateDetourNavMesh, once the real tile/polygon counts are known.
	constexpr int64 MaxTileGridTiles = int64(1) << 16;
	constexpr unsigned int MaxPolyRefIndexBits = 22; // 32 - minimum salt bits (10, dtNavMesh::init)

	// Routes Recast warnings/errors to the engine log. Progress messages are dropped.
	class FNavRecastContext : public rcContext
	{
	public:
		FNavRecastContext()
		    : rcContext(true)
		{
		}

		// One line instead of one warning per removed triangle (hundreds on real terrain).
		void LogDanglingFaceSummary(const FString& AgentName) const
		{
			if (DanglingFaces > 0)
			{
				KRS_LOG(Info, "[Navigation] Recast build '{}': {} dangling detail triangles removed "
				              "(rcBuildPolyMeshDetail 'delaunayHull' warning; polygons are unaffected, "
				              "only the height detail at those spots is coarser).",
				        AgentName, DanglingFaces);
			}
		}

	protected:
		void doLog(const rcLogCategory Category, const char* Message, const int Length) override
		{
			const std::string_view Text(Message, static_cast<size_t>(Length));
			// RecastMeshDetail.cpp delaunayHull: "Removing dangling face %d [%d,%d,%d]."
			// Recast drops a triangle its hull triangulation could not close. Count it, log once.
			if (Category == RC_LOG_WARNING && Text.starts_with("delaunayHull: Removing dangling face"))
			{
				++DanglingFaces;
				return;
			}
			if (Category == RC_LOG_ERROR)
			{
				KRS_LOG(Error, "[Navigation][Recast] {}", Text);
			}
			else if (Category == RC_LOG_WARNING)
			{
				KRS_LOG(Warning, "[Navigation][Recast] {}", Text);
			}
		}

	private:
		int32 DanglingFaces = 0;
	};

	struct FHeightfieldDeleter
	{
		void operator()(rcHeightfield* Hf) const { rcFreeHeightField(Hf); }
	};
	struct FCompactHeightfieldDeleter
	{
		void operator()(rcCompactHeightfield* Chf) const { rcFreeCompactHeightfield(Chf); }
	};
	struct FContourSetDeleter
	{
		void operator()(rcContourSet* Cset) const { rcFreeContourSet(Cset); }
	};

	// XZ footprint of one FNavSolidRange (Recast space), computed once per build instead of once per tile.
	struct FSolidBounds
	{
		float MinX = FLT_MAX, MinZ = FLT_MAX, MaxX = -FLT_MAX, MaxZ = -FLT_MAX;
	};

	std::vector<FSolidBounds> ComputeSolidBounds(const FNavRecastGeometry& Geometry)
	{
		const float* V = Geometry.Vertices.GetData();
		const int32* I = Geometry.Indices.GetData();
		std::vector<FSolidBounds> Out;
		Out.reserve(Geometry.Solids.Num());
		for (const FNavSolidRange& Solid : Geometry.Solids)
		{
			FSolidBounds B;
			for (int32 t = Solid.FirstTriangle; t < Solid.FirstTriangle + Solid.NumTriangles; ++t)
			{
				for (int32 k = 0; k < 3; ++k)
				{
					const float* P = &V[I[t * 3 + k] * 3];
					B.MinX = std::min(B.MinX, P[0]); B.MaxX = std::max(B.MaxX, P[0]);
					B.MinZ = std::min(B.MinZ, P[2]); B.MaxZ = std::max(B.MaxZ, P[2]);
				}
			}
			Out.push_back(B);
		}
		return Out;
	}

	// Recast only voxelizes surfaces: the inside of a closed mesh is empty space. A box or a building
	// placed on the ground leaves the ground under it walkable whenever its inner height is above
	// walkableHeight -> a hidden NavMesh island inside the mesh (projection can snap into it).
	//
	// Rule for a closed mesh with outward faces: a point is inside it iff the first surface of
	// that mesh straight above the point faces up (the ray leaves through the top). Under a bridge
	// or an overhang the first surface above faces down, so those floors are kept.
	//
	// Per solid: collect, per cell column in its footprint, the heights where its non-vertical
	// triangles cross the column center (with their facing). Then every walkable span in that
	// column whose nearest crossing above the floor faces up becomes RC_NULL_AREA.
	// Runs before erosion, so the agent radius is also kept away from the removed spans.
	// Step 9-2: runs per tile on the tile's grid (border included); solids outside it are skipped.
	int32 MarkSpansInsideSolids(const FNavRecastGeometry& Geometry, const std::vector<FSolidBounds>& SolidBounds,
	                            rcCompactHeightfield& Chf)
	{
		struct FCrossing
		{
			float Y;    // Height of the surface at the column center (Recast space)
			bool bUp;   // Facing up (outward normal +Y)
		};

		const float* V = Geometry.Vertices.GetData();
		const int32* I = Geometry.Indices.GetData();
		const float Cs = Chf.cs;
		int32 NumMarked = 0;

		for (int32 SolidIndex = 0; SolidIndex < Geometry.Solids.Num(); ++SolidIndex)
		{
			const FNavSolidRange& Solid = Geometry.Solids[SolidIndex];
			const FSolidBounds& B = SolidBounds[SolidIndex];
			// Footprint of the solid in cells, clamped to this tile's grid (border included).
			// Compared as float first: a solid far outside the tile must not overflow the int cast.
			const float GX0 = std::floor((B.MinX - Chf.bmin[0]) / Cs), GX1 = std::floor((B.MaxX - Chf.bmin[0]) / Cs);
			const float GZ0 = std::floor((B.MinZ - Chf.bmin[2]) / Cs), GZ1 = std::floor((B.MaxZ - Chf.bmin[2]) / Cs);
			if (GX1 < 0.0f || GZ1 < 0.0f || GX0 > static_cast<float>(Chf.width - 1) || GZ0 > static_cast<float>(Chf.height - 1))
			{
				continue; // Not in this tile
			}
			const int32 X0 = std::max(0, static_cast<int32>(GX0));
			const int32 Z0 = std::max(0, static_cast<int32>(GZ0));
			const int32 X1 = std::min(Chf.width - 1, static_cast<int32>(GX1));
			const int32 Z1 = std::min(Chf.height - 1, static_cast<int32>(GZ1));
			const int32 W = X1 - X0 + 1;
			std::vector<std::vector<FCrossing>> Columns(static_cast<size_t>(W) * (Z1 - Z0 + 1));

			// Rasterize each triangle at the column centers it covers (XZ point in triangle)
			for (int32 t = Solid.FirstTriangle; t < Solid.FirstTriangle + Solid.NumTriangles; ++t)
			{
				const float* A = &V[I[t * 3 + 0] * 3];
				const float* B = &V[I[t * 3 + 1] * 3];
				const float* C = &V[I[t * 3 + 2] * 3];
				const float E0x = B[0] - A[0], E0z = B[2] - A[2];
				const float E1x = C[0] - A[0], E1z = C[2] - A[2];
				// Y of cross(E0, E1): the same normal rcMarkWalkableTriangles uses (+Y = facing up)
				const float Ny = E0z * E1x - E0x * E1z;
				if (std::fabs(Ny) < 1e-6f)
				{
					continue; // Vertical: never crosses a vertical column at a single height
				}

				const float TMinX = std::min({A[0], B[0], C[0]}), TMaxX = std::max({A[0], B[0], C[0]});
				const float TMinZ = std::min({A[2], B[2], C[2]}), TMaxZ = std::max({A[2], B[2], C[2]});
				const int32 CX0 = std::max(X0, static_cast<int32>(std::ceil((TMinX - Chf.bmin[0]) / Cs - 0.5f)));
				const int32 CX1 = std::min(X1, static_cast<int32>(std::floor((TMaxX - Chf.bmin[0]) / Cs - 0.5f)));
				const int32 CZ0 = std::max(Z0, static_cast<int32>(std::ceil((TMinZ - Chf.bmin[2]) / Cs - 0.5f)));
				const int32 CZ1 = std::min(Z1, static_cast<int32>(std::floor((TMaxZ - Chf.bmin[2]) / Cs - 0.5f)));

				// Barycentric weights of (Px, Pz) in the XZ projection; Det = -Ny
				const float Det = E0x * E1z - E1x * E0z;
				for (int32 z = CZ0; z <= CZ1; ++z)
				{
					for (int32 x = CX0; x <= CX1; ++x)
					{
						const float Px = Chf.bmin[0] + (x + 0.5f) * Cs - A[0];
						const float Pz = Chf.bmin[2] + (z + 0.5f) * Cs - A[2];
						const float U = (Px * E1z - E1x * Pz) / Det; // weight of B
						const float W2 = (E0x * Pz - Px * E0z) / Det; // weight of C
						if (U < -1e-5f || W2 < -1e-5f || U + W2 > 1.0f + 1e-5f)
						{
							continue;
						}
						const float Y = A[1] + U * (B[1] - A[1]) + W2 * (C[1] - A[1]);
						Columns[static_cast<size_t>(z - Z0) * W + (x - X0)].push_back({Y, Ny > 0.0f});
					}
				}
			}

			// Walkable spans in the footprint: nearest crossing above the floor decides inside/outside
			for (int32 z = Z0; z <= Z1; ++z)
			{
				for (int32 x = X0; x <= X1; ++x)
				{
					const std::vector<FCrossing>& Crossings = Columns[static_cast<size_t>(z - Z0) * W + (x - X0)];
					if (Crossings.empty())
					{
						continue;
					}
					const rcCompactCell& Cell = Chf.cells[x + z * Chf.width];
					for (unsigned int s = Cell.index; s < Cell.index + Cell.count; ++s)
					{
						if (Chf.areas[s] == RC_NULL_AREA)
						{
							continue;
						}
						// Floor = top of the solid span (Recast rounds it up a cell above the surface,
						// so the solid's own bottom face resting on this floor is below it).
						const float Floor = Chf.bmin[1] + Chf.spans[s].y * Chf.ch;
						const FCrossing* Nearest = nullptr;
						for (const FCrossing& Crossing : Crossings)
						{
							if (Crossing.Y > Floor && (!Nearest || Crossing.Y < Nearest->Y))
							{
								Nearest = &Crossing;
							}
						}
						if (Nearest && Nearest->bUp)
						{
							Chf.areas[s] = RC_NULL_AREA;
							++NumMarked;
						}
					}
				}
			}
		}
		return NumMarked;
	}

	// Triangles per tile (Unreal: FRecastGeometryCache per tile, Recast demo: rcChunkyTriMesh).
	// CSR layout: the triangles of tile t are TileTris[TileStart[t] .. TileStart[t + 1]).
	// A triangle goes to every tile whose bounds *with border* its XZ box overlaps, because the
	// border cells of a tile must contain the neighbor's geometry too.
	struct FTileTriangleBuckets
	{
		std::vector<int32> TileStart; // TilesX * TilesY + 1
		std::vector<int32> TileTris;
	};

	void BucketTrianglesByTile(const FNavRecastGeometry& Geometry, const float* Origin, float TileWorldSize,
	                           float BorderWorld, int32 TilesX, int32 TilesY, FTileTriangleBuckets& Out)
	{
		const float* V = Geometry.Vertices.GetData();
		const int32* I = Geometry.Indices.GetData();
		const int32 NumTris = Geometry.GetNumTriangles();

		// Tile t (along one axis) with border covers [Origin + t*S - B, Origin + (t+1)*S + B].
		// A range [Min, Max] overlaps it for t in [ceil((Min - Origin - B) / S) - 1, floor((Max - Origin + B) / S)].
		auto Range = [TileWorldSize, BorderWorld](float Min, float Max, float Orig, int32 NumTiles, int32& T0, int32& T1)
		{
			const float A = std::ceil((Min - Orig - BorderWorld) / TileWorldSize) - 1.0f;
			const float B = std::floor((Max - Orig + BorderWorld) / TileWorldSize);
			T0 = static_cast<int32>(std::max(A, 0.0f));
			T1 = static_cast<int32>(std::min(B, static_cast<float>(NumTiles - 1)));
		};
		auto TriRange = [&](int32 t, int32& X0, int32& X1, int32& Z0, int32& Z1)
		{
			const float* A = &V[I[t * 3 + 0] * 3];
			const float* B = &V[I[t * 3 + 1] * 3];
			const float* C = &V[I[t * 3 + 2] * 3];
			Range(std::min({A[0], B[0], C[0]}), std::max({A[0], B[0], C[0]}), Origin[0], TilesX, X0, X1);
			Range(std::min({A[2], B[2], C[2]}), std::max({A[2], B[2], C[2]}), Origin[2], TilesY, Z0, Z1);
		};

		const size_t NumTiles = static_cast<size_t>(TilesX) * TilesY;
		Out.TileStart.assign(NumTiles + 1, 0);

		// Pass 1: count per tile (stored one slot ahead, then prefix sum -> start offsets)
		for (int32 t = 0; t < NumTris; ++t)
		{
			int32 X0, X1, Z0, Z1;
			TriRange(t, X0, X1, Z0, Z1);
			for (int32 z = Z0; z <= Z1; ++z)
				for (int32 x = X0; x <= X1; ++x)
					++Out.TileStart[static_cast<size_t>(z) * TilesX + x + 1];
		}
		for (size_t i = 0; i < NumTiles; ++i)
		{
			Out.TileStart[i + 1] += Out.TileStart[i];
		}

		// Pass 2: fill
		Out.TileTris.resize(static_cast<size_t>(Out.TileStart[NumTiles]));
		std::vector<int32> Cursor(Out.TileStart.begin(), Out.TileStart.end() - 1);
		for (int32 t = 0; t < NumTris; ++t)
		{
			int32 X0, X1, Z0, Z1;
			TriRange(t, X0, X1, Z0, Z1);
			for (int32 z = Z0; z <= Z1; ++z)
				for (int32 x = X0; x <= X1; ++x)
					Out.TileTris[static_cast<size_t>(Cursor[static_cast<size_t>(z) * TilesX + x]++)] = t;
		}
	}

	enum class ETileBuildResult
	{
		Built,  // Out has a poly mesh + detail mesh
		Empty,  // Nothing walkable in this tile: skipped, not an error
		Failed, // A Recast stage failed (OutFailStage)
	};

	// Input shared by every tile of one agent build.
	struct FTileBuildShared
	{
		const FNavRecastGeometry& Geometry;
		const unsigned char* TriAreas;                 // Per triangle of Geometry (slope test done once)
		const std::vector<FSolidBounds>& SolidBounds;
	};

	// Scratch buffers reused across tiles (avoids two allocations per tile).
	struct FTileScratch
	{
		std::vector<int> Indices;
		std::vector<unsigned char> Areas;
	};

	// The Step 2 pipeline for one tile. TileConfig.bmin/bmax include the border.
	ETileBuildResult BuildTile(FNavRecastContext& Context, const FTileBuildShared& Shared, const int32* TileTris,
	                           int32 NumTileTris, const rcConfig& TileConfig, FTileScratch& Scratch,
	                           FNavRecastTile& Out, const char*& OutFailStage)
	{
		const FNavRecastGeometry& Geometry = Shared.Geometry;

		// Only this tile's triangles, with their precomputed area ids
		Scratch.Indices.resize(static_cast<size_t>(NumTileTris) * 3);
		Scratch.Areas.resize(static_cast<size_t>(NumTileTris));
		for (int32 i = 0; i < NumTileTris; ++i)
		{
			const int32 t = TileTris[i];
			Scratch.Indices[i * 3 + 0] = Geometry.Indices[t * 3 + 0];
			Scratch.Indices[i * 3 + 1] = Geometry.Indices[t * 3 + 1];
			Scratch.Indices[i * 3 + 2] = Geometry.Indices[t * 3 + 2];
			Scratch.Areas[i] = Shared.TriAreas[t];
		}

		// ---- 1. Voxelization ----------------------------------------------------
		// Columns of solid spans over a width x height grid of cs x cs cells (tile + border).
		std::unique_ptr<rcHeightfield, FHeightfieldDeleter> Solid(rcAllocHeightfield());
		if (!Solid || !rcCreateHeightfield(&Context, *Solid, TileConfig.width, TileConfig.height, TileConfig.bmin,
		                                   TileConfig.bmax, TileConfig.cs, TileConfig.ch))
		{
			OutFailStage = "rcCreateHeightfield";
			return ETileBuildResult::Failed;
		}

		// flagMergeThreshold = walkableClimb: when two triangles' spans merge in one cell and their tops
		// are within walkableClimb, the walkable area wins (a floor touching a wall's top edge stays walkable).
		// The rasterizer clips each triangle to the heightfield bounds, so triangles that only reach
		// into the border are cut there.
		if (!rcRasterizeTriangles(&Context, Geometry.Vertices.GetData(), Geometry.GetNumVertices(), Scratch.Indices.data(),
		                          Scratch.Areas.data(), NumTileTris, *Solid, TileConfig.walkableClimb))
		{
			OutFailStage = "rcRasterizeTriangles";
			return ETileBuildResult::Failed;
		}

		// ---- 2. Filtering -------------------------------------------------------
		// Walkable again on top of low obstacles (curbs, stair edges) the agent can step over.
		rcFilterLowHangingWalkableObstacles(&Context, TileConfig.walkableClimb, *Solid);
		// Unwalkable at ledges: a neighbor drop deeper than walkableClimb.
		rcFilterLedgeSpans(&Context, TileConfig.walkableHeight, TileConfig.walkableClimb, *Solid);
		// Unwalkable where the space above the span is lower than the agent.
		rcFilterWalkableLowHeightSpans(&Context, TileConfig.walkableHeight, *Solid);

		// ---- 3. Compact heightfield + erosion -----------------------------------
		// Keep only the open space above walkable spans, with neighbor links.
		std::unique_ptr<rcCompactHeightfield, FCompactHeightfieldDeleter> Compact(rcAllocCompactHeightfield());
		if (!Compact || !rcBuildCompactHeightfield(&Context, TileConfig.walkableHeight, TileConfig.walkableClimb, *Solid, *Compact))
		{
			OutFailStage = "rcBuildCompactHeightfield";
			return ETileBuildResult::Failed;
		}
		Solid.reset(); // The solid heightfield is the largest object; free it before the next stages.

		// Floors hidden inside closed static meshes (Recast does not fill closed volumes).
		MarkSpansInsideSolids(Geometry, Shared.SolidBounds, *Compact);

		// Shrink the walkable area by the agent radius, so the NavMesh is where the agent's center can go.
		// The border (walkableRadius + 3 cells) holds the neighbor tile's spans, so a tile edge is not
		// eroded like a wall; only real walls and the edge of the world are.
		if (!rcErodeWalkableArea(&Context, TileConfig.walkableRadius, *Compact))
		{
			OutFailStage = "rcErodeWalkableArea";
			return ETileBuildResult::Failed;
		}

		// ---- 4. Regions (watershed) ---------------------------------------------
		if (!rcBuildDistanceField(&Context, *Compact))
		{
			OutFailStage = "rcBuildDistanceField";
			return ETileBuildResult::Failed;
		}
		// borderSize: the border cells get their own RC_BORDER_REG regions, so no region (and later no
		// polygon) reaches into the neighbor tile. Recast also stores it in Compact->borderSize, which
		// rcBuildContours / rcBuildPolyMeshDetail use to shift everything back to the tile corner.
		if (!rcBuildRegions(&Context, *Compact, TileConfig.borderSize, TileConfig.minRegionArea, TileConfig.mergeRegionArea))
		{
			OutFailStage = "rcBuildRegions";
			return ETileBuildResult::Failed;
		}

		// ---- 5. Contours --------------------------------------------------------
		std::unique_ptr<rcContourSet, FContourSetDeleter> Contours(rcAllocContourSet());
		if (!Contours || !rcBuildContours(&Context, *Compact, TileConfig.maxSimplificationError, TileConfig.maxEdgeLen, *Contours))
		{
			OutFailStage = "rcBuildContours";
			return ETileBuildResult::Failed;
		}
		if (Contours->nconts == 0)
		{
			return ETileBuildResult::Empty; // e.g. a tile of steep slope only, or just the edge of a mesh in the border
		}

		// ---- 6. Convex polygons + detail mesh -----------------------------------
		Out.PolyMesh.reset(rcAllocPolyMesh());
		if (!Out.PolyMesh || !rcBuildPolyMesh(&Context, *Contours, TileConfig.maxVertsPerPoly, *Out.PolyMesh))
		{
			OutFailStage = "rcBuildPolyMesh";
			return ETileBuildResult::Failed;
		}
		Contours.reset();
		if (Out.PolyMesh->npolys == 0)
		{
			Out.PolyMesh.reset();
			return ETileBuildResult::Empty;
		}

		// The poly mesh is flat per polygon (quantized cells). The detail mesh adds sampled heights so
		// projected points and paths follow slopes and the terrain surface (Step 5/6).
		Out.DetailMesh.reset(rcAllocPolyMeshDetail());
		if (!Out.DetailMesh || !rcBuildPolyMeshDetail(&Context, *Out.PolyMesh, *Compact, TileConfig.detailSampleDist,
		                                              TileConfig.detailSampleMaxError, *Out.DetailMesh))
		{
			OutFailStage = "rcBuildPolyMeshDetail";
			return ETileBuildResult::Failed;
		}
		return ETileBuildResult::Built;
	}
}

void NavMeshBuilder::MakeConfig(const FNavAgentConfig& Agent, const FNavRecastGeometry& Geometry, rcConfig& OutConfig)
{
	std::memset(&OutConfig, 0, sizeof(OutConfig));

	// Voxel size. Everything else in cells is derived from these two.
	OutConfig.cs = Agent.CellSize;
	OutConfig.ch = Agent.CellHeight;

	// Agent in cells. Round toward "safer": the body never fits somewhere it should not.
	OutConfig.walkableSlopeAngle = Agent.MaxSlopeDegrees;
	OutConfig.walkableHeight = static_cast<int>(std::ceil(Agent.AgentHeight / OutConfig.ch));  // Needs at least this much headroom
	OutConfig.walkableClimb = static_cast<int>(std::floor(Agent.StepHeight / OutConfig.ch));   // Never climbs more than StepHeight
	OutConfig.walkableRadius = static_cast<int>(std::ceil(Agent.AgentRadius / OutConfig.cs));  // Erodes at least AgentRadius

	OutConfig.maxEdgeLen = static_cast<int>(MaxEdgeLength / OutConfig.cs);
	OutConfig.maxSimplificationError = MaxSimplificationError;
	OutConfig.minRegionArea = static_cast<int>(rcSqr(MinRegionSize / OutConfig.cs));     // Area in cells
	OutConfig.mergeRegionArea = static_cast<int>(rcSqr(MergeRegionSize / OutConfig.cs)); // Area in cells
	OutConfig.maxVertsPerPoly = MaxVertsPerPoly;
	OutConfig.detailSampleDist = DetailSampleDistCells * OutConfig.cs;
	OutConfig.detailSampleMaxError = DetailSampleMaxErrorCells * OutConfig.ch;

	// Step 9-2: tiled. Every tile's heightfield is tileSize cells plus a border on each side.
	OutConfig.tileSize = NavTileSizeCells;
	OutConfig.borderSize = OutConfig.walkableRadius + NavTileBorderExtraCells;
	OutConfig.width = OutConfig.tileSize + OutConfig.borderSize * 2;
	OutConfig.height = OutConfig.tileSize + OutConfig.borderSize * 2;

	// Whole geometry for now; each tile sets its own bounds (Build).
	rcVcopy(OutConfig.bmin, Geometry.BoundsMin);
	rcVcopy(OutConfig.bmax, Geometry.BoundsMax);
}

void NavMeshBuilder::GetTileGrid(const rcConfig& Config, int32& OutTilesX, int32& OutTilesY)
{
	OutTilesX = OutTilesY = 0;
	if (Config.cs <= 0.0f || Config.tileSize <= 0)
	{
		return;
	}
	int GridW = 0, GridH = 0;
	rcCalcGridSize(Config.bmin, Config.bmax, Config.cs, &GridW, &GridH);
	OutTilesX = (GridW + Config.tileSize - 1) / Config.tileSize;
	OutTilesY = (GridH + Config.tileSize - 1) / Config.tileSize;
}

bool NavMeshBuilder::Build(const FNavRecastGeometry& Geometry, const FNavAgentConfig& Agent, FNavRecastBuildResult& OutResult)
{
	OutResult.Reset();
	OutResult.Agent = Agent;

	const FString AgentName = Agent.Name.ToString();
	auto Fail = [&OutResult, &AgentName](const char* Stage)
	{
		KRS_LOG(Error, "[Navigation] Recast build failed at '{}' (agent '{}').", Stage, AgentName);
		OutResult.Reset();
		return false;
	};

	const int32 NumVerts = Geometry.GetNumVertices();
	const int32 NumTris = Geometry.GetNumTriangles();
	if (NumTris == 0)
	{
		return Fail("input (no triangles)");
	}
	if (Agent.CellSize <= 0.0f || Agent.CellHeight <= 0.0f)
	{
		return Fail("config (CellSize/CellHeight must be > 0)");
	}

	rcConfig Config;
	MakeConfig(Agent, Geometry, Config);
	int32 TilesX = 0, TilesY = 0;
	GetTileGrid(Config, TilesX, TilesY);
	if (TilesX <= 0 || TilesY <= 0)
	{
		return Fail("config (empty grid)");
	}
	if (static_cast<int64>(TilesX) * TilesY > MaxTileGridTiles)
	{
		KRS_LOG(Error, "[Navigation] Recast build '{}': {}x{} tiles of {} cells is more than {} (32-bit dtPolyRef). "
		               "Raise CellSize or shrink the level.",
		        AgentName, TilesX, TilesY, Config.tileSize, MaxTileGridTiles);
		return Fail("config (too many tiles)");
	}

	rcVcopy(OutResult.Origin, Config.bmin);
	OutResult.TileWorldSize = static_cast<float>(Config.tileSize) * Config.cs;
	OutResult.TilesX = TilesX;
	OutResult.TilesY = TilesY;

	FNavRecastContext Context;

	// Per triangle area id, once for the whole geometry: RC_WALKABLE_AREA if the slope is under
	// walkableSlopeAngle, else RC_NULL_AREA (0). Depends on the triangle only, not on the tile.
	TArray<unsigned char> TriAreas;
	TriAreas.SetNum(NumTris);
	std::memset(TriAreas.GetData(), RC_NULL_AREA, static_cast<size_t>(NumTris));
	rcMarkWalkableTriangles(&Context, Config.walkableSlopeAngle, Geometry.Vertices.GetData(), NumVerts,
	                        Geometry.Indices.GetData(), NumTris, TriAreas.GetData());

	const std::vector<FSolidBounds> SolidBounds = ComputeSolidBounds(Geometry);
	const float BorderWorld = static_cast<float>(Config.borderSize) * Config.cs;
	FTileTriangleBuckets Buckets;
	BucketTrianglesByTile(Geometry, OutResult.Origin, OutResult.TileWorldSize, BorderWorld, TilesX, TilesY, Buckets);

	const FTileBuildShared Shared{Geometry, TriAreas.GetData(), SolidBounds};
	FTileScratch Scratch;

	for (int32 TileY = 0; TileY < TilesY; ++TileY)
	{
		for (int32 TileX = 0; TileX < TilesX; ++TileX)
		{
			const size_t TileIndex = static_cast<size_t>(TileY) * TilesX + TileX;
			const int32 First = Buckets.TileStart[TileIndex];
			const int32 Count = Buckets.TileStart[TileIndex + 1] - First;
			if (Count == 0)
			{
				continue; // No geometry in this tile or its border
			}

			// Tile bounds: the tile's square plus borderSize cells on each side (Recast demo / Unreal).
			// Y keeps the whole geometry range: a tile must hold every floor stacked in its columns.
			rcConfig TileConfig = Config;
			TileConfig.bmin[0] = OutResult.Origin[0] + TileX * OutResult.TileWorldSize - BorderWorld;
			TileConfig.bmin[2] = OutResult.Origin[2] + TileY * OutResult.TileWorldSize - BorderWorld;
			TileConfig.bmax[0] = OutResult.Origin[0] + (TileX + 1) * OutResult.TileWorldSize + BorderWorld;
			TileConfig.bmax[2] = OutResult.Origin[2] + (TileY + 1) * OutResult.TileWorldSize + BorderWorld;

			FNavRecastTile Tile;
			Tile.TileX = TileX;
			Tile.TileY = TileY;
			const char* FailStage = "";
			const ETileBuildResult Result = BuildTile(Context, Shared, &Buckets.TileTris[static_cast<size_t>(First)], Count,
			                                          TileConfig, Scratch, Tile, FailStage);
			if (Result == ETileBuildResult::Failed)
			{
				KRS_LOG(Error, "[Navigation] Recast build '{}': tile ({}, {}) failed.", AgentName, TileX, TileY);
				Context.LogDanglingFaceSummary(AgentName);
				return Fail(FailStage);
			}
			if (Result == ETileBuildResult::Built)
			{
				OutResult.Tiles.push_back(std::move(Tile));
			}
		}
	}

	Context.LogDanglingFaceSummary(AgentName); // only rcBuildPolyMeshDetail emits them

	if (OutResult.Tiles.empty())
	{
		return Fail("rcBuildContours (no walkable area in any tile)");
	}

	int32 NumPolyVerts = 0, NumDetailTris = 0, MaxTilePolys = 0;
	for (const FNavRecastTile& Tile : OutResult.Tiles)
	{
		NumPolyVerts += Tile.PolyMesh->nverts;
		NumDetailTris += Tile.DetailMesh->ntris;
		MaxTilePolys = std::max(MaxTilePolys, Tile.PolyMesh->npolys);
	}
	KRS_LOG(Info, "[Navigation] Recast build '{}': {}x{} tiles of {} cells ({} with NavMesh), {} polygons "
	              "(max {} per tile), {} poly verts, {} detail tris.",
	        AgentName, TilesX, TilesY, Config.tileSize, static_cast<int32>(OutResult.Tiles.size()),
	        OutResult.GetNumPolygons(), MaxTilePolys, NumPolyVerts, NumDetailTris);
	return true;
}

bool NavMeshBuilder::CreateDetourNavMesh(FNavRecastBuildResult& Recast, dtNavMesh*& OutNavMesh, dtNavMeshQuery*& OutQuery)
{
	OutNavMesh = nullptr;
	OutQuery = nullptr;

	const FString AgentName = Recast.Agent.Name.ToString();
	auto Fail = [&AgentName](const char* Stage, dtStatus Status = 0)
	{
		KRS_LOG(Error, "[Navigation] Detour NavMesh creation failed at '{}' (agent '{}', status 0x{:08x}).", Stage, AgentName, Status);
		return false;
	};

	if (Recast.Tiles.empty() || Recast.TileWorldSize <= 0.0f)
	{
		return Fail("input (no Recast tiles)");
	}

	int32 MaxTilePolys = 0;
	for (const FNavRecastTile& Tile : Recast.Tiles)
	{
		if (!Tile.PolyMesh || !Tile.DetailMesh || Tile.PolyMesh->npolys == 0)
		{
			return Fail("input (tile without a Recast poly mesh)");
		}
		// Detour stores vertex indices as unsigned short (0xffff = "no vertex"). Per tile now, so only
		// a huge NavTileSizeCells could reach it.
		if (Tile.PolyMesh->nverts >= 0xffff)
		{
			return Fail("vertex limit (65535 per tile; lower NavTileSizeCells)");
		}
		MaxTilePolys = std::max(MaxTilePolys, Tile.PolyMesh->npolys);
	}

	// dtPolyRef (32-bit here) = salt | tile index | polygon index. dtNavMesh::init needs at least 10
	// salt bits, so tile bits + polygon bits <= 22. Sized from what was actually built (empty tiles
	// take no slot), rounded up to powers of two like Detour does internally.
	const unsigned int TileBits = dtIlog2(dtNextPow2(static_cast<unsigned int>(Recast.Tiles.size())));
	const unsigned int PolyBits = dtIlog2(dtNextPow2(static_cast<unsigned int>(MaxTilePolys)));
	if (TileBits + PolyBits > MaxPolyRefIndexBits)
	{
		KRS_LOG(Error, "[Navigation] Detour NavMesh '{}': {} tiles ({} bits) x {} polygons per tile ({} bits) "
		               "do not fit a 32-bit dtPolyRef (max {} bits).",
		        AgentName, static_cast<int32>(Recast.Tiles.size()), TileBits, MaxTilePolys, PolyBits, MaxPolyRefIndexBits);
		return Fail("dtPolyRef bits (too many tiles or polygons)");
	}

	// Tile grid: tile (x, y) covers orig + [x, x+1) * tileWidth on Recast x and [y, y+1) * tileHeight on z.
	dtNavMeshParams MeshParams;
	std::memset(&MeshParams, 0, sizeof(MeshParams));
	rcVcopy(MeshParams.orig, Recast.Origin);
	MeshParams.tileWidth = Recast.TileWorldSize;
	MeshParams.tileHeight = Recast.TileWorldSize;
	MeshParams.maxTiles = 1 << TileBits;
	MeshParams.maxPolys = 1 << PolyBits;

	dtNavMesh* NavMesh = dtAllocNavMesh();
	if (!NavMesh)
	{
		return Fail("dtAllocNavMesh");
	}
	dtStatus Status = NavMesh->init(&MeshParams);
	if (dtStatusFailed(Status))
	{
		dtFreeNavMesh(NavMesh);
		return Fail("dtNavMesh::init", Status);
	}

	size_t TotalDataSize = 0;
	for (FNavRecastTile& Tile : Recast.Tiles)
	{
		rcPolyMesh& Poly = *Tile.PolyMesh;
		const rcPolyMeshDetail& Detail = *Tile.DetailMesh;

		// Area -> flags. Every Recast polygon is RC_WALKABLE_AREA today; anything else gets no flag
		// and is excluded by the query filter.
		for (int i = 0; i < Poly.npolys; ++i)
		{
			Poly.flags[i] = (Poly.areas[i] == RC_WALKABLE_AREA) ? NavPolyFlags::Walk : 0;
		}

		dtNavMeshCreateParams Params;
		std::memset(&Params, 0, sizeof(Params));

		// Polygons (cell coordinates relative to the tile corner) + adjacency. Edges on the tile
		// side carry Recast's portal flag, which Detour turns into links to the neighbor tile.
		Params.verts = Poly.verts;
		Params.vertCount = Poly.nverts;
		Params.polys = Poly.polys;
		Params.polyAreas = Poly.areas;
		Params.polyFlags = Poly.flags;
		Params.polyCount = Poly.npolys;
		Params.nvp = Poly.nvp;

		// Height detail (world units)
		Params.detailMeshes = Detail.meshes;
		Params.detailVerts = Detail.verts;
		Params.detailVertsCount = Detail.nverts;
		Params.detailTris = Detail.tris;
		Params.detailTriCount = Detail.ntris;

		// No off-mesh connections (jump links, ladders): offMeshCon* stay null / 0.

		// Agent in world units (cm). Stored in the tile header: walkableClimb is the height
		// tolerance when Detour links this tile's border edges to the neighbor tile's.
		// The A* path search itself does not read them: the poly mesh already encodes what this agent can walk.
		Params.walkableHeight = Recast.Agent.AgentHeight;
		Params.walkableRadius = Recast.Agent.AgentRadius;
		Params.walkableClimb = Recast.Agent.StepHeight;

		Params.tileX = Tile.TileX;
		Params.tileY = Tile.TileY;
		Params.tileLayer = 0;
		rcVcopy(Params.bmin, Poly.bmin); // Tile corner without border (rcBuildContours removed it)
		rcVcopy(Params.bmax, Poly.bmax);
		Params.cs = Poly.cs;
		Params.ch = Poly.ch;

		// BV tree: AABB tree over the tile's polygons, so findNearestPoly / queryPolygons do not scan
		// every polygon of the tile (Unreal builds one per tile too).
		Params.buildBvTree = true;

		unsigned char* TileData = nullptr;
		int TileDataSize = 0;
		if (!dtCreateNavMeshData(&Params, &TileData, &TileDataSize))
		{
			dtFreeNavMesh(NavMesh);
			return Fail("dtCreateNavMeshData");
		}

		// DT_TILE_FREE_DATA: the NavMesh frees TileData when the tile is removed (dtFreeNavMesh).
		// It takes ownership only if addTile succeeds, so free it ourselves on failure.
		// addTile also connects the new tile to its already-added neighbors (connectExtLinks).
		Status = NavMesh->addTile(TileData, TileDataSize, DT_TILE_FREE_DATA, 0, nullptr);
		if (dtStatusFailed(Status))
		{
			dtFree(TileData);
			dtFreeNavMesh(NavMesh);
			return Fail("dtNavMesh::addTile", Status);
		}
		TotalDataSize += static_cast<size_t>(TileDataSize);
	}

	dtNavMeshQuery* Query = dtAllocNavMeshQuery();
	if (!Query)
	{
		dtFreeNavMesh(NavMesh);
		return Fail("dtAllocNavMeshQuery");
	}

	Status = Query->init(NavMesh, NavMaxQueryNodes);
	if (dtStatusFailed(Status))
	{
		dtFreeNavMeshQuery(Query);
		dtFreeNavMesh(NavMesh);
		return Fail("dtNavMeshQuery::init", Status);
	}

	KRS_LOG(Info, "[Navigation] Detour NavMesh '{}': {} tiles (slots {}, {} polygon slots per tile), {} polygons, {} KB tile data.",
	        AgentName, static_cast<int32>(Recast.Tiles.size()), MeshParams.maxTiles, MeshParams.maxPolys,
	        Recast.GetNumPolygons(), (TotalDataSize + 1023) / 1024);

	OutNavMesh = NavMesh;
	OutQuery = Query;
	return true;
}
