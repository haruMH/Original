#pragma once
#include <functional>
#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include "hair_sway.h"

// =================================================================
// スキンメッシュ(骨アニメーション)モデル
// =================================================================
// glTF/GLB(スキン1つ)を読み、ボーンの行列で頂点を動かして描く。アニメーションは名前の一部で選んで再生し、切り替え時は補間する。
// 座標は右手系の glTF を、このエンジンの左手系へ読み込み時に変換する(Z反転)。変換後のモデルは -Z 向き(glTFの正面は +Z)。
class SkinnedModel
{
public:
    SkinnedModel() = default;
    ~SkinnedModel();
    SkinnedModel(const SkinnedModel&) = delete;
    SkinnedModel& operator=(const SkinnedModel&) = delete;

    bool Load(const std::string& path);      // 失敗なら false(何も保持しない)
    // 当たり判定用に、Load の前に有効にすると三角形の頂点(モデル座標)を残す。スキン無しのモデル向け
    void KeepTriangles() { m_KeepTriangles = true; }
    // 頂点の位置を作り替える(Load の前に設定する)。引数は モデル座標の位置 / モデルの下端 / モデルの高さ。
    // 全体の大きさの基準(GetBindHeight)は作り替える前の形のまま
    using VertexEdit = std::function<void(DirectX::XMFLOAT3&, float, float)>;
    void SetVertexEdit(VertexEdit edit) { m_VertexEdit = std::move(edit); }
    const std::vector<DirectX::XMFLOAT3>& GetTriangles() const { return m_Triangles; }
    // 別ファイルのアニメーションを足す(同じ骨の名前を持つ glTF/GLB。KayKit のようにモデルとアニメが別ファイルの素材用)
    bool LoadAnimations(const std::string& path);
    void Release();
    bool IsLoaded() const { return m_Loaded; }

    // アニメーション: keyword を名前に含む最初のクリップの番号(大文字小文字は区別しない)。無ければ -1
    int FindClip(const char* keyword) const;
    int GetClipCount() const { return (int)m_Clips.size(); }
    const std::string& GetClipName(int i) const { return m_Clips[i].name; }

    void Play(int clip, bool loop = true, float fadeSec = 0.2f, float speed = 1.0f, float startTime = 0.0f);   // startTime: 再生を始める位置[秒]
    int  GetCurrentClip() const { return m_Cur; }
    float GetTime() const { return m_Time; }        // 再生位置[秒]
    float GetClipDuration(int i) const { return (i >= 0 && i < (int)m_Clips.size()) ? m_Clips[i].duration : 0.0f; }
    void SetHoldTime(float t) { m_HoldTime = t; }   // 0以上なら、再生位置がこの秒数を超えないよう止める(-1で解除)
    bool IsFinished() const { return !m_Loop && m_Cur >= 0 && m_Time >= m_Clips[m_Cur].duration; }
    void Update(float dt);                   // 時間を進めてボーン行列を更新する
    void ResetPlayback();                    // 再生と姿勢の状態を、読み込んだ直後に戻す

    // 髪の揺れ(スプリングボーン): "hair_<束>_<段>" という名前のノードがあれば自動で動く。world はモデル空間→ワールド(毎フレーム Update の前に渡す)
    void SetHairWorld(const DirectX::XMMATRIX& world) { DirectX::XMStoreFloat4x4(&m_HairWorld, world); m_HairWorldSet = true; }
    bool HasHairSway() const { return !m_Hair.Empty(); }

    // 立っている姿勢(バインドポーズ)の高さ[m]
    float GetBindHeight() const { return m_MaxY - m_MinY; }
    float GetBindCenterY() const { return (m_MaxY + m_MinY) * 0.5f; }

    // 残像用: いまのボーン行列を控え、後から半透明の発光色で描く
    void CaptureBones(std::vector<DirectX::XMFLOAT4X4>& out) const { out = m_Bones; }
    void DrawGhost(const DirectX::XMMATRIX& world, const std::vector<DirectX::XMFLOAT4X4>& bones, const DirectX::XMFLOAT3& emission, float alpha);

    // アタッチ用: ノード名検索とモデル空間でのグローバル行列取得
    int FindNode(const char* keyword) const;
    // 静止姿勢のローカル回転(左手系変換後)。腰の静止回転が単位かどうか(骨の向きの規約)を調べるのに使う
    DirectX::XMFLOAT4 GetNodeRestRotation(int nodeIdx) const { return (nodeIdx >= 0 && nodeIdx < (int)m_Rest.r.size()) ? m_Rest.r[nodeIdx] : DirectX::XMFLOAT4(0, 0, 0, 1); }
    DirectX::XMMATRIX GetNodeMatrix(int nodeIdx) const;

    // プロシージャルポーズ用: ボーンへのローカル回転(ラジアン)・移動オフセット
    void SetProceduralModelYaw(float yawRad) { m_ProcModelYaw = yawRad; }
    void ClearProceduralOffsets();
    void SetNodeRotationOffset(int nodeIdx, const DirectX::XMFLOAT3& eulerRad);
    void SetNodeTranslationOffset(int nodeIdx, const DirectX::XMFLOAT3& offset);
    void SetNodeOverrideClip(int nodeIdx, bool enable);
    // クリップの効き具合(0=バインド姿勢 1=クリップ通り)。走りの歩幅や上半身の揺れを抑えるのに使う
    void SetNodeClipWeight(int nodeIdx, float weight);

    // 2ボーンIK（腕）: 目標は「胸フレーム」(原点=両肩の中点, X=右 Y=上 Z=前, 単位=肩幅)で指定する
    void SetIKFrame(int hipsNode, int leftArmNode, int rightArmNode);
    void SetArmIK(int slot, int upperNode, int lowerNode, int endNode,
                  const DirectX::XMFLOAT3& target, const DirectX::XMFLOAT3& poleDir, float weight);
    // 両手の握り: 指の付け根の並び(小指→人差し指)を、右拳→左拳の軸へ向ける。腕IKのslot0=右 slot1=左が前提
    // 指ボーンは { 人差し指1, 人差し指3, 小指1, 小指3 } の順
    // 腰の移動と回転を脚に伝えない: 足を shift のぶん戻し、腰を中心に undoTurn(四元数)だけ回し戻して、膝の曲がりで合わせる。
    // 向きは SetNodeTranslationOffset と同じ
    void SetLegPin(int slot, int upperNode, int lowerNode, int footNode, const DirectX::XMFLOAT3& shift, const DirectX::XMFLOAT4& undoTurn);
    void SetGripAlign(const int (&rightFingers)[4], const int (&leftFingers)[4], float weight);
    // 腕IKの目標(手首)をモデル空間で返す。効いていなければ false
    bool GetArmTarget(int slot, DirectX::XMFLOAT3& hand) const;

    // pass: 0=通常 1=シャドウ 2=アウトライン。world はモデルの足元を原点とした行列
    void Draw(const DirectX::XMMATRIX& world, int pass, float outlineWidth = 0.02f);
    // 通常パス用のピクセルシェーダーを差し替える（例: "player_ps.cso"）
    bool SetCustomPixelShader(const char* csoFilename);
    // 輪郭線のピクセルシェーダーを差し替える(指定しなければ共通の黒)
    bool SetCustomOutlineShader(const char* csoFilename);
    // 頂点シェーダーを差し替える(入力は skinned_vs.hlsl と同じにする)
    bool SetCustomVertexShader(const char* csoFilename);
    // 差し替えた頂点シェーダーへ渡す曲げ量(BoneBuffer の Params.yzw)
    void SetBend(const DirectX::XMFLOAT3& bend) { m_Bend = bend; }
    // 髪の色替えを使う。mask は白い所が髪の画像。読めなければ何もしない
    bool SetHairMask(const char* maskPath);
    void SetHairColor(const DirectX::XMFLOAT4& color) { m_HairColor = color; }   // a=0 で元の色
    // 静止姿勢から今の姿勢へ移す行列(モデル座標)。骨にアクセサリーを付けるのに使う
    DirectX::XMMATRIX GetSkinMatrix(int nodeIdx) const;
    // 差し替えたシェーダーへ渡す値(通常パスの Material.Dummy に入る)。標準シェーダーのままなら 0 にしておく
    void SetShaderParam(float value) { m_ShaderParam = value; }

private:
    struct Pose {
        std::vector<DirectX::XMFLOAT3> t;
        std::vector<DirectX::XMFLOAT4> r;
        std::vector<DirectX::XMFLOAT3> s;
    };
    struct Node { int parent = -1; };
    struct Channel {
        int node = -1;
        int path = 0;                         // 0=移動 1=回転 2=拡大
        int comps = 3;
        bool step = false;
        std::vector<float> times;
        std::vector<float> values;            // times.size() * comps
    };
    struct Clip {
        std::string name;
        float duration = 0.0f;
        std::vector<Channel> channels;
    };
    struct Prim {
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb;
        Microsoft::WRL::ComPtr<ID3D11Buffer> ib;
        UINT indexCount = 0;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> tex;
    };

    void AppendClips(const struct cgltf_data* data, bool byName);
    void SamplePose(int clip, float time, Pose& out) const;
    void BuildBones(const Pose& pose);
    void ApplyArmIK(std::vector<DirectX::XMMATRIX>& global) const;
    void ApplyGripAlign(std::vector<DirectX::XMMATRIX>& global) const;
    void ApplyLegPin(std::vector<DirectX::XMMATRIX>& global, const Pose& pose, DirectX::CXMMATRIX toChar, DirectX::CXMMATRIX fromChar) const;
    void RotateSubtree(std::vector<DirectX::XMMATRIX>& global, int root, DirectX::FXMVECTOR pivot,
                       DirectX::FXMVECTOR from, DirectX::FXMVECTOR to, float weight = 1.0f) const;

    struct ArmIK {
        int upper = -1, lower = -1, end = -1;
        DirectX::XMFLOAT3 target = DirectX::XMFLOAT3(0.0f, 0.0f, 0.0f);
        DirectX::XMFLOAT3 pole   = DirectX::XMFLOAT3(0.0f, 0.0f, 0.0f);
        float weight = 0.0f;
    };
    ArmIK m_ArmIK[2];
    struct LegPin {
        int upper = -1, lower = -1, foot = -1;
        DirectX::XMFLOAT3 shift{ 0.0f, 0.0f, 0.0f };
        DirectX::XMFLOAT4 undoTurn{ 0.0f, 0.0f, 0.0f, 1.0f };
    };
    LegPin m_LegPin[2];
    int   m_IKHips = -1, m_IKLArm = -1, m_IKRArm = -1;
    int   m_GripNodes[2][4] = { { -1, -1, -1, -1 }, { -1, -1, -1, -1 } };   // [0]=右手 [1]=左手
    float m_GripWeight = 0.0f;

    bool m_Loaded = false;
    std::vector<Node>   m_Nodes;
    std::vector<std::string> m_NodeNames;      // 別ファイルのアニメを骨の名前で結び付けるため
    std::vector<int>    m_Order;              // 親が先になる並び
    Pose                m_Rest;
    std::vector<int>    m_JointNode;          // ジョイント番号 → ノード番号
    std::vector<DirectX::XMFLOAT4X4> m_InvBind;
    int                 m_MeshNode = -1;
    std::vector<Clip>   m_Clips;
    std::vector<Prim>   m_Prims;
    std::vector<DirectX::XMFLOAT3> m_Triangles;
    bool                m_KeepTriangles = false;
    VertexEdit          m_VertexEdit;
    float m_MinY = 0.0f, m_MaxY = 1.0f;

    // 再生状態
    int   m_Cur = -1, m_Prev = -1;
    float m_Time = 0.0f, m_PrevTime = 0.0f;
    float m_Speed = 1.0f;
    bool  m_Loop = true;
    float m_HoldTime = -1.0f;
    float m_FadeLeft = 0.0f, m_FadeTotal = 0.0f;
    float m_PrevSpeed = 1.0f;     // 切り替え元クリップの再生速度
    bool  m_FadeFromPose = false; // 切り替え途中で再び切り替えたときは、m_FadeFrom からつなぐ
    Pose  m_LastPose, m_FadeFrom;

    // ボーン行列(転置済み。HLSL にそのまま送る)
    static const int MAX_BONES = 160;   // 髪ボーン(hair_*)入りのモデルは155本ほど使う
    std::vector<DirectX::XMFLOAT4X4> m_Bones;
    std::vector<DirectX::XMFLOAT4X4> m_NodeGlobals;

    // 髪の揺れ
    HairSway m_Hair;
    DirectX::XMFLOAT4X4 m_HairWorld{};
    bool m_HairWorldSet = false;

    // プロシージャルオフセット
    std::vector<DirectX::XMFLOAT3> m_ProcRot;
    std::vector<DirectX::XMFLOAT3> m_ProcTrans;
    std::vector<float> m_ClipWeight;
    float m_ProcModelYaw = 0.0f;
    bool m_HasProcOffsets = false;

    // GPU
    ID3D11VertexShader* m_VS = nullptr;
    ID3D11PixelShader*  m_PS = nullptr;
    ID3D11PixelShader*  m_GhostPS = nullptr;
    ID3D11PixelShader*  m_OutlinePS = nullptr;
    float               m_ShaderParam = 0.0f;
    DirectX::XMFLOAT3   m_Bend = { 0.0f, 0.0f, 0.0f };
    ID3D11InputLayout*  m_IL = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_BoneCB;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_HairMask;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_HairCB;
    DirectX::XMFLOAT4 m_HairColor = { 0.0f, 0.0f, 0.0f, 0.0f };
};
