#ifndef DENTOBASE_HTTP_API_H
#define DENTOBASE_HTTP_API_H

#include <functional>
#include <memory>
#include <string>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "app/IApplicationService.h"
#include "logging/Logger.h"
#include "auth/AuthService.h"

// A transport adapter: all application actions go through IApplicationService.
class HttpApi {
public:
    HttpApi(IApplicationService& application, std::shared_ptr<Logger> logger,
            std::shared_ptr<dentobase::auth::AuthService> authentication);
    bool bind(const std::string& host, int port);
    bool listen();
    bool running() const;
    void stop();

private:
    using Handler = std::function<nlohmann::json(const httplib::Request&)>;
    IApplicationService& application;
    std::shared_ptr<Logger> logger;
    std::shared_ptr<dentobase::auth::AuthService> authentication;
    httplib::Server server;

    void route(const std::string& method, const std::string& path, Handler handler,
               int successStatus = 0);
    void authRoutes();
};

#endif
