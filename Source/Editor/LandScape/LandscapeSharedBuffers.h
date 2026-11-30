#pragma once
#include "EnginePCH.h"
#include "IndexBuffer.h"

class FLandscapeSharedBuffers
{
	explicit FLandscapeSharedBuffers(int32 InComponentSizeQuads);

	int32 GetNumLODs() const { return IndexBuffers.Num(); }
	FIndexBuffer* GetIndexBuffer(int32 LOD) const { return IndexBuffers[LOD].get(); }

	private:
	TArray<TUniquePtr<FIndexBuffer>> IndexBuffers;
};