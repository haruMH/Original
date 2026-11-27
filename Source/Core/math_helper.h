// math_helper.h
// XMFLOAT3の演算子オーバーロードと数学ユーティリティ関数。
// 注意: 演算子は、"using namespace DirectX" が有効な場合に XMVECTOR の演算子との
//       曖昧さを避けるために、DirectX 名前空間内に定義されています。
#pragma once
#include <directxmath.h>
#include <cmath>

namespace DirectX {
    inline XMFLOAT3 operator+(const XMFLOAT3& a, const XMFLOAT3& b) {
        return XMFLOAT3(a.x + b.x, a.y + b.y, a.z + b.z);
    }
    inline XMFLOAT3 operator-(const XMFLOAT3& a, const XMFLOAT3& b) {
        return XMFLOAT3(a.x - b.x, a.y - b.y, a.z - b.z);
    }
    inline XMFLOAT3 operator*(const XMFLOAT3& a, float s) {
        return XMFLOAT3(a.x * s, a.y * s, a.z * s);
    }
    inline XMFLOAT3 operator*(float s, const XMFLOAT3& a) {
        return XMFLOAT3(a.x * s, a.y * s, a.z * s);
    }
    inline XMFLOAT3 operator/(const XMFLOAT3& a, float s) {
        return XMFLOAT3(a.x / s, a.y / s, a.z / s);
    }
    inline XMFLOAT3& operator+=(XMFLOAT3& a, const XMFLOAT3& b) {
        a.x += b.x; a.y += b.y; a.z += b.z; return a;
    }
    inline XMFLOAT3& operator-=(XMFLOAT3& a, const XMFLOAT3& b) {
        a.x -= b.x; a.y -= b.y; a.z -= b.z; return a;
    }
    inline XMFLOAT3& operator*=(XMFLOAT3& a, float s) {
        a.x *= s; a.y *= s; a.z *= s; return a;
    }
    inline XMFLOAT3& operator/=(XMFLOAT3& a, float s) {
        a.x /= s; a.y /= s; a.z /= s; return a;
    }
}

namespace MathHelper {

    // 値を指定の範囲 [low, high] にクランプする
    template <typename T>
    inline T Clamp(T val, T low, T high) {
        return (val < low) ? low : (val > high ? high : val);
    }

    // 閾値（epsilon）を下回る場合は値をゼロにクランプする
    inline void ClearIfNearZero(float& value, float epsilon = 0.001f) {
        if (std::abs(value) < epsilon) value = 0.0f;
    }

    // XZ成分のみをスケーリングする
    inline void ScaleXZ(DirectX::XMFLOAT3& v, float s) {
        v.x *= s; v.z *= s;
    }

    // 線形補間 (float)
    inline float Lerp(float a, float b, float t) {
        return a + (b - a) * t;
    }

    // 線形補間 (XMFLOAT3)
    inline DirectX::XMFLOAT3 Lerp(const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b, float t) {
        return DirectX::XMFLOAT3(Lerp(a.x, b.x, t), Lerp(a.y, b.y, t), Lerp(a.z, b.z, t));
    }

    // 角度補間用 LerpAngle（最短ルートで角度を補間します）
    inline float LerpAngle(float current, float target, float t) {
        float diff = target - current;
        while (diff < -DirectX::XM_PI) diff += DirectX::XM_2PI;
        while (diff > DirectX::XM_PI)  diff -= DirectX::XM_2PI;
        return current + diff * t;
    }

    // ベクトルの長さ（ノルム）
    inline float Length(const DirectX::XMFLOAT3& v) {
        DirectX::XMVECTOR vec = DirectX::XMLoadFloat3(&v);
        DirectX::XMVECTOR len = DirectX::XMVector3Length(vec);
        return DirectX::XMVectorGetX(len);
    }

    // ベクトルの長さの二乗（平方根計算を避けるため高速）
    inline float LengthSq(const DirectX::XMFLOAT3& v) {
        DirectX::XMVECTOR vec = DirectX::XMLoadFloat3(&v);
        DirectX::XMVECTOR lenSq = DirectX::XMVector3LengthSq(vec);
        return DirectX::XMVectorGetX(lenSq);
    }

    // ベクトルの正規化。長さがゼロに近い場合はゼロベクトルを返す
    inline DirectX::XMFLOAT3 Normalize(const DirectX::XMFLOAT3& v) {
        DirectX::XMVECTOR vec = DirectX::XMLoadFloat3(&v);
        DirectX::XMVECTOR lenVec = DirectX::XMVector3Length(vec);
        float len = DirectX::XMVectorGetX(lenVec);
        if (len > 0.0001f) {
            DirectX::XMFLOAT3 result;
            DirectX::XMStoreFloat3(&result, DirectX::XMVector3Normalize(vec));
            return result;
        }
        return DirectX::XMFLOAT3(0.0f, 0.0f, 0.0f);
    }

    // 2点間の距離の二乗（平方根計算を避けるため高速）
    inline float DistanceSq(const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b) {
        DirectX::XMVECTOR vecA = DirectX::XMLoadFloat3(&a);
        DirectX::XMVECTOR vecB = DirectX::XMLoadFloat3(&b);
        DirectX::XMVECTOR diff = DirectX::XMVectorSubtract(vecA, vecB);
        DirectX::XMVECTOR distSq = DirectX::XMVector3LengthSq(diff);
        return DirectX::XMVectorGetX(distSq);
    }

    // 2点間の距離
    inline float Distance(const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b) {
        DirectX::XMVECTOR vecA = DirectX::XMLoadFloat3(&a);
        DirectX::XMVECTOR vecB = DirectX::XMLoadFloat3(&b);
        DirectX::XMVECTOR diff = DirectX::XMVectorSubtract(vecA, vecB);
        DirectX::XMVECTOR dist = DirectX::XMVector3Length(diff);
        return DirectX::XMVectorGetX(dist);
    }

    // クォータニオン単位元
    inline DirectX::XMFLOAT4 QuatIdentity() {
        return DirectX::XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    // オイラー角 (Pitch, Yaw, Roll) からクォータニオンを生成
    inline DirectX::XMFLOAT4 QuatFromEuler(const DirectX::XMFLOAT3& euler) {
        DirectX::XMFLOAT4 out;
        DirectX::XMStoreFloat4(&out, DirectX::XMQuaternionRotationRollPitchYaw(euler.x, euler.y, euler.z));
        return out;
    }

    // クォータニオンを任意軸周りに angleRad だけ回転
    inline DirectX::XMFLOAT4 QuatRotateAxis(const DirectX::XMFLOAT4& q, const DirectX::XMFLOAT3& axis, float angleRad) {
        DirectX::XMVECTOR dq = DirectX::XMQuaternionRotationAxis(DirectX::XMVector3Normalize(DirectX::XMLoadFloat3(&axis)), angleRad);
        DirectX::XMVECTOR next = DirectX::XMQuaternionNormalize(DirectX::XMQuaternionMultiply(DirectX::XMLoadFloat4(&q), dq));
        DirectX::XMFLOAT4 out;
        DirectX::XMStoreFloat4(&out, next);
        return out;
    }

    // クォータニオンの球面線形補間
    inline DirectX::XMFLOAT4 QuatSlerp(const DirectX::XMFLOAT4& a, const DirectX::XMFLOAT4& b, float t) {
        DirectX::XMFLOAT4 out;
        DirectX::XMStoreFloat4(&out, DirectX::XMQuaternionSlerp(DirectX::XMLoadFloat4(&a), DirectX::XMLoadFloat4(&b), t));
        return out;
    }

    // 2つのクォータニオンが十分近いか判定
    inline bool QuatIsNear(const DirectX::XMFLOAT4& a, const DirectX::XMFLOAT4& b, float dotThreshold = 0.9995f) {
        float dot = DirectX::XMVectorGetX(DirectX::XMQuaternionDot(DirectX::XMLoadFloat4(&a), DirectX::XMLoadFloat4(&b)));
        return std::abs(dot) > dotThreshold;
    }

    // クォータニオンを回転行列へ変換
    inline DirectX::XMMATRIX QuatToMatrix(const DirectX::XMFLOAT4& q) {
        return DirectX::XMMatrixRotationQuaternion(DirectX::XMLoadFloat4(&q));
    }

} // namespace MathHelper
