#pragma once

#include "openbl/formats/error.hpp"
#include "openbl/formats/zip.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace openbl::render {

// Where the renderer reads files from: an optional map pakfile, searched
// first, then the game filesystem.
class AssetSource {
public:
    explicit AssetSource(const vfs::GameFileSystem& gfs, const formats::ZipArchive* pakfile = nullptr)
        : gfs_(gfs), pakfile_(pakfile) {}

    std::optional<std::vector<std::byte>> read(std::string_view path) const {
        if (pakfile_) {
            if (const auto* entry = pakfile_->find(path)) {
                return pakfile_->read(*entry);
            }
        }
        return gfs_.read(path);
    }

    // The parsed model: the map's own (its pakfile's) parsed here, others
    // shared by everyone through vfs::GameFileSystem::model. Null if
    // missing or malformed.
    std::shared_ptr<const formats::MdlFile> model(std::string_view path) const {
        if (pakfile_) {
            if (const auto* entry = pakfile_->find(path)) {
                try {
                    return std::make_shared<const formats::MdlFile>(formats::parse_mdl(pakfile_->read(*entry)));
                } catch (const formats::FormatError&) {
                    return nullptr;
                }
            }
        }
        return gfs_.model(path);
    }

    bool exists(std::string_view path) const {
        return (pakfile_ && pakfile_->find(path)) || gfs_.exists(path);
    }

private:
    const vfs::GameFileSystem& gfs_;
    const formats::ZipArchive* pakfile_;
};

} // namespace openbl::render
