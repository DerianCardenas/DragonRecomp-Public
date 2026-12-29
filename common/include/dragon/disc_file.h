#pragma once

// Disc image access shared by the PSP and PS1 runtimes (Spec 008, task 5.3):
// files stay open between sector reads, and decompressed blocks are kept in a
// least-recently-used cache.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <list>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dragon {

// Read-only files opened on first use and kept open. One disc may span several
// (one per track of a .cue sheet).
class DiscFiles {
public:
    // True only when all `len` bytes at `offset` were read.
    bool read(const std::filesystem::path& path, uint64_t offset, void* dst, size_t len) {
        std::ifstream* f = open(path);
        if (f == nullptr) {
            return false;
        }
        f->clear();  // a short read leaves eofbit set
        f->seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        f->read(static_cast<char*>(dst), static_cast<std::streamsize>(len));
        return f->gcount() == static_cast<std::streamsize>(len);
    }

    size_t open_count() const noexcept { return files_.size(); }

private:
    std::ifstream* open(const std::filesystem::path& path) {
        const auto it = files_.find(path);
        if (it != files_.end()) {
            return &it->second;
        }
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            return nullptr;  // not remembered: the file may appear later
        }
        return &files_.emplace(path, std::move(f)).first->second;
    }

    std::map<std::filesystem::path, std::ifstream> files_;
};

class BlockCache {
public:
    // The cached block, now the most recently used, or nullptr. The pointer
    // lasts until the next insert().
    const std::vector<uint8_t>* find(uint64_t key) {
        const auto it = index_.find(key);
        if (it == index_.end()) {
            return nullptr;
        }
        blocks_.splice(blocks_.begin(), blocks_, it->second);
        return &it->second->second;
    }

    // Stores `data` under `key`, evicting the least recently used blocks past
    // `capacity` entries.
    const std::vector<uint8_t>& insert(uint64_t key, std::vector<uint8_t> data, size_t capacity) {
        blocks_.emplace_front(key, std::move(data));
        index_[key] = blocks_.begin();
        while (blocks_.size() > capacity && blocks_.size() > 1U) {
            index_.erase(blocks_.back().first);
            blocks_.pop_back();
        }
        return blocks_.front().second;
    }

    size_t size() const noexcept { return blocks_.size(); }

private:
    using Block = std::pair<uint64_t, std::vector<uint8_t>>;
    std::list<Block> blocks_;  // front = most recently used
    std::unordered_map<uint64_t, std::list<Block>::iterator> index_;
};

}  // namespace dragon
