#include <sys/stat.h>

#include <string>

#include "ir/index/in_memory_index.hpp"

namespace ir {

bool ensure_directory(const char* path) noexcept {
    if (path == nullptr || path[0] == '\0') {
        return false;
    }
    struct stat info {};
    if (::stat(path, &info) == 0) {
        return (info.st_mode & S_IFDIR) != 0;
    }

    const std::string current(path);
    for (std::size_t i = 1; i < current.size(); ++i) {
        if (current[i] != '/') {
            continue;
        }
        const std::string parent = current.substr(0, i);
        if (::stat(parent.c_str(), &info) != 0) {
            ::mkdir(parent.c_str(), 0755);
        }
    }
    return ::mkdir(current.c_str(), 0755) == 0;
}

}
