#include "EnginePCH.h"
#include "Render/VertexFactory.h"
#include "Render/Vertex.h"
#include "Render/RenderCommand.h"
#include "Render/Buffer.h"
#include <cstddef>
#include <iterator>

namespace
{
	constexpr D3D11_INPUT_CLASSIFICATION PerVertex = D3D11_INPUT_PER_VERTEX_DATA;
	constexpr D3D11_INPUT_CLASSIFICATION PerInstance = D3D11_INPUT_PER_INSTANCE_DATA;

	const D3D11_INPUT_ELEMENT_DESC GLocalElements[] =
	    {
	        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(FVertex, Position), PerVertex, 0},
	        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(FVertex, Normal), PerVertex, 0},
	        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(FVertex, Tangent), PerVertex, 0},
	        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(FVertex, UV), PerVertex, 0},
	        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(FVertex, Color), PerVertex, 0},
	};

	const D3D11_INPUT_ELEMENT_DESC GGpuSkinElements[] =
	    {
	        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(FVertex, Position), PerVertex, 0},
	        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(FVertex, Normal), PerVertex, 0},
	        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(FVertex, Tangent), PerVertex, 0},
	        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(FVertex, UV), PerVertex, 0},
	        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(FVertex, Color), PerVertex, 0},
	        {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, offsetof(FGpuSkinVertex, BoneIndex), PerVertex, 0},
	        {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(FGpuSkinVertex, Weight), PerVertex, 0},
	};

	const D3D11_INPUT_ELEMENT_DESC GMeshParticleElements[] =
	    {
	        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(FVertex, Position), PerVertex, 0},
	        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(FVertex, Normal), PerVertex, 0},
	        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(FVertex, Tangent), PerVertex, 0},
	        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(FVertex, UV), PerVertex, 0},
	        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(FVertex, Color), PerVertex, 0},
	        {"INSTANCE_TRANSFORM", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(FParticleMeshInstance, Transform0), PerInstance, 1},
	        {"INSTANCE_TRANSFORM", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(FParticleMeshInstance, Transform1), PerInstance, 1},
	        {"INSTANCE_TRANSFORM", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(FParticleMeshInstance, Transform2), PerInstance, 1},
	        {"INSTANCE_COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(FParticleMeshInstance, Color), PerInstance, 1},
	};

	const D3D11_INPUT_ELEMENT_DESC GLandscapeElements[] =
	    {
	        {"POSITION", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, offsetof(FLandscapeVertex, GridX), PerVertex, 0},
	        {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_SNORM, 0, offsetof(FLandscapeVertex, NormalX), PerVertex, 0},
	};

	const FVertexFactoryTypeInfo GTypeInfos[] =
	    {
	        {"Local", "VF_LOCAL", GLocalElements},
	        {"GpuSkin", "VF_GPU_SKIN", GGpuSkinElements},
	        {"MeshParticle", "VF_MESH_PARTICLE", GMeshParticleElements},
	        {"SpriteParticle", "VF_SPRITE_PARTICLE", {}},
	        {"Trail", "VF_TRAIL", {}},
	        {"Landscape", "VF_LANDSCAPE", GLandscapeElements},
	};
	static_assert(std::size(GTypeInfos) == static_cast<size_t>(EVertexFactoryType::Count));
}

const FVertexFactoryTypeInfo& GetVertexFactoryTypeInfo(EVertexFactoryType Type)
{
	return GTypeInfos[static_cast<uint8>(Type)];
}

void FVertexFactory::Bind() const
{
	RenderCommand::BindVertexBuffer(VertexBuffer);
	RenderCommand::BindIndexBuffer(IndexBuffer);
}

void FGpuSkinVertexFactory::Bind() const
{
	FVertexFactory::Bind();
	RenderCommand::BindShaderResource(BoneMatrixBufferSlot, BoneBuffer, EShaderBindFlagBits::Vertex);
	RenderCommand::BindShaderResource(
	    ClothVertexBufferSlot, ClothBuffer, EShaderBindFlagBits::Vertex);
}

void FInstancedVertexFactory::Bind() const
{
	FVertexFactory::Bind();
	RenderCommand::BindInstanceBuffer(InstanceBuffer);
}

FLandscapeVertexFactory::FLandscapeVertexFactory() = default;
FLandscapeVertexFactory::~FLandscapeVertexFactory() = default;

bool FLandscapeVertexFactory::Init(FVertexBuffer* VB, FIndexBuffer* IB, const FStructuredBuffer* Heights,
                                 FConstantBuffer* MorphParams, const FLandscapeUVParams& Params)
{
	VertexBuffer = nullptr;
	IndexBuffer = nullptr;
	HeightBuffer = nullptr;
	MorphParamsBuffer = nullptr;
	if (!VB || !IB || !Heights || !MorphParams || !UpdateUVParams(Params))
		return false;
	VertexBuffer = VB;
	IndexBuffer = IB;
	HeightBuffer = Heights;
	MorphParamsBuffer = MorphParams;
	return true;
}

bool FLandscapeVertexFactory::UpdateUVParams(const FLandscapeUVParams& Params)
{
	if (!UVConstantBuffer || !UVConstantBuffer->GetBuffer())
		UVConstantBuffer = RenderCommand::CreateConstantBuffer(sizeof(FLandscapeUVParams));
	if (!UVConstantBuffer || !UVConstantBuffer->GetBuffer())
	{
		KRS_LOG(Error, "Landscape UV 상수 버퍼 생성 실패");
		return false;
	}
	RenderCommand::UpdateBufferData(UVConstantBuffer.get(), &Params, sizeof(Params));
	UVParams = Params;
	return true;
}

void FLandscapeVertexFactory::Bind() const
{
	FVertexFactory::Bind();
	RenderCommand::BindConstantBuffer(LandscapeUVBufferSlot, UVConstantBuffer.get(), EShaderBindFlagBits::Vertex);
	// s0의 Wrap은 배치가 바인딩한다. 전체 지형 분포용 s1은 별도로 Clamp를 쓴다.
	RenderCommand::BindSamplerState(LandscapeSplatSamplerSlot, ESamplerState::LinearClamp, EShaderBindFlagBits::Pixel);
	RenderCommand::BindShaderResource(LandscapeHeightBufferSlot, HeightBuffer, EShaderBindFlagBits::Vertex);
	RenderCommand::BindConstantBuffer(LandscapeMorphParamsSlot, MorphParamsBuffer, EShaderBindFlagBits::Vertex);
}
