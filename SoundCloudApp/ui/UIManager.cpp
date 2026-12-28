#include "UIManager.hpp"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <utility>
#include "../core/Config.hpp"
#include "../core/Logger.hpp"
#include "../platform/DiscordRpc.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace ui {

static constexpr float kTitleBarH           = 36.0f;
static constexpr float kBtnW                = 36.0f;
static constexpr float kPlayerBarCollapsedH = 48.0f;
static constexpr float kPlayerBarExpandedH  = 90.0f;

static bool PushHeadingFont() {
    auto& fonts = ImGui::GetIO().Fonts->Fonts;
    if (fonts.Size > 1 && fonts[1] != nullptr) {
        ImGui::PushFont(fonts[1]);
        return true;
    }
    ImGui::SetWindowFontScale(1.30f);
    return false;
}

static void PopHeadingFont(bool pushed) {
    if (pushed) {
        ImGui::PopFont();
    } else {
        ImGui::SetWindowFontScale(1.0f);
    }
}

UIManager::UIManager(TextureCache& textureCache,
                     audio::AudioEngine& audioEngine,
                     audio::HlsDecoder& decoder,
                     soundcloud::SoundCloudClient& soundCloudClient,
                     platform::Window& window)
    : m_TextureCache(textureCache),
      m_AudioEngine(audioEngine),
      m_Decoder(decoder),
      m_SoundCloudClient(soundCloudClient),
      m_Window(window) {}

std::string UIManager::FormatTime(double seconds) {
    if (seconds < 0.0) seconds = 0.0;
    int totalSec = static_cast<int>(seconds);
    int mins = totalSec / 60;
    int secs = totalSec % 60;
    char buf[32];
    snprintf(buf, sizeof(buf), "%02d:%02d", mins, secs);
    return std::string(buf);
}

void UIManager::RenderTitleBar() {
    ImGuiIO& io = ImGui::GetIO();
    const float totalW = io.DisplaySize.x;
    const float btnAreaW = kBtnW * 3.0f;

    ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));

    ImGui::InvisibleButton("##drag", ImVec2(totalW - btnAreaW, kTitleBarH));

    if (ImGui::IsItemActivated()) {
        s_isDragging = true;
        GetCursorPos(&s_dragStartCursor);
        GetWindowRect(m_Window.GetHwnd(), &s_dragStartWindowRect);
    }

    if (s_isDragging) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            s_isDragging = false;
        }
        else {
            POINT cur = {};
            GetCursorPos(&cur);

            int dx = cur.x - s_dragStartCursor.x;
            int dy = cur.y - s_dragStartCursor.y;

            SetWindowPos(
                m_Window.GetHwnd(),
                nullptr,
                s_dragStartWindowRect.left + dx,
                s_dragStartWindowRect.top + dy,
                0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS
            );
        }
    }

    bool hf = PushHeadingFont();
    ImGui::SetCursorPos(ImVec2(12.0f, (kTitleBarH - ImGui::GetTextLineHeight()) * 0.5f));
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.1f, 1.0f), "SoundCloud Desktop");
    PopHeadingFont(hf);

    ImGui::SetCursorPos(ImVec2(totalW - btnAreaW, 0.0f));

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   ImVec2(0.0f, 0.0f));

    if (ImGui::Button(" _ ##min", ImVec2(kBtnW, kTitleBarH)))
        m_Window.Minimize();
    ImGui::SameLine();

    if (ImGui::Button(" \xE2\x96\xA1 ##max", ImVec2(kBtnW, kTitleBarH)))
        m_Window.ToggleMaximize();
    ImGui::SameLine();

    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.1f, 0.1f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(1.00f, 0.0f, 0.0f, 1.0f));
    if (ImGui::Button(" X ##close", ImVec2(kBtnW, kTitleBarH)))
        m_Window.RequestClose();
    ImGui::PopStyleColor(2);

    ImGui::PopStyleVar(2);

    ImGui::Separator();
}

void UIManager::Render() {
    ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(io.DisplaySize);

    ImGuiWindowFlags rootFlags =
        ImGuiWindowFlags_NoTitleBar  |
        ImGuiWindowFlags_NoResize    |
        ImGuiWindowFlags_NoMove      |
        ImGuiWindowFlags_NoCollapse  |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##root", nullptr, rootFlags);
    ImGui::PopStyleVar(3);

    RenderTitleBar();

    {
        bool mouseInWin = (io.MousePos.x >= 0.0f && io.MousePos.y >= 0.0f &&
                           io.MousePos.x <= io.DisplaySize.x && io.MousePos.y <= io.DisplaySize.y);
        float triggerMargin = (m_PlayerBarExpandT > 0.5f) ? 14.0f : 24.0f;
        bool nearBar = mouseInWin && (io.MousePos.y >= io.DisplaySize.y - (m_PlayerBarHeight + triggerMargin));
        bool keepExpanded = nearBar || m_IsUserSeeking || m_IsVolumeDragging;

        float targetT = keepExpanded ? 1.0f : 0.0f;
        float dt = (std::min)(io.DeltaTime, 0.05f);
        float speed = (targetT > m_PlayerBarExpandT) ? 12.0f : 7.5f;
        m_PlayerBarExpandT += (targetT - m_PlayerBarExpandT) * (1.0f - std::exp(-speed * dt));
        if (std::fabs(targetT - m_PlayerBarExpandT) < 0.002f) {
            m_PlayerBarExpandT = targetT;
        }
        m_PlayerBarHeight = kPlayerBarCollapsedH + (kPlayerBarExpandedH - kPlayerBarCollapsedH) * m_PlayerBarExpandT;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 4.0f));
    if (ImGui::BeginTabBar("##MainTabBar", ImGuiTabBarFlags_AutoSelectNewTabs)) {
        if (ImGui::BeginTabItem("Browse")) {
            RenderSearchBar();
            ImGui::Separator();
            RenderTrackList();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Liked Songs")) {
            RenderLikedSongs();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Settings")) {
            RenderSettings();
            ImGui::EndTabItem();
        }

        if (m_PlayerTabOpen) {
            ImGuiTabItemFlags pFlags = m_PlayerTabFocus ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
            m_PlayerTabFocus = false;
            if (ImGui::BeginTabItem("Player", &m_PlayerTabOpen, pFlags)) {
                RenderPlayerTab();
                ImGui::EndTabItem();
            }
        }

        for (size_t i = 0; i < m_OpenArtistTabs.size(); ++i) {
            auto& tab = m_OpenArtistTabs[i];
            std::string tabLabel = "User: " + tab.artistName + "##artist_tab_" + std::to_string(tab.artistId);
            ImGuiTabItemFlags tabFlags = tab.setFocus ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
            tab.setFocus = false;

            if (ImGui::BeginTabItem(tabLabel.c_str(), &tab.open, tabFlags)) {
                RenderArtistProfile(tab.artistId);
                ImGui::EndTabItem();
            }
        }

        m_OpenArtistTabs.erase(
            std::remove_if(m_OpenArtistTabs.begin(), m_OpenArtistTabs.end(),
                           [](const OpenArtistTab& t) { return !t.open; }),
            m_OpenArtistTabs.end()
        );

        ImGui::EndTabBar();
    }
    ImGui::PopStyleVar();

    ImGui::SetCursorPos(ImVec2(0.0f, io.DisplaySize.y - m_PlayerBarHeight));
    RenderPlayerBar();

    ImGui::End();
}

void UIManager::RenderSearchBar() {
    ImGui::Spacing();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 140.0f);

    bool searchSubmitted = ImGui::InputTextWithHint(
        "##search_input", "Search tracks, artists, or genres...",
        m_SearchInputBuf, sizeof(m_SearchInputBuf),
        ImGuiInputTextFlags_EnterReturnsTrue
    );

    ImGui::SameLine();
    bool buttonPressed = ImGui::Button("Search", ImVec2(120.0f, 0));

    if ((searchSubmitted || buttonPressed) && strlen(m_SearchInputBuf) > 0)
        m_SoundCloudClient.SearchTracksAsync(m_SearchInputBuf);

    if (core::AppState::Get().isSearching.load()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "[Searching...]");
    }
    ImGui::Spacing();
}

void UIManager::RenderOfflineNotice(const char* subtitle, const char* retryLabel, bool* outRetryClicked) {
    if (outRetryClicked) *outRetryClicked = false;

    float availW = ImGui::GetContentRegionAvail().x;
    float availH = ImGui::GetContentRegionAvail().y;
    constexpr float kCardW = 460.0f;
    constexpr float kCardH = 164.0f;
    float w = (std::min)(kCardW, (std::max)(260.0f, availW - 32.0f));

    ImGui::SetCursorPos(ImVec2(
        (std::max)(12.0f, (availW - w) * 0.5f),
        (std::max)(20.0f, (availH - kCardH) * 0.42f)
    ));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.11f, 0.14f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(1.0f, 0.35f, 0.05f, 0.55f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 20.0f));

    ImGui::BeginChild("##OfflineNoticeCard", ImVec2(w, kCardH), true, ImGuiWindowFlags_NoScrollbar);

    bool hf = PushHeadingFont();
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.10f, 1.0f), "OFFLINE MODE");
    PopHeadingFont(hf);

    ImGui::Spacing();
    ImGui::TextWrapped("%s", subtitle);
    ImGui::Dummy(ImVec2(0.0f, 12.0f));

    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 0.33f, 0.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.44f, 0.12f, 1.0f));
    if (ImGui::Button(retryLabel, ImVec2(120.0f, 28.0f))) {
        if (outRetryClicked) *outRetryClicked = true;
    }
    ImGui::PopStyleColor(2);

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void UIManager::RenderTrackList() {
    auto results = core::AppState::Get().GetSearchResults();
    bool isOffline = core::AppState::Get().isOffline.load();
    float barTopY = ImGui::GetIO().DisplaySize.y - m_PlayerBarHeight;
    float contentHeight = (std::max)(40.0f, barTopY - ImGui::GetCursorScreenPos().y);

    if (results.empty()) {
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        ImGui::BeginChild("TrackListChild", ImVec2(0, contentHeight), false);
        if (isOffline) {
            bool retry = false;
            RenderOfflineNotice(
                "No internet connection detected. Saved tracks in Liked Songs (.sctrk) can still be played locally.",
                "Retry", &retry
            );
            if (retry) {
                std::string q = strlen(m_SearchInputBuf) > 0 ? m_SearchInputBuf : "Chillout";
                m_SoundCloudClient.SearchTracksAsync(q);
            }
        } else {
            ImGui::Spacing();
            ImGui::TextDisabled("No tracks loaded. Enter a search query above to discover music.");
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return;
    }

    if (isOffline) {
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.10f, 1.0f), "OFFLINE MODE");
        ImGui::SameLine();
        ImGui::TextDisabled("- No internet connection. Showing previous results.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Retry##browse_retry")) {
            std::string q = strlen(m_SearchInputBuf) > 0 ? m_SearchInputBuf : "Chillout";
            m_SoundCloudClient.SearchTracksAsync(q);
        }
        contentHeight = (std::max)(40.0f, barTopY - ImGui::GetCursorScreenPos().y);
    }

    RenderTrackGrid(results, "TrackListChild", contentHeight);
}

void UIManager::RenderLikedSongs() {
    auto& state = core::AppState::Get();
    auto allLiked = state.GetLikedSongs();
    float barTopY = ImGui::GetIO().DisplaySize.y - m_PlayerBarHeight;
    float totalH = (std::max)(40.0f, barTopY - ImGui::GetCursorScreenPos().y);

    constexpr float kHeaderH = 92.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 hMin = ImGui::GetCursorScreenPos();
    float hW = ImGui::GetContentRegionAvail().x;
    ImVec2 hMax(hMin.x + hW, hMin.y + kHeaderH);

    dl->AddRectFilledMultiColor(
        hMin, hMax,
        IM_COL32(72, 28, 12, 255),
        IM_COL32(28, 24, 28, 255),
        IM_COL32(20, 20, 24, 255),
        IM_COL32(42, 20, 14, 255)
    );
    dl->AddRect(hMin, hMax, IM_COL32(60, 42, 34, 180), 0.0f);

    constexpr float kBadgeSize = 56.0f;
    ImVec2 bMin(hMin.x + 18.0f, hMin.y + (kHeaderH - kBadgeSize) * 0.5f);
    ImVec2 bMax(bMin.x + kBadgeSize, bMin.y + kBadgeSize);
    dl->AddRectFilled(bMin, bMax, IM_COL32(255, 85, 0, 255), 0.0f);
    ImVec2 hc((bMin.x + bMax.x) * 0.5f, (bMin.y + bMax.y) * 0.5f);
    float hs = 1.55f;
    dl->AddCircleFilled(ImVec2(hc.x - 3.6f * hs, hc.y - 2.0f * hs), 4.1f * hs, IM_COL32_WHITE, 16);
    dl->AddCircleFilled(ImVec2(hc.x + 3.6f * hs, hc.y - 2.0f * hs), 4.1f * hs, IM_COL32_WHITE, 16);
    dl->AddTriangleFilled(
        ImVec2(hc.x - 7.4f * hs, hc.y - 0.5f * hs),
        ImVec2(hc.x + 7.4f * hs, hc.y - 0.5f * hs),
        ImVec2(hc.x, hc.y + 7.2f * hs),
        IM_COL32_WHITE
    );

    size_t offlineReadyCount = 0;
    for (const auto& t : allLiked) {
        if (state.HasOfflineTrack(t.id)) ++offlineReadyCount;
    }

    float titleX = bMax.x + 18.0f;
    ImGui::SetCursorScreenPos(ImVec2(titleX, bMin.y + 4.0f));
    bool hf = PushHeadingFont();
    ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), "Liked Songs");
    PopHeadingFont(hf);

    ImGui::SetCursorScreenPos(ImVec2(titleX, bMin.y + 34.0f));
    if (offlineReadyCount > 0) {
        ImGui::TextColored(ImVec4(0.82f, 0.82f, 0.86f, 1.0f),
                           "%zu tracks  |  %zu saved offline (.sctrk)",
                           allLiked.size(), offlineReadyCount);
    } else {
        ImGui::TextDisabled("%zu tracks", allLiked.size());
    }

    float rightControlsW = (std::min)(340.0f, hW * 0.42f);
    if (hW > 520.0f) {
        float ctrlX = hMax.x - rightControlsW - 18.0f;
        float ctrlY = hMin.y + (kHeaderH - 28.0f) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(ctrlX, ctrlY));
        ImGui::SetNextItemWidth(rightControlsW - 108.0f);
        ImGui::InputTextWithHint("##liked_filter", "Filter liked songs...",
                                 m_LikedFilterBuf, sizeof(m_LikedFilterBuf));
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 0.33f, 0.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.44f, 0.12f, 1.0f));
        if (ImGui::Button("Play All", ImVec2(100.0f, 0.0f)) && !allLiked.empty()) {
            state.RecordPlayedTrack(allLiked[0]);
            std::vector<core::TrackInfo> rest(allLiked.begin() + 1, allLiked.end());
            state.ResetRelatedQueue(rest);
            m_SoundCloudClient.PlayTrackAsync(allLiked[0]);
        }
        ImGui::PopStyleColor(2);
    }

    ImGui::SetCursorScreenPos(ImVec2(hMin.x, hMax.y + 10.0f));
    float gridHeight = (std::max)(40.0f, barTopY - ImGui::GetCursorScreenPos().y);

    if (allLiked.empty()) {
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        ImGui::BeginChild("LikedSongsChild", ImVec2(0, gridHeight), false);
        ImGui::Spacing();
        ImGui::TextDisabled("No liked songs yet. Click the heart icon on the player bar to save tracks here.");
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return;
    }

    std::vector<core::TrackInfo> filtered;
    if (m_LikedFilterBuf[0] == '\0') {
        filtered = std::move(allLiked);
    } else {
        std::string needle(m_LikedFilterBuf);
        std::transform(needle.begin(), needle.end(), needle.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (const auto& t : allLiked) {
            std::string hayTitle = t.title;
            std::string hayArtist = t.artist;
            std::transform(hayTitle.begin(), hayTitle.end(), hayTitle.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::transform(hayArtist.begin(), hayArtist.end(), hayArtist.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (hayTitle.find(needle) != std::string::npos ||
                hayArtist.find(needle) != std::string::npos) {
                filtered.push_back(t);
            }
        }
    }

    (void)totalH;
    RenderTrackGrid(filtered, "LikedSongsChild", gridHeight);
}

void UIManager::RenderSettings() {
    auto& state = core::AppState::Get();
    float barTopY = ImGui::GetIO().DisplaySize.y - m_PlayerBarHeight;
    float contentHeight = (std::max)(40.0f, barTopY - ImGui::GetCursorScreenPos().y);

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::BeginChild("SettingsChild", ImVec2(0, contentHeight), false);

    float availW = ImGui::GetContentRegionAvail().x;
    float cardW  = (std::min)(760.0f, availW - 24.0f);
    float padX   = (std::max)(12.0f, (availW - cardW) * 0.5f);

    ImGui::Dummy(ImVec2(0.0f, 12.0f));
    ImGui::SetCursorPosX(padX);
    bool hf = PushHeadingFont();
    ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), "Settings");
    PopHeadingFont(hf);
    ImGui::SetCursorPosX(padX);
    ImGui::TextDisabled("Configure offline storage and Discord Rich Presence");
    ImGui::Dummy(ImVec2(0.0f, 12.0f));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.11f, 0.14f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(0.22f, 0.22f, 0.27f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 16.0f));

    ImGui::SetCursorPosX(padX);
    ImGui::BeginChild("##SettingsOfflineCard", ImVec2(cardW, 152.0f), true);

    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.10f, 1.0f), "OFFLINE STORAGE (.SCTRK)");
    ImGui::Spacing();

    bool cacheEnabled = state.IsOfflineCacheEnabled();
    if (ImGui::Checkbox("Save liked songs for offline listening", &cacheEnabled)) {
        state.SetOfflineCacheEnabled(cacheEnabled);
    }
    ImGui::TextDisabled("Liked songs (audio + cover art) are packaged into .sctrk files.");
    ImGui::TextDisabled("Saved songs automatically play from your PC without network requests.");

    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    size_t cachedCount = 0;
    uint64_t cachedBytes = 0;
    state.GetOfflineCacheStats(cachedCount, cachedBytes);
    double cachedMB = static_cast<double>(cachedBytes) / (1024.0 * 1024.0);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Local Cache: %zu tracks (%.2f MB)", cachedCount, cachedMB);

    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 115.0f + ImGui::GetCursorPosX() - 8.0f);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.75f, 0.18f, 0.18f, 1.0f));
    if (ImGui::Button("Clear Cache", ImVec2(115.0f, 0.0f))) {
        state.ClearOfflineCache();
    }
    ImGui::PopStyleColor();

    ImGui::EndChild();

    ImGui::Dummy(ImVec2(0.0f, 14.0f));

    ImGui::SetCursorPosX(padX);
    ImGui::BeginChild("##SettingsDiscordCard", ImVec2(cardW, 168.0f), true);

    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.10f, 1.0f), "DISCORD RICH PRESENCE");

    bool isConnected = platform::DiscordRpc::Get().IsConnected();
    ImGui::SameLine(cardW - 130.0f);
    if (isConnected) {
        ImGui::TextColored(ImVec4(0.35f, 0.88f, 0.40f, 1.0f), "● Connected");
    } else {
        ImGui::TextDisabled("○ Disconnected");
    }

    ImGui::Spacing();

    if (!m_DiscordAppIdInitialized) {
        std::string curId = platform::DiscordRpc::Get().GetApplicationId();
        if (curId.empty()) {
            curId = core::ConfigManager::Get().discordAppId;
        }
        strncpy_s(m_DiscordAppIdBuf, sizeof(m_DiscordAppIdBuf), curId.c_str(), _TRUNCATE);
        m_DiscordAppIdInitialized = true;
    }

    bool discordEnabled = state.IsDiscordEnabled();
    if (ImGui::Checkbox("Enable Discord Rich Presence (Listening Type 2)", &discordEnabled)) {
        state.SetDiscordEnabled(discordEnabled);
        core::ConfigManager::Get().enableDiscordRpc = discordEnabled;
        if (discordEnabled) {
            std::string idToUse = strlen(m_DiscordAppIdBuf) > 0
                ? std::string(m_DiscordAppIdBuf)
                : core::ConfigManager::Get().discordAppId;
            platform::DiscordRpc::Get().Init(idToUse);
        } else {
            platform::DiscordRpc::Get().Shutdown();
        }
    }
    ImGui::TextDisabled("Shows current track, artwork, and live progress bar on your Discord profile.");

    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    ImGui::TextDisabled("Application ID (Discord Developer Portal):");
    float btnW = 140.0f;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - btnW - 10.0f);
    ImGui::InputText("##settings_discord_app_id", m_DiscordAppIdBuf, sizeof(m_DiscordAppIdBuf));
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 0.33f, 0.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.44f, 0.12f, 1.0f));
    if (ImGui::Button("Apply & Connect", ImVec2(btnW, 0.0f))) {
        core::ConfigManager::Get().discordAppId = m_DiscordAppIdBuf;
        state.SetDiscordEnabled(true);
        core::ConfigManager::Get().enableDiscordRpc = true;
        platform::DiscordRpc::Get().SetApplicationId(m_DiscordAppIdBuf);
    }
    ImGui::PopStyleColor(2);

    ImGui::EndChild();

    ImGui::Dummy(ImVec2(0.0f, 14.0f));

    ImGui::SetCursorPosX(padX);
    ImGui::BeginChild("##SettingsWindowCard", ImVec2(cardW, 110.0f), true);
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.10f, 1.0f), "CONSOLE WINDOW");
    ImGui::Spacing();

    bool hideConsole = state.IsHideConsole();
    if (ImGui::Checkbox("Hide Console Window", &hideConsole)) {
        state.SetHideConsole(hideConsole);
        HWND consoleHwnd = GetConsoleWindow();
        if (consoleHwnd) {
            ShowWindow(consoleHwnd, hideConsole ? SW_HIDE : SW_SHOW);
        }
    }
    ImGui::TextDisabled("Hides the debug console without losing log output when shown again.");

    ImGui::EndChild();

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void UIManager::RenderTrackGrid(const std::vector<core::TrackInfo>& tracks, const char* childId, float height) {
    auto currentTrack = core::AppState::Get().GetCurrentTrack();
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::BeginChild(childId, ImVec2(0, height), false);

    if (tracks.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("No tracks available.");
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return;
    }

    constexpr float kMinCardW = 156.0f;
    constexpr float kSpacingX = 18.0f;
    constexpr float kSpacingY = 22.0f;

    float availW = ImGui::GetContentRegionAvail().x;
    int cols = (std::max)(1, static_cast<int>((availW + kSpacingX) / (kMinCardW + kSpacingX)));
    float cardWidth = (cols == 1)
        ? (std::min)(220.0f, (std::max)(120.0f, availW - 8.0f))
        : (availW - kSpacingX * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    float artSize = cardWidth;

    int totalTracks = static_cast<int>(tracks.size());
    int rowCount = (totalTracks + cols - 1) / cols;

    float lineH = ImGui::GetTextLineHeight();
    float itemSpacingY = ImGui::GetStyle().ItemSpacing.y;
    float cardHeight = artSize + 6.0f + lineH + lineH + itemSpacingY * 4.0f;
    float rowHeight = cardHeight + kSpacingY;

    ImGuiListClipper clipper;
    clipper.Begin(rowCount, rowHeight);
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            for (int col = 0; col < cols; ++col) {
                int idx = row * cols + col;
                if (idx >= totalTracks) break;

                if (col > 0) {
                    ImGui::SameLine(0.0f, kSpacingX);
                }

                ImGui::PushID(idx);
                RenderTrackCard(tracks[idx], cardWidth, artSize, tracks[idx].id == currentTrack.id);
                ImGui::PopID();
            }
            ImGui::Dummy(ImVec2(0.0f, kSpacingY));
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void UIManager::RenderMarqueeText(const char* text, float maxWidth, unsigned int color) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float lineH = ImGui::GetTextLineHeight();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 maxPos(pos.x + maxWidth, pos.y + lineH);
    ImVec2 textSize = ImGui::CalcTextSize(text);

    float offsetX = 0.0f;
    if (textSize.x > maxWidth && maxWidth > 0.0f) {
        float overflow = textSize.x - maxWidth;
        constexpr double kPauseStart  = 1.2;
        constexpr double kScrollSpeed = 36.0;
        constexpr double kPauseEnd    = 1.0;
        constexpr double kReturnSpeed = 52.0;

        double scrollDur = static_cast<double>(overflow) / kScrollSpeed;
        double returnDur = static_cast<double>(overflow) / kReturnSpeed;
        double cycle     = kPauseStart + scrollDur + kPauseEnd + returnDur;
        double phase     = std::fmod(ImGui::GetTime(), cycle);

        if (phase < kPauseStart) {
            offsetX = 0.0f;
        } else if (phase < kPauseStart + scrollDur) {
            float u = static_cast<float>((phase - kPauseStart) / scrollDur);
            u = u * u * (3.0f - 2.0f * u);
            offsetX = overflow * u;
        } else if (phase < kPauseStart + scrollDur + kPauseEnd) {
            offsetX = overflow;
        } else {
            float u = static_cast<float>((phase - kPauseStart - scrollDur - kPauseEnd) / returnDur);
            u = u * u * (3.0f - 2.0f * u);
            offsetX = overflow * (1.0f - u);
        }
    }

    dl->PushClipRect(pos, maxPos, true);
    dl->AddText(ImVec2(pos.x - offsetX, pos.y), color, text);
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(maxWidth, lineH));
}

void UIManager::RenderTrackCard(const core::TrackInfo& track, float cardWidth, float artSize, bool isCurrentTrack) {
    ImGui::BeginGroup();

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ImVec2 artMin = ImGui::GetCursorScreenPos();
    ImVec2 artMax = ImVec2(artMin.x + artSize, artMin.y + artSize);

    bool clicked = ImGui::InvisibleButton("##art_hit", ImVec2(artSize, artSize));
    bool hovered = ImGui::IsItemHovered();

    GLuint texId = m_TextureCache.GetTexture(track.artworkUrl);
    drawList->AddImageRounded(
        (ImTextureID)(intptr_t)texId,
        artMin, artMax,
        ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
        IM_COL32_WHITE, 0.0f
    );

    if (isCurrentTrack) {
        drawList->AddRect(artMin, artMax, IM_COL32(255, 85, 0, 235), 0.0f, 0, 2.0f);
    }

    std::string durStr = FormatTime(track.durationSeconds);
    ImVec2 durSize = ImGui::CalcTextSize(durStr.c_str());
    ImVec2 badgeMax = ImVec2(artMax.x - 6.0f, artMax.y - 6.0f);
    ImVec2 badgeMin = ImVec2(badgeMax.x - durSize.x - 10.0f, badgeMax.y - durSize.y - 4.0f);
    drawList->AddRectFilled(badgeMin, badgeMax, IM_COL32(14, 14, 18, 200), 0.0f);
    drawList->AddText(ImVec2(badgeMin.x + 5.0f, badgeMin.y + 2.0f), IM_COL32(235, 235, 235, 255), durStr.c_str());

    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        drawList->AddRectFilled(artMin, artMax, IM_COL32(0, 0, 0, 110), 0.0f);

        ImVec2 center = ImVec2((artMin.x + artMax.x) * 0.5f, (artMin.y + artMax.y) * 0.5f);
        float radius = 26.0f;
        drawList->AddCircleFilled(center, radius, IM_COL32(255, 85, 0, 240), 36);

        float triR = 10.0f;
        ImVec2 p1(center.x - triR * 0.45f, center.y - triR * 0.85f);
        ImVec2 p2(center.x - triR * 0.45f, center.y + triR * 0.85f);
        ImVec2 p3(center.x + triR * 0.95f, center.y);
        drawList->AddTriangleFilled(p1, p2, p3, IM_COL32(255, 255, 255, 255));
    }

    if (clicked) {
        auto& state = core::AppState::Get();
        state.RecordPlayedTrack(track);
        state.ResetRelatedQueue({});
        m_SoundCloudClient.PlayTrackAsync(track);
    }

    ImGui::Dummy(ImVec2(cardWidth, 6.0f));
    ImU32 titleCol = isCurrentTrack ? IM_COL32(255, 115, 35, 255) : IM_COL32(240, 240, 240, 255);
    RenderMarqueeText(track.title.c_str(), cardWidth, titleCol);

    RenderClickableArtistName(track.artistId, track.artist, cardWidth);

    ImGui::EndGroup();
}

bool UIManager::RenderClickableArtistName(int64_t artistId, const std::string& artistName, float maxWidth) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float lineH = ImGui::GetTextLineHeight();
    ImVec2 textSize = ImGui::CalcTextSize(artistName.c_str());
    float hitW = (std::max)(1.0f, (std::min)(maxWidth, textSize.x));

    ImGui::InvisibleButton("##artist_link", ImVec2(hitW, lineH));
    bool canOpen = (artistId != 0);
    bool hovered = canOpen && ImGui::IsItemHovered();
    bool clicked = canOpen && ImGui::IsItemClicked(ImGuiMouseButton_Left);

    ImU32 col = hovered ? IM_COL32(255, 130, 50, 255) : IM_COL32(155, 155, 165, 255);
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        drawList->AddLine(
            ImVec2(pos.x, pos.y + lineH - 1.0f),
            ImVec2(pos.x + hitW, pos.y + lineH - 1.0f),
            IM_COL32(255, 130, 50, 210)
        );
    }

    drawList->PushClipRect(pos, ImVec2(pos.x + maxWidth, pos.y + lineH), true);
    drawList->AddText(pos, col, artistName.c_str());
    drawList->PopClipRect();

    if (clicked) {
        OpenArtistTabView(artistId, artistName);
    }
    return clicked;
}

void UIManager::OpenArtistTabView(int64_t artistId, const std::string& artistName) {
    if (artistId == 0) return;

    for (auto& tab : m_OpenArtistTabs) {
        if (tab.artistId == artistId) {
            tab.open = true;
            tab.setFocus = true;
            return;
        }
    }

    OpenArtistTab newTab;
    newTab.artistId = artistId;
    newTab.artistName = artistName;
    newTab.open = true;
    newTab.setFocus = true;
    m_OpenArtistTabs.push_back(std::move(newTab));

    m_SoundCloudClient.FetchArtistProfileAsync(artistId, artistName);
}

std::string UIManager::FormatCount(int64_t count) {
    char buf[32];
    if (count >= 1000000) {
        snprintf(buf, sizeof(buf), "%.1fM", count / 1000000.0);
        return buf;
    }
    if (count >= 1000) {
        snprintf(buf, sizeof(buf), "%.1fK", count / 1000.0);
        return buf;
    }
    return std::to_string(count);
}

void UIManager::RenderPlaylistGrid(const std::vector<core::PlaylistInfo>& playlists, const char* childId) {
    ImGui::BeginChild(childId, ImVec2(0, 0), true);
    if (playlists.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("No items found.");
        ImGui::EndChild();
        return;
    }

    constexpr float kArtSize   = 156.0f;
    constexpr float kCardWidth = 156.0f;
    constexpr float kSpacingX  = 18.0f;
    constexpr float kSpacingY  = 22.0f;

    float availW = ImGui::GetContentRegionAvail().x;
    int cols = (std::max)(1, static_cast<int>((availW + kSpacingX) / (kCardWidth + kSpacingX)));
    int total = static_cast<int>(playlists.size());
    int rowCount = (total + cols - 1) / cols;
    float lineH = ImGui::GetTextLineHeight();
    float itemSpacingY = ImGui::GetStyle().ItemSpacing.y;
    float rowHeight = (kArtSize + 6.0f + lineH * 2.0f + itemSpacingY * 4.0f) + kSpacingY;

    ImGuiListClipper clipper;
    clipper.Begin(rowCount, rowHeight);
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            for (int col = 0; col < cols; ++col) {
                int idx = row * cols + col;
                if (idx >= total) break;
                if (col > 0) ImGui::SameLine(0.0f, kSpacingX);

                const auto& pl = playlists[idx];
                ImGui::PushID(idx);
                ImGui::BeginGroup();

                ImDrawList* drawList = ImGui::GetWindowDrawList();
                ImVec2 artMin = ImGui::GetCursorScreenPos();
                ImVec2 artMax = ImVec2(artMin.x + kArtSize, artMin.y + kArtSize);

                bool clicked = ImGui::InvisibleButton("##pl_hit", ImVec2(kArtSize, kArtSize));
                bool hovered = ImGui::IsItemHovered();

                GLuint texId = m_TextureCache.GetTexture(pl.artworkUrl);
                drawList->AddImageRounded((ImTextureID)(intptr_t)texId, artMin, artMax,
                                          ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 0.0f);

                std::string cntBadge = std::to_string(pl.trackCount) + " tracks";
                ImVec2 bSize = ImGui::CalcTextSize(cntBadge.c_str());
                ImVec2 bMax(artMax.x - 6.0f, artMax.y - 6.0f);
                ImVec2 bMin(bMax.x - bSize.x - 10.0f, bMax.y - bSize.y - 4.0f);
                drawList->AddRectFilled(bMin, bMax, IM_COL32(14, 14, 18, 200), 0.0f);
                drawList->AddText(ImVec2(bMin.x + 5.0f, bMin.y + 2.0f), IM_COL32(235, 235, 235, 255), cntBadge.c_str());

                if (hovered && !pl.tracks.empty()) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    drawList->AddRectFilled(artMin, artMax, IM_COL32(0, 0, 0, 110), 0.0f);
                    ImVec2 center((artMin.x + artMax.x) * 0.5f, (artMin.y + artMax.y) * 0.5f);
                    drawList->AddCircleFilled(center, 26.0f, IM_COL32(255, 85, 0, 240), 36);
                    float triR = 10.0f;
                    drawList->AddTriangleFilled(
                        ImVec2(center.x - triR * 0.45f, center.y - triR * 0.85f),
                        ImVec2(center.x - triR * 0.45f, center.y + triR * 0.85f),
                        ImVec2(center.x + triR * 0.95f, center.y),
                        IM_COL32_WHITE
                    );
                }

                if (clicked && !pl.tracks.empty()) {
                    auto& state = core::AppState::Get();
                    state.RecordPlayedTrack(pl.tracks[0]);
                    std::vector<core::TrackInfo> rest(pl.tracks.begin() + 1, pl.tracks.end());
                    state.ResetRelatedQueue(rest);
                    m_SoundCloudClient.PlayTrackAsync(pl.tracks[0]);
                }

                ImGui::Dummy(ImVec2(kCardWidth, 6.0f));
                ImVec2 titlePos = ImGui::GetCursorScreenPos();
                drawList->PushClipRect(titlePos, ImVec2(titlePos.x + kCardWidth, titlePos.y + lineH), true);
                drawList->AddText(titlePos, IM_COL32(240, 240, 240, 255), pl.title.c_str());
                drawList->PopClipRect();
                ImGui::Dummy(ImVec2(kCardWidth, lineH));

                ImGui::TextDisabled("%s", pl.isAlbum ? "Album" : "Playlist");

                ImGui::EndGroup();
                ImGui::PopID();
            }
            ImGui::Dummy(ImVec2(0.0f, kSpacingY));
        }
    }
    ImGui::EndChild();
}

void UIManager::RenderArtistProfile(int64_t artistId) {
    core::ArtistProfile profile = core::AppState::Get().GetArtistProfile(artistId);
    float barTopY = ImGui::GetIO().DisplaySize.y - m_PlayerBarHeight;
    float contentHeight = (std::max)(40.0f, barTopY - ImGui::GetCursorScreenPos().y);

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::BeginChild("ArtistProfileRoot", ImVec2(0, contentHeight), false);

    if (profile.isOffline) {
        bool retry = false;
        RenderOfflineNotice(
            "Unable to load artist profile without an internet connection.",
            "Retry", &retry
        );
        if (retry) {
            m_SoundCloudClient.FetchArtistProfileAsync(artistId, profile.username);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return;
    }

    constexpr float kBannerH = 164.0f;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ImVec2 bMin = ImGui::GetCursorScreenPos();
    float bW = ImGui::GetContentRegionAvail().x;
    ImVec2 bMax = ImVec2(bMin.x + bW, bMin.y + kBannerH);

    if (!profile.bannerUrl.empty()) {
        GLuint bannerTex = m_TextureCache.GetTexture(profile.bannerUrl);
        drawList->AddImageRounded((ImTextureID)(intptr_t)bannerTex, bMin, bMax,
                                  ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), IM_COL32_WHITE, 0.0f);
    } else {
        drawList->AddRectFilledMultiColor(
            bMin, bMax,
            IM_COL32(62, 30, 16, 255),
            IM_COL32(26, 26, 32, 255),
            IM_COL32(18, 18, 22, 255),
            IM_COL32(38, 20, 14, 255)
        );
    }

    drawList->AddRectFilled(bMin, bMax, IM_COL32(0, 0, 0, 110), 0.0f);

    constexpr float kAvatarSize = 112.0f;
    ImVec2 avMin(bMin.x + 24.0f, bMin.y + (kBannerH - kAvatarSize) * 0.5f);
    ImVec2 avMax(avMin.x + kAvatarSize, avMin.y + kAvatarSize);
    GLuint avTex = m_TextureCache.GetTexture(profile.avatarUrl);
    drawList->AddImageRounded((ImTextureID)(intptr_t)avTex, avMin, avMax,
                              ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                              IM_COL32_WHITE, kAvatarSize * 0.5f);
    drawList->AddCircle(
        ImVec2((avMin.x + avMax.x) * 0.5f, (avMin.y + avMax.y) * 0.5f),
        kAvatarSize * 0.5f, IM_COL32(255, 255, 255, 70), 48, 2.0f
    );

    float infoX = avMax.x + 22.0f;
    float infoY = avMin.y + 22.0f;
    ImGui::SetCursorScreenPos(ImVec2(infoX, infoY));
    bool hf = PushHeadingFont();
    ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), "%s", profile.username.c_str());
    PopHeadingFont(hf);

    std::string location;
    if (!profile.city.empty() && !profile.countryCode.empty()) {
        location = profile.city + ", " + profile.countryCode;
    } else if (!profile.city.empty()) {
        location = profile.city;
    } else if (!profile.countryCode.empty()) {
        location = profile.countryCode;
    }

    if (!location.empty()) {
        ImGui::SetCursorScreenPos(ImVec2(infoX, infoY + 34.0f));
        ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.88f, 1.0f), "%s", location.c_str());
    }

    ImGui::SetCursorScreenPos(ImVec2(bMin.x, bMax.y + 10.0f));

    if (profile.isLoading) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "Loading artist profile...");
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return;
    }

    float bodyW = ImGui::GetContentRegionAvail().x;
    float rightW = (std::max)(260.0f, bodyW * 0.28f);
    float leftW = bodyW - rightW - 12.0f;
    float bodyH = ImGui::GetContentRegionAvail().y;

    ImGui::BeginChild("ArtistLeftCol", ImVec2(leftW, bodyH), false);
    if (ImGui::BeginTabBar("##ArtistSubTabs")) {
        if (ImGui::BeginTabItem("All")) {
            const auto& allList = !profile.allTracks.empty() ? profile.allTracks : profile.popularTracks;
            RenderTrackGrid(allList, "##artist_all_grid", 0.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Popular tracks")) {
            RenderTrackGrid(profile.popularTracks, "##artist_pop_grid", 0.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Tracks")) {
            RenderTrackGrid(profile.allTracks, "##artist_tracks_grid", 0.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Albums")) {
            RenderPlaylistGrid(profile.albums, "##artist_albums_grid");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Playlists")) {
            RenderPlaylistGrid(profile.playlists, "##artist_playlists_grid");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 12.0f);

    ImGui::BeginChild("ArtistRightCol", ImVec2(rightW, bodyH), true);

    if (ImGui::BeginTable("##ArtistStats", 3, ImGuiTableFlags_None)) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextDisabled("Followers");
        ImGui::Text("%s", FormatCount(profile.followersCount).c_str());

        ImGui::TableSetColumnIndex(1);
        ImGui::TextDisabled("Following");
        ImGui::Text("%s", FormatCount(profile.followingsCount).c_str());

        ImGui::TableSetColumnIndex(2);
        ImGui::TextDisabled("Tracks");
        ImGui::Text("%s", FormatCount(profile.trackCount).c_str());

        ImGui::EndTable();
    }

    if (!profile.description.empty()) {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::BeginChild("##ArtistBio", ImVec2(0, 72.0f), false);
        ImGui::TextWrapped("%s", profile.description.c_str());
        ImGui::EndChild();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::Text("Likes (%zu)", profile.likedTracks.size());
    ImGui::Spacing();

    if (profile.likedTracks.empty()) {
        ImGui::TextDisabled("No public likes.");
    } else {
        for (size_t i = 0; i < profile.likedTracks.size(); ++i) {
            const auto& lt = profile.likedTracks[i];
            ImGui::PushID(static_cast<int>(i));

            GLuint ltTex = m_TextureCache.GetTexture(lt.artworkUrl);
            ImVec2 ltMin = ImGui::GetCursorScreenPos();
            ImVec2 ltMax(ltMin.x + 36.0f, ltMin.y + 36.0f);
            bool ltClicked = ImGui::InvisibleButton("##like_play", ImVec2(36.0f, 36.0f));
            bool ltHovered = ImGui::IsItemHovered();
            ImDrawList* ltDl = ImGui::GetWindowDrawList();
            ltDl->AddImageRounded((ImTextureID)(intptr_t)ltTex, ltMin, ltMax,
                                  ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 0.0f);
            if (ltHovered) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ltDl->AddRectFilled(ltMin, ltMax, IM_COL32(0, 0, 0, 110), 0.0f);
                ImVec2 c((ltMin.x + ltMax.x) * 0.5f, (ltMin.y + ltMax.y) * 0.5f);
                ltDl->AddTriangleFilled(
                    ImVec2(c.x - 4.0f, c.y - 6.0f),
                    ImVec2(c.x - 4.0f, c.y + 6.0f),
                    ImVec2(c.x + 6.0f, c.y),
                    IM_COL32_WHITE
                );
            }
            if (ltClicked) {
                auto& state = core::AppState::Get();
                state.RecordPlayedTrack(lt);
                state.ResetRelatedQueue({});
                m_SoundCloudClient.PlayTrackAsync(lt);
            }

            ImGui::SameLine();
            ImGui::BeginGroup();
            float textMaxW = ImGui::GetContentRegionAvail().x;
            ImVec2 tPos = ImGui::GetCursorScreenPos();
            float lH = ImGui::GetTextLineHeight();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->PushClipRect(tPos, ImVec2(tPos.x + textMaxW, tPos.y + lH), true);
            dl->AddText(tPos, IM_COL32(235, 235, 235, 255), lt.title.c_str());
            dl->PopClipRect();
            ImGui::Dummy(ImVec2(textMaxW, lH));

            RenderClickableArtistName(lt.artistId, lt.artist, textMaxW);
            ImGui::EndGroup();

            ImGui::Spacing();
            ImGui::PopID();
        }
    }

    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

bool UIManager::RenderSpectrumSeekBar(int64_t trackId, float width, float height,
                                      double curTime, double totalTime, bool isPlaying) {
    bool seekTriggered = false;
    if (width < 20.0f) width = 20.0f;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 specMin = ImGui::GetCursorScreenPos();
    ImVec2 specMax = ImVec2(specMin.x + width, specMin.y + height);

    ImGui::InvisibleButton("##spectrum_seek", ImVec2(width, height));
    bool hovered = ImGui::IsItemHovered();
    bool active  = ImGui::IsItemActive();

    float mouseX = ImGui::GetIO().MousePos.x;
    float hoverRatio = (width > 0.0f) ? (mouseX - specMin.x) / width : 0.0f;
    hoverRatio = (std::max)(0.0f, (std::min)(1.0f, hoverRatio));

    float progress = (totalTime > 0.0) ? static_cast<float>(curTime / totalTime) : 0.0f;
    progress = (std::max)(0.0f, (std::min)(1.0f, progress));

    if (active && totalTime > 0.0) {
        m_IsUserSeeking = true;
        m_SeekSliderPos = hoverRatio;
    } else if (m_IsUserSeeking && !active) {
        m_IsUserSeeking = false;
        seekTriggered = true;
    }

    float playedRatio = m_IsUserSeeking ? m_SeekSliderPos : progress;

    constexpr float kBarW = 3.0f;
    constexpr float kGap  = 2.0f;
    constexpr float kStep = kBarW + kGap;
    int numBars = (std::max)(1, static_cast<int>((width + kGap) / kStep));

    float baselineY = specMin.y + height * 0.72f;
    float maxUpH    = height * 0.66f;
    float maxDownH  = height * 0.22f;

    uint64_t seedBase = static_cast<uint64_t>(trackId ? trackId : 424242);
    double nowTime = ImGui::GetTime();

    for (int i = 0; i < numBars; ++i) {
        float x0 = specMin.x + i * kStep;
        float x1 = x0 + kBarW;
        if (x1 > specMax.x) break;

        uint64_t h = seedBase ^ (static_cast<uint64_t>(i + 1) * 2654435761ULL);
        h ^= (h >> 16);
        h *= 0x85ebca6bULL;
        h ^= (h >> 13);
        float rnd = static_cast<float>(h & 0xFF) / 255.0f;
        float wave = 0.45f + 0.35f * std::sin(i * 0.22f + static_cast<float>(seedBase % 17))
                          + 0.20f * std::cos(i * 0.53f);
        float amp = (std::max)(0.14f, (std::min)(1.0f, 0.55f * rnd + 0.45f * wave));

        float barRatio = (static_cast<float>(i) + 0.5f) / static_cast<float>(numBars);

        if (isPlaying && std::fabs(barRatio - playedRatio) < 0.025f) {
            float pulse = 0.10f * static_cast<float>(std::sin(nowTime * 14.0 + i));
            amp = (std::max)(0.14f, (std::min)(1.0f, amp + pulse));
        }

        bool isPlayed = (barRatio <= playedRatio);
        bool inHoverBand = false;
        if (hovered || active) {
            if (hoverRatio >= playedRatio) {
                inHoverBand = (barRatio > playedRatio && barRatio <= hoverRatio);
            } else {
                inHoverBand = (barRatio >= hoverRatio && barRatio <= playedRatio);
            }
        }

        ImU32 topCol;
        ImU32 botCol;
        if (inHoverBand) {
            topCol = IM_COL32(255, 145, 78, 185);
            botCol = IM_COL32(255, 145, 78, 70);
        } else if (isPlayed) {
            topCol = IM_COL32(255, 85, 0, 255);
            botCol = IM_COL32(255, 85, 0, 95);
        } else {
            topCol = IM_COL32(95, 95, 105, 195);
            botCol = IM_COL32(95, 95, 105, 65);
        }

        float upH   = amp * maxUpH;
        float downH = amp * maxDownH;

        dl->AddRectFilled(ImVec2(x0, baselineY - upH), ImVec2(x1, baselineY), topCol, 0.0f);
        dl->AddRectFilled(ImVec2(x0, baselineY + 1.0f), ImVec2(x1, baselineY + 1.0f + downH), botCol, 0.0f);
    }

    if (hovered || active) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        float hx = specMin.x + hoverRatio * width;
        dl->AddLine(ImVec2(hx, specMin.y + 2.0f), ImVec2(hx, specMax.y - 2.0f),
                    IM_COL32(255, 190, 140, 160), 1.0f);
        if (totalTime > 0.0) {
            ImGui::SetTooltip("%s", FormatTime(hoverRatio * totalTime).c_str());
        }
    }

    return seekTriggered;
}

void UIManager::RenderSignalVolumeControl(float width, float height) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 vMin = ImGui::GetCursorScreenPos();
    ImVec2 vMax = ImVec2(vMin.x + width, vMin.y + height);

    ImGui::InvisibleButton("##signal_volume", ImVec2(width, height));
    bool hovered = ImGui::IsItemHovered();
    bool active  = ImGui::IsItemActive();
    m_IsVolumeDragging = active;

    float vol = m_AudioEngine.GetVolume();

    if (active) {
        float mouseX = ImGui::GetIO().MousePos.x;
        float norm = (width > 0.0f) ? (mouseX - vMin.x) / width : 0.0f;
        norm = (std::max)(0.0f, (std::min)(1.0f, norm));
        if (norm <= 0.008f) norm = 0.0f;
        m_AudioEngine.SetVolume(norm);
        core::AppState::Get().volume.store(norm * 100.0f);
        vol = norm;
    }

    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        float wheel = ImGui::GetIO().MouseWheel;
        if (wheel != 0.0f) {
            float step = (vol <= 0.15f) ? 0.01f : 0.03f;
            vol = (std::max)(0.0f, (std::min)(1.0f, vol + wheel * step));
            m_AudioEngine.SetVolume(vol);
            core::AppState::Get().volume.store(vol * 100.0f);
        }
        ImGui::SetTooltip("Volume: %.0f%%", vol * 100.0f);
    }

    constexpr int kBars = 6;
    float gap = 4.0f;
    float barW = (width - gap * (kBars - 1)) / static_cast<float>(kBars);
    float bottomY = vMax.y - 4.0f;
    float maxBarH = height - 8.0f;

    for (int i = 0; i < kBars; ++i) {
        float t = static_cast<float>(i + 1) / static_cast<float>(kBars);
        float barH = maxBarH * (0.24f + 0.76f * t);
        float x0 = vMin.x + i * (barW + gap);
        float x1 = x0 + barW;
        float y0 = bottomY - barH;

        float threshold = static_cast<float>(i) / static_cast<float>(kBars);
        bool lit = (vol > threshold + 0.002f);

        ImU32 col = lit
            ? (hovered ? IM_COL32(255, 115, 35, 255) : IM_COL32(255, 85, 0, 240))
            : IM_COL32(75, 75, 85, 165);

        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, bottomY), col, 0.0f);
    }
}

void UIManager::RenderPlayerBar() {
    auto currentTrack = core::AppState::Get().GetCurrentTrack();
    float t = m_PlayerBarExpandT;

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.72f + 0.28f * t);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::BeginChild("PlayerBarChild", ImVec2(0.0f, m_PlayerBarHeight), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 childMin = ImGui::GetWindowPos();
    float barH = m_PlayerBarHeight;
    float totalW = ImGui::GetContentRegionAvail().x;

    dl->AddLine(ImVec2(childMin.x, childMin.y),
                ImVec2(childMin.x + ImGui::GetWindowWidth(), childMin.y),
                IM_COL32(55, 55, 65, 255), 1.0f);

    float ctrlBtnSize = 26.0f + 8.0f * t;
    float playBtnSize = 30.0f + 10.0f * t;
    float ctrlScale   = ctrlBtnSize / 34.0f;
    float playScale   = playBtnSize / 40.0f;
    float specH       = 22.0f + 24.0f * t;
    float volH        = 22.0f + 12.0f * t;
    float thumbSize   = 30.0f + 18.0f * t;

    constexpr float kPadX         = 12.0f;
    float winW                    = ImGui::GetWindowWidth();
    float likeBtnSize             = ctrlBtnSize;
    float expandBtnSize           = ctrlBtnSize;
    float controlsW               = likeBtnSize + 6.0f + ctrlBtnSize * 3.0f + playBtnSize + 18.0f;
    constexpr float kVolumeW      = 86.0f;
    constexpr float kInfoW        = 200.0f;
    constexpr float kGap          = 14.0f;
    constexpr float kMaxExpandBtn = 34.0f;
    constexpr float kMaxThumb     = 48.0f;
    float expandSlotX             = winW - kPadX - kMaxExpandBtn - 2.0f;
    float expandX                 = winW - kPadX - expandBtnSize - 2.0f;
    float infoStartX              = expandSlotX - 8.0f - kInfoW;
    float volStartX               = infoStartX - kGap - kVolumeW;
    float centerStartX            = kPadX + controlsW + kGap;
    float centerW                 = (std::max)(120.0f, volStartX - kGap - centerStartX);

    ImGui::BeginGroup();
    float ctrlY = (barH - ctrlBtnSize) * 0.5f;
    ImGui::SetCursorPosY(ctrlY);

    auto iconButton = [&](const char* id, float size, bool highlighted = false) -> std::pair<bool, ImVec2> {
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool clicked = ImGui::InvisibleButton(id, ImVec2(size, size));
        bool hov = ImGui::IsItemHovered();
        if (hov) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (!highlighted) {
                dl->AddCircleFilled(ImVec2(p.x + size * 0.5f, p.y + size * 0.5f),
                                    size * 0.46f, IM_COL32(255, 255, 255, 24), 24);
            }
        }
        return { clicked, p };
    };

    {
        auto [clicked, p] = iconButton("##btn_like", likeBtnSize);
        ImVec2 c(p.x + likeBtnSize * 0.5f, p.y + likeBtnSize * 0.5f);
        bool isLiked = core::AppState::Get().IsTrackLiked(currentTrack.id);
        bool hovered = ImGui::IsItemHovered();

        float s = ctrlScale;
        if (isLiked) {
            ImU32 col = hovered ? IM_COL32(255, 115, 35, 255) : IM_COL32(255, 85, 0, 255);
            dl->AddCircleFilled(ImVec2(c.x - 3.6f * s, c.y - 2.0f * s), 4.1f * s, col, 16);
            dl->AddCircleFilled(ImVec2(c.x + 3.6f * s, c.y - 2.0f * s), 4.1f * s, col, 16);
            dl->AddTriangleFilled(
                ImVec2(c.x - 7.4f * s, c.y - 0.5f * s),
                ImVec2(c.x + 7.4f * s, c.y - 0.5f * s),
                ImVec2(c.x, c.y + 7.2f * s),
                col
            );
        } else {
            ImU32 col = (currentTrack.id == 0)
                ? IM_COL32(90, 90, 100, 140)
                : (hovered ? IM_COL32(255, 115, 35, 255) : IM_COL32(185, 185, 195, 230));
            dl->PathClear();
            dl->PathLineTo(ImVec2(c.x, c.y + 6.8f * s));
            dl->PathLineTo(ImVec2(c.x - 6.8f * s, c.y - 0.5f * s));
            dl->PathLineTo(ImVec2(c.x - 6.8f * s, c.y - 3.8f * s));
            dl->PathLineTo(ImVec2(c.x - 3.6f * s, c.y - 6.0f * s));
            dl->PathLineTo(ImVec2(c.x, c.y - 3.2f * s));
            dl->PathLineTo(ImVec2(c.x + 3.6f * s, c.y - 6.0f * s));
            dl->PathLineTo(ImVec2(c.x + 6.8f * s, c.y - 3.8f * s));
            dl->PathLineTo(ImVec2(c.x + 6.8f * s, c.y - 0.5f * s));
            dl->PathStroke(col, ImDrawFlags_Closed, 1.7f);
        }

        if (hovered && currentTrack.id != 0) {
            ImGui::SetTooltip(isLiked ? "Unlike" : "Like");
        }
        if (clicked && currentTrack.id != 0) {
            bool nowLiked = core::AppState::Get().ToggleLikeTrack(currentTrack);
            if (nowLiked && core::AppState::Get().IsOfflineCacheEnabled()) {
                m_SoundCloudClient.CacheTrackOfflineAsync(currentTrack);
            }
        }
    }

    ImGui::SameLine(0.0f, 6.0f);
    ImGui::SetCursorPosY(ctrlY);

    {
        auto [clicked, p] = iconButton("##btn_prev", ctrlBtnSize);
        ImVec2 c(p.x + ctrlBtnSize * 0.5f, p.y + ctrlBtnSize * 0.5f);
        ImU32 col = ImGui::IsItemHovered() ? IM_COL32(255, 255, 255, 255) : IM_COL32(205, 205, 215, 255);
        dl->AddRectFilled(ImVec2(c.x - 7.0f * ctrlScale, c.y - 6.0f * ctrlScale),
                          ImVec2(c.x - 4.5f * ctrlScale, c.y + 6.0f * ctrlScale), col);
        dl->AddTriangleFilled(
            ImVec2(c.x - 3.5f * ctrlScale, c.y),
            ImVec2(c.x + 6.5f * ctrlScale, c.y - 6.5f * ctrlScale),
            ImVec2(c.x + 6.5f * ctrlScale, c.y + 6.5f * ctrlScale),
            col
        );
        if (clicked) {
            m_SoundCloudClient.PlayPreviousTrack();
        }
    }

    ImGui::SameLine(0.0f, 6.0f);
    ImGui::SetCursorPosY((barH - playBtnSize) * 0.5f);

    bool isPlaying = m_AudioEngine.IsPlaying();
    {
        auto [clicked, p] = iconButton("##btn_play_pause", playBtnSize, true);
        ImVec2 c(p.x + playBtnSize * 0.5f, p.y + playBtnSize * 0.5f);
        ImU32 bgCol = ImGui::IsItemHovered() ? IM_COL32(255, 108, 30, 255) : IM_COL32(255, 85, 0, 255);
        dl->AddCircleFilled(c, playBtnSize * 0.48f, bgCol, 32);

        if (isPlaying) {
            dl->AddRectFilled(ImVec2(c.x - 5.5f * playScale, c.y - 7.0f * playScale),
                              ImVec2(c.x - 1.5f * playScale, c.y + 7.0f * playScale), IM_COL32_WHITE, 1.0f);
            dl->AddRectFilled(ImVec2(c.x + 1.5f * playScale, c.y - 7.0f * playScale),
                              ImVec2(c.x + 5.5f * playScale, c.y + 7.0f * playScale), IM_COL32_WHITE, 1.0f);
        } else {
            dl->AddTriangleFilled(
                ImVec2(c.x - 4.5f * playScale, c.y - 7.5f * playScale),
                ImVec2(c.x - 4.5f * playScale, c.y + 7.5f * playScale),
                ImVec2(c.x + 7.5f * playScale, c.y),
                IM_COL32_WHITE
            );
        }

        if (clicked) {
            if (isPlaying) {
                m_AudioEngine.Pause();
                core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Paused);
                platform::DiscordRpc::Get().ForceUpdate();
            } else if (currentTrack.id != 0) {
                m_AudioEngine.Play();
                core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Playing);
                platform::DiscordRpc::Get().ForceUpdate();
            }
        }
    }

    ImGui::SameLine(0.0f, 6.0f);
    ImGui::SetCursorPosY(ctrlY);

    bool autoNext = m_Decoder.ConsumeFinished();
    if (autoNext && core::AppState::Get().IsRepeatEnabled()) {
        core::TrackInfo current;
        if (core::AppState::Get().TryGetCurrentHistoryTrack(current)) {
            m_SoundCloudClient.PlayTrackAsync(current);
            autoNext = false;
        }
    }
    {
        auto [clicked, p] = iconButton("##btn_next", ctrlBtnSize);
        ImVec2 c(p.x + ctrlBtnSize * 0.5f, p.y + ctrlBtnSize * 0.5f);
        ImU32 col = ImGui::IsItemHovered() ? IM_COL32(255, 255, 255, 255) : IM_COL32(205, 205, 215, 255);
        dl->AddTriangleFilled(
            ImVec2(c.x - 6.5f * ctrlScale, c.y - 6.5f * ctrlScale),
            ImVec2(c.x - 6.5f * ctrlScale, c.y + 6.5f * ctrlScale),
            ImVec2(c.x + 3.5f * ctrlScale, c.y),
            col
        );
        dl->AddRectFilled(ImVec2(c.x + 4.5f * ctrlScale, c.y - 6.0f * ctrlScale),
                          ImVec2(c.x + 7.0f * ctrlScale, c.y + 6.0f * ctrlScale), col);

        if (clicked || autoNext) {
            m_SoundCloudClient.PlayNextTrack();
        }
    }

    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetCursorPosY(ctrlY);

    {
        bool rep = core::AppState::Get().IsRepeatEnabled();
        auto [clicked, p] = iconButton("##btn_repeat", ctrlBtnSize);
        ImVec2 c(p.x + ctrlBtnSize * 0.5f, p.y + ctrlBtnSize * 0.5f);
        ImU32 col = rep ? IM_COL32(255, 85, 0, 255)
                        : (ImGui::IsItemHovered() ? IM_COL32(255, 255, 255, 255) : IM_COL32(150, 150, 160, 255));

        dl->AddLine(ImVec2(c.x - 7.0f * ctrlScale, c.y - 3.5f * ctrlScale),
                    ImVec2(c.x + 5.0f * ctrlScale, c.y - 3.5f * ctrlScale), col, 1.8f);
        dl->AddLine(ImVec2(c.x - 7.0f * ctrlScale, c.y - 3.5f * ctrlScale),
                    ImVec2(c.x - 7.0f * ctrlScale, c.y + 0.5f * ctrlScale), col, 1.8f);
        dl->AddTriangleFilled(
            ImVec2(c.x + 4.0f * ctrlScale, c.y - 6.5f * ctrlScale),
            ImVec2(c.x + 4.0f * ctrlScale, c.y - 0.5f * ctrlScale),
            ImVec2(c.x + 8.5f * ctrlScale, c.y - 3.5f * ctrlScale),
            col
        );
        dl->AddLine(ImVec2(c.x - 5.0f * ctrlScale, c.y + 3.5f * ctrlScale),
                    ImVec2(c.x + 7.0f * ctrlScale, c.y + 3.5f * ctrlScale), col, 1.8f);
        dl->AddLine(ImVec2(c.x + 7.0f * ctrlScale, c.y - 0.5f * ctrlScale),
                    ImVec2(c.x + 7.0f * ctrlScale, c.y + 3.5f * ctrlScale), col, 1.8f);
        dl->AddTriangleFilled(
            ImVec2(c.x - 4.0f * ctrlScale, c.y + 0.5f * ctrlScale),
            ImVec2(c.x - 4.0f * ctrlScale, c.y + 6.5f * ctrlScale),
            ImVec2(c.x - 8.5f * ctrlScale, c.y + 3.5f * ctrlScale),
            col
        );

        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(rep ? "Repeat: On" : "Repeat: Off");
        }
        if (clicked) {
            core::AppState::Get().SetRepeatEnabled(!rep);
        }
    }
    ImGui::EndGroup();

    double curTime = m_Decoder.GetPlaybackPosition();
    core::AppState::Get().currentPositionSeconds.store(curTime);
    double totalTime = core::AppState::Get().durationSeconds.load();

    std::string curStr = FormatTime(m_IsUserSeeking ? (m_SeekSliderPos * totalTime) : curTime);
    std::string totStr = FormatTime(totalTime);
    float timeW = ImGui::CalcTextSize("00:00").x + 6.0f;
    float specW = (std::max)(60.0f, centerW - timeW * 2.0f - 16.0f);

    ImGui::SetCursorPos(ImVec2(centerStartX, (barH - ImGui::GetTextLineHeight()) * 0.5f));
    ImGui::TextColored(ImVec4(1.0f, 0.48f, 0.12f, 1.0f), "%s", curStr.c_str());

    ImGui::SameLine(0.0f, 8.0f);
    ImGui::SetCursorPosY((barH - specH) * 0.5f);
    if (RenderSpectrumSeekBar(currentTrack.id, specW, specH, curTime, totalTime, isPlaying)) {
        double targetSec = m_SeekSliderPos * totalTime;
        m_Decoder.Seek(targetSec);
        core::AppState::Get().currentPositionSeconds.store(targetSec);
        platform::DiscordRpc::Get().ForceUpdate();
    }

    ImGui::SameLine(0.0f, 8.0f);
    ImGui::SetCursorPosY((barH - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::TextDisabled("%s", totStr.c_str());

    ImGui::SetCursorPos(ImVec2(volStartX, (barH - volH) * 0.5f));
    RenderSignalVolumeControl(kVolumeW, volH);

    ImGui::SetCursorPos(ImVec2(infoStartX, (barH - thumbSize) * 0.5f));

    GLuint coverId = m_TextureCache.GetTexture(currentTrack.artworkUrl);
    ImVec2 thMin = ImGui::GetCursorScreenPos();
    ImVec2 thMax(thMin.x + thumbSize, thMin.y + thumbSize);
    ImGui::Dummy(ImVec2(thumbSize, thumbSize));
    dl->AddImageRounded((ImTextureID)(intptr_t)coverId, thMin, thMax,
                        ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 0.0f);

    float textX = infoStartX + kMaxThumb + 10.0f;
    float textMaxW = (std::max)(30.0f, expandSlotX - textX - 8.0f);
    float lineH = ImGui::GetTextLineHeight();
    float textBlockY = (std::max)(2.0f, (barH - (lineH * 2.0f + 4.0f)) * 0.5f);

    ImGui::SetCursorPos(ImVec2(textX, textBlockY));
    ImGui::BeginGroup();
    if (!currentTrack.title.empty()) {
        RenderMarqueeText(currentTrack.title.c_str(), textMaxW, IM_COL32(240, 240, 240, 255));
        RenderClickableArtistName(currentTrack.artistId, currentTrack.artist, textMaxW);
    } else {
        ImGui::TextDisabled("No track selected");
        ImGui::TextDisabled("Select a track to play");
    }
    ImGui::EndGroup();

    {
        float expandY = (barH - expandBtnSize) * 0.5f;
        ImGui::SetCursorPos(ImVec2(expandX, expandY));
        auto [clicked, p] = iconButton("##btn_open_player", expandBtnSize);
        ImVec2 c(p.x + expandBtnSize * 0.5f, p.y + expandBtnSize * 0.5f);
        bool hovered = ImGui::IsItemHovered();
        ImU32 col = hovered ? IM_COL32(255, 115, 35, 255) : IM_COL32(195, 195, 205, 235);

        float r = 6.5f * ctrlScale;
        float arm = 3.8f * ctrlScale;
        float th = 1.7f;

        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x - r + arm, c.y - r), col, th);
        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x - r, c.y - r + arm), col, th);

        dl->AddLine(ImVec2(c.x + r, c.y - r), ImVec2(c.x + r - arm, c.y - r), col, th);
        dl->AddLine(ImVec2(c.x + r, c.y - r), ImVec2(c.x + r, c.y - r + arm), col, th);

        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x - r + arm, c.y + r), col, th);
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x - r, c.y + r - arm), col, th);

        dl->AddLine(ImVec2(c.x + r, c.y + r), ImVec2(c.x + r - arm, c.y + r), col, th);
        dl->AddLine(ImVec2(c.x + r, c.y + r), ImVec2(c.x + r, c.y + r - arm), col, th);

        if (hovered) {
            ImGui::SetTooltip("Open Player View");
        }
        if (clicked) {
            m_PlayerTabOpen = true;
            m_PlayerTabFocus = true;
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(3);
}

void UIManager::RenderPlayerTab() {
    auto& state = core::AppState::Get();
    auto currentTrack = state.GetCurrentTrack();
    bool isOffline = state.isOffline.load();

    float barTopY = ImGui::GetIO().DisplaySize.y - m_PlayerBarHeight;
    float contentHeight = (std::max)(120.0f, barTopY - ImGui::GetCursorScreenPos().y);

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("PlayerTabRoot", ImVec2(0.0f, contentHeight), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 areaMin = ImGui::GetWindowPos();
    ImVec2 areaSize = ImGui::GetWindowSize();
    ImVec2 areaMax(areaMin.x + areaSize.x, areaMin.y + areaSize.y);

    std::array<float, audio::AudioEngine::kVisBands> bands{};
    float bass = 0.0f, peak = 0.0f;
    m_AudioEngine.GetVisualizerData(bands, bass, peak);
    double nowT = ImGui::GetTime();

    ImU32 topTint = IM_COL32(16 + static_cast<int>(bass * 18.0f), 14, 18, 255);
    ImU32 botTint = IM_COL32(28 + static_cast<int>(peak * 28.0f), 16 + static_cast<int>(bass * 12.0f), 14, 255);
    dl->AddRectFilledMultiColor(areaMin, areaMax, topTint, topTint, botTint, botTint);

    {
        constexpr int kCols = static_cast<int>(audio::AudioEngine::kVisBands) * 2;
        float barStep = areaSize.x / static_cast<float>(kCols);
        float maxBarH = areaSize.y * 0.36f;
        for (int i = 0; i < kCols; ++i) {
            size_t bIdx = (i < static_cast<int>(audio::AudioEngine::kVisBands))
                ? (audio::AudioEngine::kVisBands - 1 - static_cast<size_t>(i))
                : static_cast<size_t>(i - static_cast<int>(audio::AudioEngine::kVisBands));
            float amp = bands[bIdx];
            float h = 3.0f + amp * maxBarH;
            float x0 = areaMin.x + i * barStep + 1.0f;
            float x1 = areaMin.x + (i + 1) * barStep - 1.0f;
            int alpha = 35 + static_cast<int>(amp * 80.0f);
            dl->AddRectFilled(ImVec2(x0, areaMax.y - h), ImVec2(x1, areaMax.y),
                              IM_COL32(255, 85 + static_cast<int>(amp * 60.0f), 10, alpha), 0.0f);
        }
    }

    {
        constexpr int kPts = 96;
        ImVec2 wavePts[kPts];
        struct WaveSpec { float baseYFrac; float freq; float speed; float ampScale; ImU32 col; float thick; };
        WaveSpec waves[3] = {
            { 0.56f, 2.4f, 1.8f, 1.00f, IM_COL32(255, 90, 10, 125), 2.4f },
            { 0.62f, 3.6f, -2.3f, 0.78f, IM_COL32(255, 165, 50, 95), 1.9f },
            { 0.50f, 1.7f, 1.1f, 0.85f, IM_COL32(215, 55, 95, 80), 2.0f }
        };

        for (int w = 0; w < 3; ++w) {
            float baseY = areaMin.y + areaSize.y * waves[w].baseYFrac;
            float envAmp = (12.0f + (bass * 52.0f + peak * 36.0f)) * waves[w].ampScale;
            for (int p = 0; p < kPts; ++p) {
                float u = static_cast<float>(p) / static_cast<float>(kPts - 1);
                size_t bIdx = (std::min)(audio::AudioEngine::kVisBands - 1,
                                         static_cast<size_t>(u * static_cast<float>(audio::AudioEngine::kVisBands)));
                float bandMod = 0.55f + 0.90f * bands[bIdx];
                float edgeTaper = std::sin(u * 3.14159265f);
                float yOff = std::sin(u * 6.283185f * waves[w].freq + static_cast<float>(nowT) * waves[w].speed)
                           * envAmp * bandMod * edgeTaper;
                wavePts[p] = ImVec2(areaMin.x + u * areaSize.x, baseY + yOff);
            }
            dl->AddPolyline(wavePts, kPts, waves[w].col, ImDrawFlags_None, waves[w].thick);
        }
    }

    {
        float pad = 24.0f;
        float topTextMaxW = (std::min)(460.0f, areaSize.x * 0.45f);
        ImGui::SetCursorScreenPos(ImVec2(areaMin.x + pad, areaMin.y + 18.0f));
        ImGui::BeginGroup();
        if (currentTrack.id != 0) {
            bool hf = PushHeadingFont();
            RenderMarqueeText(currentTrack.title.c_str(), topTextMaxW, IM_COL32(250, 250, 252, 255));
            PopHeadingFont(hf);
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            if (!isOffline && currentTrack.artistId != 0) {
                RenderClickableArtistName(currentTrack.artistId, currentTrack.artist, topTextMaxW);
            } else {
                ImGui::TextDisabled("%s", currentTrack.artist.c_str());
            }
        } else {
            bool hf = PushHeadingFont();
            ImGui::TextDisabled("No track playing");
            PopHeadingFont(hf);
        }
        ImGui::EndGroup();
    }

    {
        float artSize = (std::max)(180.0f, (std::min)(300.0f, (std::min)(areaSize.y * 0.58f, areaSize.x * 0.30f)));
        ImVec2 cPos(areaMin.x + (areaSize.x - artSize) * 0.5f,
                    areaMin.y + (areaSize.y - artSize) * 0.5f);
        ImVec2 cMax(cPos.x + artSize, cPos.y + artSize);

        float pulseExpand = 4.0f + bass * 14.0f;
        int glowAlpha = 45 + static_cast<int>(bass * 110.0f);
        dl->AddRectFilled(
            ImVec2(cPos.x - pulseExpand, cPos.y - pulseExpand),
            ImVec2(cMax.x + pulseExpand, cMax.y + pulseExpand),
            IM_COL32(255, 85, 0, glowAlpha), 0.0f
        );

        GLuint artTex = m_TextureCache.GetTexture(currentTrack.artworkUrl);
        dl->AddImageRounded((ImTextureID)(intptr_t)artTex, cPos, cMax,
                            ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), IM_COL32_WHITE, 0.0f);
        dl->AddRect(cPos, cMax, IM_COL32(255, 85, 0, 160 + static_cast<int>(bass * 90.0f)), 0.0f, 0, 2.0f);
    }

    if (!isOffline && currentTrack.id != 0 && areaSize.x >= 780.0f) {
        float panelW = (std::min)(270.0f, (areaSize.x - 340.0f) * 0.44f);
        float panelH = (std::min)(300.0f, areaSize.y - 108.0f);
        float panelY = areaMin.y + areaSize.y - panelH - 18.0f;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.08f, 0.11f, 0.84f));
        ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(0.24f, 0.24f, 0.29f, 0.90f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 12.0f));

        if (currentTrack.artistId != 0) {
            core::ArtistProfile ap = state.GetArtistProfile(currentTrack.artistId);
            if (!ap.loaded && !ap.isLoading && !ap.isOffline) {
                m_SoundCloudClient.FetchArtistProfileAsync(currentTrack.artistId, currentTrack.artist);
            }

            ImGui::SetCursorScreenPos(ImVec2(areaMin.x + 24.0f, panelY));
            ImGui::BeginChild("##PlayerAboutArtist", ImVec2(panelW, panelH), true);
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.10f, 1.0f), "ABOUT THE ARTIST");
            ImGui::Spacing();

            if (ap.isLoading) {
                ImGui::TextDisabled("Loading artist info...");
            } else {
                GLuint avTex = m_TextureCache.GetTexture(ap.avatarUrl);
                ImDrawList* artistDl = ImGui::GetWindowDrawList();
                ImVec2 avMin = ImGui::GetCursorScreenPos();
                ImVec2 avMax(avMin.x + 54.0f, avMin.y + 54.0f);
                ImGui::Dummy(ImVec2(54.0f, 54.0f));
                artistDl->AddImageRounded((ImTextureID)(intptr_t)avTex, avMin, avMax,
                                          ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), IM_COL32_WHITE, 0.0f);

                ImGui::SameLine(0.0f, 10.0f);
                ImGui::BeginGroup();
                RenderClickableArtistName(currentTrack.artistId,
                                          ap.username.empty() ? currentTrack.artist : ap.username,
                                          panelW - 96.0f);
                ImGui::TextDisabled("%s followers", FormatCount(ap.followersCount).c_str());
                ImGui::EndGroup();

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                if (!ap.description.empty()) {
                    ImGui::TextWrapped("%s", ap.description.c_str());
                } else {
                    ImGui::TextDisabled("No artist bio available.");
                }
            }
            ImGui::EndChild();
        }

        {
            ImGui::SetCursorScreenPos(ImVec2(areaMax.x - panelW - 24.0f, panelY));
            ImGui::BeginChild("##PlayerNextQueue", ImVec2(panelW, panelH), true);
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.10f, 1.0f), "NEXT IN QUEUE");
            ImGui::Spacing();

            auto upcoming = state.PeekNextInQueue(6);
            if (upcoming.empty()) {
                ImGui::TextDisabled("Queue is empty.");
            } else {
                for (size_t i = 0; i < upcoming.size(); ++i) {
                    const auto& qt = upcoming[i];
                    ImGui::PushID(static_cast<int>(i));

                    GLuint qTex = m_TextureCache.GetTexture(qt.artworkUrl);
                    ImVec2 qMin = ImGui::GetCursorScreenPos();
                    ImVec2 qMax(qMin.x + 36.0f, qMin.y + 36.0f);
                    bool qClick = ImGui::InvisibleButton("##q_play", ImVec2(36.0f, 36.0f));
                    bool qHov = ImGui::IsItemHovered();
                    ImDrawList* qDl = ImGui::GetWindowDrawList();
                    qDl->AddImageRounded((ImTextureID)(intptr_t)qTex, qMin, qMax,
                                         ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 0.0f);
                    if (qHov) {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        qDl->AddRectFilled(qMin, qMax, IM_COL32(0, 0, 0, 120), 0.0f);
                        ImVec2 qc((qMin.x + qMax.x) * 0.5f, (qMin.y + qMax.y) * 0.5f);
                        qDl->AddTriangleFilled(
                            ImVec2(qc.x - 4.0f, qc.y - 6.0f),
                            ImVec2(qc.x - 4.0f, qc.y + 6.0f),
                            ImVec2(qc.x + 6.0f, qc.y),
                            IM_COL32_WHITE
                        );
                    }
                    if (qClick) {
                        state.RecordPlayedTrack(qt);
                        m_SoundCloudClient.PlayTrackAsync(qt);
                    }

                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::BeginGroup();
                    float qTextW = (std::max)(40.0f, ImGui::GetContentRegionAvail().x);
                    RenderMarqueeText(qt.title.c_str(), qTextW, IM_COL32(235, 235, 235, 255));
                    RenderClickableArtistName(qt.artistId, qt.artist, qTextW);
                    ImGui::EndGroup();

                    ImGui::Spacing();
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
        }

        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

}
