#pragma once

// A scratch directory for one test, removed with the object: created on
// construction under the system's temporary location, named by path(),
// and removed with everything in it by the destructor. The tests write
// settings databases and logs into it.

#include <filesystem>
#include <random>
#include <string>

namespace nibbler::test {

class TempDir
{
public:
    // `prefix` names the test, so a directory left behind by a crash says
    // which one dropped it.
    explicit TempDir(const std::string& prefix = "nibbler-test")
    {
        // A counter alone collides between two test binaries running at
        // once, which ctest does by default; the random suffix is what
        // keeps them apart.
        static std::mt19937_64 generator{ std::random_device{}() };

        std::error_code error;
        const std::filesystem::path base = std::filesystem::temp_directory_path(error);
        for (int attempt = 0; attempt < 32; ++attempt) {
            const std::filesystem::path candidate =
                base / (prefix + '-' + std::to_string(generator()));
            if (std::filesystem::create_directory(candidate, error)) {
                m_path = candidate;
                return;
            }
        }
    }

    ~TempDir()
    {
        if (m_path.empty())
            return;
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    bool isValid() const { return !m_path.empty(); }

    // The directory, with no trailing separator.
    std::string path() const { return m_path.string(); }

    // `name` inside it, as an absolute path.
    std::string filePath(const std::string& name) const
    {
        return (m_path / name).string();
    }

private:
    std::filesystem::path m_path;
};

} // namespace nibbler::test
