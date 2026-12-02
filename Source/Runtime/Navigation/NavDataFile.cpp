#include "EnginePCH.h"
#include "Navigation/NavigationSystem.h"
#include "Navigation/NavMeshBuilder.h" // NavMaxQueryNodes
#include "Render/StaticMeshData.h"     // FStaticMeshData (ComputeInputHash)

#include "DetourAlloc.h"        // dtAlloc / dtFree (tile buffers handed to Detour)
#include "DetourNavMesh.h"      // dtNavMesh::init(params) / addTile / getTile, DT_NAVMESH_VERSION
#include "DetourNavMeshQuery.h" // dtAllocNavMeshQuery

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <type_traits>

// Step 9-1: the baked NavMesh as a binary file (<Scene>.navdata) and the hash that tells whether it is stale.
// Plain bytes, no UObject: the test harness links this file without the reflection/physics code.
//
// File layout (little endian, x64 only, like the engine itself):
//   char[4]  Magic "KNAV"
//   uint32   NavDataFileVersion            -> mismatch: VersionMismatch (our layout changed)
//   uint32   DT_NAVMESH_VERSION            -> mismatch: VersionMismatch (Detour's tile layout changed)
//   uint64   InputHash                     (ComputeInputHash at build time)
//   uint32   NumAgents
//   per agent:
//     uint32 NameLength, char[NameLength]  FNavAgentConfig::Name
//     float  x 9                           Radius, Height, MaxSlope, StepHeight, CellSize, CellHeight, QueryExtent XYZ
//     float  x 5, int32 x 2                dtNavMeshParams (orig XYZ, tileWidth, tileHeight, maxTiles, maxPolys)
//     uint32 NumTiles
//     per tile: uint64 TileRef, int32 DataSize, uint8[DataSize]   (the blob dtCreateNavMeshData made)

namespace
{
	constexpr char NavDataMagic[4] = {'K', 'N', 'A', 'V'};
	constexpr uint32 NavDataFileVersion = 1;

	// Sanity limits for reading: a corrupt count must fail cleanly, not allocate gigabytes.
	constexpr uint32 NavDataMaxAgents = 64;
	constexpr uint32 NavDataMaxNameLength = 256;

	// Appends raw bytes to the file image.
	class FNavByteWriter
	{
	public:
		explicit FNavByteWriter(TArray<uint8>& InOut) : Out(InOut) {}

		void PutBytes(const void* Data, size_t Size)
		{
			const int32 Old = Out.Num();
			Out.SetNum(Old + static_cast<int32>(Size));
			std::memcpy(Out.GetData() + Old, Data, Size);
		}

		template <typename T>
		void Put(const T& Value)
		{
			static_assert(std::is_trivially_copyable_v<T>);
			PutBytes(&Value, sizeof(T));
		}

	private:
		TArray<uint8>& Out;
	};

	// Reads raw bytes with a bounds check on every access: a truncated file returns false instead of
	// reading past the buffer.
	class FNavByteReader
	{
	public:
		explicit FNavByteReader(const TArray<uint8>& InBytes) : Bytes(InBytes) {}

		const uint8* Take(size_t Size)
		{
			if (Size > Remaining())
			{
				return nullptr;
			}
			const uint8* Ptr = Bytes.GetData() + Pos;
			Pos += Size;
			return Ptr;
		}

		bool GetBytes(void* Out, size_t Size)
		{
			const uint8* Ptr = Take(Size);
			if (!Ptr)
			{
				return false;
			}
			std::memcpy(Out, Ptr, Size);
			return true;
		}

		template <typename T>
		bool Get(T& Out)
		{
			static_assert(std::is_trivially_copyable_v<T>);
			return GetBytes(&Out, sizeof(T));
		}

		size_t Remaining() const { return static_cast<size_t>(Bytes.Num()) - Pos; }

	private:
		const TArray<uint8>& Bytes;
		size_t Pos = 0;
	};

	void WriteAgentConfig(FNavByteWriter& W, const FNavAgentConfig& C)
	{
		const FString Name = C.Name.ToString();
		W.Put(static_cast<uint32>(Name.size()));
		W.PutBytes(Name.data(), Name.size());
		const float Values[9] = {C.AgentRadius, C.AgentHeight, C.MaxSlopeDegrees, C.StepHeight, C.CellSize, C.CellHeight,
		                         C.QueryExtent.X, C.QueryExtent.Y, C.QueryExtent.Z};
		W.PutBytes(Values, sizeof(Values));
	}

	bool ReadAgentConfig(FNavByteReader& R, FNavAgentConfig& C)
	{
		uint32 NameLength = 0;
		if (!R.Get(NameLength) || NameLength > NavDataMaxNameLength)
		{
			return false;
		}
		FString Name(NameLength, '\0');
		float Values[9];
		if (!R.GetBytes(Name.data(), NameLength) || !R.GetBytes(Values, sizeof(Values)))
		{
			return false;
		}
		C.Name = FName(Name);
		C.AgentRadius = Values[0];
		C.AgentHeight = Values[1];
		C.MaxSlopeDegrees = Values[2];
		C.StepHeight = Values[3];
		C.CellSize = Values[4];
		C.CellHeight = Values[5];
		C.QueryExtent = FVector(Values[6], Values[7], Values[8]);
		return true;
	}

	// 64-bit FNV-1a, fed one 64-bit word at a time instead of one byte: a 2653 x 2653 terrain is 7 M
	// vertices, and the byte loop is 8x the work in a Debug build. Not cryptographic; it only has to
	// change when the input changes.
	class FNavInputHasher
	{
	public:
		void Word(uint64 V)
		{
			Value = (Value ^ V) * 1099511628211ull;
		}

		// Rounds to a grid of Step before hashing, so the hash does not depend on the last float bits.
		// The scene file stores transforms as text, and a matrix rebuilt from loaded values may differ
		// from the one in the editor by an ulp; on the grid both land on the same integer.
		void Quantized(float V, float Step)
		{
			Word(static_cast<uint64>(std::llround(static_cast<double>(V) / Step)));
		}

		void Position(const FVector& P)
		{
			Quantized(P.X, PositionStep);
			Quantized(P.Y, PositionStep);
			Quantized(P.Z, PositionStep);
		}

		void Matrix(const FMatrix& M)
		{
			for (int32 Row = 0; Row < 4; ++Row)
				for (int32 Col = 0; Col < 4; ++Col)
					Quantized(M.M[Row][Col], MatrixStep);
		}

		uint64 Get() const { return Value == 0 ? 1 : Value; } // 0 is reserved for "nothing built"

	private:
		static constexpr float PositionStep = 0.01f; // cm: far below a Recast cell (19 x 10 cm)
		static constexpr float MatrixStep = 0.001f;  // rotation/scale terms and translation (cm)
		uint64 Value = 14695981039346656037ull;
	};

	std::filesystem::path ToFsPath(const FString& Utf8)
	{
		return std::filesystem::path(std::u8string(Utf8.begin(), Utf8.end()));
	}
}

const char* NavDataLoadResultToString(ENavDataLoadResult Result)
{
	switch (Result)
	{
	case ENavDataLoadResult::Success:         return "Success";
	case ENavDataLoadResult::FileNotFound:    return "FileNotFound";
	case ENavDataLoadResult::BadFormat:       return "BadFormat";
	case ENavDataLoadResult::VersionMismatch: return "VersionMismatch";
	case ENavDataLoadResult::InitFailed:      return "InitFailed";
	}
	return "Unknown";
}

uint64 FNavigationSystem::ComputeInputHash(
    const FNavSourceMesh& TerrainLOD0,
    const TArray<FNavStaticMeshInstance>& StaticMeshes,
    const TArray<FNavAgentConfig>& Agents)
{
	FNavInputHasher H;

	// Counts go in first, so moving a triangle from one input to the next changes the hash too.
	H.Word(static_cast<uint64>(TerrainLOD0.Vertices.Num()));
	H.Word(static_cast<uint64>(TerrainLOD0.Indices.Num()));
	H.Matrix(TerrainLOD0.WorldTransform);
	for (const FVector& V : TerrainLOD0.Vertices)
	{
		H.Position(V);
	}
	for (const uint32 Index : TerrainLOD0.Indices)
	{
		H.Word(Index);
	}

	H.Word(static_cast<uint64>(StaticMeshes.Num()));
	for (const FNavStaticMeshInstance& Instance : StaticMeshes)
	{
		H.Matrix(Instance.WorldTransform);
		if (!Instance.MeshData)
		{
			H.Word(0); // Gather skips it too
			continue;
		}
		// The mesh asset itself, not only the matrix: reimporting a mesh with the same transform must
		// still mark the NavMesh stale. Every instance hashes its asset again; the terrain dominates anyway.
		const FStaticMeshData& Mesh = *Instance.MeshData;
		H.Word(static_cast<uint64>(Mesh.Vertices.Num()));
		H.Word(static_cast<uint64>(Mesh.Indices.Num()));
		for (const FVertex& V : Mesh.Vertices)
		{
			H.Position(V.Position);
		}
		for (const uint32 Index : Mesh.Indices)
		{
			H.Word(Index);
		}
	}

	// Every build parameter of every agent (the name too: FindBestAgentIndex users log it).
	H.Word(static_cast<uint64>(Agents.Num()));
	for (const FNavAgentConfig& C : Agents)
	{
		for (const char Ch : C.Name.ToString())
		{
			H.Word(static_cast<uint8>(Ch));
		}
		const float Values[9] = {C.AgentRadius, C.AgentHeight, C.MaxSlopeDegrees, C.StepHeight, C.CellSize, C.CellHeight,
		                         C.QueryExtent.X, C.QueryExtent.Y, C.QueryExtent.Z};
		for (const float V : Values)
		{
			H.Quantized(V, 0.001f);
		}
	}
	return H.Get();
}

bool FNavigationSystem::SaveNavData(TArray<uint8>& OutBytes) const
{
	OutBytes.Empty();
	if (!bIsBuilt || NavMeshes.Num() == 0)
	{
		return false;
	}

	FNavByteWriter W(OutBytes);
	W.PutBytes(NavDataMagic, sizeof(NavDataMagic));
	W.Put(NavDataFileVersion);
	W.Put(static_cast<uint32>(DT_NAVMESH_VERSION));
	W.Put(InputHash);
	W.Put(static_cast<uint32>(NavMeshes.Num()));

	for (const FNavMeshData& Data : NavMeshes)
	{
		WriteAgentConfig(W, Data.Config);

		// Params + tiles, not "one blob": the single-tile build today goes through the same
		// init(params) + addTile path a tiled build (Step 9) will need.
		const dtNavMesh& Mesh = *Data.NavMesh;
		const dtNavMeshParams& P = *Mesh.getParams();
		const float ParamFloats[5] = {P.orig[0], P.orig[1], P.orig[2], P.tileWidth, P.tileHeight};
		W.PutBytes(ParamFloats, sizeof(ParamFloats));
		W.Put(static_cast<int32>(P.maxTiles));
		W.Put(static_cast<int32>(P.maxPolys));

		uint32 NumTiles = 0;
		for (int32 i = 0; i < Mesh.getMaxTiles(); ++i)
		{
			const dtMeshTile* Tile = Mesh.getTile(i);
			NumTiles += (Tile && Tile->header && Tile->dataSize > 0) ? 1 : 0;
		}
		W.Put(NumTiles);

		for (int32 i = 0; i < Mesh.getMaxTiles(); ++i)
		{
			const dtMeshTile* Tile = Mesh.getTile(i);
			if (!Tile || !Tile->header || Tile->dataSize <= 0)
			{
				continue;
			}
			// The tile blob is position-independent (no pointers inside): header, verts, polys, links,
			// detail mesh, BV tree, off-mesh connections laid out back to back. The links section holds
			// whatever Detour last wrote there; addTile rebuilds every link on load, so it does not matter.
			// The ref is kept so polygon refs stay the same after loading (addTile with lastRef).
			W.Put(static_cast<uint64>(Mesh.getTileRef(Tile)));
			W.Put(static_cast<int32>(Tile->dataSize));
			W.PutBytes(Tile->data, static_cast<size_t>(Tile->dataSize));
		}
	}
	return true;
}

ENavDataLoadResult FNavigationSystem::LoadNavData(const TArray<uint8>& Bytes)
{
	Unload();

	// Every exit after this point frees what was created so far: NavMeshes owns each dtNavMesh as soon as
	// it is allocated, and Unload frees it together with the tiles it took (DT_TILE_FREE_DATA).
	auto Fail = [this](ENavDataLoadResult Result)
	{
		Unload();
		return Result;
	};

	FNavByteReader R(Bytes);
	char Magic[4];
	if (!R.GetBytes(Magic, sizeof(Magic)) || std::memcmp(Magic, NavDataMagic, sizeof(Magic)) != 0)
	{
		return ENavDataLoadResult::BadFormat;
	}

	uint32 FileVersion = 0;
	uint32 DetourVersion = 0;
	if (!R.Get(FileVersion) || !R.Get(DetourVersion))
	{
		return ENavDataLoadResult::BadFormat;
	}
	// Checked before anything else is read: a different version may lay out the rest differently.
	if (FileVersion != NavDataFileVersion || DetourVersion != static_cast<uint32>(DT_NAVMESH_VERSION))
	{
		return ENavDataLoadResult::VersionMismatch;
	}

	uint64 FileHash = 0;
	uint32 NumAgents = 0;
	if (!R.Get(FileHash) || !R.Get(NumAgents) || NumAgents == 0 || NumAgents > NavDataMaxAgents)
	{
		return ENavDataLoadResult::BadFormat;
	}

	for (uint32 a = 0; a < NumAgents; ++a)
	{
		FNavMeshData Data;
		if (!ReadAgentConfig(R, Data.Config))
		{
			return Fail(ENavDataLoadResult::BadFormat);
		}

		dtNavMeshParams Params;
		float ParamFloats[5];
		int32 MaxTiles = 0;
		int32 MaxPolys = 0;
		uint32 NumTiles = 0;
		if (!R.GetBytes(ParamFloats, sizeof(ParamFloats)) || !R.Get(MaxTiles) || !R.Get(MaxPolys) || !R.Get(NumTiles) ||
		    MaxTiles <= 0 || MaxPolys <= 0 || NumTiles == 0 || NumTiles > static_cast<uint32>(MaxTiles))
		{
			return Fail(ENavDataLoadResult::BadFormat);
		}
		std::memcpy(Params.orig, ParamFloats, sizeof(Params.orig));
		Params.tileWidth = ParamFloats[3];
		Params.tileHeight = ParamFloats[4];
		Params.maxTiles = MaxTiles;
		Params.maxPolys = MaxPolys;

		Data.NavMesh = dtAllocNavMesh();
		if (!Data.NavMesh)
		{
			return Fail(ENavDataLoadResult::InitFailed);
		}
		NavMeshes.Add(Data); // Owned (and freed by Unload) from here on
		dtNavMesh& Mesh = *NavMeshes[NavMeshes.Num() - 1].NavMesh;

		if (dtStatusFailed(Mesh.init(&Params)))
		{
			return Fail(ENavDataLoadResult::InitFailed);
		}

		for (uint32 t = 0; t < NumTiles; ++t)
		{
			uint64 TileRef = 0;
			int32 DataSize = 0;
			if (!R.Get(TileRef) || !R.Get(DataSize) || DataSize <= 0 || static_cast<size_t>(DataSize) > R.Remaining())
			{
				return Fail(ENavDataLoadResult::BadFormat);
			}

			// Detour frees tile data with dtFree, so the buffer must come from dtAlloc (not new / TArray).
			unsigned char* TileData = static_cast<unsigned char*>(dtAlloc(static_cast<size_t>(DataSize), DT_ALLOC_PERM));
			if (!TileData)
			{
				return Fail(ENavDataLoadResult::InitFailed);
			}
			R.GetBytes(TileData, static_cast<size_t>(DataSize));

			// addTile checks the blob's own header (DT_NAVMESH_MAGIC / DT_NAVMESH_VERSION) and the tile slot.
			// DT_TILE_FREE_DATA: Mesh owns TileData only if this succeeds, so free it ourselves otherwise.
			if (dtStatusFailed(Mesh.addTile(TileData, DataSize, DT_TILE_FREE_DATA, static_cast<dtTileRef>(TileRef), nullptr)))
			{
				dtFree(TileData);
				return Fail(ENavDataLoadResult::InitFailed);
			}
		}

		dtNavMeshQuery* Query = dtAllocNavMeshQuery();
		if (!Query)
		{
			return Fail(ENavDataLoadResult::InitFailed);
		}
		NavMeshes[NavMeshes.Num() - 1].NavQuery = Query; // Owned before init, so Unload frees it on failure
		if (dtStatusFailed(Query->init(&Mesh, NavMaxQueryNodes)))
		{
			return Fail(ENavDataLoadResult::InitFailed);
		}
	}

	// Bytes left over mean the counts above do not describe this file.
	if (R.Remaining() != 0)
	{
		return Fail(ENavDataLoadResult::BadFormat);
	}

	InputHash = FileHash;
	bIsBuilt = true;
	MarkDataChanged();
	return ENavDataLoadResult::Success;
}

bool FNavigationSystem::SaveNavDataFile(const FString& Path) const
{
	TArray<uint8> Bytes;
	if (!SaveNavData(Bytes))
	{
		return false;
	}

	// Write a temporary file and rename it over the old one: a failed or interrupted write leaves the
	// previous .navdata intact instead of a truncated one.
	const std::filesystem::path Final = ToFsPath(Path);
	std::filesystem::path Temp = Final;
	Temp += L".tmp";
	{
		std::ofstream File(Temp, std::ios::binary | std::ios::trunc);
		if (!File.is_open())
		{
			return false;
		}
		File.write(reinterpret_cast<const char*>(Bytes.GetData()), Bytes.Num());
		if (File.fail())
		{
			return false;
		}
	}
	std::error_code Ec;
	std::filesystem::rename(Temp, Final, Ec); // Replaces an existing file
	if (Ec)
	{
		std::filesystem::remove(Temp, Ec);
		return false;
	}
	return true;
}

ENavDataLoadResult FNavigationSystem::LoadNavDataFile(const FString& Path)
{
	Unload();
	const std::filesystem::path FsPath = ToFsPath(Path);
	std::error_code Ec;
	if (!std::filesystem::is_regular_file(FsPath, Ec))
	{
		return ENavDataLoadResult::FileNotFound;
	}

	const uintmax_t Size = std::filesystem::file_size(FsPath, Ec);
	if (Ec || Size > static_cast<uintmax_t>(INT32_MAX))
	{
		return ENavDataLoadResult::BadFormat;
	}

	std::ifstream File(FsPath, std::ios::binary);
	if (!File.is_open())
	{
		return ENavDataLoadResult::FileNotFound;
	}
	TArray<uint8> Bytes;
	Bytes.SetNum(static_cast<int32>(Size));
	File.read(reinterpret_cast<char*>(Bytes.GetData()), static_cast<std::streamsize>(Size));
	if (File.fail())
	{
		return ENavDataLoadResult::BadFormat;
	}
	return LoadNavData(Bytes);
}

bool FNavigationSystem::CopyFrom(const FNavigationSystem& Source)
{
	if (&Source == this)
	{
		return true;
	}
	if (!Source.IsBuilt())
	{
		Unload();
		return true;
	}

	// Through the file image instead of copying Detour structures: dtNavMesh has no copy, and the tile
	// blobs are already self-contained. This also keeps PIE on exactly the code path a level load uses.
	TArray<uint8> Bytes;
	return Source.SaveNavData(Bytes) && LoadNavData(Bytes) == ENavDataLoadResult::Success;
}
