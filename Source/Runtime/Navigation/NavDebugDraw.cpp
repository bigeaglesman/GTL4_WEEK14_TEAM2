#include "EnginePCH.h"
#include "Navigation/NavDebugDraw.h"
#include "Navigation/NavigationSystem.h"

#include "Engine/World.h"
#include "Render/LineBatcher.h"

namespace NavDebugDraw
{
	bool bShow = false;
	int32 AgentIndex = 0;

	namespace
	{
		// Dropped line count of the previous frame: warn only when dropping starts, not every frame.
		int32 LastDropped = 0;
	}

	void Draw(const UWorld* World, FLineBatcher* Lines, const FVector& ViewLocation)
	{
		if (!bShow || !World || !Lines)
		{
			return;
		}

		const FNavigationSystem* NavSys = World->GetNavigationSystem();
		if (!NavSys || !NavSys->IsBuilt())
		{
			return;
		}

		// Rebuilt every frame: a debug-only path, and a NavMesh rebuild needs no cache invalidation.
		FNavDebugMesh Mesh;
		NavSys->GetNavMeshDebugData(Mesh, AgentIndex);

		const FVector4 BoundaryColor(0.1f, 1.0f, 0.2f, 1.0f);
		const FVector4 TriangleColor(0.0f, 0.45f, 0.1f, 1.0f);

		const int32 NumEdges = Mesh.EdgeIndices.Num() / 2;
		const int32 NumTris = Mesh.TriangleIndices.Num() / 3;
		const bool bAllFit = NumEdges + NumTris * 3 <= MaxLines;

		int32 Used = 0;
		int32 Dropped = 0;
		for (int32 i = 0; i + 1 < Mesh.EdgeIndices.Num(); i += 2)
		{
			if (Used >= MaxLines)
			{
				++Dropped;
				continue;
			}
			Lines->AddLine(Mesh.Vertices[Mesh.EdgeIndices[i]], Mesh.Vertices[Mesh.EdgeIndices[i + 1]], BoundaryColor);
			++Used;
		}

		const float RadiusSqr = NearTriangleRadius * NearTriangleRadius;
		for (int32 i = 0; i + 2 < Mesh.TriangleIndices.Num(); i += 3)
		{
			const FVector& A = Mesh.Vertices[Mesh.TriangleIndices[i]];
			const FVector& B = Mesh.Vertices[Mesh.TriangleIndices[i + 1]];
			const FVector& C = Mesh.Vertices[Mesh.TriangleIndices[i + 2]];
			if (!bAllFit && ((A + B + C) * (1.0f / 3.0f) - ViewLocation).SizeSquared() > RadiusSqr)
			{
				continue; // Far away: skipped by design, not counted as dropped
			}
			if (Used + 3 > MaxLines)
			{
				Dropped += 3;
				continue;
			}
			Lines->AddLine(A, B, TriangleColor);
			Lines->AddLine(B, C, TriangleColor);
			Lines->AddLine(C, A, TriangleColor);
			Used += 3;
		}

		if (Dropped > 0 && LastDropped == 0)
		{
			KRS_LOG(Warning, "[Navigation] NAV SHOW: {} lines over the {}-line budget were not drawn "
			                 "({} boundary edges, {} triangles in total). Move the camera closer.",
			        Dropped, MaxLines, NumEdges, NumTris);
		}
		LastDropped = Dropped;
	}
}
