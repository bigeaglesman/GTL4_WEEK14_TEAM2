#include "EnginePCH.h"
#include "Navigation/NavGeometry.h"

#include "Render/StaticMeshData.h"

#include "Recast.h"

void FNavRecastGeometry::Reset()
{
	Vertices.Empty();
	Indices.Empty();
	Solids.Empty();
	for (int32 i = 0; i < 3; ++i)
	{
		BoundsMin[i] = 0.0f;
		BoundsMax[i] = 0.0f;
	}
}

namespace
{
	struct FAppendStats
	{
		int32 SkippedTriangles = 0; // Triangles with an out-of-range index
	};

	// Appends one mesh. GetPosition(i) returns vertex i in the mesh's local space.
	template <typename FGetPosition>
	void AppendMesh(
	    const FMatrix& WorldTransform,
	    int32 NumVertices,
	    FGetPosition&& GetPosition,
	    const uint32* Indices,
	    int32 NumIndices,
	    FNavRecastGeometry& Out,
	    FAppendStats& Stats)
	{
		if (NumVertices <= 0 || NumIndices < 3 || !Indices)
		{
			return;
		}

		const int32 Base = Out.GetNumVertices();

		Out.Vertices.Reserve(static_cast<uint32>(Out.Vertices.Num() + NumVertices * 3));
		for (int32 i = 0; i < NumVertices; ++i)
		{
			float P[3];
			NavGeometry::ToRecast(WorldTransform.TransformPosition(GetPosition(i)), P);
			Out.Vertices.Add(P[0]);
			Out.Vertices.Add(P[1]);
			Out.Vertices.Add(P[2]);
		}

		// The Y<->Z swap is a reflection (det = -1), so it reverses every triangle's facing.
		// Reverse the winding (i0, i2, i1) to bring an upward engine face back to +Y in Recast.
		// A mirrored instance (negative scale, det < 0) has already reversed it once: keep the order.
		const bool bMirrored = WorldTransform.Determinant() < 0.0f;

		const int32 NumTriangles = NumIndices / 3;
		Out.Indices.Reserve(static_cast<uint32>(Out.Indices.Num() + NumTriangles * 3));
		for (int32 t = 0; t < NumTriangles; ++t)
		{
			const uint32 I0 = Indices[t * 3 + 0];
			const uint32 I1 = Indices[t * 3 + 1];
			const uint32 I2 = Indices[t * 3 + 2];
			const uint32 Count = static_cast<uint32>(NumVertices);
			if (I0 >= Count || I1 >= Count || I2 >= Count)
			{
				++Stats.SkippedTriangles;
				continue;
			}

			Out.Indices.Add(Base + static_cast<int32>(I0));
			Out.Indices.Add(Base + static_cast<int32>(bMirrored ? I1 : I2));
			Out.Indices.Add(Base + static_cast<int32>(bMirrored ? I2 : I1));
		}
	}
}

bool NavGeometry::Gather(
    const FNavSourceMesh& TerrainLOD0,
    const TArray<FNavStaticMeshInstance>& StaticMeshes,
    FNavRecastGeometry& OutGeometry)
{
	OutGeometry.Reset();
	FAppendStats Stats;

	// Terrain: plain positions (A generates them from the heightmap; no FStaticMeshData).
	AppendMesh(
	    TerrainLOD0.WorldTransform,
	    TerrainLOD0.Vertices.Num(),
	    [&TerrainLOD0](int32 i) { return TerrainLOD0.Vertices[i]; },
	    TerrainLOD0.Indices.GetData(),
	    TerrainLOD0.Indices.Num(),
	    OutGeometry,
	    Stats);

	// Static meshes: read only FVertex::Position from the shared asset data (no copy of the asset).
	int32 NumMeshesUsed = 0;
	for (const FNavStaticMeshInstance& Instance : StaticMeshes)
	{
		const FStaticMeshData* Mesh = Instance.MeshData;
		if (!Mesh)
		{
			continue;
		}

		const int32 FirstTriangle = OutGeometry.GetNumTriangles();
		AppendMesh(
		    Instance.WorldTransform,
		    Mesh->Vertices.Num(),
		    [Mesh](int32 i) { return Mesh->Vertices[i].Position; },
		    Mesh->Indices.GetData(),
		    Mesh->Indices.Num(),
		    OutGeometry,
		    Stats);
		++NumMeshesUsed;

		// Remember which triangles belong to this instance, to find spans inside it later.
		const int32 NumAdded = OutGeometry.GetNumTriangles() - FirstTriangle;
		if (NumAdded > 0)
		{
			FNavSolidRange Range;
			Range.FirstTriangle = FirstTriangle;
			Range.NumTriangles = NumAdded;
			OutGeometry.Solids.Add(Range);
		}
	}

	if (Stats.SkippedTriangles > 0)
	{
		KRS_LOG(Warning, "[Navigation] Skipped {} triangles with out-of-range indices.", Stats.SkippedTriangles);
	}

	if (OutGeometry.GetNumTriangles() == 0)
	{
		OutGeometry.Reset();
		return false;
	}

	rcCalcBounds(OutGeometry.Vertices.GetData(), OutGeometry.GetNumVertices(), OutGeometry.BoundsMin, OutGeometry.BoundsMax);

	KRS_LOG(Info, "[Navigation] Input geometry: {} vertices, {} triangles (terrain + {} static meshes). "
	              "Recast bounds min({:.0f}, {:.0f}, {:.0f}) max({:.0f}, {:.0f}, {:.0f})",
	        OutGeometry.GetNumVertices(), OutGeometry.GetNumTriangles(), NumMeshesUsed,
	        OutGeometry.BoundsMin[0], OutGeometry.BoundsMin[1], OutGeometry.BoundsMin[2],
	        OutGeometry.BoundsMax[0], OutGeometry.BoundsMax[1], OutGeometry.BoundsMax[2]);
	return true;
}
