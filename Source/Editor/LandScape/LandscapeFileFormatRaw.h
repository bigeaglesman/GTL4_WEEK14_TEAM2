#pragma once
#include "LandscapeFileFormatInterface.h"

class FLandscapeHeightmapFileFormat_Raw : public ILandscapeHeightmapFileFormat
{
public:
	FLandscapeHeightmapFileFormat_Raw() = default;

	FLandscapeImportData<uint16> Import(const TCHAR* FileName, FLandscapeFileResolution ExpectedResolution) const override;


};