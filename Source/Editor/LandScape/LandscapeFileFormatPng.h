#pragma once
#include "LandscapeFileFormatInterface.h"

class FLandscapeHeightFileFormat_Png : public ILandscapeHeightmapFileFormat
{
public:
	FLandscapeHeightFileFormat_Png() = default;

	
	FLandscapeImportData<uint16> Import(const TCHAR* FileNamek) const override;


};


//WeightMap(Splat)자리