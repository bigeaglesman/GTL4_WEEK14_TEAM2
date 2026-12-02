#include "EnginePCH.h"
#include "NavigationSystem.h"
#include "Navigation/NavGeometry.h"
#include "Navigation/NavMeshBuilder.h"

#include "Math/EngineMath.h"

#include "DetourCommon.h"       // dtDistancePtSegSqr2D (debug boundary edges)
#include "DetourNavMesh.h"      // dtFreeNavMesh (Unload)
#include "DetourNavMeshQuery.h" // dtFreeNavMeshQuery (Unload), findNearestPoly (Step 5), findPath (Step 6), dtQueryFilter
#include "DetourNode.h"         // dtNodePool (FindPath: closest reachable point for PartialPath)

#include <atomic>
#include <cfloat>
#include <cmath>

namespace
{
	// FindPath fixed-size buffers (Step 6). 256 polygons is a long corridor for a single-tile NavMesh
	// (polygons are up to MaxEdgeLength 12 m); hitting the limit is reported as PartialPath, not an error.
	constexpr int32 NavMaxPathPolys = 256;
	constexpr int32 NavMaxStraightPathPoints = 256;

	// One filter shared by every query (ProjectPointToNavigation and FindPath).
	// Accepts polygons with the Walk flag (set on every walkable poly in CreateDetourNavMesh);
	// area costs stay at Detour's default 1.0 because there is a single area type.
	// Built once on first use (thread-safe static init) and only read afterwards: Detour takes it as const.
	const dtQueryFilter& GetDefaultQueryFilter()
	{
		static const dtQueryFilter Filter = []
		{
			dtQueryFilter F;
			F.setIncludeFlags(NavPolyFlags::Walk);
			F.setExcludeFlags(0);
			return F;
		}();
		return Filter;
	}

	// Nearest Walk polygon to Point within the agent's QueryExtent, in Recast space.
	// Shared by ProjectPointToNavigation and FindPath (Start/End), so "on the NavMesh" means the same thing
	// for both: InvalidStart/InvalidEnd happen exactly where ProjectPointToNavigation returns false.
	bool FindNearestPolyInExtent(const dtNavMeshQuery& Query, const FNavAgentConfig& Config, const FVector& Point,
	                             dtPolyRef& OutRef, float OutNearest[3])
	{
		float Center[3];
		float Extent[3];
		NavGeometry::ToRecast(Point, Center);
		// Extent is a half size per axis, not a position, but the axes swap the same way:
		// engine (50, 50, 250) = 2.5 m up/down -> Recast (50, 250, 50) with Y as the vertical axis.
		NavGeometry::ToRecast(Config.QueryExtent, Extent);

		OutRef = 0;
		// Detour validates Center/Extent (non-finite -> DT_INVALID_PARAM) and leaves Ref at 0 if nothing is found.
		const dtStatus Status = Query.findNearestPoly(Center, Extent, &GetDefaultQueryFilter(), &OutRef, OutNearest);
		if (dtStatusFailed(Status) || OutRef == 0)
		{
			return false;
		}

		// findNearestPoly picks candidates whose polygon *bounds* overlap the box, so the closest point of
		// an L-shaped or slanted polygon can still lie outside it. Keep the header's promise exactly:
		// the result is within QueryExtent of the input on every axis.
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (std::fabs(OutNearest[Axis] - Center[Axis]) > Extent[Axis])
			{
				OutRef = 0;
				return false;
			}
		}
		return true;
	}

	// Appends one Detour tile to the debug mesh in engine space (Z-up).
	//  - Vertices: the tile's polygon vertices first (shared by every polygon, so boundary edges
	//    can index them directly), then each polygon's extra detail vertices.
	//  - TriangleIndices: each polygon expanded into its detail triangles (the height-corrected
	//    surface Detour itself uses for closestPointOnPoly), not the flat polygon fan.
	//  - EdgeIndices: polygon edges with no neighbor (neis[j] == 0, or a tile portal with no link)
	//    = the NavMesh boundary, traced along the detail triangle edges on them so the line follows
	//    the ground like the surface does.
	void AppendTileDebugMesh(const dtMeshTile& Tile, FNavDebugMesh& Out)
	{
		const dtMeshHeader& Header = *Tile.header;
		const uint32 PolyVertBase = static_cast<uint32>(Out.Vertices.Num());
		for (int32 v = 0; v < Header.vertCount; ++v)
		{
			Out.Vertices.Add(NavGeometry::FromRecast(&Tile.verts[v * 3]));
		}

		for (int32 p = 0; p < Header.polyCount; ++p)
		{
			const dtPoly& Poly = Tile.polys[p];
			if (Poly.getType() == DT_POLYTYPE_OFFMESH_CONNECTION)
			{
				continue; // No surface; off-mesh links are not built yet anyway
			}

			const dtPolyDetail& Detail = Tile.detailMeshes[p];
			const uint32 DetailVertBase = static_cast<uint32>(Out.Vertices.Num());
			for (int32 v = 0; v < Detail.vertCount; ++v)
			{
				Out.Vertices.Add(NavGeometry::FromRecast(&Tile.detailVerts[(Detail.vertBase + v) * 3]));
			}

			// Detail triangle index k: k < vertCount -> the polygon's k-th vertex,
			// otherwise the (k - vertCount)-th detail vertex of this polygon.
			auto ToOut = [&](unsigned char K) -> uint32
			{
				return K < Poly.vertCount ? PolyVertBase + Poly.verts[K]
				                          : DetailVertBase + (K - Poly.vertCount);
			};

			for (int32 t = 0; t < Detail.triCount; ++t)
			{
				const unsigned char* Tri = &Tile.detailTris[(Detail.triBase + t) * 4];
				// Y<->Z swap is a reflection: reverse the winding again (0, 2, 1) so the
				// triangle faces +Z in engine space (same rule as NavGeometry::Gather).
				Out.TriangleIndices.Add(ToOut(Tri[0]));
				Out.TriangleIndices.Add(ToOut(Tri[2]));
				Out.TriangleIndices.Add(ToOut(Tri[1]));
			}

			// Recast position of detail triangle index K (same rule as ToOut)
			auto RecastPos = [&](unsigned char K) -> const float*
			{
				return K < Poly.vertCount ? &Tile.verts[Poly.verts[K] * 3]
				                          : &Tile.detailVerts[(Detail.vertBase + K - Poly.vertCount) * 3];
			};

			// True if a runtime link (dtLink, made by addTile) leaves this polygon through edge j.
			auto HasLinkOnEdge = [&Tile, &Poly](int32 j)
			{
				for (unsigned int k = Poly.firstLink; k != DT_NULL_LINK; k = Tile.links[k].next)
				{
					if (Tile.links[k].edge == j)
					{
						return true;
					}
				}
				return false;
			};

			for (int32 j = 0; j < Poly.vertCount; ++j)
			{
				// 0 = no neighbor. Internal links store poly index + 1: not a boundary.
				// DT_EXT_LINK marks a tile portal (Step 9-2 tiled build): an edge on the tile side.
				// It is a boundary only if addTile found nothing to connect it to (e.g. the neighbor
				// tile is empty there or its floor is out of walkableClimb).
				if (Poly.neis[j] != 0 && ((Poly.neis[j] & DT_EXT_LINK) == 0 || HasLinkOnEdge(j)))
				{
					continue;
				}

				// A polygon edge can be 12 m long, and the detail mesh puts extra points along it to follow
				// the ground. Draw the detail triangle edges lying on this polygon edge (flagged
				// DT_DETAIL_EDGE_BOUNDARY), not the straight corner-to-corner line that cuts through hills.
				// Same approach as Detour's duDebugDrawNavMesh (drawPolyBoundaries).
				const float* E0 = &Tile.verts[Poly.verts[j] * 3];
				const float* E1 = &Tile.verts[Poly.verts[(j + 1) % Poly.vertCount] * 3];
				constexpr float OnEdgeDistSqr = 0.1f * 0.1f; // cm^2: detail edge points are exact lerps of the corners
				bool bFound = false;
				for (int32 t = 0; t < Detail.triCount; ++t)
				{
					const unsigned char* Tri = &Tile.detailTris[(Detail.triBase + t) * 4];
					for (int32 k = 0; k < 3; ++k)
					{
						if ((dtGetDetailTriEdgeFlags(Tri[3], k) & DT_DETAIL_EDGE_BOUNDARY) == 0)
						{
							continue;
						}
						const unsigned char A = Tri[k], B = Tri[(k + 1) % 3];
						float T;
						if (dtDistancePtSegSqr2D(RecastPos(A), E0, E1, T) < OnEdgeDistSqr &&
						    dtDistancePtSegSqr2D(RecastPos(B), E0, E1, T) < OnEdgeDistSqr)
						{
							Out.EdgeIndices.Add(ToOut(A));
							Out.EdgeIndices.Add(ToOut(B));
							bFound = true;
						}
					}
				}

				// No flagged detail edge (e.g. Recast dropped a "dangling" detail triangle there):
				// fall back to the straight edge so the boundary loop stays closed.
				if (!bFound)
				{
					Out.EdgeIndices.Add(PolyVertBase + Poly.verts[j]);
					Out.EdgeIndices.Add(PolyVertBase + Poly.verts[(j + 1) % Poly.vertCount]);
				}
			}
		}
	}
}

const char* NavPathResultToString(ENavPathResult Result)
{
	// switch, not a name table indexed by the value: adding an enum entry cannot shift the names or read
	// past the table; a value with no case falls through to "Unknown".
	switch (Result)
	{
	case ENavPathResult::Success:        return "Success";
	case ENavPathResult::PartialPath:    return "PartialPath";
	case ENavPathResult::NoPath:         return "NoPath";
	case ENavPathResult::InvalidStart:   return "InvalidStart";
	case ENavPathResult::InvalidEnd:     return "InvalidEnd";
	case ENavPathResult::NotInitialized: return "NotInitialized";
	}
	return "Unknown";
}

FNavigationSystem::~FNavigationSystem()
{
	Unload();
}

bool FNavigationSystem::BuildNavigation(
    const FNavSourceMesh& TerrainLOD0,
    const TArray<FNavStaticMeshInstance>& StaticMeshes,
    const TArray<FNavAgentConfig>& Agents)
{
	Unload();
	if (Agents.Num() == 0)
	{
		KRS_LOG(Error, "[Navigation] BuildNavigation called without any agent config.");
		return false;
	}

	// Gather once: world transform + Recast coords + winding flip. Shared by every agent below.
	FNavRecastGeometry Geometry;
	if (!NavGeometry::Gather(TerrainLOD0, StaticMeshes, Geometry))
	{
		KRS_LOG(Error, "[Navigation] BuildNavigation: no input triangles (terrain and static meshes are empty).");
		return false;
	}

	for (int32 i = 0; i < Agents.Num(); ++i)
	{
		FNavMeshData Data;
		Data.Config = Agents[i];

		// Step 2: Recast poly mesh for this agent (the geometry above is shared, read only).
		FNavRecastBuildResult Recast;
		// Step 3: one Detour tile + query object. Data owns them from here (freed in Unload).
		if (!NavMeshBuilder::Build(Geometry, Agents[i], Recast) ||
		    !NavMeshBuilder::CreateDetourNavMesh(Recast, Data.NavMesh, Data.NavQuery))
		{
			// Drop agents built so far: either every agent has a NavMesh or none does.
			Unload();
			return false;
		}

		NavMeshes.Add(Data);
		// Recast (poly mesh, detail mesh) is freed here; Detour keeps its own copy of the tile.
	}

	// Step 9-1: saved in the .navdata header; a level load compares it with the loaded world's inputs.
	InputHash = ComputeInputHash(TerrainLOD0, StaticMeshes, Agents);
	bIsBuilt = true;
	MarkDataChanged();
	return true;
}

bool FNavigationSystem::BuildNavigation(
    const FNavSourceMesh& TerrainLOD0,
    const TArray<FNavStaticMeshInstance>& StaticMeshes,
    const FNavAgentConfig& Agent)
{
	TArray<FNavAgentConfig> Agents;
	Agents.Add(Agent);
	return BuildNavigation(TerrainLOD0, StaticMeshes, Agents);
}

int32 FNavigationSystem::FindBestAgentIndex(const FNavAgentProperties& Props) const
{
	if (!bIsBuilt || NavMeshes.Num() == 0)
	{
		return INDEX_NONE;
	}

	int32 Best = INDEX_NONE;
	float BestExcess = FLT_MAX;
	for (int32 i = 0; i < NavMeshes.Num(); ++i)
	{
		const FNavAgentConfig& C = NavMeshes[i].Config;
		if (C.AgentRadius < Props.Radius || C.AgentHeight < Props.Height)
		{
			continue; // Body does not fit
		}

		const float Excess = (C.AgentRadius - Props.Radius) + (C.AgentHeight - Props.Height);
		if (Excess < BestExcess)
		{
			BestExcess = Excess;
			Best = i;
		}
	}

	if (Best != INDEX_NONE)
	{
		return Best;
	}

	// Nothing fits: use the largest (agents are registered small -> large). Its NavMesh was eroded
	// for a smaller body, so paths may squeeze through gaps this actor does not fit.
	// Actors call this once and cache the index (header rule), so one line per call is not spam.
	const int32 Fallback = NavMeshes.Num() - 1;
	const FNavAgentConfig& C = NavMeshes[Fallback].Config;
	KRS_LOG(Warning, "[Navigation] No agent fits body (r={:.0f}, h={:.0f}). Using the largest, '{}' (r={:.0f}, h={:.0f}): "
	                 "paths may be too tight. Register a larger FNavAgentConfig.",
	        Props.Radius, Props.Height, C.Name.ToString(), C.AgentRadius, C.AgentHeight);
	return Fallback;
}

const FNavMeshData* FNavigationSystem::GetNavMeshData(int32 AgentIndex) const
{
	if (!bIsBuilt || !NavMeshes.IsValidIndex(AgentIndex))
	{
		return nullptr;
	}
	return &NavMeshes[AgentIndex];
}

const FNavAgentConfig* FNavigationSystem::GetAgentConfig(int32 AgentIndex) const
{
	const FNavMeshData* Data = GetNavMeshData(AgentIndex);
	return Data ? &Data->Config : nullptr;
}

ENavPathResult FNavigationSystem::FindPath(
    const FVector& Start,
    const FVector& End,
    TArray<FVector>& OutWaypoints,
    int32 AgentIndex) const
{
	OutWaypoints.Empty();
	const FNavMeshData* Data = GetNavMeshData(AgentIndex);
	if (!Data)
	{
		return ENavPathResult::NotInitialized;
	}
	const dtNavMeshQuery& Query = *Data->NavQuery;
	const dtQueryFilter& Filter = GetDefaultQueryFilter();

	// 1) Start/End onto the NavMesh (same rule as ProjectPointToNavigation).
	dtPolyRef StartRef = 0, EndRef = 0;
	float StartPos[3], EndPos[3];
	if (!FindNearestPolyInExtent(Query, Data->Config, Start, StartRef, StartPos))
	{
		return ENavPathResult::InvalidStart;
	}
	if (!FindNearestPolyInExtent(Query, Data->Config, End, EndRef, EndPos))
	{
		return ENavPathResult::InvalidEnd;
	}

	// 2) Polygon corridor (A* over polygons). With valid refs Detour always returns at least StartRef;
	//    if End cannot be reached it returns the corridor to the polygon closest to End (DT_PARTIAL_RESULT).
	dtPolyRef Polys[NavMaxPathPolys];
	int32 NumPolys = 0;
	const dtStatus PathStatus = Query.findPath(StartRef, EndRef, StartPos, EndPos, &Filter, Polys, &NumPolys, NavMaxPathPolys);
	if (dtStatusFailed(PathStatus) || NumPolys == 0)
	{
		return ENavPathResult::NoPath;
	}

	// 3) Partial: unreachable End (island), node pool exhausted (DT_OUT_OF_NODES comes with PARTIAL_RESULT),
	//    or the corridor did not fit in Polys (DT_BUFFER_TOO_SMALL, last poly != EndRef).
	//    The funnel must then end on the last corridor polygon, so move the target to its closest point.
	bool bPartial = dtStatusDetail(PathStatus, DT_PARTIAL_RESULT) || Polys[NumPolys - 1] != EndRef;
	float PathEnd[3] = {EndPos[0], EndPos[1], EndPos[2]};
	if (bPartial)
	{
		dtPolyRef BestRef = Polys[NumPolys - 1];
		if (dtStatusFailed(Query.closestPointOnPoly(BestRef, EndPos, PathEnd, nullptr)))
		{
			return ENavPathResult::NoPath;
		}

		// Detour ends a partial corridor at "lastBestNode": the node whose *position* is closest to End.
		// Node positions are portal midpoints, so a big polygon that runs right up to the goal can lose to a
		// small one whose entry edge happens to be nearer (test: a ledge reached from the far side, 324 cm
		// instead of 64 cm). Every node in the pool was reached from Start, so pick the polygon whose
		// closest point really is nearest to End and route to that point instead.
		if (dtStatusDetail(PathStatus, DT_PARTIAL_RESULT))
		{
			float BestDistSqr = dtVdistSqr(PathEnd, EndPos);
			const dtNodePool* Pool = Query.getNodePool();
			const dtNode* BestNode = nullptr; // nullptr = Detour's own corridor is already the best
			for (int32 i = 0; i < Pool->getNodeCount(); ++i)
			{
				const dtNode* Node = Pool->getNodeAtIdx(static_cast<unsigned int>(i + 1)); // 1-based
				float Candidate[3];
				if (!Node || Node->id == 0 || Node->id == BestRef ||
				    dtStatusFailed(Query.closestPointOnPoly(Node->id, EndPos, Candidate, nullptr)))
				{
					continue;
				}
				const float DistSqr = dtVdistSqr(Candidate, EndPos);
				if (DistSqr < BestDistSqr)
				{
					BestDistSqr = DistSqr;
					BestRef = Node->id;
					BestNode = Node;
					dtVcopy(PathEnd, Candidate);
				}
			}

			if (BestNode)
			{
				// The pool still holds the A* search tree: every node's pidx points to the node it was reached
				// from, ending at the start node (pidx 0). Walking that chain gives the cheapest corridor
				// Start -> BestRef found by this search, so no second findPath is needed. Same walk as Detour's
				// private dtNavMeshQuery::getPathToNode. Each parent has a strictly lower g cost, so the chain
				// is acyclic; the count guard only protects against a corrupted pool.
				const int32 MaxChain = Pool->getNodeCount();
				int32 Length = 0;
				for (const dtNode* Cur = BestNode; Cur && Length <= MaxChain; Cur = Pool->getNodeAtIdx(Cur->pidx))
				{
					++Length;
				}
				if (Length > MaxChain)
				{
					return ENavPathResult::NoPath;
				}

				// Too long for Polys: keep the part from Start (like getPathToNode) by skipping the tail nodes.
				const dtNode* Cur = BestNode;
				for (int32 Skip = Length - NavMaxPathPolys; Skip > 0; --Skip)
				{
					Cur = Pool->getNodeAtIdx(Cur->pidx);
				}
				NumPolys = Length < NavMaxPathPolys ? Length : NavMaxPathPolys;
				for (int32 i = NumPolys - 1; i >= 0; --i)
				{
					Polys[i] = Cur->id;
					Cur = Pool->getNodeAtIdx(Cur->pidx);
				}

				// Cut corridor: it no longer ends on BestRef, so end on the last polygon it does contain.
				if (Polys[NumPolys - 1] != BestRef &&
				    dtStatusFailed(Query.closestPointOnPoly(Polys[NumPolys - 1], EndPos, PathEnd, nullptr)))
				{
					return ENavPathResult::NoPath;
				}
			}
		}
	}

	// 4) Funnel (string pulling): corridor -> corner points. Includes the start and end points.
	float Straight[NavMaxStraightPathPoints * 3];
	int32 NumStraight = 0;
	const dtStatus StraightStatus = Query.findStraightPath(StartPos, PathEnd, Polys, NumPolys, Straight,
	                                                       nullptr, nullptr, &NumStraight, NavMaxStraightPathPoints);
	if (dtStatusFailed(StraightStatus) || NumStraight == 0)
	{
		return ENavPathResult::NoPath;
	}
	// Too many corners: the list stops at a corner before the end, so the agent cannot get all the way.
	const bool bTruncated = dtStatusDetail(StraightStatus, DT_BUFFER_TOO_SMALL);
	bPartial |= bTruncated;

	// findStraightPath re-clamps start/end with closestPointOnPolyBoundary, which takes the height from the
	// flat polygon edge, not the detail surface. A point on the edge of a polygon spanning a ramp and its
	// platform came back 60 cm under the surface. Put back StartPos/PathEnd (detail height, same XY up to
	// float error). Corners in between are polygon vertices, which already lie on the detail surface.
	dtVcopy(&Straight[0], StartPos);
	if (!bTruncated)
	{
		dtVcopy(&Straight[(NumStraight - 1) * 3], PathEnd);
	}

	OutWaypoints.Reserve(NumStraight);
	for (int32 i = 0; i < NumStraight; ++i)
	{
		OutWaypoints.Add(NavGeometry::FromRecast(&Straight[i * 3]));
	}
	return bPartial ? ENavPathResult::PartialPath : ENavPathResult::Success;
}

bool FNavigationSystem::ProjectPointToNavigation(const FVector& Point, FVector& OutProjected, int32 AgentIndex) const
{
	const FNavMeshData* Data = GetNavMeshData(AgentIndex);
	if (!Data)
	{
		return false;
	}

	dtPolyRef Ref = 0;
	float Nearest[3];
	if (!FindNearestPolyInExtent(*Data->NavQuery, Data->Config, Point, Ref, Nearest))
	{
		return false;
	}

	// The NavMesh surface itself (detail mesh height), so it matches FindPath waypoints.
	// It floats about one CellHeight above the ground on flat terrain: see Step 5 notes in the header.
	OutProjected = NavGeometry::FromRecast(Nearest);
	return true;
}

void FNavigationSystem::GetNavMeshDebugData(FNavDebugMesh& OutDebugMesh, int32 AgentIndex) const
{
	OutDebugMesh.Vertices.Empty();
	OutDebugMesh.TriangleIndices.Empty();
	OutDebugMesh.EdgeIndices.Empty();

	const FNavMeshData* Data = GetNavMeshData(AgentIndex);
	if (!Data || !Data->NavMesh)
	{
		return;
	}

	// Every tile of the tiled build (Step 9-2). Rebuilt on each call: NavDebugDraw caches the result
	// per GetDataVersion(), so NAV SHOW does not pay for this every frame.
	const dtNavMesh& NavMesh = *Data->NavMesh;
	for (int32 i = 0; i < NavMesh.getMaxTiles(); ++i)
	{
		const dtMeshTile* Tile = NavMesh.getTile(i);
		if (Tile && Tile->header)
		{
			AppendTileDebugMesh(*Tile, OutDebugMesh);
		}
	}
}

void FNavigationSystem::Unload()
{
	for (int32 i = 0; i < NavMeshes.Num(); ++i)
	{
		// Query first: it holds a pointer to the NavMesh. Both functions accept nullptr.
		dtFreeNavMeshQuery(NavMeshes[i].NavQuery);
		dtFreeNavMesh(NavMeshes[i].NavMesh);
		NavMeshes[i].NavQuery = nullptr;
		NavMeshes[i].NavMesh = nullptr;
	}
	NavMeshes.Empty();
	bIsBuilt = false;
	InputHash = 0;
	MarkDataChanged();
}

void FNavigationSystem::MarkDataChanged()
{
	// One counter for the whole process, not per instance: the editor world and its PIE copy hold
	// equal NavMeshes in different objects, and an object freed and reallocated at the same address
	// must not look unchanged. 64-bit, so it never wraps.
	static std::atomic<uint64> LastVersion{0};
	DataVersion = ++LastVersion;
}
