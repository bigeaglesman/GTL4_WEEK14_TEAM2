#include "EnginePCH.h"
#include "Navigation/NavDebugDraw.h"
#include "Navigation/NavigationSystem.h"

#include "Engine/World.h"
#include "Render/LineBatcher.h"

namespace NavDebugDraw
{
	bool bShow = false;
	int32 AgentIndex = 0;

	void Draw(const UWorld* World, FLineBatcher* Lines)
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

		for (int32 i = 0; i + 1 < Mesh.EdgeIndices.Num(); i += 2)
		{
			Lines->AddLine(Mesh.Vertices[Mesh.EdgeIndices[i]], Mesh.Vertices[Mesh.EdgeIndices[i + 1]], BoundaryColor);
		}

		for (int32 i = 0; i + 2 < Mesh.TriangleIndices.Num(); i += 3)
		{
			const FVector& A = Mesh.Vertices[Mesh.TriangleIndices[i]];
			const FVector& B = Mesh.Vertices[Mesh.TriangleIndices[i + 1]];
			const FVector& C = Mesh.Vertices[Mesh.TriangleIndices[i + 2]];
			Lines->AddLine(A, B, TriangleColor);
			Lines->AddLine(B, C, TriangleColor);
			Lines->AddLine(C, A, TriangleColor);
		}
	}
}
