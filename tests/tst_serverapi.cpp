#define NIBBLER_TEST_SUITE "TestServerApi"
#include "NibblerTest.h"

#include "LoopbackHttpServer.h"

#include "server/ServerApi.h"

#include <mutex>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;

NIBBLER_TEST_CASE(theModelsAreRead)
{
    const std::vector<ServerModel> models = ServerApi::parseModels(R"({"models":[
        {"id":"a","path":"D:/a","kernel":{"name":"first"},"state":"loaded","failed":false,"error":null,"context":8192,
         "slots":4,"abilities":["routes","pictures"],"running":2,"waiting":1,"loading_seconds":null,"memory":{}},
        {"id":"b","kernel":{"name":"second"},"state":"loading","loading_seconds":3,"load_estimate_seconds":12},
        {"id":"c","state":"unloaded","failed":true,"error":"no kernel can load D:/c","kernel":null}]})");
    NIBBLER_COMPARE(models.size(), 3u);
    NIBBLER_COMPARE(models[0].kernel, "first");
    NIBBLER_VERIFY(models[0].state == ServerModel::State::Loaded);
    NIBBLER_VERIFY(models[0].can("routes") && !models[0].can("tools"));
    NIBBLER_COMPARE(models[0].running + models[0].waiting, 3);
    NIBBLER_COMPARE(models[0].loadProgress(), -1.0);
    NIBBLER_COMPARE(models[1].loadProgress(), 0.25);
    NIBBLER_COMPARE(models[2].error, "No kernel can load D:/c.");
    NIBBLER_VERIFY(ServerApi::parseModels("[]").empty() && ServerApi::parseModels("no").empty());
}

NIBBLER_TEST_CASE(errorsAreSentences)
{
    NIBBLER_COMPARE(ServerApi::errorMessage(R"({"error":{"message":"the model is busy"}})"), "The model is busy.");
    NIBBLER_COMPARE(ServerApi::errorMessage(R"({"error":"Why?"})"), "Why?");
    NIBBLER_COMPARE(ServerApi::errorMessage("Not found"), "");
}

NIBBLER_TEST_CASE(addresses)
{
    NIBBLER_COMPARE(ServerEndpoint::localHost("0.0.0.0"), "127.0.0.1");
    NIBBLER_COMPARE(ServerEndpoint::localHost("::"), "[::1]");
    NIBBLER_COMPARE(ServerEndpoint::localHost("192.168.0.2"), "192.168.0.2");
    NIBBLER_COMPARE((ServerEndpoint { "127.0.0.1", 8085, "" }.url("/health")), "http://127.0.0.1:8085/health");
    NIBBLER_COMPARE(ServerApi::inQuery("a model/2"), "a%20model%2F2");
}

NIBBLER_TEST_CASE(loadAndUnload)
{
    std::mutex mutex;
    std::vector<std::string> seen;
    const LoopbackHttpServer server([&](const LoopbackHttpServer::Request& request) {
        const std::lock_guard lock(mutex);
        seen.push_back(request.path + " " + request.header("authorization") + " " + request.body);
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        reply.body = "{\"success\":true}";
        if (request.body.find("bad") != std::string::npos) {
            reply.status = 500;
            reply.body = R"({"error":{"message":"it does not fit"}})";
        }
        return reply;
    });
    const ServerEndpoint endpoint { "127.0.0.1", server.port(), "key" };
    NIBBLER_COMPARE(ServerApi::load(endpoint, "a"), "");
    NIBBLER_COMPARE(ServerApi::unload(endpoint, "a"), "");
    NIBBLER_COMPARE(ServerApi::load(endpoint, "bad"), "It does not fit.");
    NIBBLER_COMPARE(seen.size(), 3u);
    NIBBLER_COMPARE(seen[0], "/models/load?wait=1 Bearer key {\"model\":\"a\"}");
    NIBBLER_COMPARE(seen[1], "/models/unload?wait=1 Bearer key {\"model\":\"a\"}");
    const std::string gone = ServerApi::load({ "127.0.0.1", nibbler::test::freePort(), "" }, "a");
    NIBBLER_VERIFY(gone.find("does not answer") != std::string::npos);
}
