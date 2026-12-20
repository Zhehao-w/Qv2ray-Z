#pragma once
#include "LatencyTest.hpp"

#include <curl/curl.h>
#include <memory>
#include <utility>
namespace uvw
{
    class loop;
    class timer_handle;
} // namespace uvw
namespace Qv2ray::components::latency::realping
{
    bool ValidURL(const QUrl &url);
    void ConfigureRequest(CURL *handle, QUrl proxy, const QUrl &url);
    QString ReadResponse(CURL *handle, CURLcode code, long &ms);

    class RealPing : public std::enable_shared_from_this<RealPing>
    {
      public:
        RealPing(std::shared_ptr<uvw::loop> loopin, LatencyTestRequest &req, LatencyTestHost *testHost);
        ~RealPing();
        void start();
        void notifyTestHost();

      private:
        int successCount = 0;
        LatencyTestRequest req;
        LatencyTestResult data{};
        LatencyTestHost *testHost;
        std::shared_ptr<uvw::loop> loop;
        std::shared_ptr<uvw::timer_handle> timeout;
    };
} // namespace Qv2ray::components::latency::realping
