// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// luma_config.hpp - Reads and patches sdmc:/luma/config.ini, verifying that
// enable_game_patching = 1 (LayeredFS) is active.

#pragma once

#include <3ds.h>

#include <string>
#include <vector>

namespace forge {

class LumaConfig {
public:
    enum class State : u8 {
        NotFound,   // sdmc:/luma/config.ini does not exist
        Disabled,   // key present but = 0
        Enabled,    // key present and = 1
    };

    // Parses sdmc:/luma/config.ini. Safe to call when no Luma install exists.
    void load();

    State state() const { return m_state; }
    bool patchingEnabled() const { return m_state == State::Enabled; }
    const std::string& configPath() const { return m_path; }

    // Rewrites config.ini with enable_game_patching = 1 (or 0). When the key
    // is absent a [boot] section is appended. Preserves all other lines.
    bool setPatchingEnabled(bool enabled);

    // Human readable explanation of the current state for the UI.
    std::string describe() const;

private:
    std::vector<std::string> readLines() const;

    std::string m_path = "sdmc:/luma/config.ini";
    State m_state = State::NotFound;
    // Location of the key inside the file: line index, 0 = not found.
    // Keeping the section index lets the writer patch the exact line.
    size_t m_keyLine = 0;
    bool m_keyInBootSection = false;
};

} // namespace forge
