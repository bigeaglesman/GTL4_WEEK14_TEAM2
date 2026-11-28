#include "EnginePCH.h"
#include "HeightmapSampler.h"

#include "HeightmapLoader.h"
#include "TerrainMeshBuilder.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

float FHeightmapSampler::GetLocalHeightAtSample(const FHeightmapData& Heightmap,
                                               const FTerrainGeometrySettings& Settings,
                                               uint32 Column, uint32 Row)
{
	assert(Heightmap.IsValid() && Column < Heightmap.Width && Row < Heightmap.Height);
	assert(std::isfinite(Settings.HeightRange) && Settings.HeightRange >= 0.0f &&
	       std::isfinite(Settings.HeightOffset));
	return Settings.HeightOffset + Heightmap.GetNormalizedHeight(Column, Row) * Settings.HeightRange;
}

FVector FHeightmapSampler::GetLocalNormalAtSample(const FHeightmapData& Heightmap,
                                                 const FTerrainGeometrySettings& Settings,
                                                 uint32 Column, uint32 Row)
{
	assert(Heightmap.IsValid() && Column < Heightmap.Width && Row < Heightmap.Height);
	assert(std::isfinite(Settings.CellSizeX) && Settings.CellSizeX > 0.0f &&
	       std::isfinite(Settings.CellSizeY) && Settings.CellSizeY > 0.0f &&
	       std::isfinite(Settings.HeightRange) && Settings.HeightRange >= 0.0f);

	const uint32 Left = Column > 0 ? Column - 1 : Column;
	const uint32 Right = Column < Heightmap.Width - 1 ? Column + 1 : Column;
	const uint32 Lower = Row > 0 ? Row - 1 : Row;
	const uint32 Upper = Row < Heightmap.Height - 1 ? Row + 1 : Row;

	// Subtract raw samples before applying the height scale: the constant height
	// offset cancels out, and large offsets cannot erase small height differences.
	const double HeightPerSample = static_cast<double>(Settings.HeightRange) / 65535.0;
	const double DeltaHeightX =
	    (static_cast<double>(Heightmap.GetSample(Right, Row)) - Heightmap.GetSample(Left, Row)) * HeightPerSample;
	const double DeltaHeightY =
	    (static_cast<double>(Heightmap.GetSample(Column, Upper)) - Heightmap.GetSample(Column, Lower)) * HeightPerSample;

	// Interior samples span two cells; outer-edge samples span only one cell.
	const double DistanceX = static_cast<double>(Right - Left) * Settings.CellSizeX;
	const double DistanceY = static_cast<double>(Upper - Lower) * Settings.CellSizeY;
	const double SlopeX = DeltaHeightX / DistanceX;
	const double SlopeY = DeltaHeightY / DistanceY;

	// Cross((1, 0, SlopeX), (0, 1, SlopeY)) = (-SlopeX, -SlopeY, 1).
	// Normalize in double precision so steep gradients cannot overflow float's
	// squared-length calculation before the unit normal is converted to FVector.
	const double Length = std::sqrt(SlopeX * SlopeX + SlopeY * SlopeY + 1.0);
	return FVector(static_cast<float>(-SlopeX / Length),
	               static_cast<float>(-SlopeY / Length),
	               static_cast<float>(1.0 / Length));
}

bool FHeightmapSampler::TrySampleLocal(const FHeightmapData& Heightmap,
                                      const FTerrainGeometrySettings& Settings,
                                      float LocalX, float LocalY,
                                      float& OutHeight, FVector& OutNormal)
{
	if (!Heightmap.IsValid() || !std::isfinite(LocalX) || !std::isfinite(LocalY) ||
	    !std::isfinite(Settings.CellSizeX) || Settings.CellSizeX <= 0.0f ||
	    !std::isfinite(Settings.CellSizeY) || Settings.CellSizeY <= 0.0f ||
	    !std::isfinite(Settings.HeightRange) || Settings.HeightRange < 0.0f ||
	    !std::isfinite(Settings.HeightOffset) ||
	    !std::isfinite(Settings.HeightOffset + Settings.HeightRange))
		return false;

	if (!std::isfinite(static_cast<float>(Heightmap.Width - 1) * Settings.CellSizeX) ||
	    !std::isfinite(static_cast<float>(Heightmap.Height - 1) * Settings.CellSizeY))
		return false;

	const double LastColumn = static_cast<double>(Heightmap.Width - 1);
	const double LastRow = static_cast<double>(Heightmap.Height - 1);
	double GridX = static_cast<double>(LocalX) / Settings.CellSizeX;
	double GridY = static_cast<double>(LocalY) / Settings.CellSizeY;
	// Account for float coordinate/matrix round-off, without extending the terrain
	// by a whole cell or silently snapping arbitrary out-of-bounds queries to it.
	const double FloatRoundoff = 4.0 * std::numeric_limits<float>::epsilon();
	const double ToleranceX = std::max(1.0e-4, LastColumn * FloatRoundoff);
	const double ToleranceY = std::max(1.0e-4, LastRow * FloatRoundoff);
	if (GridX < -ToleranceX || GridX > LastColumn + ToleranceX ||
	    GridY < -ToleranceY || GridY > LastRow + ToleranceY)
		return false;
	GridX = std::clamp(GridX, 0.0, LastColumn);
	GridY = std::clamp(GridY, 0.0, LastRow);

	// The last sample belongs to the last cell with interpolation weight 1.
	const uint32 Column0 = std::min(static_cast<uint32>(std::floor(GridX)), Heightmap.Width - 2);
	const uint32 Row0 = std::min(static_cast<uint32>(std::floor(GridY)), Heightmap.Height - 2);
	const uint32 Column1 = Column0 + 1;
	const uint32 Row1 = Row0 + 1;
	const double Tx = GridX - Column0;
	const double Ty = GridY - Row0;
	const uint32 Columns[] = {Column0, Column1, Column0, Column1};
	const uint32 Rows[] = {Row0, Row0, Row1, Row1};
	const double Weights[] = {
	    (1.0 - Tx) * (1.0 - Ty), Tx * (1.0 - Ty),
	    (1.0 - Tx) * Ty, Tx * Ty};

	double Height = 0.0;
	double NormalX = 0.0, NormalY = 0.0, NormalZ = 0.0;
	for (uint32 Corner = 0; Corner < 4; ++Corner)
	{
		const double Weight = Weights[Corner];
		Height += Weight * GetLocalHeightAtSample(Heightmap, Settings, Columns[Corner], Rows[Corner]);
		const FVector Normal = GetLocalNormalAtSample(Heightmap, Settings, Columns[Corner], Rows[Corner]);
		NormalX += Weight * Normal.X;
		NormalY += Weight * Normal.Y;
		NormalZ += Weight * Normal.Z;
	}

	const double NormalLength = std::sqrt(NormalX * NormalX + NormalY * NormalY + NormalZ * NormalZ);
	if (!std::isfinite(Height) || std::abs(Height) > std::numeric_limits<float>::max() ||
	    !std::isfinite(NormalLength) || NormalLength <= 0.0)
		return false;

	OutHeight = static_cast<float>(Height);
	OutNormal = FVector(static_cast<float>(NormalX / NormalLength),
	                    static_cast<float>(NormalY / NormalLength),
	                    static_cast<float>(NormalZ / NormalLength));
	return true;
}
