#include "sound_manager.h"
#include "event_system.h"
#include "event_types.h"
#include "main.h"
#include <algorithm>
#include <fstream>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <chrono>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;


// 静的メンバ変数の実体
IXAudio2 *SoundManager::m_XAudio2 = nullptr;
IXAudio2MasteringVoice *SoundManager::m_MasteringVoice = nullptr;
std::unordered_map<SoundID, std::unique_ptr<AudioData>>
    SoundManager::m_AudioCache;
std::mutex SoundManager::m_CacheMutex;
IXAudio2SourceVoice *SoundManager::m_BgmVoice = nullptr;
SoundID SoundManager::m_CurrentBgmId = static_cast<SoundID>(-1);
float SoundManager::m_BgmVolume = 0.2f;
float SoundManager::m_CurrentBgmMultiplier = 1.0f;
float SoundManager::m_SeVolume = 1.0f;
std::vector<SoundManager::PooledVoice> SoundManager::m_SeVoicePool;
std::thread SoundManager::m_StreamThread;
std::atomic<bool> SoundManager::m_StreamStop{false};
std::vector<BYTE> SoundManager::m_StreamBuffers[SoundManager::STREAM_BUFFER_COUNT];

// ─────────────────────────────────────────────
// 初期化
// ─────────────────────────────────────────────
bool SoundManager::Init() {
  // 1. Media Foundation の初期化（MP3 などのデコード用）
  HRESULT hr = MFStartup(MF_VERSION);
  if (FAILED(hr)) {
    LOG_INFO("[SoundManager] MFStartup 失敗: hr=0x%08X\n", hr);
    return false;
  }

  // 2. XAudio2 本体の作成
  hr = XAudio2Create(&m_XAudio2, 0, XAUDIO2_DEFAULT_PROCESSOR);
  if (FAILED(hr)) {
    LOG_INFO("[SoundManager] XAudio2Create 失敗: hr=0x%08X\n", hr);
    MFShutdown();
    return false;
  }

  // 3. マスターボイス（出力先）の作成
  hr = m_XAudio2->CreateMasteringVoice(&m_MasteringVoice);
  if (FAILED(hr)) {
    LOG_INFO("[SoundManager] CreateMasteringVoice 失敗: hr=0x%08X\n", hr);
    m_XAudio2->Release();
    m_XAudio2 = nullptr;
    MFShutdown();
    return false;
  }

  LOG_INFO("[SoundManager] 初期化成功 (XAudio2 & Media Foundation)\n");

  // イベント購読の紐付け
  BindEvents();

  return true;
}

// ─────────────────────────────────────────────
// 終了処理
// ─────────────────────────────────────────────
void SoundManager::Uninit() {
  StopBGM();

  // SE ボイスプールの破棄
  for (auto &pv : m_SeVoicePool) {
    if (pv.voice) {
      pv.voice->Stop();
      pv.voice->DestroyVoice();
      pv.voice = nullptr;
    }
  }
  m_SeVoicePool.clear();

  // キャッシュデータのクリア
  {
    std::lock_guard<std::mutex> lock(m_CacheMutex);
    m_AudioCache.clear();
  }

  // マスターボイスの破棄
  if (m_MasteringVoice) {
    m_MasteringVoice->DestroyVoice();
    m_MasteringVoice = nullptr;
  }

  // XAudio2 本体の解放
  if (m_XAudio2) {
    m_XAudio2->Release();
    m_XAudio2 = nullptr;
  }

  // Media Foundation のシャットダウン
  MFShutdown();
  LOG_INFO("[SoundManager] 終了処理完了\n");
}

// ─────────────────────────────────────────────
// 毎フレーム更新（再生終了した SE ボイスの回収）
// ─────────────────────────────────────────────
void SoundManager::Update() {
  for (auto &pv : m_SeVoicePool) {
    if (pv.inUse && pv.voice) {
      XAUDIO2_VOICE_STATE state;
      pv.voice->GetState(&state);
      if (state.BuffersQueued == 0) {
        // 再生完了したためプールへ返却
        pv.voice->Stop();
        pv.inUse = false;
      }
    }
  }
}

// PCM 出力に設定した SourceReader を開き、波形フォーマットを返す
static bool OpenPcmReader(const std::string &filePath,
                          ComPtr<IMFSourceReader> &reader,
                          WAVEFORMATEX &format) {
  // ワイド文字列への変換
  int wlen = MultiByteToWideChar(CP_ACP, 0, filePath.c_str(), -1, nullptr, 0);
  if (wlen <= 0)
    return false;
  std::wstring wpath(wlen, L'\0');
  MultiByteToWideChar(CP_ACP, 0, filePath.c_str(), -1, &wpath[0], wlen);

  HRESULT hr = MFCreateSourceReaderFromURL(wpath.c_str(), nullptr, &reader);
  if (FAILED(hr)) {
    LOG_INFO("[SoundManager] ファイルオープン失敗: %s (hr=0x%08X)\n",
             filePath.c_str(), hr);
    return false;
  }

  // PCM 形式を指定してストリーム出力をリクエスト
  const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
  ComPtr<IMFMediaType> partialType;
  hr = MFCreateMediaType(&partialType);
  if (SUCCEEDED(hr))
    hr = partialType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  if (SUCCEEDED(hr))
    hr = partialType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
  if (SUCCEEDED(hr))
    hr = reader->SetCurrentMediaType(stream, nullptr, partialType.Get());
  if (FAILED(hr)) {
    LOG_INFO("[SoundManager] PCM 形式の設定失敗: %s\n", filePath.c_str());
    return false;
  }

  // デコードされたオーディオフォーマット情報の取得
  ComPtr<IMFMediaType> uncompressedType;
  WAVEFORMATEX *pWaveFormat = nullptr;
  UINT32 formatSize = 0;
  hr = reader->GetCurrentMediaType(stream, &uncompressedType);
  if (SUCCEEDED(hr))
    hr = MFCreateWaveFormatExFromMFMediaType(uncompressedType.Get(),
                                             &pWaveFormat, &formatSize);
  if (FAILED(hr) || !pWaveFormat) {
    LOG_INFO("[SoundManager] WAVEFORMATEX の取得失敗: %s\n", filePath.c_str());
    return false;
  }
  memcpy(&format, pWaveFormat, sizeof(WAVEFORMATEX));
  CoTaskMemFree(pWaveFormat);
  return true;
}

// 次のサンプルを dst の末尾へ追加する。終端またはエラーで false
static bool AppendNextSample(IMFSourceReader *reader, std::vector<BYTE> &dst) {
  ComPtr<IMFSample> sample;
  DWORD flags = 0;
  HRESULT hr = reader->ReadSample(
      static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, nullptr,
      &flags, nullptr, &sample);
  if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM))
    return false;

  if (sample) {
    ComPtr<IMFMediaBuffer> buffer;
    BYTE *bytes = nullptr;
    DWORD length = 0;
    if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) &&
        SUCCEEDED(buffer->Lock(&bytes, nullptr, &length))) {
      dst.insert(dst.end(), bytes, bytes + length);
      buffer->Unlock();
    }
  }
  return true;
}

// ─────────────────────────────────────────────
// Media Foundation を使用したオーディオファイルの読み込み
// WAV は全展開、MP3（BGM）はパスと形式だけ持ち、再生時に少しずつ展開する
// ─────────────────────────────────────────────
std::unique_ptr<AudioData>
SoundManager::LoadAudioFile(const std::string &filePath) {
  ComPtr<IMFSourceReader> reader;
  auto audio = std::make_unique<AudioData>();
  if (!OpenPcmReader(filePath, reader, audio->format))
    return nullptr;

  const size_t dot = filePath.find_last_of('.');
  if (dot != std::string::npos && _stricmp(filePath.c_str() + dot, ".mp3") == 0) {
    audio->streamPath = filePath;
    return audio;
  }

  while (AppendNextSample(reader.Get(), audio->buffer)) {
  }

  LOG_INFO("[SoundManager] ロード成功: %s (%zu bytes, %u Hz, %u ch)\n",
           filePath.c_str(), audio->buffer.size(), audio->format.nSamplesPerSec,
           audio->format.nChannels);

  return audio;
}

// ─────────────────────────────────────────────
// BGM ストリーミング（専用スレッド）
// ─────────────────────────────────────────────
void SoundManager::StreamBGM(std::string filePath, bool loop,
                             IXAudio2SourceVoice *voice) {
  const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    ComPtr<IMFSourceReader> reader;
    WAVEFORMATEX format = {};
    bool end = !OpenPcmReader(filePath, reader, format);
    int index = 0;

    while (!end && !m_StreamStop.load()) {
      XAUDIO2_VOICE_STATE state;
      voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
      // 予約は最大 (面数-1) まで。残り1面が書き込み先になる
      if (state.BuffersQueued >= STREAM_BUFFER_COUNT - 1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        continue;
      }

      std::vector<BYTE> &chunk = m_StreamBuffers[index];
      chunk.clear();
      bool rewound = false;
      while (chunk.size() < STREAM_CHUNK_BYTES) {
        if (AppendNextSample(reader.Get(), chunk)) {
          rewound = false;
          continue;
        }
        // 終端: ループなら先頭へ戻して続きを詰める
        PROPVARIANT pos = {};
        pos.vt = VT_I8;
        pos.hVal.QuadPart = 0;
        if (!loop || rewound ||
            FAILED(reader->SetCurrentPosition(GUID_NULL, pos))) {
          end = true;
          break;
        }
        rewound = true;
      }
      if (chunk.empty())
        break;

      XAUDIO2_BUFFER xBuffer = {0};
      xBuffer.AudioBytes = static_cast<UINT32>(chunk.size());
      xBuffer.pAudioData = chunk.data();
      xBuffer.Flags = end ? XAUDIO2_END_OF_STREAM : 0;
      if (FAILED(voice->SubmitSourceBuffer(&xBuffer)))
        break;
      index = (index + 1) % STREAM_BUFFER_COUNT;
    }
  }
  if (SUCCEEDED(coHr))
    CoUninitialize();
}

const std::vector<SoundManager::SoundEntry>& SoundManager::GetDefaultSoundList() {
  static const std::vector<SoundEntry> list = {
    {SoundID::BGM_TITLE, "BGM_Title.mp3"},
    {SoundID::BGM_NORMAL_STAGE, "BGM_Normal.mp3"},
    {SoundID::BGM_BOSS_STAGE, "BGM_Boss.mp3"},
    {SoundID::BGM_LOSE, "BGM_Lose.mp3"},
    {SoundID::BGM_CLEAR, "BGM_Title.mp3"},
    {SoundID::BGM_TITLE_SCREEN, "BGM_Title_UltraRacing.mp3"},
    {SoundID::SE_DECIDE, "決定ボタンを押す44.wav"},
    {SoundID::SE_HIT_ENEMY, "SE_HIT_ENEMY.wav"},
    {SoundID::SE_PARRY, "SE_PARRY.wav"},
    {SoundID::SE_THROW, "SE_THROW.wav"},
    {SoundID::SE_DODGE, "SE_PerfectDodge.wav"},
    {SoundID::SE_SLASH, "SE_SLASH.wav"},
    {SoundID::SE_HIT_WALL, "SE_HIT_ENEMY.wav"},
    {SoundID::SE_PLAYER_HIT, "SE_HIT_ENEMY.wav"},
    {SoundID::SE_GRAB, "SE_THROW.wav"},
  };
  return list;
}

bool SoundManager::HasSound(SoundID id) {
  std::lock_guard<std::mutex> lock(m_CacheMutex);
  return m_AudioCache.find(id) != m_AudioCache.end();
}

std::unique_ptr<AudioData> SoundManager::DecodeSoundCPU(const std::string &relativePath) {
  std::vector<std::string> searchPaths;
  searchPaths.push_back(relativePath);

  std::string baseName = relativePath;
  size_t lastSlash = baseName.find_last_of("/\\");
  if (lastSlash != std::string::npos) {
    baseName = baseName.substr(lastSlash + 1);
  }
  searchPaths.push_back(baseName);
  searchPaths.push_back("Assets/sound/" + baseName);
  searchPaths.push_back("Assets/" + baseName);

  for (const auto &path : searchPaths) {
    auto audio = LoadAudioFile(path);
    if (audio) {
      return audio;
    }
  }
  return nullptr;
}

void SoundManager::RegisterDecodedSound(SoundID id, std::unique_ptr<AudioData> data) {
  if (!data) return;
  std::lock_guard<std::mutex> lock(m_CacheMutex);
  m_AudioCache[id] = std::move(data);
}

// ─────────────────────────────────────────────
// サウンドの事前登録
// ─────────────────────────────────────────────
bool SoundManager::RegisterSound(SoundID id, const std::string &relativePath) {
  auto audio = DecodeSoundCPU(relativePath);
  if (!audio) {
    LOG_INFO("[SoundManager] サウンドファイルの読み込みに失敗しました: %s\n",
             relativePath.c_str());
    return false;
  }

  RegisterDecodedSound(id, std::move(audio));
  return true;
}

// ─────────────────────────────────────────────
// BGM 再生
// ─────────────────────────────────────────────
void SoundManager::PlayBGM(SoundID id, bool loop, float volumeMultiplier) {
  if (!m_XAudio2)
    return;
  if (m_CurrentBgmId == id && m_BgmVoice)
    return; // 既に同じ曲を再生中

  StopBGM();

  auto it = m_AudioCache.find(id);
  if (it == m_AudioCache.end() || !it->second) {
    LOG_INFO("[SoundManager] 指定された BGM は未登録です: %d\n",
             static_cast<int>(id));
    return;
  }

  AudioData *audio = it->second.get();
  HRESULT hr = m_XAudio2->CreateSourceVoice(&m_BgmVoice, &audio->format);
  if (FAILED(hr)) {
    LOG_INFO("[SoundManager] BGM ソースボイスの作成失敗: hr=0x%08X\n", hr);
    return;
  }

  m_CurrentBgmId = id;

  // 特定のBGMに対するベース音量補正（Loseは音源の録音レベルが低いため2.4倍に自動ブースト）
  float trackBoost = 1.0f;
  if (id == SoundID::BGM_LOSE) {
    trackBoost = 5.0f;
  }

  m_CurrentBgmMultiplier = (std::max)(0.0f, volumeMultiplier) * trackBoost;
  m_BgmVoice->SetVolume(m_BgmVolume * m_CurrentBgmMultiplier);

  if (!audio->streamPath.empty()) {
    for (auto &chunk : m_StreamBuffers)
      chunk.reserve(STREAM_CHUNK_BYTES * 2);
    m_StreamStop.store(false);
    m_BgmVoice->Start(0);
    m_StreamThread = std::thread(&SoundManager::StreamBGM, audio->streamPath,
                                 loop, m_BgmVoice);
    LOG_INFO("[SoundManager] BGM 再生開始: %d (Boost=%.1f)\n",
             static_cast<int>(id), trackBoost);
    return;
  }

  XAUDIO2_BUFFER xBuffer = {0};
  xBuffer.AudioBytes = static_cast<UINT32>(audio->buffer.size());
  xBuffer.pAudioData = audio->buffer.data();
  xBuffer.Flags = XAUDIO2_END_OF_STREAM;
  if (loop) {
    xBuffer.LoopCount = XAUDIO2_LOOP_INFINITE;
  }

  hr = m_BgmVoice->SubmitSourceBuffer(&xBuffer);
  if (SUCCEEDED(hr)) {
    m_BgmVoice->Start(0);
    LOG_INFO("[SoundManager] BGM 再生開始: %d (Boost=%.1f)\n",
             static_cast<int>(id), trackBoost);
  }
}

// ─────────────────────────────────────────────
// BGM 停止
// ─────────────────────────────────────────────
void SoundManager::StopBGM() {
  // ボイスを壊す前に供給スレッドを止める
  m_StreamStop.store(true);
  if (m_StreamThread.joinable())
    m_StreamThread.join();

  if (m_BgmVoice) {
    m_BgmVoice->Stop();
    m_BgmVoice->DestroyVoice();
    m_BgmVoice = nullptr;
    m_CurrentBgmId = static_cast<SoundID>(-1);
    m_CurrentBgmMultiplier = 1.0f;
    LOG_INFO("[SoundManager] BGM 停止\n");
  }
}

// ─────────────────────────────────────────────
// BGM 音量設定
// ─────────────────────────────────────────────
void SoundManager::SetBGMVolume(float volume) {
  m_BgmVolume = (std::max)(0.0f, (std::min)(1.0f, volume));
  if (m_BgmVoice) {
    m_BgmVoice->SetVolume(m_BgmVolume * m_CurrentBgmMultiplier);
  }
}

// ─────────────────────────────────────────────
// SE 再生（ボイスプールによるワンショット多重再生）
// ─────────────────────────────────────────────
void SoundManager::PlaySE(SoundID id, float volumeMultiplier, float pitchRatio) {
  if (!m_XAudio2)
    return;

  auto it = m_AudioCache.find(id);
  if (it == m_AudioCache.end() || !it->second) {
    return; // 未登録ならスキップ
  }

  AudioData *audio = it->second.get();

  // 1. ボイスプールから再利用可能な空きボイスを探す
  IXAudio2SourceVoice *targetVoice = nullptr;
  for (auto &pv : m_SeVoicePool) {
    if (!pv.inUse && pv.voice) {
      // フォーマットが一致しているか確認
      XAUDIO2_VOICE_DETAILS details;
      pv.voice->GetVoiceDetails(&details);
      if (details.InputSampleRate == audio->format.nSamplesPerSec &&
          details.InputChannels == audio->format.nChannels) {
        targetVoice = pv.voice;
        pv.inUse = true;
        break;
      }
    }
  }

  // 2. 空きボイスがなければ新しく生成してプールに追加
  if (!targetVoice) {
    HRESULT hr = m_XAudio2->CreateSourceVoice(&targetVoice, &audio->format);
    if (FAILED(hr)) {
      return;
    }
    PooledVoice newPv;
    newPv.voice = targetVoice;
    newPv.inUse = true;
    m_SeVoicePool.push_back(newPv);
  }

  // 音量・ピッチ設定
  float vol = (std::max)(0.0f, (std::min)(1.0f, m_SeVolume * volumeMultiplier));
  targetVoice->SetVolume(vol);
  float pitch = (std::max)(0.5f, (std::min)(2.0f, pitchRatio));
  targetVoice->SetFrequencyRatio(pitch);

  // バッファを流し込んで再生
  XAUDIO2_BUFFER xBuffer = {0};
  xBuffer.AudioBytes = static_cast<UINT32>(audio->buffer.size());
  xBuffer.pAudioData = audio->buffer.data();
  xBuffer.Flags = XAUDIO2_END_OF_STREAM;

  targetVoice->FlushSourceBuffers();
  targetVoice->SubmitSourceBuffer(&xBuffer);
  targetVoice->Start(0);
}

// ─────────────────────────────────────────────
// SE 音量設定
// ─────────────────────────────────────────────
void SoundManager::SetSEVolume(float volume) {
  m_SeVolume = (std::max)(0.0f, (std::min)(1.0f, volume));
}

// ─────────────────────────────────────────────
// EventSystem との自動連携イベント登録
// ─────────────────────────────────────────────
void SoundManager::BindEvents() {
  // ボス登場咆哮
  EventSystem::Subscribe<BossSpawnEvent>([](const BossSpawnEvent &) {
    PlaySE(SoundID::SE_BOSS_ROAR, 1.5f);
    PlayBGM(SoundID::BGM_BOSS_STAGE, true);
  });
}
