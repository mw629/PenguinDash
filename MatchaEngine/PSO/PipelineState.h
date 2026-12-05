#pragma once
#include <array>
#include <d3d12.h>

enum BlendMode {
	kBlendModeNone,
	kBlendModeNormal,
	kBlendModeAdd,
	kBlendModeSubtract,
	kBlendModeMultiply,
	kBlendModeScreen,

	kBlendNum,
};

enum CullMode {
	kCullModeNone,
	kCullModeFront,
	kCullModeBack,

	kCullNum,
};

struct CullModeInfo {
	const char* name;
	D3D12_CULL_MODE d3d12Mode;
};

inline constexpr std::array<CullModeInfo, kCullNum> kCullModeTable = {{
	{ "kCullModeNone",  D3D12_CULL_MODE_NONE },
	{ "kCullModeFront", D3D12_CULL_MODE_FRONT },
	{ "kCullModeBack",  D3D12_CULL_MODE_BACK },
}};

inline const char* CullModeToString(CullMode mode)
{
	const size_t idx = static_cast<size_t>(mode);
	return (idx < kCullModeTable.size()) ? kCullModeTable[idx].name : "UnknownCullMode";
}

inline D3D12_CULL_MODE ToD3D12CullMode(CullMode mode)
{
	const size_t idx = static_cast<size_t>(mode);
	return (idx < kCullModeTable.size()) ? kCullModeTable[idx].d3d12Mode : D3D12_CULL_MODE_BACK;
}


#include <string>
#include <vector>

// シェーダーの名前を定数で管理
using ShaderName = std::string;
const ShaderName ObjectShader = "ObjectShader";
const ShaderName WireFrameShader = "WireFrameShader";
const ShaderName WireFrameShaderNoDepth = "WireFrameShaderNoDepth";
const ShaderName IceShader = "IceShader";
const ShaderName WaterShader = "WaterShader";
const ShaderName AnimationObj = "AnimationObj";
const ShaderName ParticleShader = "ParticleShader";
const ShaderName SmokeShader = "SmokeShader";
const ShaderName ToonParticleShader = "ToonParticleShader";
const ShaderName SnowSparkleShader = "SnowSparkleShader";
const ShaderName LineShader = "LineShader";
const ShaderName LineShaderNoDepth = "LineShaderNoDepth";
const ShaderName SkyBoxShader = "SkyBoxShader";
const ShaderName CopyImageShader = "CopyShader";
const ShaderName GrayScaleShader = "GrayScaleShader";
const ShaderName GrayScaleSepiaToneShader = "GrayScaleSepiaToneShader";
const ShaderName OutLineShader = "OutLineShader";
const ShaderName LuminanceOutLineShader = "LuminanceOutLineShader";
const ShaderName SmoothingShader = "SmoothingShader";
const ShaderName GaussianFilterShader = "GaussianFilterShader";
const ShaderName VignettingShader = "VignettingShader";
const ShaderName RadialBlurShader = "RadialBlurShader";
const ShaderName DissolveShader = "DissolveShader";
const ShaderName RandomShader = "RandomShader";
const ShaderName MonochromeShader = "MonochromeShader";
const ShaderName MSDFShader = "MSDFShader";

inline const char* ShaderNameToString(const ShaderName& name)
{
	return name.c_str();
}

struct PipelineConfig {
	std::wstring vsPath;
	std::wstring psPath;
	std::vector<D3D12_INPUT_ELEMENT_DESC> inputElements;

	// Depth Stencil Default
	bool depthEnable = true;
	D3D12_DEPTH_WRITE_MASK depthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
	D3D12_COMPARISON_FUNC depthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

	// Rasterizer Default
	D3D12_CULL_MODE cullMode = D3D12_CULL_MODE_NONE;
	D3D12_FILL_MODE fillMode = D3D12_FILL_MODE_SOLID;

	// Primitive Topology Default
	D3D12_PRIMITIVE_TOPOLOGY_TYPE primitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
};

inline constexpr std::array<const char*, kBlendNum> kBlendModeNames = {
	"kBlendModeNone",
	"kBlendModeNormal",
	"kBlendModeAdd",
	"kBlendModeSubtract",
	"kBlendModeMultiply",
	"kBlendModeScreen",
};

inline const char* BlendModeToString(BlendMode mode)
{
	const size_t idx = static_cast<size_t>(mode);
	return (idx < kBlendModeNames.size()) ? kBlendModeNames[idx] : "UnknownBlendMode";
}

class BlendState
{
private:
	D3D12_BLEND_DESC blendDesc_{};

public:
	D3D12_BLEND_DESC CreateBlendDesc(BlendMode mode);
	D3D12_BLEND_DESC GetBlendDesc() { return blendDesc_; }
};

class DepthStencilState
{
private:
	D3D12_DEPTH_STENCIL_DESC depthStencilDesc_{};

public:
	void CreateDepthStencilState(const PipelineConfig& config);
	D3D12_DEPTH_STENCIL_DESC GetDepthStencilDesc() { return depthStencilDesc_; }
};

class InputLayout
{
private:
	std::vector<D3D12_INPUT_ELEMENT_DESC> inputElementDescs_;
	D3D12_INPUT_LAYOUT_DESC inputLayoutDesc_{};

public:
	void CreateInputLayout(const PipelineConfig& config);
	D3D12_INPUT_LAYOUT_DESC GetInputLayoutDesc() { return inputLayoutDesc_; }
};

class RasterizerState
{
private:
	D3D12_RASTERIZER_DESC rasterizerDesc_{};

public:
	void CreateRasterizerState(const PipelineConfig& config);
	D3D12_RASTERIZER_DESC GetRasterizerDesc() const { return rasterizerDesc_; };
};
