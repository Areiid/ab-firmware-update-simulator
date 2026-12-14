cmake_minimum_required(VERSION 3.16)
project(FirmwareUpdateSimulator LANGUAGES CXX)

find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
add_executable(firmware_demo main.cpp)
target_compile_features(firmware_demo PRIVATE cxx_std_17)
target_link_libraries(firmware_demo PRIVATE OpenSSL::Crypto)

enable_testing()
add_test(NAME update_scenarios COMMAND firmware_demo)
