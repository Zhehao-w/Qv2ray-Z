#pragma once

#include <grpcpp/create_channel.h>
#include <grpcpp/security/credentials.h>
#include <grpcpp/support/channel_arguments.h>

namespace Qv2ray::core::kernel
{
    inline auto LocalChannel(int port)
    {
        grpc::ChannelArguments args;
        // Never forward Xray's local control traffic through an environment proxy.
        args.SetInt("grpc.enable_http_proxy", 0);
        return grpc::CreateCustomChannel("127.0.0.1:" + std::to_string(port), grpc::InsecureChannelCredentials(), args);
    }
}
