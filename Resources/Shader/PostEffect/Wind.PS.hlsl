#include "PostEffect.hlsli"

Texture2D<float32_t4> gTexture : register(t0);
sampler gSampler : register(s0);

ConstantBuffer<PostEffectData> gPostEffect : register(b0);

// 疑似乱数ハッシュ
float hash(float n) {
    return frac(sin(n) * 43758.5453123);
}

float hash2(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

// 1D ノイズ
float noise1D(float x) {
    float i = floor(x);
    float f = frac(x);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(hash(i), hash(i + 1.0), f);
}

PixelShaderOutput main(VertexShaderOutput input)
{
    PixelShaderOutput output;
    float2 uv = input.texcoord;
    
    // 強度がほぼゼロなら元画像をそのまま出力
    if (gPostEffect.ratio <= 0.001f) {
        output.color = gTexture.Sample(gSampler, uv);
        return output;
    }
    
    float ratio = saturate(gPostEffect.ratio);
    float time = gPostEffect.time;
    
    // 画面中心 (プレイヤーの正面消失点付近: 画面中央、高さはやや中央〜下寄り)
    float2 center = float2(0.5f, 0.52f);
    
    // アスペクト比補正 (16:9)
    float2 aspectVec = float2(16.0f / 9.0f, 1.0f);
    float2 dir = (uv - center) * aspectVec;
    float dist = length(dir);
    
    // 正規化された放射方向 (UV空間)
    float2 normDir = (dist > 0.0001f) ? (uv - center) / dist : float2(0.0f, 0.0f);
    
    // 角度 (0〜2π)
    float angle = atan2(dir.y, dir.x);
    if (angle < 0.0) angle += 6.28318530718;
    
    // 中心部のマスク（プレイヤーや前方の障害物が視認できるように中心は抜く）
    // dist は中心で0.0, 左右端で約0.88, 四隅で約1.0
    float centerMask = smoothstep(0.20f, 0.70f, dist);
    
    // -------------------------------------------------------------
    // 1. 放射状スピードライン（風の筋）の生成
    // -------------------------------------------------------------
    // 角度を細かく分割してストリークIDを作成
    float lineDensityScale = (gPostEffect.value1 > 0.0f) ? gPostEffect.value1 : 1.0f;
    float lineCount = 140.0f * lineDensityScale;
    float angleIndex = angle * (lineCount / 6.28318530718);
    float lineId = floor(angleIndex);
    float lineFrac = frac(angleIndex) - 0.5f; // -0.5 〜 0.5
    
    // 各ライン固有のランダム値
    float r1 = hash(lineId * 17.13f + 1.0f);
    float r2 = hash(lineId * 31.41f + 5.0f);
    float r3 = hash(lineId * 47.93f + 9.0f);
    
    // ラインが存在するかどうかの確率（間引きで自然な粗密を作る）
    float linePresence = step(0.30f, r1); // 約70%のラインがアクティブ
    
    // ラインの移動速度（C++側でスクロール速度に応じて time の進行速度がスケールされる）
    // 60fpsで最大倍率（~3.8x）時にもストロボ逆走（Δphase >= 0.5）が起きないレンジに設定
    float speed = 4.0f + r2 * 3.5f;
    float linePhase = frac(time * speed + r3);
    
    // ラインの長さ・位置（放射方向に高速移動）
    float lineLength = 0.22f + r1 * 0.30f;
    float lineCenterDist = lerp(0.95f, 0.22f, linePhase);
    float radialDistToLine = abs(dist - lineCenterDist);
    float radialAlpha = smoothstep(lineLength, 0.0f, radialDistToLine);
    
    // ラインの太さ・シャープさ
    float lineWidth = 0.07f + 0.10f * (1.0f - dist * 0.5f);
    float crossAlpha = smoothstep(lineWidth, 0.0f, abs(lineFrac));
    
    // 風の筋の合成
    float windLine = linePresence * radialAlpha * crossAlpha * centerMask;
    
    // 柔らかい空気の流れ（高周波ノイズの放射状フロー）
    float softAngle = angle * 28.0f;
    float softFlow = noise1D(softAngle + time * 18.0f) * noise1D(dist * 12.0f - time * 28.0f);
    float softWind = softFlow * smoothstep(0.32f, 0.85f, dist) * 0.35f;
    
    float totalWind = saturate(windLine * 1.6f + softWind) * ratio;
    
    // -------------------------------------------------------------
    // 2. ラジアルブラー & 空気歪み (Radial Blur & Distortion)
    // -------------------------------------------------------------
    float blurStrengthScale = (gPostEffect.value2 > 0.0f) ? gPostEffect.value2 : 1.0f;
    float blurIntensity = (0.022f * blurStrengthScale) * ratio * centerMask;
    
    // 風の筋があるところは空気の揺らぎ・歪み（ディストーション）が乗る
    float distortion = totalWind * 0.012f;
    
    // サンプリング（色収差付きラジアルブラー）
    const int kNumSamples = 6;
    float4 accumColor = float4(0.0f, 0.0f, 0.0f, 0.0f);
    
    float2 blurStep = normDir * (blurIntensity + distortion) / float(kNumSamples);
    
    for (int i = 0; i < kNumSamples; ++i) {
        float fi = float(i);
        float2 offsetUV = uv - blurStep * fi;
        
        // 色収差 (RGBでわずかにサンプリング位置をずらして速度感を出す)
        float2 rUV = offsetUV - blurStep * 0.35f;
        float2 bUV = offsetUV + blurStep * 0.35f;
        
        float rCol = gTexture.Sample(gSampler, rUV).r;
        float gCol = gTexture.Sample(gSampler, offsetUV).g;
        float bCol = gTexture.Sample(gSampler, bUV).b;
        
        accumColor += float4(rCol, gCol, bCol, 1.0f);
    }
    accumColor /= float(kNumSamples);
    
    // -------------------------------------------------------------
    // 3. 風のライン発光・加算ブレンド
    // -------------------------------------------------------------
    // 風の光色（デフォルトは淡い白〜シアンブルー）
    float3 windColor = (gPostEffect.color[0] > 0.0f || gPostEffect.color[1] > 0.0f || gPostEffect.color[2] > 0.0f)
                       ? float3(gPostEffect.color[0], gPostEffect.color[1], gPostEffect.color[2])
                       : float3(0.92f, 0.96f, 1.0f);
                       
    // 風の筋を発光色として加算
    float3 finalColor = accumColor.rgb + windColor * (totalWind * 0.8f);
    
    // 画面四隅のわずかな周辺減衰（トンネル効果で視線を中心へ誘導）
    float cornerDarken = 1.0f - smoothstep(0.65f, 1.15f, dist) * (0.22f * ratio);
    finalColor *= cornerDarken;
    
    output.color = float4(finalColor, 1.0f);
    return output;
}
