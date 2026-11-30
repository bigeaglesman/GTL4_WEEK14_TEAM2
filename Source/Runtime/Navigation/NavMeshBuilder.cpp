#include "EnginePCH.h"
#include "Navigation/NavMeshBuilder.h"
#include "Navigation/NavGeometry.h"

#include "Recast.h"

#include <cmath>
#include <cstring>
#include <string_view>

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

	// Routes Recast warnings/errors to the engine log. Progress messages are dropped.
	class FNavRecastContext : public rcContext
	{
	public:
		FNavRecastContext()
		    : rcContext(true)
		{
		}

	protected:
		void doLog(const rcLogCategory Category, const char* Message, const int Length) override
		{
			const std::string_view Text(Message, static_cast<size_t>(Length));
			if (Category == RC_LOG_ERROR)
			{
				KRS_LOG(Error, "[Navigation][Recast] {}", Text);
			}
			else if (Category == RC_LOG_WARNING)
			{
				KRS_LOG(Warning, "[Navigation][Recast] {}", Text);
			}
		}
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
	if (!OutResult.DetailMesh ||
	    !rcBuildPolyMeshDetail(&Context, *OutResult.PolyMesh, *Compact, Config.detailSampleDist, Config.detailSampleMaxError, *OutResult.DetailMesh))
	{
		return Fail("rcBuildPolyMeshDetail");
	}

	KRS_LOG(Info, "[Navigation] Recast build '{}': grid {}x{}, {} polygons, {} poly verts, {} detail tris.",
	        AgentName, Config.width, Config.height, OutResult.PolyMesh->npolys, OutResult.PolyMesh->nverts,
	        OutResult.DetailMesh->ntris);
	return true;
}
