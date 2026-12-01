#include "EnginePCH.h"
#include "Navigation/NavMeshBuilder.h"
#include "Navigation/NavGeometry.h"

#include "Recast.h"
#include "DetourAlloc.h"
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
	return PolyMesh ? PolyMesh->npolys : 0;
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
	int32 MarkSpansInsideSolids(const FNavRecastGeometry& Geometry, rcCompactHeightfield& Chf)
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

		for (const FNavSolidRange& Solid : Geometry.Solids)
		{
			// Footprint of the solid in cells (bounds of its vertices, clamped to the grid)
			float MinX = FLT_MAX, MinZ = FLT_MAX, MaxX = -FLT_MAX, MaxZ = -FLT_MAX;
			for (int32 t = Solid.FirstTriangle; t < Solid.FirstTriangle + Solid.NumTriangles; ++t)
			{
				for (int32 k = 0; k < 3; ++k)
				{
					const float* P = &V[I[t * 3 + k] * 3];
					MinX = std::min(MinX, P[0]); MaxX = std::max(MaxX, P[0]);
					MinZ = std::min(MinZ, P[2]); MaxZ = std::max(MaxZ, P[2]);
				}
			}
			const int32 X0 = std::max(0, static_cast<int32>(std::floor((MinX - Chf.bmin[0]) / Cs)));
			const int32 Z0 = std::max(0, static_cast<int32>(std::floor((MinZ - Chf.bmin[2]) / Cs)));
			const int32 X1 = std::min(Chf.width - 1, static_cast<int32>(std::floor((MaxX - Chf.bmin[0]) / Cs)));
			const int32 Z1 = std::min(Chf.height - 1, static_cast<int32>(std::floor((MaxZ - Chf.bmin[2]) / Cs)));
			if (X0 > X1 || Z0 > Z1)
			{
				continue;
			}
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

	// Single tile covering all geometry: no border cells needed (no neighbor tiles to stitch).
	OutConfig.tileSize = 0;
	OutConfig.borderSize = 0;

	rcVcopy(OutConfig.bmin, Geometry.BoundsMin);
	rcVcopy(OutConfig.bmax, Geometry.BoundsMax);
	rcCalcGridSize(OutConfig.bmin, OutConfig.bmax, OutConfig.cs, &OutConfig.width, &OutConfig.height);
}

bool NavMeshBuilder::Build(const FNavRecastGeometry& Geometry, const FNavAgentConfig& Agent, FNavRecastBuildResult& OutResult)
{
	OutResult.PolyMesh.reset();
	OutResult.DetailMesh.reset();
	OutResult.Agent = Agent;

	const FString AgentName = Agent.Name.ToString();
	auto Fail = [&OutResult, &AgentName](const char* Stage)
	{
		KRS_LOG(Error, "[Navigation] Recast build failed at '{}' (agent '{}').", Stage, AgentName);
		OutResult.PolyMesh.reset();
		OutResult.DetailMesh.reset();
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
	if (Config.width <= 0 || Config.height <= 0)
	{
		return Fail("config (empty grid)");
	}

	FNavRecastContext Context;

	// ---- 1. Voxelization ----------------------------------------------------
	// Columns of solid spans over a width x height grid of cs x cs cells.
	std::unique_ptr<rcHeightfield, FHeightfieldDeleter> Solid(rcAllocHeightfield());
	if (!Solid || !rcCreateHeightfield(&Context, *Solid, Config.width, Config.height, Config.bmin, Config.bmax, Config.cs, Config.ch))
	{
		return Fail("rcCreateHeightfield");
	}

	// Per triangle area id: RC_WALKABLE_AREA if the slope is under walkableSlopeAngle, else RC_NULL_AREA (0).
	TArray<unsigned char> TriAreas;
	TriAreas.SetNum(NumTris);
	std::memset(TriAreas.GetData(), RC_NULL_AREA, static_cast<size_t>(NumTris));
	rcMarkWalkableTriangles(&Context, Config.walkableSlopeAngle, Geometry.Vertices.GetData(), NumVerts,
	                        Geometry.Indices.GetData(), NumTris, TriAreas.GetData());

	// flagMergeThreshold = walkableClimb: when two triangles' spans merge in one cell and their tops
	// are within walkableClimb, the walkable area wins (a floor touching a wall's top edge stays walkable).
	if (!rcRasterizeTriangles(&Context, Geometry.Vertices.GetData(), NumVerts, Geometry.Indices.GetData(),
	                          TriAreas.GetData(), NumTris, *Solid, Config.walkableClimb))
	{
		return Fail("rcRasterizeTriangles");
	}

	// ---- 2. Filtering -------------------------------------------------------
	// Walkable again on top of low obstacles (curbs, stair edges) the agent can step over.
	rcFilterLowHangingWalkableObstacles(&Context, Config.walkableClimb, *Solid);
	// Unwalkable at ledges: a neighbor drop deeper than walkableClimb.
	rcFilterLedgeSpans(&Context, Config.walkableHeight, Config.walkableClimb, *Solid);
	// Unwalkable where the space above the span is lower than the agent.
	rcFilterWalkableLowHeightSpans(&Context, Config.walkableHeight, *Solid);

	// ---- 3. Compact heightfield + erosion -----------------------------------
	// Keep only the open space above walkable spans, with neighbor links.
	std::unique_ptr<rcCompactHeightfield, FCompactHeightfieldDeleter> Compact(rcAllocCompactHeightfield());
	if (!Compact || !rcBuildCompactHeightfield(&Context, Config.walkableHeight, Config.walkableClimb, *Solid, *Compact))
	{
		return Fail("rcBuildCompactHeightfield");
	}
	Solid.reset(); // The solid heightfield is the largest object; free it before the next stages.

	// Floors hidden inside closed static meshes (Recast does not fill closed volumes).
	if (const int32 NumInside = MarkSpansInsideSolids(Geometry, *Compact); NumInside > 0)
	{
		KRS_LOG(Info, "[Navigation] Recast build '{}': {} spans inside static meshes removed.", AgentName, NumInside);
	}

	// Shrink the walkable area by the agent radius, so the NavMesh is where the agent's center can go.
	if (!rcErodeWalkableArea(&Context, Config.walkableRadius, *Compact))
	{
		return Fail("rcErodeWalkableArea");
	}

	// ---- 4. Regions (watershed) ---------------------------------------------
	if (!rcBuildDistanceField(&Context, *Compact))
	{
		return Fail("rcBuildDistanceField");
	}
	if (!rcBuildRegions(&Context, *Compact, Config.borderSize, Config.minRegionArea, Config.mergeRegionArea))
	{
		return Fail("rcBuildRegions");
	}

	// ---- 5. Contours --------------------------------------------------------
	std::unique_ptr<rcContourSet, FContourSetDeleter> Contours(rcAllocContourSet());
	if (!Contours || !rcBuildContours(&Context, *Compact, Config.maxSimplificationError, Config.maxEdgeLen, *Contours))
	{
		return Fail("rcBuildContours");
	}
	if (Contours->nconts == 0)
	{
		return Fail("rcBuildContours (no walkable area left)");
	}

	// ---- 6. Convex polygons + detail mesh -----------------------------------
	OutResult.PolyMesh.reset(rcAllocPolyMesh());
	if (!OutResult.PolyMesh || !rcBuildPolyMesh(&Context, *Contours, Config.maxVertsPerPoly, *OutResult.PolyMesh))
	{
		return Fail("rcBuildPolyMesh");
	}
	Contours.reset();

	// The poly mesh is flat per polygon (quantized cells). The detail mesh adds sampled heights so
	// projected points and paths follow slopes and the terrain surface (Step 5/6).
	OutResult.DetailMesh.reset(rcAllocPolyMeshDetail());
	const bool bDetailOk = OutResult.DetailMesh &&
	    rcBuildPolyMeshDetail(&Context, *OutResult.PolyMesh, *Compact, Config.detailSampleDist, Config.detailSampleMaxError, *OutResult.DetailMesh);
	Context.LogDanglingFaceSummary(AgentName); // the only stage that emits them
	if (!bDetailOk)
	{
		return Fail("rcBuildPolyMeshDetail");
	}

	KRS_LOG(Info, "[Navigation] Recast build '{}': grid {}x{}, {} polygons, {} poly verts, {} detail tris.",
	        AgentName, Config.width, Config.height, OutResult.PolyMesh->npolys, OutResult.PolyMesh->nverts,
	        OutResult.DetailMesh->ntris);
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

	if (!Recast.PolyMesh || !Recast.DetailMesh || Recast.PolyMesh->npolys == 0)
	{
		return Fail("input (no Recast poly mesh)");
	}
	rcPolyMesh& Poly = *Recast.PolyMesh;
	const rcPolyMeshDetail& Detail = *Recast.DetailMesh;

	// Detour stores vertex indices as unsigned short (0xffff = "no vertex").
	if (Poly.nverts >= 0xffff)
	{
		return Fail("vertex limit (65535 per tile; terrain needs a tiled build)");
	}

	// Area -> flags. Every Recast polygon is RC_WALKABLE_AREA today; anything else gets no flag
	// and is excluded by the query filter.
	for (int i = 0; i < Poly.npolys; ++i)
	{
		Poly.flags[i] = (Poly.areas[i] == RC_WALKABLE_AREA) ? NavPolyFlags::Walk : 0;
	}

	dtNavMeshCreateParams Params;
	std::memset(&Params, 0, sizeof(Params));

	// Polygons (cell coordinates) + adjacency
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

	// Agent in world units (cm). Stored in the tile header (walkableClimb is used when linking
	// neighboring tiles). The A* path search itself does not read them: the poly mesh already
	// encodes what this agent can walk.
	Params.walkableHeight = Recast.Agent.AgentHeight;
	Params.walkableRadius = Recast.Agent.AgentRadius;
	Params.walkableClimb = Recast.Agent.StepHeight;

	// Single tile at (0, 0) covering the whole poly mesh
	Params.tileX = 0;
	Params.tileY = 0;
	Params.tileLayer = 0;
	rcVcopy(Params.bmin, Poly.bmin);
	rcVcopy(Params.bmax, Poly.bmax);
	Params.cs = Poly.cs;
	Params.ch = Poly.ch;

	// BV tree: AABB tree over the tile's polygons, so findNearestPoly / queryPolygons do not scan
	// every polygon. Needed for one big tile.
	Params.buildBvTree = true;

	unsigned char* TileData = nullptr;
	int TileDataSize = 0;
	if (!dtCreateNavMeshData(&Params, &TileData, &TileDataSize))
	{
		return Fail("dtCreateNavMeshData");
	}

	dtNavMesh* NavMesh = dtAllocNavMesh();
	if (!NavMesh)
	{
		dtFree(TileData);
		return Fail("dtAllocNavMesh");
	}

	// DT_TILE_FREE_DATA: the NavMesh frees TileData when the tile is removed (dtFreeNavMesh).
	// It takes ownership only if init succeeds, so free it ourselves on failure.
	dtStatus Status = NavMesh->init(TileData, TileDataSize, DT_TILE_FREE_DATA);
	if (dtStatusFailed(Status))
	{
		dtFree(TileData);
		dtFreeNavMesh(NavMesh);
		return Fail("dtNavMesh::init", Status);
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

	KRS_LOG(Info, "[Navigation] Detour NavMesh '{}': {} polygons, {} KB tile data.",
	        AgentName, Poly.npolys, (TileDataSize + 1023) / 1024);

	OutNavMesh = NavMesh;
	OutQuery = Query;
	return true;
}
