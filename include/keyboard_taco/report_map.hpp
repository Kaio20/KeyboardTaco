#pragma once
#include "keyboard_taco.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace keyboard_taco {

// Input-report descriptions for the keyboard usage page. Non-keyboard input
// fields still consume bits so reports with mouse/consumer data stay aligned.
// BLE GATT Report Reference supplies the ID; the BLE payload has no ID prefix.
class ReportMap {
public:
    bool parse(const std::uint8_t* bytes, std::size_t length);
    bool hasKeyboard(std::uint8_t id) const;
    std::size_t inputBytes(std::uint8_t id) const;
    bool usesReportIds() const { return report_ids_; }
    std::vector<std::uint8_t> keyboardIds() const;
    bool decode(std::uint8_t report_id, const std::uint8_t* payload,
                std::size_t length, Bitmap& output) const;
    const std::string& error() const { return error_; }

private:
    struct Field {
        std::size_t offset;
        unsigned bits, count;
        bool variable;
        std::int64_t logical_min;
        std::vector<std::uint32_t> usages;
    };
    struct Report {
        std::uint8_t id;
        std::size_t bits=0;
        std::vector<Field> keyboard_fields;
    };
    std::vector<Report> reports_;
    std::string error_;
    bool report_ids_=false;
    const Report* find(std::uint8_t id) const;
    Report& get(std::uint8_t id);
    bool fail(const char* message);
};

} // namespace keyboard_taco
