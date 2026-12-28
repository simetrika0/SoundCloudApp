#include "AppState.hpp"
#include "Config.hpp"
#include "Logger.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>
#include <windows.h>

using json = nlohmann::json;

namespace core {

namespace {

std::wstring GetAppDataDir() {
  wchar_t localAppData[MAX_PATH] = {};
  DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
  if (len > 0 && len < MAX_PATH) {
    std::wstring dir = std::wstring(localAppData) + L"\\SoundCloudApp";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
  }
  return L".";
}

std::wstring GetLikedSongsFilePath() {
  return GetAppDataDir() + L"\\liked_songs.json";
}

std::wstring GetSettingsFilePath() {
  return GetAppDataDir() + L"\\settings.json";
}

std::wstring GetOfflineCacheDir() {
  std::wstring dir = GetAppDataDir() + L"\\offline_cache";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

json TrackToJson(const TrackInfo &t) {
  json j = {{"id", t.id},    {"aid", t.artistId},   {"t", t.title},
            {"a", t.artist}, {"art", t.artworkUrl}, {"d", t.durationSeconds}};
  if (!t.permalinkUrl.empty()) {
    j["pu"] = t.permalinkUrl;
  }
  return j;
}

TrackInfo JsonToTrack(const json &j) {
  TrackInfo t;
  if (!j.is_object())
    return t;
  t.id = j.value("id", int64_t{0});
  t.artistId = j.value("aid", int64_t{0});
  t.title = j.value("t", std::string{});
  t.artist = j.value("a", std::string{});
  t.artworkUrl = j.value("art", std::string{});
  t.durationSeconds = j.value("d", 0.0);
  t.permalinkUrl = j.value("pu", std::string{});
  return t;
}

}

void AppState::LoadLikedSongs() {
  std::wstring path = GetLikedSongsFilePath();
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open()) {
    return;
  }

  std::string content((std::istreambuf_iterator<char>(ifs)),
                      std::istreambuf_iterator<char>());
  ifs.close();
  if (content.empty())
    return;

  json parsed = json::parse(content, nullptr, false);
  if (parsed.is_discarded() || !parsed.is_array()) {
    Logger::Warn(
        "Failed to parse liked_songs.json; starting with empty likes.");
    return;
  }

  std::lock_guard<std::mutex> lock(m_LikedMutex);
  m_LikedSongs.clear();
  m_LikedIds.clear();
  m_LikedSongs.reserve(parsed.size());

  for (const auto &item : parsed) {
    TrackInfo t = JsonToTrack(item);
    if (t.id != 0 && m_LikedIds.insert(t.id).second) {
      if (!t.artworkUrl.empty()) {
        m_ArtworkToTrackId[t.artworkUrl] = t.id;
      }
      m_LikedSongs.push_back(std::move(t));
    }
  }

  Logger::Info("Loaded %zu liked songs.", m_LikedSongs.size());
}

bool AppState::ToggleLikeTrack(const TrackInfo &track) {
  if (track.id == 0)
    return false;

  bool nowLiked = false;
  std::vector<TrackInfo> snapshot;
  uint64_t gen = 0;

  {
    std::lock_guard<std::mutex> lock(m_LikedMutex);
    auto it = m_LikedIds.find(track.id);
    if (it != m_LikedIds.end()) {
      m_LikedIds.erase(it);
      m_LikedSongs.erase(
          std::remove_if(m_LikedSongs.begin(), m_LikedSongs.end(),
                         [&](const TrackInfo &t) { return t.id == track.id; }),
          m_LikedSongs.end());
      nowLiked = false;
    } else {
      m_LikedIds.insert(track.id);
      if (!track.artworkUrl.empty()) {
        m_ArtworkToTrackId[track.artworkUrl] = track.id;
      }
      m_LikedSongs.insert(m_LikedSongs.begin(), track);
      nowLiked = true;
    }
    snapshot = m_LikedSongs;
    gen = ++m_LikedSaveGen;
  }

  std::thread([this, snapshot = std::move(snapshot), gen]() {
    if (m_LikedSaveGen.load() != gen)
      return;

    json arr = json::array();
    for (const auto &t : snapshot) {
      arr.push_back(TrackToJson(t));
    }
    std::string payload = arr.dump();

    std::wstring path = GetLikedSongsFilePath();
    std::wstring tmpPath = path + L".tmp";

    {
      std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
      if (!ofs.is_open()) {
        Logger::Error("Failed to write temporary liked songs file.");
        return;
      }
      ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
      ofs.flush();
    }

    if (m_LikedSaveGen.load() == gen) {
      MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    } else {
      DeleteFileW(tmpPath.c_str());
    }
  }).detach();

  return nowLiked;
}

bool AppState::IsTrackLiked(int64_t trackId) const {
  if (trackId == 0)
    return false;
  std::lock_guard<std::mutex> lock(m_LikedMutex);
  return m_LikedIds.find(trackId) != m_LikedIds.end();
}

void AppState::UpdateTrackPermalink(int64_t trackId, const std::string &permalinkUrl) {
  if (trackId == 0 || permalinkUrl.empty()) return;

  {
    std::lock_guard<std::mutex> lock(m_TrackMutex);
    if (m_CurrentTrack.id == trackId && m_CurrentTrack.permalinkUrl.empty()) {
      m_CurrentTrack.permalinkUrl = permalinkUrl;
    }
  }

  std::vector<TrackInfo> snapshot;
  uint64_t gen = 0;
  bool updatedLiked = false;
  {
    std::lock_guard<std::mutex> lock(m_LikedMutex);
    for (auto &t : m_LikedSongs) {
      if (t.id == trackId && t.permalinkUrl.empty()) {
        t.permalinkUrl = permalinkUrl;
        updatedLiked = true;
        break;
      }
    }
    if (updatedLiked) {
      snapshot = m_LikedSongs;
      gen = ++m_LikedSaveGen;
    }
  }

  if (updatedLiked) {
    std::thread([this, snapshot = std::move(snapshot), gen]() {
      if (m_LikedSaveGen.load() != gen) return;
      json arr = json::array();
      for (const auto &t : snapshot) arr.push_back(TrackToJson(t));
      std::string payload = arr.dump();
      std::wstring path = GetLikedSongsFilePath();
      std::wstring tmpPath = path + L".tmp";
      {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return;
        ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        ofs.flush();
      }
      if (m_LikedSaveGen.load() == gen) {
        MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
      } else {
        DeleteFileW(tmpPath.c_str());
      }
    }).detach();
  }
}

std::vector<TrackInfo> AppState::GetLikedSongs() const {
  std::lock_guard<std::mutex> lock(m_LikedMutex);
  return m_LikedSongs;
}

void AppState::LoadSettings() {
  auto &cfg = ConfigManager::Get();
  discordEnabled.store(cfg.enableDiscordRpc);

  std::wstring path = GetSettingsFilePath();
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open())
    return;

  std::string content((std::istreambuf_iterator<char>(ifs)),
                      std::istreambuf_iterator<char>());
  ifs.close();
  if (content.empty())
    return;

  json j = json::parse(content, nullptr, false);
  if (j.is_discarded() || !j.is_object())
    return;

  if (j.contains("offlineCacheEnabled") &&
      j["offlineCacheEnabled"].is_boolean()) {
    offlineCacheEnabled.store(j["offlineCacheEnabled"].get<bool>());
  }
  if (j.contains("discordEnabled") && j["discordEnabled"].is_boolean()) {
    bool en = j["discordEnabled"].get<bool>();
    discordEnabled.store(en);
    cfg.enableDiscordRpc = en;
  }
  if (j.contains("discordAppId") && j["discordAppId"].is_string()) {
    std::string id = j["discordAppId"].get<std::string>();
    if (!id.empty()) {
      cfg.discordAppId = id;
    }
  }
  if (j.contains("hideConsole") && j["hideConsole"].is_boolean()) {
    hideConsole.store(j["hideConsole"].get<bool>());
  }
  Logger::Info("Loaded settings (offlineCache=%d, discord=%d, hideConsole=%d).",
               offlineCacheEnabled.load(), discordEnabled.load(), hideConsole.load());
}

void AppState::SaveSettingsAsync() {
  auto &cfg = ConfigManager::Get();
  json j = {{"offlineCacheEnabled", offlineCacheEnabled.load()},
            {"discordEnabled", discordEnabled.load()},
            {"discordAppId", cfg.discordAppId},
            {"hideConsole", hideConsole.load()}};
  std::string payload = j.dump();
  uint64_t gen = ++m_SettingsSaveGen;

  std::thread([this, payload = std::move(payload), gen]() {
    if (m_SettingsSaveGen.load() != gen)
      return;
    std::wstring path = GetSettingsFilePath();
    std::wstring tmpPath = path + L".tmp";
    {
      std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
      if (!ofs.is_open())
        return;
      ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
      ofs.flush();
    }
    if (m_SettingsSaveGen.load() == gen) {
      MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    } else {
      DeleteFileW(tmpPath.c_str());
    }
  }).detach();
}

#pragma pack(push, 1)
struct OfflineTrackHeader {
  char     magic[4];
  uint32_t version;
  int64_t  trackId;
  int64_t  artistId;
  double   durationSeconds;
  uint32_t titleLen;
  uint32_t artistLen;
  uint32_t artworkUrlLen;
  uint32_t imageBytesLen;
  uint64_t audioBytesLen;
};
#pragma pack(pop)

std::wstring AppState::GetOfflineTrackPath(int64_t trackId) const {
  return GetOfflineCacheDir() + L"\\" + std::to_wstring(trackId) + L".sctrk";
}

bool AppState::HasOfflineTrack(int64_t trackId) const {
  if (trackId == 0) return false;
  std::ifstream ifs(GetOfflineTrackPath(trackId), std::ios::binary);
  if (!ifs.is_open()) return false;
  OfflineTrackHeader hdr{};
  if (!ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) return false;
  return hdr.magic[0] == 'S' && hdr.magic[1] == 'C' &&
         hdr.magic[2] == 'T' && hdr.magic[3] == 'K' && hdr.version == 1;
}

bool AppState::SaveOfflineTrackPackage(const TrackInfo &track,
                                       const std::vector<uint8_t> &rawImage,
                                       const std::vector<uint8_t> &rawAudio) {
  if (track.id == 0 || rawAudio.empty()) return false;

  OfflineTrackHeader hdr{};
  hdr.magic[0] = 'S'; hdr.magic[1] = 'C'; hdr.magic[2] = 'T'; hdr.magic[3] = 'K';
  hdr.version         = 1;
  hdr.trackId         = track.id;
  hdr.artistId        = track.artistId;
  hdr.durationSeconds = track.durationSeconds;
  hdr.titleLen        = static_cast<uint32_t>(track.title.size());
  hdr.artistLen       = static_cast<uint32_t>(track.artist.size());
  hdr.artworkUrlLen   = static_cast<uint32_t>(track.artworkUrl.size());
  hdr.imageBytesLen   = static_cast<uint32_t>(rawImage.size());
  hdr.audioBytesLen   = static_cast<uint64_t>(rawAudio.size());

  std::wstring dst = GetOfflineTrackPath(track.id);
  std::wstring tmp = dst + L".tmp";

  {
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;

    ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (hdr.titleLen > 0)
      ofs.write(track.title.data(), hdr.titleLen);
    if (hdr.artistLen > 0)
      ofs.write(track.artist.data(), hdr.artistLen);
    if (hdr.artworkUrlLen > 0)
      ofs.write(track.artworkUrl.data(), hdr.artworkUrlLen);
    if (hdr.imageBytesLen > 0)
      ofs.write(reinterpret_cast<const char*>(rawImage.data()), hdr.imageBytesLen);
    ofs.write(reinterpret_cast<const char*>(rawAudio.data()), static_cast<std::streamsize>(hdr.audioBytesLen));
    ofs.flush();
    if (!ofs.good()) {
      ofs.close();
      DeleteFileW(tmp.c_str());
      return false;
    }
  }

  if (!MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    DeleteFileW(tmp.c_str());
    return false;
  }

  if (!track.artworkUrl.empty()) {
    std::lock_guard<std::mutex> lock(m_LikedMutex);
    m_ArtworkToTrackId[track.artworkUrl] = track.id;
  }

  Logger::Info("Saved offline package '%s' (%llu audio bytes, %u image bytes) -> .sctrk",
               track.title.c_str(),
               static_cast<unsigned long long>(hdr.audioBytesLen),
               hdr.imageBytesLen);
  return true;
}

bool AppState::LoadOfflineTrackAudio(int64_t trackId, std::vector<uint8_t> &outAudio) const {
  if (trackId == 0) return false;
  std::ifstream ifs(GetOfflineTrackPath(trackId), std::ios::binary);
  if (!ifs.is_open()) return false;

  OfflineTrackHeader hdr{};
  if (!ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) return false;
  if (hdr.magic[0] != 'S' || hdr.magic[1] != 'C' ||
      hdr.magic[2] != 'T' || hdr.magic[3] != 'K' || hdr.version != 1) {
    return false;
  }
  if (hdr.audioBytesLen == 0) return false;

  std::streamoff audioOffset = static_cast<std::streamoff>(sizeof(hdr)) +
                               static_cast<std::streamoff>(hdr.titleLen) +
                               static_cast<std::streamoff>(hdr.artistLen) +
                               static_cast<std::streamoff>(hdr.artworkUrlLen) +
                               static_cast<std::streamoff>(hdr.imageBytesLen);
  ifs.seekg(audioOffset, std::ios::beg);
  outAudio.resize(static_cast<size_t>(hdr.audioBytesLen));
  return static_cast<bool>(ifs.read(reinterpret_cast<char*>(outAudio.data()),
                                    static_cast<std::streamsize>(hdr.audioBytesLen)));
}

bool AppState::TryReadOfflineArtwork(const std::string &artworkUrl, std::vector<uint8_t> &outImage) const {
  if (artworkUrl.empty()) return false;
  int64_t trackId = 0;
  {
    std::lock_guard<std::mutex> lock(m_LikedMutex);
    auto it = m_ArtworkToTrackId.find(artworkUrl);
    if (it == m_ArtworkToTrackId.end()) return false;
    trackId = it->second;
  }

  std::ifstream ifs(GetOfflineTrackPath(trackId), std::ios::binary);
  if (!ifs.is_open()) return false;

  OfflineTrackHeader hdr{};
  if (!ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) return false;
  if (hdr.magic[0] != 'S' || hdr.magic[1] != 'C' ||
      hdr.magic[2] != 'T' || hdr.magic[3] != 'K' || hdr.version != 1) {
    return false;
  }
  if (hdr.imageBytesLen == 0) return false;

  std::streamoff imgOffset = static_cast<std::streamoff>(sizeof(hdr)) +
                             static_cast<std::streamoff>(hdr.titleLen) +
                             static_cast<std::streamoff>(hdr.artistLen) +
                             static_cast<std::streamoff>(hdr.artworkUrlLen);
  ifs.seekg(imgOffset, std::ios::beg);
  outImage.resize(hdr.imageBytesLen);
  return static_cast<bool>(ifs.read(reinterpret_cast<char*>(outImage.data()), hdr.imageBytesLen));
}

void AppState::GetOfflineCacheStats(size_t &outTrackCount,
                                    uint64_t &outTotalBytes) const {
  outTrackCount = 0;
  outTotalBytes = 0;
  std::error_code ec;
  for (const auto &entry :
       std::filesystem::directory_iterator(GetOfflineCacheDir(), ec)) {
    if (entry.is_regular_file(ec) && entry.path().extension() == L".sctrk") {
      ++outTrackCount;
      outTotalBytes += entry.file_size(ec);
    }
  }
}

void AppState::ClearOfflineCache() {
  std::error_code ec;
  for (const auto &entry :
       std::filesystem::directory_iterator(GetOfflineCacheDir(), ec)) {
    if (entry.is_regular_file(ec)) {
      std::filesystem::remove(entry.path(), ec);
    }
  }
  Logger::Info("Offline .sctrk cache cleared.");
}

}
