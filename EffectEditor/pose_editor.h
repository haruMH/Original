#pragma once
#include "player_hat.h"
#include "player_pose.h"
#include "preview_scene.h"
#include <string>
#include <vector>

// =================================================================
// プレイヤーの姿勢の編集
// =================================================================
// ゲームと同じモデルと姿勢計算(PlayerPose)を動かし、数値を変えながら見る。
// 姿勢は前のフレームから少しずつ目標へ近づくので、時刻だけからは求められない。
// 停止中に値を変えたときは、動きの最初から今のコマまで計算し直す。
class PoseEditor {
public:
    static constexpr float TIMELINE_HEIGHT = 104.0f;

    bool Init(ID3D11Device* device, ID3D11DeviceContext* ctx, float uiScale);
    ~PoseEditor();

    void Update(float dt, PreviewScene& scene, const D3D11_VIEWPORT& view);   // 時間を進めて画面を作る
    void Draw(const PreviewScene& scene, float aspect);
    void HandleShortcuts();
    void ResetCamera(PreviewScene& scene);

    bool Save();
    bool IsDirty() const;
    bool CanStep(int step) const { const int i = m_HistoryPos + step; return i >= 0 && i < (int)m_History.size(); }
    void StepHistory(int step);
    const std::string& Status() const { return m_Status; }

    static int MotionCount();
    static const char* MotionName(int motion);
    void SelectMotion(int motion);
    void Seek(int frame);            // 最初から計算し直して、このコマの姿勢にする
    bool IsDragging() const { return m_DragAxis >= 0; }
    // 点を矢印の向き(0〜2)へ distance[m] 引っ張り、残ったずれ[m]を返す。動かせない点なら負(自動チェック用)
    static int HandleCount();
    static const char* HandleName(int handle);
    float TryDrag(int handle, int axis, float distance);
    // 骨を輪(0〜2)で angle[rad] 回し、実際に回った向きと量のずれ[rad]を返す。輪が無ければ負(自動チェック用)
    float TryTurn(int handle, int axis, float angle);
    bool CheckPose() const;          // 今の姿勢に壊れた数値が無いか(自動チェック用)
    void SetParams(const PoseParams& p) { m_Params = p; m_Pose.params = p; }

private:
    void Restart();                  // 立った状態から、選んだ動きの最初へ
    void Tick();                     // 1/60秒進める
    void Simulate(const PoseInput& in, float speed);
    void ShowParams();               // 表示に使う値(編集中か保存済み)を反映する

    void DrawMotions(const D3D11_VIEWPORT& view);
    void DrawFields(const D3D11_VIEWPORT& view);
    void DrawField(const PoseField& field);
    void DrawTimeline(const D3D11_VIEWPORT& view);

    // --- 体の点を矢印で動かす ---
    // 点(手・肘・膝・足・腰)を引っ張ると、その点を動かせる数値を逆算して書き換える
    struct Slot { const PoseField* field; int axis; };
    struct Groups;                                   // 今のコマの姿勢を決めている数値のグループ
    bool FindGroups(Groups& g) const;                // 切り替わりの途中など、決められないコマなら false
    int  FindSlots(int handle, Slot out[6]) const;   // 今のコマで、この点を動かせる数値。0なら動かせない
    DirectX::XMVECTOR HandlePoint(int handle) const;
    DirectX::XMVECTOR DragWeight() const;            // どの向きのずれを重く見るか
    bool SolveDrag();                                // m_DragTarget へ近づくよう数値を1回直す。直せなければ false
    void UpdateHandles(const PreviewScene& scene, const D3D11_VIEWPORT& view);

    // --- 骨を輪で回す ---
    // 輪の向きは体の右・上・前で固定(Unity の Global と同じ)。右手首だけは腕の向きに合わせて傾く
    struct Ring {
        int   count = 0;                             // 使う数値の個数。0なら輪なし
        bool  euler = false;                         // slots[0] の項目が3軸の角度。3つの数値をまとめて直す
        Slot  slots[3] = {};
        float gain[3] = {};                          // 数値を1変えたときに実際に回る量
        DirectX::XMFLOAT3 dir{};                     // 回転軸の向き(ワールド)
    };
    void FindRings(int handle, Ring out[3]) const;   // どの数値がこの骨を回すか
    void MeasureRings();                             // 選んだ骨の gain と dir を、数値を少し動かして調べる
    void Turn(int axis, float angle);                // m_DragParams の姿勢から angle[rad] 回した数値にする
    DirectX::XMMATRIX HandleRotation(int handle) const;
    struct Screen;
    int  UpdateRings(const Screen& screen, bool canPick, bool& onRing);   // 輪を描き、マウスが指す輪を返す

    SkinnedModel m_Body, m_Staff;
    PlayerHat    m_Hat;
    PlayerPose   m_Pose;
    PlayerPose   m_Loaded;           // 読み込んだ直後の状態。最初から計算し直すときに戻す
    bool         m_Ready = false;

    PoseParams   m_Params, m_Saved;  // 編集中の値と、保存してある値
    std::vector<PoseParams> m_History;
    int          m_HistoryPos = 0;
    std::string  m_Status;

    // 動きの再生
    int   m_Motion   = 0;
    int   m_Frame    = 0;
    float m_Rest     = 0.0f;         // 次のコマまでに溜まった時間[コマ]
    float m_Speed    = 1.0f;
    bool  m_Playing  = true;
    bool  m_Loop     = true;
    bool  m_ShowSaved = false;       // 押している間、保存済みの姿勢を見せる
    bool  m_ShowHandles = true;
    bool  m_ShowAll   = false;
    float m_SeekMs   = 0.0f;         // 計算し直しにかかった時間

    // ゲームの PlayerMovement に当たる部分
    PosePlacement m_Place;
    float m_VelocityY = 0.0f;
    float m_Pitch = 0.0f, m_PitchVelocity = 0.0f;
    float m_JumpY = 0.0f;
    bool  m_Airborne = false;
    int   m_Combo = 0;

    int   m_Selected = -1;           // 選んでいる点
    int   m_DragAxis = -1;           // 0〜2 = 矢印のx,y,z  3 = 画面に沿って自由に  -1 = 動かしていない
    DirectX::XMFLOAT3 m_DragStart{}, m_DragTarget{};
    float m_DragMouse[2] = {};

    bool  m_Rotate = false;          // 回転モード(E)。false なら移動モード(W)
    Ring  m_Rings[3];
    int   m_RingHandle = -1, m_RingMotion = -1, m_RingFrame = -1;   // m_Rings を調べたときの状態
    PoseParams m_RingParams, m_DragParams;
    float m_DragTangent[2] = {};     // つかんだ場所で、輪が回る画面上の向き
    float m_TurnAngle = 0.0f;        // 今のドラッグで回した角度[rad]

    float m_Scale = 1.0f;
};
