#include "SoundCloudClient.hpp"
#include "../core/Config.hpp"
#include "../core/Logger.hpp"
#include <algorithm>
#include <fstream>
#include <regex>
#include <sstream>

using json = nlohmann::json;

namespace soundcloud {

namespace {

inline std::string SafeGetString(const json &j, const std::string &key,
                                 const std::string &defaultVal = "") {
  if (j.contains(key) && !j[key].is_null() && j[key].is_string()) {
    return j[key].get<std::string>();
  }
  return defaultVal;
}

inline double SafeGetDouble(const json &j, const std::string &key,
                            double defaultVal = 0.0) {
  if (j.contains(key) && !j[key].is_null() && j[key].is_number()) {
    return j[key].get<double>();
  }
  return defaultVal;
}

inline int64_t SafeGetInt64(const json &j, const std::string &key,
                            int64_t defaultVal = 0) {
  if (j.contains(key) && !j[key].is_null() && j[key].is_number()) {
    return j[key].get<int64_t>();
  }
  return defaultVal;
}

}

SoundCloudClient::SoundCloudClient(audio::HlsDecoder &decoder,
                                   audio::AudioEngine &audioEngine)
    : m_Decoder(decoder), m_AudioEngine(audioEngine) {}

SoundCloudClient::~SoundCloudClient() {
  CancelCurrentOperation();
  if (m_SearchThread.joinable())
    m_SearchThread.join();
  if (m_StreamThread.joinable())
    m_StreamThread.join();
}

void SoundCloudClient::CancelCurrentOperation() {
  m_CancelRequested.store(true);
}

bool SoundCloudClient::RefreshClientId() {
  core::Logger::Info("Attempting to auto-discover fresh SoundCloud client_id "
                     "from soundcloud.com...");
  HttpClient client;
  HttpResponse htmlResp = client.Get("https://soundcloud.com", 15);
  if (!htmlResp.success || htmlResp.text.empty()) {
    core::Logger::Error(
        "Failed to fetch soundcloud.com homepage for client_id discovery.");
    return false;
  }

  std::regex scriptRegex(
      R"regex(src="(https://a-v2\.sndcdn\.com/assets/[^"]+\.js)")regex");
  auto scriptBegin = std::sregex_iterator(htmlResp.text.begin(),
                                          htmlResp.text.end(), scriptRegex);
  auto scriptEnd = std::sregex_iterator();

  std::regex cidRegex(R"regex(client_id[:=]"([a-zA-Z0-9]{32})")regex");

  for (auto it = scriptBegin; it != scriptEnd; ++it) {
    std::string scriptUrl = (*it)[1].str();
    HttpResponse jsResp = client.Get(scriptUrl, 15);
    if (!jsResp.success || jsResp.text.empty())
      continue;

    auto cidBegin =
        std::sregex_iterator(jsResp.text.begin(), jsResp.text.end(), cidRegex);
    auto cidEnd = std::sregex_iterator();

    for (auto cit = cidBegin; cit != cidEnd; ++cit) {
      std::string candidateId = (*cit)[1].str();
      std::string testUrl =
          "https://api-v2.soundcloud.com/search/tracks?q=test&client_id=" +
          candidateId + "&limit=1";
      HttpResponse testResp = client.Get(testUrl, 10);
      if (testResp.statusCode == 200) {
        core::ConfigManager::Get().clientId = candidateId;
        core::Logger::Info("Discovered new valid client_id: %s",
                           candidateId.c_str());
        return true;
      }
    }
  }

  core::Logger::Warn("Could not find new valid client_id in assets.");
  return false;
}

void SoundCloudClient::SearchTracksAsync(const std::string &query) {
  if (query.empty())
    return;

  if (m_SearchThread.joinable()) {
    m_SearchThread.join();
  }

  core::AppState::Get().isSearching.store(true);
  core::AppState::Get().SetStatusMessage("Searching tracks for: " + query);
  core::Logger::Info("Starting track search: '%s'", query.c_str());

  m_SearchThread = std::thread(&SoundCloudClient::SearchWorker, this, query);
}

void SoundCloudClient::SearchWorker(const std::string query) {
  HttpClient client;
  auto &config = core::ConfigManager::Get();

  char *escaped = curl_easy_escape(nullptr, query.c_str(), (int)query.length());
  std::string encodedQuery = escaped ? escaped : query;
  if (escaped)
    curl_free(escaped);

  std::string searchUrl = config.apiBaseUrl +
                          "/search/tracks?q=" + encodedQuery +
                          "&client_id=" + config.clientId + "&limit=35";

  HttpResponse resp = client.Get(searchUrl);

  if (resp.statusCode == 401) {
    core::Logger::Warn(
        "Search returned 401 Unauthorized. Refreshing client_id...");
    if (RefreshClientId()) {
      searchUrl = config.apiBaseUrl + "/search/tracks?q=" + encodedQuery +
                  "&client_id=" + config.clientId + "&limit=35";
      resp = client.Get(searchUrl);
    }
  }

  core::AppState::Get().isSearching.store(false);

  if (!resp.success) {
    if (resp.statusCode == 0) {
      core::AppState::Get().isOffline.store(true);
      core::AppState::Get().SetStatusMessage("Offline Mode — No internet connection.");
    } else {
      core::AppState::Get().SetStatusMessage("Search failed: " + resp.errorMessage);
    }
    core::Logger::Error("Search request failed: HTTP %d %s", resp.statusCode,
                        resp.errorMessage.c_str());
    return;
  }
  core::AppState::Get().isOffline.store(false);

  try {
    json j = json::parse(resp.text);
    std::vector<core::TrackInfo> tracks;

    if (j.contains("collection") && j["collection"].is_array()) {
      for (const auto &item : j["collection"]) {
        core::TrackInfo track = ParseTrackItem(item);

        if (track.id != 0 && !track.transcodingsUrl.empty()) {
          tracks.push_back(std::move(track));
        }
      }
    }

    core::AppState::Get().SetSearchResults(tracks);
    core::AppState::Get().SetStatusMessage(
        "Found " + std::to_string(tracks.size()) + " tracks.");
    core::Logger::Info("Search parsed %zu tracks successfully.", tracks.size());

  } catch (const std::exception &ex) {
    core::Logger::Error("JSON parsing error during search: %s", ex.what());
    core::AppState::Get().SetStatusMessage(std::string("Parse error: ") +
                                           ex.what());
  }
}

void SoundCloudClient::PlayTrackAsync(const core::TrackInfo &track) {
  m_CancelRequested.store(true);
  if (m_StreamThread.joinable()) {
    m_StreamThread.join();
  }
  m_CancelRequested.store(false);

  core::AppState::Get().isBufferingStream.store(true);
  core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Buffering);
  core::AppState::Get().SetCurrentTrack(track);
  core::AppState::Get().SetStatusMessage("Buffering: " + track.title);
  core::Logger::Info("Preparing playback for track: '%s' (ID: %lld)",
                     track.title.c_str(), track.id);

  m_StreamThread = std::thread(&SoundCloudClient::StreamWorker, this, track);
}

void SoundCloudClient::PlayPreviousTrack() {
  auto& state = core::AppState::Get();
  core::TrackInfo prevTrack;
  if (state.TryStepHistoryBackward(prevTrack)) {
    PlayTrackAsync(prevTrack);
  }
}

void SoundCloudClient::PlayNextTrack() {
  auto& state = core::AppState::Get();
  core::TrackInfo nextTrack;
  if (state.TryStepHistoryForward(nextTrack)) {
    PlayTrackAsync(nextTrack);
    return;
  }

  if (!state.TryPopNextRelated(nextTrack)) {
    core::TrackInfo current;
    if (state.TryGetCurrentHistoryTrack(current)) {
      auto related = FetchRelatedTracks(current);
      state.ResetRelatedQueue(related);
      state.TryPopNextRelated(nextTrack);
    }
  }

  if (nextTrack.id != 0) {
    state.RecordPlayedTrack(nextTrack);
    PlayTrackAsync(nextTrack);
  }
}

std::vector<core::TrackInfo> SoundCloudClient::FetchRelatedTracks(const core::TrackInfo& track) {
    auto& config = core::ConfigManager::Get();
    HttpClient client;
    std::vector<core::TrackInfo> related;
    if (track.id == 0) return related;

    std::string url = config.apiBaseUrl + "/tracks/" + std::to_string(track.id) +
        "/related?client_id=" + config.clientId + "&limit=20";

    HttpResponse resolveResp = client.Get(url);
    if (resolveResp.statusCode == 401) {
        core::Logger::Warn(
            "Fetching resolve returned 401. Refreshing client_id...");
        if (RefreshClientId()) {
            resolveResp = client.Get(url);
        }
    }
    if (!resolveResp.success) {
        core::Logger::Error("Failed to fetching related tracks: HTTP %d %s",
            resolveResp.statusCode,
            resolveResp.errorMessage.c_str());
        return {};
    }

    auto j = nlohmann::json::parse(resolveResp.text, nullptr, false);
    if (j.is_discarded()) return related;

    const nlohmann::json* items = nullptr;
    if (j.is_object() && j.contains("collection") && j["collection"].is_array()) {
        items = &j["collection"];
    }
    else if (j.is_array()) {
        items = &j;
    }

    if (!items) return related;
    core::Logger::Info("Fetched %zu tracks successfully.", items->size());

    for (const auto& item : *items) {
        if (!item.is_object()) continue;
        core::TrackInfo info = ParseTrackItem(item);
        if (info.id != 0 && !info.transcodingsUrl.empty()) {
            related.push_back(std::move(info));
        }
    }

    return related;
}

core::TrackInfo SoundCloudClient::ParseTrackItem(const json& item) {
    core::TrackInfo track;
    if (!item.is_object() || !item.contains("id")) {
        return track;
    }

    track.id = SafeGetInt64(item, "id", 0);
    if (track.id == 0) {
        return track;
    }

    track.title = SafeGetString(item, "title", "Unknown Title");

    if (item.contains("user") && item["user"].is_object()) {
        track.artistId = SafeGetInt64(item["user"], "id", 0);
        track.artist = SafeGetString(item["user"], "username", "Unknown Artist");
    }
    else {
        track.artist = "Unknown Artist";
    }

    track.durationSeconds = SafeGetDouble(item, "duration", 0.0) / 1000.0;
    track.playbackCount = SafeGetInt64(item, "playback_count", 0);
    track.artworkUrl = SafeGetString(item, "artwork_url", "");
    track.permalinkUrl = SafeGetString(item, "permalink_url", "");
    if (item.contains("track_authorization") && item["track_authorization"].is_string()) {
        track.trackAuthorization = item["track_authorization"].get<std::string>();
    }

    if (item.contains("media") && item["media"].is_object()) {
        const auto& media = item["media"];
        if (media.contains("transcodings") && media["transcodings"].is_array()) {
            std::string bestUrl;
            int bestScore = -1;

            for (const auto& trans : media["transcodings"]) {
                if (!trans.is_object()) {
                    continue;
                }

                std::string format;
                std::string mimeType;
                if (trans.contains("format") && trans["format"].is_object()) {
                    format = SafeGetString(trans["format"], "protocol", "");
                    mimeType = SafeGetString(trans["format"], "mime_type", "");
                }
                std::string url = SafeGetString(trans, "url", "");
                if (url.empty()) {
                    continue;
                }

                int score = 0;
                if (format == "hls" && mimeType.find("audio/mp4") != std::string::npos) {
                    score = 10;
                }
                else if (format == "progressive") {
                    score = 8;
                }
                else if (format == "hls" && mimeType != "audio/mpegurl") {
                    score = 5;
                }
                else {
                    score = -1;
                }

                if (score > bestScore) {
                    bestScore = score;
                    bestUrl = url;
                }
            }

            if (!bestUrl.empty()) {
                track.transcodingsUrl = bestUrl;
            }
        }
    }

    return track;
}

void SoundCloudClient::StreamWorker(core::TrackInfo track) {
    std::vector<uint8_t> audioBuffer;
    bool success = ResolveAndDownloadStream(track, audioBuffer);

    core::AppState::Get().isBufferingStream.store(false);

    if (!success) {
        core::Logger::Error("Failed to resolve or download audio stream.");
        core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Error);
        core::AppState::Get().SetStatusMessage("Stream download error.");
        return;
    }

    auto& state = core::AppState::Get();
    if (track.permalinkUrl.empty() && track.id != 0 && !state.isOffline.load() && !m_CancelRequested.load()) {
        HttpClient client;
        auto& config = core::ConfigManager::Get();
        std::string tUrl = config.apiBaseUrl + "/tracks/" + std::to_string(track.id) +
                           "?client_id=" + config.clientId;
        HttpResponse tResp = client.Get(tUrl, 10);
        if (tResp.statusCode == 401 && RefreshClientId()) {
            tUrl = config.apiBaseUrl + "/tracks/" + std::to_string(track.id) +
                   "?client_id=" + config.clientId;
            tResp = client.Get(tUrl, 10);
        }
        if (tResp.success && !tResp.text.empty()) {
            auto tj = json::parse(tResp.text, nullptr, false);
            if (!tj.is_discarded()) {
                std::string pUrl = SafeGetString(tj, "permalink_url", "");
                if (!pUrl.empty()) {
                    state.UpdateTrackPermalink(track.id, pUrl);
                }
            }
        }
    }

    if (!state.isOffline.load() && state.IsRelatedQueueEmpty() && !m_CancelRequested.load()) {
        auto related = FetchRelatedTracks(track);
        if (!related.empty() && state.IsRelatedQueueEmpty()) {
            state.ResetRelatedQueue(related);
        }
    }
}

bool SoundCloudClient::ResolveAndDownloadStream(
    const core::TrackInfo &track, std::vector<uint8_t> &outAudioData) {
  auto &appState = core::AppState::Get();

  if (track.id != 0 && appState.LoadOfflineTrackAudio(track.id, outAudioData)) {
    core::Logger::Info("Playing '%s' directly from local .sctrk (%zu bytes).",
                       track.title.c_str(), outAudioData.size());
    m_Decoder.StartStreamFromMemory(outAudioData, track.durationSeconds);
    m_Decoder.MarkStreamComplete();
    m_AudioEngine.Play();
    appState.isBufferingStream.store(false);
    appState.SetStatusMessage("Playing (Local): " + track.title);
    return true;
  }

  bool cacheEnabled = appState.IsOfflineCacheEnabled() && appState.IsTrackLiked(track.id);
  HttpClient client;
  auto &config = core::ConfigManager::Get();

  core::TrackInfo resolvedTrack = track;
  if (resolvedTrack.transcodingsUrl.empty() && resolvedTrack.id != 0) {
    std::string trackUrl = config.apiBaseUrl + "/tracks/" + std::to_string(resolvedTrack.id) +
                           "?client_id=" + config.clientId;
    HttpResponse tResp = client.Get(trackUrl, 15);
    if (tResp.statusCode == 401 && RefreshClientId()) {
      trackUrl = config.apiBaseUrl + "/tracks/" + std::to_string(resolvedTrack.id) +
                 "?client_id=" + config.clientId;
      tResp = client.Get(trackUrl, 15);
    }
    if (tResp.success && !tResp.text.empty()) {
      auto tj = json::parse(tResp.text, nullptr, false);
      if (!tj.is_discarded()) {
        core::TrackInfo fresh = ParseTrackItem(tj);
        if (!fresh.transcodingsUrl.empty()) {
          resolvedTrack.transcodingsUrl = fresh.transcodingsUrl;
          resolvedTrack.trackAuthorization = fresh.trackAuthorization;
        }
      }
    }
  }

  if (resolvedTrack.transcodingsUrl.empty()) {
    core::Logger::Error("Track has no transcodings URL available.");
    return false;
  }

  auto buildResolveUrl = [&]() {
      std::string url = resolvedTrack.transcodingsUrl;
      if (url.empty()) {
          return std::string{};
      }
      if (url.find("client_id=") == std::string::npos) {
          url += (url.find('?') == std::string::npos ? "?client_id=" : "&client_id=") + config.clientId;
      }
      if (!resolvedTrack.trackAuthorization.empty() &&
          url.find("track_authorization=") == std::string::npos) {
          url += (url.find('?') == std::string::npos ? "?track_authorization=" : "&track_authorization=") + resolvedTrack.trackAuthorization;
      }
      return url;
  };

  HttpResponse resolveResp = client.Get(buildResolveUrl());
  if (resolveResp.statusCode == 401) {
    core::Logger::Warn(
        "Transcoding resolve returned 401. Refreshing client_id...");
    if (RefreshClientId()) {
      resolveResp = client.Get(buildResolveUrl());
    }
  }

  if (!resolveResp.success) {
    core::Logger::Error("Failed to resolve transcoding endpoint: HTTP %d %s",
                        resolveResp.statusCode,
                        resolveResp.errorMessage.c_str());
    return false;
  }

  std::string directMediaUrl;
  try {
    json j = json::parse(resolveResp.text);
    directMediaUrl = SafeGetString(j, "url", "");
  } catch (...) {
    return false;
  }

  if (directMediaUrl.empty()) {
    core::Logger::Error("Empty media URL in transcoding response.");
    return false;
  }

  if (directMediaUrl.find(".m3u8") != std::string::npos ||
      directMediaUrl.find("/hls") != std::string::npos ||
      directMediaUrl.find("playlist") != std::string::npos) {
    core::Logger::Info("Fetching HLS stream playlist (.m3u8) to RAM...");
    HttpResponse m3u8Resp = client.Get(directMediaUrl, 20);
    if (!m3u8Resp.success) {
      core::Logger::Error("Failed to fetch m3u8 playlist: HTTP %d",
                          m3u8Resp.statusCode);
      return false;
    }

    std::istringstream stream(m3u8Resp.text);
    std::string line;
    std::string initMp4Url;
    std::vector<std::string> segmentUrls;

    while (std::getline(stream, line)) {
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      if (line.empty())
        continue;

      if (line.rfind("#EXT-X-MAP:", 0) == 0) {
        size_t uriPos = line.find("URI=\"");
        if (uriPos != std::string::npos) {
          size_t start = uriPos + 5;
          size_t end = line.find('"', start);
          if (end != std::string::npos) {
            initMp4Url = line.substr(start, end - start);
          }
        }
        continue;
      }

      if (line[0] == '#')
        continue;
      segmentUrls.push_back(line);
    }

    core::Logger::Info("Found %zu HLS segments in playlist (Init map: %s).",
                       segmentUrls.size(),
                       initMp4Url.empty() ? "None" : "Present");

    outAudioData.clear();
    std::vector<uint8_t> offlineBuffer;
    bool started = false;

    if (!initMp4Url.empty()) {
        core::AppState::Get().SetStatusMessage("Buffering audio header...");
        HttpResponse initResp = client.Get(initMp4Url, 20);
        if (initResp.success && !initResp.data.empty()) {
            outAudioData.insert(outAudioData.end(), initResp.data.begin(),
                initResp.data.end());
        }
        else {
            core::Logger::Warn("Failed to download init.mp4 fragment.");
        }
    }

    for (size_t i = 0; i < segmentUrls.size(); ++i) {
        if (m_CancelRequested.load()) {
            core::Logger::Warn("Stream downloading canceled by user.");
            return false;
        }

        HttpResponse segResp = client.Get(segmentUrls[i], 20);
        if (!segResp.success || segResp.data.empty()) continue;

        if (!started) {
            outAudioData.insert(outAudioData.end(), segResp.data.begin(),
                segResp.data.end());
            if (cacheEnabled) {
                offlineBuffer = outAudioData;
            }
            m_Decoder.StartStreamFromMemory(outAudioData, track.durationSeconds);
            m_AudioEngine.Play();
            core::AppState::Get().isBufferingStream.store(false);
            core::AppState::Get().SetStatusMessage("Playing: " + track.title);
            started = true;
        }
        else {
            if (cacheEnabled) {
                offlineBuffer.insert(offlineBuffer.end(), segResp.data.begin(), segResp.data.end());
            }
            m_Decoder.AppendChunk(segResp.data);
        }
    }

    if (!started) return false;
    m_Decoder.MarkStreamComplete();

    if (cacheEnabled && !m_CancelRequested.load() && !offlineBuffer.empty() && track.id != 0) {
        std::vector<uint8_t> rawImage;
        if (!track.artworkUrl.empty()) {
            HttpResponse imgResp = client.Get(track.artworkUrl, 10);
            if (imgResp.success) rawImage = std::move(imgResp.data);
        }
        appState.SaveOfflineTrackPackage(track, rawImage, offlineBuffer);
    }
    return true;
  }
  else {
      core::Logger::Info("Detected progressive stream. Downloading to RAM...");
      HttpResponse audioResp = client.Get(directMediaUrl, 60);
      if (audioResp.success && !audioResp.data.empty()) {
          outAudioData = std::move(audioResp.data);
          m_Decoder.StartStreamFromMemory(outAudioData, track.durationSeconds);
          m_Decoder.MarkStreamComplete();
          m_AudioEngine.Play();
          core::AppState::Get().isBufferingStream.store(false);
          core::AppState::Get().SetStatusMessage("Playing: " + track.title);

          if (cacheEnabled && !m_CancelRequested.load() && track.id != 0) {
              std::vector<uint8_t> rawImage;
              if (!track.artworkUrl.empty()) {
                  HttpResponse imgResp = client.Get(track.artworkUrl, 10);
                  if (imgResp.success) rawImage = std::move(imgResp.data);
              }
              appState.SaveOfflineTrackPackage(track, rawImage, outAudioData);
          }
          return true;
      }
      return false;
  }
}

void SoundCloudClient::CacheTrackOfflineAsync(const core::TrackInfo& track) {
    if (track.id == 0 || core::AppState::Get().HasOfflineTrack(track.id)) {
        return;
    }

    std::thread([this, track]() {
        auto& appState = core::AppState::Get();
        auto& config = core::ConfigManager::Get();
        HttpClient client;

        core::TrackInfo resolved = track;
        if (resolved.transcodingsUrl.empty()) {
            std::string tUrl = config.apiBaseUrl + "/tracks/" + std::to_string(resolved.id) +
                               "?client_id=" + config.clientId;
            HttpResponse tResp = client.Get(tUrl, 15);
            if (tResp.statusCode == 401 && RefreshClientId()) {
                tUrl = config.apiBaseUrl + "/tracks/" + std::to_string(resolved.id) +
                       "?client_id=" + config.clientId;
                tResp = client.Get(tUrl, 15);
            }
            if (tResp.success && !tResp.text.empty()) {
                auto tj = json::parse(tResp.text, nullptr, false);
                if (!tj.is_discarded()) {
                    core::TrackInfo fresh = ParseTrackItem(tj);
                    if (!fresh.transcodingsUrl.empty()) {
                        resolved.transcodingsUrl = fresh.transcodingsUrl;
                        resolved.trackAuthorization = fresh.trackAuthorization;
                    }
                }
            }
        }
        if (resolved.transcodingsUrl.empty()) return;

        std::string rUrl = resolved.transcodingsUrl;
        if (rUrl.find("client_id=") == std::string::npos) {
            rUrl += (rUrl.find('?') == std::string::npos ? "?client_id=" : "&client_id=") + config.clientId;
        }
        if (!resolved.trackAuthorization.empty() && rUrl.find("track_authorization=") == std::string::npos) {
            rUrl += (rUrl.find('?') == std::string::npos ? "?track_authorization=" : "&track_authorization=") + resolved.trackAuthorization;
        }

        HttpResponse rResp = client.Get(rUrl, 15);
        if (!rResp.success) return;
        auto rj = json::parse(rResp.text, nullptr, false);
        if (rj.is_discarded()) return;
        std::string mediaUrl = SafeGetString(rj, "url", "");
        if (mediaUrl.empty()) return;

        std::vector<uint8_t> audioBytes;
        if (mediaUrl.find(".m3u8") != std::string::npos ||
            mediaUrl.find("/hls") != std::string::npos ||
            mediaUrl.find("playlist") != std::string::npos) {
            HttpResponse m3u8Resp = client.Get(mediaUrl, 20);
            if (!m3u8Resp.success) return;

            std::istringstream ss(m3u8Resp.text);
            std::string line, initUrl;
            std::vector<std::string> segUrls;
            while (std::getline(ss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                if (line.rfind("#EXT-X-MAP:", 0) == 0) {
                    size_t p = line.find("URI=\"");
                    if (p != std::string::npos) {
                        size_t e = line.find('"', p + 5);
                        if (e != std::string::npos) initUrl = line.substr(p + 5, e - (p + 5));
                    }
                    continue;
                }
                if (line[0] == '#') continue;
                segUrls.push_back(line);
            }

            if (!initUrl.empty()) {
                HttpResponse initResp = client.Get(initUrl, 20);
                if (initResp.success) {
                    audioBytes.insert(audioBytes.end(), initResp.data.begin(), initResp.data.end());
                }
            }
            for (const auto& su : segUrls) {
                HttpResponse segResp = client.Get(su, 20);
                if (segResp.success && !segResp.data.empty()) {
                    audioBytes.insert(audioBytes.end(), segResp.data.begin(), segResp.data.end());
                }
            }
        } else {
            HttpResponse aResp = client.Get(mediaUrl, 60);
            if (aResp.success) audioBytes = std::move(aResp.data);
        }

        if (audioBytes.empty()) return;

        std::vector<uint8_t> imageBytes;
        if (!resolved.artworkUrl.empty()) {
            HttpResponse imgResp = client.Get(resolved.artworkUrl, 10);
            if (imgResp.success) imageBytes = std::move(imgResp.data);
        }

        appState.SaveOfflineTrackPackage(resolved, imageBytes, audioBytes);
    }).detach();
}

void SoundCloudClient::FetchArtistProfileAsync(int64_t artistId, const std::string& artistName) {
    if (artistId == 0) return;

    core::ArtistProfile loadingProfile;
    loadingProfile.id = artistId;
    loadingProfile.username = artistName;
    loadingProfile.isLoading = true;
    loadingProfile.loaded = false;
    core::AppState::Get().SetArtistProfile(loadingProfile);

    core::Logger::Info("Fetching artist profile for '%s' (ID: %lld)...", artistName.c_str(), artistId);
    std::thread(&SoundCloudClient::ArtistProfileWorker, this, artistId, artistName).detach();
}

void SoundCloudClient::ArtistProfileWorker(int64_t artistId, std::string artistName) {
    HttpClient client;
    auto& config = core::ConfigManager::Get();

    bool anyConnectionError = false;
    auto fetchJson = [&](const std::string& pathWithSep) -> json {
        std::string url = config.apiBaseUrl + pathWithSep + "client_id=" + config.clientId;
        HttpResponse resp = client.Get(url, 15);
        if (resp.statusCode == 401 && RefreshClientId()) {
            url = config.apiBaseUrl + pathWithSep + "client_id=" + config.clientId;
            resp = client.Get(url, 15);
        }
        if (!resp.success) {
            if (resp.statusCode == 0) {
                anyConnectionError = true;
            }
            return json();
        }
        core::AppState::Get().isOffline.store(false);
        if (resp.text.empty()) {
            return json();
        }
        auto parsed = json::parse(resp.text, nullptr, false);
        return parsed.is_discarded() ? json() : parsed;
    };

    auto upgradeArtwork = [](std::string url) -> std::string {
        size_t pos = url.find("-large.");
        if (pos != std::string::npos) {
            url.replace(pos, 7, "-t500x500.");
        }
        return url;
    };

    auto parseTrackList = [&](const json& j) -> std::vector<core::TrackInfo> {
        std::vector<core::TrackInfo> list;
        if (j.is_object() && j.contains("collection") && j["collection"].is_array()) {
            for (const auto& item : j["collection"]) {
                core::TrackInfo t = ParseTrackItem(item);
                if (t.id != 0 && !t.transcodingsUrl.empty()) {
                    list.push_back(std::move(t));
                }
            }
        }
        return list;
    };

    auto parsePlaylistList = [&](const json& j, bool forceAlbum) -> std::vector<core::PlaylistInfo> {
        std::vector<core::PlaylistInfo> list;
        if (!j.is_object() || !j.contains("collection") || !j["collection"].is_array()) {
            return list;
        }
        for (const auto& item : j["collection"]) {
            if (!item.is_object()) continue;
            core::PlaylistInfo pl;
            pl.id = SafeGetInt64(item, "id", 0);
            if (pl.id == 0) continue;
            pl.title = SafeGetString(item, "title", "Untitled");
            pl.artworkUrl = SafeGetString(item, "artwork_url", "");
            pl.trackCount = static_cast<int>(SafeGetInt64(item, "track_count", 0));
            pl.isAlbum = forceAlbum || (item.contains("is_album") && item["is_album"].is_boolean() && item["is_album"].get<bool>());

            if (item.contains("tracks") && item["tracks"].is_array()) {
                for (const auto& tItem : item["tracks"]) {
                    core::TrackInfo t = ParseTrackItem(tItem);
                    if (t.id != 0 && !t.transcodingsUrl.empty()) {
                        if (pl.artworkUrl.empty() && !t.artworkUrl.empty()) {
                            pl.artworkUrl = t.artworkUrl;
                        }
                        pl.tracks.push_back(std::move(t));
                    }
                }
            }
            if (pl.trackCount == 0) {
                pl.trackCount = static_cast<int>(pl.tracks.size());
            }
            list.push_back(std::move(pl));
        }
        return list;
    };

    core::ArtistProfile profile;
    profile.id = artistId;
    profile.username = artistName;

    std::string userPrefix = "/users/" + std::to_string(artistId);

    json userJson = fetchJson(userPrefix + "?");
    if (userJson.is_object() && userJson.contains("id")) {
        profile.username = SafeGetString(userJson, "username", artistName);
        profile.fullName = SafeGetString(userJson, "full_name", "");
        profile.avatarUrl = upgradeArtwork(SafeGetString(userJson, "avatar_url", ""));
        profile.city = SafeGetString(userJson, "city", "");
        profile.countryCode = SafeGetString(userJson, "country_code", "");
        profile.description = SafeGetString(userJson, "description", "");
        profile.followersCount = SafeGetInt64(userJson, "followers_count", 0);
        profile.followingsCount = SafeGetInt64(userJson, "followings_count", 0);
        profile.trackCount = SafeGetInt64(userJson, "track_count", 0);

        if (userJson.contains("visuals") && userJson["visuals"].is_object()) {
            const auto& visObj = userJson["visuals"];
            if (visObj.contains("visuals") && visObj["visuals"].is_array() && !visObj["visuals"].empty()) {
                const auto& firstVis = visObj["visuals"][0];
                if (firstVis.is_object()) {
                    profile.bannerUrl = SafeGetString(firstVis, "visual_url", "");
                }
            }
        }
    } else {
        if (anyConnectionError) {
            profile.isOffline = true;
            profile.isLoading = false;
            profile.errorMessage = "OFFLINE MODE";
            core::AppState::Get().isOffline.store(true);
            core::AppState::Get().SetArtistProfile(profile);
            return;
        }
        profile.errorMessage = "Failed to load artist info.";
    }

    profile.allTracks = parseTrackList(fetchJson(userPrefix + "/tracks?limit=30&"));

    profile.popularTracks = parseTrackList(fetchJson(userPrefix + "/toptracks?limit=20&"));
    if (profile.popularTracks.empty() && !profile.allTracks.empty()) {
        profile.popularTracks = profile.allTracks;
        std::sort(profile.popularTracks.begin(), profile.popularTracks.end(),
                  [](const core::TrackInfo& a, const core::TrackInfo& b) {
                      return a.playbackCount > b.playbackCount;
                  });
    }

    profile.albums = parsePlaylistList(fetchJson(userPrefix + "/albums?limit=20&"), true);

    profile.playlists = parsePlaylistList(fetchJson(userPrefix + "/playlists_without_albums?limit=20&"), false);

    json likesJson = fetchJson(userPrefix + "/likes?limit=15&");
    if (likesJson.is_object() && likesJson.contains("collection") && likesJson["collection"].is_array()) {
        for (const auto& likeItem : likesJson["collection"]) {
            if (!likeItem.is_object()) continue;
            if (likeItem.contains("track") && likeItem["track"].is_object()) {
                core::TrackInfo t = ParseTrackItem(likeItem["track"]);
                if (t.id != 0 && !t.transcodingsUrl.empty()) {
                    profile.likedTracks.push_back(std::move(t));
                }
            }
        }
    }

    profile.isLoading = false;
    profile.loaded = true;
    core::AppState::Get().SetArtistProfile(profile);
    core::Logger::Info("Loaded artist profile '%s': %zu tracks, %zu popular, %zu albums, %zu playlists, %zu likes.",
                       profile.username.c_str(),
                       profile.allTracks.size(),
                       profile.popularTracks.size(),
                       profile.albums.size(),
                       profile.playlists.size(),
                       profile.likedTracks.size());
}

}
