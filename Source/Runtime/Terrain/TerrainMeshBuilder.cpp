#include "EnginePCH.h"
#include "TerrainMeshBuilder.h"
#include "HeightmapSampler.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
	bool ValidateTerrainInputs(const FHeightmapData& Heightmap, const FTerrainGeometrySettings& Settings,
	                           FString& OutError)
	{
		if (!Heightmap.IsValid())
		{
			OutError = "Heightmap must contain at least 2 x 2 samples matching its dimensions.";
			return false;
		}
		if (!std::isfinite(Settings.CellSizeX) || !std::isfinite(Settings.CellSizeY) ||
		    Settings.CellSizeX <= 0.0f || Settings.CellSizeY <= 0.0f)
		{
			OutError = "Terrain cell sizes must be finite and greater than zero.";
			return false;
		}
		if (!std::isfinite(Settings.HeightRange) || Settings.HeightRange < 0.0f ||
		    !std::isfinite(Settings.HeightOffset))
		{
			OutError = "Terrain height range must be finite and nonnegative, and height offset must be finite.";
			return false;
		}

		// Finite settings can still overflow when converted to terrain positions.
		if (!std::isfinite(static_cast<float>(Heightmap.Width - 1) * Settings.CellSizeX) ||
		    !std::isfinite(static_cast<float>(Heightmap.Height - 1) * Settings.CellSizeY) ||
		    !std::isfinite(Settings.HeightOffset + Settings.HeightRange))
		{
			OutError = "Terrain dimensions or height settings exceed the supported coordinate range.";
			return false;
		}
		return true;
	}
}

bool FTerrainMeshBuilder::BuildChunks(const FHeightmapData& Heightmap,
                                     const FTerrainGeometrySettings& Settings,
                                     TArray<FTerrainChunkData>& OutChunks, FString& OutError)
{
	OutError.clear();
	if (!ValidateTerrainInputs(Heightmap, Settings, OutError))
		return false;

	const uint32 TotalQuadsX = Heightmap.Width - 1;
	const uint32 TotalQuadsY = Heightmap.Height - 1;
	const uint32 ChunkCountX = 1 + (TotalQuadsX - 1) / QuadsPerChunk;
	const uint32 ChunkCountY = 1 + (TotalQuadsY - 1) / QuadsPerChunk;
	const uint64 ChunkCount = static_cast<uint64>(ChunkCountX) * ChunkCountY;
	if (ChunkCount > static_cast<uint64>(std::numeric_limits<int32>::max()))
	{
		OutError = "Terrain chunk count exceeds the supported array size.";
		return false;
	}

	// Build into a temporary array so a failed rebuild keeps the old terrain.
	TArray<FTerrainChunkData> BuiltChunks;
	BuiltChunks.SetNum(static_cast<int32>(ChunkCount));
	for (uint32 Y = 0; Y < ChunkCountY; ++Y)
	{
		for (uint32 X = 0; X < ChunkCountX; ++X)
		{
			FTerrainChunkDesc Desc;
			Desc.ChunkX = X;
			Desc.ChunkY = Y;
			Desc.StartColumn = X * QuadsPerChunk;
			Desc.StartRow = Y * QuadsPerChunk;
			Desc.QuadsX = std::min(QuadsPerChunk, TotalQuadsX - Desc.StartColumn);
			Desc.QuadsY = std::min(QuadsPerChunk, TotalQuadsY - Desc.StartRow);

			if (!BuildChunk(Heightmap, Settings, Desc, BuiltChunks[Y * ChunkCountX + X], OutError))
			{
				OutError = "Chunk (" + std::to_string(X) + ", " + std::to_string(Y) + "): " + OutError;
				return false;
			}
		}
	}

	OutChunks = std::move(BuiltChunks);
	return true;
}

bool FTerrainMeshBuilder::BuildChunk(const FHeightmapData& Heightmap, const FTerrainGeometrySettings& Settings,
                                    const FTerrainChunkDesc& ChunkDesc, FTerrainChunkData& OutChunk,
                                    FString& OutError)
{
	OutError.clear();
	if (!ValidateTerrainInputs(Heightmap, Settings, OutError))
		return false;

	// Check starts before subtracting, avoiding unsigned underflow or overflow.
	if (ChunkDesc.QuadsX == 0 || ChunkDesc.QuadsX > QuadsPerChunk ||
	    ChunkDesc.QuadsY == 0 || ChunkDesc.QuadsY > QuadsPerChunk ||
	    ChunkDesc.StartColumn >= Heightmap.Width - 1 || ChunkDesc.StartRow >= Heightmap.Height - 1 ||
	    ChunkDesc.QuadsX > Heightmap.Width - 1 - ChunkDesc.StartColumn ||
	    ChunkDesc.QuadsY > Heightmap.Height - 1 - ChunkDesc.StartRow)
	{
		OutError = "Chunk must contain 1..64 quads per axis and stay within the heightmap.";
		return false;
	}

	FTerrainChunkData BuiltChunk;
	BuiltChunk.Desc = ChunkDesc;
	const FTerrainChunkDesc& Desc = BuiltChunk.Desc;
	FStaticMeshData& Data = BuiltChunk.MeshData;
	const uint32 Stride = Desc.QuadsX + 1;
	const uint32 VertexCount = Stride * (Desc.QuadsY + 1);
	const uint32 IndexCount = Desc.QuadsX * Desc.QuadsY * 6;
	Data.Vertices.SetNum(static_cast<int32>(VertexCount));
	Data.Indices.SetNum(static_cast<int32>(IndexCount));

	for (uint32 Row = 0; Row <= Desc.QuadsY; ++Row)
	{
		for (uint32 Column = 0; Column <= Desc.QuadsX; ++Column)
		{
			const uint32 GlobalColumn = Desc.StartColumn + Column;
			const uint32 GlobalRow = Desc.StartRow + Row;
			const float Height = FHeightmapSampler::GetLocalHeightAtSample(
			    Heightmap, Settings, GlobalColumn, GlobalRow);
			FVertex& Vertex = Data.Vertices[Row * Stride + Column];
			// All chunks use the same terrain-local grid, including shared borders.
			Vertex.Position = FVector(static_cast<float>(GlobalColumn) * Settings.CellSizeX,
			                          static_cast<float>(GlobalRow) * Settings.CellSizeY, Height);
			Vertex.Normal = FHeightmapSampler::GetLocalNormalAtSample(
			    Heightmap, Settings, GlobalColumn, GlobalRow);
			Vertex.UV = FVector2(static_cast<float>(GlobalColumn) / static_cast<float>(Heightmap.Width - 1),
			                     static_cast<float>(GlobalRow) / static_cast<float>(Heightmap.Height - 1));
			// FVertex defaults provide a +X tangent and a white color.

			if (Row == 0 && Column == 0)
			{
				Data.AABB.Min = Vertex.Position;
				Data.AABB.Max = Vertex.Position;
			}
			else
			{
				Data.AABB.Min.X = std::min(Data.AABB.Min.X, Vertex.Position.X);
				Data.AABB.Min.Y = std::min(Data.AABB.Min.Y, Vertex.Position.Y);
				Data.AABB.Min.Z = std::min(Data.AABB.Min.Z, Vertex.Position.Z);
				Data.AABB.Max.X = std::max(Data.AABB.Max.X, Vertex.Position.X);
				Data.AABB.Max.Y = std::max(Data.AABB.Max.Y, Vertex.Position.Y);
				Data.AABB.Max.Z = std::max(Data.AABB.Max.Z, Vertex.Position.Z);
			}
		}
	}

	uint32 WriteIndex = 0;
	for (uint32 Row = 0; Row < Desc.QuadsY; ++Row)
	{
		for (uint32 Column = 0; Column < Desc.QuadsX; ++Column)
		{
			const uint32 A = Row * Stride + Column;
			const uint32 B = A + 1;
			const uint32 C = A + Stride;
			const uint32 D = C + 1;
			// Both triangles face +Z for the positive X/Y sample spacing.
			Data.Indices[WriteIndex++] = A;
			Data.Indices[WriteIndex++] = B;
			Data.Indices[WriteIndex++] = C;
			Data.Indices[WriteIndex++] = B;
			Data.Indices[WriteIndex++] = D;
			Data.Indices[WriteIndex++] = C;
		}
	}

	FStaticMaterialSlot& MaterialSlot = Data.MaterialSlots.AddDefaulted_GetRef();
	MaterialSlot.Name = "Terrain";
	FStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.StartIndex = 0;
	Section.IndexCount = IndexCount;
	Section.MaterialSlotIndex = 0;
	if (!Data.Validate(OutError))
		return false;

	OutChunk = std::move(BuiltChunk);
	return true;
}
