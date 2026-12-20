find_package(Protobuf CONFIG QUIET)
if(NOT Protobuf_FOUND)
    # Debian and Ubuntu provide Protobuf through CMake's FindProtobuf module.
    find_package(Protobuf REQUIRED)
endif()
find_package(gRPC CONFIG REQUIRED)

if(TARGET gRPC::grpc_cpp_plugin)
    set(qv2ray_grpc_plugin "$<TARGET_FILE:gRPC::grpc_cpp_plugin>")
else()
    find_program(qv2ray_grpc_plugin grpc_cpp_plugin REQUIRED)
endif()

set(QV2RAY_BACKEND_LIBRARY gRPC::grpc++ protobuf::libprotobuf)
set(qv2ray_proto_dir "${CMAKE_CURRENT_SOURCE_DIR}/assets")
foreach(qv2ray_proto IN ITEMS v2ray_geosite v2ray_api xray_routing)
    set(qv2ray_proto_input "${qv2ray_proto_dir}/${qv2ray_proto}.proto")
    set(qv2ray_proto_outputs
        "${CMAKE_CURRENT_BINARY_DIR}/${qv2ray_proto}.pb.cc"
        "${CMAKE_CURRENT_BINARY_DIR}/${qv2ray_proto}.pb.h")
    set(qv2ray_grpc_args)
    if(NOT qv2ray_proto STREQUAL "v2ray_geosite")
        list(APPEND qv2ray_proto_outputs
            "${CMAKE_CURRENT_BINARY_DIR}/${qv2ray_proto}.grpc.pb.cc"
            "${CMAKE_CURRENT_BINARY_DIR}/${qv2ray_proto}.grpc.pb.h")
        list(APPEND qv2ray_grpc_args
            "--grpc_out=${CMAKE_CURRENT_BINARY_DIR}"
            "--plugin=protoc-gen-grpc=${qv2ray_grpc_plugin}")
    endif()
    add_custom_command(
        OUTPUT ${qv2ray_proto_outputs}
        COMMAND protobuf::protoc
            "--proto_path=${qv2ray_proto_dir}"
            "--cpp_out=${CMAKE_CURRENT_BINARY_DIR}"
            ${qv2ray_grpc_args}
            "${qv2ray_proto_input}"
        DEPENDS "${qv2ray_proto_input}" protobuf::protoc
        VERBATIM)
    list(APPEND QV2RAY_PROTO_SOURCES ${qv2ray_proto_outputs})
endforeach()
