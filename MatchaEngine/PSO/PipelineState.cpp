#include "PipelineState.h"

// ---------------------------------------------------------
// BlendState
// ---------------------------------------------------------

namespace {
struct BlendModeConfig {
    BOOL blendEnable;
    D3D12_BLEND srcBlend;
    D3D12_BLEND destBlend;
    D3D12_BLEND_OP blendOp;
    D3D12_BLEND srcBlendAlpha;
    D3D12_BLEND destBlendAlpha;
    D3D12_BLEND_OP blendOpAlpha;
};

constexpr std::array<BlendModeConfig, kBlendNum> kBlendModeConfigs = {{
    // kBlendModeNone: 不透明
    { FALSE, D3D12_BLEND_ONE,        D3D12_BLEND_ZERO,          D3D12_BLEND_OP_ADD,          D3D12_BLEND_ONE,        D3D12_BLEND_ZERO,          D3D12_BLEND_OP_ADD },
    // kBlendModeNormal: 通常アルファブレンド
    { TRUE,  D3D12_BLEND_SRC_ALPHA,  D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD,          D3D12_BLEND_ONE,        D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD },
    // kBlendModeAdd: 加算
    { TRUE,  D3D12_BLEND_SRC_ALPHA,  D3D12_BLEND_ONE,           D3D12_BLEND_OP_ADD,          D3D12_BLEND_ONE,        D3D12_BLEND_ONE,           D3D12_BLEND_OP_ADD },
    // kBlendModeSubtract: 減算
    { TRUE,  D3D12_BLEND_SRC_ALPHA,  D3D12_BLEND_ONE,           D3D12_BLEND_OP_REV_SUBTRACT, D3D12_BLEND_ONE,        D3D12_BLEND_ONE,           D3D12_BLEND_OP_ADD },
    // kBlendModeMultiply: 乗算
    { TRUE,  D3D12_BLEND_DEST_COLOR, D3D12_BLEND_ZERO,          D3D12_BLEND_OP_ADD,          D3D12_BLEND_DEST_ALPHA, D3D12_BLEND_ZERO,          D3D12_BLEND_OP_ADD },
    // kBlendModeScreen: スクリーン
    { TRUE,  D3D12_BLEND_ONE,        D3D12_BLEND_INV_SRC_COLOR, D3D12_BLEND_OP_ADD,          D3D12_BLEND_ONE,        D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD },
}};
} // namespace

D3D12_BLEND_DESC BlendState::CreateBlendDesc(BlendMode mode) {
    blendDesc_.AlphaToCoverageEnable = FALSE;
    blendDesc_.IndependentBlendEnable = FALSE;

    auto& rt = blendDesc_.RenderTarget[0];
    rt.LogicOpEnable = FALSE;
    rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    const size_t idx = static_cast<size_t>(mode);
    if (idx < kBlendModeConfigs.size()) {
        const auto& cfg = kBlendModeConfigs[idx];
        rt.BlendEnable = cfg.blendEnable;
        rt.SrcBlend = cfg.srcBlend;
        rt.DestBlend = cfg.destBlend;
        rt.BlendOp = cfg.blendOp;
        rt.SrcBlendAlpha = cfg.srcBlendAlpha;
        rt.DestBlendAlpha = cfg.destBlendAlpha;
        rt.BlendOpAlpha = cfg.blendOpAlpha;
    }

    return blendDesc_;
}

// ---------------------------------------------------------
// DepthStencilState
// ---------------------------------------------------------

void DepthStencilState::CreateDepthStencilState(const PipelineConfig& config)
{
	depthStencilDesc_.DepthEnable = config.depthEnable;
	depthStencilDesc_.DepthWriteMask = config.depthWriteMask;
	depthStencilDesc_.DepthFunc = config.depthFunc;
}

// ---------------------------------------------------------
// InputLayout
// ---------------------------------------------------------

void InputLayout::CreateInputLayout(const PipelineConfig& config)
{
	inputElementDescs_ = config.inputElements;
	if (inputElementDescs_.empty()) {
		inputLayoutDesc_.pInputElementDescs = nullptr;
		inputLayoutDesc_.NumElements = 0;
	} else {
		inputLayoutDesc_.pInputElementDescs = inputElementDescs_.data();
		inputLayoutDesc_.NumElements = static_cast<UINT>(inputElementDescs_.size());
	}
}

// ---------------------------------------------------------
// RasterizerState
// ---------------------------------------------------------

void RasterizerState::CreateRasterizerState(const PipelineConfig& config)
{
	rasterizerDesc_.FillMode = config.fillMode;
	rasterizerDesc_.CullMode = config.cullMode;
	rasterizerDesc_.FrontCounterClockwise = FALSE;
	rasterizerDesc_.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
	rasterizerDesc_.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
	rasterizerDesc_.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
	rasterizerDesc_.DepthClipEnable = TRUE;
	rasterizerDesc_.MultisampleEnable = FALSE;
	rasterizerDesc_.AntialiasedLineEnable = FALSE;
	rasterizerDesc_.ForcedSampleCount = 0;
	rasterizerDesc_.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
}
