// Host-only test adapter: one hex report per line, one JSON result per line.
#include <iostream>
#include <string>
#include <vector>
#include "../main/ds4_reports.hpp"

int main() {
    ds4::State state{};
    std::string line;
    while (std::getline(std::cin, line)) {
        std::vector<uint8_t> report;
        for (size_t i = 0; i + 1 < line.size(); i += 2)
            report.push_back(static_cast<uint8_t>(std::stoul(line.substr(i, 2), nullptr, 16)));
        if (!ds4::parse_report(report.data(), report.size(), state)) {
            std::cout << "null\n";
            continue;
        }
        std::cout << "{\"sticks\":[";
        for (int i = 0; i < 4; ++i)
            std::cout << (i ? "," : "") << unsigned(state.sticks[i]);
        std::cout << "],\"triggers\":[" << unsigned(state.triggers[0]) << ","
                  << unsigned(state.triggers[1]) << "],\"buttons\":[";
        for (int i = 0; i < 3; ++i)
            std::cout << (i ? "," : "") << unsigned(state.buttons[i]);
        std::cout << "],\"hat\":" << unsigned(state.hat) << ",\"extended\":"
                  << state.extended << ",\"percent\":"
                  << (state.extended ? ds4::battery_percent(state.battery) : -1)
                  << ",\"status\":\"" << ds4::battery_status(state.battery)
                  << "\",\"cable\":" << bool(state.battery & 16) << ",\"gyro\":[";
        for (int i = 0; i < 3; ++i)
            std::cout << (i ? "," : "") << state.gyro[i];
        std::cout << "],\"accel\":[";
        for (int i = 0; i < 3; ++i)
            std::cout << (i ? "," : "") << state.accel[i];
        std::cout << "],\"touches\":";
        if (!state.touches_known)
            std::cout << "null";
        else {
            std::cout << "[";
            for (int i = 0; i < 2; ++i) {
                const auto& t = state.touches[i];
                std::cout << (i ? "," : "") << "{\"active\":" << t.active
                          << ",\"id\":" << unsigned(t.id) << ",\"x\":" << t.x
                          << ",\"y\":" << t.y << "}";
            }
            std::cout << "]";
        }
        std::cout << ",\"axes\":[";
        for (int i = 0; i < 4; ++i)
            std::cout << (i ? "," : "") << ds4::normalize_axis(state.sticks[i]);
        std::cout << "]}\n";
    }
}
