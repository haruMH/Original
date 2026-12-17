#pragma once
#include <vector>
#include <unordered_map>
#include <string>
#include <list>
#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include "render_component.h"
#include "render_constants.h"

// 前方宣言
class GameObject;

enum class RenderPass {
    Normal,
    Shadow,
    Outline
};

// =================================================================
// RenderSystem クラス
// =================================================================
// インスタンス描画を管理し、複数のオブジェクトを一括で描画するシステムクラスです。
class RenderSystem {
public:
    // 1回の描画コールで処理できる最大インスタンス数
    static constexpr int MAX_INSTANCES = RenderConstants::Instancing::MAX_INSTANCES;

    // インスタンスバッファに流し込むデータ構造（頂点シェーダーへ送る情報）
    struct InstanceData {
        DirectX::XMFLOAT4X4 World;        // ワールド行列
        float               TextureIndex; // テクスチャ配列インデックス
        DirectX::XMFLOAT3   Emissive;     // 自発光（RGB）
    };

    RenderSystem();
    ~RenderSystem();

    // システムの初期化（インスタンスバッファやシェーダーの生成）
    bool Init(ID3D11Device* device);

    // システムのクリーンアップ（GPUリソースの解放）
    void Uninit();

    // キューブ形状を持つ GameObject 群をテクスチャごとにグループ化して一括描画する
    // context: デバイスコンテキスト
    // objects: シーン内の全 GameObject のリスト
    // pass: 描画パス（通常、シャドウ、アウトライン）
    void RenderCubeInstances(ID3D11DeviceContext* context, const std::vector<GameObject*>& objects, RenderPass pass = RenderPass::Normal);

    // カリング結果キャッシュのクリア
    void ClearCache();

private:
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_InstanceBuffer;                 // 動的インスタンスバッファ（スロット1用）
    Microsoft::WRL::ComPtr<ID3D11InputLayout>        m_InstancedInputLayout;           // インスタンス描画専用インプットレイアウト
    Microsoft::WRL::ComPtr<ID3D11VertexShader>       m_InstancedVertexShader;          // インスタンス描画専用頂点シェーダー
    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_InstancedPixelShader;           // インスタンス描画専用ピクセルシェーダー
    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_StagePixelShader;               // 拠点外(ステージ・戦闘)用: 種類別の素材表現つき（無ければ標準を使う）

    Microsoft::WRL::ComPtr<ID3D11InputLayout>        m_InstancedOutlineInputLayout;    // インスタンスアウトライン専用インプットレイアウト
    Microsoft::WRL::ComPtr<ID3D11VertexShader>       m_InstancedOutlineVertexShader;   // インスタンスアウトライン専用頂点シェーダー

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_TextureArraySRV;                // テクスチャ配列用SRV
    std::unordered_map<std::string, float> m_TextureIndexMap;    // テクスチャ名から配列インデックスへのマップ

    // シェーダーおよびレイアウトのリソース作成
    bool CreateResources(ID3D11Device* device);

    // テクスチャ配列の生成
    bool CreateTextureArray(ID3D11Device* device);

    // 描画対象リストの構築（インスタンシング対象判定＋視錐台カリング）
    const std::vector<GameObject*>& BuildDrawList(const std::vector<GameObject*>& objects, RenderPass pass);

    // パスに応じたシェーダー・ラスタライザ・深度ステートの設定
    void SetupPassState(ID3D11DeviceContext* context, RenderPass pass);

    // カリング済み描画オブジェクトリストのキャッシュ（3-3 対応）
    // Normalパスで構築したリストをOutlineパスで再利用し、重複カリング計算を回避する
    std::vector<GameObject*> m_CachedDrawList;
    std::vector<GameObject*> m_TempDrawList; // Shadowパス等の一時リスト用（毎フレームの再確保防止）

    // 描画リストと並列のテクスチャ配列インデックス（文字列ハッシュ検索を毎インスタンス行わないためのキャッシュ）
    std::vector<float> m_CachedTexIndices;
    std::vector<float> m_TempTexIndices;
    const std::vector<float>* m_ActiveTexIndices = nullptr; // 直近のBuildDrawListが返したリストに対応するインデックス配列

    // Normalパスで算出したワールド行列とEmissiveをキャッシュし、Outlineパスでの再計算をスキップ
    std::vector<DirectX::XMFLOAT4X4> m_CachedWorldMatrices;
    std::vector<DirectX::XMFLOAT3>   m_CachedEmissives;
};
