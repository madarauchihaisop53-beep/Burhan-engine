// File access abstraction.
//
// The engine never calls open()/fopen() directly: Android needs different back ends
// for app-private storage (POSIX) and for read-only packaged assets (AAssetManager),
// and unit tests need an in-memory implementation. Paths are always relative to the
// backend root and use '/' separators.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/result.hpp"

namespace burhan {

class FileSystem {
public:
    virtual ~FileSystem() = default;

    virtual bool exists(const std::string& path) const = 0;
    virtual bool readText(const std::string& path, std::string* out) const = 0;
    virtual bool readBinary(const std::string& path, std::vector<uint8_t>* out) const = 0;
    virtual bool writeText(const std::string& path, const std::string& text) = 0;
    virtual bool writeBinary(const std::string& path, const std::vector<uint8_t>& data) = 0;
    virtual bool createDirectories(const std::string& path) = 0;
    // Immediate children names (no recursion). Empty when the directory is missing.
    virtual std::vector<std::string> list(const std::string& path) const = 0;
    virtual std::string describe() const = 0;

    // Convenience helpers shared by all back ends.
    Status writeJson(const std::string& path, const std::string& json) {
        if (!createDirectories(parentOf(path))) {
            return Status::failure("cannot create directory for " + path);
        }
        return writeText(path, json) ? Status::success() : Status::failure("cannot write " + path);
    }
    static std::string parentOf(const std::string& path);
    static std::string join(const std::string& a, const std::string& b);
    static std::string fileName(const std::string& path);
    static std::string extensionOf(const std::string& path);
};

// POSIX implementation rooted at a directory (Android filesDir or a host temp dir).
class DiskFileSystem : public FileSystem {
public:
    explicit DiskFileSystem(std::string root);

    bool exists(const std::string& path) const override;
    bool readText(const std::string& path, std::string* out) const override;
    bool readBinary(const std::string& path, std::vector<uint8_t>* out) const override;
    bool writeText(const std::string& path, const std::string& text) override;
    bool writeBinary(const std::string& path, const std::vector<uint8_t>& data) override;
    bool createDirectories(const std::string& path) override;
    std::vector<std::string> list(const std::string& path) const override;
    std::string describe() const override { return "disk:" + root_; }

    const std::string& root() const { return root_; }
    std::string absolute(const std::string& path) const;

private:
    std::string root_;
};

// In-memory backend used by native unit tests and by prefab previews.
class MemoryFileSystem : public FileSystem {
public:
    bool exists(const std::string& path) const override { return files_.count(path) > 0; }
    bool readText(const std::string& path, std::string* out) const override;
    bool readBinary(const std::string& path, std::vector<uint8_t>* out) const override;
    bool writeText(const std::string& path, const std::string& text) override;
    bool writeBinary(const std::string& path, const std::vector<uint8_t>& data) override;
    bool createDirectories(const std::string& path) override;
    std::vector<std::string> list(const std::string& path) const override;
    std::string describe() const override { return "memory"; }

    const std::map<std::string, std::string>& files() const { return files_; }
    void put(const std::string& path, const std::string& content) { files_[path] = content; }

private:
    std::map<std::string, std::string> files_;
    std::set<std::string> dirs_;
};

// Reads through a chain of read-only back ends and writes to the first writable one.
class LayeredFileSystem : public FileSystem {
public:
    void addReadOnly(const FileSystem* fs) { readOnly_.push_back(fs); }
    void setWritable(FileSystem* fs) { writable_ = fs; }

    bool exists(const std::string& path) const override;
    bool readText(const std::string& path, std::string* out) const override;
    bool readBinary(const std::string& path, std::vector<uint8_t>* out) const override;
    bool writeText(const std::string& path, const std::string& text) override;
    bool writeBinary(const std::string& path, const std::vector<uint8_t>& data) override;
    bool createDirectories(const std::string& path) override;
    std::vector<std::string> list(const std::string& path) const override;
    std::string describe() const override { return writable_ ? writable_->describe() : "layered"; }

private:
    std::vector<const FileSystem*> readOnly_;
    FileSystem* writable_ = nullptr;
};

}  // namespace burhan
