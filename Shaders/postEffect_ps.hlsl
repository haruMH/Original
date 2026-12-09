cbuffer PostEffectBuffer : register(b0) {
    int      Mode;
    float    Threshold;
    float    BlurIntensity;
    float    SlowMotionIntensity;
    float4   FlashColor;           // RGB: 色, A: 強度
    float    RadialBlurIntensity;  // 放射ブラー強度 (0.0〜1.0)
    float    ChromaticAberration;  // 色収差強度 (0.0〜1.0)
    float2   RadialBlurCenter;     // 放射ブラー中心UV
    float2   TexelSize;            // 実画面テクセルサイズ (1/width, 1/height)
    float2   PostDummy;            // 16バイト境界パディング
    float4   GradeParams;          // x: 彩度, y: コントラスト (空ごとのカラーグレード)
    float4   ShadowTint;           // 暗部の色味 RGB
    float4   HighlightTint;        // 明部の色味 RGB
    float4   AoParams;             // x: SSAO強度(0で無効), y: ニア, z: ファー, w: 半径(ワールド単位)
}

Texture2D    g_Texture1 : register(t0);
Texture2D    g_Texture2 : register(t1);
Texture2D<float> g_Depth : register(t2);
Texture2D<float> g_AoTex : register(t3);   // 半解像度SSAO結果
SamplerState g_Sampler  : register(s0);

// 深度バッファ値 → ビュー空間の線形距離
float LinearDepth(float d)
{
    return AoParams.y * AoParams.z / (AoParams.z - d * (AoParams.z - AoParams.y));
}

// 簡易SSAO: 周囲のより手前にある面が多いほど暗くする（隙間・足元・角が締まる）
float ComputeAO(float2 uv)
{
    uint w, h;
    g_Depth.GetDimensions(w, h);
    float zc = LinearDepth(g_Depth.Load(int3(uv * float2(w, h), 0)));
    if (zc > 120.0f) return 1.0f;   // 遠景・空は対象外

    // 画素ごとに回転させて縞を散らす
    float2 px = uv * float2(w, h);
    // 4x4 の規則的な回転パターン（合成側の4x4ぼかしで打ち消し合い、動いてもざらつかない）
    // px はフル解像度座標だが、AOは半解像度で描くので半解像度の画素番号で回す（奇数座標だけにならないように）
    uint2 q = uint2(px * 0.5f) & 3u;
    const float bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    float rot = (bayer[q.y * 4u + q.x] + 0.5f) / 16.0f * 6.2831853f;
    float2 aspect = float2((float)h / (float)w, 1.0f);
    float rUV = AoParams.w / zc * 0.87f;           // 半径のスクリーン上の大きさ(縦UV基準)
    rUV = min(rUV, 0.12f);

    float occ = 0.0f;
    [unroll]
    for (int i = 0; i < 8; ++i)
    {
        float a = rot + (float)i * 2.39996f;       // 黄金角で螺旋状に配置
        float r = sqrt(((float)i + 0.5f) / 8.0f);
        float2 off = float2(cos(a), sin(a)) * r * rUV * aspect;
        float2 suv = saturate(uv + off);
        float zs = LinearDepth(g_Depth.Load(int3(suv * float2(w, h), 0)));
        float diff = zc - zs;                       // 正: サンプルの方が手前
        float rangeCheck = saturate(1.0f - diff / (AoParams.w * 2.5f));
        occ += (diff > 0.04f * zc * 0.25f + 0.02f ? 1.0f : 0.0f) * rangeCheck;
    }
    float ao = 1.0f - (occ / 8.0f) * AoParams.x;
    // 遠いほど弱く
    return lerp(ao, 1.0f, smoothstep(40.0f, 110.0f, zc));
}

// 深度2階差分(ラプラシアン)による背景コミック/アニメ調アウトライン
// 平面(地面・壁)では2階差分がほぼ0になるため斜め視点でも面が黒ずまず、輪郭と角だけを抽出できる
float ComputeDepthOutline(float2 uv)
{
    if (AoParams.z <= AoParams.y) return 0.0f;
    uint w, h;
    g_Depth.GetDimensions(w, h);
    float2 px = uv * float2(w, h);
    int2 ipx = int2(px);
    int2 maxPx = int2((int)w - 1, (int)h - 1);

    float zc = LinearDepth(g_Depth.Load(int3(clamp(ipx, int2(0, 0), maxPx), 0)));
    if (zc > 160.0f) return 0.0f;

    int stepPx = 1;
    float zL = LinearDepth(g_Depth.Load(int3(clamp(ipx + int2(-stepPx, 0), int2(0, 0), maxPx), 0)));
    float zR = LinearDepth(g_Depth.Load(int3(clamp(ipx + int2( stepPx, 0), int2(0, 0), maxPx), 0)));
    float zU = LinearDepth(g_Depth.Load(int3(clamp(ipx + int2(0, -stepPx), int2(0, 0), maxPx), 0)));
    float zD = LinearDepth(g_Depth.Load(int3(clamp(ipx + int2(0,  stepPx), int2(0, 0), maxPx), 0)));

    float maxStep = max(max(zL, zR), max(zU, zD)) - zc;
    if (maxStep < 0.30f) return 0.0f;

    float lap = abs(zL + zR - 2.0f * zc) + abs(zU + zD - 2.0f * zc);
    float rel = lap / max(zc, 0.35f);
    float edge = smoothstep(0.06f, 0.18f, rel);

    float nearMask = smoothstep(1.8f, 3.6f, zc);
    float farMask  = 1.0f - smoothstep(55.0f, 135.0f, zc);
    return edge * nearMask * farMask * 0.78f;
}

// ACES Filmic トーンマッピング近似式 (Narkowicz 2015)
// Unreal Engine や映画業界の標準カーブで、白飛びを防ぎ豊かなハイライト・シャドウ階調を実現
float3 ACESFilm(float3 x)
{
    float a = 2.51f;
    float b = 0.03f;
    float c = 2.43f;
    float d = 0.59f;
    float e = 0.14f;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

// AMD FidelityFX CAS (Contrast Adaptive Sharpening) 空間的適応型シャープネス
// 局所コントラストに応じてリンギング（白縁）を防止しながら輪郭線とテクスチャを鮮明化
float3 ApplyCAS(Texture2D tex, SamplerState samp, float2 uv, float sharpness)
{
    float2 texel = TexelSize;

    float3 c = tex.Sample(samp, uv).rgb;
    float3 u = tex.Sample(samp, uv + float2( 0.0f, -texel.y)).rgb;
    float3 d = tex.Sample(samp, uv + float2( 0.0f,  texel.y)).rgb;
    float3 l = tex.Sample(samp, uv + float2(-texel.x,  0.0f)).rgb;
    float3 r = tex.Sample(samp, uv + float2( texel.x,  0.0f)).rgb;

    // 局所の最小輝度・最大輝度（RGB独立評価）
    float3 minColor = min(c, min(min(u, d), min(l, r)));
    float3 maxColor = max(c, max(max(u, d), max(l, r)));

    // コントラスト適応重み算出
    float3 amp = saturate(min(minColor, 2.0f - maxColor) / max(maxColor, 0.001f));
    float3 w = -sqrt(amp) * (sharpness * 0.22f);

    // フィルタリング合成
    float3 filtered = (c + (u + d + l + r) * w) / (1.0f + 4.0f * w);
    return saturate(filtered);
}

float4 main(float4 Position : SV_POSITION, float2 TexCoord : TEXCOORD) : SV_TARGET
{
    float4 color = float4(0, 0, 0, 1);

    if (Mode == 0)
    {
        // 1. 高輝度抽出パス
        color = g_Texture1.Sample(g_Sampler, TexCoord);
        float brightness = dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
        // ソフトニー: しきい値付近を滑らかに立ち上げる。ホタル防止で上限もかける
        float knee = smoothstep(Threshold, Threshold + 0.6f, brightness);
        color = float4(min(color.rgb, 2.5f) * knee, 1.0f);
    }
    else if (Mode == 1 || Mode == 2)
    {
        // 2 & 3. ガウシアンブラーパス
        // 縮小バッファの実テクセル幅 x 1.6 で広めににじませる（解像度非依存）
        float2 offset = ((Mode == 1) ? float2(TexelSize.x, 0) : float2(0, TexelSize.y)) * 1.6f;
        float weight[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
        
        color = g_Texture1.Sample(g_Sampler, TexCoord) * weight[0];
        for (int i = 1; i < 5; i++) {
            color += g_Texture1.Sample(g_Sampler, TexCoord + offset * i) * weight[i];
            color += g_Texture1.Sample(g_Sampler, TexCoord - offset * i) * weight[i];
        }
    }
    else if (Mode == 4)
    {
        // 5. SSAO パス（半解像度。結果は R チャンネルのみ）
        float ao = ComputeAO(TexCoord);
        color = float4(ao, ao, ao, 1.0f);
    }
    else if (Mode == 3)
    {
        // 4. 最終合成パス (色収差 + ラジアルブラー + CASシャープネス + ブルーム + ACES + ヴィネット)
        float2 uvOffset = TexCoord - 0.5f;

        // (a) シネマティック色収差（画面端および衝撃時のRGBプリズム分散）
        float caAmount = 0.0015f + ChromaticAberration * 0.012f;
        float2 caDir = uvOffset * caAmount;
        float rCol = g_Texture1.Sample(g_Sampler, TexCoord + caDir).r;
        float gCol = g_Texture1.Sample(g_Sampler, TexCoord).g;
        float bCol = g_Texture1.Sample(g_Sampler, TexCoord - caDir).b;
        float3 caBase = float3(rCol, gCol, bCol);

        // (b) CAS 適応型シャープネス（中心部・基本テクスチャを鮮明化）
        float casAmount = (PostDummy.x > 0.001f) ? PostDummy.x : 0.60f;
        float3 sharpBase = ApplyCAS(g_Texture1, g_Sampler, TexCoord, casAmount);
        float3 finalBase = lerp(sharpBase, caBase, saturate(length(uvOffset) * 1.5f + ChromaticAberration * 2.0f));

        // (c) アクション連動ラジアルブラー（ダッシュ・スピン・投擲時の放射速度線）
        if (RadialBlurIntensity > 0.01f)
        {
            float2 blurVec = (TexCoord - RadialBlurCenter) * RadialBlurIntensity * 0.06f;
            float3 blurAccum = finalBase;
            [unroll]
            for (int s = 1; s <= 5; ++s) {
                blurAccum += g_Texture1.Sample(g_Sampler, TexCoord - blurVec * (float)s).rgb;
            }
            finalBase = blurAccum / 6.0f;
        }

        // (d) SSAO（隙間・接地部を暗く。空は対象外）
        if (AoParams.x > 0.001f)
        {
            // 半解像度AOを4タップ(実質4x4)でぼかしながら拡大。回転ノイズを均して画面固定の模様を消す
            float2 aoOff = TexelSize * 2.0f;
            float aoSum = g_AoTex.Sample(g_Sampler, TexCoord + float2( aoOff.x,  aoOff.y))
                        + g_AoTex.Sample(g_Sampler, TexCoord + float2(-aoOff.x,  aoOff.y))
                        + g_AoTex.Sample(g_Sampler, TexCoord + float2( aoOff.x, -aoOff.y))
                        + g_AoTex.Sample(g_Sampler, TexCoord + float2(-aoOff.x, -aoOff.y));
            finalBase *= aoSum * 0.25f;
        }

        // (e) 背景コミック／アニメ調アウトライン（高輝度発光HUD・エフェクト上は保護）
        float outlineEdge = ComputeDepthOutline(TexCoord);
        if (outlineEdge > 0.001f)
        {
            float baseLuma = dot(finalBase, float3(0.2126f, 0.7152f, 0.0722f));
            float hudProtect = saturate(1.30f - baseLuma);
            finalBase = lerp(finalBase, float3(0.06f, 0.05f, 0.10f), outlineEdge * hudProtect);
        }

        float4 bloomColor = g_Texture2.Sample(g_Sampler, TexCoord);
        color = float4(finalBase, 1.0f) + bloomColor * BlurIntensity;

        // スローモーション時のカラー補正（彩度を落とし、青みを加える）
        if (SlowMotionIntensity > 0.0)
        {
            float gray = dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
            float3 slowColor = float3(gray * 0.6, gray * 0.75, gray * 1.3); // 青みがかったシネマティックモノクロ
            color.rgb = lerp(color.rgb, slowColor, SlowMotionIntensity);
        }

        // 画面フラッシュ / 調色エフェクト
        if (FlashColor.a > 0.0)
        {
            color.rgb = lerp(color.rgb, FlashColor.rgb, FlashColor.a);
        }

        // ACES Filmic トーンマッピング（シネマティックな明暗カーブ）
        color.rgb = ACESFilm(color.rgb);

        // カラーグレード（彩度・コントラスト・暗部/明部の色味。空の種類に連動）
        float gl = dot(color.rgb, float3(0.2126f, 0.7152f, 0.0722f));
        color.rgb = lerp(float3(gl, gl, gl), color.rgb, GradeParams.x);
        color.rgb = saturate((color.rgb - 0.5f) * GradeParams.y + 0.5f);
        color.rgb *= lerp(ShadowTint.rgb, HighlightTint.rgb, saturate(gl * 1.5f));

        // シネマティック・ヴィネット（画面周辺のわずかな減光による重厚感と視線誘導）
        float distSq = dot(uvOffset, uvOffset);
        float vignette = saturate(1.0f - distSq * 0.40f);
        color.rgb *= vignette;
    }

    return color;
}
