#include "EnginePCH.h"
#include "NavigationSystem.h"
#include "Navigation/NavGeometry.h"
#include "Navigation/NavMeshBuilder.h"

#include "Math/EngineMath.h"

#include "DetourCommon.h"       // dtDistancePtSegSqr2D (debug boundary edges)
#include "DetourNavMesh.h"      // dtFreeNavMesh (Unload)
#include "DetourNavMeshQuery.h" // dtFreeNavMeshQuery (Unload), findNearestPoly (Step 5), dtQueryFilter

#include <cfloat>
#include <cmath>

namespace
{
	// One filter shared by every query (ProjectPointToNavigation now, FindPath in Step 6).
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

	// Appends one Detour tile to the debug mesh in engine space (Z-up).
	//  - Vertices: the tile's polygon vertices first (shared by every polygon, so boundary edges
	//    can index them directly), then each polygon's extra detail vertices.
	//  - TriangleIndices: each polygon expanded into its detail triangles (the height-corrected
	//    surface Detour itself uses for closestPointOnPoly), not the flat polygon fan.
	//  - EdgeIndices: polygon edges with no neighbor (neis[j] == 0) = the NavMesh boundary, traced along
	//    the detail triangle edges on them so the line follows the ground like the surface does.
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

			for (int32 j = 0; j < Poly.vertCount; ++j)
			{
				// 0 = no neighbor. Internal links store poly index + 1; DT_EXT_LINK marks a tile
				// portal, which only appears with a tiled build (Step 9) and is not a wall.
				if (Poly.neis[j] != 0)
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

	bIsBuilt = true;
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

	// Nothing fits: use the largest (agents are registered small -> large).
	// TODO: log a warning; the path may be too tight for this actor.
	return Best != INDEX_NONE ? Best : NavMeshes.Num() - 1;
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

	// Stub: 3-point bent path so B can test path rendering & Path Following (cm)
	FVector Mid(
	    (Start.X + End.X) * 0.5f + 200.0f,
	    (Start.Y + End.Y) * 0.5f,
	    (Start.Z + End.Z) * 0.5f);

	OutWaypoints.Add(Start);
	OutWaypoints.Add(Mid);
	OutWaypoints.Add(End);
	return ENavPathResult::Success;
}

bool FNavigationSystem::ProjectPointToNavigation(const FVector& Point, FVector& OutProjected, int32 AgentIndex) const
{
	const FNavMeshData* Data = GetNavMeshData(AgentIndex);
	if (!Data)
	{
		return false;
	}

	float Center[3];
	float Extent[3];
	NavGeometry::ToRecast(Point, Center);
	// Extent is a half size per axis, not a position, but the axes swap the same way:
	// engine (50, 50, 250) = 2.5 m up/down -> Recast (50, 250, 50) with Y as the vertical axis.
	NavGeometry::ToRecast(Data->Config.QueryExtent, Extent);

	dtPolyRef Ref = 0;
	float Nearest[3];
	// Detour validates Center/Extent (non-finite -> DT_INVALID_PARAM) and leaves Ref at 0 if nothing is found.
	const dtStatus Status = Data->NavQuery->findNearestPoly(Center, Extent, &GetDefaultQueryFilter(), &Ref, Nearest);
	if (dtStatusFailed(Status) || Ref == 0)
	{
		return false;
	}

	// findNearestPoly picks candidates whose polygon *bounds* overlap the box, so the closest point of
	// an L-shaped or slanted polygon can still lie outside it. Keep the header's promise exactly:
	// the projected point is within QueryExtent of the input on every axis.
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (std::fabs(Nearest[Axis] - Center[Axis]) > Extent[Axis])
		{
			return false;
		}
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

	// One tile today (Step 3); the loop already covers a tiled build (Step 9).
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
}
