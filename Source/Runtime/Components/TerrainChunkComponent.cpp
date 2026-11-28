#include "EnginePCH.h"
#include "TerrainChunkComponent.h"

#include "Render/Material.h"
#include "Render/RenderCommand.h"
#include "Render/RenderDevice.h"

UTerrainChunkComponent::UTerrainChunkComponent()
{
	SetFlags(EObjectFlags::RF_Transient);
	SetHiddenInDetails(true);
	Mobility = EComponentMobility::Static;
	SetUseDefaultCollision(false);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// UStaticMeshComponent starts with the default cube; generated chunks start empty.
	SetStaticMesh(nullptr);
}

UTerrainChunkComponent::~UTerrainChunkComponent()
{
	// The proxy must stop referring to the mesh before GeneratedMesh is released.
	UnregisterComponent();
	SetStaticMesh(nullptr);
}

bool UTerrainChunkComponent::InitializeChunk(FTerrainChunkData&& Data, UMaterial* Material, FString& OutError)
{
	OutError.clear();
	if (!Material)
	{
		OutError = "Terrain chunk requires a material.";
		return false;
	}
	if (!Data.MeshData.Validate(OutError))
		return false;
	FRenderDevice* Device = FRenderDevice::Get();
	if (!Device || !Device->GetDevice())
	{
		OutError = "Terrain GPU upload requires an initialized render device.";
		return false;
	}

	Data.MeshData.BuildTangentSpace();
	TUniquePtr<FVertexBuffer> VertexBuffer = RenderCommand::CreateStaticVertexBuffer(
	    Data.MeshData.Vertices.GetData(), static_cast<uint32>(Data.MeshData.Vertices.Num()) * sizeof(FVertex), sizeof(FVertex));
	TUniquePtr<FIndexBuffer> IndexBuffer = RenderCommand::CreateStaticIndexBuffer(
	    Data.MeshData.Indices.GetData(), static_cast<uint32>(Data.MeshData.Indices.Num()));
	if (!VertexBuffer || !VertexBuffer->GetBuffer() || !IndexBuffer || !IndexBuffer->GetBuffer())
	{
		OutError = "Could not create terrain chunk vertex/index buffers.";
		return false;
	}

	TUniquePtr<UStaticMesh> Mesh(NewObject<UStaticMesh>(this));
	Mesh->SetFlags(EObjectFlags::RF_Transient);
	Mesh->MeshData = std::move(Data.MeshData);
	Mesh->VertexBuffer = std::move(VertexBuffer);
	Mesh->IndexBuffer = std::move(IndexBuffer);
	for (int32 Slot = 0; Slot < Mesh->MeshData.MaterialSlots.Num(); ++Slot)
		Mesh->Materials.Add(Material);
	Mesh->MeshData.BuildTriangleBVH();
	Mesh->RebuildRenderData();
	Desc = Data.Desc;
	SetStaticMesh(Mesh.get());
	GeneratedMesh = std::move(Mesh);
	return true;
}

void UTerrainChunkComponent::SubmitToRenderQueue(FRenderQueue& RenderQueue, const FViewContext& ViewContext)
{
	// Use the same section packets as static meshes. The scene renderer's static
	// gather path also consumes our inherited FPrimitiveSceneProxy render state.
	Super::SubmitToRenderQueue(RenderQueue, ViewContext);
}
