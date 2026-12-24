#pragma once

#include <string>
#include <vector>

namespace openbl::platform {

// Starts this program again with these arguments (after its name), on its
// own: it goes on when this one ends. False if it could not be started.
bool start_again(const std::string& program, const std::vector<std::string>& arguments);

} // namespace openbl::platform
