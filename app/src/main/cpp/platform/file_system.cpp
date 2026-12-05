#include "platform/file_system.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace burhan {

std::string FileSystem::parentOf(const std::string& path) {
    const size_t pos = path.find_last_of('/');
    if (pos == std::string::npos) {
        return {};
    }
    return path.substr(0, pos);
}

std::string FileSystem::join(const std::string& a, const std::string& b) {
    if (a.empty()) {
        return b;
    }
    if (b.empty()) {
        return a;
    }
    if (a.back() == '/') {
        return a + b;
    }
    return a + "/" + b;
}

std::string FileSystem::fileName(const std::string& path) {
    const size_t pos = path.find_last_of('/');
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string FileSystem::extensionOf(const std::string& path) {
    const std::string name = fileName(path);
    const size_t pos = name.find_last_of('.');
    if (pos == std::string::npos) {
        return {};
    }
    std::string ext = name.substr(pos + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

// --- DiskFileSystem -----------------------------------------------------------

DiskFileSystem::DiskFileSystem(std::string root) : root_(std::move(root)) {}

std::string DiskFileSystem::absolute(const std::string& path) const {
    if (path.empty()) {
        return root_;
    }
    return FileSystem::join(root_, path);
}

bool DiskFileSystem::exists(const std::string& path) const {
    std::error_code ec;
    return std::filesystem::exists(absolute(path), ec);
}

bool DiskFileSystem::readText(const std::string& path, std::string* out) const {
    std::vector<uint8_t> data;
    if (!readBinary(path, &data)) {
        return false;
    }
    if (out != nullptr) {
        out->assign(data.begin(), data.end());
    }
    return true;
}

bool DiskFileSystem::readBinary(const std::string& path, std::vector<uint8_t>* out) const {
    std::ifstream stream(absolute(path), std::ios::binary);
    if (!stream) {
        return false;
    }
    if (out != nullptr) {
        out->assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }
    return true;
}

bool DiskFileSystem::writeText(const std::string& path, const std::string& text) {
    const std::string abs = absolute(path);
    const std::string dir = FileSystem::parentOf(abs);
    if (!dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }
    // Write to a sibling temp file and rename it over the target. A crash,
    // kill or ENOSPC mid-write then leaves the destination intact instead of
    // truncated: config/user.cfg.json is written this way on every shutdown
    // that touched a User-scope setting, so a truncating in-place write could
    // silently discard the user's persisted settings (S5-005).
    // std::filesystem::rename replaces atomically on POSIX and on Android.
    const std::string tmp = abs + ".tmp";
    {
        std::ofstream stream(tmp, std::ios::binary | std::ios::trunc);
        if (!stream) {
            return false;
        }
        stream.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!stream.good()) {
            stream.close();
            std::error_code ignored;
            std::filesystem::remove(tmp, ignored);
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, abs, ec);
    if (ec) {
        // Some filesystems reject rename over an existing file; fall back to
        // an explicit remove-then-rename, then to a direct write as a last
        // resort so behaviour never becomes worse than before this change.
        std::filesystem::remove(abs, ec);
        ec.clear();
        std::filesystem::rename(tmp, abs, ec);
        if (ec) {
            std::error_code cleanup;
            std::filesystem::remove(tmp, cleanup);
            std::ofstream stream(abs, std::ios::binary | std::ios::trunc);
            if (!stream) {
                return false;
            }
            stream.write(text.data(), static_cast<std::streamsize>(text.size()));
            return stream.good();
        }
    }
    return true;
}

bool DiskFileSystem::writeBinary(const std::string& path, const std::vector<uint8_t>& data) {
    const std::string abs = absolute(path);
    const std::string dir = FileSystem::parentOf(abs);
    if (!dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }
    std::ofstream stream(abs, std::ios::binary | std::ios::trunc);
    if (!stream) {
        return false;
    }
    stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return stream.good();
}

bool DiskFileSystem::createDirectories(const std::string& path) {
    if (path.empty()) {
        return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(absolute(path), ec);
    return !ec || exists(path);
}

std::vector<std::string> DiskFileSystem::list(const std::string& path) const {
    std::vector<std::string> out;
    std::error_code ec;
    const auto dir = absolute(path);
    if (!std::filesystem::is_directory(dir, ec)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        out.push_back(entry.path().filename().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// --- MemoryFileSystem ---------------------------------------------------------

bool MemoryFileSystem::readText(const std::string& path, std::string* out) const {
    const auto it = files_.find(path);
    if (it == files_.end()) {
        return false;
    }
    if (out != nullptr) {
        *out = it->second;
    }
    return true;
}

bool MemoryFileSystem::readBinary(const std::string& path, std::vector<uint8_t>* out) const {
    const auto it = files_.find(path);
    if (it == files_.end()) {
        return false;
    }
    if (out != nullptr) {
        out->assign(it->second.begin(), it->second.end());
    }
    return true;
}

bool MemoryFileSystem::writeText(const std::string& path, const std::string& text) {
    files_[path] = text;
    return true;
}

bool MemoryFileSystem::writeBinary(const std::string& path, const std::vector<uint8_t>& data) {
    files_[path] = std::string(data.begin(), data.end());
    return true;
}

bool MemoryFileSystem::createDirectories(const std::string& path) {
    dirs_.insert(path);
    return true;
}

std::vector<std::string> MemoryFileSystem::list(const std::string& path) const {
    std::vector<std::string> out;
    const std::string prefix = path.empty() ? std::string() : path + "/";
    for (const auto& entry : files_) {
        if (entry.first.size() > prefix.size() && entry.first.compare(0, prefix.size(), prefix) == 0) {
            const std::string rest = entry.first.substr(prefix.size());
            if (rest.find('/') == std::string::npos) {
                out.push_back(rest);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// --- LayeredFileSystem --------------------------------------------------------

bool LayeredFileSystem::exists(const std::string& path) const {
    if (writable_ != nullptr && writable_->exists(path)) {
        return true;
    }
    for (const auto* fs : readOnly_) {
        if (fs->exists(path)) {
            return true;
        }
    }
    return false;
}

bool LayeredFileSystem::readText(const std::string& path, std::string* out) const {
    if (writable_ != nullptr && writable_->readText(path, out)) {
        return true;
    }
    for (const auto* fs : readOnly_) {
        if (fs->readText(path, out)) {
            return true;
        }
    }
    return false;
}

bool LayeredFileSystem::readBinary(const std::string& path, std::vector<uint8_t>* out) const {
    if (writable_ != nullptr && writable_->readBinary(path, out)) {
        return true;
    }
    for (const auto* fs : readOnly_) {
        if (fs->readBinary(path, out)) {
            return true;
        }
    }
    return false;
}

bool LayeredFileSystem::writeText(const std::string& path, const std::string& text) {
    return writable_ != nullptr && writable_->writeText(path, text);
}

bool LayeredFileSystem::writeBinary(const std::string& path, const std::vector<uint8_t>& data) {
    return writable_ != nullptr && writable_->writeBinary(path, data);
}

bool LayeredFileSystem::createDirectories(const std::string& path) {
    return writable_ != nullptr && writable_->createDirectories(path);
}

std::vector<std::string> LayeredFileSystem::list(const std::string& path) const {
    std::vector<std::string> out;
    if (writable_ != nullptr) {
        out = writable_->list(path);
    }
    for (const auto* fs : readOnly_) {
        for (const auto& name : fs->list(path)) {
            if (std::find(out.begin(), out.end(), name) == out.end()) {
                out.push_back(name);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace burhan
