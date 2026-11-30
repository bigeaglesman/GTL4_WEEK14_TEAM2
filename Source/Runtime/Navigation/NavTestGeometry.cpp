#include "EnginePCH.h"
#include "Navigation/NavTestGeometry.h"

namespace
{
	// Adds quad A-B-C-D (in perimeter order) as two triangles whose normal faces Facing.
	// The order is fixed up here so callers only have to list corners around the edge.
	void AddQuad(FNavSourceMesh& Mesh, const FVector& A, const FVector& B, const FVector& C, const FVector& D,
	             const FVector& Facing)
	{
		const uint32 Base = static_cast<uint32>(Mesh.Vertices.Num());
		Mesh.Vertices.Add(A);
		Mesh.Vertices.Add(B);
		Mesh.Vertices.Add(C);
		Mesh.Vertices.Add(D);

		const FVector Normal = (B - A).Cross(C - A);
		const bool bFlip = Normal.Dot(Facing) < 0.0f;

		const uint32 Quad[6] = {0, 1, 2, 0, 2, 3};
		for (int32 i = 0; i < 6; i += 3)
		{
			Mesh.Indices.Add(Base + Quad[i]);
			Mesh.Indices.Add(Base + (bFlip ? Quad[i + 2] : Quad[i + 1]));
			Mesh.Indices.Add(Base + (bFlip ? Quad[i + 1] : Quad[i + 2]));
		}
	}

	// Axis-aligned block standing on the ground: top face + four outward walls (no bottom).
	void AddBlock(FNavSourceMesh& Mesh, float X0, float Y0, float X1, float Y1, float Height)
	{
		const FVector Up(0.0f, 0.0f, 1.0f);
		AddQuad(Mesh, FVector(X0, Y0, Height), FVector(X1, Y0, Height), FVector(X1, Y1, Height), FVector(X0, Y1, Height), Up);

		AddQuad(Mesh, FVector(X0, Y0, 0.0f), FVector(X1, Y0, 0.0f), FVector(X1, Y0, Height), FVector(X0, Y0, Height), FVector(0.0f, -1.0f, 0.0f));
		AddQuad(Mesh, FVector(X0, Y1, 0.0f), FVector(X1, Y1, 0.0f), FVector(X1, Y1, Height), FVector(X0, Y1, Height), FVector(0.0f, 1.0f, 0.0f));
		AddQuad(Mesh, FVector(X0, Y0, 0.0f), FVector(X0, Y1, 0.0f), FVector(X0, Y1, Height), FVector(X0, Y0, Height), FVector(-1.0f, 0.0f, 0.0f));
		AddQuad(Mesh, FVector(X1, Y0, 0.0f), FVector(X1, Y1, 0.0f), FVector(X1, Y1, Height), FVector(X1, Y0, Height), FVector(1.0f, 0.0f, 0.0f));
	}

	// Ramp along X spanning [X0, X1] x [Y0, Y1]; height goes linearly from Z0 (at X0) to Z1 (at X1).
	void AddRampX(FNavSourceMesh& Mesh, float X0, float X1, float Y0, float Y1, float Z0, float Z1)
	{
		AddQuad(Mesh, FVector(X0, Y0, Z0), FVector(X1, Y0, Z1), FVector(X1, Y1, Z1), FVector(X0, Y1, Z0), FVector(0.0f, 0.0f, 1.0f));
	}
}

FNavSourceMesh FNavTestGeometry::CreateTestSourceMesh()
{
	FNavSourceMesh Mesh;

	// Raised shapes stay lower than the default AgentHeight (144cm). Recast does not fill the
	// inside of closed meshes, so a taller block would leave a walkable gap between the ground
	// and its top (a hidden NavMesh island inside the block). Below agent height the gap is
	// removed by rcFilterWalkableLowHeightSpans.
	constexpr float RaisedHeight = 120.0f;

	// Ground: 40m x 40m
	constexpr float G = 2000.0f;
	AddQuad(Mesh, FVector(-G, -G, 0.0f), FVector(G, -G, 0.0f), FVector(G, G, 0.0f), FVector(-G, G, 0.0f), FVector(0.0f, 0.0f, 1.0f));

	// Platform (4m x 4m) with a gentle ramp on -X and a steep ramp on +X.
	// Reaching the platform from the +X side must detour around to the gentle ramp.
	{
		constexpr float PX0 = 0.0f, PX1 = 400.0f, PY0 = -1200.0f, PY1 = -800.0f;
		AddBlock(Mesh, PX0, PY0, PX1, PY1, RaisedHeight);

		// 30 deg: run = 120 / tan(30) = 208
		AddRampX(Mesh, PX0 - 208.0f, PX0, PY0, PY1, 0.0f, RaisedHeight);
		// 60 deg: run = 120 / tan(60) = 69
		AddRampX(Mesh, PX1, PX1 + 69.0f, PY0, PY1, RaisedHeight, 0.0f);
	}

	// Box obstacle (3m x 3m) at the origin. The ground path goes around it;
	// the top (~2.3m wide after erosion) is an unreachable island.
	AddBlock(Mesh, -150.0f, -150.0f, 150.0f, 150.0f, RaisedHeight);

	// Stairs: four 25cm risers with 60cm treads (each riser < 35cm StepHeight), up to a 100cm landing.
	for (int32 i = 0; i < 4; ++i)
	{
		AddBlock(Mesh, -600.0f + 60.0f * static_cast<float>(i), 800.0f, 0.0f, 1100.0f, 25.0f * static_cast<float>(i + 1));
	}

	// Ledge: a single 60cm step (> 35cm StepHeight). Its top is not reachable.
	AddBlock(Mesh, 600.0f, 800.0f, 900.0f, 1100.0f, 60.0f);

	return Mesh;
}
