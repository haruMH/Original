#include "resource_manager.h"
#include "renderer.h"

// 静的メンバ変数の実体定義
std::unordered_map<std::string, ID3D11ShaderResourceView*> ResourceManager::m_Textures;
std::mutex ResourceManager::m_Mutex;

std::string ResourceManager::ResolveTexturePath(std::string_view fileName) {
    std::string fileStr(fileName);
    if (fileStr.rfind("Assets/texture/", 0) != 0) {
        return "Assets/texture/" + fileStr;
    }
    return fileStr;
}

bool ResourceManager::HasTexture(std::string_view fileName) {
    if (fileName.empty()) return false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Textures.find(std::string(fileName)) != m_Textures.end();
}

void ResourceManager::RegisterTexture(std::string_view fileName, ID3D11ShaderResourceView* srv) {
    if (fileName.empty() || !srv) return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    std::string fileStr(fileName);
    auto it = m_Textures.find(fileStr);
    if (it != m_Textures.end()) {
        srv->Release();
        return;
    }
    m_Textures[fileStr] = srv;
}

ID3D11ShaderResourceView* ResourceManager::GetTexture(std::string_view fileName) {
    if (fileName.empty()) {
        return nullptr;
    }

    std::string fileStr(fileName);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Textures.find(fileStr);
        if (it != m_Textures.end()) {
            return it->second;
        }
    }

    // パス解決（Debug / Release 共に Assets/texture/ を最優先に検索）
    std::string path = ResolveTexturePath(fileName);

    // 新規ロード（ロック外で実行）
    ID3D11ShaderResourceView* texture = nullptr;
    Renderer::CreateTexture(path.c_str(), &texture);
    if (texture) {
        RegisterTexture(fileStr, texture);
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Textures.find(fileStr);
        return (it != m_Textures.end()) ? it->second : nullptr;
    }
    return nullptr;
}

void ResourceManager::Uninit() {
    std::lock_guard<std::mutex> lock(m_Mutex);
    // 全てのテクスチャリソースをリリース
    for (auto& pair : m_Textures) {
        if (pair.second) {
            pair.second->Release();
        }
    }
    m_Textures.clear();
}
