#include "SwapChain.h"
#include <cassert>



void SwapChain::CreateSwapChain(IDXGIFactory7* DxgiFactory, ID3D12CommandQueue* CommandQueue, HWND Hwnd, int kClientWidth, int kClientHeight)
{
	swapChainDesc_.Width = kClientWidth;//画面の幅。ウィンドウのクライアント領域を同じものにしておく
	swapChainDesc_.Height = kClientHeight;//画面の高さ。ウィンドウのクライアント領域を同じものにしておく
	swapChainDesc_.Format = DXGI_FORMAT_R8G8B8A8_UNORM;//色の形式
	swapChainDesc_.SampleDesc.Count = 1;//マルチサンプルしない
	swapChainDesc_.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;//描画ターゲットとして利用する
	swapChainDesc_.BufferCount = 2;//ダブルバッファ
	swapChainDesc_.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;//モニタにうつしたら、中身を破棄
	//コマンドキュー、ウィンドウハンドル、設定を渡して生成する

	hr_ = DxgiFactory->CreateSwapChainForHwnd(CommandQueue, Hwnd, &swapChainDesc_,
		nullptr, nullptr, reinterpret_cast<IDXGISwapChain1**>(swapChain_.GetAddressOf()));
	assert(SUCCEEDED(hr_));

	//SwapChainからResourceを引っ張ってくる//

	hr_ = swapChain_->GetBuffer(0, IID_PPV_ARGS(&swapChainResources_[0]));
	//うまく起動できなければ起動できない
	assert(SUCCEEDED(hr_));
	hr_ = swapChain_->GetBuffer(1, IID_PPV_ARGS(&swapChainResources_[1]));
	assert(SUCCEEDED(hr_));
}

void SwapChain::ChangeScreen(int kClientWidth, int kClientHeight, bool windowMode) {

	if (kClientWidth == 0 || kClientHeight == 0) {
		// ウィンドウが最小化された場合は何もしない
		return;
	}

	for (int i = 0; i < swapChainResources_.size(); i++) {
		swapChainResources_[i].Reset();
	}

	(void)windowMode;
	HRESULT hr = swapChain_.Get()->ResizeBuffers(2, kClientWidth, kClientHeight, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
	assert(SUCCEEDED(hr));

	for (UINT i = 0; i < swapChainResources_.size(); i++) {
		hr_ = swapChain_->GetBuffer(i, IID_PPV_ARGS(&swapChainResources_[i]));
		assert(SUCCEEDED(hr_));
	}

}

