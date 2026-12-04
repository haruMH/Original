#pragma once
#include <string>
#include <string_view>
#include <unordered_map>
#include <mutex>
#include <d3d11.h>

// テクスチャなどのゲームリソースを一元管理・共有する静的クラス
class ResourceManager {
private:
    // 読み込み済みのテクスチャを管理するマップ
    static std::unordered_map<std::string, ID3D11ShaderResourceView*> m_Textures;
    static std::mutex m_Mutex;

public:
    // パス解決（"player.png" -> "Assets/texture/player.png"）
    static std::string ResolveTexturePath(std::string_view fileName);

    // 既にキャッシュ済みか判定
    static bool HasTexture(std::string_view fileName);

    // 外部で生成したテクスチャをキャッシュへ登録（既に登録済みなら引数を解放）
    static void RegisterTexture(std::string_view fileName, ID3D11ShaderResourceView* srv);

    // 指定されたファイル名のテクスチャを取得（未ロードの場合はロードしてキャッシュする）
    static ID3D11ShaderResourceView* GetTexture(std::string_view fileName);
    
    // 全てのリソースを解放
    static void Uninit();
};
