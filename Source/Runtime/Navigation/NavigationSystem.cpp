#include "EnginePCH.h"
#include "NavigationSystem.h"
#include "Navigation/NavGeometry.h"
#include "Navigation/NavMeshBuilder.h"

#include "Math/EngineMath.h"

#include "Recast.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "DetourNavMeshQuery.h"

#include <cfloat>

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
	const bool bHasGeometry = NavGeometry::Gather(TerrainLOD0, StaticMeshes, Geometry);
	if (!bHasGeometry)
	{
		// TODO(Step 3): return false here once the stub data below is replaced by real Detour data.
		// Kept for now so B/C callers that pass empty input still get the stub path/overlay.
		KRS_LOG(Warning, "[Navigation] No input triangles. Building stub NavMesh data only.");
	}

	for (int32 i = 0; i < Agents.Num(); ++i)
	{
		FNavMeshData Data;
		Data.Config = Agents[i];

		if (bHasGeometry)
		{
			// Step 2: Recast poly mesh for this agent (the geometry above is shared, read only).
			FNavRecastBuildResult Recast;
			if (!NavMeshBuilder::Build(Geometry, Agents[i], Recast))
			{
				Unload();
				return false;
			}
			// TODO(Step 3): Recast.PolyMesh / DetailMesh -> dtCreateNavMeshData -> Data.NavMesh / Data.NavQuery.
			// Until then the poly mesh is freed here and queries keep using the stub data.
		}

		NavMeshes.Add(Data);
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

	// Stub: return input as-is. TODO: Data->NavQuery->findNearestPoly with Data->Config.QueryExtent
	OutProjected = Point;
	return true;
}

void FNavigationSystem::GetNavMeshDebugData(FNavDebugMesh& OutDebugMesh, int32 AgentIndex) const
{
	OutDebugMesh.Vertices.Empty();
	OutDebugMesh.TriangleIndices.Empty();
	OutDebugMesh.EdgeIndices.Empty();

	const FNavMeshData* Data = GetNavMeshData(AgentIndex);
	if (!Data)
	{
		return;
	}

	// Stub: 10m x 10m flat quad (cm) so B can test NavMesh overlay rendering.
	// Shrunk by AgentRadius to mimic erosion, so different agents look different.
	const float Half = 500.0f - Data->Config.AgentRadius;
	OutDebugMesh.Vertices.Add(FVector(-Half, -Half, 5.0f));
	OutDebugMesh.Vertices.Add(FVector(Half, -Half, 5.0f));
	OutDebugMesh.Vertices.Add(FVector(Half, Half, 5.0f));
	OutDebugMesh.Vertices.Add(FVector(-Half, Half, 5.0f));

	OutDebugMesh.TriangleIndices = {0, 1, 2, 0, 2, 3};
	OutDebugMesh.EdgeIndices = {0, 1, 1, 2, 2, 3, 3, 0};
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
