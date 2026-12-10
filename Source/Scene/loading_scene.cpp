#include "loading_scene.h"
#include "resource_manager.h"
#include "prop_model.h"
#include "imgui.h"
#include <filesystem>
#include <algorithm>
#include <objbase.h>
#include <chrono>

namespace {
    constexpr float MIN_DISPLAY_SECONDS = 0.35f;
    constexpr size_t MAX_UPLOADS_PER_FRAME = 12;
    // 実際に使うOBJのフォルダだけ先読みする（旧Kenney素材などは読まない）
    const char* const OBJ_PRELOAD_DIRS[] = { "Assets/model/nature", "Assets/model/medieval" };
}

LoadingScene::LoadingScene(Scene targetScene)
    : m_TargetScene(targetScene)
{
}

LoadingScene::~LoadingScene()
{
    Uninit();
}

void LoadingScene::BuildTaskList()
{
    m_Tasks.clear();

    // 1. 音声（WAV/MP3）の未キャッシュ分を追加
    for (const auto& entry : SoundManager::GetDefaultSoundList()) {
        if (!SoundManager::HasSound(entry.id)) {
            LoadTask task;
            task.type = TaskType::Audio;
            task.key = entry.relativePath;
            task.soundId = entry.id;
            m_Tasks.push_back(std::move(task));
        }
    }

    // 2. テクスチャ（Assets/texture/）の未キャッシュ分を追加
    std::error_code ec;
    const std::filesystem::path texDir("Assets/texture");
    if (std::filesystem::exists(texDir, ec) && std::filesystem::is_directory(texDir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(texDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".dds") {
                continue;
            }
            std::string key = entry.path().filename().string();
            // 旧ファイルは読まない
            if (key.find("_old.") != std::string::npos) continue;
            // 同名の .dds があれば png/jpg は読まない（描画は .dds を優先するため）
            if (ext != ".dds") {
                std::filesystem::path ddsPath = entry.path();
                ddsPath.replace_extension(".dds");
                if (std::filesystem::exists(ddsPath, ec)) continue;
            }
            if (!ResourceManager::HasTexture(key)) {
                LoadTask task;
                task.type = TaskType::Texture;
                task.key = key;
                m_Tasks.push_back(std::move(task));
            }
        }
    }

    // 3. OBJモデル（Assets/model/ 配下）の未キャッシュ分を追加
    for (const char* dirName : OBJ_PRELOAD_DIRS) {
    const std::filesystem::path modelDir(dirName);
    if (std::filesystem::exists(modelDir, ec) && std::filesystem::is_directory(modelDir, ec)) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(modelDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (ext != ".obj") continue;

            std::string objPath = entry.path().generic_string();
            std::filesystem::path mtlCandidate = entry.path();
            mtlCandidate.replace_extension(".mtl");
            std::string mtlPath = std::filesystem::exists(mtlCandidate, ec) ? mtlCandidate.generic_string() : "";

            if (!PropModel::HasCachedModel(objPath, mtlPath)) {
                LoadTask task;
                task.type = TaskType::ObjModel;
                task.key = objPath;
                task.subPath = mtlPath;
                m_Tasks.push_back(std::move(task));
            }
        }
    }
    }
}

void LoadingScene::WorkerLoop()
{
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    while (!m_CancelRequested.load(std::memory_order_relaxed)) {
        size_t idx = m_NextIndex.fetch_add(1, std::memory_order_relaxed);
        if (idx >= m_Tasks.size()) {
            break;
        }

        const LoadTask& task = m_Tasks[idx];
        if (task.type == TaskType::Audio) {
            auto audio = SoundManager::DecodeSoundCPU(task.key);
            if (audio) {
                SoundManager::RegisterDecodedSound(task.soundId, std::move(audio));
                m_CompletedDirectCount.fetch_add(1, std::memory_order_relaxed);
            } else {
                m_FailedCount.fetch_add(1, std::memory_order_relaxed);
            }
        } else if (task.type == TaskType::Texture) {
            std::string path = ResourceManager::ResolveTexturePath(task.key);
            Renderer::DecodedTextureData decoded;
            if (Renderer::DecodeTextureCPU(path.c_str(), decoded, true)) {
                std::lock_guard<std::mutex> lock(m_QueueMutex);
                m_DecodedTextureQueue.push_back(DecodedTextureItem{ task.key, std::move(decoded) });
            } else {
                m_FailedCount.fetch_add(1, std::memory_order_relaxed);
            }
        } else if (task.type == TaskType::ObjModel) {
            ObjModel::ParsedData parsed;
            if (ObjModel::ParseCPU(task.key, task.subPath, parsed)) {
                std::lock_guard<std::mutex> lock(m_QueueMutex);
                m_ParsedObjQueue.push_back(ParsedObjItem{ task.key, task.subPath, std::move(parsed) });
            } else {
                m_FailedCount.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    if (SUCCEEDED(coHr)) {
        CoUninitialize();
    }
}

void LoadingScene::Init()
{
    m_NextIndex.store(0);
    m_CompletedDirectCount.store(0);
    m_FailedCount.store(0);
    m_CancelRequested.store(false);
    m_UploadedCount = 0;
    m_DisplayProgress = 0.0f;
    m_ElapsedTime = 0.0f;
    m_Finished = false;

    BuildTaskList();
    m_TotalTasks = m_Tasks.size();

    if (m_TotalTasks > 0) {
        unsigned int hw = std::thread::hardware_concurrency();
        // 8本で、一番重い1件（ボス曲の展開）が全体の時間を決めるところまで縮む（これ以上は効果なし）
        unsigned int threadCount = std::clamp(hw == 0 ? 2u : hw, 2u, 8u);
        threadCount = (std::min)(threadCount, (unsigned int)m_TotalTasks);
        m_Workers.reserve(threadCount);
        for (unsigned int i = 0; i < threadCount; ++i) {
            m_Workers.emplace_back(&LoadingScene::WorkerLoop, this);
        }
    }
}

void LoadingScene::Uninit()
{
    m_CancelRequested.store(true, std::memory_order_relaxed);
    for (auto& t : m_Workers) {
        if (t.joinable()) {
            t.join();
        }
    }
    m_Workers.clear();

    std::lock_guard<std::mutex> lock(m_QueueMutex);
    for (auto& item : m_DecodedTextureQueue) {
        if (item.data.prebuiltSRV) {
            item.data.prebuiltSRV->Release();
            item.data.prebuiltSRV = nullptr;
        }
    }
    m_DecodedTextureQueue.clear();
    m_ParsedObjQueue.clear();
}

void LoadingScene::UploadPending(size_t maxUploads)
{
    for (size_t i = 0; i < maxUploads; ++i) {
        bool didWork = false;

        DecodedTextureItem texItem;
        bool hasTex = false;
        ParsedObjItem objItem;
        bool hasObj = false;

        {
            std::lock_guard<std::mutex> lock(m_QueueMutex);
            if (!m_DecodedTextureQueue.empty()) {
                texItem = std::move(m_DecodedTextureQueue.back());
                m_DecodedTextureQueue.pop_back();
                hasTex = true;
            } else if (!m_ParsedObjQueue.empty()) {
                objItem = std::move(m_ParsedObjQueue.back());
                m_ParsedObjQueue.pop_back();
                hasObj = true;
            }
        }

        if (hasTex) {
            ID3D11ShaderResourceView* srv = Renderer::UploadDecodedTexture(texItem.data);
            if (srv) {
                ResourceManager::RegisterTexture(texItem.key, srv);
                ++m_UploadedCount;
            } else {
                m_FailedCount.fetch_add(1, std::memory_order_relaxed);
            }
            didWork = true;
        } else if (hasObj) {
            auto model = std::make_shared<ObjModel>();
            if (model->BuildFromParsed(objItem.data)) {
                PropModel::RegisterCachedModel(objItem.objPath, objItem.mtlPath, std::move(model));
                ++m_UploadedCount;
            } else {
                m_FailedCount.fetch_add(1, std::memory_order_relaxed);
            }
            didWork = true;
        }

        if (!didWork) {
            break;
        }
    }
}

size_t LoadingScene::DoneCount() const
{
    return m_CompletedDirectCount.load(std::memory_order_relaxed)
         + m_UploadedCount
         + m_FailedCount.load(std::memory_order_relaxed);
}

bool LoadingScene::PumpBackground(size_t maxUploads)
{
    UploadPending(maxUploads);
    return DoneCount() >= m_TotalTasks;
}

void LoadingScene::FlushBackground()
{
    // 失敗した分も数えるので必ず終わるが、念のため10秒で打ち切る
    for (int i = 0; i < 10000 && !PumpBackground(64); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void LoadingScene::Update()
{
    if (m_Finished) return;

    m_ElapsedTime += 1.0f / 60.0f;

    // メインスレッドで1フレームあたり最大 MAX_UPLOADS_PER_FRAME 件までGPUへアップロード
    UploadPending(MAX_UPLOADS_PER_FRAME);

    const size_t doneCount = DoneCount();
    float targetProgress = (m_TotalTasks == 0) ? 1.0f : (float)doneCount / (float)m_TotalTasks;
    targetProgress = std::clamp(targetProgress, 0.0f, 1.0f);

    m_DisplayProgress += (targetProgress - m_DisplayProgress) * 0.25f;
    if (m_TotalTasks == 0) m_DisplayProgress = 1.0f;   // 先読み済みなら待たせない
    if (doneCount >= m_TotalTasks && m_DisplayProgress > 0.985f) {
        m_DisplayProgress = 1.0f;
    }

    if (doneCount >= m_TotalTasks && m_ElapsedTime >= (m_TotalTasks == 0 ? 0.0f : MIN_DISPLAY_SECONDS) && m_DisplayProgress >= 0.999f) {
        m_Finished = true;
        Manager::FinishLoadingTo(m_TargetScene);
    }
}

void LoadingScene::Draw()
{
    ImGuiIO& io = ImGui::GetIO();
    float screenW = io.DisplaySize.x;
    float screenH = io.DisplaySize.y;
    if (screenW <= 0.0f || screenH <= 0.0f) return;

    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(screenW, screenH), IM_COL32(10, 12, 18, 255));
    if (m_TotalTasks == 0) return;   // 先読み済みで読むものが無い時は、0%の表示を出さず暗転のまま通り抜ける

    float barW = (std::min)(420.0f, screenW * 0.6f);
    float barH = 10.0f;
    float barX = (screenW - barW) * 0.5f;
    float barY = screenH * 0.82f;

    int dots = ((int)(m_ElapsedTime / 0.35f)) % 3 + 1;
    char label[64];
    int pct = (int)(m_DisplayProgress * 100.0f + 0.5f);
    snprintf(label, sizeof(label), "Now Loading%.*s  %d%%", dots, "...", pct);

    draw->AddText(ImVec2(barX, barY - 26.0f), IM_COL32(230, 240, 255, 255), label);
    draw->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barW, barY + barH), IM_COL32(32, 38, 52, 255), 4.0f);
    if (m_DisplayProgress > 0.001f) {
        draw->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barW * m_DisplayProgress, barY + barH), IM_COL32(70, 210, 255, 255), 4.0f);
    }
    draw->AddRect(ImVec2(barX, barY), ImVec2(barX + barW, barY + barH), IM_COL32(110, 140, 175, 180), 4.0f);
}
