#pragma once

#include <cstdlib>
#include <dirent.h>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace esquisse::test {

inline void removeDirRecursive(const std::string& path) {
    DIR* dir = ::opendir(path.c_str());
    if (!dir) {
        ::unlink(path.c_str());
        return;
    }
    struct dirent* entry = nullptr;
    while ((entry = ::readdir(dir)) != nullptr) {
        const std::string name(entry->d_name);
        if (name == "." || name == "..") {
            continue;
        }
        const std::string child = path + "/" + name;
        struct stat st {};
        if (::lstat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            removeDirRecursive(child);
        } else {
            ::unlink(child.c_str());
        }
    }
    ::closedir(dir);
    ::rmdir(path.c_str());
}

class TempDir {
public:
    TempDir() {
        const char* base = std::getenv("TMPDIR");  // sur la tablette : TMPDIR=/data/local/tmp
        std::string tmpl = std::string((base != nullptr && *base != '\0') ? base : "/tmp") + "/esquisse_t3_XXXXXX";
        char* created = ::mkdtemp(&tmpl[0]);
        if (created == nullptr) {
            throw std::runtime_error("Impossible de créer un dossier temporaire sous /tmp");
        }
        path_ = created;
    }

    ~TempDir() {
        if (!path_.empty()) {
            removeDirRecursive(path_);
        }
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::string& path() const { return path_; }
    std::string file(const std::string& name) const { return path_ + "/" + name; }

private:
    std::string path_;
};

} // namespace esquisse::test
