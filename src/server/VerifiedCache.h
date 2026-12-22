#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace nibbler {

// models\.verified.json: which model files have been hashed and found
// right, so that a rerun does not read 45 GB again to learn what it knew.
//
// The file is the server's own installer's, and both read and write it, so
// it is kept exactly as that writes it: an object keyed by "dir/name",
// each value
//
//     { "size": "<bytes>", "mtime": "<ticks>", "sha256": "<hex>" }
//
// with the numbers as strings and "mtime" the file's last write time as
// .NET ticks (LastWriteTimeUtc.Ticks: 100 ns since 0001-01-01 UTC).
//
// An entry vouches for a file only while the file's size and last write
// time are still exactly the ones recorded, and the hash recorded is the
// one asked for: anything that rewrote the file moves its write time.
//
// Keys are compared as the installer's PowerShell hashtable compares them,
// case ignored. Not thread-safe; one job owns one instance.
//
// On Linux the file is install.sh's: the same keys and fields, but
// "mtime" the file's modification time as `stat -L -c %.9Y` prints it
// (seconds since 1970 with nine decimals, "1734567890.123456789"), the
// size and time those of the file a link points to, and Linux line ends.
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
    // cache, as the server's installer treats it: the worst a lost cache
    // costs is hashing again. Read leniently: numbers where the installer
    // writes strings, a byte-order mark, entries it cannot use skipped.
    // False when the file was there but could not be used.
    bool load(const std::string& path);
    // Writes the cache to `path`, keys sorted, values as strings, through a
    // temporary so a failure leaves the old file whole.
    bool save(const std::string& path, std::string* error = nullptr) const;

    // load() and save() without the file, for the tests.
    bool parse(const std::string& json);
    std::string toJson() const;

    // Whether the entry for `key` vouches for the file at `path` having
    // `sha256`: the recorded hash is that one (case ignored, as PowerShell's
    // -eq does), and the file's size and write time are the recorded ones.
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
    // Drops every entry whose key is not one of `known`, as the installer
    // does once a job is through. Returns how many went.
    int prune(const std::vector<std::string>& known);

    void clear() { m_entries.clear(); }
    bool contains(const std::string& key) const;
    // The entry for `key`, or nullptr.
    const Entry* entry(const std::string& key) const;
    size_t size() const { return m_entries.size(); }
    bool isEmpty() const { return m_entries.empty(); }
    std::vector<std::string> keys() const;

    // A FILETIME (100 ns since 1601-01-01 UTC) as .NET ticks, and back.
    static int64_t ticksFromFileTime(uint64_t fileTime);
    static uint64_t fileTimeFromTicks(int64_t ticks);
    // The file's size and last write time in ticks, read as .NET's FileInfo
    // reads them (GetFileAttributesExW), so the two installers agree to the
    // 100 ns. False when the file cannot be read or is a folder.
    static bool stamp(const std::string& path, int64_t* size, int64_t* ticks);
#ifndef _WIN32
    // The size and modification time as install.sh records them: the
    // bytes and "<seconds>.<nine digits>", of the file a link points to.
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
