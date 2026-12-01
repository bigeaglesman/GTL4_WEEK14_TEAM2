#include "EnginePCH.h"
#include "Navigation/NavDebugDraw.h"
#include "Navigation/NavigationSystem.h"

#include "Engine/World.h"
#include "Render/LineBatcher.h"
#include "Render/Renderer.h"
#include "Render/SceneView.h"
#include "Render/RenderResourceManager.h"
#include "Render/VertexFactory.h"
#include "Render/Vertex.h"
#include <cstring>
#include <limits>

namespace NavDebugDraw
{
	bool bShow = false;
	int32 AgentIndex = 0;
	TArray<FVector> PathWaypoints;
	bool bPathPartial = false;

	void DrawOverlay(const UWorld* World, FRenderer* Renderer, const FSceneView& View)
	{
		if (!bShow || !World || !Renderer)
			return;
		const FNavigationSystem* NavSys = World->GetNavigationSystem();
		if (!NavSys || !NavSys->IsBuilt())
			return;
		FNavDebugMesh Mesh;
		NavSys->GetNavMeshDebugData(Mesh, AgentIndex);
		if (Mesh.Vertices.IsEmpty() || Mesh.TriangleIndices.IsEmpty() || Mesh.TriangleIndices.Num() % 3 != 0)
			return;
		if (static_cast<uint64>(Mesh.Vertices.Num()) * sizeof(FVertex) > (std::numeric_limits<uint32>::max)())
			return;
		if (static_cast<uint64>(Mesh.TriangleIndices.Num()) * sizeof(uint32) > (std::numeric_limits<uint32>::max)())
			return;
		for (uint32 Index : Mesh.TriangleIndices)
			if (Index >= static_cast<uint32>(Mesh.Vertices.Num()))
				return;
		FShaderProgram* Shader = FRenderResourceManager::FindShaderProgram("EngineResources/Shaders/NavMeshOverlay.hlsl");
		if (!Shader || !Shader->VertexShader || !Shader->PixelShader)
			return;

		TArray<FVertex> Vertices;
		Vertices.SetNum(Mesh.Vertices.Num());
		for (int32 Index = 0; Index < Vertices.Num(); ++Index)
			Vertices[Index].Position = Mesh.Vertices[Index] + FVector(0.0f, 0.0f, 2.0f);
		auto VB = RenderCommand::CreateStaticVertexBuffer(Vertices.GetData(),
		    static_cast<uint32>(Vertices.Num()) * sizeof(FVertex), sizeof(FVertex));
		auto IB = RenderCommand::CreateStaticIndexBuffer(Mesh.TriangleIndices.GetData(), Mesh.TriangleIndices.Num());
		if (!VB || !VB->GetBuffer() || !IB || !IB->GetBuffer())
			return;
		FLocalVertexFactory VF;
		VF.Init(VB.get(), IB.get());
		struct FOverlayConstants
		{
			FMatrix World, View, Projection;
			FVector4 Color;
		};
		static_assert(sizeof(FOverlayConstants) == 208);
		static_assert(sizeof(FOverlayConstants) <= sizeof(FForwardObjectConstants));
		const FOverlayConstants Constants{FMatrix::Identity, View.ViewMatrix, View.ProjectionMatrix,
		    FVector4(0.05f, 0.85f, 0.15f, 0.35f)};
		FMeshDrawBatch Batch;
		Batch.VertexFactory = &VF;
		Batch.Pipeline.Shader = Shader;
		Batch.Pipeline.RasterizerState = ERasterizerState::SolidOverlay;
		Batch.Pipeline.DepthStencilState = EDepthStencilState::PrepassReadOnly;
		Batch.Pipeline.BlendState = EBlendState::AlphaBlend;
		Batch.bBindViewConstants = false;
		Batch.bUseObjectSlots = false;
		Batch.ObjectBindingSlot = 0;
		Batch.ObjectStages = EShaderBindFlagBits::Vertex;
		FMeshDrawBatch::FItem Item;
		Item.IndexCount = Mesh.TriangleIndices.Num();
		Item.ObjectDataSize = sizeof(Constants);
		std::memcpy(Item.ObjectData.data(), &Constants, sizeof(Constants));
		Batch.Items.Add(std::move(Item));
		TArray<FMeshDrawBatch> Batches;
		Batches.Add(std::move(Batch));
		Renderer->DrawMeshes(Batches);
	}

	namespace
	{
		// Dropped line count of the previous frame: warn only when dropping starts, not every frame.
		int32 LastDropped = 0;

		void DrawPath(FLineBatcher* Lines)
		{
			const FVector4 PathColor = bPathPartial ? FVector4(1.0f, 0.45f, 0.0f, 1.0f) : FVector4(1.0f, 0.9f, 0.0f, 1.0f);
			// Lifted 5 cm so the line is not hidden in the NavMesh wireframe it lies on.
			const FVector Lift(0.0f, 0.0f, 5.0f);
			for (int32 i = 0; i + 1 < PathWaypoints.Num(); ++i)
			{
				Lines->AddLine(PathWaypoints[i] + Lift, PathWaypoints[i + 1] + Lift, PathColor);
			}
			// Small vertical tick at every waypoint so corners are visible
			for (int32 i = 0; i < PathWaypoints.Num(); ++i)
			{
				Lines->AddLine(PathWaypoints[i], PathWaypoints[i] + FVector(0.0f, 0.0f, 50.0f), PathColor);
			}
		}
	}

	void Draw(const UWorld* World, FLineBatcher* Lines, const FVector& ViewLocation)
	{
		if (Lines && PathWaypoints.Num() > 0)
		{
			DrawPath(Lines);
		}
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
