#include "EnginePCH.h"
#include "Navigation/NavDebugDraw.h"
#include "Navigation/NavigationSystem.h"

#include "Engine/World.h"
#include "Render/Buffer.h"
#include "Render/LineBatcher.h"
#include "Render/Renderer.h"
#include "Render/SceneView.h"
#include "Render/RenderResourceManager.h"
#include "Render/VertexFactory.h"
#include "Render/Vertex.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace NavDebugDraw
{
	int32 AgentIndex = 0;
	TArray<FVector> PathWaypoints;
	bool bPathPartial = false;

	namespace
	{
		// Debug drawing data of one NavMesh, built once and reused every frame until the NavMesh changes.
		// Unreal does the same with FNavMeshSceneProxy: ARecastNavMesh gathers FRecastDebugGeometry and
		// creates the GPU buffers only on RequestDrawingUpdate (after a build or tile update), not per frame.
		struct FCachedNavMesh
		{
			uint64 Version = 0; // FNavigationSystem::GetDataVersion() it was made from; 0 = empty slot
			int32 Agent = INDEX_NONE;
			uint64 LastUsed = 0;

			FNavDebugMesh Mesh;
			bool bAllLinesFit = false; // Every boundary edge and triangle edge fits in MaxLines

			// Detail triangles bucketed by centroid on an XY grid of NearTriangleRadius cells (CSR: the
			// triangles of cell c are CellTris[CellStart[c] .. CellStart[c + 1]), as triangle index * 3).
			// When the NavMesh does not fit the line budget, Draw visits only the cells around the camera.
			float GridMinX = 0.0f;
			float GridMinY = 0.0f;
			int32 GridW = 0;
			int32 GridH = 0;
			TArray<int32> CellStart;
			TArray<int32> CellTris;

			// DrawOverlay's buffers, created on its first use. bGpuInvalid: the mesh cannot be uploaded
			// (bad indices, too big, buffer creation failed), so do not retry every frame.
			TUniquePtr<FVertexBuffer> VB;
			TUniquePtr<FIndexBuffer> IB;
			bool bGpuInvalid = false;
		};

		// Two slots: the editor world and a PIE world can be on screen at the same time, each with its own
		// FNavigationSystem (different versions). With one slot they would evict each other every frame.
		constexpr int32 NumCacheSlots = 2;
		FCachedNavMesh Cache[NumCacheSlots];
		uint64 UseCounter = 0;

		void BuildTriangleGrid(FCachedNavMesh& C)
		{
			const TArray<FVector>& V = C.Mesh.Vertices;
			const TArray<uint32>& I = C.Mesh.TriangleIndices;
			const int32 NumTris = I.Num() / 3;
			if (NumTris == 0)
			{
				return;
			}

			float MinX = (std::numeric_limits<float>::max)(), MinY = MinX;
			float MaxX = -MinX, MaxY = -MinX;
			for (const FVector& P : V)
			{
				MinX = (std::min)(MinX, P.X);
				MinY = (std::min)(MinY, P.Y);
				MaxX = (std::max)(MaxX, P.X);
				MaxY = (std::max)(MaxY, P.Y);
			}
			C.GridMinX = MinX;
			C.GridMinY = MinY;
			C.GridW = static_cast<int32>((MaxX - MinX) / NearTriangleRadius) + 1;
			C.GridH = static_cast<int32>((MaxY - MinY) / NearTriangleRadius) + 1;

			auto CellOf = [&C, &V, &I](int32 t)
			{
				const FVector Center = (V[I[t * 3]] + V[I[t * 3 + 1]] + V[I[t * 3 + 2]]) * (1.0f / 3.0f);
				const int32 X = (std::min)(static_cast<int32>((Center.X - C.GridMinX) / NearTriangleRadius), C.GridW - 1);
				const int32 Y = (std::min)(static_cast<int32>((Center.Y - C.GridMinY) / NearTriangleRadius), C.GridH - 1);
				return Y * C.GridW + X;
			};

			// Count per cell (one slot ahead), prefix sum, then fill.
			const int32 NumCells = C.GridW * C.GridH;
			C.CellStart.SetNum(NumCells + 1);
			for (int32 c = 0; c <= NumCells; ++c)
			{
				C.CellStart[c] = 0;
			}
			for (int32 t = 0; t < NumTris; ++t)
			{
				++C.CellStart[CellOf(t) + 1];
			}
			for (int32 c = 0; c < NumCells; ++c)
			{
				C.CellStart[c + 1] += C.CellStart[c];
			}
			C.CellTris.SetNum(NumTris);
			TArray<int32> Cursor;
			Cursor.SetNum(NumCells);
			for (int32 c = 0; c < NumCells; ++c)
			{
				Cursor[c] = C.CellStart[c];
			}
			for (int32 t = 0; t < NumTris; ++t)
			{
				C.CellTris[Cursor[CellOf(t)]++] = t * 3;
			}
		}

		// The cached debug mesh of (NavSys, Agent), rebuilt only when the NavMesh changed. nullptr if not built.
		// Game/render thread only, like the rest of FNavigationSystem.
		FCachedNavMesh* GetCachedMesh(const UWorld* World, int32 Agent)
		{
			const FNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
			if (!NavSys || !NavSys->IsBuilt())
			{
				return nullptr;
			}
			const uint64 Version = NavSys->GetDataVersion();

			FCachedNavMesh* Slot = nullptr;
			for (FCachedNavMesh& C : Cache)
			{
				if (C.Version == Version && C.Agent == Agent)
				{
					Slot = &C;
					break;
				}
			}
			if (!Slot)
			{
				// Least recently used slot (an empty one has LastUsed 0). Assigning a fresh object frees the
				// old CPU arrays and GPU buffers.
				Slot = &Cache[0];
				for (FCachedNavMesh& C : Cache)
				{
					if (C.LastUsed < Slot->LastUsed)
					{
						Slot = &C;
					}
				}
				*Slot = FCachedNavMesh();
				Slot->Version = Version;
				Slot->Agent = Agent;
				NavSys->GetNavMeshDebugData(Slot->Mesh, Agent);
				const int32 NumEdges = Slot->Mesh.EdgeIndices.Num() / 2;
				const int32 NumTris = Slot->Mesh.TriangleIndices.Num() / 3;
				Slot->bAllLinesFit = NumEdges + NumTris * 3 <= MaxLines;
				if (!Slot->bAllLinesFit)
				{
					BuildTriangleGrid(*Slot);
				}
			}
			Slot->LastUsed = ++UseCounter;
			return Slot;
		}

		// Creates the overlay's vertex/index buffers once per cached mesh. False if it cannot be drawn.
		bool EnsureGpuBuffers(FCachedNavMesh& C)
		{
			if (C.VB && C.IB)
			{
				return true;
			}
			if (C.bGpuInvalid)
			{
				return false;
			}
			C.bGpuInvalid = true; // Until everything below succeeds

			const FNavDebugMesh& Mesh = C.Mesh;
			if (Mesh.Vertices.IsEmpty() || Mesh.TriangleIndices.IsEmpty() || Mesh.TriangleIndices.Num() % 3 != 0)
				return false;
			if (static_cast<uint64>(Mesh.Vertices.Num()) * sizeof(FVertex) > (std::numeric_limits<uint32>::max)())
				return false;
			if (static_cast<uint64>(Mesh.TriangleIndices.Num()) * sizeof(uint32) > (std::numeric_limits<uint32>::max)())
				return false;
			for (uint32 Index : Mesh.TriangleIndices)
				if (Index >= static_cast<uint32>(Mesh.Vertices.Num()))
					return false;

			TArray<FVertex> Vertices;
			Vertices.SetNum(Mesh.Vertices.Num());
			for (int32 Index = 0; Index < Vertices.Num(); ++Index)
				Vertices[Index].Position = Mesh.Vertices[Index] + FVector(0.0f, 0.0f, 2.0f);
			C.VB = RenderCommand::CreateStaticVertexBuffer(Vertices.GetData(),
			    static_cast<uint32>(Vertices.Num()) * sizeof(FVertex), sizeof(FVertex));
			C.IB = RenderCommand::CreateStaticIndexBuffer(Mesh.TriangleIndices.GetData(), Mesh.TriangleIndices.Num());
			if (!C.VB || !C.VB->GetBuffer() || !C.IB || !C.IB->GetBuffer())
			{
				C.VB.reset();
				C.IB.reset();
				return false;
			}
			C.bGpuInvalid = false;
			return true;
		}
	}

	void ReleaseResources()
	{
		for (FCachedNavMesh& C : Cache)
		{
			C = FCachedNavMesh();
		}
	}

	void DrawOverlay(const UWorld* World, FRenderer* Renderer, const FSceneView& View)
	{
		if (!World || !Renderer)
			return;
		FCachedNavMesh* Cached = GetCachedMesh(World, AgentIndex);
		if (!Cached || !EnsureGpuBuffers(*Cached))
			return;
		FShaderProgram* Shader = FRenderResourceManager::FindShaderProgram("EngineResources/Shaders/NavMeshOverlay.hlsl");
		if (!Shader || !Shader->VertexShader || !Shader->PixelShader)
			return;

		FLocalVertexFactory VF;
		VF.Init(Cached->VB.get(), Cached->IB.get());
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
		Item.IndexCount = Cached->Mesh.TriangleIndices.Num();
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

	void Draw(const UWorld* World, FLineBatcher* Lines, const FVector& ViewLocation, bool bShowNavMesh)
	{
		if (Lines && PathWaypoints.Num() > 0)
		{
			DrawPath(Lines);
		}
		if (!bShowNavMesh || !World || !Lines)
		{
			return;
		}

		// Cached per NavMesh version (shared with DrawOverlay): no rebuild while the NavMesh is unchanged.
		const FCachedNavMesh* Cached = GetCachedMesh(World, AgentIndex);
		if (!Cached)
		{
			return;
		}
		const FNavDebugMesh& Mesh = Cached->Mesh;

		const FVector4 BoundaryColor(0.1f, 1.0f, 0.2f, 1.0f);
		const FVector4 TriangleColor(0.0f, 0.45f, 0.1f, 1.0f);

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

		// The 3 edges of the triangle starting at TriangleIndices[i], or counted as dropped over the budget.
		auto AddTriangle = [&](int32 i)
		{
			if (Used + 3 > MaxLines)
			{
				Dropped += 3;
				return;
			}
			const FVector& A = Mesh.Vertices[Mesh.TriangleIndices[i]];
			const FVector& B = Mesh.Vertices[Mesh.TriangleIndices[i + 1]];
			const FVector& C = Mesh.Vertices[Mesh.TriangleIndices[i + 2]];
			Lines->AddLine(A, B, TriangleColor);
			Lines->AddLine(B, C, TriangleColor);
			Lines->AddLine(C, A, TriangleColor);
			Used += 3;
		};

		if (Cached->bAllLinesFit)
		{
			for (int32 i = 0; i + 2 < Mesh.TriangleIndices.Num(); i += 3)
			{
				AddTriangle(i);
			}
		}
		else if (Cached->GridW > 0)
		{
			// Only grid cells within NearTriangleRadius of the camera (at most 3 x 3 cells of that size),
			// then the exact distance test per triangle. Far triangles are skipped by design, not dropped.
			const float RadiusSqr = NearTriangleRadius * NearTriangleRadius;
			auto CellRange = [](float Min, float Max, float GridMin, int32 N, int32& C0, int32& C1)
			{
				C0 = (std::max)(static_cast<int32>(std::floor((Min - GridMin) / NearTriangleRadius)), 0);
				C1 = (std::min)(static_cast<int32>(std::floor((Max - GridMin) / NearTriangleRadius)), N - 1);
			};
			int32 X0, X1, Y0, Y1;
			CellRange(ViewLocation.X - NearTriangleRadius, ViewLocation.X + NearTriangleRadius, Cached->GridMinX, Cached->GridW, X0, X1);
			CellRange(ViewLocation.Y - NearTriangleRadius, ViewLocation.Y + NearTriangleRadius, Cached->GridMinY, Cached->GridH, Y0, Y1);
			for (int32 y = Y0; y <= Y1; ++y)
			{
				for (int32 x = X0; x <= X1; ++x)
				{
					const int32 Cell = y * Cached->GridW + x;
					for (int32 k = Cached->CellStart[Cell]; k < Cached->CellStart[Cell + 1]; ++k)
					{
						const int32 i = Cached->CellTris[k];
						const FVector Center = (Mesh.Vertices[Mesh.TriangleIndices[i]] + Mesh.Vertices[Mesh.TriangleIndices[i + 1]] +
						                        Mesh.Vertices[Mesh.TriangleIndices[i + 2]]) * (1.0f / 3.0f);
						if ((Center - ViewLocation).SizeSquared() <= RadiusSqr)
						{
							AddTriangle(i);
						}
					}
				}
			}
		}

		if (Dropped > 0 && LastDropped == 0)
		{
			KRS_LOG(Warning, "[Navigation] NAV SHOW: {} lines over the {}-line budget were not drawn "
			                 "({} boundary edges, {} triangles in total). Move the camera closer.",
			        Dropped, MaxLines, Mesh.EdgeIndices.Num() / 2, Mesh.TriangleIndices.Num() / 3);
		}
		LastDropped = Dropped;
	}
}
