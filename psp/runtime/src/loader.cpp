#include "psp/loader.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>
#include <span>
#include <unordered_map>

#include "dragon/file_io.h"
#include "dragon/sha1.h"
#include "psp/hle.h"

#ifdef DRAGON_HAVE_ZLIB
#include <zlib.h>
#endif

namespace dragon::psp {

namespace {

inline uint16_t rd16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8U);
}

inline uint32_t rd32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8U) |
           (static_cast<uint32_t>(p[2]) << 16U) | (static_cast<uint32_t>(p[3]) << 24U);
}

inline uint64_t rd64(const uint8_t* p) noexcept {
    return static_cast<uint64_t>(rd32(p)) | (static_cast<uint64_t>(rd32(p + 4)) << 32U);
}

inline void wr32(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFU);
    p[1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    p[2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    p[3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

std::string to_upper_path(std::string s) {
    for (char& c : s) {
        if (c == '\\')
            c = '/';
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    while (!s.empty() && s.front() == '/')
        s.erase(s.begin());
    const auto semi = s.find(';');
    if (semi != std::string::npos)
        s.resize(semi);
    return s;
}

uint8_t* find_in_segments(std::vector<LoadedSegment>& segs, uint32_t vaddr, size_t need) {
    for (auto& s : segs) {
        if (vaddr >= s.vaddr && vaddr < s.vaddr + s.data.size()) {
            const size_t off = static_cast<size_t>(vaddr - s.vaddr);
            if (off + need <= s.data.size()) {
                return s.data.data() + off;
            }
        }
    }
    return nullptr;
}

const uint8_t* find_in_segments_const(const std::vector<LoadedSegment>& segs, uint32_t vaddr,
                                      size_t need) {
    for (const auto& s : segs) {
        if (vaddr >= s.vaddr && vaddr < s.vaddr + s.data.size()) {
            const size_t off = static_cast<size_t>(vaddr - s.vaddr);
            if (off + need <= s.data.size()) {
                return s.data.data() + off;
            }
        }
    }
    return nullptr;
}

std::string read_cstr_from_segs(const std::vector<LoadedSegment>& segs, uint32_t vaddr) {
    std::string out;
    for (uint32_t i = 0; i < 64U; ++i) {
        const uint8_t* p = find_in_segments_const(segs, vaddr + i, 1);
        if (!p || *p == 0)
            break;
        out.push_back(static_cast<char>(*p));
    }
    return out;
}

void apply_prx_relocations(const uint8_t* elf, size_t elf_size,
                           const std::vector<uint32_t>& seg_bases, std::vector<LoadedSegment>& segs,
                           uint32_t reloc_off, uint32_t reloc_size, uint32_t sh_type) {
    if (sh_type == 0x700000A0U) {
        // Standard PRX Elf32_Rel entries: r_offset (4B), r_info (4B)
        // r_info: bits 0..7 = type, bits 8..15 = ofs_base_seg, bits 16..23 = addr_base_seg
        // Per MIPS ELF / PSP PRX relocation rules, multiple consecutive R_MIPS_HI16
        // entries can precede a single R_MIPS_LO16 and all pair with that LO16's addend.
        struct PendingHi16 {
            uint32_t patch_va = 0;
            uint32_t base = 0;
        };
        std::vector<PendingHi16> pending_hi16;
        for (uint32_t off = 0; off + 8U <= reloc_size; off += 8U) {
            if (reloc_off + off + 8U > elf_size)
                break;
            const uint32_t r_offset = rd32(elf + reloc_off + off);
            const uint32_t r_info = rd32(elf + reloc_off + off + 4U);
            const uint8_t type = static_cast<uint8_t>(r_info & 0xFFU);
            const uint8_t ofs_seg = static_cast<uint8_t>((r_info >> 8U) & 0xFFU);
            const uint8_t addr_seg = static_cast<uint8_t>((r_info >> 16U) & 0xFFU);
            if (ofs_seg >= seg_bases.size() || addr_seg >= seg_bases.size())
                continue;
            const uint32_t patch_va = seg_bases[ofs_seg] + r_offset;
            const uint32_t base = seg_bases[addr_seg];
            uint8_t* dst = find_in_segments(segs, patch_va, 4);
            if (!dst)
                continue;
            uint32_t op = rd32(dst);
            switch (type) {
                case 0:
                    break;  // R_MIPS_NONE
                case 1: {   // R_MIPS_16
                    const int32_t imm = static_cast<int16_t>(op & 0xFFFFU);
                    const uint32_t relocated = static_cast<uint32_t>(imm) + base;
                    wr32(dst, (op & 0xFFFF0000U) | (relocated & 0xFFFFU));
                    break;
                }
                case 2:  // R_MIPS_32
                    op += base;
                    wr32(dst, op);
                    break;
                case 4: {  // R_MIPS_26
                    uint32_t target = ((op & 0x03FFFFFFU) << 2U) + base;
                    op = (op & 0xFC000000U) | ((target >> 2U) & 0x03FFFFFFU);
                    wr32(dst, op);
                    break;
                }
                case 5:  // R_MIPS_HI16 (queue until matching R_MIPS_LO16)
                    pending_hi16.push_back({patch_va, base});
                    break;
                case 6: {  // R_MIPS_LO16
                    const int32_t lo = static_cast<int16_t>(op & 0xFFFFU);
                    for (const auto& hi : pending_hi16) {
                        uint8_t* hi_dst = find_in_segments(segs, hi.patch_va, 4);
                        if (!hi_dst)
                            continue;
                        const uint32_t hi_op = rd32(hi_dst);
                        const uint32_t full =
                            ((hi_op & 0xFFFFU) << 16U) + static_cast<uint32_t>(lo) + hi.base;
                        const uint32_t new_hi = ((full + 0x8000U) >> 16U) & 0xFFFFU;
                        wr32(hi_dst, (hi_op & 0xFFFF0000U) | new_hi);
                    }
                    pending_hi16.clear();
                    const uint32_t full_lo = static_cast<uint32_t>(lo) + base;
                    wr32(dst, (op & 0xFFFF0000U) | (full_lo & 0xFFFFU));
                    break;
                }
                case 7:  // R_MIPS_GPREL16 (GP-relative, invariant under segment relocation)
                    break;
                default:
                    break;
            }
        }
        // Flush any trailing unpaired R_MIPS_HI16 with implicit lo=0.
        for (const auto& hi : pending_hi16) {
            uint8_t* hi_dst = find_in_segments(segs, hi.patch_va, 4);
            if (!hi_dst)
                continue;
            const uint32_t hi_op = rd32(hi_dst);
            const uint32_t full = ((hi_op & 0xFFFFU) << 16U) + hi.base;
            const uint32_t new_hi = ((full + 0x8000U) >> 16U) & 0xFFFFU;
            wr32(hi_dst, (hi_op & 0xFFFF0000U) | new_hi);
        }
    }
}

uint32_t prx_va(const LoadedPspImage& out, uint32_t value) {
    // PRX relocations normally turn module-info pointers into absolute addresses.
    // Be defensive for unrelocated images: values below the load base are offsets.
    if (out.is_prx && value != 0U && value < out.base_addr) {
        return value + out.base_addr;
    }
    return value;
}

void scan_module_imports(LoadedPspImage& out, uint32_t modinfo_va) {
    // SceModuleInfo layout (52 bytes):
    // +0x00: uint16_t modattribute, uint8_t modversion[2]
    // +0x04: char modname[28]
    // +0x20: uint32_t gp_value
    // +0x24: uint32_t ent_top, +0x28: ent_end
    // +0x2C: uint32_t stub_top, +0x30: stub_end
    const uint8_t* mi = find_in_segments_const(out.segments, modinfo_va, 52);
    if (!mi)
        return;

    const uint32_t gp = rd32(mi + 0x20U);
    if (gp != 0U)
        out.gp_value = gp;

    uint32_t stub_top = prx_va(out, rd32(mi + 0x2CU));
    uint32_t stub_end = prx_va(out, rd32(mi + 0x30U));
    if (stub_end <= stub_top)
        return;

    uint32_t next_syscall = PspHle::kSyscallBase;
    uint32_t cur = stub_top;
    while (cur + 20U <= stub_end) {
        const uint8_t* hdr = find_in_segments_const(out.segments, cur, 20);
        if (!hdr)
            break;
        const uint32_t name_va = prx_va(out, rd32(hdr + 0x00U));
        const uint8_t len_words = hdr[0x09U];  // struct size in 32-bit words (usually 5 or 6)
        const uint16_t func_count = rd16(hdr + 0x0AU);
        const uint32_t nid_table_va = prx_va(out, rd32(hdr + 0x0CU));
        const uint32_t stub_table_va = prx_va(out, rd32(hdr + 0x10U));
        const std::string mod_name = read_cstr_from_segs(out.segments, name_va);

        for (uint16_t i = 0; i < func_count; ++i) {
            const uint8_t* nid_ptr = find_in_segments_const(out.segments, nid_table_va + i * 4U, 4);
            if (!nid_ptr)
                break;
            NidStubImport imp{};
            imp.module_name = mod_name;
            imp.nid = rd32(nid_ptr);
            imp.stub_addr = stub_table_va + static_cast<uint32_t>(i) * 8U;
            imp.syscall_code = next_syscall++;
            out.imports.push_back(std::move(imp));
        }

        const uint32_t step = (len_words >= 5U) ? static_cast<uint32_t>(len_words) * 4U : 20U;
        cur += step;
    }
}

void scan_module_exports(LoadedPspImage& out, uint32_t modinfo_va) {
    // .lib.ent entries are 16 bytes:
    // +0x00 name pointer (0 for the module's own export)
    // +0x04 flags (0x80000000 = module export, 0x40010011 = library export)
    // +0x08 version[2], +0x0A uint16 num_functions
    // +0x0C pointer to { u32 nid[num_func+num_vars]; u32 addr[num_func+num_vars]; }
    const uint8_t* mi = find_in_segments_const(out.segments, modinfo_va, 52);
    if (!mi)
        return;
    out.module_info_addr = modinfo_va;

    uint32_t ent_top = prx_va(out, rd32(mi + 0x24U));
    uint32_t ent_end = prx_va(out, rd32(mi + 0x28U));
    if (ent_end <= ent_top)
        return;

    for (uint32_t cur = ent_top; cur + 16U <= ent_end; cur += 16U) {
        const uint8_t* ent = find_in_segments_const(out.segments, cur, 16U);
        if (!ent)
            break;
        const uint32_t name_va = rd32(ent + 0x00U);
        const uint32_t flags = rd32(ent + 0x04U);
        const uint8_t num_vars = ent[0x09U];
        const uint16_t num_funcs = rd16(ent + 0x0AU);
        const uint32_t table_va = prx_va(out, rd32(ent + 0x0CU));
        const bool is_module_export = (flags & 0x80000000U) != 0U && name_va == 0U;
        if (!is_module_export)
            continue;

        const uint32_t count = static_cast<uint32_t>(num_funcs) + num_vars;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* nid_ptr =
                find_in_segments_const(out.segments, table_va + i * 4U, 4U);
            const uint8_t* addr_ptr =
                find_in_segments_const(out.segments, table_va + (count + i) * 4U, 4U);
            if (!nid_ptr || !addr_ptr)
                break;
            const uint32_t nid = rd32(nid_ptr);
            const uint32_t addr = prx_va(out, rd32(addr_ptr));
            if (nid == 0xD632ACDBU && out.module_start == 0U) {
                out.module_start = addr;
            } else if (nid == 0xCEE8593CU && out.module_stop == 0U) {
                out.module_stop = addr;
            }
        }
    }

    if (out.module_start != 0U) {
        out.entry_point = out.module_start;
    }
}

void walk_iso_directory(const LoadedPspImage& img, uint32_t dir_lba, uint32_t dir_size,
                        const std::string& prefix, std::vector<IsoEntry>& out_entries,
                        int depth = 0) {
    if (depth > 8 || dir_size == 0 || dir_size > 1024U * 1024U)
        return;
    std::vector<uint8_t> buf(dir_size);
    if (!img.read_disc_bytes(static_cast<uint64_t>(dir_lba) * 2048ULL, buf.data(), buf.size())) {
        return;
    }

    size_t pos = 0;
    while (pos < buf.size()) {
        const uint8_t rec_len = buf[pos];
        if (rec_len == 0) {
            // Advance to next 2048-byte sector boundary
            pos = ((pos / 2048U) + 1U) * 2048U;
            continue;
        }
        if (pos + rec_len > buf.size() || rec_len < 34U)
            break;
        const uint32_t extent_lba = rd32(buf.data() + pos + 2U);
        const uint32_t data_len = rd32(buf.data() + pos + 10U);
        const uint8_t flags = buf[pos + 25U];
        const uint8_t name_len = buf[pos + 32U];
        if (pos + 33U + name_len <= buf.size() && name_len > 0) {
            // Skip "." (0x00) and ".." (0x01)
            if (!(name_len == 1 && (buf[pos + 33U] == 0x00 || buf[pos + 33U] == 0x01))) {
                std::string name(reinterpret_cast<const char*>(buf.data() + pos + 33U), name_len);
                const auto semi = name.find(';');
                if (semi != std::string::npos)
                    name.resize(semi);
                if (!name.empty() && name.back() == '.')
                    name.pop_back();
                const std::string full =
                    to_upper_path(prefix.empty() ? name : (prefix + "/" + name));
                const bool is_dir = (flags & 0x02U) != 0U;
                IsoEntry entry{full, extent_lba, data_len, is_dir};
                out_entries.push_back(entry);
                if (is_dir) {
                    walk_iso_directory(img, extent_lba, data_len, full, out_entries, depth + 1);
                }
            }
        }
        pos += rec_len;
    }
}

bool parse_iso_filesystem(LoadedPspImage& img, std::string& error) {
    // Primary Volume Descriptor at sector 16 (offset 0x8000)
    std::array<uint8_t, 2048> pvd{};
    if (!img.read_disc_bytes(16ULL * 2048ULL, pvd.data(), pvd.size())) {
        error = "failed to read ISO9660 Primary Volume Descriptor";
        return false;
    }
    if (pvd[0] != 0x01 || std::memcmp(pvd.data() + 1, "CD001", 5) != 0) {
        error = "invalid ISO9660 signature (missing CD001)";
        return false;
    }
    const uint32_t root_lba = rd32(pvd.data() + 156U + 2U);
    const uint32_t root_size = rd32(pvd.data() + 156U + 10U);
    img.iso_entries.clear();
    walk_iso_directory(img, root_lba, root_size, "", img.iso_entries);

    // Try PARAM.SFO for title / disc ID
    if (const IsoEntry* sfo = img.find_iso_entry("PSP_GAME/PARAM.SFO")) {
        std::vector<uint8_t> sfo_buf(sfo->size);
        if (img.read_disc_bytes(static_cast<uint64_t>(sfo->lba) * 2048ULL, sfo_buf.data(),
                                sfo_buf.size())) {
            parse_param_sfo(sfo_buf.data(), sfo_buf.size(), img.title, img.disc_id);
        }
    }

    // Prefer decrypted BOOT.BIN over encrypted ~PSP EBOOT.BIN when available.
    // For Prometheus CFW-patched ISOs (PROMETHEUS.PRX + EBOOT.OLD), EBOOT.BIN is
    // a kernel-mode chain-loader stub while EBOOT.OLD holds the original game ELF.
    const IsoEntry* boot = img.find_iso_entry("PSP_GAME/SYSDIR/BOOT.BIN");
    const IsoEntry* eboot_old = img.find_iso_entry("PSP_GAME/SYSDIR/EBOOT.OLD");
    const IsoEntry* prometheus = img.find_iso_entry("PSP_GAME/SYSDIR/PROMETHEUS.PRX");
    const IsoEntry* eboot = img.find_iso_entry("PSP_GAME/SYSDIR/EBOOT.BIN");
    const IsoEntry* chosen = nullptr;
    std::vector<uint8_t> exe_buf;

    auto try_entry = [&](const IsoEntry* entry) -> bool {
        if (!entry || entry->size < 64U)
            return false;
        std::vector<uint8_t> tmp(entry->size);
        if (!img.read_disc_bytes(static_cast<uint64_t>(entry->lba) * 2048ULL, tmp.data(),
                                 tmp.size())) {
            return false;
        }
        if (tmp.size() >= 4 && std::memcmp(tmp.data(),
                                           "\x7F"
                                           "ELF",
                                           4) == 0) {
            exe_buf = std::move(tmp);
            chosen = entry;
            return true;
        }
        return false;
    };

    const IsoEntry* prometheus_target = prometheus ? eboot_old : nullptr;
    if (!try_entry(boot) && !try_entry(prometheus_target) && !try_entry(eboot) &&
        !try_entry(eboot_old)) {
        // Check if EBOOT.BIN is encrypted ~PSP
        if (eboot && eboot->size >= 4) {
            std::array<uint8_t, 4> magic{};
            if (img.read_disc_bytes(static_cast<uint64_t>(eboot->lba) * 2048ULL, magic.data(), 4) &&
                std::memcmp(magic.data(), "~PSP", 4) == 0) {
                img.encrypted_eboot = true;
                error =
                    "encrypted commercial ~PSP EBOOT.BIN detected (decrypt BOOT.BIN/EBOOT.BIN "
                    "first)";
                return false;
            }
        }
        error = "no ELF executable found in ISO (checked PSP_GAME/SYSDIR/BOOT.BIN and EBOOT.BIN)";
        return false;
    }

    (void)chosen;
    return load_psp_elf_buffer(exe_buf.data(), exe_buf.size(), img, error);
}

}  // namespace

void parse_param_sfo(const uint8_t* data, size_t size, std::string& title, std::string& disc_id) {
    if (!data || size < 20U)
        return;
    if (data[0] != 0x00 || data[1] != 'P' || data[2] != 'S' || data[3] != 'F')
        return;
    const uint32_t key_table_off = rd32(data + 8U);
    const uint32_t data_table_off = rd32(data + 12U);
    const uint32_t count = rd32(data + 16U);

    for (uint32_t i = 0; i < count; ++i) {
        const size_t ent_off = 20U + static_cast<size_t>(i) * 16U;
        if (ent_off + 16U > size)
            break;
        const uint16_t key_off = rd16(data + ent_off);
        const uint16_t data_fmt = rd16(data + ent_off + 2U);
        const uint32_t data_len = rd32(data + ent_off + 4U);
        const uint32_t val_off = rd32(data + ent_off + 12U);
        if (key_table_off + key_off >= size)
            continue;
        std::string key;
        for (size_t k = key_table_off + key_off; k < size && data[k] != 0; ++k) {
            key.push_back(static_cast<char>(data[k]));
        }
        if ((data_fmt == 0x0204U || data_fmt == 0x0004U) && data_table_off + val_off < size &&
            data_len > 0) {
            const size_t max_n = std::min<size_t>(data_len, size - (data_table_off + val_off));
            std::string val(reinterpret_cast<const char*>(data + data_table_off + val_off), max_n);
            while (!val.empty() && val.back() == '\0')
                val.pop_back();
            if (key == "TITLE")
                title = val;
            else if (key == "DISC_ID")
                disc_id = val;
        }
    }
}

bool LoadedPspImage::read_disc_bytes(uint64_t offset, uint8_t* dst, size_t len) const {
    if (source_path.empty() || !dst)
        return false;
    if (len == 0)
        return true;

    if (!disc_cache)
        disc_cache = std::make_shared<DiscCache>();
    DiscCache& cache = *disc_cache;

    if (!is_cso)
        return cache.files.read(source_path, offset, dst, len);

#ifdef DRAGON_HAVE_ZLIB
    if (cso_block_size == 0 || cso_index.size() < 2 || disc_total_bytes == 0 ||
        disc_total_bytes > 2ULL * 1024ULL * 1024ULL * 1024ULL)
        return false;
    if (cache.source_size == 0) {
        std::error_code size_ec;
        const uint64_t size = std::filesystem::file_size(source_path, size_ec);
        if (size_ec)
            return false;
        cache.source_size = size;
    }
    const uint64_t source_size = cache.source_size;
    // About 1 MiB of decompressed blocks.
    const size_t capacity = std::max<size_t>(4U, (1U << 20) / cso_block_size);
    size_t done = 0;
    while (done < len) {
        const uint64_t cur_off = offset + done;
        const size_t blk = static_cast<size_t>(cur_off / cso_block_size);
        const size_t in_blk = static_cast<size_t>(cur_off % cso_block_size);
        const size_t take = std::min(len - done, static_cast<size_t>(cso_block_size) - in_blk);
        if (const std::vector<uint8_t>* hit = cache.blocks.find(blk)) {
            std::memcpy(dst + done, hit->data() + in_blk, take);
            done += take;
            continue;
        }
        if (blk + 1U >= cso_index.size())
            return false;

        const uint32_t idx0 = cso_index[blk];
        const uint32_t idx1 = cso_index[blk + 1U];
        const bool uncompressed = (idx0 & 0x80000000U) != 0U;
        if (cso_index_shift > 31U)
            return false;
        const uint64_t read_off = static_cast<uint64_t>(idx0 & 0x7FFFFFFFU) << cso_index_shift;
        const uint64_t next_off = static_cast<uint64_t>(idx1 & 0x7FFFFFFFU) << cso_index_shift;
        if (read_off >= source_size || next_off <= read_off || next_off > source_size)
            return false;
        const uint64_t chunk_len64 = next_off - read_off;
        const uint64_t max_chunk = static_cast<uint64_t>(cso_block_size) * 2ULL + 64ULL;
        if (chunk_len64 == 0 || chunk_len64 > max_chunk || chunk_len64 > SIZE_MAX ||
            chunk_len64 > std::numeric_limits<uInt>::max())
            return false;
        const size_t chunk_len = static_cast<size_t>(chunk_len64);

        std::vector<uint8_t> block_buf(cso_block_size);
        if (uncompressed) {
            if (!cache.files.read(source_path, read_off, block_buf.data(), block_buf.size()))
                return false;
        } else {
            cache.compressed.resize(chunk_len);
            if (!cache.files.read(source_path, read_off, cache.compressed.data(), chunk_len))
                return false;
            z_stream zs{};
            if (inflateInit2(&zs, -15) != Z_OK)
                return false;
            zs.next_in = cache.compressed.data();
            zs.avail_in = static_cast<uInt>(cache.compressed.size());
            zs.next_out = block_buf.data();
            zs.avail_out = static_cast<uInt>(block_buf.size());
            const int ret = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (ret != Z_STREAM_END || zs.total_out != block_buf.size())
                return false;
        }

        const auto& stored = cache.blocks.insert(blk, std::move(block_buf), capacity);
        std::memcpy(dst + done, stored.data() + in_blk, take);
        done += take;
    }
    return true;
#else
    return false;
#endif
}

const IsoEntry* LoadedPspImage::find_iso_entry(const std::string& path) const {
    const std::string norm = to_upper_path(path);
    for (const auto& e : iso_entries) {
        if (e.path == norm)
            return &e;
    }
    return nullptr;
}

bool load_psp_elf_buffer(const uint8_t* data, size_t size, LoadedPspImage& out,
                         std::string& error) {
    if (!data || size < 52U) {
        error = "PSP ELF buffer too small";
        return false;
    }
    if (std::memcmp(data,
                    "\x7F"
                    "ELF",
                    4) != 0) {
        error = "missing ELF magic header";
        return false;
    }
    // ELF32 little-endian MIPS (e_ident[4]=1, e_ident[5]=1, e_machine=8)
    if (data[4] != 1 || data[5] != 1) {
        error = "unsupported ELF class/endianness (expected ELF32 little-endian)";
        return false;
    }
    const uint16_t e_type = rd16(data + 16U);
    const uint16_t e_machine = rd16(data + 18U);
    if (e_machine != 8U) {
        error = "ELF e_machine is not MIPS (expected 8)";
        return false;
    }

    const bool is_prx = (e_type == 0xFFA0U);
    out.is_prx = is_prx;
    if (out.format == ImageFormat::Unknown) {
        out.format = is_prx ? ImageFormat::Prx : ImageFormat::Elf;
    }

    const uint32_t e_entry = rd32(data + 24U);
    const uint32_t e_phoff = rd32(data + 28U);
    const uint32_t e_shoff = rd32(data + 32U);
    const uint16_t e_phentsize = rd16(data + 42U);
    const uint16_t e_phnum = rd16(data + 44U);
    const uint16_t e_shentsize = rd16(data + 46U);
    const uint16_t e_shnum = rd16(data + 48U);
    const uint16_t e_shstrndx = rd16(data + 50U);

    out.base_addr = is_prx ? 0x08804000U : 0U;
    out.elf_entry_point = is_prx ? (out.base_addr + e_entry) : e_entry;
    out.entry_point = out.elf_entry_point;
    out.module_start = 0U;
    out.module_stop = 0U;
    out.module_info_addr = 0U;
    out.gp_value = 0U;
    out.segments.clear();
    out.imports.clear();

    std::vector<uint32_t> seg_bases;
    struct PendingRelocTable {
        uint32_t offset = 0;
        uint32_t size = 0;
        uint32_t type = 0;
    };
    std::vector<PendingRelocTable> ph_relocs;
    uint32_t max_end = 0x08804000U;
    uint32_t modinfo_paddr = 0;

    // Pass 1: load all PT_LOAD segments before applying any PRX relocations so
    // seg_bases contains every segment even if PT_PRXRELOC appears out of order.
    for (uint16_t i = 0; i < e_phnum; ++i) {
        const size_t poff = e_phoff + static_cast<size_t>(i) * e_phentsize;
        if (poff + 32U > size)
            break;
        const uint32_t p_type = rd32(data + poff + 0U);
        const uint32_t p_offset = rd32(data + poff + 4U);
        const uint32_t p_vaddr = rd32(data + poff + 8U);
        const uint32_t p_paddr = rd32(data + poff + 12U);
        const uint32_t p_filesz = rd32(data + poff + 16U);
        const uint32_t p_memsz = rd32(data + poff + 20U);

        if (p_type == 1U) {  // PT_LOAD
            const uint32_t load_va = is_prx ? (out.base_addr + p_vaddr) : p_vaddr;
            seg_bases.push_back(load_va);
            LoadedSegment seg{};
            seg.vaddr = load_va;
            seg.memsz = std::max(p_memsz, p_filesz);
            seg.data.assign(seg.memsz, 0U);
            if (p_filesz > 0 && p_offset < size) {
                const size_t copy_n = std::min<size_t>(p_filesz, size - p_offset);
                std::memcpy(seg.data.data(), data + p_offset, copy_n);
            }
            if (load_va + seg.memsz > max_end) {
                max_end = load_va + seg.memsz;
            }
            if (modinfo_paddr == 0 && p_paddr != 0 && p_paddr != p_vaddr) {
                modinfo_paddr = p_paddr;
            }
            out.segments.push_back(std::move(seg));
        } else if (p_type == 0x700000A0U && is_prx) {
            ph_relocs.push_back({p_offset, p_filesz, p_type});
        }
    }

    out.image_end = max_end;
    if (out.segments.empty()) {
        error = "ELF contains no PT_LOAD segments";
        return false;
    }

    // Pass 2: apply PRX relocations once. When PT_PRXRELOC program headers exist,
    // they span the concatenated SHT_PRXRELOC sections, so never apply both.
    const bool applied_ph_relocs = !ph_relocs.empty();
    for (const auto& rel : ph_relocs) {
        apply_prx_relocations(data, size, seg_bases, out.segments, rel.offset, rel.size, rel.type);
    }

    // Scan section headers for PRX relocations (fallback when no PT_PRXRELOC) and
    // .rodata.sceModuleInfo.
    uint32_t modinfo_va = 0;
    uint32_t shstr_off = 0;
    uint32_t shstr_size = 0;
    if (e_shoff != 0 && e_shstrndx < e_shnum &&
        e_shoff + static_cast<size_t>(e_shstrndx + 1U) * e_shentsize <= size) {
        const size_t so = e_shoff + static_cast<size_t>(e_shstrndx) * e_shentsize;
        shstr_off = rd32(data + so + 16U);
        shstr_size = rd32(data + so + 20U);
    }

    for (uint16_t i = 0; i < e_shnum; ++i) {
        const size_t soff = e_shoff + static_cast<size_t>(i) * e_shentsize;
        if (soff + 40U > size)
            break;
        const uint32_t sh_name = rd32(data + soff + 0U);
        const uint32_t sh_type = rd32(data + soff + 4U);
        const uint32_t sh_addr = rd32(data + soff + 12U);
        const uint32_t sh_offset = rd32(data + soff + 16U);
        const uint32_t sh_size = rd32(data + soff + 20U);

        if (is_prx && !applied_ph_relocs && sh_type == 0x700000A0U) {
            apply_prx_relocations(data, size, seg_bases, out.segments, sh_offset, sh_size, sh_type);
        }

        if (shstr_off <= size && shstr_size <= size - shstr_off && sh_name < shstr_size) {
            const char* sname = reinterpret_cast<const char*>(data + shstr_off + sh_name);
            const size_t name_room = static_cast<size_t>(shstr_size - sh_name);
            const void* terminator = std::memchr(sname, '\0', name_room);
            if (terminator && static_cast<const char*>(terminator) - sname == 21 &&
                std::memcmp(sname, ".rodata.sceModuleInfo", 21) == 0) {
                modinfo_va = is_prx ? (out.base_addr + sh_addr) : sh_addr;
            }
        }
    }

    if (modinfo_va == 0 && modinfo_paddr != 0) {
        // p_paddr in PSP PRX encodes file offset of SceModuleInfo
        const uint32_t p_off = modinfo_paddr & 0x7FFFFFFFU;
        for (uint16_t i = 0; i < e_phnum; ++i) {
            const size_t poff = e_phoff + static_cast<size_t>(i) * e_phentsize;
            if (poff + 32U > size)
                break;
            if (rd32(data + poff) != 1U)
                continue;
            const uint32_t p_offset = rd32(data + poff + 4U);
            const uint32_t p_vaddr = rd32(data + poff + 8U);
            const uint32_t p_filesz = rd32(data + poff + 16U);
            if (p_off >= p_offset && p_off < p_offset + p_filesz) {
                modinfo_va = (is_prx ? out.base_addr : 0U) + p_vaddr + (p_off - p_offset);
                break;
            }
        }
    }

    if (modinfo_va != 0) {
        scan_module_exports(out, modinfo_va);
        scan_module_imports(out, modinfo_va);
    }

    if (out.sha1_hex.empty()) {
        out.sha1_hex = dragon::sha1_hex(std::span<const uint8_t>(data, size));
    }
    return true;
}

bool load_psp_image(const std::filesystem::path& path, LoadedPspImage& out, std::string& error) {
    out = LoadedPspImage{};
    out.source_path = path;

    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        error = "failed to open PSP file: " + path.string();
        return false;
    }
    const auto file_size = static_cast<uint64_t>(f.tellg());
    if (file_size < 40U) {
        error = "PSP file is too small";
        return false;
    }
    f.seekg(0, std::ios::beg);
    std::array<uint8_t, 40> hdr{};
    f.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));

    // 1. Direct ELF / PRX
    if (std::memcmp(hdr.data(),
                    "\x7F"
                    "ELF",
                    4) == 0) {
        std::vector<uint8_t> buf = dragon::try_read_binary_file(path);
        if (buf.empty()) {
            error = "failed to read PSP ELF file: " + path.string();
            return false;
        }
        out.title = path.stem().string();
        out.sha1_hex = dragon::sha1_hex(buf);
        return load_psp_elf_buffer(buf.data(), buf.size(), out, error);
    }

    // 2. PBP container ("\0PBP")
    if (hdr[0] == 0x00 && hdr[1] == 'P' && hdr[2] == 'B' && hdr[3] == 'P') {
        out.format = ImageFormat::Pbp;
        std::vector<uint8_t> buf = dragon::try_read_binary_file(path);
        if (buf.empty()) {
            error = "failed to read PSP PBP file: " + path.string();
            return false;
        }
        out.sha1_hex = dragon::sha1_hex(buf);
        const uint32_t sfo_off = rd32(buf.data() + 8U);
        const uint32_t icon0_off = rd32(buf.data() + 12U);
        const uint32_t data_psp_off = rd32(buf.data() + 32U);
        const uint32_t data_psar_off = rd32(buf.data() + 36U);
        if (sfo_off < buf.size() && icon0_off > sfo_off) {
            const size_t sfo_len = std::min<size_t>(icon0_off - sfo_off, buf.size() - sfo_off);
            parse_param_sfo(buf.data() + sfo_off, sfo_len, out.title, out.disc_id);
        }
        if (out.title.empty())
            out.title = path.stem().string();
        if (data_psp_off >= buf.size()) {
            error = "PBP DATA.PSP offset out of bounds";
            return false;
        }
        const uint32_t psp_end = (data_psar_off > data_psp_off && data_psar_off <= buf.size())
                                     ? data_psar_off
                                     : static_cast<uint32_t>(buf.size());
        const size_t psp_len = static_cast<size_t>(psp_end - data_psp_off);
        if (psp_len >= 4 && std::memcmp(buf.data() + data_psp_off, "~PSP", 4) == 0) {
            out.encrypted_eboot = true;
            error = "encrypted ~PSP DATA.PSP inside PBP";
            return false;
        }
        return load_psp_elf_buffer(buf.data() + data_psp_off, psp_len, out, error);
    }

    // 3. CSO compressed ISO ("CISO")
    if (std::memcmp(hdr.data(), "CISO", 4) == 0) {
        out.format = ImageFormat::Cso;
        out.is_cso = true;
        out.disc_total_bytes = rd64(hdr.data() + 8U);
        out.cso_block_size = rd32(hdr.data() + 16U);
        out.cso_index_shift = hdr[21U];
        constexpr uint64_t kMaxCsoBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL;
        constexpr uint32_t kMaxCsoBlockSize = 1024U * 1024U;
        if (out.cso_block_size == 0 || out.cso_block_size > kMaxCsoBlockSize ||
            (out.cso_block_size & (out.cso_block_size - 1U)) != 0U ||
            out.disc_total_bytes == 0 || out.disc_total_bytes > kMaxCsoBytes ||
            out.cso_index_shift > 31U) {
            error = "invalid CSO header";
            return false;
        }
        const uint64_t num_blocks64 = out.disc_total_bytes / out.cso_block_size +
                                      (out.disc_total_bytes % out.cso_block_size != 0U ? 1U : 0U);
        if (num_blocks64 == 0 || num_blocks64 > 1024ULL * 1024ULL) {
            error = "CSO block count exceeds limit";
            return false;
        }
        const uint32_t declared_header_size = rd32(hdr.data() + 4U);
        // A common legacy CISO producer leaves the reserved header-size field at 0;
        // the fixed CISO header is still 24 bytes in that form.
        const uint32_t header_size = declared_header_size == 0U ? 24U : declared_header_size;
        const uint64_t index_bytes = (num_blocks64 + 1ULL) * sizeof(uint32_t);
        if (header_size < 24U || header_size > file_size ||
            index_bytes > file_size - header_size) {
            error = "CSO index table is out of bounds";
            return false;
        }
        const size_t num_blocks = static_cast<size_t>(num_blocks64);
        out.cso_index.resize(num_blocks + 1U);
        f.seekg(static_cast<std::streamoff>(header_size), std::ios::beg);
        f.read(reinterpret_cast<char*>(out.cso_index.data()),
               static_cast<std::streamsize>(out.cso_index.size() * sizeof(uint32_t)));
        if (f.gcount() != static_cast<std::streamsize>(index_bytes)) {
            error = "truncated CSO index table";
            return false;
        }
        out.title = path.stem().string();
        // Fast deterministic hash over header + index
        out.sha1_hex = dragon::sha1_hex(hdr);
        return parse_iso_filesystem(out, error);
    }

    // 4. Raw ISO9660
    if (file_size >= 17ULL * 2048ULL) {
        out.format = ImageFormat::Iso;
        out.is_cso = false;
        out.disc_total_bytes = file_size;
        out.title = path.stem().string();
        std::array<uint8_t, 2048> pvd{};
        if (out.read_disc_bytes(16ULL * 2048ULL, pvd.data(), pvd.size())) {
            out.sha1_hex = dragon::sha1_hex(pvd);
        }
        return parse_iso_filesystem(out, error);
    }

    error = "unrecognized PSP image format";
    return false;
}

}  // namespace dragon::psp
