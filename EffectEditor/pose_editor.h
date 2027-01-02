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
    float TimelineHeight() const;    // 再生の欄の高さ。キーを並べるパリィでは高くする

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
    static int TestFrame(int motion);                // 自動チェックで調べるコマ。形が決まっているところ
    static const char* MotionName(int motion);
    void SelectMotion(int motion);
    void Seek(int frame);            // 最初から計算し直して、このコマの姿勢にする
    bool IsDragging() const { return m_DragAxis >= 0; }
    // 点を矢印の向き(0〜2)へ distance[m] 引っ張り、残ったずれ[m]を返す。動かせない点なら負(自動チェック用)
    static int HandleCount();
    static const char* HandleName(int handle);
    float TryDrag(int handle, int axis, float distance, bool freeKnee = false);
    // 骨を輪(0〜2)で angle[rad] 回し、実際に回った向きと量のずれ[rad]を返す。輪が無ければ負(自動チェック用)
    float TryTurn(int handle, int axis, float angle);
    DirectX::XMFLOAT3 PointOf(int handle) const { DirectX::XMFLOAT3 p; DirectX::XMStoreFloat3(&p, HandlePoint(handle)); return p; }   // 点の位置(自動チェック用)
    bool CheckPose() const;          // 今の姿勢に壊れた数値が無いか(自動チェック用)
    void SetParams(const PoseParams& p) { m_Params = p; m_Pose.params = p; }
    const PoseParams& Params() const { return m_Params; }
    void AddKey();                   // 今のコマの形をキーにする
    void SetKeyMode(bool on) { m_KeyMode = on; }     // true = 点を動かすとキーになる。false = 動き全体の数値を変える(パリィは常にキー)
    int  KeyCount() const;           // 選んだ動きのキーの合計

private:
    void Restart();                  // 立った状態から、選んだ動きの最初へ
    void Tick();                     // 1/60秒進める
    void Simulate(const PoseInput& in, float speed);
    void ShowParams();               // 表示に使う値(編集中か保存済み)を反映する

    void DrawMotions(const D3D11_VIEWPORT& view);
    void DrawFields(const D3D11_VIEWPORT& view);
    // saved = 保存済みの値、initial = 右クリックで戻せる値。無ければ nullptr
    void DrawField(const PoseField& field, const float* saved, const float* initial, const char* initialLabel);
    void DrawTimeline(const D3D11_VIEWPORT& view);

    // --- キー ---
    // 選んだ動きの中の、キーを置ける区間。1つの動きに「掴み」と「投げ」のように複数あることも、走りのように同じ列が繰り返されることもある
    struct Segment {
        int   track = TRACK_NONE, start = 0, end = 0;    // 画面のコマ。start から end まで
        float first = 0.0f, rate = 1.0f;                 // start での、キーの列の中のコマと、1コマごとに進む量
        float ToFrame(float key) const { return start + (key - first) / rate; }
        float ToKey(float frame) const { return first + (frame - start) * rate; }
    };
    void  FindSegments();                            // 動きを最初から最後まで流して調べる
    bool  Editing() const;                           // 選んだ動きで、キーを使うモードか
    bool  UsesTrack(int track) const;                // 選んだ動きの列か(ガードの前の待機などは触らせない)
    int   CurrentTrack() const;                      // 今のコマで置けるキーの列。無ければ TRACK_NONE
    float CurrentTime() const;                       // その列の中でのコマ
    const ParryKey* Keys(int track) const;
    int   Count(int track) const;
    float KeyEnd(int track, int key) const;
    float KeyLength(int track) const { return m_Pose.TrackLength(m_Body, track); }
    int   PutKey(int track, const ParryKey& key);
    int   CurrentKey() const;                        // 今のコマのキー。無ければ -1
    bool CanAddKey() const;
    bool EnsureKey();                                // 今のコマの数値を直せるようにする。キーが無ければ、今の形のまま作る
    void JumpKey(int step);                          // 前後のキーのコマへ
    void DeleteKey();
    void CopyKey();
    void PasteKey();
    void DrawKeyFields();
    void DrawKeyButtons();
    void DrawKeys(float left, float width);          // ◆の並び。left と width はスライダーの位置

    // --- 体の点を矢印で動かす ---
    // 点(手・肘・膝・足・腰)を引っ張ると、その点を動かせる数値を逆算して書き換える
    struct Slot { const PoseField* field; int axis; };
    struct Groups;                                   // 今のコマの姿勢を決めている数値のグループ
    bool FindGroups(Groups& g) const;                // 切り替わりの途中など、決められないコマなら false
    int  FindSlots(int handle, Slot out[6]) const;   // 今のコマで、この点を動かせる数値。0なら動かせない
    DirectX::XMVECTOR HandlePoint(int handle) const;
    DirectX::XMVECTOR DragWeight() const;            // どの向きのずれを重く見るか
    int   HeldKnee() const;
    void  HoldKnee();                                // 膝の今の位置を覚える(動かし始めに呼ぶ)
    float DragError(float out[6]) const;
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
    DirectX::XMVECTOR RingCenter() const;            // 輪を出す場所。杖だけは、点ではなく握りを中心に回る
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
    DirectX::XMFLOAT3 m_DragStart{}, m_DragTarget{}, m_KneeHold{};
    bool  m_FreeKnee = false;                        // 足を動かすとき、膝も付いてこさせる(Shift)
    float m_DragMouse[2] = {};
    bool  m_DragMoved = false;                       // つかんでから、マウスが動いたか(触っただけではキーを作らない)

    int      m_KeyDrag = -1, m_KeyDragSegment = -1;  // 動かしている◆と、その区間
    bool     m_KeyMode = true;
    std::vector<Segment> m_Segments;
    PoseParams::Clip m_SegmentClip;                  // m_Segments を調べたときの値
    float    m_SegmentLengths[3] = { -1.0f, -1.0f, -1.0f };
    int      m_SegmentMotion = -1;
    int      m_KeyShownTrack = TRACK_NONE, m_CopyTrack = TRACK_NONE;
    int      m_KeyShown = -1;                        // 数値の欄に出しているキー
    ParryKey m_KeyCopy;
    bool     m_HasCopy = false;

    bool  m_Rotate = false;          // 回転モード(E)。false なら移動モード(W)
    Ring  m_Rings[3];
    int   m_RingHandle = -1, m_RingMotion = -1, m_RingFrame = -1;   // m_Rings を調べたときの状態
    PoseParams m_RingParams, m_DragParams;
    float m_DragTangent[2] = {};     // つかんだ場所で、輪が回る画面上の向き
    float m_TurnAngle = 0.0f;        // 今のドラッグで回した角度[rad]

    float m_Scale = 1.0f;
};
