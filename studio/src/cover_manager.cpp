#include "studio/cover_manager.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <urlmon.h>
#include <windows.h>
#include <wininet.h>
#endif

#include "dragon/process.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wtype-limits"
#endif
#include "stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace dragon::studio {

namespace {

std::string normalize_sha1(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool is_https_url(std::string_view url) noexcept {
    if (url.size() <= 8U) {
        return false;
    }
    const char prefix[9] = "https://";
    for (size_t i = 0; i < 8U; ++i) {
        if (std::tolower(static_cast<unsigned char>(url[i])) != prefix[i]) {
            return false;
        }
    }
    for (char c : url) {
        if (c == '\0' || c == '\r' || c == '\n' || c == ' ' || c == '\t') {
            return false;
        }
    }
    return true;
}

std::string url_encode(std::string_view s) {
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' ||
            c == '~') {
            escaped << c;
        } else if (c == ' ') {
            escaped << "%20";
        } else if (c == '(') {
            escaped << "%28";
        } else if (c == ')') {
            escaped << "%29";
        } else if (c == ',') {
            escaped << "%2C";
        } else {
            escaped << '%' << std::setw(2) << static_cast<int>(static_cast<unsigned char>(c));
        }
    }
    return escaped.str();
}

}  // namespace

CoverManager::CoverManager() = default;

CoverManager::~CoverManager() {
    shutdown();
}

bool CoverManager::is_valid_sha1(std::string_view sha1) noexcept {
    if (sha1.size() != 40U) {
        return false;
    }
    for (char c : sha1) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) {
            return false;
        }
    }
    return true;
}

void CoverManager::shutdown() {
    cancel_requested_.store(true);
    std::thread to_join;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_worker_ = true;
        request_queue_.clear();
        if (worker_thread_.joinable()) {
            to_join = std::move(worker_thread_);
        }
        worker_started_ = false;
    }
    cv_.notify_all();
    if (to_join.joinable()) {
        to_join.join();
    }

    std::lock_guard<std::mutex> lock(mutex_);
    completed_queue_.clear();
    pending_invalidations_.clear();
    downloading_.clear();
    for (auto& [sha, tex] : textures_) {
        if (tex) {
            SDL_DestroyTexture(tex);
        }
    }
    textures_.clear();
}

void CoverManager::drain_invalidations_locked() {
    for (const auto& sha : pending_invalidations_) {
        auto it = textures_.find(sha);
        if (it != textures_.end()) {
            if (it->second) {
                SDL_DestroyTexture(it->second);
            }
            textures_.erase(it);
        }
    }
    pending_invalidations_.clear();
}

void CoverManager::pump_main_thread() {
    std::vector<CompletedDownload> done;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        drain_invalidations_locked();
        if (!completed_queue_.empty()) {
            done.swap(completed_queue_);
        }
    }
    for (auto& item : done) {
        if (item.on_complete) {
            item.on_complete(item.success, item.path);
        }
    }
}

std::filesystem::path CoverManager::covers_dir() {
    return GameLibrary::default_path().parent_path() / "covers";
}

bool CoverManager::is_image_file(const std::filesystem::path& path) {
    const std::string ext = path.extension().string();
    std::string lower_ext;
    for (char c : ext)
        lower_ext.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return (lower_ext == ".png" || lower_ext == ".jpg" || lower_ext == ".jpeg" ||
            lower_ext == ".bmp" || lower_ext == ".webp");
}

std::string CoverManager::get_system_name(const std::string& platform_key) {
    if (platform_key == "nes")
        return "Nintendo - Nintendo Entertainment System";
    if (platform_key == "snes")
        return "Nintendo - Super Nintendo Entertainment System";
    if (platform_key == "gb")
        return "Nintendo - Game Boy";
    if (platform_key == "gbc")
        return "Nintendo - Game Boy Color";
    if (platform_key == "gba")
        return "Nintendo - Game Boy Advance";
    if (platform_key == "sms")
        return "Sega - Master System - Mark III";
    if (platform_key == "gg")
        return "Sega - Game Gear";
    if (platform_key == "pce")
        return "NEC - PC Engine - TurboGrafx 16";
    if (platform_key == "genesis")
        return "Sega - Mega Drive - Genesis";
    if (platform_key == "nds")
        return "Nintendo - Nintendo DS";
    if (platform_key == "psp")
        return "Sony - PlayStation Portable";
    if (platform_key == "ps1")
        return "Sony - PlayStation";
    return "";
}

std::vector<std::string> CoverManager::get_candidate_names(const GameEntry& entry) {
    std::vector<std::string> list;
    auto add_unique = [&](const std::string& name) {
        if (!name.empty() && std::find(list.begin(), list.end(), name) == list.end()) {
            list.push_back(name);
        }
    };

    if (!entry.rom_path.empty()) {
        add_unique(entry.rom_path.stem().string());
    }
    add_unique(entry.title);

    const char* regions[] = {
        " (World)",  " (USA)",   " (World) (Rev A)", " (USA, Europe)",
        " (Europe)", " (Japan)", " (Japan) (En)",
    };
    for (const char* reg : regions) {
        add_unique(entry.title + reg);
        if (!entry.rom_path.empty()) {
            add_unique(entry.rom_path.stem().string() + reg);
        }
    }

    std::string upper_title = entry.title;
    for (char& c : upper_title)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

    if (upper_title.find("POKEMON") != std::string::npos ||
        upper_title.find("POKÉMON") != std::string::npos) {
        if (upper_title.find("FIRE") != std::string::npos) {
            add_unique("Pokemon - FireRed Version (USA)");
            add_unique("Pokemon - FireRed Version (USA, Europe)");
        } else if (upper_title.find("LEAF") != std::string::npos) {
            add_unique("Pokemon - LeafGreen Version (USA)");
            add_unique("Pokemon - LeafGreen Version (USA, Europe)");
        } else if (upper_title.find("EMER") != std::string::npos) {
            add_unique("Pokemon - Emerald Version (USA, Europe)");
        } else if (upper_title.find("RUBY") != std::string::npos) {
            add_unique("Pokemon - Ruby Version (USA, Europe)");
        } else if (upper_title.find("SAPP") != std::string::npos) {
            add_unique("Pokemon - Sapphire Version (USA, Europe)");
        } else if (upper_title.find("RED") != std::string::npos) {
            add_unique("Pokemon - Red Version (USA, Europe)");
        } else if (upper_title.find("BLUE") != std::string::npos) {
            add_unique("Pokemon - Blue Version (USA, Europe)");
        } else if (upper_title.find("YELLOW") != std::string::npos) {
            add_unique("Pokemon - Yellow Version - Special Pikachu Edition (USA, Europe)");
        } else if (upper_title.find("GOLD") != std::string::npos) {
            add_unique("Pokemon - Gold Version (USA, Europe)");
        } else if (upper_title.find("SILVER") != std::string::npos) {
            add_unique("Pokemon - Silver Version (USA, Europe)");
        } else if (upper_title.find("CRYSTAL") != std::string::npos) {
            add_unique("Pokemon - Crystal Version (USA, Europe)");
        }
    }
    if (upper_title.find("TETRIS") != std::string::npos) {
        add_unique("Tetris (World) (Rev A)");
        add_unique("Tetris (Japan) (En)");
        add_unique("Tetris (USA)");
    }
    if (upper_title.find("SUPER MARIO BROS") != std::string::npos || upper_title == "SMB") {
        add_unique("Super Mario Bros. (World)");
        add_unique("Super Mario Bros. (USA)");
        add_unique("Super Mario Bros. (Europe)");
        add_unique("Super Mario Bros. 2 (USA)");
        add_unique("Super Mario Bros. 3 (USA)");
    }
    if (upper_title.find("SUPER MARIO WORLD") != std::string::npos || upper_title == "SMW") {
        add_unique("Super Mario World (USA)");
        add_unique("Super Mario World (Europe)");
    }
    if (upper_title.find("ZELDA") != std::string::npos) {
        add_unique("Legend of Zelda, The - A Link to the Past (USA)");
        add_unique("Legend of Zelda, The (USA)");
        add_unique("Legend of Zelda, The - Link's Awakening (USA, Europe)");
        add_unique("Legend of Zelda, The - The Minish Cap (USA)");
    }
    if (upper_title.find("DONKEY KONG") != std::string::npos || upper_title == "DK") {
        add_unique("Donkey Kong (World) (Rev A)");
        add_unique("Donkey Kong (USA)");
        add_unique("Donkey Kong Country (USA)");
    }

    return list;
}

bool CoverManager::download_http_to_file(const std::string& url,
                                         const std::filesystem::path& dest) {
    if (!is_https_url(url)) {
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);

#if defined(_WIN32)
    std::wstring wide_url(url.begin(), url.end());
    std::wstring wide_dest = dest.wstring();
    DeleteUrlCacheEntryW(wide_url.c_str());

    HRESULT hr = URLDownloadToFileW(nullptr, wide_url.c_str(), wide_dest.c_str(), 0, nullptr);
    if (SUCCEEDED(hr)) {
        if (std::filesystem::exists(dest, ec) && std::filesystem::file_size(dest, ec) > 0) {
            return true;
        }
    }
#endif
    return dragon::download_url_to_file(url, dest);
}

void CoverManager::worker_loop() {
    while (true) {
        DownloadRequest req;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stop_worker_ || !request_queue_.empty(); });
            if (stop_worker_ || cancel_requested_.load()) {
                return;
            }
            req = std::move(request_queue_.front());
            request_queue_.pop_front();
        }

        const std::string sha = normalize_sha1(req.entry.sha1);
        const std::string system = get_system_name(req.entry.platform);
        if (system.empty()) {
            std::lock_guard<std::mutex> lock(mutex_);
            downloading_.erase(sha);
            if (!stop_worker_ && req.on_complete) {
                completed_queue_.push_back(CompletedDownload{false, {}, std::move(req.on_complete)});
            }
            continue;
        }

        const auto candidates = get_candidate_names(req.entry);
        const auto target_file = covers_dir() / (sha + ".png");

        bool success = false;
        for (const auto& cand : candidates) {
            if (cancel_requested_.load()) {
                break;
            }
            const std::string url =
                "https://raw.githubusercontent.com/libretro/libretro-thumbnails/master/" +
                url_encode(system) + "/Named_Boxarts/" + url_encode(cand) + ".png";
            if (download_http_to_file(url, target_file)) {
                success = true;
                break;
            }
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            downloading_.erase(sha);
            if (stop_worker_ || cancel_requested_.load()) {
                return;
            }
            if (success) {
                pending_invalidations_.insert(sha);
            }
            if (req.on_complete) {
                completed_queue_.push_back(CompletedDownload{
                    success, success ? target_file : std::filesystem::path{},
                    std::move(req.on_complete)});
            }
        }
    }
}

bool CoverManager::download_cover_async(
    const GameEntry& entry,
    std::function<void(bool success, const std::filesystem::path& path)> on_complete) {
    if (!is_valid_sha1(entry.sha1)) {
        return false;
    }
    const std::string sha = normalize_sha1(entry.sha1);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_worker_ || cancel_requested_.load() || downloading_.count(sha) > 0) {
            return false;
        }
        downloading_.insert(sha);
        GameEntry norm_entry = entry;
        norm_entry.sha1 = sha;
        request_queue_.push_back(DownloadRequest{std::move(norm_entry), std::move(on_complete)});
        if (!worker_started_) {
            worker_thread_ = std::thread(&CoverManager::worker_loop, this);
            worker_started_ = true;
        }
    }
    cv_.notify_one();
    return true;
}

std::filesystem::path CoverManager::assign_manual_cover(const std::string& sha1,
                                                        const std::filesystem::path& source_path) {
    if (!is_valid_sha1(sha1)) {
        return {};
    }
    const std::string sha = normalize_sha1(sha1);
    std::error_code ec;
    if (!std::filesystem::exists(source_path, ec) || !is_image_file(source_path)) {
        return {};
    }
    const auto dir = covers_dir();
    std::filesystem::create_directories(dir, ec);

    std::string ext = source_path.extension().string();
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (ext.empty()) {
        ext = ".png";
    }
    const auto target = dir / (sha + ext);

    std::filesystem::copy_file(source_path, target,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        return {};
    }

    invalidate(sha);
    return target;
}

void CoverManager::invalidate(const std::string& sha1) {
    if (!is_valid_sha1(sha1)) {
        return;
    }
    const std::string sha = normalize_sha1(sha1);
    std::lock_guard<std::mutex> lock(mutex_);
    pending_invalidations_.insert(sha);
}

bool CoverManager::is_downloading(const std::string& sha1) const {
    if (!is_valid_sha1(sha1)) {
        return false;
    }
    const std::string sha = normalize_sha1(sha1);
    std::lock_guard<std::mutex> lock(mutex_);
    return downloading_.count(sha) > 0;
}

SDL_Texture* CoverManager::get_texture(SDL_Renderer* renderer, const std::string& sha1,
                                       const std::filesystem::path& cover_path) {
    if (!renderer || !is_valid_sha1(sha1)) {
        return nullptr;
    }
    const std::string sha = normalize_sha1(sha1);
    std::lock_guard<std::mutex> lock(mutex_);
    drain_invalidations_locked();

    auto it = textures_.find(sha);
    if (it != textures_.end()) {
        return it->second;
    }

    std::filesystem::path file_to_load;
    std::error_code ec;
    if (!cover_path.empty() && std::filesystem::exists(cover_path, ec)) {
        file_to_load = cover_path;
    } else {
        const auto cdir = covers_dir();
        const std::string exts[] = {".png", ".jpg", ".jpeg", ".bmp", ".webp"};
        for (const auto& ext : exts) {
            const auto candidate = cdir / (sha + ext);
            if (std::filesystem::exists(candidate, ec)) {
                file_to_load = candidate;
                break;
            }
        }
    }

    if (file_to_load.empty()) {
        textures_[sha] = nullptr;
        return nullptr;
    }

    std::ifstream stream(file_to_load, std::ios::binary | std::ios::ate);
    if (!stream) {
        textures_[sha] = nullptr;
        return nullptr;
    }
    const std::streamsize size = stream.tellg();
    if (size <= 0) {
        textures_[sha] = nullptr;
        return nullptr;
    }
    stream.seekg(0, std::ios::beg);
    std::vector<uint8_t> buffer(static_cast<size_t>(size));
    if (!stream.read(reinterpret_cast<char*>(buffer.data()), size)) {
        textures_[sha] = nullptr;
        return nullptr;
    }

    int w = 0, h = 0, channels = 0;
    unsigned char* pixels =
        stbi_load_from_memory(buffer.data(), static_cast<int>(buffer.size()), &w, &h, &channels, 4);
    if (!pixels) {
        textures_[sha] = nullptr;
        return nullptr;
    }

    SDL_Texture* tex =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (tex) {
        SDL_UpdateTexture(tex, nullptr, pixels, w * 4);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    }
    stbi_image_free(pixels);

    textures_[sha] = tex;
    return tex;
}

}  // namespace dragon::studio
