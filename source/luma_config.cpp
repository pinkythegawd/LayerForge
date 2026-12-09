// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// luma_config.cpp

#include "luma_config.hpp"

#include "logger.hpp"
#include "mod_manager.hpp"

#include <cstdio>
#include <unistd.h>
#include <cstdlib>
#include <cstring>

namespace forge {

namespace {

std::string trimString(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r'))
        ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r'))
        --end;
    return s.substr(start, end - start);
}

bool isSectionLine(const std::string& line, std::string& sectionOut) {
    std::string t = trimString(line);
    if (t.size() < 2 || t.front() != '[')
        return false;
    size_t close = t.find(']');
    if (close == std::string::npos)
        return false;
    sectionOut = t.substr(1, close - 1);
    return true;
}

bool isKeyValue(const std::string& line, std::string& keyOut, std::string& valueOut) {
    std::string t = trimString(line);
    if (t.empty() || t.front() == ';' || t.front() == '#')
        return false;
    size_t eq = t.find('=');
    if (eq == std::string::npos)
        return false;
    keyOut = trimString(t.substr(0, eq));
    valueOut = trimString(t.substr(eq + 1));
    return true;
}

bool parseBoolValue(const std::string& value, bool& out) {
    std::string t = trimString(value);
    if (t == "1" || t == "true" || t == "True" || t == "TRUE")
        out = true;
    else if (t == "0" || t == "false" || t == "False" || t == "FALSE")
        out = false;
    else
        return false;
    return true;
}

} // namespace

void LumaConfig::load() {
    m_state = State::NotFound;
    m_keyLine = 0;
    m_keyInBootSection = false;

    FILE* f = fopen(m_path.c_str(), "rb");
    if (f == nullptr)
        return; // no Luma config: treated as "not found"

    std::string currentSection;
    char buf[1024];
    size_t lineNo = 0;
    while (fgets(buf, sizeof(buf), f) != nullptr) {
        ++lineNo;
        std::string line(buf);
        // Strip the trailing newline.
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
            line.pop_back();

        std::string section;
        if (isSectionLine(line, section)) {
            currentSection = section;
            continue;
        }

        std::string key, value;
        if (!isKeyValue(line, key, value))
            continue;
        if (key != "enable_game_patching")
            continue;

        // Match Luma's own parser: singleOptionIniNamesBoot is only honored
        // inside the [boot] section, but tolerate stray keys with a warning.
        bool enabled = false;
        if (parseBoolValue(value, enabled)) {
            m_state = enabled ? State::Enabled : State::Disabled;
            m_keyLine = lineNo;
            m_keyInBootSection = (currentSection == "boot" || currentSection == "Boot");
            if (!m_keyInBootSection)
                Logger::warn("enable_game_patching found outside [boot] (section '%s')",
                             currentSection.c_str());
        } else {
            Logger::warn("unparseable enable_game_patching value '%s'", value.c_str());
        }
    }
    fclose(f);
}

std::vector<std::string> LumaConfig::readLines() const {
    std::vector<std::string> lines;
    FILE* f = fopen(m_path.c_str(), "rb");
    if (f == nullptr)
        return lines;
    char buf[2048];
    while (fgets(buf, sizeof(buf), f) != nullptr) {
        std::string line(buf);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
            line.pop_back();
        lines.push_back(line);
    }
    fclose(f);
    return lines;
}

bool LumaConfig::setPatchingEnabled(bool enabled) {
    std::vector<std::string> lines = readLines();
    if (lines.empty())
        Logger::info("config.ini missing or empty; creating a minimal one");

    // Detect the newline style of the original file to keep diffs minimal.
    bool crlf = false;
    FILE* f = fopen(m_path.c_str(), "rb");
    if (f != nullptr) {
        char buf[4096];
        size_t n = fread(buf, 1, sizeof(buf), f);
        fclose(f);
        crlf = memchr(buf, '\r', n) != nullptr;
    }

    bool wrote = false;
    bool inBootSection = false;
    std::string currentSection;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string section;
        if (isSectionLine(lines[i], section)) {
            if (inBootSection) {
                // Left [boot] without seeing the key; insert it at section end.
                lines.insert(lines.begin() + i, "");
                lines.insert(lines.begin() + i + 1, std::string("enable_game_patching = ") +
                                                        (enabled ? "1" : "0"));
                wrote = true;
                break;
            }
            currentSection = section;
            inBootSection = (currentSection == "boot" || currentSection == "Boot");
            continue;
        }
        if (!inBootSection)
            continue;
        std::string key, value;
        if (!isKeyValue(lines[i], key, value) || key != "enable_game_patching")
            continue;
        size_t eq = lines[i].find('=');
        std::string head = lines[i].substr(0, eq);
        while (!head.empty() && (head.back() == ' ' || head.back() == '\t'))
            head.pop_back();
        lines[i] = head + (enabled ? " = 1" : " = 0");
        wrote = true;
        break;
    }

    if (!wrote) {
        if (!lines.empty() && !lines.back().empty())
            lines.push_back("");
        if (inBootSection || currentSection == "boot") {
            // Already inside [boot] at EOF.
            lines.push_back(std::string("enable_game_patching = ") + (enabled ? "1" : "0"));
        } else {
            lines.push_back("[boot]");
            lines.push_back(std::string("enable_game_patching = ") + (enabled ? "1" : "0"));
        }
    }

    // Persist with a temp-file swap so a power loss cannot truncate config.ini.
    const std::string tmp = m_path + ".tmp";
    f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) {
        Logger::error("cannot write %s (errno %d)", tmp.c_str(), errno);
        return false;
    }
    bool ok = true;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string line = lines[i];
        if (crlf)
            line += "\r\n";
        else
            line += "\n";
        if (fwrite(line.data(), 1, line.size(), f) != line.size()) {
            ok = false;
            break;
        }
    }
    if (fclose(f) != 0)
        ok = false;
    if (!ok) {
        unlink(tmp.c_str());
        return false;
    }
    if (!fsutil::atomicSwap(tmp, m_path)) {
        Logger::error("config.ini swap failed (errno %d)", errno);
        unlink(tmp.c_str());
        return false;
    }

    load();
    Logger::info("enable_game_patching set to %d", (int)enabled);
    return true;
}

std::string LumaConfig::describe() const {
    switch (m_state) {
        case State::Enabled:
            return "LayeredFS patching is enabled";
        case State::Disabled:
            return "LayeredFS patching is disabled (enable_game_patching = 0)";
        case State::NotFound:
        default:
            return "sdmc:/luma/config.ini not found - is Luma3DS installed?";
    }
}

} // namespace forge
