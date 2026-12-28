#pragma once

#include "../audio/AudioEngine.hpp"
#include "../audio/HlsDecoder.hpp"
#include "../core/AppState.hpp"
#include "../soundcloud/SoundCloudClient.hpp"
#include "../platform/Window.hpp"
#include "TextureCache.hpp"
#include <string>

namespace ui {

class UIManager {
public:
  UIManager(TextureCache &textureCache, audio::AudioEngine &audioEngine,
            audio::HlsDecoder &decoder,
            soundcloud::SoundCloudClient &soundCloudClient,
            platform::Window &window);
  ~UIManager() = default;

  void Render();

private:
  struct OpenArtistTab {
    int64_t artistId = 0;
    std::string artistName;
    bool open = true;
    bool setFocus = false;
  };

  void RenderTitleBar();
  void RenderSearchBar();
  void RenderTrackList();
  void RenderLikedSongs();
  void RenderSettings();
  void RenderTrackGrid(const std::vector<core::TrackInfo> &tracks,
                       const char *childId, float height);
  void RenderPlaylistGrid(const std::vector<core::PlaylistInfo> &playlists,
                          const char *childId);
  void RenderTrackCard(const core::TrackInfo &track, float cardWidth,
                       float artSize, bool isCurrentTrack);
  void RenderMarqueeText(const char *text, float maxWidth, unsigned int color);
  bool RenderClickableArtistName(int64_t artistId,
                                 const std::string &artistName,
                                 float maxWidth);
  void OpenArtistTabView(int64_t artistId, const std::string &artistName);
  void RenderArtistProfile(int64_t artistId);
  void RenderPlayerTab();
  void RenderOfflineNotice(const char *subtitle, const char *retryLabel,
                           bool *outRetryClicked);
  void RenderPlayerBar();
  bool RenderSpectrumSeekBar(int64_t trackId, float width, float height,
                             double curTime, double totalTime, bool isPlaying);
  void RenderSignalVolumeControl(float width, float height);

  std::string FormatTime(double seconds);
  std::string FormatCount(int64_t count);

  TextureCache &m_TextureCache;
  audio::AudioEngine &m_AudioEngine;
  audio::HlsDecoder &m_Decoder;
  soundcloud::SoundCloudClient &m_SoundCloudClient;
  platform::Window &m_Window;

  std::vector<OpenArtistTab> m_OpenArtistTabs;
  char m_SearchInputBuf[256] = "";
  char m_LikedFilterBuf[128] = "";
  char m_DiscordAppIdBuf[64] = "";
  bool m_DiscordAppIdInitialized = false;
  float m_SeekSliderPos = 0.0f;
  bool m_IsUserSeeking = false;
  bool m_IsVolumeDragging = false;
  float m_PlayerBarExpandT = 1.0f;
  float m_PlayerBarHeight = 90.0f;
  bool m_PlayerTabOpen = false;
  bool m_PlayerTabFocus = false;
  bool s_isDragging = false;
  POINT s_dragStartCursor = {};
  RECT s_dragStartWindowRect = {};
};

}
