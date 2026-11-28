#include "EnginePCH.h"
#include "TerrainComponent.h"

#include "Components/TerrainChunkComponent.h"
#include "Asset/AssetManager.h"
#include "GameFramework/Actor.h"
#include "Render/Material.h"
#include "Render/RenderDevice.h"
#include "Terrain/HeightmapSampler.h"

#include <cmath>

namespace
{
	bool IsFiniteVector(const FVector& Vector)
	{
		return std::isfinite(Vector.X) && std::isfinite(Vector.Y) && std::isfinite(Vector.Z);
	}

	bool IsFiniteMatrix(const FMatrix& Matrix)
	{
		for (uint32 Row = 0; Row < 4; ++Row)
			for (uint32 Column = 0; Column < 4; ++Column)
				if (!std::isfinite(Matrix.M[Row][Column]))
					return false;
		return true;
	}
}

UTerrainComponent::UTerrainComponent()
{
	Mobility = EComponentMobility::Static;
}

UTerrainComponent::~UTerrainComponent() = default;

bool UTerrainComponent::RebuildTerrain(FString& OutError)
{
	OutError.clear();
	AActor* Owner = GetOwner();
	if (!Owner || !IsRegistered() || !GetWorld())
	{
		OutError = "Terrain must belong to a registered actor component before building GPU meshes.";
		LastBuildError = OutError;
		return false;
	}
	if (!FRenderDevice::Get() || !FRenderDevice::Get()->GetDevice())
	{
		OutError = "Terrain generation requires an initialized render device.";
		LastBuildError = OutError;
		return false;
	}
	if (!std::isfinite(TerrainColor.X) || !std::isfinite(TerrainColor.Y) ||
	    !std::isfinite(TerrainColor.Z) || !std::isfinite(TerrainColor.W))
	{
		OutError = "Terrain color must be finite.";
		LastBuildError = OutError;
		return false;
	}

	FHeightmapImportSettings ImportSettings;
	ImportSettings.RawWidth = RawWidth;
	ImportSettings.RawHeight = RawHeight;
	ImportSettings.RawByteOrder = bRawBigEndian ? EHeightmapByteOrder::BigEndian : EHeightmapByteOrder::LittleEndian;
	ImportSettings.bFlipRows = bFlipRows;
	FHeightmapData LoadedHeightmap;
	if (!FHeightmapLoader::Load(HeightmapPath, ImportSettings, LoadedHeightmap, OutError))
	{
		LastBuildError = OutError;
		return false;
	}

	FTerrainGeometrySettings Geometry;
	Geometry.CellSizeX = CellSizeX;
	Geometry.CellSizeY = CellSizeY;
	Geometry.HeightRange = HeightRange;
	Geometry.HeightOffset = HeightOffset;
	FTerrainMeshBuilder Builder;
	TArray<FTerrainChunkData> ChunkData;
	if (!Builder.BuildChunks(LoadedHeightmap, Geometry, ChunkData, OutError))
	{
		LastBuildError = OutError;
		return false;
	}

	UMaterial* SourceMaterial = UAssetManager::GetAssetByPath<UMaterial>(MaterialPath.empty() ? "DefaultMaterial" : MaterialPath);
	if (!SourceMaterial)
	{
		OutError = "Could not load terrain material: " + MaterialPath;
		LastBuildError = OutError;
		return false;
	}
	// One instance per terrain: editing its color/shading never changes other actors.
	TUniquePtr<UMaterial> NewMaterial(UMaterial::CreateInstance(SourceMaterial));
	if (!NewMaterial || (SourceMaterial->ParamBuffer &&
	    (!NewMaterial->ParamBuffer || !NewMaterial->ParamBuffer->GetBuffer())))
	{
		OutError = "Could not create terrain material instance.";
		LastBuildError = OutError;
		return false;
	}
	NewMaterial->SetOuter(this);
	NewMaterial->SetFlags(EObjectFlags::RF_Transient);
	NewMaterial->BaseColor = TerrainColor;
	NewMaterial->ShadingModel = bUnlit ? EMaterialShadingModel::Unlit : EMaterialShadingModel::DefaultLit;
	NewMaterial->SyncLegacyStates();

	TArray<UTerrainChunkComponent*> NewChunks;
	NewChunks.Reserve(static_cast<uint32>(ChunkData.Num()));
	FBox NewBounds = ChunkData[0].MeshData.AABB;
	uint64 NewVertexCount = 0;
	uint64 NewTriangleCount = 0;
	for (FTerrainChunkData& Data : ChunkData)
	{
		NewBounds.Expand(Data.MeshData.AABB);
		NewVertexCount += static_cast<uint64>(Data.MeshData.Vertices.Num());
		NewTriangleCount += static_cast<uint64>(Data.MeshData.Indices.Num()) / 3;
		auto* Chunk = Cast<UTerrainChunkComponent>(Owner->AddComponent(UTerrainChunkComponent::StaticClass(), NAME_None));
		if (!Chunk)
		{
			OutError = "Could not create terrain chunk component.";
			DestroyChunks(NewChunks);
			LastBuildError = OutError;
			return false;
		}
		NewChunks.Add(Chunk);
		// Vertices already include the chunk offset in terrain-local coordinates.
		Chunk->SetupAttachment(this, EAttachmentRule::SnapToTarget);
		Chunk->SetMobility(GetMobility());
		if (!Chunk->InitializeChunk(std::move(Data), NewMaterial.get(), OutError))
		{
			DestroyChunks(NewChunks);
			LastBuildError = OutError;
			return false;
		}
	}

	// Commit only after every GPU mesh is ready.
	ClearTerrain();
	Heightmap = std::move(LoadedHeightmap);
	BuiltGeometry = Geometry;
	ChunkComponents = std::move(NewChunks);
	GeneratedMaterial = std::move(NewMaterial);
	VertexCount = NewVertexCount;
	TriangleCount = NewTriangleCount;
	LocalBounds = NewBounds;
	LastBuildError.clear();
	MarkTransformDirty();
	return true;
}

bool UTerrainComponent::TryGetLocalHeightAndNormal(float LocalX, float LocalY,
                                                 float& OutHeight, FVector& OutNormal) const
{
	return FHeightmapSampler::TrySampleLocal(Heightmap, BuiltGeometry, LocalX, LocalY, OutHeight, OutNormal);
}

bool UTerrainComponent::TryGetHeightAndNormal(float WorldX, float WorldY,
                                            float& OutWorldHeight, FVector& OutWorldNormal) const
{
	if (!Heightmap.IsValid() || !std::isfinite(WorldX) || !std::isfinite(WorldY))
		return false;
	const FVector Scale = GetWorldScale3D();
	if (!IsFiniteVector(Scale) || Scale.X <= 0.0f || Scale.Y <= 0.0f || Scale.Z <= 0.0f)
		return false;

	const FMatrix LocalToWorld = GetWorldMatrix();
	if (!IsFiniteMatrix(LocalToWorld))
		return false;
	const FVector UpAxis = LocalToWorld.TransformVector(FVector(0.0f, 0.0f, 1.0f));
	constexpr float TiltTolerance = 1.0e-5f;
	if (UpAxis.Z <= 0.0f || std::abs(UpAxis.X) > TiltTolerance * UpAxis.Z ||
	    std::abs(UpAxis.Y) > TiltTolerance * UpAxis.Z)
		return false;

	const float Determinant = LocalToWorld.Determinant();
	if (!std::isfinite(Determinant) || Determinant <= 0.0f)
		return false;
	const FMatrix WorldToLocal = LocalToWorld.Inverse();
	if (!IsFiniteMatrix(WorldToLocal))
		return false;

	// For upright terrain, local X/Y do not depend on this reference world Z.
	const FVector LocalPosition = WorldToLocal.TransformPosition(FVector(WorldX, WorldY, LocalToWorld.M[3][2]));
	float LocalHeight;
	FVector LocalNormal;
	if (!TryGetLocalHeightAndNormal(LocalPosition.X, LocalPosition.Y, LocalHeight, LocalNormal))
		return false;
	const FVector WorldSurface = LocalToWorld.TransformPosition(FVector(LocalPosition.X, LocalPosition.Y, LocalHeight));
	const FVector TransformedNormal = WorldToLocal.GetTransposed().TransformVector(LocalNormal);
	if (!IsFiniteVector(WorldSurface) || !IsFiniteVector(TransformedNormal))
		return false;

	// An inverse-transpose normal can be very small after large actor scaling.
	// Normalize in double without GetSafeNormal's small-vector cutoff.
	const double NormalX = TransformedNormal.X;
	const double NormalY = TransformedNormal.Y;
	const double NormalZ = TransformedNormal.Z;
	const double NormalLength = std::sqrt(NormalX * NormalX + NormalY * NormalY + NormalZ * NormalZ);
	if (!std::isfinite(NormalLength) || NormalLength <= 0.0)
		return false;

	OutWorldHeight = WorldSurface.Z;
	OutWorldNormal = FVector(static_cast<float>(NormalX / NormalLength),
	                         static_cast<float>(NormalY / NormalLength),
	                         static_cast<float>(NormalZ / NormalLength));
	return true;
}

void UTerrainComponent::DestroyChunks(TArray<UTerrainChunkComponent*>& Chunks)
{
	AActor* Owner = GetOwner();
	for (UTerrainChunkComponent* Chunk : Chunks)
	{
		// A chunk may already have been removed through the editor.
		if (Owner && Owner->GetComponents().Find(Chunk) != INDEX_NONE)
			Owner->DestroyComponent(Chunk);
	}
	Chunks.Reset();
}

void UTerrainComponent::ClearTerrain()
{
	DestroyChunks(ChunkComponents);
	GeneratedMaterial.reset();
	VertexCount = 0;
	TriangleCount = 0;
	Heightmap = FHeightmapData();
	BuiltGeometry = FTerrainGeometrySettings();
	LocalBounds = {FVector::ZeroVector, FVector::ZeroVector};
	LastBuildError.clear();
}

void UTerrainComponent::UpdateAppearance()
{
	if (!GeneratedMaterial)
		return;
	if (!std::isfinite(TerrainColor.X) || !std::isfinite(TerrainColor.Y) ||
	    !std::isfinite(TerrainColor.Z) || !std::isfinite(TerrainColor.W))
	{
		LastBuildError = "Terrain color must be finite.";
		return;
	}
	GeneratedMaterial->BaseColor = TerrainColor;
	GeneratedMaterial->ShadingModel = bUnlit ? EMaterialShadingModel::Unlit : EMaterialShadingModel::DefaultLit;
	GeneratedMaterial->SyncLegacyStates();
	AActor* Owner = GetOwner();
	for (UTerrainChunkComponent* Chunk : ChunkComponents)
		if (Owner && Owner->GetComponents().Find(Chunk) != INDEX_NONE)
			Chunk->MarkRenderStateDirty();
}

void UTerrainComponent::RebuildOrLog()
{
	if (HeightmapPath.empty())
	{
		ClearTerrain();
		return;
	}
	FString Error;
	if (!RebuildTerrain(Error))
		KRS_LOG(Error, "[Terrain] {}: {}", HeightmapPath, Error);
}

void UTerrainComponent::OnRegister()
{
	Super::OnRegister();
	RebuildOrLog();
}

void UTerrainComponent::OnUnregister()
{
	// Remove proxies and their meshes while the world and actor still exist.
	ClearTerrain();
	Super::OnUnregister();
}

void UTerrainComponent::PostEditChangeProperty(const FProperty& Property)
{
	Super::PostEditChangeProperty(Property);
	if (Property.Name == "TerrainColor" || Property.Name == "bUnlit")
	{
		UpdateAppearance();
		return;
	}
	if (Property.Name == "HeightmapPath" || Property.Name == "CellSizeX" || Property.Name == "CellSizeY" ||
	    Property.Name == "HeightRange" || Property.Name == "HeightOffset" || Property.Name == "RawWidth" ||
	    Property.Name == "RawHeight" || Property.Name == "bRawBigEndian" || Property.Name == "bFlipRows" ||
	    Property.Name == "MaterialPath" || Property.Name == "bAutoRebuild")
	{
		if (IsRegistered() && bAutoRebuild)
			RebuildOrLog();
	}
}

void UTerrainComponent::Serialize(FStructuredArchive::FRecord Record)
{
	Super::Serialize(Record);
	FArchive& Ar = Record.GetUnderlyingArchive();
	// PIE duplicates register after their world/owner references are remapped.
	if (Ar.IsLoading() && !Ar.HasAnyPortFlags(EPropertyPortFlags::PPF_Duplicate) && IsRegistered())
		RebuildOrLog();
}
