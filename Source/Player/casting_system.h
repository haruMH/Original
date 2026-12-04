#pragma once
#include <vector>
#include <directxmath.h>

// 詠唱で発動する魔法種別（回転チャージ段階 Lv1〜4 に対応）
enum class CastSpellType
{
    NONE = 0,
    POWER_THROW,      // Lv1: V字（強化投擲＋衝撃波）
    CHAIN_LIGHTNING,  // Lv2: S字（電撃連鎖投げ）
    MEGA_EXPLOSION,   // Lv3: △（大爆発投げ）
    ULTIMATE_COMBO    // Lv4: 星（大爆発＋連鎖雷＋極大威力）
};

// リズム入力の判定結果
enum class CastJudge
{
    NONE = 0,
    PERFECT,
    GOOD,
    MISS
};

// 詠唱完了時のリザルト
struct CastResult
{
    CastSpellType spellType = CastSpellType::NONE;
    int   chargeStage     = 1;
    int   perfectCount    = 0;
    int   goodCount       = 0;
    int   missCount       = 0;
    float powerMultiplier = 1.0f;
    bool  completed       = false; // true: 完走 / false: キャンセル
};

// =================================================================
// 詠唱ノーツ型リズムシステム (CastingSystem)
// =================================================================
class CastingSystem
{
public:
    static void Init();
    static void Start(int chargeStage);
    static void Cancel();
    static void Update();
    static void Draw();

    static bool IsActive() { return s_Active; }
    static bool HasPendingResult() { return s_HasResult; }
    static CastResult ConsumeResult();
    static int GetSuccessCombo() { return s_SuccessCombo; }

private:
    struct NotePoint
    {
        DirectX::XMFLOAT2 pos;     // 画面中央基準の正規化座標 (-1.0 〜 1.0)
        float             hitTime; // 開始からの到達目標時間（秒）
        CastJudge         judge;   // このノーツの判定結果
    };

    static void BuildPattern(int chargeStage);
    static void Finish(bool completed);

    static bool                   s_Active;
    static bool                   s_HasResult;
    static CastResult             s_Result;
    static CastSpellType          s_SpellType;
    static int                    s_ChargeStage;
    static float                  s_Elapsed;       // 詠唱開始からの経過時間（秒）
    static int                    s_CurrentNote;   // 次に判定するノーツのインデックス
    static std::vector<NotePoint> s_Notes;         // ノーツ頂点リスト（先頭は始点）

    // 直近の判定ポップアップ表示用
    static CastJudge              s_LastJudge;
    static float                  s_JudgePopupTimer;
    static DirectX::XMFLOAT2      s_JudgePopupPos;

    // 予兆ビート＆破裂リング演出用
    struct BurstRing
    {
        DirectX::XMFLOAT2 pos;
        float             timer;
        float             maxTime;
        bool              isPerfect;
    };
    struct InkParticle
    {
        DirectX::XMFLOAT2 pos; // 正規化座標
        DirectX::XMFLOAT2 vel; // 正規化速度/秒
        float             size;
        float             timer;
        float             maxTime;
        bool              isGold;
    };
    static int                      s_LeadBeatStep;
    static int                      s_SuccessCombo;
    static std::vector<BurstRing>   s_BurstRings;
    static std::vector<InkParticle> s_Particles;

    static void SpawnParticles(const DirectX::XMFLOAT2& pos, int count, float speed, bool isGold);
};
