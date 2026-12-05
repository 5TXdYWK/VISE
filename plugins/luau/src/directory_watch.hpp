#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace vise::luau {

class DirectoryWatch {
public:
    using Sources = std::map<std::u8string, std::string>;

    explicit DirectoryWatch(std::filesystem::path directory);
    const std::filesystem::path& directory() const noexcept { return directory_; }
    const Sources* poll(double seconds);
    void accept() noexcept { pending_ = false; }
    bool unavailable() const noexcept { return unavailable_; }

private:
    std::optional<Sources> read_sources() const;

    std::filesystem::path directory_;
    std::optional<Sources> observed_;
    double until_poll_ = 0;
    bool pending_ = false;
    bool unavailable_ = false;
};

} // namespace vise::luau
