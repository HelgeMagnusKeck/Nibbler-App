#pragma once

// A list of kernels with its archives on a loopback server, for the tests:
// kernels of the stand-in (FakeInstallation.h) as the published list has
// them. Include it before anything that brings in windows.h.

#include "FakeInstallation.h"

#include "server/KernelList.h"

#include <mutex>
#include <string>

namespace nibbler::test {

class FakeKernelList
{
public:
    using Json = FakeInstallation::Json;

    FakeKernelList()
        : m_server([this](const LoopbackHttpServer::Request& request) { return answer(request); })
    {
    }

    // A release of a kernel, before those it has already: packed, and
    // entered with the archive's size and checksum. `its` and `card` as
    // FakeInstallation::kernelFiles() takes them. `tamper` changes the files
    // before they are packed.
    void add(const std::string& name, const Json& its, const Json& card,
             const std::function<void(PackedFiles&)>& tamper = {})
    {
        PackedFiles files = FakeInstallation::kernelFiles(name, its, card);
        if (tamper)
            tamper(files);
        addArchive(name, its, card, pack(m_dir, name, files));
    }
    void addArchive(const std::string& name, const Json& its, const Json& card, const std::string& archive)
    {
        std::string bytes;
        Paths::readFile(archive, &bytes);
        const std::string version = its.value("version", "1.0.0");
        const std::string file = "Nibbler-Kernel-" + name + "-" + version + "-" + std::to_string(++m_made) + kPackageEnding;
        const Json release { { "version", version }, { "interface", its.value("interface", 1) }, { "commit", "abc" },
                             { "model", card },
                             { "packages", { { Kernels::platform(), { { "url", m_server.url("/" + file) },
                                                                     { "size", bytes.size() },
                                                                     { "sha256", Sha256::hex(bytes.data(), bytes.size()) } } } } } };
        std::lock_guard<std::mutex> lock(m_mutex);
        m_archives["/" + file] = bytes;
        for (Json& kernel : m_list["kernels"])
            if (kernel["name"] == name) {
                kernel["releases"].insert(kernel["releases"].begin(), release);
                return;
            }
        m_list["kernels"].push_back({ { "name", name }, { "repository", "https://example.com/" + name },
                                      { "releases", Json::array({ release }) } });
    }

    // Changes the list as it is served.
    void edit(const std::function<void(Json&)>& change)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        change(m_list);
    }
    // The archives come this slowly, 64 KB at a time.
    void setDelay(int ms) { m_delayMs = ms; }
    // No answer but errors from now on.
    void setGone(bool gone) { m_gone = gone; }

    std::string text() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_list.dump();
    }
    KernelList list() const { return KernelList::parse(text()).value_or(KernelList()); }
    KernelList::Source source() const { return { m_server.url("/kernels.json"), true }; }
    int timesRead() const { return m_read; }

private:
    LoopbackHttpServer::Reply answer(const LoopbackHttpServer::Request& request)
    {
        LoopbackHttpServer::Reply reply;
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto archive = m_archives.find(request.path);
        if (m_gone) {
            reply.status = 503;
        } else if (request.path == "/kernels.json") {
            ++m_read;
            reply.body = m_list.dump();
        } else if (archive != m_archives.end()) {
            reply.body = archive->second;
            reply.delayMs = m_delayMs;
        } else {
            reply.status = 404;
        }
        return reply;
    }

    TempDir m_dir { "nibbler-kernels" };
    mutable std::mutex m_mutex;
    Json m_list = { { "format", 1 }, { "kernels", Json::array() } };
    std::map<std::string, std::string> m_archives;
    int m_made = 0;
    std::atomic<int> m_read { 0 };
    std::atomic<int> m_delayMs { 0 };
    std::atomic<bool> m_gone { false };
    // Last: its threads use the rest.
    LoopbackHttpServer m_server;
};

} // namespace nibbler::test
