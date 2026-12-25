#pragma once

// --script FILE: works the editor's interface without a user, for checking
// it. A step a line; '#' starts a comment. Places are in window points.
//
//   move X Y        click X Y       rclick X Y      dclick X Y
//   wheel X Y N     type TEXT       key NAME        "ctrl+s", "enter", "escape"...
//   wait FRAMES     snap FILE.png   drag X Y TO_X TO_Y
//   open PATH       One of the mod's files, as vdata/system/stats.txt.

#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <string>

namespace openbl::editor {

class InputScript {
public:
    explicit InputScript(const std::filesystem::path& file);
    // Before each frame: its input. A picture to take of the frame, if any.
    std::optional<std::filesystem::path> update();
    bool done() const { return steps_.empty() && wait_ == 0; }

    // The mod's file `open PATH` asked for, once.
    std::string take_opened() { return std::exchange(opened_, {}); }

private:
    std::string opened_;
    std::deque<std::string> steps_; // Those with several frames are taken apart as they are read.
    int wait_ = 0;
};

} // namespace openbl::editor
