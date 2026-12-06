#pragma once

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "platform/fs.hpp"

namespace gz::test {

class FakeFileSystem final : public platform::IFileSystem {
 public:
  bool mount() noexcept override {
    mounted_ = true;
    return true;
  }

  bool is_mounted() const noexcept override { return mounted_; }

  Result<void, platform::FsError> create_dir(std::string_view path) noexcept override {
    dirs_.emplace(std::string(path), true);
    return {};
  }

  Result<usize, platform::FsError> read_file(std::string_view path, std::span<u8> out) noexcept override {
    auto it = files_.find(std::string(path));
    if (it == files_.end())
      return Err(platform::FsError::NotFound);
    if (it->second.size() > out.size())
      return Err(platform::FsError::BufferTooSmall);
    if (!it->second.empty())
      std::memcpy(out.data(), it->second.data(), it->second.size());
    return it->second.size();
  }

  Result<void, platform::FsError> write_file(std::string_view path, std::span<const u8> data) noexcept override {
    files_[std::string(path)].assign(data.begin(), data.end());
    return {};
  }

  Result<void, platform::FsError> delete_file(std::string_view path) noexcept override {
    auto it = files_.find(std::string(path));
    if (it == files_.end())
      return Err(platform::FsError::NotFound);
    files_.erase(it);
    return {};
  }

  std::string read_text(std::string_view path) const {
    auto it = files_.find(std::string(path));
    if (it == files_.end())
      return {};
    return std::string(reinterpret_cast<const char*>(it->second.data()), it->second.size());
  }

 private:
  bool mounted_ = false;
  std::map<std::string, bool> dirs_;
  std::map<std::string, std::vector<u8>> files_;
};

}  // namespace gz::test
