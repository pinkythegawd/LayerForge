// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// logger.cpp

#include "logger.hpp"

#include <3ds.h>

#include <cstdio>
#include <cstring>
#include <ctime>

namespace forge {

std::string Logger::s_path;
bool Logger::s_ready = false;

void Logger::init(const std::string& path) {
    s_path = path;
    FILE* f = fopen(s_path.c_str(), "a");
    if (f == nullptr)
        return;

    time_t now = time(nullptr);
    char stamp[64];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", gmtime(&now));
    fprintf(f, "---- LayerForge logging started at %s ----\n", stamp);
    fflush(f);
    fclose(f);
    s_ready = true;
}

void Logger::shutdown() {
    if (s_ready) {
        FILE* f = fopen(s_path.c_str(), "a");
        if (f != nullptr) {
            fprintf(f, "---- LayerForge logging stopped ----\n");
            fclose(f);
        }
    }
    s_ready = false;
}

bool Logger::isReady() {
    return s_ready;
}

const std::string& Logger::path() {
    return s_path;
}

void Logger::vlog(const char* level, const char* fmt, va_list args) {
    if (!s_ready)
        return;

    FILE* f = fopen(s_path.c_str(), "a");
    if (f == nullptr) {
        // The SD may have been ejected; stop trying instead of stalling.
        s_ready = false;
        return;
    }

    time_t now = time(nullptr);
    char stamp[64];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", gmtime(&now));

    fprintf(f, "[%s] %s: ", stamp, level);
    vfprintf(f, fmt, args);
    fprintf(f, "\n");
    fflush(f);
    fclose(f);
}

void Logger::info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vlog("INFO", fmt, args);
    va_end(args);
}

void Logger::warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vlog("WARN", fmt, args);
    va_end(args);
}

void Logger::error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vlog("ERROR", fmt, args);
    va_end(args);
}

std::string resultToString(Result res) {
    static char buf[128];
    if (R_SUCCEEDED(res)) {
        snprintf(buf, sizeof(buf), "0x%08X (OK)", (unsigned)res);
    } else {
        snprintf(buf, sizeof(buf), "0x%08X (module %u, summary %u, description %u)",
                 (unsigned)res,
                 (unsigned)R_MODULE(res),
                 (unsigned)R_SUMMARY(res),
                 (unsigned)R_DESCRIPTION(res));
    }
    return std::string(buf);
}

std::string formatSize(u64 bytes) {
    static char buf[64];
    if (bytes >= 1024ull * 1024ull * 1024ull)
        snprintf(buf, sizeof(buf), "%.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= 1024ull * 1024ull)
        snprintf(buf, sizeof(buf), "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ull)
        snprintf(buf, sizeof(buf), "%.1f KB", (double)bytes / 1024.0);
    else
        snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)bytes);
    return std::string(buf);
}

} // namespace forge
