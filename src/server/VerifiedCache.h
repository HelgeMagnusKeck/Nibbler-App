#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace nibbler {

// models/.verified.json: which model files have been hashed and found
// right, so that a later look does not read tens of GB again to learn what
// it knew. An object keyed by the file's full path, each value
//
//     { "size": "<bytes>", "mtime": "<time>", "sha256": "<hex>" }
//
// with the file's last write time in units of 100 ns since year 1 on
// Windows, and as seconds with nine decimals on Linux.
//
// An entry vouches for a file only while the file's size and last write
// time are still exactly the ones recorded, and the hash recorded is the
// one asked for: anything that rewrote the file moves its write time. Keys
// are compared with the case ignored. Not thread-safe; one job owns one
// instance.
class VerifiedCache
{
public:
    // One file's record, as the JSON holds it.
    struct Entry {
        std::string size;
        std::string mtime;
        std::string sha256;
    };

    // Reads `path`. A missing, unreadable or malformed file is an empty
    // cache: the worst a lost cache costs is hashing again. Entries it
    // cannot use are skipped. False when the file was there but could not
    // be used.
    bool load(const std::string& path);
    // Writes the cache to `path`, keys sorted, values as strings, through a
    // temporary so a failure leaves the old file whole.
    bool save(const std::string& path, std::string* error = nullptr) const;

    // load() and save() without the file, for the tests.
    bool parse(const std::string& json);
    std::string toJson() const;

    // Whether the entry for `key` vouches for the file at `path` having
    // `sha256`: the recorded hash is that one (case ignored), and the
    // file's size and write time are the recorded ones.
    bool isVerified(const std::string& key, const std::string& path,
                    const std::string& sha256) const;
    // The same for a file that may be any of several versions
    // (ModelFile::digests()): the recorded hash is one of `sha256s`.
    bool isVerified(const std::string& key, const std::string& path,
                    const std::vector<std::string>& sha256s) const;
    // Records the file at `path` as having `sha256`, with its size and write
    // time now. False when the file cannot be read.
    bool markVerified(const std::string& key, const std::string& path, const std::string& sha256);
    void remove(const std::string& key);

    void clear() { m_entries.clear(); }
    bool contains(const std::string& key) const;
    // The entry for `key`, or nullptr.
    const Entry* entry(const std::string& key) const;
    size_t size() const { return m_entries.size(); }
    bool isEmpty() const { return m_entries.empty(); }
    std::vector<std::string> keys() const;

    // A FILETIME (100 ns since 1601-01-01 UTC) as ticks since year 1, and back.
    static int64_t ticksFromFileTime(uint64_t fileTime);
    static uint64_t fileTimeFromTicks(int64_t ticks);
    // The file's size and last write time in ticks. False when the file
    // cannot be read or is a folder.
    static bool stamp(const std::string& path, int64_t* size, int64_t* ticks);
#ifndef _WIN32
    // The bytes and "<seconds>.<nine digits>", of the file a link points to.
    static bool stampText(const std::string& path, std::string* size, std::string* mtime);
#endif

private:
    // Keys case ignored, so "DFlash2/config.json" finds "dflash2/config.json".
    struct KeyLess {
        bool operator()(const std::string& a, const std::string& b) const;
    };
    std::map<std::string, Entry, KeyLess> m_entries;
};

} // namespace nibbler
