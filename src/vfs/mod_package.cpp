#include "openbl/vfs/mod_package.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/text_encoding.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>

namespace openbl::vfs {

namespace fs = std::filesystem;

namespace {

using formats::FormatError;

constexpr std::uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50;
constexpr std::uint16_t kUtf8 = 0x0800, kStored = 0, kDeflated = 8;
constexpr std::size_t kLocalSize = 30, kCentralSize = 46, kEndSize = 22, kChunk = 1 << 18;
constexpr std::uint32_t kFirstDay = 0x00210000; // 1 January 1980: a package does not say when its files were written.
constexpr std::uintmax_t kMost = std::numeric_limits<std::uint32_t>::max() - 1; // Without ZIP64.

std::string utf8(const fs::path& path) {
    const std::u8string s = path.generic_u8string();
    return {s.begin(), s.end()};
}

fs::path from_utf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return out;
}

bool is_utf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const std::size_t n = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
        if (n == 0 || i + n > s.size()) {
            return false;
        }
        for (std::size_t k = 1; k < n; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80) {
                return false;
            }
        }
        i += n;
    }
    return true;
}

void put(std::string& out, std::uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out += static_cast<char>(value >> (8 * i) & 0xff);
    }
}

std::uint32_t get(std::string_view s, std::size_t at, int bytes) {
    std::uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) {
        v |= static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + static_cast<std::size_t>(i)])) << (8 * i);
    }
    return v;
}

// A part of a path that every system can have as a file's name, and that
// stays in the folder it is put in.
bool safe_part(std::string_view part) {
    if (part.empty() || part.back() == '.' || part.back() == ' ' ||
        std::any_of(part.begin(), part.end(), [](char c) {
            return static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"|?*\\/").find(c) != std::string_view::npos;
        })) {
        return false;
    }
    // Windows' devices, with any ending.
    const std::string stem = lower(part.substr(0, part.find('.')));
    static const std::set<std::string_view> kDevices = {"con", "prn", "aux", "nul", "conin$", "conout$"};
    return !kDevices.contains(stem) &&
           !(stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '0' && stem[3] <= '9');
}

bool safe_path(std::string_view path) {
    for (;;) {
        const std::size_t slash = path.find('/');
        if (!safe_part(path.substr(0, slash))) {
            return false;
        }
        if (slash == std::string_view::npos) {
            return true;
        }
        path.remove_prefix(slash + 1);
    }
}

// Not of the mod: programs (nothing in a mod is run but its scripts),
// archives, and what editors and file managers leave behind.
bool no_part_of_it(const fs::path& relative) {
    for (const fs::path& part : relative) {
        const std::string name = lower(utf8(part));
        if (name.starts_with(".") || name.ends_with("~") || name == "__macosx" || name == "thumbs.db" || name == "desktop.ini") {
            return true;
        }
    }
    static const std::set<std::string> kEndings = {".7z", ".bak", ".bat", ".cmd", ".com", ".dll", ".exe", ".lnk", ".msi",
                                                   ".new", ".ps1", ".rar", ".scr", ".tmp", ".vbs", ".zip"};
    return kEndings.contains(lower(utf8(relative.extension())));
}

struct Deflater {
    z_stream z{};
    Deflater() {
        if (deflateInit2(&z, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
            throw FormatError("cannot pack: out of memory");
        }
    }
    ~Deflater() { deflateEnd(&z); }
    Deflater(const Deflater&) = delete;
    Deflater& operator=(const Deflater&) = delete;
};

struct Inflater {
    z_stream z{};
    Inflater() {
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) {
            throw FormatError("cannot unpack: out of memory");
        }
    }
    ~Inflater() { inflateEnd(&z); }
    Inflater(const Inflater&) = delete;
    Inflater& operator=(const Inflater&) = delete;
};

// A folder or file made on the way, taken away again unless it is kept.
struct Unfinished {
    fs::path path;
    explicit Unfinished(fs::path p) : path(std::move(p)) {}
    ~Unfinished() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Unfinished(const Unfinished&) = delete;
    Unfinished& operator=(const Unfinished&) = delete;
};

struct Entry {
    std::string name; // UTF-8, '/' between folders.
    std::uint16_t flags = 0, method = 0;
    std::uint32_t crc = 0, packed = 0, size = 0, header = 0;
};

class ZipReader {
public:
    explicit ZipReader(const fs::path& file) : in_(file, std::ios::binary), name_(utf8(file.filename())) {
        if (!in_) {
            throw FormatError("cannot read " + name_);
        }
        in_.seekg(0, std::ios::end);
        size_ = static_cast<std::uintmax_t>(in_.tellg());
        const std::string start = bytes(0, std::min<std::uintmax_t>(6, size_));
        if (start.starts_with("Rar!") || start.starts_with("7z\xbc\xaf")) {
            throw FormatError(name_ + " is no .zip but another kind of archive: unpack it, and put the mod's folder in OpenBL's mods folder");
        }
        // The end's record, a comment of up to 64 KB behind it.
        const std::uintmax_t tail_size = std::min<std::uintmax_t>(size_, kEndSize + 0xffff);
        const std::string tail = bytes(size_ - tail_size, tail_size);
        std::size_t end = std::string::npos;
        for (std::size_t i = tail.size() >= kEndSize ? tail.size() - kEndSize + 1 : 0; i-- > 0;) {
            if (get(tail, i, 4) == kEnd && i + kEndSize + get(tail, i + 20, 2) <= tail.size()) {
                end = i;
                break;
            }
        }
        if (end == std::string::npos) {
            throw FormatError(name_ + " is no .zip, or not the whole of one");
        }
        const std::uint32_t count = get(tail, end + 10, 2), length = get(tail, end + 12, 4), at = get(tail, end + 16, 4);
        if (count == 0xffff || length == 0xffffffff || at == 0xffffffff) {
            throw FormatError(name_ + " is too large to install from: unpack it, and put the mod's folder in OpenBL's mods folder");
        }
        if (std::uintmax_t{at} + length > size_) {
            broken();
        }
        const std::string directory = bytes(at, length);
        std::size_t p = 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (p + kCentralSize > directory.size() || get(directory, p, 4) != kCentral) {
                broken();
            }
            Entry e;
            e.flags = static_cast<std::uint16_t>(get(directory, p + 8, 2));
            e.method = static_cast<std::uint16_t>(get(directory, p + 10, 2));
            e.crc = get(directory, p + 16, 4);
            e.packed = get(directory, p + 20, 4);
            e.size = get(directory, p + 24, 4);
            e.header = get(directory, p + 42, 4);
            const std::size_t name = get(directory, p + 28, 2);
            const std::size_t next = p + kCentralSize + name + get(directory, p + 30, 2) + get(directory, p + 32, 2);
            if (next > directory.size()) {
                broken();
            }
            e.name = directory.substr(p + kCentralSize, name);
            if (!is_utf8(e.name)) {
                e.name = formats::cp1252_to_utf8(e.name);
            }
            std::replace(e.name.begin(), e.name.end(), '\\', '/'); // Some programs' own way.
            p = next;
            if (!e.name.ends_with('/')) { // Folders come with their files.
                entries_.push_back(std::move(e));
            }
        }
    }

    const std::vector<Entry>& entries() const { return entries_; }

    // Its bytes, a piece at a time; never more than it says it has.
    void read(const Entry& e, const std::function<void(std::string_view)>& take) {
        if (e.flags & 1) {
            throw FormatError(name_ + " is locked with a password");
        }
        if (e.method != kStored && e.method != kDeflated) {
            throw FormatError(name_ + ": " + e.name + " is packed in a way OpenBL does not know: unpack it by hand");
        }
        const std::string head = bytes(e.header, kLocalSize);
        if (get(head, 0, 4) != kLocal) {
            broken();
        }
        std::uintmax_t at = std::uintmax_t{e.header} + kLocalSize + get(head, 26, 2) + get(head, 28, 2);
        std::uintmax_t left = e.packed, made = 0;
        if (at + left > size_) {
            broken();
        }
        uLong crc = crc32(0, nullptr, 0);
        const auto give = [&](std::string_view piece) {
            made += piece.size();
            if (made > e.size) {
                broken();
            }
            crc = crc32(crc, reinterpret_cast<const Bytef*>(piece.data()), static_cast<uInt>(piece.size()));
            take(piece);
        };
        std::optional<Inflater> inflater;
        if (e.method == kDeflated) {
            inflater.emplace();
        }
        std::string out(kChunk, '\0');
        bool ended = false;
        while (left > 0 && !ended) {
            std::string piece = bytes(at, std::min<std::uintmax_t>(left, kChunk));
            at += piece.size();
            left -= piece.size();
            if (!inflater) {
                give(piece);
                continue;
            }
            z_stream& z = inflater->z;
            z.next_in = reinterpret_cast<Bytef*>(piece.data());
            z.avail_in = static_cast<uInt>(piece.size());
            do {
                z.next_out = reinterpret_cast<Bytef*>(out.data());
                z.avail_out = static_cast<uInt>(out.size());
                const int r = inflate(&z, Z_NO_FLUSH);
                if (r != Z_OK && r != Z_STREAM_END && r != Z_BUF_ERROR) {
                    broken();
                }
                give(std::string_view(out).substr(0, out.size() - z.avail_out));
                ended = r == Z_STREAM_END;
            } while (!ended && z.avail_out == 0);
        }
        if (made != e.size || crc != e.crc) {
            broken();
        }
    }

private:
    std::string bytes(std::uintmax_t at, std::uintmax_t count) {
        std::string out(static_cast<std::size_t>(count), '\0');
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(at));
        in_.read(out.data(), static_cast<std::streamsize>(count));
        if (static_cast<std::uintmax_t>(in_.gcount()) != count) {
            broken();
        }
        return out;
    }
    [[noreturn]] void broken() const { throw FormatError(name_ + " is damaged: get it again"); }

    std::ifstream in_;
    std::string name_;
    std::uintmax_t size_ = 0;
    std::vector<Entry> entries_;
};

// The name for a mod without a manifest that has no folder of its own.
std::string name_from(const fs::path& file) {
    std::string out = utf8(file.stem());
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
        out.pop_back();
    }
    return out;
}

fs::path free_place(const fs::path& wanted) {
    fs::path out = wanted;
    std::error_code ec;
    for (int i = 2; fs::exists(out, ec); ++i) {
        out = wanted;
        out += " (" + std::to_string(i) + ")";
    }
    return out;
}

} // namespace

PackedMod pack_mod(const fs::path& dir, const fs::path& out, const std::vector<std::string>& without) {
    const ModInfo info = read_mod(dir);
    if (!info.manifest || !info.problem.empty()) {
        throw FormatError(utf8(dir) + ": " + (info.manifest ? info.problem : "it has no " + std::string(kModManifest)));
    }
    PackedMod done;
    done.file = out;
    std::vector<std::string> names;
    std::set<std::string> no(without.begin(), without.end());
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code each;
        const fs::path relative = it->path().lexically_relative(dir);
        const std::string name = utf8(relative);
        if (!it->is_symlink(each) && it->is_directory(each)) {
            if (no_part_of_it(relative)) {
                done.left_out.push_back(name + "/");
                it.disable_recursion_pending();
            }
        } else {
            if (no.contains(name)) {
                continue;
            }
            if (it->is_symlink(each) || no_part_of_it(relative)) {
                done.left_out.push_back(name);
            } else if (!safe_path(name)) {
                throw FormatError(name + ": no file can have this name on every computer");
            } else {
                names.push_back(name);
            }
        }
    }
    if (ec) {
        throw FormatError("cannot read " + utf8(dir) + ": " + ec.message());
    }
    std::sort(names.begin(), names.end());
    std::sort(done.left_out.begin(), done.left_out.end());
    const auto too_large = [] { return FormatError("the mod is too large for one package (4 GB, 65,534 files)"); };
    if (names.size() >= 0xffff) {
        throw too_large();
    }

    if (out.has_parent_path()) {
        fs::create_directories(out.parent_path(), ec);
    }
    fs::path fresh = out;
    fresh += ".new";
    const Unfinished unfinished(fresh);
    std::string directory;
    std::uintmax_t at = 0;
    {
        std::ofstream zip(fresh, std::ios::binary | std::ios::trunc);
        const auto write = [&](const std::string& s) {
            zip.write(s.data(), static_cast<std::streamsize>(s.size()));
            at += s.size();
        };
        std::string in(kChunk, '\0'), piece(kChunk, '\0');
        for (const std::string& name : names) {
            std::ifstream file(dir / from_utf8(name), std::ios::binary);
            if (!file) {
                throw FormatError("cannot read " + name);
            }
            const std::uintmax_t start = at;
            const std::string path = info.id + "/" + name;
            const auto fields = [&](std::uint32_t crc, std::uint32_t packed, std::uint32_t size) {
                std::string h;
                put(h, 20, 2); // The version that can read it: 2.0.
                put(h, kUtf8, 2);
                put(h, kDeflated, 2);
                put(h, kFirstDay, 4);
                put(h, crc, 4);
                put(h, packed, 4);
                put(h, size, 4);
                put(h, static_cast<std::uint32_t>(path.size()), 2);
                put(h, 0, 2);
                return h;
            };
            std::string local;
            put(local, kLocal, 4);
            write(local + fields(0, 0, 0) + path);
            const std::uintmax_t data = at;
            Deflater deflater;
            z_stream& z = deflater.z;
            uLong crc = crc32(0, nullptr, 0);
            std::uintmax_t size = 0;
            int flush = Z_NO_FLUSH;
            do {
                file.read(in.data(), static_cast<std::streamsize>(in.size()));
                const auto got = static_cast<uInt>(file.gcount());
                if (file.bad()) {
                    throw FormatError("cannot read " + name);
                }
                crc = crc32(crc, reinterpret_cast<const Bytef*>(in.data()), got);
                size += got;
                flush = file ? Z_NO_FLUSH : Z_FINISH;
                z.next_in = reinterpret_cast<Bytef*>(in.data());
                z.avail_in = got;
                do {
                    z.next_out = reinterpret_cast<Bytef*>(piece.data());
                    z.avail_out = static_cast<uInt>(piece.size());
                    deflate(&z, flush);
                    write(piece.substr(0, piece.size() - z.avail_out));
                } while (z.avail_out == 0);
            } while (flush != Z_FINISH);
            if (size > kMost || at > kMost) {
                throw too_large();
            }
            const std::string known = fields(static_cast<std::uint32_t>(crc), static_cast<std::uint32_t>(at - data),
                                             static_cast<std::uint32_t>(size));
            zip.seekp(static_cast<std::streamoff>(start + 4));
            zip.write(known.data(), static_cast<std::streamsize>(known.size()));
            zip.seekp(static_cast<std::streamoff>(at));
            put(directory, kCentral, 4);
            put(directory, 20, 2);
            directory += known;
            put(directory, 0, 2); // Comment, disk, attributes.
            put(directory, 0, 2);
            put(directory, 0, 2);
            put(directory, 0, 4);
            put(directory, static_cast<std::uint32_t>(start), 4);
            directory += path;
            done.bytes += size;
        }
        const std::uintmax_t start = at;
        if (start + directory.size() > kMost) {
            throw too_large();
        }
        std::string end;
        put(end, kEnd, 4);
        put(end, 0, 4);
        put(end, static_cast<std::uint32_t>(names.size()), 2);
        put(end, static_cast<std::uint32_t>(names.size()), 2);
        put(end, static_cast<std::uint32_t>(directory.size()), 4);
        put(end, static_cast<std::uint32_t>(start), 4);
        put(end, 0, 2);
        write(directory);
        write(end);
        zip.close();
        if (!zip) {
            throw FormatError("cannot write " + utf8(out));
        }
    }
    fs::rename(fresh, out, ec);
    if (ec) {
        throw FormatError("cannot write " + utf8(out) + ": " + ec.message());
    }
    done.files = names.size();
    done.packed = at;
    return done;
}

ModPackage open_mod_package(const fs::path& file) {
    ZipReader zip(file);
    // The folders that are mods, but for those in one: a manifest first, as
    // a mod's own folders can look like the game's.
    std::set<std::string> with_manifest, with_content;
    for (const Entry& e : zip.entries()) {
        const std::string name = lower(e.name);
        if (name.starts_with("__macosx/")) {
            continue;
        }
        const std::size_t slash = name.rfind('/');
        const std::size_t base = slash == std::string::npos ? 0 : slash + 1;
        if (name.substr(base) == kModManifest) {
            with_manifest.insert(e.name.substr(0, base));
        } else if (const std::string f = name.substr(base); f == "pack000.vpk" || f == "pack100.vpk") {
            with_content.insert(e.name.substr(0, base));
        }
        for (std::size_t from = 0, to; (to = name.find('/', from)) != std::string::npos; from = to + 1) {
            if (is_content_folder(std::string_view(name).substr(from, to - from))) {
                with_content.insert(e.name.substr(0, from));
                break; // The rest is in it.
            }
        }
    }
    std::vector<std::string> prefixes;
    for (const auto* found : {&with_manifest, &with_content}) {
        for (const std::string& p : *found) { // The outer ones come first.
            if (std::none_of(prefixes.begin(), prefixes.end(), [&](const std::string& q) { return p.starts_with(q) || q.starts_with(p); })) {
                prefixes.push_back(p);
            }
        }
    }
    if (prefixes.empty()) {
        throw FormatError("there is no mod in " + utf8(file.filename()));
    }

    ModPackage out;
    out.file = file;
    for (const std::string& prefix : prefixes) {
        ModPackage::Mod mod;
        mod.prefix = prefix;
        std::string folder = prefix.substr(0, prefix.empty() ? 0 : prefix.size() - 1);
        folder.erase(0, folder.rfind('/') + 1);
        if (folder.empty() || lower(folder) == "vampire") { // Meant to go into the game's own folder.
            folder = name_from(file);
        }
        mod.info.name = folder;
        mod.info.id = lower(folder);
        for (const Entry& e : zip.entries()) {
            if (!e.name.starts_with(prefix)) {
                continue;
            }
            const std::string name = e.name.substr(prefix.size());
            if (!safe_path(name)) {
                throw FormatError(utf8(file.filename()) + " has a file with a name that is not allowed: " + e.name);
            }
            ++mod.files;
            mod.bytes += e.size;
            if (lower(name) == kModManifest) {
                if (e.size > 1 << 20) {
                    throw FormatError(e.name + " is too large for a mod's manifest");
                }
                std::string text;
                zip.read(e, [&](std::string_view piece) { text += piece; });
                read_mod_manifest(mod.info, text);
            }
        }
        if (!mod.info.problem.empty()) {
            throw FormatError(mod.info.name + " cannot be used: " + mod.info.problem);
        }
        mod.info.dir = from_utf8(mod.info.manifest ? mod.info.id : folder);
        if (!safe_part(utf8(mod.info.dir))) {
            throw FormatError(utf8(mod.info.dir) + " cannot be the name of a mod's folder");
        }
        for (const ModPackage::Mod& other : out.mods) {
            if (other.info.id == mod.info.id) {
                throw FormatError(utf8(file.filename()) + " has two mods called " + mod.info.id);
            }
        }
        out.mods.push_back(std::move(mod));
    }
    return out;
}

std::vector<ModInfo> replaced_by(const ModPackage& package, const fs::path& game_dir, const fs::path& user_dir) {
    std::vector<ModInfo> out;
    for (const ModInfo& m : find_mods(game_dir, user_dir / "mods")) {
        const auto same = std::find_if(package.mods.begin(), package.mods.end(), [&](const auto& p) { return p.info.id == m.id; });
        if (same == package.mods.end()) {
            continue;
        }
        std::error_code ec;
        if (!fs::equivalent(m.dir.parent_path(), user_dir / "mods", ec)) {
            throw FormatError(m.name + " is in the game's own folder already: " + utf8(m.dir) + ". OpenBL changes nothing there");
        }
        out.push_back(m);
    }
    return out;
}

InstalledMods install_mod_package(const ModPackage& package, const fs::path& game_dir, const fs::path& user_dir) {
    const std::vector<ModInfo> old = replaced_by(package, game_dir, user_dir);
    const fs::path mods = user_dir / "mods";
    std::error_code ec;
    fs::create_directories(mods, ec);
    for (const auto& mod : package.mods) {
        // One of another id may have the folder's name.
        const fs::path at = mods / mod.info.dir;
        if (fs::exists(at, ec) && std::none_of(old.begin(), old.end(), [&](const ModInfo& m) { return fs::equivalent(m.dir, at, ec); })) {
            throw FormatError("there is something else at " + utf8(at));
        }
    }
    std::uintmax_t bytes = 0;
    for (const auto& mod : package.mods) {
        bytes += mod.bytes;
    }
    if (const fs::space_info space = fs::space(mods, ec); !ec && space.available < bytes) {
        throw FormatError("there is not enough room on the disk: it needs " + std::to_string(bytes / 1000000 + 1) + " MB");
    }

    const Unfinished unpacked(free_place(user_dir / "installing"));
    ZipReader zip(package.file);
    for (const auto& mod : package.mods) {
        for (const Entry& e : zip.entries()) {
            if (!e.name.starts_with(mod.prefix)) {
                continue;
            }
            const std::string name = e.name.substr(mod.prefix.size());
            if (!safe_path(name)) { // The file is another than was opened.
                throw FormatError("not allowed: " + e.name);
            }
            const fs::path to = unpacked.path / mod.info.dir / from_utf8(name);
            fs::create_directories(to.parent_path(), ec);
            std::ofstream out(to, std::ios::binary | std::ios::trunc);
            zip.read(e, [&](std::string_view piece) { out.write(piece.data(), static_cast<std::streamsize>(piece.size())); });
            out.close();
            if (!out) {
                throw FormatError("cannot write " + e.name + ": is the disk full?");
            }
        }
    }

    InstalledMods done;
    std::vector<std::pair<fs::path, fs::path>> moved; // To put back if one cannot be.
    const auto move = [&](const fs::path& from, const fs::path& to) {
        fs::rename(from, to, ec);
        if (!ec) {
            moved.emplace_back(from, to);
            return;
        }
        const std::string why = ec.message();
        for (auto it = moved.rbegin(); it != moved.rend(); ++it) {
            fs::rename(it->second, it->first, ec);
        }
        throw FormatError("cannot move " + utf8(from) + " to " + utf8(to) + ": " + why);
    };
    for (const ModInfo& m : old) {
        const fs::path keep = user_dir / "mods_replaced";
        fs::create_directories(keep, ec);
        const fs::path to = free_place(keep / from_utf8(utf8(m.dir.filename()) + (m.version.empty() ? "" : " " + m.version)));
        move(m.dir, to);
        done.kept.push_back(to);
    }
    for (const auto& mod : package.mods) {
        move(unpacked.path / mod.info.dir, mods / mod.info.dir);
    }
    for (const auto& mod : package.mods) {
        done.mods.push_back(read_mod(mods / mod.info.dir));
        done.mods.back().installed = true;
    }
    return done;
}

} // namespace openbl::vfs
