// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharFrame moddata: zip extraction, catalog parsing, the archive-to-mods-folder mapping (exact
// resulting paths for each layout), and the library (install, manifest, conflicts, replace, remove,
// unmanaged items) with a fake network. The real download test is hidden: [.network].

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <map>
#include <optional>
#include <set> // AzaharFrame integ3
#include <tuple>
#include <catch2/catch_test_macros.hpp>
#include "core/mods/library.h"

#ifdef _WIN32 // AzaharVR: the CRT has _putenv_s (an empty value removes the variable)
namespace {
int setenv(const char* name, const char* value, int /*overwrite*/) {
    return _putenv_s(name, value);
}
int unsetenv(const char* name) {
    return _putenv_s(name, "");
}
} // namespace
#endif

using namespace Mods;
namespace fs = std::filesystem;

namespace {

constexpr u64 kTid = 0x0004000000033500ULL; // OoT3D USA
constexpr const char* kTidText = "0004000000033500";

// Written with Python's zipfile (deflate, level 9): a fixed-Huffman and a dynamic-Huffman member.
const unsigned char kSmallZip[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x4e, 0x95, 0x6b, 0x5d, 0xe3, 0x51,
    0x3d, 0x8d, 0x0a, 0x00, 0x00, 0x00, 0x17, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x61, 0x2e,
    0x74, 0x78, 0x74, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40, 0x27, 0x01, 0x50, 0x4b, 0x01,
    0x02, 0x14, 0x03, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x4e, 0x95, 0x6b, 0x5d, 0xe3, 0x51, 0x3d,
    0x8d, 0x0a, 0x00, 0x00, 0x00, 0x17, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0x61, 0x2e, 0x74, 0x78, 0x74,
    0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x33, 0x00, 0x00, 0x00,
    0x2d, 0x00, 0x00, 0x00, 0x00, 0x00,
};
const unsigned char kBigZip[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x4e, 0x95, 0x6b, 0x5d, 0x39, 0xf2,
    0x5b, 0x42, 0x1f, 0x05, 0x00, 0x00, 0x64, 0x22, 0x00, 0x00, 0x0b, 0x00, 0x00, 0x00, 0x64, 0x69,
    0x72, 0x2f, 0x62, 0x69, 0x67, 0x2e, 0x74, 0x78, 0x74, 0x7d, 0xda, 0xc1, 0x72, 0xe4, 0x36, 0x0c,
    0x84, 0xe1, 0x3b, 0x9f, 0x42, 0xaf, 0xe6, 0x24, 0x4e, 0xf6, 0xb0, 0xae, 0x6c, 0x39, 0x3e, 0xe4,
    0xf1, 0x93, 0x98, 0x93, 0x9d, 0x8f, 0xfc, 0x45, 0x5f, 0x54, 0x53, 0xb2, 0x44, 0x12, 0x40, 0xa3,
    0xd1, 0x80, 0xfc, 0xfe, 0xe7, 0xdb, 0xef, 0x7f, 0x5d, 0x2f, 0xdf, 0x7f, 0x7c, 0x7b, 0xb9, 0xfe,
    0x78, 0x79, 0x7b, 0xfb, 0xff, 0xfa, 0xfe, 0xdf, 0xfd, 0xf1, 0x79, 0xbd, 0x7e, 0x79, 0xfd, 0x78,
    0xdc, 0xb8, 0x5e, 0xff, 0x7e, 0xfd, 0xf7, 0x3a, 0x7f, 0xcf, 0x07, 0xe7, 0x9d, 0xdf, 0x5e, 0xbf,
    0x7f, 0xbc, 0x8c, 0x79, 0x9d, 0x77, 0x7e, 0xbc, 0x7c, 0xfc, 0xfa, 0x6d, 0xbe, 0xca, 0xcf, 0xf9,
    0xe6, 0x7c, 0x6e, 0x6e, 0x3a, 0x37, 0x9a, 0x8f, 0xbc, 0x73, 0x98, 0x79, 0xe7, 0xf3, 0xc9, 0xc7,
    0x7d, 0x96, 0x71, 0xa3, 0x79, 0x9d, 0x2f, 0xf1, 0xf8, 0x3c, 0xfb, 0xf8, 0x3c, 0xe4, 0x5c, 0x7e,
    0x68, 0x9f, 0xc7, 0x66, 0xe1, 0xb9, 0xcc, 0xfc, 0xe3, 0xe7, 0x8d, 0xdd, 0x80, 0xf9, 0xf3, 0xf9,
    0x80, 0x4b, 0x0f, 0x4e, 0xfe, 0xf0, 0xc5, 0xdc, 0x8c, 0xa5, 0xe7, 0xfb, 0xf3, 0xb7, 0x77, 0xe6,
    0x83, 0xfe, 0x9e, 0xb6, 0xec, 0x9b, 0x8e, 0xae, 0x4e, 0x90, 0xe6, 0x3b, 0xf3, 0x71, 0x5d, 0x3a,
    0x5f, 0xc5, 0xbd, 0xe3, 0xa7, 0x71, 0xd3, 0x8b, 0x43, 0x47, 0x3f, 0x17, 0x1c, 0xc6, 0x4b, 0x04,
    0x68, 0x80, 0x9b, 0xba, 0x85, 0x0b, 0xeb, 0xf4, 0xf9, 0x57, 0xcc, 0x63, 0x93, 0xe5, 0x04, 0xf3,
    0x8e, 0x31, 0x2a, 0x4e, 0x09, 0xcd, 0xdc, 0xcf, 0x47, 0x9e, 0x7e, 0x17, 0x0d, 0x0f, 0x7c, 0xe0,
    0x30, 0xaf, 0xb9, 0x0d, 0xca, 0xc6, 0x21, 0x90, 0xe2, 0x93, 0xc5, 0x9f, 0x87, 0x10, 0x07, 0x73,
    0x3d, 0x43, 0xe7, 0x1d, 0x9d, 0x89, 0x7b, 0x4d, 0xaa, 0xcf, 0xc5, 0x87, 0x0f, 0x02, 0x12, 0xf1,
    0x39, 0x41, 0xe9, 0xe1, 0x82, 0xf4, 0xa2, 0x49, 0xa3, 0xa7, 0x2d, 0xe6, 0xe9, 0x7d, 0x3a, 0xcc,
    0x55, 0xf4, 0x45, 0x91, 0xa1, 0x91, 0x86, 0xce, 0xe3, 0xc9, 0x1c, 0xbb, 0xc1, 0x57, 0xed, 0x98,
    0x7f, 0x94, 0x28, 0xb0, 0xac, 0xa9, 0xc0, 0x9d, 0x11, 0xcb, 0x96, 0xcc, 0x37, 0x69, 0x48, 0x9d,
    0x21, 0x2c, 0x44, 0x34, 0xd9, 0x3f, 0x5c, 0xc1, 0x30, 0xba, 0xaf, 0xc1, 0x87, 0x39, 0x97, 0xdd,
    0x71, 0xaf, 0x8f, 0x34, 0x9f, 0x71, 0x8e, 0xe7, 0x10, 0x3c, 0x00, 0x86, 0x65, 0x4d, 0x35, 0x41,
    0x6e, 0xa4, 0x60, 0x42, 0x13, 0xff, 0x8b, 0x05, 0x9b, 0x57, 0xf3, 0x3c, 0xe5, 0x73, 0x8e, 0x2f,
    0x55, 0x98, 0x5e, 0x1e, 0x2b, 0x80, 0x7d, 0x2c, 0x6c, 0x4e, 0x1b, 0x1a, 0xe1, 0xac, 0x7b, 0xa7,
    0x93, 0xe4, 0x7f, 0x8e, 0x30, 0x5f, 0x82, 0x32, 0xae, 0x2d, 0x93, 0x71, 0x80, 0xce, 0xc1, 0xe7,
    0x94, 0x13, 0x97, 0xbb, 0x81, 0x44, 0xc2, 0x6d, 0x41, 0x7b, 0x86, 0x75, 0xa1, 0x34, 0xdd, 0x98,
    0xfd, 0x63, 0xe6, 0x42, 0x9e, 0xf9, 0x2d, 0x8b, 0x0f, 0x39, 0xde, 0x28, 0xe9, 0x76, 0x57, 0x7e,
    0x16, 0x3f, 0x6b, 0x69, 0x39, 0xaf, 0x39, 0x56, 0x8a, 0x07, 0x6b, 0x83, 0x60, 0x0f, 0x7c, 0x9d,
    0x6a, 0xbe, 0x80, 0x55, 0x24, 0xc8, 0x97, 0x4d, 0x2e, 0xa9, 0xce, 0xe3, 0xb8, 0x9a, 0xa8, 0xb3,
    0x22, 0xb7, 0x2a, 0xf9, 0x3b, 0x69, 0x5e, 0x45, 0x01, 0x4f, 0x2e, 0x07, 0xd7, 0x81, 0x6e, 0xb2,
    0x7b, 0xe1, 0x61, 0x7f, 0xe8, 0x93, 0x04, 0x5f, 0x8c, 0x95, 0x09, 0xa3, 0x5e, 0xc2, 0x27, 0x37,
    0x61, 0x3f, 0xe5, 0x56, 0x48, 0x43, 0xb5, 0x80, 0xc5, 0x47, 0xcd, 0xe0, 0xe1, 0xf5, 0x8d, 0xb8,
    0xdc, 0xd1, 0xb6, 0xec, 0xfa, 0x65, 0x29, 0xed, 0x35, 0xd6, 0xfb, 0x92, 0xb6, 0x26, 0x31, 0x2a,
    0x5a, 0xc6, 0x61, 0xe1, 0x56, 0xbe, 0xc8, 0xcb, 0x66, 0x8a, 0x48, 0x14, 0x1e, 0x61, 0xd4, 0xac,
    0x1b, 0x01, 0x34, 0x88, 0xc1, 0x53, 0xd9, 0x2d, 0xdc, 0x8a, 0x8a, 0xf1, 0xcc, 0x98, 0x35, 0xe4,
    0xfd, 0xd6, 0x2f, 0xe2, 0xe0, 0x81, 0xcc, 0x24, 0xd2, 0xd5, 0x32, 0xcd, 0x9b, 0xe2, 0x09, 0x56,
    0x1c, 0x2d, 0xff, 0x4f, 0x95, 0x6a, 0x5e, 0x45, 0xe2, 0xe9, 0x38, 0xbd, 0xd2, 0x5a, 0x4c, 0x2c,
    0x24, 0x1d, 0x8e, 0x58, 0xdf, 0xf2, 0x7b, 0xd4, 0xdc, 0x6a, 0x8b, 0x00, 0xd4, 0x76, 0x49, 0xdc,
    0xe9, 0xfc, 0x93, 0xfe, 0x47, 0xe3, 0x2c, 0xd4, 0x78, 0xc2, 0x90, 0x68, 0x45, 0xe9, 0xd7, 0x1f,
    0x12, 0x5e, 0x18, 0x42, 0x70, 0x50, 0xeb, 0x53, 0xd5, 0x17, 0x92, 0xc4, 0xe2, 0xdd, 0xcd, 0x4b,
    0x7f, 0x64, 0x93, 0x26, 0xd8, 0x0d, 0xab, 0xec, 0x71, 0x1f, 0x68, 0xd9, 0xb5, 0x0e, 0x26, 0x06,
    0x65, 0xb5, 0x34, 0x35, 0x44, 0x5e, 0xb9, 0x3c, 0x5a, 0xaf, 0x64, 0xac, 0x96, 0x65, 0x11, 0x51,
    0x11, 0x42, 0xc5, 0x84, 0xd2, 0x5d, 0x05, 0xc3, 0x38, 0x3a, 0x04, 0x1b, 0xb3, 0xac, 0xec, 0x3d,
    0x15, 0x1b, 0x54, 0x55, 0x05, 0xbe, 0x37, 0x0d, 0x00, 0xdc, 0x71, 0x53, 0x45, 0x4f, 0x15, 0x81,
    0xb8, 0x1b, 0xc7, 0x43, 0x7f, 0x15, 0xdd, 0x20, 0x4a, 0x42, 0x58, 0x64, 0xaa, 0x66, 0x54, 0xcb,
    0x36, 0x22, 0x6d, 0xbd, 0x1b, 0xaf, 0x83, 0x3c, 0xf6, 0x4a, 0x0f, 0x96, 0xd4, 0xb8, 0x17, 0x2c,
    0x0b, 0x1b, 0x26, 0x1c, 0x8b, 0x18, 0x31, 0x89, 0x03, 0x5c, 0x81, 0xbf, 0xf7, 0x3b, 0x37, 0xc3,
    0x8d, 0x96, 0x6d, 0x83, 0x0d, 0x4e, 0x46, 0x53, 0x04, 0x86, 0xb4, 0xcb, 0xb2, 0x0a, 0x62, 0x7c,
    0x99, 0xb0, 0x79, 0x22, 0x06, 0xf4, 0x78, 0xe3, 0x71, 0xd2, 0xa0, 0x22, 0x42, 0xdb, 0x4e, 0xdd,
    0x0c, 0xe5, 0x08, 0x3f, 0xa5, 0x81, 0x5c, 0x00, 0xf8, 0xa4, 0xcc, 0x45, 0x6b, 0xee, 0x91, 0xbf,
    0x22, 0xf0, 0x58, 0x64, 0x99, 0x36, 0x65, 0xf1, 0xeb, 0xd0, 0x5e, 0x9d, 0x46, 0x37, 0x27, 0xcf,
    0xb4, 0xe2, 0xb4, 0x36, 0xed, 0x34, 0x33, 0xf2, 0xea, 0x75, 0xba, 0x8f, 0xa2, 0xcc, 0x18, 0xa1,
    0x38, 0xcc, 0x10, 0x6f, 0x29, 0x94, 0x5a, 0xaf, 0x30, 0x32, 0x45, 0x92, 0xee, 0xe9, 0x03, 0x96,
    0xee, 0xc3, 0x7c, 0xc8, 0xac, 0x62, 0xf1, 0x07, 0x2d, 0xde, 0xde, 0xb5, 0xa6, 0x6b, 0xb8, 0x22,
    0x9e, 0xc7, 0xa9, 0x3b, 0x20, 0xf4, 0xa7, 0xcc, 0x3d, 0x44, 0x71, 0x84, 0xb9, 0x3b, 0xb1, 0x18,
    0xa1, 0xeb, 0x11, 0xf6, 0x74, 0xca, 0x79, 0xe2, 0x53, 0x5e, 0xaa, 0x54, 0x48, 0xbd, 0x7d, 0xc0,
    0x77, 0xef, 0x78, 0x3b, 0xb3, 0x69, 0x58, 0xa3, 0x03, 0xe8, 0x4b, 0x9a, 0x9f, 0x6d, 0x2e, 0xca,
    0x08, 0xf7, 0x13, 0xb3, 0x11, 0x2c, 0x8d, 0x53, 0xe7, 0xdf, 0xf2, 0x10, 0x85, 0x74, 0x0c, 0x51,
    0xc6, 0x95, 0x4b, 0x25, 0xec, 0xd0, 0x2b, 0xe3, 0x5f, 0xc7, 0xd4, 0xe9, 0xe4, 0xdb, 0x85, 0x45,
    0x32, 0x8c, 0x7b, 0x29, 0xb0, 0x93, 0x99, 0xe2, 0x4a, 0x9e, 0x6e, 0x77, 0x13, 0xf1, 0x11, 0xfd,
    0x7f, 0xa3, 0xee, 0xac, 0x14, 0x66, 0x93, 0xb9, 0x79, 0xe0, 0xfe, 0x45, 0xc7, 0xe1, 0x01, 0xa5,
    0x8a, 0x3a, 0x8c, 0x89, 0x01, 0x37, 0x9a, 0xf8, 0xc9, 0xbe, 0x84, 0x7c, 0xb4, 0x9d, 0xb3, 0x86,
    0xee, 0x9b, 0x5e, 0xa7, 0xa1, 0x5e, 0xfa, 0x9b, 0xb1, 0x2b, 0xce, 0xb1, 0xc7, 0xf7, 0x66, 0xe6,
    0xd4, 0xfa, 0xe1, 0xfc, 0xc9, 0xb1, 0x5d, 0xc6, 0x8d, 0xee, 0x9a, 0xe6, 0x74, 0x58, 0x61, 0xeb,
    0xce, 0x7d, 0x58, 0x77, 0xd0, 0x67, 0xcb, 0xf1, 0x92, 0xf2, 0x2e, 0x75, 0x12, 0x32, 0x0a, 0x88,
    0xf4, 0x1b, 0x19, 0x80, 0x9c, 0x5a, 0x26, 0x2b, 0x26, 0x5d, 0x6c, 0x53, 0x04, 0x0a, 0x6f, 0x76,
    0x56, 0xe6, 0x59, 0x1e, 0x33, 0x56, 0xbd, 0x9f, 0x2d, 0xa3, 0xb1, 0x87, 0xc6, 0x7d, 0xa9, 0x64,
    0xfb, 0x25, 0xea, 0x76, 0x56, 0xb8, 0x54, 0x93, 0x0e, 0xe0, 0xd1, 0xcd, 0x92, 0xcb, 0xfd, 0xd7,
    0x09, 0x3b, 0xc6, 0x65, 0x5c, 0xa6, 0x77, 0xab, 0x3e, 0xd2, 0x24, 0x2f, 0x67, 0x92, 0x7b, 0xf4,
    0x6c, 0x25, 0xb5, 0x1d, 0xc0, 0xa1, 0xc3, 0xec, 0xcc, 0x10, 0x72, 0xba, 0x41, 0xae, 0x09, 0xd0,
    0xe7, 0x5b, 0x1b, 0x5c, 0xa1, 0xb5, 0x48, 0x78, 0x76, 0xb4, 0x73, 0xff, 0x21, 0x64, 0x29, 0xd0,
    0x3f, 0x15, 0xbe, 0x65, 0x11, 0x70, 0xda, 0x10, 0x5a, 0x35, 0xda, 0xf8, 0xe9, 0x1a, 0x23, 0xe5,
    0xe1, 0x94, 0xb5, 0xfa, 0x7f, 0xff, 0x0c, 0xd0, 0x8e, 0xf7, 0x26, 0x57, 0x92, 0x8e, 0x1d, 0xb1,
    0xed, 0x55, 0xaa, 0x68, 0xce, 0x1c, 0xa6, 0x43, 0xd0, 0x7c, 0xeb, 0xaa, 0x08, 0xef, 0xdc, 0x2c,
    0x95, 0x7a, 0x98, 0xbd, 0x27, 0xf2, 0x66, 0xab, 0x0e, 0xc5, 0x0f, 0x1f, 0xa8, 0xa9, 0x29, 0xfd,
    0x6c, 0x94, 0x0e, 0x70, 0x44, 0x67, 0x99, 0xfe, 0x94, 0xc2, 0xb1, 0x73, 0xe9, 0xd8, 0x7b, 0xa6,
    0xb1, 0xeb, 0xa6, 0x25, 0x81, 0x24, 0x3b, 0xcb, 0xf5, 0xfd, 0xf4, 0x7f, 0xd9, 0xb9, 0x70, 0xce,
    0xc2, 0xe0, 0xd6, 0x9e, 0xe4, 0x80, 0x35, 0xad, 0x40, 0x57, 0x34, 0xdf, 0xed, 0x13, 0xf2, 0xb1,
    0xe9, 0xd4, 0x74, 0x14, 0x2b, 0x95, 0x5a, 0x01, 0xe2, 0x69, 0x00, 0x74, 0x12, 0xcc, 0x86, 0x50,
    0xaa, 0x0e, 0x86, 0x46, 0xbf, 0xbd, 0x54, 0x1e, 0x74, 0xfc, 0xb9, 0x75, 0x0d, 0x11, 0xb9, 0x25,
    0x5c, 0x87, 0x4a, 0xa9, 0x09, 0x01, 0x28, 0x65, 0x28, 0xff, 0x7d, 0xd0, 0x8f, 0xcc, 0xe0, 0xeb,
    0xf0, 0xa5, 0x7b, 0xaf, 0xa5, 0x37, 0x89, 0x18, 0x45, 0x3e, 0xee, 0x0b, 0xe0, 0xcd, 0x37, 0x82,
    0x43, 0xd1, 0xd3, 0xc1, 0xf9, 0x54, 0xfe, 0x0f, 0x50, 0x4b, 0x01, 0x02, 0x14, 0x03, 0x14, 0x00,
    0x00, 0x00, 0x08, 0x00, 0x4e, 0x95, 0x6b, 0x5d, 0x39, 0xf2, 0x5b, 0x42, 0x1f, 0x05, 0x00, 0x00,
    0x64, 0x22, 0x00, 0x00, 0x0b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0x64, 0x69, 0x72, 0x2f, 0x62, 0x69, 0x67, 0x2e, 0x74, 0x78,
    0x74, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x39, 0x00, 0x00,
    0x00, 0x48, 0x05, 0x00, 0x00, 0x00, 0x00,
};

std::string BigText() { // what kBigZip's member holds
    static const char* words[] = {"alpha", "beta", "gamma", "delta", "romfs", "exefs", "patch"};
    unsigned x = 12345;
    std::string out;
    for (int i = 0; i < 1500; ++i) {
        x = (x * 1103515245u + 12345u) & 0x7fffffffu;
        out += words[(x >> 8) % 7];
        out += ((x >> 16) & 7) < 6 ? ' ' : '\n';
    }
    return out;
}

void Le(std::string& s, u32 v, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        s += static_cast<char>((v >> (8 * i)) & 0xFF);
    }
}

// A zip of stored (uncompressed) members.
std::string MakeZip(const std::vector<std::pair<std::string, std::string>>& files, bool bad_crc = false) {
    std::string out, cd;
    for (const auto& [name, data] : files) {
        const u32 crc = Crc32(data) ^ (bad_crc ? 1u : 0u);
        const u32 offset = static_cast<u32>(out.size());
        Le(out, 0x04034b50, 4); Le(out, 20, 2); Le(out, 0, 2); Le(out, 0, 2); Le(out, 0, 4);
        Le(out, crc, 4); Le(out, static_cast<u32>(data.size()), 4); Le(out, static_cast<u32>(data.size()), 4);
        Le(out, static_cast<u32>(name.size()), 2); Le(out, 0, 2);
        out += name; out += data;
        Le(cd, 0x02014b50, 4); Le(cd, 20, 2); Le(cd, 20, 2); Le(cd, 0, 2); Le(cd, 0, 2); Le(cd, 0, 4);
        Le(cd, crc, 4); Le(cd, static_cast<u32>(data.size()), 4); Le(cd, static_cast<u32>(data.size()), 4);
        Le(cd, static_cast<u32>(name.size()), 2); Le(cd, 0, 2); Le(cd, 0, 2); Le(cd, 0, 2); Le(cd, 0, 2);
        Le(cd, 0, 4); Le(cd, offset, 4);
        cd += name;
    }
    const u32 cd_offset = static_cast<u32>(out.size());
    out += cd;
    Le(out, 0x06054b50, 4); Le(out, 0, 2); Le(out, 0, 2); Le(out, static_cast<u32>(files.size()), 2);
    Le(out, static_cast<u32>(files.size()), 2); Le(out, static_cast<u32>(cd.size()), 4);
    Le(out, cd_offset, 4); Le(out, 0, 2);
    return out;
}

std::vector<ArchiveFile> Files(const std::vector<std::pair<std::string, std::string>>& v) {
    std::vector<ArchiveFile> out;
    for (const auto& [p, d] : v) {
        out.push_back({p, d});
    }
    return out;
}

std::vector<std::string> Paths(const MapResult& r) {
    std::vector<std::string> out;
    for (const auto& f : r.files) {
        out.push_back(f.path);
    }
    return out;
}
using V = std::vector<std::string>;

std::string TempDir(const char* name) {
    const std::string dir = std::string("/tmp/azf_mods_test_") + name + "/";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

std::string Read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void Write(const std::string& path, const std::string& data) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << data;
}

// Every file under dir, relative, sorted.
V Tree(const std::string& dir) {
    V out;
    std::error_code ec;
    if (!fs::exists(dir, ec)) {
        return out;
    }
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        if (e.is_regular_file()) {
            out.push_back(e.path().lexically_relative(dir).generic_string());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

const char* kCatalog = R"({"schema":1,"mods":[
 {"id":"owner-fix","name":"No Bloom","title":"Game","title_ids":["0004000000033500"],"author":"me",
  "licence":"MIT","verified":true,
  "source":{"type":"owner_repo_path","path":"games/g/patch/0004000000033500/code.ips"},
  "install":{"rules":[{"from":"code.ips","to":"code.ips"}]}},
 {"id":"reframed","name":"Reframed","title_ids":["0004000000033500","0004000000033600"],"author":"A",
  "licence":"GPL-3.0","verified":true,
  "source":{"type":"github_release","repo":"a/reframed","tag":"latest","asset_pattern":"Reframed-*-Mods.zip"},
  "install":{"rules":[{"from":"*/load/mods/{tid}/","to":""}]}},
 {"id":"hdhud","name":"HD HUD","title_ids":["0004000000033500"],"author":"B","licence":"MIT",
  "source":{"type":"github_repo_path","repo":"b/hud","ref":"main","path":"dist/"}},
 {"id":"seven","name":"Seven","title_ids":["0004000000033500"],"author":"C","licence":"GPL-2.0",
  "source":{"type":"github_release","repo":"c/seven","tag":"v1","asset_pattern":"seven_*.7z"},
  "install":{"rules":[{"from":"v100/citra/code.bps","to":"code.bps"}]}}
]})";

constexpr const char* kGbOot = "ocarina-single-screen-experience"; // AzaharFrame modcat

// A fake network: path -> reply, with a log of the requests.
struct FakeNet {
    std::map<std::string, HttpReply> replies; // key: host + path
    std::vector<std::string> log;
    Transport Get() {
        return [this](const std::string& host, const std::string& path, std::size_t) {
            log.push_back(host + path);
            const auto it = replies.find(host + path);
            if (it == replies.end()) {
                HttpReply r;
                r.status = 404;
                return r;
            }
            return it->second;
        };
    }
    void Ok(const std::string& key, std::string body) {
        HttpReply r;
        r.status = 200;
        r.body = std::move(body);
        replies[key] = std::move(r);
    }
    void Redirect(const std::string& key, const std::string& to) {
        HttpReply r;
        r.status = 302;
        r.location = to;
        replies[key] = std::move(r);
    }
};

std::string ReleaseJson(const std::string& tag, const std::string& asset, const std::string& url) {
    return "{\"tag_name\":\"" + tag + "\",\"assets\":[{\"name\":\"other.txt\",\"browser_download_url\":"
           "\"https://github.com/x\"},{\"name\":\"" + asset + "\",\"browser_download_url\":\"" + url + "\"}]}";
}

Library MakeLibrary(const std::string& dir, FakeNet& net, const char* catalog = kCatalog) {
    auto parsed = ParseCatalog(catalog);
    REQUIRE(parsed.has_value());
    return Library(dir, *parsed, net.Get());
}

} // namespace

// ---------------------------------------------------------------------------------------------

TEST_CASE("Mods: zip extraction", "[mods]") {
    SECTION("deflate, fixed Huffman") {
        const auto r = ExtractZip({reinterpret_cast<const char*>(kSmallZip), sizeof(kSmallZip)});
        REQUIRE(r.error.empty());
        REQUIRE(r.files.size() == 1);
        REQUIRE(r.files[0].path == "a.txt");
        REQUIRE(r.files[0].data == "hello hello hello hello");
    }
    SECTION("deflate, dynamic Huffman") {
        const auto r = ExtractZip({reinterpret_cast<const char*>(kBigZip), sizeof(kBigZip)});
        REQUIRE(r.error.empty());
        REQUIRE(r.files.size() == 1);
        REQUIRE(r.files[0].path == "dir/big.txt");
        REQUIRE(r.files[0].data == BigText());
    }
    SECTION("stored, folders skipped") {
        auto zip = MakeZip({{"d/", ""}, {"d/f.bin", std::string("\0\x01\x02", 3)}});
        const auto r = ExtractZip(zip);
        REQUIRE(r.error.empty());
        REQUIRE(r.files.size() == 1);
        REQUIRE(r.files[0].data == std::string("\0\x01\x02", 3));
    }
    SECTION("refusals") {
        REQUIRE_FALSE(ExtractZip("nonsense").error.empty());
        REQUIRE_FALSE(ExtractZip(MakeZip({{"a", "b"}}, true)).error.empty());              // CRC
        REQUIRE_FALSE(ExtractZip(MakeZip({{"../evil", "b"}})).error.empty());             // zip slip
        REQUIRE_FALSE(ExtractZip(MakeZip({{"/abs", "b"}})).error.empty());
        REQUIRE_FALSE(ExtractZip(MakeZip({{"a\\..\\b", "b"}})).error.empty());
        REQUIRE_FALSE(ExtractZip(MakeZip({{"a", std::string(100, 'x')}}), 50).error.empty()); // too big
        auto truncated = MakeZip({{"a", "bbbb"}});
        truncated.resize(truncated.size() - 30);
        REQUIRE_FALSE(ExtractZip(truncated).error.empty());
    }
    SECTION("kinds") {
        REQUIRE(DetectArchive("PK\x03\x04....") == ArchiveKind::Zip);
        REQUIRE(DetectArchive(std::string("7z\xBC\xAF\x27\x1C\0\x04", 8)) == ArchiveKind::SevenZip);
        REQUIRE(DetectArchive("Rar!\x1a\x07\x00") == ArchiveKind::Rar);
        REQUIRE(DetectArchive("PATCHEOF") == ArchiveKind::Unknown);
    }
}

// AzaharFrame modcat2: names with non-ASCII characters (the SSE Controller UI packs have U+2044 in
// folder names) unpack whatever the process's locale is.
TEST_CASE("Mods: non-ASCII archive names unpack under any locale", "[mods]") {
    if (FindBsdtar().empty()) {
        SKIP("bsdtar is not installed");
    }
#ifdef _WIN32 // AzaharVR: no POSIX locales, and the test's UTF-8 names are not the code page's
    SKIP("POSIX locales only");
#endif
    const std::string dir = TempDir("unicode");
    const std::string name = "Xbox 1\xE2\x81\x84" "2 UI"; // U+2044 FRACTION SLASH
    fs::create_directories(dir + "src/" + name);
    std::ofstream(dir + "src/" + name + "/a.png", std::ios::binary) << "png";
    std::ofstream(dir + "src/plain.txt") << "t";
    const auto make = [&](const char* format, const char* file) {
        return std::system(("cd '" + dir + "' && LC_ALL=C.UTF-8 bsdtar --format " + format + " -cf " + file +
                            " -C src . >/dev/null 2>&1").c_str()) == 0;
    };
    REQUIRE(make("zip", "u.zip"));
    REQUIRE(make("7zip", "u.7z"));
    const char* old_all = std::getenv("LC_ALL");
    const std::string saved = old_all ? old_all : "";
    for (const char* locale : {"C", "POSIX", "C.UTF-8"}) {
        setenv("LC_ALL", locale, 1);
        INFO("locale " << locale);
        for (const auto& [file, kind] : {std::pair<const char*, ArchiveKind>{"u.zip", ArchiveKind::Zip},
                                         {"u.7z", ArchiveKind::SevenZip}}) {
            INFO(file);
            const std::string out = dir + "out-" + locale + "-" + file;
            const auto error = ExtractFileToDir(dir + file, kind, out, 1 << 20, 60);
            REQUIRE(error.empty());
            REQUIRE(Tree(out) == V{name + "/a.png", "plain.txt"});
            REQUIRE(Read(out + "/" + name + "/a.png") == "png");
            const auto r = ExtractWithBsdtar(Read(dir + file), kind);
            REQUIRE(r.error.empty());
            std::vector<std::string> paths;
            for (const auto& f : r.files) {
                paths.push_back(f.path);
            }
            std::sort(paths.begin(), paths.end());
            REQUIRE(paths == V{name + "/a.png", "plain.txt"});
        }
    }
    if (old_all) {
        setenv("LC_ALL", saved.c_str(), 1);
    } else {
        unsetenv("LC_ALL");
    }
}

TEST_CASE("Mods: 7z through bsdtar", "[mods]") {
    SECTION("a missing tool is a clear error") {
        const auto r = ExtractWithBsdtar("7z\xBC\xAF\x27\x1C-not-real", ArchiveKind::SevenZip, 1 << 20, 10,
                                         "/nonexistent/bsdtar");
        REQUIRE(r.files.empty());
        REQUIRE(r.error == "7z needs bsdtar, which wasn't found");
    }
    if (FindBsdtar().empty()) {
        SKIP("bsdtar is not installed");
    }
    const std::string dir = TempDir("sevenz");
#ifdef _WIN32 // AzaharVR: cmd.exe, and bsdtar is Windows' own tar.exe
    const auto make = [&](std::string cmd) {
        if (cmd.rfind("bsdtar ", 0) == 0) {
            cmd = "\"" + FindBsdtar() + "\"" + cmd.substr(6);
        }
        std::replace(cmd.begin(), cmd.end(), '\'', '"');
        const std::string where = fs::absolute(dir).make_preferred().string(); // cd reads no "/tmp"
        return std::system(("cd /d \"" + where + "\" && " + cmd + " >NUL 2>&1").c_str()) == 0;
    };
#else
    const auto make = [&](const std::string& cmd) {
        return std::system(("cd '" + dir + "' && " + cmd + " >/dev/null 2>&1").c_str()) == 0;
    };
#endif
    SECTION("a 7z and a tar.gz unpack to the right paths, then the layout mapping applies") {
        fs::create_directories(dir + "src/v100/citra");
        fs::create_directories(dir + "src/docs");
        std::ofstream(dir + "src/v100/citra/code.bps", std::ios::binary) << "BPS1 patch";
        std::ofstream(dir + "src/v100/citra/exheader.bin", std::ios::binary) << "exh";
        std::ofstream(dir + "src/docs/readme.txt") << "x";
        REQUIRE(make("bsdtar -cf x.7z --format 7zip -C src ."));
        const std::string bytes = Read(dir + "x.7z");
        REQUIRE(DetectArchive(bytes) == ArchiveKind::SevenZip);
        auto r = ExtractArchive(bytes, ArchiveKind::SevenZip);
        INFO(r.error);
        REQUIRE(r.error.empty());
        std::vector<std::string> paths;
        for (const auto& f : r.files) {
            paths.push_back(f.path);
        }
        std::sort(paths.begin(), paths.end());
        REQUIRE(paths == V{"docs/readme.txt", "v100/citra/code.bps", "v100/citra/exheader.bin"});
        const auto mapped = MapArchive(r.files, {{"v100/citra/code.bps", "code.bps"}, {"v100/citra/exheader.bin", "exheader.bin"}}, kTid);
        V out;
        for (const auto& f : mapped.files) {
            out.push_back(f.path);
        }
        std::sort(out.begin(), out.end());
        REQUIRE(out == V{"code.bps", "exheader.bin"});
        // no temporary folder is left behind
        for (const auto& e : fs::directory_iterator(fs::temp_directory_path())) {
            REQUIRE(e.path().filename().string().rfind("azahar-mod-", 0) != 0);
        }
    }
    // AzaharFrame integ3: a folder stored read-only (as some Windows-made archives have them) once
    // left the temporary folder behind and made an unpacked pack impossible to delete.
    SECTION("a read-only folder in the archive leaves nothing behind") {
        const auto ours = [] {
            std::set<std::string> names;
            for (const auto& e : fs::directory_iterator(fs::temp_directory_path())) {
                const std::string n = e.path().filename().string();
                if (n.rfind("azahar-mod-", 0) == 0) {
                    names.insert(n);
                }
            }
            return names;
        };
        fs::create_directories(dir + "ro/locked");
        std::ofstream(dir + "ro/locked/a.bin", std::ios::binary) << "a";
        fs::permissions(dir + "ro/locked", fs::perms::owner_read | fs::perms::owner_exec,
                        fs::perm_options::replace);
        const bool made = make("bsdtar -czf ro.tgz -C ro ."); // tar keeps the mode (7z does not)
        fs::permissions(dir + "ro/locked", fs::perms::owner_all, fs::perm_options::replace);
        REQUIRE(made);
        const auto before = ours();
        const auto r = ExtractWithBsdtar(Read(dir + "ro.tgz"), ArchiveKind::SevenZip);
        INFO(r.error);
        REQUIRE(r.error.empty());
        REQUIRE(r.files.size() == 1);
        CHECK(r.files[0].path == "locked/a.bin");
        CHECK(ours() == before); // its temporary folder is gone (other runs' are left alone)
        const std::string out = dir + "ro-out";
        REQUIRE(ExtractFileToDir(dir + "ro.tgz", ArchiveKind::SevenZip, out, 1 << 20, 60).empty());
        std::error_code ec;
        fs::remove_all(out, ec);
        CHECK_FALSE(ec);
        CHECK_FALSE(fs::exists(out));
    }
    SECTION("zip-slip and absolute paths are refused before anything is written") {
#ifdef _WIN32 // AzaharVR: Windows' tar.exe has no -s to make the test archive
        SKIP("POSIX tools only");
#endif
        std::ofstream(dir + "a") << "evil";
        REQUIRE(make("bsdtar -cf slip.7z --format 7zip -s '|^a|../evil|' a"));
        const auto r = ExtractWithBsdtar(Read(dir + "slip.7z"), ArchiveKind::SevenZip);
        REQUIRE(r.files.empty());
        REQUIRE(r.error == "The archive holds an unsafe file path");
        REQUIRE_FALSE(fs::exists(fs::temp_directory_path() / "evil"));
        REQUIRE(make("bsdtar -cP -f abs.tar --format ustar " + dir + "a"));
        const auto r2 = ExtractWithBsdtar(Read(dir + "abs.tar"), ArchiveKind::Unknown);
        REQUIRE(r2.files.empty());
        REQUIRE(r2.error == "The archive holds an unsafe file path");
    }
    SECTION("links are refused") {
#ifdef _WIN32 // AzaharVR: no /etc/passwd or ln -s to make the test archive
        SKIP("POSIX tools only");
#endif
        REQUIRE(make("ln -s /etc/passwd link && bsdtar -cf l.tar --format ustar link"));
        const auto r = ExtractWithBsdtar(Read(dir + "l.tar"), ArchiveKind::Unknown);
        REQUIRE(r.files.empty());
        REQUIRE(r.error == "The archive holds links or special files");
    }
    SECTION("the size cap and garbage") {
        std::ofstream(dir + "big") << std::string(5000, 'z');
        REQUIRE(make("bsdtar -cf big.7z --format 7zip big"));
        REQUIRE(ExtractWithBsdtar(Read(dir + "big.7z"), ArchiveKind::SevenZip, 1000).error == "The archive is too large");
        const auto g = ExtractWithBsdtar("7z\xBC\xAF\x27\x1C garbage garbage garbage", ArchiveKind::SevenZip);
        REQUIRE(g.files.empty());
        REQUIRE_FALSE(g.error.empty());
    }
    SECTION("a 7z release installs through the library") {
        fs::create_directories(dir + "s/v100/citra");
        std::ofstream(dir + "s/v100/citra/code.bps", std::ios::binary) << "BPS1 patch";
        std::ofstream(dir + "s/v100/citra/exheader.bin", std::ios::binary) << "exh";
        REQUIRE(make("bsdtar -cf r.7z --format 7zip -C s ."));
        FakeNet net;
        net.Ok("https://api.github.com/repos/c/seven/releases/tags/v1", ReleaseJson("v1", "seven_1.7z", "https://github.com/c/seven/d/seven_1.7z"));
        net.Ok("https://github.com/c/seven/d/seven_1.7z", Read(dir + "r.7z"));
        auto library = MakeLibrary(dir + "lib/", net);
        const auto out = library.Install(kTid, "seven");
        INFO(out.error);
        REQUIRE(out.result == InstallResult::Ok);
        REQUIRE(Tree(dir + "lib/mods/" + kTidText + "/") == V{"code.bps"});
    }
}

TEST_CASE("Mods: catalog parsing", "[mods]") {
    SECTION("the compiled-in catalog") {
        std::vector<std::string> warnings;
        const auto c = ParseCatalog(DefaultCatalogJson(), nullptr, &warnings);
        REQUIRE(c.has_value());
        REQUIRE(warnings.empty());
        const auto* nb = c->Find("stella-glow-usa-no-bloom");
        REQUIRE(nb != nullptr);
        REQUIRE(nb->name == "No Bloom");
        REQUIRE(nb->verified);
        REQUIRE(nb->source.type == Source::Type::OwnerRepoPath);
        REQUIRE(nb->source.repo == "simplysanatori/3ds-game-fixes");
        REQUIRE(nb->ServesTitle(0x0004000000173700ULL));
        const auto* oot = c->Find("ocarina-reframed-single-screen");
        REQUIRE(oot != nullptr);
        REQUIRE_FALSE(oot->verified);
        REQUIRE(oot->title_ids.size() == 5);
        REQUIRE(oot->source.repo == "OTPR26/OOT3DHud");
        const auto* mm = c->Find("mm3d-project-restoration-v100");
        REQUIRE(mm != nullptr);
        REQUIRE(mm->chip == "1.0");
        REQUIRE(mm->Installable() == !FindBsdtar().empty()); // a 7z asset: needs the system's bsdtar
        REQUIRE(nb->Installable());
        REQUIRE(oot->Installable());
    }
    SECTION("verified only for the maintainer's own source") {
        const auto c = ParseCatalog(kCatalog);
        REQUIRE(c.has_value());
        REQUIRE(c->Find("owner-fix")->verified);
        REQUIRE_FALSE(c->Find("reframed")->verified); // says true, source is a community release
    }
    SECTION("bad entries are dropped") {
        std::vector<std::string> warnings;
        const auto c = ParseCatalog(R"({"mods":[
          {"id":"Bad Id","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"}},
          {"id":"ok","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a/b"}},
          {"id":"tid","name":"x","title_ids":["123"],"source":{"type":"owner_repo_path","path":"a"}},
          {"id":"dots","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"../a"}},
          {"id":"repo","name":"x","title_ids":["0004000000033500"],"source":{"type":"github_release","repo":"nope","asset_pattern":"*"}},
          {"id":"kind","name":"x","title_ids":["0004000000033500"],"source":{"type":"gamebanana","path":"a"}},
          {"id":"ok","name":"dup","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"}}
        ]})", nullptr, &warnings);
        REQUIRE(c.has_value());
        REQUIRE(c->mods.size() == 1);
        REQUIRE(c->mods[0].id == "ok");
        REQUIRE(warnings.size() == 6);
    }
    SECTION("not a catalog") {
        std::string error;
        REQUIRE_FALSE(ParseCatalog("nope", &error).has_value());
        REQUIRE_FALSE(error.empty());
        REQUIRE_FALSE(ParseCatalog("[]", &error).has_value());
        REQUIRE_FALSE(ParseCatalog(R"({"mods":5})", &error).has_value());
    }
    SECTION("glob") {
        REQUIRE(GlobMatch("Reframed-*-Mods.zip", "Reframed-2.5.1-Single-Mods.zip"));
        REQUIRE_FALSE(GlobMatch("Reframed-*-Mods.zip", "Reframed-2.5.1-Mods.zip.sig"));
        REQUIRE(GlobMatch("*", "anything"));
        REQUIRE(GlobMatch("a*b*c", "aXXbYYc"));
        REQUIRE_FALSE(GlobMatch("a*b", "a"));
    }
}

TEST_CASE("Mods: archive layouts map to exact paths", "[mods]") {
    const std::string tid = kTidText;
    const std::string other = "0004000000033600";

    SECTION("plain: files at the top") {
        const auto r = MapArchive(Files({{"code.ips", "PATCH"}, {"exheader.bin", "h"}, {"README.txt", "r"},
                                         {"romfs/menu/hud.ctxb", "x"}}), {}, kTid);
        REQUIRE(Paths(r) == V{"code.ips", "exheader.bin", "romfs/menu/hud.ctxb"});
        REQUIRE(r.skipped == 1);
    }
    SECTION("plain in a folder named like the mod") {
        const auto r = MapArchive(Files({{"MyMod/exefs/code.bps", "BPS1"}, {"MyMod/romfs/a.bin", "x"},
                                         {"MyMod/notes.md", "n"}}), {}, kTid);
        REQUIRE(Paths(r) == V{"exefs/code.bps", "romfs/a.bin"});
    }
    SECTION("region subfolders: only the title's own") {
        const std::vector<Rule> rules{{"*/load/mods/{tid}/", ""}};
        const auto files = Files({{"North-America/load/mods/" + tid + "/code.ips", "PATCH"},
                                  {"North-America/load/mods/" + tid + "/romfs/menu/a.ctxb", "a"},
                                  {"Europe/load/mods/" + other + "/code.ips", "PATCH-EU"},
                                  {"Europe/load/mods/" + other + "/exheader.bin", "eu"},
                                  {"LICENSE.txt", "l"}});
        const auto r = MapArchive(files, rules, kTid);
        REQUIRE(Paths(r) == V{"code.ips", "romfs/menu/a.ctxb"});
        REQUIRE(r.files[0].data == "PATCH");
        const auto eu = MapArchive(files, rules, 0x0004000000033600ULL);
        REQUIRE(Paths(eu) == V{"code.ips", "exheader.bin"});
        REQUIRE(eu.files[0].data == "PATCH-EU");
        // the same without rules (detected)
        REQUIRE(Paths(MapArchive(files, {}, kTid)) == V{"code.ips", "romfs/menu/a.ctxb"});
        // lower case title ID in the archive
        std::string lower = tid;
        for (auto& c : lower) c = static_cast<char>(std::tolower(c));
        REQUIRE(MapPath("R/load/mods/" + lower + "/code.ips", rules, kTid) == "code.ips");
    }
    SECTION("Luma layout: luma/titles/<TID>/") {
        const auto files = Files({{"luma/titles/" + tid + "/code.ips", "PATCH"},
                                  {"luma/titles/" + tid + "/exheader.bin", "h"},
                                  {"luma/titles/" + tid + "/romfs/actor/x.zar", "z"},
                                  {"luma/titles/" + other + "/code.ips", "no"}});
        REQUIRE(Paths(MapArchive(files, {}, kTid)) == V{"code.ips", "exheader.bin", "romfs/actor/x.zar"});
        REQUIRE(Paths(MapArchive(files, {{"luma/titles/{tid}/", ""}}, kTid)) ==
                V{"code.ips", "exheader.bin", "romfs/actor/x.zar"});
    }
    SECTION("emulator and 3DS-hardware folders side by side (SSE style)") {
        const std::string base = "Single_3.2.1/USA/";
        const auto files = Files({{base + "Emulator/load/mods/" + tid + "/exefs/code.ips", "PATCH"},
                                  {base + "Emulator/load/mods/" + tid + "/exheader.bin", "h"},
                                  {base + "Emulator/load/mods/" + tid + "/romfs/s.bin", "s"},
                                  {base + "Emulator/load/textures/" + tid + "/tex.png", "t"},
                                  {base + "3DS Hardware/luma/titles/" + tid + "/code.ips", "PATCH-LUMA"}});
        const std::vector<Rule> rules{{"*/*/Emulator/load/mods/{tid}/", ""}};
        REQUIRE(Paths(MapArchive(files, rules, kTid)) == V{"exefs/code.ips", "exheader.bin", "romfs/s.bin"});
    }
    SECTION("exefs + romfs + romfs_ext + exheader") {
        const auto r = MapArchive(Files({{"exefs/code.bin", "c"}, {"exefs/code.ips", "PATCH"}, {"exefs/icon.bin", "i"},
                                         {"exefs/extra.bin", "no"}, {"exheader.bin", "h"},
                                         {"romfs/a/b.bin", "1"}, {"romfs_ext/a/c.bin.ips", "PATCH"},
                                         {"romfs_ext/a/d.bin.stub", ""}, {"stuff/other.txt", "no"}}), {}, kTid);
        REQUIRE(Paths(r) == V{"exefs/code.bin", "exefs/code.ips", "exefs/icon.bin", "exheader.bin", "romfs/a/b.bin",
                              "romfs_ext/a/c.bin.ips", "romfs_ext/a/d.bin.stub"});
        REQUIRE(r.skipped == 2);
    }
    SECTION("rules: versions folder, rename, folder prefix") {
        const std::vector<Rule> rules{{"v100/citra/code.bps", "code.bps"},
                                      {"v100/citra/exheader.bin", "exheader.bin"},
                                      {"extras/", "romfs_ext/"},
                                      {"readme.txt", "exefs/"}};
        const auto r = MapArchive(Files({{"v100/citra/code.bps", "BPS1"}, {"v100/citra/code.ips", "PATCH"},
                                         {"v100/citra/exheader.bin", "h"}, {"v110/citra/code.bps", "other"},
                                         {"extras/m/x.bin.ips", "p"}, {"readme.txt", "r"}}), rules, kTid);
        // readme.txt maps to exefs/readme.txt, which the loader never reads: dropped
        REQUIRE(Paths(r) == V{"code.bps", "exheader.bin", "romfs_ext/m/x.bin.ips"});
    }
    SECTION("nothing escapes the mods folder") {
        REQUIRE(MapPath("../code.ips", {}, kTid).empty());
        REQUIRE(MapPath("a/../../code.ips", {{"a/", ""}}, kTid).empty());
        REQUIRE(MapPath("x/y", {{"x/", "../"}}, kTid).empty());
        REQUIRE_FALSE(IsModPath("../code.ips"));
        REQUIRE_FALSE(IsModPath("/code.ips"));
        REQUIRE_FALSE(IsModPath("romfs"));
        REQUIRE_FALSE(IsModPath("romfs//a"));
        REQUIRE_FALSE(IsModPath("exefs/sub/code.ips"));
        REQUIRE(IsModPath("romfs/a b/c.bin"));
    }
    SECTION("conflict keys") {
        REQUIRE(ConflictKey("code.ips") == ConflictKey("exefs/code.bps"));
        REQUIRE(ConflictKey("code.bps") == ConflictKey("code.ips"));
        REQUIRE(ConflictKey("code.bin") == ConflictKey("exefs/code.bin"));
        REQUIRE(ConflictKey("code.bin") != ConflictKey("code.ips"));
        REQUIRE(ConflictKey("romfs/a/b.bin") == ConflictKey("romfs_ext/a/b.bin.ips"));
        REQUIRE(ConflictKey("romfs/a/b.bin") == ConflictKey("romfs_ext/a/b.bin.stub"));
        REQUIRE(ConflictKey("romfs/a/b.bin") != ConflictKey("romfs/a/c.bin"));
        REQUIRE(ConflictKey("exheader.bin") == "exheader.bin");
    }
}

TEST_CASE("Mods: install, manifest, conflicts, replace, remove", "[mods]") {
    const std::string dir = TempDir("lib");
    const std::string mods = dir + "mods/" + kTidText + "/";
    const std::string lib = dir + "mod-library/" + kTidText + "/";
    FakeNet net;
    auto library = MakeLibrary(dir, net);

    const std::string reframed_zip = MakeZip({{"README.txt", "r"},
                                              {"North-America/load/mods/0004000000033500/code.ips", "PATCH-REF"},
                                              {"North-America/load/mods/0004000000033500/exheader.bin", "hdr"},
                                              {"North-America/load/mods/0004000000033500/romfs/menu/a.ctxb", "ctxb"},
                                              {"Europe/load/mods/0004000000033600/code.ips", "PATCH-EU"}});
    net.Ok("https://api.github.com/repos/a/reframed/releases/latest",
           ReleaseJson("v2.5.1", "Reframed-2.5.1-Mods.zip", "https://github.com/a/reframed/releases/download/v2.5.1/Reframed-2.5.1-Mods.zip"));
    net.Redirect("https://github.com/a/reframed/releases/download/v2.5.1/Reframed-2.5.1-Mods.zip",
                 "https://release-assets.githubusercontent.com/abc/Reframed.zip?sig=1");
    net.Ok("https://release-assets.githubusercontent.com/abc/Reframed.zip?sig=1", reframed_zip);
    net.Ok("https://raw.githubusercontent.com/simplysanatori/3ds-game-fixes/main/games/g/patch/0004000000033500/code.ips",
           "PATCH-OWNER");

    SECTION("release install: exact files, manifest, redirect to GitHub's asset host") {
        const auto out = library.Install(kTid, "reframed");
        REQUIRE(out.result == InstallResult::Ok);
        REQUIRE(Tree(mods) == V{"code.ips", "exheader.bin", "romfs/menu/a.ctxb"});
        REQUIRE(Read(mods + "code.ips") == "PATCH-REF");
        REQUIRE(Read(mods + "romfs/menu/a.ctxb") == "ctxb");
        REQUIRE(Tree(lib) == V{"reframed/files/code.ips", "reframed/files/exheader.bin",
                               "reframed/files/romfs/menu/a.ctxb", "reframed/manifest.json"});
        const std::string manifest = Read(lib + "reframed/manifest.json");
        for (const char* line : {"\"id\": \"reframed\"", "\"name\": \"Reframed\"", "\"version\": \"v2.5.1\"",
                                 "\"source\": \"github.com/a/reframed\"", "\"verified\": false",
                                 "\"active\": true", "\"code.ips\"", "\"exheader.bin\"",
                                 "\"romfs/menu/a.ctxb\""}) {
            INFO(line);
            REQUIRE(manifest.find(line) != std::string::npos);
        }
        // manifest round trip through ListLoaded
        const auto loaded = library.ListLoaded(kTid);
        REQUIRE(loaded.size() == 1);
        REQUIRE(loaded[0].id == "reframed");
        REQUIRE(loaded[0].version == "v2.5.1");
        REQUIRE(loaded[0].managed);
        REQUIRE(loaded[0].state == ModState::Active);
        REQUIRE(loaded[0].files == V{"code.ips", "exheader.bin", "romfs/menu/a.ctxb"});
        // a second install does nothing, no new requests
        const auto requests = net.log.size();
        REQUIRE(library.Install(kTid, "reframed").result == InstallResult::AlreadyInstalled);
        REQUIRE(net.log.size() == requests);
        // the European title gets its own files
        REQUIRE(library.Install(0x0004000000033600ULL, "reframed").result == InstallResult::Ok);
        REQUIRE(Tree(dir + "mods/0004000000033600/") == V{"code.ips"});
        REQUIRE(Read(dir + "mods/0004000000033600/code.ips") == "PATCH-EU");
        // Remove: gone from the mods folder and the library
        REQUIRE(library.Remove(kTid, "reframed").ok);
        REQUIRE(Tree(mods).empty());
        REQUIRE(Tree(lib).empty());
        REQUIRE(library.ListLoaded(kTid).empty());
        REQUIRE(Read(dir + "mods/0004000000033600/code.ips") == "PATCH-EU"); // the other title untouched
        REQUIRE_FALSE(library.Remove(kTid, "reframed").ok);
    }
    SECTION("redirect to a host that is not GitHub's is refused") {
        net.Redirect("https://github.com/a/reframed/releases/download/v2.5.1/Reframed-2.5.1-Mods.zip",
                     "https://evil.example.com/Reframed.zip");
        const auto out = library.Install(kTid, "reframed");
        REQUIRE(out.result == InstallResult::Error);
        REQUIRE(Tree(mods).empty());
        for (const auto& r : net.log) {
            REQUIRE(r.find("evil.example.com") == std::string::npos);
        }
        REQUIRE(library.GetState().phase == State::Phase::Failed);
        // plain http is refused as well
        net.Redirect("https://github.com/a/reframed/releases/download/v2.5.1/Reframed-2.5.1-Mods.zip",
                     "http://github.com/x.zip");
        REQUIRE(library.Install(kTid, "reframed").result == InstallResult::Error);
    }
    SECTION("the owner's fix: one file, verified") {
        REQUIRE(library.Install(kTid, "owner-fix").result == InstallResult::Ok);
        REQUIRE(Tree(mods) == V{"code.ips"});
        const auto loaded = library.ListLoaded(kTid);
        REQUIRE(loaded.size() == 1);
        REQUIRE(loaded[0].verified);
        REQUIRE(loaded[0].name == "No Bloom");
        REQUIRE(loaded[0].source == "github.com/simplysanatori/3ds-game-fixes");
        const auto available = library.ListAvailable(kTid);
        REQUIRE(available.size() == 4); // owner-fix, reframed, hdhud, seven
        // AzaharFrame fixd: the verified fix first; AzaharFrame compat: no download counts in
        // this catalog: the rest by name
        REQUIRE(available[0].id == "owner-fix");
        REQUIRE(available[1].id == "hdhud");
        const auto fix = std::find_if(available.begin(), available.end(),
                                      [](const AvailableMod& a) { return a.id == "owner-fix"; });
        REQUIRE(fix != available.end());
        REQUIRE(fix->active);
        REQUIRE(fix->verified);
    }
    SECTION("a file that is not an IPS patch is refused") {
        net.Ok("https://raw.githubusercontent.com/simplysanatori/3ds-game-fixes/main/games/g/patch/0004000000033500/code.ips", "<html>");
        REQUIRE(library.Install(kTid, "owner-fix").result == InstallResult::Error);
        REQUIRE(Tree(mods).empty());
        REQUIRE(Tree(lib).empty());
    }
    SECTION("conflict, replace, keep in library, reactivate, remove") {
        REQUIRE(library.Install(kTid, "owner-fix").result == InstallResult::Ok);
        // reframed also has a code.ips: Install says so and changes nothing in the mods folder
        auto out = library.Install(kTid, "reframed");
        REQUIRE(out.result == InstallResult::Conflict);
        REQUIRE(out.conflict_id == "owner-fix");
        REQUIRE(out.conflict_name == "No Bloom");
        REQUIRE(out.conflict_path == "code.ips");
        REQUIRE_FALSE(out.conflict_unmanaged);
        REQUIRE(Tree(mods) == V{"code.ips"});
        REQUIRE(Read(mods + "code.ips") == "PATCH-OWNER");
        // reframed was downloaded and is in the library, not active
        auto loaded = library.ListLoaded(kTid);
        REQUIRE(loaded.size() == 2);
        REQUIRE(loaded[0].id == "owner-fix");
        REQUIRE(loaded[1].id == "reframed");
        REQUIRE(loaded[1].state == ModState::Inactive);
        for (const auto& a : library.ListAvailable(kTid)) {
            REQUIRE(a.in_library == (a.id == "reframed"));
        }
        // replace: the owner's fix is swapped out, stays in the library
        const auto requests = net.log.size();
        out = library.Install(kTid, "reframed", true);
        REQUIRE(out.result == InstallResult::Ok);
        REQUIRE(net.log.size() == requests); // no second download
        REQUIRE(Tree(mods) == V{"code.ips", "exheader.bin", "romfs/menu/a.ctxb"});
        REQUIRE(Read(mods + "code.ips") == "PATCH-REF");
        loaded = library.ListLoaded(kTid);
        REQUIRE(loaded.size() == 2);
        REQUIRE(loaded[0].id == "reframed");
        REQUIRE(loaded[0].state == ModState::Active);
        REQUIRE(loaded[1].id == "owner-fix");
        REQUIRE(loaded[1].state == ModState::Inactive);
        REQUIRE(Tree(lib + "owner-fix/") == V{"files/code.ips", "manifest.json"});
        // remove the active one: the mods folder is empty, the replaced one is still in the library
        REQUIRE(library.Remove(kTid, "reframed").ok);
        REQUIRE(Tree(mods).empty());
        REQUIRE(library.ListLoaded(kTid).size() == 1);
        // reactivate from the library without the network
        const auto before = net.log.size();
        REQUIRE(library.Install(kTid, "owner-fix").result == InstallResult::Ok);
        REQUIRE(net.log.size() == before);
        REQUIRE(Read(mods + "code.ips") == "PATCH-OWNER");
        // Deactivate keeps it in the library
        REQUIRE(library.Deactivate(kTid, "owner-fix").ok);
        REQUIRE(Tree(mods).empty());
        REQUIRE(library.ListLoaded(kTid)[0].state == ModState::Inactive);
    }
    SECTION("a romfs file and a romfs_ext patch of it conflict") {
        // hdhud ships romfs_ext/menu/a.ctxb.ips; reframed ships romfs/menu/a.ctxb
        net.Ok("https://api.github.com/repos/b/hud/git/trees/main?recursive=1",
               R"({"truncated":false,"tree":[{"path":"dist/romfs_ext/menu/a.ctxb.ips","type":"blob"},
                  {"path":"dist/readme.txt","type":"blob"},{"path":"src/x.cpp","type":"blob"},{"path":"dist","type":"tree"}]})");
        net.Ok("https://raw.githubusercontent.com/b/hud/main/dist/romfs_ext/menu/a.ctxb.ips", "PATCH-HUD");
        net.Ok("https://raw.githubusercontent.com/b/hud/main/dist/readme.txt", "readme");
        REQUIRE(library.Install(kTid, "reframed").result == InstallResult::Ok);
        const auto out = library.Install(kTid, "hdhud");
        REQUIRE(out.result == InstallResult::Conflict);
        REQUIRE(out.conflict_id == "reframed");
        REQUIRE(out.conflict_path == "romfs/menu/a.ctxb");
        REQUIRE(Tree(mods) == V{"code.ips", "exheader.bin", "romfs/menu/a.ctxb"});
        // alone it installs fine (a folder source, names relative to it)
        REQUIRE(library.Remove(kTid, "reframed").ok);
        REQUIRE(library.Install(kTid, "hdhud").result == InstallResult::Ok);
        REQUIRE(Tree(mods) == V{"romfs_ext/menu/a.ctxb.ips"});
    }
    SECTION("unmanaged files: listed by name, never replaced, removed only on request") {
        Write(mods + "code.ips", "PATCH-MINE");
        Write(mods + "exheader.bin", "mine");
        Write(mods + "romfs/a/b.bin", "x");
        Write(mods + "romfs/a/c.bin", "y");
        Write(mods + "exefs/code.bin", "z");
        Write(mods + "My Folder/notes.txt", "n");
        auto loaded = library.ListLoaded(kTid);
        std::vector<std::string> names;
        for (const auto& m : loaded) {
            REQUIRE_FALSE(m.managed);
            REQUIRE(m.state == ModState::Active);
            REQUIRE(m.id == std::string(kUnmanagedPrefix) + m.name);
            names.push_back(m.name);
        }
        REQUIRE(names == V{"My Folder", "code.ips", "exefs/code.bin", "exheader.bin", "romfs"});
        // an install that needs the same code patch is a conflict with the unmanaged file, replace or not
        for (const bool replace : {false, true}) {
            const auto out = library.Install(kTid, "owner-fix", replace);
            REQUIRE(out.result == InstallResult::Conflict);
            REQUIRE(out.conflict_unmanaged);
            REQUIRE(out.conflict_id == "unmanaged:code.ips");
            REQUIRE(Read(mods + "code.ips") == "PATCH-MINE");
        }
        // remove the others by id: only that item goes
        REQUIRE(library.Remove(kTid, "unmanaged:romfs").ok);
        REQUIRE(Tree(mods) == V{"My Folder/notes.txt", "code.ips", "exefs/code.bin", "exheader.bin"});
        REQUIRE(library.Remove(kTid, "unmanaged:code.ips").ok);
        REQUIRE_FALSE(library.Remove(kTid, "unmanaged:nothing").ok);
        // now the install goes through and leaves the rest alone
        REQUIRE(library.Install(kTid, "owner-fix").result == InstallResult::Ok);
        REQUIRE(Tree(mods) == V{"My Folder/notes.txt", "code.ips", "exefs/code.bin", "exheader.bin"});
        // removing the managed mod leaves the unmanaged files
        REQUIRE(library.Remove(kTid, "owner-fix").ok);
        REQUIRE(Tree(mods) == V{"My Folder/notes.txt", "exefs/code.bin", "exheader.bin"});
        REQUIRE(Read(mods + "exheader.bin") == "mine");
    }
    SECTION("an earlier version's fix (code.ips + marker) is listed as ours and upgraded in place") {
        Write(mods + "code.ips", "PATCH-OLD");
        Write(mods + "code.ips.developer", "installed by the Developer source\n");
        auto loaded = library.ListLoaded(kTid);
        REQUIRE(loaded.size() == 1);
        REQUIRE(loaded[0].id == kLegacyFixId);
        REQUIRE(loaded[0].name == "No Bloom");
        REQUIRE(loaded[0].verified);
        REQUIRE(library.Install(kTid, "owner-fix").result == InstallResult::Ok);
        REQUIRE(Tree(mods) == V{"code.ips"});
        REQUIRE(Read(mods + "code.ips") == "PATCH-OWNER");
        REQUIRE(library.ListLoaded(kTid)[0].id == "owner-fix");
        // another mod over the legacy fix needs replace
        REQUIRE(library.Remove(kTid, "owner-fix").ok);
        Write(mods + "code.ips", "PATCH-OLD");
        Write(mods + "code.ips.developer", "x");
        REQUIRE(library.Install(kTid, "reframed").result == InstallResult::Conflict);
        REQUIRE(library.Install(kTid, "reframed", true).result == InstallResult::Ok);
        REQUIRE_FALSE(fs::exists(mods + "code.ips.developer"));
        REQUIRE(Read(mods + "code.ips") == "PATCH-REF");
        // removing the legacy fix directly
        REQUIRE(library.Remove(kTid, "reframed").ok);
        Write(mods + "code.ips", "PATCH-OLD");
        Write(mods + "code.ips.developer", "x");
        REQUIRE(library.Remove(kTid, kLegacyFixId).ok);
        REQUIRE(Tree(mods).empty());
    }
    SECTION("7z, wrong title, unknown id") {
        const auto out = library.Install(kTid, "seven");
        if (FindBsdtar().empty()) { // no tool: refused before any request
            REQUIRE(out.result == InstallResult::NotAvailable);
            REQUIRE(net.log.empty());
        } else { // the tool is there: it tries, and the fake network has nothing
            REQUIRE(out.result == InstallResult::Error);
        }
        REQUIRE(library.Install(0x0004000000111111ULL, "reframed").result == InstallResult::NotAvailable);
        REQUIRE(library.Install(kTid, "nope").result == InstallResult::NotAvailable);
        // an asset that turns out to be 7z, or a damaged zip
        net.Ok("https://release-assets.githubusercontent.com/abc/Reframed.zip?sig=1", std::string("7z\xBC\xAF\x27\x1C\0\x04", 8));
        auto o = library.Install(kTid, "reframed");
        REQUIRE(o.result == InstallResult::Error);
        REQUIRE((o.error == "The archive is damaged or not readable" || o.error == "7z needs bsdtar, which wasn't found"));
        net.Ok("https://release-assets.githubusercontent.com/abc/Reframed.zip?sig=1", MakeZip({{"a", "b"}}, true));
        REQUIRE(library.Install(kTid, "reframed").result == InstallResult::Error);
        // an archive with nothing that fits
        net.Ok("https://release-assets.githubusercontent.com/abc/Reframed.zip?sig=1", MakeZip({{"readme.txt", "b"}}));
        o = library.Install(kTid, "reframed");
        REQUIRE(o.result == InstallResult::Error);
        REQUIRE(Tree(mods).empty());
        REQUIRE(Tree(lib).empty());
    }
    SECTION("a damaged manifest is ignored, never followed outside the mods folder") {
        Write(lib + "evil/manifest.json",
              R"({"id":"evil","name":"Evil","active":true,"files":["../../outside.txt"]})");
        Write(dir + "outside.txt", "keep");
        REQUIRE(library.ListLoaded(kTid).empty());
        REQUIRE_FALSE(library.Remove(kTid, "evil").ok);
        REQUIRE(Read(dir + "outside.txt") == "keep");
    }
}

TEST_CASE("Mods: catalog refresh", "[mods]") {
    FakeNet net;
    const std::string dir = TempDir("refresh");
    auto library = MakeLibrary(dir, net);
    REQUIRE(library.GetCatalog().mods.size() == 4);
    // not reachable: keeps the catalog
    std::string error;
    REQUIRE_FALSE(library.RefreshCatalog(&error));
    REQUIRE(library.GetCatalog().mods.size() == 4);
    // garbage: keeps the catalog
    net.Ok("https://raw.githubusercontent.com/simplysanatori/3ds-game-fixes/main/catalog/mods.json", "<html>");
    REQUIRE_FALSE(library.RefreshCatalog(&error));
    REQUIRE(library.GetCatalog().mods.size() == 4);
    // good
    net.Ok("https://raw.githubusercontent.com/simplysanatori/3ds-game-fixes/main/catalog/mods.json",
           DefaultCatalogJson());
    REQUIRE(library.RefreshCatalog(&error));
    REQUIRE(library.GetCatalog().Find("stella-glow-usa-no-bloom") != nullptr);
    const auto requests = net.log.size();
    library.RefreshCatalogOnce(); // once per run: one request, then nothing
    library.RefreshCatalogOnce();
    REQUIRE(net.log.size() == requests + 1);
}

// The real thing: the owner's "No Bloom" through the catalog, GitHub and a temporary load folder.
TEST_CASE("Mods: real install of No Bloom", "[.network]") {
    const std::string dir = TempDir("real");
    Library library(dir); // the compiled-in catalog, the real transport
    std::string error;
    // catalog/mods.json from the repository when it is there, else the compiled-in copy
    INFO("refresh: " << (library.RefreshCatalog(&error) ? "repository" : error));
    constexpr u64 tid = 0x0004000000173700ULL;
    const std::string mods = dir + "mods/0004000000173700/";
    const auto available = library.ListAvailable(tid);
    REQUIRE(available.size() == 1);
    REQUIRE(available[0].name == "No Bloom");
    REQUIRE(available[0].verified);
    const auto out = library.Install(tid, available[0].id);
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    REQUIRE(Tree(mods) == V{"code.ips"});
    const std::string ips = Read(mods + "code.ips");
    REQUIRE(ips.size() > 8);
    REQUIRE(ips.substr(0, 5) == "PATCH");
    const auto loaded = library.ListLoaded(tid);
    REQUIRE(loaded.size() == 1);
    REQUIRE(loaded[0].verified);
    REQUIRE(library.Install(tid, available[0].id).result == InstallResult::AlreadyInstalled);
    REQUIRE(library.Remove(tid, available[0].id).ok);
    REQUIRE(Tree(dir).empty());
}

// Real release zip (2.9 MB, deflate) of Ocarina ReFramed through the compiled-in catalog.
TEST_CASE("Mods: real install of Ocarina ReFramed", "[.network]") {
    const std::string dir = TempDir("real_oot");
    Library library(dir);
    const std::string mods = dir + "mods/" + kTidText + "/";
    const auto out = library.Install(kTid, "ocarina-reframed-single-screen");
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    const auto tree = Tree(mods);
    REQUIRE(std::find(tree.begin(), tree.end(), "code.ips") != tree.end());
    REQUIRE(std::find(tree.begin(), tree.end(), "exheader.bin") != tree.end());
    REQUIRE(std::find(tree.begin(), tree.end(), "romfs/menu/01_US_ENGLISH/hud_all00.ctxb") != tree.end());
    for (const auto& f : tree) { // nothing from other regions or the licence files
        REQUIRE((f == "code.ips" || f == "exheader.bin" || f.rfind("romfs/", 0) == 0));
    }
    REQUIRE(Read(mods + "code.ips").substr(0, 5) == "PATCH");
    REQUIRE(library.Remove(kTid, "ocarina-reframed-single-screen").ok);
    REQUIRE(Tree(dir).empty());
}

// AzaharFrame modcat: the owner's GameBanana pick, end to end through the catalog, GameBanana's API,
// its download hosts, then ReFramed from GitHub (conflict and replace), and the dates.
TEST_CASE("Mods: real install of Single Screen Experience", "[.network]") {
    const std::string dir = TempDir("real_gb");
    Library library(dir);
    const std::string mods = dir + "mods/" + kTidText + "/";
    library.RefreshDates(kTid);
    const auto available = library.ListAvailable(kTid);
    const auto it = std::find_if(available.begin(), available.end(),
                                 [](const auto& a) { return a.id == kGbOot; });
    REQUIRE(it != available.end());
    REQUIRE(it->verified);
    INFO("updated: " << it->updated);
    REQUIRE(it->updated.size() == 10);
    const auto out = library.Install(kTid, kGbOot);
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    const auto tree = Tree(mods);
    REQUIRE(std::find(tree.begin(), tree.end(), "exefs/code.ips") != tree.end());
    REQUIRE(std::find(tree.begin(), tree.end(), "exheader.bin") != tree.end());
    REQUIRE(std::find(tree.begin(), tree.end(), "romfs/stage_grid.bin") != tree.end());
    for (const auto& f : tree) { // no other region, no textures, no 3DS hardware files
        REQUIRE((f == "exheader.bin" || f.rfind("exefs/", 0) == 0 || f.rfind("romfs/", 0) == 0));
    }
    REQUIRE(Read(mods + "exefs/code.ips").substr(0, 5) == "PATCH");
    const auto loaded = library.ListLoaded(kTid);
    REQUIRE(loaded.size() == 1);
    REQUIRE(loaded[0].verified);
    REQUIRE(loaded[0].version == "3.2.2");
    // Ocarina ReFramed (single screen) conflicts, and Replace swaps them
    const auto conflict = library.Install(kTid, "ocarina-reframed-single-screen");
    REQUIRE(conflict.result == InstallResult::Conflict);
    REQUIRE(conflict.conflict_id == kGbOot);
    REQUIRE(library.Install(kTid, "ocarina-reframed-single-screen", true).result == InstallResult::Ok);
    REQUIRE(Read(mods + "code.ips").substr(0, 5) == "PATCH");
    REQUIRE(library.Remove(kTid, "ocarina-reframed-single-screen").ok);
    REQUIRE(library.Remove(kTid, kGbOot).ok);
    REQUIRE(Tree(dir + "mods/").empty());
}

// AzaharFrame modcat2: new catalog entries through the real code: GameBanana's API and hosts, the
// archive (a zip; the 7z with UTF-16 names of Unofficial Gay Fates) and the layout rules (Awakening
// EU: m/E to m/U). Hidden: "[.network]". Prints each tree.
TEST_CASE("Mods: real install of new GameBanana entries", "[.network]") {
    const auto catalog = DefaultCatalog();
    for (const char* id : {"dq8-guest-party-name-fix", "awakening-unofficial-gay-awakening-eu",
                           "fates-unofficial-gay-fates"}) {
        INFO(id);
        const auto* e = catalog.Find(id);
        REQUIRE(e != nullptr);
        if (!e->Installable()) {
            WARN(id << ": needs bsdtar");
            continue;
        }
        const u64 tid = e->title_ids[0];
        const std::string dir = TempDir("real_new");
        fs::remove_all(dir);
        Library library(dir);
        const auto out = library.Install(tid, id);
        INFO(out.error);
        REQUIRE(out.result == InstallResult::Ok);
        const std::string mods = dir + "mods/" + TitleIdText(tid) + "/";
        const auto tree = Tree(mods);
        REQUIRE_FALSE(tree.empty());
        for (const auto& f : tree) {
            REQUIRE(IsModPath(f));
            CAPTURE(f);
            REQUIRE(f.find('\xEF') == std::string::npos); // no mangled names
        }
        std::string listing;
        for (const auto& f : tree) {
            listing += f + "\n";
        }
        WARN(id << " (" << TitleIdText(tid) << "):\n" << listing);
        REQUIRE(library.Remove(tid, id).ok);
        REQUIRE(Tree(dir + "mods/").empty());
    }
}

// Project Restoration is a 7z (needs the system's bsdtar): v1.5.9 for the USA Majora's Mask 3D.
TEST_CASE("Mods: real install of Project Restoration", "[.network]") {
    REQUIRE_FALSE(FindBsdtar().empty());
    const std::string dir = TempDir("real_pr");
    Library library(dir);
    constexpr u64 tid = 0x0004000000125500ULL;
    const std::string mods = dir + "mods/0004000000125500/";
    const auto available = library.ListAvailable(tid);
    const auto it = std::find_if(available.begin(), available.end(),
                                 [](const auto& a) { return a.id == "mm3d-project-restoration-v100"; });
    REQUIRE(it != available.end());
    REQUIRE(it->installable);
    const auto out = library.Install(tid, "mm3d-project-restoration-v100");
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    REQUIRE(Tree(mods) == V{"code.bps", "exheader.bin"});
    REQUIRE(Read(mods + "code.bps").substr(0, 4) == "BPS1");
    REQUIRE(library.Remove(tid, "mm3d-project-restoration-v100").ok);
    REQUIRE(Tree(dir).empty());
}

// ---------------------------------------------------------------------------------------------
// AzaharFrame modcat: GameBanana mods, version chips, dates

namespace {


// What GameBanana's ProfilePage answers (the fields the installer reads).
std::string GbProfile(const std::string& files_json, const std::string& extra = "") {
    return "{\"_sName\":\"OoT3D: Single Screen Experience\",\"_sVersion\":\"3.2.2\","
           "\"_tsDateUpdated\":1794038618,\"_tsDateAdded\":1784557623" + extra +
           ",\"_aFiles\":[" + files_json + "]}";
}

std::string GbFile(int id, const std::string& name, std::size_t size, long long added,
                   const std::string& av = "clean", bool archived = false) {
    return "{\"_idRow\":" + std::to_string(id) + ",\"_sFile\":\"" + name + "\",\"_nFilesize\":" +
           std::to_string(size) + ",\"_tsDateAdded\":" + std::to_string(added) +
           ",\"_sDownloadUrl\":\"https://gamebanana.com/dl/" + std::to_string(id) +
           "\",\"_sAvResult\":\"" + av + "\",\"_bIsArchived\":" + (archived ? "true" : "false") +
           ",\"_sVersion\":\"3.2." + std::to_string(id % 10) + "\"}";
}

// The layout of the real archive: <root>/<REGION>/Emulator/load/mods/<TID>/ and 3DS Hardware/luma.
std::string SingleScreenZip() {
    return MakeZip({{"SingleScreen_3.2.2/USA/Emulator/load/mods/0004000000033500/exefs/code.ips", "PATCH-SS-US"},
                    {"SingleScreen_3.2.2/USA/Emulator/load/mods/0004000000033500/exheader.bin", "hdr-us"},
                    {"SingleScreen_3.2.2/USA/Emulator/load/mods/0004000000033500/romfs/menu/custom_ui01.ctxb", "ui"},
                    {"SingleScreen_3.2.2/USA/Emulator/load/textures/0004000000033500/UI/t.png", "png"},
                    {"SingleScreen_3.2.2/USA/3DS Hardware/luma/titles/0004000000033500/exefs/code.ips", "PATCH-HW"},
                    {"SingleScreen_3.2.2/EUR/Emulator/load/mods/0004000000033600/exefs/code.ips", "PATCH-SS-EU"},
                    {"SingleScreen_3.2.2/JPN/Emulator/load/mods/0004000000033400/exefs/code.ips", "PATCH-SS-JP"}});
}

} // namespace

TEST_CASE("Mods: GameBanana mod in the compiled-in catalog", "[mods]") {
    const auto c = DefaultCatalog();
    const auto* gb = c.Find(kGbOot);
    REQUIRE(gb != nullptr);
    REQUIRE(gb->verified); // the owner's pick, honoured for a GameBanana source
    REQUIRE(gb->source.type == Source::Type::Gamebanana);
    REQUIRE(gb->source.gb_mod == 695893);
    REQUIRE(gb->author == "M-1");
    REQUIRE(gb->author_url == "https://gamebanana.com/members/1544353");
    REQUIRE(gb->title_ids.size() == 3);
    const auto* re = c.Find("ocarina-reframed-single-screen");
    REQUIRE(re != nullptr);
    REQUIRE_FALSE(re->verified); // stays, unverified
    // listed for the game (AzaharFrame compat: by downloads, then name, not verified first)
    FakeNet net;
    Library library(TempDir("gbcat"), c, net.Get());
    const auto list = library.ListAvailable(kTid);
    REQUIRE(list.size() >= 3);
    const auto it = std::find_if(list.begin(), list.end(),
                                 [](const AvailableMod& a) { return a.id == kGbOot; });
    REQUIRE(it != list.end());
    REQUIRE(it->verified);
    REQUIRE(it->author_url == "https://gamebanana.com/members/1544353");
}

TEST_CASE("Mods: GameBanana install", "[mods]") {
    const std::string dir = TempDir("gb");
    const std::string mods = dir + "mods/" + kTidText + "/";
    FakeNet net;
    Library library(dir, DefaultCatalog(), net.Get());
    const std::string zip = SingleScreenZip();
    const std::string files =
        GbFile(1111, "singlescreen_300.zip", 10, 1700000000) + "," +
        GbFile(1879915, "singlescreen_322.zip", zip.size(), 1794037831) + "," +
        GbFile(2222, "singlescreen_999.zip", 10, 1800000000, "infected") + "," +   // not clean
        GbFile(3333, "singlescreen_998.zip", 10, 1800000001, "clean", true) + "," + // archived
        GbFile(4444, "readme.txt", 10, 1800000002);                                  // not the pattern
    net.Ok("https://gamebanana.com/apiv11/Mod/695893/ProfilePage", GbProfile(files));
    net.Redirect("https://gamebanana.com/dl/1879915", "https://files.gamebanana.com/mods/singlescreen_322.zip");
    net.Redirect("https://files.gamebanana.com/mods/singlescreen_322.zip",
                 "https://filecache40.gamebanana.com/mods/singlescreen_322.zip");
    net.Ok("https://filecache40.gamebanana.com/mods/singlescreen_322.zip", zip);

    SECTION("the newest clean file, laid out for the region, textures and hardware files left out") {
        const auto out = library.Install(kTid, kGbOot);
        INFO(out.error);
        REQUIRE(out.result == InstallResult::Ok);
        REQUIRE(Tree(mods) == V{"exefs/code.ips", "exheader.bin", "romfs/menu/custom_ui01.ctxb"});
        REQUIRE(Read(mods + "exefs/code.ips") == "PATCH-SS-US");
        for (const auto& r : net.log) {
            REQUIRE(r.find("/dl/1111") == std::string::npos);
            REQUIRE(r.find("/dl/2222") == std::string::npos);
        }
        const auto loaded = library.ListLoaded(kTid);
        REQUIRE(loaded.size() == 1);
        REQUIRE(loaded[0].version == "3.2.5"); // the file's own version
        REQUIRE(loaded[0].verified);
        REQUIRE(loaded[0].source == "gamebanana.com/mods/695893");
        REQUIRE(loaded[0].author == "M-1");
        REQUIRE(library.Install(0x0004000000033600ULL, kGbOot).result == InstallResult::Ok);
        REQUIRE(Read(dir + "mods/0004000000033600/exefs/code.ips") == "PATCH-SS-EU");
        REQUIRE(library.Remove(kTid, kGbOot).ok);
        REQUIRE(Tree(mods).empty());
    }
    SECTION("conflicts with Ocarina ReFramed, replaces it when asked") {
        net.Ok("https://api.github.com/repos/OTPR26/OOT3DHud/releases/latest",
               ReleaseJson("v9", "Ocarina-ReFramed-9-Single-Screen-Mods.zip",
                           "https://github.com/OTPR26/OOT3DHud/releases/download/v9/r.zip"));
        net.Redirect("https://github.com/OTPR26/OOT3DHud/releases/download/v9/r.zip",
                     "https://release-assets.githubusercontent.com/r.zip");
        net.Ok("https://release-assets.githubusercontent.com/r.zip",
               MakeZip({{"X/load/mods/0004000000033500/code.ips", "PATCH-REFRAMED"},
                        {"X/load/mods/0004000000033500/exheader.bin", "hdr-re"}}));
        REQUIRE(library.Install(kTid, "ocarina-reframed-single-screen").result == InstallResult::Ok);
        auto out = library.Install(kTid, kGbOot);
        REQUIRE(out.result == InstallResult::Conflict);
        REQUIRE(out.conflict_id == "ocarina-reframed-single-screen");
        REQUIRE_FALSE(out.conflict_unmanaged);
        REQUIRE(Read(mods + "code.ips") == "PATCH-REFRAMED"); // nothing changed
        out = library.Install(kTid, kGbOot, true);
        REQUIRE(out.result == InstallResult::Ok);
        REQUIRE(Read(mods + "exefs/code.ips") == "PATCH-SS-US");
        REQUIRE(Tree(mods).size() == 3);
        // and back: ReFramed replaces it
        REQUIRE(library.Install(kTid, "ocarina-reframed-single-screen").result == InstallResult::Conflict);
    }
    SECTION("a download of the wrong size, an unknown host, a missing mod, nothing clean") {
        net.Ok("https://filecache40.gamebanana.com/mods/singlescreen_322.zip", zip + "x");
        auto out = library.Install(kTid, kGbOot);
        REQUIRE(out.result == InstallResult::Error);
        REQUIRE(Tree(mods).empty());

        net.Ok("https://filecache40.gamebanana.com/mods/singlescreen_322.zip", zip);
        net.Redirect("https://files.gamebanana.com/mods/singlescreen_322.zip",
                     "https://filecache40.gamebanana.com.evil.example/mods/singlescreen_322.zip");
        out = library.Install(kTid, kGbOot);
        REQUIRE(out.result == InstallResult::Error);
        net.Redirect("https://files.gamebanana.com/mods/singlescreen_322.zip",
                     "https://filecachex.gamebanana.com/mods/singlescreen_322.zip");
        REQUIRE(library.Install(kTid, kGbOot).result == InstallResult::Error);
        for (const auto& r : net.log) {
            REQUIRE(r.find("evil.example") == std::string::npos);
            REQUIRE(r.find("filecachex") == std::string::npos);
        }

        net.replies.erase("https://gamebanana.com/apiv11/Mod/695893/ProfilePage");
        out = library.Install(kTid, kGbOot);
        REQUIRE(out.result == InstallResult::Error);
        REQUIRE(ShortFailure(out.error) == "Not Found");

        net.Ok("https://gamebanana.com/apiv11/Mod/695893/ProfilePage",
               GbProfile(GbFile(2222, "singlescreen_999.zip", 10, 1800000000, "infected")));
        out = library.Install(kTid, kGbOot);
        REQUIRE(out.result == InstallResult::Error);
        net.Ok("https://gamebanana.com/apiv11/Mod/695893/ProfilePage",
               GbProfile(GbFile(1, "singlescreen_1.zip", 10, 1), ",\"_bIsTrashed\":true"));
        REQUIRE(library.Install(kTid, kGbOot).result == InstallResult::Error);
        REQUIRE(Tree(dir + "mods/").empty());
    }
}

// AzaharFrame integ3: the Mods row's Cancel (Library::Cancel) stops a GitHub or GameBanana install
// before its next request, as it stops a MEGA download; nothing is installed.
TEST_CASE("Mods: Cancel stops a GameBanana install between requests", "[mods]") {
    const std::string dir = TempDir("gbcancel");
    FakeNet net;
    const std::string zip = SingleScreenZip();
    net.Ok("https://gamebanana.com/apiv11/Mod/695893/ProfilePage",
           GbProfile(GbFile(1879915, "singlescreen_322.zip", zip.size(), 1794037831)));
    net.Redirect("https://gamebanana.com/dl/1879915", "https://files.gamebanana.com/mods/singlescreen_322.zip");
    net.Ok("https://files.gamebanana.com/mods/singlescreen_322.zip", zip);
    Library* self = nullptr;
    const Transport inner = net.Get();
    Library library(dir, DefaultCatalog(), [&](const std::string& host, const std::string& path, std::size_t max) {
        if (path.find("ProfilePage") != std::string::npos && self != nullptr) {
            self->Cancel(); // pressed while the mod's page loads
        }
        return inner(host, path, max);
    });
    self = &library;
    const auto out = library.Install(kTid, kGbOot);
    REQUIRE(out.result == InstallResult::Error);
    REQUIRE(out.error == "Cancelled"); // the Mods row goes back to Install, no failure shown
    for (const auto& r : net.log) {
        REQUIRE(r.find("/dl/") == std::string::npos); // the file was never asked for
    }
    REQUIRE(library.ListLoaded(kTid).empty());
    // the next install starts afresh
    self = nullptr;
    REQUIRE(library.Install(kTid, kGbOot).result == InstallResult::Ok);
}

TEST_CASE("Mods: Project Restoration builds are chips, the one for the game comes first", "[mods]") {
    const auto c = DefaultCatalog();
    constexpr u64 tid = 0x0004000000125500ULL;
    FakeNet net;
    Library library(TempDir("chips"), c, net.Get());
    // all three stay listed, in the catalog's order without a game code
    const auto only_pr = [&](std::vector<AvailableMod> all) {
        std::vector<AvailableMod> out;
        for (auto& a : all) {
            if (a.name == "Project Restoration") {
                out.push_back(std::move(a));
            }
        }
        return out;
    };
    auto list = only_pr(library.ListAvailable(tid));
    REQUIRE(list.size() == 3);
    REQUIRE(list[0].id == "mm3d-project-restoration-v100");
    REQUIRE(list[1].id == "mm3d-project-restoration-v110");
    REQUIRE(list[2].id == "mm3d-project-restoration-v101");
    REQUIRE(list[0].chip == "1.0");
    REQUIRE(list[1].chip == "Card 1.1");
    REQUIRE(list[2].chip == "Fallback");
    REQUIRE(list[0].chip_tip == "For the original 1.0 game, or 1.0 with the 1.1 update.");
    REQUIRE(list[1].chip_tip == "For game cards with 1.1 built in.");
    REQUIRE(list[2].chip_tip == "Try this if the first one doesn't work.");
    for (const auto& a : list) {
        REQUIRE_FALSE(a.matches_game);
        REQUIRE(a.name == "Project Restoration");
    }
    // the build whose patch was made for the game's code: marked, first; the others stay
    list = only_pr(library.ListAvailable(tid, 0xffdf1ee8));
    REQUIRE(list.size() == 3);
    REQUIRE(list[0].id == "mm3d-project-restoration-v110");
    REQUIRE(list[0].matches_game);
    REQUIRE_FALSE(list[1].matches_game);
    REQUIRE_FALSE(list[2].matches_game);
    REQUIRE(only_pr(library.ListAvailable(tid, 0xc75021d9))[0].id == "mm3d-project-restoration-v100");
    REQUIRE(only_pr(library.ListAvailable(tid, 0xe972fd45))[0].id == "mm3d-project-restoration-v101");
    list = only_pr(library.ListAvailable(tid, 0x12345678)); // a game none was made for: nothing marked
    REQUIRE(list.size() == 3);
    REQUIRE_FALSE(list[0].matches_game);
    // the CRC32 helper is the BPS one
    REQUIRE(Crc32(reinterpret_cast<const u8*>("123456789"), 9) == 0xCBF43926);
}

TEST_CASE("Mods: the three Project Restoration builds conflict with each other", "[mods]") {
    const std::string dir = TempDir("prconf");
    constexpr u64 tid = 0x0004000000125500ULL;
    FakeNet net;
    Library library(dir, DefaultCatalog(), net.Get());
    REQUIRE(library.GetCatalog().Find("mm3d-project-restoration-v110")->rules.size() == 2);
    // a stand-in for the 7z (the catalog asks for *.7z): a catalog of the same shape with a zip
    const auto catalog = ParseCatalog(R"({"mods":[
     {"id":"a","name":"Project Restoration","title_ids":["0004000000125500"],"author":"L",
      "source":{"type":"github_release","repo":"l/pr","tag":"v1","asset_pattern":"pr_*.zip"},
      "install":{"rules":[{"from":"v100/citra/code.bps","to":"code.bps"}]}},
     {"id":"b","name":"Project Restoration","title_ids":["0004000000125500"],"author":"L",
      "version_chip":{"label":"Card 1.1","tip":"t","code_crc32":["ffdf1ee8"]},
      "source":{"type":"github_release","repo":"l/pr","tag":"v1","asset_pattern":"pr_*.zip"},
      "install":{"rules":[{"from":"v110/citra/code.bps","to":"code.bps"}]}}]})");
    REQUIRE(catalog.has_value());
    Library lib(dir, *catalog, net.Get());
    net.Ok("https://api.github.com/repos/l/pr/releases/tags/v1",
           ReleaseJson("v1", "pr_1.zip", "https://github.com/l/pr/releases/download/v1/pr_1.zip"));
    net.Ok("https://github.com/l/pr/releases/download/v1/pr_1.zip",
           MakeZip({{"v100/citra/code.bps", "BPS1-100"}, {"v110/citra/code.bps", "BPS1-110"}}));
    REQUIRE(lib.Install(tid, "a").result == InstallResult::Ok);
    const auto out = lib.Install(tid, "b");
    REQUIRE(out.result == InstallResult::Conflict);
    REQUIRE(out.conflict_id == "a");
    REQUIRE(lib.Install(tid, "b", true).result == InstallResult::Ok);
    REQUIRE(Read(dir + "mods/0004000000125500/code.bps") == "BPS1-110");
    REQUIRE(lib.ListAvailable(tid, 0xffdf1ee8)[0].id == "b");
}

TEST_CASE("Mods: version chip catalog fields are checked", "[mods]") {
    std::vector<std::string> warnings;
    const auto c = ParseCatalog(R"({"mods":[
      {"id":"ok","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"},
       "version_chip":{"label":"1.0","tip":"For 1.0.","code_crc32":["C75021D9"]}},
      {"id":"crc","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"},
       "version_chip":{"label":"1.0","code_crc32":["xyz"]}},
      {"id":"long","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"},
       "version_chip":{"label":"a label that is far too long"}},
      {"id":"url","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"},
       "author_url":"http://example.com"}]})", nullptr, &warnings);
    REQUIRE(c.has_value());
    REQUIRE(c->mods.size() == 1);
    REQUIRE(c->mods[0].code_crc32 == std::vector<u32>{0xC75021D9});
    REQUIRE(warnings.size() == 3);
}

TEST_CASE("Mods: a wrong type costs that entry only", "[mods]") {
    std::vector<std::string> warnings;
    const auto c = ParseCatalog(R"({"mods":[
      {"id":"ok","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"}},
      {"id":"null","name":"x","title_ids":["0004000000033500"],"verified":null,
       "source":{"type":"owner_repo_path","path":"a"}},
      {"id":"key","name":"x","title_ids":["0004000000033500"],"source":{"type":"owner_repo_path","path":"a"},
       "version_chip":{"label":"1.0","code_crc32":{"zzzzzzzzzzzzzzzz":["9d9683e5"]}}}]})",
                                nullptr, &warnings);
    REQUIRE(c.has_value());
    REQUIRE(c->mods.size() == 2);
    CHECK(c->mods[1].id == "null");
    CHECK_FALSE(c->mods[1].verified);
    CHECK(warnings.size() == 1);
}

TEST_CASE("Mods: a file name that isn't UTF-8 fails the install, not the app", "[mods]") {
    const std::string dir = TempDir("badname");
    FakeNet net;
    auto library = MakeLibrary(dir, net);
    const std::string api = "https://api.github.com/repos/a/reframed/releases/latest";
    const std::string url = "https://github.com/a/reframed/releases/download/v2.5.1/Reframed-2.5.1-Mods.zip";
    const std::string folder = "North-America/load/mods/0004000000033500/";
    net.Ok(api, ReleaseJson("v2.5.1", "Reframed-2.5.1-Mods.zip", url));
    net.Ok(url, MakeZip({{folder + "romfs/\x82.bin", "x"}}));
    CHECK(library.Install(kTid, "reframed").result == InstallResult::Error);
    CHECK(library.GetState().phase == State::Phase::Failed);
    CHECK_FALSE(fs::exists(dir + "mod-library/" + kTidText + "/reframed"));
    CHECK(library.ListLoaded(kTid).empty());
    net.Ok(url, MakeZip({{folder + "romfs/a.bin", "x"}}));
    CHECK(library.Install(kTid, "reframed").result == InstallResult::Ok);
}

TEST_CASE("Mods: code CRC32s per title ID", "[mods]") {
    const auto c = ParseCatalog(R"({"mods":[
      {"id":"t","name":"x","title_ids":["0004000000033500","0004000000033600"],
       "source":{"type":"owner_repo_path","path":"a"},
       "version_chip":{"label":"1.0","code_crc32":{"0004000000033500":["9d9683e5"]}}},
      {"id":"bad","name":"x","title_ids":["0004000000033500"],
       "source":{"type":"owner_repo_path","path":"a"},
       "version_chip":{"label":"1.0","code_crc32":{"33500":["9d9683e5"]}}}]})");
    REQUIRE(c.has_value());
    REQUIRE(c->mods.size() == 1);
    const auto& e = c->mods[0];
    REQUIRE(e.CodeCrcsFor(0x0004000000033500ULL) == std::vector<u32>{0x9d9683e5u});
    REQUIRE(e.CodeCrcsFor(0x0004000000033600ULL).empty()); // no CRC read from it: judged by version
    REQUIRE(e.code_crc32.empty());
}

TEST_CASE("Mods: the source's own date on Install Mods rows", "[mods]") {
    const std::string dir = TempDir("dates");
    FakeNet net;
    Library library(dir, DefaultCatalog(), net.Get());
    net.Ok("https://gamebanana.com/apiv11/Mod/695893/ProfilePage", GbProfile(""));
    net.Ok("https://api.github.com/repos/OTPR26/OOT3DHud/releases/latest",
           "{\"tag_name\":\"v9\",\"published_at\":\"2026-08-03T10:11:12Z\",\"assets\":[]}");
    const auto date_of = [&](const std::string& id) {
        for (const auto& a : library.ListAvailable(kTid)) {
            if (a.id == id) {
                return a.updated;
            }
        }
        return std::string("missing");
    };
    REQUIRE(date_of(kGbOot) == DefaultCatalog().Find(kGbOot)->updated); // nothing looked up: the catalog's month
    library.RefreshDates(kTid);
    REQUIRE(date_of(kGbOot) == "2026-11-07"); // _tsDateUpdated 1794038618, UTC
    REQUIRE(date_of("ocarina-reframed-single-screen") == "2026-08-03");
    REQUIRE(date_of("ocarina-reframed-dual-screen") == "2026-08-03"); // the same release, one request
    int release_requests = 0;
    for (const auto& r : net.log) {
        release_requests += r.find("OTPR26/OOT3DHud/releases/latest") != std::string::npos;
    }
    REQUIRE(release_requests == 1);
    const auto requests = net.log.size();
    library.RefreshDates(kTid); // once a run
    REQUIRE(net.log.size() == requests);
    // a failed lookup falls back to the catalog's date, else nothing
    FakeNet dead;
    const auto cat = ParseCatalog(R"({"mods":[
      {"id":"a","name":"A","title_ids":["0004000000033500"],"updated":"2025-03-10",
       "source":{"type":"github_release","repo":"a/a","asset_pattern":"*"}},
      {"id":"b","name":"B","title_ids":["0004000000033500"],"updated":"soon",
       "source":{"type":"github_release","repo":"b/b","asset_pattern":"*"}}]})");
    Library offline(TempDir("dates2"), *cat, dead.Get());
    offline.RefreshDates(kTid);
    const auto list = offline.ListAvailable(kTid);
    REQUIRE(list.size() == 2);
    REQUIRE(list[0].updated == "2025-03-10");
    REQUIRE(list[1].updated.empty());
}

// AzaharFrame ui3: the mod's own version on Install Mods rows: a release's tag, GameBanana's version,
// else the catalog's "version" (a MEGA source has none of its own); and the compiled-in catalog's
// Kid Icarus entries carry theirs and their month.
TEST_CASE("Mods: the version on Install Mods rows", "[mods]") {
    const std::string dir = TempDir("versions");
    FakeNet net;
    Library library(dir, DefaultCatalog(), net.Get());
    net.Ok("https://gamebanana.com/apiv11/Mod/695893/ProfilePage", GbProfile(""));
    net.Ok("https://api.github.com/repos/OTPR26/OOT3DHud/releases/latest",
           "{\"tag_name\":\"v9\",\"published_at\":\"2026-08-03T10:11:12Z\",\"assets\":[]}");
    const auto version_of = [&](const std::string& id) {
        for (const auto& a : library.ListAvailable(kTid)) {
            if (a.id == id) {
                return a.version;
            }
        }
        return std::string("missing");
    };
    REQUIRE(version_of("ocarina-reframed-single-screen").empty()); // nothing asked yet
    library.RefreshDates(kTid);
    REQUIRE(version_of("ocarina-reframed-single-screen") == "v9");
    REQUIRE(version_of(kGbOot) == "3.2.2");

    const auto cat = ParseCatalog(R"({"mods":[
      {"id":"m","name":"M","title_ids":["0004000000030100"],"version":"v172","updated":"2026-10",
       "source":{"type":"mega","link":"https://mega.nz/file/mS5QwCzb#AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyA","file_pattern":"*.zip"}},
      {"id":"long","name":"L","title_ids":["0004000000030100"],"version":"a version far too long to show",
       "source":{"type":"mega","link":"https://mega.nz/file/mS5QwCzb#AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyA","file_pattern":"*.zip"}},
      {"id":"num","name":"N","title_ids":["0004000000030100"],"version":7,
       "source":{"type":"mega","link":"https://mega.nz/file/mS5QwCzb#AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyA","file_pattern":"*.zip"}}]})");
    REQUIRE(cat.has_value());
    REQUIRE(cat->mods.size() == 3); // a bad "version" drops the field, not the entry
    REQUIRE(cat->mods[0].version == "v172");
    REQUIRE(cat->mods[1].version.empty());
    REQUIRE(cat->mods[2].version.empty());
    FakeNet none;
    Library mega(TempDir("versions2"), *cat, none.Get());
    mega.RefreshDates(0x0004000000030100);
    const auto list = mega.ListAvailable(0x0004000000030100);
    REQUIRE(list.size() == 3);
    for (const auto& a : list) {
        if (a.id == "m") {
            REQUIRE(a.version == "v172");
            REQUIRE(a.updated == "2026-10");
        }
    }
    REQUIRE(none.log.empty()); // MEGA: nothing to ask

    const auto builtin = DefaultCatalog();
    for (const char* id : {"kiu-cstick-gyro", "kiu-cstick-gyro-widescreen-16-9",
                           "kiu-cstick-gyro-ultrawide-21-9"}) {
        const CatalogEntry* e = builtin.Find(id);
        REQUIRE(e != nullptr);
        REQUIRE(e->version == "v172");
        REQUIRE(e->updated == "2026-10");
    }
}

// AzaharFrame stall: Install Mods' list comes from the catalog in hand with no request; the
// date requests stop at their deadline and the rest are asked on a later call.
TEST_CASE("Mods: the list needs no request; dates stop at the deadline", "[mods]") {
    const std::string dir = TempDir("dates-deadline");
    FakeNet net;
    Library library(dir, DefaultCatalog(), net.Get());
    net.Ok("https://gamebanana.com/apiv11/Mod/695893/ProfilePage", GbProfile(""));
    net.Ok("https://api.github.com/repos/OTPR26/OOT3DHud/releases/latest",
           "{\"tag_name\":\"v9\",\"published_at\":\"2026-08-03T10:11:12Z\",\"assets\":[]}");
    REQUIRE_FALSE(library.ListAvailable(kTid).empty());
    REQUIRE(net.log.empty()); // the list alone asks nothing
    REQUIRE(library.RefreshDates(kTid, std::chrono::steady_clock::now()) == 0); // past: none
    REQUIRE(net.log.empty());
    REQUIRE(library.RefreshDates(kTid) > 0); // asked now
    const auto requests = net.log.size();
    REQUIRE(library.RefreshDates(kTid) == 0); // once a run
    REQUIRE(net.log.size() == requests);
}

// AzaharFrame modfix: the short reason shown after "Install Failed".
TEST_CASE("Mods: short failure reasons", "[mods]") {
    REQUIRE(ShortFailure("Connection") == "No Connection");
    REQUIRE(ShortFailure("No reply") == "No Connection");
    REQUIRE(ShortFailure("SSLServerVerification") == "No Connection");
    REQUIRE(ShortFailure("Read") == "Timed Out");
    REQUIRE(ShortFailure("GitHub rate limit reached, try again later") == "Rate Limited");
    REQUIRE(ShortFailure("No matching file in the release") == "Not Found");
    REQUIRE(ShortFailure("Server returned 502") == "Server Error");
    REQUIRE(ShortFailure("Download too large") == "Too Large");
    REQUIRE(ShortFailure("Damaged zip file") == "Bad Archive");
    REQUIRE(ShortFailure("Cannot write the mod library") == "Disk Error");
    REQUIRE(ShortFailure("something else") == "Error");
}

TEST_CASE("Mods: one retry when a download gets no reply", "[mods]") {
    const std::string dir = (fs::temp_directory_path() / "azf_modfix_retry").string() + "/";
    fs::remove_all(dir);
    int calls = 0;
    Transport t = [&](const std::string&, const std::string&, std::size_t) {
        HttpReply r;
        if (++calls == 1) {
            r.error = "Read"; // status 0
        } else {
            r.status = 404;
        }
        return r;
    };
    auto parsed = ParseCatalog(kCatalog);
    REQUIRE(parsed.has_value());
    Library library(dir, *parsed, t);
    const auto out = library.Install(kTid, "reframed");
    REQUIRE(out.result == InstallResult::Error);
    REQUIRE(calls == 2); // release lookup: no reply, retried (404 = no release)
    fs::remove_all(dir);
}

// ---------------------------------------------------------------------------------------------
// AzaharFrame ctgp7: catalog entries that need CTGP-7 ("requires": "ctgp7"), installed into CTGP-7's
// folder on the SD card ("ctgp7_install"), and what a build before 1.2.0 does with them (nothing).

namespace {

constexpr u64 kMk7 = 0x0004000000030800ULL;

// Two of the eight entries as the catalog will carry them (handoff/reports/34/ctgp7/catalog-changes.json):
// "install": {"rules": []} kept, the new block beside it.
const char* kCtgp7Catalog = R"({
  "schema": 1,
  "mods": [
    {"id": "mk7-pikmin-red", "name": "Pikmin Red", "title": "Mario Kart 7",
     "title_ids": ["0004000000030800", "0004000000030700", "0004000000030600"],
     "author": "Yasioen", "licence": "CC BY-NC-ND 4.0", "homepage": "https://gamebanana.com/mods/477970",
     "source": {"type": "gamebanana", "mod": 477970, "file_pattern": "pikmin_red_v1_0chpack.zip"},
     "install": {"rules": []},
     "ctgp7_install": {"rules": [{"from": "*.chpack", "to": "MyStuff/Characters/"}]},
     "notes": "Requires CTGP-7.", "requires": "ctgp7"},
    {"id": "mk7-midna", "name": "Midna", "title": "Mario Kart 7",
     "title_ids": ["0004000000030800", "0004000000030700", "0004000000030600"],
     "author": "TheHumanBanana", "licence": "CC BY-NC-ND 4.0", "homepage": "https://gamebanana.com/mods/734833",
     "source": {"type": "gamebanana", "mod": 734833, "file_pattern": "midna_*.zip"},
     "install": {"rules": []},
     "ctgp7_install": {"rules": [{"from": "*.chpack", "to": "MyStuff/Characters/"},
                                 {"from": "Menu3D.szs", "to": "gamefs/"}]},
     "notes": "Requires CTGP-7.", "requires": "ctgp7"}
  ]
})";

// The real archives' layouts (GameBanana files 1166078 and 1872028, listed 2026-11-14)
std::string PikminRedZip() {
    return MakeZip({{"Pikmin Red (bud) V1.0.chpack", "CHPACK-bud"},
                    {"Pikmin Red (flower) V1.0.chpack", "CHPACK-flower"},
                    {"Pikmin Red (leaf) V1.0.chpack", "CHPACK-leaf"}});
}
std::string MidnaZip() {
    return MakeZip({{"Menu3D.szs", "SZS-garage"}, {"Midna.chpack", "CHPACK-midna"},
                    {"README.txt", "To install the custom garage, place the Menu3D.szs file in \\CTGP-7\\gamefs"}});
}

void ServeCtgp7Mods(FakeNet& net) {
    net.Ok("https://gamebanana.com/apiv11/Mod/477970/ProfilePage",
           "{\"_sName\":\"Pikmin Modpack 1\",\"_sVersion\":\"V1.0\",\"_aFiles\":[" +
               GbFile(1166078, "pikmin_red_v1_0chpack.zip", PikminRedZip().size(), 1711886984) + "]}");
    net.Ok("https://gamebanana.com/dl/1166078", PikminRedZip());
    net.Ok("https://gamebanana.com/apiv11/Mod/734833/ProfilePage",
           "{\"_sName\":\"Midna\",\"_aFiles\":[" +
               GbFile(1872028, "midna_3cfb6.zip", MidnaZip().size(), 1793493124) + "]}");
    net.Ok("https://gamebanana.com/dl/1872028", MidnaZip());
}

void MakeCtgp7Installed(const std::string& ctgp7_dir) {
    Write(ctgp7_dir + "resources/CTGP-7.3gx", "3GX");
    Write(ctgp7_dir + "config/version.bin", "1.6.30");
    Write(ctgp7_dir + "MyStuff/Characters/Miku.chpack", "CTGP-7's own");
}

} // namespace

TEST_CASE("CTGP-7 mods: the catalog's new fields", "[mods][ctgp7]") {
    std::vector<std::string> warnings;
    const auto c = ParseCatalog(kCtgp7Catalog, nullptr, &warnings);
    REQUIRE(c.has_value());
    REQUIRE(warnings.empty());
    const auto* midna = c->Find("mk7-midna");
    REQUIRE(midna != nullptr);
    CHECK(midna->requires_pack == "ctgp7");
    CHECK(midna->rules.empty());
    REQUIRE(midna->ctgp7_rules.size() == 2);
    CHECK(midna->ctgp7_rules[1].to == "gamefs/");
    // where each file of the real archives goes
    CHECK(MapCtgp7Path("Pikmin Red (bud) V1.0.chpack", midna->ctgp7_rules) ==
          "MyStuff/Characters/Pikmin Red (bud) V1.0.chpack");
    CHECK(MapCtgp7Path("Midna.chpack", midna->ctgp7_rules) == "MyStuff/Characters/Midna.chpack");
    CHECK(MapCtgp7Path("Menu3D.szs", midna->ctgp7_rules) == "gamefs/Menu3D.szs");
    CHECK(MapCtgp7Path("README.txt", midna->ctgp7_rules).empty());
    CHECK(MapCtgp7Path("sub/Midna.chpack", midna->ctgp7_rules) == "MyStuff/Characters/Midna.chpack");
    CHECK(MapCtgp7Path("../Midna.chpack", midna->ctgp7_rules).empty());
    // a rule that would write outside MyStuff/ and gamefs/ drops the entry
    const auto bad = ParseCatalog(R"({"schema":1,"mods":[{"id":"x","name":"x","title_ids":["0004000000030800"],
        "source":{"type":"gamebanana","mod":1,"file_pattern":"*.zip"},
        "ctgp7_install":{"rules":[{"from":"*","to":"resources/"}]}}]})",
                                  nullptr, &warnings);
    REQUIRE(bad.has_value());
    CHECK(bad->mods.empty());
}

TEST_CASE("CTGP-7 mods: an older build installs nothing of them", "[mods][ctgp7]") {
    // An older build's parser ignores the keys it doesn't know: what it sees is the entry with no
    // "requires" and no "ctgp7_install", and its "install": {"rules": []}.
    auto parsed = ParseCatalog(kCtgp7Catalog);
    REQUIRE(parsed.has_value());
    for (auto& e : parsed->mods) {
        e.requires_pack.clear();
        e.ctgp7_rules.clear();
    }
    // the mapping it would use: no rules, the layout detected: nothing in either archive fits
    for (const std::string& zip : {PikminRedZip(), MidnaZip()}) {
        const auto files = ExtractZip(zip).files;
        REQUIRE_FALSE(files.empty());
        CHECK(MapArchive(files, {}, kMk7).files.empty());
    }
    // and an install of it fails with nothing written
    const std::string dir = TempDir("ctgp7_old");
    FakeNet net;
    ServeCtgp7Mods(net);
    Library library(dir + "load/", *parsed, net.Get());
    library.SetCtgp7Dir(dir + "sdmc/CTGP-7/");
    MakeCtgp7Installed(dir + "sdmc/CTGP-7/");
    for (const char* id : {"mk7-pikmin-red", "mk7-midna"}) {
        const auto out = library.Install(kMk7, id);
        CHECK(out.result == InstallResult::Error);
        CHECK(out.error == "Nothing in the download fits this game");
    }
    CHECK(Tree(dir + "load/mods/").empty());
    CHECK(Tree(dir + "sdmc/CTGP-7/MyStuff/Characters/") == V{"Miku.chpack"});
    CHECK_FALSE(fs::exists(dir + "sdmc/CTGP-7/gamefs"));
}

TEST_CASE("CTGP-7 mods: installed into CTGP-7's folder once CTGP-7 is there", "[mods][ctgp7]") {
    const std::string dir = TempDir("ctgp7_new");
    const std::string ct = dir + "sdmc/CTGP-7/";
    FakeNet net;
    ServeCtgp7Mods(net);
    auto parsed = ParseCatalog(kCtgp7Catalog);
    REQUIRE(parsed.has_value());
    Library library(dir + "load/", *parsed, net.Get());
    library.SetCtgp7Dir(ct);

    // not installed yet: refused before anything is downloaded
    auto out = library.Install(kMk7, "mk7-midna");
    CHECK(out.result == InstallResult::NotAvailable);
    CHECK(out.error == kNeedsCtgp7);
    CHECK(net.log.empty());
    const auto avail = library.ListAvailable(kMk7);
    const auto it = std::find_if(avail.begin(), avail.end(), [](const AvailableMod& a) { return a.id == "mk7-midna"; });
    REQUIRE(it != avail.end());
    CHECK(it->requires_pack == "ctgp7");

    MakeCtgp7Installed(ct);
    out = library.Install(kMk7, "mk7-midna");
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    REQUIRE(library.Install(kMk7, "mk7-pikmin-red").result == InstallResult::Ok);
    CHECK(Tree(dir + "load/mods/").empty()); // nothing in the mods folder
    CHECK(Tree(ct + "MyStuff/Characters/") ==
          V{"Midna.chpack", "Miku.chpack", "Pikmin Red (bud) V1.0.chpack", "Pikmin Red (flower) V1.0.chpack",
            "Pikmin Red (leaf) V1.0.chpack"});
    CHECK(Read(ct + "gamefs/Menu3D.szs") == "SZS-garage");
    // the manifest an older build reads: no "files" for the mods folder
    const std::string manifest = Read(dir + "load/mod-library/0004000000030800/mk7-midna/manifest.json");
    CHECK(manifest.find("\"files\": []") != std::string::npos);
    CHECK(manifest.find("\"ctgp7_files\"") != std::string::npos);
    const auto loaded = library.ListLoaded(kMk7);
    REQUIRE(loaded.size() == 2);
    CHECK(loaded[0].files.empty());

    // off and on again, then removed: only its own files go; CTGP-7's folders stay
    REQUIRE(library.Deactivate(kMk7, "mk7-midna").ok);
    CHECK_FALSE(fs::exists(ct + "gamefs/Menu3D.szs"));
    CHECK_FALSE(fs::exists(ct + "MyStuff/Characters/Midna.chpack"));
    REQUIRE(library.Install(kMk7, "mk7-midna").result == InstallResult::Ok);
    CHECK(fs::exists(ct + "gamefs/Menu3D.szs"));
    REQUIRE(library.Remove(kMk7, "mk7-midna").ok);
    REQUIRE(library.Remove(kMk7, "mk7-pikmin-red").ok);
    CHECK(Tree(ct + "MyStuff/Characters/") == V{"Miku.chpack"});
    CHECK(fs::is_directory(ct + "gamefs"));
    CHECK(fs::exists(ct + "resources/CTGP-7.3gx"));

    // the player's own file in the way: never replaced
    Write(ct + "gamefs/Menu3D.szs", "the player's garage");
    out = library.Install(kMk7, "mk7-midna");
    CHECK(out.result == InstallResult::Conflict);
    CHECK(out.conflict_unmanaged);
    CHECK(out.conflict_name == "Menu3D.szs");
    CHECK(Read(ct + "gamefs/Menu3D.szs") == "the player's garage");
    CHECK_FALSE(fs::exists(ct + "MyStuff/Characters/Midna.chpack"));
}

TEST_CASE("CTGP-7 mods: a pack this build doesn't know is never installed", "[mods][ctgp7]") {
    auto parsed = ParseCatalog(kCtgp7Catalog);
    REQUIRE(parsed.has_value());
    parsed->mods[0].requires_pack = "ctgp8";
    const std::string dir = TempDir("ctgp7_future");
    FakeNet net;
    ServeCtgp7Mods(net);
    Library library(dir + "load/", *parsed, net.Get());
    library.SetCtgp7Dir(dir + "sdmc/CTGP-7/");
    MakeCtgp7Installed(dir + "sdmc/CTGP-7/");
    const auto out = library.Install(kMk7, "mk7-pikmin-red");
    CHECK(out.result == InstallResult::NotAvailable);
    CHECK(net.log.empty());
}

// AzaharVR rfmods: a file of a repository checked by its SHA-256, and Azahar RF's mods
TEST_CASE("Mods: a repository file with a SHA-256 is checked at install", "[mods][rfmods]") {
    const std::string commit(40, 'c');
    const std::string sum = "50f16c2cddd8ac7a8ef5fb70d2c66fd25d1d33a35ad10707ee464138368753ea"; // of "PATCHEOF"
    const auto catalog = [](const std::string& source, const std::string& extra = "") {
        return R"({"schema":1,"mods":[{"id":"sum","name":"Sum","title_ids":["0004000000033500"],
            "source":)" +
               source + "," + extra + R"("install":{"rules":[{"from":"code.ips","to":"exefs/code.ips"}]}}]})";
    };
    const auto source = [](const std::string& type, const std::string& ref, const std::string& path,
                           const std::string& sha) {
        return R"({"type":")" + type + R"(","repo":"a/b","ref":")" + ref + R"(","path":")" + path +
               R"(","sha256":")" + sha + R"("})";
    };
    const auto kept = [](const std::string& json) {
        const auto c = ParseCatalog(json);
        REQUIRE(c.has_value());
        return c->mods.size() == 1;
    };
    const std::string good = source("github_repo_path", commit, "m/code.ips", sum);
    CHECK(kept(catalog(good)));
    CHECK_FALSE(kept(catalog(source("github_repo_path", "main", "m/code.ips", sum))));
    CHECK_FALSE(kept(catalog(source("github_repo_path", commit.substr(0, 39), "m/code.ips", sum))));
    CHECK_FALSE(kept(catalog(source("github_repo_path", commit, "m/", sum))));
    CHECK_FALSE(kept(catalog(source("github_repo_path", commit, "m/code.ips", sum.substr(1)))));
    CHECK_FALSE(kept(catalog(source("github_repo_path", commit, "m/code.ips", ""))));
    CHECK_FALSE(kept(catalog(source("owner_repo_path", commit, "m/code.ips", sum))));
    CHECK_FALSE(kept(catalog(good, R"("parts":[)" + good + "],")));
    CHECK_FALSE(kept(catalog(
        good, R"("parts":[{"type":"github_repo_path","repo":"a/b","path":"m/code.ips"}],)")));

    const std::string url = "https://raw.githubusercontent.com/a/b/" + commit + "/m/code.ips";
    for (const bool same : {true, false}) {
        const std::string dir = TempDir(same ? "sum_ok" : "sum_bad");
        FakeNet net;
        net.Ok(url, same ? "PATCHEOF" : "PATCHxEOF");
        const std::string json = catalog(good);
        Library library = MakeLibrary(dir, net, json.c_str());
        const auto out = library.Install(kTid, "sum");
        CHECK((out.result == InstallResult::Ok) == same);
        CHECK(fs::exists(dir + "mods/" + kTidText + "/exefs/code.ips") == same);
        CHECK(net.log == std::vector<std::string>{url});
    }
}

TEST_CASE("Mods: the compiled-in Azahar RF entries", "[mods][rfmods]") {
    std::vector<std::string> warnings;
    const auto c = ParseCatalog(DefaultCatalogJson(), nullptr, &warnings);
    REQUIRE(c.has_value());
    REQUIRE(warnings.empty());
    std::size_t count = 0;
    for (const CatalogEntry& e : c->mods) {
        if (e.id.rfind("rf-", 0) != 0) {
            continue;
        }
        ++count;
        INFO(e.id);
        CHECK(e.author == "rfandango");
        CHECK(e.licence == "GPL-3.0");
        CHECK_FALSE(e.verified);
        CHECK_FALSE(e.recommended);
        CHECK(e.source.type == Source::Type::GithubRepoPath);
        CHECK(e.source.repo == "rfandango/azahar-rf");
        CHECK(e.source.ref == "c6b535df8e9e157a91fa0f82ff7ab5872749cd73");
        CHECK(e.source.sha256.size() == 64);
        CHECK(e.parts.empty());
        CHECK(e.requires_pack == kRequiresCodeManifest);
        REQUIRE(e.code_manifest.has_value());
        CHECK_FALSE(e.code_manifest->exheader_sha256.empty());
        CHECK_FALSE(e.code_manifest->code_sha256.empty());
        REQUIRE(e.rules.size() == 1);
        CHECK(e.rules[0].to == "exefs/code.ips");
        CHECK(e.source.path.size() > e.rules[0].from.size());
        CHECK(e.source.path.substr(e.source.path.rfind('/') + 1) == e.rules[0].from);
    }
    CHECK(count == 20);
    const auto* oot = c->Find("rf-oot3d-60fps-usa");
    REQUIRE(oot != nullptr);
    CHECK(oot->code_manifest->bss_size == 0x883E8);
    CHECK(c->Find("rf-luigis-mansion-60fps-usa")->code_manifest->bss_size == 0);
}

// Every Azahar RF patch from GitHub at the pinned commit, through the compiled-in catalog, so each
// SHA-256 is checked against the real file. AZAHAR_RF_INSTALL: keep the installed folders there.
TEST_CASE("Mods: real install of the Azahar RF mods", "[.network][rfmods]") {
    const char* keep = std::getenv("AZAHAR_RF_INSTALL");
    const std::string root = keep ? std::string(keep) + "/" : TempDir("real_rf");
    const Catalog catalog = DefaultCatalog();
    for (const CatalogEntry& e : catalog.mods) {
        if (e.id.rfind("rf-", 0) != 0) {
            continue;
        }
        const u64 tid = e.title_ids.front();
        const std::string dir = root + e.id + "/";
        fs::create_directories(dir);
        Library library(dir);
        const auto out = library.Install(tid, e.id);
        INFO(e.id << ": " << out.error);
        REQUIRE(out.result == InstallResult::Ok);
        const std::string mods = dir + "mods/" + TitleIdText(tid) + "/exefs/";
        CHECK(Read(mods + "code.ips").substr(0, 5) == "PATCH");
        CHECK(fs::exists(mods + "code.json"));
    }
}
