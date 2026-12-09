// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// logger.hpp - Timestamped file logger writing to sdmc:/3ds/LayerForge/error.log

#pragma once

#include <3ds.h>

#include <cstdarg>
#include <string>

namespace forge {

class Logger {
public:
    // Opens (append mode) the log file. Safe to call even if the parent
    // directory cannot be created; logging then becomes a no-op.
    static void init(const std::string& path);
    static void shutdown();

    static void info(const char* fmt, ...);
    static void warn(const char* fmt, ...);
    static void error(const char* fmt, ...);

    static bool isReady();
    static const std::string& path();

private:
    static void vlog(const char* level, const char* fmt, va_list args);

    static std::string s_path;
    static bool s_ready;
};

// Formats a libctru Result code into a human readable string such as
// "0x08C10000 (FS_UNSUPPORTED)" using libctru's built-in descriptions.
std::string resultToString(Result res);

// 0 -> "0 B", 1234 -> "1.2 KB", ...
std::string formatSize(u64 bytes);

} // namespace forge
