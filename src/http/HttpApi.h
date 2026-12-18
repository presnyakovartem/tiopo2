#ifndef DENTOBASE_HTTP_API_H
#define DENTOBASE_HTTP_API_H

#include <functional>
#include <memory>
#include <string>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "app/IApplicationService.h"
#include "logging/Logger.h"

// A transport adapter: all application actions go through IApplicationService.
class HttpApi {
public:
    HttpApi(IApplicationService& application, std::shared_ptr<Logger> logger);
    bool bind(const std::string& host, int port);
    bool listen();
    bool running() const;
    void stop();

private:
    using Handler = std::function<nlohmann::json(const httplib::Request&)>;
    IApplicationService& application;
    std::shared_ptr<Logger> logger;
    httplib::Server server;

    void route(const std::string& method, const std::string& path, Handler handler);
};

#endif
