#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <SDL3/SDL.h>

#include "studio/library.h"

namespace dragon::studio {

class CoverManager {
public:
    CoverManager();
    ~CoverManager();

    // Stops background downloads, joins the worker thread, and destroys all cached SDL_Textures.
    // Must be called on the main SDL renderer thread before SDL_DestroyRenderer().
    void shutdown();

    // Processes pending texture invalidations and completed async download callbacks
    // on the main SDL thread.
    void pump_main_thread();

    // Directory where downloaded and cached covers live (%APPDATA%/DragonRecomp/covers)
    static std::filesystem::path covers_dir();

    // Returns true iff `sha1` is strictly 40 hexadecimal characters [0-9a-fA-F].
    static bool is_valid_sha1(std::string_view sha1) noexcept;

    // Returns the SDL_Texture* for this game's cover, or nullptr if unavailable.
    // Must be called on the main SDL renderer thread.
    SDL_Texture* get_texture(SDL_Renderer* renderer, const std::string& sha1,
                             const std::filesystem::path& cover_path);

    // Asynchronously downloads a cover from libretro-thumbnails for the given game.
    // Queues `on_complete(success, downloaded_path)` to run on `pump_main_thread()`.
    bool download_cover_async(
        const GameEntry& entry,
        std::function<void(bool success, const std::filesystem::path& path)> on_complete = nullptr);

    // Copies a local user image file to the covers directory and invalidates the texture cache.
    std::filesystem::path assign_manual_cover(const std::string& sha1,
                                             const std::filesystem::path& source_path);

    // Schedules cache invalidation; actual SDL_DestroyTexture runs on the main thread.
    void invalidate(const std::string& sha1);

    // Checks if a download is in progress for this game.
    bool is_downloading(const std::string& sha1) const;

    // Helper to generate candidate names for libretro-thumbnails.
    static std::vector<std::string> get_candidate_names(const GameEntry& entry);
    static std::string get_system_name(const std::string& platform_key);

    // Checks if a file path has an image extension (.png, .jpg, .jpeg, .bmp, .webp).
    static bool is_image_file(const std::filesystem::path& path);

private:
    struct DownloadRequest {
        GameEntry entry;
        std::function<void(bool, const std::filesystem::path&)> on_complete;
    };

    struct CompletedDownload {
        bool success = false;
        std::filesystem::path path;
        std::function<void(bool, const std::filesystem::path&)> on_complete;
    };

    void worker_loop();
    void drain_invalidations_locked();
    bool download_http_to_file(const std::string& url, const std::filesystem::path& dest);

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::thread worker_thread_;
    bool worker_started_ = false;
    bool stop_worker_ = false;
    std::atomic<bool> cancel_requested_{false};

    std::deque<DownloadRequest> request_queue_;
    std::vector<CompletedDownload> completed_queue_;
    std::unordered_set<std::string> pending_invalidations_;
    std::unordered_map<std::string, SDL_Texture*> textures_;
    std::unordered_set<std::string> downloading_;
};

}  // namespace dragon::studio
