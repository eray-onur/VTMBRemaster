#pragma once

// The materials a map's renderers load as they are made, for
// MaterialSystem::prefetch: its faces', its models' (static props' and
// entities', every skin), its sprites', ropes' and decals'. The models, and
// those they take animations from, are parsed on core::JobPool's threads
// together, into vfs::GameFileSystem::model's cache, so the renderers find
// them parsed too.

#include "openbl/formats/bsp.hpp"
#include "openbl/render/asset_source.hpp"

#include <string>
#include <vector>

namespace openbl::render {

std::vector<std::string> map_material_names(const AssetSource& assets, const formats::BspFile& bsp);

} // namespace openbl::render
