#pragma once

// Guest address -> recompiled function lookup of the MD, NDS, PSP and PS1
// runtimes (Spec 008, task 5.4): a sorted flat table behind a direct-mapped
// cache of 4096 entries. Lookups never allocate.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace dragon {

template <typename Key, typename Fn>
class DispatchTable {
public:
    using Entry = std::pair<Key, Fn>;
    static constexpr unsigned kCacheBits = 12U;

    // Replaces the table. Of several entries with one key the last one wins.
    void assign(std::vector<Entry> entries) {
        std::stable_sort(entries.begin(), entries.end(),
                         [](const Entry& a, const Entry& b) { return a.first < b.first; });
        entries_.clear();
        entries_.reserve(entries.size());
        for (const Entry& e : entries) {
            if (!entries_.empty() && entries_.back().first == e.first) {
                entries_.back() = e;
            } else {
                entries_.push_back(e);
            }
        }
        cache_.assign(entries_.empty() ? 0U : size_t{1} << kCacheBits, Slot{});
    }

    // The function registered for `key`, or a null Fn.
    Fn find(Key key) const noexcept {
        if (entries_.empty()) {
            return Fn{};
        }
        Slot& slot = cache_[slot_index(key)];
        if (!slot.valid || slot.key != key) {
            const auto it =
                std::lower_bound(entries_.begin(), entries_.end(), key,
                                 [](const Entry& e, Key k) { return e.first < k; });
            // Misses are cached too: they repeat while the interpreter runs a block.
            slot = Slot{key, (it != entries_.end() && it->first == key) ? it->second : Fn{}, true};
        }
        return slot.fn;
    }

    bool empty() const noexcept { return entries_.empty(); }
    size_t size() const noexcept { return entries_.size(); }

private:
    struct Slot {
        Key key{};
        Fn fn{};
        bool valid = false;
    };

    static size_t slot_index(Key key) noexcept {
        // Fibonacci hashing: instruction alignment leaves the low bits constant.
        return static_cast<size_t>((static_cast<uint64_t>(key) * 0x9E3779B97F4A7C15ULL) >>
                                   (64U - kCacheBits));
    }

    std::vector<Entry> entries_;
    mutable std::vector<Slot> cache_;
};

}  // namespace dragon
