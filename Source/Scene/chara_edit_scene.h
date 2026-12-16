#pragma once
#include "scene_interface.h"

// =================================================================
// キャラクター作成シーン (CharaEditScene)
// =================================================================
// ストーリーを「はじめから」始めるときに、魔女を見ながら髪の色を決める。
class CharaEditScene : public IScene
{
public:
    // overwriteSave: 決定したときにセーブを作り直すか(セーブがある状態からの「はじめから」)
    static void Open(bool overwriteSave);

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;

private:
    void SetHairIndex(int index);
    void Decide();

    int   m_HairIndex = 0;       // Constants::HairColor の番号
    float m_Yaw = 0.0f;          // 魔女の向き
    float m_Zoom = 0.0f;         // 0=全身 1=顔アップ(表示中の値)
    bool  m_Face = false;        // 顔アップを選んでいるか
    bool  m_ShowHat = false;
    bool  m_Leaving = false;     // シーン切り替えを頼んだ後は操作しない
};
