#pragma once

#include "Containers/Array.h"
#include "Core/Types.h"
#include "Math/Vector.h"

class UWorld;
class FLineBatcher;
class FRenderer;
struct FSceneView;

// FNavDebugMesh visualization, toggled by "NAV SHOW 0|1 [AgentIndex]".
// DrawOverlay supplies translucent green triangles with depth bias; Draw supplies boundaries/path lines.
namespace NavDebugDraw
{
	extern int32 AgentIndex; // NAV SHOW 1 <AgentIndex>

	// FLineBatcher holds 65536 vertices (32768 lines) per frame for all debug drawing and silently
	// drops the rest. The NavMesh uses at most this many, leaving room for collision shapes etc.
	constexpr int32 MaxLines = 24000;
	// When the whole NavMesh does not fit: detail triangles only within this distance of the camera.
	constexpr float NearTriangleRadius = 5000.0f; // cm

	// Last "NAV PATH" result (Step 6), drawn as a polyline whether or not NAV SHOW is on:
	// yellow for Success, orange for PartialPath. Empty = nothing drawn (NAV PATH CLEAR).
	extern TArray<FVector> PathWaypoints;
	extern bool bPathPartial;

	// Boundary edges (bright) first, then detail triangle edges (dim): all of them if they fit in
	// MaxLines, otherwise the triangles within NearTriangleRadius of ViewLocation (found through a grid,
	// not a scan of every triangle). Logs one warning when lines are dropped.
	void Draw(const UWorld* World, FLineBatcher* Lines, const FVector& ViewLocation, bool bShowNavMesh);
	// Render graph pass with scene color/depth bound. NAV SHOW controls fill and existing lines.
	void DrawOverlay(const UWorld* World, FRenderer* Renderer, const FSceneView& View);

	// Draw and DrawOverlay share one cached FNavDebugMesh + GPU buffers per NavMesh, rebuilt only when
	// FNavigationSystem::GetDataVersion() changes (like Unreal's FNavMeshSceneProxy). This frees them;
	// the engine calls it at shutdown, before the render device goes away.
	void ReleaseResources();
}
