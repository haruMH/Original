#pragma once
#include "scene_interface.h"
#include "manager.h"
#include "renderer.h"
#include "obj_model.h"
#include "sound_manager.h"
#include <vector>
#include <string>
#include <thread>
#include <mutex>
#include <atomic>

// =================================================================
// 非同期ロード画面シーン (LoadingScene)
// =================================================================
// 複数ワーカースレッドで Texture / Audio / ObjModel のCPU処理を並列実行し、
// メインスレッドで順次GPUへアップロードして進捗バーを表示します。
class LoadingScene : public IScene
{
private:
    enum class TaskType {
        Texture,
        Audio,
        ObjModel
    };

    struct LoadTask {
        TaskType type = TaskType::Texture;
        std::string key;
        std::string subPath;
        SoundID soundId = SoundID::COUNT;
    };

    struct DecodedTextureItem {
        std::string key;
        Renderer::DecodedTextureData data;
    };

    struct ParsedObjItem {
        std::string objPath;
        std::string mtlPath;
        ObjModel::ParsedData data;
    };

    Scene m_TargetScene;
    std::vector<LoadTask> m_Tasks;
    std::vector<std::thread> m_Workers;
    std::mutex m_QueueMutex;
    std::vector<DecodedTextureItem> m_DecodedTextureQueue;
    std::vector<ParsedObjItem> m_ParsedObjQueue;

    std::atomic<size_t> m_NextIndex{ 0 };
    std::atomic<size_t> m_CompletedDirectCount{ 0 };
    std::atomic<size_t> m_FailedCount{ 0 };
    std::atomic<bool>   m_CancelRequested{ false };

    size_t m_TotalTasks = 0;
    size_t m_UploadedCount = 0;
    float  m_DisplayProgress = 0.0f;
    float  m_ElapsedTime = 0.0f;
    bool   m_Finished = false;

    void BuildTaskList();
    void WorkerLoop();
    void UploadPending(size_t maxUploads);   // 読み終えた分をメインスレッドでGPUへ渡す
    size_t DoneCount() const;

public:
    explicit LoadingScene(Scene targetScene);
    ~LoadingScene() override;

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;

    // ロード画面を出さずに裏で先に読み込んでおく入口（タイトルで決定した瞬間などに使う。描画なし）
    // 使い方: StartBackground() → 毎フレーム PumpBackground() → 場面を切り替える直前に FlushBackground() → delete
    void StartBackground() { Init(); }
    bool PumpBackground(size_t maxUploads);   // 戻り値: 全部読み終えたか
    void FlushBackground();                   // 残りを待って全部渡す（画面が暗い間に呼ぶ）
};
