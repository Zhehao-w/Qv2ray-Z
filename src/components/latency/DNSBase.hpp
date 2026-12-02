#pragma once

#include "LatencyTest.hpp"
#include "uvw.hpp"

#include <cstring>

namespace Qv2ray::components::latency
{
    template<typename T>
    class DNSBase : public std::enable_shared_from_this<T>
    {
      public:
        DNSBase(const std::shared_ptr<uvw::loop> &loop, LatencyTestRequest &request, LatencyTestHost *host)
            : req(std::move(request)), testHost(host), loop(loop)
        {
        }

        virtual ~DNSBase() = default;

      protected:
        void resolveAndPing()
        {
            const auto host = req.host.toStdString();
            if (uv_ip4_addr(host.c_str(), req.port, reinterpret_cast<sockaddr_in *>(&storage)) == 0)
            {
                af = AF_INET;
                ping();
                return;
            }
            if (uv_ip6_addr(host.c_str(), req.port, reinterpret_cast<sockaddr_in6 *>(&storage)) == 0)
            {
                af = AF_INET6;
                ping();
                return;
            }

            const auto request = loop->resource<uvw::get_addr_info_req>();
            const auto self = this->shared_from_this();
            request->on<uvw::error_event>([self, this](const auto &, auto &) { reportDnsError(); });
            request->on<uvw::addr_info_event>([self, this](const auto &result, auto &) {
                const addrinfo *preferred = nullptr;
                for (auto *entry = result.data.get(); entry; entry = entry->ai_next)
                {
                    if (entry->ai_family == AF_INET)
                    {
                        preferred = entry;
                        break;
                    }
                    if (!preferred && entry->ai_family == AF_INET6)
                        preferred = entry;
                }
                if (!preferred)
                {
                    reportDnsError();
                    return;
                }
                af = preferred->ai_family;
                std::memcpy(&storage, preferred->ai_addr, preferred->ai_addrlen);
                ping();
            });
            if (request->addr_info(host, std::to_string(req.port)) != 0)
                reportDnsError();
        }

        virtual void ping() = 0;

        int af = AF_INET;
        int successCount = 0;
        LatencyTestRequest req;
        LatencyTestResult data;
        LatencyTestHost *testHost;
        sockaddr_storage storage{};
        std::shared_ptr<uvw::loop> loop;

      private:
        void reportDnsError()
        {
            data.errorMessage = QObject::tr("DNS not resolved");
            data.avg = LATENCY_TEST_VALUE_ERROR;
            testHost->OnLatencyTestCompleted(req.id, data);
        }
    };
} // namespace Qv2ray::components::latency
