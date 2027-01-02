#pragma once
#include "fx/effect_types.h"
#include "fx/shader_library.h"

// =================================================================
// エフェクトの登録・再生・描画
// =================================================================
// デバイスとカメラ行列は外から受け取る。ゲームとエディタの両方から使う。
//
// 使う定数バッファの番号は VS b8 と PS b9 だけ(ゲームの Renderer が使う b0〜b7 には触らない)。
// 変更した描画ステートは Draw の最後に元へ戻す。
namespace fx {

using Handle = unsigned;   // 0 = 無効

struct DrawStats {
    int drawCalls = 0;
    int instances = 0;
    int dropped   = 0;   // 上限を超えて描けなかったレイヤーの数
};

class EffectSystem {
public:
    bool Init(ID3D11Device* device, ID3D11DeviceContext* context, const std::string& shaderDir);
    void Uninit();

    // エフェクトを登録する。同じ名前なら置き換える(再生中のものも新しい内容になる)。
    // シェーダーが見つからないときは登録せず false
    bool Register(const EffectDef& def);
    const EffectDef* Find(const char* name) const;

    // シェーダーを実行中に差し替える。name は拡張子なし(VERTEX_SHADER も可)。
    // 失敗したら false を返し、前のシェーダーで描き続ける
    static constexpr const char* VERTEX_SHADER = "fx_billboard_vs";
    bool ReplaceShader(const std::string& name, const std::vector<unsigned char>& code);
    bool ReloadShader(const std::string& name);   // .cso を読み直して差し替える

    Handle Play(const char* name, const PlayParams& params);
    void   Stop(Handle handle);
    bool   IsPlaying(Handle handle) const;
    void   SetTime(Handle handle, float time);   // 指定した時刻へ移動する
    void   Clear();                              // 再生中のものを全部止める

    void Update(float dt);
    // viewProj の計算に使う行列は転置前のもの
    void Draw(Stage stage, DirectX::FXMMATRIX view, DirectX::CXMMATRIX proj);

    const DrawStats& GetStats() const { return m_Stats; }   // 直前の Draw の結果
    ShaderLibrary&   GetShaders()     { return m_Shaders; }

private:
    static const int MAX_PLAYBACKS = 64;
    static const int MAX_INSTANCES = 2048;
    static const int MAX_BATCHES   = 64;

    struct Playback {
        Handle     handle = 0;       // 0 = 空き
        int        effect = -1;
        float      time   = 0.0f;
        unsigned   seed   = 0;
        PlayParams params;
    };
    // 1回の DrawInstanced で描くまとまり
    struct Batch {
        const LayerDef*      layer;
        const ElementShader* shader;
        int                  first;
        int                  count;
    };

    bool SetVertexShader(const std::vector<unsigned char>& code);
    int  BuildBatches(Stage stage);
    void DrawBatches(int batchCount);
    void WriteParams(const Batch& batch);

    ShaderLibrary                                 m_Shaders;
    Microsoft::WRL::ComPtr<ID3D11Device>            m_Device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext>     m_Context;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>      m_VS;
    Microsoft::WRL::ComPtr<ID3D11InputLayout>       m_Layout;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_InstanceBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_FrameBuffer;    // VS b8
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_ParamBuffer;    // PS b9
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_BlendAlpha;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_BlendAdditive;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_DepthOff;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_DepthTest;      // テストのみ。書き込みはしない
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_NoCull;

    std::vector<EffectDef> m_Effects;
    std::vector<Instance>  m_Instances;     // Init で MAX_INSTANCES 分を確保し、以後は増やさない
    Batch                  m_Batches[MAX_BATCHES] = {};
    Playback               m_Playbacks[MAX_PLAYBACKS];
    Handle                 m_NextHandle  = 1;
    unsigned               m_SeedCounter = 1;
    DrawStats              m_Stats;
};

} // namespace fx
